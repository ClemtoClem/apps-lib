#pragma once
/**
 * @file image_export.hpp
 * @brief Export des pages d'un document en images (PNG / JPEG) : chaque page est
 *        rasterisée depuis sa `DisplayList` (même rendu que l'écran et le PDF) via un
 *        renderer logiciel SDL, puis encodée par SDL_image.
 *
 *   const doc::LayoutResult layout = doc::Layout(*snapshot);
 *   doc::ImageExportOptions opts;
 *   opts.dpi = 150;                     // 1 pt = 1/72 pouce → 150 pixels par pouce
 *   opts.regularFont = "…/DejaVuSans.ttf";  // polices de base du canevas (texte)
 *   doc::SavePageImages(*snapshot, layout, "pages", "page", opts);
 */
#include <filesystem>
#include <string>
#include <string_view>

#include "document/fonts.hpp"
#include "document/layout.hpp"
#include "document/types.hpp"

namespace doc {

struct ImageExportOptions {
	double dpi = 150.0; ///< pixels par pouce (le point typographique fait 1/72 pouce)
	bool jpeg = false;	///< faux : PNG ; vrai : JPEG
	int quality = 90;	///< qualité JPEG (1–100)
	/// Substitution des polices standard (Helvetica, Times, Courier) par les polices
	/// installées aux mêmes métriques ; nul : texte dessiné avec les polices de base.
	const FontLibrary *fonts = nullptr;
	/// Polices de base du canevas logiciel (chemins de fichiers). Vides : le texte est
	/// omis (les formes, images et couleurs restent rendues).
	std::string regularFont, boldFont, monoFont, iconFont;
};

/// Rasterise la page `page` (1…) dans `path` ; l'extension choisit le format (`.jpg`, `.jpeg`
/// sinon `.png`). Écriture atomique.
[[nodiscard]] Status SavePageImage(const DocumentView &view, const LayoutResult &layout, size_t page,
								   const std::filesystem::path &path, const ImageExportOptions &options = {});

/// Exporte toutes les pages : `base-1.png`, `base-2.jpg`, … dans `directory` (créé si besoin).
/// Rend le nombre de pages écrites.
[[nodiscard]] DocResult<size_t> SavePageImages(const DocumentView &view, const LayoutResult &layout,
											   const std::filesystem::path &directory, std::string_view base,
											   const ImageExportOptions &options = {});

} // namespace doc
