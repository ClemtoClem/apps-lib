#pragma once
/**
 * @file dimensions.hpp
 * @brief Outils communs aux cinq dimensions du plugin vanilla.
 *
 *   inverted.cpp    gravité variable (failles, bottes, sceptre), Gardien du Zénith
 *   living.cpp      écosystème qui envahit les constructions, hostilité ou confiance, spores, Cœur-Racine
 *   fragmented.cpp  blocs et ruines qui changent d'époque, anomalies, coffres-forts temporels, Chronophage
 *   core_world.cpp  chaleur, minerais instables, machines antiques, énergie du noyau, Titan magmatique
 *   void.cpp        sol friable, instabilité, zones d'effacement, portes impossibles, Effaceur
 *
 * Les dimensions elles-mêmes (générateurs, biomes, blocs) sont dans les JSON du plugin ; le moteur gère le voyage,
 * la sauvegarde de chaque dimension et les champs de gravité (« physics.gravityField »).
 */
#include <functional>

#include "vanilla.hpp"

namespace vanilla {

[[nodiscard]] inline bool InDimension(std::string_view name) { return world::Dimension() == Qualify(name, "vanilla"); }

/// Remplace un bloc pour `seconds` secondes ; faux pour l'air et la roche-mère.
bool Vanish(Cell at, double seconds, std::string_view replacement);
/// Remettra `block` en place dans `seconds` secondes, si `now` y est encore.
void RestoreLater(Cell at, std::string_view block, std::string_view now, double seconds);

/// Message au joueur, une fois toutes les `seconds` secondes au plus.
void Notice(Entity player, std::string_view key, double seconds, std::string_view text);

[[nodiscard]] bool Wears(Entity player, std::string_view item);
/// Nombre de pièces d'armure portées qui ont cette étiquette.
[[nodiscard]] int ArmorWithTag(Entity player, std::string_view tag);

/// Pouvoir d'un gardien : vrai toutes les `every` secondes (minuterie `key`).
[[nodiscard]] bool PowerReady(Entity boss, std::string_view key, double every, double dt);
/// Annonce la mort du gardien `kind` et exécute `then`.
void OnBossDeath(std::string kind, std::string message, std::function<void()> then = {});

} // namespace vanilla
