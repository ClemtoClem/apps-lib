// Définitions de modeling/bevel.hpp. Calculs en double précision ; les sommets créés ne sont pas
// soudés par distance (identité topologique connue), si bien que les petits rayons restent exacts.
#include "sandbox/modeling/bevel.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <utility>

#include <sandbox/modeling/features/topology.hpp>
#include <sandbox/modeling/sketch/plane.hpp>

namespace modeling {

namespace {

using sketch::Vec3d;

constexpr double kTiny = 1e-9;

Vec3d ToD(const Vec3 &v) { return {double(v.x), double(v.y), double(v.z)}; }
Vec3 ToF(const Vec3d &v) { return {float(v.x), float(v.y), float(v.z)}; }

/// Interpolation sphérique entre deux vecteurs unitaires.
Vec3d Slerp(const Vec3d &a, const Vec3d &b, double t) {
	const double angle = std::acos(std::clamp(a.Dot(b), -1.0, 1.0));
	const double s = std::sin(angle);
	if (s < 1e-9)
		return (a * (1.0 - t) + b * t).Normalized();
	return a * (std::sin((1.0 - t) * angle) / s) + b * (std::sin(t * angle) / s);
}

/// Faces et arêtes autour d'un sommet.
struct Star {
	std::vector<EdgeId> edges; ///< arêtes qui bordent au moins une face
	std::vector<FaceId> faces;
};

/// Voisinage du modèle, calculé une fois.
struct Adjacency {
	explicit Adjacency(const Model &m) : model(m), edgeFaces(m.Edges().size()), stars(m.Vertices().size()) {
		for (size_t f = 0; f < m.Faces().size(); ++f) {
			const Face &face = m.Faces()[f];
			if (!face.alive)
				continue;
			const auto visit = [&](const Loop &loop) {
				for (size_t i = 0; i < loop.size(); ++i) {
					if (const EdgeId e = m.FindEdge(loop[i], loop[(i + 1) % loop.size()]); e != INVALID_ID)
						edgeFaces[e].push_back(FaceId(f));
					stars[loop[i]].faces.push_back(FaceId(f));
				}
			};
			visit(face.outer);
			for (const Loop &h : face.holes)
				visit(h);
		}
		for (size_t e = 0; e < edgeFaces.size(); ++e)
			if (!edgeFaces[e].empty()) {
				stars[m.Edges()[e].a].edges.push_back(EdgeId(e));
				stars[m.Edges()[e].b].edges.push_back(EdgeId(e));
			}
	}

	[[nodiscard]] Vec3d Position(VertexId v) const { return ToD(model.Position(v)); }
	[[nodiscard]] Vec3d Normal(FaceId f) const {
		// Recalculée en double : la normale stockée est en simple précision.
		const Loop &loop = model.Faces()[f].outer;
		Vec3d n;
		const Vec3d origin = Position(loop[0]);
		for (size_t i = 1; i + 1 < loop.size(); ++i)
			n = n + (Position(loop[i]) - origin).Cross(Position(loop[i + 1]) - origin);
		return n.Normalized();
	}
	/// Direction de l'arête en partant de `from`.
	[[nodiscard]] Vec3d Direction(EdgeId e, VertexId from) const {
		return (Position(model.Edges()[e].Other(from)) - Position(from)).Normalized();
	}
	[[nodiscard]] bool Borders(EdgeId e, FaceId f) const { return std::ranges::find(edgeFaces[e], f) != edgeFaces[e].end(); }

	const Model &model;
	std::vector<std::vector<FaceId>> edgeFaces;
	std::vector<Star> stars;
};

/// Bande d'une arête arrondie ou chanfreinée.
struct Strip {
	EdgeId edge = INVALID_ID;
	VertexId from = INVALID_ID, to = INVALID_ID; ///< sens de parcours de `first`
	FaceId first = INVALID_ID, second = INVALID_ID;
	Vec3d direction; ///< from → to
	bool convex = true;
	/// Section droite : décalages par rapport à l'arête, de la face `first` à la face `second`.
	std::vector<Vec3d> section;
	/// Extrémités des rails (sommets créés), même ordre que `section`.
	std::vector<VertexId> atFrom, atTo;
};

class Beveler {
public:
	Beveler(Model &model, const BevelOptions &options) : m_model(model), m_options(options), m_adj(model) {}

	Result<BevelResult, String> Run(const std::vector<EdgeId> &edges) {
		m_segments = m_options.round ? std::clamp(m_options.segments, 1, 32) : 1;
		m_stripOf.assign(m_model.Edges().size(), -1);
		if (Option<String> error = BuildStrips(edges))
			return Err(*error);
		for (const Strip &s : m_strips)
			for (const VertexId v : {s.from, s.to})
				if (!m_corners.contains(v))
					if (Option<String> error = SolveVertex(v))
						return Err(*error);
		return Rebuild();
	}

private:
	/// Remplacement d'un sommet : dans chaque face, liste de nouveaux sommets.
	struct Corner {
		std::map<FaceId, std::vector<VertexId>> byFace;
	};

	VertexId NewVertex(const Vec3d &p) {
		m_newVertices.push_back(p);
		return VertexId(m_model.Vertices().size() + m_newVertices.size() - 1);
	}

	String TooLarge() const {
		return String(m_options.round ? "sandbox.msg.the.radius.is.too.large.for.the.neighbouring" : "sandbox.msg.the.chamfer.is.too.large.for.the.neighbouring");
	}

	Option<String> BuildStrips(const std::vector<EdgeId> &edges) {
		const double size = double(m_options.size);
		double minArc = 1e30;
		for (const EdgeId e : edges) {
			const std::vector<FaceId> &faces = m_adj.edgeFaces[e];
			if (faces.size() != 2)
				return Some(sandbox::Phrase("sandbox.msg.an.edge.does.not.separate.exactly.two.faces"));
			Strip s;
			s.edge = e;
			s.first = faces[0];
			s.second = faces[1];
			const Edge &edge = m_model.Edges()[e];
			const bool forward = Traverses(s.first, edge.a, edge.b);
			s.from = forward ? edge.a : edge.b;
			s.to = forward ? edge.b : edge.a;
			if (!Traverses(s.second, s.to, s.from))
				return Some(sandbox::Phrase("sandbox.msg.the.two.faces.of.an.edge.do.not.have.the.same"));
			s.direction = m_adj.Direction(e, s.from);
			const Vec3d n1 = m_adj.Normal(s.first), n2 = m_adj.Normal(s.second);
			if (n1.Cross(n2).Length() < 0.02)
				return Some(sandbox::Phrase("sandbox.msg.an.edge.separates.two.nearly.coplanar.faces"));
			// Vers l'intérieur de chaque face, perpendiculairement à l'arête.
			const Vec3d m1 = n1.Cross(s.direction).Normalized(), m2 = n2.Cross(s.direction * -1.0).Normalized();
			s.convex = m1.Dot(n2) < 0.0;
			const double angle = std::acos(std::clamp(m1.Dot(m2), -1.0, 1.0));
			const double recess = m_options.round ? size / std::tan(angle * 0.5) : size;
			s.section = {m1 * recess, m2 * recess};
			if (m_options.round)
				minArc = std::min(minArc, size * (std::numbers::pi - angle));
			m_stripOf[e] = int(m_strips.size());
			m_strips.push_back(std::move(s));
		}
		if (!m_options.round)
			return NONE;
		// Facettes plus courtes que la tolérance de soudure du modèle : inutiles et fragiles.
		m_segments = std::clamp(m_segments, 1, std::max(1, int(minArc / (2.5 * double(WELD_EPSILON)))));
		for (Strip &s : m_strips) {
			const Vec3d m1 = s.section[0].Normalized(), m2 = s.section[1].Normalized();
			const double half = std::acos(std::clamp(m1.Dot(m2), -1.0, 1.0)) * 0.5;
			const Vec3d center = (m1 + m2).Normalized() * (size / std::sin(half));
			const Vec3d u1 = (s.section[0] - center).Normalized(), u2 = (s.section[1] - center).Normalized();
			std::vector<Vec3d> arc;
			for (int k = 0; k <= m_segments; ++k)
				arc.push_back(center + Slerp(u1, u2, double(k) / double(m_segments)) * size);
			s.section = std::move(arc);
		}
		return NONE;
	}

	/// Le contour de `f` parcourt-il l'arête de `a` vers `b` ?
	[[nodiscard]] bool Traverses(FaceId f, VertexId a, VertexId b) const {
		const auto in = [&](const Loop &loop) {
			for (size_t i = 0; i < loop.size(); ++i)
				if (loop[i] == a && loop[(i + 1) % loop.size()] == b)
					return true;
			return false;
		};
		const Face &face = m_model.Faces()[f];
		return in(face.outer) || std::ranges::any_of(face.holes, in);
	}

	[[nodiscard]] std::vector<VertexId> &EndOf(Strip &s, VertexId v) { return s.from == v ? s.atFrom : s.atTo; }
	/// Section de la bande vue depuis la face `f` (premier point sur `f`).
	[[nodiscard]] static std::vector<Vec3d> SectionFrom(const Strip &s, FaceId f) {
		std::vector<Vec3d> out = s.section;
		if (s.first != f)
			std::ranges::reverse(out);
		return out;
	}
	/// Range les sommets d'une extrémité, donnés à partir de la face `f`.
	void SetEnd(Strip &s, VertexId v, FaceId f, std::vector<VertexId> ids) {
		if (s.first != f)
			std::ranges::reverse(ids);
		EndOf(s, v) = std::move(ids);
	}
	[[nodiscard]] static FaceId Opposite(const Strip &s, FaceId f) { return s.first == f ? s.second : s.first; }

	Option<String> SolveVertex(VertexId v) {
		const Star &star = m_adj.stars[v];
		if (star.edges.size() != star.faces.size() ||
			std::ranges::any_of(star.edges, [&](EdgeId e) { return m_adj.edgeFaces[e].size() != 2; }))
			return Some(sandbox::Phrase("sandbox.msg.the.solid.is.open.or.non.manifold.at.the.end.of"));
		std::vector<int> strips;
		for (const EdgeId e : star.edges)
			if (m_stripOf[e] >= 0)
				strips.push_back(m_stripOf[e]);
		const Vec3d p = m_adj.Position(v);
		Corner corner;
		Option<String> error = NONE;
		if (strips.size() == 2 && IsStraight(v, m_strips[size_t(strips[0])], m_strips[size_t(strips[1])]))
			error = SolveThrough(v, p, m_strips[size_t(strips[0])], m_strips[size_t(strips[1])], corner);
		else if (star.edges.size() == 3 && strips.size() == 1)
			error = SolveEnd(v, p, m_strips[size_t(strips[0])], corner);
		else if (star.edges.size() == 3 && strips.size() == 2)
			error = SolveMiter(v, p, m_strips[size_t(strips[0])], m_strips[size_t(strips[1])], corner);
		else if (star.edges.size() == 3 && strips.size() == 3)
			error = SolveCorner(v, p, strips, corner);
		else
			error = Some(sandbox::Phrase("sandbox.msg.a.vertex.joins.edges.handle.the.vertical.edges",
										star.edges.size()));
		if (!error)
			m_corners.emplace(v, std::move(corner));
		return error;
	}

	/// Les deux bandes sont-elles le prolongement l'une de l'autre, entre les mêmes plans ? Les
	/// faces peuvent être coupées par une couture (miroir soudé, deux matériaux sur un même plan).
	[[nodiscard]] bool IsStraight(VertexId v, const Strip &a, const Strip &b) const {
		const size_t count = m_adj.stars[v].edges.size();
		if (count > 4 || m_adj.Direction(a.edge, v).Dot(m_adj.Direction(b.edge, v)) > -0.99999)
			return false;
		const auto coplanar = [&](FaceId f, FaceId g) { return f == g || m_adj.Normal(f).Dot(m_adj.Normal(g)) > 0.99999; };
		return (coplanar(a.first, b.first) && coplanar(a.second, b.second)) ||
			   (coplanar(a.first, b.second) && coplanar(a.second, b.first));
	}

	/// Sommet au milieu d'une arête droite : la section passe tout droit, décalée pour que ses
	/// extrémités tombent sur les coutures éventuelles des deux faces.
	Option<String> SolveThrough(VertexId v, const Vec3d &p, Strip &a, Strip &b, Corner &corner) {
		const bool same = a.first == b.first || a.second == b.second ||
						  (a.first != b.second && a.second != b.first && m_adj.Normal(a.first).Dot(m_adj.Normal(b.first)) > 0.99999);
		const std::array<std::pair<FaceId, FaceId>, 2> sides{{{a.first, same ? b.first : b.second}, {a.second, same ? b.second : b.first}}};
		std::array<Option<double>, 2> shift{NONE, NONE};
		for (size_t i = 0; i < 2; ++i) {
			const auto [fa, fb] = sides[i];
			if (fa == fb)
				continue;
			const std::vector<EdgeId> &around = m_adj.stars[v].edges;
			const auto seam = std::ranges::find_if(around, [&](EdgeId e) { return m_adj.Borders(e, fa) && m_adj.Borders(e, fb); });
			if (seam == around.end())
				return Some(sandbox::Phrase("sandbox.msg.two.coplanar.faces.touch.without.a.common.edge"));
			const Vec3d offset = i == 0 ? a.section.front() : a.section.back();
			const Vec3d g = m_adj.Direction(*seam, v);
			const double inward = g.Dot(offset.Normalized());
			if (inward < 0.05)
				return Some(sandbox::Phrase("sandbox.msg.a.seam.is.nearly.parallel.to.the.edge"));
			shift[i] = Some(offset.Length() / inward * g.Dot(a.direction));
		}
		const double s0 = shift[0] ? *shift[0] : (shift[1] ? *shift[1] : 0.0), s1 = shift[1] ? *shift[1] : s0;
		std::vector<VertexId> points;
		for (size_t k = 0; k < a.section.size(); ++k) {
			const double t = double(k) / double(a.section.size() - 1);
			points.push_back(NewVertex(p + a.section[k] + a.direction * (s0 + (s1 - s0) * t)));
		}
		for (const FaceId f : {sides[0].first, sides[0].second})
			corner.byFace[f] = {points.front()};
		for (const FaceId f : {sides[1].first, sides[1].second})
			corner.byFace[f] = {points.back()};
		SetEnd(b, v, sides[0].second, points);
		SetEnd(a, v, a.first, std::move(points));
		return NONE;
	}

	/// Une seule arête s'arrête ici : ses rails sont coupés par la troisième face.
	Option<String> SolveEnd(VertexId v, const Vec3d &p, Strip &s, Corner &corner) {
		const std::vector<FaceId> &faces = m_adj.stars[v].faces;
		const auto cap = std::ranges::find_if(faces, [&](FaceId f) { return f != s.first && f != s.second; });
		if (cap == faces.end())
			return Some(sandbox::Phrase("sandbox.msg.the.end.of.an.edge.has.no.third.face"));
		const Vec3d n = m_adj.Normal(*cap);
		const double slope = s.direction.Dot(n);
		if (std::fabs(slope) < 0.05)
			return Some(sandbox::Phrase("sandbox.msg.an.edge.ends.against.a.face.that.is.nearly"));
		std::vector<VertexId> points;
		for (const Vec3d &offset : s.section)
			points.push_back(NewVertex(p + offset - s.direction * (offset.Dot(n) / slope)));
		corner.byFace[s.first] = {points.front()};
		corner.byFace[s.second] = {points.back()};
		// Dans la troisième face, la courbe remplace le sommet, dans le sens du contour.
		std::vector<VertexId> inCap = points;
		if (!PreviousEdgeBorders(*cap, v, s.first))
			std::ranges::reverse(inCap);
		corner.byFace[*cap] = std::move(inCap);
		EndOf(s, v) = std::move(points);
		return NONE;
	}

	/// L'arête qui ARRIVE au sommet `v` dans le contour de `f` borde-t-elle `other` ?
	[[nodiscard]] bool PreviousEdgeBorders(FaceId f, VertexId v, FaceId other) const {
		const auto in = [&](const Loop &loop) {
			for (size_t i = 0; i < loop.size(); ++i)
				if (loop[i] == v) {
					const EdgeId e = m_model.FindEdge(loop[(i + loop.size() - 1) % loop.size()], v);
					return e != INVALID_ID && m_adj.Borders(e, other);
				}
			return false;
		};
		const Face &face = m_model.Faces()[f];
		return in(face.outer) || std::ranges::any_of(face.holes, in);
	}

	/// Deux arêtes se suivent autour de la face commune : les deux bandes se rejoignent en onglet.
	Option<String> SolveMiter(VertexId v, const Vec3d &p, Strip &a, Strip &b, Corner &corner) {
		const FaceId common = a.first == b.first || a.first == b.second ? a.first : a.second;
		const FaceId sideA = Opposite(a, common), sideB = Opposite(b, common);
		const std::vector<Vec3d> railsA = SectionFrom(a, common), railsB = SectionFrom(b, common);
		const Vec3d da = m_adj.Direction(a.edge, v), db = m_adj.Direction(b.edge, v);
		const double tolerance = std::max(1e-6, double(m_options.size) * 1e-3);
		std::vector<VertexId> points;
		for (size_t k = 0; k < railsA.size(); ++k) {
			// Rail k des deux bandes : ils se coupent si les faces latérales ont la même inclinaison.
			const Vec3d w = railsA[k] - railsB[k];
			const double c = da.Dot(db), denominator = 1.0 - c * c;
			Vec3d meet;
			if (denominator < 1e-6) {
				if (w.Length() > tolerance)
					return Some(MiterMessage());
				meet = railsA[k];
			} else {
				const double ta = (c * db.Dot(w) - da.Dot(w)) / denominator, tb = (db.Dot(w) - c * da.Dot(w)) / denominator;
				const Vec3d qa = railsA[k] + da * ta, qb = railsB[k] + db * tb;
				if ((qa - qb).Length() > tolerance)
					return Some(MiterMessage());
				meet = (qa + qb) * 0.5;
			}
			points.push_back(NewVertex(p + meet));
		}
		corner.byFace[common] = {points.front()};
		corner.byFace[sideA] = {points.back()};
		corner.byFace[sideB] = {points.back()};
		SetEnd(a, v, common, points);
		SetEnd(b, v, common, std::move(points));
		return NONE;
	}

	static String MiterMessage() {
		return sandbox::Phrase("sandbox.msg.two.edges.meet.between.faces.of.different");
	}

	/// Coin complet : portion de sphère (congé) ou triangle (chanfrein).
	Option<String> SolveCorner(VertexId v, const Vec3d &p, const std::vector<int> &ids, Corner &corner) {
		const std::vector<FaceId> faces = m_adj.stars[v].faces;
		std::array<Vec3d, 3> n;
		for (size_t i = 0; i < 3; ++i)
			n[i] = m_adj.Normal(faces[i]);
		const double determinant = n[0].Dot(n[1].Cross(n[2]));
		if (std::fabs(determinant) < 1e-3)
			return Some(sandbox::Phrase("sandbox.msg.the.three.faces.of.a.vertex.are.nearly.parallel"));
		const bool convex = m_strips[size_t(ids[0])].convex;
		const bool uniform = std::ranges::all_of(ids, [&](int s) { return m_strips[size_t(s)].convex == convex; });
		if (m_options.round && !uniform)
			return Some(sandbox::Phrase("sandbox.msg.a.corner.mixes.convex.and.concave.edges.round"));
		// Coin de chaque face : intersection de ses deux arêtes reculées.
		std::array<VertexId, 3> tip{};
		std::array<Vec3d, 3> at;
		Vec3d center;
		const double size = double(m_options.size);
		if (m_options.round) {
			// Centre à `size` des trois plans, côté matière pour des arêtes saillantes.
			const double d = convex ? -size : size;
			center = (n[1].Cross(n[2]) + n[2].Cross(n[0]) + n[0].Cross(n[1])) * (d / determinant);
			for (size_t i = 0; i < 3; ++i)
				at[i] = center - n[i] * d;
		} else {
			for (size_t i = 0; i < 3; ++i) {
				std::vector<const Strip *> around;
				for (const int s : ids)
					if (m_strips[size_t(s)].first == faces[i] || m_strips[size_t(s)].second == faces[i])
						around.push_back(&m_strips[size_t(s)]);
				const Vec3d oa = SectionFrom(*around[0], faces[i]).front(), ob = SectionFrom(*around[1], faces[i]).front();
				// q·m1 = d et q·m2 = d dans le plan de la face.
				const Vec3d m1 = oa.Normalized(), m2 = ob.Normalized();
				const double c = m1.Dot(m2), k = size / (1.0 + c);
				at[i] = (m1 + m2) * k;
			}
		}
		for (size_t i = 0; i < 3; ++i) {
			tip[i] = NewVertex(p + at[i]);
			corner.byFace[faces[i]] = {tip[i]};
		}
		const auto indexOf = [&](FaceId f) { return size_t(std::ranges::find(faces, f) - faces.begin()); };
		std::map<std::pair<size_t, size_t>, std::vector<VertexId>> sides; // arcs du coin, i < j
		for (const int id : ids) {
			Strip &s = m_strips[size_t(id)];
			const size_t i = indexOf(s.first), j = indexOf(s.second);
			std::vector<VertexId> points{tip[i]};
			for (int k = 1; k < m_segments; ++k)
				points.push_back(NewVertex(p + center + Slerp((at[i] - center) / size, (at[j] - center) / size,
															  double(k) / double(m_segments)) * size));
			points.push_back(tip[j]);
			std::vector<VertexId> ordered = points;
			if (i > j)
				std::ranges::reverse(ordered);
			sides[{std::min(i, j), std::max(i, j)}] = std::move(ordered);
			EndOf(s, v) = std::move(points);
		}
		// Raccord : grille triangulaire de `m_segments` rangées entre les trois arcs.
		Patch patch;
		patch.strip = *std::ranges::min_element(ids);
		patch.outward = (n[0] + n[1] + n[2]).Normalized();
		patch.center = p + center;
		patch.sphere = m_options.round;
		patch.convex = convex;
		std::vector<std::vector<VertexId>> rows;
		for (int r = 0; r <= m_segments; ++r) {
			std::vector<VertexId> row;
			const double t = double(r) / double(m_segments);
			for (int c = 0; c <= r; ++c) {
				if (r == 0)
					row.push_back(tip[0]);
				else if (c == 0)
					row.push_back(sides[{0, 1}][size_t(r)]);
				else if (c == r)
					row.push_back(sides[{0, 2}][size_t(r)]);
				else if (r == m_segments)
					row.push_back(sides[{1, 2}][size_t(c)]);
				else {
					const Vec3d l = Slerp((at[0] - center) / size, (at[1] - center) / size, t);
					const Vec3d q = Slerp((at[0] - center) / size, (at[2] - center) / size, t);
					row.push_back(NewVertex(p + center + Slerp(l, q, double(c) / double(r)) * size));
				}
			}
			rows.push_back(std::move(row));
		}
		for (size_t r = 1; r < rows.size(); ++r)
			for (size_t c = 0; c < r; ++c) {
				patch.triangles.push_back({rows[r - 1][c], rows[r][c], rows[r][c + 1]});
				if (c + 1 < r)
					patch.triangles.push_back({rows[r - 1][c], rows[r][c + 1], rows[r - 1][c + 1]});
			}
		m_patches.push_back(std::move(patch));
		return NONE;
	}

	[[nodiscard]] Vec3d At(VertexId v) const {
		const size_t old = m_model.Vertices().size();
		return v < old ? m_adj.Position(v) : m_newVertices[v - old];
	}

	/// Contour avec les sommets remplacés ; échoue si un côté se retourne ou disparaît.
	Option<Loop> Reshape(FaceId f, const Loop &loop) const {
		std::vector<std::vector<VertexId>> parts;
		for (const VertexId v : loop) {
			const auto corner = m_corners.find(v);
			if (corner == m_corners.end()) {
				parts.push_back({v});
				continue;
			}
			const auto list = corner->second.byFace.find(f);
			parts.push_back(list != corner->second.byFace.end() ? list->second : std::vector<VertexId>{v});
		}
		Loop out;
		for (size_t i = 0; i < parts.size(); ++i) {
			const size_t j = (i + 1) % parts.size();
			const Vec3d before = m_adj.Position(loop[j]) - m_adj.Position(loop[i]);
			const Vec3d after = At(parts[j].front()) - At(parts[i].back());
			if (after.Dot(before) <= 1e-6 * before.Length() || after.Length() < 2e-6)
				return NONE;
			out.insert(out.end(), parts[i].begin(), parts[i].end());
		}
		return Some(std::move(out));
	}

	/// Deux côtés non voisins d'une même face se croisent-ils (congé qui déborde sur un trou…) ?
	[[nodiscard]] bool SelfIntersects(FaceId f, const std::vector<Loop> &loops) const {
		const Vec3d n = m_adj.Normal(f);
		const Vec3d u = (std::fabs(n.x) < 0.9 ? Vec3d{1.0, 0.0, 0.0} : Vec3d{0.0, 1.0, 0.0}).Cross(n).Normalized(), w = n.Cross(u);
		struct Side {
			sketch::Vec2d a, b;
			VertexId ia, ib;
		};
		std::vector<Side> sides;
		for (const Loop &loop : loops)
			for (size_t i = 0; i < loop.size(); ++i) {
				const VertexId ia = loop[i], ib = loop[(i + 1) % loop.size()];
				const Vec3d a = At(ia), b = At(ib);
				sides.push_back({{a.Dot(u), a.Dot(w)}, {b.Dot(u), b.Dot(w)}, ia, ib});
			}
		// Un trou doit rester dans le contour et hors des autres trous : un dépassement complet ne
		// croise aucun côté.
		const auto inside = [&](const Loop &loop, VertexId v) {
			const Vec3d p = At(v);
			const sketch::Vec2d q{p.Dot(u), p.Dot(w)};
			bool in = false;
			for (size_t i = 0; i < loop.size(); ++i) {
				const Vec3d pa = At(loop[i]), pb = At(loop[(i + 1) % loop.size()]);
				const sketch::Vec2d a{pa.Dot(u), pa.Dot(w)}, b{pb.Dot(u), pb.Dot(w)};
				if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y))
					in = !in;
			}
			return in;
		};
		for (size_t i = 1; i < loops.size(); ++i) {
			if (!inside(loops[0], loops[i][0]))
				return true;
			for (size_t j = 1; j < loops.size(); ++j)
				if (i != j && inside(loops[j], loops[i][0]))
					return true;
		}
		const auto side = [](const sketch::Vec2d &a, const sketch::Vec2d &b, const sketch::Vec2d &c) { return (b - a).Cross(c - a); };
		for (size_t i = 0; i < sides.size(); ++i)
			for (size_t j = i + 1; j < sides.size(); ++j) {
				const Side &s = sides[i], &t = sides[j];
				if (s.ia == t.ia || s.ia == t.ib || s.ib == t.ia || s.ib == t.ib)
					continue;
				if (std::max(s.a.x, s.b.x) < std::min(t.a.x, t.b.x) || std::max(t.a.x, t.b.x) < std::min(s.a.x, s.b.x) ||
					std::max(s.a.y, s.b.y) < std::min(t.a.y, t.b.y) || std::max(t.a.y, t.b.y) < std::min(s.a.y, s.b.y))
					continue;
				if (side(s.a, s.b, t.a) * side(s.a, s.b, t.b) <= 0.0 && side(t.a, t.b, s.a) * side(t.a, t.b, s.b) <= 0.0)
					return true;
			}
		return false;
	}

	Result<BevelResult, String> Rebuild() {
		// 1. Nouveaux contours des faces touchées (rien n'est écrit avant que tout soit valide).
		struct Reshaped {
			FaceId face;
			Loop outer;
			std::vector<Loop> holes;
		};
		std::vector<Reshaped> reshaped;
		std::vector<bool> touched(m_model.Faces().size(), false);
		for (const auto &[v, corner] : m_corners)
			for (const FaceId f : m_adj.stars[v].faces)
				touched[f] = true;
		for (size_t f = 0; f < touched.size(); ++f) {
			if (!touched[f])
				continue;
			const Face &face = std::as_const(m_model).Faces()[f];
			Reshaped r{FaceId(f), {}, {}};
			std::vector<Loop> loops;
			const Option<Loop> outer = Reshape(FaceId(f), face.outer);
			if (!outer)
				return Err(TooLarge());
			r.outer = *outer;
			loops.push_back(r.outer);
			for (const Loop &h : face.holes) {
				const Option<Loop> hole = Reshape(FaceId(f), h);
				if (!hole)
					return Err(TooLarge());
				r.holes.push_back(*hole);
				loops.push_back(*hole);
			}
			if (SelfIntersects(FaceId(f), loops))
				return Err(TooLarge());
			reshaped.push_back(std::move(r));
		}

		// 2. Arêtes : celles qui restent changent d'extrémités, les arêtes traitées disparaissent.
		std::vector<Edge> edges = std::as_const(m_model).Edges();
		for (const Reshaped &r : reshaped) {
			const Face &face = std::as_const(m_model).Faces()[r.face];
			const auto relink = [&](const Loop &loop) {
				for (size_t i = 0; i < loop.size(); ++i) {
					const VertexId a = loop[i], b = loop[(i + 1) % loop.size()];
					const EdgeId e = m_model.FindEdge(a, b);
					if (e == INVALID_ID || m_stripOf[e] >= 0)
						continue;
					edges[e].a = Replacement(r.face, a, false);
					edges[e].b = Replacement(r.face, b, true);
				}
			};
			relink(face.outer);
			for (const Loop &h : face.holes)
				relink(h);
		}
		for (const Strip &s : m_strips)
			edges[s.edge].alive = false;
		for (const Vec3d &p : m_newVertices)
			m_model.Vertices().push_back(Vertex{ToF(p), true});
		m_model.Edges() = std::move(edges);
		for (Reshaped &r : reshaped) {
			m_model.Faces()[r.face].outer = std::move(r.outer);
			m_model.Faces()[r.face].holes = std::move(r.holes);
		}
		for (const auto &[v, corner] : m_corners)
			if (std::ranges::none_of(std::as_const(m_model).Edges(), [v = v](const Edge &e) { return e.alive && e.Has(v); }))
				m_model.Vertices()[v].alive = false;
		m_model.InvalidateIndices();

		// 3. Faces créées : bandes puis raccords, ajoutées directement (contours sûrs).
		BevelResult result;
		result.edges = m_strips.size();
		for (size_t i = 0; i < m_strips.size(); ++i) {
			const Strip &s = m_strips[i];
			const Face &like = std::as_const(m_model).Faces()[s.first];
			const uint32_t material = like.material, layer = like.layer;
			for (size_t k = 0; k + 1 < s.atFrom.size(); ++k)
				AddFace({s.atTo[k], s.atFrom[k], s.atFrom[k + 1], s.atTo[k + 1]}, material, layer, features::FaceRole::Blend,
						uint32_t(i), uint32_t(k), result);
			if (!m_options.round)
				continue;
			// Facettes lissées entre elles ; rail de tangence invisible, faces planes intactes.
			for (size_t k = 0; k < s.atFrom.size(); ++k)
				m_model.SetEdgeSmoothing(m_model.FindEdge(s.atFrom[k], s.atTo[k]), true, k > 0 && k + 1 < s.atFrom.size());
		}
		for (const Patch &patch : m_patches) {
			const Strip &s = m_strips[size_t(patch.strip)];
			const Face &like = std::as_const(m_model).Faces()[s.first];
			const uint32_t material = like.material, layer = like.layer;
			uint32_t rank = 0;
			for (const std::array<VertexId, 3> &t : patch.triangles) {
				const Vec3d a = At3(t[0]), b = At3(t[1]), c = At3(t[2]);
				const Vec3d n = (b - a).Cross(c - a);
				Vec3d outward = patch.outward;
				if (patch.sphere)
					outward = ((a + b + c) / 3.0 - patch.center) * (patch.convex ? 1.0 : -1.0);
				Loop loop{t[0], t[1], t[2]};
				if (n.Dot(outward) < 0.0)
					std::swap(loop[1], loop[2]);
				AddFace(loop, material, layer, features::FaceRole::Corner, uint32_t(patch.strip), rank++, result);
			}
			if (patch.sphere)
				for (const std::array<VertexId, 3> &t : patch.triangles)
					for (size_t i = 0; i < 3; ++i)
						m_model.SetEdgeSmoothing(m_model.FindEdge(t[i], t[(i + 1) % 3]), true, true);
		}
		m_model.InvalidateIndices(); // les faces ont été ajoutées sans passer par AddFace
		// Onglets presque plats (tour d'un cercle, contour arrondi) : surface continue, sans trait.
		for (const Strip &s : m_strips)
			for (const std::vector<VertexId> *end : {&s.atFrom, &s.atTo})
				for (size_t k = 0; k + 1 < end->size(); ++k)
					SmoothIfFlat(m_model.FindEdge((*end)[k], (*end)[k + 1]));
		m_model.Touch();
		return Ok(std::move(result));
	}

	[[nodiscard]] Vec3d At3(VertexId v) const { return ToD(m_model.Position(v)); }

	/// Sommet qui remplace `v` dans la face, côté arête suivante ou précédente.
	[[nodiscard]] VertexId Replacement(FaceId f, VertexId v, bool arriving) const {
		const auto corner = m_corners.find(v);
		if (corner == m_corners.end())
			return v;
		const auto list = corner->second.byFace.find(f);
		if (list == corner->second.byFace.end())
			return v;
		return arriving ? list->second.front() : list->second.back();
	}

	void SmoothIfFlat(EdgeId e) {
		if (e == INVALID_ID)
			return;
		const std::vector<FaceId> faces = m_model.FacesOfEdge(e);
		if (faces.size() != 2)
			return;
		const std::vector<Face> &all = std::as_const(m_model).Faces();
		if (all[faces[0]].normal.Dot(all[faces[1]].normal) > 0.9f)
			m_model.SetEdgeSmoothing(e, true, true);
	}

	void AddFace(Loop loop, uint32_t material, uint32_t layer, features::FaceRole role, uint32_t source, uint32_t ordinal,
				 BevelResult &result) {
		Face face;
		face.outer = std::move(loop);
		face.material = material;
		face.layer = layer;
		if (m_options.feature != 0)
			face.tag = features::PackFaceName({m_options.feature, role, source, ordinal});
		const Vec3d a = At3(face.outer[0]);
		Vec3d n;
		for (size_t i = 1; i + 1 < face.outer.size(); ++i)
			n = n + (At3(face.outer[i]) - a).Cross(At3(face.outer[i + 1]) - a);
		face.normal = ToF(n.Normalized());
		for (size_t i = 0; i < face.outer.size(); ++i)
			(void)m_model.AddEdge(face.outer[i], face.outer[(i + 1) % face.outer.size()]);
		m_model.Faces().push_back(std::move(face));
		result.faces.push_back(FaceId(std::as_const(m_model).Faces().size() - 1));
	}

	struct Patch {
		int strip = 0;
		Vec3d outward, center;
		bool sphere = false, convex = true;
		std::vector<std::array<VertexId, 3>> triangles;
	};

	Model &m_model;
	const BevelOptions &m_options;
	Adjacency m_adj;
	int m_segments = 1;
	std::vector<Strip> m_strips;
	std::vector<int> m_stripOf;
	std::map<VertexId, Corner> m_corners;
	std::vector<Patch> m_patches;
	std::vector<Vec3d> m_newVertices;
};

/// Arêtes presque dans le prolongement l'une de l'autre (tour d'un cercle : 7,5° par facette).
constexpr double kChainCosine = 0.9; // ~25°

} // namespace

std::vector<EdgeId> TangentChain(const Model &model, std::span<const EdgeId> edges) {
	const Adjacency adj(model);
	std::vector<EdgeId> chain;
	std::vector<bool> seen(model.Edges().size(), false);
	const auto add = [&](EdgeId e) {
		if (e < seen.size() && !seen[e] && model.IsEdgeAlive(e)) {
			seen[e] = true;
			chain.push_back(e);
		}
	};
	for (const EdgeId e : edges)
		add(e);
	for (size_t i = 0; i < chain.size(); ++i) {
		const EdgeId e = chain[i];
		const std::vector<FaceId> &faces = adj.edgeFaces[e];
		if (faces.size() != 2)
			continue;
		for (const VertexId v : {model.Edges()[e].a, model.Edges()[e].b}) {
			const Star &star = adj.stars[v];
			if (star.edges.size() < 2 || star.edges.size() > 4)
				continue;
			const Vec3d along = adj.Direction(e, v) * -1.0;
			for (const EdgeId next : star.edges) {
				if (next == e || adj.edgeFaces[next].size() != 2 || along.Dot(adj.Direction(next, v)) < kChainCosine)
					continue;
				if (star.edges.size() == 2) {
					add(next);
					continue;
				}
				if (star.edges.size() == 4) { // couture des deux côtés : même arête, faces coplanaires deux à deux
					const std::vector<FaceId> &o = adj.edgeFaces[next];
					const auto flat = [&](FaceId f, FaceId g) { return adj.Normal(f).Dot(adj.Normal(g)) > 0.99999; };
					if (along.Dot(adj.Direction(next, v)) > 0.99999 &&
						((flat(faces[0], o[0]) && flat(faces[1], o[1])) || (flat(faces[0], o[1]) && flat(faces[1], o[0]))))
						add(next);
					continue;
				}
				// Une face commune, et les deux autres dans le prolongement l'une de l'autre.
				for (size_t c = 0; c < 2; ++c) {
					if (!adj.Borders(next, faces[c]))
						continue;
					const std::vector<FaceId> &others = adj.edgeFaces[next];
					const FaceId far = others[0] == faces[c] ? others[1] : others[0];
					if (far != faces[1 - c] && adj.Normal(far).Dot(adj.Normal(faces[1 - c])) > kChainCosine)
						add(next);
				}
			}
		}
	}
	return chain;
}

std::vector<EdgeId> SharpEdges(const Model &model, float minAngle) {
	const float limit = std::cos(minAngle);
	std::vector<EdgeId> out;
	for (size_t e = 0; e < model.Edges().size(); ++e) {
		if (!model.IsEdgeAlive(EdgeId(e)))
			continue;
		const std::vector<FaceId> faces = model.FacesOfEdge(EdgeId(e));
		if (faces.size() == 2 && model.Faces()[faces[0]].normal.Dot(model.Faces()[faces[1]].normal) < limit)
			out.push_back(EdgeId(e));
	}
	return out;
}

Result<BevelResult, String> BevelEdges(Model &model, std::span<const EdgeId> edges, const BevelOptions &options) {
	if (!std::isfinite(options.size) || double(options.size) <= kTiny)
		return Err(String(options.round ? "sandbox.msg.zero.or.negative.radius" : "sandbox.msg.zero.or.negative.chamfer"));
	const std::vector<EdgeId> chain = TangentChain(model, edges);
	if (chain.empty())
		return Err(sandbox::Phrase("sandbox.msg.no.edge.to.process"));
	return Beveler(model, options).Run(chain);
}

float MaxBevelSize(const Model &model, std::span<const EdgeId> edges, BevelOptions options) {
	const math::FAABB box = model.Bounds();
	if (box.min.x > box.max.x)
		return 0.f;
	float low = 0.f, high = (box.max - box.min).Length();
	for (int i = 0; i < 22; ++i) {
		options.size = (low + high) * 0.5f;
		Model probe = model;
		(BevelEdges(probe, edges, options).IsOk() ? low : high) = options.size;
	}
	return low;
}

} // namespace modeling
