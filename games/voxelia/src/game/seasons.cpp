#include <voxelia/plugins/value.hpp>
#include "voxelia/game/game.hpp"

#include <algorithm>
#include <cmath>

#include <diagnostics/trace.hpp>
#include <math/noise.hpp>

// Saisons du monde principal. Deux nombres décrivent tout : la date dans l'année (`m_season`) et le manteau
// neigeux général (`m_snowPack`, en couches). Chaque colonne en déduit son épaisseur de neige, son gel et ses
// feuilles mortes : le serveur et les clients calculent donc la même chose, et rien n'est à enregistrer.

namespace voxelia {

namespace {

constexpr int kSize = voxel::kChunkSize;

float Ramp(float a, float b, float x) noexcept {
	const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}

/// Bruit lent de 0 à 1 (congères, plaques de glace).
float Drift(int x, int z, float cell, uint64_t seed) noexcept {
	const float fx = float(x) / cell, fz = float(z) / cell;
	const int ix = math::FastFloor(fx), iz = math::FastFloor(fz);
	const float tx = Ramp(0.f, 1.f, fx - float(ix)), tz = Ramp(0.f, 1.f, fz - float(iz));
	const auto at = [&](int dx, int dz) { return math::Hash01(ix + dx, 0, iz + dz, seed); };
	return math::Lerp(math::Lerp(at(0, 0), at(1, 0), tx), math::Lerp(at(0, 1), at(1, 1), tx), tz);
}

} // namespace

const char *SeasonId(int season) noexcept {
	static constexpr const char *kIds[] = {"spring", "summer", "autumn", "winter"};
	return kIds[size_t(std::clamp(season, 0, 3))];
}

std::optional<int> ParseSeason(std::string_view id) noexcept {
	static constexpr std::pair<std::string_view, int> kNames[] = {{"spring", 0}, {"printemps", 0}, {"summer", 1}, {"été", 1}, {"ete", 1}, {"autumn", 2}, {"automne", 2}, {"fall", 2}, {"winter", 3}, {"hiver", 3}}; // i18n: noms acceptés en saisie
	for (const auto &[name, season] : kNames)
		if (name == id)
			return season;
	return std::nullopt;
}

float SeasonChill(float date) noexcept { return std::cos((date - 3.5f) * math::PI * 0.5f); }

float SeasonFoliage(float date) noexcept {
	if (date < 0.6f)
		return math::Lerp(0.20f, 1.f, Ramp(0.05f, 0.6f, date));
	return math::Lerp(1.f, 0.20f, Ramp(2.35f, 3.05f, date));
}

float SeasonLitter(float date) noexcept {
	return date < 1.f ? 0.35f * (1.f - Ramp(0.f, 0.5f, date)) : Ramp(2.3f, 2.9f, date) * (1.f - 0.65f * Ramp(3.f, 3.6f, date));
}

int SnowLevel(const SnowInput &in, uint64_t seed) noexcept {
	const float chill = SeasonChill(in.date);
	// Le manteau général, absent des pays chauds ; plus épais et plus durable au froid et en altitude.
	float depth = in.pack * (1.f - Ramp(0.22f, 0.5f, in.temperature));
	depth += Ramp(-0.35f, 0.45f, chill) * std::clamp((-in.temperature - 0.12f) * 6.f, 0.f, 3.f);
	depth += Ramp(-0.95f, 0.1f, chill) * std::clamp((float(in.y) - 75.f) / 22.f, 0.f, 5.f) * (1.f - Ramp(0.3f, 0.6f, in.temperature));
	if (in.canopy)
		depth -= 1.2f;
	if (depth < 0.3f)
		return 0;
	const float drift = (Drift(in.x, in.z, 7.f, seed) - 0.5f) * 2.6f + (Drift(in.x, in.z, 2.6f, seed ^ 0x51u) - 0.5f) * 1.1f;
	return std::clamp(int(std::floor(depth + drift * std::min(1.f, depth))), 0, 8);
}

bool Game::SeasonsOn() const { return m_dimension.id == MainDimension() && m_dimension.skyLight && FeatureOn("vanilla:seasons"); }

void Game::SetSeason(float date, bool settle) {
	m_season = date - std::floor(date * 0.25f) * 4.f;
	if (settle) // saison choisie d'un coup : le manteau qu'elle aurait
		m_snowPack = std::clamp((SeasonChill(m_season) - 0.25f) * 5.f, 0.f, 4.f);
	++m_weatherRevision;
}

void Game::UpdateSeasons(float dt) {
	if (!m_world || !SeasonsOn())
		return;
	const int before = Season();
	if (m_worldSettings.dayCycle) {
		const float days = std::max(0.1f, float(m_content.features.Number("vanilla:seasons", "days", 3)));
		m_season += dt / (float(parameters::world::kDayLength.Clamp(m_worldSettings.dayLengthMinutes)) * 60.f * days);
		if (m_season >= 4.f)
			m_season -= 4.f;
	}
	if (Remote())
		return; // le serveur donne la date et le manteau
	const float chill = SeasonChill(m_season), most = std::clamp(float(m_content.features.Number("vanilla:seasons", "snow", 6)), 0.f, 8.f);
	if (m_weather == WeatherKind::Snow && chill > 0.f)
		m_snowPack += dt * m_weatherIntensity * 2.2f / 120.f;
	const float melt = std::max(0.f, 0.35f - chill) * (m_weather == WeatherKind::Rain ? 3.f : 1.f);
	m_snowPack = std::clamp(m_snowPack - dt * melt / 40.f, 0.f, most);
	if (Season() != before) {
		if (m_players.empty())
			Emit("season_changed", Value(Map{{"season", Value(SeasonId(Season()))}}));
		Log(i18n::Msg("game.season.changed", i18n::Msg(std::format("game.season.{}", SeasonId(Season())))));
	}
}

void Game::UpdateGroundCover() {
	if (!m_world)
		return;
	if (!m_cover.ready) {
		m_cover.ready = true;
		for (int i = 0; i < 8; ++i)
			m_cover.snow[size_t(i)] = m_content.blocks.Find(std::format("vanilla:snow_layer_{}", i + 1));
		m_cover.litter = m_content.blocks.Find("vanilla:fallen_leaves");
		m_cover.frozen = m_content.blocks.Find("vanilla:thin_ice");
		m_cover.water = m_content.blocks.Find("vanilla:water");
	}
	if (m_cover.snow[0] == voxel::kAir || !SeasonsOn())
		return;
	DIAG_ZONE("Game::UpdateGroundCover");
	const float chill = SeasonChill(m_season), litter = SeasonLitter(m_season);
	// État à appliquer, par paliers : une colonne n'est revue que quand il change (ou qu'un chunk arrive).
	const auto state = uint32_t(int(m_snowPack * 2.f) | (int((chill + 1.f) * 6.f) << 8) | (int(litter * 5.f) << 16));
	if (state != m_cover.state) {
		m_cover.growing = m_snowPack > m_cover.pack + 0.05f || (m_cover.state == UINT32_MAX);
		m_cover.pack = m_snowPack;
		m_cover.state = state;
		m_cover.at = 0;
	}
	if (m_entityAnimTime >= m_cover.nextScan || m_entityAnimTime < m_cover.nextScan - 1.f) { // colonnes de chunks, les plus proches d'abord
		m_cover.nextScan = m_entityAnimTime + 0.4f;
		core::RobinMap<uint64_t, CoverColumn> found;
		m_world->ForEachChunk([&](const voxel::Chunk &c) {
			if (c.state != voxel::ChunkState::Ready)
				return;
			const math::IVec3 k = c.Coord();
			CoverColumn &col = *found.TryEmplace((uint64_t(uint32_t(k.x)) << 32) | uint32_t(k.z), CoverColumn{k.x, k.z, INT32_MAX, INT32_MIN, 0}).first;
			col.low = std::min(col.low, k.y);
			col.high = std::max(col.high, k.y);
			++col.chunks;
		});
		m_cover.columns.clear();
		for (const auto &e : found)
			m_cover.columns.push_back(e.value);
		const std::vector<math::FVector3> focus = m_cameraOverride ? std::vector<math::FVector3>{m_cameraOverride->position} : FocusPoints();
		const auto distance = [&](const CoverColumn &c) {
			float best = 1e18f;
			for (const math::FVector3 &f : focus) {
				const float dx = (float(c.x) + 0.5f) * float(kSize) - f.x, dz = (float(c.z) + 0.5f) * float(kSize) - f.z;
				best = std::min(best, dx * dx + dz * dz);
			}
			return best;
		};
		std::ranges::sort(m_cover.columns, {}, distance);
		core::RobinMap<uint64_t, uint64_t> kept; // colonnes déchargées : oubliées
		for (const CoverColumn &c : m_cover.columns)
			if (const uint64_t *done = m_cover.done.Find(c.Key()))
				kept.TryEmplace(c.Key(), *done);
		m_cover.done = std::move(kept);
		m_cover.at = 0;
	}
	const core::Stopwatch clock;
	const double budget = m_options.headless ? 3.0 : 1.2;
	for (; m_cover.at < m_cover.columns.size() && clock.Millis() < budget; ++m_cover.at) {
		const CoverColumn &c = m_cover.columns[m_cover.at];
		const uint64_t want = (uint64_t(c.chunks) << 40) | (uint64_t(uint32_t(c.high) & 0xFFFF) << 24) | state;
		uint64_t *done = m_cover.done.Find(c.Key());
		if (done && *done == want)
			continue;
		const bool seen = done && (*done >> 24) == (want >> 24);
		CoverGround(c, seen && !m_cover.growing);
		if (done)
			*done = want;
		else
			m_cover.done.TryEmplace(c.Key(), want);
	}
}

void Game::CoverGround(const CoverColumn &column, bool onlyLess) {
	const int ox = column.x * kSize, oz = column.z * kSize;
	const auto &terrain = m_world->Terrain();
	const float corner[4] = {terrain.Sample(ox, oz).temperature, terrain.Sample(ox + kSize, oz).temperature, terrain.Sample(ox, oz + kSize).temperature,
							 terrain.Sample(ox + kSize, oz + kSize).temperature};
	const uint64_t seed = m_world->Config().seed ^ 0x5EA50ull;
	const float chill = SeasonChill(m_season), litter = SeasonLitter(m_season);
	const voxel::BlockRegistry &blocks = m_content.blocks;
	const auto snowLevel = [&](voxel::BlockId b) {
		return b >= m_cover.snow.front() && b <= m_cover.snow.back() ? int(b - m_cover.snow.front()) + 1 : 0;
	};
	struct Ray {
		int above = INT32_MIN;	// case libre juste au-dessus du sol (couche existante comprise)
		voxel::BlockId there = voxel::kAir;
		bool canopy = false, plant = false, done = false;
	};
	static thread_local std::vector<Ray> rays;
	rays.assign(size_t(kSize) * kSize, {});
	core::RobinMap<int, std::vector<voxel::World::CellEdit>> edits; // par rang vertical de chunk
	const auto put = [&](int x, int y, int z, voxel::BlockId id) {
		const int cy = voxel::ChunkOfVoxel(0, y, 0).y;
		edits.TryEmplace(cy, std::vector<voxel::World::CellEdit>{}).first->push_back({uint8_t(x), uint8_t(y - cy * kSize), uint8_t(z), id});
	};
	const auto temperature = [&](int x, int z) {
		const float tx = float(x) / float(kSize), tz = float(z) / float(kSize);
		return math::Lerp(math::Lerp(corner[0], corner[1], tx), math::Lerp(corner[2], corner[3], tx), tz);
	};
	/// Pose ce que la case doit porter ; `there` : ce qu'elle porte.
	const auto settle = [&](int x, int y, int z, voxel::BlockId there, bool canopy, bool leaves) {
		const int now = snowLevel(there);
		if (there != voxel::kAir && !now && there != m_cover.litter)
			return;
		int level = SnowLevel({ox + x, y, oz + z, m_season, m_snowPack, temperature(x, z), canopy}, seed);
		if (leaves)
			level = std::min(level, 3);
		if (onlyLess && level > now)
			level = now; // une trouée faite par un joueur reste jusqu'à la prochaine chute de neige
		voxel::BlockId want = level > 0 ? m_cover.snow[size_t(level - 1)] : voxel::kAir;
		if (!level && canopy && !leaves && m_cover.litter != voxel::kAir && math::Hash01(ox + x, y, oz + z, seed ^ 0x1EAFu) < litter * 0.7f)
			want = m_cover.litter;
		if (want != there)
			put(x, y, z, want);
	};
	size_t left = rays.size();
	for (int cy = column.high; cy >= column.low && left; --cy) {
		const voxel::Chunk *chunk = m_world->GetChunkAt({column.x, cy, column.z});
		if (!chunk || chunk->state != voxel::ChunkState::Ready)
			break; // au-dessous, on ne sait pas ce qui couvre
		if (chunk->IsEmpty()) {
			for (Ray &r : rays)
				if (!r.done)
					r.above = cy * kSize, r.there = voxel::kAir;
			continue;
		}
		for (int z = 0; z < kSize; ++z)
			for (int x = 0; x < kSize; ++x) {
				Ray &r = rays[size_t(z * kSize + x)];
				for (int ly = kSize - 1; ly >= 0 && !r.done; --ly) {
					const int y = cy * kSize + ly;
					const voxel::BlockId b = chunk->Get(x, ly, z);
					if (b == voxel::kAir || snowLevel(b) || b == m_cover.litter) {
						r.above = y;
						r.there = b;
						continue;
					}
					const voxel::BlockDef &def = blocks.Get(b);
					if (def.cross) { // une plante occupe la case : rien à poser, mais on regarde dessous
						r.above = INT32_MIN;
						continue;
					}
					if (def.season == voxel::BlockDef::SeasonLook::Deciduous || def.season == voxel::BlockDef::SeasonLook::Evergreen ||
						def.season == voxel::BlockDef::SeasonLook::Blossom) {
						if (r.above == y + 1 && !r.canopy)
							settle(x, r.above, z, r.there, false, true);
						r.canopy = true;
						r.above = INT32_MIN;
						continue;
					}
					r.done = true;
					--left;
					if (b == m_cover.water || b == m_cover.frozen) {
						if (m_cover.frozen == voxel::kAir)
							break;
						const float t = temperature(x, z);
						// La banquise gagne l'hiver depuis les côtes ; les mers les plus chaudes restent libres.
						const float cold = chill * 0.85f - t;
						const bool freeze = cold > 0.05f && Drift(ox + x, oz + z, 9.f, seed ^ 0x1CEu) < (cold - 0.05f) * 1.6f;
						if (freeze && b == m_cover.water && chunk->GetOrient(x, ly, z) == 0)
							put(x, y, z, m_cover.frozen);
						else if (!freeze && b == m_cover.frozen)
							put(x, y, z, m_cover.water);
						if (r.above == y + 1 && snowLevel(r.there) && !freeze)
							put(x, r.above, z, voxel::kAir);
						break;
					}
					if (r.above == y + 1 && blocks.IsOpaque(b))
						settle(x, r.above, z, r.there, r.canopy, false);
				}
			}
	}
	for (const auto &e : edits)
		(void)m_world->EditCells({column.x, e.key, column.z}, e.value);
}

float Game::SnowNear(const math::FVector3 &p) const {
	if (!SeasonsOn())
		return 0.f;
	const float t = m_world->Terrain().Sample(math::FastFloor(p.x), math::FastFloor(p.z)).temperature;
	const float depth = m_snowPack * (1.f - Ramp(0.22f, 0.5f, t)) + Ramp(-0.35f, 0.45f, SeasonChill(m_season)) * std::clamp((-t - 0.12f) * 6.f, 0.f, 3.f);
	return std::clamp(depth / 1.6f, 0.f, 1.f);
}

void Game::UpdateFallingLeaves(float dt) {
	if (m_options.headless || !m_renderer || !SeasonsOn() || !m_settings.showEntities)
		return;
	const math::FVector3 eye = m_camera.position;
	m_snowNear += (SnowNear(eye) - m_snowNear) * std::min(1.f, dt * 0.8f);
	const float autumn = Ramp(2.05f, 2.5f, m_season) * (1.f - Ramp(3.f, 3.3f, m_season)), petals = Ramp(0.2f, 0.5f, m_season) * (1.f - Ramp(0.9f, 1.2f, m_season));
	const float amount = float(m_content.features.Number("vanilla:seasons", "leaves", 1));
	if (autumn + petals < 0.01f || m_content.leafLayer == 0xFFFF)
		return;
	m_leafDebt = std::min(m_leafDebt + dt * 90.f * amount * std::max(autumn, petals * 0.7f), 12.f);
	for (; m_leafDebt >= 1.f; m_leafDebt -= 1.f) {
		// Une colonne au hasard autour de l'œil : la feuille part du dessous d'un feuillage.
		const uint32_t n = ++m_leafCount;
		const auto roll = [&](int k) { return math::Hash01(int32_t(n), k, 0, 0x1EAFull); };
		const float angle = roll(1) * math::TAU, far = 3.f + std::sqrt(roll(2)) * 19.f;
		const int x = math::FastFloor(eye.x + std::cos(angle) * far), z = math::FastFloor(eye.z + std::sin(angle) * far);
		int y = math::FastFloor(eye.y) - 3 + int(roll(3) * 6.f);
		voxel::BlockId leaf = voxel::kAir;
		for (const int top = y + 14; y < top; ++y)
			if (const voxel::BlockId b = m_world->GetBlock(x, y, z); b != voxel::kAir) {
				leaf = b;
				break;
			}
		if (leaf == voxel::kAir || m_world->GetBlock(x, y - 1, z) != voxel::kAir)
			continue;
		const auto look = m_content.blocks.Get(leaf).season;
		const bool blossom = look == voxel::BlockDef::SeasonLook::Blossom && petals > 0.f;
		if (!blossom && (autumn <= 0.f || (look != voxel::BlockDef::SeasonLook::Deciduous && look != voxel::BlockDef::SeasonLook::Blossom)))
			continue;
		voxel::Particle p;
		p.position = {float(x) + roll(4), float(y) - 0.05f, float(z) + roll(5)};
		p.velocity = {0.35f, -0.3f, 0.2f};
		p.gravity = 1.3f + roll(6) * 0.6f; // tombe lentement : la vitesse limite est gravité / freinage
		p.drag = 1.5f;
		p.sway = 1.6f + roll(7) * 1.6f;
		p.bounce = 0.f;
		p.life = 7.f + roll(8) * 5.f;
		p.size = blossom ? 0.11f : 0.17f + roll(9) * 0.07f;
		p.layer = blossom ? m_content.petalLayer : m_content.leafLayer;
		p.uvSize = 1.f;
		m_particles.Add(p);
	}
}

} // namespace voxelia
