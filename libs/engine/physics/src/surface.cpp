#include "physics/surface.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

#include "physics/world.hpp"

namespace physics {

using math::FAABB;
using math::FVector3;

namespace {

constexpr uint32_t kLeaf = 4;
constexpr float kFar = 2.3f; // au-delà de tant de rayons, un nœud compte pour un seul dipôle

FVector3 Low(const FVector3 &a, const FVector3 &b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
FVector3 High(const FVector3 &a, const FVector3 &b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
bool Touches(const FAABB &a, const FAABB &b) {
	return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y && a.min.z <= b.max.z && a.max.z >= b.min.z;
}
float DistanceSq(const FAABB &box, const FVector3 &p) {
	const FVector3 d = High(High(box.min - p, p - box.max), {});
	return d.LengthSq();
}
bool RayBox(const FAABB &box, const FVector3 &from, const FVector3 &inverse, float most) {
	float t0 = 0.f, t1 = most;
	for (int i = 0; i < 3; ++i) {
		float a = (box.min[i] - from[i]) * inverse[i], b = (box.max[i] - from[i]) * inverse[i];
		if (a > b)
			std::swap(a, b);
		if (std::isnan(a) || std::isnan(b)) // rayon dans le plan d'une face de la boîte
			continue;
		t0 = std::max(t0, a), t1 = std::min(t1, b);
	}
	return t0 <= t1;
}
std::array<float, 3> Barycentric(const FVector3 &p, const std::array<FVector3, 3> &t) {
	const FVector3 u = t[1] - t[0], v = t[2] - t[0], w = p - t[0];
	const float uu = u.Dot(u), uv = u.Dot(v), vv = v.Dot(v), wu = w.Dot(u), wv = w.Dot(v), d = uu * vv - uv * uv;
	if (std::abs(d) < 1e-20f)
		return {1.f, 0.f, 0.f};
	const float b = (vv * wu - uv * wv) / d, c = (uu * wv - uv * wu) / d;
	return {1.f - b - c, b, c};
}
/// Angle solide d'un triangle vu de `p`.
float SolidAngle(const FVector3 &p, const std::array<FVector3, 3> &t) {
	const FVector3 a = t[0] - p, b = t[1] - p, c = t[2] - p;
	const float la = a.Length(), lb = b.Length(), lc = c.Length();
	return 2.f * std::atan2(a.Dot(b.Cross(c)), la * lb * lc + a.Dot(b) * lc + b.Dot(c) * la + c.Dot(a) * lb);
}
/// Enfoncement dans `other` de l'arête [p, q], qui traverse sa face `t` ; 0 si elle ne fait que l'effleurer.
float Crossing(const FVector3 &p, const FVector3 &q, const std::array<FVector3, 3> &t, const Surface &other, float tolerance, FVector3 &where) {
	const FVector3 n = (t[1] - t[0]).Cross(t[2] - t[0]).Normalized();
	const float dp = n.Dot(p - t[0]), dq = n.Dot(q - t[0]);
	if (dp * dq >= 0.f || std::min(std::abs(dp), std::abs(dq)) <= tolerance)
		return 0.f;
	const FVector3 at = p + (q - p) * (dp / (dp - dq));
	const auto w = Barycentric(at, t);
	if (w[0] < 0.f || w[1] < 0.f || w[2] < 0.f)
		return 0.f;
	const FVector3 inner = dp < 0.f ? p : q; // le bout qui est derrière la face
	float depth = 0.f;
	const auto probe = [&](float k) {
		const FVector3 x = at + (inner - at) * k;
		if (const float d = other.Contains(x) ? -other.SignedDistance(x) : 0.f; d > depth)
			depth = d, where = x;
	};
	probe(std::min(1.f, 1.5f * tolerance / std::abs(n.Dot(inner - at))));
	for (int i = 1; i < 8; ++i)
		probe(float(i) / 8.f);
	return depth > tolerance ? depth : 0.f;
}

} // namespace

Surface::Surface(std::vector<FVector3> vertices, std::vector<uint32_t> indices) : m_vertices(std::move(vertices)), m_indices(std::move(indices)) {
	m_indices.resize(m_indices.size() / 3 * 3);
	for (uint32_t i = 0; i < TriangleCount(); ++i) {
		const uint32_t *t = &m_indices[size_t(i) * 3];
		if (t[0] >= m_vertices.size() || t[1] >= m_vertices.size() || t[2] >= m_vertices.size())
			continue;
		const auto c = Corners(i);
		if (const float area = (c[1] - c[0]).Cross(c[2] - c[0]).LengthSq(); area > 1e-18f && std::isfinite(area))
			m_order.push_back(i);
	}
	if (m_order.empty())
		return;
	m_nodes.reserve(m_order.size());
	m_nodes.emplace_back();
	Build(0, 0, uint32_t(m_order.size()));
	m_bounds = m_nodes[0].box;
}

std::array<FVector3, 3> Surface::Corners(uint32_t triangle) const noexcept {
	const uint32_t *t = &m_indices[size_t(triangle) * 3];
	return {m_vertices[t[0]], m_vertices[t[1]], m_vertices[t[2]]};
}

void Surface::Build(uint32_t index, uint32_t first, uint32_t count) {
	Node node{.box = {FVector3(1e30f), FVector3(-1e30f)}, .center = {}, .area = {}};
	FAABB middles{FVector3(1e30f), FVector3(-1e30f)};
	float total = 0.f;
	for (uint32_t i = first; i < first + count; ++i) {
		const auto c = Corners(m_order[i]);
		for (const FVector3 &p : c)
			node.box.min = Low(node.box.min, p), node.box.max = High(node.box.max, p);
		const FVector3 middle = (c[0] + c[1] + c[2]) / 3.f, area = (c[1] - c[0]).Cross(c[2] - c[0]) * 0.5f;
		middles.min = Low(middles.min, middle), middles.max = High(middles.max, middle);
		const float size = area.Length();
		node.area += area;
		node.center += middle * size;
		total += size;
	}
	node.center /= total;
	node.radius = High(node.box.max - node.center, node.center - node.box.min).Length();
	node.first = first, node.count = count;
	if (count > kLeaf) {
		const FVector3 span = middles.max - middles.min;
		const int axis = span.x >= span.y && span.x >= span.z ? 0 : span.y >= span.z ? 1 : 2;
		const uint32_t half = count / 2;
		std::nth_element(m_order.begin() + first, m_order.begin() + first + half, m_order.begin() + first + count, [&](uint32_t a, uint32_t b) {
			const auto x = Corners(a), y = Corners(b);
			return x[0][axis] + x[1][axis] + x[2][axis] < y[0][axis] + y[1][axis] + y[2][axis];
		});
		node.first = uint32_t(m_nodes.size()), node.count = 0;
		m_nodes.resize(m_nodes.size() + 2);
		m_nodes[index] = node;
		Build(node.first, first, half);
		Build(node.first + 1, first + half, count - half);
		return;
	}
	m_nodes[index] = node;
}

std::optional<Surface::Nearest> Surface::Closest(const FVector3 &p, float maxDistance) const {
	if (Empty())
		return std::nullopt;
	float best = maxDistance * maxDistance;
	std::optional<uint32_t> found;
	FVector3 point;
	float facing = -2.f; // plusieurs faces à égale distance (arête) : celle qui regarde le plus vers `p`
	std::array<uint32_t, 64> stack;
	size_t top = 0;
	stack[top++] = 0;
	while (top) {
		const Node &n = m_nodes[stack[--top]];
		if (DistanceSq(n.box, p) > best)
			continue;
		if (n.count == 0) {
			const bool left = DistanceSq(m_nodes[n.first].box, p) < DistanceSq(m_nodes[n.first + 1].box, p);
			stack[top++] = left ? n.first + 1 : n.first;
			stack[top++] = left ? n.first : n.first + 1;
			continue;
		}
		for (uint32_t i = n.first; i < n.first + n.count; ++i) {
			const auto c = Corners(m_order[i]);
			const FVector3 q = ClosestOnTriangle(p, c[0], c[1], c[2]), d = p - q;
			const float d2 = d.LengthSq(), slack = 1e-6f * (best + 1e-6f);
			if (d2 > best + (found ? slack : 0.f))
				continue;
			const float f = std::abs((c[1] - c[0]).Cross(c[2] - c[0]).Normalized().Dot(d.Normalized()));
			if (found && d2 > best - slack && f <= facing)
				continue;
			best = std::min(best, d2), point = q, found = m_order[i], facing = f;
		}
	}
	if (!found)
		return std::nullopt;
	const auto c = Corners(*found);
	return Nearest{point, (c[1] - c[0]).Cross(c[2] - c[0]).Normalized(), std::sqrt(best), *found, Barycentric(point, c)};
}

float Surface::Winding(const FVector3 &p) const {
	if (Empty())
		return 0.f;
	float sum = 0.f;
	std::array<uint32_t, 64> stack;
	size_t top = 0;
	stack[top++] = 0;
	while (top) {
		const Node &n = m_nodes[stack[--top]];
		const FVector3 d = n.center - p;
		if (const float l2 = d.LengthSq(); l2 > n.radius * n.radius * kFar * kFar) {
			sum += n.area.Dot(d) / (l2 * std::sqrt(l2));
			continue;
		}
		if (n.count == 0) {
			stack[top++] = n.first;
			stack[top++] = n.first + 1;
			continue;
		}
		for (uint32_t i = n.first; i < n.first + n.count; ++i)
			sum += SolidAngle(p, Corners(m_order[i]));
	}
	return sum / (4.f * std::numbers::pi_v<float>);
}

bool Surface::Contains(const FVector3 &p) const { return !Empty() && m_bounds.Contains(p) && Winding(p) > 0.5f; }

float Surface::SignedDistance(const FVector3 &p, float limit) const {
	const bool inside = Contains(p);
	const auto near = Closest(p, inside ? 1e9f : limit);
	const float d = near ? near->distance : limit;
	return inside ? -d : d;
}

std::optional<Surface::RayHit> Surface::Raycast(const math::FRay &ray, float maxDistance, bool twoSided) const {
	if (Empty())
		return std::nullopt;
	const FVector3 inverse{1.f / ray.dir.x, 1.f / ray.dir.y, 1.f / ray.dir.z};
	std::optional<RayHit> out;
	float best = maxDistance;
	std::array<uint32_t, 64> stack;
	size_t top = 0;
	stack[top++] = 0;
	while (top) {
		const Node &n = m_nodes[stack[--top]];
		if (!RayBox(n.box, ray.origin, inverse, best))
			continue;
		if (n.count == 0) {
			stack[top++] = n.first;
			stack[top++] = n.first + 1;
			continue;
		}
		for (uint32_t i = n.first; i < n.first + n.count; ++i) {
			const auto c = Corners(m_order[i]);
			const FVector3 normal = (c[1] - c[0]).Cross(c[2] - c[0]).Normalized();
			if (!twoSided && normal.Dot(ray.dir) >= 0.f)
				continue;
			if (const auto t = RayTriangle(ray, c[0], c[1], c[2]); t && *t >= 0.f && *t < best)
				best = *t, out = RayHit{ray.At(*t), normal, *t, m_order[i]};
		}
	}
	return out;
}

void Surface::Query(const FAABB &box, std::vector<uint32_t> &out) const {
	if (Empty())
		return;
	std::array<uint32_t, 64> stack;
	size_t top = 0;
	stack[top++] = 0;
	while (top) {
		const Node &n = m_nodes[stack[--top]];
		if (!Touches(n.box, box))
			continue;
		if (n.count == 0) {
			stack[top++] = n.first;
			stack[top++] = n.first + 1;
			continue;
		}
		for (uint32_t i = n.first; i < n.first + n.count; ++i) {
			const auto c = Corners(m_order[i]);
			if (Touches({Low(Low(c[0], c[1]), c[2]), High(High(c[0], c[1]), c[2])}, box))
				out.push_back(m_order[i]);
		}
	}
}

// ── Recouvrement ─────────────────────────────────────────────────────────────

SurfaceOverlap Overlap(const Surface &a, const Surface &b, float tolerance) {
	SurfaceOverlap out;
	if (a.Empty() || b.Empty() || !Touches(a.Bounds(), b.Bounds()))
		return out;
	const auto corners = [](const Surface &s, uint32_t i) -> std::array<FVector3, 3> {
		return {s.Vertices()[s.Indices()[i * 3]], s.Vertices()[s.Indices()[i * 3 + 1]], s.Vertices()[s.Indices()[i * 3 + 2]]};
	};
	const auto record = [&](float depth, const FVector3 &at) {
		if (depth > out.depth)
			out.depth = depth, out.at = at;
	};
	std::vector<uint32_t> near, others;
	const auto inside = [&](const Surface &one, const Surface &other, std::vector<uint32_t> &hit) {
		near.clear();
		one.Query(other.Bounds(), near);
		std::vector<float> known(one.Vertices().size(), NAN); // un sommet partagé n'est sondé qu'une fois
		for (const uint32_t t : near) {
			float deepest = 0.f;
			FVector3 at;
			const auto probe = [&](const FVector3 &p, float *memo) {
				const float d = memo && !std::isnan(*memo) ? *memo : other.Contains(p) ? -other.SignedDistance(p) : 0.f;
				if (memo)
					*memo = d;
				if (d > deepest)
					deepest = d, at = p;
			};
			const auto c = corners(one, t);
			for (size_t k = 0; k < 3; ++k)
				probe(c[k], &known[one.Indices()[t * 3 + k]]);
			if (deepest <= tolerance)
				probe((c[0] + c[1] + c[2]) / 3.f, nullptr);
			if (deepest > tolerance)
				hit.push_back(t), record(deepest, at);
		}
	};
	inside(a, b, out.a);
	inside(b, a, out.b);
	// Formes fines qui se traversent sans qu'aucun sommet ne soit dans l'autre.
	near.clear();
	a.Query(b.Bounds(), near);
	for (const uint32_t t : near) {
		const auto c = corners(a, t);
		others.clear();
		b.Query({Low(Low(c[0], c[1]), c[2]), High(High(c[0], c[1]), c[2])}, others);
		for (const uint32_t o : others) {
			const auto d = corners(b, o);
			for (size_t k = 0; k < 3; ++k) {
				FVector3 at;
				float depth = Crossing(c[k], c[(k + 1) % 3], d, b, tolerance, at);
				if (depth <= 0.f)
					depth = Crossing(d[k], d[(k + 1) % 3], c, a, tolerance, at);
				if (depth > 0.f) {
					out.a.push_back(t), out.b.push_back(o), record(depth, at);
					break;
				}
			}
		}
	}
	for (std::vector<uint32_t> *list : {&out.a, &out.b}) {
		std::ranges::sort(*list);
		list->erase(std::ranges::unique(*list).begin(), list->end());
	}
	return out;
}

std::optional<FVector3> Separation(const Surface &moving, const Surface &fixed, float tolerance, float maxDistance) {
	if (!Overlap(moving, fixed, tolerance).Any())
		return FVector3{};
	const auto clear = [&](const FVector3 &shift) {
		std::vector<FVector3> v(moving.Vertices().begin(), moving.Vertices().end());
		for (FVector3 &p : v)
			p += shift;
		return !Overlap(Surface(std::move(v), {moving.Indices().begin(), moving.Indices().end()}), fixed, tolerance).Any();
	};
	// Directions : la face la plus proche de chaque point enfoncé, la droite des centres, puis les axes.
	std::vector<FVector3> ways;
	const auto add = [&](const FVector3 &d) {
		if (d.LengthSq() > 1e-8f && std::ranges::none_of(ways, [n = d.Normalized()](const FVector3 &w) { return w.Dot(n) > 0.97f; }) && ways.size() < 24)
			ways.push_back(d.Normalized());
	};
	FVector3 mean;
	for (const FVector3 &p : moving.Vertices())
		if (fixed.Contains(p))
			if (const auto n = fixed.Closest(p))
				mean += n->normal * n->distance, add(n->normal);
	add(mean);
	add(moving.Bounds().Center() - fixed.Bounds().Center());
	for (const FVector3 &axis : {FVector3{0, 1, 0}, FVector3{1, 0, 0}, FVector3{-1, 0, 0}, FVector3{0, 0, 1}, FVector3{0, 0, -1}, FVector3{0, -1, 0}})
		add(axis);
	std::optional<FVector3> best;
	float shortest = maxDistance;
	for (const FVector3 &way : ways) {
		float high = std::max(tolerance, 1e-3f);
		while (high < shortest && !clear(way * high))
			high *= 2.f;
		if (high >= shortest) {
			high = shortest;
			if (!clear(way * high))
				continue;
		}
		float low = 0.f;
		for (int i = 0; i < 10; ++i)
			(clear(way * ((low + high) * 0.5f)) ? high : low) = (low + high) * 0.5f;
		if (high < shortest || !best)
			shortest = high, best = way * high;
	}
	return best;
}

size_t PushOut(std::span<FVector3> points, const Surface &fixed, float margin) {
	size_t moved = 0;
	for (FVector3 &p : points) {
		const bool inside = fixed.Contains(p);
		const auto near = fixed.Closest(p, inside ? 1e9f : margin);
		if (!near || (!inside && near->distance >= margin))
			continue;
		// Dehors, on s'éloigne le long de l'écart (juste aux arêtes) ; dedans, le long de la face.
		const FVector3 gap = p - near->point;
		p = near->point + (!inside && gap.LengthSq() > 1e-12f ? gap.Normalized() : near->normal) * margin;
		++moved;
	}
	return moved;
}

// ── Pose et habillage ────────────────────────────────────────────────────────

std::optional<SurfaceFrame> SnapTo(const Surface &surface, const FVector3 &p, float reach, const FVector3 &forward) {
	const auto near = surface.Closest(p, reach);
	if (!near)
		return std::nullopt;
	SurfaceFrame f;
	f.point = near->point;
	f.up = near->normal;
	FVector3 ahead = forward - f.up * forward.Dot(f.up);
	if (ahead.LengthSq() < 1e-6f) { // on regarde droit dans la face : un axe quelconque de celle-ci
		const FVector3 other = std::abs(f.up.y) < 0.9f ? FVector3{0, 1, 0} : FVector3{1, 0, 0};
		ahead = other - f.up * other.Dot(f.up);
	}
	f.forward = ahead.Normalized();
	f.right = f.up.Cross(f.forward);
	return f;
}

std::vector<SurfaceBinding> BindTo(std::span<const FVector3> points, const Surface &surface) {
	std::vector<SurfaceBinding> out(points.size());
	for (size_t i = 0; i < points.size(); ++i) {
		const auto near = surface.Closest(points[i]);
		if (!near)
			continue;
		SurfaceBinding &b = out[i];
		for (size_t k = 0; k < 3; ++k)
			b.vertices[k] = surface.Indices()[size_t(near->triangle) * 3 + k];
		b.weights = near->weights;
		const FVector3 gap = points[i] - near->point;
		const FVector3 side = (surface.Vertices()[b.vertices[1]] - surface.Vertices()[b.vertices[0]]).Normalized();
		b.offset = gap.Dot(near->normal);
		b.slide = {gap.Dot(side), gap.Dot(near->normal.Cross(side))};
	}
	return out;
}

void FollowSurface(std::span<const SurfaceBinding> bindings, std::span<const FVector3> vertices, std::span<FVector3> out) {
	for (size_t i = 0; i < std::min(bindings.size(), out.size()); ++i) {
		const SurfaceBinding &b = bindings[i];
		if (std::ranges::any_of(b.vertices, [&](uint32_t v) { return v >= vertices.size(); }))
			continue;
		const FVector3 &p = vertices[b.vertices[0]], &q = vertices[b.vertices[1]], &r = vertices[b.vertices[2]];
		const FVector3 normal = (q - p).Cross(r - p).Normalized(), side = (q - p).Normalized();
		out[i] = p * b.weights[0] + q * b.weights[1] + r * b.weights[2] + normal * b.offset + side * b.slide.x + normal.Cross(side) * b.slide.y;
	}
}

} // namespace physics
