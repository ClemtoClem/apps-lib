// Parties ajoutées au corps : oreilles, cornes, ailes, queues, et les petits accessoires qu'elles portent.
//
// Chaque modèle se construit du côté droit (x vers l'extérieur) autour de son attache, puis `MoveFrom` le place
// et l'incline ; le côté gauche en est le reflet. Il laisse derrière lui une ligne médiane (`Guide`) : les
// accessoires s'y accrochent sans rien savoir du modèle.
#include <algorithm>
#include <cmath>
#include <utility>

#include <sdl3/render/canvas.hpp>

#include "sculpt.hpp"

namespace voxelia::avatar::build {

namespace {

/// Tout ce qu'une partie ajoute : à déplacer d'un bloc.
struct Mark {
	size_t quads, chains, solids, guides;
};
Mark MarkOf(const Geom &g, const std::vector<Guide> &guides) { return {g.quads.size(), g.chains.size(), g.solids.size(), guides.size()}; }

FVector3 Radians(const std::array<float, 3> &degrees) { return FVector3{degrees[0], degrees[1], degrees[2]} * (kPi / 180.f); }
/// Réglage de l'utilisateur vu du côté `fs` (+1 à droite, −1 à gauche).
FVector3 MirrorOffset(const std::array<float, 3> &v, float fs) { return {v[0] * (fs < 0.f ? -1.f : 1.f), v[1], v[2]}; }
FVector3 MirrorTurn(const std::array<float, 3> &degrees, float fs) {
	const FVector3 r = Radians(degrees);
	return fs < 0.f ? FVector3{r.x, -r.y, -r.z} : r;
}

/// Tourne autour de `pivot` puis décale tout ce qui suit `from`.
void MoveFrom(Geom &g, std::vector<Guide> &guides, const Mark &from, const FVector3 &pivot, const FVector3 &turn, const FVector3 &shift) {
	g.solids.resize(from.solids); // une boîte tournée ne cache plus rien
	if (turn.LengthSq() < 1e-10f && shift.LengthSq() < 1e-10f)
		return;
	const auto move = [&](FVector3 &p) { p = math::RotateEulerXYZ(p - pivot, turn) + pivot + shift; };
	for (size_t i = from.quads; i < g.quads.size(); ++i) {
		for (FVector3 &p : g.quads[i].p)
			move(p);
		for (FVector3 &n : g.quads[i].n)
			n = math::RotateEulerXYZ(n, turn);
	}
	for (size_t i = from.chains; i < g.chains.size(); ++i)
		for (FVector3 &p : g.chains[i].rest)
			move(p);
	for (size_t i = from.guides; i < guides.size(); ++i) {
		for (FVector3 &p : guides[i].pts)
			move(p);
		for (FVector3 &p : guides[i].edge)
			move(p);
		guides[i].out = math::RotateEulerXYZ(guides[i].out, turn);
	}
}

float Smooth01(float t) {
	t = std::clamp(t, 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}

template <typename T> T Along(const std::vector<T> &v, float t) {
	const float at = std::clamp(t, 0.f, 1.f) * float(v.size() - 1);
	const size_t k = std::min(size_t(at), v.size() - 2);
	return v[k] + (v[k + 1] - v[k]) * (at - float(k));
}
FVector3 TangentAt(const std::vector<FVector3> &pts, float t) {
	const float at = std::clamp(t, 0.f, 1.f) * float(pts.size() - 1);
	const size_t k = std::min(size_t(at), pts.size() - 2);
	return (pts[k + 1] - pts[k]).Normalized();
}

} // namespace

std::vector<FVector3> Curve(const std::vector<FVector3> &points, int n) {
	std::vector<FVector3> out;
	const int last = int(points.size()) - 1;
	const auto at = [&](int i) { return points[size_t(std::clamp(i, 0, last))]; };
	for (int i = 0; i < n; ++i) {
		const float x = float(i) / float(std::max(n - 1, 1)) * float(last);
		const int k = std::min(int(x), std::max(last - 1, 0));
		const float t = x - float(k);
		const FVector3 a = at(k - 1), b = at(k), c = at(k + 1), d = at(k + 2);
		out.push_back((b * 2.f + (c - a) * t + (a * 2.f - b * 5.f + c * 4.f - d) * (t * t) + (b * 3.f - a - c * 3.f + d) * (t * t * t)) * 0.5f);
	}
	return out;
}

void BindFrom(Geom &g, size_t first, int chain, float t) {
	if (chain < 0)
		return;
	for (size_t i = first; i < g.quads.size(); ++i)
		g.quads[i].chain = int16_t(chain), g.quads[i].gain = 1.f, g.quads[i].t = {t, t, t, t};
}

// ── Accessoires ──────────────────────────────────────────────────────────────

void AddOrnaments(Geom &g, const Appearance &a, const std::vector<Ornament> &list, const std::vector<Guide> &guides) {
	if (g.lod == 2)
		return;
	const size_t solids = g.solids.size();
	for (const Ornament &o : list) {
		Paint paint = MakePaint(a, o.role, "secondary");
		if (o.ownColor)
			paint.color = o.color, paint.alt = Shade(o.color, 0.7f);
		const Paint dark = Tinted(paint, 0.55f), metal = MakePaint(a, "metal", "secondary");
		for (const Guide &w : guides) {
			if (w.pts.size() < 2 || (o.side == OrnamentSide::Right && w.side < 0) || (o.side == OrnamentSide::Left && w.side > 0))
				continue;
			const BoneId bone{int(w.bone)};
			const float k = o.size, at = std::clamp(o.at, 0.f, 1.f);
			const bool flat = !w.edge.empty();
			const std::vector<FVector3> &line = flat ? w.edge : w.pts;
			const FVector3 pos = Along(line, at), up = TangentAt(line, at);
			const float r = flat ? 0.013f * k : std::max(Along(w.radii, at), 0.006f);
			// Repère de la partie : Y vers le bout, −Z du côté visible.
			FVector3 front = w.out - up * w.out.Dot(up);
			if (front.LengthSq() < 0.02f)
				front = (std::fabs(up.x) < 0.8f ? FVector3{1, 0, 0} : FVector3{0, 1, 0}) - up * (std::fabs(up.x) < 0.8f ? up.x : up.y);
			front = front.Normalized();
			const FVector3 back = -front, right = up.Cross(back);
			const auto turned = [&](size_t first, const FVector3 &where) { // du repère de la partie à celui de l'os
				const auto dir = [&](const FVector3 &v) { return right * v.x + up * v.y + back * v.z; };
				for (size_t i = first; i < g.quads.size(); ++i) {
					for (FVector3 &p : g.quads[i].p)
						p = dir(p) + where;
					for (FVector3 &n : g.quads[i].n)
						n = dir(n);
				}
			};
			const FVector3 below = pos - FVector3{0, r * (flat ? 0.4f : 0.95f), 0}; // d'où pend un pendentif
			const size_t first = g.quads.size();
			switch (o.shape) {
			case OrnamentShape::Ring: AddHoop(g, bone, below - FVector3{0, 0.021f * k, 0}, 0.024f * k, 0.0048f * k, paint, {kPi * 0.5f, 0.f, 0.f}, 14); break;
			case OrnamentShape::Stud:
				AddEllipsoid(g, bone, {0, 0, -r * (flat ? 0.6f : 1.f)}, FVector3(0.013f * k), paint, 8, 4);
				turned(first, pos);
				break;
			case OrnamentShape::Chain: { // maillons en guirlande, du point choisi vers le bout
				const float to = at > 0.68f ? at - 0.32f : at + 0.32f;
				const int links = Fine(g, 9, 6, 4);
				for (int i = 0; i < links; ++i) {
					const float t = float(i) / float(links - 1), here = at + (to - at) * t;
					const size_t link = g.quads.size();
					AddEllipsoid(g, bone, Along(line, here) - FVector3{0, (flat ? 0.f : Along(w.radii, here) * 0.9f) + 0.055f * k * std::sin(t * kPi), 0}, {0.0085f * k, 0.0065f * k, 0.0045f * k}, i % 2 ? dark : paint, 6, 3);
					BindFrom(g, link, w.chain, here);
				}
				break;
			}
			case OrnamentShape::Cuff:
				AddFrustum(g, bone, {0, -0.020f * k, 0}, {0, 0.020f * k, 0}, r * 1.06f + 0.005f * k, r * 1.06f + 0.005f * k, 10, paint, 1.f, 0.f, false, false);
				for (int s = -1; s <= 1; s += 2)
					AddHoop(g, bone, {0, float(s) * 0.020f * k, 0}, r * 1.06f + 0.006f * k, 0.0045f * k, dark, {}, 12);
				turned(first, pos);
				break;
			case OrnamentShape::Band:
				AddHoop(g, bone, {}, r * 1.02f + 0.005f * k, 0.0075f * k, paint, {}, 14);
				turned(first, pos);
				break;
			case OrnamentShape::Gem: { // taille en pointe, sertie devant ou posée au bout
				const bool tip = at > 0.97f;
				AddFrustum(g, bone, {0, 0, 0}, {0, 0.030f * k, 0}, 0.017f * k, 0.f, 4, paint, 1.f, kPi * 0.25f, false);
				AddFrustum(g, bone, {0, -0.022f * k, 0}, {0, 0, 0}, 0.f, 0.017f * k, 4, Tinted(paint, 0.82f), 1.f, kPi * 0.25f, false, false);
				AddHoop(g, bone, {}, 0.016f * k, 0.0035f * k, metal, {}, 8);
				turned(first, tip ? pos + up * (0.016f * k) : pos + front * (r + 0.006f * k));
				break;
			}
			case OrnamentShape::Flower:
				for (int p = 0; p < 5; ++p) {
					const float an = 2.f * kPi * float(p) / 5.f;
					AddEllipsoid(g, bone, {std::sin(an) * 0.018f * k, std::cos(an) * 0.018f * k, -0.002f}, {0.0145f * k, 0.0145f * k, 0.0055f * k}, p % 2 ? paint : Tinted(paint, 1.1f), 7, 3);
				}
				AddEllipsoid(g, bone, {0, 0, -0.006f * k}, FVector3(0.0095f * k), Solid(sdl3::Rgba(248, 206, 92)), 6, 3);
				turned(first, pos + front * (r + 0.004f));
				break;
			case OrnamentShape::Feather:
				AddEllipsoid(g, bone, below, FVector3(0.008f * k), metal, 6, 3);
				for (int s = 0; s < 2; ++s) {
					const float x = s ? 0.018f : -0.010f, len = (s ? 0.085f : 0.115f) * k;
					AddStrand(g, bone, Curve({below, below + FVector3{x * 0.5f * k, -len * 0.45f, 0.004f}, below + FVector3{x * k, -len, 0.010f}}, 5), {{0, 0, -1}}, {0.003f * k, 0.013f * k, 0.017f * k, 0.013f * k, 0.001f}, 0.0035f * k, s ? dark : paint);
				}
				break;
			case OrnamentShape::Bow: { // deux boucles, un nœud, deux pans
				const FVector3 c = pos + front * (r + 0.004f);
				for (int s = -1; s <= 1; s += 2) {
					const float x = float(s);
					AddEllipsoid(g, bone, c + FVector3{x * 0.030f * k, 0.007f * k, 0}, {0.027f * k, 0.019f * k, 0.010f * k}, paint, 9, 5);
					AddStrand(g, bone, {c, c + FVector3{x * 0.018f * k, -0.034f * k, 0.002f}, c + FVector3{x * 0.028f * k, -0.068f * k, 0.004f}}, {{0, 0, -1}}, {0.006f * k, 0.010f * k, 0.013f * k}, 0.0035f * k, Tinted(paint, 0.86f));
				}
				AddEllipsoid(g, bone, c + FVector3{0, 0, -0.005f * k}, {0.010f * k, 0.012f * k, 0.009f * k}, dark, 7, 4);
				break;
			}
			case OrnamentShape::Bell: {
				const FVector3 c = below - FVector3{0, 0.026f * k, 0};
				AddHoop(g, bone, c + FVector3{0, 0.022f * k, 0}, 0.006f * k, 0.0022f * k, paint, {kPi * 0.5f, 0.f, 0.f}, 8);
				AddEllipsoid(g, bone, c, FVector3(0.019f * k), paint, 10, 6);
				AddHoop(g, bone, c - FVector3{0, 0.003f * k, 0}, 0.0185f * k, 0.0025f * k, dark, {}, 10);
				AddEllipsoid(g, bone, c - FVector3{0, 0.016f * k, 0}, {0.004f * k, 0.004f * k, 0.013f * k}, Solid(sdl3::Rgba(34, 26, 22)), 6, 3);
				break;
			}
			case OrnamentShape::Spikes:
				AddHoop(g, bone, {}, r * 1.02f + 0.005f * k, 0.0085f * k, dark, {}, 12);
				for (int i = 0; i < 6; ++i) {
					const float an = 2.f * kPi * float(i) / 6.f;
					const FVector3 d{std::sin(an), 0, std::cos(an)};
					AddFrustum(g, bone, d * (r + 0.004f), d * (r + 0.036f * k), 0.0085f * k, 0.f, 5, paint);
				}
				turned(first, pos);
				break;
			case OrnamentShape::Bandage:
				for (int i = 0; i < 4; ++i) {
					const float y = (float(i) - 1.5f) * 0.014f * k, tilt = (i % 2 ? 1.f : -1.f) * 0.10f;
					const FVector3 d = FVector3{std::sin(tilt), std::cos(tilt), 0} * (0.0085f * k);
					AddFrustum(g, bone, FVector3{0, y, 0} - d, FVector3{0, y, 0} + d, r * 1.05f + 0.004f, r * 1.05f + 0.004f, 10, i % 2 ? Tinted(paint, 0.9f) : paint, 1.f, 0.f, false, false);
				}
				turned(first, pos);
				break;
			case OrnamentShape::Blade: { // au bout : dans l'axe ; ailleurs : vers le côté visible
				const FVector3 d = at > 0.97f ? up : front, across = at > 0.97f ? right : up;
				AddFrustum(g, bone, pos - d * (0.012f * k), pos + d * (r * (at > 0.97f ? 0.f : 1.f) + 0.012f * k), 0.013f * k, 0.013f * k, 8, metal);
				const FVector3 root = pos + d * (at > 0.97f ? 0.006f : r);
				AddFin(g, bone, root - across * (0.020f * k), root + across * (0.020f * k), root + d * (0.13f * k), 0.0055f * k, paint);
				break;
			}
			case OrnamentShape::Light: {
				Paint bulb = Glow(a, 2.f);
				if (o.ownColor || o.role != "metal")
					bulb.color = paint.color, bulb.alt = paint.color;
				AddHoop(g, bone, below - FVector3{0, 0.006f * k, 0}, 0.008f * k, 0.0035f * k, metal, {}, 8);
				AddEllipsoid(g, bone, below - FVector3{0, 0.022f * k, 0}, {0.013f * k, 0.017f * k, 0.013f * k}, bulb, 8, 5);
				break;
			}
			default: break;
			}
			if (o.shape != OrnamentShape::Chain)
				BindFrom(g, first, w.chain, at);
		}
	}
	g.solids.resize(solids);
}

// ── Oreilles ─────────────────────────────────────────────────────────────────

float HeadTop(const Appearance &a, const RigGeom &rg, float x) {
	const float hh = rg.headH;
	const auto arc = [&](float r, float v) { return hh * 0.5f + v * std::sqrt(std::max(0.f, 1.f - (x / r) * (x / r))); };
	if (a.wearSkin)
		return hh;
	switch (a.face.headShape) {
	case HeadShape::Spherical: return arc(rg.headW * 1.04f, hh * 0.52f);
	case HeadShape::Circular: return arc(hh * 0.54f, hh * 0.54f);
	case HeadShape::Conical: return hh * (1.12f - 0.5f * std::min(std::fabs(x) / (rg.headW * 0.67f), 1.f));
	default: break;
	}
	if (!rg.soft)
		return hh;
	const Ring top = PartRing(rg, AvatarPart::Head, hh * 0.9f);
	const float k = std::min(std::fabs(x) / std::max(top.hx * 1.25f, 0.01f), 1.f);
	return hh * (1.f - 0.16f * k * k * k);
}

namespace {

/// Pavillon : une feuille creuse le long d'une courbe, plus claire au creux.
struct Leaf {
	std::vector<FVector3> path; // côté droit, relatif à l'attache
	float width = 0.08f;		// demi-largeur
	float (*shape)(float) = nullptr; // largeur relative de la base (0) au bout (1)
	float cup = 0.35f, thick = 0.012f;
	FVector3 front{0.f, 0.f, -1.f};
	float inner = 0.70f, from = 0.08f, to = 0.88f; // creux : largeur, début, fin
};
void AddLeaf(Geom &g, const Leaf &l, const FVector3 &root, float fs, float scale, const Paint &main, const Paint &accent, std::vector<Guide> &guides) {
	const BoneId head = AvatarPart::Head;
	const int rows = Fine(g, 8, 5, 4), cols = Fine(g, 12, 8, 6);
	const auto side = [fs](FVector3 v) { return FVector3{v.x * fs, v.y, v.z}; };
	std::vector<FVector3> control = l.path;
	for (FVector3 &p : control)
		p = root + side(p) * scale;
	const FVector3 front = side(l.front);
	const std::vector<FVector3> fine = Curve(control, 24);
	struct Row {
		FVector3 at, wide, face;
		float w;
	};
	const auto row = [&](float t) {
		const FVector3 up = TangentAt(fine, t);
		const FVector3 face = (front - up * front.Dot(up)).Normalized();
		return Row{Along(fine, t), face.Cross(up), face, l.width * scale * std::max(l.shape(t), 0.f)};
	};
	std::vector<FVector3> grid;
	for (int r = 0; r < rows; ++r) {
		const float t = float(r) / float(rows - 1);
		const Row e = row(t);
		const float thick = l.thick * scale * std::min(1.f, e.w / (l.width * scale * 0.35f));
		for (int c = 0; c < cols; ++c) {
			const float an = 2.f * kPi * (float(c) + 0.5f) / float(cols), s = std::sin(an);
			grid.push_back(e.at + e.wide * (s * e.w) + e.face * (l.cup * e.w * s * s - thick * std::cos(an)));
		}
	}
	GridStyle st;
	st.flat = !g.soft;
	AddGrid(g, head, rows, cols, grid, main, st);
	if (l.inner > 0.f) {
		const int inRows = Fine(g, 6, 4, 3), inCols = Fine(g, 6, 5, 4);
		grid.clear();
		const uint8_t detail = g.detail;
		g.detail = std::max<uint8_t>(g.detail, 1);
		for (int r = 0; r < inRows; ++r) {
			const float v = float(r) / float(inRows - 1);
			const Row e = row(l.from + (l.to - l.from) * v);
			const float close = r == 0 ? 0.62f : r == inRows - 1 ? 0.55f : 1.f;
			for (int c = 0; c < inCols; ++c) {
				const float s = l.inner * close * (1.f - 2.f * float(c) / float(inCols - 1));
				grid.push_back(e.at + e.wide * (s * e.w) + e.face * (l.cup * e.w * s * s + l.thick * scale * std::sqrt(1.f - s * s) + 0.0035f));
			}
		}
		st.closed = false;
		AddGrid(g, head, inRows, inCols, grid, accent, st);
		g.detail = detail;
	}
	Guide w;
	w.bone = uint8_t(AvatarPart::Head), w.side = fs < 0.f ? -1 : 1, w.out = front;
	for (int i = 0; i < 12; ++i) {
		const Row e = row(float(i) / 11.f);
		w.pts.push_back(e.at), w.radii.push_back(std::max(e.w, 0.008f));
		const float outer = e.wide.Dot({fs, -0.4f, 0.f}) < 0.f ? -1.f : 1.f; // bord extérieur, le plus visible
		w.edge.push_back(e.at + e.wide * (outer * e.w) + e.face * (l.cup * e.w));
	}
	guides.push_back(std::move(w));
}

float Close(float t) { return std::sqrt(std::max(0.f, 1.f - t)) * 2.2f; } // referme une feuille au bout
float ShapeFeline(float t) { return 1.f - std::pow(t, 1.55f); }
float ShapeTiger(float t) { return std::sqrt(std::max(0.f, 1.f - t * t * t)); }
float ShapeWolf(float t) { return 1.02f - 0.30f * t - 0.72f * std::pow(t, 2.6f); }
float ShapeFox(float t) { return 1.f - std::pow(t, 1.25f); }
float ShapeLong(float t) { return std::min(0.62f + 0.42f * std::sin(kPi * std::pow(t, 0.85f)), Close(t)); }
float ShapeDisc(float t) { return std::max(0.42f * (1.f - t), std::sqrt(std::max(0.f, 1.f - (2.f * t - 1.f) * (2.f * t - 1.f)))); }
float ShapeBat(float t) { return std::min(0.80f + 0.34f * std::sin(kPi * std::min(t * 1.1f, 1.f)), 1.25f * (1.f - std::pow(t, 2.4f))); }
float ShapeLeafy(float t) { return std::min(0.42f + 0.66f * std::sin(kPi * std::pow(t, 0.75f)), Close(t) * 0.8f); }
float ShapeFan(float t) { return t < 0.45f ? 0.44f + 0.56f * Smooth01(t / 0.45f) : std::sqrt(std::max(0.f, 1.f - std::pow((t - 0.45f) / 0.55f, 2.4f))); }
float ShapeElf(float t) { return 1.f - std::pow(t, 1.35f); }

/// Une oreille ; `root` : attache du haut du crâne, `side0` : attache de la tempe. Faux : modèle à facettes.
bool LeafEar(Geom &g, std::string_view v, const FVector3 &root, const FVector3 &side0, float fs, float s, float len, const Paint &main, const Paint &accent, std::vector<Guide> &guides) {
	Leaf l;
	FVector3 at = root;
	if (v == "feline")
		l = {.path = {{0, 0, 0}, {0.012f, 0.10f * len, 0}, {0.036f, 0.20f * len, 0.006f}}, .width = 0.090f, .shape = ShapeFeline};
	else if (v == "tiger")
		l = {.path = {{0, 0, 0}, {0.014f, 0.07f * len, 0}, {0.030f, 0.14f * len, 0.004f}}, .width = 0.082f, .shape = ShapeTiger, .cup = 0.30f, .thick = 0.015f};
	else if (v == "canine")
		l = {.path = {{0, 0, 0}, {0.010f, 0.12f * len, 0.002f}, {0.022f, 0.24f * len, 0.012f}}, .width = 0.080f, .shape = ShapeWolf, .cup = 0.42f};
	else if (v == "fox")
		l = {.path = {{0, 0, 0}, {0.012f, 0.14f * len, 0.002f}, {0.032f, 0.29f * len, 0.010f}}, .width = 0.092f, .shape = ShapeFox, .cup = 0.40f};
	else if (v == "rabbit")
		l = {.path = {{0, 0, 0}, {0.010f, 0.16f * len, 0.004f}, {0.030f, 0.34f * len, 0.020f}, {0.055f, 0.48f * len, 0.050f}}, .width = 0.052f, .shape = ShapeLong, .cup = 0.55f};
	else if (v == "lop") // retombe le long de la joue
		l = {.path = {{0.02f, 0, 0}, {0.095f, 0.045f, 0.004f}, {0.150f, -0.03f, 0.002f}, {0.158f, -0.17f * len, -0.004f}, {0.142f, -0.36f * len, -0.016f}}, .width = 0.058f, .shape = ShapeLong, .cup = -0.18f, .thick = 0.014f, .front = {0.55f, 0.85f, -0.10f}, .inner = 0.f};
	else if (v == "mouse")
		l = {.path = {{0, 0, 0}, {0.030f, 0.13f * len, 0}, {0.060f, 0.27f * len, 0.004f}}, .width = 0.135f, .shape = ShapeDisc, .cup = 0.14f, .thick = 0.012f, .inner = 0.80f, .from = 0.14f, .to = 0.92f};
	else if (v == "round")
		l = {.path = {{0, 0, 0}, {0.018f, 0.075f * len, 0}, {0.036f, 0.155f * len, 0.003f}}, .width = 0.085f, .shape = ShapeDisc, .cup = 0.16f, .thick = 0.022f, .inner = 0.66f, .from = 0.16f, .to = 0.86f};
	else if (v == "bat")
		l = {.path = {{0, 0, 0}, {0.030f, 0.17f * len, 0}, {0.085f, 0.36f * len, 0.016f}}, .width = 0.115f, .shape = ShapeBat, .cup = 0.45f, .thick = 0.009f, .inner = 0.82f};
	else if (v == "horse")
		l = {.path = {{0, 0, 0}, {0.010f, 0.10f * len, -0.004f}, {0.004f, 0.21f * len, -0.012f}}, .width = 0.046f, .shape = ShapeLeafy, .cup = 0.70f};
	else if (v == "cow")
		at = side0 + FVector3{0, 0.085f * s, 0.02f}, l = {.path = {{-0.02f, 0, 0}, {0.09f, 0.012f, 0.008f}, {0.19f, -0.018f, 0.018f}, {0.27f * len, -0.075f, 0.030f}}, .width = 0.060f, .shape = ShapeLeafy, .cup = 0.45f, .front = {0.15f, -0.25f, -1.f}};
	else if (v == "elephant")
		at = side0 + FVector3{0, 0.01f * s, 0.01f}, l = {.path = {{-0.02f, 0, 0}, {0.10f, 0.012f, 0.03f}, {0.23f, -0.02f, 0.09f}, {0.33f * len, -0.05f, 0.17f}}, .width = 0.205f, .shape = ShapeFan, .cup = -0.06f, .thick = 0.010f, .front = {0.2f, 0.f, -1.f}, .inner = 0.84f, .from = 0.22f, .to = 0.93f};
	else if (v == "elf")
		at = side0, l = {.path = {{-0.012f, -0.01f, 0}, {0.060f, 0.030f, 0.022f}, {0.150f, 0.085f, 0.060f}, {0.260f * len, 0.140f * len, 0.110f}}, .width = 0.056f, .shape = ShapeElf, .cup = 0.42f, .thick = 0.011f, .front = {-0.15f, 0.30f, -1.f}, .inner = 0.62f};
	else if (v == "drooping")
		at = side0, l = {.path = {{-0.012f, 0.01f, 0}, {0.070f, 0.010f, 0.016f}, {0.150f, -0.050f, 0.034f}, {0.205f * len, -0.155f * len, 0.050f}}, .width = 0.056f, .shape = ShapeElf, .cup = 0.42f, .thick = 0.011f, .front = {0.05f, -0.10f, -1.f}, .inner = 0.62f};
	else
		return false;
	AddLeaf(g, l, at, fs, s, main, accent, guides);
	return true;
}

void BuildEars(Geom &g, const Appearance &a, const Appendix &ap, const RigGeom &rg, const Paint &main, const Paint &accent, std::vector<Guide> &guides) {
	const float s = ap.size * rg.hs, len = ap.length;
	const std::string &v = ap.variant;
	const BoneId head = AvatarPart::Head;
	for (int side = 1; side >= -1; side -= 2) {
		if (ap.count == 1 && side < 0)
			continue;
		const float fs = float(side);
		const float x = fs * rg.headW * 0.66f * std::clamp(ap.spread, 0.3f, 1.4f);
		const FVector3 root{x, HeadTop(a, rg, x) - 0.03f, 0.01f}, side0{fs * rg.headW * 0.97f, rg.headH * 0.52f, 0.02f};
		const Mark mark = MarkOf(g, guides);
		FVector3 pivot = v == "elf" || v == "elephant" || v == "cow" || v == "fin" || v == "robot" ? side0 : root;
		if (!LeafEar(g, v, root, side0, fs, s, len, main, accent, guides)) {
			Guide w;
			w.bone = uint8_t(AvatarPart::Head), w.side = side, w.radii = {0.03f * s, 0.02f * s};
			if (v == "fin") { // trois rayons et leur voile
				std::array<FVector3, 3> tip;
				for (int k = 0; k < 3; ++k) {
					const float up = float(k - 1) * 0.075f * s;
					tip[size_t(k)] = side0 + FVector3{fs * (0.20f - 0.03f * std::fabs(float(k - 1))) * s * len, up * 1.9f, 0.10f * s};
					AddFrustum(g, head, side0 + FVector3{-fs * 0.01f, up * 0.6f, 0}, tip[size_t(k)], 0.013f * s, 0.002f, 5, accent);
				}
				for (size_t k = 0; k < 2; ++k)
					AddSail(g, head, side0 + FVector3{0, (float(k) - 1.f) * 0.045f * s, 0}, tip[k], (tip[k] + tip[k + 1]) * 0.5f - FVector3{fs * 0.045f * s, 0, 0.02f * s}, tip[k + 1], main),
						AddSail(g, head, side0 + FVector3{0, (float(k) - 1.f) * 0.045f * s, 0}, tip[k + 1], side0 + FVector3{0, float(k) * 0.045f * s, 0}, side0 + FVector3{0, float(k) * 0.045f * s, 0}, main);
				w.pts = {side0, tip[1]};
			} else { // robot : écouteur et antenne
				AddFrustum(g, head, side0 - FVector3{fs * 0.01f, 0, 0}, side0 + FVector3{fs * 0.055f * s, 0, 0}, 0.08f * s, 0.07f * s, 10, main);
				AddFrustum(g, head, side0 + FVector3{fs * 0.05f * s, 0, 0}, side0 + FVector3{fs * 0.075f * s, 0, 0}, 0.04f * s, 0.04f * s, 10, accent);
				AddFrustum(g, head, side0 + FVector3{fs * 0.03f * s, 0.05f * s, 0}, side0 + FVector3{fs * 0.03f * s, 0.22f * s * len, 0}, 0.012f * s, 0.008f * s, 5, main);
				w.pts = {side0 + FVector3{fs * 0.03f * s, 0.05f * s, 0}, side0 + FVector3{fs * 0.03f * s, 0.22f * s * len, 0}}, w.radii = {0.012f * s, 0.008f * s};
			}
			guides.push_back(std::move(w));
		}
		MoveFrom(g, guides, mark, pivot, MirrorTurn(ap.rotation, fs), MirrorOffset(ap.offset, fs));
	}
}

} // namespace

void BuildFaceEars(Geom &g, const Appearance &a, const RigGeom &rg) {
	const Face &f = a.face;
	if (f.ears == EarShape::None || OcclusionOf(a).ears)
		return;
	const float es = f.earScale * rg.hs, ey = rg.headH * 0.55f;
	const BoneId head = AvatarPart::Head;
	Paint skin = MakePaint(a, "skin", "secondary");
	if (f.earOwnColor)
		skin.color = f.earColor, skin.alt = Shade(f.earColor, 0.75f);
	std::vector<Guide> guides;
	for (int side = 1; side >= -1; side -= 2) {
		const float fs = float(side), bx = fs * (g.soft ? PartRing(rg, AvatarPart::Head, rg.headH * 0.5f).hx : rg.headW);
		const FVector3 at{bx, rg.headH * 0.5f, 0.012f * rg.hs};
		const Mark mark = MarkOf(g, guides);
		Guide w; // du lobe au haut du pavillon
		w.bone = uint8_t(AvatarPart::Head), w.side = side, w.out = {fs, 0.f, -0.35f};
		w.pts = {at + FVector3{fs * 0.012f * es, -0.052f * es, 0}, at + FVector3{fs * 0.028f * es, 0, 0.012f * es}, at + FVector3{fs * 0.026f * es, 0.050f * es, 0.006f * es}};
		w.radii = {0.008f, 0.010f, 0.008f};
		w.edge = w.pts;
		const auto box = [&](float x0, float y0, float z0, float x1, float y1, float z1, const Paint &paint) { AddBoxC(g, head, bx + fs * x0 * es, ey + y0 * es, z0 * es, bx + fs * x1 * es, ey + y1 * es, z1 * es, paint); };
		if (f.ears == EarShape::Long || f.ears == EarShape::Drooping) {
			LeafEar(g, f.ears == EarShape::Long ? "elf" : "drooping", at, at, fs, es, 1.f, skin, Tinted(skin, 0.78f), guides);
		} else {
			if (!(g.soft && SculptEar(g, a, rg, side, skin)))
				switch (f.ears) {
				case EarShape::Small: box(0.f, -0.04f, -0.03f, 0.05f, 0.05f, 0.04f, skin); break;
				case EarShape::Pointed:
					box(0.f, -0.02f, -0.025f, 0.09f, 0.11f, 0.035f, skin);
					box(0.02f, 0.07f, -0.012f, 0.13f, 0.16f, 0.015f, skin);
					break;
				case EarShape::Round: box(0.f, -0.065f, -0.055f, 0.06f, 0.065f, 0.05f, skin); break;
				case EarShape::Finned: {
					const Paint fin = f.earOwnColor ? skin : MakePaint(a, "accent", "primary");
					for (int k = 0; k < 3; ++k)
						box(0.02f, -0.03f + float(k) * 0.045f, -0.02f, 0.11f - float(k) * 0.015f, 0.04f + float(k) * 0.045f, 0.025f, fin);
					break;
				}
				case EarShape::Robot:
					box(0.f, -0.015f, -0.025f, 0.05f, 0.025f, 0.025f, f.earOwnColor ? skin : MakePaint(a, "metal", "accent"));
					box(0.04f, -0.02f, -0.02f, 0.075f, 0.02f, 0.02f, MakePaint(a, "glow", "accent"));
					break;
				default: break;
				}
			if (f.ears == EarShape::Pointed)
				w.pts.back() = w.edge.back() = at + FVector3{fs * 0.130f * es, 0.110f * es, 0.055f * es};
			guides.push_back(std::move(w));
		}
		MoveFrom(g, guides, mark, at, MirrorTurn(f.earRotation, fs), MirrorOffset(f.earOffset, fs));
	}
	AddOrnaments(g, a, f.earOrnaments, guides);
}

// ── Cornes ───────────────────────────────────────────────────────────────────

namespace {

struct Horn {
	std::vector<FVector3> path; // côté droit, relatif à l'attache
	float radius = 0.05f, power = 0.85f; // grosseur à la base, finesse du bout
	int ridges = 0;
	float stop = 1.f;	   // 1 : pointue, moins : cassée à cette hauteur
	float spiral = 0.f;	   // tours d'un filet autour de l'axe
};
void AddHorn(Geom &g, const Horn &h, const FVector3 &root, float fs, float s, const Paint &main, const Paint &accent, std::vector<Guide> &guides) {
	const int n = Fine(g, h.ridges ? h.ridges * 2 + 2 : 12, 7, 4);
	std::vector<FVector3> control = h.path;
	for (FVector3 &p : control)
		p = root + FVector3{p.x * fs, p.y, p.z} * s;
	const std::vector<FVector3> whole = Curve(control, 32);
	std::vector<FVector3> pts;
	std::vector<float> radii;
	for (int i = 0; i < n; ++i) {
		const float t = float(i) / float(n - 1) * h.stop;
		pts.push_back(Along(whole, t));
		const float ridge = h.ridges && g.lod == 0 ? (i % 2 ? 1.05f : 0.90f) : 1.f;
		radii.push_back(std::max(h.radius * s * std::pow(1.f - t, h.power) * ridge, 0.0012f));
	}
	TubeStyle hard;
	hard.soft = false, hard.sides = 8;
	const int tip = std::max(1, int(float(n) * (h.stop < 1.f ? 0.93f : 0.72f)));
	AddTube(g, AvatarPart::Head, pts, radii, hard, [&](int i) { return i >= tip ? accent : h.ridges && i % 2 && g.lod == 0 ? Tinted(main, 0.86f) : main; });
	if (h.spiral > 0.f && g.lod == 0) {
		const int turns = int(h.spiral * 10.f);
		std::vector<FVector3> thread;
		std::vector<float> thin;
		for (int i = 0; i <= turns; ++i) {
			const float t = 0.02f + 0.92f * float(i) / float(turns), an = 2.f * kPi * h.spiral * float(i) / float(turns) * (fs < 0.f ? -1.f : 1.f);
			const FVector3 up = TangentAt(whole, t), u = (FVector3{1, 0, 0} - up * up.x).Normalized(), w = up.Cross(u);
			const float r = h.radius * s * std::pow(1.f - t, h.power);
			thread.push_back(Along(whole, t) + (u * std::cos(an) + w * std::sin(an)) * (r * 0.92f));
			thin.push_back(std::max(r * 0.30f, 0.002f));
		}
		hard.sides = 5;
		const bool soft = std::exchange(g.soft, false); // le filet n'a pas besoin de huit côtés
		AddTube(g, AvatarPart::Head, thread, thin, hard, [&](int) { return accent; });
		g.soft = soft;
	}
	guides.push_back({uint8_t(AvatarPart::Head), -1, fs == 0.f ? 0 : fs < 0.f ? -1 : 1, pts, radii, {}, {0.f, 0.f, -1.f}});
}

void BuildHorns(Geom &g, const Appearance &a, const Appendix &ap, const RigGeom &rg, const Paint &main, const Paint &accent, std::vector<Guide> &guides) {
	const float s = ap.size * rg.hs, len = ap.length;
	const std::string &v = ap.variant;
	const BoneId head = AvatarPart::Head;
	const auto placed = [&](const Mark &mark, const FVector3 &pivot, float fs) { MoveFrom(g, guides, mark, pivot, MirrorTurn(ap.rotation, fs), MirrorOffset(ap.offset, fs)); };
	const int count = std::clamp(ap.count, 1, 6);
	if (v == "rhino") { // une corne sur le nez, les suivantes remontent le front
		for (int p = 0; p < std::min(count, 3); ++p) {
			const float y = rg.headH * (0.54f + 0.20f * float(p)), z = (g.soft ? FrontOf(rg, 0.f, y) : -rg.headD) + 0.015f, k = 1.f - 0.28f * float(p);
			const Mark mark = MarkOf(g, guides);
			AddHorn(g, {.path = {{0, 0, 0}, {0, 0.020f, -0.070f}, {0, 0.090f * len, -0.125f}, {0, 0.185f * len, -0.130f}}, .radius = 0.046f}, {0, y, z}, 0.f, s * k, main, accent, guides);
			placed(mark, {0, y, z}, 1.f);
		}
		return;
	}
	if (v == "crown") { // piques en couronne, de la tempe droite à la gauche
		const int spikes = 3 + count;
		const Mark mark = MarkOf(g, guides);
		for (int i = 0; i < spikes; ++i) {
			const float u = float(i) / float(spikes - 1) * 2.f - 1.f, an = u * 1.75f * std::clamp(ap.spread, 0.4f, 1.4f);
			const float x = std::sin(an) * rg.headW * 0.74f, z = -std::cos(an) * rg.headD * 0.74f, tall = (0.21f - 0.07f * std::fabs(u)) * len;
			const FVector3 at{x, HeadTop(a, rg, x) - 0.035f, z}, out = FVector3{std::sin(an), 0, -std::cos(an)};
			AddHorn(g, {.path = {{0, 0, 0}, out * 0.018f + FVector3{0, tall * 0.5f, 0}, out * 0.010f + FVector3{0, tall, 0}}, .radius = 0.030f, .power = 1.f}, at, 1.f, s, main, accent, guides);
			guides.back().side = x > 0.01f ? 1 : x < -0.01f ? -1 : 0;
		}
		placed(mark, {0, rg.headH, 0}, 1.f);
		return;
	}
	const bool lone = count == 1; // corne unique : au milieu
	const int pairs = lone ? 1 : std::max(1, (count + 1) / 2);
	for (int p = 0; p < std::min(pairs, 3); ++p)
		for (int side = 1; side >= -1; side -= 2) {
			if (lone && side < 0)
				continue;
			const float fs = lone ? 0.f : float(side), k = 1.f - 0.25f * float(p);
			const float x = fs * rg.headW * (0.60f - 0.22f * float(p)) * std::clamp(ap.spread, 0.3f, 1.5f);
			const float z = lone ? -rg.headD * 0.6f : -rg.headD * 0.25f + 0.17f * float(p) * rg.hs;
			const FVector3 r{x, HeadTop(a, rg, x) - 0.03f, z};
			const Mark mark = MarkOf(g, guides);
			const auto horn = [&](const Horn &h) { AddHorn(g, h, r, fs, s * k, main, accent, guides); };
			if (v == "curved")
				horn({.path = {{0, 0, 0}, {0.05f, 0.09f * len, 0.01f}, {0.09f, 0.18f * len, 0.05f}, {0.09f, 0.26f * len, 0.12f}, {0.05f, 0.31f * len, 0.20f}}, .radius = 0.052f});
			else if (v == "ram")
				horn({.path = {{0, 0, 0}, {0.07f, 0.06f, 0.05f}, {0.13f, 0.02f, 0.13f}, {0.16f, -0.10f * len, 0.13f}, {0.17f, -0.17f * len, 0.03f}, {0.19f, -0.14f * len, -0.06f}, {0.21f, -0.06f * len, -0.06f}}, .radius = 0.068f, .power = 0.75f, .ridges = 9});
			else if (v == "bull")
				horn({.path = {{0, -0.02f, 0}, {0.10f, 0.005f, 0}, {0.20f * len, 0.055f, -0.02f}, {0.245f * len, 0.155f * len, -0.06f}, {0.215f * len, 0.255f * len, -0.09f}}, .radius = 0.058f, .power = 0.8f});
			else if (v == "demon")
				horn({.path = {{0, 0, 0}, {0.045f, 0.09f * len, 0.025f}, {0.105f, 0.18f * len, 0.085f}, {0.145f, 0.24f * len, 0.180f}, {0.125f, 0.325f * len, 0.270f}, {0.060f, 0.41f * len, 0.300f}}, .radius = 0.058f, .ridges = 7});
			else if (v == "ibex")
				horn({.path = {{0, 0, 0}, {0.020f, 0.14f * len, 0.010f}, {0.050f, 0.27f * len, 0.085f}, {0.085f, 0.32f * len, 0.220f}, {0.110f, 0.26f * len, 0.350f}, {0.120f, 0.14f * len, 0.420f}}, .radius = 0.050f, .power = 0.65f, .ridges = 11});
			else if (v == "twisted")
				horn({.path = {{0, 0, 0}, {0.050f, 0.15f * len, 0.03f}, {0.115f, 0.30f * len, 0.07f}, {0.170f, 0.45f * len, 0.10f}}, .radius = 0.040f, .power = 0.8f, .spiral = 2.6f});
			else if (v == "unicorn")
				horn({.path = {{0, 0, 0}, {0.012f, 0.18f * len, -0.05f}, {0.024f, 0.37f * len, -0.11f}}, .radius = 0.036f, .power = 0.95f, .spiral = 4.f});
			else if (v == "broken") {
				horn({.path = {{0, 0, 0}, {0.05f, 0.09f * len, 0.01f}, {0.09f, 0.18f * len, 0.05f}, {0.09f, 0.26f * len, 0.12f}, {0.05f, 0.31f * len, 0.20f}}, .radius = 0.058f, .ridges = 6, .stop = fs < 0.f ? 0.42f : 0.66f});
			} else if (v == "crystal") {
				for (int i = 0; i < 3; ++i) { // éclats taillés
					static constexpr float kLean[] = {0.f, 0.075f, -0.050f}, kTall[] = {0.26f, 0.17f, 0.13f}, kBack[] = {0.f, 0.035f, -0.030f};
					const FVector3 base = r + FVector3{(fs == 0.f ? 1.f : fs) * kLean[i] * 0.35f, 0, kBack[i]} * (s * k);
					const FVector3 top = r + FVector3{(fs == 0.f ? 1.f : fs) * kLean[i] + fs * 0.03f, kTall[i] * len, kBack[i] * 2.f} * (s * k);
					const float thick = (0.040f - 0.009f * float(i)) * s * k;
					const FVector3 neck = base + (top - base) * 0.72f;
					AddFrustum(g, head, base, neck, thick * 0.8f, thick, 4, i ? accent : main, 1.f, float(i));
					AddFrustum(g, head, neck, top, thick, 0.f, 4, i ? accent : main, 1.f, float(i), false);
					if (i == 0)
						guides.push_back({uint8_t(AvatarPart::Head), -1, int(fs), {base, neck, top}, {thick * 0.8f, thick, 0.004f}, {}, {0.f, 0.f, -1.f}});
				}
			} else if (v == "antlers") {
				horn({.path = {{0, 0, 0}, {0.05f, 0.12f * len, 0.03f}, {0.13f, 0.24f * len, 0.05f}, {0.17f, 0.35f * len, 0.03f}, {0.15f, 0.44f * len, 0.00f}}, .radius = 0.034f, .power = 0.7f});
				const size_t beam = guides.size();
				horn({.path = {{0.045f, 0.11f * len, 0.03f}, {0.030f, 0.18f * len, -0.06f}, {0.040f, 0.27f * len, -0.10f}}, .radius = 0.022f});
				horn({.path = {{0.115f, 0.22f * len, 0.05f}, {0.195f, 0.27f * len, 0.08f}, {0.235f, 0.36f * len, 0.08f}}, .radius = 0.022f});
				horn({.path = {{0.165f, 0.33f * len, 0.035f}, {0.235f, 0.40f * len, 0.02f}, {0.250f, 0.48f * len, 0.00f}}, .radius = 0.017f});
				guides.resize(beam); // les accessoires vont à la perche, pas à chaque andouiller
			} else if (v == "antennae") {
				TubeStyle soft;
				soft.soft = ap.physics;
				soft.stiffness = 0.7f;
				soft.sides = 5;
				soft.phase = fs;
				std::vector<FVector3> pts;
				for (int i = 0; i < 5; ++i) {
					const float t = float(i) / 4.f;
					pts.push_back(r + FVector3{fs * 0.10f * t * s, 0.30f * len * t * s, (-0.02f - 0.10f * t * t) * s});
				}
				const std::vector<float> radii(5, 0.014f * s);
				AddTube(g, head, pts, radii, soft, [&](int) { return main; });
				const int chain = soft.soft ? int(g.chains.size()) - 1 : -1;
				const size_t first = g.quads.size();
				AddEllipsoid(g, head, pts.back(), FVector3(0.038f * s), accent, 8, 5);
				BindFrom(g, first, chain, 1.f);
				guides.push_back({uint8_t(AvatarPart::Head), chain, int(fs), pts, radii, {}, {0.f, 0.f, -1.f}});
			} else // droite
				horn({.path = {{0, 0, 0}, {0.03f, 0.13f * len, 0}, {0.05f, 0.27f * len, -0.01f}}, .radius = 0.050f, .power = 0.95f});
			placed(mark, r, fs == 0.f ? 1.f : fs);
		}
}

// ── Ailes ────────────────────────────────────────────────────────────────────

/// Peinture à mi-chemin de deux autres.
Paint MakeMix(const Paint &a, const Paint &b) {
	Paint p = a;
	p.color = MixCol(a.color, b.color, 0.5f), p.alt = MixCol(a.alt, b.alt, 0.5f);
	return p;
}

struct WingSet {
	std::string_view style;
	float size = 1.f, length = 1.f, spread = 1.f;
	bool flaps = true, deployable = false;
	int pairs = 1;
	std::array<float, 3> offset{}, rotation{};
};

/// Voile entre deux doigts, festonnée au bord.
void AddWeb(Geom &g, BoneId w, const FVector3 &a0, const FVector3 &a1, const FVector3 &b0, const FVector3 &b1, float scallop, const Paint &paint) {
	const int rows = Fine(g, 4, 3, 2), cols = Fine(g, 6, 4, 3);
	std::vector<FVector3> grid;
	for (int r = 0; r < rows; ++r)
		for (int c = 0; c < cols; ++c) {
			const float u = float(c) / float(cols - 1), v = float(r) / float(rows - 1), dip = std::sin(kPi * u);
			const FVector3 from = a0 + (a1 - a0) * u, to = b0 + (b1 - b0) * u;
			grid.push_back(from + (to - from) * (v * (1.f - scallop * dip * v)) + FVector3{0, 0, 0.028f * dip * std::sin(kPi * std::min(v, 0.8f))});
		}
	GridStyle st;
	st.closed = false, st.twoSided = true, st.thickness = 0.005f, st.flat = !g.soft;
	AddGrid(g, w, rows, cols, grid, paint, st);
}
/// Lobe d'aile de papillon : éventail entre deux angles, liseré d'une autre couleur.
void AddLobe(Geom &g, BoneId w, float fs, float from, float to, const FVector3 &scale, float (*edge)(float), const Paint &main, const Paint &rim, float z) {
	const int cols = Fine(g, 12, 8, 5), rows = Fine(g, 4, 3, 2);
	const auto at = [&](float u, float v) {
		const float an = from + (to - from) * u, r = edge(u) * v;
		return FVector3{fs * std::cos(an) * r * scale.x, std::sin(an) * r * scale.y, z + 0.03f * std::sin(v * kPi * 0.9f)};
	};
	const auto part = [&](float v0, float v1, int n, const Paint &paint) {
		std::vector<FVector3> grid;
		for (int r = 0; r < n; ++r)
			for (int c = 0; c < cols; ++c)
				grid.push_back(at(float(c) / float(cols - 1), v0 + (v1 - v0) * float(r) / float(n - 1)));
		GridStyle st;
		st.closed = false, st.twoSided = true, st.thickness = 0.006f, st.flat = !g.soft;
		AddGrid(g, w, n, cols, grid, paint, st);
	};
	part(0.03f, 0.78f, rows, main);
	part(0.78f, 1.f, 2, rim);
	if (g.lod < 2)
		for (int k = 1; k <= 2; ++k) { // ocelles
			const FVector3 c = at(0.18f + 0.30f * float(k), 0.58f);
			AddEllipsoid(g, w, c, {0.040f * scale.x, 0.040f * scale.y, 0.009f}, rim, 8, 4);
			AddEllipsoid(g, w, c, {0.018f * scale.x, 0.018f * scale.y, 0.013f}, main, 6, 4);
		}
}

/// Une aile, dans le repère de son os : épaule à l'origine, x vers l'extérieur.
void BuildWing(Geom &g, BoneId w, std::string_view style, float fs, float size, float span, float h, const Paint &main, const Paint &accent, Guide &guide) {
	const auto P = [&](float x, float y, float z = 0.f) { return FVector3{fs * span * x, h * y, z * size}; };
	const auto tube = [&](std::vector<FVector3> path, float r0, float r1, const Paint &paint) {
		const int n = Fine(g, 7, 4, 3);
		const std::vector<FVector3> pts = Curve(path, n);
		std::vector<float> radii;
		for (int i = 0; i < n; ++i)
			radii.push_back((r0 + (r1 - r0) * float(i) / float(n - 1)) * size);
		TubeStyle st;
		st.soft = false, st.sides = 6;
		AddTube(g, w, pts, radii, st, [&](int) { return paint; });
	};
	guide.pts = {{0, 0, 0}, P(0.36f, 0.38f), P(0.70f, 0.55f), P(0.98f, 0.60f)};
	guide.radii = {0.048f * size, 0.040f * size, 0.030f * size, 0.012f * size};
	guide.out = {0.f, 0.f, 1.f}; // une aile se regarde de dos
	if (style == "bat") {
		// Bras, main, trois doigts, membrane en festons.
		const FVector3 root{0, 0, 0}, elbow = P(0.38f, 0.42f), tip = P(1.f, 0.62f);
		const FVector3 f1 = P(0.92f, -0.30f), f2 = P(0.55f, -0.55f), f3 = P(0.12f, -0.48f);
		AddFrustum(g, w, root, elbow, 0.045f * size, 0.034f * size, 6, main);
		AddFrustum(g, w, elbow, tip, 0.034f * size, 0.010f, 6, main);
		AddFrustum(g, w, elbow, f1, 0.020f * size, 0.f, 4, main);
		AddFrustum(g, w, elbow, f2, 0.020f * size, 0.f, 4, main);
		AddFrustum(g, w, elbow, elbow + FVector3{fs * 0.02f, 0.13f * size, 0}, 0.03f * size, 0.f, 4, accent);
		const auto between = [](FVector3 p, FVector3 q, float up) { return (p + q) * 0.5f + FVector3{0, up, 0}; };
		const FVector3 m1 = between(tip, f1, 0.0f) - FVector3{fs * span * 0.10f, 0, 0}, m2 = between(f1, f2, h * 0.12f), m3 = between(f2, f3, h * 0.12f);
		AddSail(g, w, elbow, tip, m1, f1, accent);
		AddSail(g, w, elbow, f1, m2, f2, accent);
		AddSail(g, w, elbow, f2, m3, f3, accent);
		AddSail(g, w, elbow, f3, root, root, accent);
		guide.pts = {root, elbow, tip}, guide.radii = {0.045f * size, 0.034f * size, 0.010f};
	} else if (style == "dragon" || style == "skeletal") {
		// Quatre longs doigts, griffes au poignet et aux articulations ; le squelette n'a pas de voile.
		const bool bare = style == "skeletal";
		const FVector3 elbow = P(0.34f, 0.40f, 0.03f), wrist = P(0.60f, 0.70f);
		const std::array<FVector3, 4> tips{P(1.06f, 0.62f), P(1.04f, 0.02f), P(0.80f, -0.42f), P(0.46f, -0.66f)};
		tube({{0, 0, 0}, P(0.18f, 0.26f, 0.03f), elbow}, 0.056f, 0.040f, main);
		tube({elbow, P(0.50f, 0.60f), wrist}, 0.040f, 0.032f, main);
		for (size_t i = 0; i < tips.size(); ++i) {
			const FVector3 bow = (wrist + tips[i]) * 0.5f + FVector3{fs * 0.03f * size, 0.05f * size, 0.02f * size};
			tube({wrist, bow, tips[i]}, bare ? 0.020f : 0.022f, 0.004f, main);
			if (bare && g.lod == 0)
				AddEllipsoid(g, w, bow, FVector3(0.022f * size), accent, 7, 4);
		}
		for (const FVector3 &joint : {elbow, wrist}) {
			AddEllipsoid(g, w, joint, FVector3(0.046f * size), main, 8, 5);
			AddFrustum(g, w, joint, joint + FVector3{fs * 0.03f * size, 0.13f * size, -0.03f * size}, 0.022f * size, 0.f, 6, accent);
		}
		if (bare) { // côtes tombantes
			for (int k = 0; k < 5; ++k) {
				const FVector3 at = P(0.06f + 0.11f * float(k), 0.08f + 0.085f * float(k), 0.02f);
				tube({at, at + FVector3{fs * 0.02f * size, -0.13f * size, 0.02f * size}, at + FVector3{fs * 0.01f * size, -(0.24f + 0.05f * float(k)) * size, 0.f}}, 0.013f, 0.003f, main);
			}
		} else {
			for (size_t i = 0; i + 1 < tips.size(); ++i)
				AddWeb(g, w, wrist, wrist, tips[i], tips[i + 1], 0.20f, accent);
			const FVector3 low = P(0.22f, -0.60f);
			AddWeb(g, w, wrist, elbow, tips[3], low, 0.16f, accent);
			AddWeb(g, w, elbow, {0, 0, 0}, low, P(0.03f, -0.40f), 0.14f, accent);
		}
		guide.pts = {{0, 0, 0}, elbow, wrist, tips[0]}, guide.radii = {0.054f * size, 0.042f * size, 0.032f * size, 0.008f * size};
	} else if (style == "insect") {
		Paint pane = accent;
		pane.mat = MaterialType::Glass;
		pane.color.a = 130;
		AddEllipsoid(g, w, P(0.50f, 0.42f), {span * 0.50f, h * 0.30f, 0.008f}, pane, 10, 4);
		AddEllipsoid(g, w, P(0.36f, -0.18f) + FVector3{0, 0, 0.02f}, {span * 0.36f, h * 0.24f, 0.008f}, pane, 10, 4);
		AddFrustum(g, w, {0, 0, 0}, P(0.92f, 0.58f), 0.018f, 0.004f, 4, main);
		AddFrustum(g, w, {0, 0, 0.02f}, P(0.66f, -0.26f) + FVector3{0, 0, 0.02f}, 0.015f, 0.004f, 4, main);
		guide.pts = {{0, 0, 0}, P(0.46f, 0.29f), P(0.92f, 0.58f)}, guide.radii = {0.018f, 0.012f, 0.005f};
	} else if (style == "butterfly") {
		const auto upper = [](float u) { return 0.62f + 0.42f * std::sin(kPi * std::min(0.18f + u * 0.86f, 1.f)) + 0.05f * std::sin(u * 14.f); };
		const auto lower = [](float u) { return 0.58f + 0.24f * std::sin(kPi * u) + 0.26f * std::exp(-std::pow((u - 0.36f) / 0.13f, 2.f)); };
		AddLobe(g, w, fs, -0.10f, 1.22f, {span * 1.02f, h * 0.98f, 0.f}, upper, main, accent, 0.f);
		AddLobe(g, w, fs, -1.45f, -0.06f, {span * 0.80f, h * 0.86f, 0.f}, lower, main, accent, 0.022f);
		tube({{0, 0, 0}, P(0.34f, 0.42f), P(0.72f, 0.78f)}, 0.016f, 0.004f, accent);
		guide.pts = {{0, 0, 0}, P(0.34f, 0.42f), P(0.72f, 0.78f)}, guide.radii = {0.016f, 0.012f, 0.006f};
	} else if (style == "leaf") { // cinq feuilles et leur nervure
		tube({{0, 0, 0}, P(0.20f, 0.28f), P(0.46f, 0.44f)}, 0.026f, 0.012f, accent);
		for (int k = 0; k < 5; ++k) {
			const float t = float(k) / 4.f, an = 0.72f - 2.05f * t, reach = 0.86f - 0.26f * t;
			const FVector3 at = P(0.40f * (1.f - t) + 0.05f, 0.40f * (1.f - t) + 0.02f, 0.012f * float(k));
			const FVector3 d{fs * std::cos(an) * span * reach, std::sin(an) * h * reach, 0};
			const std::vector<FVector3> line = Curve({at, at + d * 0.5f + FVector3{0, 0.05f * size, 0.02f}, at + d}, Fine(g, 7, 5, 4));
			std::vector<float> width;
			for (size_t i = 0; i < line.size(); ++i) {
				const float u = float(i) / float(line.size() - 1);
				width.push_back(std::max(0.105f * size * std::sin(kPi * std::pow(u, 0.72f)), 0.002f));
			}
			AddStrand(g, w, line, {{0, 0, 1}}, width, 0.007f, k % 2 ? Tinted(main, 0.88f) : main);
			if (g.lod < 2)
				AddStrand(g, w, line, {{0, 0, 1}}, {0.006f * size, 0.005f * size, 0.002f}, 0.012f, accent);
		}
		guide.pts = {{0, 0, 0}, P(0.20f, 0.28f), P(0.46f, 0.44f)}, guide.radii = {0.026f * size, 0.020f * size, 0.012f * size};
	} else if (style == "crystal") {
		for (int k = 0; k < 6; ++k) { // éclats qui flottent, du plus haut au plus bas
			const float t = float(k) / 5.f, an = 0.95f - 2.05f * t, reach = 1.f - 0.42f * t;
			const FVector3 d{fs * std::cos(an), std::sin(an), 0};
			const FVector3 from = FVector3{d.x * span * 0.16f, d.y * h * 0.16f, 0.02f * float(k % 2)}, to{d.x * span * reach, d.y * h * reach, 0.02f * float(k % 2)};
			const FVector3 mid = from + (to - from) * 0.34f;
			const float thick = (0.050f - 0.012f * t) * size;
			AddFrustum(g, w, from, mid, 0.f, thick, 4, k % 2 ? accent : main, 0.45f, kPi * 0.25f, false, false);
			AddFrustum(g, w, mid, to, thick, 0.f, 4, k % 2 ? accent : main, 0.45f, kPi * 0.25f, false, false);
		}
		const float an = 0.95f;
		guide.pts = {P(std::cos(an) * 0.16f, std::sin(an) * 0.16f), P(std::cos(an) * 0.45f, std::sin(an) * 0.45f), P(std::cos(an), std::sin(an))}, guide.radii = {0.012f, 0.040f * size, 0.006f};
	} else if (style == "mech") {
		AddEllipsoid(g, w, {0, 0, 0}, FVector3(0.06f * size), main, 8, 5);
		AddFrustum(g, w, {0, 0, 0}, P(0.42f, 0.34f), 0.04f * size, 0.034f * size, 6, main);
		AddEllipsoid(g, w, P(0.42f, 0.34f), FVector3(0.05f * size), main, 8, 5);
		for (int k = 0; k < 4; ++k) { // lames et tranchant lumineux
			const float t = float(k) / 3.f;
			const FVector3 base = P(0.42f - 0.08f * t, 0.34f - 0.14f * t) + FVector3{0, 0, 0.012f * float(k)};
			const FVector3 end = P(1.02f - 0.42f * t, 0.60f - 1.02f * t) + FVector3{0, 0, 0.012f * float(k)};
			const FVector3 d = (end - base).Normalized(), n = FVector3{-d.y, d.x, 0} * (0.055f * size);
			AddFin(g, w, base - n, base + n, end, 0.014f, main);
			AddFrustum(g, w, base - n * 0.9f, end, 0.011f, 0.f, 4, accent);
		}
		guide.pts = {{0, 0, 0}, P(0.42f, 0.34f), P(1.02f, 0.60f)}, guide.radii = {0.05f * size, 0.04f * size, 0.01f};
	} else if (style == "angel" || style == "phoenix") {
		// Trois rangs de vraies plumes, bombées, couchées l'une sur l'autre.
		const bool fire = style == "phoenix";
		const std::vector<FVector3> arm = Curve({{0, 0, 0}, P(0.20f, 0.34f, 0.01f), P(0.46f, 0.50f, 0.01f), P(0.74f, 0.50f)}, 16);
		tube(arm, 0.052f, 0.026f, main);
		const auto rank = [&](int n, float len0, float len1, float an0, float an1, float half, float z, const Paint &paint, float curl) {
			n = Fine(g, n, n * 2 / 3, n / 2);
			for (int k = 0; k < n; ++k) {
				const float t = (float(k) + 0.4f) / float(n), an = an0 + (an1 - an0) * std::pow(t, 1.7f), len = (len0 + (len1 - len0) * t) * h;
				const FVector3 at = Along(arm, 0.06f + 0.94f * t) + FVector3{0, 0, z + 0.004f * float(k)}, d{fs * std::cos(an) * span / h, std::sin(an), 0};
				const FVector3 bend{fs * curl * len * 0.25f, curl * len * 0.35f, 0};
				const std::vector<FVector3> line = Curve({at, at + d * (len * 0.55f), at + d * len + bend}, Fine(g, 5, 4, 3));
				std::vector<float> width;
				for (size_t i = 0; i < line.size(); ++i) {
					const float u = float(i) / float(line.size() - 1);
					width.push_back(std::max(half * size * (fire ? 1.1f - u * u * 1.05f : 0.72f + 0.42f * u) * (u > 0.99f ? (fire ? 0.05f : 0.30f) : 1.f), 0.002f));
				}
				AddStrand(g, w, line, {{0, 0, 1}}, width, 0.0065f, fire && k % 3 == 1 ? Tinted(paint, 1.12f) : k % 2 ? Tinted(paint, 0.93f) : paint);
			}
		};
		const Paint pale = fire ? accent : Tinted(main, 0.96f);
		rank(11, 0.66f, fire ? 1.02f : 0.80f, -1.66f, fire ? 0.36f : 0.10f, 0.050f, 0.f, pale, fire ? 0.5f : 0.f);
		rank(9, 0.40f, 0.52f, -1.62f, 0.12f, 0.047f, -0.012f, fire ? MakeMix(main, accent) : accent, fire ? 0.3f : 0.f);
		rank(7, 0.22f, 0.27f, -1.56f, 0.18f, 0.044f, -0.024f, main, 0.f);
		guide.pts = {arm[0], arm[5], arm[10], arm[15]}, guide.radii = {0.052f * size, 0.044f * size, 0.036f * size, 0.026f * size};
	} else { // plumes : bras garni de deux rangs
		const FVector3 elbow = P(0.34f, 0.40f), wrist = P(0.72f, 0.52f);
		AddFrustum(g, w, {0, 0, 0}, elbow, 0.05f * size, 0.05f * size, 6, main);
		AddFrustum(g, w, elbow, wrist, 0.05f * size, 0.03f * size, 6, main);
		const int n = 8;
		for (int k = 0; k < n; ++k) {
			const float t = float(k) / float(n - 1);
			const FVector3 base = t < 0.5f ? elbow * (t * 2.f) : elbow + (wrist - elbow) * (t * 2.f - 1.f);
			const float ang = -1.62f + 1.55f * t * t, len = h * (0.52f + 0.42f * t);
			const FVector3 d{fs * std::cos(ang), std::sin(ang), 0}, across{-d.y, d.x, 0};
			const float half = 0.062f * size * (1.f + 0.25f * t);
			const float z = 0.006f * float(k);
			const FVector3 a = base + FVector3{0, 0, z}, mid = a + d * (len * 0.62f), end = a + d * len;
			for (int f = -1; f <= 1; f += 2) {
				const FVector3 dz{0, 0, float(f) * 0.009f};
				std::array<FVector3, 4> shaft{a - across * half + dz, a + across * half + dz, mid + across * half + dz, mid - across * half + dz};
				std::array<FVector3, 4> tipQ{mid - across * half + dz, mid + across * half + dz, end + dz, end + dz};
				if ((shaft[1] - shaft[0]).Cross(shaft[2] - shaft[0]).z * float(f) < 0.f) {
					std::swap(shaft[1], shaft[3]);
					tipQ = {tipQ[1], tipQ[0], tipQ[2], tipQ[2]};
				}
				AddQuad(g, w, shaft, main);
				AddQuad(g, w, tipQ, accent);
			}
			// Couverture courte, posée devant.
			if (k % 2 == 0)
				AddFin(g, w, a - across * half + FVector3{0, 0, -0.016f}, a + across * half + FVector3{0, 0, -0.016f}, a + d * (len * 0.42f) + FVector3{0, 0, -0.012f}, 0.012f, accent);
		}
		guide.pts = {{0, 0, 0}, elbow, wrist}, guide.radii = {0.05f * size, 0.05f * size, 0.03f * size};
	}
}

/// Paires d'ailes : un os par aile, replié et battu par `PoseBones` ; les suivantes plus petites et plus basses.
void BuildWings(Geom &g, const RigGeom &rg, const WingSet &set, const Paint &main, const Paint &accent, std::vector<Guide> &guides) {
	for (int pair = 0; pair < std::clamp(set.pairs, 1, 3); ++pair)
		for (int s = 1; s >= -1; s -= 2) {
			const float fs = float(s), size = set.size * std::pow(0.80f, float(pair)), span = 0.85f * set.spread * size, h = 0.75f * set.length * size;
			Bone bone;
			bone.source = AvatarPart::Body;
			bone.parent = int(AvatarPart::Body);
			bone.pivot = FVector3{fs * 0.07f * rg.sw, rg.bodyTop * (0.74f - 0.20f * float(pair)), rg.TorsoDepth() + 0.05f + 0.012f * float(pair)} + MirrorOffset(set.offset, fs);
			bone.gain = {};
			bone.rest = {0.f, -fs * 0.42f, 0.f};
			if (set.deployable)
				bone.fold = {0.f, -fs * 0.92f, -fs * 0.30f};
			bone.flap = set.flaps ? fs * (0.34f - 0.06f * float(pair)) : 0.f;
			g.bones.push_back(bone);
			const Mark mark = MarkOf(g, guides);
			Guide guide;
			guide.bone = uint8_t(g.bones.size() - 1), guide.side = s;
			BuildWing(g, BoneId(int(guide.bone)), set.style, fs, size, span, h, main, accent, guide);
			guides.push_back(std::move(guide));
			MoveFrom(g, guides, mark, {}, MirrorTurn(set.rotation, fs) + FVector3{0, 0, -fs * 0.52f * float(pair)}, {});
		}
}

// ── Queues ───────────────────────────────────────────────────────────────────

void BuildTail(Geom &g, const Appearance &a, const Appendix &ap, const RigGeom &rg, const Paint &main, const Paint &accent, std::vector<Guide> &guides) {
	const TailRoot root = TailAt(a, rg);
	const BoneId bone(root.bone);
	const float s = ap.size, len = ap.length, floorY = rg.legBottom + 0.05f;
	const std::string_view v = ap.type == AppendixType::RobotTail ? std::string_view("robot") : std::string_view(ap.variant);
	const int count = std::clamp(ap.count, 1, 9); // plusieurs queues : éventail
	const bool horse = v == "horse", fox = v == "fox", bushy = v == "canine" || fox, dragon = v == "dragon", lizard = v == "lizard" || dragon, robot = v == "robot";
	const FVector3 turn = Radians(ap.rotation), shift{ap.offset[0], ap.offset[1], ap.offset[2]};
	for (int c = 0; c < count; ++c) {
		const float fan = count == 1 ? 0.f : (float(c) / float(count - 1) * 2.f - 1.f) * 0.75f * std::max(ap.spread, 0.2f);
		const auto place = [&](FVector3 p) { // écarte, incline, puis borne au sol
			const float co = std::cos(fan), si = std::sin(fan);
			FVector3 q{(p.x * co + p.z * si) * s, p.y * s, (p.z * co - p.x * si) * s};
			q = root.at + shift + math::RotateEulerXYZ(FVector3{q.x, q.y + std::fabs(fan) * 0.05f, q.z}, turn);
			q.y = std::max(q.y, floorY);
			return q;
		};
		if (v == "feather" || v == "peacock") { // croupion et plumes en éventail
			const bool eyes = v == "peacock";
			const int n = eyes ? Fine(g, 11, 9, 7) : 5;
			for (int k = 0; k < n; ++k) {
				const float u = float(k) / float(n - 1) * 2.f - 1.f, ang = u * (eyes ? 1.15f : 0.56f) * std::max(ap.spread, 0.3f);
				const FVector3 d = eyes ? FVector3{std::sin(ang), std::cos(ang) * 0.92f, 0.42f}.Normalized() : FVector3{std::sin(ang), -0.42f, std::cos(ang)}.Normalized();
				const float reach = (eyes ? 0.86f - 0.10f * std::fabs(u) : 0.52f) * len;
				const std::vector<FVector3> line = Curve({place({0, 0.02f, 0}), place(d * (reach * 0.5f) + FVector3{0, 0.02f, eyes ? 0.05f : 0.f}), place(d * reach + FVector3{0, 0.02f, 0})}, Fine(g, 6, 4, 3));
				std::vector<float> width;
				for (size_t i = 0; i < line.size(); ++i) {
					const float t = float(i) / float(line.size() - 1);
					width.push_back(std::max((eyes ? 0.018f + 0.056f * Smooth01((t - 0.35f) / 0.45f) : 0.026f + 0.040f * t) * (t > 0.99f ? 0.25f : 1.f) * s, 0.002f));
				}
				const FVector3 out = eyes ? FVector3{0, 0.4f, -1.f} : FVector3{0, 1, 0};
				AddStrand(g, bone, line, {out}, width, 0.007f, k % 2 ? Tinted(main, 0.86f) : main);
				if (eyes && g.lod < 2) {
					const FVector3 spot = place(d * (reach * 0.86f) + FVector3{0, 0.02f, 0.008f});
					AddEllipsoid(g, bone, spot, FVector3{0.040f, 0.040f, 0.013f} * s, accent, 9, 4);
					AddEllipsoid(g, bone, spot, FVector3{0.020f, 0.020f, 0.017f} * s, MakePaint(a, "glow", "accent"), 7, 4);
				} else if (!eyes && g.lod < 2)
					AddStrand(g, bone, {line[line.size() / 2], line.back()}, {out}, {0.020f * s, 0.030f * s}, 0.010f, accent);
				if (k == n / 2 || k == 0 || k == n - 1)
					guides.push_back({uint8_t(root.bone), -1, k == 0 ? -1 : k == n - 1 ? 1 : 0, line, std::vector<float>(line.size(), 0.012f), {}, {0.f, 0.4f, 1.f}});
			}
			continue;
		}
		if (v == "rabbit") { // pompon
			const FVector3 at = place({0, 0.02f, 0.055f});
			AddEllipsoid(g, bone, at, FVector3(0.088f * s), main, 12, 7);
			for (int k = 0; k < 6 && g.lod == 0; ++k) {
				const float an = 2.f * kPi * float(k) / 6.f;
				AddEllipsoid(g, bone, at + FVector3{std::cos(an) * 0.050f, std::sin(an) * 0.050f, 0.040f} * s, FVector3(0.046f * s), k % 2 ? accent : main, 8, 5);
			}
			guides.push_back({uint8_t(root.bone), -1, 0, {place({0, 0.02f, 0}), place({0, 0.03f, 0.075f}), place({0, 0.04f, 0.135f})}, {0.050f * s, 0.090f * s, 0.040f * s}, {}, {0.f, 0.3f, 1.f}});
			continue;
		}
		std::vector<FVector3> pts;
		std::vector<float> radii;
		const bool lion = v == "lion", monkey = v == "monkey", pig = v == "pig", beaver = v == "beaver", demon = v == "demon", scorpion = v == "scorpion", fish = v == "fish";
		const int n = pig ? Fine(g, 16, 10, 7) : monkey ? Fine(g, 14, 10, 7) : scorpion ? 11 : lizard || fish ? 8 : horse ? 6 : bushy ? 9 : 7;
		for (int i = 0; i < n; ++i) {
			const float t = float(i) / float(n - 1);
			FVector3 p;
			float r;
			if (horse) {
				p = {0, 0.02f + 0.10f * std::sin(t * 2.2f) - 0.62f * t * t * len, 0.10f * std::min(1.f, t * 5.f) + 0.16f * std::sin(t * 1.9f)};
				r = 0.045f + 0.055f * std::sin(t * kPi * 0.85f);
			} else if (lizard) {
				p = {0, -0.52f * std::sin(std::min(t * 1.35f, 1.f) * kPi * 0.5f) + (dragon ? 0.10f * t * t : 0.f), (dragon ? 1.18f : 1.05f) * t * len};
				r = (dragon ? 0.150f : 0.125f) * (1.f - 0.93f * t);
			} else if (robot) {
				p = {0, -0.18f * std::sin(t * kPi) + 0.10f * t, 0.70f * t * len};
				r = 0.052f * (1.f - 0.45f * t);
			} else if (bushy) {
				const float k = fox ? 1.16f : 1.f;
				p = {0, (-0.20f * std::sin(t * 2.6f) + (fox ? 0.12f : 0.05f) * t) * k, 0.72f * t * len * k};
				r = (0.035f + (fox ? 0.128f : 0.095f) * std::pow(std::sin(std::min(t * 0.92f + 0.05f, 1.f) * kPi), 0.8f)) * (t > 0.99f ? 0.10f : 1.f);
			} else if (monkey) { // descend, remonte, puis s'enroule sur elle-même
				const float turnAt = 0.52f;
				if (t < turnAt) {
					const float u = t / turnAt;
					p = {0, (-0.20f * std::sin(u * kPi * 0.75f) + 0.22f * u * u) * len, 0.52f * std::sin(u * kPi * 0.5f) * len};
				} else {
					const float u = (t - turnAt) / (1.f - turnAt), an = -0.25f + u * 5.3f, rr = 0.115f * (1.f - 0.62f * u);
					const FVector3 centre{0, 0.079f * len + 0.028f, 0.52f * len - 0.112f};
					p = centre + FVector3{0, std::sin(an) * rr, std::cos(an) * rr};
				}
				r = 0.032f * (1.f - 0.55f * t);
			} else if (pig) { // tire-bouchon
				const float an = t * 2.f * kPi * 1.7f, rr = 0.036f * std::min(1.f, t * 5.f);
				p = {std::cos(an) * rr, 0.02f + std::sin(an) * rr + 0.05f * t, 0.02f + 0.15f * t * len};
				r = 0.019f * (1.f - 0.6f * t);
			} else if (beaver) {
				p = {0, -0.24f * t * len - 0.02f, 0.05f + 0.40f * t * len};
				r = t < 0.28f ? 0.045f : 0.045f + 0.085f * std::sin((t - 0.28f) / 0.72f * kPi * 0.80f);
				if (t > 0.99f)
					r = 0.030f;
			} else if (demon) {
				p = {0, -0.34f * std::sin(t * 2.5f) + 0.46f * t * t * t, 0.80f * std::sin(t * 1.40f) * len};
				r = 0.032f * (1.f - 0.62f * t);
			} else if (scorpion) { // arc au-dessus du dos
				const float an = -0.35f + t * 2.95f;
				p = {0, 0.40f * len * (1.f - std::cos(an)) * 0.86f - 0.02f, 0.40f * len * std::sin(an) * 0.95f + 0.14f * len * std::sin(t * kPi)};
				r = 0.078f * (1.f - 0.45f * t) * (i % 2 ? 1.f : 0.78f);
			} else if (fish) {
				p = {0, -0.30f * std::sin(t * 1.7f), 0.74f * t * len};
				r = 0.120f * (1.f - 0.84f * t);
			} else { // félin, tigre, lion : creux puis crochet vers le haut
				p = {0, -0.26f * std::sin(t * 2.7f) + 0.34f * t * t * t, 0.62f * std::sin(t * 1.45f) * len};
				r = (lion ? 0.034f : 0.042f) * (t > 0.99f ? 0.5f : 1.f - 0.15f * t);
			}
			pts.push_back(place(p));
			radii.push_back(r * s);
		}
		TubeStyle st;
		st.sides = bushy || lizard || fish ? 8 : 6;
		st.soft = ap.physics && !pig;
		st.stiffness = robot || scorpion ? 0.85f : lizard || beaver || fish ? 0.6f : horse ? 0.35f : 0.45f;
		st.wave = robot || scorpion || beaver ? 0.02f : horse ? 0.015f : 0.045f * s;
		st.waveSpeed = lizard ? 1.4f : 2.1f;
		st.phase = float(c) * 0.8f;
		st.squash = beaver ? 0.20f : lizard ? 0.85f : fish ? 1.25f : 1.f;
		st.keepOut = scorpion ? 0 : 1;
		const bool rings = v == "tiger" || robot || scorpion;
		AddTube(g, bone, pts, radii, st, [&](int i) {
			if (rings)
				return i % 2 ? accent : main;
			if (horse || dragon || lizard || pig || beaver || fish || lion || demon)
				return main;
			return i >= n - (bushy ? 4 : 2) ? accent : main;
		});
		const int chain = st.soft ? int(g.chains.size()) - 1 : -1;
		const FVector3 end = pts.back(), dir = (pts.back() - pts[pts.size() - 2]).Normalized();
		const FVector3 flat = dir.Cross(FVector3{0, 1, 0}).LengthSq() > 0.01f ? dir.Cross(FVector3{0, 1, 0}).Normalized() : FVector3{1, 0, 0}, rise = flat.Cross(dir);
		const size_t first = g.quads.size();
		if (robot) // pointe lumineuse
			AddFrustum(g, bone, end, end + dir * (0.12f * s), 0.05f * s, 0.f, 6, accent);
		else if (lion) { // houppe
			for (int k = 0; k < Fine(g, 5, 3, 1); ++k) {
				const float an = 2.f * kPi * float(k) / 5.f;
				const FVector3 off = (flat * std::cos(an) + rise * std::sin(an)) * (0.026f * s);
				AddStrand(g, bone, {end - dir * (0.05f * s), end + off + dir * (0.05f * s), end + off * 0.6f + dir * (0.17f * s)}, {off.Normalized()}, {0.022f * s, 0.036f * s, 0.002f}, 0.022f * s, k % 2 ? Tinted(accent, 0.86f) : accent);
			}
		} else if (demon || dragon) { // fer de lance
			const float k = (dragon ? 1.35f : 1.f) * s;
			for (int side = -1; side <= 1; side += 2)
				AddFin(g, bone, end - dir * (0.010f * k), end + dir * (0.055f * k), end + flat * (float(side) * 0.070f * k) - dir * (0.012f * k), 0.012f * k, accent);
			AddFrustum(g, bone, end - dir * (0.01f * k), end + dir * (0.155f * k), 0.030f * k, 0.f, 4, accent, 0.45f);
			for (int side = -1; side <= 1; side += 2)
				AddFin(g, bone, end + dir * (0.020f * k), end + dir * (0.125f * k), end + flat * (float(side) * 0.050f * k) + dir * (0.030f * k), 0.010f * k, accent);
		} else if (scorpion) { // vésicule et dard
			AddEllipsoid(g, bone, end + dir * (0.045f * s), FVector3(0.062f * s), main, 10, 6);
			AddHoop(g, bone, end + dir * (0.045f * s), 0.050f * s, 0.008f * s, accent, {}, 10);
			AddFrustum(g, bone, end + dir * (0.080f * s), end + dir * (0.185f * s) - FVector3{0, 0.035f * s, 0}, 0.024f * s, 0.f, 7, Solid(sdl3::Rgba(40, 30, 30), MaterialType::Plastic, PatternType::None, {}, 0.3f));
		} else if (fish) { // caudale verticale
			for (int side = -1; side <= 1; side += 2) {
				AddSail(g, bone, end - dir * (0.05f * s), end + dir * (0.07f * s), end + dir * (0.16f * s) + rise * (float(side) * 0.105f * s), end + dir * (0.20f * s) + rise * (float(side) * 0.235f * s), accent);
				AddFrustum(g, bone, end, end + dir * (0.19f * s) + rise * (float(side) * 0.225f * s), 0.014f * s, 0.002f, 5, main);
			}
		}
		BindFrom(g, first, chain, 1.f);
		if (dragon || fish) // crête du dos
			for (int i = 1; i < n - 1; ++i) {
				const size_t spine = g.quads.size(), k = size_t(i);
				const FVector3 at = pts[k] + FVector3{0, radii[k] * (dragon ? 0.78f : 1.15f), 0}, d = (pts[k + 1] - pts[k - 1]).Normalized();
				if (fish && (i < 2 || i > 4))
					continue;
				AddFin(g, bone, at - d * (0.050f * s), at + d * (0.050f * s), at + d * (0.055f * s) + FVector3{0, (fish ? 0.11f : 0.030f + radii[k] * 0.55f), 0}, 0.014f * s, accent);
				BindFrom(g, spine, chain, float(i) / float(n - 1));
			}
		if (beaver && g.lod == 0)
			for (int i = 3; i < n - 1; ++i) { // rangs d'écailles
				const size_t scale = g.quads.size(), k = size_t(i);
				AddEllipsoid(g, bone, pts[k] + FVector3{0, radii[k] * 0.19f, 0}, {radii[k] * 0.72f, 0.006f, 0.010f * s}, accent, 8, 3);
				BindFrom(g, scale, chain, float(i) / float(n - 1));
			}
		guides.push_back({uint8_t(root.bone), chain, count == 1 ? 0 : fan > 0.05f ? 1 : fan < -0.05f ? -1 : 0, pts, radii, {}, {0.f, 1.f, 0.25f}});
	}
}

} // namespace

void AddWings(Geom &g, const RigGeom &rg, std::string_view style, const Paint &main, const Paint &accent, float size, float length, float spread, bool flaps, bool deployable) {
	std::vector<Guide> guides;
	BuildWings(g, rg, {.style = style, .size = size, .length = length, .spread = spread, .flaps = flaps, .deployable = deployable}, main, accent, guides);
}

bool BuildAttachment(Geom &g, const Appearance &a, const Appendix &ap, const RigGeom &rg, const Paint &main, const Paint &accent) {
	std::vector<Guide> guides;
	const size_t solids = g.solids.size();
	switch (ap.type) {
	case AppendixType::Tail:
	case AppendixType::RobotTail: BuildTail(g, a, ap, rg, main, accent, guides); break;
	case AppendixType::Ears: BuildEars(g, a, ap, rg, main, accent, guides); break;
	case AppendixType::Horns: BuildHorns(g, a, ap, rg, main, accent, guides); break;
	case AppendixType::Wings:
		BuildWings(g, rg, {.style = ap.variant, .size = ap.size, .length = ap.length, .spread = ap.spread, .flaps = ap.physics, .deployable = ap.deployable, .pairs = ap.count, .offset = ap.offset, .rotation = ap.rotation}, main, accent, guides);
		break;
	default: return false;
	}
	g.solids.resize(solids);
	AddOrnaments(g, a, ap.ornaments, guides);
	return true;
}

} // namespace voxelia::avatar::build
