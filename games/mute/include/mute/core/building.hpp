#pragma once
/**
 * @file building.hpp
 * @brief Assemble un bâtiment abandonné à partir d'une graine : centre commercial à étages,
 *        immeuble, bureaux, musée, centrale, centre de recherche ou station d'épuration.
 *
 * Plan commun : un hall central, deux ailes découpées en pièces, deux cages d'escalier, et le
 * quai de chargement à l'ouest (extraction). Le thème choisit étages, dimensions, pièces,
 * matières, dégradations et trésors. Garanties vérifiées par les tests, pour toute graine : tout
 * objet et toute pièce est accessible depuis le quai, chaque étage a au moins une boucle pour
 * semer un poursuivant, et les créatures n'apparaissent jamais près du quai.
 */
#include "mute/core/level.hpp"

namespace mute {

[[nodiscard]] LevelData AssembleBuilding(MapId map, uint64_t seed, MapSize size = MapSize::Small, int campaignLevel = 0, int rounds = 0);
/// Ajoute les décors signature de chaque carte (40 éléments uniques répartis sur les lieux).
void DecorateUnique(LevelData &level, MapId map, uint64_t seed);

} // namespace mute
