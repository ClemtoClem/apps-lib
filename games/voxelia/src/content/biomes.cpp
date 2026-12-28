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

void BiomeTable::Load(const voxel::PluginManager &plugins) {
	m_rules.clear();
	m_labels.clear();
	for (const voxel::PluginInfo &plugin : plugins.Plugins()) {
		if (!plugin.enabled)
			continue;
		std::vector<dataio::NodePtr> found;
		for (const std::filesystem::path &file : voxel::DefinitionFiles(plugin.directory, "world"))
			for (const dataio::NodePtr &j : voxel::LoadDefinitions(file)) {
				const std::string_view type = (*j)["type"]->AsString(), id = (*j)["id"]->AsString();
				if (type == "biome_rule")
					found.push_back(j);
				else if (type == "biome" && !id.empty())
					m_labels[voxel::BlockRegistry::Qualify(id, plugin.id)] = std::string((*j)["displayName"]->AsString(id));
			}
		std::vector<BiomeRule> rules;
		for (const dataio::NodePtr &j : found) {
			const std::string_view on = (*j)["on"]->AsString();
			const auto it = std::ranges::find(kTerrains, on);
			if (it == std::end(kTerrains)) {
				core::log::Warn("plugin {} : règle de biome « {} » : milieu inconnu « {} »", plugin.id, (*j)["id"]->AsString(), on);
				continue;
			}
			BiomeRule r;
			r.on = voxel::TerrainBiome(it - std::begin(kTerrains));
			r.biome = voxel::BlockRegistry::Qualify((*j)["biome"]->AsString(), plugin.id);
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
