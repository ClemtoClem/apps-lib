// Définitions de modeling/modifiers.hpp
#include "sandbox/modeling/modifiers.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

#include <sandbox/modeling/bevel.hpp>
#include <sandbox/modeling/triangulate.hpp>

namespace modeling::modifiers {

namespace {

template <class... Ts> struct Overloaded : Ts... {
	using Ts::operator()...;
};

Vec3 AxisVector(int axis) { return {axis == 0 ? 1.f : 0.f, axis == 1 ? 1.f : 0.f, axis == 2 ? 1.f : 0.f}; }

/// Ajoute une copie transformée, sans soudure ni comparaison de faces : le coût ne dépend que de
/// `part`. `flip` : la transformation retourne l'espace (miroir), les contours sont inversés.
/// `rank` : numéro de la copie (décale les identifiants de courbes).
void AppendRaw(Model &out, const Model &part, const math::FMatrix4 &transform, bool flip, uint32_t rank) {
	const uint32_t vertexBase = uint32_t(std::as_const(out).Vertices().size());
	uint32_t curves = 0;
	for (const Edge &e : part.Edges())
		if (e.curve != INVALID_ID)
			curves = std::max(curves, e.curve + 1);
	const uint32_t curveBase = curves * rank;
	std::vector<Vertex> &vertices = out.Vertices();
	for (const Vertex &v : part.Vertices())
		vertices.push_back({transform.TransformPoint(v.position), v.alive});
	std::vector<Edge> &edges = out.Edges();
	for (Edge e : part.Edges()) {
		if (!e.alive)
			continue;
		e.a += vertexBase;
		e.b += vertexBase;
		if (e.curve != INVALID_ID)
			e.curve += curveBase;
		edges.push_back(e);
	}
	out.ReserveCurveIds(curveBase + curves);
	const auto moved = [&](Loop loop) {
		for (VertexId &v : loop)
			v += vertexBase;
		if (flip)
			std::ranges::reverse(loop);
		return loop;
	};
	std::vector<Face> &faces = out.Faces();
	for (const Face &source : part.Faces()) {
		if (!source.alive)
			continue;
		Face f = source;
		f.outer = moved(f.outer);
		for (Loop &h : f.holes)
			h = moved(h);
		std::vector<Vec3> points;
		points.reserve(f.outer.size());
		for (const VertexId v : f.outer)
			points.push_back(vertices[v].position);
		f.normal = NewellNormal(points);
		faces.push_back(std::move(f));
	}
	out.InvalidateIndices();
}

/// Modèle vide avec la palette et les calques de `like`.
Model Blank(const Model &like) {
	Model m;
	m.Materials() = like.Materials();
	m.Layers() = like.Layers();
	return m;
}

Result<Model, String> Apply(const Mirror &m, const Model &in) {
	const Vec3 axis = AxisVector(std::clamp(m.axis, 0, 2));
	Model half = in;
	if (m.weld) {
		// Les faces posées sur le plan deviendraient une cloison à l'intérieur du solide.
		for (size_t f = 0; f < half.Faces().size(); ++f)
			if (half.IsAlive(FaceId(f)) && std::ranges::all_of(std::as_const(half).Faces()[f].outer, [&](VertexId v) {
					return std::fabs(half.Position(v).Dot(axis) - m.offset) <= WELD_EPSILON;
				}))
				half.RemoveFace(FaceId(f));
	}
	Vec3 factors{1.f, 1.f, 1.f};
	factors[std::clamp(m.axis, 0, 2)] = -1.f;
	Model out = Blank(in);
	AppendRaw(out, half, math::FMatrix4::Identity(), false, 0);
	AppendRaw(out, half, math::FMatrix4::Translation(axis * (2.f * m.offset)) * math::FMatrix4::Scale(factors), true, 1);
	if (m.weld) {
		out.WeldVertices();
		// Une face qui traverse le plan ne fait plus qu'un avec son reflet.
		for (size_t e = 0; e < out.Edges().size(); ++e) {
			if (!out.IsEdgeAlive(EdgeId(e)))
				continue;
			const Edge edge = std::as_const(out).Edges()[e];
			if (std::fabs(out.Position(edge.a).Dot(axis) - m.offset) > WELD_EPSILON ||
				std::fabs(out.Position(edge.b).Dot(axis) - m.offset) > WELD_EPSILON)
				continue;
			const std::vector<FaceId> faces = out.FacesOfEdge(EdgeId(e));
			const std::vector<Face> &all = std::as_const(out).Faces();
			if (faces.size() == 2 && all[faces[0]].normal.Dot(all[faces[1]].normal) > 1.f - 1e-6f)
				(void)out.MergeCoplanar(faces[0], 1e-6f);
		}
	}
	return Ok(std::move(out));
}

Result<Model, String> Apply(const Array &a, const Model &in) {
	const int count = std::clamp(a.count, 1, 10'000);
	Model out = Blank(in);
	const math::FAABB box = in.Bounds();
	const Vec3 size = box.max - box.min;
	const Vec3 step = a.relative ? Vec3{a.step.x * size.x, a.step.y * size.y, a.step.z * size.z} : a.step;
	const bool fullTurn = std::fabs(std::fabs(a.angle) - 360.f) < 1e-3f;
	const float turn = a.angle * math::DEG2RAD / float(fullTurn ? count : std::max(1, count - 1));
	for (int i = 0; i < count; ++i) {
		const math::FMatrix4 place = a.circular ? math::FMatrix4::Translation(a.center) *
													  math::FMatrix4::Rotation(AxisVector(std::clamp(a.axis, 0, 2)), turn * float(i)) *
													  math::FMatrix4::Translation(a.center * -1.f)
												: math::FMatrix4::Translation(step * float(i));
		AppendRaw(out, in, place, false, uint32_t(i));
	}
	if (a.weld)
		out.WeldVertices();
	return Ok(std::move(out));
}

Result<Model, String> Apply(const Bevel &b, const Model &in) {
	const std::vector<EdgeId> edges = SharpEdges(in, std::clamp(b.angle, 1.f, 179.f) * math::DEG2RAD);
	if (edges.empty())
		return Ok(in);
	Model out = in;
	auto made = BevelEdges(out, edges, {.size = b.size, .round = b.round, .segments = b.segments});
	if (made.IsError())
		return Err(made.Error());
	return Ok(std::move(out));
}

// ── Catmull-Clark ────────────────────────────────────────────────────────────

/// Maillage de polygones sans trou, forme de travail de la subdivision.
struct PolyMesh {
	std::vector<Vec3> points;
	struct Poly {
		std::vector<uint32_t> corners;
		uint32_t material = INVALID_ID, layer = 0;
	};
	std::vector<Poly> polys;
	std::unordered_map<uint64_t, bool> creases; ///< arêtes gardées vives
};

uint64_t EdgeKey(uint32_t a, uint32_t b) { return a < b ? (uint64_t(a) << 32) | b : (uint64_t(b) << 32) | a; }

PolyMesh ToPolyMesh(const Model &in, float creaseDegrees) {
	PolyMesh mesh;
	std::vector<uint32_t> remap(in.Vertices().size(), INVALID_ID);
	const auto point = [&](VertexId v) {
		if (remap[v] == INVALID_ID) {
			remap[v] = uint32_t(mesh.points.size());
			mesh.points.push_back(in.Position(v));
		}
		return remap[v];
	};
	for (size_t f = 0; f < in.Faces().size(); ++f) {
		const Face &face = in.Faces()[f];
		if (!face.alive)
			continue;
		if (face.holes.empty()) {
			PolyMesh::Poly p{{}, face.material, face.layer};
			for (const VertexId v : face.outer)
				p.corners.push_back(point(v));
			mesh.polys.push_back(std::move(p));
			continue;
		}
		// Face percée : triangulée (la subdivision a besoin de contours simples).
		const PlaneInfo plane = in.FacePlane(FaceId(f));
		std::vector<VertexId> corner(face.outer);
		std::vector<math::FVector2> outer;
		std::vector<std::vector<math::FVector2>> holes;
		for (const VertexId v : face.outer)
			outer.push_back(plane.Project(in.Position(v)));
		for (const Loop &h : face.holes) {
			std::vector<math::FVector2> loop;
			for (const VertexId v : h) {
				corner.push_back(v);
				loop.push_back(plane.Project(in.Position(v)));
			}
			holes.push_back(std::move(loop));
		}
		std::vector<uint32_t> triangles;
		if (!math::TriangulatePolygon(outer, holes, triangles))
			continue;
		for (size_t t = 0; t + 2 < triangles.size(); t += 3) {
			uint32_t a = corner[triangles[t]], b = corner[triangles[t + 1]], c = corner[triangles[t + 2]];
			if ((in.Position(b) - in.Position(a)).Cross(in.Position(c) - in.Position(a)).Dot(face.normal) < 0.f)
				std::swap(b, c);
			mesh.polys.push_back({{point(a), point(b), point(c)}, face.material, face.layer});
		}
	}
	if (creaseDegrees < 179.5f) {
		const float limit = std::cos(creaseDegrees * math::DEG2RAD);
		for (size_t e = 0; e < in.Edges().size(); ++e) {
			if (!in.IsEdgeAlive(EdgeId(e)))
				continue;
			const std::vector<FaceId> faces = in.FacesOfEdge(EdgeId(e));
			if (faces.size() == 2 && in.Faces()[faces[0]].normal.Dot(in.Faces()[faces[1]].normal) < limit)
				mesh.creases[EdgeKey(point(in.Edges()[e].a), point(in.Edges()[e].b))] = true;
		}
	}
	return mesh;
}

PolyMesh SubdivideOnce(const PolyMesh &in) {
	struct EdgeData {
		uint32_t a = 0, b = 0;
		Vec3 faceSum{0.f, 0.f, 0.f};
		int faces = 0;
		uint32_t point = 0;
		bool sharp = false;
	};
	PolyMesh out;
	const size_t n = in.points.size();
	std::vector<Vec3> facePoints(in.polys.size());
	std::vector<EdgeData> edges;
	std::unordered_map<uint64_t, uint32_t> edgeOf;
	for (size_t p = 0; p < in.polys.size(); ++p) {
		const std::vector<uint32_t> &c = in.polys[p].corners;
		Vec3 sum{0.f, 0.f, 0.f};
		for (const uint32_t v : c)
			sum += in.points[v];
		facePoints[p] = sum / float(c.size());
		for (size_t i = 0; i < c.size(); ++i) {
			const uint32_t a = c[i], b = c[(i + 1) % c.size()];
			const auto [it, added] = edgeOf.try_emplace(EdgeKey(a, b), uint32_t(edges.size()));
			if (added) {
				edges.push_back({a, b, {0.f, 0.f, 0.f}, 0, 0, false});
				edges.back().sharp = in.creases.contains(EdgeKey(a, b));
			}
			edges[it->second].faceSum += facePoints[p];
			++edges[it->second].faces;
		}
	}
	// Sommets d'origine : moyenne pondérée de leur voisinage, ou règle de courbe sur une arête
	// vive ou un bord ; un coin (trois arêtes vives ou plus) reste en place.
	std::vector<Vec3> faceSum(n), edgeSum(n), sharpSum(n);
	std::vector<int> faceCount(n, 0), edgeCount(n, 0), sharpCount(n, 0);
	for (size_t p = 0; p < in.polys.size(); ++p)
		for (const uint32_t v : in.polys[p].corners) {
			faceSum[v] += facePoints[p];
			++faceCount[v];
		}
	for (EdgeData &e : edges) {
		e.sharp = e.sharp || e.faces != 2;
		const Vec3 middle = (in.points[e.a] + in.points[e.b]) * 0.5f;
		for (const auto &[v, other] : {std::pair{e.a, e.b}, std::pair{e.b, e.a}}) {
			edgeSum[v] += middle;
			++edgeCount[v];
			if (e.sharp) {
				sharpSum[v] += in.points[other];
				++sharpCount[v];
			}
		}
	}
	out.points.reserve(n + in.polys.size() + edges.size());
	for (size_t v = 0; v < n; ++v) {
		const Vec3 p = in.points[v];
		if (faceCount[v] == 0 || sharpCount[v] > 2 || (sharpCount[v] == 1 && edgeCount[v] < 3))
			out.points.push_back(p);
		else if (sharpCount[v] == 2)
			out.points.push_back(p * 0.75f + sharpSum[v] * 0.125f);
		else {
			const float k = float(faceCount[v]);
			out.points.push_back((faceSum[v] / k + edgeSum[v] / float(edgeCount[v]) * 2.f + p * (k - 3.f)) / k);
		}
	}
	const uint32_t faceBase = uint32_t(out.points.size());
	out.points.insert(out.points.end(), facePoints.begin(), facePoints.end());
	for (EdgeData &e : edges) {
		e.point = uint32_t(out.points.size());
		out.points.push_back(e.sharp ? (in.points[e.a] + in.points[e.b]) * 0.5f
									 : (in.points[e.a] + in.points[e.b] + e.faceSum) * 0.25f);
		if (in.creases.contains(EdgeKey(e.a, e.b))) {
			out.creases[EdgeKey(e.a, e.point)] = true;
			out.creases[EdgeKey(e.point, e.b)] = true;
		}
	}
	for (size_t p = 0; p < in.polys.size(); ++p) {
		const std::vector<uint32_t> &c = in.polys[p].corners;
		for (size_t i = 0; i < c.size(); ++i) {
			const uint32_t before = edges[edgeOf.at(EdgeKey(c[(i + c.size() - 1) % c.size()], c[i]))].point;
			const uint32_t after = edges[edgeOf.at(EdgeKey(c[i], c[(i + 1) % c.size()]))].point;
			out.polys.push_back({{c[i], after, faceBase + uint32_t(p), before}, in.polys[p].material, in.polys[p].layer});
		}
	}
	return out;
}

/// Reconstruit un modèle à faces planes : un quadrilatère gauche devient deux triangles séparés
/// par une diagonale invisible. Toutes les arêtes sont lissées, sauf les arêtes vives.
Model FromPolyMesh(const PolyMesh &mesh, const Model &like) {
	Model out = Blank(like);
	std::vector<Vertex> &vertices = out.Vertices();
	vertices.reserve(mesh.points.size());
	std::vector<bool> used(mesh.points.size(), false);
	for (const PolyMesh::Poly &p : mesh.polys)
		for (const uint32_t v : p.corners)
			used[v] = true;
	for (size_t i = 0; i < mesh.points.size(); ++i)
		vertices.push_back({mesh.points[i], used[i]});
	std::vector<Face> &faces = out.Faces();
	std::vector<Edge> &edges = out.Edges();
	std::unordered_map<uint64_t, uint32_t> edgeOf;
	const auto addFace = [&](Loop loop, const PolyMesh::Poly &like2) {
		std::vector<Vec3> points;
		for (const VertexId v : loop)
			points.push_back(mesh.points[v]);
		const Vec3 normal = NewellNormal(points);
		if (normal.LengthSq() < 0.5f)
			return;
		for (size_t i = 0; i < loop.size(); ++i) {
			const uint32_t a = loop[i], b = loop[(i + 1) % loop.size()];
			if (!edgeOf.try_emplace(EdgeKey(a, b), uint32_t(edges.size())).second)
				continue;
			const bool sharp = mesh.creases.contains(EdgeKey(a, b));
			edges.push_back({.a = a, .b = b, .soft = !sharp, .smooth = !sharp, .layer = like2.layer});
		}
		Face f;
		f.outer = std::move(loop);
		f.normal = normal;
		f.material = like2.material;
		f.layer = like2.layer;
		faces.push_back(std::move(f));
	};
	for (const PolyMesh::Poly &p : mesh.polys) {
		const Vec3 &a = mesh.points[p.corners[0]], &b = mesh.points[p.corners[1]], &c = mesh.points[p.corners[2]],
				   &d = mesh.points[p.corners[3]];
		const Vec3 n = (c - a).Cross(d - b).Normalized();
		const float extent = std::max((c - a).Length(), (d - b).Length());
		if (std::fabs((b - a).Dot(n)) <= extent * 5e-5f && std::fabs((d - a).Dot(n)) <= extent * 5e-5f) {
			addFace(p.corners, p);
		} else {
			addFace({p.corners[0], p.corners[1], p.corners[2]}, p);
			addFace({p.corners[0], p.corners[2], p.corners[3]}, p);
		}
	}
	out.InvalidateIndices();
	return out;
}

Result<Model, String> Apply(const Subdivide &s, const Model &in) {
	PolyMesh mesh = ToPolyMesh(in, s.crease);
	if (mesh.polys.empty())
		return Err(sandbox::Phrase("sandbox.msg.subdivision.no.face"));
	const int levels = std::clamp(s.levels, 1, 4);
	for (int i = 0; i < levels; ++i)
		mesh = SubdivideOnce(mesh);
	return Ok(FromPolyMesh(mesh, in));
}

/// Nombre de faces attendu, pour refuser un résultat démesuré AVANT de le calculer.
size_t EstimateFaces(const ModifierData &data, const Model &in) {
	const size_t faces = in.FaceCount();
	return std::visit(Overloaded{
						  [&](const Mirror &) { return faces * 2; },
						  [&](const Array &a) { return faces * size_t(std::clamp(a.count, 1, 10'000)); },
						  [&](const Subdivide &s) {
							  size_t corners = 0;
							  for (const Face &f : in.Faces())
								  if (f.alive)
									  corners += f.holes.empty() ? f.outer.size() : 3 * (f.outer.size() + 8 * f.holes.size());
							  return corners << (2 * (std::clamp(s.levels, 1, 4) - 1));
						  },
						  [&](const Bevel &b) { return faces + in.EdgeCount() * size_t(std::clamp(b.segments, 1, 32)); },
					  },
					  data);
}

} // namespace

std::string_view KindOf(const ModifierData &data) noexcept {
	static constexpr std::array<std::string_view, 4> kKinds = {"mirror", "array", "subdivide", "bevel"};
	return data.index() < kKinds.size() ? kKinds[data.index()] : std::string_view{};
}

Option<ModifierData> MakeModifier(std::string_view kind) {
	for (const ModifierData &data : {ModifierData(Mirror{}), ModifierData(Array{}), ModifierData(Subdivide{}), ModifierData(Bevel{})})
		if (KindOf(data) == kind)
			return Some(data);
	return NONE;
}

Evaluation Evaluate(const Model &base, const Stack &stack, size_t maxFaces) {
	Evaluation out;
	out.model = base;
	for (const Modifier &m : stack) {
		if (!m.enabled)
			continue;
		if (out.model.FaceCount() == 0)
			break;
		if (const size_t faces = EstimateFaces(m.data, out.model); faces > maxFaces) {
			out.errors.emplace_back(m.id, sandbox::Phrase("sandbox.msg.result.too.heavy.about.faces.limit", faces, maxFaces));
			continue;
		}
		Result<Model, String> next = std::visit([&](const auto &data) { return Apply(data, out.model); }, m.data);
		if (next.IsError())
			out.errors.emplace_back(m.id, next.Error());
		else
			out.model = std::move(next).Value();
	}
	return out;
}

} // namespace modeling::modifiers
