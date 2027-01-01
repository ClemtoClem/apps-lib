#pragma once
/**
 * @file monsters.hpp
 * @brief Les six espèces. Chacune perçoit le monde autrement, donc impose un comportement :
 *
 *   | Espèce   | Attirée par | Parade                                                     |
 *   |----------|-------------|------------------------------------------------------------|
 *   | Listener | le bruit    | aveugle : s'accroupir, poser au lieu de lâcher              |
 *   | Moth     | la lumière  | éteindre sa lampe                                          |
 *   | Watcher  | la vue      | se cacher sous un bureau, casser la ligne de vue           |
 *   | Crawler  | bruit + vue | mord puis fuit ; reste au sol, on l'entend gratter         |
 *   | Howler   | la vue      | son cri alerte tout l'étage : ne pas se laisser voir       |
 *   | Shade    | l'obscurité | craint la lumière : garder sa lampe braquée sur elle       |
 *
 * Moth et Shade demandent des réponses contraires : c'est le dilemme de la lampe.
 */
#include <cstdint>

#include <math/math.hpp>

#include "mute/core/types.hpp"

namespace mute {

enum class Species : uint8_t {
	Listener, Moth, Watcher, Crawler, Howler, Shade, Serpent,
	// Dix nouvelles créatures, puis la tête détachée de la masse de chair (sous-entité de FleshMass).
	Skeleton, Doll, Reaper, FleshMass, Banshee, Gargoyle, Ghoul, Spectre, AnimatedArmor, Zombie, FleshHead,
	Count,
};

struct SpeciesDefinition {
	Species kind = Species::Listener;
	const char *id = "listener"; ///< modèle `Monster_<id>`, clés i18n `mute.species.<id>`
	math::FVector3 half{0.36f, 0.9f, 0.36f};
	float patrolSpeed = 1.2f, searchSpeed = 2.f, chaseSpeed = 4.f; ///< marche 3,4 m/s, course 5,3 m/s
	float hearingDb = 44.f;		///< seuil d'audition à son oreille
	float chargeDb = 200.f;		///< au-dessus, elle fonce sur le bruit sans enquêter
	float sight = 12.f;			///< portée de vue en pleine lumière (0 : aveugle)
	float sightCos = 0.3f;		///< cosinus du demi-angle de vue
	float darkSight = 0.35f;	///< part de la portée conservée dans le noir complet
	float lightRange = 0.f;		///< portée à laquelle une lampe l'attire, ou la repousse si `fearsLight` (m)
	bool fearsLight = false;
	float alert = 1.f;			///< vitesse à laquelle son attention monte
	float reach = 1.6f;
	float damage = 25.f;
	float windup = 0.5f;		///< temps entre l'intention et le coup : on peut reculer
	float recovery = 1.5f;		///< temps mort après un coup
	float memory = 6.f;			///< poursuite sans rien percevoir (s)
	float fleeAfterHit = 0.f;	///< > 0 : se retire après avoir touché (s)
	float screamDb = 0.f;		///< > 0 : crie avant de poursuivre
	float growlDb = 52.f;
	float growlEvery = 9.f;		///< intervalle moyen des grognements (s)
	float stepDb = 48.f;		///< bruit de ses pas
	float stride = 1.1f;		///< longueur d'un pas (m)
	bool flies = false;
	float threat = 1.f;			///< part de la jauge de tension
};

/// Fiche d'origine ; la simulation emploie `Rules::Tuned`.
[[nodiscard]] const SpeciesDefinition &SpeciesDef(Species species) noexcept;
/// Fréquence relative d'une espèce dans un lieu.
[[nodiscard]] float SpeciesWeight(MapId map, Species species) noexcept;

} // namespace mute
