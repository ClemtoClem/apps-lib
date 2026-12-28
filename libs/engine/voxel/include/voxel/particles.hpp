#pragma once
/**
 * @file particles.hpp
 * @brief Petites particules texturées (éclats de blocs, poussière…) simulées sur le CPU :
 *        gravité, rebond sur le terrain, durée de vie. Le maillage (carrés face à la caméra)
 *        rejoint celui des formes détaillées : même éclairage, même texture-tableau.
 */
#include <functional>
#include <span>
#include <vector>

#include <math/math.hpp>
#include <math/noise.hpp>

#include "mesher.hpp"

namespace voxel {

struct Particle {
	math::FVector3 position{}, velocity{};
	float age = 0.f, life = 1.f;
	float size = 0.1f;	  // côté (blocs)
	float gravity = 18.f; // blocs/s² (négatif : monte)
	float drag = 0.6f;	  // freinage (1/s)
	float bounce = 0.25f; // rebond au contact du sol
	uint16_t layer = 0;	  // couche de texture
	math::FVector2 uv{};  // coin du morceau de texture
	float uvSize = 0.25f; // côté du morceau (0..1)
	uint8_t light = 0;	  // lumière propre 0..15
	uint8_t sky = 15;	  // lumière du ciel 0..15
	bool collide = true;
	float sway = 0.f;	  // balancement latéral (feuille qui tombe), en blocs/s²
};

class ParticleSystem {
public:
	static constexpr size_t kMax = 4096;
	using SolidFn = std::function<bool(int x, int y, int z)>;

	void Add(const Particle &p);
	/// Éclats d'un bloc : morceaux de ses textures répartis dans sa boîte, projetés.
	void Burst(const math::FVector3 &min, const math::FVector3 &max, std::span<const uint16_t> layers, int count, float speed, float size,
			   float life, uint8_t light = 0, uint8_t sky = 15);
	void Update(float dt, const SolidFn &solid);
	/// Carrés face à la caméra (`right`, `up` : axes de la vue).
	void BuildMesh(const math::FVector3 &right, const math::FVector3 &up, std::vector<DetailVertex> &out) const;
	void Clear() noexcept { m_particles.clear(); }
	[[nodiscard]] size_t Count() const noexcept { return m_particles.size(); }
	[[nodiscard]] const std::vector<Particle> &All() const noexcept { return m_particles; }

private:
	std::vector<Particle> m_particles;
	math::Rng m_rng{0x9E3779B97F4A7C15ULL};
};

/// Forme réduite d'un bloc, centrée sur `center`, côté `scale`, tournée de `yaw` autour de la
/// verticale : objets au sol, blocs tenus.
void AppendBlockModel(const MeshContext &ctx, BlockId block, const math::FVector3 &center, float scale, float yaw, std::vector<DetailVertex> &out, uint8_t sky = 15);
/// Bloc (forme en boîtes) en plein mouvement : `k` de 0 (départ) à 1 (arrivée). `offset` : place de la
/// partie dans le bloc à plusieurs cellules, avant orientation.
void AppendSwingingBlock(const MeshContext &ctx, BlockId block, const math::FVector3 &rootCenter, const math::FVector3 &offset, uint8_t orient,
						 std::span<const BlockSwing> swings, float k, std::vector<DetailVertex> &out, uint8_t sky = 15);
/// Image plate (objet) tournée de `yaw`, visible des deux côtés.
void AppendFlat(uint16_t layer, const math::FVector3 &center, float scale, float yaw, std::vector<DetailVertex> &out, uint8_t sky = 15);
/// Cube qui enveloppe une cellule de bloc (fissures du minage).
void AppendShell(uint16_t layer, const math::FVector3 &min, const math::FVector3 &max, float grow, std::vector<DetailVertex> &out, uint8_t sky = 15);

} // namespace voxel
