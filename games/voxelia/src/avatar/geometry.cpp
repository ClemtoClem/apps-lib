#include "voxelia/avatar/geometry.hpp"
#include <map>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <sdl3/render/canvas.hpp>

#include "build.hpp"
#include "voxelia/avatar/marks.hpp"
#include "voxelia/avatar/piece.hpp"

namespace voxelia::avatar {

using voxel::AvatarPart;

namespace build {

sdl3::Color Shade(sdl3::Color c, float f, uint8_t alpha) {
	const auto s = [f](uint8_t v) { return uint8_t(std::clamp(int(std::lround(float(v) * f)), 0, 255)); };
	return sdl3::Rgba(s(c.r), s(c.g), s(c.b), alpha ? alpha : c.a);
}
sdl3::Color MixCol(sdl3::Color a, sdl3::Color b, float t) {
	t = std::clamp(t, 0.f, 1.f);
	const auto m = [t](uint8_t x, uint8_t y) { return uint8_t(std::lround(float(x) + float(int(y) - int(x)) * t)); };
	return sdl3::Rgba(m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 255);
}

Paint MakePaint(const Appearance &a, std::string_view mainRole, std::string_view accentRole) {
	const PaletteEntry &m = PaletteAt(a, mainRole);
	Paint p;
	p.color = m.color;
	p.alt = PaletteAt(a, accentRole).color;
	p.mat = m.material;
	p.pattern = m.pattern;
	p.roughness = m.roughness;
	p.emission = m.emission;
	if (m.material == MaterialType::Matte || m.material == MaterialType::Fabric)
		p.grain = mainRole == "skin" && m.pattern == PatternType::None ? Grain::Skin : mainRole == "hair" ? Grain::Hair : mainRole == "leather" ? Grain::Leather : Grain::Plain;
	return p;
}

Paint Solid(sdl3::Color c, MaterialType mat, PatternType pat, sdl3::Color alt, float rough, float emit) {
	Paint p;
	p.color = c;
	p.alt = alt.a ? alt : Shade(c, 0.72f);
	p.mat = mat;
	p.pattern = pat;
	p.roughness = rough;
	p.emission = emit;
	return p;
}
Paint Glow(const Appearance &a, float emit) {
	const sdl3::Color c = PaletteAt(a, "glow").color;
	return Solid(c, MaterialType::Emissive, PatternType::None, c, 0.2f, emit);
}

Paint HairPaint(const Face &f, float shade) {
	Paint p = Solid(Shade(f.hairColor, shade), MaterialType::Matte, PatternType::None, Shade(f.hairColor, shade * 0.7f), 0.75f);
	p.grain = Grain::Hair;
	return p;
}
Paint Tinted(Paint p, float shade) {
	p.color = Shade(p.color, shade), p.alt = Shade(p.alt, shade);
	return p;
}

// ── Faces ───────────────────────────────────────────────────────────────────

Quad &AddQuad(Geom &g, BoneId bone, const std::array<FVector3, 4> &pts, const Paint &paint) {
	Quad q;
	q.p = pts;
	q.paint = paint;
	q.bone = bone.v;
	q.group = g.group;
	q.detail = g.detail;
	q.face = g.face;
	g.quads.push_back(q);
	g.owners.push_back(g.owner);
	return g.quads.back();
}

/// Quad plat sur une face avant (normale −Z) : les sommets sont remis dans le bon sens.
void AddFrontPoly(Geom &g, BoneId bone, FVector3 a, FVector3 b, FVector3 c, FVector3 d, const Paint &paint) {
	std::array<FVector3, 4> pts{a, b, c, d};
	if ((b - a).Cross(c - a).z > 0.f)
		std::swap(pts[1], pts[3]);
	AddQuad(g, bone, pts, paint);
}

/// Chaîne verticale partagée par les morceaux d'une même pièce qui ont la même phase.
int SoftChain(Geom &g, BoneId bone, const FVector3 &top, const FVector3 &bottom, float phase) {
	for (const auto &[ph, id] : g.softChains)
		if (std::fabs(ph - phase) < 1e-4f && g.chains[size_t(id)].bone == bone.v)
			return id;
	Chain c;
	c.bone = bone.v;
	c.nodes = 5;
	for (int i = 0; i < 5; ++i)
		c.rest[size_t(i)] = top + (bottom - top) * (float(i) / 4.f);
	c.stiffness = g.stiffness;
	c.damping = g.damping;
	c.phase = phase;
	const float z = (top.z + bottom.z) * 0.5f;
	c.keepOut = bone.v == uint8_t(AvatarPart::Head) ? int8_t(z > 0.05f ? 1 : 0) : int8_t(z > 0.05f ? 1 : z < -0.05f ? -1 : 0);
	g.chains.push_back(c);
	g.softChains.emplace_back(phase, int(g.chains.size()) - 1);
	return int(g.chains.size()) - 1;
}

/// Boîte dont le bas et le haut peuvent être plus étroits ; souple si `sway` > 0.
void AddTaper(Geom &g, BoneId bone, FVector3 mn, FVector3 mx, float bottomX, float bottomZ, float topX, float topZ, const Paint &paint,
			  float sway, uint8_t faceMask, float phase) {
	if (mn.x > mx.x) std::swap(mn.x, mx.x);
	if (mn.y > mx.y) std::swap(mn.y, mx.y);
	if (mn.z > mx.z) std::swap(mn.z, mx.z);
	const FVector3 c = (mn + mx) * 0.5f, h = (mx - mn) * 0.5f;
	const bool soft = g.soft && g.lod == 0 && faceMask == 0x3F;
	const float bevel = soft ? std::min(0.38f * std::min({h.x, h.y, h.z}), 0.03f) : 0.f;
	const int rows = sway > 0.f && mx.y - mn.y > 0.12f ? 4 : 1;
	int chain = -1;
	if (sway > 0.f)
		chain = SoftChain(g, bone, {c.x, mx.y, c.z}, {c.x, mn.y, c.z}, phase);
	const auto corner = [&](float sx, float t, float sz) { // t : 0 en bas, 1 en haut
		const float kx = bottomX + (topX - bottomX) * t, kz = bottomZ + (topZ - bottomZ) * t;
		return FVector3{c.x + sx * h.x * kx, mn.y + (mx.y - mn.y) * t, c.z + sz * h.z * kz};
	};
	const auto add = [&](const std::array<FVector3, 4> &pts, const std::array<FVector3, 4> *normals = nullptr) {
		Quad &q = AddQuad(g, bone, pts, paint);
		if (normals)
			q.n = *normals, q.smooth = true;
		if (chain >= 0) {
			const Chain &ch = g.chains[size_t(chain)];
			const float top = ch.rest[0].y, len = std::max(top - ch.rest[ch.nodes - 1].y, 0.01f);
			q.chain = int16_t(chain);
			q.gain = std::min(1.f, sway / 0.07f);
			for (size_t i = 0; i < 4; ++i)
				q.t[i] = std::clamp((top - pts[i].y) / len, 0.f, 1.f);
		}
	};
	if (bevel > 0.002f) {
		// Boîte biseautée : les grandes faces restent planes, les biseaux passent d'une normale à l'autre.
		const float bx = bevel / h.x, bz = bevel / h.z, by = bevel / (mx.y - mn.y);
		const std::array<std::array<float, 2>, 8> o{{{1 - bx, 1}, {1, 1 - bz}, {1, -1 + bz}, {1 - bx, -1}, {-1 + bx, -1}, {-1, -1 + bz}, {-1, 1 - bz}, {-1 + bx, 1}}};
		static constexpr std::array<std::array<float, 2>, 8> kSide{{{0, 1}, {1, 0}, {1, 0}, {0, -1}, {0, -1}, {-1, 0}, {-1, 0}, {0, 1}}};
		std::vector<float> levels{0.f, by};
		for (int r = 1; r < rows; ++r)
			levels.push_back(float(r) / float(rows));
		levels.push_back(1.f - by), levels.push_back(1.f);
		const size_t last = levels.size() - 1;
		const auto point = [&](size_t row, size_t k) {
			const auto &c2 = o[k % 8];
			const bool cap = row == 0 || row == last;
			return corner(cap ? std::clamp(c2[0], -1 + bx, 1 - bx) : c2[0], levels[row], cap ? std::clamp(c2[1], -1 + bz, 1 - bz) : c2[1]);
		};
		const auto normal = [&](size_t row, size_t k) {
			return row == 0 ? FVector3{0, -1, 0} : row == last ? FVector3{0, 1, 0} : FVector3{kSide[k % 8][0], 0, kSide[k % 8][1]};
		};
		for (size_t r = 0; r < last; ++r)
			for (size_t k = 0; k < 8; ++k) {
				const bool corner8 = k % 2 == 0; // pan coupé : un triangle contre le dessus et le dessous
				std::array<FVector3, 4> pts{point(r, k), point(r, k + 1), point(r + 1, k + 1), point(r + 1, k)}, n{normal(r, k), normal(r, k + 1), normal(r + 1, k + 1), normal(r + 1, k)};
				if (corner8 && r == 0)
					pts = {pts[0], pts[2], pts[3], pts[3]}, n = {n[0], n[2], n[3], n[3]};
				else if (corner8 && r + 1 == last)
					pts = {pts[0], pts[1], pts[2], pts[2]}, n = {n[0], n[1], n[2], n[2]};
				add(pts, &n);
			}
		add({point(last, 0), point(last, 2), point(last, 4), point(last, 6)});
		add({point(0, 6), point(0, 4), point(0, 2), point(0, 0)});
		++g.boxes;
		if (chain < 0 && paint.mat != MaterialType::Glass && paint.color.a > 200 && bottomX == 1.f && topX == 1.f && bottomZ == 1.f && topZ == 1.f)
			g.solids.push_back({bone.v, g.owner, mn + FVector3(bevel * 0.5f), mx - FVector3(bevel * 0.5f)});
		return;
	}
	for (int r = 0; r < rows; ++r) {
		const float a = float(r) / float(rows), b = float(r + 1) / float(rows);
		if (faceMask & 1) add({corner(1, a, 1), corner(1, a, -1), corner(1, b, -1), corner(1, b, 1)});
		if (faceMask & 2) add({corner(-1, a, -1), corner(-1, a, 1), corner(-1, b, 1), corner(-1, b, -1)});
		if (faceMask & 16) add({corner(-1, a, 1), corner(1, a, 1), corner(1, b, 1), corner(-1, b, 1)});
		if (faceMask & 32) add({corner(1, a, -1), corner(-1, a, -1), corner(-1, b, -1), corner(1, b, -1)});
	}
	if (faceMask & 4) add({corner(-1, 1, -1), corner(-1, 1, 1), corner(1, 1, 1), corner(1, 1, -1)});
	if (faceMask & 8) add({corner(-1, 0, 1), corner(-1, 0, -1), corner(1, 0, -1), corner(1, 0, 1)});
	++g.boxes;
	if (chain < 0 && paint.mat != MaterialType::Glass && paint.color.a > 200 && bottomX == 1.f && topX == 1.f && bottomZ == 1.f && topZ == 1.f)
		g.solids.push_back({bone.v, g.owner, mn, mx});
}

void AddBoxC(Geom &g, BoneId bone, float x0, float y0, float z0, float x1, float y1, float z1, const Paint &paint, float sway,
			 uint8_t faceMask, float phase) {
	AddTaper(g, bone, {x0, y0, z0}, {x1, y1, z1}, 1.f, 1.f, 1.f, 1.f, paint, sway, faceMask, phase);
}

// ── Volumes ronds, coniques et triangulaires ─────────────────────────────────

/// Repère perpendiculaire à un axe : `u` × `v` = axe.
void Basis(const FVector3 &axis, FVector3 &u, FVector3 &v) {
	const FVector3 ref = std::fabs(axis.y) > 0.9f ? FVector3{1, 0, 0} : FVector3{0, 1, 0};
	u = ref.Cross(axis).Normalized();
	v = axis.Cross(u);
}

/// Tronc de `a` (rayon `ra`) à `b` (rayon `rb`). 3 côtés : prisme ; 4 : pyramide ; `rb` = 0 : pointe.
void AddFrustum(Geom &g, BoneId bone, FVector3 a, FVector3 b, float ra, float rb, int sides, const Paint &paint, float squash,
				float spin, bool capA, bool capB) {
	const FVector3 d = b - a;
	if (d.LengthSq() < 1e-10f)
		return;
	FVector3 u, v;
	const FVector3 axis = d.Normalized();
	Basis(axis, u, v);
	const bool smooth = g.soft && sides >= 5;
	if (g.soft && sides >= 6)
		sides = g.lod == 0 ? std::max(sides, 12) : g.lod == 1 ? 8 : 6;
	const float slope = (ra - rb) / d.Length();
	const auto normal = [&](float i) {
		const float ang = spin + 2.f * kPi * i / float(sides);
		return (u * std::cos(ang) + v * (std::sin(ang) / std::max(squash, 0.05f)) + axis * slope).Normalized();
	};
	const auto round = [&](Quad &q, float n0, float n1, float n2, float n3) {
		if (smooth)
			q.n = {normal(n0), normal(n1), normal(n2), normal(n3)}, q.smooth = true;
	};
	const auto ring = [&](const FVector3 &c, float r, int i) {
		const float ang = spin + 2.f * kPi * float(i % sides) / float(sides);
		return c + u * (std::cos(ang) * r) + v * (std::sin(ang) * r * squash);
	};
	for (int i = 0; i < sides; ++i) {
		const FVector3 a0 = ring(a, ra, i), a1 = ring(a, ra, i + 1), b0 = ring(b, rb, i), b1 = ring(b, rb, i + 1);
		const float k = float(i);
		if (rb < 1e-4f)
			round(AddQuad(g, bone, {a0, a1, b, b}, paint), k, k + 1, k + 0.5f, k + 0.5f);
		else if (ra < 1e-4f)
			round(AddQuad(g, bone, {a, b1, b0, b0}, paint), k + 0.5f, k + 1, k, k);
		else
			round(AddQuad(g, bone, {a0, a1, b1, b0}, paint), k, k + 1, k + 1, k);
		// Bouchons : quatre sommets couvrent deux secteurs.
		if (i % 2 == 0) {
			const bool last = i + 1 >= sides;
			if (capA && ra >= 1e-4f)
				AddQuad(g, bone, last ? std::array{a, a1, a0, a0} : std::array{a, ring(a, ra, i + 2), a1, a0}, paint);
			if (capB && rb >= 1e-4f)
				AddQuad(g, bone, last ? std::array{b, b0, b1, b1} : std::array{b, b0, b1, ring(b, rb, i + 2)}, paint);
		}
	}
	++g.boxes;
}

/// Ellipsoïde à facettes ; `from`…`to` (−1 bas, 1 haut) en garde une calotte.
void AddEllipsoid(Geom &g, BoneId bone, FVector3 c, FVector3 r, const Paint &paint, int sides, int rings, float from, float to) {
	const float lat0 = std::asin(std::clamp(from, -1.f, 1.f)), lat1 = std::asin(std::clamp(to, -1.f, 1.f));
	const auto at = [&](int ring, int i) {
		const float lat = lat0 + (lat1 - lat0) * float(ring) / float(rings), lon = 2.f * kPi * (float(i % sides) + 0.5f) / float(sides);
		return FVector3{c.x + std::sin(lon) * std::cos(lat) * r.x, c.y + std::sin(lat) * r.y, c.z + std::cos(lon) * std::cos(lat) * r.z};
	};
	if (g.soft && g.lod == 0 && std::max({r.x, r.y, r.z}) < 0.022f) // bouton, rivet, perle
		sides = std::min(sides, 6), rings = std::min(rings, 4);
	if (g.soft && g.lod > 0)
		sides = std::max(5, sides * (g.lod == 1 ? 3 : 2) / 4), rings = std::max(2, rings * (g.lod == 1 ? 3 : 2) / 4);
	const size_t first = g.quads.size();
	for (int k = 0; k < rings; ++k)
		for (int i = 0; i < sides; ++i) {
			const FVector3 a = at(k, i), b = at(k, i + 1), d = at(k + 1, i + 1), e = at(k + 1, i);
			if (k == 0 && from <= -0.999f)
				AddQuad(g, bone, {a, d, e, e}, paint);
			else if (k == rings - 1 && to >= 0.999f)
				AddQuad(g, bone, {a, b, d, d}, paint);
			else
				AddQuad(g, bone, {a, b, d, e}, paint);
		}
	if (g.soft && std::min({r.x, r.y, r.z}) > 1e-4f)
		for (size_t i = first; i < g.quads.size(); ++i) {
			Quad &q = g.quads[i];
			q.smooth = true;
			for (size_t k = 0; k < 4; ++k) {
				const FVector3 o = q.p[k] - c;
				q.n[k] = FVector3{o.x / (r.x * r.x), o.y / (r.y * r.y), o.z / (r.z * r.z)}.Normalized();
			}
		}
	++g.boxes;
}

void AddRing(Geom &g, BoneId bone, FVector3 c, float radius, float thickness, const Paint &paint, int sides = 12, float squashY = 1.f) {
	if (g.soft) { // tore lisse
		constexpr int kSection = 6;
		sides = g.lod == 0 ? sides + 4 : sides;
		std::vector<FVector3> pts;
		for (int k = 0; k <= kSection; ++k)
			for (int i = 0; i < sides; ++i) {
				const float a = 2.f * kPi * float(i) / float(sides), b = -2.f * kPi * float(k) / float(kSection), r = radius - std::cos(b) * thickness * 0.5f;
				pts.push_back({c.x + std::sin(a) * r, c.y + std::sin(b) * thickness * 0.5f * squashY, c.z + std::cos(a) * r});
			}
		AddGrid(g, bone, kSection + 1, sides, pts, paint);
		return;
	}
	for (int i = 0; i < sides; ++i) {
		const float a0 = 2.f * kPi * float(i) / float(sides), a1 = 2.f * kPi * float(i + 1) / float(sides);
		const auto p = [&](float a, float dr, float dy) { return FVector3{c.x + std::sin(a) * (radius + dr), c.y + dy * squashY, c.z + std::cos(a) * (radius + dr)}; };
		const float t = thickness * 0.5f;
		AddQuad(g, bone, {p(a0, t, -t), p(a1, t, -t), p(a1, t, t), p(a0, t, t)}, paint);
		AddQuad(g, bone, {p(a1, -t, -t), p(a0, -t, -t), p(a0, -t, t), p(a1, -t, t)}, paint);
		AddQuad(g, bone, {p(a0, t, t), p(a1, t, t), p(a1, -t, t), p(a0, -t, t)}, paint);
		AddQuad(g, bone, {p(a0, -t, -t), p(a1, -t, -t), p(a1, t, -t), p(a0, t, -t)}, paint);
	}
	++g.boxes;
}

/// Boîte aux arêtes verticales coupées.
void AddChamfer(Geom &g, BoneId bone, FVector3 mn, FVector3 mx, const Paint &paint, float cut) {
	if (g.soft)
		return AddTaper(g, bone, mn, mx, 1.f, 1.f, 1.f, 1.f, paint);
	const FVector3 c = (mn + mx) * 0.5f, h = (mx - mn) * 0.5f;
	const float k = std::min(h.x, h.z) * cut;
	const std::array<std::array<float, 2>, 8> o{{{h.x, -h.z + k}, {h.x, h.z - k}, {h.x - k, h.z}, {-h.x + k, h.z}, {-h.x, h.z - k}, {-h.x, -h.z + k}, {-h.x + k, -h.z}, {h.x - k, -h.z}}};
	const auto p = [&](int i, float y) { return FVector3{c.x + o[size_t(i % 8)][0], y, c.z + o[size_t(i % 8)][1]}; };
	for (int i = 0; i < 8; ++i)
		AddQuad(g, bone, {p(i + 1, mn.y), p(i, mn.y), p(i, mx.y), p(i + 1, mx.y)}, paint);
	for (int i : {0, 2, 4}) { // éventail depuis le coin 7
		AddQuad(g, bone, {p(7, mx.y), p(i + 2, mx.y), p(i + 1, mx.y), p(i, mx.y)}, paint);
		AddQuad(g, bone, {p(7, mn.y), p(i, mn.y), p(i + 1, mn.y), p(i + 2, mn.y)}, paint);
	}
	++g.boxes;
}

/// Membre selon le style d'articulation.
void AddLimb(Geom &g, const Appearance &a, BoneId bone, float half, float y0, float y1, const Paint &paint) {
	switch (a.rig.jointStyle) {
	case JointStyle::Chamfer: AddChamfer(g, bone, {-half, y0, -half}, {half, y1, half}, paint); break;
	case JointStyle::Spherical: AddFrustum(g, bone, {0, y0, 0}, {0, y1, 0}, half * 0.98f, half * 0.98f, 10, paint); break;
	default: AddBoxC(g, bone, -half, y0, -half, half, y1, half, paint); break;
	}
}

// ── Tubes souples (queues, tentacules, corps de serpent, mèches) ─────────────

/// Tube le long de `pts` ; `paintAt(segment)` choisit la peinture de chaque anneau.
void AddTube(Geom &g, BoneId bone, const std::vector<FVector3> &pts, const std::vector<float> &radii, const TubeStyle &st,
			 const std::function<Paint(int)> &paintAt) {
	const int n = int(pts.size());
	if (n < 2)
		return;
	int chain = -1;
	if (st.soft) {
		Chain c;
		c.bone = bone.v;
		c.nodes = uint8_t(std::min<size_t>(size_t(n), Chain::kMaxNodes));
		for (int i = 0; i < c.nodes; ++i) {
			const float at = float(i) / float(c.nodes - 1) * float(n - 1);
			const int k = std::min(int(at), n - 2);
			c.rest[size_t(i)] = pts[size_t(k)] + (pts[size_t(k) + 1] - pts[size_t(k)]) * (at - float(k));
		}
		c.stiffness = st.stiffness;
		c.damping = st.damping;
		c.wave = st.wave;
		c.waveSpeed = st.waveSpeed;
		c.phase = st.phase;
		c.grounded = st.grounded;
		c.vertical = st.vertical;
		c.keepOut = st.keepOut;
		g.chains.push_back(c);
		chain = int(g.chains.size()) - 1;
	}
	const int sides = g.soft && g.lod == 0 ? std::max(st.sides, 8) : st.sides;
	std::vector<std::vector<FVector3>> rings(static_cast<size_t>(n));
	for (int i = 0; i < n; ++i) {
		const FVector3 d = (pts[size_t(std::min(i + 1, n - 1))] - pts[size_t(std::max(i - 1, 0))]).Normalized();
		FVector3 u = FVector3{1, 0, 0} - d * d.x; // garde une orientation continue le long du tube
		if (u.LengthSq() < 0.05f)
			u = FVector3{0, 0, 1} - d * d.z;
		u = u.Normalized();
		const FVector3 v = d.Cross(u);
		for (int k = 0; k < sides; ++k) {
			const float ang = 2.f * kPi * (float(k) + 0.5f) / float(sides);
			rings[size_t(i)].push_back(pts[size_t(i)] + u * (std::cos(ang) * radii[size_t(i)]) + v * (std::sin(ang) * radii[size_t(i)] * st.squash));
		}
	}
	const auto bind = [&](Quad &q, float ta, float tb, float tc, float td) {
		if (chain < 0)
			return;
		q.chain = int16_t(chain);
		q.gain = 1.f;
		q.t = {ta, tb, tc, td};
	};
	for (int i = 0; i + 1 < n; ++i) {
		const float t0 = float(i) / float(n - 1), t1 = float(i + 1) / float(n - 1);
		const Paint paint = paintAt(i);
		for (int k = 0; k < sides; ++k) {
			const size_t k1 = size_t((k + 1) % sides);
			const auto &r0 = rings[size_t(i)], &r1 = rings[size_t(i) + 1];
			Quad &q = AddQuad(g, bone, {r0[size_t(k)], r0[k1], r1[k1], r1[size_t(k)]}, paint);
			bind(q, t0, t0, t1, t1);
			if (g.soft) {
				q.smooth = true;
				const FVector3 &c0 = pts[size_t(i)], &c1 = pts[size_t(i) + 1];
				q.n = {(q.p[0] - c0).Normalized(), (q.p[1] - c0).Normalized(), (q.p[2] - c1).Normalized(), (q.p[3] - c1).Normalized()};
			}
		}
	}
	const Paint tip = paintAt(n - 2);
	const auto &end = rings.back();
	for (int k = 0; k + 1 < sides; k += 2) {
		const size_t k2 = size_t((k + 2) % sides);
		bind(AddQuad(g, bone, {pts.back(), end[size_t(k)], end[size_t(k) + 1], end[k2]}, tip), 1, 1, 1, 1);
	}
	++g.boxes;
}

// ── Traits du visage ─────────────────────────────────────────────────────────

void FrontPanel(Geom &g, BoneId part, float x0, float x1, float y0, float y1, float fz, const Paint &paint, float depth) {
	if (!g.soft || g.lod > 0 || x1 - x0 < 0.004f || y1 - y0 < 0.004f) {
		AddBoxC(g, part, x0, y0, fz - depth, x1, y1, fz - 0.002f, paint, 0.f, 0x3F & ~16);
		return;
	}
	// Plaque aux coins ronds : un éventail devant, un bord biseauté autour.
	constexpr int kPoints = 12;
	const FVector3 c{(x0 + x1) * 0.5f, (y0 + y1) * 0.5f, fz - depth};
	const Ring outline{0.f, (x1 - x0) * 0.5f, (y1 - y0) * 0.5f, 0.f, 0.f, 4.5f};
	const float edge = std::min({depth * 0.8f, outline.hx * 0.3f, outline.hz * 0.3f});
	const auto at = [&](int i, bool front) {
		Ring r = outline;
		if (front)
			r.hx -= edge, r.hz -= edge;
		const FVector3 o = RingPoint(r, 2.f * kPi * (float(i % kPoints) + 0.5f) / float(kPoints));
		return FVector3{c.x + o.x, c.y + o.z, front ? c.z : fz - 0.001f};
	};
	const auto out = [&](int i) { return ((at(i, false) - at(i, true)) * 1.f + FVector3{0, 0, -edge}).Normalized(); };
	for (int i = 0; i < kPoints; i += 2)
		AddQuad(g, part, {c, at(i, true), at(i + 1, true), at(i + 2, true)}, paint);
	for (int i = 0; i < kPoints; ++i) {
		Quad &q = AddQuad(g, part, {at(i, false), at(i + 1, false), at(i + 1, true), at(i, true)}, paint);
		q.smooth = true;
		q.n = {out(i), out(i + 1), {0, 0, -1}, {0, 0, -1}};
	}
	++g.boxes;
}
void FrontBar(Geom &g, BoneId part, float x0, float y0, float x1, float y1, float thick, float fz, const Paint &paint) {
	const FVector3 d{x1 - x0, y1 - y0, 0.f};
	const float len = std::sqrt(d.x * d.x + d.y * d.y);
	if (len < 1e-5f)
		return;
	const FVector3 n = FVector3{-d.y / len, d.x / len, 0.f} * (thick * 0.5f);
	const FVector3 a{x0, y0, fz - 0.006f}, b{x1, y1, fz - 0.006f};
	AddFrontPoly(g, part, a - n, b - n, b + n, a + n, paint);
}
/// Tourne les quadrilatères ajoutés depuis `first` autour de `c`, dans le plan du visage.
void TiltFrom(Geom &g, size_t first, FVector3 c, float angle) {
	if (angle == 0.f)
		return;
	const float co = std::cos(angle), si = std::sin(angle);
	for (size_t i = first; i < g.quads.size(); ++i)
		for (FVector3 &p : g.quads[i].p) {
			const float x = p.x - c.x, y = p.y - c.y;
			p.x = c.x + x * co - y * si;
			p.y = c.y + x * si + y * co;
		}
	for (size_t i = first; i < g.quads.size(); ++i)
		for (FVector3 &n : g.quads[i].n)
			n = {n.x * co - n.y * si, n.x * si + n.y * co, n.z};
}
/// Recul de la surface d'une tête courbe par rapport au plan du visage.
float FaceDepth(HeadShape s, const RigGeom &rg, float x, float y) {
	const float hw = rg.headW, hd = rg.headD, hh = rg.headH;
	const float nx = std::clamp(x / hw, -0.97f, 0.97f);
	switch (s) {
	case HeadShape::Spherical: {
		const float ny = std::clamp((y - hh * 0.5f) / (hh * 0.5f), -0.97f, 0.97f);
		return hd * (1.f - std::sqrt(std::max(0.02f, 1.f - nx * nx - ny * ny)));
	}
	case HeadShape::Conical: {
		const float r = 1.f - 0.55f * std::clamp(y / hh, 0.f, 1.f), k = std::min(std::fabs(x) / (hw * r), 0.97f);
		return hd * (1.f - r * std::sqrt(1.f - k * k));
	}
	default: return 0.f;
	}
}

// ── Corps de base ────────────────────────────────────────────────────────────

/// Régions UV du skin 64×64, faces dans l'ordre +X, −X, +Y, −Y, +Z, −Z ; `outer` : seconde couche.
void AddSkinBox(Geom &g, BoneId bone, AvatarPart part, FVector3 mn, FVector3 mx, bool outer) {
	voxel::AvatarFaceUv uv = voxel::AvatarPartBox(part).uv;
	if (outer)
		for (auto &f : uv) {
			float du = 0.f, dv = 0.f;
			switch (part) {
			case AvatarPart::Head: du = 32.f; break;
			case AvatarPart::ArmLeft: du = 16.f; break;
			case AvatarPart::LegLeft: du = -16.f; break;
			default: dv = 16.f; break;
			}
			f[0] += du, f[2] += du, f[1] += dv, f[3] += dv;
		}
	const size_t first = g.quads.size();
	AddBoxC(g, bone, mn.x, mn.y, mn.z, mx.x, mx.y, mx.z, Solid(sdl3::Rgba(255, 255, 255)));
	if (outer)
		g.solids.pop_back();
	// Ordre d'émission d'`AddTaper` : +X, −X, +Z, −Z, +Y, −Y.
	static constexpr size_t kOrder[6] = {0, 1, 4, 5, 2, 3};
	for (size_t i = 0; i < 6 && first + i < g.quads.size(); ++i) {
		Quad &q = g.quads[first + i];
		const std::array<float, 4> &r = uv[kOrder[i]];
		for (size_t c = 0; c < 4; ++c) { // même dépliage que `voxel::BuildAvatarMesh`
			const bool right = (i < 2 ? q.p[c].z > (mn.z + mx.z) * 0.5f : q.p[c].x > (mn.x + mx.x) * 0.5f);
			const bool down = i < 4 ? q.p[c].y < (mn.y + mx.y) * 0.5f : q.p[c].z > (mn.z + mx.z) * 0.5f;
			q.uv[c * 2] = right ? r[2] : r[0];
			q.uv[c * 2 + 1] = down ? r[3] : r[1];
		}
		q.skinUv = true;
		q.detail = outer ? 1 : 0;
	}
}

int AddBone(Geom &g, AvatarPart source, int parent, FVector3 pivot, FVector3 gain, FVector3 rest) {
	Bone b;
	b.source = source;
	b.parent = parent;
	b.pivot = pivot;
	b.gain = gain;
	b.rest = rest;
	g.bones.push_back(b);
	return int(g.bones.size()) - 1;
}

void BuildHead(Geom &g, const Appearance &a, const RigGeom &rg) {
	const float hw = rg.headW, hd = rg.headD, hh = rg.headH;
	const Paint skin = MakePaint(a, "skin", "secondary"), metal = MakePaint(a, "metal", "secondary");
	const BoneId head = AvatarPart::Head;
	switch (a.face.headShape) {
	case HeadShape::Round:
		AddChamfer(g, head, {-hw * 0.84f, 0, -hd * 0.9f}, {hw * 0.84f, hh * 0.14f, hd * 0.9f}, skin);
		AddBoxC(g, head, -hw, hh * 0.12f, -hd, hw, hh * 0.80f, hd, skin);
		AddChamfer(g, head, {-hw * 0.84f, hh * 0.78f, -hd * 0.9f}, {hw * 0.84f, hh, hd * 0.9f}, skin);
		break;
	case HeadShape::Long:
		AddTaper(g, head, {-hw, 0, -hd}, {hw, hh * 0.26f, hd}, 0.72f, 1.f, 1.f, 1.f, skin);
		AddBoxC(g, head, -hw, hh * 0.24f, -hd, hw, hh, hd, skin);
		break;
	case HeadShape::Skull: {
		Paint bone = skin;
		bone.color = MixCol(skin.color, sdl3::Rgba(238, 234, 218), 0.55f);
		AddBoxC(g, head, -hw * 0.8f, 0, -hd * 0.96f, hw * 0.8f, hh * 0.28f, hd * 0.5f, bone);
		AddBoxC(g, head, -hw, hh * 0.26f, -hd, hw, hh, hd, bone);
		for (int k = -2; k <= 2; ++k) { // denture
			g.detail = 1;
			FrontPanel(g, head, float(k) * hw * 0.26f - 0.012f, float(k) * hw * 0.26f + 0.012f, hh * 0.10f, hh * 0.24f, -hd * 0.96f, Solid(sdl3::Rgba(40, 36, 34)), 0.006f);
			g.detail = 0;
		}
		break;
	}
	case HeadShape::Crt: {
		const Paint shell = Solid(MixCol(metal.color, sdl3::Rgba(28, 32, 40), 0.55f), MaterialType::Plastic, PatternType::None, sdl3::Rgba(20, 24, 30), 0.35f);
		AddBoxC(g, head, -hw, 0, -hd, hw, hh, hd, shell);
		AddTaper(g, head, {-hw * 0.8f, hh * 0.12f, hd}, {hw * 0.8f, hh * 0.88f, hd + 0.08f}, 1.f, 1.f, 0.9f, 1.f, shell);
		AddBoxC(g, head, -hw * 0.90f, hh * 0.14f, -hd - 0.016f, hw * 0.90f, hh * 0.88f, -hd + 0.002f, MakePaint(a, "secondary", "metal"));
		break;
	}
	case HeadShape::Mask:
		AddBoxC(g, head, -hw, 0, -hd, hw, hh, hd, skin);
		AddChamfer(g, head, {-hw * 0.96f, hh * 0.04f, -hd - 0.024f}, {hw * 0.96f, hh * 0.92f, -hd * 0.4f}, metal, 0.12f);
		break;
	case HeadShape::Circular: AddFrustum(g, head, {0, hh * 0.5f, hd}, {0, hh * 0.5f, -hd}, hh * 0.54f, hh * 0.54f, 16, skin); break;
	case HeadShape::Conical:
		AddFrustum(g, head, {0, 0, 0}, {0, hh * 0.62f, 0}, hw * 1.02f, hw * 0.67f, 12, skin, hd / hw);
		AddFrustum(g, head, {0, hh * 0.62f, 0}, {0, hh * 1.12f, 0}, hw * 0.67f, 0.f, 12, skin, hd / hw, 0.f, false);
		break;
	case HeadShape::Triangular: AddTaper(g, head, {-hw * 1.12f, 0, -hd}, {hw * 1.12f, hh, hd}, 0.42f, 1.f, 1.f, 1.f, skin); break;
	case HeadShape::Spherical: AddEllipsoid(g, head, {0, hh * 0.5f, 0}, {hw * 1.04f, hh * 0.52f, hd * 1.04f}, skin, 14, 10); break;
	default: AddBoxC(g, head, -hw, 0, -hd, hw, hh, hd, skin); break;
	}
}

void BuildBaseBody(Geom &g, const Appearance &a, const RigGeom &rg) {
	if (g.soft)
		return SculptBody(g, a, rg);
	const float hw = rg.headW, hd = rg.headD, hh = rg.headH, by = rg.bodyTop, td = rg.TorsoDepth();
	if (a.wearSkin) { // image du skin sur le corps aux proportions choisies
		const std::array<std::pair<FVector3, FVector3>, 6> box{{{{-hw, 0, -hd}, {hw, hh, hd}},
																{{-0.25f * rg.sw, 0, -td}, {0.25f * rg.sw, by, td}},
																{{-rg.armHalf, rg.armBottom, -rg.armHalf}, {rg.armHalf, rg.armTop, rg.armHalf}},
																{{-rg.armHalf, rg.armBottom, -rg.armHalf}, {rg.armHalf, rg.armTop, rg.armHalf}},
																{{-rg.legHalf, rg.legBottom, -rg.legHalf}, {rg.legHalf, 0, rg.legHalf}},
																{{-rg.legHalf, rg.legBottom, -rg.legHalf}, {rg.legHalf, 0, rg.legHalf}}}};
		for (int i = 0; i < 6; ++i) {
			const AvatarPart p = AvatarPart(i);
			if (!rg.HumanLegs() && (p == AvatarPart::LegRight || p == AvatarPart::LegLeft))
				continue;
			AddSkinBox(g, p, p, box[size_t(i)].first, box[size_t(i)].second, false);
			AddSkinBox(g, p, p, box[size_t(i)].first - FVector3(0.022f), box[size_t(i)].second + FVector3(0.022f), true);
		}
		BuildLowerBody(g, a, rg);
		return;
	}
	const Paint skin = MakePaint(a, "skin", "secondary");
	const Paint metal = MakePaint(a, "metal", "secondary");
	BuildHead(g, a, rg);
	// Cou : visible dès que la tête est plus étroite que les épaules ou décollée.
	AddLimb(g, a, AvatarPart::Body, std::min(0.09f * rg.sw, hw * 0.6f), by - 0.04f, by + 0.04f, skin);
	// Torse : du bassin aux épaules.
	const float wb = 0.25f * rg.waist, ws = 0.25f * rg.sw;
	if (a.rig.jointStyle == JointStyle::Chamfer || a.rig.jointStyle == JointStyle::Spherical) {
		AddChamfer(g, AvatarPart::Body, {-wb, 0, -td}, {wb, by * 0.42f, td}, skin);
		AddChamfer(g, AvatarPart::Body, {-ws, by * 0.42f, -td}, {ws, by, td}, skin);
	} else if (std::fabs(wb - ws) < 0.005f) {
		AddBoxC(g, AvatarPart::Body, -ws, 0, -td, ws, by, td, skin);
	} else {
		AddBoxC(g, AvatarPart::Body, -wb, 0, -td, wb, by * 0.42f, td, skin);
		AddBoxC(g, AvatarPart::Body, -ws, by * 0.42f, -td, ws, by, td, skin);
	}
	// Bras et jambes ; un membre peut avoir sa propre matière (bras mécanique, jambe de bois).
	const float gap = a.rig.floatingLimbs ? 0.07f : 0.f;
	const auto limbPaint = [&](size_t i) {
		const std::string &role = a.rig.limbRoles[i];
		return role.empty() || !a.rig.symmetry.asymmetric ? skin : MakePaint(a, role, "secondary");
	};
	const auto cyber = [&](size_t i, BoneId b, float half, float y0, float y1) { // jointures et lignes lumineuses
		if (a.rig.limbRoles[i].empty() || !a.rig.symmetry.asymmetric)
			return;
		const float ym = (y0 + y1) * 0.5f;
		AddFrustum(g, b, {0, ym - 0.035f, 0}, {0, ym + 0.035f, 0}, half * 1.5f, half * 1.5f, 8, metal, 1.f, kPi / 8.f);
		for (int s = -1; s <= 1; s += 2)
			AddBoxC(g, b, float(s) * half * 1.02f - 0.008f, y0 + 0.08f, -0.018f, float(s) * half * 1.02f + 0.008f, ym - 0.05f, 0.018f, Glow(a, 1.8f));
	};
	const Paint joint = Solid(MixCol(PaletteAt(a, "secondary").color, sdl3::Rgba(30, 32, 40), 0.45f),
							  a.rig.jointStyle == JointStyle::Spherical ? MaterialType::Metallic : MaterialType::Matte, PatternType::None, sdl3::Rgba(30, 32, 40), 0.5f);
	for (int s = 0; s < 2; ++s) {
		const BoneId arm = s ? AvatarPart::ArmLeft : AvatarPart::ArmRight;
		const float top = rg.armTop - gap;
		AddLimb(g, a, arm, rg.armHalf, rg.armBottom, top, limbPaint(size_t(s)));
		cyber(size_t(s), arm, rg.armHalf, rg.armBottom, top);
		if (a.rig.jointStyle == JointStyle::Spherical) {
			AddEllipsoid(g, arm, {0, top - rg.armHalf * 0.5f, 0}, FVector3(rg.armHalf * 1.12f), joint, 10, 6);
			AddEllipsoid(g, arm, {0, (top + rg.armBottom) * 0.5f, 0}, FVector3(rg.armHalf * 1.06f), joint, 10, 6);
		}
	}
	if (rg.HumanLegs())
		for (int s = 0; s < 2; ++s) {
			const BoneId leg = s ? AvatarPart::LegLeft : AvatarPart::LegRight;
			const float top = -gap;
			AddLimb(g, a, leg, rg.legHalf, rg.legBottom, top, limbPaint(size_t(s) + 2));
			cyber(size_t(s) + 2, leg, rg.legHalf, rg.legBottom, top);
			if (a.rig.jointStyle == JointStyle::Spherical)
				AddEllipsoid(g, leg, {0, rg.legBottom * 0.5f, 0}, FVector3(rg.legHalf * 1.08f), joint, 10, 6);
		}
	BuildLowerBody(g, a, rg);
}

// ── Visage, coiffure, expressions ────────────────────────────────────────────
void BuildFace(Geom &g, const Appearance &a, const RigGeom &rg, const ExpressionState &expr) {
	const Face &f = a.face;
	const FaceOcclusion hidden = OcclusionOf(a);
	const size_t faceStart = g.quads.size();
	g.detail = 1;
	const float hw = rg.headW, hd = rg.headD, hh = rg.headH;
	const float fz = -hd;
	const bool crt = f.headShape == HeadShape::Crt;
	const bool mask = f.headShape == HeadShape::Mask;
	const bool skull = f.headShape == HeadShape::Skull;
	const sdl3::Color iris = f.irisColor;
	const sdl3::Color sclera = f.scleraColor;
	const sdl3::Color dark{24, 22, 30, 255};
	const sdl3::Color mouthCol = f.mouthColor;
	const bool eyeEmit = f.eyeEmission > 0.05f;
	const auto eyePaintOf = [&](sdl3::Color c) {
		return Solid(c, eyeEmit ? MaterialType::Emissive : MaterialType::Plastic, PatternType::None, Shade(c, 0.65f), eyeEmit ? 0.3f : 0.45f, f.eyeEmission);
	};
	const sdl3::Color irisLeft = f.heterochromia ? f.irisLeftColor : f.irisColor;
	const Paint eyePaint = Solid(iris, eyeEmit ? MaterialType::Emissive : MaterialType::Plastic, PatternType::None, Shade(iris, 0.65f),
								eyeEmit ? 0.3f : 0.45f, f.eyeEmission);
	const Paint darkPaint = Solid(dark, MaterialType::Matte);
	const Paint whitePaint = Solid(sclera, MaterialType::Plastic, PatternType::None, Shade(sclera, 0.85f), 0.35f);
	const Paint mouthPaint = Solid(mouthCol, MaterialType::Matte, PatternType::None, Shade(mouthCol, 0.7f), 0.8f);
	const Paint browPaint = Solid(MixCol(f.hair == HairStyle::None ? sdl3::Rgba(80, 62, 50) : f.hairColor, dark, 0.25f), MaterialType::Matte);

	if (crt && !hidden.eyes) {
		// Écran : traits et pixels émissifs, la couleur suit l'iris et l'expression.
		const float sx0 = -hw * 0.74f, sx1 = hw * 0.74f, sy0 = hh * 0.24f, sy1 = hh * 0.78f;
		const Paint screenBg = Solid(sdl3::Rgba(7, 13, 18), MaterialType::Glass, PatternType::None, sdl3::Rgba(16, 34, 42), 0.25f);
		const size_t screen = g.quads.size();
		FrontPanel(g, AvatarPart::Head, sx0, sx1, sy0, sy1, fz - 0.026f, screenBg, 0.008f);
		if (HasMarks(f))
			for (size_t i = screen; i < g.quads.size(); ++i)
				g.quads[i].canvas = true;
		const Paint glow = Solid(eyeEmit || f.eyeEmission > 0.f ? iris : MixCol(iris, sdl3::Rgba(255, 255, 255), 0.15f), MaterialType::Emissive,
								 PatternType::None, Shade(iris, 0.7f), 0.2f, std::max(1.2f, f.eyeEmission));
		const float eyeY = hh * 0.58f + f.eyeHeight * hh * 0.5f;
		const float eyeOX = 0.105f * rg.hs * f.eyeSpacing;
		const float ew = 0.07f * rg.hs * f.eyeSize;
		const float eh = 0.055f * rg.hs * f.eyeSize;
		const float z = fz - 0.034f;
		if (expr.expression == Expression::Ko) {
			for (int s = -1; s <= 1; s += 2) {
				FrontBar(g, AvatarPart::Head, float(s) * eyeOX - ew, eyeY - eh, float(s) * eyeOX + ew, eyeY + eh, 0.016f, z, glow);
				FrontBar(g, AvatarPart::Head, float(s) * eyeOX - ew, eyeY + eh, float(s) * eyeOX + ew, eyeY - eh, 0.016f, z, glow);
			}
		} else if (expr.blink > 0.55f) {
			for (int s = -1; s <= 1; s += 2)
				FrontPanel(g, AvatarPart::Head, float(s) * eyeOX - ew, float(s) * eyeOX + ew, eyeY - 0.008f, eyeY + 0.008f, z, glow, 0.006f);
		} else {
			for (int s = -1; s <= 1; s += 2) {
				const float h = (expr.expression == Expression::Surprised ? 1.35f : expr.expression == Expression::Focused ? 0.72f : 1.f) * eh;
				FrontPanel(g, AvatarPart::Head, float(s) * eyeOX - ew, float(s) * eyeOX + ew, eyeY - h, eyeY + h, z, glow, 0.006f);
				// Reflet de balayage.
				FrontPanel(g, AvatarPart::Head, float(s) * eyeOX - ew * 0.2f, float(s) * eyeOX + ew * 0.2f, eyeY + h * 0.2f, eyeY + h * 0.7f, z - 0.004f,
						   whitePaint, 0.004f);
			}
		}
		const float my = hh * 0.34f + f.mouthOffsetY * hh * 0.6f;
		const float mw = 0.10f * f.mouthScale * rg.hs;
		if (expr.expression == Expression::Happy) {
			FrontBar(g, AvatarPart::Head, -mw, my + 0.02f, -mw * 0.35f, my, 0.014f, z, glow);
			FrontPanel(g, AvatarPart::Head, -mw * 0.35f, mw * 0.35f, my - 0.012f, my + 0.004f, z, glow, 0.006f);
			FrontBar(g, AvatarPart::Head, mw * 0.35f, my, mw, my + 0.02f, 0.014f, z, glow);
		} else if (expr.expression == Expression::Surprised) {
			FrontPanel(g, AvatarPart::Head, -mw * 0.35f, mw * 0.35f, my - 0.035f, my + 0.025f, z, glow, 0.006f);
		} else if (expr.expression == Expression::Sad || expr.expression == Expression::Angry) {
			FrontBar(g, AvatarPart::Head, -mw, my - 0.025f, -mw * 0.3f, my, 0.014f, z, glow);
			FrontBar(g, AvatarPart::Head, mw * 0.3f, my, mw, my - 0.025f, 0.014f, z, glow);
		} else {
			FrontPanel(g, AvatarPart::Head, -mw * 0.6f, mw * 0.6f, my - 0.008f, my + 0.008f, z, glow, 0.006f);
		}
		// Joues et peintures : posées sur l'écran par `PaintMarks`.
	}

	if (!crt) {
	const float eyeY = hh * 0.61f + f.eyeHeight * hh * 0.5f;
	const float eyeOX = 0.108f * rg.hs * f.eyeSpacing;
	const float eyeW = 0.08f * rg.hs * f.eyeSize;
	const float eyeH = 0.075f * rg.hs * f.eyeSize;
	const float lookDX = expr.lookX * eyeW * 0.28f;
	const float lookDY = expr.lookY * eyeH * 0.22f;
	const Expression e = expr.expression;
	const bool closed = expr.blink > 0.55f || e == Expression::Ko;
	const float zEye = fz - (mask ? 0.032f : 0.008f);

	// Masque / crâne : yeux creusés ou fentes.
	if (hidden.eyes) {
		// Rien à dessiner : casque fermé ou masque.
	} else if (mask || skull) {
		for (int side = -1; side <= 1; side += 2) {
			const float ex = float(side) * eyeOX;
			const Paint socket = skull ? darkPaint : Solid(sdl3::Rgba(18, 20, 26), MaterialType::Glass, PatternType::None, dark, 0.25f);
			for (int k = 0; k < 2; ++k)
				FrontPanel(g, AvatarPart::Head, ex - eyeW * (0.9f - float(k) * 0.35f), ex + eyeW * (0.9f - float(k) * 0.35f), eyeY - eyeH * (0.5f - float(k) * 0.28f),
						   eyeY + eyeH * (0.5f - float(k) * 0.28f), zEye - float(k) * 0.004f, socket, 0.008f);
			if (!closed) {
				const float glowH = e == Expression::Surprised ? 0.65f : 0.35f;
				FrontPanel(g, AvatarPart::Head, ex - eyeW * 0.45f + lookDX, ex + eyeW * 0.45f + lookDX, eyeY - eyeH * glowH + lookDY,
						   eyeY + eyeH * glowH + lookDY, zEye - 0.012f, eyePaint, 0.006f);
			}
		}
	} else if (f.eyeShape == EyeShape::Visor && e != Expression::Ko) {
		const float bandX = eyeOX + eyeW * 1.15f;
		FrontPanel(g, AvatarPart::Head, -bandX, bandX, eyeY - eyeH * 0.42f, eyeY + eyeH * 0.42f, zEye, Solid(sdl3::Rgba(14, 18, 26), MaterialType::Glass, PatternType::None, sdl3::Rgba(30, 40, 55), 0.2f), 0.012f);
		const float bh = closed ? 0.012f : eyeH * (e == Expression::Focused ? 0.22f : 0.34f);
		FrontPanel(g, AvatarPart::Head, -bandX * 0.82f, bandX * 0.82f, eyeY - bh + lookDY, eyeY + bh + lookDY, zEye - 0.016f, eyePaint, 0.008f);
		// Reflet.
		FrontPanel(g, AvatarPart::Head, -bandX * 0.55f + lookDX, -bandX * 0.25f + lookDX, eyeY + bh * 0.2f, eyeY + bh * 0.65f, zEye - 0.02f, whitePaint, 0.004f);
	} else {
		for (int side = -1; side <= 1; side += 2) {
			const float ex = float(side) * eyeOX;
			const Paint ownPaint = eyePaintOf(side < 0 ? irisLeft : f.irisColor); // l'œil gauche peut avoir sa couleur
			const sdl3::Color ownIris = ownPaint.color;
			const size_t eyeStart = g.quads.size();
			const struct Tilt {
				Geom &g;
				size_t first;
				FVector3 c;
				float angle;
				~Tilt() { TiltFrom(g, first, c, angle); }
			} tiltAtEnd{g, eyeStart, {ex, eyeY, 0.f}, float(side) * f.eyeTilt * 0.5f};
			const bool shut = expr.blink > 0.55f || expr.micro == (side < 0 ? MicroExpression::WinkLeft : MicroExpression::WinkRight);
			const float exl = ex - eyeW * 0.5f, exr = ex + eyeW * 0.5f;
			const float ey0 = eyeY - eyeH * 0.5f, ey1 = eyeY + eyeH * 0.5f;
			if (e == Expression::Ko) {
				FrontBar(g, AvatarPart::Head, exl, ey0, exr, ey1, 0.016f * rg.hs, zEye, darkPaint);
				FrontBar(g, AvatarPart::Head, exl, ey1, exr, ey0, 0.016f * rg.hs, zEye, darkPaint);
				continue;
			}
			const bool wink = expr.micro == (side < 0 ? MicroExpression::WinkLeft : MicroExpression::WinkRight);
			const bool lidded = g.soft && SculptEye(g, a, rg, expr, side, ex, eyeY, eyeW, eyeH, zEye, wink);
			if (shut && !lidded) {
				const float cy = eyeY - eyeH * 0.1f;
				FrontBar(g, AvatarPart::Head, exl, cy + (e == Expression::Happy ? -0.012f : 0.f), ex, cy, 0.016f * rg.hs, zEye, darkPaint);
				FrontBar(g, AvatarPart::Head, ex, cy, exr, cy + (e == Expression::Happy ? -0.012f : 0.f), 0.016f * rg.hs, zEye, darkPaint);
				if (!skull && f.makeup) {
					FrontBar(g, AvatarPart::Head, exl, ey1 + 0.012f, exr, ey1 + 0.018f, 0.014f * rg.hs, zEye, Solid(f.makeupColor, MaterialType::Matte));
				}
				continue;
			}
			if (!lidded)
			switch (f.eyeShape) {
			case EyeShape::Slit: {
				const float cx = ex + lookDX, cy = eyeY + lookDY;
				const float sy = e == Expression::Focused || e == Expression::Angry ? 0.22f : 0.32f;
				FrontPanel(g, AvatarPart::Head, cx - eyeW * 0.65f, cx + eyeW * 0.65f, cy - eyeH * sy - 0.01f, cy + eyeH * sy + 0.01f, zEye, darkPaint, 0.008f);
				FrontPanel(g, AvatarPart::Head, cx - eyeW * 0.52f, cx + eyeW * 0.52f, cy - eyeH * sy * 0.55f, cy + eyeH * sy * 0.55f, zEye - 0.004f, ownPaint, 0.006f);
				break;
			}
			case EyeShape::Round: {
				const float bump = e == Expression::Surprised ? 1.25f : (e == Expression::Focused ? 0.86f : 1.f);
				FrontPanel(g, AvatarPart::Head, exl - 0.004f, exr + 0.004f, ey0 - 0.004f, ey1 + 0.004f, zEye, darkPaint, 0.006f);
				FrontPanel(g, AvatarPart::Head, exl, exr, ey0, ey1, zEye - 0.004f, whitePaint, 0.008f);
				const float iw = eyeW * 0.56f * bump, ih = eyeH * 0.66f * bump;
				FrontPanel(g, AvatarPart::Head, ex + lookDX - iw * 0.5f, ex + lookDX + iw * 0.5f, eyeY + lookDY - ih * 0.5f,
						   eyeY + lookDY + ih * 0.5f, zEye - 0.009f, ownPaint, 0.006f);
				const float pw = eyeW * 0.25f * expr.pupil;
				FrontPanel(g, AvatarPart::Head, ex + lookDX - pw * 0.5f, ex + lookDX + pw * 0.5f, eyeY + lookDY - pw * 0.55f,
						   eyeY + lookDY + pw * 0.55f, zEye - 0.013f, darkPaint, 0.004f);
				break;
			}
			case EyeShape::Anime: {
				FrontPanel(g, AvatarPart::Head, exl - 0.004f, exr + 0.004f, ey0 - 0.004f, ey1 + 0.004f, zEye, darkPaint, 0.006f);
				FrontPanel(g, AvatarPart::Head, exl, exr, ey0, ey1, zEye - 0.004f, whitePaint, 0.008f);
				const float iw = eyeW * 0.72f, ih = eyeH * 0.84f;
				FrontPanel(g, AvatarPart::Head, ex + lookDX - iw * 0.5f, ex + lookDX + iw * 0.5f, eyeY + lookDY - ih * 0.5f,
						   eyeY + lookDY + ih * 0.5f, zEye - 0.009f, ownPaint, 0.006f);
				FrontPanel(g, AvatarPart::Head, ex + lookDX - iw * 0.42f, ex + lookDX + iw * 0.42f, eyeY + lookDY - ih * 0.4f,
						   eyeY + lookDY + ih * 0.1f, zEye - 0.012f, Solid(Shade(ownIris, 0.35f), ownPaint.mat, PatternType::None, Shade(ownIris, 0.2f), 0.3f, ownPaint.emission), 0.004f);
				FrontPanel(g, AvatarPart::Head, ex + lookDX - iw * 0.32f, ex + lookDX - iw * 0.05f, eyeY + lookDY + ih * 0.16f,
						   eyeY + lookDY + ih * 0.42f, zEye - 0.014f, whitePaint, 0.004f);
				FrontPanel(g, AvatarPart::Head, ex + lookDX + iw * 0.1f, ex + lookDX + iw * 0.25f, eyeY + lookDY - ih * 0.35f,
						   eyeY + lookDY - ih * 0.12f, zEye - 0.014f, whitePaint, 0.004f);
				// Cils.
				FrontBar(g, AvatarPart::Head, exl - 0.01f, ey1 + 0.004f, exr + 0.006f, ey1 + 0.012f, 0.016f * rg.hs, zEye - 0.005f, darkPaint);
				break;
			}
			case EyeShape::Pixel: {
				FrontPanel(g, AvatarPart::Head, exl - 0.004f, exr + 0.004f, ey0 - 0.004f, ey1 + 0.004f, zEye, darkPaint, 0.006f);
				FrontPanel(g, AvatarPart::Head, exl, exr, ey0, ey1, zEye - 0.004f, whitePaint, 0.008f);
				const float colW = eyeW * 0.42f;
				FrontPanel(g, AvatarPart::Head, ex + lookDX - colW * 0.5f, ex + lookDX + colW * 0.5f, (ey0 + (ey1 - ey0) * 0.55f), ey1, zEye - 0.009f, darkPaint, 0.006f);
				FrontPanel(g, AvatarPart::Head, ex + lookDX - colW * 0.5f, ex + lookDX + colW * 0.5f, ey0, eyeY - eyeH * 0.02f, zEye - 0.009f, ownPaint, 0.006f);
				FrontPanel(g, AvatarPart::Head, ex + lookDX + colW * 0.2f, ex + lookDX + colW * 0.55f, eyeY, eyeY + eyeH * 0.22f, zEye - 0.012f, whitePaint, 0.004f);
				break;
			}
			case EyeShape::Cross: {
				const float cx = ex + lookDX, cy = eyeY + lookDY;
				const float k = eyeW * 0.65f, kh = eyeH * 0.7f;
				FrontBar(g, AvatarPart::Head, cx - k, cy - kh, cx + k, cy + kh, 0.02f * rg.hs, zEye, ownPaint);
				FrontBar(g, AvatarPart::Head, cx - k, cy + kh, cx + k, cy - kh, 0.02f * rg.hs, zEye, ownPaint);
				break;
			}
			case EyeShape::Heart: {
				const float cx = ex + lookDX, cy = eyeY + lookDY;
				const float k = eyeW * 0.46f, kh = eyeH * 0.46f;
				const Paint hp = Solid(f.irisColor, MaterialType::Plastic, PatternType::None, Shade(f.irisColor, 0.7f), 0.35f, ownPaint.emission);
				FrontPanel(g, AvatarPart::Head, cx - k, cx - k * 0.1f, cy, cy + kh * 1.1f, zEye, hp, 0.008f);
				FrontPanel(g, AvatarPart::Head, cx + k * 0.1f, cx + k, cy, cy + kh * 1.1f, zEye, hp, 0.008f);
				FrontPanel(g, AvatarPart::Head, cx - k * 0.72f, cx + k * 0.72f, cy - kh * 0.55f, cy + kh * 0.35f, zEye, hp, 0.008f);
				FrontPanel(g, AvatarPart::Head, cx - k * 0.38f, cx + k * 0.38f, cy - kh * 1.05f, cy - kh * 0.45f, zEye, hp, 0.008f);
				break;
			}
			default: break;
			}
			// Sourcils.
			if (f.brow != BrowShape::None) {
				const float tilt = [&] {
					float t = 0.f;
					if (e == Expression::Angry)
						t = 0.85f;
					else if (e == Expression::Sad)
						t = -0.7f;
					else if (e == Expression::Surprised)
						t = 0.0f;
					else if (f.brow == BrowShape::Angry)
						t = 0.7f;
					else if (f.brow == BrowShape::Sad)
						t = -0.6f;
					else if (f.brow == BrowShape::Raised)
						t = 0.f;
					return std::clamp(t + f.browTilt, -1.f, 1.f);
				}();
				const float raised = expr.micro == MicroExpression::BrowRaise ? 0.03f : (e == Expression::Surprised || f.brow == BrowShape::Raised) ? 0.012f : 0.f;
				const float by = eyeY + eyeH * 0.64f + 0.014f * rg.hs + raised;
				const float inner = -tilt * eyeH * 0.55f; // le bout interne plonge des deux côtés
				const float outer = tilt * eyeH * 0.45f;
				const float bx0 = exl - 0.008f, bx1 = exr + 0.008f;
				const float xin = side < 0 ? bx1 : bx0, xout = side < 0 ? bx0 : bx1;
				if (g.soft) {
					SculptBrow(g, rg, side, ex, by + 0.006f * rg.hs, eyeW * 1.35f, tilt, f.brow == BrowShape::Neutral && e != Expression::Angry ? 0.8f : 1.f, zEye, browPaint);
					continue;
				}
				FrontBar(g, AvatarPart::Head, xin, by + inner, xout, by + outer, (f.brow == BrowShape::Neutral && e != Expression::Angry ? 0.016f : 0.022f) * rg.hs, zEye - 0.002f,
						 browPaint);
			}
		}
	}

	// Nez.
	if (f.nose != NoseShape::None && !hidden.mouth) {
		const sdl3::Color nc = MixCol(PaletteAt(a, "skin").color, dark, 0.25f);
		const Paint np = Solid(nc, MaterialType::Matte, PatternType::None, Shade(nc, 0.75f), 0.75f);
		const float ny = hh * (0.44f + f.noseOffsetY * 0.5f);
		const float ns = f.noseScale * rg.hs;
		if (g.soft && (f.nose == NoseShape::Dot || f.nose == NoseShape::Bridge)) {
			SculptNose(g, a, rg, ny, fz);
		} else if (f.nose == NoseShape::Dot) {
			FrontPanel(g, AvatarPart::Head, -0.022f * ns, 0.022f * ns, ny - 0.02f * ns, ny + 0.02f * ns, fz - 0.004f, np, 0.006f);
		} else if (f.nose == NoseShape::Bridge) {
			FrontPanel(g, AvatarPart::Head, -0.02f * ns, 0.02f * ns, ny - 0.06f * ns, ny + 0.06f * ns, fz - 0.004f, np, 0.006f);
		} else if (f.nose == NoseShape::Snout) {
			const Paint muzzle = MakePaint(a, "skin", "secondary");
			AddTaper(g, AvatarPart::Head, {-0.12f * ns, ny - 0.15f * ns, fz - 0.10f * ns}, {0.12f * ns, ny + 0.03f * ns, fz + 0.02f}, 1.f, 1.f, 0.7f, 1.f, muzzle);
			AddBoxC(g, AvatarPart::Head, -0.05f * ns, ny - 0.025f * ns, fz - 0.115f * ns, 0.05f * ns, ny + 0.035f * ns, fz - 0.05f * ns, np);
			FrontPanel(g, AvatarPart::Head, -0.035f * ns, -0.012f * ns, ny - 0.012f * ns, ny + 0.012f * ns, fz - 0.115f * ns, darkPaint, 0.004f);
			FrontPanel(g, AvatarPart::Head, 0.012f * ns, 0.035f * ns, ny - 0.012f * ns, ny + 0.012f * ns, fz - 0.115f * ns, darkPaint, 0.004f);
		} else if (f.nose == NoseShape::Beak) { // bec : deux cônes à quatre pans
			const Paint beak = MakePaint(a, "accent", "leather");
			AddFrustum(g, AvatarPart::Head, {0, ny - 0.02f * ns, fz + 0.01f}, {0, ny - 0.07f * ns, fz - 0.2f * ns}, 0.085f * ns, 0.f, 4, beak, 0.8f, kPi / 4.f);
			AddFrustum(g, AvatarPart::Head, {0, ny - 0.075f * ns, fz + 0.01f}, {0, ny - 0.085f * ns, fz - 0.12f * ns}, 0.06f * ns, 0.f, 4, Solid(Shade(beak.color, 0.8f), beak.mat), 0.6f, kPi / 4.f);
		}
	}

	// Bouche.
	const bool beak = f.nose == NoseShape::Beak, snout = f.nose == NoseShape::Snout;
	if (f.mouth != MouthShape::None && !hidden.mouth && !beak) {
		const size_t mouthStart = g.quads.size();
		const float my = hh * 0.27f + f.mouthOffsetY * hh * 0.55f;
		const float mw = 0.085f * rg.hs * f.mouthScale;
		const float zM = fz - 0.006f - (snout ? 0.10f * f.noseScale * rg.hs : mask ? 0.026f : 0.f);
		MouthShape shape = f.mouth;
		if (e == Expression::Happy)
			shape = MouthShape::Smile;
		else if (e == Expression::Sad)
			shape = MouthShape::Frown;
		else if (e == Expression::Angry)
			shape = MouthShape::Fang;
		else if (e == Expression::Surprised)
			shape = MouthShape::Open;
		else if (e == Expression::Focused)
			shape = MouthShape::Line;
		else if (e == Expression::Ko)
			shape = MouthShape::Open;
		if (g.soft)
			SculptMouth(g, a, rg, shape, my, mw, zM);
		else
		switch (shape) {
		case MouthShape::Line:
			FrontPanel(g, AvatarPart::Head, -mw * 0.7f, mw * 0.7f, my - 0.011f, my + 0.011f, zM, mouthPaint, 0.008f);
			break;
		case MouthShape::Smile:
			FrontBar(g, AvatarPart::Head, -mw, my + 0.035f, -mw * 0.45f, my - 0.005f, 0.018f * rg.hs, zM, mouthPaint);
			FrontPanel(g, AvatarPart::Head, -mw * 0.45f, mw * 0.45f, my - 0.018f, my + 0.008f, zM, mouthPaint, 0.008f);
			FrontBar(g, AvatarPart::Head, mw * 0.45f, my - 0.005f, mw, my + 0.035f, 0.018f * rg.hs, zM, mouthPaint);
			break;
		case MouthShape::Frown:
			FrontBar(g, AvatarPart::Head, -mw, my - 0.02f, -mw * 0.45f, my + 0.015f, 0.018f * rg.hs, zM, mouthPaint);
			FrontPanel(g, AvatarPart::Head, -mw * 0.45f, mw * 0.45f, my + 0.008f, my + 0.03f, zM, mouthPaint, 0.008f);
			FrontBar(g, AvatarPart::Head, mw * 0.45f, my + 0.015f, mw, my - 0.02f, 0.018f * rg.hs, zM, mouthPaint);
			break;
		case MouthShape::Open:
			FrontPanel(g, AvatarPart::Head, -mw * 0.45f, mw * 0.45f, my - 0.045f, my + 0.035f, zM, darkPaint, 0.008f);
			FrontPanel(g, AvatarPart::Head, -mw * 0.3f, mw * 0.3f, my - 0.035f, my + 0.005f, zM - 0.003f, mouthPaint, 0.006f);
			break;
		case MouthShape::Fang:
			FrontPanel(g, AvatarPart::Head, -mw * 0.75f, mw * 0.75f, my - 0.015f, my + 0.015f, zM, darkPaint, 0.008f);
			for (int s = -1; s <= 1; s += 2)
				FrontBar(g, AvatarPart::Head, float(s) * mw * 0.38f, my - 0.01f, float(s) * mw * 0.38f, my - 0.065f, 0.02f * rg.hs, zM - 0.004f, whitePaint);
			break;
		case MouthShape::Grin:
			FrontPanel(g, AvatarPart::Head, -mw * 0.8f, mw * 0.8f, my - 0.032f, my + 0.025f, zM, darkPaint, 0.008f);
			for (int k = -2; k <= 2; ++k)
				FrontPanel(g, AvatarPart::Head, float(k) * mw * 0.28f - 0.01f, float(k) * mw * 0.28f + 0.01f, my - 0.012f, my + 0.02f, zM - 0.004f, whitePaint, 0.006f);
			break;
		default: break;
		}
		if (expr.micro == MicroExpression::Tongue)
			FrontPanel(g, AvatarPart::Head, -mw * 0.22f, mw * 0.28f, my - 0.085f, my, zM - 0.008f, Solid(sdl3::Rgba(228, 96, 116), MaterialType::Plastic), 0.012f);
		TiltFrom(g, mouthStart, {0.f, my, 0.f}, f.mouthTilt * 0.6f);
		for (size_t i = mouthStart; i < g.quads.size(); ++i)
			for (FVector3 &p : g.quads[i].p)
				p.x += f.mouthOffsetX * hw;
	}
	// Moustache et barbe ; les moustaches de félin, la cicatrice et la barbe naissante sont peintes (marks.cpp).
	if (f.mustache != MustacheStyle::None && !hidden.mouth) {
		const Paint mp = Solid(f.hair == HairStyle::None ? sdl3::Rgba(90, 70, 55) : f.hairColor, MaterialType::Matte);
		const float my = hh * 0.34f + f.mouthOffsetY * hh * 0.55f;
		const float mw = 0.075f * rg.hs;
		FrontPanel(g, AvatarPart::Head, -mw, mw, my - 0.012f, my + 0.014f, fz - 0.01f, mp, 0.008f);
		if (f.mustache == MustacheStyle::Handlebar) {
			FrontBar(g, AvatarPart::Head, -mw, my, -mw * 1.55f, my + 0.05f, 0.018f * rg.hs, fz - 0.012f, mp);
			FrontBar(g, AvatarPart::Head, mw, my, mw * 1.55f, my + 0.05f, 0.018f * rg.hs, fz - 0.012f, mp);
		}
	}
	if (f.beard != BeardStyle::None && f.beard != BeardStyle::Stubble && !hidden.mouth && !g.soft) {
		const Paint bp = Solid(f.hair == HairStyle::None ? sdl3::Rgba(90, 70, 55) : f.hairColor, MaterialType::Matte, PatternType::None, Shade(f.hairColor, 0.75f), 0.8f);
		const float chin = hh * 0.10f;
		FrontPanel(g, AvatarPart::Head, -hw * 0.72f, hw * 0.72f, chin - (f.beard == BeardStyle::Long ? 0.12f : 0.02f), hh * 0.25f, fz - 0.012f, bp, 0.016f);
		for (int side = -1; side <= 1; side += 2)
			FrontPanel(g, AvatarPart::Head, float(side) * hw * 0.86f - 0.025f, float(side) * hw * 0.86f + 0.025f, hh * 0.22f, hh * 0.44f, fz - 0.008f, bp, 0.008f);
		if (f.beard == BeardStyle::Goatee)
			AddBoxC(g, AvatarPart::Head, -0.045f * rg.hs, chin - 0.07f * rg.hs, fz - 0.02f, 0.045f * rg.hs, hh * 0.24f, fz - 0.002f, bp);
		if (f.beard == BeardStyle::Braided) {
			AddBoxC(g, AvatarPart::Head, -0.04f * rg.hs, chin - 0.22f * rg.hs, fz - 0.04f, 0.04f * rg.hs, chin, fz - 0.01f, bp, 0.05f, 0x3F, 4.2f);
			AddBoxC(g, AvatarPart::Head, -0.055f * rg.hs, chin - 0.24f * rg.hs, fz - 0.045f, 0.055f * rg.hs, chin - 0.20f * rg.hs, fz - 0.005f,
					Solid(PaletteAt(a, "accent").color, MaterialType::Metallic));
		}
	}

	}
	// Les traits épousent une tête courbe.
	if (g.soft)
		DrapeFace(g, rg, faceStart);
	else if (f.headShape == HeadShape::Spherical || f.headShape == HeadShape::Conical)
		for (size_t i = faceStart; i < g.quads.size(); ++i)
			for (FVector3 &p : g.quads[i].p)
				if (p.z < -hd * 0.6f)
					p.z += FaceDepth(f.headShape, rg, p.x, p.y);
	for (size_t i = faceStart; i < g.quads.size(); ++i)
		g.quads[i].face = 1;
}

void BuildHair(Geom &g, const Appearance &a, const RigGeom &rg) {
	const Face &f = a.face;
	const float hw = rg.headW, hd = rg.headD, hh = rg.headH, fz = -hd;
	const FaceOcclusion hidden = OcclusionOf(a);
	const float hairSway = f.hairPhysics ? 1.f : 0.f;
	if (g.soft && f.beard != BeardStyle::None && !hidden.mouth)
		SculptBeard(g, a, rg);
	if (g.soft && f.hair != HairStyle::None && !hidden.hair && SculptHair(g, a, rg))
		return;
	// Coiffure.
	if (f.hair != HairStyle::None && !hidden.hair) {
		const Paint hp = Solid(f.hairColor, f.hair == HairStyle::Flame ? MaterialType::Emissive : MaterialType::Matte, PatternType::None,
							   Shade(f.hairColor, 0.75f), 0.75f, f.hair == HairStyle::Flame ? 1.2f : 0.f);
		const Paint trim = Solid(Shade(f.hairColor, 0.82f), MaterialType::Matte, PatternType::None, f.hairColor, 0.8f);
		const float capY0 = hh - 0.055f * rg.hs, capY1 = hh + 0.045f * rg.hs;
		const float capX = hw + 0.018f * rg.hs, capZ = hd + 0.018f * rg.hs;
		const bool curved = f.headShape == HeadShape::Spherical || f.headShape == HeadShape::Circular || f.headShape == HeadShape::Conical;
		const bool showTop = !hidden.hairTop;
		const auto cap = [&] { // calotte : boîte sur une tête carrée, dôme sur une tête ronde
			if (f.headShape == HeadShape::Spherical)
				AddEllipsoid(g, AvatarPart::Head, {0, hh * 0.5f, 0.012f}, {hw * 1.12f, hh * 0.57f, hd * 1.12f}, hp, 14, 5, 0.38f, 1.f);
			else if (f.headShape == HeadShape::Conical)
				AddFrustum(g, AvatarPart::Head, {0, hh * 0.72f, 0}, {0, hh * 1.2f, 0}, hw * 0.66f, 0.f, 12, hp, 1.f, 0.f, false);
			else if (f.headShape == HeadShape::Circular)
				AddEllipsoid(g, AvatarPart::Head, {0, hh * 0.52f, 0}, {hh * 0.57f, hh * 0.55f, hd * 1.12f}, hp, 14, 4, 0.5f, 1.f);
			else
				AddBoxC(g, AvatarPart::Head, -capX, capY0, -capZ, capX, capY1, capZ, hp);
		};
		(void)curved;
		switch (f.hair) {
		case HairStyle::Short:
			cap();
			FrontPanel(g, AvatarPart::Head, -capX * 0.9f, -capX * 0.2f, hh * 0.76f, capY0 + 0.005f, fz - 0.012f, trim, 0.018f);
			FrontPanel(g, AvatarPart::Head, -capX * 0.12f, capX * 0.55f, hh * 0.80f, capY0 + 0.005f, fz - 0.012f, trim, 0.018f);
			for (int side = -1; side <= 1; side += 2)
				AddBoxC(g, AvatarPart::Head, float(side) * hw - 0.018f, hh * 0.34f, -hd * 0.55f, float(side) * hw + 0.018f, hh * 0.8f, hd * 0.72f, trim);
			break;
		case HairStyle::Spiky:
			cap();
			if (showTop)
				for (int row = 0; row < 3; ++row) // pointes : pyramides sur trois rangs
					for (int k = -1; k <= 1; ++k) {
						const float sx = (float(k) + (row % 2 ? 0.3f : 0.f)) * 0.14f * rg.hs, sz = (float(row) - 1.f) * 0.15f * rg.hs;
						AddFrustum(g, AvatarPart::Head, {sx, capY1 - 0.02f, sz}, {sx * 1.3f, capY1 + 0.15f * rg.hs, sz + 0.05f * rg.hs}, 0.085f * rg.hs, 0.f, 4, trim, 1.f, kPi / 4.f);
					}
			FrontPanel(g, AvatarPart::Head, -capX * 0.85f, -capX * 0.15f, hh * 0.8f, capY0, fz - 0.01f, trim, 0.015f);
			break;
		case HairStyle::Long:
		case HairStyle::Bob: {
			const bool longHair = f.hair == HairStyle::Long;
			const float length = longHair ? (0.35f + f.hairLength * 0.9f) : 0.16f;
			cap();
			AddBoxC(g, AvatarPart::Head, -capX, hh * 0.55f, hd * 0.2f, capX, capY0 + 0.01f, capZ, hp);
			for (int side = -1; side <= 1; side += 2) {
				const float x0 = side > 0 ? hw - 0.015f : -hw - 0.045f, x1 = side > 0 ? hw + 0.045f : -hw + 0.015f;
				AddBoxC(g, AvatarPart::Head, x0, hh * 0.18f, -hd * 0.75f, x1, capY0 + 0.01f, hd * 0.85f, trim, 0.015f * hairSway, 0x3F, 1.7f);
			}
			if (longHair)
				AddBoxC(g, AvatarPart::Head, -capX * 0.88f, -length, hd * 0.35f, capX * 0.88f, capY0, capZ, hp, 0.085f * hairSway, 0x3F ^ (1u << 2), 2.3f);
			FrontPanel(g, AvatarPart::Head, -capX * 0.9f, -capX * 0.1f, hh * 0.77f, capY0 + 0.005f, fz - 0.014f, trim, 0.02f);
			FrontPanel(g, AvatarPart::Head, capX * 0.05f, capX * 0.8f, hh * 0.74f, capY0 + 0.005f, fz - 0.014f, trim, 0.02f);
			break;
		}
		case HairStyle::Ponytail:
			cap();
			AddBoxC(g, AvatarPart::Head, -0.035f * rg.hs, hh * 0.55f, capZ - 0.01f, 0.035f * rg.hs, hh * 0.72f, capZ + 0.05f * rg.hs,
					Solid(PaletteAt(a, "accent").color, MaterialType::Plastic));
			AddBoxC(g, AvatarPart::Head, -0.055f * rg.hs, hh * 0.1f, capZ + 0.02f, 0.055f * rg.hs, hh * 0.68f, capZ + 0.11f * rg.hs, trim, 0.07f * hairSway, 0x3F, 3.1f);
			FrontPanel(g, AvatarPart::Head, -capX * 0.8f, capX * 0.3f, hh * 0.78f, capY0 + 0.005f, fz - 0.014f, trim, 0.02f);
			break;
		case HairStyle::Mohawk:
			AddBoxC(g, AvatarPart::Head, -0.06f * rg.hs, capY0, -capZ, 0.06f * rg.hs, capY1, capZ, hp);
			for (int k = 0; showTop && k < 4; ++k)
				AddBoxC(g, AvatarPart::Head, -0.035f * rg.hs, capY1 - 0.005f, -hd * 0.7f + float(k) * hd * 0.38f, 0.035f * rg.hs,
						capY1 + (0.13f + float(k) * 0.02f) * rg.hs, -hd * 0.35f + float(k) * hd * 0.38f, Solid(f.hairColor, MaterialType::Emissive, PatternType::None,
																																	 Shade(f.hairColor, 0.7f), 0.5f, 0.7f));
			for (int side = -1; side <= 1; side += 2)
				AddBoxC(g, AvatarPart::Head, float(side) * hw - 0.012f, hh * 0.5f, -hd * 0.3f, float(side) * hw + 0.012f, hh * 0.8f, hd * 0.6f, trim);
			break;
		case HairStyle::Afro:
			AddEllipsoid(g, AvatarPart::Head, {0, hh * 0.72f, 0.06f * rg.hs}, {capX * 1.5f, hh * 0.62f, capZ * 1.22f}, hp, 12, 7, -0.55f, 1.f);
			for (int side = -1; side <= 1; side += 2)
				AddBoxC(g, AvatarPart::Head, float(side) * hw - 0.02f, hh * 0.25f, -hd * 0.5f, float(side) * (hw + 0.09f * rg.hs), hh * 0.7f, hd * 0.7f, trim);
			break;
		case HairStyle::Flame:
			cap();
			for (int k = -2; k <= 2; ++k) {
				const float sx = float(k) * 0.075f * rg.hs;
				const float hgt = (0.16f - std::fabs(float(k)) * 0.03f) * rg.hs;
				if (showTop)
					AddFrustum(g, AvatarPart::Head, {sx, capY1 - 0.02f, 0}, {sx, capY1 + hgt * 1.5f, 0.02f}, 0.06f * rg.hs, 0.f, 5,
						Solid(MixCol(f.hairColor, sdl3::Rgba(255, 200, 60), 0.35f), MaterialType::Emissive, PatternType::None, f.hairColor, 0.4f, 1.4f));
			}
			break;
		case HairStyle::Antenna:
			for (int side = -1; side <= 1; side += 2) {
				const float ax = float(side) * 0.12f * rg.hs;
				AddBoxC(g, AvatarPart::Head, ax - 0.012f * rg.hs, capY1 - 0.01f, -0.01f, ax + 0.012f * rg.hs, capY1 + 0.22f * rg.hs, 0.01f,
						Solid(PaletteAt(a, "metal").color, MaterialType::Metallic, PatternType::None, Shade(PaletteAt(a, "metal").color, 0.7f), 0.3f));
				AddBoxC(g, AvatarPart::Head, ax - 0.03f * rg.hs, capY1 + 0.2f * rg.hs, -0.025f * rg.hs, ax + 0.03f * rg.hs, capY1 + 0.28f * rg.hs, 0.025f * rg.hs,
						Solid(PaletteAt(a, "glow").color, MaterialType::Emissive, PatternType::None, PaletteAt(a, "glow").color, 0.2f, 1.8f));
			}
			break;
		default: break;
		}
	}
}

// ── Appendices ───────────────────────────────────────────────────────────────

/// Aileron, piquant ou plume : base en losange, pointe unique.
void AddFin(Geom &g, BoneId bone, FVector3 a, FVector3 b, FVector3 tip, float half, const Paint &paint) {
	const FVector3 side = (b - a).Cross(tip - a);
	if (side.LengthSq() < 1e-12f)
		return;
	const FVector3 n = side.Normalized() * half, m = (a + b) * 0.5f;
	const FVector3 l = m - n, r = m + n;
	AddQuad(g, bone, {a, r, tip, tip}, paint);
	AddQuad(g, bone, {r, b, tip, tip}, paint);
	AddQuad(g, bone, {b, l, tip, tip}, paint);
	AddQuad(g, bone, {l, a, tip, tip}, paint);
	AddQuad(g, bone, {a, l, b, r}, paint);
	++g.boxes;
}
/// Voile à deux faces (membrane d'aile, nageoire).
void AddSail(Geom &g, BoneId bone, FVector3 a, FVector3 b, FVector3 c, FVector3 d, const Paint &paint) {
	const bool tri = (d - c).LengthSq() < 1e-10f;
	AddQuad(g, bone, {a, b, c, d}, paint);
	AddQuad(g, bone, tri ? std::array{a, c, b, b} : std::array{a, d, c, b}, paint);
}

void BuildAppendix(Geom &g, const Appearance &a, const Appendix &ap, const RigGeom &rg) {
	Paint main = MakePaint(a, ap.colorRole, ap.accentRole), accent = MakePaint(a, ap.accentRole, ap.colorRole);
	if (ap.ownColors)
		main.color = accent.alt = ap.color, main.alt = accent.color = ap.accentColor;
	if (BuildAttachment(g, a, ap, rg, main, accent))
		return;
	const float s = ap.size, len = ap.length, depth = rg.TorsoDepth(), by = rg.bodyTop;
	const BoneId body = AvatarPart::Body, head = AvatarPart::Head;
	switch (ap.type) {
	case AppendixType::Fins:
		if (ap.variant == "side") {
			for (int side = -1; side <= 1; side += 2)
				for (AvatarPart p : {AvatarPart::ArmRight, AvatarPart::ArmLeft}) {
					if ((p == AvatarPart::ArmRight) != (side > 0))
						continue;
					const float x = float(side) * rg.armHalf;
					AddFin(g, p, {x, -0.05f * rg.al, 0.02f}, {x, -0.36f * rg.al, 0.02f}, {x + float(side) * 0.17f * s, -0.36f * rg.al * len, 0.10f * s}, 0.016f, main);
				}
		} else if (ap.variant == "crest") {
			for (int k = 0; k < 4; ++k) {
				const float z = (-0.62f + 0.46f * float(k)) * rg.headD, y = HeadTop(a, rg, 0.f) - 0.02f;
				AddFin(g, head, {0, y, z}, {0, y, z + 0.13f * rg.hs}, {0, y + (0.20f - 0.025f * float(k)) * s * len, z + 0.17f * rg.hs}, 0.014f, k % 2 ? accent : main);
			}
		} else {
			AddFin(g, body, {0, by * 0.32f, depth - 0.01f}, {0, by * 0.86f, depth - 0.01f}, {0, by * 0.42f, depth + 0.26f * s * len}, 0.035f, main);
			for (int side = -1; side <= 1; side += 2)
				AddFin(g, head, {float(side) * rg.headW, rg.headH * 0.36f, 0.f}, {float(side) * rg.headW, rg.headH * 0.66f, 0.04f},
					   {float(side) * (rg.headW + 0.15f * s * ap.spread), rg.headH * 0.56f, 0.14f}, 0.012f, accent);
		}
		break;
	case AppendixType::Tentacles: {
		const int count = std::clamp(ap.count, 1, 8);
		for (int k = 0; k < count; ++k) {
			const float a01 = count == 1 ? 0.f : float(k) / float(count - 1) * 2.f - 1.f;
			const float ang = a01 * 1.25f * std::max(ap.spread, 0.2f);
			const FVector3 at{std::sin(ang) * 0.22f * rg.sw, by * 0.40f, depth};
			std::vector<FVector3> pts;
			std::vector<float> radii;
			for (int i = 0; i < 7; ++i) {
				const float t = float(i) / 6.f;
				pts.push_back(at + FVector3{std::sin(ang) * 0.62f * t * len, (0.24f * std::sin(t * 2.4f) - 0.34f * t) * s, (0.10f + 0.42f * std::cos(ang)) * t * len});
				radii.push_back(0.052f * (1.f - 0.80f * t) * s);
			}
			TubeStyle st;
			st.soft = ap.physics;
			st.stiffness = 0.35f;
			st.wave = 0.07f * s;
			st.waveSpeed = 1.7f + 0.13f * float(k);
			st.phase = float(k) * 1.1f;
			st.keepOut = 1;
			const bool spotted = ap.variant == "spotted";
			AddTube(g, body, pts, radii, st, [&](int i) { return spotted ? (i % 2 ? accent : main) : (i >= 5 ? accent : main); });
		}
		break;
	}
	case AppendixType::Wheels: {
		const float r = 0.17f * s;
		for (int row = 0; row < (ap.count > 1 ? 2 : 1); ++row)
			for (int side = -1; side <= 1; side += 2) {
				const float x = float(side) * (rg.pivotLegX + rg.legHalf + 0.05f), z = ap.count > 1 ? (row ? 0.20f : -0.20f) * len : 0.f;
				const int b = int(g.bones.size());
				Bone bone;
				bone.parent = kLower;
				bone.pivot = {x, rg.legBottom + r, z};
				bone.gain = {};
				bone.spin = std::min(0.45f / std::max(r, 0.05f), 4.f);
				g.bones.push_back(bone);
				const float hw = 0.045f;
				AddFrustum(g, BoneId(b), {-hw, 0, 0}, {hw, 0, 0}, r, r, 12, main);
				AddFrustum(g, BoneId(b), {-hw - 0.012f, 0, 0}, {hw + 0.012f, 0, 0}, r * 0.55f, r * 0.55f, 8, accent);
				for (int k = 0; k < 6; ++k) { // crampons : la rotation se voit
					const float an = float(k) / 6.f * 2.f * kPi;
					const FVector3 o{0, std::cos(an) * r, std::sin(an) * r};
					AddBoxC(g, BoneId(b), -hw - 0.004f, o.y - 0.018f, o.z - 0.018f, hw + 0.004f, o.y + 0.018f, o.z + 0.018f, main);
				}
			}
		break;
	}
	case AppendixType::Tracks: {
		const float r = 0.10f * s, half = 0.24f * len;
		const Paint dark = Solid(Shade(main.color, 0.45f), MaterialType::Plastic);
		for (int side = -1; side <= 1; side += 2) {
			const float x = float(side) * (rg.pivotLegX + rg.legHalf * 0.7f + 0.05f), y = rg.legBottom + r;
			const BoneId low(kLower);
			AddBoxC(g, low, x - 0.07f, y - r, -half, x + 0.07f, y + r, half, dark);
			for (int e = -1; e <= 1; e += 2)
				AddFrustum(g, low, {x - 0.07f, y, float(e) * half}, {x + 0.07f, y, float(e) * half}, r, r, 12, dark);
			for (int k = -1; k <= 1; ++k)
				AddFrustum(g, low, {x - 0.082f, y, float(k) * half * 0.9f}, {x + 0.082f, y, float(k) * half * 0.9f}, r * 0.62f, r * 0.62f, 8, k ? main : accent);
			for (int k = -3; k <= 3; ++k)
				AddBoxC(g, low, x - 0.078f, y + r - 0.006f, float(k) * half * 0.3f - 0.02f, x + 0.078f, y + r + 0.014f, float(k) * half * 0.3f + 0.02f, main);
		}
		break;
	}
	case AppendixType::Spines: {
		const bool crest = ap.variant == "crest";
		if (!crest)
			for (int k = 0; k < 5; ++k) {
				const float y = by * (0.94f - 0.2f * float(k)), h = (0.15f - 0.015f * std::fabs(float(k) - 1.f)) * s * len;
				AddFin(g, body, {0, y - 0.075f * s, depth - 0.01f}, {0, y + 0.05f * s, depth - 0.01f}, {0, y - 0.05f * s, depth + h}, 0.028f * s, k % 2 ? accent : main);
			}
		for (int k = 0; k < (crest ? 5 : 2); ++k) {
			const float z = rg.headD * (crest ? -0.75f + 0.38f * float(k) : 0.15f + 0.45f * float(k)), y = HeadTop(a, rg, 0.f) - 0.02f;
			AddFin(g, head, {0, y, z - 0.05f}, {0, y, z + 0.06f}, {0, y + 0.15f * s * len, z + 0.09f}, 0.024f * s, k % 2 ? accent : main);
		}
		break;
	}
	default: break;
	}
}


// ── Vêtements, armures, accessoires ───────────────────────────────────────────

void BuildPartGeometry(Geom &g, const Appearance &a, const AvatarLayer &l, const RigGeom &rg) {
	const PartDef *def = FindPart(l.partId);
	if (!def || !l.visible)
		return;
	const Paint main = MakePaint(a, l.mainRole, l.accentRole);
	const Paint accent = MakePaint(a, l.accentRole, l.mainRole);
	const Paint dark = Solid(Shade(main.color, 0.72f), main.mat, PatternType::None, Shade(main.alt, 0.6f), main.roughness, main.emission * 0.6f);
	const float margin = def->shellOffset + l.shellOffset * 0.6f + g.lift;
	const float hw = rg.headW, hd = rg.headD, hh = rg.headH;
	const float by = rg.bodyTop;
	const float sway = l.physics ? 0.075f : 0.f;
	g.stiffness = l.stiffness;
	g.damping = l.damping;
	const float ph = float(uint64_t(std::hash<std::string>{}(l.partId)) % 100) * 0.07f;
	const std::string &shape = def->shape;
	auto torsoBox = [&](float y0, float y1, float extra, const Paint &p, float sw = 0.f, uint8_t mask = 0x3F) {
		const float w = std::max(rg.TorsoHalf(y0), rg.TorsoHalf(y1)) + extra;
		AddBoxC(g, AvatarPart::Body, -w, y0, -(rg.TorsoDepth() + extra), w, y1, rg.TorsoDepth() + extra, p, sw, mask, ph);
	};
	auto armBox = [&](AvatarPart part, float y0, float y1, float extra, const Paint &p) {
		const float w = rg.armHalf + extra;
		AddBoxC(g, part, -w, y0, -w, w, y1, w, p);
	};
	auto legBox = [&](AvatarPart part, float y0, float y1, float extra, const Paint &p, float sw = 0.f) {
		const float w = rg.legHalf + extra;
		AddBoxC(g, part, -w, y0, -w, w, y1, w, p, sw, 0x3F, ph);
	};

	if (SculptPart(g, a, l, *def, rg, margin, sway, ph))
		return;
	if (shape == "cap" || shape == "beanie" || shape == "straw") {
		if (shape == "cap") {
			AddBoxC(g, AvatarPart::Head, -hw - 0.02f, hh * 0.78f, -hd - 0.02f, hw + 0.02f, hh + 0.07f, hd + 0.02f, main);
			FrontPanel(g, AvatarPart::Head, -hw * 0.9f, hw * 0.9f, hh * 0.76f, hh * 0.80f, -hd - 0.16f, accent, 0.03f);
		} else if (shape == "beanie") {
			AddBoxC(g, AvatarPart::Head, -hw - 0.025f, hh * 0.66f, -hd - 0.025f, hw + 0.025f, hh + 0.11f, hd + 0.025f, main);
			AddBoxC(g, AvatarPart::Head, -hw - 0.045f, hh * 0.62f, -hd - 0.045f, hw + 0.045f, hh * 0.74f, hd + 0.045f, accent);
			AddBoxC(g, AvatarPart::Head, -0.04f, hh + 0.1f, -0.04f, 0.04f, hh + 0.17f, 0.04f, accent);
		} else {
			AddFrustum(g, AvatarPart::Head, {0, hh * 0.80f, 0}, {0, hh * 0.86f, 0}, hw + 0.30f, hw + 0.26f, 14, accent);
			AddBoxC(g, AvatarPart::Head, -hw - 0.03f, hh * 0.82f, -hd - 0.03f, hw + 0.03f, hh + 0.1f, hd + 0.03f, main);
			AddBoxC(g, AvatarPart::Head, -hw - 0.045f, hh * 0.86f, -hd - 0.045f, hw + 0.045f, hh * 0.93f, hd + 0.045f, dark);
		}
	} else if (shape == "tophat") {
		AddFrustum(g, AvatarPart::Head, {0, hh * 0.94f, 0}, {0, hh * 0.99f, 0}, hw + 0.2f, hw + 0.2f, 14, dark);
		AddFrustum(g, AvatarPart::Head, {0, hh * 0.96f, 0}, {0, hh + 0.42f, 0}, hw * 1.12f, hw * 1.2f, 14, main);
		AddFrustum(g, AvatarPart::Head, {0, hh * 0.98f, 0}, {0, hh + 0.08f, 0}, hw * 1.17f, hw * 1.18f, 14, accent);
	} else if (shape == "wizard") {
		AddFrustum(g, AvatarPart::Head, {0, hh * 0.88f, 0}, {0, hh * 0.94f, 0}, hw + 0.26f, hw + 0.24f, 14, dark);
		AddFrustum(g, AvatarPart::Head, {0, hh * 0.92f, 0}, {0, hh + 0.06f, 0}, hw * 1.30f, hw * 1.16f, 14, accent);
		AddFrustum(g, AvatarPart::Head, {0, hh + 0.05f, 0}, {0, hh + 0.42f, 0.03f}, hw * 1.16f, hw * 0.55f, 14, main);
		AddFrustum(g, AvatarPart::Head, {0, hh + 0.42f, 0.03f}, {0.02f, hh + 0.74f, 0.17f}, hw * 0.55f, 0.f, 14, main);
	} else if (shape == "crown") {
		AddBoxC(g, AvatarPart::Head, -hw - 0.02f, hh * 0.78f, -hd - 0.02f, hw + 0.02f, hh * 0.9f, hd + 0.02f, main);
		for (int k = -2; k <= 2; ++k) {
			const float x = float(k) * hw * 0.45f;
			for (float z : {-hd - 0.005f, hd + 0.005f})
				AddFrustum(g, AvatarPart::Head, {x, hh * 0.88f, z}, {x, hh + (k == 0 ? 0.17f : 0.11f), z}, 0.05f, 0.f, 4, accent, 0.5f, kPi / 4.f);
		}
		FrontPanel(g, AvatarPart::Head, -0.03f, 0.03f, hh * 0.8f, hh * 0.87f, -hd - 0.04f, Solid(PaletteAt(a, "glow").color, MaterialType::Emissive, PatternType::None,
																														   PaletteAt(a, "glow").color, 0.2f, 2.f), 0.01f);
	} else if (shape == "chef") {
		AddBoxC(g, AvatarPart::Head, -hw - 0.05f, hh * 0.82f, -hd - 0.05f, hw + 0.05f, hh + 0.10f, hd + 0.05f, main);
		AddBoxC(g, AvatarPart::Head, -hw - 0.01f, hh + 0.08f, -hd - 0.01f, hw + 0.01f, hh + 0.3f, hd + 0.01f, main);
		AddBoxC(g, AvatarPart::Head, -hw * 0.6f, hh + 0.08f, -hd * 0.6f, hw * 0.6f, hh + 0.34f, hd * 0.6f, accent);
	} else if (shape == "helmet" || shape == "visor_helmet") {
		const bool cyber = shape == "visor_helmet";
		const float ex = margin + (cyber ? 0.02f : 0.0f);
		AddBoxC(g, AvatarPart::Head, -hw - ex, hh * 0.0f, -hd * 0.35f, hw + ex, hh + ex + 0.02f, hd + ex, main);
		AddBoxC(g, AvatarPart::Head, -hw - ex, hh * 0.38f, -hd - ex * 0.7f, hw + ex, hh + ex + 0.02f, -hd + 0.02f, main);
		AddBoxC(g, AvatarPart::Head, -hw - ex, hh * 0.0f, -hd - ex * 0.35f, -hw * 0.55f, hh * 0.6f, hd + ex, main);
		AddBoxC(g, AvatarPart::Head, hw * 0.55f, hh * 0.0f, -hd - ex * 0.35f, hw + ex, hh * 0.6f, hd + ex, main);
		// Fente / visière.
		const float vy = hh * 0.58f;
		FrontPanel(g, AvatarPart::Head, -hw * 0.92f, hw * 0.92f, vy - hh * 0.09f, vy + hh * 0.09f, -hd - ex * 0.9f,
				   Solid(cyber ? PaletteAt(a, "glow").color : PaletteAt(a, "accent").color, cyber ? MaterialType::Emissive : MaterialType::Matte, PatternType::None,
						 sdl3::Rgba(20, 24, 30), 0.25f, cyber ? 1.8f : 0.f), 0.02f);
		if (cyber) {
			FrontPanel(g, AvatarPart::Head, -hw * 0.7f, hw * 0.15f, vy - hh * 0.025f, vy + hh * 0.025f, -hd - ex * 0.9f - 0.025f,
					   Solid(sdl3::Rgba(255, 255, 255), MaterialType::Emissive, PatternType::None, sdl3::Rgba(200, 240, 255), 0.1f, 1.5f), 0.01f);
		}
		AddBoxC(g, AvatarPart::Head, -0.035f, hh + ex + 0.01f, -0.035f, 0.035f, hh + ex + 0.12f, 0.035f, accent);
		if (cyber) {
			for (int side = -1; side <= 1; side += 2)
				AddBoxC(g, AvatarPart::Head, float(side) * (hw + ex) - 0.02f, hh * 0.48f, -0.05f, float(side) * (hw + ex) + 0.03f, hh * 0.66f, 0.05f, accent);
		}
	} else if (shape == "hood") {
		const float ex = margin + 0.03f;
		AddBoxC(g, AvatarPart::Head, -hw - ex, hh * 0.25f, hd * 0.05f, hw + ex, hh + ex + 0.03f, hd + ex, main, sway * 0.3f, 0x3F, ph);
		AddBoxC(g, AvatarPart::Head, -hw - ex, hh * 0.78f, -hd - ex * 0.6f, hw + ex, hh + ex + 0.03f, hd + ex, main, sway * 0.3f, 0x3F, ph);
		for (int side = -1; side <= 1; side += 2)
			AddBoxC(g, AvatarPart::Head, float(side) * hw, hh * 0.25f, -hd * 0.5f, float(side) * (hw + ex), hh * 0.85f, hd + ex, main, sway * 0.3f, 0x3F, ph);
		// Capuche retombant sur les épaules.
		AddBoxC(g, AvatarPart::Body, -0.3f * rg.sw, by - 0.12f, hd * 0.2f, 0.3f * rg.sw, by + 0.05f, rg.TorsoDepth() + 0.12f, dark, sway * 0.6f, 0x3F, ph);
	} else if (shape == "halo") {
		const sdl3::Color gc = PaletteAt(a, "glow").color;
		const Paint gp = Solid(gc, MaterialType::Emissive, PatternType::None, gc, 0.2f, 2.f);
		AddRing(g, AvatarPart::Head, {0, hh + 0.24f, 0}, 0.24f * rg.hs, 0.05f, gp, 14);
	} else if (shape == "headband") {
		AddBoxC(g, AvatarPart::Head, -hw - 0.02f, hh * 0.68f, -hd - 0.02f, hw + 0.02f, hh * 0.75f, hd + 0.02f, main);
		AddBoxC(g, AvatarPart::Head, hw * 0.2f, hh * 0.66f, hd * 0.5f, hw * 0.42f, hh * 0.3f, hd * 0.7f, accent, 0.05f, 0x3F, ph);
	} else if (shape == "glasses" || shape == "sunglasses" || shape == "monocle" || shape == "visor" || shape == "respirator" || shape == "oni" ||
			   shape == "eyepatch" || shape == "goggles") {
		const float z = -hd - 0.035f - margin * 0.6f;
		const float ey = hh * 0.61f;
		const float ox = 0.108f * rg.hs;
		if (shape == "glasses" || shape == "sunglasses" || shape == "goggles") {
			const bool sun = shape == "sunglasses", gog = shape == "goggles";
			const float w = gog ? 0.095f * rg.hs : 0.075f * rg.hs;
			const float h = gog ? 0.09f * rg.hs : 0.058f * rg.hs;
			const float y = gog ? hh * 0.78f : ey;
			for (int side = -1; side <= 1; side += 2) {
				FrontPanel(g, AvatarPart::Head, float(side) * ox - w, float(side) * ox + w, y - h, y + h, z,
						   Solid(sun ? sdl3::Rgba(18, 22, 30) : (gog ? PaletteAt(a, "metal").color : sdl3::Rgba(180, 220, 240)),
								  sun || gog ? MaterialType::Glass : MaterialType::Glass, PatternType::None, sdl3::Rgba(20, 28, 40), 0.25f), 0.02f);
				FrontPanel(g, AvatarPart::Head, float(side) * ox - w - 0.012f, float(side) * ox + w + 0.012f, y + h, y + h + 0.018f, z, main, 0.012f);
				FrontPanel(g, AvatarPart::Head, float(side) * ox - w - 0.012f, float(side) * ox + w + 0.012f, y - h - 0.018f, y - h, z, main, 0.012f);
				if (gog)
					FrontPanel(g, AvatarPart::Head, float(side) * ox - w * 0.6f, float(side) * ox + w * 0.1f, y - h * 0.5f, y + h * 0.6f, z - 0.012f,
							   Solid(PaletteAt(a, "glow").color, MaterialType::Emissive, PatternType::None, PaletteAt(a, "glow").color, 0.2f, 1.4f), 0.006f);
			}
			FrontPanel(g, AvatarPart::Head, -ox + w * 0.7f, ox - w * 0.7f, y - 0.016f, y + 0.016f, z, main, 0.015f);
		} else if (shape == "monocle") {
			const float r = 0.07f * rg.hs;
			FrontPanel(g, AvatarPart::Head, ox - r, ox + r, ey - r, ey + r, z, Solid(sdl3::Rgba(190, 230, 250), MaterialType::Glass, PatternType::None, sdl3::Rgba(60, 90, 110), 0.2f), 0.015f);
			for (int k = 0; k < 8; ++k) {
				const float turn = float(k) / 8.f * kPi * 2.f;
				AddBoxC(g, AvatarPart::Head, ox + std::cos(turn) * r - 0.012f, ey + std::sin(turn) * r - 0.012f, z - 0.018f, ox + std::cos(turn) * r + 0.012f,
						ey + std::sin(turn) * r + 0.012f, z + 0.002f, accent);
			}
			FrontBar(g, AvatarPart::Head, ox + r, ey - r, ox + r + 0.09f, ey - r - 0.22f, 0.012f, z, accent);
		} else if (shape == "visor") {
			FrontPanel(g, AvatarPart::Head, -ox - 0.1f * rg.hs, ox + 0.1f * rg.hs, ey - 0.055f * rg.hs, ey + 0.055f * rg.hs, z,
					   Solid(PaletteAt(a, "glow").color, MaterialType::Emissive, PatternType::None, PaletteAt(a, "glow").color, 0.2f, 2.f), 0.02f);
			FrontPanel(g, AvatarPart::Head, -ox - 0.09f * rg.hs, ox + 0.09f * rg.hs, ey + 0.045f * rg.hs, ey + 0.065f * rg.hs, z, main, 0.02f);
			for (int side = -1; side <= 1; side += 2)
				AddBoxC(g, AvatarPart::Head, float(side) * (hw + 0.015f) - 0.02f, ey - 0.025f, -0.02f, float(side) * (hw + 0.015f) + 0.02f, ey + 0.025f, 0.06f, main);
		} else if (shape == "respirator") {
			AddBoxC(g, AvatarPart::Head, -0.11f * rg.hs, hh * 0.14f, -hd - 0.07f, 0.11f * rg.hs, hh * 0.42f, -hd + 0.02f, main);
			for (int side = -1; side <= 1; side += 2)
				AddBoxC(g, AvatarPart::Head, float(side) * 0.14f * rg.hs - 0.045f, hh * 0.18f, -hd - 0.08f, float(side) * 0.14f * rg.hs + 0.045f, hh * 0.36f, -hd + 0.02f, accent);
			FrontPanel(g, AvatarPart::Head, -0.055f, 0.055f, hh * 0.23f, hh * 0.32f, -hd - 0.085f, dark, 0.01f);
		} else if (shape == "oni") {
			AddBoxC(g, AvatarPart::Head, -hw * 0.9f, hh * 0.08f, -hd - 0.06f, hw * 0.9f, hh * 0.86f, -hd + 0.04f, main);
			for (int side = -1; side <= 1; side += 2) {
				FrontBar(g, AvatarPart::Head, float(side) * ox - 0.05f, ey - 0.006f, float(side) * ox + 0.05f, ey + 0.02f, 0.022f, -hd - 0.075f, dark);
				FrontBar(g, AvatarPart::Head, float(side) * 0.1f, hh * 0.86f, float(side) * 0.16f, hh + 0.14f, 0.035f, -hd - 0.04f, accent);
			}
			FrontPanel(g, AvatarPart::Head, -0.07f, 0.07f, hh * 0.16f, hh * 0.24f, -hd - 0.075f, dark, 0.012f);
		} else if (shape == "eyepatch") {
			FrontPanel(g, AvatarPart::Head, ox - 0.075f * rg.hs, ox + 0.075f * rg.hs, ey - 0.06f * rg.hs, ey + 0.06f * rg.hs, z, main, 0.015f);
			FrontBar(g, AvatarPart::Head, -ox + 0.02f, ey + 0.06f, ox + 0.08f, ey + 0.07f, 0.012f, z, accent);
		}
	} else if (shape == "scarf" || shape == "scarf_long" || shape == "collar" || shape == "necklace" || shape == "bandana") {
		const float ny = by - 0.02f;
		const float w = 0.23f * rg.sw + margin;
		if (shape == "scarf" || shape == "scarf_long") {
			AddBoxC(g, AvatarPart::Body, -w, ny, -rg.TorsoDepth() - margin, w, ny + 0.13f, rg.TorsoDepth() + margin, main);
			AddBoxC(g, AvatarPart::Body, -w * 0.86f, ny + 0.01f, -rg.TorsoDepth() - margin - 0.02f, w * 0.86f, ny + 0.17f, -rg.TorsoDepth() - margin + 0.02f, accent, 0.f);
			const float tailLen = shape == "scarf_long" ? 0.45f * rg.tl : 0.24f * rg.tl;
			AddBoxC(g, AvatarPart::Body, 0.08f * rg.sw, ny - tailLen, rg.TorsoDepth() + 0.01f, 0.22f * rg.sw, ny + 0.02f, rg.TorsoDepth() + 0.09f, accent,
					sway * 1.2f, 0x3F, ph);
			AddBoxC(g, AvatarPart::Body, -0.22f * rg.sw, ny - tailLen * 1.2f, -rg.TorsoDepth() - 0.09f, -0.06f * rg.sw, ny, -rg.TorsoDepth() + 0.02f, main,
					sway * 1.4f, 0x3F, ph + 1.3f);
		} else if (shape == "collar") {
			AddBoxC(g, AvatarPart::Body, -0.16f * rg.sw, ny, -rg.TorsoDepth() - 0.03f, 0.16f * rg.sw, ny + 0.09f, rg.TorsoDepth() + 0.03f, main);
			for (int side = -1; side <= 1; side += 2)
				FrontPanel(g, AvatarPart::Head, float(side) * 0.09f * rg.sw - 0.06f, float(side) * 0.09f * rg.sw + 0.06f, hh * 0.0f, hh * 0.1f, -hd - 0.06f, accent, 0.03f);
		} else if (shape == "necklace") {
			AddBoxC(g, AvatarPart::Body, -0.13f * rg.sw, by - 0.035f, -rg.TorsoDepth() - 0.025f, 0.13f * rg.sw, by - 0.02f, -rg.TorsoDepth() + 0.01f, accent);
			AddBoxC(g, AvatarPart::Body, -0.03f, by - 0.12f, -rg.TorsoDepth() - 0.035f, 0.03f, by - 0.04f, -rg.TorsoDepth() + 0.005f,
					Solid(PaletteAt(a, "glow").color, MaterialType::Emissive, PatternType::None, PaletteAt(a, "glow").color, 0.2f, 1.6f));
		} else {
			AddBoxC(g, AvatarPart::Body, -w * 0.9f, ny - 0.05f, -rg.TorsoDepth() - margin, w * 0.9f, ny + 0.08f, rg.TorsoDepth() + margin, main);
			FrontPanel(g, AvatarPart::Body, -0.04f, 0.04f, by - 0.22f, by - 0.04f, -rg.TorsoDepth() - margin - 0.03f, accent, 0.03f);
		}
	} else if (shape == "tshirt" || shape == "sleeves" || shape == "leggings" || shape == "bandages" || shape == "bodysuit") {
		if (shape == "tshirt") {
			torsoBox(by * 0.22f, by, margin, main);
			armBox(AvatarPart::ArmRight, -0.14f * rg.al, rg.armTop, margin * 0.7f, main);
			armBox(AvatarPart::ArmLeft, -0.14f * rg.al, rg.armTop, margin * 0.7f, main);
			AddBoxC(g, AvatarPart::Body, -0.15f * rg.sw, by - 0.005f, -rg.TorsoDepth() - margin - 0.02f, 0.15f * rg.sw, by + 0.03f, -rg.TorsoDepth() + 0.02f, accent);
		} else if (shape == "sleeves") {
			for (AvatarPart p : {AvatarPart::ArmRight, AvatarPart::ArmLeft})
				armBox(p, -0.34f * rg.al, rg.armTop, margin * 0.7f, main);
		} else if (shape == "leggings") {
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft})
				legBox(p, rg.legBottom + 0.08f, rg.legTop, margin * 0.6f, main);
		} else if (shape == "bandages") {
			for (int k = 0; k < 4; ++k)
				torsoBox(by * (0.10f + float(k) * 0.22f), by * (0.18f + float(k) * 0.22f), margin * 0.6f, k % 2 ? accent : main);
			for (AvatarPart p : {AvatarPart::ArmRight, AvatarPart::ArmLeft})
				for (int k = 0; k < 3; ++k)
					armBox(p, rg.armBottom + float(k) * 0.15f * rg.al + 0.1f, rg.armBottom + float(k) * 0.15f * rg.al + 0.2f, margin, k % 2 ? main : accent);
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft})
				for (int k = 0; k < 3; ++k)
					legBox(p, rg.legBottom + float(k) * 0.17f * rg.ll + 0.12f, rg.legBottom + float(k) * 0.17f * rg.ll + 0.22f, margin, k % 2 ? accent : main);
		} else {
			torsoBox(0.f, by, margin * 0.8f, main);
			for (AvatarPart p : {AvatarPart::ArmRight, AvatarPart::ArmLeft})
				armBox(p, rg.armBottom + 0.12f * rg.al, rg.armTop, margin * 0.7f, main);
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft})
				legBox(p, rg.legBottom, rg.legTop, margin * 0.6f, main);
			for (int side = -1; side <= 1; side += 2)
				AddBoxC(g, AvatarPart::Body, float(side) * 0.1f * rg.sw - 0.018f, 0.05f, -rg.TorsoDepth() - margin - 0.02f, float(side) * 0.1f * rg.sw + 0.018f, by * 0.92f,
						-rg.TorsoDepth() - margin + 0.01f, accent);
		}
	} else if (shape == "jacket" || shape == "jacket_shell" || shape == "hoodie" || shape == "vest" || shape == "tunic" || shape == "chestplate" ||
			   shape == "chestplate_heavy" || shape == "robe" || shape == "coat" || shape == "overalls" || shape == "sash" || shape == "harness") {
		const bool heavy = shape == "chestplate_heavy", plate = shape == "chestplate" || heavy;
		const float extra = margin + (plate ? 0.018f : 0.0f);
		torsoBox(0.02f * by, by, extra, main);
		if (shape != "vest" && shape != "sash" && shape != "harness" && shape != "overalls") {
			const float sleeveBottom = (shape == "coat" || shape == "jacket" || shape == "jacket_shell") ? rg.armBottom + 0.16f * rg.al : -0.32f * rg.al;
			for (AvatarPart p : {AvatarPart::ArmRight, AvatarPart::ArmLeft})
				armBox(p, sleeveBottom, rg.armTop, extra, main);
		}
		if (shape == "overalls") {
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft})
				legBox(p, rg.legBottom + 0.08f, by * 0.16f, margin * 0.5f, main);
		}
		if (shape == "robe" || shape == "coat") {
			const float len = (shape == "robe" ? 0.52f : 0.46f) * rg.tl;
			const float wBot = 0.30f * rg.sw + extra;
			AddBoxC(g, AvatarPart::Body, -wBot, -len, -rg.TorsoDepth() - extra, wBot, 0.08f, rg.TorsoDepth() + extra, main, sway * 1.15f, 0x3F, ph);
			FrontPanel(g, AvatarPart::Body, -0.045f, 0.045f, -len + 0.05f, by, -rg.TorsoDepth() - extra - 0.02f, accent, 0.02f);
		}
		if (shape == "chestplate" || heavy) {
			for (AvatarPart p : {AvatarPart::ArmRight, AvatarPart::ArmLeft}) {
				const float sh = rg.armHalf + extra + (heavy ? 0.07f : 0.045f);
				AddBoxC(g, p, -sh, rg.armTop - (heavy ? 0.16f : 0.12f), -sh, sh, rg.armTop + 0.03f, sh, accent);
			}
			AddBoxC(g, AvatarPart::Body, -0.19f * rg.sw, by * 0.55f, -rg.TorsoDepth() - extra - 0.03f, 0.19f * rg.sw, by * 0.92f, -rg.TorsoDepth() - extra + 0.01f, accent);
			AddBoxC(g, AvatarPart::Body, -0.25f * rg.waist - extra, 0.0f, -rg.TorsoDepth() - extra - 0.02f, 0.25f * rg.waist + extra, 0.12f, rg.TorsoDepth() + extra + 0.02f, dark);
		} else if (shape == "jacket" || shape == "hoodie" || shape == "jacket_shell") {
			// Fermeture / poche / col.
			FrontPanel(g, AvatarPart::Body, -0.02f, 0.02f, 0.04f, by * 0.92f, -rg.TorsoDepth() - extra - 0.012f, accent, 0.012f);
			if (shape == "hoodie") {
				AddBoxC(g, AvatarPart::Head, -hw - 0.05f, hh * 0.25f, hd * 0.4f, hw + 0.05f, hh * 0.9f, hd + 0.1f, dark);
				AddBoxC(g, AvatarPart::Body, -0.13f * rg.sw, by * 0.16f, -rg.TorsoDepth() - extra - 0.025f, 0.13f * rg.sw, by * 0.36f, -rg.TorsoDepth() - extra + 0.01f, accent);
			}
			if (shape == "jacket" || shape == "jacket_shell") {
				AddBoxC(g, AvatarPart::Body, -0.25f * rg.sw - extra, by - 0.05f, -0.15f * rg.td - extra, 0.25f * rg.sw + extra, by + 0.07f, 0.15f * rg.td + extra, accent);
			}
		} else if (shape == "vest") {
			FrontPanel(g, AvatarPart::Body, -0.15f * rg.sw, 0.15f * rg.sw, by * 0.35f, by * 0.8f, -rg.TorsoDepth() - extra - 0.02f, accent, 0.015f);
			for (int k = -1; k <= 1; ++k)
				AddBoxC(g, AvatarPart::Body, float(k) * 0.03f - 0.008f, by * 0.4f, -rg.TorsoDepth() - extra - 0.035f, float(k) * 0.03f + 0.008f, by * 0.48f,
						-rg.TorsoDepth() - extra - 0.02f, dark);
		} else if (shape == "tunic") {
			const float hem = std::max(0.29f * rg.sw, 0.27f * rg.sw + extra);
			AddBoxC(g, AvatarPart::Body, -hem, -0.20f * rg.tl, -rg.TorsoDepth() - extra, hem, 0.08f, rg.TorsoDepth() + extra, main, sway, 0x3F, ph);
			AddBoxC(g, AvatarPart::Body, -hem - 0.008f, 0.02f * by, -rg.TorsoDepth() - extra - 0.008f, hem + 0.008f, 0.08f, rg.TorsoDepth() + extra + 0.008f, accent);
			FrontPanel(g, AvatarPart::Body, -0.06f, 0.06f, by * 0.78f, by * 0.9f, -rg.TorsoDepth() - extra - 0.02f, accent, 0.015f);
		} else if (shape == "overalls") {
			for (int side = -1; side <= 1; side += 2)
				FrontPanel(g, AvatarPart::Body, float(side) * 0.12f * rg.sw - 0.02f, float(side) * 0.12f * rg.sw + 0.02f, by * 0.4f, by * 0.95f, -rg.TorsoDepth() - extra - 0.015f, accent, 0.012f);
			FrontPanel(g, AvatarPart::Body, -0.14f * rg.sw, 0.14f * rg.sw, by * 0.3f, by * 0.7f, -rg.TorsoDepth() - extra - 0.02f, accent, 0.015f);
		} else if (shape == "sash") {
			AddBoxC(g, AvatarPart::Body, -0.26f * rg.sw - extra, by * 0.42f, -rg.TorsoDepth() - extra, 0.26f * rg.sw + extra, by * 0.55f, rg.TorsoDepth() + extra, accent);
			AddBoxC(g, AvatarPart::Body, 0.16f * rg.sw, by * 0.2f, rg.TorsoDepth() + 0.02f, 0.26f * rg.sw, by * 0.5f, rg.TorsoDepth() + 0.09f, main, sway, 0x3F, ph);
		} else if (shape == "harness") {
			for (int side = -1; side <= 1; side += 2)
				FrontPanel(g, AvatarPart::Body, float(side) * 0.13f * rg.sw - 0.025f, float(side) * 0.13f * rg.sw + 0.025f, 0.02f, by * 0.95f, -rg.TorsoDepth() - extra - 0.015f, accent, 0.012f);
			AddBoxC(g, AvatarPart::Body, -0.25f * rg.waist - extra, 0.01f, -rg.TorsoDepth() - extra - 0.01f, 0.25f * rg.waist + extra, 0.09f, rg.TorsoDepth() + extra + 0.01f, accent);
			FrontPanel(g, AvatarPart::Body, -0.035f, 0.035f, 0.02f, 0.075f, -rg.TorsoDepth() - extra - 0.03f, Solid(PaletteAt(a, "metal").color, MaterialType::Metallic));
		}
	} else if (shape == "cape" || shape == "cape_short" || shape == "wings_feather" || shape == "wings_mech" || shape == "wings_demon" ||
			   shape == "backpack" || shape == "jetpack" || shape == "quiver" || shape == "banner" || shape == "shell") {
		const float bz = rg.TorsoDepth() + margin + 0.015f;
		const float top = by * 0.88f;
		if (shape == "cape" || shape == "cape_short" || shape == "banner") {
			const float len = (shape == "cape" ? 0.95f : shape == "banner" ? 1.05f : 0.45f) * rg.tl * def->params[1];
			const float w = (shape == "banner" ? 0.18f : 0.27f) * rg.sw + 0.02f;
			AddBoxC(g, AvatarPart::Body, -w, top - len, bz, w, top, bz + 0.035f, main, sway * 1.6f, 0x3F, ph);
			AddBoxC(g, AvatarPart::Body, -w * 0.92f, top - 0.06f, bz + 0.03f, w * 0.92f, top + 0.02f, bz + 0.07f, accent);
			if (shape == "cape" || shape == "banner")
				AddBoxC(g, AvatarPart::Body, -w * 0.75f, top - len * 0.55f, bz - 0.01f, w * 0.75f, top - len * 0.45f, bz + 0.01f, accent, sway * 1.2f, 0x3F, ph);
		} else if (shape == "wings_feather" || shape == "wings_mech" || shape == "wings_demon") {
			const bool mech = shape == "wings_mech";
			AddWings(g, rg, shape == "wings_feather" ? "feather" : mech ? "mech" : "bat", main, mech ? Glow(a, 1.6f) : accent, 1.f, def->params[1] * 0.85f, 1.f, l.physics, true);
		} else if (shape == "backpack" || shape == "jetpack" || shape == "quiver" || shape == "shell") {
			const float w = shape == "shell" ? 0.3f : 0.21f;
			const float d = shape == "shell" ? 0.14f : 0.11f;
			const float y0 = shape == "quiver" ? by * 0.3f : by * 0.22f;
			const float y1 = shape == "quiver" ? by * 0.95f : by * 0.9f;
			AddBoxC(g, AvatarPart::Body, -w * rg.sw, y0, bz, w * rg.sw, y1, bz + d, main);
			AddBoxC(g, AvatarPart::Body, -w * 0.8f * rg.sw, y1 - 0.06f, bz + 0.01f, w * 0.8f * rg.sw, y1 + 0.02f, bz + d + 0.02f, accent);
			if (shape == "jetpack") {
				for (int side = -1; side <= 1; side += 2)
					AddBoxC(g, AvatarPart::Body, float(side) * 0.13f * rg.sw - 0.04f, y0 - 0.08f, bz + 0.02f, float(side) * 0.13f * rg.sw + 0.04f, y0 + 0.02f, bz + d - 0.02f,
							Solid(PaletteAt(a, "glow").color, MaterialType::Emissive, PatternType::None, PaletteAt(a, "glow").color, 0.2f, 1.5f));
			}
			if (shape == "backpack") {
				AddBoxC(g, AvatarPart::Body, -w * 0.6f * rg.sw, y0 + 0.04f, bz + d, w * 0.6f * rg.sw, y0 + 0.22f, bz + d + 0.035f, accent);
				AddBoxC(g, AvatarPart::Body, -w * 0.75f * rg.sw, y1 - 0.02f, bz + d * 0.3f, w * 0.75f * rg.sw, y1 + 0.03f, bz + d, dark);
			}
			if (shape == "shell") {
				for (int k = -1; k <= 1; ++k)
					AddBoxC(g, AvatarPart::Body, float(k) * 0.09f * rg.sw - 0.025f, y0 + 0.05f, bz + d, float(k) * 0.09f * rg.sw + 0.025f, y1 - 0.04f, bz + d + 0.015f, accent);
			}
			if (shape == "quiver") {
				for (int k = 0; k < 3; ++k)
					AddBoxC(g, AvatarPart::Body, -w * 0.6f * rg.sw + float(k) * 0.1f * rg.sw, y1, bz + 0.04f, -w * 0.35f * rg.sw + float(k) * 0.1f * rg.sw, y1 + 0.16f, bz + 0.07f, accent);
			}
		}
	} else if (shape == "glove" || shape == "gauntlet" || shape == "fingerless" || shape == "claws" || shape == "wristband") {
		for (AvatarPart p : {AvatarPart::ArmRight, AvatarPart::ArmLeft}) {
			const float w = rg.armHalf + margin;
			const float top = rg.armBottom + (shape == "wristband" ? 0.28f : 0.26f) * rg.al;
			const float bot = rg.armBottom - (shape == "gauntlet" ? 0.02f : 0.005f);
			const float gtop = shape == "fingerless" ? rg.armBottom + 0.18f * rg.al : top;
			AddBoxC(g, p, -w, bot, -w, w, gtop, w, main);
			if (shape == "gauntlet") {
				AddBoxC(g, p, -w - 0.015f, gtop - 0.07f, -w - 0.015f, w + 0.015f, gtop + 0.01f, w + 0.015f, accent);
				for (int k = -1; k <= 1; ++k)
					AddBoxC(g, p, float(k) * 0.035f - 0.012f, bot - 0.02f, -0.03f, float(k) * 0.035f + 0.012f, bot + 0.02f, 0.03f, accent);
			} else if (shape == "claws") {
				for (int k = -1; k <= 1; ++k)
					AddBoxC(g, p, float(k) * 0.04f - 0.012f, bot - 0.07f, -w - 0.03f, float(k) * 0.04f + 0.012f, bot + 0.015f, -w + 0.01f, accent);
			} else if (shape == "wristband") {
				AddBoxC(g, p, -w - 0.008f, top - 0.01f, -w - 0.008f, w + 0.008f, top + 0.05f, w + 0.008f, accent);
			} else if (shape == "fingerless") {
				AddBoxC(g, p, -w, gtop - 0.035f, -w, w, gtop, w, accent);
			}
		}
	} else if (shape == "belt" || shape == "utility_belt" || shape == "sash_belt" || shape == "holster") {
		const float y = 0.01f;
		const float w = 0.25f * rg.waist + margin * 0.8f;
		const float h = shape == "sash_belt" ? 0.12f : 0.065f;
		AddBoxC(g, AvatarPart::Body, -w, y, -rg.TorsoDepth() - margin, w, y + h, rg.TorsoDepth() + margin, main);
		FrontPanel(g, AvatarPart::Body, -0.045f, 0.045f, y + 0.01f, y + h - 0.01f, -rg.TorsoDepth() - margin - 0.015f, accent, 0.018f);
		if (shape == "utility_belt" || shape == "holster") {
			for (int side = -1; side <= 1; side += 2)
				AddBoxC(g, AvatarPart::Body, float(side) * (w * 0.72f) - 0.045f, y - 0.025f, -rg.TorsoDepth() * 0.6f, float(side) * (w * 0.72f) + 0.045f, y + h + 0.02f, 0.02f, accent);
		}
		if (shape == "sash_belt")
			AddBoxC(g, AvatarPart::Body, -w * 0.9f, y - 0.04f, rg.TorsoDepth() + 0.02f, -w * 0.55f, y + 0.08f, rg.TorsoDepth() + 0.09f, accent, sway, 0x3F, ph);
		if (shape == "holster")
			AddBoxC(g, AvatarPart::Body, w + margin, y - 0.16f, -0.07f, w + margin + 0.07f, y + 0.05f, 0.07f, accent);
	} else if (shape == "pants" || shape == "shorts" || shape == "skirt" || shape == "tasset" || shape == "leggings_outer" || shape == "greaves") {
		if (shape == "pants") {
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft})
				legBox(p, rg.legBottom + 0.07f, rg.legTop, margin * 0.7f, main);
			AddBoxC(g, AvatarPart::Body, -0.25f * rg.waist - margin, 0.0f, -rg.TorsoDepth() - margin, 0.25f * rg.waist + margin, 0.10f, rg.TorsoDepth() + margin, main);
		} else if (shape == "shorts") {
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft})
				legBox(p, rg.legBottom * 0.42f, rg.legTop, margin * 0.8f, main);
			AddBoxC(g, AvatarPart::Body, -0.25f * rg.waist - margin, 0.0f, -rg.TorsoDepth() - margin, 0.25f * rg.waist + margin, 0.11f, rg.TorsoDepth() + margin, main);
		} else if (shape == "skirt") {
			const float w = 0.30f * rg.sw + margin * 1.2f;
			AddBoxC(g, AvatarPart::Body, -w * 0.85f, -0.30f * rg.ll, -rg.TorsoDepth() - margin - 0.03f, w * 0.85f, 0.07f, rg.TorsoDepth() + margin + 0.03f, main, sway * 1.2f, 0x3F, ph);
			AddBoxC(g, AvatarPart::Body, -w * 0.9f, 0.02f, -rg.TorsoDepth() - margin - 0.01f, w * 0.9f, 0.10f, rg.TorsoDepth() + margin + 0.01f, accent);
		} else if (shape == "tasset") {
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft})
				legBox(p, rg.legBottom * 0.35f, 0.04f, margin * 1.1f, main);
			AddBoxC(g, AvatarPart::Body, -0.28f * rg.sw - margin, -0.12f, -rg.TorsoDepth() - margin, 0.28f * rg.sw + margin, 0.08f, rg.TorsoDepth() + margin, accent);
		} else if (shape == "leggings_outer") {
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft})
				legBox(p, rg.legBottom + 0.03f, rg.legTop - 0.02f, margin * 0.7f, main);
			for (int side = -1; side <= 1; side += 2)
				FrontPanel(g, AvatarPart::LegRight, float(side) * 0.03f - 0.015f, float(side) * 0.03f + 0.015f, rg.legBottom * 0.85f, -0.08f, -rg.legHalf - margin * 0.8f, accent, 0.012f);
		} else {
			for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft}) {
				const float w = rg.legHalf + margin;
				AddBoxC(g, p, -w, rg.legBottom + 0.05f, -w, w, rg.legBottom * 0.45f, w, main);
				AddBoxC(g, p, -w - 0.01f, rg.legBottom + 0.10f, -w - 0.01f, w + 0.01f, rg.legBottom * 0.55f, -w + 0.02f, accent);
			}
		}
	} else if (shape == "boots" || shape == "boots_armored" || shape == "sneakers" || shape == "sandals" || shape == "tabi") {
		const bool arm = shape == "boots_armored";
		const float extra = margin + (arm ? 0.015f : 0.0f);
		for (AvatarPart p : {AvatarPart::LegRight, AvatarPart::LegLeft}) {
			const float w = rg.legHalf + extra;
			const float toe = shape == "sneakers" ? 0.14f : shape == "sandals" ? 0.09f : 0.12f;
			const float topY = shape == "boots" || arm ? 0.28f * rg.ll : 0.10f * rg.ll;
			AddBoxC(g, p, -w, rg.legBottom, -w - toe, w, rg.legBottom + 0.085f * rg.ll, w, main);
			if (shape != "sandals")
				AddBoxC(g, p, -w, rg.legBottom + 0.06f * rg.ll, -w - 0.005f, w, rg.legBottom + topY, w, main);
			if (shape == "boots" || arm)
				AddBoxC(g, p, -w - 0.012f, rg.legBottom + topY - 0.05f, -w - 0.012f, w + 0.012f, rg.legBottom + topY + 0.01f, w + 0.012f, accent);
			if (arm)
				AddBoxC(g, p, -w - 0.01f, rg.legBottom + 0.09f * rg.ll, -w - toe - 0.015f, w + 0.01f, rg.legBottom + 0.14f * rg.ll, -w - toe + 0.015f, accent);
			if (shape == "sneakers") {
				AddBoxC(g, p, -w - 0.005f, rg.legBottom, -w - toe - 0.005f, w + 0.005f, rg.legBottom + 0.03f, w + 0.005f, Solid(sdl3::Rgba(235, 235, 240), MaterialType::Plastic));
				FrontPanel(g, p, -w * 0.6f, w * 0.6f, rg.legBottom + 0.05f * rg.ll, rg.legBottom + 0.075f * rg.ll, -w - toe, accent, 0.01f);
			}
			if (shape == "sandals") {
				FrontPanel(g, p, -w, w, rg.legBottom + 0.03f * rg.ll, rg.legBottom + 0.06f * rg.ll, -w - toe, accent, 0.01f);
				FrontPanel(g, p, -w, w, rg.legBottom + 0.01f * rg.ll, rg.legBottom + 0.04f * rg.ll, -w - 0.035f, accent, 0.01f);
			}
			if (shape == "tabi") {
				FrontBar(g, p, -w * 0.7f, rg.legBottom + 0.02f, w * 0.7f, rg.legBottom + 0.085f * rg.ll, 0.015f, -w - toe, accent);
			}
		}
	}
}
void BuildSocketGeometry(Geom &g, const Appearance &a, const SocketAttachment &s, const RigGeom &rg) {
	if (!s.visible)
		return;
	if (SculptSocket(g, a, s, rg))
		return;
	const Paint main = MakePaint(a, s.role, "secondary");
	const Paint accent = MakePaint(a, "accent", s.role);
	const float by = rg.bodyTop;
	const float bz = rg.TorsoDepth() + 0.1f;
	if (s.shape == "sword" || s.shape == "axe" || s.shape == "staff" || s.shape == "shield") {
		const float x = 0.f, z = bz + 0.08f;
		if (s.shape == "shield") {
			AddBoxC(g, AvatarPart::Body, -0.22f * rg.sw, by * 0.25f, z + 0.01f, 0.22f * rg.sw, by * 0.85f, z + 0.07f, main);
			AddBoxC(g, AvatarPart::Body, -0.12f * rg.sw, by * 0.35f, z + 0.07f, 0.12f * rg.sw, by * 0.75f, z + 0.10f, accent);
		} else if (s.shape == "staff") {
			AddBoxC(g, AvatarPart::Body, x - 0.025f, -0.2f * rg.ll, z, x + 0.025f, by * 1.55f, z + 0.05f, main);
			AddBoxC(g, AvatarPart::Body, x - 0.06f, by * 1.5f, z - 0.02f, x + 0.06f, by * 1.68f, z + 0.07f,
					Solid(PaletteAt(a, "glow").color, MaterialType::Emissive, PatternType::None, PaletteAt(a, "glow").color, 0.2f, 2.f));
		} else if (s.shape == "axe") {
			AddBoxC(g, AvatarPart::Body, x - 0.025f, by * 0.05f, z, x + 0.025f, by * 1.35f, z + 0.05f, main);
			AddBoxC(g, AvatarPart::Body, x + 0.02f, by * 1.05f, z - 0.01f, x + 0.22f, by * 1.35f, z + 0.06f, accent);
			AddBoxC(g, AvatarPart::Body, x - 0.22f, by * 1.05f, z - 0.01f, x - 0.02f, by * 1.35f, z + 0.06f, accent);
		} else { // épée
			AddBoxC(g, AvatarPart::Body, x - 0.025f, by * 0.1f, z, x + 0.025f, by * 1.35f, z + 0.045f, main);
			AddBoxC(g, AvatarPart::Body, x - 0.11f, by * 0.62f, z - 0.01f, x + 0.11f, by * 0.69f, z + 0.06f, accent);
			AddBoxC(g, AvatarPart::Body, x - 0.02f, by * 0.02f, z + 0.005f, x + 0.02f, by * 0.14f, z + 0.04f, accent);
		}
	} else if (s.shape == "lantern" || s.shape == "shoulder_lantern") {
		const float sx = s.socket == "belt_right" ? 0.25f * rg.waist + 0.12f : 0.22f * rg.sw + 0.14f;
		const float sy = s.socket == "belt_right" ? 0.08f : by - 0.02f;
		const float sz = s.socket == "belt_right" ? -0.04f : 0.02f;
		AddBoxC(g, AvatarPart::Body, sx - 0.045f, sy, sz - 0.045f, sx + 0.045f, sy + 0.13f, sz + 0.045f, main);
		AddBoxC(g, AvatarPart::Body, sx - 0.032f, sy + 0.03f, sz - 0.032f, sx + 0.032f, sy + 0.1f, sz + 0.032f,
				Solid(PaletteAt(a, "glow").color, MaterialType::Emissive, PatternType::None, PaletteAt(a, "glow").color, 0.2f, 2.2f));
		AddBoxC(g, AvatarPart::Body, sx - 0.03f, sy + 0.13f, sz - 0.03f, sx + 0.03f, sy + 0.16f, sz + 0.03f, accent);
	} else if (s.shape == "potion" || s.shape == "book") {
		const float x = -0.24f * rg.waist - 0.1f;
		if (s.shape == "book") {
			AddBoxC(g, AvatarPart::Body, x - 0.05f, 0.02f, -0.12f, x + 0.05f, 0.22f, 0.02f, main);
			AddBoxC(g, AvatarPart::Body, x - 0.055f, 0.05f, -0.125f, x - 0.035f, 0.19f, 0.025f, accent);
		} else {
			AddBoxC(g, AvatarPart::Body, x - 0.045f, 0.02f, -0.04f, x + 0.045f, 0.15f, 0.04f, Solid(PaletteAt(a, "accent").color, MaterialType::Glass, PatternType::None, PaletteAt(a, "secondary").color, 0.25f));
			AddBoxC(g, AvatarPart::Body, x - 0.022f, 0.15f, -0.02f, x + 0.022f, 0.2f, 0.02f, main);
		}
	} else if (s.shape == "pet_cat" || s.shape == "pet_bird") {
		const float side = s.socket == "shoulder_left" ? -1.f : 1.f;
		const float x = side * (0.22f * rg.sw + 0.13f);
		const float y = by - 0.02f;
		if (s.shape == "pet_cat") {
			AddBoxC(g, AvatarPart::Body, x - 0.09f, y, -0.09f, x + 0.09f, y + 0.16f, 0.09f, main);
			AddBoxC(g, AvatarPart::Body, x - 0.075f, y + 0.16f, -0.08f, x + 0.075f, y + 0.29f, 0.06f, main);
			for (int sgn = -1; sgn <= 1; sgn += 2)
				AddBoxC(g, AvatarPart::Body, x + float(sgn) * 0.04f - 0.02f, y + 0.29f, -0.04f, x + float(sgn) * 0.04f + 0.02f, y + 0.36f, 0.02f, accent);
			AddBoxC(g, AvatarPart::Body, x - 0.05f, y + 0.21f, -0.085f, x - 0.015f, y + 0.235f, -0.07f, Solid(PaletteAt(a, "glow").color, MaterialType::Emissive));
			AddBoxC(g, AvatarPart::Body, x + 0.015f, y + 0.21f, -0.085f, x + 0.05f, y + 0.235f, -0.07f, Solid(PaletteAt(a, "glow").color, MaterialType::Emissive));
			AddBoxC(g, AvatarPart::Body, x + side * 0.06f, y + 0.02f, 0.05f, x + side * 0.12f, y + 0.14f, 0.1f, accent);
		} else {
			AddBoxC(g, AvatarPart::Body, x - 0.07f, y, -0.1f, x + 0.07f, y + 0.13f, 0.06f, main);
			AddBoxC(g, AvatarPart::Body, x - 0.055f, y + 0.13f, -0.08f, x + 0.055f, y + 0.22f, 0.01f, main);
			AddBoxC(g, AvatarPart::Body, x + side * 0.02f, y + 0.16f, -0.15f, x + side * 0.07f, y + 0.2f, -0.09f, accent);
			AddBoxC(g, AvatarPart::Body, x - 0.04f, y + 0.17f, -0.09f, x - 0.01f, y + 0.195f, -0.075f, Solid(PaletteAt(a, "glow").color, MaterialType::Emissive));
		}
	} else if (s.shape == "badge") {
		FrontPanel(g, AvatarPart::Body, 0.05f * rg.sw, 0.14f * rg.sw, by * 0.68f, by * 0.82f, -rg.TorsoDepth() - 0.05f, main, 0.018f);
		FrontPanel(g, AvatarPart::Body, 0.075f * rg.sw, 0.115f * rg.sw, by * 0.71f, by * 0.79f, -rg.TorsoDepth() - 0.06f, accent, 0.012f);
	}
}
// ── Formes libres et voxels sculptés ─────────────────────────────────────────

struct Anchor {
	BoneId bone;
	FVector3 at;
};
Anchor AnchorAt(const RigGeom &rg, BodyAnchor a) {
	switch (a) {
	case BodyAnchor::Head: return {AvatarPart::Head, {0.f, rg.headH * 0.5f, 0.f}};
	case BodyAnchor::Back: return {AvatarPart::Body, {0.f, rg.bodyTop * 0.5f, rg.TorsoDepth() + 0.14f}};
	case BodyAnchor::ArmRight: return {AvatarPart::ArmRight, {0.f, -0.275f * rg.al, 0.f}};
	case BodyAnchor::ArmLeft: return {AvatarPart::ArmLeft, {0.f, -0.275f * rg.al, 0.f}};
	case BodyAnchor::LegRight: return {rg.HumanLegs() ? BoneId(AvatarPart::LegRight) : BoneId(kLower), {0.f, rg.legBottom * 0.5f, 0.f}};
	case BodyAnchor::LegLeft: return {rg.HumanLegs() ? BoneId(AvatarPart::LegLeft) : BoneId(kLower), {0.f, rg.legBottom * 0.5f, 0.f}};
	default: return {AvatarPart::Body, {0.f, rg.bodyTop * 0.5f, 0.f}};
	}
}

BodyAnchor Mirrored(BodyAnchor a) {
	switch (a) {
	case BodyAnchor::ArmRight: return BodyAnchor::ArmLeft;
	case BodyAnchor::ArmLeft: return BodyAnchor::ArmRight;
	case BodyAnchor::LegRight: return BodyAnchor::LegLeft;
	case BodyAnchor::LegLeft: return BodyAnchor::LegRight;
	default: return a;
	}
}

void BuildShape(Geom &g, const Appearance &a, const ShapePiece &sp, const RigGeom &rg) {
	const Paint paint = MakePaint(a, sp.role, "secondary");
	const FVector3 size{sp.size[0], sp.size[1], sp.size[2]}, rot = FVector3{sp.rotation[0], sp.rotation[1], sp.rotation[2]} * (kPi / 180.f);
	for (int copy = 0; copy < (sp.mirror ? 2 : 1); ++copy) {
		const Anchor an = AnchorAt(rg, copy ? Mirrored(sp.anchor) : sp.anchor);
		const size_t first = g.quads.size(), solids = g.solids.size();
		const BoneId b = an.bone;
		switch (sp.kind) { // volumes de côté 1, centrés
		case ShapeKind::Cylinder: AddFrustum(g, b, {0, -0.5f, 0}, {0, 0.5f, 0}, 0.5f, 0.5f, 12, paint); break;
		case ShapeKind::Disc: AddFrustum(g, b, {0, 0, 0.5f}, {0, 0, -0.5f}, 0.5f, 0.5f, 14, paint); break;
		case ShapeKind::Cone: AddFrustum(g, b, {0, -0.5f, 0}, {0, 0.5f, 0}, 0.5f, 0.f, 12, paint); break;
		case ShapeKind::Pyramid: AddFrustum(g, b, {0, -0.5f, 0}, {0, 0.5f, 0}, 0.7071f, 0.f, 4, paint, 1.f, kPi / 4.f); break;
		case ShapeKind::Wedge: { // rampe : triangle dans le plan YZ
			const FVector3 p0{-0.5f, -0.5f, -0.5f}, p1{-0.5f, -0.5f, 0.5f}, p2{-0.5f, 0.5f, 0.5f}, dx{1, 0, 0};
			AddQuad(g, b, {p0, p1, p2, p2}, paint);
			AddQuad(g, b, {p0 + dx, p2 + dx, p1 + dx, p1 + dx}, paint);
			AddQuad(g, b, {p0, p0 + dx, p1 + dx, p1}, paint);
			AddQuad(g, b, {p1, p1 + dx, p2 + dx, p2}, paint);
			AddQuad(g, b, {p0, p2, p2 + dx, p0 + dx}, paint);
			break;
		}
		case ShapeKind::Sphere: AddEllipsoid(g, b, {0, 0, 0}, {0.5f, 0.5f, 0.5f}, paint, 12, 8); break;
		case ShapeKind::Capsule:
			AddFrustum(g, b, {0, -0.25f, 0}, {0, 0.25f, 0}, 0.5f, 0.5f, 12, paint, 1.f, kPi / 12.f, false, false);
			AddEllipsoid(g, b, {0, 0.25f, 0}, {0.5f, 0.25f, 0.5f}, paint, 12, 3, 0.f, 1.f);
			AddEllipsoid(g, b, {0, -0.25f, 0}, {0.5f, 0.25f, 0.5f}, paint, 12, 3, -1.f, 0.f);
			break;
		case ShapeKind::Ring: AddRing(g, b, {0, 0, 0}, 0.42f, 0.16f, paint, 14); break;
		default: AddBoxC(g, b, -0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f, paint); break;
		}
		g.solids.resize(solids); // la boîte d'origine n'a plus ni taille ni orientation
		const FVector3 at{sp.offset[0], sp.offset[1], sp.offset[2]};
		for (size_t i = first; i < g.quads.size(); ++i) {
			Quad &q = g.quads[i];
			for (FVector3 &p : q.p) {
				p = math::RotateEulerXYZ(FVector3{p.x * size.x, p.y * size.y, p.z * size.z}, rot) + at;
				if (copy)
					p.x = -p.x;
				p = p + an.at;
			}
			for (FVector3 &n : q.n) {
				n = math::RotateEulerXYZ(FVector3{n.x / std::max(size.x, 0.01f), n.y / std::max(size.y, 0.01f), n.z / std::max(size.z, 0.01f)}, rot).Normalized();
				if (copy)
					n.x = -n.x;
			}
			if (copy) { // le miroir retourne la face
				if (q.p[3] == q.p[2])
					q.p = {q.p[0], q.p[2], q.p[1], q.p[1]}, q.n = {q.n[0], q.n[2], q.n[1], q.n[1]};
				else
					std::swap(q.p[1], q.p[3]), std::swap(q.n[1], q.n[3]);
			}
		}
	}
}

/// Maillage glouton : les faces voisines de même couleur et matière se fondent en rectangles.
void BuildVoxels(Geom &g, const CustomVoxelLayer &layer, const RigGeom &rg, int step) {
	const CustomVoxelGrid &src = layer.grid;
	if (src.voxels.size() != size_t(src.sx) * size_t(src.sy) * size_t(src.sz))
		return;
	CustomVoxelGrid coarse;
	const CustomVoxelGrid *gr = &src;
	if (step > 1) { // niveau de détail : un voxel pour step³, première couleur rencontrée
		coarse.sx = (src.sx + step - 1) / step, coarse.sy = (src.sy + step - 1) / step, coarse.sz = (src.sz + step - 1) / step;
		coarse.EnsureSize();
		for (int z = 0; z < src.sz; ++z)
			for (int y = 0; y < src.sy; ++y)
				for (int x = 0; x < src.sx; ++x)
					if (const Voxel &v = src.At(x, y, z); !v.Empty())
						if (Voxel &c = coarse.At(x / step, y / step, z / step); c.Empty())
							c = v;
		gr = &coarse;
	}
	const auto [bone, origin, cell] = FrameOf(rg, src);
	const std::array<int, 3> dim{gr->sx, gr->sy, gr->sz};
	const auto at = [&](const std::array<int, 3> &p) -> const Voxel & { return gr->At(p[0], p[1], p[2]); };
	const auto glass = [](const Voxel &v) { return v.material == uint8_t(MaterialType::Glass); };
	const auto same = [](const Voxel &a, const Voxel &b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.material == b.material; };
	for (const Voxel &v : src.voxels)
		g.voxels += v.Empty() ? 0 : 1;
	std::vector<Voxel> mask;
	for (int axis = 0; axis < 3; ++axis) {
		const int u = (axis + 1) % 3, v = (axis + 2) % 3;
		for (int dir = -1; dir <= 1; dir += 2)
			for (int s = 0; s < dim[size_t(axis)]; ++s) {
				mask.assign(size_t(dim[size_t(u)]) * size_t(dim[size_t(v)]), Voxel{});
				std::array<int, 3> p{};
				p[size_t(axis)] = s;
				for (p[size_t(v)] = 0; p[size_t(v)] < dim[size_t(v)]; ++p[size_t(v)])
					for (p[size_t(u)] = 0; p[size_t(u)] < dim[size_t(u)]; ++p[size_t(u)]) {
						const Voxel &c = at(p);
						if (c.Empty())
							continue;
						std::array<int, 3> q = p;
						q[size_t(axis)] += dir;
						const Voxel &n = at(q);
						if (n.Empty() || (glass(n) && !glass(c)))
							mask[size_t(p[size_t(u)]) + size_t(p[size_t(v)]) * size_t(dim[size_t(u)])] = c;
					}
				const int w = dim[size_t(u)], h = dim[size_t(v)];
				for (int j = 0; j < h; ++j)
					for (int i = 0; i < w;) {
						const Voxel c = mask[size_t(i + j * w)];
						if (c.Empty()) {
							++i;
							continue;
						}
						int run = 1, rows = 1;
						while (i + run < w && !mask[size_t(i + run + j * w)].Empty() && same(mask[size_t(i + run + j * w)], c))
							++run;
						for (bool ok = true; ok && j + rows < h;) {
							for (int k = 0; k < run && ok; ++k) {
								const Voxel &m = mask[size_t(i + k + (j + rows) * w)];
								ok = !m.Empty() && same(m, c);
							}
							rows += ok ? 1 : 0;
						}
						for (int b = 0; b < rows; ++b)
							for (int k = 0; k < run; ++k)
								mask[size_t(i + k + (j + b) * w)] = Voxel{};
						const auto corner = [&](int a, int b) {
							std::array<float, 3> c3{};
							c3[size_t(axis)] = float(s + (dir > 0 ? 1 : 0));
							c3[size_t(u)] = float(a);
							c3[size_t(v)] = float(b);
							return origin + FVector3{c3[0], c3[1], c3[2]} * (cell * float(step));
						};
						std::array<FVector3, 4> pts{corner(i, j), corner(i + run, j), corner(i + run, j + rows), corner(i, j + rows)};
						if (dir < 0)
							std::swap(pts[1], pts[3]);
						const MaterialType mt = MaterialType(std::min<uint8_t>(c.material, uint8_t(MaterialType::Count) - 1));
						Paint paint = Solid({c.r, c.g, c.b, 255}, mt, PatternType::None, {}, mt == MaterialType::Metallic ? 0.25f : 0.65f, mt == MaterialType::Emissive ? 1.6f : 0.f);
						paint.alt = paint.color;
						if (mt == MaterialType::Glass)
							paint.color.a = 150;
						AddQuad(g, BoneId(bone), pts, paint);
						i += run;
					}
			}
	}
}

// ── Faces cachées ────────────────────────────────────────────────────────────

/// Volumes qui effacent le corps en dessous (calques « remplace », « masque » ou `hideBodyVoxels`).
struct Hider {
	Geom::Block block;
	float slack;
};

void CullHidden(Geom &g, const std::vector<Hider> &hiders) {
	if (g.soft) // une sangle ou une boucle ne contient aucune face entière
		std::erase_if(g.solids, [](const Geom::Block &s) { const FVector3 d = s.max - s.min; return std::min({d.x, d.y, d.z}) < 0.045f; });
	std::vector<Quad> kept;
	kept.reserve(g.quads.size());
	const auto inside = [](const Quad &q, const FVector3 &mn, const FVector3 &mx, float e) {
		return std::ranges::all_of(q.p, [&](const FVector3 &p) {
			return p.x > mn.x - e && p.y > mn.y - e && p.z > mn.z - e && p.x < mx.x + e && p.y < mx.y + e && p.z < mx.z + e;
		});
	};
	for (size_t i = 0; i < g.quads.size(); ++i) {
		const Quad &q = g.quads[i];
		bool hidden = false;
		if (q.chain < 0 && !q.face) {
			for (const Geom::Block &s : g.solids)
				if (s.bone == q.bone && s.owner != g.owners[i] && inside(q, s.min, s.max, -1e-4f)) {
					hidden = true;
					break;
				}
			if (!hidden && q.shell >= 0.f)
				for (const Geom::Cover &c : g.covers)
					if (c.bone == q.bone && c.owner != g.owners[i] && q.shell < c.shell - 0.002f &&
						std::ranges::all_of(q.p, [&](const FVector3 &p) { return p.y > c.y0 - 1e-3f && p.y < c.y1 + 1e-3f; })) {
						hidden = true;
						break;
					}
			if (!hidden && q.group == QuadGroup::Body)
				for (const Hider &h : hiders)
					if (h.block.bone == q.bone && inside(q, h.block.min, h.block.max, h.slack)) {
						hidden = true;
						break;
					}
		}
		if (!hidden)
			kept.push_back(q);
	}
	g.quads = std::move(kept);
}

BoneMatrix Rotation(const FVector3 &r) {
	BoneMatrix m;
	m.x = math::RotateEulerXYZ({1, 0, 0}, r), m.y = math::RotateEulerXYZ({0, 1, 0}, r), m.z = math::RotateEulerXYZ({0, 0, 1}, r);
	return m;
}
/// a ∘ b.
BoneMatrix Mul(const BoneMatrix &a, const BoneMatrix &b) {
	BoneMatrix m;
	m.x = a.Dir(b.x), m.y = a.Dir(b.y), m.z = a.Dir(b.z), m.t = a.Point(b.t);
	return m;
}

} // namespace build

using namespace build;

// ── Morphologie ──────────────────────────────────────────────────────────────

float RigGeom::TorsoHalf(float y) const noexcept {
	const float t = bodyTop > 0.01f ? std::clamp(y / bodyTop, 0.f, 1.f) : 0.f;
	return 0.25f * (std::fabs(waist - sw) < 0.02f ? std::max(waist, sw) : t < 0.42f ? waist : sw);
}

FVector3 RigGeom::Pivot(AvatarPart p) const noexcept {
	switch (p) {
	case AvatarPart::Head: return {0.f, -0.25f + bodyTop, 0.f};
	case AvatarPart::Body: return {0.f, -0.25f, 0.f};
	case AvatarPart::ArmRight: return {pivotArmX, -0.25f + bodyTop - armTop, 0.f};
	case AvatarPart::ArmLeft: return {-pivotArmX, -0.25f + bodyTop - armTop, 0.f};
	case AvatarPart::LegRight: return {pivotLegX, -0.25f, 0.f};
	case AvatarPart::LegLeft: return {-pivotLegX, -0.25f, 0.f};
	default: return {};
	}
}

RigGeom MakeRigGeom(const Appearance &a) {
	const Proportions &p = a.rig.proportions;
	const bool fem = a.rig.gender == Gender::Feminine, masc = a.rig.gender == Gender::Masculine;
	RigGeom g;
	g.gender = a.rig.gender;
	g.soft = a.rig.jointStyle == JointStyle::Sculpted;
	g.plan = a.rig.bodyPlan;
	g.gs = p.globalScale;
	// Le genre infléchit les proportions choisies, il ne les remplace pas.
	g.sw = p.shoulderWidth * (fem ? 0.93f : masc ? 1.05f : 1.f);
	g.waist = p.waist * (fem ? 0.86f : 1.f);
	g.td = p.torsoDepth * (fem ? 0.95f : masc ? 1.04f : 1.f);
	g.at = p.armThickness * (fem ? 0.90f : masc ? 1.05f : 1.f);
	g.tl = p.torsoLength;
	g.al = p.armLength;
	g.ll = p.legLength;
	g.hs = p.headScale;
	g.bust = fem ? p.bust : 1.f;
	g.bodyTop = 0.65f * g.tl;
	g.armTop = 0.05f;
	g.armBottom = -0.60f * g.al;
	g.armHalf = 0.125f * g.at;
	g.pivotArmX = 0.25f * g.sw + g.armHalf;
	g.legHalf = 0.125f * (0.55f + 0.45f * g.at) * (0.75f + 0.25f * g.waist) * (g.plan == BodyPlan::Humanoid ? std::clamp(a.rig.lower.width, 0.6f, 1.5f) : 1.f);
	g.pivotLegX = std::max(g.legHalf, 0.25f * g.waist - g.legHalf);
	g.legBottom = -0.65f * g.ll;
	g.groundLift = 0.65f * (g.ll - 1.f);
	const HeadShape shape = a.wearSkin ? HeadShape::Cube : a.face.headShape;
	g.head = shape;
	switch (shape) {
	case HeadShape::Round: g.headW = 0.24f, g.headD = 0.23f, g.headH = 0.47f; break;
	case HeadShape::Long: g.headW = 0.22f, g.headD = 0.23f, g.headH = 0.60f; break;
	case HeadShape::Crt: g.headW = 0.28f, g.headD = 0.22f, g.headH = 0.46f; break;
	case HeadShape::Circular: g.headW = 0.25f, g.headD = 0.22f, g.headH = 0.50f; break;
	default: break;
	}
	g.headW *= g.hs, g.headD *= g.hs, g.headH *= g.hs;
	return g;
}

AnchorPlace PlaceOf(const RigGeom &rg, BodyAnchor anchor) {
	const Anchor a = AnchorAt(rg, anchor);
	return {a.bone.v, a.at};
}
BodyAnchor MirroredAnchor(BodyAnchor anchor) noexcept { return Mirrored(anchor); }

GridFrame FrameOf(const RigGeom &rg, const CustomVoxelGrid &grid) {
	const Anchor an = AnchorAt(rg, grid.anchor);
	const float cell = grid.Cell();
	return {an.bone.v, an.at + FVector3{grid.offset[0], grid.offset[1], grid.offset[2]} - FVector3{float(grid.sx), float(grid.sy), float(grid.sz)} * (cell * 0.5f), cell};
}

FaceOcclusion OcclusionOf(const Appearance &a) {
	FaceOcclusion o;
	for (const AvatarLayer &l : a.layers) {
		const PartDef *def = FindPart(l.partId);
		if (!def || !l.visible || l.mode == LayerMode::Mask)
			continue;
		const std::string &s = def->shape;
		if (s == "helmet" || s == "visor_helmet")
			o.eyes = o.mouth = o.hair = o.hairTop = o.ears = true;
		else if (s == "hood")
			o.hair = o.hairTop = o.ears = true;
		else if (s == "cap" || s == "beanie" || s == "straw" || s == "tophat" || s == "wizard" || s == "chef" || s == "explorer" || s == "feather_hat" || s == "tricorn" ||
				 s == "bandana_head" || s == "horned_helmet")
			o.hairTop = true;
		else if (s == "fur_hat")
			o.hairTop = o.ears = true;
		else if (s == "face_scarf")
			o.mouth = true;
		else if (s == "oni" || s == "fox_mask")
			o.eyes = o.mouth = true;
		else if (s == "respirator")
			o.mouth = true;
	}
	for (const MeshPiece &p : a.pieces) // un chapeau modelé aplatit la coiffure du catalogue
		if (p.visible && p.kind == PieceKind::Clothing && p.anchor == BodyAnchor::Head)
			o.hairTop = true;
	return o;
}

// ── Assemblage ───────────────────────────────────────────────────────────────

namespace {

using Outline = std::array<std::array<float, 2>, 4>;

/// Vrai recouvrement de deux faces convexes d'un même plan (axes séparateurs), à `edge` près.
bool OutlinesOverlap(const Outline &a, const Outline &b, float edge) {
	for (const Outline *o : {&a, &b})
		for (size_t i = 0; i < 4; ++i) {
			const auto &p = (*o)[i], &q = (*o)[(i + 1) % 4];
			float nx = q[1] - p[1], ny = p[0] - q[0];
			const float len = std::hypot(nx, ny);
			if (len < 1e-5f)
				continue; // coin replié d'un triangle
			nx /= len, ny /= len;
			float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
			for (size_t k = 0; k < 4; ++k) {
				const float u = a[k][0] * nx + a[k][1] * ny, v = b[k][0] * nx + b[k][1] * ny;
				a0 = std::min(a0, u), a1 = std::max(a1, u), b0 = std::min(b0, v), b1 = std::max(b1, v);
			}
			if (a1 < b0 + edge || b1 < a0 + edge)
				return false;
		}
	return true;
}

/// Deux faces posées dans le même plan scintillent : la dernière venue avance d'un vingtième de pixel.
/// Seules les faces parallèles aux axes sont concernées, les autres ne coïncident jamais par construction.
/// Une surface lisse avance par zones planes entières, avec les sommets voisins : elle ne se fend ni ne penche.
void SeparateCoplanar(Geom &g) {
	constexpr float kStep = 0.0028f, kEdge = 0.0015f;
	struct Flat {
		float d, u0, u1, v0, v1;
		int owner;
		bool custom;
		Outline line;
	};
	struct Zone {
		int plane = 0; ///< os, axe et sens
		bool smooth = false;
		std::vector<size_t> quads;
		std::vector<Flat> flats;
	};
	const auto at = [](auto &p, int k) -> auto & { return k == 0 ? p.x : k == 1 ? p.y : p.z; };
	const auto spot = [](const FVector3 &p) {
		const auto cell = [](float v) { return uint64_t(int64_t(std::lround(v * 20000.f)) & 0x1FFFFF); };
		return cell(p.x) | cell(p.y) << 21 | cell(p.z) << 42;
	};

	std::vector<Zone> zones;
	std::unordered_map<uint64_t, std::vector<std::pair<uint64_t, size_t>>> corners; // sommet → (plan et pièce, zone)
	std::vector<size_t> parent;
	const auto root = [&](size_t z) {
		while (parent[z] != z)
			z = parent[z] = parent[parent[z]];
		return z;
	};
	for (size_t i = 0; i < g.quads.size(); ++i) {
		const Quad &q = g.quads[i];
		if (q.face || q.group == QuadGroup::Piece) // une pièce modelée est déjà hors des autres
			continue;
		const float flat = q.smooth ? 0.9996f : 0.9999f;
		const auto axisOf = [&](const FVector3 &v) { return std::fabs(v.x) > flat ? 0 : std::fabs(v.y) > flat ? 1 : std::fabs(v.z) > flat ? 2 : -1; };
		FVector3 n = ((q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]) + (q.p[2] - q.p[0]).Cross(q.p[3] - q.p[0])).Normalized();
		if (q.smooth && axisOf(n) < 0) // face gauche : un seul de ses triangles suffit à scintiller
			n = (q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]).Normalized();
		const int axis = axisOf(n);
		if (axis < 0)
			continue;
		const float sign = at(n, axis) > 0.f ? 1.f : -1.f;
		Flat f{at(q.p[0], axis) * sign, 1e9f, -1e9f, 1e9f, -1e9f, g.owners[i], q.group == QuadGroup::Custom, {}};
		for (size_t k = 0; k < 4; ++k) {
			const float u = at(q.p[k], (axis + 1) % 3), v = at(q.p[k], (axis + 2) % 3);
			f.u0 = std::min(f.u0, u), f.u1 = std::max(f.u1, u), f.v0 = std::min(f.v0, v), f.v1 = std::max(f.v1, v);
			f.line[k] = {u, v};
		}
		const int plane = int(q.bone) * 6 + axis * 2 + (sign > 0.f ? 1 : 0);
		const size_t zone = zones.size();
		zones.push_back({plane, q.smooth, {i}, {f}});
		parent.push_back(zone);
		if (!q.smooth)
			continue;
		const uint64_t kind = uint64_t(uint32_t(g.owners[i])) << 32 | uint32_t(plane);
		for (const FVector3 &p : q.p) {
			auto &here = corners[spot(p)];
			if (const auto it = std::ranges::find(here, kind, &std::pair<uint64_t, size_t>::first); it != here.end()) {
				const size_t a = root(it->second), b = root(zone);
				parent[std::max(a, b)] = std::min(a, b);
			} else
				here.emplace_back(kind, zone);
		}
	}
	for (size_t z = 0; z < zones.size(); ++z)
		if (const size_t r = root(z); r != z) {
			zones[r].quads.push_back(zones[z].quads.front());
			zones[r].flats.push_back(zones[z].flats.front());
			zones[z].quads.clear(), zones[z].flats.clear();
		}

	std::unordered_map<int, std::vector<Flat>> planes; // faces déjà posées
	for (Zone &zone : zones) {
		if (zone.quads.empty())
			continue;
		std::vector<Flat> &others = planes[zone.plane];
		float push = 0.f;
		for (int pass = 0; pass < 12; ++pass) {
			float more = 0.f;
			for (const Flat &f : zone.flats)
				for (const Flat &o : others) {
					const float d = f.d + push;
					if (std::fabs(o.d - d) < kStep * 0.9f && !(f.custom && o.owner == f.owner) && f.u0 < o.u1 - kEdge && o.u0 < f.u1 - kEdge && f.v0 < o.v1 - kEdge && o.v0 < f.v1 - kEdge &&
						OutlinesOverlap(f.line, o.line, kEdge))
						more = std::max(more, o.d + kStep - d);
				}
			if (more <= 0.f)
				break;
			push += more;
		}
		for (Flat &f : zone.flats)
			f.d += push, others.push_back(f);
		if (push == 0.f)
			continue;
		const int axis = zone.plane % 6 / 2;
		const float shift = zone.plane % 2 ? push : -push;
		if (!zone.smooth) {
			for (FVector3 &p : g.quads[zone.quads.front()].p)
				at(p, axis) += shift;
			continue;
		}
		std::unordered_set<uint64_t> moved;
		for (const size_t i : zone.quads)
			for (const FVector3 &p : g.quads[i].p)
				moved.insert(spot(p));
		const int owner = g.owners[zone.quads.front()];
		const auto bone = g.quads[zone.quads.front()].bone;
		for (size_t j = 0; j < g.quads.size(); ++j)
			if (g.owners[j] == owner && g.quads[j].bone == bone && g.quads[j].smooth)
				for (FVector3 &p : g.quads[j].p)
					if (moved.contains(spot(p)))
						at(p, axis) += shift;
	}
}

/// Retire la peau et les vêtements qu'une pièce ajustée et raide couvre de près : rien ne perce le tissu.
/// `body` : première face des parties du corps remodelées, `first` : première face des autres pièces.
void CullUnderPieces(Geom &g, const Appearance &a, size_t body, size_t first) {
	constexpr float kUnder = 0.02f, kOver = 0.05f;
	const auto opaque = [&](const Quad &q) { return q.skin >= 0 && q.chain < 0 && q.paint.mat != MaterialType::Glass && (q.image < 0 || a.images[size_t(q.image)].Opaque()); };
	std::array<std::vector<FVector3>, 7> points;
	std::array<std::vector<uint32_t>, 7> triangles;
	for (size_t i = first; i < g.quads.size(); ++i) {
		const Quad &q = g.quads[i];
		if (q.bone >= 7 || !opaque(q))
			continue;
		const uint32_t at = uint32_t(points[q.bone].size());
		points[q.bone].insert(points[q.bone].end(), q.p.begin(), q.p.end());
		triangles[q.bone].insert(triangles[q.bone].end(), {at, at + 1, at + 2});
		if (q.p[2] != q.p[3])
			triangles[q.bone].insert(triangles[q.bone].end(), {at, at + 2, at + 3});
	}
	std::array<physics::Surface, 7> cover;
	for (size_t b = 0; b < 7; ++b)
		if (!triangles[b].empty())
			cover[b] = physics::Surface(std::move(points[b]), std::move(triangles[b]));
	size_t w = 0;
	for (size_t i = 0; i < g.quads.size(); ++i) {
		const Quad &q = g.quads[i];
		const bool soft = i >= first || q.face || q.chain >= 0 || q.bone >= 7 || (i < body && q.group != QuadGroup::Body && q.group != QuadGroup::Layer) || cover[q.bone].Empty();
		if (!soft) {
			const FVector3 flat = ((q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]) + (q.p[2] - q.p[0]).Cross(q.p[3] - q.p[0])).Normalized();
			if (std::ranges::all_of(std::array<size_t, 4>{0, 1, 2, 3}, [&](size_t k) {
					const FVector3 n = q.smooth && q.n[k].LengthSq() > 0.5f ? q.n[k] : flat;
					return cover[q.bone].Raycast({q.p[k] - n * kUnder, n}, kUnder + kOver).has_value();
				}))
				continue;
		}
		if (w != i)
			g.quads[w] = g.quads[i], g.owners[w] = g.owners[i];
		++w;
	}
	g.quads.resize(w);
	g.owners.resize(w);
}

/// Cheveux sous un couvre-chef : ce qui dépasserait de peu à travers lui est ramené dessous ; le reste tombe librement.
void TuckHair(Geom &g, const RigGeom &rg, const std::vector<std::pair<size_t, size_t>> &hats, const std::vector<std::pair<size_t, size_t>> &hair) {
	constexpr float kMost = 0.25f, kGap = 0.006f;
	constexpr uint8_t head = uint8_t(AvatarPart::Head);
	std::vector<FVector3> points;
	std::vector<uint32_t> triangles;
	for (const auto &[first, last] : hats)
		for (size_t i = first; i < last; ++i) {
			const Quad &q = g.quads[i];
			if (q.bone != head)
				continue;
			const uint32_t at = uint32_t(points.size());
			points.insert(points.end(), q.p.begin(), q.p.end());
			triangles.insert(triangles.end(), {at, at + 1, at + 2, at, at + 2, at + 3});
		}
	if (points.empty())
		return;
	const physics::Surface cover(std::move(points), std::move(triangles));
	const FVector3 center{0.f, rg.headH * 0.45f, 0.f};
	// Les coins ne suffisent pas : entre un coin sous la calotte et un autre sous le bord, la face ressortirait.
	// Chaque face est donc sondée aussi au milieu, et ses coins rentrent ensemble ; un coin partagé reste soudé.
	using Key = std::array<int, 3>;
	const auto keyOf = [](const FVector3 &p) { return Key{int(std::lround(p.x * 2e4f)), int(std::lround(p.y * 2e4f)), int(std::lround(p.z * 2e4f))}; };
	for (int pass = 0; pass < 4; ++pass) {
		std::map<Key, float> pull;
		for (const auto &[first, last] : hair)
			for (size_t i = first; i < last; ++i) {
				const Quad &q = g.quads[i];
				if (q.bone != head)
					continue;
				float scale = 1.f;
				const auto probe = [&](const FVector3 &p) {
					const FVector3 out = p - center;
					const float far = out.Length();
					if (far < 1e-3f)
						return 1.f;
					const auto hit = cover.Raycast({center, out / far}, far + kGap);
					return hit && far - hit->distance < kMost ? std::max(0.f, hit->distance - kGap) / far : 1.f;
				};
				for (size_t k = 0; k < 4; ++k) {
					if (const float own = probe(q.p[k]); own < 1.f) {
						float &f = pull.try_emplace(keyOf(q.p[k]), 1.f).first->second;
						f = std::min(f, own);
					}
					scale = std::min(scale, probe((q.p[k] + q.p[(k + 1) % 4]) * 0.5f));
				}
				scale = std::min(scale, probe((q.p[0] + q.p[1] + q.p[2] + q.p[3]) * 0.25f));
				if (scale < 1.f)
					for (const FVector3 &p : q.p) {
						float &f = pull.try_emplace(keyOf(p), 1.f).first->second;
						f = std::min(f, scale);
					}
			}
		if (pull.empty())
			break;
		for (const auto &[first, last] : hair)
			for (size_t i = first; i < last; ++i)
				if (Quad &q = g.quads[i]; q.bone == head)
					for (FVector3 &p : q.p)
						if (const auto f = pull.find(keyOf(p)); f != pull.end())
							p = center + (p - center) * f->second;
	}
}

/// Le devant de la tête reçoit les marques du visage : toutes les faces tournées vers l'avant de sa matière principale.
void MarkCanvas(Geom &g, const RigGeom &rg, size_t first) {
	const auto front = [&](const Quad &q) {
		if (q.bone != uint8_t(AvatarPart::Head) || q.detail || q.image >= 0)
			return false;
		const FVector3 n = ((q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]) + (q.p[2] - q.p[0]).Cross(q.p[3] - q.p[0])).Normalized();
		if (n.z > -0.22f)
			return false;
		if (!q.skinUv)
			return true;
		const auto r = voxel::AvatarPartBox(AvatarPart::Head).uv[5]; // image du skin : la face avant seulement
		for (size_t k = 0; k < 4; ++k)
			if (q.uv[k * 2] < std::min(r[0], r[2]) - 0.01f || q.uv[k * 2] > std::max(r[0], r[2]) + 0.01f || q.uv[k * 2 + 1] < std::min(r[1], r[3]) - 0.01f || q.uv[k * 2 + 1] > std::max(r[1], r[3]) + 0.01f)
				return false;
		return true;
	};
	const Quad *skin = nullptr; // la surface la plus en avant : la peau, ou le masque qui la couvre
	float nearest = 0.f;
	for (size_t i = first; i < g.quads.size(); ++i)
		if (const Quad &q = g.quads[i]; front(q)) {
			const FVector3 c = (q.p[0] + q.p[1] + q.p[2] + q.p[3]) * 0.25f;
			const auto [left, right] = std::minmax({q.p[0].x, q.p[1].x, q.p[2].x, q.p[3].x});
			const auto [bottom, top] = std::minmax({q.p[0].y, q.p[1].y, q.p[2].y, q.p[3].y});
			const bool central = left < rg.headW * 0.6f && right > -rg.headW * 0.6f && bottom < rg.headH * 0.7f && top > rg.headH * 0.25f;
			if (central && (!skin || c.z < nearest))
				skin = &q, nearest = c.z;
		}
	if (!skin)
		return;
	const Paint paint = skin->paint;
	for (size_t i = first; i < g.quads.size(); ++i)
		if (front(g.quads[i]) && g.quads[i].paint == paint)
			g.quads[i].canvas = true;
}

} // namespace

Geometry BuildGeometry(const Appearance &a, const GeometryOptions &options) {
	Geom g;
	const RigGeom rg = MakeRigGeom(a);
	g.quads.reserve(rg.soft ? 3600 : 900);
	g.soft = rg.soft;
	g.lod = std::clamp(options.lod, 0, 2);
	for (int i = 0; i < 6; ++i) {
		Bone b;
		b.source = AvatarPart(i);
		b.standard = true;
		const bool follows = b.source == AvatarPart::Head || b.source == AvatarPart::ArmRight || b.source == AvatarPart::ArmLeft;
		b.parent = follows ? int(AvatarPart::Body) : -1;
		b.pivot = follows ? rg.Pivot(b.source) - rg.Pivot(AvatarPart::Body) : rg.Pivot(b.source);
		g.bones.push_back(b);
	}
	Bone lower; // `kLower`
	lower.pivot = rg.Pivot(AvatarPart::Body);
	lower.gain = {};
	g.bones.push_back(lower);

	const bool ownFace = !(a.wearSkin && a.skinFace);
	const auto addFace = [&] {
		if (!ownFace)
			return;
		g.Begin(QuadGroup::Face);
		BuildFace(g, a, rg, options.expression);
	};
	if (options.faceOnly) {
		addFace();
		return std::move(static_cast<Geometry &>(g));
	}

	if (options.bodyOnly) {
		g.Begin(QuadGroup::Body);
		BuildBaseBody(g, a, rg);
		return std::move(static_cast<Geometry &>(g));
	}
	std::vector<std::pair<size_t, size_t>> hats, hair; // faces des couvre-chefs et des coiffures modelés
	const auto addPieces = [&](int only, std::optional<bool> body = {}) { // `body` : les parties du corps seules, ou tout sauf elles
		std::vector<PlacedPiece> own;
		if (!options.placed)
			own = PlacePieces(a, BodyShape(a));
		for (const PlacedPiece &p : options.placed ? *options.placed : own)
			if (const MeshPiece &piece = a.pieces[p.piece]; (only < 0 || p.piece == size_t(only)) && (!body || *body == (piece.kind == PieceKind::Body))) {
				const size_t first = g.quads.size();
				EmitPiece(g, a, p, g.lod);
				if (piece.kind == PieceKind::Hair)
					hair.emplace_back(first, g.quads.size());
				else if (piece.kind == PieceKind::Clothing && piece.anchor == BodyAnchor::Head)
					hats.emplace_back(first, g.quads.size());
			}
		g.owners.resize(g.quads.size(), g.owner);
	};
	const bool pieces = !options.noPieces && std::ranges::any_of(a.pieces, &MeshPiece::visible);

	std::vector<Hider> hiders;
	std::optional<decltype(g.owner)> hairOwner;
	std::vector<decltype(g.owner)> hatOwners;
	const auto addLayer = [&](const AvatarLayer &l) {
		g.Begin(QuadGroup::Layer, l.stiffness, l.damping);
		const size_t firstQuad = g.quads.size(), firstSolid = g.solids.size();
		BuildPartGeometry(g, a, l, rg);
		if (!rg.HumanLegs()) // pantalon et bottes ne vont pas à ce corps : ils ne cachent rien non plus
			std::erase_if(g.covers, [](const Geom::Cover &c) { return c.bone == uint8_t(AvatarPart::LegRight) || c.bone == uint8_t(AvatarPart::LegLeft); });
		if (!rg.HumanLegs())
			g.solids.erase(std::remove_if(g.solids.begin() + long(firstSolid), g.solids.end(),
										  [](const Geom::Block &b) { return b.bone == uint8_t(AvatarPart::LegRight) || b.bone == uint8_t(AvatarPart::LegLeft); }),
						   g.solids.end());
		if (l.hideBodyVoxels || l.mode == LayerMode::Replace || l.mode == LayerMode::Mask)
			for (size_t i = firstSolid; i < g.solids.size(); ++i)
				hiders.push_back({g.solids[i], l.mode == LayerMode::Shell ? 0.004f : 0.03f});
		const auto drop = [&](const Quad &q) {
			if (l.mode == LayerMode::Mask)
				return true; // cache le corps sans être dessiné
			if (rg.HumanLegs())
				return false;
			if (q.bone == uint8_t(AvatarPart::LegRight) || q.bone == uint8_t(AvatarPart::LegLeft))
				return true;
			return rg.WideHips() && q.bone == uint8_t(AvatarPart::Body) &&
				   std::ranges::all_of(q.p, [](const FVector3 &p) { return p.y < 0.005f; });
		};
		size_t w = firstQuad;
		for (size_t i = firstQuad; i < g.quads.size(); ++i)
			if (!drop(g.quads[i])) {
				g.quads[w] = g.quads[i];
				g.owners[w++] = g.owners[i];
			}
		g.quads.resize(w);
		g.owners.resize(w);
		if (l.mode == LayerMode::Mask)
			g.solids.resize(firstSolid);
	};

	if (!options.onlyPart.empty() || !options.onlySocket.empty()) { // vignette
		if (const PartDef *def = FindPart(options.onlyPart)) {
			AvatarLayer l;
			if (const AvatarLayer *worn = FindLayer(a, options.onlyPart))
				l = *worn;
			else
				l.mainRole = def->roles[0], l.accentRole = def->roles[1], l.shellOffset = def->shellOffset;
			l.partId = def->id, l.slot = def->slot, l.visible = true, l.mode = LayerMode::Shell, l.physics = false;
			addLayer(l);
		} else if (const SocketDef *s = FindSocket(options.onlySocket)) {
			g.Begin(QuadGroup::Accessory);
			BuildSocketGeometry(g, a, SocketAttachment{s->id, s->socket, s->shape, s->defaultRole, true}, rg);
	} else if (options.onlyPart == kOnlyShapes) {
			for (const ShapePiece &piece : a.shapes) {
				g.Begin(QuadGroup::Accessory);
				BuildShape(g, a, piece, rg);
			}
		}
		SeparateCoplanar(g);
		return std::move(static_cast<Geometry &>(g));
	}

	if (options.onlyPiece >= 0) {
		g.Begin(QuadGroup::Piece);
		addPieces(options.onlyPiece);
		return std::move(static_cast<Geometry &>(g));
	}

	if (!options.hideBody) {
		g.Begin(QuadGroup::Body);
		BuildBaseBody(g, a, rg);
		const bool marks = ownFace && HasMarks(a.face) && a.face.headShape != HeadShape::Crt; // un écran porte les siennes
		if (marks)
			MarkCanvas(g, rg, 0);
		if (pieces) { // parties du corps remodelées : l'originale s'efface
			std::array<bool, 256> gone{};
			for (const MeshPiece &p : a.pieces)
				if (p.visible && p.replace && p.kind == PieceKind::Body) {
					gone[AnchorAt(rg, p.anchor).bone.v] = true;
					if (p.mirror)
						gone[AnchorAt(rg, Mirrored(p.anchor)).bone.v] = true;
				}
			std::erase_if(g.quads, [&](const Quad &q) { return gone[q.bone]; });
			g.owners.assign(g.quads.size(), g.owner);
			std::erase_if(g.solids, [&](const Geom::Block &b) { return gone[b.bone]; });
		}
		addFace();
		if (ownFace) { // les oreilles ne changent pas avec l'expression
			g.Begin(QuadGroup::Face);
			BuildFaceEars(g, a, rg);
		}
		const bool ownHair = std::ranges::any_of(a.pieces, [](const MeshPiece &p) { return p.visible && p.kind == PieceKind::Hair; });
		if (ownFace && !(pieces && ownHair)) {
			g.Begin(QuadGroup::Layer, 0.55f, 0.82f);
			hairOwner = g.owner;
			BuildHair(g, a, rg);
		}
	}
	// Calques du plus bas au plus haut ; un seul « remplace » par emplacement : le plus prioritaire.
	std::vector<const AvatarLayer *> order;
	for (const AvatarLayer &l : a.layers) {
		if (!l.visible)
			continue;
		const bool beaten = l.mode != LayerMode::Mask && std::ranges::any_of(a.layers, [&](const AvatarLayer &o) {
			return &o != &l && o.visible && o.mode == LayerMode::Replace && o.slot == l.slot && (o.priority > l.priority || (o.priority == l.priority && &o > &l));
		});
		if (!beaten)
			order.push_back(&l);
	}
	std::ranges::stable_sort(order, {}, &AvatarLayer::priority);
	for (size_t i = 0; i < order.size(); ++i) {
		g.lift = 0.0014f * float(i);
		addLayer(*order[i]);
		if (order[i]->slot == Slot::Head)
			hatOwners.push_back(g.owner);
	}
	g.lift = 0.f;
	for (const SocketAttachment &s : a.sockets) {
		g.Begin(QuadGroup::Accessory);
		BuildSocketGeometry(g, a, s, rg);
	}
	for (const Appendix &ap : a.appendices) {
		if (g.bones.size() > 200)
			break;
		g.Begin(QuadGroup::Appendix, ap.type == AppendixType::Tentacles ? 0.35f : 0.5f, 0.82f);
		BuildAppendix(g, a, ap, rg);
	}
	for (const ShapePiece &s : a.shapes)
		if (s.visible) {
			g.Begin(QuadGroup::Accessory);
			BuildShape(g, a, s, rg);
		}
	for (const CustomVoxelLayer &cl : a.customLayers) {
		if (!cl.visible || cl.grid.Count() == 0)
			continue;
		g.Begin(QuadGroup::Custom);
		BuildVoxels(g, cl, rg, std::max(1, options.voxelStep));
		if (cl.hideBody) { // la sculpture remplace la partie du corps qu'elle porte
			const uint8_t bone = AnchorAt(rg, cl.grid.anchor).bone.v;
			hiders.push_back({{bone, 0, FVector3(-10.f), FVector3(10.f)}, 0.f});
			std::erase_if(g.solids, [&](const Geom::Block &b) { return b.bone == bone && b.owner == kBodyOwner; }); // un corps retiré ne cache plus rien
		}
	}
	if (options.cull)
		CullHidden(g, hiders);
	SeparateCoplanar(g);
	if (pieces) {
		g.Begin(QuadGroup::Piece);
		const size_t body = g.quads.size();
		addPieces(-1, true); // la peau remodelée ne cache ni cheveux ni vêtements, et se cache comme l'autre sous une pièce
		if (ownFace && HasMarks(a.face) && !options.hideBody && std::ranges::any_of(a.pieces, [](const MeshPiece &p) { return p.visible && p.replace && p.kind == PieceKind::Body && p.anchor == BodyAnchor::Head; }))
			MarkCanvas(g, rg, body);
		const size_t first = g.quads.size();
		addPieces(-1, false);
		const auto owned = [&](const auto &wanted) { // faces des calques d'origine, par suites de même propriétaire
			std::vector<std::pair<size_t, size_t>> out;
			for (size_t i = 0; i < body; ++i)
				if (wanted(g.owners[i])) {
					if (!out.empty() && out.back().second == i)
						++out.back().second;
					else
						out.emplace_back(i, i + 1);
				}
			return out;
		};
		if (!hats.empty() && hairOwner)
			TuckHair(g, rg, hats, owned([&](auto o) { return o == *hairOwner; }));
		if (!hair.empty()) {
			auto all = owned([&](auto o) { return std::ranges::find(hatOwners, o) != hatOwners.end(); });
			all.insert(all.end(), hats.begin(), hats.end());
			TuckHair(g, rg, all, hair);
		}
		if (options.cull)
			CullUnderPieces(g, a, body, first);
	}
	return std::move(static_cast<Geometry &>(g));
}

// Dans le plan (hauteur, profondeur) : la fibre neutre descend tout droit, suit un arc de rayon `radius` centré
// derrière la jambe, puis repart tout droit. Un point garde son écart `d` à cette fibre.
FVector3 HingeJoint::Bend(const FVector3 &p, float angle, FVector3 *normal) const noexcept {
	const float top = y + half, length = 2.f * half, below = top - p.y;
	if (Empty() || angle < 1e-3f)
		return p;
	const float radius = length / angle, s = std::clamp(below, 0.f, length), turn = angle * s / length;
	const float c = std::cos(turn), n = std::sin(turn);
	// La chair du creux s'écrase contre le pli au lieu de le traverser.
	const float outside = below < 0.f ? -below : below - s;
	const float d = std::min(p.z * side - back, 0.92f * radius + outside);
	const float rest = below - s; // longueur droite, avant (< 0) ou après l'arc
	if (normal) {
		const FVector3 v = *normal;
		const float z = v.z * side;
		*normal = {v.x, v.y * c + z * n, (z * c - v.y * n) * side};
	}
	return {p.x, top - radius * n + d * n - rest * c, (back + radius * (1.f - c) + d * c + rest * n) * side};
}

FVector3 HingeJoint::Unbend(const FVector3 &p, float angle) const noexcept {
	const float top = y + half, length = 2.f * half, z = p.z * side;
	const float radius = length / std::max(angle, 1e-3f), c = std::cos(angle), n = std::sin(angle);
	if (Empty() || angle < 1e-3f || (p.y >= top && z < back + radius))
		return p;
	const float dy = p.y - (top - radius * n), dz = z - (back + radius * (1.f - c));
	const float rest = dz * n - dy * c, across = dy * n + dz * c;
	if (rest >= 0.f && across < radius)
		return {p.x, top - length - rest, (back + across) * side};
	if (p.y >= top)
		return p;
	const float vy = top - p.y, vz = back + radius - z; // autour du centre de l'arc
	const float turn = std::clamp(std::atan2(vy, vz), 0.f, angle);
	return {p.x, top - turn / angle * length, (back + radius - std::hypot(vy, vz)) * side};
}

void PoseBones(const RigGeom &rg, const std::vector<Bone> &bones, const BoneInput &in, std::vector<BoneMatrix> &out) {
	static const voxel::AvatarPose kRest{};
	const voxel::AvatarPose &pose = in.pose ? *in.pose : kRest;
	out.resize(bones.size());
	// Racine : échelle autour des pieds, le long de l'axe du corps (reste vrai couché).
	BoneMatrix root = Rotation(pose.rootRotation);
	root.t = root.y * (0.9f * (rg.gs - 1.f) + rg.groundLift * rg.gs) + pose.rootOffset;
	root.x = root.x * rg.gs, root.y = root.y * rg.gs, root.z = root.z * rg.gs;
	const auto place = [&](size_t i) {
		const Bone &b = bones[i];
		FVector3 r = b.rest;
		if (b.standard) {
			r = pose.rotation[size_t(b.source)];
		} else {
			const float drive = pose.rotation[size_t(b.source)].x;
			r = r + b.gain * drive + b.fold * (1.f - std::clamp(in.deploy, 0.f, 1.f));
			r.z += b.flap * (0.12f * std::sin(in.time * 1.6f) + in.flap * std::sin(in.time * 9.f));
			r.x -= b.spin * in.walkPhase;
		}
		BoneMatrix m = Rotation(r);
		m.t = b.pivot;
		if (const float bend = b.parent < 0 ? 0.f : BendOf(pose, size_t(b.parent)); bend > 0.f) { // attaché à un membre plié
			const HingeJoint hinge = rg.Hinge(size_t(b.parent));
			m.t = hinge.Bend(b.pivot, bend);
			for (FVector3 *axis : {&m.x, &m.y, &m.z})
				(void)hinge.Bend(b.pivot, bend, axis);
		}
		out[i] = Mul(b.parent < 0 ? root : out[size_t(b.parent)], m);
	};
	// La tête précède le buste dans l'ordre des parties, mais en dépend ; les os ajoutés suivent toujours leur parent.
	constexpr size_t kTorso = size_t(AvatarPart::Body);
	if (kTorso < bones.size())
		place(kTorso);
	for (size_t i = 0; i < bones.size(); ++i)
		if (i != kTorso)
			place(i);
}

} // namespace voxelia::avatar
