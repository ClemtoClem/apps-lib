// Définitions de modeling/sketch/extrude.hpp
#include "sandbox/modeling/sketch/extrude.hpp"

#include "sandbox/phrase.hpp"

#include <cmath>
#include <vector>

#include <sandbox/modeling/features/topology.hpp>
#include <sandbox/modeling/operations.hpp>

namespace modeling::sketch {

namespace {

/// Nomme les faces de l'extrusion : départ (plan de l'esquisse), arrivée, et un flanc par côté
/// du profil, désigné par sa courbe et son rang parmi les côtés de cette courbe.
void NameFaces(Model &model, const Profile &profile, const PlaneFrame &plane, double height, uint32_t feature) {
	const auto toF = [](const Vec3d &v) {
		return Vec3{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
	};
	struct Side {
		Vec3 middle;
		uint64_t tag;
	};
	std::vector<Side> sides;
	const auto addLoop = [&](const ProfileLoop &loop) {
		for (size_t i = 0; i < loop.points.size() && loop.edgeSources.size() == loop.points.size(); ++i) {
			uint32_t rank = 0;
			for (size_t j = 0; j < i; ++j)
				rank += loop.edgeSources[j] == loop.edgeSources[i] ? 1u : 0u;
			const Vec2d m = (loop.points[i] + loop.points[(i + 1) % loop.points.size()]) * 0.5;
			sides.push_back({toF(plane.ToWorld(m) + plane.normal * (height * 0.5)),
							 features::PackFaceName({feature, features::FaceRole::Side, uint32_t(loop.edgeSources[i]), rank})});
		}
	};
	addLoop(profile.outer);
	for (const ProfileLoop &hole : profile.holes)
		addLoop(hole);
	const Vec3 normal = toF(plane.normal), origin = toF(plane.origin);
	for (size_t f = 0; f < model.Faces().size(); ++f) {
		if (!model.IsAlive(FaceId(f)))
			continue;
		const PlaneInfo face = model.FacePlane(FaceId(f));
		uint64_t tag = 0;
		if (std::fabs(face.normal.Dot(normal)) > 0.5f) {
			const bool start = std::fabs((face.origin - origin).Dot(normal)) < std::fabs(static_cast<float>(height)) * 0.5f;
			tag = features::PackFaceName({feature, start ? features::FaceRole::StartCap : features::FaceRole::EndCap, 0, 0});
		} else {
			// Des côtés alignés partagent un même flanc : il prend le plus petit de leurs noms.
			for (const Side &side : sides)
				if ((tag == 0 || side.tag < tag) && std::fabs(face.Distance(side.middle)) < 1e-4f &&
					model.FaceContains(FaceId(f), side.middle, 1e-4f))
					tag = side.tag;
		}
		model.Faces()[f].tag = tag;
	}
	features::SoftenCurvedFaces(model);
}

} // namespace

Result<Model, String> ExtrudeProfile(const Profile &profile, const PlaneFrame &plane, double height,
									 const ExtrudeOptions &options) {
	if (profile.outer.points.size() < 3)
		return Err(sandbox::Phrase("sandbox.msg.profile.degenerate.outer.contour"));
	if (profile.area <= 1e-18)
		return Err(sandbox::Phrase("sandbox.msg.profile.zero.area"));
	if (std::fabs(height) <= 1e-9)
		return Err(sandbox::Phrase("sandbox.msg.profile.zero.extrusion.height"));

	// Hauteur négative : la base est placée en dessous, l'extrusion remonte vers le plan.
	const Vec3d origin = plane.origin + plane.normal * (height < 0.0 ? height : 0.0);
	const auto world = [&](const Vec2d &p) -> Vec3 {
		const Vec3d w = origin + plane.u * p.x + plane.v * p.y;
		return Vec3{static_cast<float>(w.x), static_cast<float>(w.y), static_cast<float>(w.z)};
	};
	std::vector<Vec3> outer;
	outer.reserve(profile.outer.points.size());
	for (const Vec2d &p : profile.outer.points)
		outer.push_back(world(p));
	std::vector<std::vector<Vec3>> holes;
	holes.reserve(profile.holes.size());
	for (const ProfileLoop &hole : profile.holes) {
		std::vector<Vec3> loop;
		loop.reserve(hole.points.size());
		for (const Vec2d &p : hole.points)
			loop.push_back(world(p));
		holes.push_back(std::move(loop));
	}

	Model model;
	const Option<FaceId> base = model.AddFace(outer, holes, FaceOptions{options.material});
	if (!base)
		return Err(sandbox::Phrase("sandbox.msg.profile.the.base.face.cannot.be.created.non"));
	const Vec3 normal{static_cast<float>(plane.normal.x), static_cast<float>(plane.normal.y),
					  static_cast<float>(plane.normal.z)};
	if (model.Faces()[base.Unwrap()].normal.Dot(normal) < 0.f)
		model.FlipFace(base.Unwrap());

	const Result<FaceId, String> pushed =
		PushPull(model, base.Unwrap(), static_cast<float>(std::fabs(height)));
	if (pushed.IsError())
		return Err(String("profil : ") + pushed.Error());
	if (options.feature != 0)
		NameFaces(model, profile, plane, height, options.feature);
	return Ok(std::move(model));
}

} // namespace modeling::sketch
