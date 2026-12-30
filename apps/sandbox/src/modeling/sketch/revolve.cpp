// Définitions de modeling/sketch/revolve.hpp : révolution d'un contour fermé autour de l'axe
// local v (u = 0), complète ou partielle (capuchons de début et de fin). Chaque face est
// orientée vers l'extérieur à partir de la normale 2D de son arête génératrice.
#include "sandbox/modeling/sketch/revolve.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include <sandbox/modeling/features/topology.hpp>

namespace modeling::sketch {

Result<Model, String> RevolveProfile(const Profile &profile, const PlaneFrame &plane,
									 const RevolveProfileOptions &options) {
	if (profile.outer.points.size() < 3)
		return Err(sandbox::Phrase("sandbox.msg.revolve.degenerate.contour"));
	if (profile.area <= 1e-18)
		return Err(sandbox::Phrase("sandbox.msg.revolve.zero.area"));
	if (!profile.holes.empty())
		return Err(sandbox::Phrase("sandbox.msg.revolve.profiles.with.holes.are.not.supported"));
	constexpr double fullTurn = 2.0 * std::numbers::pi;
	if (options.angle <= 1e-9)
		return Err(sandbox::Phrase("sandbox.msg.revolve.zero.or.negative.angle"));
	const double sweep = std::min(options.angle, fullTurn);
	const bool full = sweep >= fullTurn - 1e-6;

	const size_t pointCount = profile.outer.points.size();
	std::vector<double> radii(pointCount);
	double maxRadius = 0.0;
	for (size_t i = 0; i < pointCount; ++i) {
		const double x = profile.outer.points[i].x;
		if (x < -1e-7)
			return Err(sandbox::Phrase("sandbox.msg.revolve.the.profile.must.stay.on.the.positive"));
		radii[i] = std::max(0.0, x);
		maxRadius = std::max(maxRadius, radii[i]);
	}
	if (maxRadius <= 1e-9)
		return Err(sandbox::Phrase("sandbox.msg.revolve.the.profile.lies.on.the.axis"));

	const int segments = std::max(options.segments, 3);
	const Vec3d axis = plane.v.Normalized();
	const Vec3d radial = plane.u.Normalized();
	const Vec3d tangent = axis.Cross(radial).Normalized(); // second axe radial, autour de `axis`
	const auto toVec3 = [](const Vec3d &v) {
		return Vec3{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
	};
	const Vec3 axisF = toVec3(axis);
	const Vec3 radialF = toVec3(radial);
	const Vec3 tangentF = toVec3(tangent);

	Model model;
	const size_t ringCount = full ? static_cast<size_t>(segments) : static_cast<size_t>(segments) + 1;
	std::vector<std::vector<VertexId>> rings(pointCount, std::vector<VertexId>(ringCount));
	for (size_t p = 0; p < pointCount; ++p) {
		const double height = profile.outer.points[p].y;
		for (size_t s = 0; s < ringCount; ++s) {
			const double angle = sweep * static_cast<double>(s) / static_cast<double>(segments);
			const Vec3d position =
				plane.origin + axis * height + (radial * std::cos(angle) + tangent * std::sin(angle)) * radii[p];
			rings[p][s] = model.AddVertex(toVec3(position));
		}
	}

	bool anyFace = false;
	for (size_t p = 0; p < pointCount; ++p) {
		const size_t nextPoint = (p + 1) % pointCount;
		const double dr = radii[nextPoint] - radii[p];
		const double dy = profile.outer.points[nextPoint].y - profile.outer.points[p].y;
		if (std::fabs(dr) <= 1e-12 && std::fabs(dy) <= 1e-12)
			continue;
		// Nom des facettes de ce côté : courbe d'esquisse, puis rang du côté et de la facette.
		uint32_t rank = 0;
		const bool named = options.feature != 0 && profile.outer.edgeSources.size() == pointCount;
		for (size_t q = 0; named && q < p; ++q)
			rank += profile.outer.edgeSources[q] == profile.outer.edgeSources[p] ? 1u : 0u;
		for (int s = 0; s < segments; ++s) {
			const size_t s1 = static_cast<size_t>(s);
			const size_t s2 = full ? static_cast<size_t>((s + 1) % segments) : static_cast<size_t>(s + 1);
			const VertexId quad[4] = {rings[p][s1], rings[nextPoint][s1], rings[nextPoint][s2], rings[p][s2]};
			Loop clean;
			for (const VertexId v : quad)
				if (std::find(clean.begin(), clean.end(), v) == clean.end())
					clean.push_back(v);
			if (clean.size() < 3)
				continue;
			std::vector<Vec3> positions;
			positions.reserve(clean.size());
			for (const VertexId v : clean)
				positions.push_back(model.Position(v));
			// Normale extérieure de l'arête génératrice (dr, dy) dans le demi-plan radial :
			// n2D = (dy, −dr) → n3D = e_r · dy − axe · dr, évaluée au milieu du segment angulaire.
			const double mid = sweep * (static_cast<double>(s) + 0.5) / static_cast<double>(segments);
			const Vec3 radialMid =
				radialF * static_cast<float>(std::cos(mid)) + tangentF * static_cast<float>(std::sin(mid));
			const Vec3 outward = radialMid * static_cast<float>(dy) - axisF * static_cast<float>(dr);
			if (NewellNormal(positions).Dot(outward) < 0.f)
				std::reverse(clean.begin(), clean.end());
			const uint64_t tag = named ? features::PackFaceName({options.feature, features::FaceRole::Side,
																 uint32_t(profile.outer.edgeSources[p]),
																 rank * 512u + static_cast<uint32_t>(s)})
									   : 0;
			if (Option<FaceId> face = model.AddFaceFromVertices(clean, {}, FaceOptions{.material = options.material, .tag = tag});
				face.IsSome())
				anyFace = true;
		}
	}

	// Révolution partielle : section de départ et section d'arrivée ferment le solide.
	if (!full) {
		const auto addCap = [&](size_t ring, const Vec3 &outward, features::FaceRole role) {
			Loop loop;
			loop.reserve(pointCount);
			for (size_t p = 0; p < pointCount; ++p)
				loop.push_back(rings[p][ring]);
			Option<FaceId> cap = model.AddFaceFromVertices(
				loop, {}, FaceOptions{.material = options.material, .tag = features::PackFaceName({options.feature, role, 0, 0})});
			if (cap.IsSome() && model.Faces()[cap.Unwrap()].normal.Dot(outward) < 0.f)
				model.FlipFace(cap.Unwrap());
			if (cap.IsSome())
				anyFace = true;
		};
		addCap(0, tangentF * -1.f, features::FaceRole::StartCap);
		const Vec3 endTangent =
			radialF * static_cast<float>(-std::sin(sweep)) + tangentF * static_cast<float>(std::cos(sweep));
		addCap(static_cast<size_t>(segments), endTangent, features::FaceRole::EndCap);
	}

	if (!anyFace || model.FaceCount() == 0)
		return Err(sandbox::Phrase("sandbox.msg.revolve.empty.solid"));
	if (options.feature != 0)
		features::SoftenCurvedFaces(model);
	return Ok(std::move(model));
}

} // namespace modeling::sketch
