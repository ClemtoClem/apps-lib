#include "voxelia/content/biomes.hpp"

#include <algorithm>
#include <filesystem>

#include <core/log.hpp>

namespace voxelia {

namespace {

constexpr std::string_view kTerrains[] = {"plains", "forest", "desert", "snow", "taiga", "beach", "ocean", "mountains"};

void ReadRange(const dataio::NodePtr &range, float (&out)[2]) {
	if (!range || !range->IsArray())
		return;
	for (size_t i = 0; i < 2; ++i)
		if (const dataio::NodePtr n = (*range)[i]; n->IsNumber())
			out[i] = n->AsFloat();
}

} // namespace

void BiomeTable::Load(const voxel::ModManager &mods) {
	m_rules.clear();
	m_labels.clear();
	for (const voxel::ModInfo &mod : mods.Mods()) {
		if (!mod.enabled)
			continue;
		for (const char *file : {"biomes.json", "dimension_biomes.json"})
			if (auto list = dataio::LoadJsonFile((mod.directory / "world" / file).string()))
				for (const dataio::NodePtr &b : list.Value()->AsArray())
					if (const std::string_view id = (*b)["id"]->AsString(); !id.empty())
						m_labels[voxel::BlockRegistry::Qualify(id, mod.id)] = std::string((*b)["displayName"]->AsString(id));
		auto list = dataio::LoadJsonFile((mod.directory / "world" / "biome_rules.json").string());
		if (!list)
			continue;
		std::vector<BiomeRule> rules;
		for (const dataio::NodePtr &j : list.Value()->AsArray()) {
			const std::string_view on = (*j)["on"]->AsString();
			const auto it = std::ranges::find(kTerrains, on);
			if (it == std::end(kTerrains)) {
				core::log::Warn("mod {} : biome_rules.json : milieu inconnu « {} »", mod.id, on);
				continue;
			}
			BiomeRule r;
			r.on = voxel::TerrainBiome(it - std::begin(kTerrains));
			r.biome = voxel::BlockRegistry::Qualify((*j)["biome"]->AsString(), mod.id);
			ReadRange(j->Get("temperature"), r.temperature);
			ReadRange(j->Get("humidity"), r.humidity);
			if (const dataio::NodePtr h = j->Get("height"); h && h->IsArray())
				for (size_t i = 0; i < 2; ++i)
					if ((*h)[i]->IsNumber())
						r.height[i] = int((*h)[i]->AsInt());
			rules.push_back(std::move(r));
		}
		m_rules.insert(m_rules.begin(), std::make_move_iterator(rules.begin()), std::make_move_iterator(rules.end()));
	}
}

const std::string &BiomeTable::Find(const voxel::ColumnSample &c, int seaLevel) const noexcept {
	static const std::string kNone;
	const int height = c.height - seaLevel;
	for (const BiomeRule &r : m_rules)
		if (r.on == c.biome && c.temperature > r.temperature[0] && c.temperature < r.temperature[1] && c.humidity > r.humidity[0] &&
			c.humidity < r.humidity[1] && height >= r.height[0] && height <= r.height[1])
			return r.biome;
	return kNone;
}

std::string BiomeTable::Label(std::string_view biome) const {
	const auto it = m_labels.find(biome);
	return it != m_labels.end() ? it->second : std::string(biome);
}

} // namespace voxelia
