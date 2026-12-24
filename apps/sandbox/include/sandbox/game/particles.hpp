#pragma once
/**
 * @file particles.hpp
 * @brief VFX : simulation de particules (étincelles, débris, poussière, eau). Pure —
 *        aucun rendu : l'appelant lit `List()` et dessine des points colorés dont
 *        la taille et l'opacité décroissent avec `T()` (0 → 1 : naissance → mort).
 *
 *   game::Particles fx;
 *   fx.Burst({0.f, 1.f, 0.f}, 40, 3.f, 0.5f, {0.f, 1.f, 0.f}, 1.2f, 0.08f, {255, 160, 40});
 *   fx.Step(dt);                       // gravité, déplacement, évacuation des mortes
 *   for (const game::Particle &p : fx.List()) …; // pos, vel, alpha = 1 − p.T()
 *
 * Le générateur est déterministe (`seed`) : un même `seed` produit la même rafale,
 * utile pour les tests et la relecture.
 */
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <numbers>
#include <vector>

#include <math/color.hpp>
#include <math/math.hpp>

namespace sandbox::game {

/// Une particule : position, vitesse, âge, durée de vie, taille, couleur (alpha = opacité).
struct Particle {
	math::FVector3 pos{}, vel{};
	float age = 0.f;  ///< âge (s)
	float life = 1.f; ///< durée de vie (s)
	float size = 0.1f; ///< taille (m)
	math::Color color; ///< couleur RGBA
	[[nodiscard]] float T() const noexcept { return life > 0.f ? age / life : 1.f; } ///< 0 naissance → 1 mort
	[[nodiscard]] bool Dead() const noexcept { return age >= life; }
};

/// Simulation de particules : émet des rafales, les fait tomber et s'éteindre.
class Particles {
public:
	/// Émet `count` particules autour de `origin`, vitesses dans un cône de demi-angle
	/// `spread` (radians) autour de `up`, entre 0,5 et 1,0 × `speed` ; `life` en secondes.
	void Burst(const math::FVector3 &origin, int count, float speed, float spread, const math::FVector3 &up,
			   float life, float size, math::Color color, uint64_t seed = 0) {
		if (count <= 0)
			return;
		// Semence : `seed` sinon une dérive pour que deux rafales diffèrent par défaut.
		m_seed = seed != 0 ? seed : m_seed + 0x9e3779b97f4a7c15ull;
		const math::FVector3 n = up.LengthSq() > 1e-12f ? up.Normalized() : math::FVector3{0.f, 1.f, 0.f};
		// Base orthonormée (n, t1, t2) : le cône est échantillonné uniformément en azimut.
		const math::FVector3 ref = std::fabs(n.y) < 0.99f ? math::FVector3{0.f, 1.f, 0.f} : math::FVector3{1.f, 0.f, 0.f};
		const math::FVector3 t1 = n.Cross(ref).Normalized();
		const math::FVector3 t2 = n.Cross(t1);
		const float cosSpread = std::cos(std::max(0.f, std::min(spread, std::numbers::pi_v<float>)));
		m_particles.reserve(m_particles.size() + size_t(count));
		for (int i = 0; i < count; ++i) {
			const float u = NextFloat();
			const float v = NextFloat();
			const float z = cosSpread + u * (1.f - cosSpread); // cos(θ) uniforme dans [cosSpread, 1]
			const float r = std::sqrt(std::max(0.f, 1.f - z * z));
			const float phi = 2.f * std::numbers::pi_v<float> * v;
			const math::FVector3 dir = n * z + (t1 * std::cos(phi) + t2 * std::sin(phi)) * r;
			Particle p;
			p.pos = origin;
			p.vel = dir * (speed * (0.5f + 0.5f * NextFloat()));
			p.life = life * (0.7f + 0.6f * NextFloat());
			p.size = size;
			p.color = color;
			m_particles.push_back(p);
		}
	}

	/// Avance d'un pas : gravité, déplacement, vieillissement ; retire les particules mortes.
	void Step(float dt, const math::FVector3 &gravity = {0.f, -9.81f, 0.f}) {
		for (Particle &p : m_particles) {
			p.age += dt;
			if (p.Dead())
				continue;
			p.vel += gravity * dt;
			p.pos += p.vel * dt;
		}
		std::erase_if(m_particles, [](const Particle &p) { return p.Dead(); });
	}

	[[nodiscard]] const std::vector<Particle> &List() const noexcept { return m_particles; }
	[[nodiscard]] size_t Alive() const noexcept { return m_particles.size(); }
	void Clear() noexcept { m_particles.clear(); }

private:
	/// Uniforme [0, 1) déterministe (splitmix64).
	float NextFloat() noexcept {
		uint64_t z = (m_seed += 0x9e3779b97f4a7c15ull);
		z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
		z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
		z = z ^ (z >> 31);
		return float(z >> 40) / float(uint64_t(1) << 24); // 24 bits : [0, 1)
	}

	std::vector<Particle> m_particles;
	uint64_t m_seed = 0x9e3779b97f4a7c15ull;
};

} // namespace sandbox::game
