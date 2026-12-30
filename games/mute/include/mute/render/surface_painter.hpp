#pragma once
/**
 * @file surface_painter.hpp
 * @brief Textures des parois : une matière neuve, puis ce que l'abandon lui a fait (crasse,
 *        coulures, fissures, rouille, mousse, traces d'eau, suie).
 *
 * Une image couvre `kSurfaceSpan` mètres : plus haut qu'un étage, donc le bas d'un mur est toujours
 * le bas de l'image, et aucune tache ne se répète en hauteur. L'alpha porte le relief.
 */
#include <cstdint>
#include <vector>

#include "mute/core/level.hpp"

namespace mute {

inline constexpr float kSurfaceSpan = 5.12f;

enum class SurfaceRole : uint8_t { Floor, Wall, Ceiling };

struct SurfaceKey {
	Surface surface = Surface::Concrete;
	Wear wear = Wear::None;
	SurfaceRole role = SurfaceRole::Wall;
	auto operator<=>(const SurfaceKey &) const = default;
};

struct SurfaceLook {
	float roughness = 0.9f, metallic = 0.f, bump = 0.006f;
};

class SurfacePainter {
public:
	/// Prépare les taches communes à toutes les images d'un lieu. `height` : hauteur sous plafond.
	SurfacePainter(uint32_t size, uint64_t seed, float height);

	/// Image RGBA (`Size()`² pixels, depuis le haut).
	[[nodiscard]] std::vector<uint8_t> Paint(const SurfaceKey &key) const;
	[[nodiscard]] static SurfaceLook LookOf(const SurfaceKey &key) noexcept;
	[[nodiscard]] uint32_t Size() const noexcept { return m_size; }

private:
	[[nodiscard]] std::vector<float> Field(int freqX, int freqY, int octaves, uint64_t seed) const;

	[[nodiscard]] std::vector<float> Cracks(int cells, uint64_t seed) const;

	uint32_t m_size;
	uint64_t m_seed;
	float m_height;
	std::vector<float> m_dirt, m_patch, m_crack, m_streak, m_fine; ///< 0..1, raccordables
};

} // namespace mute
