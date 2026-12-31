#pragma once
/**
 * @file systems.hpp
 * @brief Installations en panne d'un bâtiment, et ce que leur réparation rouvre : un monte-charge vers
 *        le sous-sol, un escalier noyé, une porte de sécurité.
 *
 * Réparer demande deux outils : l'un en main, l'autre sur soi ou sur un coéquipier tout proche. Une
 * installation peut en alimenter une autre (`needs`) : sans courant, la pompe ne tourne pas.
 */
#include <array>
#include <cstdint>

#include <math/math.hpp>

#include "mute/core/items.hpp"
#include "mute/core/props.hpp"

namespace mute {

enum class SystemKind : uint8_t { Hydraulic, Electrical, Electronic, Count };
/// Ce que rétablit la réparation.
enum class SystemEffect : uint8_t { OpenElevator, DrainWater, UnlockDoor, RestorePower, Count };

struct SystemDefinition {
	SystemKind kind = SystemKind::Hydraulic;
	const char *id = "hydraulic"; ///< clés i18n `mute.system.<id>`
	PropKind prop = PropKind::Pump;
	float seconds = 4.f;		  ///< durée d'une réparation, commande maintenue
	float noiseDb = 58.f;		  ///< bruit du travail, à 1 m
	float lowPassHz = 4000.f;
	SurfaceMaterial material = SurfaceMaterial::Metal;
};
[[nodiscard]] const SystemDefinition &SystemDef(SystemKind kind) noexcept;
/// Identifiant stable, clé i18n `mute.effect.<id>`.
[[nodiscard]] const char *EffectName(SystemEffect effect) noexcept;

struct RepairSystem {
	uint16_t id = 0; ///< réseau et navigation : ce qu'il ferme porte ce numéro
	SystemKind kind = SystemKind::Hydraulic;
	SystemEffect effect = SystemEffect::DrainWater;
	std::array<ItemKind, 2> tools{ItemKind::ValveKey, ItemKind::Wrench};
	int prop = -1;	 ///< meuble qui le porte
	int room = -1;
	int needs = -1;	 ///< rang de l'installation qui l'alimente, −1 : autonome
	uint16_t door = 0; ///< porte déverrouillée (`UnlockDoor`)
};

/// Monte-charge entre deux étages : un plateau, et une grille à chaque niveau.
struct Elevator {
	static constexpr float kSpeed = 1.1f; ///< m/s
	uint16_t id = 0;
	math::FVector3 center{};  ///< milieu du plateau, au niveau haut
	math::FVector3 half{};	  ///< demi-côtés de la gaine
	float drop = 0.f;		  ///< hauteur jusqu'au niveau bas
	math::FVector3 gate{};	  ///< seuil du niveau haut ; la grille suit l'axe X, la gaine est du côté +z
	float gateWidth = 1.8f, gateHeight = 2.4f;
	int system = -1;

	/// Boîtier d'appel : 0 dans la cabine (à la hauteur `floor`), 1 au niveau haut, 2 au niveau bas.
	[[nodiscard]] math::FVector3 Panel(int which, float floor) const noexcept {
		return which == 0 ? math::FVector3{center.x + half.x - 0.16f, floor + 1.25f, center.z}
						  : math::FVector3{gate.x + gateWidth * 0.5f + 0.32f, center.y - (which == 2 ? drop : 0.f) + 1.25f, gate.z - 0.16f};
	}
};

/// Sous-sol noyé : l'eau barre l'escalier jusqu'à ce qu'une pompe la vide.
struct Flood {
	static constexpr float kSeconds = 14.f; ///< durée de la vidange
	static constexpr float kWade = 0.8f;	///< profondeur où l'on a encore pied (m)
	uint16_t id = 0;
	float surface = 0.f, floor = 0.f; ///< altitude de l'eau, pompe arrêtée ; fond
	math::FVector3 stop{}, stopHalf{}; ///< là où l'on perd pied
	int system = -1;
};

} // namespace mute
