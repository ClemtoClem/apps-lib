// Définitions de modeling/sketch/profile.hpp
#include "sandbox/modeling/sketch/profile.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <set>
#include <unordered_map>
#include <utility>

namespace modeling::sketch {

double ProfileLoop::SignedArea() const noexcept {
	double twice = 0.0;
	for (size_t i = 0; i < points.size(); ++i) {
		const Vec2d &a = points[i];
		const Vec2d &b = points[(i + 1) % points.size()];
		twice += a.x * b.y - b.x * a.y;
	}
	return 0.5 * twice;
}

double ProfileLoop::Area() const noexcept { return std::fabs(SignedArea()); }

namespace {

struct Node {
	Vec2d p;
	std::vector<size_t> outgoing; // index des demi-arêtes sortantes, triées par angle
};

struct HalfEdge {
	size_t from = 0;
	size_t to = 0;
	size_t twin = 0;
	CurveId source = kInvalidId;
	bool used = false;
};

struct RawLoop {
	std::vector<Vec2d> points;
	std::vector<CurveId> sources;
	std::vector<CurveId> edgeSources; ///< courbe de chaque côté
	double area = 0.0;
	int component = 0;
	size_t index = 0;
};

/// Clé de soudure : grille de tolérance (comme le maillage de vertices de `Model`).
struct NodeKey {
	int64_t x = 0, y = 0;
	bool operator<(const NodeKey &o) const noexcept { return x != o.x ? x < o.x : y < o.y; }
	bool operator==(const NodeKey &) const = default;
};

double SignedArea(const std::vector<Vec2d> &points) {
	double twice = 0.0;
	for (size_t i = 0; i < points.size(); ++i) {
		const Vec2d &a = points[i];
		const Vec2d &b = points[(i + 1) % points.size()];
		twice += a.x * b.y - b.x * a.y;
	}
	return 0.5 * twice;
}

bool PointInPolygon(const Vec2d &p, const std::vector<Vec2d> &polygon) {
	bool inside = false;
	for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
		const Vec2d &a = polygon[i], &b = polygon[j];
		const bool crosses = ((a.y > p.y) != (b.y > p.y));
		if (!crosses)
			continue;
		const double x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
		if (p.x < x)
			inside = !inside;
	}
	return inside;
}

double PointSegmentDistance(const Vec2d &p, const Vec2d &a, const Vec2d &b) {
	const Vec2d ab = b - a;
	const double lengthSq = ab.LengthSq();
	if (lengthSq <= 1e-30)
		return (p - a).Length();
	const double t = std::clamp((p - a).Dot(ab) / lengthSq, 0.0, 1.0);
	return (p - (a + ab * t)).Length();
}

bool OnBoundary(const Vec2d &p, const std::vector<Vec2d> &polygon, double tolerance) {
	for (size_t i = 0; i < polygon.size(); ++i)
		if (PointSegmentDistance(p, polygon[i], polygon[(i + 1) % polygon.size()]) <= tolerance)
			return true;
	return false;
}

/// `inner` est strictement à l'intérieur de `outer` (aucun sommet dehors, centroïde dedans).
bool ContainsLoop(const std::vector<Vec2d> &outer, const std::vector<Vec2d> &inner, double tolerance) {
	if (inner.size() < 3 || outer.size() < 3)
		return false;
	Vec2d centroid;
	for (const Vec2d &p : inner)
		centroid = centroid + p;
	centroid = centroid / static_cast<double>(inner.size());
	if (!PointInPolygon(centroid, outer))
		return false;
	for (const Vec2d &p : inner)
		if (!PointInPolygon(p, outer) && !OnBoundary(p, outer, tolerance))
			return false;
	return true;
}

void AddNode(std::map<NodeKey, Node> &nodes, const Vec2d &p, double tolerance) {
	const NodeKey key{static_cast<int64_t>(std::llround(p.x / tolerance)),
					  static_cast<int64_t>(std::llround(p.y / tolerance))};
	nodes.try_emplace(key, Node{p, {}});
}

size_t NodeIndex(const std::map<NodeKey, Node> &nodes, const Vec2d &p, double tolerance) {
	const NodeKey key{static_cast<int64_t>(std::llround(p.x / tolerance)),
					  static_cast<int64_t>(std::llround(p.y / tolerance))};
	size_t index = 0;
	for (auto it = nodes.begin(); it != nodes.end(); ++it, ++index)
		if (it->first == key)
			return index;
	return 0;
}

/// Découpe le graphe en faces élémentaires par parcours des demi-arêtes.
std::vector<RawLoop> ExtractLineFaces(const Sketch &sketch, double tolerance) {
	struct Segment {
		Vec2d a, b;
		CurveId source;
	};
	std::vector<Segment> segments;
	for (const Curve &curve : sketch.curves) {
		if (curve.construction || curve.kind != CurveKind::Line)
			continue;
		segments.push_back({sketch.points[curve.a].p, sketch.points[curve.b].p, curve.id});
	}
	std::vector<RawLoop> faces;
	if (segments.empty())
		return faces;

	// Découper chaque segment à toutes ses intersections (y compris les recouvrements).
	std::vector<std::vector<double>> cuts(segments.size());
	for (size_t i = 0; i < segments.size(); ++i)
		cuts[i] = {0.0, 1.0};
	for (size_t i = 0; i < segments.size(); ++i) {
		const Vec2d p = segments[i].a, r = segments[i].b - segments[i].a;
		const double rLenSq = r.LengthSq();
		if (rLenSq <= 1e-30)
			continue;
		for (size_t j = i + 1; j < segments.size(); ++j) {
			const Vec2d q = segments[j].a, s = segments[j].b - segments[j].a;
			const double sLenSq = s.LengthSq();
			if (sLenSq <= 1e-30)
				continue;
			const double rxs = r.Cross(s);
			const Vec2d qp = q - p;
			if (std::fabs(rxs) > 1e-14) {
				const double t = qp.Cross(s) / rxs;
				const double u = qp.Cross(r) / rxs;
				if (t > -1e-12 && t < 1.0 + 1e-12 && u > -1e-12 && u < 1.0 + 1e-12) {
					cuts[i].push_back(std::clamp(t, 0.0, 1.0));
					cuts[j].push_back(std::clamp(u, 0.0, 1.0));
				}
			} else if (std::fabs(qp.Cross(r)) <= tolerance * std::sqrt(rLenSq)) {
				// Segments colinéaires : projeter les extrémités de l'autre sur ce segment.
				const auto addProjection = [&](const Vec2d &point, std::vector<double> &target, const Vec2d &origin,
											   const Vec2d &dir, double dirLenSq) {
					const double t = (point - origin).Dot(dir) / dirLenSq;
					if (t > 1e-12 && t < 1.0 - 1e-12)
						target.push_back(t);
				};
				addProjection(q, cuts[i], p, r, rLenSq);
				addProjection(q + s, cuts[i], p, r, rLenSq);
				addProjection(p, cuts[j], q, s, sLenSq);
				addProjection(p + r, cuts[j], q, s, sLenSq);
			}
		}
	}

	// Sommets soudés et arêtes élémentaires (dédoublonnées).
	std::map<NodeKey, Node> nodes;
	std::vector<std::tuple<Vec2d, Vec2d, CurveId>> pieces;
	for (size_t i = 0; i < segments.size(); ++i) {
		std::vector<double> &ts = cuts[i];
		std::sort(ts.begin(), ts.end());
		std::vector<double> unique;
		for (const double t : ts) {
			if (unique.empty() || std::fabs(t - unique.back()) > 1e-10)
				unique.push_back(t);
		}
		const Vec2d direction = segments[i].b - segments[i].a;
		for (size_t k = 0; k + 1 < unique.size(); ++k) {
			const Vec2d a = segments[i].a + direction * unique[k];
			const Vec2d b = segments[i].a + direction * unique[k + 1];
			if ((b - a).Length() <= tolerance)
				continue;
			AddNode(nodes, a, tolerance);
			AddNode(nodes, b, tolerance);
			pieces.emplace_back(a, b, segments[i].source);
		}
	}
	if (nodes.size() < 3 || pieces.empty())
		return faces;

	std::vector<Node> nodeList;
	nodeList.reserve(nodes.size());
	for (auto &[key, node] : nodes)
		nodeList.push_back(std::move(node));
	const auto indexOf = [&](const std::map<NodeKey, Node> &sourceNodes, const Vec2d &p) {
		return NodeIndex(sourceNodes, p, tolerance);
	};

	struct UndirectedEdge {
		size_t a = 0, b = 0;
		CurveId source = kInvalidId;
	};
	std::vector<UndirectedEdge> edges;
	std::set<std::pair<size_t, size_t>> seen;
	for (const auto &[a, b, source] : pieces) {
		const size_t ia = indexOf(nodes, a);
		const size_t ib = indexOf(nodes, b);
		if (ia == ib)
			continue;
		const auto key = std::minmax(ia, ib);
		if (!seen.insert({key.first, key.second}).second)
			continue;
		edges.push_back({ia, ib, source});
	}
	if (edges.size() < 3)
		return faces;

	// Retirer itérativement les segments pendants (degré 1) : ils ne bordent aucune face.
	std::vector<uint8_t> alive(edges.size(), 1);
	bool changed = true;
	while (changed) {
		changed = false;
		std::vector<int> degree(nodeList.size(), 0);
		for (size_t e = 0; e < edges.size(); ++e)
			if (alive[e] != 0) {
				++degree[edges[e].a];
				++degree[edges[e].b];
			}
		for (size_t e = 0; e < edges.size(); ++e)
			if (alive[e] != 0 && (degree[edges[e].a] <= 1 || degree[edges[e].b] <= 1)) {
				alive[e] = 0;
				changed = true;
			}
	}

	// Demi-arêtes et listes d'adjacence triées par angle.
	std::vector<HalfEdge> halfEdges;
	for (size_t e = 0; e < edges.size(); ++e) {
		if (alive[e] == 0)
			continue;
		const size_t forward = halfEdges.size();
		const size_t backward = forward + 1;
		halfEdges.push_back(HalfEdge{edges[e].a, edges[e].b, backward, edges[e].source, false});
		halfEdges.push_back(HalfEdge{edges[e].b, edges[e].a, forward, edges[e].source, false});
		nodeList[edges[e].a].outgoing.push_back(forward);
		nodeList[edges[e].b].outgoing.push_back(backward);
	}
	for (Node &node : nodeList) {
		std::sort(node.outgoing.begin(), node.outgoing.end(), [&](size_t left, size_t right) {
			const HalfEdge &a = halfEdges[left], &b = halfEdges[right];
			return std::atan2(nodeList[a.to].p.y - node.p.y, nodeList[a.to].p.x - node.p.x) <
				   std::atan2(nodeList[b.to].p.y - node.p.y, nodeList[b.to].p.x - node.p.x);
		});
	}

	// Face à gauche d'un demi-arête : à l'arrivée, prendre l'arête qui précède le demi-tour.
	const auto faceNext = [&](size_t half) {
		const HalfEdge &edge = halfEdges[half];
		const Node &arrival = nodeList[edge.to];
		const auto position = std::find(arrival.outgoing.begin(), arrival.outgoing.end(), edge.twin);
		if (position == arrival.outgoing.end() || arrival.outgoing.empty())
			return half; // ne devrait pas arriver
		const size_t index = static_cast<size_t>(position - arrival.outgoing.begin());
		const size_t previous = (index + arrival.outgoing.size() - 1) % arrival.outgoing.size();
		return arrival.outgoing[previous];
	};

	for (size_t start = 0; start < halfEdges.size(); ++start) {
		if (halfEdges[start].used)
			continue;
		RawLoop loop;
		size_t current = start;
		size_t guard = 0;
		while (!halfEdges[current].used && guard++ <= halfEdges.size()) {
			halfEdges[current].used = true;
			loop.points.push_back(nodeList[halfEdges[current].from].p);
			loop.edgeSources.push_back(halfEdges[current].source);
			if (std::find(loop.sources.begin(), loop.sources.end(), halfEdges[current].source) == loop.sources.end())
				loop.sources.push_back(halfEdges[current].source);
			current = faceNext(current);
			if (current == start)
				break;
		}
		if (current != start || loop.points.size() < 3)
			continue;
		loop.area = SignedArea(loop.points);
		if (loop.area <= tolerance * tolerance)
			continue; // face extérieure (aire négative) ou dégénérée
		faces.push_back(std::move(loop));
	}
	return faces;
}

std::vector<RawLoop> ExtractCircles(const Sketch &sketch) {
	std::vector<RawLoop> loops;
	int component = 1; // 0 réservé aux faces de lignes (même composant)
	constexpr int kSegments = 48;
	for (const Curve &curve : sketch.curves) {
		if (curve.construction || curve.kind != CurveKind::Circle)
			continue;
		const Vec2d center = sketch.points[curve.a].p;
		const Vec2d rim = sketch.points[curve.b].p;
		const double radius = (rim - center).Length();
		if (radius <= 1e-12)
			continue;
		RawLoop loop;
		loop.component = component++;
		loop.sources.push_back(curve.id);
		loop.points.reserve(kSegments);
		for (int i = 0; i < kSegments; ++i) {
			const double angle = 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(kSegments);
			loop.points.push_back(center + Vec2d{std::cos(angle), std::sin(angle)} * radius);
		}
		loop.edgeSources.assign(loop.points.size(), curve.id);
		loop.area = std::fabs(SignedArea(loop.points));
		if (loop.area > 1e-16)
			loops.push_back(std::move(loop));
	}
	return loops;
}

} // namespace

ProfileSet FindProfiles(const Sketch &sketch, double tolerance) {
	ProfileSet result;
	const double eps = tolerance > 0.0 ? tolerance : 1e-7;
	if (sketch.points.empty() || sketch.curves.empty())
		return result;

	std::vector<RawLoop> loops = ExtractLineFaces(sketch, eps);
	{
		std::vector<RawLoop> circles = ExtractCircles(sketch);
		for (RawLoop &circle : circles)
			loops.push_back(std::move(circle));
	}
	if (loops.empty()) {
		for (const Curve &curve : sketch.curves)
			if (!curve.construction)
				result.openCurves.push_back(curve.id);
		return result;
	}
	for (size_t i = 0; i < loops.size(); ++i)
		loops[i].index = i;

	// Arbre d'inclusion : plus petite boucle contenant strictement chaque boucle.
	std::vector<int> parent(loops.size(), -1);
	for (size_t child = 0; child < loops.size(); ++child) {
		double bestArea = 0.0;
		for (size_t candidate = 0; candidate < loops.size(); ++candidate) {
			if (candidate == child || loops[candidate].area <= loops[child].area + eps * eps)
				continue;
			if (!ContainsLoop(loops[candidate].points, loops[child].points, eps))
				continue;
			if (parent[child] < 0 || loops[candidate].area < bestArea) {
				parent[child] = static_cast<int>(candidate);
				bestArea = loops[candidate].area;
			}
		}
	}

	for (const RawLoop &outer : loops) {
		Profile profile;
		profile.outer.points = outer.points;
		profile.outer.sources = outer.sources;
		profile.outer.edgeSources = outer.edgeSources;
		double netArea = outer.area;
		for (const RawLoop &hole : loops) {
			if (parent[hole.index] != static_cast<int>(outer.index))
				continue;
			ProfileLoop loop;
			loop.points.assign(hole.points.rbegin(), hole.points.rend()); // trou en sens horaire
			loop.sources = hole.sources;
			// Côté i du contour retourné = côté n−2−i de l'original.
			const size_t sides = hole.edgeSources.size();
			for (size_t i = 0; i < sides; ++i)
				loop.edgeSources.push_back(hole.edgeSources[(2 * sides - 2 - i) % sides]);
			profile.holes.push_back(std::move(loop));
			netArea -= hole.area;
		}
		profile.area = netArea;
		profile.sources = outer.sources;
		for (const ProfileLoop &hole : profile.holes)
			for (const CurveId source : hole.sources)
				if (std::find(profile.sources.begin(), profile.sources.end(), source) == profile.sources.end())
					profile.sources.push_back(source);
		if (profile.area > eps * eps)
			result.profiles.push_back(std::move(profile));
	}

	// Les boucles non retenues (aire nulle) et les courbes hors profils sont ouvertes.
	std::vector<CurveId> used;
	for (const Profile &profile : result.profiles)
		for (const CurveId source : profile.sources)
			if (std::find(used.begin(), used.end(), source) == used.end())
				used.push_back(source);
	for (const Curve &curve : sketch.curves)
		if (!curve.construction && std::find(used.begin(), used.end(), curve.id) == used.end())
			result.openCurves.push_back(curve.id);

	std::sort(result.profiles.begin(), result.profiles.end(), [](const Profile &a, const Profile &b) {
		if (std::fabs(a.area - b.area) > 1e-12)
			return a.area > b.area;
		return a.outer.points.front().x < b.outer.points.front().x;
	});
	return result;
}

} // namespace modeling::sketch
