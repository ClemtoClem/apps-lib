// Voxelia — générateurs de terrain des plugins.
//
// Le moteur génère la base (normal, plat… ou `Empty` : ciel seul) sur des fils de calcul, puis
// `World::SetGenerationHook` remet chaque morceau NEUF au fil principal : le générateur du plugin
// (`voxel::Generator`) écrit directement dedans avec le module `gen` du SDK (gen.hpp).
//
// Le résultat doit dépendre seulement des coordonnées et de la graine : un morceau que le joueur n'a
// pas modifié n'est pas enregistré et sera régénéré à l'identique.
#include <algorithm>
#include <cmath>
#include <format>

#include <core/hash.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/game/game.hpp"

namespace voxelia {

using Args = std::span<const Value>;
using R = Result<Value, std::string>;

namespace {

const Value &Arg(Args a, size_t i) {
	static const Value nil;
	return i < a.size() ? a[i] : nil;
}
int IntArg(Args a, size_t i, int def = 0) { return i < a.size() ? int(std::floor(a[i].AsNumber(def))) : def; }

} // namespace

std::vector<std::string> PluginHost::GeneratorIds() const {
	std::vector<std::string> ids;
	for (const auto &[id, g] : m_generators)
		ids.push_back(id);
	return ids;
}

bool PluginHost::RunGenerator(std::string_view id, const voxel::IVec3 &coord, std::span<voxel::BlockId> voxels, uint64_t seed) {
	const auto it = m_generators.find(id);
	if (it == m_generators.end() || it->second.failed)
		return false;
	const voxel::IVec3 origin = coord * voxel::kChunkSize;
	m_gen = {voxels.data(), origin.x, origin.y, origin.z, seed};
	auto r = CallFunction(it->second.plugin, it->second.fn, {});
	m_gen.voxels = nullptr;
	if (!r) {
		it->second.failed = true; // une erreur par générateur, pas une par chunk
		m_game.Log(i18n::Msg("script.generator.disabled", id, r.Error()));
		return false;
	}
	return true;
}

std::optional<math::FVector3> PluginHost::GeneratorSpawn(std::string_view id, uint64_t seed) {
	const auto it = m_generators.find(id);
	if (it == m_generators.end() || !it->second.spawn.IsCallable())
		return std::nullopt;
	m_gen.seed = seed; // les bruits du SDK répondent hors d'un morceau
	auto r = CallFunction(it->second.plugin, it->second.spawn, {});
	if (!r) {
		m_game.Log(i18n::Msg("script.generator.spawn_failed", id, r.Error()));
		return std::nullopt;
	}
	const List *l = r.Value().AsList();
	if (!l || l->size() < 3)
		return std::nullopt;
	return math::FVector3{float((*l)[0].AsNumber()) + 0.5f, float((*l)[1].AsNumber()), float((*l)[2].AsNumber()) + 0.5f};
}

std::string PluginHost::GeneratorBiome(std::string_view id, int x, int z, uint64_t seed) {
	const auto it = m_generators.find(id);
	if (it == m_generators.end() || !it->second.biome.IsCallable())
		return {};
	const Value args[] = {Value(x), Value(z)};
	if (!m_gen.voxels)
		m_gen.seed = seed;
	auto r = CallFunction(it->second.plugin, it->second.biome, args);
	return r ? std::string(r.Value().AsString()) : std::string();
}

const math::SimplexNoise &PluginHost::Noise(double seed) {
	const uint64_t key = core::Mix64(m_gen.seed ^ uint64_t(int64_t(seed)));
	auto &slot = m_genNoise[key];
	if (!slot)
		slot = std::make_unique<math::SimplexNoise>(key);
	return *slot;
}

void PluginHost::BindGenerators() {
	Game &g = m_game;
	// voxel.generator(id, fn() [, {spawn: fn() → [x, y, z], biome: fn(x, z) → id}])
	RegisterModule("voxel", {{"generator", [this](Args a) -> R {
									   std::string id(Arg(a, 0).AsString());
									   if (id.empty() || !Arg(a, 1).IsCallable())
										   return Err(std::string("voxel.generator(id, fn() [, options])"));
									   if (id.find(':') == std::string::npos)
										   id = std::format("{}:{}", m_currentPlugin.empty() ? "vanilla" : m_currentPlugin, id);
									   m_generators.insert_or_assign(id, Generator{m_currentPlugin, Arg(a, 1), Arg(a, 2).Get("spawn"), Arg(a, 2).Get("biome")});
									   return Ok(Value(id));
								   }}});

	RegisterModule("gen", {
		// gen.structure(id, x, y, z) : structure d'un plugin, ancre en (x, y, z), découpée au chunk.
		{"structure", [&g, this](Args a) -> R {
			 if (!m_gen.voxels)
				 return Ok(Value(false));
			 const std::string name = voxel::BlockRegistry::Qualify(Arg(a, 0).AsString(), "vanilla");
			 const voxel::Structure *st = g.GetContent().plugins.FindStructure(name);
			 if (!st)
				 return Err(i18n::Msg("script.generator.error.unknown_structure", name));
			 const int layers = int(st->layers.size());
			 if (const int bottom = IntArg(a, 2) - st->anchor[1]; bottom >= m_gen.y + kChunkSize || bottom + layers <= m_gen.y)
				 return Ok(Value(true)); // au-dessus ou au-dessous du morceau
			 std::map<char, voxel::BlockId> ids;
			 for (const auto &[c, block] : st->palette)
				 ids[c] = g.GetContent().blocks.Find(block);
			 for (int l = 0; l < layers; ++l) {
				 const int y = IntArg(a, 2) + (layers - 1 - l) - st->anchor[1] - m_gen.y;
				 if (y < 0 || y >= kChunkSize)
					 continue;
				 for (int rz = 0; rz < int(st->layers[size_t(l)].size()); ++rz) {
					 const std::string &row = st->layers[size_t(l)][size_t(rz)];
					 for (int rx = 0; rx < int(row.size()); ++rx) {
						 const auto it = ids.find(row[size_t(rx)]);
						 const int x = IntArg(a, 1) + rx - st->anchor[0] - m_gen.x, z = IntArg(a, 3) + rz - st->anchor[2] - m_gen.z;
						 if (it == ids.end() || it->second == voxel::kAir || x < 0 || z < 0 || x >= kChunkSize || z >= kChunkSize)
							 continue;
						 BlockId &v = m_gen.voxels[voxel::VoxelIndex(x, y, z)];
						 if (st->replaceSolid || v == voxel::kAir || !g.GetContent().blocks.IsSolid(v))
							 v = it->second;
					 }
				 }
			 }
			 return Ok(Value(true));
		 }},
	});
}

} // namespace voxelia
