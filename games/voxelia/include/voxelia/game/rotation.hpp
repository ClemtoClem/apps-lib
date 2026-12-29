#pragma once
/// @file rotation.hpp
/// @brief Rotations du dessin des personnages et des véhicules (matrices colonne-majeure).
#include <cmath>

#include <math/math.hpp>

namespace voxelia {

/// Matrice de rotation autour de Y (colonne-majeure).
inline math::FMatrix4 RotationY(float yaw) {
	math::FMatrix4 m = math::FMatrix4::Identity();
	m.m[0][0] = std::cos(yaw);
	m.m[0][2] = std::sin(yaw);
	m.m[2][0] = -std::sin(yaw);
	m.m[2][2] = std::cos(yaw);
	return m;
}

/// Rotation d'Euler (radians, X puis Y puis Z — convention de `voxel::RotateEulerXYZ`).
inline math::FMatrix4 RotationXYZ(const math::FVector3 &r) {
	const float cx = std::cos(r.x), sx = std::sin(r.x);
	const float cy = std::cos(r.y), sy = std::sin(r.y);
	const float cz = std::cos(r.z), sz = std::sin(r.z);
	math::FMatrix4 m = math::FMatrix4::Identity();
	// Rz · Ry · Rx (colonne-majeure ; Rx appliquée en premier).
	m.m[0][0] = cy * cz;
	m.m[0][1] = cy * sz;
	m.m[0][2] = -sy;
	m.m[1][0] = sx * sy * cz - cx * sz;
	m.m[1][1] = sx * sy * sz + cx * cz;
	m.m[1][2] = sx * cy;
	m.m[2][0] = cx * sy * cz + sx * sz;
	m.m[2][1] = cx * sy * sz - sx * cz;
	m.m[2][2] = cx * cy;
	return m;
}

} // namespace voxelia
