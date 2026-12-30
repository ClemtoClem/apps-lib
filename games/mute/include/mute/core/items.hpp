#pragma once
/**
 * @file items.hpp
 * @brief Catalogue des objets extractibles fragiles : valeur, masse, fragilité, matériau
 *        acoustique et formules de dégâts / valeur courante.
 */
#include <cstdint>
#include <string_view>

#include <math/math.hpp>

namespace mute {

enum class ItemKind : uint8_t { Vase, Statue, Clock, Radio, Monitor, Safe, SmallSafe, Crystal, Painting, ServerDrive, ArchiveTape, Jewels, Microscope, GoldBar, Specimen, Toolbox, Count };

/// Matériau acoustique (choisit le son d'impact, le niveau de bruit et le passe-bas).
enum class SurfaceMaterial : uint8_t { Glass, Ceramic, Metal, Electronics, Wood };

struct ItemDefinition {
	ItemKind kind = ItemKind::Vase;
	const char *id = "vase";			   ///< clé stable (logs, i18n)
	const char *nameKey = "mute.item.vase"; ///< clé de traduction
	uint32_t baseValue = 400;
	float massKg = 3.f;
	float fragility = 0.8f; ///< 0 (robuste) … 1 (très fragile)
	SurfaceMaterial material = SurfaceMaterial::Ceramic;
	math::FVector3 half{0.2f, 0.35f, 0.2f}; ///< demi-dimensions (m)
	uint32_t color = 0xd8d0c0; ///< couleur d'affichage / rendu
};

[[nodiscard]] const ItemDefinition &ItemDef(ItemKind kind);
[[nodiscard]] ItemKind ItemKindFromName(std::string_view entityName);
[[nodiscard]] const char *SurfaceMaterialId(SurfaceMaterial material);
/// Niveau sonore de base (dB à 1 m) d'un impact, avant modulation par la vitesse et la masse.
[[nodiscard]] float SurfaceBaseDb(SurfaceMaterial material);
/// Coupure passe-bas caractéristique du matériau (Hz).
[[nodiscard]] float SurfaceLowPassHz(SurfaceMaterial material);
/// Seuil de vitesse d'impact (m/s) en dessous duquel un objet ne s'abîme pas.
[[nodiscard]] float ImpactSafeSpeed(SurfaceMaterial material);

/// Dégâts d'intégrité (0..100) pour un impact de vitesse `speed` (m/s) sur un objet de fragilité `fragility`.
[[nodiscard]] float ImpactDamage(float speed, float fragility, SurfaceMaterial material);
/// Valeur marchande courante selon l'intégrité (25 % minimum, 0 si cassé).
[[nodiscard]] uint32_t CurrentValue(const ItemDefinition &def, float integrity);
/// Niveau sonore (dB à 1 m) d'un impact à `speed` m/s pour une masse et un matériau donnés.
[[nodiscard]] float ImpactNoiseDb(float speed, float massKg, SurfaceMaterial material);
/// Description textuelle de l'état (pour le HUD / sous-titres) : intact, fissuré, critique, brisé.
[[nodiscard]] const char *IntegrityLabel(float integrity);

} // namespace mute
