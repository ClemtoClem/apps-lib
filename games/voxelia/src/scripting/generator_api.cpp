// Voxelia — générateurs de terrain écrits en script.
//
// Le moteur génère la base (normal, plat… ou `Empty` : ciel seul) sur des fils de calcul, puis
// `World::SetGenerationHook` remet chaque chunk NEUF au fil principal : le générateur du mod
// (`voxel.generator`) le complète à travers le module `gen`, lié au chunk le temps de l'appel.
//
//   voxel.generator("islands", fn(ox, oy, oz, seed) {
//       let size = gen.size()                       # 32 : côté d'un chunk
//       for (lx in range(0, size)) { … gen.set(ox + lx, y, oz + lz, "core:stone") … }
//   }, {spawn: fn(seed) { return [0, 90, 0] }})
//
// Les coordonnées sont celles du monde ; `gen.set` hors du chunk courant est ignoré (chaque
// chunk se génère seul, dans n'importe quel ordre). Le résultat doit dépendre seulement des
// coordonnées et de la graine (`gen.noise`, `gen.random`) : un chunk non modifié par le joueur
// n'est pas enregistré et sera régénéré à l'identique.
#include <algorithm>
#include <cmath>
#include <format>

#include <core/hash.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/game/game.hpp"

namespace voxelia {

using script::Value;
using Args = std::span<const Value>;
using R = Result<Value, std::string>;

namespace {

const Value &Arg(Args a, size_t i) {
	static const Value nil;
	return i < a.size() ? a[i] : nil;
}
int IntArg(Args a, size_t i, int def = 0) { return i < a.size() ? int(std::floor(a[i].AsNumber(def))) : def; }
double NumArg(Args a, size_t i, double def = 0) { return i < a.size() ? a[i].AsNumber(def) : def; }

} // namespace

std::vector<std::string> ScriptHost::GeneratorIds() const {
	std::vector<std::string> ids;
	for (const auto &[id, g] : m_generators)
		ids.push_back(id);
	return ids;
}

bool ScriptHost::RunGenerator(std::string_view id, const voxel::IVec3 &coord, std::span<voxel::BlockId> voxels, uint64_t seed) {
	const auto it = m_generators.find(id);
	if (it == m_generators.end() || it->second.failed)
		return false;
	m_gen = {coord * voxel::kChunkSize, voxels, seed, true};
	const Value args[] = {Value(m_gen.origin.x), Value(m_gen.origin.y), Value(m_gen.origin.z), Value(double(seed % 1'000'000'007ULL))};
	auto r = m_vm.Call(it->second.fn, args);
	m_gen.active = false;
	m_gen.voxels = {};
	if (!r) {
		it->second.failed = true; // une erreur par générateur, pas une par chunk
		m_game.Log(i18n::Msg("script.generator.disabled", id, r.Error().Format()));
		return false;
	}
	return true;
}

std::optional<math::FVector3> ScriptHost::GeneratorSpawn(std::string_view id, uint64_t seed) {
	const auto it = m_generators.find(id);
	if (it == m_generators.end() || !it->second.spawn.IsCallable())
		return std::nullopt;
	const Value args[] = {Value(double(seed % 1'000'000'007ULL))};
	m_gen.seed = seed; // gen.noise et gen.random répondent hors d'un chunk
	auto r = m_vm.Call(it->second.spawn, args);
	if (!r) {
		m_game.Log(i18n::Msg("script.generator.spawn_failed", id, r.Error().Format()));
		return std::nullopt;
	}
	const script::List *l = r.Value().AsList();
	if (!l || l->size() < 3)
		return std::nullopt;
	return math::FVector3{float((*l)[0].AsNumber()) + 0.5f, float((*l)[1].AsNumber()), float((*l)[2].AsNumber()) + 0.5f};
}

std::string ScriptHost::GeneratorBiome(std::string_view id, int x, int z, uint64_t seed) {
	const auto it = m_generators.find(id);
	if (it == m_generators.end() || !it->second.biome.IsCallable())
		return {};
	const Value args[] = {Value(x), Value(z), Value(double(seed % 1'000'000'007ULL))};
	if (!m_gen.active)
		m_gen.seed = seed;
	auto r = m_vm.Call(it->second.biome, args);
	return r ? std::string(r.Value().AsString()) : std::string();
}

void ScriptHost::BindGenerators() {
	Game &g = m_game;
	// voxel.generator(id, fn(ox, oy, oz, seed) [, {spawn: fn(seed) → [x, y, z], biome: fn(x, z, seed) → id}])
	m_vm.RegisterModule("voxel", {{"generator", [this](script::Interpreter &, Args a) -> R {
									   std::string id(Arg(a, 0).AsString());
									   if (id.empty() || !Arg(a, 1).IsCallable())
										   return Err(std::string("voxel.generator(id, fn(ox, oy, oz, seed) [, options])"));
									   if (id.find(':') == std::string::npos)
										   id = std::format("{}:{}", m_currentMod.empty() ? "core" : m_currentMod, id);
									   m_generators.insert_or_assign(id, Generator{Arg(a, 1), Arg(a, 2).Get("spawn"), Arg(a, 2).Get("biome")});
									   return Ok(Value(id));
								   }}});

	auto inside = [this](int x, int y, int z, size_t &index) {
		const int lx = x - m_gen.origin.x, ly = y - m_gen.origin.y, lz = z - m_gen.origin.z;
		if (!m_gen.active || lx < 0 || ly < 0 || lz < 0 || lx >= voxel::kChunkSize || ly >= voxel::kChunkSize || lz >= voxel::kChunkSize)
			return false;
		index = size_t(voxel::VoxelIndex(lx, ly, lz));
		return true;
	};
	auto blockOf = [this, &g](const Value &v) -> std::optional<voxel::BlockId> {
		if (v.IsNumber())
			return voxel::BlockId(std::clamp(v.AsInt(), 0, int(g.GetContent().blocks.Count()) - 1));
		const std::string_view name = v.AsString();
		if (const auto it = m_genBlocks.find(name); it != m_genBlocks.end())
			return it->second;
		const voxel::BlockId id = g.GetContent().blocks.Find(name);
		if (id == voxel::kAir && name != "core:air" && name != "air")
			return std::nullopt;
		m_genBlocks.emplace(std::string(name), id);
		return id;
	};
	auto noise = [this](double seed) -> const math::SimplexNoise & {
		const uint64_t key = core::Mix64(m_gen.seed ^ uint64_t(int64_t(seed)));
		auto &slot = m_genNoise[key];
		if (!slot)
			slot = std::make_unique<math::SimplexNoise>(key);
		return *slot;
	};

	m_vm.RegisterModule("gen", {
		// gen.set(x, y, z, bloc) : nom (« core:stone ») ou identifiant ; hors du chunk : ignoré.
		{"set", [inside, blockOf, this](script::Interpreter &, Args a) -> R {
			 size_t i = 0;
			 if (!inside(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2), i))
				 return Ok(Value(false));
			 const auto b = blockOf(Arg(a, 3));
			 if (!b)
				 return Err(i18n::Msg("script.generator.error.unknown_block", "gen.set", Arg(a, 3).ToString()));
			 m_gen.voxels[i] = *b;
			 return Ok(Value(true));
		 }},
		{"get", [inside, &g, this](script::Interpreter &, Args a) -> R {
			 size_t i = 0;
			 if (!inside(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2), i))
				 return Ok(Value());
			 return Ok(Value(g.GetContent().blocks.Get(m_gen.voxels[i]).name));
		 }},
		// gen.fill(x0, y0, z0, x1, y1, z1, bloc) : pavé (bornes incluses), découpé au chunk.
		{"fill", [blockOf, this](script::Interpreter &, Args a) -> R {
			 if (!m_gen.active)
				 return Ok(Value(0));
			 const auto b = blockOf(Arg(a, 6));
			 if (!b)
				 return Err(i18n::Msg("script.generator.error.unknown_block", "gen.fill", Arg(a, 6).ToString()));
			 const math::IVec3 o = m_gen.origin;
			 auto range = [](int a0, int a1, int origin, int &lo, int &hi) {
				 lo = std::max(std::min(a0, a1) - origin, 0);
				 hi = std::min(std::max(a0, a1) - origin, voxel::kChunkSize - 1);
			 };
			 int x0, x1, y0, y1, z0, z1;
			 range(IntArg(a, 0), IntArg(a, 3), o.x, x0, x1);
			 range(IntArg(a, 1), IntArg(a, 4), o.y, y0, y1);
			 range(IntArg(a, 2), IntArg(a, 5), o.z, z0, z1);
			 int count = 0;
			 for (int y = y0; y <= y1; ++y)
				 for (int z = z0; z <= z1; ++z)
					 for (int x = x0; x <= x1; ++x, ++count)
						 m_gen.voxels[size_t(voxel::VoxelIndex(x, y, z))] = *b;
			 return Ok(Value(count));
		 }},
		// gen.noise(x, z, échelle [, graine]) / gen.noise3(x, y, z, échelle [, graine]) : simplex dans [-1, 1].
		{"noise", [noise](script::Interpreter &, Args a) -> R {
			 const double s = NumArg(a, 2, 1.0);
			 return Ok(Value(double(noise(NumArg(a, 3)).Noise2(float(NumArg(a, 0) * s), float(NumArg(a, 1) * s)))));
		 }},
		{"noise3", [noise](script::Interpreter &, Args a) -> R {
			 const double s = NumArg(a, 3, 1.0);
			 return Ok(Value(double(noise(NumArg(a, 4)).Noise3(float(NumArg(a, 0) * s), float(NumArg(a, 1) * s), float(NumArg(a, 2) * s)))));
		 }},
		{"fbm", [noise](script::Interpreter &, Args a) -> R {
			 const double s = NumArg(a, 2, 1.0);
			 return Ok(Value(double(noise(NumArg(a, 4)).Fbm2(float(NumArg(a, 0) * s), float(NumArg(a, 1) * s), std::clamp(IntArg(a, 3, 4), 1, 8)))));
		 }},
		// gen.random(x, y, z [, sel]) : nombre déterministe dans [0, 1) pour une position.
		{"random", [this](script::Interpreter &, Args a) -> R {
			 uint64_t h = m_gen.seed;
			 for (size_t k = 0; k < 4; ++k)
				 h = core::Mix64(h ^ uint64_t(int64_t(std::floor(NumArg(a, k)))) * 0x9E3779B97F4A7C15ULL);
			 return Ok(Value(double(h >> 11) * 0x1.0p-53));
		 }},
		// ── En bloc : une seule fonction pour tout le chunk (bien plus rapide que voxel par voxel) ──
		// gen.map(échelle, octaves [, graine]) : bruit des colonnes du chunk, liste de taille² (z puis x).
		{"map", [noise, this](script::Interpreter &, Args a) -> R {
			 const double s = NumArg(a, 0, 0.01);
			 const int oct = std::clamp(IntArg(a, 1, 1), 1, 8);
			 const math::SimplexNoise &n = noise(NumArg(a, 2));
			 script::List out;
			 out.reserve(size_t(voxel::kChunkSize) * voxel::kChunkSize);
			 for (int z = 0; z < voxel::kChunkSize; ++z)
				 for (int x = 0; x < voxel::kChunkSize; ++x)
					 out.emplace_back(double(n.Fbm2(float((m_gen.origin.x + x) * s), float((m_gen.origin.z + z) * s), oct)));
			 return Ok(Value(std::move(out)));
		 }},
		// gen.columns(bas, haut, bloc) : remplit chaque colonne (listes de taille² ou nombres ; nil : rien).
		{"columns", [blockOf, this](script::Interpreter &, Args a) -> R {
			 if (!m_gen.active)
				 return Ok(Value());
			 const auto b = blockOf(Arg(a, 2));
			 if (!b)
				 return Err(i18n::Msg("script.generator.error.unknown_block", "gen.columns", Arg(a, 2).ToString()));
			 const script::List *lo = Arg(a, 0).AsList(), *hi = Arg(a, 1).AsList();
			 for (int z = 0; z < voxel::kChunkSize; ++z)
				 for (int x = 0; x < voxel::kChunkSize; ++x) {
					 const size_t i = size_t(z) * voxel::kChunkSize + size_t(x);
					 const Value &from = lo && i < lo->size() ? (*lo)[i] : Arg(a, 0), &to = hi && i < hi->size() ? (*hi)[i] : Arg(a, 1);
					 if (!from.IsNumber() || !to.IsNumber())
						 continue;
					 const int y0 = std::max(int(std::floor(from.AsNumber())) - m_gen.origin.y, 0);
					 const int y1 = std::min(int(std::floor(to.AsNumber())) - m_gen.origin.y, voxel::kChunkSize - 1);
					 for (int y = y0; y <= y1; ++y)
						 m_gen.voxels[size_t(voxel::VoxelIndex(x, y, z))] = *b;
				 }
			 return Ok(Value());
		 }},
		// gen.carve({scale, scale_y, threshold, seed, y0, y1 [, block, replace]}) : là où le bruit 3D dépasse
		// le seuil, met `block` (air par défaut) entre y0 et y1.
		{"carve", [blockOf, noise, this](script::Interpreter &, Args a) -> R {
			 if (!m_gen.active)
				 return Ok(Value());
			 const Value &o = Arg(a, 0);
			 const double s = o.Get("scale").AsNumber(0.02), sy = o.Get("scale_y").AsNumber(s), limit = o.Get("threshold").AsNumber(0.5);
			 const auto b = o.Get("block").IsNil() ? std::optional<voxel::BlockId>(voxel::kAir) : blockOf(o.Get("block"));
			 const auto only = o.Get("replace").IsNil() ? std::nullopt : blockOf(o.Get("replace"));
			 if (!b)
				 return Err(i18n::Msg("script.generator.error.unknown_block", "gen.carve", o.Get("block").ToString()));
			 const math::SimplexNoise &n = noise(o.Get("seed").AsNumber(0));
			 const int y0 = std::max(int(o.Get("y0").AsNumber(-1e6)) - m_gen.origin.y, 0);
			 const int y1 = std::min(int(o.Get("y1").AsNumber(1e6)) - m_gen.origin.y, voxel::kChunkSize - 1);
			 for (int y = y0; y <= y1; ++y)
				 for (int z = 0; z < voxel::kChunkSize; ++z)
					 for (int x = 0; x < voxel::kChunkSize; ++x) {
						 voxel::BlockId &v = m_gen.voxels[size_t(voxel::VoxelIndex(x, y, z))];
						 if ((only && v != *only) || (!only && v == *b))
							 continue;
						 if (double(n.Noise3(float((m_gen.origin.x + x) * s), float((m_gen.origin.y + y) * sy), float((m_gen.origin.z + z) * s))) > limit)
							 v = *b;
					 }
			 return Ok(Value());
		 }},
		// gen.surface({replace, surface, subsurface, depth}) : sols à l'air libre du chunk. `surface` et
		// `subsurface` : un bloc, ou une liste de taille² (un bloc par colonne, nil : inchangé).
		{"surface", [blockOf, this](script::Interpreter &, Args a) -> R {
			 if (!m_gen.active)
				 return Ok(Value());
			 const Value &o = Arg(a, 0);
			 const Value top = o.Get("surface"), under = o.Get("subsurface");
			 const auto filler = blockOf(o.Get("replace"));
			 const int depth = std::clamp(int(o.Get("depth").AsNumber(3)), 0, 16);
			 const script::List *tops = top.AsList(), *unders = under.AsList();
			 for (int z = 0; z < voxel::kChunkSize; ++z)
				 for (int x = 0; x < voxel::kChunkSize; ++x) {
					 const size_t c = size_t(z) * voxel::kChunkSize + size_t(x);
					 const Value &tv = tops && c < tops->size() ? (*tops)[c] : top, &uv = unders && c < unders->size() ? (*unders)[c] : under;
					 if (tv.IsNil())
						 continue;
					 const auto t = blockOf(tv), u = uv.IsNil() ? blockOf(tv) : blockOf(uv);
					 if (!filler || !t || !u)
						 return Err(i18n::Msg("script.generator.error.unknown_surface_block"));
					 for (int y = voxel::kChunkSize - 2; y >= 0; --y) {
						 auto at = [&](int k) -> voxel::BlockId & { return m_gen.voxels[size_t(voxel::VoxelIndex(x, k, z))]; };
						 if (at(y) != *filler || at(y + 1) != voxel::kAir)
							 continue;
						 at(y) = *t;
						 for (int k = 1; k <= depth && y - k >= 0 && at(y - k) == *filler; ++k)
							 at(y - k) = *u;
					 }
				 }
			 return Ok(Value());
		 }},
		// gen.ores([{block, "in", chance [, minY, maxY]}…]) : minerais semés au hasard (déterministe).
		{"ores", [blockOf, this](script::Interpreter &, Args a) -> R {
			 const script::List *list = Arg(a, 0).AsList();
			 if (!m_gen.active || !list)
				 return Ok(Value());
			 uint64_t salt = 0;
			 for (const Value &o : *list) {
				 ++salt;
				 const auto b = blockOf(o.Get("block")), in = blockOf(o.Get("in"));
				 if (!b || !in)
					 return Err(i18n::Msg("script.generator.error.unknown_ore_block", o.Get("block").ToString(), o.Get("in").ToString()));
				 const double chance = o.Get("chance").AsNumber(0);
				 const int y0 = std::max(int(o.Get("minY").AsNumber(-1e6)) - m_gen.origin.y, 0);
				 const int y1 = std::min(int(o.Get("maxY").AsNumber(1e6)) - m_gen.origin.y, voxel::kChunkSize - 1);
				 for (int y = y0; y <= y1; ++y)
					 for (int z = 0; z < voxel::kChunkSize; ++z)
						 for (int x = 0; x < voxel::kChunkSize; ++x) {
							 voxel::BlockId &v = m_gen.voxels[size_t(voxel::VoxelIndex(x, y, z))];
							 if (v != *in)
								 continue;
							 const math::IVec3 p = m_gen.origin + math::IVec3{x, y, z};
							 if (double(math::Hash01(p.x, p.y, p.z, m_gen.seed ^ (salt * 0x9E3779B97F4A7C15ULL))) < chance)
								 v = *b;
						 }
			 }
			 return Ok(Value());
		 }},
		// gen.spots(chance, sel [, marge]) : colonnes tirées au sort, [[x, z], …], marge comprise autour du
		// chunk (un arbre né chez le voisin déborde ici).
		{"spots", [this](script::Interpreter &, Args a) -> R {
			 script::List out;
			 const double chance = NumArg(a, 0);
			 const auto salt = uint64_t(int64_t(NumArg(a, 1)));
			 const int m = std::clamp(IntArg(a, 2), 0, 32);
			 for (int z = -m; z < voxel::kChunkSize + m; ++z)
				 for (int x = -m; x < voxel::kChunkSize + m; ++x) {
					 const int wx = m_gen.origin.x + x, wz = m_gen.origin.z + z;
					 if (double(math::Hash01(wx, 0, wz, m_gen.seed ^ core::Mix64(salt))) < chance)
						 out.emplace_back(script::List{Value(wx), Value(wz)});
				 }
			 return Ok(Value(std::move(out)));
		 }},
		// gen.structure(id, x, y, z) : structure d'un mod, ancre en (x, y, z), découpée au chunk.
		{"structure", [inside, &g, this](script::Interpreter &, Args a) -> R {
			 const std::string name = voxel::BlockRegistry::Qualify(Arg(a, 0).AsString(), "core");
			 const voxel::Structure *st = g.GetContent().mods.FindStructure(name);
			 if (!st)
				 return Err(i18n::Msg("script.generator.error.unknown_structure", name));
			 std::map<char, voxel::BlockId> ids;
			 for (const auto &[c, block] : st->palette)
				 ids[c] = g.GetContent().blocks.Find(block);
			 const int layers = int(st->layers.size());
			 for (int l = 0; l < layers; ++l)
				 for (int rz = 0; rz < int(st->layers[size_t(l)].size()); ++rz) {
					 const std::string &row = st->layers[size_t(l)][size_t(rz)];
					 for (int rx = 0; rx < int(row.size()); ++rx) {
						 size_t i = 0;
						 const auto it = ids.find(row[size_t(rx)]);
						 if (it == ids.end() || it->second == voxel::kAir ||
							 !inside(IntArg(a, 1) + rx - st->anchor[0], IntArg(a, 2) + (layers - 1 - l) - st->anchor[1], IntArg(a, 3) + rz - st->anchor[2], i))
							 continue;
						 if (st->replaceSolid || m_gen.voxels[i] == voxel::kAir || !g.GetContent().blocks.IsSolid(m_gen.voxels[i]))
							 m_gen.voxels[i] = it->second;
					 }
				 }
			 return Ok(Value(true));
		 }},
		{"size", [](script::Interpreter &, Args) -> R { return Ok(Value(voxel::kChunkSize)); }},
		{"origin", [this](script::Interpreter &, Args) -> R {
			 return Ok(Value(script::List{Value(m_gen.origin.x), Value(m_gen.origin.y), Value(m_gen.origin.z)}));
		 }},
		{"seed", [this](script::Interpreter &, Args) -> R { return Ok(Value(double(m_gen.seed % 1'000'000'007ULL))); }},
	});
}

} // namespace voxelia
