#pragma once
/**
 * @file biomes.hpp
 * @brief Biomes nommés par les plugins. Le générateur ne connaît que 8 grands milieux (plaines,
 *        forêt, mer…) ; `world/biome_rules/` les précise d'après le climat et l'altitude :
 *
 * ```json
 * [{"on": "ocean", "biome": "vanilla:frozen_ocean", "temperature": [null, -0.45]},
 *  {"on": "ocean", "biome": "vanilla:ocean"}]
 * ```
 * La première règle qui convient gagne ; celles d'un plugin plus tardif sont lues d'abord.
 * `temperature`, `humidity` : intervalle [au-dessus de, au-dessous de] (`null` : sans limite).
 * `height` : [minimum, maximum] compris, en blocs au-dessus de la mer.
 * Les noms affichés viennent de `world/biomes/`.
 */
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <voxel/voxel.hpp>

namespace voxelia {

struct BiomeRule {
	voxel::TerrainBiome on = voxel::TerrainBiome::Plains;
	std::string biome; // « vanilla:swamp »
	float temperature[2] = {-std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
	float humidity[2] = {-std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
	int height[2] = {std::numeric_limits<int>::min(), std::numeric_limits<int>::max()};
};

class BiomeTable {
public:
	void Load(const voxel::PluginManager &plugins);
	/// Biome d'une colonne du terrain ; vide si aucune règle ne convient.
	[[nodiscard]] const std::string &Find(const voxel::ColumnSample &column, int seaLevel) const noexcept;
	/// Nom affiché d'un biome (son identifiant s'il n'est pas décrit).
	[[nodiscard]] std::string Label(std::string_view biome) const;
	/// Parcourt les noms affichés (identifiant, texte modifiable) : traduction à chaud.
	template <typename Fn> void VisitLabels(Fn &&visit) {
		for (auto &[id, label] : m_labels)
			visit(id, label);
	}
	[[nodiscard]] bool Known(std::string_view biome) const { return m_labels.contains(biome); }
	[[nodiscard]] const std::vector<BiomeRule> &Rules() const noexcept { return m_rules; }

private:
	std::vector<BiomeRule> m_rules;
	std::map<std::string, std::string, std::less<>> m_labels;
};

} // namespace voxelia
