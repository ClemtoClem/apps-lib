#include "polymesh/polymesh.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>
#include <set>

namespace polymesh {

namespace {

constexpr Index kNone = UINT32_MAX;
constexpr float kPi = std::numbers::pi_v<float>;

FVector3 Low(const FVector3 &a, const FVector3 &b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
FVector3 High(const FVector3 &a, const FVector3 &b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

/// Marque les rangs valides d'une liste ; vide : tous si `all`.
std::vector<uint8_t> Marks(std::span<const Index> list, size_t size, bool all = false) {
	std::vector<uint8_t> out(size, all && list.empty());
	for (const Index i : list)
		if (i < size)
			out[i] = 1;
	return out;
}
std::vector<Index> Listed(const std::vector<uint8_t> &marks) {
	std::vector<Index> out;
	for (Index i = 0; i < marks.size(); ++i)
		if (marks[i])
			out.push_back(i);
	return out;
}
FVector3 Area(const Mesh &m, const Face &f) { // Newell : juste pour une face creuse ou gauche
	FVector3 n;
	for (size_t i = 0; i < f.points.size(); ++i) {
		const FVector3 &a = m.points[f.points[i]], &b = m.points[f.points[(i + 1) % f.points.size()]];
		n += FVector3{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
	}
	return n * 0.5f;
}
void DropLoosePoints(Mesh &m, const std::vector<uint8_t> *candidates = nullptr) {
	std::vector<uint8_t> used(m.points.size(), 0);
	for (const Face &f : m.faces)
		for (const Index i : f.points)
			used[i] = 1;
	if (candidates)
		for (size_t i = 0; i < used.size(); ++i)
			used[i] |= uint8_t(!(*candidates)[i]);
	std::vector<Index> to(m.points.size(), kNone);
	Index next = 0;
	for (Index i = 0; i < m.points.size(); ++i)
		if (used[i])
			to[i] = next, m.points[next++] = m.points[i];
	m.points.resize(next);
	for (Face &f : m.faces)
		for (Index &i : f.points)
			i = to[i];
}
/// Remplace des sommets par d'autres, puis retire les coins et les faces qui n'ont plus de sens.
void Remap(Mesh &m, const std::vector<Index> &to) {
	for (Face &f : m.faces) {
		Face g{.points = {}, .uv = {}, .material = f.material, .smooth = f.smooth};
		for (size_t i = 0; i < f.points.size(); ++i) {
			const Index p = to[f.points[i]];
			if (!g.points.empty() && g.points.back() == p)
				continue;
			g.points.push_back(p), g.uv.push_back(f.uv[i]);
		}
		while (g.points.size() > 1 && g.points.front() == g.points.back())
			g.points.pop_back(), g.uv.pop_back();
		f = std::move(g);
	}
	std::erase_if(m.faces, [](const Face &f) { return f.points.size() < 3 || std::set<Index>(f.points.begin(), f.points.end()).size() != f.points.size(); });
	DropLoosePoints(m);
}
void Quad(Mesh &m, Index a, Index b, Index c, Index d, float u0, float v0, float u1, float v1) {
	m.faces.push_back({{a, b, c, d}, {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}, 0, true});
}
/// Anneaux de `sides` sommets reliés de proche en proche ; bas → haut, sens antihoraire vu du haut.
void Skin(Mesh &m, Index first, int rings, int sides, bool closed = false) {
	const auto at = [&](int r, int s) { return first + Index((r % rings) * sides + s % sides); };
	const int spans = closed ? rings : rings - 1;
	for (int r = 0; r < spans; ++r)
		for (int s = 0; s < sides; ++s)
			Quad(m, at(r, s), at(r, s + 1), at(r + 1, s + 1), at(r + 1, s), float(s) / float(sides), 1.f - float(r) / float(spans), float(s + 1) / float(sides), 1.f - float(r + 1) / float(spans));
}
void Cap(Mesh &m, Index first, int sides, bool up) {
	Face f{.points = {}, .uv = {}, .material = 0, .smooth = true};
	for (int s = 0; s < sides; ++s) {
		const int k = up ? s : sides - 1 - s;
		const float a = 2.f * kPi * float(k) / float(sides);
		f.points.push_back(first + Index(k));
		f.uv.push_back({0.5f + 0.5f * std::cos(a), 0.5f - 0.5f * std::sin(a)});
	}
	m.faces.push_back(std::move(f));
}
/// Le tour d'un anneau : l'angle croît de +X vers −Z, donc antihoraire vu du haut.
FVector2 Around(int side, int sides) {
	const float a = 2.f * kPi * float(side) / float(sides);
	return {std::cos(a), -std::sin(a)};
}

} // namespace

// ── Mesures ──────────────────────────────────────────────────────────────────

math::FAABB Mesh::Bounds() const noexcept {
	if (points.empty())
		return {};
	math::FAABB b{points[0], points[0]};
	for (const FVector3 &p : points)
		b.min = Low(b.min, p), b.max = High(b.max, p);
	return b;
}
FVector3 Mesh::FaceNormal(Index face) const noexcept { return face < faces.size() ? Area(*this, faces[face]).Normalized() : FVector3{}; }
FVector3 Mesh::FaceCenter(Index face) const noexcept {
	FVector3 c;
	if (face >= faces.size() || faces[face].points.empty())
		return c;
	for (const Index i : faces[face].points)
		c += points[i];
	return c / float(faces[face].points.size());
}
size_t Mesh::TriangleCount() const noexcept {
	size_t n = 0;
	for (const Face &f : faces)
		n += f.points.size() < 3 ? 0 : f.points.size() - 2;
	return n;
}
std::vector<Edge> Mesh::Edges() const {
	std::vector<Edge> out;
	for (const Face &f : faces)
		for (size_t i = 0; i < f.points.size(); ++i)
			out.push_back(MakeEdge(f.points[i], f.points[(i + 1) % f.points.size()]));
	std::ranges::sort(out);
	out.erase(std::ranges::unique(out).begin(), out.end());
	return out;
}
std::vector<Edge> Mesh::OpenEdges() const {
	std::map<Edge, int> uses;
	for (const Face &f : faces)
		for (size_t i = 0; i < f.points.size(); ++i)
			++uses[MakeEdge(f.points[i], f.points[(i + 1) % f.points.size()])];
	std::vector<Edge> out;
	for (const auto &[e, n] : uses)
		if (n == 1)
			out.push_back(e);
	return out;
}
std::vector<std::vector<FVector3>> Mesh::CornerNormals(float sharp) const {
	std::vector<FVector3> area(faces.size()), normal(faces.size());
	std::vector<std::vector<Index>> around(points.size());
	for (Index f = 0; f < faces.size(); ++f) {
		area[f] = Area(*this, faces[f]), normal[f] = area[f].Normalized();
		for (const Index p : faces[f].points)
			around[p].push_back(f);
	}
	const float limit = std::cos(math::Radians(sharp));
	std::vector<std::vector<FVector3>> out(faces.size());
	for (Index f = 0; f < faces.size(); ++f)
		for (const Index p : faces[f].points) {
			FVector3 n = area[f];
			if (faces[f].smooth)
				for (const Index g : around[p])
					if (g != f && faces[g].smooth && normal[g].Dot(normal[f]) >= limit)
						n += area[g];
			n = n.Normalized();
			out[f].push_back(n.LengthSq() > 0.5f ? n : normal[f]);
		}
	return out;
}
std::vector<std::array<uint16_t, 3>> TriangulateFace(const Mesh &mesh, Index face) {
	std::vector<std::array<uint16_t, 3>> out;
	const Face &f = mesh.faces[face];
	const size_t n = f.points.size();
	if (n < 3)
		return out;
	const FVector3 up = Area(mesh, f);
	std::vector<uint16_t> left(n);
	std::iota(left.begin(), left.end(), uint16_t(0));
	const auto at = [&](uint16_t i) -> const FVector3 & { return mesh.points[f.points[i]]; };
	const auto side = [&](const FVector3 &a, const FVector3 &b, const FVector3 &c) { return (b - a).Cross(c - a).Dot(up); };
	while (left.size() > 3) { // oreilles : la plus trapue d'abord
		size_t best = left.size();
		float score = -1.f;
		for (size_t i = 0; i < left.size(); ++i) {
			const uint16_t a = left[(i + left.size() - 1) % left.size()], b = left[i], c = left[(i + 1) % left.size()];
			if (side(at(a), at(b), at(c)) <= 0.f)
				continue;
			if (std::ranges::any_of(left, [&](uint16_t p) {
					return p != a && p != b && p != c && side(at(a), at(b), at(p)) >= 0.f && side(at(b), at(c), at(p)) >= 0.f && side(at(c), at(a), at(p)) >= 0.f;
				}))
				continue;
			const float longest = std::max({at(a).DistanceSq(at(b)), at(b).DistanceSq(at(c)), at(c).DistanceSq(at(a))});
			if (const float s = (at(b) - at(a)).Cross(at(c) - at(a)).Length() / std::max(longest, 1e-20f); s > score)
				score = s, best = i;
		}
		if (best == left.size())
			best = 0; // face croisée : on ferme quand même
		out.push_back({left[(best + left.size() - 1) % left.size()], left[best], left[(best + 1) % left.size()]});
		left.erase(left.begin() + std::ptrdiff_t(best));
	}
	out.push_back({left[0], left[1], left[2]});
	return out;
}
std::vector<Index> Mesh::Triangles(std::vector<Index> *owner) const {
	std::vector<Index> out;
	out.reserve(TriangleCount() * 3);
	for (Index f = 0; f < faces.size(); ++f)
		for (const auto &t : TriangulateFace(*this, f)) {
			for (const uint16_t k : t)
				out.push_back(faces[f].points[k]);
			if (owner)
				owner->push_back(f);
		}
	return out;
}

// ── Formes de départ ─────────────────────────────────────────────────────────

Mesh MakeLoft(std::span<const Section> sections, int sides, bool capLow, bool capHigh) {
	Mesh m;
	sides = std::clamp(sides, 3, 256);
	if (sections.size() < 2)
		return m;
	for (const Section &s : sections)
		for (int k = 0; k < sides; ++k) {
			const FVector2 d = Around(k, sides);
			const float e = 2.f / std::max(s.power, 0.5f);
			m.points.push_back(s.center + FVector3{std::copysign(std::pow(std::abs(d.x), e), d.x) * s.x, 0.f, std::copysign(std::pow(std::abs(d.y), e), d.y) * s.z});
		}
	Skin(m, 0, int(sections.size()), sides);
	if (capLow)
		Cap(m, 0, sides, false);
	if (capHigh)
		Cap(m, Index((int(sections.size()) - 1) * sides), sides, true);
	(void)Weld(m, {}, 1e-6f); // une section nulle finit en pointe
	return m;
}
Mesh MakeTube(std::span<const FVector3> path, std::span<const float> radii, int sides, bool caps) {
	Mesh m;
	sides = std::clamp(sides, 3, 256);
	if (path.size() < 2 || radii.empty())
		return m;
	FVector3 right;
	for (size_t i = 0; i < path.size(); ++i) {
		const FVector3 ahead = (path[std::min(i + 1, path.size() - 1)] - path[i ? i - 1 : 0]).Normalized();
		if (i == 0)
			right = (std::abs(ahead.y) < 0.9f ? FVector3{0, 1, 0} : FVector3{1, 0, 0}).Cross(ahead);
		right = (right - ahead * right.Dot(ahead)).Normalized(); // le repère suit la ligne sans se tordre
		const FVector3 other = ahead.Cross(right);
		const float r = radii[std::min(i, radii.size() - 1)];
		for (int k = 0; k < sides; ++k) {
			const float a = 2.f * kPi * float(k) / float(sides);
			m.points.push_back(path[i] + (right * std::cos(a) + other * std::sin(a)) * r);
		}
	}
	Skin(m, 0, int(path.size()), sides);
	if (caps)
		Cap(m, 0, sides, false), Cap(m, Index((int(path.size()) - 1) * sides), sides, true);
	(void)Weld(m, {}, 1e-6f);
	return m;
}
Mesh MakePrimitive(Primitive kind, const PrimitiveOptions &o) {
	const int sides = std::clamp(o.sides, 3, 128), rings = std::clamp(o.rings, 2, 64);
	Mesh m;
	switch (kind) {
	case Primitive::Plane:
		m.points = {{-0.5f, 0, 0.5f}, {0.5f, 0, 0.5f}, {0.5f, 0, -0.5f}, {-0.5f, 0, -0.5f}};
		Quad(m, 0, 1, 2, 3, 0, 1, 1, 0);
		return m;
	case Primitive::Cylinder: {
		const std::array<Section, 2> s{{{{0, -0.5f, 0}}, {{0, 0.5f, 0}}}};
		return MakeLoft(s, sides);
	}
	case Primitive::Cone: {
		const std::array<Section, 2> s{{{{0, -0.5f, 0}}, {{0, 0.5f, 0}, 0.f, 0.f}}};
		return MakeLoft(s, sides);
	}
	case Primitive::Sphere:
	case Primitive::Capsule: {
		std::vector<Section> s;
		const float straight = kind == Primitive::Capsule ? 0.25f : 0.f, r = kind == Primitive::Capsule ? 0.25f : 0.5f;
		for (int i = 0; i <= rings; ++i) {
			const float a = kPi * float(i) / float(rings), y = -std::cos(a) * r, w = i == 0 || i == rings ? 0.f : std::sin(a) * r;
			if (straight > 0.f && i == rings / 2)
				s.push_back({{0, y - straight, 0}, w, w});
			s.push_back({{0, y + (i < rings / 2 ? -straight : straight), 0}, w, w});
		}
		return MakeLoft(s, sides);
	}
	case Primitive::Torus: {
		const float hole = std::clamp(o.hole, 0.05f, 0.95f) * 0.5f, tube = (0.5f - hole) * 0.5f, middle = hole + tube;
		for (int i = 0; i < rings; ++i)
			for (int k = 0; k < sides; ++k) {
				const float a = 2.f * kPi * float(i) / float(rings);
				const FVector2 d = Around(k, sides) * (middle + std::cos(a) * tube);
				m.points.push_back({d.x, std::sin(a) * tube, d.y});
			}
		Skin(m, 0, rings, sides, true);
		return m;
	}
	default:
		for (int i = 0; i < 8; ++i)
			m.points.push_back({i & 1 ? 0.5f : -0.5f, i & 2 ? 0.5f : -0.5f, i & 4 ? 0.5f : -0.5f});
		for (const auto &f : {std::array<Index, 4>{1, 0, 2, 3}, {4, 5, 7, 6}, {0, 4, 6, 2}, {5, 1, 3, 7}, {0, 1, 5, 4}, {6, 7, 3, 2}}) {
			Quad(m, f[0], f[1], f[2], f[3], 0, 1, 1, 0);
			m.faces.back().smooth = false;
		}
		return m;
	}
}

// ── Sélection ────────────────────────────────────────────────────────────────

std::vector<Index> FacesOfPoints(const Mesh &mesh, std::span<const Index> points) {
	const auto on = Marks(points, mesh.points.size());
	std::vector<Index> out;
	for (Index f = 0; f < mesh.faces.size(); ++f)
		if (std::ranges::all_of(mesh.faces[f].points, [&](Index p) { return on[p] != 0; }))
			out.push_back(f);
	return out;
}
std::vector<Index> PointsOfFaces(const Mesh &mesh, std::span<const Index> faces) {
	std::vector<uint8_t> on(mesh.points.size(), 0);
	for (const Index f : faces)
		if (f < mesh.faces.size())
			for (const Index p : mesh.faces[f].points)
				on[p] = 1;
	return Listed(on);
}
std::vector<Index> GrowPoints(const Mesh &mesh, std::span<const Index> points) {
	const auto on = Marks(points, mesh.points.size());
	auto grown = on;
	for (const Edge &e : mesh.Edges())
		if (on[e.first] || on[e.second])
			grown[e.first] = grown[e.second] = 1;
	return Listed(grown);
}
std::vector<Index> LinkedPoints(const Mesh &mesh, std::span<const Index> points) {
	std::vector<Index> root(mesh.points.size());
	std::iota(root.begin(), root.end(), Index(0));
	const auto find = [&](Index i) {
		while (root[i] != i)
			i = root[i] = root[root[i]];
		return i;
	};
	for (const Edge &e : mesh.Edges())
		root[find(e.first)] = find(e.second);
	std::set<Index> wanted;
	for (const Index p : points)
		if (p < mesh.points.size())
			wanted.insert(find(p));
	std::vector<Index> out;
	for (Index i = 0; i < mesh.points.size(); ++i)
		if (wanted.contains(find(i)))
			out.push_back(i);
	return out;
}

namespace {

/// Anneau de quadrilatères : pour chacun, sa face et le coin où commence l'arête coupée.
struct Ring {
	std::vector<Edge> edges; // orientées : (bas, haut) du même côté tout le long
	std::vector<Index> faces; // entre une arête et la suivante
	bool closed = false;
};
Ring WalkRing(const Mesh &mesh, Edge start) {
	std::map<Edge, std::vector<Index>> uses;
	for (Index f = 0; f < mesh.faces.size(); ++f) {
		const auto &p = mesh.faces[f].points;
		for (size_t i = 0; i < p.size(); ++i)
			uses[MakeEdge(p[i], p[(i + 1) % p.size()])].push_back(f);
	}
	Ring out;
	const auto it = uses.find(MakeEdge(start.first, start.second));
	if (it == uses.end())
		return out;
	out.edges.push_back(start);
	std::set<Index> seen;
	const auto walk = [&](Edge e, Index face, bool front) {
		while (seen.insert(face).second && mesh.faces[face].points.size() == 4) {
			const auto &p = mesh.faces[face].points;
			size_t k = 0;
			while (MakeEdge(p[k], p[(k + 1) % 4]) != MakeEdge(e.first, e.second))
				++k;
			// L'arête d'en face, tournée dans le même sens que celle-ci.
			const Edge next = p[k] == e.first ? Edge{p[(k + 3) % 4], p[(k + 2) % 4]} : Edge{p[(k + 2) % 4], p[(k + 3) % 4]};
			out.faces.insert(front ? out.faces.begin() : out.faces.end(), face);
			if (MakeEdge(next.first, next.second) == MakeEdge(start.first, start.second)) {
				out.closed = true;
				return;
			}
			out.edges.insert(front ? out.edges.begin() : out.edges.end(), next);
			const auto &both = uses[MakeEdge(next.first, next.second)];
			if (both.size() != 2)
				return;
			face = both[0] == face ? both[1] : both[0];
			e = next;
		}
	};
	walk(start, it->second[0], false);
	if (!out.closed && it->second.size() == 2)
		walk(start, it->second[1], true);
	return out;
}

} // namespace

std::vector<Edge> EdgeRing(const Mesh &mesh, Edge edge) { return WalkRing(mesh, edge).edges; }

// ── Modification ─────────────────────────────────────────────────────────────

std::vector<Index> Append(Mesh &mesh, const Mesh &other) {
	const Index base = Index(mesh.points.size());
	std::vector<Index> out;
	mesh.points.insert(mesh.points.end(), other.points.begin(), other.points.end());
	for (Face f : other.faces) {
		for (Index &p : f.points)
			p += base;
		out.push_back(Index(mesh.faces.size()));
		mesh.faces.push_back(std::move(f));
	}
	return out;
}
void Translate(Mesh &mesh, std::span<const Index> points, const FVector3 &delta) {
	for (const Index i : points)
		if (i < mesh.points.size())
			mesh.points[i] += delta;
}
void Transform(Mesh &mesh, std::span<const Index> points, const FVector3 &pivot, const std::array<FVector3, 3> &axes) {
	for (const Index i : points)
		if (i < mesh.points.size()) {
			const FVector3 d = mesh.points[i] - pivot;
			mesh.points[i] = pivot + axes[0] * d.x + axes[1] * d.y + axes[2] * d.z;
		}
}
std::vector<Index> Extrude(Mesh &mesh, std::span<const Index> faces, float distance) {
	const auto on = Marks(faces, mesh.faces.size());
	const std::vector<Index> chosen = Listed(on);
	if (chosen.empty())
		return {};
	std::map<std::pair<Index, Index>, std::pair<Index, size_t>> border; // arête orientée → face, coin
	FVector3 way;
	for (const Index f : chosen) {
		const auto &p = mesh.faces[f].points;
		way += Area(mesh, mesh.faces[f]);
		for (size_t i = 0; i < p.size(); ++i)
			if (const auto back = border.find({p[(i + 1) % p.size()], p[i]}); back != border.end())
				border.erase(back);
			else
				border[{p[i], p[(i + 1) % p.size()]}] = {f, i};
	}
	way = way.Normalized();
	if (way.LengthSq() < 0.5f)
		way = mesh.FaceNormal(chosen[0]);
	std::map<Index, Index> copy; // sommet → son double, au bout
	for (const Index p : PointsOfFaces(mesh, chosen))
		copy[p] = Index(mesh.points.size()), mesh.points.push_back(mesh.points[p] + way * distance);
	for (const auto &[edge, from] : border) {
		const Face &f = mesh.faces[from.first];
		const FVector2 a = f.uv[from.second], b = f.uv[(from.second + 1) % f.uv.size()];
		Face wall{{edge.first, edge.second, copy[edge.second], copy[edge.first]}, {a, b, b, a}, f.material, f.smooth};
		mesh.faces.push_back(std::move(wall));
	}
	for (const Index f : chosen)
		for (Index &p : mesh.faces[f].points)
			p = copy[p];
	DropLoosePoints(mesh);
	return chosen;
}
std::vector<Index> Inset(Mesh &mesh, std::span<const Index> faces, float amount) {
	const std::vector<Index> chosen = Listed(Marks(faces, mesh.faces.size()));
	amount = std::clamp(amount, 0.f, 0.999f);
	for (const Index f : chosen) {
		const Face outer = mesh.faces[f];
		const FVector3 c = mesh.FaceCenter(f);
		FVector2 mid;
		for (const FVector2 &t : outer.uv)
			mid += t / float(outer.uv.size());
		Face inner = outer;
		for (size_t i = 0; i < outer.points.size(); ++i) {
			inner.points[i] = Index(mesh.points.size());
			const FVector3 p = mesh.points[outer.points[i]];
			mesh.points.push_back(p + (c - p) * amount);
			inner.uv[i] = outer.uv[i] + (mid - outer.uv[i]) * amount;
		}
		for (size_t i = 0; i < outer.points.size(); ++i) {
			const size_t j = (i + 1) % outer.points.size();
			mesh.faces.push_back({{outer.points[i], outer.points[j], inner.points[j], inner.points[i]}, {outer.uv[i], outer.uv[j], inner.uv[j], inner.uv[i]}, outer.material, outer.smooth});
		}
		mesh.faces[f] = std::move(inner);
	}
	return chosen;
}

namespace {

/// Coupe les faces marquées autour de leur centre ; les voisines gagnent les milieux des arêtes communes.
std::vector<Index> SplitFaces(Mesh &mesh, const std::vector<uint8_t> &on, std::map<Edge, Index> &middle, std::vector<Index> &centers) {
	const auto between = [&](Index a, Index b) {
		const auto [it, fresh] = middle.try_emplace(MakeEdge(a, b), Index(mesh.points.size()));
		if (fresh)
			mesh.points.push_back((mesh.points[a] + mesh.points[b]) * 0.5f);
		return it->second;
	};
	centers.assign(mesh.faces.size(), kNone);
	for (Index f = 0; f < on.size(); ++f)
		if (on[f]) {
			const auto points = mesh.faces[f].points;
			for (size_t i = 0; i < points.size(); ++i)
				(void)between(points[i], points[(i + 1) % points.size()]);
			centers[f] = Index(mesh.points.size());
			mesh.points.push_back(mesh.FaceCenter(f));
		}
	std::vector<Face> next;
	std::vector<Index> made;
	for (Index f = 0; f < mesh.faces.size(); ++f) {
		const Face &old = mesh.faces[f];
		const size_t n = old.points.size();
		if (!on[f]) {
			Face g{.points = {}, .uv = {}, .material = old.material, .smooth = old.smooth};
			for (size_t i = 0; i < n; ++i) {
				g.points.push_back(old.points[i]), g.uv.push_back(old.uv[i]);
				if (const auto it = middle.find(MakeEdge(old.points[i], old.points[(i + 1) % n])); it != middle.end())
					g.points.push_back(it->second), g.uv.push_back((old.uv[i] + old.uv[(i + 1) % n]) * 0.5f);
			}
			next.push_back(std::move(g));
			continue;
		}
		FVector2 mid;
		for (const FVector2 &t : old.uv)
			mid += t / float(n);
		for (size_t i = 0; i < n; ++i) {
			const size_t j = (i + 1) % n, h = (i + n - 1) % n;
			made.push_back(Index(next.size()));
			next.push_back({{old.points[i], middle[MakeEdge(old.points[i], old.points[j])], centers[f], middle[MakeEdge(old.points[h], old.points[i])]},
							{old.uv[i], (old.uv[i] + old.uv[j]) * 0.5f, mid, (old.uv[h] + old.uv[i]) * 0.5f},
							old.material,
							old.smooth});
		}
	}
	mesh.faces = std::move(next);
	return made;
}

} // namespace

std::vector<Index> Subdivide(Mesh &mesh, std::span<const Index> faces) {
	std::map<Edge, Index> middle;
	std::vector<Index> centers;
	return SplitFaces(mesh, Marks(faces, mesh.faces.size()), middle, centers);
}
void Smooth(Mesh &mesh) {
	const Mesh old = mesh;
	std::map<Edge, Index> middle;
	std::vector<Index> centers;
	(void)SplitFaces(mesh, std::vector<uint8_t>(mesh.faces.size(), 1), middle, centers);
	std::map<Edge, std::vector<Index>> uses;
	std::vector<std::vector<Index>> around(old.points.size());
	for (Index f = 0; f < old.faces.size(); ++f) {
		const auto &p = old.faces[f].points;
		for (size_t i = 0; i < p.size(); ++i)
			uses[MakeEdge(p[i], p[(i + 1) % p.size()])].push_back(f), around[p[i]].push_back(f);
	}
	std::vector<FVector3> edgeSum(old.points.size()), openSum(old.points.size());
	std::vector<int> edges(old.points.size(), 0), open(old.points.size(), 0);
	for (const auto &[e, f] : uses) {
		const FVector3 mid = (old.points[e.first] + old.points[e.second]) * 0.5f;
		if (f.size() == 2)
			mesh.points[middle[e]] = (mid * 2.f + old.FaceCenter(f[0]) + old.FaceCenter(f[1])) * 0.25f;
		for (const Index p : {e.first, e.second}) {
			edgeSum[p] += mid, ++edges[p];
			if (f.size() != 2)
				openSum[p] += mid, ++open[p];
		}
	}
	for (Index p = 0; p < old.points.size(); ++p) {
		if (around[p].empty())
			continue;
		if (open[p]) { // bord : la courbe du bord seule, un coin reste en place
			mesh.points[p] = open[p] == 2 ? old.points[p] * 0.5f + openSum[p] * 0.25f : old.points[p];
			continue;
		}
		const float n = float(edges[p]);
		FVector3 middleOfFaces;
		for (const Index f : around[p])
			middleOfFaces += old.FaceCenter(f) / float(around[p].size());
		mesh.points[p] = (middleOfFaces + edgeSum[p] * (2.f / n) + old.points[p] * (n - 3.f)) / n;
	}
}
std::vector<Index> LoopCut(Mesh &mesh, Edge edge, float at) {
	const Ring ring = WalkRing(mesh, edge);
	if (ring.faces.empty())
		return {};
	at = std::clamp(at, 0.001f, 0.999f);
	std::vector<Index> made;
	for (const Edge &e : ring.edges) {
		made.push_back(Index(mesh.points.size()));
		mesh.points.push_back(mesh.points[e.first] + (mesh.points[e.second] - mesh.points[e.first]) * at);
	}
	for (size_t i = 0; i < ring.faces.size(); ++i) {
		const Edge a = ring.edges[i];
		const Index ma = made[i], mb = made[(i + 1) % made.size()];
		const Face old = mesh.faces[ring.faces[i]];
		size_t k = 0;
		while (MakeEdge(old.points[k], old.points[(k + 1) % 4]) != MakeEdge(a.first, a.second))
			++k;
		const std::array<size_t, 4> c{k, (k + 1) % 4, (k + 2) % 4, (k + 3) % 4};
		const float t = old.points[c[0]] == a.first ? at : 1.f - at;
		const FVector2 ua = old.uv[c[0]] + (old.uv[c[1]] - old.uv[c[0]]) * t, ub = old.uv[c[3]] + (old.uv[c[2]] - old.uv[c[3]]) * t;
		mesh.faces[ring.faces[i]] = {{old.points[c[0]], ma, mb, old.points[c[3]]}, {old.uv[c[0]], ua, ub, old.uv[c[3]]}, old.material, old.smooth};
		mesh.faces.push_back({{ma, old.points[c[1]], old.points[c[2]], mb}, {ua, old.uv[c[1]], old.uv[c[2]], ub}, old.material, old.smooth});
	}
	// Les faces où l'anneau s'arrête gagnent le nouveau sommet sur leur bord : pas de fente.
	const std::set<Index> cut(ring.faces.begin(), ring.faces.end());
	std::map<Edge, Index> split;
	for (size_t i = 0; i < ring.edges.size(); ++i)
		split[MakeEdge(ring.edges[i].first, ring.edges[i].second)] = made[i];
	const float ratio = at;
	for (Index f = 0; f < mesh.faces.size(); ++f) {
		Face &face = mesh.faces[f];
		for (size_t i = 0; i < face.points.size(); ++i) {
			const size_t j = (i + 1) % face.points.size();
			if (const auto it = split.find(MakeEdge(face.points[i], face.points[j])); it != split.end()) {
				const auto e = std::ranges::find_if(ring.edges, [&](const Edge &x) { return x.first == face.points[i] && x.second == face.points[j]; });
				const FVector2 uv = face.uv[i] + (face.uv[j] - face.uv[i]) * (e != ring.edges.end() ? ratio : 1.f - ratio);
				face.points.insert(face.points.begin() + std::ptrdiff_t(i) + 1, it->second);
				face.uv.insert(face.uv.begin() + std::ptrdiff_t(i) + 1, uv);
				++i;
			}
		}
	}
	return made;
}
void DeleteFaces(Mesh &mesh, std::span<const Index> faces) {
	const auto on = Marks(faces, mesh.faces.size());
	std::vector<uint8_t> touched(mesh.points.size(), 0);
	for (const Index p : PointsOfFaces(mesh, faces))
		touched[p] = 1;
	size_t i = 0;
	std::erase_if(mesh.faces, [&](const Face &) { return on[i++] != 0; });
	DropLoosePoints(mesh, &touched);
}
void DeletePoints(Mesh &mesh, std::span<const Index> points) {
	const auto on = Marks(points, mesh.points.size());
	std::erase_if(mesh.faces, [&](const Face &f) { return std::ranges::any_of(f.points, [&](Index p) { return on[p] != 0; }); });
	DropLoosePoints(mesh);
}
void Flip(Mesh &mesh, std::span<const Index> faces) {
	for (const Index f : Listed(Marks(faces, mesh.faces.size())))
		std::ranges::reverse(mesh.faces[f].points), std::ranges::reverse(mesh.faces[f].uv);
}
size_t Weld(Mesh &mesh, std::span<const Index> points, float distance) {
	const auto on = Marks(points, mesh.points.size(), true);
	const std::vector<Index> list = Listed(on);
	const size_t before = mesh.points.size();
	std::vector<Index> to(before), order = list;
	std::iota(to.begin(), to.end(), Index(0));
	std::ranges::sort(order, {}, [&](Index i) { return mesh.points[i].x; }); // balayage le long de X
	for (size_t i = 0; i < order.size(); ++i) {
		if (to[order[i]] != order[i])
			continue;
		for (size_t j = i + 1; j < order.size() && mesh.points[order[j]].x - mesh.points[order[i]].x <= distance; ++j)
			if (to[order[j]] == order[j] && mesh.points[order[j]].DistanceSq(mesh.points[order[i]]) <= distance * distance)
				to[order[j]] = order[i];
	}
	Remap(mesh, to);
	return before - mesh.points.size();
}
Index Merge(Mesh &mesh, std::span<const Index> points) {
	const std::vector<Index> list = Listed(Marks(points, mesh.points.size()));
	if (list.size() < 2)
		return kNone;
	FVector3 c;
	for (const Index i : list)
		c += mesh.points[i] / float(list.size());
	std::vector<Index> to(mesh.points.size());
	std::iota(to.begin(), to.end(), Index(0));
	for (const Index i : list)
		to[i] = list[0];
	mesh.points[list[0]] = c;
	Remap(mesh, to);
	const auto it = std::ranges::find(mesh.points, c);
	return it == mesh.points.end() ? kNone : Index(it - mesh.points.begin());
}
std::vector<Index> FillHoles(Mesh &mesh, std::span<const Index> points) {
	const auto on = Marks(points, mesh.points.size(), true);
	std::map<Edge, int> uses;
	for (const Face &f : mesh.faces)
		for (size_t i = 0; i < f.points.size(); ++i)
			++uses[MakeEdge(f.points[i], f.points[(i + 1) % f.points.size()])];
	std::multimap<Index, Index> next; // le trou se parcourt à l'envers des faces voisines
	for (const Face &f : mesh.faces)
		for (size_t i = 0; i < f.points.size(); ++i) {
			const Index a = f.points[i], b = f.points[(i + 1) % f.points.size()];
			if (uses[MakeEdge(a, b)] == 1 && on[a] && on[b])
				next.emplace(b, a);
		}
	std::vector<Index> made;
	while (!next.empty()) {
		std::vector<Index> loop{next.begin()->first};
		for (auto it = next.begin(); it != next.end(); it = next.find(loop.back())) {
			loop.push_back(it->second);
			next.erase(it);
			if (loop.back() == loop.front())
				break;
		}
		if (loop.size() < 4 || loop.back() != loop.front())
			continue;
		loop.pop_back();
		Face f{.points = loop, .uv = {}, .material = 0, .smooth = true};
		for (size_t i = 0; i < loop.size(); ++i) {
			const float a = 2.f * kPi * float(i) / float(loop.size());
			f.uv.push_back({0.5f + 0.5f * std::cos(a), 0.5f - 0.5f * std::sin(a)});
		}
		made.push_back(Index(mesh.faces.size()));
		mesh.faces.push_back(std::move(f));
	}
	return made;
}
bool Bridge(Mesh &mesh, Index a, Index b) {
	if (a == b || a >= mesh.faces.size() || b >= mesh.faces.size() || mesh.faces[a].points.size() != mesh.faces[b].points.size())
		return false;
	const Face fa = mesh.faces[a], fb = mesh.faces[b];
	const size_t n = fa.points.size();
	if (std::ranges::any_of(fa.points, [&](Index p) { return std::ranges::find(fb.points, p) != fb.points.end(); }))
		return false;
	size_t best = 0; // décalage le moins vrillé ; `b` se parcourt à l'envers, elle regarde `a`
	float shortest = 1e30f;
	for (size_t shift = 0; shift < n; ++shift) {
		float total = 0.f;
		for (size_t i = 0; i < n; ++i)
			total += mesh.points[fa.points[i]].DistanceSq(mesh.points[fb.points[(shift + n - i) % n]]);
		if (total < shortest)
			shortest = total, best = shift;
	}
	for (size_t i = 0; i < n; ++i) {
		const size_t j = (i + 1) % n;
		const float u0 = float(i) / float(n), u1 = float(i + 1) / float(n);
		mesh.faces.push_back({{fa.points[i], fa.points[j], fb.points[(best + n - j) % n], fb.points[(best + n - i) % n]}, {{u0, 1}, {u1, 1}, {u1, 0}, {u0, 0}}, fa.material, fa.smooth});
	}
	const std::array<Index, 2> ends{a, b};
	DeleteFaces(mesh, ends);
	return true;
}
void Mirror(Mesh &mesh, int axis, bool keepPositive, float weld) {
	axis = std::clamp(axis, 0, 2);
	const float sign = keepPositive ? 1.f : -1.f;
	std::vector<Index> wrong;
	for (Index f = 0; f < mesh.faces.size(); ++f)
		if (mesh.FaceCenter(f)[axis] * sign < -weld)
			wrong.push_back(f);
	DeleteFaces(mesh, wrong);
	std::vector<Index> flat; // une face posée dans le plan deviendrait une cloison
	for (Index f = 0; f < mesh.faces.size(); ++f)
		if (std::ranges::all_of(mesh.faces[f].points, [&](Index p) { return std::abs(mesh.points[p][axis]) <= weld; }))
			flat.push_back(f);
	DeleteFaces(mesh, flat);
	for (FVector3 &p : mesh.points)
		if (p[axis] * sign < weld)
			p[axis] = 0.f;
	Mesh other = mesh;
	for (FVector3 &p : other.points)
		p[axis] = -p[axis];
	for (Face &f : other.faces)
		std::ranges::reverse(f.points), std::ranges::reverse(f.uv);
	(void)Append(mesh, other);
	std::vector<Index> seam;
	for (Index i = 0; i < mesh.points.size(); ++i)
		if (mesh.points[i][axis] == 0.f)
			seam.push_back(i);
	if (!seam.empty())
		(void)Weld(mesh, seam, 1e-6f);
}
Mesh Extract(const Mesh &mesh, std::span<const Index> faces) {
	Mesh out;
	out.points = mesh.points;
	for (const Index f : Listed(Marks(faces, mesh.faces.size())))
		out.faces.push_back(mesh.faces[f]);
	DropLoosePoints(out);
	return out;
}
void Solidify(Mesh &mesh, float thickness) {
	const std::vector<Edge> open = mesh.OpenEdges();
	const std::set<Edge> border(open.begin(), open.end());
	std::vector<FVector3> normal(mesh.points.size());
	for (const Face &f : mesh.faces)
		for (const Index p : f.points)
			normal[p] += Area(mesh, f);
	const Index base = Index(mesh.points.size());
	const size_t faces = mesh.faces.size();
	for (Index i = 0; i < base; ++i)
		mesh.points.push_back(mesh.points[i] - normal[i].Normalized() * thickness);
	for (size_t f = 0; f < faces; ++f) {
		const Face front = mesh.faces[f];
		for (size_t i = 0; i < front.points.size(); ++i) {
			const size_t j = (i + 1) % front.points.size();
			const Index a = front.points[i], b = front.points[j];
			if (border.contains(MakeEdge(a, b)))
				mesh.faces.push_back({{b, a, a + base, b + base}, {front.uv[j], front.uv[i], front.uv[i], front.uv[j]}, front.material, front.smooth});
		}
		Face back = front;
		for (Index &p : back.points)
			p += base;
		std::ranges::reverse(back.points), std::ranges::reverse(back.uv);
		mesh.faces.push_back(std::move(back));
	}
}

// ── Sculpture ────────────────────────────────────────────────────────────────

size_t Sculpt(Mesh &mesh, const Brush &brush, std::span<const Index> mask) {
	const auto on = Marks(mask, mesh.points.size(), true);
	const float r2 = brush.radius * brush.radius;
	std::vector<std::pair<Index, float>> hit; // sommet, force (douce au bord)
	for (Index i = 0; i < mesh.points.size(); ++i)
		if (const float d2 = mesh.points[i].DistanceSq(brush.center); on[i] && d2 < r2) {
			const float k = 1.f - d2 / r2;
			hit.emplace_back(i, k * k);
		}
	if (hit.empty())
		return 0;
	std::vector<FVector3> aim(mesh.points.size());
	std::vector<int> count(mesh.points.size(), 0);
	if (brush.kind == BrushKind::Inflate) {
		for (const Face &f : mesh.faces)
			for (const Index p : f.points)
				aim[p] += Area(mesh, f);
	} else if (brush.kind == BrushKind::Smooth) {
		for (const Edge &e : mesh.Edges()) {
			aim[e.first] += mesh.points[e.second], ++count[e.first];
			aim[e.second] += mesh.points[e.first], ++count[e.second];
		}
	}
	FVector3 plane;
	float weight = 0.f;
	for (const auto &[i, k] : hit)
		plane += mesh.points[i] * k, weight += k;
	plane /= weight;
	const float step = brush.strength * brush.radius * 0.25f;
	for (const auto &[i, k] : hit) {
		FVector3 &p = mesh.points[i];
		switch (brush.kind) {
		case BrushKind::Grab: p += brush.delta * k; break;
		case BrushKind::Draw: p += brush.normal * (step * k); break;
		case BrushKind::Inflate: p += aim[i].Normalized() * (step * k); break;
		case BrushKind::Smooth:
			if (count[i])
				p += (aim[i] / float(count[i]) - p) * (std::clamp(std::abs(brush.strength), 0.f, 1.f) * k);
			break;
		case BrushKind::Flatten: p -= brush.normal * ((p - plane).Dot(brush.normal) * brush.strength * k); break;
		case BrushKind::Pinch: {
			const FVector3 d = brush.center - p;
			p += (d - brush.normal * d.Dot(brush.normal)) * (brush.strength * 0.3f * k);
			break;
		}
		default: break;
		}
	}
	return hit.size();
}

// ── Dépliage ─────────────────────────────────────────────────────────────────

void UnwrapFaces(Mesh &mesh, Unwrap kind, std::span<const Index> faces, float margin) {
	const std::vector<Index> chosen = Listed(Marks(faces, mesh.faces.size(), true));
	if (chosen.empty())
		return;
	const Mesh part = Extract(mesh, chosen);
	const math::FAABB box = part.Bounds();
	const FVector3 c = box.Center();
	struct Island {
		std::vector<Index> faces;
		FVector2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
	};
	std::array<Island, 6> islands;
	FVector3 mean;
	for (const Index f : chosen)
		mean += Area(mesh, mesh.faces[f]);
	mean = mean.LengthSq() > 1e-12f ? mean.Normalized() : mesh.FaceNormal(chosen[0]);
	const auto sideOf = [](const FVector3 &n) {
		const FVector3 a = math::Abs(n);
		return a.x >= a.y && a.x >= a.z ? (n.x > 0 ? 0 : 1) : a.y >= a.z ? (n.y > 0 ? 2 : 3) : (n.z > 0 ? 4 : 5);
	};
	const auto flat = [](const FVector3 &p, int side) -> FVector2 {
		switch (side) {
		case 0: return {-p.z, -p.y};
		case 1: return {p.z, -p.y};
		case 2: return {p.x, p.z};
		case 3: return {p.x, -p.z};
		case 4: return {p.x, -p.y};
		default: return {-p.x, -p.y};
		}
	};
	const float around = std::max({box.Extent().x, box.Extent().z, 1e-4f}) * kPi;
	for (const Index f : chosen) {
		Face &face = mesh.faces[f];
		const FVector3 middle = mesh.FaceCenter(f) - c;
		const int side = kind == Unwrap::Box ? sideOf(mesh.FaceNormal(f)) : kind == Unwrap::Planar ? sideOf(mean) : 0;
		Island &island = islands[size_t(side)];
		island.faces.push_back(f);
		const float turn = std::atan2(middle.x, middle.z);
		for (size_t i = 0; i < face.points.size(); ++i) {
			const FVector3 p = mesh.points[face.points[i]] - c;
			FVector2 t = flat(p, side);
			if (kind == Unwrap::Cylinder || kind == Unwrap::Sphere) {
				const bool pole = std::hypot(p.x, p.z) < 1e-5f;
				float a = pole ? turn : std::atan2(p.x, p.z);
				a += a - turn > kPi ? -2.f * kPi : a - turn < -kPi ? 2.f * kPi : 0.f; // la couture ne traverse aucune face
				const float v = kind == Unwrap::Cylinder ? -p.y : std::acos(std::clamp(p.y / std::max(p.Length(), 1e-6f), -1.f, 1.f)) / kPi * around;
				t = {a / kPi * around, v};
			}
			face.uv[i] = t;
			island.lo = {std::min(island.lo.x, t.x), std::min(island.lo.y, t.y)};
			island.hi = {std::max(island.hi.x, t.x), std::max(island.hi.y, t.y)};
		}
	}
	std::vector<Island *> order;
	for (Island &i : islands)
		if (!i.faces.empty())
			order.push_back(&i);
	std::ranges::sort(order, std::ranges::greater{}, [](const Island *i) { return i->hi.y - i->lo.y; });
	// Étagères : la plus grande échelle où tout tient dans le carré.
	const auto place = [&](float scale, std::vector<FVector2> *out) {
		float x = margin, y = margin, shelf = 0.f;
		for (const Island *i : order) {
			const FVector2 size = (i->hi - i->lo) * scale;
			if (x + size.x + margin > 1.f)
				x = margin, y += shelf + margin, shelf = 0.f;
			if (x + size.x + margin > 1.00001f || y + size.y + margin > 1.00001f)
				return false;
			if (out)
				out->push_back({x, y});
			x += size.x + margin, shelf = std::max(shelf, size.y);
		}
		return true;
	};
	float low = 0.f, high = 1.f;
	while (high < 1e6f && place(high, nullptr))
		high *= 2.f;
	for (int i = 0; i < 30; ++i)
		(place((low + high) * 0.5f, nullptr) ? low : high) = (low + high) * 0.5f;
	std::vector<FVector2> at;
	if (!place(low, &at))
		return;
	for (size_t i = 0; i < order.size(); ++i)
		for (const Index f : order[i]->faces)
			for (FVector2 &t : mesh.faces[f].uv)
				t = at[i] + (t - order[i]->lo) * low;
}

void Clean(Mesh &mesh) {
	for (FVector3 &p : mesh.points)
		if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
			p = {};
	std::erase_if(mesh.faces, [&](const Face &f) { return std::ranges::any_of(f.points, [&](Index p) { return p >= mesh.points.size(); }); });
	for (Face &f : mesh.faces) {
		f.uv.resize(f.points.size());
		for (FVector2 &t : f.uv)
			if (!std::isfinite(t.x) || !std::isfinite(t.y))
				t = {};
	}
	std::vector<Index> same(mesh.points.size());
	std::iota(same.begin(), same.end(), Index(0));
	Remap(mesh, same);
}

} // namespace polymesh
