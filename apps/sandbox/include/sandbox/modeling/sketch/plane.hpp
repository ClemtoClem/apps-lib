#pragma once
/**
 * @file plane.hpp
 * @brief Plan de travail 3D en double précision pour les esquisses : origine, axes u et v
 *        orthonormés, normale, passage 2D ↔ 3D et intersection d'un rayon.
 *
 * Même convention que `PlaneInfo` (modeling/model.hpp) : repère Y vers le haut. Le plan au sol
 * par défaut est (origine 0, u = +X, v = −Z, normale = +Y).
 */
#include <cmath>

#include "sketch.hpp"

namespace modeling::sketch {

struct Vec3d {
	double x = 0.0, y = 0.0, z = 0.0;

	constexpr Vec3d() noexcept = default;
	constexpr Vec3d(double x_, double y_, double z_) noexcept : x(x_), y(y_), z(z_) {}
	[[nodiscard]] constexpr Vec3d operator+(const Vec3d &o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
	[[nodiscard]] constexpr Vec3d operator-(const Vec3d &o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
	[[nodiscard]] constexpr Vec3d operator*(double s) const noexcept { return {x * s, y * s, z * s}; }
	[[nodiscard]] constexpr Vec3d operator/(double s) const noexcept { return {x / s, y / s, z / s}; }
	[[nodiscard]] constexpr double Dot(const Vec3d &o) const noexcept { return x * o.x + y * o.y + z * o.z; }
	[[nodiscard]] constexpr Vec3d Cross(const Vec3d &o) const noexcept {
		return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
	}
	[[nodiscard]] constexpr double LengthSq() const noexcept { return Dot(*this); }
	[[nodiscard]] double Length() const noexcept { return std::sqrt(LengthSq()); }
	[[nodiscard]] Vec3d Normalized() const noexcept {
		const double length = Length();
		return length > 1e-15 ? *this / length : Vec3d{};
	}
};

struct PlaneFrame {
	Vec3d origin;
	Vec3d u{1.0, 0.0, 0.0};
	Vec3d v{0.0, 0.0, -1.0};
	Vec3d normal{0.0, 1.0, 0.0};

	/// Plan passant par `origin`, de normale `normal` : u est +X projeté sur le plan (ou +Z si
	/// la normale est presque +X), v = normal × u, comme les plans de travail de SketchUp.
	[[nodiscard]] static PlaneFrame FromOriginNormal(const Vec3d &origin, const Vec3d &normal);
	/// Plan d'origine, d'axes u et v (normale = u × v normalisé).
	[[nodiscard]] static PlaneFrame FromOriginAxes(const Vec3d &origin, const Vec3d &u, const Vec3d &v);

	[[nodiscard]] Vec3d ToWorld(const Vec2d &p) const noexcept { return origin + u * p.x + v * p.y; }
	[[nodiscard]] Vec2d ToPlane(const Vec3d &p) const noexcept {
		const Vec3d d = p - origin;
		return {d.Dot(u), d.Dot(v)};
	}
	/// Intersection du rayon (origine, direction) avec le plan ; NONE si parallèle ou derrière.
	[[nodiscard]] Option<Vec2d> IntersectRay(const Vec3d &rayOrigin, const Vec3d &rayDirection) const noexcept;
};

} // namespace modeling::sketch
