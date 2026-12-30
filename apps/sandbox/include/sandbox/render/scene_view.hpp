#pragma once
/**
 * @file scene_view.hpp
 * @brief Ce que la scène du document devient pour un moteur de rendu : lumières, et image de
 *        texture d'un matériau. Commun à la vue 3D, au rendu final et à l'export glTF.
 */
#include <filesystem>
#include <vector>

#include <core/core.hpp>
#include <sdl3/render/scene3d.hpp>

#include "sandbox/document/document.hpp"

namespace sandbox {

/// Couleur linéaire d'une couleur de matériau (composantes d'écran 0..1).
[[nodiscard]] sdl3::LinearColor Linear(const modeling::Color &c) noexcept;

/// Ciel, soleil, brouillard et exposition du document ; `lamps` : lampes des groupes visibles.
/// La zone d'ombre du soleil couvre la scène.
[[nodiscard]] sdl3::Lighting LightingFor(const Document &doc, bool lamps);

/// Image de texture d'un matériau, prête pour `Renderer3D::CreateTexture` (couleurs d'écran).
/// Quand le matériau a du relief, l'alpha porte la hauteur.
struct MaterialImage {
	std::vector<uint8_t> rgba;
	uint32_t width = 0, height = 0;
	String error; ///< image illisible (le matériau reste uni)

	[[nodiscard]] bool Empty() const noexcept { return rgba.empty(); }
};

/// Dossier auquel se rapportent les images des matériaux : celui du document, ou celui de lancement.
[[nodiscard]] std::filesystem::path MaterialFolder(const std::string &documentPath);
/// Vide pour un matériau uni. `size` : côté d'un motif procédural.
[[nodiscard]] MaterialImage BuildMaterialImage(const modeling::Material &material, const std::filesystem::path &folder, uint32_t size = 512);
/// Le motif colore déjà l'image : la couleur du matériau ne doit pas la teinter à nouveau.
[[nodiscard]] bool TintedByImage(const modeling::Material &material) noexcept;
/// Motif dessiné par ce matériau (`MaterialKind::Checker` compris), s'il en a un.
[[nodiscard]] std::optional<generator::PatternKind> PatternOf(const modeling::Material &material) noexcept;
/// Matériau du moteur temps réel, sans sa texture. `opacity` : estompage d'ensemble.
[[nodiscard]] sdl3::Material SurfaceFor(const modeling::Material &material, float opacity = 1.f);

} // namespace sandbox
