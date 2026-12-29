// Style « sculpté » : surfaces profilées, anatomie, visage et coiffure.
//
// Tout part de `PartRing`, la section du corps à une hauteur donnée. Le corps nu, les vêtements, les
// cheveux et les masques lisent la même section élargie d'une épaisseur : une pièce épouse donc toujours
// la morphologie choisie, et retrouve des boîtes dans les styles anguleux.
#include <algorithm>
#include <cmath>

#include <sdl3/render/canvas.hpp>

#include "sculpt.hpp"

namespace voxelia::avatar::build {

// ── Surfaces ─────────────────────────────────────────────────────────────────

FVector3 RingPoint(const Ring &r, float angle) {
	const float s = std::sin(angle), c = std::cos(angle), k = 2.f / std::max(r.e, 1.f);
	const auto bend = [k](float v) { return std::copysign(std::pow(std::fabs(v), k), v); };
	return {r.cx + r.hx * bend(s), r.y, r.cz + r.hz * bend(c)};
}

void AddGrid(Geom &g, BoneId bone, int rows, int cols, const std::vector<FVector3> &pts, const Paint &paint, const GridStyle &st) {
	if (rows < 2 || cols < 2 || pts.size() < size_t(rows) * size_t(cols))
		return;
	const auto at = [&](int r, int c) -> const FVector3 & { return pts[size_t(r) * size_t(cols) + size_t(st.closed ? (c % cols + cols) % cols : std::clamp(c, 0, cols - 1))]; };
	std::vector<FVector3> normals(pts.size());
	for (int r = 0; r < rows; ++r)
		for (int c = 0; c < cols; ++c) {
			const FVector3 up = at(std::min(r + 1, rows - 1), c) - at(std::max(r - 1, 0), c);
			FVector3 around = at(r, c + 1) - at(r, c - 1);
			if (around.LengthSq() < 1e-9f) // pointe : direction donnée par l'anneau voisin
				around = at(r > 0 ? r - 1 : r + 1, c + 1) - at(r > 0 ? r - 1 : r + 1, c - 1);
			normals[size_t(r) * size_t(cols) + size_t(c)] = around.Cross(up).Normalized();
		}
	const auto normal = [&](int r, int c) { return normals[size_t(r) * size_t(cols) + size_t(st.closed ? c % cols : c)]; };
	// Texture le long de la surface, raccordée sur le tour quand la pièce se referme.
	const int spans = st.closed ? cols : cols - 1;
	std::vector<float> u(size_t(spans) + 1, 0.f), v(size_t(rows), 0.f);
	int widest = 0;
	float widestLength = 0.f;
	for (int r = 0; r < rows; ++r) {
		float length = 0.f;
		for (int c = 0; c < spans; ++c)
			length += (at(r, c + 1) - at(r, c)).Length();
		if (length > widestLength)
			widestLength = length, widest = r;
	}
	for (int c = 0; c < spans; ++c)
		u[size_t(c) + 1] = u[size_t(c)] + (at(widest, c + 1) - at(widest, c)).Length() / kPixelSize;
	if (st.closed && u.back() > 5.f) {
		const float k = std::max(1.f, std::round(u.back() / 8.f)) * 8.f / u.back();
		for (float &x : u)
			x *= k;
	}
	for (int r = rows - 1; r > 0; --r)
		v[size_t(r) - 1] = v[size_t(r)] + (at(r, widest ? 0 : 1) - at(r - 1, widest ? 0 : 1)).Length() / kPixelSize;
	const float height = std::max(v[0], 1e-4f);
	int chain = st.chain;
	const bool hung = st.chain >= 0;
	if (st.sway > 0.f && chain < 0) {
		FVector3 top = at(rows - 1, 0), bottom = at(0, 0);
		if (st.closed)
			top = (top + at(rows - 1, cols / 2)) * 0.5f, bottom = (bottom + at(0, cols / 2)) * 0.5f;
		else
			top = (top + at(rows - 1, cols - 1)) * 0.5f, bottom = (bottom + at(0, cols - 1)) * 0.5f;
		if (top.y < bottom.y)
			std::swap(top, bottom);
		if (top.y - bottom.y > 0.06f)
			chain = SoftChain(g, bone, top, bottom, st.phase);
	}
	const auto add = [&](int r, int c, bool back) {
		std::array<FVector3, 4> p{at(r, c), at(r, c + 1), at(r + 1, c + 1), at(r + 1, c)}, n{normal(r, c), normal(r, c + 1), normal(r + 1, c + 1), normal(r + 1, c)};
		std::array<int, 4> rr{r, r, r + 1, r + 1}, cc{c, c + 1, c + 1, c};
		if (back) {
			for (size_t i = 0; i < 4; ++i)
				p[i] = p[i] - n[i] * st.thickness, n[i] = -n[i];
			std::swap(p[1], p[3]), std::swap(n[1], n[3]), std::swap(rr[1], rr[3]), std::swap(cc[1], cc[3]);
		}
		// Une pointe réunit deux sommets : le quadrilatère devient un triangle rangé comme les autres.
		for (size_t i = 0; i < 4; ++i)
			if ((p[i] - p[(i + 1) % 4]).LengthSq() < 1e-10f) {
				const auto turn = [i](auto &a) { std::rotate(a.begin(), a.begin() + long((i + 2) % 4), a.end()); };
				turn(p), turn(n), turn(rr), turn(cc);
				p[3] = p[2], n[3] = n[2], rr[3] = rr[2], cc[3] = cc[2];
				break;
			}
		Quad &q = AddQuad(g, bone, p, paint);
		q.flow = true;
		q.smooth = !st.flat;
		q.n = n;
		q.shell = back ? -1.f : st.shell;
		for (size_t i = 0; i < 4; ++i) {
			q.uv[i * 2] = u[size_t(cc[i])], q.uv[i * 2 + 1] = v[size_t(rr[i])];
			q.t[i] = v[size_t(rr[i])] / height;
		}
		if (chain >= 0) {
			const Chain &ch = g.chains[size_t(chain)];
			const float top = ch.rest[0].y, length = std::max(top - ch.rest[ch.nodes - 1].y, 0.01f);
			q.chain = int16_t(chain);
			q.gain = hung ? 1.f : std::min(1.f, st.sway / 0.07f);
			for (size_t i = 0; i < 4; ++i)
				q.t[i] = hung ? float(rr[i]) / float(rows - 1) : std::clamp((top - p[i].y) / length, 0.f, 1.f);
		}
	};
	for (int r = 0; r + 1 < rows; ++r)
		for (int c = 0; c < spans; ++c) {
			add(r, c, false);
			if (st.twoSided)
				add(r, c, true);
		}
	++g.boxes;
}

/// Facettes d'un profil selon sa grosseur : un doigt n'en demande pas autant qu'un buste.
int LoftSides(const Geom &g, const std::vector<Ring> &rings, int wanted) {
	if (wanted)
		return wanted;
	if (!g.soft)
		return 16;
	float wide = 0.f;
	for (const Ring &r : rings)
		wide = std::max({wide, r.hx, r.hz});
	const int fine = wide > 0.20f ? 18 : wide > 0.13f ? 16 : wide > 0.07f ? 12 : 10;
	return g.lod == 0 ? fine : g.lod == 1 ? (fine > 14 ? 10 : 8) : 6;
}

void AddLoft(Geom &g, BoneId bone, const std::vector<Ring> &rings, const Paint &paint, const LoftStyle &st) {
	if (rings.size() < 2)
		return;
	const int sides = LoftSides(g, rings, st.sides), rows = int(rings.size());
	std::vector<FVector3> pts;
	pts.reserve(size_t(rows * sides));
	const float y0 = rings.front().y, y1 = rings.back().y;
	for (const Ring &r : rings)
		for (int i = 0; i < sides; ++i) {
			const float a = 2.f * kPi * (float(i) + 0.5f) / float(sides);
			FVector3 p = RingPoint(r, a);
			if (st.folds > 0.f) {
				const float down = std::clamp((y1 - r.y) / std::max(y1 - y0, 0.01f), 0.f, 1.f), k = 1.f + st.folds * down * std::cos(a * float(st.foldCount) + st.phase);
				p.x = r.cx + (p.x - r.cx) * k, p.z = r.cz + (p.z - r.cz) * k;
			}
			pts.push_back(p);
		}
	GridStyle gs;
	gs.shell = st.shell, gs.sway = st.sway, gs.phase = st.phase, gs.flat = !g.soft;
	const size_t first = g.quads.size();
	AddGrid(g, bone, rows, sides, pts, paint, gs);
	const Quad like = g.quads.size() > first ? g.quads[first] : Quad{};
	const auto cap = [&](int row, bool up) {
		const Ring &r = rings[size_t(row)];
		if (r.hx < 0.004f)
			return;
		const auto p = [&](int i) { return pts[size_t(row * sides + i % sides)]; };
		const FVector3 c{r.cx, r.y, r.cz};
		for (int i = 0; i < sides; i += 2) {
			Quad &q = AddQuad(g, bone, up ? std::array{c, p(i), p(i + 1), p(i + 2)} : std::array{c, p(i + 2), p(i + 1), p(i)}, paint);
			q.shell = st.shell;
			if (like.chain >= 0) {
				q.chain = like.chain, q.gain = like.gain;
				q.t.fill(up ? 0.f : 1.f);
			}
		}
	};
	if (st.capHigh)
		cap(rows - 1, true);
	if (st.capLow)
		cap(0, false);
	const bool opaque = paint.mat != MaterialType::Glass && paint.color.a > 200;
	if (st.shell > 0.f && st.sway <= 0.f && opaque)
		g.covers.push_back({bone.v, g.owner, y0, y1, st.shell});
}

/// Bande souple le long de `pts` : section ovale, large de `width`, épaisse de `thick` vers `outs`.
void AddStrand(Geom &g, BoneId bone, const std::vector<FVector3> &pts, const std::vector<FVector3> &outs, const std::vector<float> &width, float thick, const Paint &paint,
			   float sway, float phase, float square) {
	const int n = int(pts.size());
	if (n < 2)
		return;
	const int cols = g.lod > 0 ? 4 : *std::ranges::max_element(width) > 0.012f && thick > 0.007f ? 8 : 6;
	std::vector<FVector3> grid;
	grid.reserve(size_t(n * cols));
	for (int i = 0; i < n; ++i) {
		const FVector3 d = (pts[size_t(std::min(i + 1, n - 1))] - pts[size_t(std::max(i - 1, 0))]).Normalized();
		FVector3 out = outs[std::min(size_t(i), outs.size() - 1)];
		out = (out - d * out.Dot(d)).Normalized();
		const FVector3 side = d.Cross(out);
		const float w = width[std::min(size_t(i), width.size() - 1)], t = thick * std::min(1.f, w / std::max(width[width.size() / 2], 1e-4f) + 0.15f);
		for (int c = 0; c < cols; ++c) {
			const float a = 2.f * kPi * (float(c) + (g.lod ? 0.f : 0.5f)) / float(cols), k = 2.f / square;
			const auto bend = [k](float v) { return std::copysign(std::pow(std::fabs(v), k), v); };
			grid.push_back(pts[size_t(i)] + out * (bend(std::cos(a)) * t) + side * (bend(std::sin(a)) * w));
		}
	}
	GridStyle st;
	st.sway = sway, st.phase = phase, st.flat = !g.soft;
	AddGrid(g, bone, n, cols, grid, paint, st);
	const int chain = g.quads.back().chain;
	const float gain = g.quads.back().gain;
	for (const int row : {0, n - 1}) { // bouts fermés
		if (width[std::min(size_t(row), width.size() - 1)] < 0.004f)
			continue;
		const auto p = [&](int i) { return grid[size_t(row * cols + i % cols)]; };
		for (int i = 0; i + 3 < cols + 1; i += 2) {
			if (i + 3 > cols)
				break;
			Quad &q = AddQuad(g, bone, row ? std::array{p(0), p(i + 1), p(i + 2), p(std::min(i + 3, cols - 1))} : std::array{p(0), p(std::min(i + 3, cols - 1)), p(i + 2), p(i + 1)}, paint);
			if (chain >= 0) {
				const Chain &ch = g.chains[size_t(chain)];
				const float top = ch.rest[0].y, length = std::max(top - ch.rest[ch.nodes - 1].y, 0.01f);
				q.chain = int16_t(chain), q.gain = gain;
				for (size_t k = 0; k < 4; ++k)
					q.t[k] = std::clamp((top - q.p[k].y) / length, 0.f, 1.f);
			}
		}
	}
}

void TransformFrom(Geom &g, size_t first, const FVector3 &rot, const FVector3 &at) {
	for (size_t i = first; i < g.quads.size(); ++i) {
		for (FVector3 &p : g.quads[i].p)
			p = math::RotateEulerXYZ(p, rot) + at;
		for (FVector3 &n : g.quads[i].n)
			n = math::RotateEulerXYZ(n, rot);
	}
}

void AddHoop(Geom &g, BoneId bone, FVector3 c, float radius, float thick, const Paint &paint, const FVector3 &rot, int sides) {
	const size_t first = g.quads.size();
	constexpr int kSection = 6;
	sides = g.lod == 0 ? sides : std::max(6, sides / 2);
	std::vector<FVector3> pts;
	for (int k = 0; k <= kSection; ++k)
		for (int i = 0; i < sides; ++i) {
			const float a = 2.f * kPi * float(i) / float(sides), b = -2.f * kPi * float(k) / float(kSection), r = radius - std::cos(b) * thick;
			pts.push_back({std::sin(a) * r, std::sin(b) * thick, std::cos(a) * r});
		}
	GridStyle st;
	st.flat = !g.soft;
	AddGrid(g, bone, kSection + 1, sides, pts, paint, st);
	TransformFrom(g, first, rot, c);
}

// ── Sections du corps ────────────────────────────────────────────────────────

namespace {

struct Key {
	float t, x, z, cz = 0.f, e = 3.f; // hauteur 0 (haut) … 1 (bas), demi-largeur et profondeur relatives
};
constexpr std::array<Key, 12> kArm{{{0.f, 0.46f, 0.50f, 0, 2.4f}, {0.03f, 0.76f, 0.78f, 0, 2.4f}, {0.09f, 0.95f, 0.95f, 0, 2.4f}, {0.18f, 1.f, 1.f, 0, 2.5f}, {0.32f, 0.92f, 0.95f, 0, 2.6f},
									{0.47f, 0.78f, 0.82f, 0, 2.6f}, {0.56f, 0.82f, 0.86f, -0.03f, 2.6f}, {0.66f, 0.80f, 0.82f, -0.04f, 2.6f}, {0.78f, 0.62f, 0.68f, -0.04f, 2.6f},
									{0.86f, 0.70f, 0.86f, -0.06f, 3.f}, {0.95f, 0.66f, 0.84f, -0.08f, 3.f}, {1.f, 0.44f, 0.60f, -0.08f, 2.6f}}};
constexpr std::array<Key, 12> kLeg{{{0.f, 0.98f, 1.f, 0, 2.7f}, {0.10f, 1.f, 1.02f, 0, 2.7f}, {0.28f, 0.92f, 0.96f, 0, 2.7f}, {0.44f, 0.80f, 0.84f, -0.02f, 2.7f}, {0.52f, 0.80f, 0.84f, -0.04f, 2.7f},
									{0.60f, 0.76f, 0.80f, 0.03f, 2.6f}, {0.70f, 0.78f, 0.84f, 0.08f, 2.6f}, {0.82f, 0.62f, 0.68f, 0.05f, 2.6f}, {0.90f, 0.60f, 0.70f, 0.02f, 2.7f},
									{0.94f, 0.70f, 0.96f, -0.12f, 3.f}, {0.98f, 0.76f, 1.12f, -0.24f, 3.f}, {1.f, 0.72f, 1.08f, -0.24f, 3.f}}};
// Tête : hauteur 0 (menton) … 1 (sommet).
constexpr std::array<Key, 12> kHead{{{0.f, 0.44f, 0.50f, -0.16f, 2.6f}, {0.04f, 0.62f, 0.70f, -0.12f, 2.7f}, {0.11f, 0.78f, 0.86f, -0.06f, 2.9f}, {0.22f, 0.90f, 0.95f, -0.03f, 3.1f},
									 {0.38f, 0.97f, 0.99f, -0.01f, 3.2f}, {0.56f, 1.f, 1.f, 0, 3.2f}, {0.72f, 0.99f, 0.99f, 0, 3.1f}, {0.83f, 0.93f, 0.94f, 0, 2.9f}, {0.91f, 0.80f, 0.82f, 0, 2.7f},
									 {0.965f, 0.58f, 0.60f, 0, 2.5f}, {0.99f, 0.34f, 0.36f, 0, 2.3f}, {1.f, 0.14f, 0.15f, 0, 2.2f}}};

template <size_t N> Key Sample(const std::array<Key, N> &k, float t) {
	t = std::clamp(t, k.front().t, k.back().t);
	size_t i = 1;
	while (i + 1 < N && k[i].t < t)
		++i;
	const Key &a = k[i - 1], &b = k[i];
	const float f = (t - a.t) / std::max(b.t - a.t, 1e-5f);
	const auto mix = [f](float x, float y) { return x + (y - x) * f; };
	return {t, mix(a.x, b.x), mix(a.z, b.z), mix(a.cz, b.cz), mix(a.e, b.e)};
}

struct Span {
	float low, high;
};
Span SpanOf(const RigGeom &rg, AvatarPart part) {
	switch (part) {
	case AvatarPart::Head: return {0.f, rg.headH};
	case AvatarPart::Body: return {0.f, rg.bodyTop};
	case AvatarPart::ArmRight:
	case AvatarPart::ArmLeft: return {rg.armBottom, rg.armTop};
	default: return {rg.legBottom, rg.legTop};
	}
}

constexpr std::array<float, 11> kTorsoLevels{0.f, 0.07f, 0.18f, 0.34f, 0.46f, 0.58f, 0.70f, 0.82f, 0.91f, 0.965f, 1.f};

Ring TorsoRing(const RigGeom &rg, float t) {
	const bool fem = rg.gender == Gender::Feminine, masc = rg.gender == Gender::Masculine;
	const float wb = 0.25f * rg.waist, ws = 0.25f * rg.sw, d = rg.TorsoDepth(), w = fem ? 0.80f : masc ? 0.88f : 0.84f, hips = fem ? 1.04f : 0.94f;
	const float chest = fem ? 1.10f : masc ? 1.08f : 1.02f, lean = fem ? -0.10f : -0.04f;
	const auto mid = [&](float k) { return wb + (ws - wb) * k; };
	const std::array<Key, 11> k{{{0.f, wb * hips * 0.94f, 0.94f, 0, 3.f}, {0.07f, wb * hips, 1.f, 0.01f, 3.f}, {0.18f, wb * hips * 0.97f, 0.95f, 0.01f, 2.9f}, {0.34f, mid(0.2f) * w, 0.82f, 0, 2.7f},
								 {0.46f, mid(0.4f) * (w + 0.02f), 0.84f, 0, 2.7f}, {0.58f, mid(0.7f) * 0.93f, 0.94f, lean * 0.6f, 2.7f}, {0.70f, ws * 0.98f, chest, lean, 2.8f}, {0.82f, ws * 1.02f, 1.02f, lean * 0.6f, 2.8f},
								 {0.91f, ws * 0.97f, 0.88f, 0, 2.6f}, {0.965f, ws * 0.78f, 0.72f, 0, 2.4f}, {1.f, ws * 0.42f, 0.56f, 0, 2.2f}}};
	Key s = Sample(k, t);
	if (rg.bust != 1.f) { // seul l'avant avance ou recule : le dos et la taille ne bougent pas
		const float x = std::clamp((t - 0.68f) / (t < 0.68f ? 0.17f : 0.20f), -1.f, 1.f), bell = (1.f - x * x) * (1.f - x * x);
		const float more = (rg.bust > 1.f ? 0.52f : 0.20f) * (rg.bust - 1.f) * bell;
		s.z += more * 0.5f, s.cz -= more * 0.5f;
	}
	return {0.f, s.x, s.z * d, 0.f, s.cz * d, s.e};
}

} // namespace

Ring PartRing(const RigGeom &rg, AvatarPart part, float y) {
	const Span s = SpanOf(rg, part);
	const float t = std::clamp((y - s.low) / std::max(s.high - s.low, 1e-4f), 0.f, 1.f);
	if (!rg.soft && !(part == AvatarPart::Head && (rg.head == HeadShape::Spherical || rg.head == HeadShape::Conical || rg.head == HeadShape::Circular))) {
		const float box = 60.f; // superellipse presque carrée
		switch (part) {
		case AvatarPart::Head: return {y, rg.headW, rg.headD, 0, 0, box};
		case AvatarPart::Body: return {y, rg.TorsoHalf(y), rg.TorsoDepth(), 0, 0, box};
		case AvatarPart::ArmRight:
		case AvatarPart::ArmLeft: return {y, rg.armHalf, rg.armHalf, 0, 0, box};
		default: return {y, rg.legHalf, rg.legHalf, 0, 0, box};
		}
	}
	Ring r;
	switch (part) {
	case AvatarPart::Head: {
		const float hw = rg.headW, hd = rg.headD, hh = rg.headH;
		switch (rg.head) {
		case HeadShape::Spherical: {
			const float v = std::clamp((y / hh - 0.5f) / 0.52f, -0.99f, 0.99f), k = std::sqrt(1.f - v * v) * 1.04f;
			r = {y, hw * k, hd * k, 0, 0, 2.f};
			break;
		}
		case HeadShape::Circular: {
			const float v = std::clamp((y - hh * 0.5f) / (hh * 0.54f), -0.99f, 0.99f);
			r = {y, hh * 0.54f * std::sqrt(1.f - v * v), hd, 0, 0, 10.f};
			break;
		}
		case HeadShape::Conical: {
			const float k = y < hh * 0.62f ? 1.02f - 0.35f * y / (hh * 0.62f) : 0.67f * std::max(0.05f, 1.f - (y - hh * 0.62f) / (hh * 0.5f));
			r = {y, hw * k, hd * k, 0, 0, 2.f};
			break;
		}
		case HeadShape::Crt: r = {y, hw, hd, 0, 0, 9.f}; break;
		default: {
			const Key k = Sample(kHead, t);
			r = {y, k.x * hw, k.z * hd, 0, k.cz * hd, k.e};
			const float low = 1.f - std::clamp(t / 0.42f, 0.f, 1.f);
			if (rg.head == HeadShape::Round)
				r.hx *= 1.f + 0.16f * low, r.e = 2.f + (r.e - 2.f) * 0.6f;
			else if (rg.head == HeadShape::Long || rg.gender == Gender::Feminine)
				r.hx *= 1.f - (rg.head == HeadShape::Long ? 0.12f : 0.08f) * low;
			else if (rg.gender == Gender::Masculine)
				r.hx *= 1.f + 0.07f * low;
			if (rg.head == HeadShape::Triangular)
				r.hx *= 0.62f + 0.52f * t, r.e = 2.6f;
			else if (rg.head == HeadShape::Skull)
				r.hx *= t < 0.30f ? 0.84f : 1.f, r.hz *= t < 0.30f ? 0.94f : 1.f;
			break;
		}
		}
		break;
	}
	case AvatarPart::Body: r = TorsoRing(rg, t); break;
	case AvatarPart::ArmRight:
	case AvatarPart::ArmLeft: {
		const Key k = Sample(kArm, 1.f - t);
		const float h = rg.armHalf, bulk = rg.gender == Gender::Feminine ? 0.92f : rg.gender == Gender::Masculine ? 1.02f : 0.97f;
		r = {y, k.x * h * bulk, k.z * h * bulk, 0, k.cz * h, k.e};
		break;
	}
	default: {
		const Key k = Sample(kLeg, 1.f - t);
		r = {y, k.x * rg.legHalf, k.z * rg.legHalf, 0, k.cz * rg.legHalf, k.e};
		break;
	}
	}
	r.y = y;
	return r;
}

std::vector<Ring> PartRings(const Geom &g, const RigGeom &rg, AvatarPart part, float y0, float y1, float extra) {
	if (y0 > y1)
		std::swap(y0, y1);
	const Span s = SpanOf(rg, part);
	std::vector<float> ys{std::max(y0, s.low - 0.02f)};
	const auto add = [&](float t) {
		const float y = s.low + (s.high - s.low) * t;
		if (y > ys.back() + 0.026f && y < y1 - 0.026f)
			ys.push_back(y);
	};
	const size_t step = g.lod == 0 ? 1 : g.lod == 1 ? 2 : 3;
	if (rg.soft) {
		if (part == AvatarPart::Body)
			for (size_t i = 0; i < kTorsoLevels.size(); i += step)
				add(kTorsoLevels[i]);
		else if (part == AvatarPart::Head)
			for (size_t i = 0; i < kHead.size(); i += step)
				add(kHead[i].t);
		else {
			const auto &keys = part == AvatarPart::ArmRight || part == AvatarPart::ArmLeft ? kArm : kLeg;
			for (size_t i = 0; i < keys.size(); i += step)
				add(1.f - keys[keys.size() - 1 - i].t);
		}
	}
	ys.push_back(std::min(y1, s.high));
	std::vector<Ring> out;
	for (const float y : ys) {
		Ring r = PartRing(rg, part, y);
		r.hx += extra, r.hz += extra;
		// Au bord d'une pièce, l'épaisseur passe aussi par-dessus.
		if (y > s.high - 0.002f)
			r.y += extra;
		out.push_back(r);
	}
	return out;
}

void AddShell(Geom &g, const RigGeom &rg, AvatarPart part, float y0, float y1, float extra, const Paint &paint) {
	LoftStyle st;
	st.shell = std::max(extra, 0.f);
	AddLoft(g, part, PartRings(g, rg, part, y0, y1, extra), paint, st);
}

// ── Tête : points et pièces posées dessus ────────────────────────────────────

FVector3 HeadPoint(const RigGeom &rg, float angle, float y, float extra) {
	const float hh = rg.headH;
	Ring r = PartRing(rg, AvatarPart::Head, y);
	if (y < hh * 0.34f && rg.soft) { // sous la mâchoire, une mèche tombe droit au lieu de suivre le menton
		const Ring jaw = PartRing(rg, AvatarPart::Head, hh * 0.34f);
		r.hx = jaw.hx * 0.97f, r.hz = jaw.hz * 0.97f, r.cz = jaw.cz, r.e = jaw.e;
	}
	r.y = y;
	const float top = std::clamp((y / hh - 0.74f) / 0.26f, 0.f, 1.f);
	r.hx += extra * (1.f - 0.25f * top), r.hz += extra * (1.f - 0.25f * top), r.y += extra * top;
	return RingPoint(r, angle);
}
FVector3 HeadOut(const RigGeom &rg, float angle, float y) {
	const float d = 0.01f, a = 0.05f;
	const float cy = std::clamp(y, rg.headH * 0.36f, rg.headH * 0.97f);
	const FVector3 n = (HeadPoint(rg, angle + a, cy, 0.02f) - HeadPoint(rg, angle - a, cy, 0.02f)).Cross(HeadPoint(rg, angle, cy + d, 0.02f) - HeadPoint(rg, angle, cy - d, 0.02f));
	return n.LengthSq() > 1e-12f ? n.Normalized() : FVector3{std::sin(angle), 0, std::cos(angle)};
}

void AddHeadPatch(Geom &g, const RigGeom &rg, const HeadPatch &hp, const Paint &paint) {
	const bool full = hp.to - hp.from > 2.f * kPi - 0.01f;
	const int cols = std::max(3, g.lod == 0 ? hp.cols : hp.cols * 2 / 3), rows = std::max(2, g.lod == 0 ? hp.rows : (hp.rows + 1) / 2 + 1);
	std::vector<FVector3> pts;
	for (int r = 0; r < rows; ++r)
		for (int c = 0; c < cols; ++c) {
			const float angle = full ? hp.from + 2.f * kPi * float(c) / float(cols) : hp.from + (hp.to - hp.from) * float(c) / float(cols - 1);
			const float v = float(r) / float(rows - 1), lo = hp.low(angle), hi = hp.high ? hp.high(angle) : rg.headH;
			// Les lignes se resserrent vers le sommet, là où le crâne tourne.
			const float k = hp.high ? v : std::sin(v * kPi * 0.5f);
			pts.push_back(HeadPoint(rg, angle, lo + (hi - lo) * k, hp.extra ? hp.extra(angle, v) : hp.thick));
		}
	if (!hp.high) { // sommet : une seule pointe
		const FVector3 tip{0.f, rg.headH + (hp.extra ? hp.extra(0.f, 1.f) : hp.thick), 0.f};
		for (int c = 0; c < cols; ++c)
			pts.push_back(tip);
	}
	GridStyle st;
	st.closed = full;
	st.flat = !g.soft;
	const int total = rows + (hp.high ? 0 : 1);
	if (hp.rim && g.lod == 0) { // bord épais : la dernière ligne revient sur la peau
		std::vector<FVector3> with;
		for (int c = 0; c < cols; ++c) {
			const float angle = full ? hp.from + 2.f * kPi * float(c) / float(cols) : hp.from + (hp.to - hp.from) * float(c) / float(cols - 1);
			with.push_back(HeadPoint(rg, angle, hp.low(angle) + 0.006f, 0.002f));
		}
		with.insert(with.end(), pts.begin(), pts.end());
		int n = total + 1;
		if (hp.high) {
			for (int c = 0; c < cols; ++c) {
				const float angle = full ? hp.from + 2.f * kPi * float(c) / float(cols) : hp.from + (hp.to - hp.from) * float(c) / float(cols - 1);
				with.push_back(HeadPoint(rg, angle, hp.high(angle) - 0.006f, 0.002f));
			}
			++n;
		}
		AddGrid(g, AvatarPart::Head, n, cols, with, paint, st);
		return;
	}
	AddGrid(g, AvatarPart::Head, total, cols, pts, paint, st);
}

void AddHeadBand(Geom &g, const RigGeom &rg, float y0, float y1, float thick, const Paint &paint) {
	HeadPatch p;
	p.low = [y0](float) { return y0; }, p.high = [y1](float) { return y1; };
	p.thick = thick, p.rows = 3, p.cols = 20, p.rim = true;
	AddHeadPatch(g, rg, p, paint);
}

void AddLock(Geom &g, const RigGeom &rg, const Lock &k, const Paint &paint) {
	const int n = g.lod == 0 ? k.points : 3;
	std::vector<FVector3> pts, outs;
	std::vector<float> width;
	for (int i = 0; i < n; ++i) {
		const float t = float(i) / float(n - 1), angle = k.a0 + (k.a1 - k.a0) * t, y = k.y0 + (k.y1 - k.y0) * t;
		const FVector3 out = HeadOut(rg, angle, y);
		pts.push_back(HeadPoint(rg, angle, y, k.base) + out * (k.lift * std::pow(t, 1.6f)) + FVector3{0, k.rise * t * t, 0} + FVector3{k.wave * std::sin(t * 7.f + k.phase), 0, 0});
		outs.push_back(out);
		const float shape = t < 0.35f ? 0.72f + 0.28f * t / 0.35f : k.blunt ? 1.f - 0.45f * std::pow((t - 0.35f) / 0.65f, 3.f) : std::pow(1.f - (t - 0.35f) / 0.65f, 0.75f);
		width.push_back(std::max(k.width * shape, 0.0015f));
	}
	AddStrand(g, AvatarPart::Head, pts, outs, width, k.thick, paint, k.sway, k.phase, 2.4f);
}

// ── Corps ────────────────────────────────────────────────────────────────────

void AddHand(Geom &g, AvatarPart arm, const RigGeom &rg, float extra, const Paint &paint, bool fingers) {
	const float h = rg.armHalf, y1 = rg.armTop + (rg.armBottom - rg.armTop) * 0.80f, y0 = rg.armBottom, len = y1 - y0;
	const float inner = arm == AvatarPart::ArmRight ? -1.f : 1.f;
	const auto ring = [&](float t, float x, float z, float cz, float e) { return Ring{y1 - len * t, x * h + extra, z * h + extra, inner * -0.04f * h, cz * h, e}; };
	LoftStyle st;
	st.shell = extra;
	const size_t first = g.quads.size();
	if (g.lod > 0 || !fingers) {
		std::vector<Ring> palm{ring(fingers ? 1.f : 0.62f, 0.34f, 0.56f, -0.10f, 2.6f), ring(fingers ? 0.8f : 0.55f, 0.44f, 0.78f, -0.08f, 3.f), ring(0.3f, 0.48f, 0.82f, -0.06f, 3.f), ring(0.f, 0.46f, 0.60f, -0.04f, 2.6f)};
		AddLoft(g, arm, palm, paint, st);
	} else {
		AddLoft(g, arm, {ring(0.60f, 0.40f, 0.76f, -0.08f, 3.f), ring(0.50f, 0.46f, 0.82f, -0.08f, 3.2f), ring(0.22f, 0.50f, 0.80f, -0.06f, 3.f), ring(0.f, 0.46f, 0.60f, -0.04f, 2.6f)}, paint, st);
		static constexpr std::array<float, 4> kLength{0.93f, 1.02f, 0.99f, 0.87f};
		for (int f = 0; f < 4; ++f) { // doigts à demi repliés vers la cuisse
			const float z = (-0.64f + 0.40f * float(f)) * h, r = 0.19f * h + extra * 0.6f, end = y1 - len * kLength[size_t(f)];
			const float bend = inner * 0.10f * h;
			LoftStyle fs;
			fs.sides = 6, fs.capHigh = false, fs.shell = extra;
			const float top = y1 - len * 0.52f;
			AddLoft(g, arm, {{end, r * 0.55f, r * 0.55f, bend * 1.6f, z, 2.4f}, {end + 0.012f, r, r * 0.95f, bend * 1.4f, z, 2.4f}, {(top + end) * 0.5f, r * 1.05f, r, bend * 0.4f, z, 2.4f}, {top, r, r, 0, z, 2.4f}}, paint, fs);
		}
	}
	const FVector3 root{inner * 0.05f * h, y1 - len * 0.18f, -0.62f * h}, mid{inner * 0.22f * h, y1 - len * 0.48f, -1.02f * h}, tip{inner * 0.30f * h, y1 - len * 0.74f, -0.98f * h};
	const float r = 0.20f * h + extra * 0.6f;
	AddStrand(g, arm, {root, mid, tip}, {{inner * -1.f, 0, -0.4f}}, {r, r * 1.05f, r * 0.6f}, r, paint, 0.f, 0.f, 2.2f);
	for (size_t i = first; i < g.quads.size(); ++i)
		g.quads[i].shell = extra;
	if (extra > 0.f && fingers)
		g.covers.push_back({uint8_t(arm), g.owner, y0 - 0.03f, y1, extra});
}

void AddFoot(Geom &g, AvatarPart leg, const RigGeom &rg, float extra, const Paint &paint, float toe, float lift) {
	const float h = rg.legHalf, y = rg.legBottom + lift, tall = 0.10f * (0.6f + 0.4f * rg.ll);
	LoftStyle st;
	st.shell = extra;
	std::vector<Ring> rings{{y, 0.70f * h + extra, 1.16f * h + extra + toe * 0.5f, 0, -0.34f * h - toe * 0.5f, 3.f}, {y + tall * 0.22f, 0.76f * h + extra, 1.24f * h + extra + toe * 0.5f, 0, -0.34f * h - toe * 0.5f, 3.f},
							{y + tall * 0.52f, 0.74f * h + extra, 1.14f * h + extra + toe * 0.4f, 0, -0.28f * h - toe * 0.4f, 2.8f}, {y + tall * 0.82f, 0.68f * h + extra, 0.90f * h + extra + toe * 0.1f, 0, -0.10f * h - toe * 0.1f, 2.7f},
							{y + tall * 1.1f, 0.62f * h + extra, 0.72f * h + extra, 0, 0.f, 2.7f}};
	AddLoft(g, leg, rings, paint, st);
}

namespace {

/// Section du membre habillée de l'image du skin : chaque face de la boîte garde son quart de tour.
void SkinLoft(Geom &g, const RigGeom &rg, AvatarPart part, float extra, bool outer) {
	voxel::AvatarFaceUv uv = voxel::AvatarPartBox(part).uv;
	if (outer)
		for (auto &f : uv) {
			const float du = part == AvatarPart::Head ? 32.f : part == AvatarPart::ArmLeft ? 16.f : part == AvatarPart::LegLeft ? -16.f : 0.f;
			const float dv = du == 0.f ? 16.f : 0.f;
			f[0] += du, f[2] += du, f[1] += dv, f[3] += dv;
		}
	const Span span = SpanOf(rg, part);
	std::vector<Ring> rings = PartRings(g, rg, part, span.low, span.high, extra);
	const int sides = g.lod == 2 ? 8 : 16, quarter = sides / 4, rows = int(rings.size());
	const auto angle = [&](int c) { return kPi * 0.25f + 2.f * kPi * float(c) / float(sides); };
	std::vector<FVector3> pts;
	for (const Ring &r : rings)
		for (int c = 0; c < sides; ++c)
			pts.push_back(RingPoint(r, angle(c)));
	const size_t first = g.quads.size();
	const Paint white = Solid(sdl3::Rgba(255, 255, 255));
	GridStyle st;
	st.shell = outer ? -1.f : 0.f;
	AddGrid(g, part, rows, sides, pts, white, st);
	static constexpr size_t kFace[4] = {0, 5, 1, 4}; // +X, −Z, −X, +Z
	const Ring widest = PartRing(rg, part, span.low + (span.high - span.low) * (part == AvatarPart::Head ? 0.56f : 0.82f));
	const auto flat = [&](Quad &q, const FVector3 &p, size_t i, bool up) { // dessus, dessous
		const auto &r = uv[up ? 2 : 3];
		const float x = std::clamp(p.x / (widest.hx + extra) * 0.5f + 0.5f, 0.02f, 0.98f), z = std::clamp((p.z - widest.cz) / (widest.hz + extra) * 0.5f + 0.5f, 0.02f, 0.98f);
		q.uv[i * 2] = r[0] + (r[2] - r[0]) * x, q.uv[i * 2 + 1] = r[1] + (r[3] - r[1]) * z;
	};
	for (int r = 0, i = 0; r + 1 < rows; ++r)
		for (int c = 0; c < sides; ++c, ++i) {
			Quad &q = g.quads[first + size_t(i)];
			q.flow = false, q.skinUv = true, q.detail = outer ? 1 : 0;
			const float lean = (q.n[0].y + q.n[1].y + q.n[2].y + q.n[3].y) * 0.25f;
			const auto &face = uv[kFace[size_t(c / quarter)]];
			const float mid = kPi * 0.5f * float(c / quarter + 1);
			for (size_t k = 0; k < 4; ++k) {
				const int cc = c + (k == 1 || k == 2 ? 1 : 0), rr = r + (k > 1 ? 1 : 0);
				if (std::fabs(lean) > 0.72f) {
					flat(q, q.p[k], k, lean > 0.f);
					continue;
				}
				const Ring &ring = rings[size_t(rr)];
				const float half = kPi * 0.25f, side = std::sin(angle(cc) - mid), full = std::sin(half);
				const float e = 2.f / ring.e, along = std::copysign(std::pow(std::fabs(side), e), side) / std::pow(full, e) * 0.5f + 0.5f;
				// Sens du dépliage : mêmes bords gauche et droit que les boîtes de `AddSkinBox`.
				const bool reversed = kFace[size_t(c / quarter)] == 0 || kFace[size_t(c / quarter)] == 5;
				const float s = std::clamp(reversed ? 1.f - along : along, 0.01f, 0.99f);
				const float t = std::clamp((span.high - ring.y) / (span.high - span.low), 0.005f, 0.995f);
				q.uv[k * 2] = face[0] + (face[2] - face[0]) * s, q.uv[k * 2 + 1] = face[1] + (face[3] - face[1]) * t;
			}
		}
	for (const bool up : {true, false}) { // bouchons
		const Ring &r = rings[size_t(up ? rows - 1 : 0)];
		const FVector3 c{r.cx, r.y, r.cz};
		const auto p = [&](int i) { return pts[size_t((up ? rows - 1 : 0) * sides + i % sides)]; };
		for (int i = 0; i < sides; i += 2) {
			Quad &q = AddQuad(g, part, up ? std::array{c, p(i), p(i + 1), p(i + 2)} : std::array{c, p(i + 2), p(i + 1), p(i)}, white);
			q.skinUv = true, q.detail = outer ? 1 : 0;
			for (size_t k = 0; k < 4; ++k)
				flat(q, q.p[k], k, up);
		}
	}
}

} // namespace

void SculptBody(Geom &g, const Appearance &a, const RigGeom &rg) {
	const float by = rg.bodyTop, gap = a.rig.floatingLimbs ? 0.07f : 0.f;
	if (a.wearSkin) {
		for (int i = 0; i < 6; ++i) {
			const AvatarPart p = AvatarPart(i);
			if (!rg.HumanLegs() && (p == AvatarPart::LegRight || p == AvatarPart::LegLeft))
				continue;
			SkinLoft(g, rg, p, 0.f, false);
			SkinLoft(g, rg, p, 0.018f, true);
		}
		const Paint neck = MakePaint(a, "skin", "secondary");
		AddLoft(g, AvatarPart::Body, {{by - 0.05f, 0.08f, 0.075f, 0, 0, 2.2f}, {by + 0.05f, 0.075f, 0.07f, 0, 0, 2.2f}}, neck);
		BuildLowerBody(g, a, rg);
		return;
	}
	const Paint skin = MakePaint(a, "skin", "secondary"), metal = MakePaint(a, "metal", "secondary");
	const float hh = rg.headH;
	LoftStyle bare;
	bare.shell = 0.f;
	switch (rg.head) {
	case HeadShape::Crt:
	case HeadShape::Circular:
	case HeadShape::Conical:
	case HeadShape::Spherical: BuildHead(g, a, rg); break;
	default: {
		Paint bone = skin;
		if (rg.head == HeadShape::Skull)
			bone.color = MixCol(skin.color, sdl3::Rgba(238, 234, 218), 0.55f), bone.grain = Grain::Plain;
		AddLoft(g, AvatarPart::Head, PartRings(g, rg, AvatarPart::Head, 0.f, hh, 0.f), bone, bare);
		if (rg.head == HeadShape::Mask) {
			HeadPatch p;
			p.from = kPi - 1.35f, p.to = kPi + 1.35f, p.cols = 15, p.rows = 7, p.rim = true;
			p.low = [hh](float an) { return hh * (0.02f + 0.10f * std::pow(std::fabs(an - kPi) / 1.35f, 2.f)); };
			p.high = [hh](float an) { return hh * (0.92f - 0.10f * std::pow(std::fabs(an - kPi) / 1.35f, 2.f)); };
			p.thick = 0.024f;
			AddHeadPatch(g, rg, p, metal);
		} else if (rg.head == HeadShape::Skull) {
			g.detail = 1;
			for (int k = -2; k <= 2; ++k)
				FrontPanel(g, AvatarPart::Head, float(k) * rg.headW * 0.2f - 0.010f, float(k) * rg.headW * 0.2f + 0.010f, hh * 0.10f, hh * 0.22f, FrontOf(rg, float(k) * rg.headW * 0.2f, hh * 0.16f), Solid(sdl3::Rgba(40, 36, 34)), 0.004f);
			g.detail = 0;
		}
		break;
	}
	}
	const float neck = std::min(0.088f * std::clamp(rg.sw, 0.8f, 1.3f), rg.headW * 0.5f) * (rg.gender == Gender::Feminine ? 0.86f : 1.f);
	AddLoft(g, AvatarPart::Body, {{by - 0.07f, neck * 1.35f, neck * 1.1f, 0, 0.005f, 2.2f}, {by - 0.02f, neck * 1.04f, neck, 0, 0.f, 2.2f}, {by + hh * 0.14f, neck, neck, 0, -0.01f, 2.2f}}, Tinted(skin, 0.97f));
	AddLoft(g, AvatarPart::Body, PartRings(g, rg, AvatarPart::Body, 0.f, by, 0.f), skin, bare);
	const auto limbPaint = [&](size_t i) {
		const std::string &role = a.rig.limbRoles[i];
		return role.empty() || !a.rig.symmetry.asymmetric ? skin : MakePaint(a, role, "secondary");
	};
	const auto cyber = [&](size_t i, AvatarPart p, float y0, float y1) { // articulation et lignes lumineuses
		if (a.rig.limbRoles[i].empty() || !a.rig.symmetry.asymmetric)
			return;
		const float ym = (y0 + y1) * 0.5f;
		AddShell(g, rg, p, ym - 0.035f, ym + 0.035f, 0.014f, metal);
		const Ring r = PartRing(rg, p, y0 + (ym - y0) * 0.6f);
		for (int s = -1; s <= 1; s += 2)
			AddBoxC(g, p, float(s) * r.hx - 0.007f, y0 + (ym - y0) * 0.4f, -0.012f, float(s) * r.hx + 0.007f, ym - 0.05f, 0.012f, Glow(a, 1.8f));
	};
	const bool balls = a.rig.floatingLimbs;
	for (int s = 0; s < 2; ++s) {
		const AvatarPart arm = s ? AvatarPart::ArmLeft : AvatarPart::ArmRight;
		const float wrist = rg.armTop + (rg.armBottom - rg.armTop) * 0.80f;
		const Paint paint = limbPaint(size_t(s));
		AddLoft(g, arm, PartRings(g, rg, arm, wrist, rg.armTop - gap, 0.f), paint, bare);
		AddHand(g, arm, rg, 0.f, paint);
		cyber(size_t(s), arm, wrist, rg.armTop);
	}
	(void)balls;
	BuildLowerBody(g, a, rg);
	if (!rg.HumanLegs())
		return;
	for (int s = 0; s < 2; ++s) {
		const AvatarPart leg = s ? AvatarPart::LegLeft : AvatarPart::LegRight;
		const Paint paint = limbPaint(size_t(s) + 2);
		AddLoft(g, leg, PartRings(g, rg, leg, rg.legBottom * 0.90f, -gap, 0.f), paint, bare);
		AddFoot(g, leg, rg, 0.f, paint);
		cyber(size_t(s) + 2, leg, rg.legBottom * 0.90f, 0.f);
	}
}

// ── Visage ───────────────────────────────────────────────────────────────────

float FrontOf(const RigGeom &rg, float x, float y) {
	const Ring r = PartRing(rg, AvatarPart::Head, std::clamp(y, rg.headH * 0.07f, rg.headH * 0.93f));
	const float k = std::min(std::fabs(x) / std::max(r.hx, 1e-3f), 0.96f);
	return r.cz - r.hz * std::pow(1.f - std::pow(k, r.e), 1.f / r.e);
}

void DrapeFace(Geom &g, const RigGeom &rg, size_t first) {
	const auto normal = [&](const FVector3 &p) {
		const float d = 0.012f;
		return FVector3{(FrontOf(rg, p.x + d, p.y) - FrontOf(rg, p.x - d, p.y)) / (2.f * d), (FrontOf(rg, p.x, p.y + d) - FrontOf(rg, p.x, p.y - d)) / (2.f * d), -1.f}.Normalized();
	};
	for (size_t i = first; i < g.quads.size(); ++i) {
		Quad &q = g.quads[i];
		const bool flat = !q.smooth && (q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]).Normalized().z < -0.9f;
		for (size_t k = 0; k < 4; ++k) {
			FVector3 &p = q.p[k];
			if (p.z >= -rg.headD * 0.6f)
				continue;
			if (flat || (q.smooth && q.n[k].z < -0.97f)) // un trait plat prend la lumière de la joue qui le porte
				q.n[k] = normal(p);
			p.z += FrontOf(rg, p.x, p.y) + rg.headD;
		}
		if (flat)
			q.smooth = true;
	}
}

namespace {

/// Bande vue de face entre deux courbes, de `x0` à `x1` ; `t` porte la hauteur (dégradés).
void Strip(Geom &g, float x0, float x1, int n, const std::function<float(float)> &low, const std::function<float(float)> &high, float z, const Paint &paint) {
	float bottom = 1e9f, top = -1e9f;
	for (int i = 0; i <= n; ++i) {
		const float x = x0 + (x1 - x0) * float(i) / float(n);
		bottom = std::min(bottom, low(x)), top = std::max(top, high(x));
	}
	const float height = std::max(top - bottom, 1e-4f);
	for (int i = 0; i < n; ++i) {
		const float a = x0 + (x1 - x0) * float(i) / float(n), b = x0 + (x1 - x0) * float(i + 1) / float(n);
		const float la = low(a), lb = low(b), ha = std::max(high(a), la), hb = std::max(high(b), lb);
		if (ha - la < 1e-5f && hb - lb < 1e-5f)
			continue;
		std::array<FVector3, 4> p{{{b, lb, z}, {a, la, z}, {a, ha, z}, {b, hb, z}}};
		if (ha - la < 1e-5f)
			p = {p[0], p[1], p[3], p[3]};
		else if (hb - lb < 1e-5f)
			p = {p[0], p[1], p[2], p[2]};
		Quad &q = AddQuad(g, AvatarPart::Head, p, paint);
		q.flow = true;
		for (size_t k = 0; k < 4; ++k)
			q.t[k] = (top - p[k].y) / height, q.uv[k * 2] = p[k].x / kPixelSize, q.uv[k * 2 + 1] = -p[k].y / kPixelSize;
	}
}
Paint Gradient(sdl3::Color top, sdl3::Color bottom, MaterialType mat, float emission = 0.f) { return Solid(top, mat, PatternType::VerticalGradient, bottom, 0.4f, emission); }

} // namespace

bool SculptEye(Geom &g, const Appearance &a, const RigGeom &rg, const ExpressionState &e, int side, float cx, float cy, float w, float h, float z, bool closed) {
	const Face &f = a.face;
	struct Look {
		float w, up, low, power, iris, irisH;
	};
	Look k;
	switch (f.eyeShape) {
	case EyeShape::Natural: k = {0.66f, 0.50f, 0.36f, 1.9f, 0.40f, 0.52f}; break;
	case EyeShape::Round: k = {0.62f, 0.62f, 0.58f, 2.1f, 0.42f, 0.52f}; break;
	case EyeShape::Anime: k = {0.64f, 0.86f, 0.66f, 2.6f, 0.46f, 0.76f}; break;
	case EyeShape::Pixel: k = {0.58f, 0.66f, 0.58f, 6.f, 0.36f, 0.64f}; break;
	case EyeShape::Slit: k = {0.70f, 0.52f, 0.36f, 1.8f, 0.50f, 0.60f}; break;
	default: return false;
	}
	const float fs = float(side), W = k.w * w, inner = -fs;
	const bool fem = rg.gender == Gender::Feminine, glow = f.eyeEmission > 0.05f;
	float open = closed ? 0.f : 1.f - std::clamp(e.blink, 0.f, 1.f), lowRaise = 0.f, slant = 0.f, big = 1.f;
	switch (e.expression) {
	case Expression::Happy: lowRaise = 0.42f; break;
	case Expression::Angry: slant = 0.55f, open *= 0.92f; break;
	case Expression::Sad: slant = -0.42f; break;
	case Expression::Surprised: big = 1.16f; break;
	case Expression::Focused: open *= 0.74f; break;
	default: break;
	}
	const auto arc = [&](float x) { return std::pow(std::max(0.f, 1.f - std::pow(std::min(std::fabs(x - cx) / W, 1.f), k.power)), 1.f / k.power); };
	const float cat = f.eyeShape == EyeShape::Slit || f.eyeShape == EyeShape::Natural ? 0.10f : 0.f; // coin externe relevé
	const auto tilt = [&](float x) { return cy + (x - cx) * fs / W * cat * h; };
	const auto low = [&](float x) { return tilt(x) - k.low * h * big * arc(x) * (1.f - 1.35f * lowRaise * open); };
	const auto up = [&](float x) {
		const float toward = (x - cx) * inner / W; // +1 : coin interne
		const float full = tilt(x) + k.up * h * big * arc(x) * (1.f - std::max(0.f, slant * toward) * 0.8f - std::max(0.f, slant) * 0.12f);
		return low(x) + (std::max(full, low(x)) - low(x)) * open;
	};
	const auto paintOf = [&](sdl3::Color c) { return Solid(c, glow ? MaterialType::Emissive : MaterialType::Plastic, PatternType::None, Shade(c, 0.65f), 0.4f, f.eyeEmission); };
	const sdl3::Color iris = f.heterochromia && side < 0 ? f.irisLeftColor : f.irisColor, sclera = f.scleraColor, ink{34, 24, 26, 255};
	if (open > 0.08f) {
		Strip(g, cx - W, cx + W, 8, low, up, z - 0.001f, Gradient(Shade(sclera, 0.78f), sclera, MaterialType::Plastic));
		const float rx = k.iris * w * (f.eyeShape == EyeShape::Slit ? 1.05f : 0.92f), ry = k.irisH * h, ix = cx + e.lookX * w * 0.20f, iy = cy + 0.02f * h + e.lookY * h * 0.14f;
		const auto disc = [&](float x, float y, float dx, float dy, float power, int n, float dz, const Paint &p) {
			const auto o = [&](float q) { return dy * std::pow(std::max(0.f, 1.f - std::pow(std::min(std::fabs(q - x) / dx, 1.f), power)), 1.f / power); };
			const float l = std::max(x - dx, cx - W), r = std::min(x + dx, cx + W);
			if (r > l + 1e-4f)
				Strip(g, l, r, n, [&](float q) { return std::clamp(y - o(q), low(q), up(q)); }, [&](float q) { return std::clamp(y + o(q), low(q), up(q)); }, z - dz, p);
		};
		const float round = f.eyeShape == EyeShape::Pixel ? 5.f : 2.f;
		if (!glow)
			disc(ix, iy, rx * 1.10f, ry * 1.08f, round, 8, 0.003f, Solid(Shade(iris, 0.38f), MaterialType::Plastic));
		disc(ix, iy, rx, ry * 0.97f, round, 8, 0.005f, glow ? paintOf(iris) : Gradient(Shade(iris, 0.62f), MixCol(iris, sdl3::Rgba(255, 255, 255), 0.22f), MaterialType::Plastic));
		const float pupil = std::clamp(e.pupil, 0.5f, 1.5f);
		if (f.eyeShape == EyeShape::Slit)
			disc(ix, iy, rx * 0.22f * pupil, ry * 0.86f, 1.6f, 4, 0.007f, Solid(sdl3::Rgba(14, 12, 18), MaterialType::Matte));
		else
			disc(ix, iy, rx * 0.48f * pupil, ry * 0.52f * pupil, round, 6, 0.007f, Solid(sdl3::Rgba(18, 15, 22), MaterialType::Matte));
		const Paint shine = Solid(sdl3::Rgba(255, 255, 255), MaterialType::Emissive, PatternType::None, sdl3::Rgba(255, 255, 255), 0.1f, 0.6f);
		disc(ix - rx * 0.36f, iy + ry * 0.36f, rx * 0.26f, ry * 0.24f, 2.4f, 4, 0.009f, shine);
		if (f.eyeShape == EyeShape::Anime)
			disc(ix + rx * 0.34f, iy - ry * 0.42f, rx * 0.16f, ry * 0.14f, 2.f, 4, 0.009f, shine);
	}
	// Cils : un trait qui s'épaissit vers l'extérieur, prolongé chez les personnages féminins.
	const float lash = (fem ? 0.15f : 0.10f) * h, wing = fem ? 0.20f * W : 0.03f * W;
	const float x0 = side > 0 ? cx - W : cx - W - wing, x1 = side > 0 ? cx + W + wing : cx + W;
	const auto edge = [&](float x) { return up(std::clamp(x, cx - W, cx + W)) + std::max(0.f, (x - cx) * fs - W) * 0.9f; };
	const auto thick = [&](float x) {
		const float t = std::clamp(((x - cx) * fs + W) / (2.f * W + wing), 0.f, 1.f); // 0 : interne, 1 : bout
		return lash * (0.35f + 0.65f * std::sin(std::min(t * 1.15f, 1.f) * kPi * 0.72f)) * (t > 0.97f ? 0.1f : 1.f);
	};
	Strip(g, x0, x1, 9, [&](float x) { return edge(x) - thick(x) * 0.35f; }, [&](float x) { return edge(x) + thick(x) * 0.65f; }, z - 0.010f, Solid(ink, MaterialType::Matte));
	if (f.makeup && open > 0.3f) // fard à paupières, entre les cils et le sourcil
		Strip(g, cx - W, cx + W + wing * 0.4f, 7, [&](float x) { return edge(x) + thick(x) * 0.5f; }, [&](float x) { return edge(x) + thick(x) * 0.5f + 0.24f * h * arc(std::clamp(x, cx - W, cx + W)); }, z - 0.004f, Solid(f.makeupColor, MaterialType::Matte));
	return true;
}

void SculptBrow(Geom &g, const RigGeom &rg, int side, float x, float y, float w, float tilt, float thick, float z, const Paint &paint) {
	const float fs = float(side), half = w * 0.5f, t0 = 0.021f * thick * rg.hs;
	const auto along = [&](float px) { return std::clamp((px - x) * fs / half * 0.5f + 0.5f, 0.f, 1.f); }; // 0 : interne, 1 : externe
	const auto mid = [&](float px) {
		const float t = along(px);
		return y + 0.012f * rg.hs * std::sin(t * kPi * 0.85f + 0.2f) + (t - 0.5f) * tilt * 0.050f * rg.hs;
	};
	const auto size = [&](float px) { return t0 * (1.f - 0.75f * std::pow(along(px), 1.8f)) * (along(px) < 0.03f ? 0.7f : 1.f) * 0.5f; };
	Strip(g, x - half, x + half, 7, [&](float p) { return mid(p) - size(p); }, [&](float p) { return mid(p) + size(p); }, z - 0.004f, paint);
}

void SculptNose(Geom &g, const Appearance &a, const RigGeom &rg, float y, float z) {
	const Face &f = a.face;
	const float s = f.noseScale * rg.hs;
	const bool bridge = f.nose == NoseShape::Bridge;
	const Paint skin = Tinted(MakePaint(a, "skin", "secondary"), 1.02f);
	// De la base aux yeux : largeur, avancée.
	struct Row {
		float y, w, out;
	};
	const std::array<Row, 7> rows{{{-0.042f, 0.012f, 0.002f}, {-0.040f, 0.026f, bridge ? 0.030f : 0.024f}, {-0.026f, 0.034f, bridge ? 0.046f : 0.036f}, {-0.008f, 0.028f, bridge ? 0.042f : 0.028f},
								   {0.020f, 0.019f, bridge ? 0.030f : 0.014f}, {0.050f, 0.015f, bridge ? 0.018f : 0.006f}, {bridge ? 0.085f : 0.070f, 0.014f, 0.001f}}};
	std::vector<FVector3> pts;
	for (const Row &r : rows)
		for (int c = 0; c < 7; ++c) {
			const float u = float(c) / 6.f * 2.f - 1.f; // de +X vers −X
			const float out = std::pow(std::max(0.f, std::cos(u * kPi * 0.5f)), 0.8f);
			pts.push_back({-u * r.w * s * 1.15f, y + r.y * s, z + 0.003f - out * r.out * s});
		}
	GridStyle st;
	st.closed = false;
	AddGrid(g, AvatarPart::Head, int(rows.size()), 7, pts, skin, st);
	const Paint nostril = Solid(Shade(skin.color, 0.52f), MaterialType::Matte);
	for (int side = -1; side <= 1; side += 2) {
		const float nx = float(side) * 0.013f * s;
		Quad &q = AddQuad(g, AvatarPart::Head, {FVector3{nx + 0.006f * s, y - 0.0425f * s, z - 0.022f * s}, {nx + 0.006f * s, y - 0.0425f * s, z - 0.010f * s}, {nx - 0.006f * s, y - 0.0425f * s, z - 0.010f * s}, {nx - 0.006f * s, y - 0.0425f * s, z - 0.022f * s}}, nostril);
		if ((q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]).y > 0.f)
			std::swap(q.p[1], q.p[3]);
	}
}

void SculptMouth(Geom &g, const Appearance &a, const RigGeom &rg, MouthShape shape, float y, float w, float z) {
	const Face &f = a.face;
	const float s = rg.hs;
	const sdl3::Color skin = PaletteAt(a, "skin").color, mouth = f.mouthColor;
	const bool fem = rg.gender == Gender::Feminine;
	const Paint line = Solid(Shade(mouth, 0.55f), MaterialType::Matte), lip = Solid(MixCol(skin, mouth, f.makeup ? 0.75f : fem ? 0.50f : 0.30f), MaterialType::Matte), inside = Solid(sdl3::Rgba(58, 20, 26), MaterialType::Matte),
				tongue = Solid(sdl3::Rgba(196, 84, 92), MaterialType::Matte), tooth = Solid(sdl3::Rgba(244, 240, 230), MaterialType::Plastic);
	float curve = 0.f, openUp = 0.f, openLow = 0.f, half = w * 0.74f;
	switch (shape) {
	case MouthShape::Smile: curve = 0.030f, half = w * 0.92f; break;
	case MouthShape::Frown: curve = -0.024f, half = w * 0.80f; break;
	case MouthShape::Open: openUp = 0.026f, openLow = 0.044f, half = w * 0.52f; break;
	case MouthShape::Grin: curve = 0.026f, openUp = 0.006f, openLow = 0.046f, half = w * 0.95f; break;
	case MouthShape::Fang: curve = -0.006f, openUp = 0.012f, openLow = 0.020f, half = w * 0.80f; break;
	default: curve = 0.004f; break;
	}
	curve *= s, openUp *= s, openLow *= s;
	const auto u = [&](float x) { return std::clamp(x / half, -1.f, 1.f); };
	const auto mid = [&](float x) { return y + curve * u(x) * u(x) - 0.4f * curve; };
	const auto round = [&](float x) { return std::sqrt(std::max(0.f, 1.f - u(x) * u(x))); };
	const auto top = [&](float x) { return mid(x) + openUp * round(x); };
	const auto low = [&](float x) { return mid(x) - openLow * round(x); };
	const float lipSize = (fem ? 0.017f : 0.012f) * s;
	Strip(g, -half * 0.86f, half * 0.86f, 8, [&](float x) { return low(x) - lipSize * 1.25f * round(x / 0.86f); }, [&](float x) { return low(x); }, z, lip);
	if (fem || openUp > 0.f)
		Strip(g, -half * 0.92f, half * 0.92f, 8, [&](float x) { return top(x); }, [&](float x) { return top(x) + lipSize * 0.8f * round(x / 0.92f) * (1.f - 0.25f * std::exp(-x * x / (0.0002f * s))); }, z, lip);
	if (openUp + openLow > 0.f) {
		Strip(g, -half, half, 10, low, top, z - 0.002f, inside);
		if (shape != MouthShape::Fang)
			Strip(g, -half * 0.55f, half * 0.55f, 6, low, [&](float x) { return low(x) + openLow * 0.55f * round(x / 0.55f); }, z - 0.004f, tongue);
		const float teeth = shape == MouthShape::Grin ? 0.46f : 0.26f;
		Strip(g, -half * 0.84f, half * 0.84f, 8, [&](float x) { return top(x) - (openUp + openLow) * teeth * round(x / 0.84f); }, top, z - 0.005f, tooth);
		if (shape == MouthShape::Fang)
			for (int side = -1; side <= 1; side += 2) {
				const float c = float(side) * half * 0.55f, r = 0.011f * s;
				Strip(g, c - r, c + r, 2, [&](float x) { return top(x) - 0.046f * s * (1.f - std::fabs(x - c) / r); }, top, z - 0.007f, tooth);
			}
	} else {
		Strip(g, -half, half, 10, [&](float x) { return mid(x) - 0.0055f * s * (0.35f + 0.65f * round(x)); }, [&](float x) { return mid(x) + 0.0055f * s * (0.35f + 0.65f * round(x)); }, z - 0.002f, line);
	}
}

bool SculptEar(Geom &g, const Appearance &a, const RigGeom &rg, int side, const Paint &skin) {
	const Face &f = a.face;
	if (f.ears != EarShape::Small && f.ears != EarShape::Pointed && f.ears != EarShape::Round)
		return false;
	const float s = f.earScale * rg.hs, fs = float(side), y = rg.headH * 0.50f, x = PartRing(rg, AvatarPart::Head, y).hx;
	const Paint fold = Tinted(skin, 0.72f);
	const float big = f.ears == EarShape::Round ? 1.35f : 1.f;
	const size_t first = g.quads.size();
	AddEllipsoid(g, AvatarPart::Head, {0, 0, 0}, {0.022f * s * big, 0.056f * s * big, 0.036f * s * big}, skin, 10, 6);
	AddEllipsoid(g, AvatarPart::Head, {fs * 0.009f * s, 0.004f * s, -0.007f * s}, {0.017f * s * big, 0.034f * s * big, 0.020f * s * big}, fold, 8, 4);
	if (f.ears == EarShape::Pointed) { // pointe d'elfe, vers le haut et l'arrière
		const FVector3 out{fs * -0.25f, 0.2f, -1.f};
		AddStrand(g, AvatarPart::Head, {{0, -0.02f * s, 0.f}, {fs * 0.035f * s, 0.040f * s, 0.012f * s}, {fs * 0.085f * s, 0.085f * s, 0.035f * s}, {fs * 0.150f * s, 0.125f * s, 0.062f * s}}, {out}, {0.034f * s, 0.036f * s, 0.024f * s, 0.001f}, 0.013f * s, skin);
		AddStrand(g, AvatarPart::Head, {{fs * 0.016f * s, 0.f, -0.012f * s}, {fs * 0.052f * s, 0.052f * s, 0.004f * s}, {fs * 0.098f * s, 0.092f * s, 0.028f * s}}, {out}, {0.014f * s, 0.017f * s, 0.001f}, 0.007f * s, fold);
	}
	TransformFrom(g, first, {0.f, fs * 0.42f, fs * -0.10f}, {fs * (x + 0.006f * s), y, 0.012f * rg.hs});
	return true;
}

void SculptBeard(Geom &g, const Appearance &a, const RigGeom &rg) {
	const Face &f = a.face;
	if (f.beard == BeardStyle::Stubble)
		return; // peinte sur la peau (marks.cpp)
	const float hh = rg.headH;
	const Paint hair = f.hair == HairStyle::None ? HairPaint(Face{.hairColor = {90, 70, 55, 255}}) : HairPaint(f);
	HeadPatch p;
	const float wide = f.beard == BeardStyle::Goatee ? 0.42f : 1.45f;
	p.from = kPi - wide, p.to = kPi + wide, p.cols = f.beard == BeardStyle::Goatee ? 7 : 19, p.rows = 6, p.rim = true;
	const float drop = f.beard == BeardStyle::Long || f.beard == BeardStyle::Braided ? 0.34f : f.beard == BeardStyle::Goatee ? 0.12f : f.beard == BeardStyle::Full ? 0.07f : 0.01f;
	p.low = [=](float an) { return hh * (0.02f - drop * std::pow(std::max(0.f, std::cos((an - kPi) / wide * kPi * 0.5f)), 1.4f)); };
	const float under = hh * (0.215f + f.mouthOffsetY * 0.55f);
	p.high = [=](float an) {
		const float d = std::fabs(an - kPi);
		return wide < 1.f ? under : d < 0.36f ? under : under + (hh * 0.50f - under) * std::min(1.f, (d - 0.36f) / 0.85f);
	};
	const float full = 0.026f * rg.hs;
	p.extra = [=](float an, float v) { return full * (0.45f + 0.55f * std::sin(std::min(v * 1.2f + 0.12f, 1.f) * kPi)) + 0.004f * std::sin(an * 17.f); };
	AddHeadPatch(g, rg, p, hair);
	if (g.lod == 0) // mèches en éventail sous le menton
		for (int k = -2; k <= 2; ++k) {
			Lock l;
			l.a0 = kPi + float(k) * wide * 0.17f, l.a1 = kPi + float(k) * wide * 0.10f, l.y0 = hh * 0.12f, l.y1 = hh * (-0.02f - drop * (1.18f - 0.14f * std::fabs(float(k))));
			l.width = 0.042f * rg.hs, l.thick = 0.020f * rg.hs, l.base = full * 0.7f, l.lift = -0.03f;
			AddLock(g, rg, l, Tinted(hair, k % 2 ? 0.86f : 1.06f));
		}
	if (f.beard == BeardStyle::Braided)
		for (int side = -1; side <= 1; side += 2) {
			const float x = float(side) * 0.055f * rg.hs, z = FrontOf(rg, x, hh * 0.1f) - 0.03f;
			for (int k = 0; k < 4; ++k)
				AddEllipsoid(g, AvatarPart::Head, {x, -hh * (0.16f + 0.085f * float(k)), z}, {0.026f * rg.hs, 0.028f * rg.hs, 0.024f * rg.hs}, Tinted(hair, k % 2 ? 0.86f : 1.06f), 8, 4);
			AddHoop(g, AvatarPart::Head, {x, -hh * 0.46f, z}, 0.018f * rg.hs, 0.008f * rg.hs, Solid(PaletteAt(a, "accent").color, MaterialType::Metallic), {}, 10);
		}
}

// ── Coiffure ─────────────────────────────────────────────────────────────────

bool SculptHair(Geom &g, const Appearance &a, const RigGeom &rg) {
	const Face &f = a.face;
	if (f.hair == HairStyle::Antenna)
		return false;
	const FaceOcclusion hidden = OcclusionOf(a);
	const float hh = rg.headH, s = rg.hs, sway = f.hairPhysics ? 0.06f : 0.f;
	const bool top = !hidden.hairTop, fine = g.lod == 0;
	Paint hair = HairPaint(f);
	if (f.hair == HairStyle::Flame)
		hair = Solid(f.hairColor, MaterialType::Emissive, PatternType::None, Shade(f.hairColor, 0.7f), 0.5f, 0.8f);
	const Paint light = Tinted(hair, 1.12f), deep = Tinted(hair, 0.84f);
	const auto shade = [&](int k) -> const Paint & { return k % 3 == 0 ? hair : k % 3 == 1 ? light : deep; };
	// Implantation : front dégagé, tempes, nuque. `d` = écart à l'avant du visage.
	const auto hairline = [&](float an, float forehead, float temple, float nape) {
		const float d = std::fabs(std::remainder(an - kPi, 2.f * kPi));
		const auto step = [](float x, float x0, float x1) { const float t = std::clamp((x - x0) / (x1 - x0), 0.f, 1.f); return t * t * (3.f - 2.f * t); };
		return hh * (forehead + (temple - forehead) * step(d, 0.62f, 1.25f) + (nape - temple) * step(d, 1.55f, 2.5f));
	};
	const auto cap = [&](float forehead, float temple, float nape, float thick, float clump, const Paint &paint) {
		HeadPatch p;
		p.low = [=](float an) { return hairline(an, forehead, temple, nape); };
		p.extra = [=](float an, float v) { return (thick + clump * std::sin(an * 11.f + v * 3.f) * (1.f - v)) * s; };
		p.cols = 24, p.rows = 7, p.rim = true;
		AddHeadPatch(g, rg, p, paint);
	};
	const auto lock = [&](int k, float a0, float y0, float a1, float y1, float width, float lift = 0.02f, float sw = 0.f, bool blunt = false, float rise = 0.f, float wave = 0.f) {
		Lock l;
		l.a0 = kPi + a0, l.a1 = kPi + a1, l.y0 = y0 * hh, l.y1 = y1 * hh, l.width = width * s, l.thick = 0.024f * s, l.base = 0.018f * s, l.lift = lift * s;
		l.sway = sw, l.phase = 1.7f + 0.9f * float(k % 3), l.blunt = blunt, l.rise = rise * s, l.wave = wave * s, l.points = std::fabs(y1 - y0) > 0.7f ? 7 : 5;
		AddLock(g, rg, l, shade(k));
	};
	// Mèches d'implantation, de part et d'autre, partagées par plusieurs coupes.
	const auto sideburns = [&](float down) {
		for (int side = -1; side <= 1; side += 2)
			for (int k = 0; k < 2; ++k)
				lock(k, float(side) * (1.12f + 0.24f * float(k)), 0.80f, float(side) * (1.16f + 0.26f * float(k)), down + 0.06f * float(k), 0.050f, 0.012f);
	};
	const auto nape = [&](float down, float lift) {
		for (int k = 0; k < (fine ? 7 : 4); ++k) {
			const float an = 1.85f + (2.f * kPi - 3.7f) * float(k) / float(fine ? 6 : 3);
			lock(k + 1, an, 0.62f, an, down + 0.05f * float(k % 2), 0.066f, lift);
		}
	};
	const auto crown = [&](float lift) { // épis du sommet, couchés vers l'arrière
		if (!top)
			return;
		for (int row = 0; row < (fine ? 2 : 1); ++row)
			for (int k = 0; k < 7; ++k) {
				const float an = 2.f * kPi * (float(k) + 0.5f * float(row)) / 7.f;
				lock(k + row, an, 0.985f - 0.02f * float(row), an + 0.25f, 0.78f - 0.10f * float(row), 0.070f, lift);
			}
	};
	const auto fringe = [&](float from, float to, float low, float sweep, int count, float width) {
		if (!top)
			return;
		for (int k = 0; k < count; ++k) {
			const float t = float(k) / float(std::max(count - 1, 1)), an = from + (to - from) * t;
			lock(k, an * 0.75f, 0.955f, an + sweep, low + 0.05f * float((k * 2) % 3) / 2.f, width, 0.026f);
		}
	};
	const auto tail = [&](FVector3 root, FVector3 dir, float length, float width, float phase) { // gerbe attachée
		for (int k = 0; k < (fine ? 5 : 2); ++k) {
			const float spread = (float(k) - 2.f) * 0.22f;
			std::vector<FVector3> pts, outs;
			std::vector<float> w;
			for (int i = 0; i < 7; ++i) {
				const float t = float(i) / 6.f;
				pts.push_back(root + dir * (0.10f * s * std::sin(std::min(t * 2.2f, 1.f) * kPi * 0.5f)) + FVector3{spread * 0.11f * s * std::sin(t * kPi * 0.75f), -length * t * t * (1.f - 0.05f * std::fabs(spread)) - 0.02f * t, (k % 2 ? 0.022f : 0.f) * s * std::sin(t * kPi)});
				outs.push_back(FVector3{dir.x + spread, 0.15f, dir.z});
				w.push_back(width * (t < 0.3f ? 0.45f + 1.8f * t : std::pow(1.f - (t - 0.3f) / 0.7f, 0.7f)) + 0.002f);
			}
			AddStrand(g, AvatarPart::Head, pts, outs, w, 0.034f * s, shade(k), sway * 1.4f, phase);
		}
	};
	const auto tie = [&](FVector3 at, float radius) { AddHoop(g, AvatarPart::Head, at, radius, 0.014f * s, MakePaint(a, "accent", "leather"), {1.1f, 0.f, 0.f}, 12); };
	const auto braid = [&](FVector3 from, FVector3 to, float size, float phase) {
		const int beads = fine ? 9 : 5;
		const int chain = sway > 0.f ? SoftChain(g, AvatarPart::Head, from, to, phase) : -1;
		const size_t first = g.quads.size();
		for (int i = 0; i < beads; ++i) {
			const float t = (float(i) + 0.5f) / float(beads), r = size * (1.f - 0.35f * t);
			for (int k = -1; k <= 1; k += 2) // deux brins qui se croisent
				AddEllipsoid(g, AvatarPart::Head, from + (to - from) * t + FVector3{float(k) * r * 0.45f * (i % 2 ? 1.f : -1.f), 0.f, float(k) * r * 0.18f}, {r * 0.80f, (from.y - to.y) / float(beads) * 0.72f, r * 0.72f}, shade(i + (k > 0)), 8, 4);
		}
		AddHoop(g, AvatarPart::Head, to, size * 0.62f, size * 0.26f, MakePaint(a, "accent", "leather"), {}, 10);
		AddEllipsoid(g, AvatarPart::Head, to - FVector3{0, size * 1.1f, 0}, {size * 0.55f, size * 1.2f, size * 0.5f}, hair, 8, 4);
		if (chain < 0)
			return;
		const Chain &c = g.chains[size_t(chain)];
		for (size_t i = first; i < g.quads.size(); ++i) {
			Quad &q = g.quads[i];
			q.chain = int16_t(chain), q.gain = 1.f;
			for (size_t k = 0; k < 4; ++k)
				q.t[k] = std::clamp((c.rest[0].y - q.p[k].y) / std::max(from.y - to.y, 0.05f), 0.f, 1.f);
		}
	};
	const Ring wide = PartRing(rg, AvatarPart::Head, hh * 0.72f);
	const float back = wide.hz + 0.02f * s;

	switch (f.hair) {
	case HairStyle::Short:
		cap(0.80f, 0.46f, 0.16f, 0.022f, 0.005f, hair);
		fringe(-0.85f, 0.75f, 0.70f, 0.20f, 6, 0.062f);
		sideburns(0.42f);
		nape(0.14f, 0.020f);
		crown(0.030f);
		break;
	case HairStyle::Swept: // tempes rases, masse rabattue sur le côté
		cap(0.82f, 0.50f, 0.18f, 0.008f, 0.f, deep);
		if (top)
			for (int k = 0; k < 8; ++k) {
				const float t = float(k) / 7.f;
				lock(k, 0.95f - 0.15f * t, 0.84f + 0.10f * t, -1.05f - 0.75f * t, 0.72f - 0.06f * t, 0.074f, 0.045f + 0.02f * std::sin(t * kPi), 0.f, false, 0.05f);
			}
		if (top)
			for (int k = 0; k < 4; ++k)
				lock(k + 1, 0.60f - 0.38f * float(k), 0.955f, -0.10f - 0.40f * float(k), 0.70f + 0.03f * float(k), 0.056f, 0.040f);
		break;
	case HairStyle::Spiky:
		cap(0.80f, 0.48f, 0.16f, 0.022f, 0.005f, hair);
		if (top)
			for (int row = 0; row < 3; ++row) {
				const int n = 5 + row * 2;
				for (int k = 0; k < n; ++k) {
					const float an = 2.f * kPi * (float(k) + 0.5f * float(row % 2)) / float(n);
					lock(k + row, an, 0.97f - 0.10f * float(row), an + 0.12f, 0.90f - 0.12f * float(row), 0.062f, 0.17f - 0.02f * float(row), 0.f, false, 0.11f - 0.035f * float(row));
				}
			}
		fringe(-0.70f, 0.70f, 0.72f, 0.14f, 5, 0.050f);
		sideburns(0.44f);
		nape(0.12f, 0.050f);
		break;
	case HairStyle::Bob:
		cap(0.80f, 0.40f, 0.10f, 0.026f, 0.004f, hair);
		fringe(-0.80f, 0.80f, 0.68f, 0.05f, 7, 0.056f);
		for (int k = 0; k < (fine ? 12 : 7); ++k) {
			const float t = float(k) / float(fine ? 11 : 6), an = 1.08f + (2.f * kPi - 2.16f) * t;
			lock(k, an, 0.86f, an, -0.02f + 0.04f * float(k % 2), 0.072f, 0.020f, sway * 0.4f, true);
		}
		crown(0.018f);
		break;
	case HairStyle::Long:
	case HairStyle::Wavy: {
		const bool wavy = f.hair == HairStyle::Wavy;
		const float down = -0.55f - f.hairLength * 1.1f;
		cap(0.81f, 0.40f, 0.10f, 0.026f, 0.004f, hair);
		if (top) // raie : deux rideaux qui encadrent le front
			for (int side = -1; side <= 1; side += 2)
				for (int k = 0; k < 4; ++k)
					lock(k, 0.12f + float(side) * 0.05f, 0.975f - 0.02f * float(k), float(side) * (0.72f + 0.17f * float(k)), 0.58f - 0.14f * float(k), 0.062f, 0.024f);
		for (int side = -1; side <= 1; side += 2) // devant les épaules
			lock(side + 1, float(side) * 1.10f, 0.80f, float(side) * 1.02f, down * 0.42f, 0.058f, 0.022f, sway * 0.7f, false, 0.f, wavy ? 0.022f : 0.f);
		for (int row = 0; row < (fine ? 2 : 1); ++row)
			for (int k = 0; k < (fine ? 9 : 5); ++k) {
				const float t = float(k) / float(fine ? 8 : 4), an = 1.42f + (2.f * kPi - 2.84f) * t + (row ? 0.12f : 0.f);
				lock(k + row, an, 0.88f - 0.12f * float(row), kPi + (an - kPi) * 0.86f, down * (0.84f + 0.16f * std::sin(t * kPi)) + 0.10f * float((k + row) % 2), 0.080f, 0.014f + 0.018f * float(row), sway * 1.3f, false, 0.f, wavy ? 0.026f : 0.f);
			}
		break;
	}
	case HairStyle::Ponytail:
		cap(0.82f, 0.46f, 0.18f, 0.020f, 0.004f, hair);
		if (top)
			fringe(-0.70f, 0.40f, 0.70f, -0.22f, 4, 0.056f);
		for (int side = -1; side <= 1; side += 2) {
			lock(1, float(side) * 1.08f, 0.82f, float(side) * 1.02f, 0.30f, 0.030f, 0.014f, sway * 0.4f);
			for (int k = 0; k < 3; ++k) // cheveux tirés vers l'attache
				lock(k, float(side) * (1.35f + 0.42f * float(k)), 0.62f - 0.10f * float(k), float(side) * 2.86f, 0.74f, 0.060f, 0.012f);
		}
		tie({0, hh * 0.76f, back + 0.035f * s}, 0.040f * s);
		tail({0, hh * 0.76f, back + 0.04f * s}, {0, 0.25f, 1.f}, (0.55f + 0.35f * f.hairLength) * s, 0.060f * s, 3.1f);
		break;
	case HairStyle::Twintails:
		cap(0.81f, 0.44f, 0.16f, 0.022f, 0.004f, hair);
		fringe(-0.78f, 0.78f, 0.69f, 0.06f, 6, 0.056f);
		sideburns(0.30f);
		for (int side = -1; side <= 1; side += 2) {
			const float fs = float(side);
			const FVector3 root{fs * (wide.hx * 0.86f + 0.04f * s), hh * 0.80f, wide.hz * 0.45f};
			AddHoop(g, AvatarPart::Head, root, 0.036f * s, 0.014f * s, MakePaint(a, "accent", "leather"), {0.5f, 0.f, fs * -1.0f}, 12);
			tail(root, {fs, 0.35f, 0.25f}, (0.62f + 0.35f * f.hairLength) * s, 0.058f * s, 3.1f + fs);
		}
		break;
	case HairStyle::Braids:
		cap(0.81f, 0.42f, 0.12f, 0.024f, 0.004f, hair);
		if (top)
			for (int side = -1; side <= 1; side += 2)
				for (int k = 0; k < 3; ++k)
					lock(k, float(side) * 0.04f, 0.975f - 0.02f * float(k), float(side) * (0.80f + 0.20f * float(k)), 0.56f - 0.08f * float(k), 0.062f, 0.022f);
		nape(0.16f, 0.012f);
		for (int side = -1; side <= 1; side += 2) {
			const float fs = float(side), x = PartRing(rg, AvatarPart::Head, hh * 0.3f).hx;
			braid({fs * x * 0.92f, hh * 0.26f, 0.02f * s}, {fs * x * 0.80f, hh * (-0.72f - 0.7f * f.hairLength), -0.10f * s}, 0.044f * s, 2.f + fs);
		}
		break;
	case HairStyle::Bun:
		cap(0.82f, 0.46f, 0.18f, 0.020f, 0.004f, hair);
		if (top)
			fringe(-0.60f, 0.66f, 0.70f, 0.24f, 4, 0.054f);
		for (int side = -1; side <= 1; side += 2)
			lock(0, float(side) * 1.10f, 0.80f, float(side) * 1.02f, 0.26f, 0.026f, 0.018f, sway * 0.4f);
		if (top) {
			const FVector3 at{0, hh * 0.93f, back * 0.72f};
			AddEllipsoid(g, AvatarPart::Head, at, {0.105f * s, 0.095f * s, 0.095f * s}, hair, 12, 7);
			for (int k = 0; k < 3; ++k)
				AddHoop(g, AvatarPart::Head, at, 0.080f * s, 0.024f * s, shade(k + 1), {0.9f + 0.5f * float(k), 0.6f * float(k), 0.8f * float(k)}, 14);
			AddFrustum(g, AvatarPart::Head, at + FVector3{-0.17f, 0.05f, 0.f} * s, at + FVector3{0.17f, -0.03f, 0.02f} * s, 0.010f * s, 0.007f * s, 6, MakePaint(a, "accent", "metal"));
		}
		break;
	case HairStyle::Mohawk:
		cap(0.82f, 0.50f, 0.20f, 0.006f, 0.f, Tinted(hair, 0.62f));
		if (top)
			for (int k = 0; k < 9; ++k) { // crête : du front à la nuque
				const float t = float(k) / 8.f, along = -0.95f + 2.05f * t; // angle depuis le sommet
				const FVector3 at{0, hh * (0.56f + 0.46f * std::cos(along)), std::sin(along) * wide.hz * 1.02f}, out{0, std::cos(along) * 0.9f, std::sin(along)};
				const float tall = (0.15f + 0.09f * std::sin(t * kPi)) * s;
				AddStrand(g, AvatarPart::Head, {at, at + out * (tall * 0.5f) + FVector3{0, 0, 0.01f}, at + out * tall + FVector3{0, 0, 0.05f * s}}, {{1, 0, 0}}, {0.052f * s, 0.062f * s, 0.004f}, 0.034f * s, shade(k));
			}
		break;
	case HairStyle::Afro:
	case HairStyle::Curly: {
		const bool afro = f.hair == HairStyle::Afro;
		cap(0.80f, 0.42f, 0.16f, afro ? 0.05f : 0.026f, 0.f, deep);
		const int rows = afro ? 5 : 4;
		for (int row = top ? 0 : 2; row < rows; ++row) { // boucles serrées, en rangs décalés
			const int n = row == 0 ? 5 : fine ? 9 + row * 2 : 7;
			for (int k = 0; k < n; ++k) {
				const float an = kPi + 2.f * kPi * (float(k) + 0.5f * float(row % 2)) / float(n), y = 0.97f - (afro ? 0.17f : 0.20f) * float(row);
				if (y * hh < hairline(an, 0.76f, 0.36f, 0.12f))
					continue;
				const float r = (afro ? 0.084f : 0.056f) * s * (1.f + 0.14f * std::sin(float(k * 7 + row * 3)));
				AddEllipsoid(g, AvatarPart::Head, HeadPoint(rg, an, y * hh, (afro ? 0.085f : 0.034f) * s), {r, r * 0.92f, r}, shade(k + row), 8, 5);
			}
		}
		break;
	}
	case HairStyle::Dreadlocks:
		cap(0.80f, 0.42f, 0.14f, 0.022f, 0.003f, deep);
		for (int row = 0; row < (fine ? 2 : 1); ++row)
			for (int k = 0; k < (fine ? 13 : 8); ++k) {
				const float t = float(k) / float(fine ? 12 : 7), an = 0.80f + (2.f * kPi - 1.6f) * t + 0.10f * float(row);
				if (!top && row == 0)
					continue;
				lock(k, an, 0.95f - 0.18f * float(row), an, -0.15f - 0.55f * f.hairLength - 0.12f * float(k % 3), 0.030f, 0.030f, sway, true, 0.f, 0.006f);
				if (fine && k % 4 == 1)
					AddHoop(g, AvatarPart::Head, HeadPoint(rg, kPi + an, hh * 0.18f, 0.04f * s), 0.024f * s, 0.008f * s, MakePaint(a, "accent", "metal"), {}, 8);
			}
		break;
	case HairStyle::Flame:
		cap(0.80f, 0.48f, 0.16f, 0.022f, 0.004f, hair);
		if (top)
			for (int row = 0; row < 3; ++row) {
				const int n = 4 + row * 3;
				const Paint tongue = Solid(MixCol(f.hairColor, sdl3::Rgba(255, 206, 84), 0.55f - 0.2f * float(row)), MaterialType::Emissive, PatternType::None, f.hairColor, 0.4f, 1.4f);
				for (int k = 0; k < n; ++k) {
					Lock l;
					l.a0 = l.a1 = kPi + 2.f * kPi * (float(k) + 0.5f * float(row % 2)) / float(n), l.a1 += 0.35f;
					l.y0 = hh * (0.96f - 0.12f * float(row)), l.y1 = l.y0, l.width = 0.066f * s, l.thick = 0.032f * s, l.base = 0.f, l.lift = 0.03f * s, l.rise = (0.36f - 0.07f * float(row)) * s, l.sway = sway * 0.4f, l.phase = float(k);
					l.wave = 0.018f * s;
					AddLock(g, rg, l, tongue);
				}
			}
		break;
	default: return false;
	}
	return true;
}

} // namespace voxelia::avatar::build
