#include "voxel/world.hpp"
#include "voxel/skylight.hpp"

#include <chrono>
#include <algorithm>
#include <cmath>
#include <format>
#include <thread>
#include <tuple>
#include <utility>

#include <core/log.hpp>
#include <diagnostics/trace.hpp>

#include "voxel/orientation.hpp"

namespace voxel {

namespace {
/// Temps accordé par image à la copie des voisinages à mailler.
constexpr std::chrono::microseconds kMeshCaptureBudget{2000};
} // namespace

World::World(BlockRegistry &blocks, ecs::World &ecs, jobs::ThreadPool &pool, WorldConfig config)
	: m_blocks(blocks), m_ecs(ecs), m_pool(pool), m_config(std::move(config)) {}

World::~World() {
	m_alive->store(false);
	// Les tâches en vol écrivent dans nos canaux : on attend qu'elles se terminent.
	// Monde distant : les chunks attendus sont des réponses du serveur, pas des tâches ; il n'y a rien à attendre.
	while ((!m_config.remote && m_pendingLoads.load() > 0) || m_pendingMeshes.load() > 0)
		if (!m_pool.RunOne())
			std::this_thread::yield();
}

bool World::Open() {
	m_storage = std::make_unique<WorldStorage>(m_config.directory, m_pool);
	if (!m_storage->Open())
		return false;
	const std::string seed = m_storage->GetMeta("seed");
	if (seed.empty())
		m_storage->SetMeta("seed", std::to_string(m_config.seed));
	else
		m_config.seed = std::stoull(seed);
	m_tick = std::atoll(m_storage->GetMeta("tick", "0").c_str());
	// Réglages de génération : figés à la création, relus ensuite depuis la base.
	TerrainSettings &t = m_config.terrain;
	if (const std::string js = m_storage->GetMeta("terrain"); !js.empty()) { // réglages complets (relief, structures)
		if (auto parsed = dataio::ParseJson(js))
			t = TerrainFromJson(parsed.Value());
	} else if (const std::string g = m_storage->GetMeta("generator"); !g.empty()) { // monde d'avant la phase 6
		t.type = static_cast<GeneratorType>(std::clamp(std::atoi(g.c_str()), 0, 3));
		t.relief = std::strtof(m_storage->GetMeta("relief", "1").c_str(), nullptr);
		t.creatures = m_storage->GetMeta("creatures", "1") == "1";
		t.trees = m_storage->GetMeta("trees", "1") == "1";
	} else {
		m_storage->SetMeta("generator", std::to_string(int(t.type)));
		m_storage->SetMeta("relief", std::to_string(t.relief));
		m_storage->SetMeta("creatures", t.creatures ? "1" : "0");
		m_storage->SetMeta("trees", t.trees ? "1" : "0");
		m_storage->SetMeta("terrain", dataio::WriteJson(TerrainToJson(t), -1));
	}
	m_surfaces.Clear();
	m_terrain = std::make_unique<TerrainGenerator>(m_config.seed, TerrainPalette::Resolve(m_blocks, m_config.terrainContent), t, &m_blocks, m_config.structures);
	// Numérotation des blocs : propre à ce monde, indépendante de l'ordre des plugins.
	const std::filesystem::path names = m_config.directory / "blocks.txt";
	if (!m_palette.Load(names, m_blocks)) {
		m_palette.Reset(m_blocks);
		RepairNumbering();
		if (!m_palette.Save(names))
			core::log::Error("monde : impossible d'écrire {}", names.string());
	} else if (m_palette.Sync(m_blocks)) {
		(void)m_palette.Save(names);
	}
	if (m_storage->GetMeta("liquids").empty())
		RepairLiquids();
	core::log::Info("monde '{}' ouvert (graine {})", m_config.directory.string(), m_config.seed);
	return true;
}

std::vector<uint8_t> World::EncodeForSave(const Chunk &chunk, std::span<const EntityRecord> records) {
	if (m_palette.Sync(m_blocks)) // bloc créé en cours de partie : la liste d'abord, les chunks ensuite
		(void)m_palette.Save(m_config.directory / "blocks.txt");
	BlockId fill = chunk.UniformValue();
	m_palette.ToWorld(std::span(&fill, 1));
	if (!chunk.RawVoxels())
		return WorldStorage::EncodeChunk(nullptr, fill, chunk.RawOrients(), records);
	std::vector<BlockId> ids(chunk.RawVoxels(), chunk.RawVoxels() + kChunkVolume);
	m_palette.ToWorld(ids);
	return WorldStorage::EncodeChunk(ids.data(), fill, chunk.RawOrients(), records);
}

std::vector<uint8_t> World::EncodeForNetwork(const IVec3 &coord) {
	Chunk *chunk = ReadyChunk(MakeChunkKey(coord));
	if (!chunk)
		return {};
	return WorldStorage::EncodeChunk(chunk->RawVoxels(), chunk->UniformValue(), chunk->RawOrients(), {});
}

bool World::DeliverChunk(const IVec3 &coord, std::span<const uint8_t> blob, std::span<const BlockId> toLocal) {
	Chunk *chunk = GetChunkAt(coord);
	if (!m_config.remote || !chunk || chunk->state != ChunkState::Loading)
		return false; // déjà là, ou plus demandé
	LoadResult r;
	r.coord = coord;
	if (!WorldStorage::DecodeChunk(blob, r.data))
		return false;
	auto local = [&](BlockId id) { return id < toLocal.size() ? toLocal[id] : kAir; };
	r.data.fill = local(r.data.fill);
	if (r.data.voxels)
		for (size_t i = 0; i < size_t(kChunkVolume); ++i)
			r.data.voxels[i] = local(r.data.voxels[i]);
	r.data.entities.clear();
	r.fromDisk = true; // déjà complet : pas de générateur de plugin par-dessus
	m_loaded.Push(std::move(r));
	m_pendingLoads.fetch_sub(1);
	return true;
}

void World::ForgetChunk(const IVec3 &coord) {
	const ChunkKey key = MakeChunkKey(coord);
	if (Chunk *c = GetChunk(key); m_config.remote && c && c->state == ChunkState::Loading) {
		m_chunks.Erase(key);
		m_pendingLoads.fetch_sub(1);
	}
}

bool World::DecodeSaved(std::span<const uint8_t> blob, DecodedChunk &out) const {
	if (!WorldStorage::DecodeChunk(blob, out))
		return false;
	m_palette.ToRuntime(std::span(&out.fill, 1));
	if (out.voxels)
		m_palette.ToRuntime(std::span(out.voxels.get(), kChunkVolume));
	return true;
}

void World::RepairNumbering() {
	const std::vector<IVec3> saved = m_storage->SavedChunks();
	std::vector<std::string> late;
	for (const std::string &n : m_config.lateBlocks)
		if (m_blocks.Find(n) != kAir)
			late.push_back(n);
	if (saved.empty() || late.empty())
		return; // monde neuf, ou numérotation forcément actuelle
	BlockPalette legacy;
	legacy.Reset(m_blocks, late);
	// Copie de sûreté des régions : la réparation réécrit les chunks.
	std::error_code ec;
	const auto backup = m_config.directory / "regions.avant_reparation";
	if (!std::filesystem::exists(backup, ec))
		std::filesystem::copy(m_config.directory / "regions", backup, std::filesystem::copy_options::recursive, ec);
	if (ec) {
		core::log::Error("monde : copie de sûreté impossible ({}) ; numérotation non réparée", ec.message());
		return;
	}
	size_t repaired = 0;
	std::vector<BlockId> ground(kChunkVolume);
	for (const IVec3 &coord : saved) {
		const ChunkKey key = MakeChunkKey(coord);
		auto blob = m_storage->Regions().Load(key);
		DecodedChunk data;
		if (!blob || !WorldStorage::DecodeChunk(*blob, data))
			continue;
		std::vector<BlockId> ids(kChunkVolume, data.fill);
		if (data.voxels)
			std::copy_n(data.voxels.get(), kChunkVolume, ids.begin());
		std::vector<BlockId> moved = ids;
		legacy.ToRuntime(moved);
		// Le terrain se régénère à l'identique : la bonne numérotation est celle qui lui ressemble.
		m_terrain->Generate(coord, ground, nullptr);
		size_t asIs = 0, asLegacy = 0;
		for (size_t i = 0; i < kChunkVolume; ++i) {
			if (ground[i] == kAir)
				continue;
			asIs += ids[i] == ground[i] ? 1u : 0u;
			asLegacy += moved[i] == ground[i] ? 1u : 0u;
		}
		if (asLegacy <= asIs)
			continue;
		BlockId fill = data.fill;
		legacy.ToRuntime(std::span(&fill, 1));
		m_palette.ToWorld(moved);
		m_palette.ToWorld(std::span(&fill, 1));
		m_storage->Regions().Save(key, WorldStorage::EncodeChunk(data.voxels ? moved.data() : nullptr, fill, data.orients.get(), data.entities));
		++repaired;
	}
	m_storage->Regions().Flush();
	core::log::Info("monde : numérotation des blocs réparée dans {} chunk(s) sur {} (copie : {})", repaired, saved.size(), backup.string());
}

void World::RepairLiquids() {
	std::vector<IVec3> saved = m_storage->SavedChunks();
	if (saved.empty() || !m_config.terrain.script.empty()) { // monde neuf, ou terrain écrit par un générateur externe
		m_storage->SetMeta("liquids", "1");
		return;
	}
	// Colonne par colonne, de haut en bas : un liquide ne revient que sous le ciel ou sous un liquide.
	std::ranges::sort(saved, [](const IVec3 &a, const IVec3 &b) { return std::tie(a.x, a.z, b.y) < std::tie(b.x, b.z, a.y); });
	auto liquid = [this](BlockId id) { return id != kAir && m_blocks.Get(id).IsLiquid(); };
	std::vector<BlockId> ground(kChunkVolume), ids(kChunkVolume);
	std::array<bool, size_t(kChunkSize) * size_t(kChunkSize)> open{};
	std::vector<std::pair<ChunkKey, std::vector<uint8_t>>> writes;
	size_t cells = 0;
	for (size_t i = 0; i < saved.size(); ++i) {
		const IVec3 coord = saved[i];
		if (i == 0 || saved[i - 1] != IVec3{coord.x, coord.y + 1, coord.z}) {
			m_terrain->Generate(coord + IVec3{0, 1, 0}, ground, nullptr); // au-dessus : terrain d'origine
			for (size_t c = 0; c < open.size(); ++c)
				open[c] = ground[c] == kAir || liquid(ground[c]);
		}
		auto blob = m_storage->Regions().Load(MakeChunkKey(coord));
		DecodedChunk data;
		if (!blob || !DecodeSaved(*blob, data))
			continue;
		std::ranges::fill(ids, data.fill);
		if (data.voxels)
			std::copy_n(data.voxels.get(), kChunkVolume, ids.begin());
		m_terrain->Generate(coord, ground, nullptr);
		size_t restored = 0;
		for (int y = kChunkSize - 1; y >= 0; --y)
			for (int z = 0; z < kChunkSize; ++z)
				for (int x = 0; x < kChunkSize; ++x) {
					const auto v = static_cast<size_t>(VoxelIndex(x, y, z));
					bool &o = open[static_cast<size_t>(VoxelIndex(x, 0, z))];
					const bool flowing = liquid(ids[v]) && ids[v] == ground[v] && data.orients && data.orients[v] != 0;
					if (o && liquid(ground[v]) && (ids[v] == kAir || flowing)) {
						ids[v] = ground[v];
						if (data.orients)
							data.orients[v] = 0;
						++restored;
					}
					o = o && (ids[v] == kAir || liquid(ids[v]));
				}
		if (restored == 0)
			continue;
		cells += restored;
		m_palette.ToWorld(ids);
		writes.emplace_back(MakeChunkKey(coord), WorldStorage::EncodeChunk(ids.data(), kAir, data.orients.get(), data.entities));
	}
	if (!writes.empty()) {
		std::error_code ec;
		const auto backup = m_config.directory / "regions.avant_liquides";
		if (!std::filesystem::exists(backup, ec))
			std::filesystem::copy(m_config.directory / "regions", backup, std::filesystem::copy_options::recursive, ec);
		if (ec) {
			core::log::Error("monde : copie de sûreté impossible ({}) ; liquides non réparés", ec.message());
			return;
		}
		for (auto &[key, blob] : writes)
			m_storage->Regions().Save(key, std::move(blob));
		m_storage->Regions().Flush();
		core::log::Info("monde : {} case(s) de liquide rétablies dans {} chunk(s) (copie : {})", cells, writes.size(), backup.string());
	}
	m_storage->SetMeta("liquids", "1");
}

Chunk *World::GetChunk(ChunkKey key) noexcept {
	auto *p = m_chunks.Find(key);
	return p ? p->get() : nullptr;
}

Chunk *World::ReadyChunk(ChunkKey key) noexcept {
	Chunk *c = GetChunk(key);
	return (c && c->state == ChunkState::Ready) ? c : nullptr;
}

BlockId World::GetBlock(int x, int y, int z) const noexcept {
	const auto *p = m_chunks.Find(MakeChunkKey(ChunkOfVoxel(x, y, z)));
	if (!p || (*p)->state != ChunkState::Ready)
		return kAir;
	return (*p)->Get(x & kChunkMask, y & kChunkMask, z & kChunkMask);
}

uint8_t World::GetOrient(int x, int y, int z) const noexcept {
	const auto *p = m_chunks.Find(MakeChunkKey(ChunkOfVoxel(x, y, z)));
	if (!p || (*p)->state != ChunkState::Ready)
		return 0;
	return (*p)->GetOrient(x & kChunkMask, y & kChunkMask, z & kChunkMask);
}

bool World::IsLoaded(int x, int y, int z) const noexcept {
	const auto *p = m_chunks.Find(MakeChunkKey(ChunkOfVoxel(x, y, z)));
	return p && (*p)->state == ChunkState::Ready;
}

void World::SetHidden(const IVec3 &p, bool hidden) {
	const auto it = std::ranges::find(m_hidden, p);
	if ((it != m_hidden.end()) == hidden)
		return;
	if (hidden)
		m_hidden.push_back(p);
	else
		m_hidden.erase(it);
	MarkDirty(ChunkOfVoxel(p.x, p.y, p.z));
}

bool World::SetBlock(int x, int y, int z, BlockId id, uint8_t orient) {
	const IVec3 c = ChunkOfVoxel(x, y, z);
	Chunk *chunk = ReadyChunk(MakeChunkKey(c));
	if (!chunk)
		return false;
	const int lx = x & kChunkMask, ly = y & kChunkMask, lz = z & kChunkMask;
	const BlockId old = chunk->Get(lx, ly, lz);
	if (old == id && chunk->GetOrient(lx, ly, lz) == orient)
		return true;
	chunk->Set(lx, ly, lz, id, orient);
	MarkDirty(c);
	// Voxel en bordure : le voisin partage la face (et l'AO) → à remailler aussi.
	if (lx == 0) MarkDirty(c + IVec3{-1, 0, 0});
	if (lx == kChunkMask) MarkDirty(c + IVec3{1, 0, 0});
	if (ly == 0) MarkDirty(c + IVec3{0, -1, 0});
	if (ly == kChunkMask) MarkDirty(c + IVec3{0, 1, 0});
	if (lz == 0) MarkDirty(c + IVec3{0, 0, -1});
	if (lz == kChunkMask) MarkDirty(c + IVec3{0, 0, 1});
	// Lumière : les chunks à portée de la marge, et l'ombre portée vers le bas.
	if (m_meshContext) {
		const std::vector<uint8_t> &lc = m_meshContext->lightCost;
		if ((old < lc.size() ? lc[old] : 0) != (id < lc.size() ? lc[id] : 0)) {
			const IVec3 lo = ChunkOfVoxel(x - kLightPad, y - kLightPad, z - kLightPad), hi = ChunkOfVoxel(x + kLightPad, y + kLightPad, z + kLightPad);
			for (int cy = lo.y; cy <= hi.y; ++cy)
				for (int cz = lo.z; cz <= hi.z; ++cz)
					for (int cx = lo.x; cx <= hi.x; ++cx)
						MarkDirty({cx, cy, cz});
			auto opaque = [this](BlockId b) { return m_blocks.IsOpaque(b); };
			for (int cy = c.y - 1; cy >= c.y - m_config.verticalDistance * 2; --cy) {
				Chunk *below = GetChunkAt({c.x, cy, c.z});
				if (!below || below->state != ChunkState::Ready)
					break;
				below->meshDirty = true;
				if (!below->IsEmpty() && below->ColumnTops(opaque)[size_t(lz) * kChunkSize + size_t(lx)] >= 0)
					break; // l'ombre (ou le jour) s'arrête ici
			}
		}
	}
	if (onBlockChanged)
		onBlockChanged({x, y, z}, old, id);
	// Un changement peut faire tomber un bloc au-dessus ou couler un liquide voisin.
	if (!m_config.remote)
		ScheduleBlockPhysics({x, y, z});
	return true;
}

bool World::EditCells(const IVec3 &coord, std::span<const CellEdit> cells) {
	Chunk *chunk = ReadyChunk(MakeChunkKey(coord));
	if (!chunk)
		return false;
	if (cells.empty())
		return true;
	const bool modified = chunk->Modified();
	IVec3 lo{0, 0, 0}, hi{0, 0, 0}; // voisins dont la face commune change
	bool lightChanged = false;
	const std::vector<uint8_t> *cost = m_meshContext ? &m_meshContext->lightCost : nullptr;
	for (const CellEdit &c : cells) {
		const BlockId old = chunk->Get(c.x, c.y, c.z);
		if (old == c.id)
			continue;
		chunk->Set(c.x, c.y, c.z, c.id);
		if (cost && ((old < cost->size() ? (*cost)[old] : 0) != (c.id < cost->size() ? (*cost)[c.id] : 0)))
			lightChanged = true;
		const int p[3] = {c.x, c.y, c.z};
		for (int k = 0; k < 3; ++k) {
			if (p[k] == 0)
				lo[k] = -1;
			if (p[k] == kChunkMask)
				hi[k] = 1;
		}
	}
	chunk->SetModified(modified);
	// La lumière du ciel se diffuse sur `kLightPad` blocs : les chunks à cette portée sont remaillés aussi.
	const int pad = lightChanged ? kLightPad : 0;
	for (int dy = -pad; dy <= (lo.y || hi.y ? 1 : 0) + pad; ++dy)
		for (int dz = -pad; dz <= (lo.z || hi.z ? 1 : 0) + pad; ++dz)
			for (int dx = -pad; dx <= (lo.x || hi.x ? 1 : 0) + pad; ++dx) {
				const bool x = dx < 0 || dx > 0 || lo.x || hi.x, y = dy < 0 || dy > 0 || lo.y || hi.y, z = dz < 0 || dz > 0 || lo.z || hi.z;
				if (dx * dx + dy * dy + dz * dz > (pad + 1) * (pad + 1) + 2) // sphère un peu élargie
					continue;
				if (x || y || z || pad) // au cœur de la marge, seuls les axes modifiés comptent
					MarkDirty(coord + IVec3{dx, dy, dz});
			}
	return true;
}

size_t World::PlaceStructure(const Structure &st, int x, int y, int z, uint8_t orient) {
	size_t placed = 0;
	const int layerCount = int(st.layers.size());
	const int yaw = orient & 3;
	for (int ly = 0; ly < layerCount; ++ly) {
		const int cy = layerCount - 1 - ly; // les couches sont déclarées du haut vers le bas
		const auto &rows = st.layers[size_t(ly)];
		for (int rz = 0; rz < int(rows.size()); ++rz) {
			const std::string &row = rows[size_t(rz)];
			for (int cx = 0; cx < int(row.size()); ++cx) {
				const char ch = row[size_t(cx)];
				if (ch == ' ')
					continue;
				const auto it = st.palette.find(ch);
				if (it == st.palette.end())
					continue;
				const BlockId id = m_blocks.Find(it->second);
				if (id == kAir)
					continue;
				// Position dans la structure (avant rotation), relative à l'ancre.
				const int lx = cx - st.anchor[0], lz = rz - st.anchor[2];
				// Rotation globale (cap) autour de l'ancre, dans le plan XZ.
				int rx = lx, rzz = lz;
				switch (yaw) {
				case 1: rx = -lz; rzz = lx; break; // est
				case 2: rx = -lx; rzz = -lz; break; // sud
				case 3: rx = lz; rzz = -lx; break; // ouest
				default: break;
				}
				uint8_t o = 0;
				if (const auto oi = st.orient.find(ch); oi != st.orient.end())
					o = oi->second;
				else if (orient != 0)
					o = BlockOrient(yaw); // cap seul (haut inchangé)
				placed += SetBlock(x + rx, y + cy - st.anchor[1], z + rzz, id, o) ? size_t{1} : size_t{0};
			}
		}
	}
	return placed;
}

void World::MarkDirty(const IVec3 &coord) {
	if (Chunk *c = GetChunkAt(coord))
		c->meshDirty = true;
}

int World::SurfaceHeight(int x, int z) const {
	// Altitude théorique du terrain (O(1)), corrigée localement si le chunk est
	// chargé (terrain édité par le joueur). Avec un monde de millions de blocs de
	// profondeur, il ne faut pas balayer toute la colonne.
	const int base = m_terrain ? m_terrain->SurfaceHeight(x, z) : 64;
	for (int y = base + 64; y >= base - 64; --y)
		if (IsLoaded(x, y, z) && m_blocks.IsSolid(GetBlock(x, y, z)))
			return y;
	return base;
}

bool World::InRange(const IVec3 &c, int extra) const noexcept {
	const int r = m_config.viewDistance + extra;
	return std::ranges::any_of(m_centers, [&](const IVec3 &center) {
		const int dx = c.x - center.x, dz = c.z - center.z, dy = c.y - center.y;
		return dx * dx + dz * dz <= r * r && std::abs(dy) <= m_config.verticalDistance + extra;
	});
}

// ════════════════════════════════════════════════════════════════════════
// Streaming
// ════════════════════════════════════════════════════════════════════════
void World::Update(std::span<const math::FVector3> foci, float dt) {
	DIAG_ZONE("World::Update");
	++m_tick;
	m_centers.clear();
	for (const math::FVector3 &f : foci)
		if (const IVec3 c = ChunkOfPosition(f); std::ranges::find(m_centers, c) == m_centers.end())
			m_centers.push_back(c);
	IntegrateLoaded();
	if (!m_config.remote)
		TickBlocks(dt);
	RequestLoads();
	UnloadFar();
	ScheduleMeshes();
	IntegrateMeshes();
	DIAG_COUNTER("chunks.loaded", m_chunks.Size());
	DIAG_COUNTER("chunks.pendingLoads", m_pendingLoads.load());
	DIAG_COUNTER("entities", m_ecs.EntityCount());
}

void World::RequestLoads() {
	DIAG_ZONE("World::RequestLoads");
	if (m_centers != m_lastCenters) {
		// Liste des chunks souhaités, du plus proche au plus lointain (recalculée
		// seulement quand un joueur change de chunk).
		m_lastCenters = m_centers;
		m_wanted.clear();
		const int r = m_config.viewDistance, v = m_config.verticalDistance;
		for (const IVec3 &center : m_centers)
			for (int dy = -v; dy <= v; ++dy) {
				const int cy = center.y + dy;
				if (cy < kMinChunkY || cy > kMaxChunkY)
					continue;
				for (int dz = -r; dz <= r; ++dz)
					for (int dx = -r; dx <= r; ++dx)
						if (dx * dx + dz * dz <= r * r)
							m_wanted.push_back({center.x + dx, cy, center.z + dz});
			}
		auto d = [&](const IVec3 &p) {
			int best = INT32_MAX;
			for (const IVec3 &center : m_centers) {
				const int dx = p.x - center.x, dz = p.z - center.z, dy = p.y - center.y;
				best = std::min(best, dx * dx + dz * dz + dy * dy * 2); // privilégie la couche du joueur
			}
			return best;
		};
		std::ranges::sort(m_wanted, [&](const IVec3 &a, const IVec3 &b) {
			const int da = d(a), db = d(b);
			return da != db ? da < db : MakeChunkKey(a) < MakeChunkKey(b);
		});
		if (m_centers.size() > 1) // zones communes à plusieurs joueurs : une seule fois
			m_wanted.erase(std::unique(m_wanted.begin(), m_wanted.end()), m_wanted.end());
	}
	for (const IVec3 &coord : m_wanted) {
		if (m_pendingLoads.load(std::memory_order_relaxed) >= m_config.maxPendingLoads)
			break;
		const ChunkKey key = MakeChunkKey(coord);
		auto [slot, inserted] = m_chunks.TryEmplace(key);
		if (!inserted)
			continue;
		*slot = std::make_unique<Chunk>(coord);
		m_pendingLoads.fetch_add(1);
		if (m_config.remote) { // le serveur répondra (`DeliverChunk`)
			if (onRequestChunk)
				onRequestChunk(coord);
			continue;
		}
		// Requête asynchrone : clé de Morton → module sql (RegionStore) ou génération.
		m_pool.Submit(
			[this, coord, key, alive = m_alive] {
				DIAG_ZONE("World::LoadChunk");
				LoadResult res;
				res.coord = coord;
				if (alive->load()) {
					if (auto blob = m_storage->Regions().Load(key); blob && DecodeSaved(*blob, res.data)) {
						res.fromDisk = true;
					} else {
						res.data = {};
						res.data.voxels = std::make_unique_for_overwrite<BlockId[]>(kChunkVolume);
						m_terrain->Generate(coord, std::span<BlockId>(res.data.voxels.get(), kChunkVolume), &res.data.entities);
					}
				}
				m_loaded.Push(std::move(res));
				m_pendingLoads.fetch_sub(1);
			},
			jobs::Priority::High);
	}
}

void World::IntegrateLoaded() {
	DIAG_ZONE("World::IntegrateLoaded");
	m_loaded.Drain(m_loadScratch);
	for (LoadResult &r : m_loadScratch) {
		Chunk *chunk = GetChunkAt(r.coord);
		if (!chunk || chunk->state != ChunkState::Loading)
			continue;
		if (!r.fromDisk && r.data.voxels && m_generationHook) {
			DIAG_ZONE("World::GenerationHook");
			m_generationHook(r.coord, std::span<BlockId>(r.data.voxels.get(), kChunkVolume));
		}
		if (r.data.voxels)
			chunk->Adopt(std::move(r.data.voxels));
		else
			chunk->Fill(r.data.fill);
		if (r.data.orients)
			chunk->AdoptOrients(std::move(r.data.orients));
		chunk->SetModified(false);
		chunk->fromDisk = r.fromDisk;
		chunk->state = ChunkState::Ready;
		(r.fromDisk ? m_fromDisk : m_generated)++;
		// Les entités sauvegardées reprennent vie dans l'ECS.
		for (const EntityRecord &rec : r.data.entities) {
			const ecs::Entity e = InstantiateEntity(m_ecs, rec);
			RegisterEntity(e, *chunk);
		}
		// Eau restée au bord d'un trou (chunk déjà modifié) : elle recommence à couler.
		if (r.fromDisk && !m_config.remote && chunk->RawVoxels() && m_config.liquidFlow) {
			const BlockId *vox = chunk->RawVoxels();
			const IVec3 o = chunk->Origin();
			bool liquid = false;
			auto isLiquid = [&](BlockId b) { return b != kAir && m_blocks.MaterialOf(b) == Material::Liquid; };
			auto inside = [](const IVec3 &q) { return q.x >= 0 && q.y >= 0 && q.z >= 0 && q.x < kChunkSize && q.y < kChunkSize && q.z < kChunkSize; };
			for (int i = 0; i < kChunkVolume && !liquid; ++i)
				liquid = isLiquid(vox[i]);
			for (int y = 0; liquid && y < kChunkSize; ++y)
				for (int z = 0; z < kChunkSize; ++z)
					for (int x = 0; x < kChunkSize; ++x) {
						if (vox[size_t(VoxelIndex(x, y, z))] != kAir)
							continue;
						// Autour d'une case vide : les côtés et le dessus peuvent y couler.
						for (const IVec3 &d : {IVec3{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}}) {
							const IVec3 q{x + d.x, y + d.y, z + d.z};
							if (!inside(q))
								ScheduleLiquid(o + q, 4.f); // chunk voisin : le temps qu'il arrive
							else if (isLiquid(vox[size_t(VoxelIndex(q.x, q.y, q.z))]))
								ScheduleLiquid(o + q, 1.f);
						}
					}
		}
		chunk->meshDirty = true;
		for (int k = 0; k < 27; ++k)
			MarkDirty(r.coord + IVec3{k % 3 - 1, k / 9 - 1, (k / 3) % 3 - 1});
	}
	m_loadScratch.clear();
}

void World::UnloadFar() {
	DIAG_ZONE("World::UnloadFar");
	std::vector<ChunkKey> victims;
	for (auto &e : m_chunks) {
		Chunk &c = *e.value;
		if (c.state == ChunkState::Ready && !c.meshPending && !InRange(c.Coord(), 2))
			victims.push_back(e.key);
		if (static_cast<int>(victims.size()) >= m_config.maxUnloadPerFrame)
			break;
	}
	for (ChunkKey key : victims) {
		if (Chunk *c = GetChunk(key)) {
			UnloadChunk(*c);
			m_chunks.Erase(key);
			m_unloaded.push_back(key);
			++m_unloadedCount;
		}
	}
}

void World::UnloadChunk(Chunk &chunk) {
	DIAG_ZONE("World::UnloadChunk");
	std::vector<EntityRecord> records;
	records.reserve(chunk.entities.size());
	// La liste est détachée d'abord : le chunk disparaît, inutile d'en tenir les rangs à jour.
	const std::vector<ecs::Entity> ents = std::exchange(chunk.entities, {});
	for (ecs::Entity e : ents) {
		if (!m_ecs.IsAlive(e))
			continue;
		if (m_ecs.Has<Transient>(e)) { // non sauvegardée : sera réinscrite dans un chunk chargé
			if (GridCell *cell = m_ecs.Get<GridCell>(e))
				cell->slot = UINT32_MAX;
			continue;
		}
		records.push_back(CaptureEntity(m_ecs, e));
		UnregisterEntity(e);
		m_ecs.Despawn(e);
	}
	// Un chunk généré intact et sans entité est régénéré à l'identique : inutile de l'écrire.
	if (!m_config.remote && (chunk.Modified() || !records.empty() || chunk.fromDisk)) {
		m_storage->SaveChunk(chunk.Coord(), EncodeForSave(chunk, records), records, m_tick);
		++m_saved;
	}
}

int World::GeneratedSurface(int cx, int cz) {
	const auto [slot, inserted] = m_surfaces.TryEmplace((uint64_t(uint32_t(cx)) << 32) | uint32_t(cz));
	if (inserted) {
		*slot = INT32_MIN;
		for (const auto &[dx, dz] : {std::pair{0, 0}, {kChunkMask, 0}, {0, kChunkMask}, {kChunkMask, kChunkMask}})
			*slot = std::max(*slot, m_terrain->SurfaceHeight(cx * kChunkSize + dx, cz * kChunkSize + dz));
	}
	return *slot;
}

void World::SkyColumns(int x0, int z0, int size, int y, std::span<uint8_t> open) {
	std::ranges::fill(open, uint8_t{1});
	auto opaque = [this](BlockId b) { return m_blocks.IsOpaque(b); };
	const IVec3 first = ChunkOfVoxel(x0, y, z0), last = ChunkOfVoxel(x0 + size - 1, y, z0 + size - 1);
	for (int cz = first.z; cz <= last.z; ++cz)
		for (int cx = first.x; cx <= last.x; ++cx) {
			const int bx = cx * kChunkSize, bz = cz * kChunkSize;
			const int xs = std::max(x0, bx), xe = std::min(x0 + size, bx + kChunkSize);
			const int zs = std::max(z0, bz), ze = std::min(z0 + size, bz + kChunkSize);
			for (int cy = first.y; cy <= kMaxChunkY; ++cy) {
				Chunk *ch = GetChunkAt({cx, cy, cz});
				if (!ch || ch->state != ChunkState::Ready) {
					// Plus haut que ce qui est chargé : le relief du générateur décide.
					if (m_terrain && m_terrain->Settings().type != GeneratorType::Empty && GeneratedSurface(cx, cz) >= cy * kChunkSize)
						for (int z = zs; z < ze; ++z)
							std::fill_n(open.begin() + std::ptrdiff_t(size_t(z - z0) * size_t(size) + size_t(xs - x0)), xe - xs, uint8_t{0});
					break;
				}
				if (ch->IsEmpty())
					continue;
				const std::span<const int8_t> tops = ch->ColumnTops(opaque);
				// Dans le premier chunk, seuls comptent les blocs au-dessus de `y`.
				const int floor = cy == first.y ? y - cy * kChunkSize : 0;
				for (int z = zs; z < ze; ++z)
					for (int x = xs; x < xe; ++x)
						if (tops[size_t(z - bz) * kChunkSize + size_t(x - bx)] >= floor)
							open[size_t(z - z0) * size_t(size) + size_t(x - x0)] = 0;
			}
		}
}

bool World::NeighborsReady(const IVec3 &coord) noexcept {
	for (int k = 0; k < 27; ++k) { // les 26 voisins : la lumière vient aussi des coins
		const IVec3 nc = coord + IVec3{k % 3 - 1, k / 9 - 1, (k / 3) % 3 - 1};
		if (k == 13 || nc.y < kMinChunkY || nc.y > kMaxChunkY)
			continue;
		const Chunk *nb = GetChunkAt(nc);
		if (nb ? nb->state != ChunkState::Ready : InRange(nc, 0))
			return false;
	}
	return true;
}

bool World::Buried(const Chunk &chunk) noexcept {
	const auto solid = [this](const Chunk *c) {
		return c && c->state == ChunkState::Ready && c->IsUniform() && !c->HasOrients() && c->UniformValue() < m_meshContext->opaque.size() &&
			   m_meshContext->opaque[c->UniformValue()] && !m_meshContext->detail[c->UniformValue()];
	};
	return m_hidden.empty() && solid(&chunk) && std::ranges::all_of(kFaceNormals, [&](const IVec3 &n) { return solid(GetChunkAt(chunk.Coord() + n)); });
}

std::unique_ptr<MeshJob> World::TakeMeshJob() {
	if (m_meshJobs.empty())
		return std::make_unique<MeshJob>();
	std::unique_ptr<MeshJob> job = std::move(m_meshJobs.back());
	m_meshJobs.pop_back();
	return job;
}

void World::CaptureNeighborhood(const Chunk &chunk, MeshJob &job) {
	job.oriented = false;
	for (int k = 0; k < 27; ++k) {
		const IVec3 d{k % 3 - 1, k / 9 - 1, (k / 3) % 3 - 1};
		const Chunk *src = k == 13 ? &chunk : GetChunkAt(chunk.Coord() + d);
		if (src && src->state != ChunkState::Ready)
			src = nullptr;
		// Partie du voisin à moins de `pad` blocs du chunk, sur un axe.
		const auto lo = [](int side, int pad) { return side < 0 ? kChunkSize - pad : 0; };
		const auto hi = [](int side, int pad) { return side > 0 ? pad : kChunkSize; };
		const int x0 = lo(d.x, kLightPad), width = hi(d.x, kLightPad) - x0;
		for (int y = lo(d.y, kLightPad); y < hi(d.y, kLightPad); ++y)
			for (int z = lo(d.z, kLightPad); z < hi(d.z, kLightPad); ++z) {
				BlockId *to = job.blocks.data() + LightIndex(x0 + d.x * kChunkSize, y + d.y * kChunkSize, z + d.z * kChunkSize);
				if (src && src->RawVoxels())
					std::copy_n(src->RawVoxels() + VoxelIndex(x0, y, z), width, to);
				else
					std::fill_n(to, width, src ? src->UniformValue() : kAir);
			}
		if (!src || !src->HasOrients())
			continue;
		if (!job.oriented) // rare : la plupart des chunks n'ont pas d'orientation
			std::ranges::fill(job.orient, uint8_t{0});
		job.oriented = true;
		const int ox = lo(d.x, 1), count = hi(d.x, 1) - ox;
		for (int y = lo(d.y, 1); y < hi(d.y, 1); ++y)
			for (int z = lo(d.z, 1); z < hi(d.z, 1); ++z)
				std::copy_n(src->RawOrients() + VoxelIndex(ox, y, z), count,
							job.orient.data() + PaddedIndex(ox + d.x * kChunkSize, y + d.y * kChunkSize, z + d.z * kChunkSize));
	}
}

void World::ScheduleMeshes() {
	DIAG_ZONE("World::ScheduleMeshes");
	m_meshJobsDone.DrainAppend(m_meshJobs);
	if (!m_meshContext || m_centers.empty() || m_pendingMeshes.load(std::memory_order_relaxed) >= m_config.maxPendingMeshes)
		return;
	struct Candidate {
		Chunk *chunk;
		int dist;
	};
	std::vector<Candidate> candidates;
	for (auto &e : m_chunks) {
		Chunk &c = *e.value;
		if (c.state != ChunkState::Ready || !c.meshDirty || c.meshPending)
			continue;
		int best = INT32_MAX;
		for (const IVec3 &center : m_centers) {
			const IVec3 d = c.Coord() - center;
			best = std::min(best, d.x * d.x + d.y * d.y + d.z * d.z);
		}
		candidates.push_back({&c, best});
	}
	std::ranges::sort(candidates, {}, &Candidate::dist);
	// Le pool peut mailler aussi vite que ce fil copie : la limite en vol ne suffit pas à borner l'image.
	const auto deadline = std::chrono::steady_clock::now() + kMeshCaptureBudget;
	for (const Candidate &cand : candidates) {
		if (m_pendingMeshes.load(std::memory_order_relaxed) >= m_config.maxPendingMeshes || std::chrono::steady_clock::now() >= deadline)
			break;
		Chunk &c = *cand.chunk;
		if (!NeighborsReady(c.Coord()))
			continue;
		c.meshDirty = false;
		if (c.IsEmpty() || Buried(c)) { // rien à dessiner : maillage vide immédiat
			m_meshReady.push_back({c.Key(), c.Coord(), c.Version(), {}});
			continue;
		}
		std::unique_ptr<MeshJob> job = TakeMeshJob();
		CaptureNeighborhood(c, *job);
		const IVec3 origin = c.Origin();
		for (const IVec3 &h : m_hidden) { // blocs dessinés à part (porte en mouvement)
			const IVec3 l = h - origin;
			if (l.x >= -1 && l.x <= kChunkSize && l.y >= -1 && l.y <= kChunkSize && l.z >= -1 && l.z <= kChunkSize)
				job->blocks[LightIndex(l.x, l.y, l.z)] = kAir;
		}
		SkyColumns(origin.x - kLightPad, origin.z - kLightPad, kLightSize, origin.y + kChunkSize + kLightPad, job->open);
		c.meshPending = true;
		m_pendingMeshes.fetch_add(1);
		m_pool.Submit(
			[this, key = c.Key(), coord = c.Coord(), version = c.Version(), job = std::move(job), ctx = m_meshContext]() mutable {
				MeshResult r{key, coord, version, {}};
				MeshSnapshot(*job, *ctx, r.mesh);
				m_meshed.Push(std::move(r));
				m_meshJobsDone.Push(std::move(job));
				m_pendingMeshes.fetch_sub(1);
			},
			jobs::Priority::High); // comme les chargements : sinon rien ne s'affiche avant le dernier chunk
	}
}

void World::IntegrateMeshes() {
	std::vector<MeshResult> done;
	m_meshed.Drain(done);
	for (MeshResult &r : done) {
		Chunk *c = GetChunk(r.key);
		if (!c)
			continue; // déchargé entre-temps
		c->meshPending = false;
		m_meshReady.push_back(std::move(r));
	}
}

void World::DrainMeshes(std::vector<MeshResult> &out) {
	out.clear();
	std::swap(out, m_meshReady);
}

void World::DrainUnloaded(std::vector<ChunkKey> &out) {
	out.clear();
	std::swap(out, m_unloaded);
}

void World::RemeshAll() {
	for (auto &e : m_chunks)
		e.value->meshDirty = true;
}

void World::CloseAll() {
	m_hidden.clear();
	for (auto &e : m_chunks)
		if (e.value->state == ChunkState::Ready)
			UnloadChunk(*e.value);
	m_storage->SetMeta("tick", std::to_string(m_tick));
	(void)m_storage->Flush();
	m_chunks.Clear();
}

void World::SaveAll() {
	DIAG_ZONE("World::SaveAll");
	if (m_config.remote)
		return;
	for (auto &e : m_chunks) {
		Chunk &c = *e.value;
		if (c.state != ChunkState::Ready)
			continue;
		std::vector<EntityRecord> records;
		for (ecs::Entity ent : c.entities)
			if (m_ecs.IsAlive(ent) && !m_ecs.Has<Transient>(ent))
				records.push_back(CaptureEntity(m_ecs, ent));
		if (c.Modified() || !records.empty() || c.fromDisk) {
			m_storage->SaveChunk(c.Coord(), EncodeForSave(c, records), records, m_tick);
			c.SetModified(false);
			c.fromDisk = true;
			++m_saved;
		}
	}
	m_storage->SetMeta("tick", std::to_string(m_tick));
	m_storage->Flush();
}

// ════════════════════════════════════════════════════════════════════════
// Grille spatiale d'entités
// ════════════════════════════════════════════════════════════════════════
void World::RegisterEntity(ecs::Entity e, Chunk &chunk) {
	GridCell *cell = m_ecs.Get<GridCell>(e);
	if (!cell)
		cell = &m_ecs.Add(e, GridCell{});
	cell->chunk = chunk.Key();
	cell->slot = static_cast<uint32_t>(chunk.entities.size());
	chunk.entities.push_back(e);
}

void World::UnregisterEntity(ecs::Entity e) {
	GridCell *cell = m_ecs.Get<GridCell>(e);
	if (!cell || cell->slot == UINT32_MAX)
		return;
	if (Chunk *chunk = GetChunk(cell->chunk); chunk && cell->slot < chunk->entities.size() && chunk->entities[cell->slot] == e) {
		// Swap-remove O(1) : la dernière entité prend la place, son rang est corrigé.
		const ecs::Entity last = chunk->entities.back();
		chunk->entities[cell->slot] = last;
		chunk->entities.pop_back();
		if (last != e)
			if (GridCell *lc = m_ecs.Get<GridCell>(last))
				lc->slot = cell->slot;
	}
	cell->slot = UINT32_MAX;
}

ecs::Entity World::SpawnEntity(const EntityRecord &record) {
	const ecs::Entity e = InstantiateEntity(m_ecs, record);
	if (Chunk *c = ReadyChunk(ChunkKeyOfPosition(record.position)))
		RegisterEntity(e, *c);
	return e;
}

void World::DespawnEntity(ecs::Entity e) {
	if (!m_ecs.IsAlive(e))
		return;
	UnregisterEntity(e);
	m_ecs.Despawn(e);
}

void World::UpdateEntityGrid() {
	DIAG_ZONE("World::UpdateEntityGrid");
	struct Move {
		ecs::Entity e;
		ChunkKey to;
	};
	// 1) Détection parallèle des franchissements de frontière (lecture seule) :
	//    un tampon local par lot de lignes, aucun verrou partagé.
	struct Range {
		ecs::Archetype *arch;
		size_t first, last;
	};
	constexpr size_t kGrain = 8192;
	std::vector<Range> ranges;
	auto query = m_ecs.MakeQuery<const Transform, const GridCell>();
	for (ecs::Archetype *a : query.MatchedArchetypes())
		for (size_t f = 0; f < a->Size(); f += kGrain)
			ranges.push_back({a, f, std::min(a->Size(), f + kGrain)});
	std::vector<std::vector<Move>> perRange(ranges.size());
	jobs::ParallelFor(m_pool, 0, ranges.size(), 1, [&](size_t i) {
		const Range &r = ranges[i];
		const Transform *tr = r.arch->Data<Transform>();
		const GridCell *gc = r.arch->Data<GridCell>();
		const auto ents = r.arch->Entities();
		auto &out = perRange[i];
		for (size_t row = r.first; row < r.last; ++row) {
			const ChunkKey k = ChunkKeyOfPosition(tr[row].position);
			if (k != gc[row].chunk || gc[row].slot == UINT32_MAX)
				out.push_back({ents[row], k});
		}
	});
	std::vector<Move> list;
	for (auto &v : perRange)
		list.insert(list.end(), v.begin(), v.end());
	// 2) Application séquentielle : désinscription du chunk A, inscription dans B.
	size_t applied = 0;
	for (const Move &m : list) {
		Chunk *target = ReadyChunk(m.to);
		if (!target)
			continue; // chunk cible non chargé : l'entité reste rattachée à son chunk actuel
		UnregisterEntity(m.e);
		RegisterEntity(m.e, *target);
		++applied;
	}
	m_lastGridMoves = applied;
	DIAG_COUNTER("entities.gridMoves", applied);
}

size_t World::QueryEntities(const math::FVector3 &pos, float radius, std::vector<ecs::Entity> &out, std::string_view kind) {
	out.clear();
	const int chunks = std::max(0, static_cast<int>(std::ceil(radius / kChunkSize)));
	const float r2 = radius * radius;
	std::vector<std::pair<float, ecs::Entity>> hits;
	ForEachEntityNear(pos, chunks, [&](ecs::Entity e) {
		const Transform *t = m_ecs.Get<Transform>(e);
		if (!t)
			return;
		const float d2 = (t->position - pos).LengthSq();
		if (d2 > r2)
			return;
		if (!kind.empty()) {
			const Kind *k = m_ecs.Get<Kind>(e);
			if (!k || k->id != kind)
				return;
		}
		hits.emplace_back(d2, e);
	});
	std::ranges::sort(hits, {}, &std::pair<float, ecs::Entity>::first);
	for (auto &[d, e] : hits)
		out.push_back(e);
	return out.size();
}

void World::SimulateEntities(std::span<const math::FVector3> foci, float dt) {
	DIAG_ZONE("World::SimulateEntities");
	std::vector<IVec3> centers;
	for (const math::FVector3 &f : foci)
		centers.push_back(ChunkOfPosition(f));
	const int sim = m_config.simulationDistance;
	const int64_t tick = m_tick;
	// Errance : nouvelle direction de temps en temps (parallèle, écrit seulement l'entité courante).
	m_ecs.MakeQuery<Wander, Velocity, Transform>().Without<Transient>().ParEach([&](ecs::Entity e, Wander &w, Velocity &v, Transform &t) {
		w.timer -= dt;
		if (w.timer > 0.f)
			return;
		const float r = math::Hash01(static_cast<int32_t>(e.index), static_cast<int32_t>(tick), 0, w.seed);
		w.timer = 2.f + r * 4.f;
		if (r < 0.35f) {
			v.value.x = v.value.z = 0.f;
			return;
		}
		t.yaw = r * math::TAU * 3.f;
		v.value.x = std::sin(t.yaw) * w.speed;
		v.value.z = -std::cos(t.yaw) * w.speed;
	});
	// Intégration physique des entités des chunks simulés (lecture des voxels seulement).
	m_ecs.MakeQuery<Transform, Velocity, Body>().Without<Transient>().ParEach([&](Transform &t, Velocity &v, Body &b) {
		const IVec3 c = ChunkOfPosition(t.position);
		if (std::ranges::none_of(centers, [&](const IVec3 &center) {
				const int dx = c.x - center.x, dz = c.z - center.z;
				return dx * dx + dz * dz <= sim * sim && std::abs(c.y - center.y) <= sim;
			}))
			return;
		if (!IsLoaded(math::FastFloor(t.position.x), math::FastFloor(t.position.y), math::FastFloor(t.position.z)))
			return; // ne tombe pas dans un chunk absent
		// Flottabilité : dans un liquide, l'entité remonte doucement vers la surface.
		const int lx = math::FastFloor(t.position.x), ly = math::FastFloor(t.position.y), lz = math::FastFloor(t.position.z);
		const bool inLiquid = IsLoaded(lx, ly, lz) && m_blocks.Get(GetBlock(lx, ly, lz)).IsLiquid();
		if (inLiquid)
			v.value.y = std::min(std::max(v.value.y, 0.f) + 18.f * dt, 3.5f);
		else if (b.gravity != 0.f)
			v.value.y = std::clamp(v.value.y - 24.f * b.gravity * dt, -50.f, 50.f);
		if (b.friction > 0.f && b.onGround) {
			// Un bloc glissant (glace) réduit le freinage des créatures.
			float friction = b.friction;
			const int bx = math::FastFloor(t.position.x), by = math::FastFloor(t.position.y - b.halfExtents.y - 0.12f), bz = math::FastFloor(t.position.z);
			if (IsLoaded(bx, by, bz))
				friction *= 1.f - 0.92f * m_blocks.Get(GetBlock(bx, by, bz)).surfaceSlipperiness;
			const float keep = std::exp(-std::max(0.f, friction) * dt);
			v.value.x *= keep;
			v.value.z *= keep;
			if (std::fabs(v.value.x) + std::fabs(v.value.z) < 0.02f)
				v.value.x = v.value.z = 0.f;
		}
		const math::FVector3 wanted = v.value;
		MoveBody(t.position, v.value, b, dt);
		// Bloquée contre une marche d'un bloc : saut automatique (assez haut pour franchir 1 bloc).
		if (b.jumpSpeed > 0.f && b.onGround && ((wanted.x != 0.f && v.value.x == 0.f) || (wanted.z != 0.f && v.value.z == 0.f))) {
			v.value = {wanted.x, b.jumpSpeed, wanted.z};
		}
	});
}

// ════════════════════════════════════════════════════════════════════════
// Physique des blocs : chute (sable/gravier) et écoulement des liquides
// ════════════════════════════════════════════════════════════════════════
bool World::Replaceable(BlockId id) const noexcept {
	if (id == kAir)
		return true;
	const BlockDef &d = m_blocks.Get(id);
	return d.material == Material::Liquid || d.cross || !d.solid;
}

namespace {
/// Clé de hachage d'une position (file de simulation des blocs).
uint64_t PosHash(int x, int y, int z) noexcept {
	uint64_t h = 0x9e3779b97f4a7c15ULL;
	auto mix = [&](int v) { h ^= uint64_t(uint32_t(v)) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); };
	mix(x);
	mix(y);
	mix(z);
	return h;
}
} // namespace

void World::ScheduleBlockPhysics(const IVec3 &pos) {
	static constexpr IVec3 kAround[7] = {{0, 0, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
	for (const IVec3 &d : kAround) {
		const IVec3 p = pos + d;
		if (IsLoaded(p.x, p.y, p.z))
			m_blockPhysics.push_back(p);
	}
}

// Niveau d'un liquide, rangé dans l'octet d'orientation du bloc (donc enregistré) :
//   0 source · 1..15 courant, de plus en plus faible · 16 chute (colonne qui tombe)
namespace {
constexpr uint8_t kSourceLevel = 0, kFallLevel = 16;
constexpr IVec3 kSides[4] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
} // namespace

void World::ScheduleLiquid(const IVec3 &p, float seconds) {
	const uint64_t key = PosHash(p.x, p.y, p.z);
	if (m_liquidDue.Find(key))
		return; // déjà prévu
	m_liquidDue.InsertOrAssign(key, uint8_t{1});
	m_liquidQueue.push_back({m_liquidClock + double(seconds), p});
	std::ranges::push_heap(m_liquidQueue, [](const LiquidTick &x, const LiquidTick &y) { return x.due > y.due; });
}

void World::UpdateLiquid(const IVec3 &p, const BlockDef &def) {
	const BlockId me = GetBlock(p.x, p.y, p.z);
	const uint8_t range = std::min<uint8_t>(def.liquidRange, 15);
	uint8_t level = GetOrient(p.x, p.y, p.z);
	auto at = [&](const IVec3 &q) { return GetBlock(q.x, q.y, q.z); };
	auto levelOf = [&](const IVec3 &q) { return GetOrient(q.x, q.y, q.z); };
	const IVec3 below{p.x, p.y - 1, p.z}, above{p.x, p.y + 1, p.z};
	// Tout doit être chargé autour : sinon l'eau attendrait un sol qui n'est pas encore là.
	if (!IsLoaded(below.x, below.y, below.z))
		return;
	for (const IVec3 &d : kSides)
		if (!IsLoaded(p.x + d.x, p.y, p.z + d.z))
			return;

	// 1) Réaction au contact (lave + eau → obsidienne, pierre…).
	for (const IVec3 &q : {below, above, p + kSides[0], p + kSides[1], p + kSides[2], p + kSides[3]})
		for (const auto &mix : def.liquidMix)
			if (const BlockId with = m_blocks.Find(mix.with); with != kAir && at(q) == with) {
				const std::string &name = level == kSourceLevel || mix.flowing.empty() ? mix.source : mix.flowing;
				if (const BlockId result = m_blocks.Find(name); result != kAir) {
					SetBlock(p.x, p.y, p.z, result);
					return;
				}
			}

	// 2) Un courant vit de ce qui l'alimente : le dessus (chute), ou un voisin plus fort.
	if (level != kSourceLevel) {
		int best = 99, sources = 0;
		if (at(above) == me)
			best = kFallLevel;
		for (const IVec3 &d : kSides) {
			const IVec3 q = p + d;
			if (at(q) != me)
				continue;
			const uint8_t l = levelOf(q);
			sources += l == kSourceLevel ? 1 : 0;
			if (best == kFallLevel)
				continue;
			// Un courant qui tombe ne nourrit pas ses côtés.
			const IVec3 under{q.x, q.y - 1, q.z};
			const bool supported = l == kSourceLevel || (at(under) != me && !Replaceable(at(under)));
			if (supported)
				best = std::min(best, int(l == kFallLevel ? 0 : l) + 1);
		}
		const BlockId floorId = at(below);
		const bool calm = (floorId == me && levelOf(below) == kSourceLevel) || (floorId != me && !Replaceable(floorId));
		uint8_t next = best == kFallLevel ? kFallLevel : best <= range ? uint8_t(best) : uint8_t(255);
		if (def.renewable && sources >= 2 && calm)
			next = kSourceLevel; // deux sources voisines : l'eau se renouvelle
		if (next == 255) {
			SetBlock(p.x, p.y, p.z, kAir); // plus rien ne l'alimente
			return;
		}
		if (next != level) {
			SetBlock(p.x, p.y, p.z, me, next);
			level = next;
		}
	}

	// 3) Vers le bas d'abord. La cellule ne se vide pas : elle alimente ce qui est dessous.
	const BlockId down = at(below);
	if (down == me) {
		if (levelOf(below) != kSourceLevel && levelOf(below) != kFallLevel)
			SetBlock(below.x, below.y, below.z, me, kFallLevel);
		if (level != kSourceLevel)
			return; // colonne : pas d'étalement
	} else if (!m_blocks.Get(down).IsLiquid() && Replaceable(down)) {
		SetBlock(below.x, below.y, below.z, me, kFallLevel);
		return;
	} else if (m_blocks.Get(down).IsLiquid()) {
		ScheduleLiquid(below, 0.05f); // autre liquide : la réaction se décide chez lui
	}

	// 4) Puis sur les côtés, en s'affaiblissant.
	const int next = (level == kFallLevel ? 0 : int(level)) + 1;
	if (next > int(range))
		return;
	for (const IVec3 &d : kSides) {
		const IVec3 q = p + d;
		const BlockId other = at(q);
		if (other == me) {
			const uint8_t l = levelOf(q);
			if (l != kSourceLevel && l != kFallLevel && int(l) > next)
				SetBlock(q.x, q.y, q.z, me, uint8_t(next));
		} else if (!m_blocks.Get(other).IsLiquid() && Replaceable(other)) {
			SetBlock(q.x, q.y, q.z, me, uint8_t(next));
		}
	}
}

void World::TickBlocks(float dt) {
	constexpr size_t kBudget = 512;
	size_t processed = 0;
	// 1) File d'événements (SetBlock) : détecte les blocs qui se mettent à tomber
	//    et déclenche l'écoulement des liquides.
	while (m_blockPhysicsHead < m_blockPhysics.size() && processed < kBudget) {
		const IVec3 p = m_blockPhysics[m_blockPhysicsHead++];
		++processed;
		if (!IsLoaded(p.x, p.y, p.z))
			continue;
		const BlockId id = GetBlock(p.x, p.y, p.z);
		if (id == kAir)
			continue;
		const BlockDef &def = m_blocks.Get(id);
		if (def.falling && m_config.fallingBlocks) {
			// Démarre une chute si la case du dessous est libre et qu'on n'est pas déjà en vol.
			const IVec3 below{p.x, p.y - 1, p.z};
			const uint64_t key = PosHash(p.x, p.y, p.z);
			if (IsLoaded(below.x, below.y, below.z) && Replaceable(GetBlock(below.x, below.y, below.z)) && !m_falling.Contains(key)) {
				m_falling.InsertOrAssign(key, FallState{});
				m_fallingActive.push_back(p);
			}
		} else if (def.IsLiquid() && m_config.liquidFlow) {
			ScheduleLiquid(p, def.liquidTick); // viscosité : la lave réagit plus tard que l'eau
		}
	}
	// Liquides arrivés à échéance (budget par image : une grande coulée s'étale dans le temps).
	m_liquidClock += double(dt);
	const auto later = [](const LiquidTick &x, const LiquidTick &y) { return x.due > y.due; };
	for (size_t n = 0; n < kBudget && !m_liquidQueue.empty() && m_liquidQueue.front().due <= m_liquidClock; ++n) {
		std::ranges::pop_heap(m_liquidQueue, later);
		const IVec3 p = m_liquidQueue.back().pos;
		m_liquidQueue.pop_back();
		m_liquidDue.Erase(PosHash(p.x, p.y, p.z));
		if (!IsLoaded(p.x, p.y, p.z))
			continue;
		const BlockDef def = m_blocks.Get(GetBlock(p.x, p.y, p.z));
		if (def.IsLiquid() && def.liquidRange > 0)
			UpdateLiquid(p, def);
	}
	// 2) Gravité : avance les blocs en chute libre (progressive, accélérée).
	AdvanceFalling(dt);
	// Compacte périodiquement la file (évite une croissance sans fin).
	if (m_blockPhysicsHead > 8192 && m_blockPhysicsHead * 2 > m_blockPhysics.size()) {
		m_blockPhysics.erase(m_blockPhysics.begin(), m_blockPhysics.begin() + std::ptrdiff_t(m_blockPhysicsHead));
		m_blockPhysicsHead = 0;
	}
}

void World::AdvanceFalling(float dt) {
	constexpr float kGravity = 9.81f;	  // 1 bloc = 1 m³ : accélération en m/s²
	constexpr float kFallTerminal = 40.f; // vitesse limite de chute (m/s)
	for (size_t i = 0; i < m_fallingActive.size();) {
		const IVec3 p = m_fallingActive[i];
		const uint64_t key = PosHash(p.x, p.y, p.z);
		FallState *state = m_falling.Find(key);
		const BlockId id = GetBlock(p.x, p.y, p.z);
		if (!state || id == kAir || !m_blocks.Get(id).falling) { // bloc retiré / changé
			if (state)
				m_falling.Erase(key);
			m_fallingActive[i] = m_fallingActive.back();
			m_fallingActive.pop_back();
			continue;
		}
		FallState st = *state;
		const IVec3 below{p.x, p.y - 1, p.z};
		const bool canFall = IsLoaded(below.x, below.y, below.z) && Replaceable(GetBlock(below.x, below.y, below.z));
		if (!canFall) { // atterri sur un support
			m_falling.Erase(key);
			ScheduleBlockPhysics(p); // les blocs au-dessus peuvent à leur tour tomber
			m_fallingActive[i] = m_fallingActive.back();
			m_fallingActive.pop_back();
			continue;
		}
		st.speed = std::min(st.speed + kGravity * dt, kFallTerminal);
		st.progress += st.speed * dt;
		if (st.progress < 1.0f) { // pas encore franchi un mètre : on reste en vol
			*state = st;
			++i;
			continue;
		}
		// Une cellule de chute : report du surplus dans la cellule suivante.
		st.progress -= 1.0f;
		SetBlock(below.x, below.y, below.z, id);
		SetBlock(p.x, p.y, p.z, kAir);
		m_falling.Erase(key);
		m_falling.InsertOrAssign(PosHash(below.x, below.y, below.z), st);
		m_fallingActive[i] = below;
		++i;
	}
}

std::vector<IVec3> World::Explode(const math::FVector3 &center, float power, float damage, bool destroyBlocks) {
	const int cx = math::FastFloor(center.x), cy = math::FastFloor(center.y), cz = math::FastFloor(center.z);
	const float radiusSq = power * power;
	std::vector<IVec3> chained;
	// Directions quasi-uniformes (sphère de Fibonacci) des rayons de souffle.
	static const std::vector<math::FVector3> kRays = [] {
		constexpr int kN = 512;
		std::vector<math::FVector3> r;
		r.reserve(kN);
		for (int i = 0; i < kN; ++i) {
			const float y = 1.f - 2.f * (float(i) + 0.5f) / float(kN);
			const float rad = std::sqrt(std::max(0.f, 1.f - y * y));
			const float phi = math::TAU * float(i) * 0.6180339887f; // angle d'or
			r.push_back({rad * std::cos(phi), y, rad * std::sin(phi)});
		}
		return r;
	}();
	core::RobinMap<uint64_t, bool> destroyed;
	for (size_t i = 0; i < kRays.size(); ++i) {
		const math::FVector3 dir = kRays[i];
		// Intensité initiale déterministe (0,7..1,3 × puissance), comme Minecraft.
		float intensity = power * (0.7f + 0.6f * math::Hash01(int32_t(i), cx, cy, uint64_t(cz)));
		math::FVector3 pos = center;
		while (intensity > 0.f) {
			pos += dir * 0.3f;
			intensity -= 0.225f; // atténuation de l'air (0,75 × 0,3)
			if ((pos - center).LengthSq() > radiusSq)
				break;
			const int x = math::FastFloor(pos.x), y = math::FastFloor(pos.y), z = math::FastFloor(pos.z);
			if (!IsLoaded(x, y, z))
				break;
			const BlockId id = GetBlock(x, y, z);
			if (id == kAir)
				continue;
			const BlockDef &d = m_blocks.Get(id);
			if (!d.IsLiquid())
				intensity -= (d.blastResistance / 5.f + 0.3f) * 0.3f;
			if (intensity <= 0.f)
				break;
			if (!destroyBlocks)
				continue;
			const uint64_t k = PosHash(x, y, z);
			if (destroyed.Find(k))
				continue;
			destroyed.InsertOrAssign(k, true);
			SetBlock(x, y, z, kAir);
			if (d.explosionRadius > 0.f && (x != cx || y != cy || z != cz))
				chained.push_back({x, y, z});
		}
	}
	// Dégâts et recul des entités (retombée linéaire avec la distance).
	const float reach = power * 2.f;
	std::vector<ecs::Entity> near;
	QueryEntities(center, reach, near);
	for (const ecs::Entity e : near) {
		auto *t = m_ecs.Get<voxel::Transform>(e);
		if (!t)
			continue;
		const float dist = (t->position - center).Length();
		const float exposure = 1.f - std::clamp(dist / reach, 0.f, 1.f);
		if (exposure <= 0.f)
			continue;
		if (auto *h = m_ecs.Get<voxel::Health>(e))
			h->current = std::max(0.f, h->current - damage * exposure);
		if (auto *v = m_ecs.Get<voxel::Velocity>(e)) {
			math::FVector3 dir = t->position - center;
			dir.y += 0.3f; // léger soulèvement
			if (dir.LengthSq() < 1e-4f)
				dir = {0.f, 1.f, 0.f};
			v->value += dir.Normalized() * (power * 1.6f * exposure + 0.5f);
		}
	}
	return chained;
}

// ════════════════════════════════════════════════════════════════════════
// Physique
// ════════════════════════════════════════════════════════════════════════
bool World::BoxIntersectsSolid(const math::FAABB &box) const {
	float contact = 0;
	return Collide(box, -1, 0.f, contact);
}

bool World::PointInSolid(const math::FVector3 &p) const {
	const int x = math::FastFloor(p.x), y = math::FastFloor(p.y), z = math::FastFloor(p.z);
	const BlockId id = GetBlock(x, y, z);
	if (!m_blocks.IsSolid(id))
		return false;
	const std::vector<SolidBox> &col = m_blocks.Get(id).collision;
	if (col.empty())
		return true; // cube plein
	const math::FVector3 c{float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f};
	const uint8_t orient = GetOrient(x, y, z);
	for (const SolidBox &local : col)
		if (local.Rotated(orient).Contains(p - c))
			return true;
	return false;
}

bool World::Collide(const math::FAABB &box, int axis, float dir, float &contact, const math::FAABB *from, bool *sloped) const {
	const int x0 = math::FastFloor(box.min.x), x1 = math::FastFloor(box.max.x - 1e-4f);
	const int y0 = math::FastFloor(box.min.y), y1 = math::FastFloor(box.max.y - 1e-4f);
	const int z0 = math::FastFloor(box.min.z), z1 = math::FastFloor(box.max.z - 1e-4f);
	bool hit = false;
	contact = dir > 0 ? 1e30f : -1e30f;
	auto test = [&](const SolidBox &shape) {
		if (!shape.Overlaps(box))
			return;
		hit = true;
		if (axis < 0)
			return;
		const SolidBox::Contact face = shape.Face(box, axis, dir);
		const float nearer = dir > 0 ? contact - face.at : face.at - contact; // > 0 : rencontrée avant les autres
		if (nearer > -1e-4f && sloped)
			*sloped = face.sloped || (nearer < 1e-4f && *sloped);
		if (nearer > 0.f)
			contact = face.at;
	};
	// Forme partielle déjà traversée au départ (porte fermée sur le joueur) : elle ne retient pas, on
	// peut en sortir.
	auto inside = [&](const SolidBox &shape) {
		constexpr float kDeep = 0.02f;
		return from && shape.Overlaps({from->min + math::FVector3(kDeep), from->max - math::FVector3(kDeep)});
	};
	// Une rangée de plus en Y : les boîtes d'un bloc peuvent déborder (barrière haute de
	// 1,5 bloc, étagère accrochée sous le bloc).
	for (int y = y0 - 1; y <= y1 + 1; ++y)
		for (int z = z0; z <= z1; ++z)
			for (int x = x0; x <= x1; ++x) {
				const BlockId id = GetBlock(x, y, z);
				if (!m_blocks.IsSolid(id))
					continue;
				const std::vector<SolidBox> &col = m_blocks.Get(id).collision;
				const math::FVector3 c{float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f};
				if (col.empty()) {
					if (y >= y0 && y <= y1)
						test({c - math::FVector3(0.5f), c + math::FVector3(0.5f)});
				} else {
					const uint8_t orient = GetOrient(x, y, z);
					for (const SolidBox &local : col)
						if (const SolidBox shape = local.Rotated(orient).Moved(c); !inside(shape))
							test(shape);
				}
				if (hit && axis < 0)
					return true;
			}
	for (const SolidBox &o : obstacles)
		test(o);
	return hit;
}

std::optional<float> World::GroundHeight(const math::FVector3 &p, float reach) const {
	constexpr float kThin = 1e-3f;
	float top = 0.f;
	if (!Collide({{p.x - kThin, p.y - reach, p.z - kThin}, {p.x + kThin, p.y, p.z + kThin}}, 1, -1.f, top))
		return std::nullopt;
	return top;
}

void World::MoveBody(math::FVector3 &position, math::FVector3 &velocity, Body &body, float dt) const {
	if (!body.collide) {
		position += velocity * dt;
		return;
	}
	bool grounded = body.onGround; // sol au pas précédent : le corps suit une pente qui descend
	body.onGround = false;
	const math::FVector3 delta = velocity * dt;
	// Sous-pas : jamais plus de 0,45 bloc par axe (pas de tunnel à travers un mur).
	const float maxStep = std::max({std::fabs(delta.x), std::fabs(delta.y), std::fabs(delta.z)});
	const int steps = std::max(1, static_cast<int>(std::ceil(maxStep / 0.45f)));
	const math::FVector3 stepDelta = delta / static_cast<float>(steps);
	auto blocked = [&](const math::FVector3 &p) {
		const math::FAABB box{p - body.halfExtents, p + body.halfExtents};
		float ignored = 0.f;
		return Collide(box, -1, 0.f, ignored, nullptr);
	};
	// Franchissement automatique d'une marche (bloc de 1, escalier, bord de berge en nage) :
	// monte de `stepHeight`, avance, puis se repose sur le premier appui rencontré.
	auto stepUp = [&](int axis, float d) -> bool {
		if (body.stepHeight <= 0.f || body.gravity < 0.f || !(body.onGround || body.gravity == 0.f))
			return false;
		const float rise = body.stepHeight;
		math::FVector3 raised = position;
		raised.y += rise;
		if (blocked(raised))
			return false;
		math::FVector3 target = raised;
		target[axis] += d;
		if (blocked(target))
			return false;
		float contact = 0.f;
		for (float h = 0.f; h <= rise + 0.06f; h += 0.025f) {
			math::FVector3 probe = target;
			probe.y = target.y - h;
			const math::FAABB pbox{probe - body.halfExtents, probe + body.halfExtents};
			if (!Collide(pbox, 1, -1.f, contact, nullptr))
				continue;
			const float snapped = contact + body.halfExtents.y + 1e-3f;
			if (snapped > position.y + rise + 0.02f || snapped < position.y - 0.02f)
				return false;
			position = {target.x, snapped, target.z};
			body.onGround = true;
			return true;
		}
		return false;
	};
	// Pente praticable : jusqu'à 2 de haut pour 1 de long (63°).
	constexpr float kSteepest = 2.f;
	auto slopeUp = [&](const math::FVector3 &next, float d) -> bool {
		if (body.gravity < 0.f)
			return false;
		const math::FAABB box{next - body.halfExtents, next + body.halfExtents};
		float top = 0.f;
		bool sloped = false;
		if (!Collide(box, 1, -1.f, top, nullptr, &sloped) || !sloped)
			return false;
		const float y = top + body.halfExtents.y + 1e-3f;
		if (y - position.y > std::fabs(d) * kSteepest + 5e-3f || blocked({next.x, y, next.z}))
			return false;
		position = {next.x, std::max(y, position.y), next.z};
		body.onGround = true;
		return true;
	};
	auto slopeDown = [&](const math::FVector3 &start, float moved) {
		math::FVector3 low = position;
		low.y -= moved * kSteepest + 0.02f;
		float top = 0.f;
		bool sloped = false;
		if (!Collide({low - body.halfExtents, low + body.halfExtents}, 1, -1.f, top, nullptr, &sloped))
			return;
		if (!sloped) { // sol plat : le pied d'une pente que le corps vient de quitter, pas une marche
			const math::FVector3 below = start - math::FVector3{0.f, 0.02f, 0.f};
			float before = 0.f;
			if (!Collide({below - body.halfExtents, below + body.halfExtents}, 1, -1.f, before, nullptr, &sloped) || !sloped)
				return;
		}
		const float y = top + body.halfExtents.y + 1e-3f;
		if (y > position.y + 1e-3f)
			return;
		position.y = y;
		velocity.y = 0.f;
		body.onGround = true;
	};
	for (int s = 0; s < steps; ++s) {
		const math::FVector3 start = position;
		for (const int a : {1, 0, 2}) { // Y d'abord : appui stable au sol
			const float d = stepDelta[a];
			if (d == 0.f)
				continue;
			math::FVector3 next = position;
			next[a] += d;
			const math::FAABB box{next - body.halfExtents, next + body.halfExtents};
			float contact = 0;
			const math::FAABB from{position - body.halfExtents, position + body.halfExtents};
			if (!Collide(box, a, d, contact, &from)) {
				position = next;
				continue;
			}
			if (a != 1 && (slopeUp(next, d) || stepUp(a, d))) // pente montée, marche franchie sans sauter
				continue;
			// Contact : se coller à la face de la boîte touchée (cube plein ou forme du bloc).
			const float snapped = d > 0.f ? contact - body.halfExtents[a] - 1e-3f : contact + body.halfExtents[a] + 1e-3f;
			// Jamais en arrière (déjà en contact) ni au-delà du pas demandé.
			position[a] = d > 0.f ? std::clamp(snapped, position[a], next[a]) : std::clamp(snapped, next[a], position[a]);
			if (a == 1 && (body.gravity < 0.f ? d > 0.f : d < 0.f)) // sol, ou plafond si la gravité est inversée
				body.onGround = true;
			velocity[a] = 0.f;
		}
		grounded = grounded || body.onGround;
		if (const float moved = std::hypot(position.x - start.x, position.z - start.z); grounded && moved > 0.f && body.gravity > 0.f && velocity.y <= 0.f)
			slopeDown(start, moved);
	}
}

std::optional<RayHit> World::Raycast(const math::FVector3 &origin, const math::FVector3 &dirIn, float maxDistance) const {
	const math::FVector3 dir = dirIn.Normalized();
	IVec3 p = math::FloorToInt(origin);
	const IVec3 step{dir.x > 0 ? 1 : -1, dir.y > 0 ? 1 : -1, dir.z > 0 ? 1 : -1};
	auto inv = [](float v) { return std::fabs(v) < 1e-9f ? 1e30f : std::fabs(1.f / v); };
	const math::FVector3 tDelta{inv(dir.x), inv(dir.y), inv(dir.z)};
	auto first = [&](float o, int cell, float dcomp) {
		const float boundary = dcomp > 0 ? static_cast<float>(cell + 1) - o : o - static_cast<float>(cell);
		return boundary * inv(dcomp);
	};
	math::FVector3 tMax{first(origin.x, p.x, dir.x), first(origin.y, p.y, dir.y), first(origin.z, p.z, dir.z)};
	IVec3 normal{};
	float t = 0.f;
	std::optional<RayHit> best; // forme touchée la plus proche
	// Formes en boîtes (porte, dalle, volet) : on ne touche que la matière, pas toute la cellule.
	auto testShape = [&](const IVec3 &cell, BlockId id, const SolidBox &shape) {
		const auto hit = shape.Rotated(GetOrient(cell.x, cell.y, cell.z)).Raycast(origin - (cell.ToFloat() + math::FVector3(0.5f)), dir);
		if (hit && !(best && best->distance <= hit->distance))
			best = RayHit{cell, hit->normal, id, hit->distance};
	};
	auto testBoxes = [&](const IVec3 &cell, BlockId id, const std::vector<BlockBox> &boxes) {
		for (const BlockBox &b : boxes)
			testShape(cell, id, {{b[0], b[1], b[2]}, {b[3], b[4], b[5]}});
	};
	while (t <= maxDistance) {
		const BlockId b = GetBlock(p.x, p.y, p.z);
		if (b != kAir && m_blocks.MaterialOf(b) != Material::Liquid) {
			const BlockDef &def = m_blocks.Get(b);
			const bool connected = std::ranges::any_of(def.connect.faces, [](const std::vector<BlockBox> &f) { return !f.empty(); });
			if (def.slanted) // pente : on vise sa surface
				for (const SolidBox &shape : def.collision)
					testShape(p, b, shape);
			else if (!def.boxes.empty() && def.mesh.empty() && !connected)
				testBoxes(p, b, def.boxes);
			else if (!best || best->distance > t)
				return RayHit{p, normal, b, t};
		}
		for (const IVec3 &n : kFaceNormals) { // formes voisines qui débordent ici (volet ouvert)
			const IVec3 q = p + n;
			if (const BlockId id = GetBlock(q.x, q.y, q.z); id != kAir && m_blocks.Get(id).overhang && m_blocks.Get(id).mesh.empty())
				testBoxes(q, id, m_blocks.Get(id).boxes);
		}
		const float leave = std::min({tMax.x, tMax.y, tMax.z});
		if (best && best->distance <= leave)
			break;
		t = leave;
		if (tMax.x < tMax.y && tMax.x < tMax.z) {
			p.x += step.x;
			tMax.x += tDelta.x;
			normal = {-step.x, 0, 0};
		} else if (tMax.y < tMax.z) {
			p.y += step.y;
			tMax.y += tDelta.y;
			normal = {0, -step.y, 0};
		} else {
			p.z += step.z;
			tMax.z += tDelta.z;
			normal = {0, 0, -step.z};
		}
	}
	return best && best->distance <= maxDistance ? best : std::nullopt;
}

WorldStats World::Stats() const {
	WorldStats s;
	s.loadedChunks = m_chunks.Size();
	for (const auto &e : m_chunks) {
		s.memoryBytes += e.value->MemoryBytes();
		s.materializedChunks += !e.value->IsUniform();
	}
	s.pendingLoads = static_cast<size_t>(m_pendingLoads.load());
	s.pendingMeshes = static_cast<size_t>(m_pendingMeshes.load());
	s.entities = m_ecs.EntityCount();
	s.gridMoves = m_lastGridMoves;
	s.chunksLoadedFromDisk = m_fromDisk;
	s.chunksGenerated = m_generated;
	s.chunksSaved = m_saved;
	s.chunksUnloaded = m_unloadedCount;
	return s;
}

} // namespace voxel
