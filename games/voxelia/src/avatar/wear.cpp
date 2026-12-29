// Vêtements, armures et accessoires profilés : chaque pièce part de la section du corps (`PartRing`).
//
// Les pièces du catalogue d'origine ne passent ici que dans le style sculpté ; les plus récentes n'ont
// pas d'autre dessin et servent aussi aux styles anguleux.
#include <algorithm>
#include <cmath>

#include <sdl3/render/canvas.hpp>

#include "sculpt.hpp"

namespace voxelia::avatar::build {

namespace {

constexpr std::array kArms{AvatarPart::ArmRight, AvatarPart::ArmLeft};
constexpr std::array kLegs{AvatarPart::LegRight, AvatarPart::LegLeft};

/// Point du buste à `x`, `y`, écarté de `extra` ; `side` : −1 devant, +1 dans le dos.
FVector3 TorsoAt(const RigGeom &rg, float x, float y, float extra, float side = -1.f) {
	const Ring r = PartRing(rg, AvatarPart::Body, std::clamp(y, 0.f, rg.bodyTop * 0.93f));
	const float hx = r.hx + extra, hz = r.hz + extra, k = std::min(std::fabs(x) / hx, 0.97f);
	return {x, y, r.cz + side * hz * std::pow(1.f - std::pow(k, r.e), 1.f / r.e)};
}
FVector3 TorsoOut(const RigGeom &rg, float x, float y, float side = -1.f) {
	const FVector3 a = TorsoAt(rg, x - 0.01f, y, 0.02f, side), b = TorsoAt(rg, x + 0.01f, y, 0.02f, side), c = TorsoAt(rg, x, y - 0.01f, 0.02f, side), d = TorsoAt(rg, x, y + 0.01f, 0.02f, side);
	return (b - a).Cross(d - c).Normalized() * -side * -1.f;
}

struct Tailor {
	Geom &g;
	const Appearance &a;
	const RigGeom &rg;
	Paint main, accent, dark;
	float margin, sway, phase;
	float by, hh, hs, sw, td;

	[[nodiscard]] bool Fine() const { return g.lod == 0; }
	void Torso(float y0, float y1, float extra, const Paint &p) const { AddShell(g, rg, AvatarPart::Body, y0, y1, extra, p); }
	void Sleeves(float y0, float y1, float extra, const Paint &p) const {
		for (const AvatarPart arm : kArms)
			AddShell(g, rg, arm, y0, y1, extra, p);
	}
	void Legs(float y0, float y1, float extra, const Paint &p) const {
		for (const AvatarPart leg : kLegs)
			AddShell(g, rg, leg, y0, y1, extra, p);
	}
	/// Bras : 0 à l'épaule, 1 au bout des doigts.
	[[nodiscard]] float Arm(float t) const { return rg.armTop + (rg.armBottom - rg.armTop) * t; }
	[[nodiscard]] float Leg(float t) const { return rg.legBottom * t; }
	/// Ourlet : bande étroite en saillie.
	void Hem(AvatarPart part, float y, float height, float extra, const Paint &p) const { AddShell(g, rg, part, y - height * 0.5f, y + height * 0.5f, extra, p); }

	/// Bande sur le buste passant par des points (x, hauteur relative), devant ou derrière.
	void Strap(const std::vector<std::array<float, 2>> &path, float width, float extra, const Paint &p, float side = -1.f, float thick = 0.008f) const {
		std::vector<FVector3> pts, outs;
		for (size_t i = 0; i + 1 < path.size(); ++i)
			for (int k = 0; k < 4; ++k) {
				const float t = float(k) / 4.f, x = (path[i][0] + (path[i + 1][0] - path[i][0]) * t) * 0.25f * sw, y = (path[i][1] + (path[i + 1][1] - path[i][1]) * t) * by;
				pts.push_back(TorsoAt(rg, x, y, extra, side)), outs.push_back(TorsoOut(rg, x, y, side));
			}
		const float x = path.back()[0] * 0.25f * sw, y = path.back()[1] * by;
		pts.push_back(TorsoAt(rg, x, y, extra, side)), outs.push_back(TorsoOut(rg, x, y, side));
		AddStrand(g, AvatarPart::Body, pts, outs, {width}, thick, p, 0.f, 0.f, 4.f);
	}
	void Button(float x, float y, float extra, float r, const Paint &p) const {
		if (!Fine())
			return;
		const FVector3 at = TorsoAt(rg, x * 0.25f * sw, y * by, extra);
		AddEllipsoid(g, AvatarPart::Body, at, {r, r, r * 0.55f}, p, 8, 4);
	}
	/// Pan de tissu sous la taille, plissé et balancé.
	void Skirt(float top, float bottom, float flare, float extra, float folds, const Paint &p, float swing, int count = 8) const {
		const Ring waist = PartRing(rg, AvatarPart::Body, std::max(top, 0.f));
		std::vector<Ring> rings;
		const int rows = g.lod == 0 ? 6 : 4;
		for (int i = 0; i < rows; ++i) {
			const float t = 1.f - float(i) / float(rows - 1), k = 1.f + flare * std::pow(t, 0.75f);
			rings.push_back({bottom + (top - bottom) * (1.f - t), (waist.hx + extra) * k, (waist.hz + extra) * (1.f + flare * 1.25f * std::pow(t, 0.75f)), 0.f, waist.cz, 2.5f});
		}
		LoftStyle st;
		st.sides = g.lod == 0 ? 22 : 0;
		st.folds = folds, st.foldCount = count, st.sway = swing, st.phase = phase;
		AddLoft(g, AvatarPart::Body, rings, p, st);
	}
	/// Rouleau de tissu ou de fourrure autour du cou.
	void Roll(float y, float hx, float hz, float thick, const Paint &p, float cz = 0.f, float tilt = 0.f) const {
		const size_t first = g.quads.size();
		const int sides = g.lod == 0 ? 18 : 10;
		constexpr int kSection = 6;
		std::vector<FVector3> pts;
		for (int k = 0; k <= kSection; ++k)
			for (int i = 0; i < sides; ++i) {
				const float an = 2.f * kPi * float(i) / float(sides), b = -2.f * kPi * float(k) / float(kSection), r = -std::cos(b) * thick * (1.f + 0.10f * std::sin(an * 5.f + phase));
				pts.push_back({std::sin(an) * (hx + r), std::sin(b) * thick * 1.15f, std::cos(an) * (hz + r)});
			}
		GridStyle st;
		st.flat = !g.soft;
		AddGrid(g, AvatarPart::Body, kSection + 1, sides, pts, p, st);
		TransformFrom(g, first, {tilt, 0.f, 0.f}, {0.f, y, cz});
	}
	/// Touffes de fourrure le long d'une ellipse horizontale.
	void Fur(BoneId bone, FVector3 c, float hx, float hz, float size, int count, const Paint &p) const {
		count = Fine() ? count : count * 2 / 3;
		for (int i = 0; i < count; ++i) {
			const float an = 2.f * kPi * float(i) / float(count), r = size * (1.f + 0.18f * std::sin(float(i * 5)));
			AddEllipsoid(g, bone, c + FVector3{std::sin(an) * hx, 0.10f * size * std::cos(float(i * 3)), std::cos(an) * hz}, {r, r * 0.85f, r}, Tinted(p, i % 2 ? 0.94f : 1.05f), Fine() ? 8 : 6, 4);
		}
	}
	/// Pan libre : cape, bannière, pan d'écharpe. `wide` et `drop` en blocs, `wrap` : retour sur les épaules.
	void Cloth(float top, float drop, float wideTop, float wideBottom, float z, float wrap, const Paint &p, float swing, float trimPart, const Paint &trim) const {
		const int cols = g.lod == 0 ? 15 : 7, rows = g.lod == 0 ? 9 : 5;
		std::vector<FVector3> pts;
		for (int r = 0; r < rows; ++r) {
			const float t = 1.f - float(r) / float(rows - 1); // 1 en bas
			for (int c = 0; c < cols; ++c) {
				const float u = 1.f - float(c) / float(cols - 1) * 2.f; // de +X… vu de dos
				const float half = wideTop + (wideBottom - wideTop) * std::pow(t, 0.8f), fold = std::cos(u * 9.f + phase) * 0.026f * std::min(1.f, t * 1.6f);
				const float round = wrap * u * u * (1.f - 0.65f * t);
				pts.push_back({-u * half, top - drop * t - 0.05f * u * u * (1.f - t), z + fold + 0.05f * t - round});
			}
		}
		const auto part = [&](int from, int to, const Paint &paint) {
			std::vector<FVector3> some(pts.begin() + long(from * cols), pts.begin() + long(to * cols));
			for (int r = 0; r < to - from; ++r) // colonnes de +Z vers +X : vues de l'extérieur, de −X vers +X
				std::reverse(some.begin() + long(r * cols), some.begin() + long((r + 1) * cols));
			std::ranges::reverse(some);
			std::vector<FVector3> up;
			for (int r = to - from - 1; r >= 0; --r)
				up.insert(up.end(), some.begin() + long(r * cols), some.begin() + long((r + 1) * cols));
			GridStyle st;
			st.closed = false, st.twoSided = true, st.thickness = 0.014f, st.sway = swing, st.phase = phase, st.flat = !g.soft;
			AddGrid(g, AvatarPart::Body, to - from, cols, up, paint, st);
		};
		// La chaîne porte sur toute la hauteur, pas sur la seule bordure.
		if (swing > 0.f)
			(void)SoftChain(g, AvatarPart::Body, {0, top, z}, {0, top - drop, z + 0.05f}, phase);
		const int split = trimPart > 0.f ? 1 : 0;
		part(split, rows, p);
		if (split)
			part(0, 2, trim);
	}
	/// Bord de chapeau : largeur selon l'angle.
	void Brim(float y, const std::function<float(float)> &wide, const std::function<float(float)> &rise, const Paint &p, float from = 0.f, float to = 2.f * kPi, float thick = 0.012f) const {
		const bool full = to - from > 2.f * kPi - 0.01f;
		const int cols = g.lod == 0 ? 26 : 12;
		std::vector<FVector3> pts;
		for (int row = 0; row < 6; ++row)
			for (int c = 0; c < cols; ++c) {
				const float an = full ? from + 2.f * kPi * float(c) / float(cols) : from + (to - from) * float(c) / float(cols - 1);
				const float out = row == 0 || row == 5 ? 0.f : row == 1 || row == 4 ? 0.55f : 1.f, w = std::max(wide(an), 0.f);
				const FVector3 in = HeadPoint(rg, an, y, 0.012f), dir = FVector3{std::sin(an), 0, std::cos(an)};
				pts.push_back(in + dir * (w * out) + FVector3{0, rise(an) * out * out + (row < 3 ? -thick : thick), 0});
			}
		GridStyle st;
		st.closed = full, st.flat = !g.soft;
		AddGrid(g, AvatarPart::Head, 6, cols, pts, p, st);
	}
	/// Calotte de chapeau : du bandeau au sommet, anneaux relatifs à la tête.
	void Crown(const std::vector<std::array<float, 3>> &rows, const Paint &p, float cz = 0.f) const { // hauteur (× tête), élargissement, avancée
		const Ring head = PartRing(rg, AvatarPart::Head, hh * 0.76f);
		std::vector<Ring> rings;
		for (const auto &r : rows)
			rings.push_back({hh * r[0], head.hx * r[1], head.hz * r[1], 0.f, cz + r[2] * hs, 2.5f});
		AddLoft(g, AvatarPart::Head, rings, p);
	}
	void Dome(float low, float thick, const Paint &p) const {
		HeadPatch hp;
		hp.low = [y = hh * low](float) { return y; }, hp.thick = thick, hp.rim = true;
		AddHeadPatch(g, rg, hp, p);
	}
	void Band(float low, float high, float thick, const Paint &p) const { AddHeadBand(g, rg, hh * low, hh * high, thick, p); }
	/// Plaque de masque : hauteurs relatives selon l'écart au milieu du visage (0…1).
	void MaskPlate(float wide, const std::function<float(float)> &low, const std::function<float(float)> &high, float thick, const Paint &p, int cols = 15, int rows = 7) const {
		HeadPatch hp;
		hp.from = kPi - wide, hp.to = kPi + wide, hp.cols = cols, hp.rows = rows, hp.thick = thick, hp.rim = true;
		hp.low = [=, h = hh](float an) { return h * low(std::fabs(an - kPi) / wide); };
		hp.high = [=, h = hh](float an) { return h * high(std::fabs(an - kPi) / wide); };
		AddHeadPatch(g, rg, hp, p);
	}
	/// Boucle rectangulaire ou ronde posée devant.
	void Buckle(FVector3 at, float w, float h, const Paint &p, BoneId bone = AvatarPart::Body) const {
		for (int s = -1; s <= 1; s += 2) {
			AddBoxC(g, bone, at.x + float(s) * w - 0.006f, at.y - h - 0.006f, at.z - 0.008f, at.x + float(s) * w + 0.006f, at.y + h + 0.006f, at.z + 0.006f, p);
			AddBoxC(g, bone, at.x - w, at.y + float(s) * h - 0.006f, at.z - 0.008f, at.x + w, at.y + float(s) * h + 0.006f, at.z + 0.006f, p);
		}
	}
	void Pouch(FVector3 c, FVector3 h, float turn, const Paint &body, const Paint &flap, const Paint &metal) const {
		const size_t first = g.quads.size(), solids = g.solids.size();
		AddBoxC(g, AvatarPart::Body, -h.x, -h.y, -h.z, h.x, h.y * 0.7f, h.z, body);
		AddBoxC(g, AvatarPart::Body, -h.x * 1.08f, h.y * 0.15f, -h.z * 1.12f, h.x * 1.08f, h.y, h.z * 1.02f, flap);
		if (Fine())
			AddEllipsoid(g, AvatarPart::Body, {0, h.y * 0.2f, -h.z * 1.12f}, {0.010f, 0.010f, 0.006f}, metal, 6, 4);
		TransformFrom(g, first, {0.f, turn, 0.f}, c);
		g.solids.resize(solids);
	}
	/// Épaulière : lames de métal superposées, portées par le bras.
	void Pauldrons(int lames, float size, const Paint &plate, const Paint &trim, bool leftOnly = false) const {
		for (const AvatarPart arm : kArms) {
			if (leftOnly && arm == AvatarPart::ArmRight)
				continue;
			const float fs = arm == AvatarPart::ArmRight ? 1.f : -1.f, h = rg.armHalf;
			for (int k = lames - 1; k >= 0; --k) {
				const float r = h * (1.10f + 0.06f * float(k)) * size + margin, y = rg.armTop - 0.035f - 0.062f * float(k);
				const size_t first = g.quads.size();
				AddEllipsoid(g, arm, {0, 0, 0}, {r * 1.06f, r * 0.72f, r * 1.12f}, k % 2 ? Tinted(plate, 0.92f) : plate, 14, 4, -0.06f, 1.f);
				AddHoop(g, arm, {0, -0.03f * r, 0}, r * 1.07f, 0.010f, trim, {}, 16);
				TransformFrom(g, first, {0.f, 0.f, fs * -0.22f}, {fs * 0.02f, y, 0.f});
			}
		}
	}
	void Tails(FVector3 root, float length, float width, float spread, const Paint &p, float z, float swing) const {
		for (int s = -1; s <= 1; s += 2) {
			std::vector<FVector3> pts;
			for (int i = 0; i < 5; ++i) {
				const float t = float(i) / 4.f;
				pts.push_back(root + FVector3{float(s) * spread * std::sqrt(t), -length * t * (s > 0 ? 1.f : 0.82f), z * t});
			}
			AddStrand(g, AvatarPart::Body, pts, {{0, 0, root.z > 0.f ? 1.f : -1.f}}, {width * 0.6f, width, width * 1.1f, width * 1.15f, width * 1.1f}, 0.010f, p, swing, phase + float(s));
		}
	}
	[[nodiscard]] Paint Metal() const { return MakePaint(a, "metal", "secondary"); }
	[[nodiscard]] Paint Leather() const { return MakePaint(a, "leather", "secondary"); }
	[[nodiscard]] Paint Lit(float e = 1.8f) const { return Glow(a, e); }
	[[nodiscard]] Paint FurPaint(sdl3::Color c) const {
		Paint p = Solid(c, MaterialType::Fabric, PatternType::Fur, Shade(c, 0.78f), 0.9f);
		return p;
	}
};

// ── Tête ─────────────────────────────────────────────────────────────────────

bool WearHead(const Tailor &t, const std::string &shape) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const BoneId head = AvatarPart::Head;
	const float hh = t.hh, hs = t.hs, m = t.margin;
	const auto flat = [](float v) { return [v](float) { return v; }; };
	if (shape == "cap") {
		t.Dome(0.72f, 0.045f * hs, t.main);
		t.Brim(hh * 0.735f, [&](float an) { const float d = std::fabs(an - kPi) / 1.05f; return 0.17f * hs * std::sqrt(std::max(0.f, 1.f - d * d)); }, flat(-0.025f), t.accent, kPi - 1.05f, kPi + 1.05f);
		AddEllipsoid(g, head, {0, hh + 0.045f * hs, 0}, {0.018f * hs, 0.010f * hs, 0.018f * hs}, t.accent, 8, 4);
		t.Band(0.715f, 0.765f, 0.050f * hs, t.dark);
	} else if (shape == "beanie") {
		t.Dome(0.66f, 0.052f * hs, t.main);
		t.Band(0.62f, 0.76f, 0.070f * hs, t.accent);
		if (t.Fine())
			for (int k = 0; k < 24; ++k) { // côtes du revers
				const float an = 2.f * kPi * float(k) / 24.f;
				AddStrand(g, head, {HeadPoint(rg, an, hh * 0.63f, 0.072f * hs), HeadPoint(rg, an, hh * 0.75f, 0.072f * hs)}, {HeadOut(rg, an, hh * 0.7f)}, {0.011f * hs}, 0.007f * hs, Tinted(t.accent, 0.93f));
			}
		t.Fur(head, {0, hh + 0.085f * hs, 0}, 0.030f * hs, 0.030f * hs, 0.036f * hs, 6, Tinted(t.accent, 1.05f));
	} else if (shape == "straw" || shape == "explorer") {
		const bool straw = shape == "straw";
		const Paint base = straw ? t.accent : t.main;
		t.Brim(hh * 0.77f, flat((straw ? 0.25f : 0.17f) * hs), [&](float an) { return (straw ? -0.02f + 0.015f * std::sin(an * 3.f) : 0.045f * std::fabs(std::sin(an)) - 0.02f) * hs; }, base);
		t.Crown({{0.765f, 1.13f, 0.f}, {0.90f, 1.10f, 0.f}, {1.08f, 1.00f, 0.f}, {1.17f, straw ? 0.82f : 0.86f, 0.f}, {straw ? 1.20f : 1.15f, 0.40f, 0.f}}, base);
		t.Crown({{0.788f, 1.17f, 0.f}, {0.805f, 1.18f, 0.f}, {0.90f, 1.15f, 0.f}, {0.92f, 1.13f, 0.f}}, straw ? t.dark : t.accent);
		if (!straw) { // plume piquée dans le ruban
			const FVector3 at = HeadPoint(rg, kPi * 0.5f, hh * 0.86f, 0.045f * hs);
			AddStrand(g, head, {at, at + FVector3{0.03f, 0.12f, 0.05f} * hs, at + FVector3{0.05f, 0.24f, 0.13f} * hs}, {{1, 0, 0}}, {0.006f * hs, 0.032f * hs, 0.002f}, 0.006f * hs, Solid(sdl3::Rgba(222, 214, 196), MaterialType::Fabric, PatternType::Feathers, sdl3::Rgba(120, 96, 72)));
		}
	} else if (shape == "feather_hat") { // feutre de mousquetaire : bord relevé d'un côté, grande plume
		t.Brim(hh * 0.77f, [&](float an) { return (0.235f - 0.05f * std::sin(an)) * hs; }, [&](float an) { return (0.02f * std::cos(an * 2.f) + 0.15f * std::pow(std::max(0.f, std::sin(an)), 2.f)) * hs; }, t.main);
		t.Crown({{0.765f, 1.13f, 0.f}, {0.92f, 1.08f, 0.f}, {1.10f, 0.98f, 0.f}, {1.18f, 0.78f, 0.f}, {1.17f, 0.34f, 0.f}}, t.main);
		t.Crown({{0.788f, 1.17f, 0.f}, {0.805f, 1.18f, 0.f}, {0.88f, 1.15f, 0.f}, {0.90f, 1.12f, 0.f}}, t.dark);
		const FVector3 at = HeadPoint(rg, kPi * 0.62f, hh * 0.88f, 0.05f * hs);
		const Paint quill = t.accent;
		for (int k = 0; k < (t.Fine() ? 3 : 1); ++k) {
			const float w = 1.f - 0.18f * float(k);
			AddStrand(g, head, {at, at + FVector3{0.05f, 0.13f * w, 0.05f} * hs, at + FVector3{0.07f, 0.21f * w, 0.17f} * hs, at + FVector3{0.05f + 0.02f * float(k), 0.20f * w, 0.32f} * hs, at + FVector3{0.03f + 0.03f * float(k), 0.10f * w, 0.43f} * hs},
					  {{1.f, 0.4f, 0.f}}, {0.008f * hs, 0.045f * hs * w, 0.062f * hs * w, 0.050f * hs * w, 0.004f}, 0.012f * hs, Tinted(quill, 1.f - 0.09f * float(k)), 0.03f, t.phase);
		}
		AddEllipsoid(g, head, at, {0.022f * hs, 0.022f * hs, 0.022f * hs}, t.Metal(), 8, 5);
	} else if (shape == "tricorn") {
		t.Brim(hh * 0.77f, [&](float an) { return (0.20f + 0.035f * std::cos(3.f * (an - kPi))) * hs; }, [&](float an) { return (0.12f - 0.10f * std::cos(3.f * (an - kPi))) * hs; }, t.main);
		t.Crown({{0.765f, 1.13f, 0.f}, {0.95f, 1.08f, 0.f}, {1.10f, 0.92f, 0.f}, {1.16f, 0.55f, 0.f}, {1.17f, 0.2f, 0.f}}, t.main);
		std::vector<FVector3> edge, outs; // galon doré sur le bord
		for (int i = 0; i <= 30; ++i) {
			const float an = 2.f * kPi * float(i) / 30.f, w = (0.205f + 0.035f * std::cos(3.f * (an - kPi))) * hs;
			edge.push_back(HeadPoint(rg, an, hh * 0.77f, 0.012f) + FVector3{std::sin(an), 0, std::cos(an)} * w + FVector3{0, (0.12f - 0.10f * std::cos(3.f * (an - kPi))) * hs, 0});
			outs.push_back({std::sin(an), 0.3f, std::cos(an)});
		}
		AddStrand(g, head, edge, outs, {0.013f * hs}, 0.013f * hs, t.accent);
	} else if (shape == "fur_hat") { // chapka : rabats sur les oreilles
		t.Dome(0.70f, 0.055f * hs, t.main);
		const Paint fur = t.FurPaint(t.accent.color);
		t.Fur(head, {0, hh * 0.76f, 0}, PartRing(rg, AvatarPart::Head, hh * 0.76f).hx + 0.045f * hs, PartRing(rg, AvatarPart::Head, hh * 0.76f).hz + 0.045f * hs, 0.052f * hs, 16, fur);
		for (int s = -1; s <= 1; s += 2) {
			std::vector<FVector3> pts, outs;
			for (int i = 0; i < 4; ++i) {
				const float y = hh * (0.76f - 0.20f * float(i));
				pts.push_back(HeadPoint(rg, kPi - float(s) * 1.75f, y, 0.040f * hs)), outs.push_back({float(s), 0, 0});
			}
			AddStrand(g, head, pts, outs, {0.095f * hs, 0.10f * hs, 0.085f * hs, 0.05f * hs}, 0.034f * hs, fur);
		}
	} else if (shape == "tophat") {
		t.Brim(hh * 0.80f, flat(0.13f * hs), [&](float an) { return 0.05f * std::fabs(std::sin(an)) * hs; }, t.dark);
		t.Crown({{0.78f, 1.12f, 0.f}, {1.00f, 1.05f, 0.f}, {1.40f, 1.06f, 0.f}, {1.68f, 1.16f, 0.f}, {1.71f, 1.12f, 0.f}}, t.main);
		t.Crown({{0.80f, 1.15f, 0.f}, {0.82f, 1.16f, 0.f}, {0.94f, 1.12f, 0.f}, {0.96f, 1.09f, 0.f}}, t.accent);
	} else if (shape == "wizard") { // cône affaissé vers l'arrière
		t.Brim(hh * 0.78f, flat(0.24f * hs), [&](float an) { return (0.035f * std::sin(an * 3.f + 0.6f) - 0.035f) * hs; }, t.main);
		t.Crown({{0.76f, 1.15f, 0.f}, {0.92f, 1.10f, 0.f}, {1.14f, 0.92f, 0.01f}, {1.40f, 0.70f, 0.04f}, {1.62f, 0.50f, 0.10f}, {1.78f, 0.33f, 0.19f}, {1.80f, 0.19f, 0.29f}, {1.72f, 0.04f, 0.37f}}, t.main);
		t.Crown({{0.79f, 1.18f, 0.f}, {0.81f, 1.19f, 0.f}, {0.93f, 1.15f, 0.f}, {0.95f, 1.11f, 0.f}}, t.accent);
		t.Buckle({0, hh * 0.87f, -PartRing(rg, AvatarPart::Head, hh * 0.76f).hz * 1.17f}, 0.032f * hs, 0.026f * hs, t.Metal(), head);
	} else if (shape == "crown") {
		t.Band(0.76f, 0.88f, 0.034f * hs, t.main);
		t.Band(0.75f, 0.775f, 0.042f * hs, Tinted(t.main, 1.1f));
		for (int k = 0; k < 10; ++k) {
			const float an = kPi + 2.f * kPi * float(k) / 10.f, tall = (k % 2 ? 0.10f : 0.16f) * hs;
			const FVector3 at = HeadPoint(rg, an, hh * 0.87f, 0.030f * hs), out{std::sin(an), 0, std::cos(an)};
			AddStrand(g, head, {at, at + FVector3{0, tall * 0.5f, 0} + out * (0.008f * hs), at + FVector3{0, tall, 0} + out * (0.022f * hs)}, {out}, {0.050f * hs, 0.034f * hs, 0.006f * hs}, 0.010f * hs, t.main);
			AddEllipsoid(g, head, at + FVector3{0, tall, 0} + out * (0.022f * hs), FVector3(0.013f * hs), t.main, 8, 4);
			if (k % 2 == 0)
				AddEllipsoid(g, head, HeadPoint(rg, an, hh * 0.82f, 0.040f * hs), {0.020f * hs, 0.024f * hs, 0.020f * hs}, t.accent, 8, 5);
		}
	} else if (shape == "leaf_crown" || shape == "flower_crown") {
		const bool flowers = shape == "flower_crown";
		const Paint leaf = flowers ? Solid(sdl3::Rgba(74, 118, 62), MaterialType::Fabric) : t.main;
		const int n = t.Fine() ? 18 : 9;
		for (int k = 0; k < n; ++k) {
			const float an = 2.f * kPi * float(k) / float(n), lean = k % 2 ? 0.035f : -0.02f;
			const FVector3 at = HeadPoint(rg, an, hh * 0.80f, 0.026f * hs), out{std::sin(an), 0.25f, std::cos(an)}, along{std::cos(an), 0, -std::sin(an)};
			AddStrand(g, head, {at, at + along * (0.05f * hs) + FVector3{0, 0.02f + lean, 0} * hs + out * (0.012f * hs), at + along * (0.11f * hs) + FVector3{0, 0.03f + lean * 2.f, 0} * hs + out * (0.030f * hs)}, {out}, {0.010f * hs, 0.028f * hs, 0.002f}, 0.006f * hs, Tinted(leaf, k % 3 ? 1.f : 0.82f));
			if (flowers && k % 3 == 0) {
				const Paint petal = k % 2 ? t.main : t.accent;
				const FVector3 c = at + out.Normalized() * (0.022f * hs);
				for (int q = 0; q < 5; ++q) {
					const float b = 2.f * kPi * float(q) / 5.f;
					AddEllipsoid(g, head, c + along * (std::cos(b) * 0.024f * hs) + FVector3{0, std::sin(b) * 0.024f * hs, 0}, FVector3(0.017f * hs), petal, 6, 4);
				}
				AddEllipsoid(g, head, c + out.Normalized() * (0.010f * hs), FVector3(0.012f * hs), Solid(sdl3::Rgba(240, 200, 84)), 6, 4);
			}
		}
	} else if (shape == "bandana_head") {
		HeadPatch hp;
		hp.low = [&](float an) { return hh * (0.76f - 0.30f * (0.5f + 0.5f * std::cos(an))); }, hp.thick = 0.036f * hs, hp.rim = true, hp.cols = 22;
		AddHeadPatch(g, rg, hp, t.main);
		hp.high = [&](float an) { return hh * (0.80f - 0.30f * (0.5f + 0.5f * std::cos(an))); }, hp.low = [&](float an) { return hh * (0.73f - 0.30f * (0.5f + 0.5f * std::cos(an))); }, hp.thick = 0.044f * hs, hp.rows = 3;
		AddHeadPatch(g, rg, hp, t.accent);
		const FVector3 knot = HeadPoint(rg, 0.f, hh * 0.46f, 0.055f * hs);
		AddEllipsoid(g, head, knot, {0.034f * hs, 0.026f * hs, 0.022f * hs}, t.accent, 8, 5);
		for (int s = -1; s <= 1; s += 2)
			AddStrand(g, head, {knot, knot + FVector3{float(s) * 0.05f, -0.06f, 0.05f} * hs, knot + FVector3{float(s) * 0.07f, -0.17f, 0.06f} * hs}, {{0, 0.2f, 1}}, {0.014f * hs, 0.034f * hs, 0.026f * hs}, 0.008f * hs, t.main, 0.05f, 4.f);
	} else if (shape == "chef") {
		t.Band(0.76f, 0.96f, 0.045f * hs, t.main);
		t.Crown({{0.94f, 1.12f, 0.f}, {1.08f, 1.34f, 0.f}, {1.26f, 1.44f, 0.f}, {1.42f, 1.28f, 0.f}, {1.50f, 0.86f, 0.f}, {1.51f, 0.30f, 0.f}}, t.main);
	} else if (shape == "helmet" || shape == "visor_helmet" || shape == "horned_helmet") {
		const bool cyber = shape == "visor_helmet", viking = shape == "horned_helmet";
		const float ex = std::max(m, 0.045f) * hs;
		t.Dome(viking ? 0.60f : 0.02f, ex, t.main);
		if (viking) {
			t.Band(0.58f, 0.70f, ex + 0.014f, t.accent);
			for (int k = 0; k < 2; ++k) { // nervures croisées
				std::vector<FVector3> pts, outs;
				for (int i = 0; i <= 10; ++i) {
					const float an = (float(i) / 10.f - 0.5f) * kPi * 0.92f, y = hh * (0.62f + 0.44f * std::cos(an)), r = std::sin(an);
					const Ring w = PartRing(rg, AvatarPart::Head, hh * 0.66f);
					pts.push_back(k ? FVector3{0, y, r * (w.hz + ex + 0.004f)} : FVector3{r * (w.hx + ex + 0.004f), y, 0}), outs.push_back(k ? FVector3{0, std::cos(an), std::sin(an)} : FVector3{std::sin(an), std::cos(an), 0});
				}
				AddStrand(g, head, pts, outs, {0.022f * hs}, 0.012f * hs, t.accent);
			}
			for (int s = -1; s <= 1; s += 2) {
				const FVector3 at = HeadPoint(rg, kPi * 0.5f * float(s), hh * 0.78f, ex);
				const float fs = float(s);
				AddFrustum(g, head, at - FVector3{fs * 0.03f, 0, 0}, at + FVector3{fs * 0.03f, 0.006f, 0}, 0.052f * hs, 0.046f * hs, 10, t.accent);
				AddStrand(g, head, {at, at + FVector3{fs * 0.09f, 0.03f, 0} * hs, at + FVector3{fs * 0.155f, 0.12f, -0.01f} * hs, at + FVector3{fs * 0.150f, 0.24f, -0.04f} * hs}, {{0, 0, -1}}, {0.044f * hs, 0.038f * hs, 0.026f * hs, 0.003f}, 0.040f * hs, Solid(sdl3::Rgba(222, 208, 178), MaterialType::Plastic), 0.f, 0.f, 2.f);
			}
			AddStrand(g, head, {HeadPoint(rg, kPi, hh * 0.64f, ex + 0.008f), HeadPoint(rg, kPi, hh * 0.44f, ex)}, {{0, 0, -1}}, {0.026f * hs, 0.016f * hs}, 0.012f * hs, t.accent); // nasal
			return true;
		}
		const Paint slot = cyber ? Solid(PaletteAt(t.a, "glow").color, MaterialType::Emissive, PatternType::None, {}, 0.25f, 1.8f) : Solid(sdl3::Rgba(16, 18, 24));
		if (cyber) {
			t.MaskPlate(1.05f, [](float d) { return 0.42f + 0.05f * d * d; }, [](float d) { return 0.72f - 0.07f * d * d; }, ex + 0.012f, slot, 15, 5);
			t.MaskPlate(0.52f, [](float d) { return 0.10f + 0.04f * d; }, [](float d) { return 0.30f - 0.04f * d; }, ex + 0.014f, t.accent, 9, 4);
			for (int s = -1; s <= 1; s += 2) {
				const float x = PartRing(rg, AvatarPart::Head, hh * 0.55f).hx + ex;
				AddFrustum(g, head, {float(s) * (x - 0.02f), hh * 0.54f, 0.01f}, {float(s) * (x + 0.026f), hh * 0.54f, 0.01f}, 0.072f * hs, 0.056f * hs, 14, t.dark);
				AddFrustum(g, head, {float(s) * (x + 0.02f), hh * 0.54f, 0.01f}, {float(s) * (x + 0.032f), hh * 0.54f, 0.01f}, 0.030f * hs, 0.026f * hs, 12, slot);
			}
		} else { // heaume : visière à fente, arête et plumet
			t.MaskPlate(1.12f, [](float d) { return 0.08f + 0.10f * d * d; }, [](float d) { return 0.50f + 0.03f * d; }, ex + 0.016f, Tinted(t.main, 1.05f), 15, 5);
			t.MaskPlate(1.02f, [](float d) { return 0.53f + 0.02f * d; }, [](float d) { return 0.60f - 0.01f * d; }, ex + 0.006f, slot, 13, 3);
			t.MaskPlate(1.12f, [](float d) { return 0.61f + 0.01f * d; }, [](float d) { return 0.74f - 0.03f * d; }, ex + 0.016f, Tinted(t.main, 1.05f), 15, 3);
			if (t.Fine())
				for (int k = -3; k <= 3; ++k)
					if (k)
						AddEllipsoid(g, head, HeadPoint(rg, kPi + float(k) * 0.17f, hh * 0.26f, ex + 0.017f), {0.008f * hs, 0.016f * hs, 0.004f * hs}, slot, 6, 4);
			std::vector<FVector3> pts, outs;
			for (int i = 0; i <= 8; ++i) {
				const float an = -1.2f + 2.5f * float(i) / 8.f, rz = PartRing(rg, AvatarPart::Head, hh * 0.66f).hz + ex;
				pts.push_back({0, hh * (0.60f + 0.44f * std::cos(an)) + ex * std::cos(an), std::sin(an) * rz}), outs.push_back({0, std::cos(an), std::sin(an)});
			}
			AddStrand(g, head, pts, outs, {0.014f * hs}, 0.022f * hs, t.accent);
			for (int k = 0; k < (t.Fine() ? 3 : 1); ++k)
				AddStrand(g, head, {{0, hh + ex, 0.02f}, {0, hh + ex + 0.13f * hs, 0.05f * hs}, {0.f, hh + ex + (0.17f - 0.05f * float(k)) * hs, 0.18f * hs}, {0, hh + ex - (0.08f + 0.04f * float(k)) * hs, 0.30f * hs}}, {{0, 1, -0.6f}}, {0.014f * hs, 0.040f * hs, 0.048f * hs, 0.004f}, 0.026f * hs, Tinted(t.accent, 1.f - 0.1f * float(k)), 0.04f, t.phase);
		}
		t.Band(0.f, 0.06f, ex + 0.014f, t.accent);
	} else if (shape == "hood") {
		const float ex = std::max(m, 0.05f) * hs;
		HeadPatch hp; // ouverture en ogive autour du visage
		hp.low = [=](float an) { const float d = std::fabs(std::remainder(an - kPi, 2.f * kPi)); return hh * (d > 1.18f ? -0.02f : 0.84f - 0.86f * std::pow(std::clamp((d - 0.30f) / 0.88f, 0.f, 1.f), 1.6f)); };
		hp.extra = [=](float an, float v) { const float d = std::fabs(std::remainder(an - kPi, 2.f * kPi)); return ex * (1.f + 0.7f * std::exp(-d * 2.2f) * (1.f - v * 0.5f)); };
		hp.cols = 28, hp.rows = 7, hp.rim = true;
		AddHeadPatch(g, rg, hp, t.main);
		AddStrand(g, head, {{0, hh * 0.99f, t.hs * 0.06f}, {0, hh * 1.02f, rg.headD + ex * 0.9f}, {0, hh * 0.88f, rg.headD + 0.15f * hs}}, {{0, 1, 0}}, {0.10f * hs, 0.08f * hs, 0.004f}, 0.06f * hs, t.main); // pointe
		std::vector<Ring> cowl{{t.by - 0.15f, 0.31f * t.sw, t.td + 0.075f, 0, 0, 2.4f}, {t.by - 0.09f, 0.32f * t.sw, t.td + 0.080f, 0, 0, 2.4f}, {t.by - 0.02f, 0.26f * t.sw, t.td + 0.065f, 0, 0, 2.3f}, {t.by + 0.06f, 0.17f * t.sw, t.td + 0.045f, 0, 0, 2.2f}, {t.by + 0.09f, 0.15f * t.sw, t.td + 0.03f, 0, 0, 2.2f}};
		AddLoft(g, AvatarPart::Body, cowl, t.dark);
	} else if (shape == "headband") {
		t.Band(0.66f, 0.755f, 0.030f * hs, t.main);
		const FVector3 knot = HeadPoint(rg, 0.35f, hh * 0.70f, 0.045f * hs);
		AddEllipsoid(g, head, knot, FVector3(0.028f * hs), t.main, 8, 5);
		for (int s = -1; s <= 1; s += 2)
			AddStrand(g, head, {knot, knot + FVector3{float(s) * 0.03f, -0.06f, 0.04f} * hs, knot + FVector3{float(s) * 0.05f, -0.22f, 0.05f} * hs}, {{0, 0, 1}}, {0.012f * hs, 0.022f * hs, 0.020f * hs}, 0.006f * hs, t.accent, 0.05f, 4.f);
	} else if (shape == "halo") {
		AddHoop(g, head, {0, hh + 0.20f * hs, 0.02f}, 0.20f * hs, 0.020f * hs, t.Lit(2.f), {0.14f, 0, 0}, 22);
	} else {
		return false;
	}
	return true;
}

// ── Visage ───────────────────────────────────────────────────────────────────

bool WearFace(const Tailor &t, const std::string &shape) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const BoneId head = AvatarPart::Head;
	const float hh = t.hh, hs = t.hs, ey = hh * 0.61f, ox = 0.108f * hs * t.a.face.eyeSpacing;
	const FVector3 facing{kPi * 0.5f, 0, 0}; // un anneau d'axe Y regarde alors devant
	const auto branches = [&](float x, float z, const Paint &p) {
		for (int s = -1; s <= 1; s += 2) {
			const float side = PartRing(rg, AvatarPart::Head, ey).hx + 0.014f * hs;
			AddStrand(g, head, {{float(s) * x, ey + 0.008f, z}, {float(s) * side, ey + 0.010f, z * 0.55f}, {float(s) * side, ey + 0.004f, 0.f}, {float(s) * side * 0.99f, ey - 0.03f * hs, 0.05f * hs}}, {{float(s), 0, -0.3f}}, {0.007f * hs}, 0.005f * hs, p);
		}
	};
	const auto cord = [&](float y, const Paint &p, float width = 0.014f) { t.Band(y / hh - width / hh, y / hh + width / hh, 0.030f * hs, p); };
	if (shape == "glasses" || shape == "sunglasses" || shape == "monocle") {
		const bool sun = shape == "sunglasses", mono = shape == "monocle";
		const float z = FrontOf(rg, ox, ey) - 0.030f * hs, r = 0.062f * hs;
		for (int s = -1; s <= 1; s += 2) {
			if (mono && s < 0)
				continue;
			const float x = float(s) * ox;
			if (sun) {
				FrontPanel(g, head, x - 0.074f * hs, x + 0.074f * hs, ey - 0.046f * hs, ey + 0.044f * hs, z, Solid(sdl3::Rgba(20, 24, 32), MaterialType::Plastic, PatternType::None, {}, 0.15f), 0.012f);
				FrontPanel(g, head, x - 0.080f * hs, x + 0.080f * hs, ey + 0.036f * hs, ey + 0.052f * hs, z - 0.004f, t.main, 0.014f);
			} else {
				AddHoop(g, head, {x, ey, z}, r, 0.0075f * hs, mono ? t.accent : t.main, facing, 18);
				Paint lens = Solid(sdl3::Rgba(196, 226, 240), MaterialType::Glass);
				lens.color.a = 90;
				AddFrustum(g, head, {x, ey, z + 0.002f}, {x, ey, z - 0.003f}, r * 0.95f, r * 0.95f, 14, lens);
			}
		}
		if (mono) {
			AddStrand(g, head, {{ox + r, ey, z}, {ox + r + 0.05f * hs, ey - 0.12f * hs, z + 0.05f * hs}, {ox + r + 0.03f * hs, ey - 0.27f * hs, z + 0.09f * hs}}, {{1, 0, -1}}, {0.004f * hs}, 0.004f * hs, t.accent);
			return true;
		}
		AddStrand(g, head, {{-ox + r * 0.95f, ey + 0.012f * hs, z}, {0, ey + 0.022f * hs, z - 0.006f * hs}, {ox - r * 0.95f, ey + 0.012f * hs, z}}, {{0, 0, -1}}, {0.006f * hs}, 0.006f * hs, t.main);
		branches(ox + r * 1.05f, z, t.main);
	} else if (shape == "goggles") { // relevées sur le front
		const float y = hh * 0.80f, z = FrontOf(rg, ox * 0.8f, y) - 0.050f * hs;
		t.Band(0.755f, 0.835f, 0.048f * hs, t.Leather());
		for (int s = -1; s <= 1; s += 2) {
			const FVector3 c{float(s) * ox * 0.82f, y, z};
			AddFrustum(g, head, c + FVector3{0, 0, 0.035f * hs}, c - FVector3{0, 0, 0.012f * hs}, 0.080f * hs, 0.070f * hs, 14, t.main);
			AddHoop(g, head, c - FVector3{0, 0, 0.012f * hs}, 0.064f * hs, 0.010f * hs, Tinted(t.main, 1.12f), facing, 18);
			AddFrustum(g, head, c - FVector3{0, 0, 0.010f * hs}, c - FVector3{0, 0, 0.018f * hs}, 0.056f * hs, 0.050f * hs, 14, Solid(MixCol(PaletteAt(t.a, "glow").color, sdl3::Rgba(30, 40, 52), 0.45f), MaterialType::Plastic, PatternType::None, {}, 0.1f));
		}
	} else if (shape == "visor") {
		t.MaskPlate(1.25f, [](float d) { return 0.54f + 0.02f * d; }, [](float d) { return 0.69f - 0.02f * d; }, 0.036f * hs, Solid(PaletteAt(t.a, "glow").color, MaterialType::Emissive, PatternType::None, {}, 0.2f, 1.6f), 17, 4);
		t.MaskPlate(1.55f, [](float d) { return 0.685f - 0.02f * d; }, [](float d) { return 0.72f - 0.02f * d; }, 0.044f * hs, t.accent, 17, 3);
	} else if (shape == "respirator") {
		t.MaskPlate(0.70f, [](float d) { return 0.06f + 0.10f * d * d; }, [](float d) { return 0.44f - 0.16f * d * d; }, 0.040f * hs, t.main, 11, 6);
		const float z = FrontOf(rg, 0.f, hh * 0.22f) - 0.04f * hs;
		for (int s = -1; s <= 1; s += 2) { // cartouches
			const FVector3 at{float(s) * 0.095f * hs, hh * 0.20f, z + 0.02f * hs}, out = FVector3{float(s) * 0.8f, -0.25f, -0.6f}.Normalized();
			AddFrustum(g, head, at, at + out * (0.055f * hs), 0.044f * hs, 0.046f * hs, 12, t.accent);
			AddFrustum(g, head, at + out * (0.052f * hs), at + out * (0.062f * hs), 0.034f * hs, 0.030f * hs, 12, t.dark);
		}
		AddFrustum(g, head, {0, hh * 0.24f, z + 0.01f}, {0, hh * 0.24f, z - 0.016f * hs}, 0.034f * hs, 0.028f * hs, 12, t.dark);
		cord(hh * 0.30f, t.Leather());
	} else if (shape == "oni" || shape == "fox_mask") {
		const bool fox = shape == "fox_mask";
		const Paint face = fox ? Solid(sdl3::Rgba(240, 236, 226), MaterialType::Plastic, PatternType::None, {}, 0.4f) : t.main, ink = Solid(sdl3::Rgba(22, 18, 22)), red = fox ? t.main : t.accent;
		t.MaskPlate(1.18f, [fox](float d) { return fox ? 0.10f + 0.34f * d * d : 0.05f + 0.22f * d * d; }, [](float d) { return 0.90f - 0.12f * d * d; }, 0.034f * hs, face, 17, 8);
		const auto on = [&](float x, float y) { return FrontOf(rg, x, y) - 0.036f * hs; };
		const auto stroke = [&](std::vector<std::array<float, 2>> path, float w, const Paint &p) {
			std::vector<FVector3> pts;
			for (const auto &q : path)
				pts.push_back({q[0] * hs, hh * q[1], on(q[0] * hs, hh * q[1]) - 0.003f});
			AddStrand(g, head, pts, {{0, 0, -1}}, {w * 0.5f * hs, w * hs, w * 0.25f * hs}, 0.004f * hs, p);
		};
		for (int s = -1; s <= 1; s += 2) {
			const float fs = float(s);
			stroke({{fs * 0.050f, 0.57f}, {fs * 0.105f, 0.595f}, {fs * 0.165f, 0.66f}}, fox ? 0.014f : 0.020f, ink);
			if (fox) {
				stroke({{fs * 0.060f, 0.70f}, {fs * 0.105f, 0.75f}, {fs * 0.150f, 0.79f}}, 0.013f, red);
				for (int k = 0; k < 2; ++k)
					stroke({{fs * 0.095f, 0.40f - 0.06f * float(k)}, {fs * 0.140f, 0.415f - 0.05f * float(k)}, {fs * 0.185f, 0.45f - 0.04f * float(k)}}, 0.009f, red);
				const float x = fs * rg.headW * 0.62f;
				AddStrand(g, head, {{x, hh * 0.82f, -rg.headD * 0.86f}, {x + fs * 0.012f * hs, hh * 0.98f, -rg.headD * 0.90f}, {x + fs * 0.030f * hs, hh * 1.16f, -rg.headD * 0.86f}}, {{0, 0, -1}}, {0.062f * hs, 0.044f * hs, 0.002f}, 0.016f * hs, face);
				AddStrand(g, head, {{x, hh * 0.86f, -rg.headD * 0.95f}, {x + fs * 0.012f * hs, hh * 0.98f, -rg.headD * 0.975f}, {x + fs * 0.024f * hs, hh * 1.09f, -rg.headD * 0.93f}}, {{0, 0, -1}}, {0.034f * hs, 0.024f * hs, 0.002f}, 0.010f * hs, red);
			} else {
				stroke({{fs * 0.035f, 0.66f}, {fs * 0.105f, 0.70f}, {fs * 0.170f, 0.78f}}, 0.022f, ink);
				const float x = fs * 0.115f * hs;
				AddStrand(g, head, {{x, hh * 0.84f, -rg.headD * 0.92f}, {x + fs * 0.035f * hs, hh * 1.00f, -rg.headD * 1.10f}, {x + fs * 0.030f * hs, hh * 1.20f, -rg.headD * 1.12f}}, {{0, 0, -1}}, {0.032f * hs, 0.024f * hs, 0.002f}, 0.028f * hs, red, 0.f, 0.f, 2.f);
				AddStrand(g, head, {{fs * 0.055f * hs, hh * 0.20f, on(0.055f * hs, hh * 0.2f)}, {fs * 0.060f * hs, hh * 0.30f, on(0.06f * hs, hh * 0.3f) - 0.02f * hs}}, {{0, 0, -1}}, {0.012f * hs, 0.001f}, 0.010f * hs, Solid(sdl3::Rgba(244, 236, 214), MaterialType::Plastic));
			}
		}
		if (fox) {
			const float z = on(0.f, hh * 0.36f);
			AddStrand(g, head, {{0, hh * 0.52f, z + 0.012f * hs}, {0, hh * 0.42f, z - 0.030f * hs}, {0, hh * 0.33f, z - 0.060f * hs}}, {{0, 0.5f, -1}}, {0.034f * hs, 0.038f * hs, 0.022f * hs}, 0.030f * hs, face);
			AddEllipsoid(g, head, {0, hh * 0.345f, z - 0.080f * hs}, {0.017f * hs, 0.013f * hs, 0.012f * hs}, ink, 8, 5);
		} else {
			stroke({{-0.095f, 0.20f}, {0.f, 0.225f}, {0.095f, 0.20f}}, 0.024f, ink);
			const float z = on(0.f, hh * 0.42f);
			AddEllipsoid(g, head, {0, hh * 0.42f, z}, {0.034f * hs, 0.034f * hs, 0.034f * hs}, Tinted(t.main, 1.08f), 8, 5);
		}
		cord(hh * 0.64f, red);
	} else if (shape == "eyepatch") {
		t.Band(0.665f, 0.70f, 0.022f * hs, t.accent);
		const float z = FrontOf(rg, ox, ey) - 0.014f * hs;
		FrontPanel(g, head, ox - 0.066f * hs, ox + 0.066f * hs, ey - 0.056f * hs, ey + 0.052f * hs, z, t.main, 0.016f);
	} else if (shape == "face_scarf") { // chèche remonté sur le nez, deux pans dans le dos
		for (int k = 0; k < 3; ++k)
			t.Band(-0.06f + 0.13f * float(k), 0.12f + 0.13f * float(k), (0.052f - 0.008f * float(k)) * hs, k == 1 ? t.accent : t.main);
		t.Tails({0, t.by + 0.03f, t.td + 0.08f}, 0.42f * rg.tl, 0.052f, 0.06f, t.main, 0.05f, t.sway * 1.5f);
	} else if (shape == "earrings") {
		for (int s = -1; s <= 1; s += 2) {
			const float x = float(s) * (PartRing(rg, AvatarPart::Head, hh * 0.40f).hx + 0.018f * hs), y = hh * 0.36f;
			AddHoop(g, head, {x, y, 0.012f}, 0.024f * hs, 0.006f * hs, t.main, {0, 0, kPi * 0.5f}, 14);
			AddEllipsoid(g, head, {x, y - 0.045f * hs, 0.012f}, {0.011f * hs, 0.020f * hs, 0.011f * hs}, t.accent, 8, 5);
		}
	} else {
		return false;
	}
	return true;
}

// ── Cou ──────────────────────────────────────────────────────────────────────

bool WearNeck(const Tailor &t, const std::string &shape) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const float by = t.by, w = std::max(0.150f * t.sw, rg.headW * 0.62f), d = std::max(t.td * 0.92f, rg.headD * 0.62f);
	if (shape == "scarf" || shape == "scarf_long") {
		t.Roll(by - 0.005f, w + 0.012f, d + 0.006f, 0.048f, t.main, 0.f, 0.06f);
		t.Roll(by + 0.050f, w - 0.012f, d - 0.014f, 0.042f, t.accent, -0.006f, -0.08f);
		const float length = shape == "scarf_long" ? 0.52f * rg.tl : 0.28f * rg.tl;
		for (int k = 0; k < 2; ++k) {
			const float x = k ? 0.115f * t.sw : 0.050f * t.sw, len = length * (k ? 0.82f : 1.f);
			std::vector<FVector3> pts, outs;
			for (int i = 0; i < 6; ++i) {
				const float q = float(i) / 5.f, y = by - 0.02f - len * q;
				const FVector3 p = TorsoAt(rg, x + 0.02f * q, y, 0.052f + 0.012f * float(k));
				pts.push_back(p), outs.push_back({0, 0, -1});
			}
			AddStrand(g, AvatarPart::Body, pts, outs, {0.040f, 0.050f, 0.054f, 0.056f, 0.058f, 0.056f}, 0.014f, k ? t.accent : t.main, t.sway * 1.2f, t.phase + 0.8f * float(k));
			if (t.Fine())
				for (int f = -2; f <= 2; ++f) // franges
					AddStrand(g, AvatarPart::Body, {pts.back() + FVector3{float(f) * 0.021f, 0.01f, 0}, pts.back() + FVector3{float(f) * 0.024f, -0.045f, 0}}, {{0, 0, -1}}, {0.007f, 0.004f}, 0.007f, k ? t.main : t.accent, t.sway * 1.2f, t.phase + 0.8f * float(k));
		}
	} else if (shape == "collar") {
		LoftStyle open;
		open.capHigh = false;
		AddLoft(g, AvatarPart::Body, {{by - 0.045f, 0.155f * t.sw, t.td * 0.98f, 0, 0, 2.3f}, {by + 0.01f, 0.125f * t.sw, t.td * 0.86f, 0, 0, 2.3f}, {by + 0.055f, 0.150f * t.sw, t.td * 1.04f, 0, 0.01f, 2.3f}}, t.main, open);
		for (int s = -1; s <= 1; s += 2)
			AddStrand(g, AvatarPart::Body, {TorsoAt(rg, float(s) * 0.02f, by * 0.97f, 0.035f), TorsoAt(rg, float(s) * 0.07f, by * 0.91f, 0.030f), TorsoAt(rg, float(s) * 0.10f, by * 0.83f, 0.022f)}, {{0, 0.3f, -1}}, {0.028f, 0.034f, 0.004f}, 0.010f, t.accent);
	} else if (shape == "necklace" || shape == "amulet") {
		const bool big = shape == "amulet";
		std::vector<FVector3> pts, outs;
		const float drop = big ? 0.27f : 0.16f;
		for (int i = 0; i <= 12; ++i) {
			const float u = float(i) / 6.f - 1.f, y = by * 0.955f - drop * by * (1.f - std::pow(std::fabs(u), big ? 1.2f : 2.f));
			pts.push_back(TorsoAt(rg, u * 0.42f * 0.25f * t.sw * 1.25f, y, 0.052f)), outs.push_back({0, 0.2f, -1});
		}
		if (big)
			AddStrand(g, AvatarPart::Body, pts, outs, {0.007f}, 0.007f, t.main);
		else
			for (size_t i = 0; i < pts.size(); ++i)
				AddEllipsoid(g, AvatarPart::Body, pts[i], FVector3(i == 6 ? 0.012f : 0.0135f), t.main, 8, 5);
		const FVector3 at = pts[6] - FVector3{0, big ? 0.040f : 0.028f, 0.006f};
		if (big) {
			AddFrustum(g, AvatarPart::Body, at + FVector3{0, 0, 0.008f}, at - FVector3{0, 0, 0.008f}, 0.040f, 0.036f, 14, t.Metal());
			AddHoop(g, AvatarPart::Body, at - FVector3{0, 0, 0.008f}, 0.036f, 0.006f, Tinted(t.Metal(), 1.1f), {kPi * 0.5f, 0, 0}, 16);
		}
		AddEllipsoid(g, AvatarPart::Body, at - FVector3{0, 0, 0.010f}, {0.020f, big ? 0.020f : 0.026f, 0.012f}, t.accent, 8, 5);
	} else if (shape == "bandana") {
		t.Roll(by + 0.015f, w - 0.010f, d - 0.012f, 0.032f, t.main);
		std::vector<FVector3> pts; // triangle sur la poitrine
		const int cols = 9;
		for (int r = 0; r < 5; ++r)
			for (int c = 0; c < cols; ++c) {
				const float v = float(r) / 4.f, u = 1.f - float(c) / float(cols - 1) * 2.f, half = 0.155f * t.sw * (0.08f + 0.92f * v);
				pts.push_back(TorsoAt(rg, u * half, by * (0.70f + 0.27f * v), 0.050f + 0.010f * std::cos(u * 5.f)));
			}
		GridStyle st;
		st.closed = false, st.twoSided = true, st.thickness = 0.008f, st.flat = !g.soft;
		AddGrid(g, AvatarPart::Body, 5, cols, pts, t.main, st);
		AddEllipsoid(g, AvatarPart::Body, {0, by + 0.01f, t.td + 0.05f}, {0.030f, 0.024f, 0.022f}, t.accent, 8, 5);
	} else if (shape == "fur_collar") {
		t.Fur(AvatarPart::Body, {0, by - 0.012f, 0.f}, w + 0.035f, d + 0.020f, 0.064f, 15, t.FurPaint(t.main.color));
		for (int s = -1; s <= 1; s += 2)
			AddEllipsoid(g, AvatarPart::Body, TorsoAt(rg, float(s) * 0.045f, by * 0.88f, 0.062f), FVector3(0.018f), t.accent, 8, 5);
		t.Strap({{-0.18f, 0.88f}, {0.18f, 0.88f}}, 0.006f, 0.066f, t.accent);
	} else if (shape == "mantle") { // pèlerine couvrant les épaules
		const float wide = 0.25f * t.sw + rg.armHalf * 1.55f;
		std::vector<Ring> rings{{by * 0.62f, wide, t.td + 0.115f, 0, 0, 2.3f}, {by * 0.72f, wide * 0.99f, t.td + 0.105f, 0, 0, 2.3f}, {by * 0.84f, wide * 0.93f, t.td + 0.090f, 0, 0, 2.3f}, {by * 0.94f, wide * 0.78f, t.td + 0.072f, 0, 0, 2.3f}, {by + 0.01f, wide * 0.50f, t.td + 0.045f, 0, 0, 2.2f}, {by + 0.07f, w * 0.95f, d, 0, 0, 2.2f}};
		LoftStyle st;
		st.sides = g.lod == 0 ? 24 : 0, st.folds = 0.045f, st.foldCount = 9, st.phase = t.phase;
		AddLoft(g, AvatarPart::Body, rings, t.main, st);
		for (Ring &r : rings)
			r.hx += 0.008f, r.hz += 0.008f;
		rings.resize(2), rings[1].y = by * 0.665f, rings[0].y -= 0.006f;
		st.folds = 0.f;
		AddLoft(g, AvatarPart::Body, rings, t.accent, st);
		AddEllipsoid(g, AvatarPart::Body, {0, by * 0.93f, -(t.td + 0.078f)}, {0.030f, 0.030f, 0.014f}, t.Metal(), 10, 5);
	} else {
		return false;
	}
	return true;
}

// ── Torse ────────────────────────────────────────────────────────────────────

bool WearTorso(const Tailor &t, const std::string &shape) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const float by = t.by, m = t.margin * 0.62f + 0.004f;
	const Paint metal = t.Metal(), leather = t.Leather();
	const auto neckline = [&](const Paint &p, float extra, float thick) { t.Roll(by * 0.985f, 0.118f * t.sw + extra * 0.3f, t.td * 0.66f + extra * 0.3f, thick, p, 0.f, 0.05f); };
	const auto lapels = [&](const Paint &p, float depth, float extra) {
		for (int s = -1; s <= 1; s += 2)
			t.Strap({{float(s) * 0.44f, 0.985f}, {float(s) * 0.34f, 0.86f}, {float(s) * 0.05f, depth}}, 0.026f, extra + 0.004f, p, -1.f, 0.012f);
	};
	const auto pocket = [&](float x, float y, float w, float h, float extra, const Paint &p) {
		const FVector3 at = TorsoAt(rg, x * 0.25f * t.sw, y * by, extra);
		FrontPanel(g, AvatarPart::Body, at.x - w, at.x + w, at.y - h, at.y + h, at.z + 0.006f, p, 0.014f);
		FrontPanel(g, AvatarPart::Body, at.x - w * 1.05f, at.x + w * 1.05f, at.y + h * 0.45f, at.y + h * 1.1f, at.z - 0.002f, Tinted(p, 0.86f), 0.014f);
	};
	if (shape == "tshirt") {
		t.Torso(by * 0.02f, by, m, t.main);
		t.Sleeves(t.Arm(0.33f), rg.armTop, m, t.main);
		neckline(t.accent, m, 0.014f);
		for (const AvatarPart arm : kArms)
			t.Hem(arm, t.Arm(0.33f), 0.022f, m + 0.005f, Tinted(t.main, 0.88f));
	} else if (shape == "sleeves") {
		t.Sleeves(t.Arm(0.76f), rg.armTop, m, t.main);
	} else if (shape == "leggings") {
		t.Legs(t.Leg(0.90f), rg.legTop, m, t.main);
		t.Torso(0.f, by * 0.12f, m, t.main);
	} else if (shape == "bandages") {
		for (int k = 0; k < 5; ++k)
			t.Torso(by * (0.08f + 0.155f * float(k)), by * (0.215f + 0.155f * float(k)), m + 0.004f * float(k % 2), k % 2 ? t.accent : t.main);
		for (int k = 0; k < 4; ++k) {
			t.Sleeves(t.Arm(0.52f + 0.085f * float(k)), t.Arm(0.44f + 0.085f * float(k)), m + 0.004f * float(k % 2), k % 2 ? t.accent : t.main);
			t.Legs(t.Leg(0.62f + 0.085f * float(k)), t.Leg(0.54f + 0.085f * float(k)), m + 0.004f * float(k % 2), k % 2 ? t.accent : t.main);
		}
	} else if (shape == "bodysuit") {
		t.Torso(0.f, by, m, t.main), t.Sleeves(t.Arm(0.79f), rg.armTop, m, t.main), t.Legs(t.Leg(0.90f), rg.legTop, m, t.main);
		for (int s = -1; s <= 1; s += 2)
			t.Strap({{float(s) * 0.55f, 0.92f}, {float(s) * 0.42f, 0.62f}, {float(s) * 0.50f, 0.34f}, {float(s) * 0.62f, 0.05f}}, 0.008f, m + 0.002f, t.accent);
		neckline(t.accent, m, 0.010f);
	} else if (shape == "sweater") { // maille : côtes au col, aux poignets et en bas
		t.Torso(-0.01f, by, m + 0.006f, t.main), t.Sleeves(t.Arm(0.78f), rg.armTop, m + 0.004f, t.main);
		t.Roll(by + 0.005f, 0.112f * t.sw, t.td * 0.70f, 0.030f, Tinted(t.main, 0.90f));
		t.Torso(-0.02f, by * 0.09f, m + 0.014f, Tinted(t.main, 0.86f));
		for (const AvatarPart arm : kArms)
			t.Hem(arm, t.Arm(0.755f), 0.055f, m + 0.012f, Tinted(t.main, 0.86f));
		t.Torso(by * 0.60f, by * 0.625f, m + 0.010f, t.accent), t.Torso(by * 0.74f, by * 0.765f, m + 0.010f, t.accent);
		if (t.Fine())
			for (int k = -4; k <= 4; ++k) { // frise de losanges
				const float x = float(k) * 0.20f * 0.25f * t.sw;
				const FVector3 c = TorsoAt(rg, x, by * 0.682f, m + 0.008f);
				AddStrand(g, AvatarPart::Body, {c - FVector3{0, 0.024f, 0}, c, c + FVector3{0, 0.024f, 0}}, {TorsoOut(rg, x, by * 0.68f)}, {0.001f, 0.017f, 0.001f}, 0.004f, k % 2 ? t.accent : Tinted(t.accent, 0.8f));
			}
	} else if (shape == "shirt_laced") { // chemise bouffante au col lacé
		t.Torso(0.f, by, m, t.main);
		for (const AvatarPart arm : kArms) {
			std::vector<Ring> rings = PartRings(g, rg, arm, t.Arm(0.76f), rg.armTop, m);
			for (Ring &r : rings) {
				const float q = std::clamp((rg.armTop - r.y) / (rg.armTop - t.Arm(0.76f)), 0.f, 1.f), puff = 0.045f * std::sin(std::pow(q, 1.4f) * kPi) * rg.at;
				r.hx += puff, r.hz += puff;
			}
			LoftStyle st;
			st.folds = 0.03f, st.foldCount = 6;
			AddLoft(g, arm, rings, t.main, st);
			g.covers.push_back({uint8_t(arm), g.owner, t.Arm(0.76f), rg.armTop, m});
			t.Hem(arm, t.Arm(0.77f), 0.030f, m + 0.010f, t.accent);
		}
		for (int s = -1; s <= 1; s += 2) // col ouvert
			AddStrand(g, AvatarPart::Body, {{float(s) * 0.075f * t.sw, by + 0.030f, 0.05f}, {float(s) * 0.095f * t.sw, by + 0.030f, -0.03f}, TorsoAt(rg, float(s) * 0.085f * t.sw, by * 0.955f, 0.022f), TorsoAt(rg, float(s) * 0.035f * t.sw, by * 0.86f, 0.018f)}, {{float(s), 0.6f, -0.6f}}, {0.020f, 0.030f, 0.034f, 0.006f}, 0.008f, Tinted(t.main, 1.04f));
		t.Strap({{0.f, 0.95f}, {0.f, 0.68f}}, 0.012f, m - 0.002f, Tinted(t.main, 0.60f));
		for (int k = 0; t.Fine() && k < 3; ++k)
			for (int s = -1; s <= 1; s += 2)
				t.Strap({{float(s) * -0.13f, 0.72f + 0.07f * float(k)}, {float(s) * 0.13f, 0.77f + 0.07f * float(k)}}, 0.004f, m + 0.006f, leather, -1.f, 0.004f);
	} else if (shape == "jacket" || shape == "jacket_shell" || shape == "hoodie") {
		const bool hoodie = shape == "hoodie", hide = shape == "jacket_shell";
		t.Torso(-0.02f, by, m + 0.006f, t.main), t.Sleeves(t.Arm(0.78f), rg.armTop, m + 0.004f, t.main);
		t.Torso(-0.03f, by * 0.075f, m + 0.013f, hoodie ? t.dark : Tinted(t.main, 0.84f));
		for (const AvatarPart arm : kArms)
			t.Hem(arm, t.Arm(0.755f), 0.045f, m + 0.012f, hoodie ? t.dark : Tinted(t.main, 0.84f));
		if (hoodie) {
			t.Roll(by + 0.005f, 0.145f * t.sw, t.td * 0.98f, 0.040f, t.dark, 0.012f, -0.18f);
			const size_t first = g.quads.size(); // capuche repliée dans la nuque
			AddEllipsoid(g, AvatarPart::Body, {0, 0, 0}, {0.150f * t.sw, 0.085f, 0.075f}, t.main, 14, 7);
			TransformFrom(g, first, {0.35f, 0, 0}, {0, by - 0.045f, t.td + m + 0.030f});
			pocket(0.f, 0.26f, 0.105f * t.sw, 0.075f, m + 0.006f, Tinted(t.main, 0.90f));
			for (int s = -1; s <= 1; s += 2)
				t.Strap({{float(s) * 0.16f, 0.94f}, {float(s) * 0.18f, 0.74f}}, 0.006f, m + 0.012f, t.accent, -1.f, 0.006f);
		} else {
			t.Strap({{0.f, 0.94f}, {0.f, 0.50f}, {0.f, 0.02f}}, 0.010f, m + 0.007f, t.accent);
			lapels(hide ? Tinted(t.main, 0.80f) : t.accent, 0.62f, m + 0.008f);
			t.Roll(by + 0.012f, 0.130f * t.sw, t.td * 0.84f, 0.026f, hide ? Tinted(t.main, 0.80f) : t.dark, 0.008f, -0.10f);
			for (int s = -1; s <= 1; s += 2)
				pocket(float(s) * 0.55f, 0.24f, 0.036f * t.sw, 0.034f, m + 0.006f, Tinted(t.main, 0.90f));
			if (hide)
				for (int s = -1; s <= 1; s += 2)
					for (int k = 0; k < 3; ++k)
						t.Button(float(s) * (0.40f - 0.10f * float(k)), 0.90f - 0.085f * float(k), m + 0.020f, 0.006f, t.accent);
		}
	} else if (shape == "vest") {
		t.Torso(0.f, by * 0.95f, m + 0.004f, t.main);
		t.Strap({{0.f, 0.60f}, {0.f, 0.02f}}, 0.008f, m + 0.005f, t.dark);
		lapels(Tinted(t.main, 0.82f), 0.58f, m + 0.006f);
		for (int k = 0; k < 4; ++k)
			t.Button(0.14f, 0.50f - 0.13f * float(k), m + 0.008f, 0.010f, metal);
		for (int s = -1; s <= 1; s += 2)
			pocket(float(s) * 0.56f, 0.24f, 0.038f * t.sw, 0.022f, m + 0.005f, Tinted(t.main, 0.88f));
		t.Torso(-0.005f, 0.012f, m + 0.012f, t.accent);
	} else if (shape == "tunic") {
		t.Torso(by * 0.02f, by, m + 0.004f, t.main);
		for (const AvatarPart arm : kArms) {
			AddShell(g, rg, arm, t.Arm(0.42f), rg.armTop, m + 0.006f, t.main);
			t.Hem(arm, t.Arm(0.42f), 0.026f, m + 0.014f, t.accent);
		}
		t.Skirt(by * 0.13f, -0.25f * rg.tl, 0.30f, m + 0.004f, 0.05f, t.main, t.sway, 9);
		t.Skirt(-0.215f * rg.tl, -0.258f * rg.tl, 0.f, m + 0.004f + 0.080f * rg.waist, 0.f, t.accent, t.sway);
		t.Strap({{0.f, 0.96f}, {0.f, 0.70f}}, 0.024f, m + 0.004f, t.accent);
		for (int k = 0; t.Fine() && k < 3; ++k)
			for (int s = -1; s <= 1; s += 2)
				t.Strap({{float(s) * -0.12f, 0.74f + 0.065f * float(k)}, {float(s) * 0.12f, 0.785f + 0.065f * float(k)}}, 0.004f, m + 0.013f, leather, -1.f, 0.004f);
		neckline(t.accent, m, 0.014f);
	} else if (shape == "leather_armor") {
		t.Torso(0.f, by * 0.96f, m + 0.004f, t.main);
		for (int k = 0; k < 4; ++k) { // lames de cuir se recouvrant vers le bas
			t.Torso(by * (0.05f + 0.13f * float(k)), by * (0.205f + 0.13f * float(k)), m + 0.018f - 0.003f * float(k), k % 2 ? Tinted(t.main, 0.88f) : Tinted(t.main, 1.06f));
			for (int s = -1; s <= 1; s += 2)
				t.Button(float(s) * 0.62f, 0.10f + 0.13f * float(k), m + 0.020f, 0.008f, t.accent);
		}
		t.Pauldrons(3, 0.98f, t.main, t.accent, true);
		t.Pauldrons(1, 0.90f, t.main, t.accent);
		t.Strap({{-0.78f, 0.93f}, {-0.20f, 0.72f}, {0.55f, 0.45f}, {0.80f, 0.30f}}, 0.020f, m + 0.022f, t.dark);
		t.Strap({{-0.78f, 0.93f}, {-0.20f, 0.72f}, {0.55f, 0.45f}, {0.80f, 0.30f}}, 0.020f, m + 0.022f, t.dark, 1.f);
		t.Buckle(TorsoAt(rg, -0.05f * t.sw, by * 0.72f, m + 0.032f), 0.022f, 0.022f, metal);
		neckline(t.dark, m, 0.018f);
	} else if (shape == "chestplate" || shape == "chestplate_heavy") {
		const bool heavy = shape == "chestplate_heavy";
		t.Torso(by * 0.30f, by * 0.95f, m + 0.012f, t.main);
		t.Torso(by * 0.52f, by * 0.88f, m + 0.024f, Tinted(t.main, 1.06f)); // plastron bombé
		for (int k = 0; k < 3; ++k)
			t.Torso(by * (0.02f + 0.10f * float(k)), by * (0.14f + 0.10f * float(k)), m + 0.018f - 0.003f * float(k), k % 2 ? Tinted(t.main, 0.90f) : t.main);
		t.Strap({{0.f, 0.90f}, {0.f, 0.52f}}, 0.008f, m + 0.026f, t.accent);
		for (int s = -1; s <= 1; s += 2)
			t.Strap({{float(s) * 0.62f, 0.90f}, {float(s) * 0.30f, 0.66f}, {0.f, 0.55f}}, 0.007f, m + 0.026f, t.accent);
		t.Roll(by * 0.99f, 0.130f * t.sw, t.td * 0.80f, 0.024f, t.accent);
		t.Pauldrons(heavy ? 3 : 2, heavy ? 1.22f : 1.04f, t.main, t.accent);
		if (heavy) {
			AddEllipsoid(g, AvatarPart::Body, TorsoAt(rg, 0.f, by * 0.74f, m + 0.030f), {0.044f, 0.050f, 0.018f}, t.Lit(1.4f), 10, 6);
			for (const AvatarPart arm : kArms)
				AddFrustum(g, arm, {arm == AvatarPart::ArmRight ? 0.03f : -0.03f, rg.armTop + 0.06f, 0}, {arm == AvatarPart::ArmRight ? 0.08f : -0.08f, rg.armTop + 0.18f, 0}, 0.030f, 0.f, 8, t.accent);
		}
		t.Sleeves(t.Arm(0.46f), rg.armTop, m * 0.6f, Solid(sdl3::Rgba(74, 78, 86), MaterialType::Metallic, PatternType::Scales, sdl3::Rgba(44, 47, 54))); // mailles
	} else if (shape == "robe" || shape == "coat") {
		const bool robe = shape == "robe";
		t.Torso(by * 0.02f, by, m + 0.004f, t.main);
		for (const AvatarPart arm : kArms) {
			std::vector<Ring> rings = PartRings(g, rg, arm, t.Arm(0.80f), rg.armTop, m + 0.004f);
			if (robe)
				for (Ring &r : rings) { // manches évasées
					const float q = std::clamp((rg.armTop - r.y) / (rg.armTop - t.Arm(0.80f)), 0.f, 1.f), wide = 0.055f * std::pow(q, 2.2f);
					r.hx += wide * 0.7f, r.hz += wide * 1.3f;
				}
			AddLoft(g, arm, rings, t.main);
			g.covers.push_back({uint8_t(arm), g.owner, t.Arm(0.76f), rg.armTop, m});
			Ring cuff = rings.front();
			cuff.hx += 0.006f, cuff.hz += 0.006f;
			AddLoft(g, arm, {{cuff.y - 0.004f, cuff.hx, cuff.hz, cuff.cx, cuff.cz, cuff.e}, {cuff.y + 0.032f, cuff.hx * 0.97f, cuff.hz * 0.97f, cuff.cx, cuff.cz, cuff.e}}, t.accent);
		}
		const float len = (robe ? 0.56f : 0.46f) * std::min(rg.tl, rg.ll * 1.05f);
		t.Skirt(by * 0.13f, -len, robe ? 0.46f : 0.38f, m + 0.004f, 0.060f, t.main, t.sway * 0.9f, robe ? 11 : 8);
		const auto front = [&](float x, float width, const Paint &p) { // galon vertical jusqu'en bas
			t.Strap({{x, 0.90f}, {x, 0.45f}, {x * 1.05f, 0.14f}}, width, m + 0.008f, p);
			const Ring waist = PartRing(rg, AvatarPart::Body, by * 0.13f);
			std::vector<FVector3> pts;
			for (int i = 0; i < 5; ++i) {
				const float q = float(i) / 4.f, flare = 1.f + (robe ? 0.46f : 0.38f) * 1.25f * std::pow(q, 0.75f);
				pts.push_back({x * 0.25f * t.sw * (1.05f + 0.3f * q), by * 0.13f - (by * 0.13f + len) * q, waist.cz - (waist.hz + m + 0.004f) * flare * 1.045f - 0.004f});
			}
			AddStrand(g, AvatarPart::Body, pts, {{0, 0, -1}}, {width, width, width * 1.1f, width * 1.2f, width * 1.25f}, 0.009f, p, t.sway * 0.9f, t.phase, 4.f);
		};
		if (robe) {
			for (int s = -1; s <= 1; s += 2)
				front(float(s) * 0.17f, 0.018f, t.accent);
			t.Torso(by * 0.10f, by * 0.20f, m + 0.016f, t.dark);
			neckline(t.accent, m, 0.020f);
		} else {
			front(0.f, 0.007f, t.dark);
			lapels(t.accent, 0.60f, m + 0.007f);
			t.Roll(by + 0.018f, 0.132f * t.sw, t.td * 0.86f, 0.030f, t.accent, 0.012f, -0.14f);
			for (int k = 0; k < 4; ++k)
				for (int s = -1; s <= 1; s += 2)
					t.Button(float(s) * 0.17f, 0.54f - 0.115f * float(k), m + 0.009f, 0.010f, metal);
		}
	} else if (shape == "overalls") {
		t.Legs(t.Leg(0.86f), rg.legTop, m, t.main), t.Torso(0.f, by * 0.46f, m, t.main);
		for (const AvatarPart leg : kLegs)
			t.Hem(leg, t.Leg(0.85f), 0.045f, m + 0.012f, Tinted(t.main, 1.15f));
		const FVector3 bib = TorsoAt(rg, 0.f, by * 0.58f, m);
		FrontPanel(g, AvatarPart::Body, -0.125f * t.sw, 0.125f * t.sw, by * 0.38f, by * 0.76f, bib.z + 0.014f, t.main, 0.020f);
		for (int s = -1; s <= 1; s += 2) {
			t.Strap({{float(s) * 0.44f, 0.74f}, {float(s) * 0.52f, 0.955f}}, 0.022f, m + 0.006f, t.main);
			t.Strap({{float(s) * 0.30f, 0.40f}, {float(s) * 0.52f, 0.955f}}, 0.022f, m + 0.004f, t.main, 1.f);
			t.Button(float(s) * 0.44f, 0.72f, m + 0.024f, 0.013f, t.accent);
		}
		pocket(0.f, 0.58f, 0.060f * t.sw, 0.042f, m + 0.010f, Tinted(t.main, 0.90f));
	} else if (shape == "sash") {
		for (const float side : {-1.f, 1.f})
			t.Strap({{-0.72f, 0.95f}, {-0.30f, 0.74f}, {0.25f, 0.44f}, {0.80f, 0.16f}}, 0.044f, m, t.main, side, 0.010f);
		t.Strap({{-0.72f, 0.95f}, {-0.30f, 0.74f}, {0.25f, 0.44f}, {0.80f, 0.16f}}, 0.010f, m + 0.010f, t.accent);
		AddStrand(g, AvatarPart::Body, {{0.225f * t.sw, by * 0.16f, 0.f}, {0.265f * t.sw, -0.02f, 0.02f}, {0.275f * t.sw, -0.18f, 0.03f}}, {{1, 0, 0}}, {0.030f, 0.046f, 0.050f}, 0.010f, t.main, 0.05f, t.phase);
	} else if (shape == "harness") {
		for (const float side : {-1.f, 1.f})
			for (int s = -1; s <= 1; s += 2)
				t.Strap({{float(s) * 0.62f, 0.95f}, {float(s) * 0.16f, 0.66f}, {float(s) * -0.34f, 0.40f}, {float(s) * -0.80f, 0.14f}}, 0.018f, m, t.main, side);
		for (const float side : {-1.f, 1.f})
			AddHoop(g, AvatarPart::Body, TorsoAt(rg, 0.f, by * 0.575f, m + 0.010f, side), 0.034f, 0.009f, t.accent, {kPi * 0.5f, 0, 0}, 16);
		t.Torso(by * 0.02f, by * 0.10f, m, t.main);
		t.Buckle(TorsoAt(rg, 0.f, by * 0.06f, m + 0.010f), 0.030f, 0.020f, t.accent);
	} else {
		return false;
	}
	return true;
}

// ── Dos ──────────────────────────────────────────────────────────────────────

bool WearBack(const Tailor &t, const std::string &shape, const PartDef &def) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const float by = t.by, bz = t.td + t.margin * 0.7f + 0.020f;
	const Paint metal = t.Metal(), leather = t.Leather();
	const auto straps = [&](const Paint &p) {
		for (int s = -1; s <= 1; s += 2)
			t.Strap({{float(s) * 0.60f, 0.955f}, {float(s) * 0.58f, 0.72f}, {float(s) * 0.74f, 0.42f}}, 0.020f, 0.048f, p);
	};
	const auto roll = [&](float y, float z, float half, float r, const Paint &p, const Paint &tie) { // couchage ficelé
		AddFrustum(g, AvatarPart::Body, {-half, y, z}, {half, y, z}, r, r, 14, p);
		for (int s = -1; s <= 1; s += 2) {
			AddFrustum(g, AvatarPart::Body, {float(s) * half, y, z}, {float(s) * (half + 0.004f), y, z}, r * 0.62f, r * 0.55f, 12, Tinted(p, 0.72f));
			AddFrustum(g, AvatarPart::Body, {float(s) * half * 0.55f - 0.010f, y, z}, {float(s) * half * 0.55f + 0.010f, y, z}, r * 1.07f, r * 1.07f, 14, tie);
		}
	};
	if (shape == "cape" || shape == "cape_short" || shape == "cape_fur" || shape == "banner") {
		const bool banner = shape == "banner", fur = shape == "cape_fur";
		const float len = (shape == "cape_short" ? 0.62f : banner ? 1.0f : 0.92f) * rg.tl * std::clamp(def.params[1], 0.6f, 1.15f);
		const float top = by * (banner ? 1.55f : 0.965f);
		if (banner) {
			AddFrustum(g, AvatarPart::Body, {0, by * 0.10f, bz + 0.03f}, {0, by * 1.72f, bz + 0.03f}, 0.014f, 0.014f, 8, leather);
			AddFrustum(g, AvatarPart::Body, {-0.17f * t.sw, by * 1.56f, bz + 0.03f}, {0.17f * t.sw, by * 1.56f, bz + 0.03f}, 0.011f, 0.011f, 8, leather);
			AddEllipsoid(g, AvatarPart::Body, {0, by * 1.75f, bz + 0.03f}, {0.022f, 0.032f, 0.022f}, metal, 8, 5);
		}
		t.Cloth(top, len, (banner ? 0.150f : 0.235f) * t.sw, (banner ? 0.155f : 0.36f) * t.sw, bz + (banner ? 0.05f : 0.f), banner ? 0.f : bz * 0.72f, t.main, t.sway * 1.6f, 1.f, t.accent);
		if (banner) {
			AddEllipsoid(g, AvatarPart::Body, {0, top - len * 0.38f, bz + 0.085f}, {0.055f, 0.070f, 0.008f}, t.accent, 10, 5);
			return true;
		}
		if (fur)
			t.Fur(AvatarPart::Body, {0, by - 0.015f, 0.012f}, 0.205f * t.sw, t.td + 0.050f, 0.066f, 16, t.FurPaint(t.accent.color));
		else
			t.Roll(by * 0.985f, 0.150f * t.sw, t.td * 0.98f, 0.026f, t.accent, 0.012f, -0.12f);
		for (int s = -1; s <= 1; s += 2)
			AddEllipsoid(g, AvatarPart::Body, TorsoAt(rg, float(s) * 0.115f * t.sw, by * 0.915f, 0.044f), {0.024f, 0.024f, 0.014f}, metal, 10, 5);
		t.Strap({{-0.44f, 0.915f}, {0.f, 0.865f}, {0.44f, 0.915f}}, 0.007f, 0.044f, metal, -1.f, 0.006f);
	} else if (shape == "backpack" || shape == "adventurer_pack") {
		const bool big = shape == "adventurer_pack";
		const float w = (big ? 0.175f : 0.155f) * t.sw, d = big ? 0.17f : 0.135f, y0 = by * (big ? 0.06f : 0.16f), y1 = by * 0.86f;
		AddTaper(g, AvatarPart::Body, {-w, y0, bz}, {w, y1, bz + d}, 1.f, 1.f, 0.90f, 0.86f, t.main);
		AddTaper(g, AvatarPart::Body, {-w * 1.05f, y1 - 0.13f, bz - 0.004f}, {w * 1.05f, y1 + 0.028f, bz + d + 0.018f}, 1.f, 1.f, 0.92f, 0.88f, t.accent); // rabat
		AddTaper(g, AvatarPart::Body, {-w * 0.66f, y0 + 0.02f, bz + d - 0.01f}, {w * 0.66f, y0 + 0.20f, bz + d + 0.045f}, 1.f, 1.f, 0.94f, 0.8f, Tinted(t.main, 0.90f));
		for (int s = -1; s <= 1; s += 2) {
			AddTaper(g, AvatarPart::Body, {float(s) * (w + 0.022f) - 0.034f, y0 + 0.02f, bz + 0.02f}, {float(s) * (w + 0.022f) + 0.034f, y0 + 0.19f, bz + d * 0.86f}, 1.f, 1.f, 0.9f, 0.9f, Tinted(t.main, 0.86f));
			AddBoxC(g, AvatarPart::Body, float(s) * w * 0.52f - 0.012f, y0 + 0.16f, bz + d + 0.010f, float(s) * w * 0.52f + 0.012f, y1 + 0.02f, bz + d + 0.052f, leather);
			t.Buckle({float(s) * w * 0.52f, y0 + 0.215f, bz + d + 0.054f}, 0.016f, 0.014f, metal);
		}
		straps(t.accent);
		if (big) {
			roll(y1 + 0.085f, bz + d * 0.55f, w * 1.22f, 0.062f, MakePaint(t.a, "accent", "primary"), leather);
			AddHoop(g, AvatarPart::Body, {-w - 0.062f, by * 0.46f, bz + d * 0.5f}, 0.052f, 0.012f, Solid(sdl3::Rgba(186, 158, 112), MaterialType::Fabric), {0, 0, kPi * 0.5f}, 16); // corde
			AddFrustum(g, AvatarPart::Body, {w + 0.066f, by * 0.34f, bz + d * 0.5f}, {w + 0.066f, by * 0.50f, bz + d * 0.5f}, 0.046f, 0.052f, 12, Solid(sdl3::Rgba(70, 72, 80), MaterialType::Metallic)); // gamelle
			AddHoop(g, AvatarPart::Body, {w + 0.066f, by * 0.50f, bz + d * 0.5f}, 0.052f, 0.006f, metal, {}, 14);
		}
	} else if (shape == "jetpack") {
		for (int s = -1; s <= 1; s += 2) {
			const float x = float(s) * 0.095f * t.sw, z = bz + 0.075f, r = 0.074f;
			AddLoft(g, AvatarPart::Body, {{by * 0.20f, r * 0.8f, r * 0.8f, x, z, 2.f}, {by * 0.26f, r, r, x, z, 2.f}, {by * 0.76f, r, r, x, z, 2.f}, {by * 0.88f, r * 0.72f, r * 0.72f, x, z, 2.f}, {by * 0.95f, r * 0.24f, r * 0.24f, x, z, 2.f}}, t.main);
			AddFrustum(g, AvatarPart::Body, {x, by * 0.08f, z}, {x, by * 0.21f, z}, r * 0.92f, r * 0.55f, 12, t.dark);
			AddFrustum(g, AvatarPart::Body, {x, by * -0.02f, z}, {x, by * 0.10f, z}, 0.f, r * 0.66f, 10, t.Lit(1.5f));
			AddFrustum(g, AvatarPart::Body, {x, by * 0.62f, z}, {x, by * 0.66f, z}, r * 1.05f, r * 1.05f, 14, t.accent);
			AddFin(g, AvatarPart::Body, {x + float(s) * r, by * 0.24f, z}, {x + float(s) * r, by * 0.52f, z}, {x + float(s) * (r + 0.10f), by * 0.20f, z + 0.02f}, 0.012f, t.dark);
		}
		AddBoxC(g, AvatarPart::Body, -0.05f, by * 0.36f, bz, 0.05f, by * 0.74f, bz + 0.08f, t.dark);
		straps(leather);
	} else if (shape == "quiver") {
		const size_t first = g.quads.size();
		AddLoft(g, AvatarPart::Body, {{-0.24f, 0.050f, 0.050f, 0, 0, 2.f}, {-0.21f, 0.062f, 0.058f, 0, 0, 2.f}, {0.18f, 0.074f, 0.066f, 0, 0, 2.f}}, t.main);
		for (const float y : {-0.17f, 0.15f})
			AddFrustum(g, AvatarPart::Body, {0, y, 0}, {0, y + 0.035f, 0}, 0.078f, 0.080f, 14, t.accent);
		for (int k = 0; k < 5; ++k) {
			const float an = float(k) * 1.257f, x = std::cos(an) * 0.036f, z = std::sin(an) * 0.030f, top = 0.33f + 0.03f * float(k % 3);
			AddFrustum(g, AvatarPart::Body, {x, 0.10f, z}, {x, top, z}, 0.006f, 0.006f, 5, Solid(sdl3::Rgba(168, 130, 88)));
			for (int f = 0; f < 3; ++f) {
				const float b = float(f) * 2.094f + an;
				AddFin(g, AvatarPart::Body, {x, top - 0.075f, z}, {x, top - 0.005f, z}, {x + std::cos(b) * 0.026f, top - 0.028f, z + std::sin(b) * 0.026f}, 0.002f, f ? Solid(sdl3::Rgba(230, 226, 216), MaterialType::Fabric) : t.accent);
			}
		}
		TransformFrom(g, first, {0, 0, -0.42f}, {0.02f, by * 0.60f, bz + 0.065f});
		for (const float side : {-1.f, 1.f})
			t.Strap({{0.70f, 0.95f}, {0.20f, 0.70f}, {-0.35f, 0.42f}, {-0.82f, 0.18f}}, 0.016f, 0.044f, t.main, side);
	} else if (shape == "shell") {
		AddEllipsoid(g, AvatarPart::Body, {0, by * 0.50f, bz - 0.02f}, {0.27f * t.sw, by * 0.52f, 0.17f}, t.main, 16, 9);
		AddHoop(g, AvatarPart::Body, {0, by * 0.50f, bz}, 0.26f * t.sw, 0.020f, t.accent, {kPi * 0.5f, 0, 0}, 20);
		for (int k = 0; k < 7; ++k) { // écailles bombées
			const float an = float(k) * kPi / 3.f, r = k == 6 ? 0.f : 1.f;
			AddEllipsoid(g, AvatarPart::Body, {std::sin(an) * 0.145f * t.sw * r, by * (0.50f + 0.27f * std::cos(an) * r), bz + (r > 0.f ? 0.090f : 0.120f)}, {0.068f, 0.072f, 0.040f}, Tinted(t.accent, k % 2 ? 0.92f : 1.06f), 6, 4);
		}
	} else {
		return false;
	}
	return true;
}

// ── Mains, ceinture, jambes, pieds ───────────────────────────────────────────

bool WearHands(const Tailor &t, const std::string &shape) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const float m = std::max(t.margin * 0.5f, 0.008f);
	for (const AvatarPart arm : kArms) {
		const float fs = arm == AvatarPart::ArmRight ? 1.f : -1.f, h = rg.armHalf;
		const Ring wrist = PartRing(rg, arm, t.Arm(0.74f));
		const auto flare = [&](float low, float high, float wide, const Paint &p) {
			AddLoft(g, arm, {{t.Arm(low), wrist.hx + m + 0.006f, wrist.hz + m + 0.006f, 0, wrist.cz, 2.6f}, {t.Arm((low + high) * 0.5f), wrist.hx + m + wide * 0.55f, wrist.hz + m + wide * 0.55f, 0, wrist.cz, 2.6f}, {t.Arm(high), wrist.hx + m + wide, wrist.hz + m + wide, 0, wrist.cz * 0.5f, 2.6f}}, p);
		};
		if (shape == "glove") {
			AddHand(g, arm, rg, m, t.main);
			flare(0.80f, 0.68f, 0.028f, t.main), t.Hem(arm, t.Arm(0.76f), 0.018f, m + 0.012f, t.accent);
		} else if (shape == "gauntlet") {
			AddHand(g, arm, rg, m, Tinted(t.main, 0.90f));
			flare(0.80f, 0.58f, 0.050f, t.main), AddHoop(g, arm, {0, t.Arm(0.58f), wrist.cz * 0.5f}, wrist.hz + m + 0.050f, 0.008f, t.accent, {}, 16);
			for (int k = 0; k < 3; ++k) // plaques du dos de la main
				AddEllipsoid(g, arm, {fs * (0.46f * h + m), t.Arm(0.835f + 0.035f * float(k)), -0.06f * h}, {0.014f, 0.022f, h * 0.70f}, k % 2 ? t.accent : t.main, 10, 5);
		} else if (shape == "fingerless") {
			AddHand(g, arm, rg, m * 0.6f, t.main, false);
			t.Hem(arm, t.Arm(0.765f), 0.045f, m + 0.006f, t.accent);
		} else if (shape == "claws") {
			AddHand(g, arm, rg, m, t.dark);
			for (int k = 0; k < 4; ++k) {
				const float z = (-0.64f + 0.40f * float(k)) * h;
				AddStrand(g, arm, {{fs * -0.01f, t.Arm(0.98f), z}, {fs * -0.018f, t.Arm(1.06f), z - 0.012f}, {fs * -0.034f, t.Arm(1.13f), z - 0.030f}}, {{fs, 0, 0}}, {0.012f, 0.010f, 0.001f}, 0.010f, t.main, 0.f, 0.f, 2.f);
			}
		} else if (shape == "wristband") {
			AddShell(g, rg, arm, t.Arm(0.78f), t.Arm(0.68f), m, t.main), t.Hem(arm, t.Arm(0.73f), 0.016f, m + 0.006f, t.accent);
		} else if (shape == "bracers") { // canons de cuir lacés
			AddShell(g, rg, arm, t.Arm(0.785f), t.Arm(0.53f), m, t.main);
			for (const float y : {0.55f, 0.765f})
				t.Hem(arm, t.Arm(y), 0.024f, m + 0.007f, t.accent);
			for (int k = 0; t.Fine() && k < 3; ++k) {
				const Ring r = PartRing(rg, arm, t.Arm(0.60f + 0.055f * float(k)));
				AddBoxC(g, arm, fs * (r.hx + m) - 0.006f, r.y - 0.006f, r.cz - 0.026f, fs * (r.hx + m) + 0.006f, r.y + 0.006f, r.cz + 0.026f, t.accent);
			}
		} else {
			return false;
		}
	}
	return true;
}

bool WearBelt(const Tailor &t, const std::string &shape) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const float m = t.margin * 0.75f + 0.018f, by = t.by, y0 = by * 0.055f, y1 = by * 0.155f;
	const auto side = [&](float x, float y) { const Ring r = PartRing(rg, AvatarPart::Body, y); return FVector3{x * (r.hx + m), y, 0}; };
	if (shape == "belt" || shape == "utility_belt" || shape == "holster" || shape == "pouch_belt") {
		t.Torso(y0, y1, m, t.main);
		t.Buckle(TorsoAt(rg, 0.f, (y0 + y1) * 0.5f, m + 0.008f), 0.036f, 0.028f, t.accent);
		AddBoxC(g, AvatarPart::Body, 0.f, (y0 + y1) * 0.5f - 0.005f, TorsoAt(rg, 0.f, y0, m).z - 0.014f, 0.034f, (y0 + y1) * 0.5f + 0.005f, TorsoAt(rg, 0.f, y0, m).z, t.accent);
		if (shape == "utility_belt")
			for (int s = -1; s <= 1; s += 2)
				for (int k = 0; k < 2; ++k) {
					const float x = float(s) * (0.115f + 0.080f * float(k)) * t.sw;
					const FVector3 at = TorsoAt(rg, x * (k ? 0.92f : 1.f), y0 + 0.012f, m + 0.022f);
					t.Pouch(at, {0.034f, 0.044f, 0.024f}, float(s) * -0.35f * float(k), Tinted(t.main, 1.08f), t.main, t.accent);
				}
		if (shape == "pouch_belt") { // grosse sacoche, fioles et second ceinturon de biais
			t.Pouch(side(1.f, y0 - 0.035f) + FVector3{0.030f, 0, -0.01f}, {0.070f, 0.075f, 0.034f}, -kPi * 0.5f, Tinted(t.main, 1.10f), t.main, t.accent);
			t.Pouch(TorsoAt(rg, -0.125f * t.sw, y0 - 0.006f, m + 0.024f), {0.040f, 0.050f, 0.026f}, 0.25f, Tinted(t.main, 0.92f), t.main, t.accent);
			for (int k = 0; k < 2; ++k) {
				const FVector3 at = TorsoAt(rg, (0.075f + 0.045f * float(k)) * t.sw, y0 + 0.004f, m + 0.018f);
				AddFrustum(g, AvatarPart::Body, at - FVector3{0, 0.034f, 0}, at + FVector3{0, 0.020f, 0}, 0.015f, 0.015f, 10, Solid(k ? sdl3::Rgba(96, 176, 120) : sdl3::Rgba(190, 74, 84), MaterialType::Plastic, PatternType::None, {}, 0.15f));
				AddFrustum(g, AvatarPart::Body, at + FVector3{0, 0.020f, 0}, at + FVector3{0, 0.036f, 0}, 0.008f, 0.009f, 8, Solid(sdl3::Rgba(178, 140, 96)));
			}
		}
		if (shape == "holster") {
			const FVector3 at = side(1.f, -0.055f) + FVector3{0.030f, 0, 0};
			AddTaper(g, AvatarPart::Body, at - FVector3{0.026f, 0.115f, 0.050f}, at + FVector3{0.026f, 0.075f, 0.050f}, 0.8f, 0.55f, 1.f, 1.f, t.main);
			AddBoxC(g, AvatarPart::Body, at.x - 0.018f, 0.f, -0.075f, at.x + 0.018f, 0.075f, -0.030f, Solid(sdl3::Rgba(92, 60, 40)));
		}
	} else if (shape == "sash_belt") {
		t.Torso(by * 0.03f, by * 0.13f, m, t.main), t.Torso(by * 0.10f, by * 0.20f, m + 0.006f, Tinted(t.main, 0.92f));
		const FVector3 knot = side(-0.72f, by * 0.11f) + FVector3{0, 0, -(t.td * 0.72f)};
		AddEllipsoid(g, AvatarPart::Body, knot, {0.038f, 0.034f, 0.026f}, t.main, 10, 6);
		t.Tails(knot, 0.32f * rg.ll, 0.034f, 0.035f, t.accent, -0.03f, std::max(t.sway, 0.04f));
	} else {
		return false;
	}
	return true;
}

bool WearLegs(const Tailor &t, const std::string &shape) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const float m = t.margin * 0.55f + 0.004f, by = t.by;
	const auto hips = [&](float extra, const Paint &p) { t.Torso(0.f, by * 0.15f, extra, p), t.Torso(-0.02f, by * 0.02f, extra, p); };
	if (shape == "pants" || shape == "leggings_outer") {
		t.Legs(t.Leg(0.905f), rg.legTop, m, t.main), hips(m, t.main);
		for (const AvatarPart leg : kLegs) {
			const float fs = leg == AvatarPart::LegRight ? 1.f : -1.f;
			if (shape == "pants") {
				t.Hem(leg, t.Leg(0.885f), 0.032f, m + 0.007f, Tinted(t.main, 0.84f));
				const Ring r = PartRing(rg, leg, t.Leg(0.22f));
				if (t.Fine())
					AddBoxC(g, leg, fs * (r.hx + m) - 0.008f, t.Leg(0.34f), -0.045f, fs * (r.hx + m) + 0.012f, t.Leg(0.18f), 0.045f, Tinted(t.main, 0.90f)); // poche
			} else {
				std::vector<FVector3> pts;
				for (int i = 0; i < 7; ++i) {
					const Ring r = PartRing(rg, leg, t.Leg(0.05f + 0.13f * float(i)));
					pts.push_back({fs * (r.hx + m + 0.002f), r.y, r.cz});
				}
				AddStrand(g, leg, pts, {{fs, 0, 0}}, {0.014f}, 0.006f, t.accent);
			}
		}
	} else if (shape == "pants_baggy") { // braies bouffantes serrées sous le genou
		hips(m + 0.006f, t.main);
		for (const AvatarPart leg : kLegs) {
			std::vector<Ring> rings;
			static constexpr std::array<std::array<float, 2>, 8> kPuff{{{0.80f, 0.000f}, {0.77f, 0.018f}, {0.70f, 0.040f}, {0.58f, 0.042f}, {0.42f, 0.034f}, {0.26f, 0.020f}, {0.12f, 0.008f}, {0.f, 0.f}}};
			for (const auto &[at, puff] : kPuff) {
				Ring r = PartRing(rg, leg, t.Leg(at));
				r.hx += m + puff, r.hz += m + puff * 1.15f;
				rings.push_back(r);
			}
			LoftStyle st;
			st.folds = 0.035f, st.foldCount = 7;
			AddLoft(g, leg, rings, t.main, st);
			g.covers.push_back({uint8_t(leg), g.owner, t.Leg(0.80f), 0.f, m});
			t.Hem(leg, t.Leg(0.805f), 0.036f, m + 0.006f, t.accent);
		}
	} else if (shape == "shorts") {
		t.Legs(t.Leg(0.46f), rg.legTop, m + 0.008f, t.main), hips(m + 0.004f, t.main);
		for (const AvatarPart leg : kLegs)
			t.Hem(leg, t.Leg(0.455f), 0.028f, m + 0.015f, t.accent);
	} else if (shape == "skirt") {
		t.Skirt(by * 0.15f, -0.34f * rg.ll, 0.62f, m, 0.075f, t.main, t.sway * 1.2f, 11);
		t.Torso(by * 0.09f, by * 0.17f, m + 0.012f, t.accent);
	} else if (shape == "tasset") {
		t.Torso(0.f, by * 0.12f, m + 0.010f, t.accent);
		for (int k = 0; k < 8; ++k) { // lames articulées autour des hanches
			const float an = 2.f * kPi * (float(k) + 0.5f) / 8.f;
			Ring r = PartRing(rg, AvatarPart::Body, 0.f);
			r.hx += m + 0.020f, r.hz += m + 0.020f;
			const FVector3 at = RingPoint(r, an), out = FVector3{std::sin(an), 0, std::cos(an)};
			AddStrand(g, AvatarPart::Body, {at + FVector3{0, 0.03f, 0}, at + FVector3{0, -0.08f, 0} + out * 0.018f, at + FVector3{0, -0.19f, 0} + out * 0.045f}, {out}, {0.052f, 0.064f, 0.050f}, 0.010f, k % 2 ? t.main : Tinted(t.main, 0.90f), 0.f, 0.f, 4.f);
			AddEllipsoid(g, AvatarPart::Body, at + FVector3{0, 0.005f, 0} + out * 0.014f, FVector3(0.009f), t.accent, 6, 4);
		}
		t.Legs(t.Leg(0.50f), t.Leg(0.10f), m, Solid(sdl3::Rgba(74, 78, 86), MaterialType::Metallic, PatternType::Scales, sdl3::Rgba(44, 47, 54)));
	} else if (shape == "greaves") {
		t.Legs(t.Leg(0.89f), t.Leg(0.56f), m + 0.006f, t.main);
		for (const AvatarPart leg : kLegs) {
			const Ring knee = PartRing(rg, leg, t.Leg(0.50f));
			AddEllipsoid(g, leg, {0, knee.y, knee.cz - knee.hz * 0.45f}, {knee.hx + m + 0.012f, 0.060f, knee.hz * 0.75f + m}, Tinted(t.main, 1.06f), 12, 6);
			t.Hem(leg, t.Leg(0.57f), 0.022f, m + 0.014f, t.accent), t.Hem(leg, t.Leg(0.875f), 0.022f, m + 0.014f, t.accent);
			const Ring shin = PartRing(rg, leg, t.Leg(0.72f));
			AddStrand(g, leg, {{0, t.Leg(0.60f), shin.cz - shin.hz - m - 0.008f}, {0, t.Leg(0.72f), shin.cz - shin.hz - m - 0.012f}, {0, t.Leg(0.86f), shin.cz - shin.hz - m + 0.010f}}, {{0, 0, -1}}, {0.010f}, 0.010f, Tinted(t.main, 1.10f));
		}
	} else {
		return false;
	}
	return true;
}

bool WearFeet(const Tailor &t, const std::string &shape) {
	Geom &g = t.g;
	const RigGeom &rg = t.rg;
	const float m = t.margin * 0.5f + 0.008f, floor = rg.legBottom;
	const Paint sole = Solid(MixCol(t.main.color, sdl3::Rgba(28, 22, 20), 0.62f), MaterialType::Matte);
	for (const AvatarPart leg : kLegs) {
		const float fs = leg == AvatarPart::LegRight ? 1.f : -1.f, h = rg.legHalf;
		const auto tread = [&](float extra, const Paint &p) { // semelle débordante
			const float z = -0.34f * h - 0.010f;
			AddLoft(g, leg, {{floor - 0.002f, 0.78f * h + extra, 1.24f * h + extra + 0.01f, 0, z, 3.f}, {floor + 0.020f, 0.80f * h + extra, 1.27f * h + extra + 0.01f, 0, z, 3.f}}, p);
		};
		const Ring ankle = PartRing(rg, leg, t.Leg(0.84f));
		const auto toFront = [&](float at) { const Ring r = PartRing(rg, leg, t.Leg(at)); return FVector3{0, r.y, r.cz - r.hz - m}; };
		if (shape == "boots" || shape == "boots_high" || shape == "boots_fur" || shape == "boots_armored") {
			const bool tall = shape == "boots_high", fur = shape == "boots_fur", plate = shape == "boots_armored";
			const float top = tall ? 0.54f : 0.64f;
			AddFoot(g, leg, rg, m, t.main, 0.02f, 0.012f), tread(m + 0.004f, sole);
			AddShell(g, rg, leg, t.Leg(0.905f), t.Leg(top), m + 0.006f, t.main);
			g.covers.push_back({uint8_t(leg), g.owner, floor - 0.02f, t.Leg(0.88f), m});
			const Ring rim = PartRing(rg, leg, t.Leg(top));
			if (fur) {
				t.Fur(leg, {0, rim.y, rim.cz}, rim.hx + m + 0.006f, rim.hz + m + 0.006f, 0.036f, 11, t.FurPaint(t.accent.color));
				for (int k = 0; t.Fine() && k < 2; ++k)
					t.Hem(leg, t.Leg(0.74f + 0.07f * float(k)), 0.014f, m + 0.013f, t.dark);
			} else if (plate) {
				for (int k = 0; k < 3; ++k)
					t.Hem(leg, t.Leg(top + 0.02f + 0.085f * float(k)), 0.062f, m + 0.020f - 0.003f * float(k), k % 2 ? Tinted(t.main, 0.9f) : t.main);
				AddEllipsoid(g, leg, {0, floor + 0.052f, -1.30f * h}, {0.70f * h + m, 0.052f, 0.55f * h}, Tinted(t.main, 1.06f), 12, 6);
				t.Hem(leg, t.Leg(top), 0.020f, m + 0.026f, t.accent);
			} else { // revers évasé
				const float e = m + (tall ? 0.010f : 0.008f), drop = tall ? 0.075f : 0.048f, wide = tall ? 0.026f : 0.012f;
				AddLoft(g, leg, {{rim.y - drop, rim.hx + e + wide, rim.hz + e + wide, 0, rim.cz, 2.6f}, {rim.y - drop * 0.4f, rim.hx + e + wide * 0.8f, rim.hz + e + wide * 0.8f, 0, rim.cz, 2.6f}, {rim.y + 0.010f, rim.hx + e, rim.hz + e, 0, rim.cz, 2.6f}}, t.accent);
				t.Hem(leg, t.Leg(0.86f), 0.020f, m + 0.012f, t.dark); // sangle de cheville
				t.Buckle({fs * (ankle.hx + m + 0.012f), t.Leg(0.86f), ankle.cz - 0.01f}, 0.010f, 0.013f, t.Metal(), leg);
			}
		} else if (shape == "sneakers") {
			AddFoot(g, leg, rg, m, t.main, 0.015f, 0.014f), tread(m + 0.008f, Solid(sdl3::Rgba(238, 236, 230), MaterialType::Plastic));
			AddShell(g, rg, leg, t.Leg(0.90f), t.Leg(0.855f), m + 0.008f, t.accent);
			for (int k = 0; t.Fine() && k < 3; ++k) { // lacets
				const float z = (-0.62f - 0.26f * float(k)) * h, y = floor + 0.092f - 0.012f * float(k);
				AddStrand(g, leg, {{-0.034f, y - 0.004f, z}, {0, y + 0.006f, z}, {0.034f, y - 0.004f, z}}, {{0, 1, -0.4f}}, {0.006f}, 0.005f, Solid(sdl3::Rgba(240, 238, 232), MaterialType::Fabric));
			}
		} else if (shape == "sandals") {
			tread(0.006f, t.main);
			for (const float z : {-1.05f, -0.45f})
				AddStrand(g, leg, {{-0.80f * h, floor + 0.022f, z * h}, {-0.62f * h, floor + 0.074f + 0.02f * (z + 1.05f), z * h}, {0, floor + 0.088f + 0.03f * (z + 1.05f), z * h}, {0.62f * h, floor + 0.074f + 0.02f * (z + 1.05f), z * h}, {0.80f * h, floor + 0.022f, z * h}}, {{0, 1, 0}}, {0.016f}, 0.007f, t.accent);
			t.Hem(leg, t.Leg(0.86f), 0.022f, 0.010f, t.accent);
			for (int k = 0; k < 2; ++k)
				t.Hem(leg, t.Leg(0.78f - 0.09f * float(k)), 0.013f, 0.008f, t.accent);
		} else if (shape == "tabi") {
			AddFoot(g, leg, rg, m * 0.8f, t.main, 0.f, 0.008f), tread(0.004f, sole);
			AddShell(g, rg, leg, t.Leg(0.90f), t.Leg(0.72f), m, t.main);
			AddStrand(g, leg, {{fs * -0.018f, floor + 0.078f, -0.95f * h}, {fs * -0.020f, floor + 0.060f, -1.32f * h}, {fs * -0.020f, floor + 0.022f, -1.60f * h - m}}, {{0, 0.5f, -1}}, {0.005f}, 0.006f, sole); // orteil séparé
			for (int k = 0; k < 2; ++k)
				t.Hem(leg, t.Leg(0.75f + 0.07f * float(k)), 0.015f, m + 0.007f, t.accent);
		} else {
			return false;
		}
		(void)toFront;
	}
	return true;
}

} // namespace

bool SculptPart(Geom &g, const Appearance &a, const AvatarLayer &l, const PartDef &def, const RigGeom &rg, float margin, float sway, float phase) {
	if (!g.soft && !def.profiled)
		return false;
	Tailor t{g, a, rg, MakePaint(a, l.mainRole, l.accentRole), MakePaint(a, l.accentRole, l.mainRole), {}, margin, sway, phase, rg.bodyTop, rg.headH, rg.hs, rg.sw, rg.TorsoDepth()};
	t.dark = Tinted(t.main, 0.74f);
	switch (def.slot) {
	case Slot::Head: return WearHead(t, def.shape);
	case Slot::Face: return WearFace(t, def.shape);
	case Slot::Neck: return WearNeck(t, def.shape);
	case Slot::Torso:
	case Slot::Underlay: return WearTorso(t, def.shape);
	case Slot::Back: return WearBack(t, def.shape, def);
	case Slot::Hands: return WearHands(t, def.shape);
	case Slot::Belt: return WearBelt(t, def.shape);
	case Slot::Legs: return WearLegs(t, def.shape);
	case Slot::Feet: return WearFeet(t, def.shape);
	default: return false;
	}
}

// ── Attaches ─────────────────────────────────────────────────────────────────

bool SculptSocket(Geom &g, const Appearance &a, const SocketAttachment &s, const RigGeom &rg) {
	const std::string &shape = s.shape;
	const bool modern = shape == "lute" || shape == "bedroll" || shape == "dagger" || shape == "scrolls" || shape == "flower";
	if (!g.soft && !modern)
		return false;
	const Paint main = MakePaint(a, s.role, "secondary"), accent = MakePaint(a, "accent", s.role), leather = MakePaint(a, "leather", "secondary"), metal = MakePaint(a, "metal", "secondary");
	const Paint wood = Solid(sdl3::Rgba(132, 88, 54), MaterialType::Matte, PatternType::None, sdl3::Rgba(96, 62, 38), 0.7f), pale = Solid(sdl3::Rgba(206, 164, 106), MaterialType::Matte);
	const float by = rg.bodyTop, bz = rg.TorsoDepth() + 0.105f;
	const BoneId body = AvatarPart::Body;
	const Ring hip = PartRing(rg, AvatarPart::Body, by * 0.08f);
	const size_t first = g.quads.size();
	if (shape == "sword" || shape == "dagger") {
		const float k = shape == "dagger" ? 0.42f : 1.f, w = shape == "dagger" ? 0.6f : 1.f;
		AddStrand(g, body, {{0, 0.10f * k, 0}, {0, 0.f, 0}, {0, -0.40f * k, 0}, {0, -0.62f * k, 0}, {0, -0.68f * k, 0}}, {{0, 0, 1}}, {0.036f * w, 0.038f * w, 0.034f * w, 0.026f * w, 0.006f}, 0.016f * w, leather); // fourreau
		AddFrustum(g, body, {0, 0.085f * k, 0}, {0, 0.115f * k, 0}, 0.044f * w, 0.042f * w, 8, main, 0.5f);
		AddFrustum(g, body, {0, -0.60f * k, 0}, {0, -0.69f * k, 0}, 0.034f * w, 0.012f * w, 8, main, 0.55f);
		AddStrand(g, body, {{-0.11f * w, 0.150f * k, 0}, {-0.05f * w, 0.130f * k, 0}, {0, 0.132f * k, 0}, {0.05f * w, 0.130f * k, 0}, {0.11f * w, 0.150f * k, 0}}, {{0, 0, 1}}, {0.014f * w, 0.012f * w, 0.018f * w, 0.012f * w, 0.014f * w}, 0.014f * w, accent); // garde
		AddFrustum(g, body, {0, 0.13f * k, 0}, {0, 0.13f * k + 0.15f * w, 0}, 0.015f * w, 0.013f * w, 8, leather);
		AddEllipsoid(g, body, {0, 0.14f * k + 0.165f * w, 0}, FVector3(0.024f * w), accent, 8, 5);
		if (shape == "dagger")
			TransformFrom(g, first, {0.30f, 0.f, -0.10f}, {hip.hx + 0.055f, by * 0.02f, 0.02f});
		else
			TransformFrom(g, first, {0, 0, -0.60f}, {0.13f * rg.sw, by * 0.80f, bz + 0.03f});
	} else if (shape == "axe") {
		AddFrustum(g, body, {0, -0.52f, 0}, {0, 0.36f, 0}, 0.018f, 0.015f, 8, wood);
		AddFrustum(g, body, {0, -0.46f, 0}, {0, -0.30f, 0}, 0.021f, 0.021f, 8, leather);
		AddEllipsoid(g, body, {0, -0.53f, 0}, FVector3(0.024f), metal, 8, 5);
		for (int side = -1; side <= 1; side += 2) { // deux lames en croissant
			const float fs = float(side);
			AddStrand(g, body, {{fs * 0.015f, 0.27f, 0}, {fs * 0.08f, 0.275f, 0}, {fs * 0.145f, 0.28f, 0}, {fs * 0.175f, 0.28f, 0}}, {{0, 0, 1}}, {0.040f, 0.052f, 0.115f, 0.135f}, 0.014f, main);
		}
		AddFrustum(g, body, {0, 0.22f, 0}, {0, 0.34f, 0}, 0.030f, 0.030f, 8, accent);
		TransformFrom(g, first, {0, 0, 0.55f}, {-0.02f, by * 0.56f, bz + 0.03f});
	} else if (shape == "staff") {
		AddStrand(g, body, {{0.01f, -0.72f, 0}, {-0.012f, -0.35f, 0}, {0.012f, 0.05f, 0}, {-0.008f, 0.40f, 0}, {0.004f, 0.55f, 0}}, {{0, 0, 1}}, {0.014f, 0.018f, 0.017f, 0.020f, 0.024f}, 0.020f, wood, 0.f, 0.f, 2.f);
		for (int k = 0; k < 3; ++k) { // griffes qui tiennent l'orbe
			const float an = float(k) * 2.094f;
			const FVector3 o{std::cos(an), 0, std::sin(an)};
			AddStrand(g, body, {FVector3{0, 0.52f, 0}, FVector3{0, 0.58f, 0} + o * 0.055f, FVector3{0, 0.66f, 0} + o * 0.058f, FVector3{0, 0.72f, 0} + o * 0.026f}, {o}, {0.014f, 0.012f, 0.010f, 0.002f}, 0.010f, wood, 0.f, 0.f, 2.f);
		}
		AddEllipsoid(g, body, {0, 0.635f, 0}, FVector3(0.045f), Glow(a, 2.f), 12, 8);
		AddFrustum(g, body, {0, 0.44f, 0}, {0, 0.47f, 0}, 0.028f, 0.028f, 10, main);
		TransformFrom(g, first, {0, 0, -0.32f}, {0.03f, by * 0.55f, bz + 0.03f});
	} else if (shape == "shield") { // rondache de bois cerclée
		const FVector3 c{0, by * 0.56f, bz + 0.02f};
		AddFrustum(g, body, c, c + FVector3{0, 0, 0.022f}, 0.235f, 0.225f, 20, wood);
		AddFrustum(g, body, c + FVector3{0, 0, 0.020f}, c + FVector3{0, 0, 0.042f}, 0.215f, 0.12f, 20, accent);
		AddHoop(g, body, c + FVector3{0, 0, 0.012f}, 0.232f, 0.018f, main, {kPi * 0.5f, 0, 0}, 24);
		AddEllipsoid(g, body, c + FVector3{0, 0, 0.040f}, {0.066f, 0.066f, 0.040f}, main, 12, 7);
		for (int k = 0; g.lod == 0 && k < 8; ++k)
			AddEllipsoid(g, body, c + FVector3{std::cos(float(k) * kPi / 4.f + 0.39f) * 0.232f, std::sin(float(k) * kPi / 4.f + 0.39f) * 0.232f, 0.030f}, FVector3(0.012f), Tinted(main, 1.1f), 6, 4);
	} else if (shape == "lantern" || shape == "shoulder_lantern") {
		AddFrustum(g, body, {0, -0.065f, 0}, {0, -0.045f, 0}, 0.046f, 0.042f, 10, metal);
		AddFrustum(g, body, {0, 0.045f, 0}, {0, 0.075f, 0}, 0.044f, 0.016f, 10, metal);
		AddEllipsoid(g, body, {0, 0.f, 0}, {0.030f, 0.044f, 0.030f}, Glow(a, 2.2f), 10, 6);
		for (int k = 0; k < 4; ++k) {
			const float an = float(k) * kPi * 0.5f + 0.785f;
			AddFrustum(g, body, {std::cos(an) * 0.038f, -0.05f, std::sin(an) * 0.038f}, {std::cos(an) * 0.038f, 0.05f, std::sin(an) * 0.038f}, 0.0045f, 0.0045f, 5, metal);
		}
		AddHoop(g, body, {0, 0.088f, 0}, 0.018f, 0.004f, metal, {kPi * 0.5f, 0, 0}, 12);
		TransformFrom(g, first, {}, shape == "lantern" ? FVector3{hip.hx + 0.075f, -0.035f, -0.045f} : FVector3{-(0.25f * rg.sw + rg.armHalf), by + 0.105f, 0.f});
	} else if (shape == "potion") {
		Paint flask = Solid(PaletteAt(a, "accent").color, MaterialType::Plastic, PatternType::VerticalGradient, Shade(PaletteAt(a, "accent").color, 0.55f), 0.1f);
		AddEllipsoid(g, body, {0, -0.01f, 0}, {0.044f, 0.044f, 0.044f}, flask, 12, 8);
		AddFrustum(g, body, {0, 0.026f, 0}, {0, 0.066f, 0}, 0.017f, 0.015f, 10, flask);
		AddFrustum(g, body, {0, 0.062f, 0}, {0, 0.084f, 0}, 0.014f, 0.016f, 8, pale);
		AddHoop(g, body, {0, 0.040f, 0}, 0.018f, 0.005f, leather, {}, 10);
		TransformFrom(g, first, {0, 0, 0.12f}, {-(hip.hx + 0.065f), -0.015f, -0.05f});
	} else if (shape == "scrolls") {
		for (int k = 0; k < 3; ++k) {
			const FVector3 at{0.f, 0.02f * float(k % 2), -0.045f + 0.045f * float(k)}, up{0.f, 0.085f, 0.f};
			AddFrustum(g, body, at - up, at + up, 0.021f, 0.021f, 10, Tinted(Solid(sdl3::Rgba(230, 212, 170), MaterialType::Matte), 1.f - 0.06f * float(k)));
			for (int e = -1; e <= 1; e += 2)
				AddFrustum(g, body, at + up * float(e), at + up * (float(e) * 1.18f), 0.010f, 0.012f, 8, wood);
			AddFrustum(g, body, at - FVector3{0, 0.012f, 0}, at + FVector3{0, 0.012f, 0}, 0.0235f, 0.0235f, 10, main);
		}
		TransformFrom(g, first, {0.12f, 0, 0.08f}, {-(hip.hx + 0.045f), -0.01f, 0.f});
	} else if (shape == "lute") {
		AddEllipsoid(g, body, {0, -0.16f, 0}, {0.135f, 0.175f, 0.075f}, wood, 16, 10);
		AddFrustum(g, body, {0, -0.16f, 0.028f}, {0, -0.16f, 0.036f}, 0.125f, 0.124f, 18, pale, 1.3f);
		AddFrustum(g, body, {0, -0.13f, 0.034f}, {0, -0.13f, 0.040f}, 0.036f, 0.034f, 14, Solid(sdl3::Rgba(48, 32, 24)));
		AddHoop(g, body, {0, -0.13f, 0.038f}, 0.040f, 0.005f, accent, {kPi * 0.5f, 0, 0}, 16);
		AddTaper(g, body, {-0.020f, -0.02f, 0.012f}, {0.020f, 0.36f, 0.040f}, 1.f, 1.f, 0.8f, 0.9f, Tinted(wood, 0.8f));
		AddTaper(g, body, {-0.028f, 0.35f, -0.010f}, {0.028f, 0.45f, 0.026f}, 0.8f, 1.f, 1.f, 0.8f, wood);
		AddBoxC(g, body, -0.040f, -0.265f, 0.030f, 0.040f, -0.250f, 0.048f, Tinted(wood, 0.7f));
		for (int k = 0; g.lod == 0 && k < 4; ++k) {
			const float x = (float(k) - 1.5f) * 0.0085f;
			AddFrustum(g, body, {x * 1.8f, -0.255f, 0.050f}, {x, 0.36f, 0.044f}, 0.0018f, 0.0018f, 5, Solid(sdl3::Rgba(236, 228, 206), MaterialType::Plastic));
			AddEllipsoid(g, body, {k % 2 ? 0.036f : -0.036f, 0.375f + 0.030f * float(k / 2), 0.006f}, {0.014f, 0.007f, 0.007f}, accent, 6, 4);
		}
		TransformFrom(g, first, {0, 0, 0.62f}, {0.03f, by * 0.60f, bz + 0.055f});
	} else if (shape == "bedroll") {
		const float y = by * 0.16f, half = 0.225f * rg.sw, r = 0.068f;
		AddFrustum(g, body, {-half, y, bz + 0.035f}, {half, y, bz + 0.035f}, r, r, 16, main);
		for (int side = -1; side <= 1; side += 2) {
			AddFrustum(g, body, {float(side) * half, y, bz + 0.035f}, {float(side) * (half + 0.004f), y, bz + 0.035f}, r * 0.66f, r * 0.60f, 12, Tinted(main, 0.72f));
			AddFrustum(g, body, {float(side) * (half + 0.003f), y, bz + 0.035f}, {float(side) * (half + 0.007f), y, bz + 0.035f}, r * 0.32f, r * 0.28f, 10, Tinted(main, 1.1f));
			AddFrustum(g, body, {float(side) * half * 0.55f - 0.011f, y, bz + 0.035f}, {float(side) * half * 0.55f + 0.011f, y, bz + 0.035f}, r * 1.07f, r * 1.07f, 16, leather);
		}
	} else if (shape == "flower") { // fleur piquée au-dessus de l'oreille
		const FVector3 at = HeadPoint(rg, kPi - 1.18f, rg.headH * 0.70f, 0.052f * rg.hs), out = HeadOut(rg, kPi - 1.18f, rg.headH * 0.70f);
		const FVector3 u = FVector3{0, 1, 0}.Cross(out).Normalized(), v = out.Cross(u);
		for (int k = 0; k < 6; ++k) {
			const float an = float(k) * kPi / 3.f;
			AddEllipsoid(g, AvatarPart::Head, at + (u * std::cos(an) + v * std::sin(an)) * (0.034f * rg.hs), FVector3(0.024f * rg.hs), Tinted(main, k % 2 ? 0.93f : 1.05f), 8, 5);
		}
		AddEllipsoid(g, AvatarPart::Head, at + out * (0.012f * rg.hs), FVector3(0.019f * rg.hs), Solid(sdl3::Rgba(244, 204, 92)), 8, 5);
		for (int side = -1; side <= 1; side += 2)
			AddStrand(g, AvatarPart::Head, {at, at + u * (float(side) * 0.05f * rg.hs) - v * (0.02f * rg.hs), at + u * (float(side) * 0.095f * rg.hs) - v * (0.05f * rg.hs)}, {out}, {0.008f * rg.hs, 0.022f * rg.hs, 0.001f}, 0.005f * rg.hs, Solid(sdl3::Rgba(82, 130, 70), MaterialType::Fabric));
	} else if (shape == "pet_cat" || shape == "pet_bird") {
		const float side = s.socket == "shoulder_left" ? -1.f : 1.f;
		const Paint dark = Solid(sdl3::Rgba(24, 20, 26)), shine = Solid(PaletteAt(a, "eyes").color, MaterialType::Plastic);
		if (shape == "pet_cat") {
			AddEllipsoid(g, body, {0, 0.075f, 0.025f}, {0.062f, 0.078f, 0.080f}, main, 12, 8);
			AddEllipsoid(g, body, {0, 0.175f, -0.035f}, {0.060f, 0.052f, 0.052f}, main, 12, 8);
			AddEllipsoid(g, body, {0, 0.158f, -0.080f}, {0.026f, 0.018f, 0.016f}, Tinted(main, 1.25f), 8, 5);
			AddEllipsoid(g, body, {0, 0.167f, -0.095f}, {0.007f, 0.005f, 0.005f}, Solid(sdl3::Rgba(222, 140, 140)), 6, 4);
			for (int e = -1; e <= 1; e += 2) {
				const float fe = float(e);
				AddFrustum(g, body, {fe * 0.034f, 0.205f, -0.030f}, {fe * 0.046f, 0.262f, -0.030f}, 0.026f, 0.f, 6, main, 0.6f);
				AddEllipsoid(g, body, {fe * 0.025f, 0.184f, -0.080f}, {0.012f, 0.013f, 0.008f}, shine, 8, 5);
				AddEllipsoid(g, body, {fe * 0.025f, 0.184f, -0.087f}, {0.004f, 0.010f, 0.003f}, dark, 6, 4);
				AddFrustum(g, body, {fe * 0.030f, 0.002f, -0.055f}, {fe * 0.030f, 0.080f, -0.030f}, 0.016f, 0.022f, 8, main);
			}
			AddStrand(g, body, {{0, 0.03f, 0.09f}, {side * 0.07f, 0.01f, 0.13f}, {side * 0.12f, 0.06f, 0.12f}, {side * 0.13f, 0.13f, 0.10f}}, {{0, 1, 0}}, {0.018f, 0.017f, 0.016f, 0.010f}, 0.017f, Tinted(main, 0.85f), 0.f, 0.f, 2.f);
		} else {
			const Paint belly = Tinted(main, 1.2f);
			AddEllipsoid(g, body, {0, 0.080f, 0.01f}, {0.046f, 0.062f, 0.060f}, main, 12, 8);
			AddEllipsoid(g, body, {0, 0.074f, -0.016f}, {0.036f, 0.046f, 0.042f}, belly, 10, 6);
			AddEllipsoid(g, body, {0, 0.155f, -0.018f}, {0.040f, 0.038f, 0.040f}, main, 12, 8);
			AddFrustum(g, body, {0, 0.150f, -0.050f}, {0, 0.142f, -0.088f}, 0.014f, 0.f, 6, Solid(sdl3::Rgba(236, 170, 70), MaterialType::Plastic), 0.8f);
			for (int e = -1; e <= 1; e += 2) {
				const float fe = float(e);
				AddEllipsoid(g, body, {fe * 0.030f, 0.162f, -0.038f}, FVector3(0.009f), dark, 6, 4);
				AddStrand(g, body, {{fe * 0.040f, 0.115f, -0.01f}, {fe * 0.052f, 0.080f, 0.03f}, {fe * 0.034f, 0.035f, 0.090f}}, {{fe, 0, 0}}, {0.022f, 0.034f, 0.004f}, 0.010f, accent);
				AddFrustum(g, body, {fe * 0.018f, 0.f, 0}, {fe * 0.018f, 0.028f, 0}, 0.005f, 0.005f, 5, Solid(sdl3::Rgba(226, 158, 66)));
			}
			AddStrand(g, body, {{0, 0.06f, 0.055f}, {0, 0.035f, 0.11f}, {0, 0.015f, 0.155f}}, {{0, 1, 0.3f}}, {0.016f, 0.026f, 0.022f}, 0.006f, Tinted(main, 0.8f));
			AddStrand(g, body, {{0, 0.185f, -0.02f}, {0, 0.215f, 0.f}, {0, 0.225f, 0.035f}}, {{1, 0, 0}}, {0.012f, 0.012f, 0.001f}, 0.006f, accent);
		}
		TransformFrom(g, first, {}, {side * (0.25f * rg.sw + rg.armHalf * 0.75f), by + 0.012f, 0.f});
	} else if (shape == "badge") {
		const float x = 0.095f * rg.sw, y = by * 0.78f;
		const FVector3 at = TorsoAt(rg, x, y, 0.050f);
		AddFrustum(g, body, at + FVector3{0, 0, 0.010f}, at - FVector3{0, 0, 0.004f}, 0.036f, 0.034f, 14, main);
		AddHoop(g, body, at - FVector3{0, 0, 0.004f}, 0.034f, 0.005f, Tinted(main, 1.12f), {kPi * 0.5f, 0, 0}, 16);
		for (int k = 0; k < 5; ++k) { // étoile
			const float an = float(k) * kPi * 0.4f + kPi * 0.5f;
			AddStrand(g, body, {at - FVector3{0, 0, 0.007f}, at + FVector3{std::cos(an) * 0.026f, std::sin(an) * 0.026f, -0.007f}}, {{0, 0, -1}}, {0.010f, 0.001f}, 0.004f, accent);
		}
	} else if (shape == "book") {
		const Paint paper = Solid(sdl3::Rgba(232, 220, 190));
		AddBoxC(g, body, -0.030f, -0.082f, -0.062f, 0.030f, 0.082f, 0.052f, paper);
		for (int side = -1; side <= 1; side += 2)
			AddBoxC(g, body, float(side) * 0.034f - 0.008f, -0.090f, -0.070f, float(side) * 0.034f + 0.008f, 0.090f, 0.060f, main);
		AddBoxC(g, body, -0.040f, -0.090f, 0.050f, 0.040f, 0.090f, 0.066f, Tinted(main, 0.85f));
		AddEllipsoid(g, body, {-0.043f, 0.f, 0.f}, {0.006f, 0.026f, 0.026f}, accent, 10, 5);
		AddBoxC(g, body, -0.045f, 0.010f, -0.078f, 0.045f, 0.030f, -0.060f, metal);
		TransformFrom(g, first, {0.f, 0.f, 0.10f}, {-(hip.hx + 0.060f), -0.03f, -0.02f});
	} else {
		return false;
	}
	// Les attaches tournées ne sont plus des boîtes droites : elles ne cachent rien.
	std::erase_if(g.solids, [&](const Geom::Block &b) { return b.owner == g.owner; });
	return true;
}

} // namespace voxelia::avatar::build
