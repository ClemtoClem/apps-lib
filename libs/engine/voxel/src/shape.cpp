#include "voxel/shape.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "voxel/orientation.hpp"

namespace voxel {

namespace {
// Mêmes noms que « connects » : l'est est +X, le sud +Z.
constexpr std::array<std::pair<std::string_view, BoxCut>, 6> kSides{{{"up", {0, 1, 0}}, {"down", {0, -1, 0}}, {"south", {0, 0, 1}}, {"north", {0, 0, -1}}, {"east", {1, 0, 0}}, {"west", {-1, 0, 0}}}};

/// Position de `p` sur l'axe `a`, de 0 (face opposée) à 1 (face coupée).
float Along(const SolidBox &b, int a, int sign, float p) noexcept {
	const float size = std::max(b.max[a] - b.min[a], 1e-6f);
	return (sign > 0 ? p - b.min[a] : b.max[a] - p) / size;
}

/// Matière : la somme des deux positions reste sous 1. Valeur au point `p`.
float CutValue(const SolidBox &b, const BoxCut &cut, const math::FVector3 &p) noexcept {
	float sum = 0.f;
	for (int a = 0; a < 3; ++a)
		if (cut[size_t(a)])
			sum += Along(b, a, cut[size_t(a)], p[a]);
	return sum;
}
} // namespace

std::optional<BoxCut> CutFromName(std::string_view name) noexcept {
	BoxCut out{};
	int count = 0;
	while (!name.empty()) {
		const size_t end = std::min(name.find(' '), name.size());
		const std::string_view word = name.substr(0, end);
		name.remove_prefix(std::min(end + 1, name.size()));
		if (word.empty())
			continue;
		const auto side = std::ranges::find(kSides, word, &std::pair<std::string_view, BoxCut>::first);
		if (side == kSides.end())
			return std::nullopt;
		for (size_t a = 0; a < 3; ++a)
			if (side->second[a]) {
				if (out[a])
					return std::nullopt; // deux fois le même axe
				out[a] = side->second[a];
			}
		++count;
	}
	return count == 2 ? std::optional(out) : std::nullopt;
}

std::string CutName(const BoxCut &cut) {
	std::string out;
	for (const auto &[name, side] : kSides)
		for (size_t a = 0; a < 3; ++a)
			if (side[a] && side[a] == cut[a])
				out += (out.empty() ? "" : " ") + std::string(name);
	return out;
}

BoxCuts RotateCuts(const BoxCuts &cuts, uint8_t orient) noexcept {
	if (orient == 0 || !HasCut(cuts))
		return cuts;
	BoxCuts out{};
	for (size_t i = 0; i < cuts.size(); ++i) {
		const math::FVector3 r = RotateOrient({float(cuts[i][0]), float(cuts[i][1]), float(cuts[i][2])}, orient);
		out[i] = {int8_t(std::lround(r.x)), int8_t(std::lround(r.y)), int8_t(std::lround(r.z))};
	}
	return out;
}

SolidBox SolidBox::Rotated(uint8_t orient) const noexcept {
	if (orient == 0)
		return *this;
	const math::FVector3 p = RotateOrient(min, orient), q = RotateOrient(max, orient);
	return {{std::min(p.x, q.x), std::min(p.y, q.y), std::min(p.z, q.z)}, {std::max(p.x, q.x), std::max(p.y, q.y), std::max(p.z, q.z)}, RotateCuts(cuts, orient)};
}

bool SolidBox::Overlaps(const math::FAABB &a) const noexcept {
	if (a.min.x >= max.x || a.max.x <= min.x || a.min.y >= max.y || a.max.y <= min.y || a.min.z >= max.z || a.max.z <= min.z)
		return false;
	for (const BoxCut &cut : cuts) {
		if (cut == BoxCut{})
			continue;
		// Le coin de la partie commune le plus loin de l'arête enlevée.
		math::FVector3 p;
		for (int i = 0; i < 3; ++i)
			p[i] = cut[size_t(i)] > 0 ? std::max(a.min[i], min[i]) : std::min(a.max[i], max[i]);
		if (CutValue(*this, cut, p) >= 1.f - 1e-6f)
			return false;
	}
	return true;
}

bool SolidBox::Contains(const math::FVector3 &p) const noexcept {
	return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z && p.z <= max.z &&
		   std::ranges::all_of(cuts, [&](const BoxCut &cut) { return cut == BoxCut{} || CutValue(*this, cut, p) <= 1.f; });
}

SolidBox::Contact SolidBox::Face(const math::FAABB &a, int axis, float dir) const noexcept {
	Contact out{dir > 0.f ? min[axis] : max[axis], false};
	const int facing = dir > 0.f ? -1 : 1;
	for (const BoxCut &cut : cuts) {
		if (cut == BoxCut{} || cut[size_t(axis)] != facing)
			continue;
		out.sloped = true;
		float other = 0.f;
		for (int i = 0; i < 3; ++i)
			if (i != axis && cut[size_t(i)])
				other = Along(*this, i, cut[size_t(i)], cut[size_t(i)] > 0 ? std::max(a.min[i], min[i]) : std::min(a.max[i], max[i]));
		const float reach = std::clamp(1.f - other, 0.f, 1.f) * (max[axis] - min[axis]);
		out.at = dir > 0.f ? std::max(out.at, max[axis] - reach) : std::min(out.at, min[axis] + reach);
	}
	return out;
}

std::optional<SolidBox::Hit> SolidBox::Raycast(const math::FVector3 &origin, const math::FVector3 &dir) const noexcept {
	float enter = -1e30f, leave = 1e30f;
	math::IVec3 normal{};
	const auto facing = [](int axis, bool positive) { return math::IVec3{axis == 0 ? positive ? 1 : -1 : 0, axis == 1 ? positive ? 1 : -1 : 0, axis == 2 ? positive ? 1 : -1 : 0}; };
	for (int a = 0; a < 3; ++a) {
		if (std::fabs(dir[a]) < 1e-9f) {
			if (origin[a] < min[a] || origin[a] > max[a])
				return std::nullopt;
			continue;
		}
		const float in = ((dir[a] > 0.f ? min : max)[a] - origin[a]) / dir[a], out = ((dir[a] > 0.f ? max : min)[a] - origin[a]) / dir[a];
		if (in > enter) {
			enter = in;
			normal = facing(a, dir[a] < 0.f);
		}
		leave = std::min(leave, out);
	}
	for (const BoxCut &cut : cuts) {
		if (cut == BoxCut{})
			continue;
		const float start = CutValue(*this, cut, origin) - 1.f, step = CutValue(*this, cut, origin + dir) - 1.f - start;
		if (std::fabs(step) < 1e-9f) {
			if (start > 0.f)
				return std::nullopt;
			continue;
		}
		const float at = -start / step;
		if (step > 0.f) {
			leave = std::min(leave, at);
		} else if (at > enter) {
			enter = at;
			int best = -1; // axe dominant ; à égalité (45°), le dessus
			for (const int a : {1, 0, 2})
				if (cut[size_t(a)] && (best < 0 || max[a] - min[a] < max[best] - min[best] - 1e-5f))
					best = a;
			normal = facing(best, cut[size_t(best)] > 0);
		}
	}
	if (enter < 0.f || enter > leave)
		return std::nullopt;
	return Hit{enter, normal};
}

} // namespace voxel
