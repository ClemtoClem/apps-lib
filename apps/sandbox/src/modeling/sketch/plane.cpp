// Définitions de modeling/sketch/plane.hpp
#include "sandbox/modeling/sketch/plane.hpp"

namespace modeling::sketch {

PlaneFrame PlaneFrame::FromOriginNormal(const Vec3d &origin, const Vec3d &normal) {
	const Vec3d n = normal.Normalized();
	Vec3d axis{1.0, 0.0, 0.0};
	if (std::fabs(n.Dot(axis)) > 0.9)
		axis = {0.0, 0.0, 1.0};
	Vec3d projected = axis - n * axis.Dot(n);
	if (projected.Length() < 1e-9) {
		axis = {0.0, 0.0, 1.0};
		projected = axis - n * axis.Dot(n);
	}
	PlaneFrame frame;
	frame.origin = origin;
	frame.normal = n;
	frame.u = projected.Normalized();
	frame.v = n.Cross(frame.u).Normalized();
	return frame;
}

PlaneFrame PlaneFrame::FromOriginAxes(const Vec3d &origin, const Vec3d &u, const Vec3d &v) {
	PlaneFrame frame;
	frame.origin = origin;
	frame.u = u.Normalized();
	const Vec3d normal = frame.u.Cross(v).Normalized();
	frame.normal = normal;
	frame.v = normal.Cross(frame.u).Normalized();
	return frame;
}

Option<Vec2d> PlaneFrame::IntersectRay(const Vec3d &rayOrigin, const Vec3d &rayDirection) const noexcept {
	const double denominator = rayDirection.Dot(normal);
	if (std::fabs(denominator) < 1e-12)
		return NONE;
	const double t = (origin - rayOrigin).Dot(normal) / denominator;
	if (t < 0.0)
		return NONE;
	return Some(ToPlane(rayOrigin + rayDirection * t));
}

} // namespace modeling::sketch
