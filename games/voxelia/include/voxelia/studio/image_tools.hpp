#pragma once
// Voxelia Studio — dessin sur image RGBA : formes, dégradés, réglages, filtres, cartes de hauteur, de
// profondeur, de normales. Fonctions pures, limitées à une zone (la sélection).
#include <array>
#include <cstdint>
#include <vector>

#include <voxel/model.hpp>

namespace voxelia::studio {

using Pixel = std::array<uint8_t, 4>;

/// Vue sur les pixels d'une image RGBA (lignes contiguës).
struct Bitmap {
	uint8_t *data = nullptr;
	int width = 0, height = 0;
	[[nodiscard]] bool Contains(int x, int y) const noexcept { return x >= 0 && y >= 0 && x < width && y < height; }
	[[nodiscard]] Pixel Get(int x, int y) const noexcept;
	void Set(int x, int y, const Pixel &p) noexcept;
};

/// Zone de travail (bornes incluses).
struct Region {
	int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
	[[nodiscard]] bool Empty() const noexcept { return x1 < x0 || y1 < y0; }
	[[nodiscard]] bool Contains(int x, int y) const noexcept { return x >= x0 && y >= y0 && x <= x1 && y <= y1; }
	[[nodiscard]] int Width() const noexcept { return x1 - x0 + 1; }
	[[nodiscard]] int Height() const noexcept { return y1 - y0 + 1; }
};
/// Zone entre deux coins, coupée à l'image.
[[nodiscard]] Region RegionBetween(int ax, int ay, int bx, int by, const Bitmap &image) noexcept;
[[nodiscard]] Region WholeImage(const Bitmap &image) noexcept;

enum class ImageShape : uint8_t { Line, Rectangle, Ellipse };
/// Trace une forme entre deux points ; `size` : épaisseur du trait ; `filled` : intérieur plein.
void DrawShape(Bitmap image, const Region &clip, ImageShape shape, int ax, int ay, int bx, int by, int size, bool filled, const Pixel &color);
/// Dégradé de `from` (au point a) à `to` (au point b), linéaire ou circulaire, dans `clip`.
void DrawGradient(Bitmap image, const Region &clip, int ax, int ay, int bx, int by, bool radial, const Pixel &from, const Pixel &to);
/// Éclaircit (`amount` > 0) ou assombrit les pixels visibles d'un disque.
void Shade(Bitmap image, const Region &clip, int x, int y, int size, int amount);
/// Remplace partout une couleur exacte.
int ReplaceColor(Bitmap image, const Region &clip, const Pixel &from, const Pixel &to);

struct Adjustment {
	float brightness = 0.f, contrast = 0.f; // −1..1
	float hue = 0.f;						// degrés
	float saturation = 0.f;					// −1..1
	[[nodiscard]] bool Neutral() const noexcept { return brightness == 0.f && contrast == 0.f && hue == 0.f && saturation == 0.f; }
};
void Adjust(Bitmap image, const Region &clip, const Adjustment &a);

enum class ImageFilter : uint8_t { Invert, Grayscale, Blur, Sharpen, Noise, FlipX, FlipY, Tile, Count };
/// `Blur` et `Sharpen` rebouclent aux bords de l'image (textures répétées) ; `Tile` décale d'une moitié,
/// pour voir et corriger les raccords.
void ApplyFilter(Bitmap image, const Region &clip, ImageFilter filter, uint32_t seed = 1);
/// Quart de tour horaire d'une image entière (largeur et hauteur échangées).
[[nodiscard]] std::vector<uint8_t> Rotated(const Bitmap &image);

// ── Cartes ──────────────────────────────────────────────────────────────────
/// Hauteur d'après la luminosité (blanc : haut), étirée sur toute l'échelle ; `invert` : blanc en bas.
[[nodiscard]] std::vector<uint8_t> HeightFromColor(const Bitmap &image, bool invert);
/// Normales (espace tangent, vert vers le haut) d'une carte de hauteur qui se répète.
[[nodiscard]] std::vector<uint8_t> NormalFromHeight(const Bitmap &height, float strength);
/// Occultation : plus sombre dans les creux d'une carte de hauteur qui se répète.
[[nodiscard]] std::vector<uint8_t> OcclusionFromHeight(const Bitmap &height, float strength);
/// Carte de profondeur d'un modèle vu de face `side`, sans perspective, cadré sur ses bornes :
/// blanc au plus près, noir au plus loin, transparent où il n'y a rien.
[[nodiscard]] std::vector<uint8_t> DepthFromModel(const voxel::Model &model, voxel::BoxFace side, int width, int height);

} // namespace voxelia::studio
