#include "voxelia/studio/model_tools.hpp"
#include "voxelia/studio/parameters.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <iterator>

namespace voxelia::studio {

namespace {
constexpr std::array<CollisionTemplateInfo, size_t(CollisionTemplate::Count)> kTemplates{{
	{CollisionTemplate::FullCube, "studio.collision.template.cube", "studio.collision.template.cube.desc"},
	{CollisionTemplate::Slab, "studio.collision.template.slab", "studio.collision.template.slab.desc"},
	{CollisionTemplate::SlopePosZ, "studio.collision.template.slope.posz", "studio.collision.template.slope.posz.desc"},
	{CollisionTemplate::SlopeNegZ, "studio.collision.template.slope.negz", "studio.collision.template.slope.negz.desc"},
	{CollisionTemplate::SlopePosX, "studio.collision.template.slope.posx", "studio.collision.template.slope.posx.desc"},
	{CollisionTemplate::SlopeNegX, "studio.collision.template.slope.negx", "studio.collision.template.slope.negx.desc"},
	{CollisionTemplate::SlopeHalf, "studio.collision.template.slope.half", "studio.collision.template.slope.half.desc"},
	{CollisionTemplate::SlopeQuarter, "studio.collision.template.slope.quarter", "studio.collision.template.slope.quarter.desc"},
	{CollisionTemplate::SlopeCorner, "studio.collision.template.slope.corner", "studio.collision.template.slope.corner.desc"},
	{CollisionTemplate::Pillar, "studio.collision.template.pillar", "studio.collision.template.pillar.desc"},
}};

float AxisOf(const math::FVector3 &v, int axis) noexcept { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
float &Axis(math::FVector3 &v, int axis) noexcept { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

bool ValidBox(const voxel::Model &model, int part, int box) noexcept {
	return part >= 0 && size_t(part) < model.parts.size() && box >= 0 && size_t(box) < model.parts[size_t(part)].boxes.size();
}

voxel::ModelBox UnitBox(float x0, float y0, float z0, float x1, float y1, float z1, float scale) {
	voxel::ModelBox b;
	b.from = {x0 * scale, y0 * scale, z0 * scale};
	b.size = {(x1 - x0) * scale, (y1 - y0) * scale, (z1 - z0) * scale};
	return b;
}

/// Boîte triangulaire de `height` de haut, posée au fond du bloc.
voxel::ModelBox Wedge(std::string_view cut, float height) {
	voxel::ModelBox b = UnitBox(-0.5f, -0.5f, -0.5f, 0.5f, -0.5f + height, 0.5f, 1.f);
	b.cuts[0] = *voxel::CutFromName(cut);
	return b;
}
} // namespace

std::span<const CollisionTemplateInfo> CollisionTemplates() noexcept { return kTemplates; }

std::vector<voxel::ModelBox> MakeCollisionTemplate(CollisionTemplate t, const voxel::Model &model) {
	(void)model;
	const float k = 1.f; // collision d'un bloc : coordonnées relatives au centre du bloc
	std::vector<voxel::ModelBox> out;
	switch (t) {
	case CollisionTemplate::FullCube: out.push_back(UnitBox(-0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f, k)); break;
	case CollisionTemplate::Slab: out.push_back(UnitBox(-0.5f, -0.5f, -0.5f, 0.5f, 0.f, 0.5f, k)); break;
	case CollisionTemplate::SlopePosZ: out.push_back(Wedge("up north", 1.f)); break;
	case CollisionTemplate::SlopeNegZ: out.push_back(Wedge("up south", 1.f)); break;
	case CollisionTemplate::SlopePosX: out.push_back(Wedge("up west", 1.f)); break;
	case CollisionTemplate::SlopeNegX: out.push_back(Wedge("up east", 1.f)); break;
	case CollisionTemplate::SlopeHalf: out.push_back(Wedge("up north", 0.5f)); break;
	case CollisionTemplate::SlopeQuarter: out.push_back(Wedge("up north", 0.25f)); break;
	case CollisionTemplate::SlopeCorner:
		out.push_back(Wedge("up north", 1.f));
		out.back().cuts[1] = *voxel::CutFromName("up west");
		break;
	case CollisionTemplate::Pillar: out.push_back(UnitBox(-0.25f, -0.5f, -0.25f, 0.25f, 0.5f, 0.25f, k)); break;
	case CollisionTemplate::Count: break;
	}
	return out;
}

voxel::ModelBox CollisionFromBox(const voxel::ModelBox &box) {
	voxel::ModelBox out;
	out.from = box.from;
	out.size = box.size;
	out.visible = true;
	return out;
}

bool ExtrudeFace(voxel::Model &model, int part, int box, voxel::BoxFace face, float thickness, int *outPart, int *outBox) {
	if (!ValidBox(model, part, box) || !std::isfinite(thickness) || thickness <= 1e-5f)
		return false;
	const voxel::ModelBox &src = model.parts[size_t(part)].boxes[size_t(box)];
	voxel::ModelBox created = src;
	switch (face) {
	case voxel::BoxFace::PosX: created.from.x = src.from.x + src.size.x; created.size.x = thickness; break;
	case voxel::BoxFace::NegX: created.from.x = src.from.x - thickness; created.size.x = thickness; break;
	case voxel::BoxFace::PosY: created.from.y = src.from.y + src.size.y; created.size.y = thickness; break;
	case voxel::BoxFace::NegY: created.from.y = src.from.y - thickness; created.size.y = thickness; break;
	case voxel::BoxFace::PosZ: created.from.z = src.from.z + src.size.z; created.size.z = thickness; break;
	case voxel::BoxFace::NegZ: created.from.z = src.from.z - thickness; created.size.z = thickness; break;
	default: return false;
	}
	auto &boxes = model.parts[size_t(part)].boxes;
	boxes.push_back(created);
	if (outPart)
		*outPart = part;
	if (outBox)
		*outBox = int(boxes.size()) - 1;
	return true;
}

bool InsetExtrudeFace(voxel::Model &model, int part, int box, voxel::BoxFace face, float margin, float thickness, int *outPart, int *outBox) {
	if (!ValidBox(model, part, box) || !std::isfinite(thickness) || thickness <= 1e-5f)
		return false;
	if (!std::isfinite(margin) || margin <= 1e-5f)
		return ExtrudeFace(model, part, box, face, thickness, outPart, outBox);
	const int axis = int(face) / 2; // 0 X, 1 Y, 2 Z
	const bool positive = (int(face) % 2) == 0;
	const math::FVector3 &src = model.parts[size_t(part)].boxes[size_t(box)].from;
	const math::FVector3 size = model.parts[size_t(part)].boxes[size_t(box)].size;
	float m = margin;
	for (int a = 0; a < 3; ++a)
		if (a != axis)
			m = std::min(m, std::max(0.f, AxisOf(size, a) * 0.45f));
	voxel::ModelBox created = model.parts[size_t(part)].boxes[size_t(box)];
	for (int a = 0; a < 3; ++a)
		if (a != axis) {
			Axis(created.from, a) = AxisOf(src, a) + m;
			Axis(created.size, a) = std::max(1e-4f, AxisOf(size, a) - 2.f * m);
		}
	const float plane = positive ? AxisOf(src, axis) + AxisOf(size, axis) : AxisOf(src, axis);
	Axis(created.from, axis) = positive ? plane : plane - thickness;
	Axis(created.size, axis) = thickness;
	// Une marge trop grande sur une face minuscule garde une section utile minimale.
	bool valid = true;
	for (int a = 0; a < 3; ++a)
		valid = valid && AxisOf(created.size, a) > 1e-5f;
	if (!valid)
		return false;
	auto &boxes = model.parts[size_t(part)].boxes;
	boxes.push_back(created);
	if (outPart)
		*outPart = part;
	if (outBox)
		*outBox = int(boxes.size()) - 1;
	return true;
}

bool PushPullFace(voxel::Model &model, int part, int box, voxel::BoxFace face, float distance, int *outPart, int *outBox) {
	if (!ValidBox(model, part, box) || !std::isfinite(distance) || std::fabs(distance) <= 1e-5f)
		return false;
	if (distance > 0.f)
		return ExtrudeFace(model, part, box, face, distance, outPart, outBox);
	const int axis = int(face) / 2;
	const bool positive = (int(face) % 2) == 0;
	voxel::ModelBox &b = model.parts[size_t(part)].boxes[size_t(box)];
	float &size = Axis(b.size, axis);
	float &from = Axis(b.from, axis);
	const float minSize = std::min(1e-3f, size * 0.5f);
	const float d = std::min(-distance, size - minSize);
	if (d <= 1e-5f)
		return false;
	size -= d;
	if (!positive)
		from += d;
	return true;
}

bool SplitBox(voxel::Model &model, int part, int box, int axis, float ratio, int *outSecondPart, int *outSecondBox) {
	if (!ValidBox(model, part, box) || axis < 0 || axis > 2 || !std::isfinite(ratio))
		return false;
	ratio = std::clamp(ratio, 0.01f, 0.99f);
	voxel::ModelBox &b = model.parts[size_t(part)].boxes[size_t(box)];
	const float length = AxisOf(b.size, axis);
	if (length <= 1e-5f)
		return false;
	voxel::ModelBox second = b;
	const float firstLen = length * ratio;
	Axis(b.size, axis) = firstLen;
	Axis(second.from, axis) = AxisOf(b.from, axis) + firstLen;
	Axis(second.size, axis) = length - firstLen;
	auto &boxes = model.parts[size_t(part)].boxes;
	boxes.push_back(second);
	if (outSecondPart)
		*outSecondPart = part;
	if (outSecondBox)
		*outSecondBox = int(boxes.size()) - 1;
	return true;
}

bool MirrorBox(voxel::Model &model, int part, int box, int axis, bool duplicate, int *outPart, int *outBox) {
	if (!ValidBox(model, part, box) || axis < 0 || axis > 2)
		return false;
	const voxel::ModelBox src = model.parts[size_t(part)].boxes[size_t(box)];
	const float lo = AxisOf(src.from, axis), hi = lo + AxisOf(src.size, axis);
	const float mirrorFrom = -hi;
	if (duplicate && std::fabs(mirrorFrom - lo) <= 1e-5f)
		return false; // déjà centrée sur le plan : une copie se superposerait exactement
	voxel::ModelBox result = src;
	Axis(result.from, axis) = mirrorFrom;
	MirrorCuts(result.cuts, axis);
	// Faces placées à la main : celles de l'axe s'échangent, les autres se retournent.
	std::swap(result.faces[size_t(axis) * 2], result.faces[size_t(axis) * 2 + 1]);
	for (size_t f = 0; f < 6; ++f)
		if (std::optional<voxel::FaceUv> &uv = result.faces[f]) {
			if (axis == 1 && f / 2 == 1)
				continue; // dessus et dessous ont leurs coins dans le même ordre : l'échange suffit
			const bool vertical = axis == 1 || (axis == 2 && f / 2 == 1);
			vertical ? std::swap(uv->rect.v0, uv->rect.v1) : std::swap(uv->rect.u0, uv->rect.u1);
			uv->turns = uint8_t((4 - uv->turns) & 3);
		}
	if (duplicate) {
		auto &boxes = model.parts[size_t(part)].boxes;
		boxes.push_back(result);
		if (outPart)
			*outPart = part;
		if (outBox)
			*outBox = int(boxes.size()) - 1;
	} else {
		model.parts[size_t(part)].boxes[size_t(box)] = result;
	}
	return true;
}

math::FVector3 ToPartSpace(const voxel::Model &model, int part, const math::FVector3 &world) {
	const math::FVector3 p = world * model.unitsPerBlock;
	if (part < 0 || size_t(part) >= model.parts.size())
		return p;
	const voxel::ModelPart &at = model.parts[size_t(part)];
	// `RotateEuler` tourne en X, puis Y, puis Z : l'inverse défait dans l'autre sens.
	math::FVector3 v = voxel::RotateEuler(p - at.pivot, {0, 0, -at.rotation.z});
	v = voxel::RotateEuler(v, {0, -at.rotation.y, 0});
	return voxel::RotateEuler(v, {-at.rotation.x, 0, 0}) + at.pivot;
}

math::FVector3 FromPartSpace(const voxel::Model &model, int part, const math::FVector3 &local) {
	if (part < 0 || size_t(part) >= model.parts.size())
		return local * (1.f / model.unitsPerBlock);
	const voxel::ModelPart &at = model.parts[size_t(part)];
	return (voxel::RotateEuler(local - at.pivot, at.rotation) + at.pivot) * (1.f / model.unitsPerBlock);
}

std::vector<SnapLine> SnapLines(const voxel::Model &model, int part, int axis, std::span<const math::FVector3> guides) {
	std::vector<SnapLine> out;
	if (part >= 0 && size_t(part) < model.parts.size())
		for (const voxel::ModelBox &b : model.parts[size_t(part)].boxes) {
			const float lo = AxisOf(b.from, axis), hi = AxisOf(b.To(), axis);
			out.push_back({lo, SnapKind::Edge});
			out.push_back({hi, SnapKind::Edge});
			out.push_back({(lo + hi) * 0.5f, SnapKind::Middle});
		}
	for (const math::FVector3 &g : guides)
		out.push_back({AxisOf(g, axis), SnapKind::Guide});
	return out;
}

SnapLine SnapValue(float value, float grid, float reach, std::span<const SnapLine> lines) {
	SnapLine best{value, SnapKind::Free};
	float distance = reach;
	for (const SnapLine &l : lines) {
		const float d = std::fabs(l.value - value);
		// À distance égale, un bord l'emporte sur un milieu.
		if (d < distance - 1e-5f || (d <= distance + 1e-5f && best.kind == SnapKind::Middle && l.kind == SnapKind::Edge)) {
			best = l;
			distance = d;
		}
	}
	if (best.kind == SnapKind::Free && grid > 0.f)
		best = {std::round(value / grid) * grid, SnapKind::Grid};
	return best;
}

std::vector<voxel::ModelBox> SubtractBox(const voxel::ModelBox &box, const math::FVector3 &lo, const math::FVector3 &hi) {
	math::FVector3 a = box.from, b = box.To(), cutLo, cutHi;
	for (int k = 0; k < 3; ++k) {
		cutLo[k] = std::max(a[k], lo[k]);
		cutHi[k] = std::min(b[k], hi[k]);
		if (cutHi[k] - cutLo[k] <= 1e-5f)
			return {box};
	}
	std::vector<voxel::ModelBox> out;
	const auto piece = [&](const math::FVector3 &from, const math::FVector3 &to) {
		voxel::ModelBox p = box;
		p.from = from;
		p.size = to - from;
		p.faces = {}; // l'image de la face entière n'irait plus au morceau
		out.push_back(std::move(p));
	};
	for (int k : {1, 0, 2}) // dessous et dessus d'abord : de grandes dalles plutôt que des lamelles
		for (const bool upper : {false, true}) {
			if (upper ? b[k] - cutHi[k] <= 1e-5f : cutLo[k] - a[k] <= 1e-5f)
				continue;
			math::FVector3 from = a, to = b;
			(upper ? from : to)[k] = upper ? cutHi[k] : cutLo[k];
			piece(from, to);
			(upper ? b : a)[k] = upper ? cutHi[k] : cutLo[k];
		}
	return out;
}

std::vector<Volume> ShapeVolumes(SketchShape shape, const math::FVector3 &lo, const math::FVector3 &hi, int axis, float step, bool fromTop, int slope,
								 bool rising) {
	const math::FVector3 size = hi - lo;
	if (shape == SketchShape::Box || size.x <= 1e-5f || size.y <= 1e-5f || size.z <= 1e-5f)
		return {{lo, hi}};
	const auto cells = [&](int k, int most) { return std::clamp(int(std::lround(size[k] / std::max(step, 1e-4f))), 1, most); };
	std::vector<Volume> out;
	// Ajoute une tranche ; elle prolonge la précédente si seule sa position le long de `along` change.
	const auto push = [&](const Volume &v, int along, size_t first) {
		if (out.size() > first) {
			Volume &last = out.back();
			bool same = std::fabs(last.hi[along] - v.lo[along]) < 1e-4f;
			for (int k = 0; k < 3; ++k)
				same = same && (k == along || (std::fabs(last.lo[k] - v.lo[k]) < 1e-5f && std::fabs(last.hi[k] - v.hi[k]) < 1e-5f));
			if (same) {
				last.hi[along] = v.hi[along];
				return;
			}
		}
		out.push_back(v);
	};
	if (shape == SketchShape::Ramp) {
		const int n = std::min(cells(slope, 16), cells(axis, 16));
		for (int i = 0; i < n; ++i) {
			Volume v{lo, hi};
			v.lo[slope] = lo[slope] + size[slope] * float(i) / float(n);
			v.hi[slope] = lo[slope] + size[slope] * float(i + 1) / float(n);
			const float height = size[axis] * float(rising ? i + 1 : n - i) / float(n);
			if (fromTop)
				v.lo[axis] = hi[axis] - height;
			else
				v.hi[axis] = lo[axis] + height;
			out.push_back(v);
		}
		return out;
	}
	const int p = (axis + 1) % 3, q = (axis + 2) % 3, most = shape == SketchShape::Sphere ? 12 : 16;
	const int np = cells(p, most), nq = cells(q, most);
	// Marge (en cases) de chaque côté d'une corde à la hauteur du centre de la case `i`.
	const auto inset = [](int i, int n, int width) {
		const float t = (float(i) + 0.5f) / float(n) * 2.f - 1.f;
		return std::min(int(std::lround((1.f - std::sqrt(std::max(0.f, 1.f - t * t))) * 0.5f * float(width))), (width - 1) / 2);
	};
	const auto disc = [&](float from, float to, int marginP, int marginQ) {
		const size_t first = out.size();
		const int wp = np - 2 * marginP, wq = nq - 2 * marginQ;
		for (int i = 0; i < wp; ++i) {
			const int m = marginQ + inset(i, wp, wq);
			Volume v;
			v.lo[axis] = from;
			v.hi[axis] = to;
			v.lo[p] = lo[p] + size[p] * float(marginP + i) / float(np);
			v.hi[p] = lo[p] + size[p] * float(marginP + i + 1) / float(np);
			v.lo[q] = lo[q] + size[q] * float(m) / float(nq);
			v.hi[q] = hi[q] - size[q] * float(m) / float(nq);
			push(v, p, first);
		}
	};
	if (shape == SketchShape::Cylinder) {
		disc(lo[axis], hi[axis], 0, 0);
		return out;
	}
	const int na = cells(axis, most);
	for (int i = 0; i < na;) {
		const int mp = inset(i, na, np), mq = inset(i, na, nq);
		int end = i + 1;
		while (end < na && inset(end, na, np) == mp && inset(end, na, nq) == mq)
			++end;
		disc(lo[axis] + size[axis] * float(i) / float(na), lo[axis] + size[axis] * float(end) / float(na), mp, mq);
		i = end;
	}
	return out;
}

void MergeBoxes(std::vector<voxel::ModelBox> &boxes) {
	const auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
	const auto join = [&](voxel::ModelBox &a, const voxel::ModelBox &b) {
		if (a.uv != b.uv || a.inflate != b.inflate || a.mirror != b.mirror || a.visible != b.visible || a.extra != b.extra || a.faces != b.faces)
			return false;
		int along = -1;
		for (int k = 0; k < 3; ++k)
			if (!near(a.from[k], b.from[k]) || !near(a.size[k], b.size[k])) {
				if (along >= 0)
					return false;
				along = k;
			}
		if (along < 0 || !(near(a.To()[along], b.from[along]) || near(b.To()[along], a.from[along])))
			return false;
		a.from[along] = std::min(a.from[along], b.from[along]);
		a.size[along] += b.size[along];
		return true;
	};
	for (bool again = true; again;) {
		again = false;
		for (size_t i = 0; i < boxes.size(); ++i)
			for (size_t j = i + 1; j < boxes.size();)
				if (join(boxes[i], boxes[j])) {
					boxes.erase(boxes.begin() + std::ptrdiff_t(j));
					again = true;
				} else {
					++j;
				}
	}
}

bool CutVolumes(voxel::Model &model, int part, std::span<const Volume> volumes) {
	if (part < 0 || size_t(part) >= model.parts.size())
		return false;
	std::vector<voxel::ModelBox> next;
	bool changed = false;
	for (const voxel::ModelBox &b : model.parts[size_t(part)].boxes) {
		std::vector<voxel::ModelBox> pieces{b};
		bool touched = false;
		for (const Volume &v : volumes) {
			std::vector<voxel::ModelBox> rest;
			for (const voxel::ModelBox &piece : pieces) {
				std::vector<voxel::ModelBox> cut = SubtractBox(piece, v.lo, v.hi);
				touched = touched || cut.size() != 1 || cut[0].from != piece.from || cut[0].size != piece.size;
				rest.insert(rest.end(), std::make_move_iterator(cut.begin()), std::make_move_iterator(cut.end()));
			}
			pieces = std::move(rest);
		}
		if (touched)
			MergeBoxes(pieces);
		changed = changed || touched;
		next.insert(next.end(), std::make_move_iterator(pieces.begin()), std::make_move_iterator(pieces.end()));
	}
	if (changed)
		model.parts[size_t(part)].boxes = std::move(next);
	return changed;
}

bool CutVolume(voxel::Model &model, int part, const math::FVector3 &lo, const math::FVector3 &hi) {
	const Volume v{lo, hi};
	return CutVolumes(model, part, {&v, 1});
}

int CopyShifted(voxel::Model &model, int part, int box, const math::FVector3 &delta, int count) {
	if (part >= 0 && box < 0) {
		if (size_t(part) >= model.parts.size())
			return -1;
		const int first = int(model.parts.size());
		const voxel::ModelPart source = model.parts[size_t(part)];
		// Une copie de « connect_nord » n'est pas une connexion : elle rejoint la forme de base.
		const std::string base = source.name.starts_with("connect_") ? source.name.substr(8) : source.name;
		for (int i = 1, number = 2; i <= count; ++i) {
			const math::FVector3 shift = delta * float(i);
			voxel::ModelPart copy = source;
			do
				copy.name = std::format("{} {}", base, number++);
			while (model.FindPart(copy.name) >= 0);
			copy.pivot += shift;
			for (voxel::ModelBox &b : copy.boxes)
				b.from += shift;
			for (voxel::MeshVertex &v : copy.vertices)
				v.position += shift;
			model.parts.push_back(std::move(copy));
		}
		return first;
	}
	if (part >= 0 && size_t(part) >= model.parts.size())
		return -1;
	std::vector<voxel::ModelBox> &boxes = part < 0 ? model.collision : model.parts[size_t(part)].boxes;
	if (box < 0 || size_t(box) >= boxes.size())
		return -1;
	const int first = int(boxes.size());
	const voxel::ModelBox source = boxes[size_t(box)];
	for (int i = 1; i <= count; ++i) {
		boxes.push_back(source);
		boxes.back().from += delta * float(i);
	}
	return first;
}

math::FVector3 TurnBetweenParts(const voxel::Model &model, int from, int to, const math::FVector3 &vector) {
	if (from == to)
		return vector;
	return ToPartSpace(model, to, FromPartSpace(model, from, vector)) - ToPartSpace(model, to, FromPartSpace(model, from, {}));
}

void MoveBoxes(voxel::Model &model, std::span<const BoxRef> boxes, int frame, const math::FVector3 &delta) {
	for (const BoxRef &r : boxes)
		if (ValidBox(model, r.part, r.box))
			model.parts[size_t(r.part)].boxes[size_t(r.box)].from += TurnBetweenParts(model, frame, r.part, delta);
}

void EraseBoxes(voxel::Model &model, std::span<const BoxRef> boxes) {
	std::vector<BoxRef> order(boxes.begin(), boxes.end());
	std::ranges::sort(order, std::greater{});
	order.erase(std::ranges::unique(order).begin(), order.end());
	for (const BoxRef &r : order) // du dernier au premier : les rangs restants ne bougent pas
		if (ValidBox(model, r.part, r.box)) {
			auto &list = model.parts[size_t(r.part)].boxes;
			list.erase(list.begin() + r.box);
		}
}

std::vector<BoxRef> CopyBoxes(voxel::Model &model, std::span<const BoxRef> boxes, int frame, const math::FVector3 &delta, int count) {
	std::vector<BoxRef> out;
	for (const BoxRef &r : boxes)
		if (ValidBox(model, r.part, r.box))
			out.push_back({r.part, CopyShifted(model, r.part, r.box, TurnBetweenParts(model, frame, r.part, delta), count) + count - 1});
	return out;
}

int AddVolume(voxel::Model &model, int part, const math::FVector3 &lo, const math::FVector3 &hi, int like) {
	const math::FVector3 size = hi - lo;
	if (part < 0 || size_t(part) >= model.parts.size() || size.x <= 1e-5f || size.y <= 1e-5f || size.z <= 1e-5f)
		return -1;
	auto &boxes = model.parts[size_t(part)].boxes;
	voxel::ModelBox b;
	if (like >= 0 && size_t(like) < boxes.size())
		b.uv = boxes[size_t(like)].uv;
	b.from = lo;
	b.size = size;
	boxes.push_back(b);
	return int(boxes.size()) - 1;
}

std::vector<voxel::ModelBox> AutoCollision(const voxel::Model &model, int maxBoxes) {
	std::vector<voxel::ModelBox> out;
	std::vector<voxel::ModelQuad> quads;
	voxel::BuildQuads(model, {}, quads);
	if (quads.empty())
		return out;
	math::FVector3 lo(1e30f), hi(-1e30f);
	for (const voxel::ModelQuad &q : quads)
		for (const math::FVector3 &p : q.p)
			for (int a = 0; a < 3; ++a) {
				lo[a] = std::min(lo[a], p[a]);
				hi[a] = std::max(hi[a], p[a]);
			}
	for (int a = 0; a < 3; ++a)
		hi[a] = std::max(hi[a], lo[a] + 1e-3f);
	const math::FVector3 size = hi - lo;
	for (int n = 16; n >= 1; n /= 2) {
		// Grille entourée d'une cellule vide : 0 vide, 1 matière, 2 extérieur.
		const int w = n + 2;
		std::vector<uint8_t> cells(size_t(w) * size_t(w) * size_t(w), 0);
		const auto at = [&](int x, int y, int z) -> uint8_t & { return cells[(size_t(y) * size_t(w) + size_t(z)) * size_t(w) + size_t(x)]; };
		for (const voxel::ModelQuad &q : quads) { // surfaces, échantillonnées juste sous la peau
			const float longest = std::max({(q.p[1] - q.p[0]).Length(), (q.p[2] - q.p[1]).Length(), (q.p[2] - q.p[0]).Length()});
			const int steps = std::clamp(int(std::ceil(longest / std::min({size.x, size.y, size.z}) * float(n) * 2.f)), 2, 96);
			for (int i = 0; i <= steps; ++i)
				for (int j = 0; j <= steps; ++j) {
					// Un peu en deçà des bords : une arête posée sur la grille ne déborde pas dans la cellule voisine.
					const float u = std::clamp(float(i) / float(steps), 1e-3f, 0.999f), v = std::clamp(float(j) / float(steps), 1e-3f, 0.999f);
					const math::FVector3 p = (q.p[0] * (1 - u) + q.p[1] * u) * (1 - v) + (q.p[3] * (1 - u) + q.p[2] * u) * v - q.normal * 1e-4f;
					int c[3];
					for (int a = 0; a < 3; ++a)
						c[a] = 1 + std::clamp(int((p[a] - lo[a]) / size[a] * float(n)), 0, n - 1);
					at(c[0], c[1], c[2]) = 1;
				}
		}
		std::vector<std::array<int, 3>> stack{{0, 0, 0}}; // l'extérieur ; le reste est plein
		at(0, 0, 0) = 2;
		while (!stack.empty()) {
			const auto [x, y, z] = stack.back();
			stack.pop_back();
			for (const auto &[dx, dy, dz] : {std::array{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}) {
				const int nx = x + dx, ny = y + dy, nz = z + dz;
				if (nx < 0 || ny < 0 || nz < 0 || nx >= w || ny >= w || nz >= w || at(nx, ny, nz) != 0)
					continue;
				at(nx, ny, nz) = 2;
				stack.push_back({nx, ny, nz});
			}
		}
		out.clear();
		const auto full = [&](int x0, int x1, int y0, int y1, int z0, int z1) {
			for (int y = y0; y <= y1; ++y)
				for (int z = z0; z <= z1; ++z)
					for (int x = x0; x <= x1; ++x)
						if (at(x, y, z) == 2)
							return false;
			return true;
		};
		for (int y = 1; y <= n; ++y) // fusion en boîtes : le plus large possible en x, puis z, puis y
			for (int z = 1; z <= n; ++z)
				for (int x = 1; x <= n; ++x) {
					if (at(x, y, z) == 2)
						continue;
					int x1 = x, y1 = y, z1 = z;
					while (x1 < n && full(x1 + 1, x1 + 1, y, y, z, z))
						++x1;
					while (z1 < n && full(x, x1, y, y, z1 + 1, z1 + 1))
						++z1;
					while (y1 < n && full(x, x1, y1 + 1, y1 + 1, z, z1))
						++y1;
					for (int yy = y; yy <= y1; ++yy)
						for (int zz = z; zz <= z1; ++zz)
							for (int xx = x; xx <= x1; ++xx)
								at(xx, yy, zz) = 2;
					voxel::ModelBox box;
					const math::FVector3 a{float(x - 1), float(y - 1), float(z - 1)}, b{float(x1), float(y1), float(z1)};
					box.from = (lo + a * size * (1.f / float(n))) * model.unitsPerBlock;
					box.size = (b - a) * size * (model.unitsPerBlock / float(n));
					out.push_back(box);
				}
		if (int(out.size()) <= std::max(1, maxBoxes))
			break;
	}
	return out;
}

voxel::FaceUv MoveFaceUv(voxel::FaceUv face, int corner, float dx, float dy, float textureWidth, float textureHeight) {
	const auto axis = [corner](float &a, float &b, float d, float limit, int bit) {
		const bool flipped = b < a;
		float lo = std::min(a, b), hi = std::max(a, b);
		if (corner < 0) {
			const float size = hi - lo;
			lo = std::clamp(lo + d, 0.f, std::max(0.f, limit - size));
			hi = lo + size;
		} else if (corner & bit) {
			hi = std::clamp(hi + d, lo + 1.f, std::max(lo + 1.f, limit));
		} else {
			lo = std::clamp(lo + d, 0.f, std::max(0.f, hi - 1.f));
		}
		a = flipped ? hi : lo;
		b = flipped ? lo : hi;
	};
	axis(face.rect.u0, face.rect.u1, dx, textureWidth, 1);
	axis(face.rect.v0, face.rect.v1, dy, textureHeight, 2);
	return face;
}

int PatternBox(voxel::Model &model, int part, int box, const std::array<int, 3> &counts, const std::array<float, 3> &spacing,
			   std::vector<std::pair<int, int>> *out) {
	if (!ValidBox(model, part, box))
		return 0;
	std::array<int, 3> c{};
	for (int a = 0; a < 3; ++a)
		c[size_t(a)] = parameters::model::kPatternCount.Clamp(counts[size_t(a)]);
	const int64_t total = int64_t(c[0]) * c[1] * c[2];
	if (total <= 1)
		return 0;
	const voxel::ModelBox src = model.parts[size_t(part)].boxes[size_t(box)];
	int added = 0;
	for (int z = 0; z < c[2]; ++z)
		for (int y = 0; y < c[1]; ++y)
			for (int x = 0; x < c[0]; ++x) {
				if (x == 0 && y == 0 && z == 0)
					continue;
				if (added >= 255)
					break;
				voxel::ModelBox copy = src;
				copy.from.x += float(x) * spacing[0];
				copy.from.y += float(y) * spacing[1];
				copy.from.z += float(z) * spacing[2];
				auto &boxes = model.parts[size_t(part)].boxes;
				boxes.push_back(copy);
				if (out)
					out->emplace_back(part, int(boxes.size()) - 1);
				++added;
			}
	return added;
}

std::span<const voxel::BoxCut> CutChoices() noexcept {
	// Dessus, dessous, puis arêtes verticales ; la première est « aucune ».
	static constexpr std::array<voxel::BoxCut, 13> kChoices{{{}, {0, 1, -1}, {0, 1, 1}, {1, 1, 0}, {-1, 1, 0}, {0, -1, -1}, {0, -1, 1}, {1, -1, 0}, {-1, -1, 0}, {1, 0, -1}, {-1, 0, -1}, {1, 0, 1}, {-1, 0, 1}}};
	return kChoices;
}

float CutAngle(const voxel::ModelBox &box, const voxel::BoxCut &cut) noexcept {
	float rise = 0.f, run = 0.f;
	for (const int a : {1, 0, 2})
		if (cut[size_t(a)])
			(rise == 0.f ? rise : run) = AxisOf(box.size, a);
	return std::atan2(rise, std::max(run, 1e-6f)) * math::RAD2DEG;
}

void MirrorCuts(voxel::BoxCuts &cuts, int axis) noexcept {
	for (voxel::BoxCut &c : cuts)
		c[size_t(axis)] = int8_t(-c[size_t(axis)]);
}

} // namespace voxelia::studio
