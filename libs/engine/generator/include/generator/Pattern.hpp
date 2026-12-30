#pragma once
/**
 * @file Pattern.hpp
 * @brief Motifs de matière procéduraux et répétables (bois, brique, carrelage, pierre…) : une
 *        image carrée qui se raccorde sans couture, sans fichier à livrer.
 *
 * Un motif est calculé une fois en valeurs neutres (part de la seconde couleur, clarté, hauteur),
 * puis colorié à la demande : changer de couleur ne refait pas le bruit.
 *
 * ```
 * const generator::Pattern bricks(generator::PatternKind::Brick, 512);
 * std::vector<uint8_t> rgba = bricks.Colorize({0.62f, 0.25f, 0.18f}, {0.8f, 0.78f, 0.74f});
 * ```
 */
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <math/math.hpp>

namespace generator {

enum class PatternKind : uint8_t {
	Checker, ///< damier 2×2
	Stripes, ///< rayures
	Wood,	 ///< veines d'un panneau de bois
	Planks,	 ///< parquet à joints décalés
	Brick,	 ///< mur de briques ; seconde couleur : mortier
	Tiles,	 ///< carrelage 4×4 ; seconde couleur : joint
	Stone,	 ///< pierres irrégulières ; seconde couleur : joint
	Concrete,
	Marble,	 ///< seconde couleur : veines
	Fabric,	 ///< toile tissée
	Grass,
	Brushed, ///< métal brossé
};
inline constexpr std::array kPatternKinds = {PatternKind::Checker, PatternKind::Stripes, PatternKind::Wood, PatternKind::Planks, PatternKind::Brick, PatternKind::Tiles,
											 PatternKind::Stone, PatternKind::Concrete, PatternKind::Marble, PatternKind::Fabric, PatternKind::Grass, PatternKind::Brushed};

/// Nom stable (« brick »), pour les fichiers et les API.
[[nodiscard]] std::string_view PatternName(PatternKind kind) noexcept;
[[nodiscard]] std::optional<PatternKind> PatternFromName(std::string_view name) noexcept;

class Pattern {
public:
	struct Texel {
		float mix = 0.f;	///< 0 : première couleur, 1 : seconde
		float shade = 1.f;	///< clarté (multiplie la couleur)
		float height = 1.f; ///< relief, 0..1
	};

	/// `size` : côté en pixels (au moins 8).
	explicit Pattern(PatternKind kind, uint32_t size = 512, uint64_t seed = 1);

	[[nodiscard]] PatternKind Kind() const noexcept { return m_kind; }
	[[nodiscard]] uint32_t Size() const noexcept { return m_size; }
	[[nodiscard]] const std::vector<Texel> &Texels() const noexcept { return m_texels; }
	/// Image RGBA 8 bits (`Size()`² pixels, depuis le haut) : couleurs d'écran 0..1 en entrée comme
	/// en sortie. `heightInAlpha` : l'alpha porte la hauteur, sinon il vaut 255.
	[[nodiscard]] std::vector<uint8_t> Colorize(const math::FVector3 &first, const math::FVector3 &second, bool heightInAlpha = false) const;

private:
	PatternKind m_kind;
	uint32_t m_size;
	std::vector<Texel> m_texels;
};

} // namespace generator
