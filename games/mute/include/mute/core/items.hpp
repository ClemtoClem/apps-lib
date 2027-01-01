#pragma once
/**
 * @file items.hpp
 * @brief Catalogue des objets : ceux qu'on vient extraire, fragiles et précieux, puis les outils de
 *        réparation, sans valeur mais qui s'usent. Masse, fragilité, matériau acoustique, formules de
 *        dégâts et de valeur courante.
 */
#include <cstdint>
#include <string_view>

#include <math/math.hpp>

namespace mute {

enum class ItemKind : uint8_t {
	Vase, Statue, Clock, Radio, Monitor, Safe, SmallSafe, Crystal, Painting, ServerDrive, ArchiveTape, Jewels, Microscope, GoldBar, Specimen, Toolbox, RubberDuck,
	// Objets du quotidien et multimédias, puis livres : extractibles, mais pas des outils de poche.
	Cassette, DVDBundle, StorageDisk, TVBox, DVDPlayer, BookPristine, BookDamaged, CordedPhone, Television, ToolChest, Paper,
	// Objets anciens et pièces de collection des nouveaux lieux.
	AntiqueKey, Trophy, Lantern, WineBottle, Fossil, Teapot,
	// Vingt nouvelles pièces de collection, réparties sur les quatorze cartes.
	MarbleBust, VintageCamera, OilLamp, PocketWatch, SilverCandelabra, ShipModel, VinylRecord, GameCartridge, VHSTape, Typewriter,
	SewingMachine, PorcelainDoll, AlchemistFlask, BrassCompass, WarMedal, CeramicMask, FilmReel, SilverCutlery, ChessSet, Spyglass,
	// Outils : un robot en porte quatre, à part de ce qu'il tient dans les bras.
	Wrench, Screwdriver, Fuse, Wire, ValveKey, Multimeter, Plunger,
	Count,
};
inline constexpr int kTreasureKinds = int(ItemKind::Wrench); ///< objets à extraire : les premiers de la liste
inline constexpr size_t kToolSlots = 4;						 ///< outils qu'un robot porte sur lui
inline constexpr size_t kToolboxSlots = 20;					 ///< outils que contient une boîte
inline constexpr size_t kToolChestSlots = 6;				 ///< outils que contient une caisse portative
inline constexpr size_t kCartSlots = 24;					 ///< places physiques du chariot
[[nodiscard]] constexpr bool IsTool(ItemKind kind) noexcept { return int(kind) >= kTreasureKinds && kind != ItemKind::Count; }
/// Boîte à outils (20 emplacements) ou caisse à outils portative (6 emplacements).
[[nodiscard]] constexpr bool IsToolBox(ItemKind kind) noexcept { return kind == ItemKind::Toolbox || kind == ItemKind::ToolChest; }
[[nodiscard]] constexpr size_t BoxSlots(ItemKind kind) noexcept { return kind == ItemKind::ToolChest ? kToolChestSlots : kind == ItemKind::Toolbox ? kToolboxSlots : 0; }
[[nodiscard]] constexpr bool IsBook(ItemKind kind) noexcept { return kind == ItemKind::BookPristine || kind == ItemKind::BookDamaged; }
/// Axes interdits au retournement (0 = X, 1 = Y, 2 = Z) : contenu fragile ou outils qui s'échapperaient.
[[nodiscard]] constexpr bool Returnable(ItemKind kind, int axis) noexcept {
	if (axis == 1)
		return true;
	return kind != ItemKind::Toolbox && kind != ItemKind::ToolChest && kind != ItemKind::BookPristine;
}
/// Réparations qu'un outil supporte ; 0 pour les autres objets.
[[nodiscard]] int ToolUses(ItemKind kind) noexcept;
/// Fusible, fil : il reste dans la machine. Les autres outils s'usent et finissent par casser.
[[nodiscard]] constexpr bool Consumable(ItemKind kind) noexcept { return kind == ItemKind::Fuse || kind == ItemKind::Wire; }

/// Matériau acoustique (choisit le son d'impact, le niveau de bruit et le passe-bas).
/// Les cinq premières valeurs gardent leur rang dans les instantanés réseau.
enum class SurfaceMaterial : uint8_t { Glass, Ceramic, Metal, Electronics, Wood, Plastic, Fabric, Concrete, Paper, Count };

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
[[nodiscard]] SurfaceMaterial SurfaceMaterialFromId(std::string_view id);
/// Niveau sonore de base (dB à 1 m) d'un impact, avant modulation par la vitesse et la masse.
[[nodiscard]] float SurfaceBaseDb(SurfaceMaterial material);
/// Coupure passe-bas caractéristique du matériau (Hz).
[[nodiscard]] float SurfaceLowPassHz(SurfaceMaterial material);
/// Seuil de vitesse d'impact (m/s) en dessous duquel un objet ne s'abîme pas.
[[nodiscard]] float ImpactSafeSpeed(SurfaceMaterial material);

/// Dégâts d'intégrité (0..100) pour un impact de vitesse `speed` (m/s) sur un objet de fragilité `fragility`.
[[nodiscard]] float ImpactDamage(float speed, float fragility, SurfaceMaterial material);
/// Dégâts d'un contact entre un objet et une surface : une surface dure pardonne moins, une étoffe amortit.
[[nodiscard]] float ContactDamage(float speed, float fragility, SurfaceMaterial object, SurfaceMaterial surface);
/// Valeur marchande courante selon l'intégrité (25 % minimum, 0 si cassé).
[[nodiscard]] uint32_t CurrentValue(const ItemDefinition &def, float integrity);
/// Niveau sonore (dB à 1 m) d'un impact à `speed` m/s pour une masse et un matériau donnés.
[[nodiscard]] float ImpactNoiseDb(float speed, float massKg, SurfaceMaterial material);
/// Niveau sonore d'un contact (pose ou glissement) : dépend du matériau de l'objet et de la surface.
/// Le métal sur le métal est nettement plus bruyant que le métal sur le bois ou le plastique.
[[nodiscard]] float ContactNoiseDb(float speed, float massKg, SurfaceMaterial object, SurfaceMaterial surface, bool sliding = false);
/// Coupure passe-bas d'un contact entre deux matières : une surface molle étouffe les aigus.
[[nodiscard]] float ContactLowPassHz(SurfaceMaterial object, SurfaceMaterial surface) noexcept;
/// Description textuelle de l'état (pour le HUD / sous-titres) : intact, fissuré, critique, brisé.
[[nodiscard]] const char *IntegrityLabel(float integrity);

} // namespace mute
