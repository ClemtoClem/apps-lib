#include "voxelia/studio/model_tools.hpp"

#include <algorithm>
#include <cmath>

namespace voxelia::studio {

namespace {
constexpr std::array<CollisionTemplateInfo, size_t(CollisionTemplate::Count)> kTemplates{{
	{CollisionTemplate::FullCube, "studio.collision.template.cube", "studio.collision.template.cube.desc"},
	{CollisionTemplate::Slab, "studio.collision.template.slab", "studio.collision.template.slab.desc"},
	{CollisionTemplate::SlopePosZ, "studio.collision.template.slope.posz", "studio.collision.template.slope.posz.desc"},
	{CollisionTemplate::SlopeNegZ, "studio.collision.template.slope.negz", "studio.collision.template.slope.negz.desc"},
	{CollisionTemplate::SlopePosX, "studio.collision.template.slope.posx", "studio.collision.template.slope.posx.desc"},
	{CollisionTemplate::SlopeNegX, "studio.collision.template.slope.negx", "studio.collision.template.slope.negx.desc"},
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
} // namespace

std::span<const CollisionTemplateInfo> CollisionTemplates() noexcept { return kTemplates; }

std::vector<voxel::ModelBox> MakeCollisionTemplate(CollisionTemplate t, const voxel::Model &model) {
	(void)model;
	const float k = 1.f; // collision d'un bloc : coordonnées relatives au centre du bloc
	std::vector<voxel::ModelBox> out;
	switch (t) {
	case CollisionTemplate::FullCube: out.push_back(UnitBox(-0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f, k)); break;
	case CollisionTemplate::Slab: out.push_back(UnitBox(-0.5f, -0.5f, -0.5f, 0.5f, 0.f, 0.5f, k)); break;
	case CollisionTemplate::SlopePosZ:
		for (int i = 0; i < 4; ++i) {
			const float z0 = -0.5f + float(i) * 0.25f;
			out.push_back(UnitBox(-0.5f, -0.5f, z0, 0.5f, -0.5f + float(i + 1) * 0.25f, z0 + 0.25f, k));
		}
		break;
	case CollisionTemplate::SlopeNegZ:
		for (int i = 0; i < 4; ++i) {
			const float z1 = 0.5f - float(i) * 0.25f;
			out.push_back(UnitBox(-0.5f, -0.5f, z1 - 0.25f, 0.5f, -0.5f + float(i + 1) * 0.25f, z1, k));
		}
		break;
	case CollisionTemplate::SlopePosX:
		for (int i = 0; i < 4; ++i) {
			const float x0 = -0.5f + float(i) * 0.25f;
			out.push_back(UnitBox(x0, -0.5f, -0.5f, x0 + 0.25f, -0.5f + float(i + 1) * 0.25f, 0.5f, k));
		}
		break;
	case CollisionTemplate::SlopeNegX:
		for (int i = 0; i < 4; ++i) {
			const float x1 = 0.5f - float(i) * 0.25f;
			out.push_back(UnitBox(x1 - 0.25f, -0.5f, -0.5f, x1, -0.5f + float(i + 1) * 0.25f, 0.5f, k));
		}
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

int PatternBox(voxel::Model &model, int part, int box, const std::array<int, 3> &counts, const std::array<float, 3> &spacing,
			   std::vector<std::pair<int, int>> *out) {
	if (!ValidBox(model, part, box))
		return 0;
	std::array<int, 3> c{};
	for (int a = 0; a < 3; ++a)
		c[size_t(a)] = std::clamp(counts[size_t(a)], 1, 64);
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

} // namespace voxelia::studio
