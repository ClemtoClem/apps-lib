#include "voxelia/avatar/mesh.hpp"

#include "voxelia/avatar/marks.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include <jobs/jobs.hpp>

namespace voxelia::avatar {

using voxel::AvatarPart;

namespace {

constexpr float kPi = 3.14159265358979f;
// Un texel vaut un demi-pixel de skin ; les motifs se répètent tous les 16 texels.
constexpr int kTile = 32, kPeriod = 16, kSkinCells = 64 / kTile, kCells = AvatarModel::kAtlas / kTile, kMini = 2, kMinisPerCell = (kTile / kMini) * (kTile / kMini);
enum Dirt : uint8_t { kClean, kMud, kMudLight, kSnow, kDust };

uint32_t Hash2(int x, int y, uint32_t seed) {
	uint32_t h = seed ^ (uint32_t(x) * 374761393u) ^ (uint32_t(y) * 668265263u);
	h = (h ^ (h >> 13)) * 1274126177u;
	return h ^ (h >> 16);
}
float Noise(int x, int y, uint32_t seed) { return float(Hash2(x, y, seed) & 0xFFFF) / 65535.f; }
/// Bruit lissé, périodique sur la tuile.
float Smooth(int x, int y, int cell, uint32_t seed) {
	const int n = kPeriod / cell, gx = x / cell, gy = y / cell;
	const float fx = (float(x % cell) + 0.5f) / float(cell), fy = (float(y % cell) + 0.5f) / float(cell);
	const auto at = [&](int i, int j) { return Noise(i % n, j % n, seed); };
	const float a = at(gx, gy) + (at(gx + 1, gy) - at(gx, gy)) * fx, b = at(gx, gy + 1) + (at(gx + 1, gy + 1) - at(gx, gy + 1)) * fx;
	return a + (b - a) * fy;
}

struct Rgb {
	float r, g, b;
};
Rgb Of(sdl3::Color c) { return {float(c.r), float(c.g), float(c.b)}; }
Rgb Lerp(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
Rgb Times(Rgb a, float k) { return {a.r * k, a.g * k, a.b * k}; }

/// Couleur d'un texel du motif ; les motifs réguliers se répètent tous les 8 texels.
Rgb PatternTexel(const Paint &p, int x, int y) {
	const Rgb a = Of(p.color), b = Of(p.alt);
	switch (p.pattern) {
	case PatternType::Stripes: return (((y + ((x >> 2) & 1)) & 7) < 3) ? b : a;
	case PatternType::Camo: {
		const float n = Smooth(x, y, 4, 91u);
		return n < 0.36f ? b : n < 0.60f ? a : n < 0.78f ? Times(a, 0.72f) : Lerp(a, b, 0.5f);
	}
	case PatternType::Marble: {
		const float v = std::fabs(std::sin((float(x) + float(y) * 0.6f + Smooth(x, y, 4, 7u) * 9.f) * kPi / 8.f));
		return Lerp(b, a, std::clamp(v * 2.4f, 0.25f, 1.f));
	}
	case PatternType::Checker: return ((x >> 2) + (y >> 2)) & 1 ? b : a;
	case PatternType::VerticalGradient: return Lerp(a, b, float(y) / float(kPeriod - 1));
	case PatternType::Triplanar: return Lerp(a, b, std::round(Smooth(x, y, 2, 33u) * 3.f) / 3.f * 0.8f);
	case PatternType::Scales: { // rangs décalés, bord sombre et reflet au centre
		const int row = y >> 2, sx = (x + (row & 1) * 2) & 3, sy = y & 3;
		if (sy == 3 || (sy == 2 && (sx == 0 || sx == 3)))
			return Lerp(a, b, 0.55f);
		return sy == 0 && (sx == 1 || sx == 2) ? Times(a, 1.18f) : a;
	}
	case PatternType::Spots: {
		const int cx = x & 7, cy = y & 7, dx = cx - 3, dy = cy - 3;
		const int d = dx * dx + dy * dy;
		return d <= 2 ? Lerp(a, b, 0.6f) : d <= 6 ? b : a;
	}
	case PatternType::Feathers: { // barbes en chevrons
		const int cx = x & 7, m = cx < 4 ? cx : 7 - cx, cy = (y + m) & 7;
		return cy == 7 ? Lerp(a, b, 0.75f) : cx == 3 || cx == 4 ? Times(a, 1.12f) : cy > 4 ? Lerp(a, b, 0.3f) : a;
	}
	case PatternType::Fur: { // mèches verticales courtes
		const float n = Noise(x & 7, (y + int(Hash2(x & 7, 0, 5u) & 3)) / 3 & 7, 17u);
		return n > 0.82f ? Lerp(a, b, 0.55f) : Times(a, 0.90f + 0.18f * n);
	}
	default: return a;
	}
}

/// Grain de la matière : discret, à l'échelle des pixels du jeu.
float MaterialGrain(MaterialType m, float rough, int x, int y) {
	const float n = Noise(x, y, 3u) - 0.5f;
	switch (m) {
	case MaterialType::Metallic: return 1.f + (Noise(0, y, 11u) - 0.5f) * 0.16f + n * 0.04f;
	case MaterialType::Plastic: return 1.f + n * 0.03f;
	case MaterialType::Fabric: return ((x + y) & 1 ? 1.025f : 0.975f) + n * 0.07f;
	case MaterialType::Stone: return 1.f + n * 0.22f;
	case MaterialType::Glass: return (x + y) % 11 < 2 ? 1.25f : 1.f;
	case MaterialType::Emissive: return 1.f;
	default: return 1.f + n * (0.04f + 0.08f * rough);
	}
}

/// Texture fine du style sculpté : trame, nervures et taches douces au lieu de bruit au pixel.
float FineGrain(const Paint &p, int x, int y) {
	x &= kPeriod - 1, y &= kPeriod - 1;
	struct Weave {
		float n, soft, wide;
	};
	static const std::array<Weave, size_t(kPeriod * kPeriod)> kNoise = [] { // le même pour toutes les tuiles
		std::array<Weave, size_t(kPeriod * kPeriod)> t;
		for (int j = 0; j < kPeriod; ++j)
			for (int i = 0; i < kPeriod; ++i)
				t[size_t(j * kPeriod + i)] = {Noise(i, j, 3u) - 0.5f, Smooth(i, j, 4, 61u) - 0.5f, Smooth(i, j, 8, 67u) - 0.5f};
		return t;
	}();
	const auto [n, soft, wide] = kNoise[size_t(y * kPeriod + x)];
	switch (p.grain) {
	case Grain::Skin: return 1.f + wide * 0.05f + n * 0.018f;
	case Grain::Hair: // brins : colonnes continues, à peine cassées en hauteur
		return 0.96f + (Noise(x, 0, 11u) - 0.5f) * 0.20f + (Noise(x, y >> 2, 13u) - 0.5f) * 0.09f;
	case Grain::Leather: return 1.f + soft * 0.16f + wide * 0.10f + (n > 0.40f ? -0.10f : n * 0.05f);
	default: break;
	}
	switch (p.mat) {
	case MaterialType::Metallic: return 1.f + (Noise(0, y, 11u) - 0.5f) * 0.05f + soft * 0.07f;
	case MaterialType::Plastic: return 1.f + n * 0.02f;
	case MaterialType::Fabric: { // armure de toile : fil dessus, fil dessous
		const bool over = ((x ^ y) & 1) != 0;
		return (over ? 1.03f : 0.955f) + wide * 0.09f + n * 0.045f;
	}
	case MaterialType::Stone: return 1.f + soft * 0.20f + n * 0.12f;
	case MaterialType::Glass: return 1.f;
	case MaterialType::Emissive: return 1.f;
	default: return 1.f + wide * 0.06f + n * (0.02f + 0.04f * p.roughness);
	}
}

uint64_t PaintKey(const Paint &p, uint8_t dirt, bool mini) {
	uint64_t h = uint64_t(p.color.r) | uint64_t(p.color.g) << 8 | uint64_t(p.color.b) << 16;
	if (!mini) { // les nuances de l'autre couleur ne comptent que si le motif s'en sert
		if (p.pattern != PatternType::None)
			h |= (uint64_t(p.alt.r) | uint64_t(p.alt.g) << 8 | uint64_t(p.alt.b) << 16) << 24;
		h |= uint64_t(p.mat) << 48 | uint64_t(p.pattern) << 51 | uint64_t(std::clamp(p.roughness, 0.f, 1.f) * 7.f) << 55 | uint64_t(uint8_t(p.grain) & 1) << 58 | uint64_t(uint8_t(p.grain) >> 1) << 62;
	}
	return h | uint64_t(dirt) << 59 | uint64_t(mini) << 63;
}

SurfaceCode CodeOf(const Paint &p) {
	if (p.mat == MaterialType::Matte || p.mat == MaterialType::Fabric)
		switch (p.grain) {
		case Grain::Skin: return SurfaceCode::Skin;
		case Grain::Hair: return SurfaceCode::Hair;
		case Grain::Leather: return SurfaceCode::Leather;
		default: break;
		}
	switch (p.mat) {
	case MaterialType::Plastic: return SurfaceCode::Plastic;
	case MaterialType::Metallic: return SurfaceCode::Metallic;
	case MaterialType::Glass: return SurfaceCode::Glass;
	case MaterialType::Fabric: return SurfaceCode::Fabric;
	case MaterialType::Stone: return SurfaceCode::Stone;
	case MaterialType::Emissive: return p.emission < 0.9f ? SurfaceCode::GlowSoft : p.emission < 2.6f ? SurfaceCode::Glow : SurfaceCode::GlowStrong;
	default: return SurfaceCode::Matte;
	}
}

FVector3 NormalOf(const std::array<FVector3, 4> &p) {
	// La somme des deux triangles reste juste quand un quadrilatère est gauche ou réduit à un triangle.
	const FVector3 n = (p[1] - p[0]).Cross(p[2] - p[0]) + (p[2] - p[0]).Cross(p[3] - p[0]);
	const float len = n.Length();
	return len > 1e-12f ? n * (1.f / len) : FVector3{0, 0, 0};
}

} // namespace

// ── Atlas ────────────────────────────────────────────────────────────────────

const AvatarModel::Tile *AvatarModel::FindTile(const Paint &paint, uint8_t dirt) const {
	for (const uint8_t d : {dirt, uint8_t(kClean)})
		if (const auto it = m_tiles.find(PaintKey(paint, d, false)); it != m_tiles.end())
			return &it->second;
	return nullptr;
}

const AvatarModel::Tile &AvatarModel::TileFor(const Paint &paint, uint8_t dirt, bool mini) {
	static constexpr Tile kFirst{};
	const uint64_t key = PaintKey(paint, dirt, mini);
	if (const auto it = m_tiles.find(key); it != m_tiles.end())
		return it->second;
	const auto freeCell = [&] { // le skin occupe le coin 64×64
		constexpr int kFaceCells = kCells - Canvas::kSide / kTile;
		while ((m_look.wearSkin && m_nextCell % kCells < kSkinCells && m_nextCell / kCells < kSkinCells) || (m_canvas.on && m_nextCell % kCells >= kFaceCells && m_nextCell / kCells >= kFaceCells))
			++m_nextCell;
		return m_nextCell < kCells * kCells ? m_nextCell++ : -1;
	};
	Tile tile;
	tile.mini = mini;
	int cell = -1;
	if (mini) {
		if (m_miniCell < 0 || m_nextMini >= kMinisPerCell)
			m_miniCell = freeCell(), m_nextMini = 0;
		cell = m_miniCell;
	} else {
		cell = freeCell();
	}
	if (cell < 0) { // atlas plein : la tuile de même genre à la couleur la plus proche
		const Tile *best = nullptr;
		int bestDistance = 1 << 30;
		for (const auto &[k, t] : m_tiles) {
			if (t.mini != mini)
				continue;
			const int dr = int(k & 255) - paint.color.r, dg = int(k >> 8 & 255) - paint.color.g, db = int(k >> 16 & 255) - paint.color.b;
			if (const int d = dr * dr + dg * dg + db * db; d < bestDistance)
				bestDistance = d, best = &t;
		}
		return best ? *best : kFirst;
	}
	tile.x = uint16_t(cell % kCells * kTile), tile.y = uint16_t(cell / kCells * kTile);
	if (mini) {
		tile.x = uint16_t(tile.x + m_nextMini % (kTile / kMini) * kMini);
		tile.y = uint16_t(tile.y + m_nextMini / (kTile / kMini) * kMini);
		++m_nextMini;
	}
	PaintTile(tile, paint, dirt);
	return m_tiles.emplace(key, tile).first->second;
}

void AvatarModel::PaintTile(const Tile &tile, const Paint &paint, uint8_t dirt) {
	const SurfaceFx &fx = m_look.fx;
	const int size = tile.mini ? kMini : kTile;
	const int mudLevel = std::max(fx.mud ? 2 : 0, int(fx.liveMud)), snowLevel = std::max(fx.snow ? 2 : 0, int(fx.liveSnow)),
			  dustLevel = std::max(fx.dust ? 2 : 0, int(fx.liveDust));
	const uint32_t seed = uint32_t(tile.x) * 31u + tile.y;
	const bool fine = m_rig.soft;
	for (int row = 0; row < size; ++row)
		for (int col = 0; col < size; ++col) {
			// Corps en boîtes : un texel couvre un pixel de skin entier. Corps sculpté : motif deux fois plus fin.
			const int x = tile.mini || fine ? col : col >> 1, y = tile.mini || fine ? row : row >> 1;
			const bool ramp = paint.pattern == PatternType::VerticalGradient; // s'étend sur toute la tuile
			Rgb c = tile.mini ? Of(paint.color)
					: !fine	  ? Times(PatternTexel(paint, x, y), MaterialGrain(paint.mat, paint.roughness, x, y))
							  : Times(PatternTexel(paint, x & (kPeriod - 1), ramp ? row >> 1 : y & (kPeriod - 1)), FineGrain(paint, x, y));
			if (!tile.mini && paint.mat != MaterialType::Emissive && paint.mat != MaterialType::Glass) {
				if (fx.wear > 0.01f && Noise(x, y, seed ^ 0x77u) < fx.wear * 0.4f) // usure : éraflures plus sombres
					c = Lerp(c, {92.f, 82.f, 70.f}, 0.25f + 0.30f * Noise(y, x, seed));
				const float n = dirt == kClean ? 1.f : Smooth(x % kPeriod, y % kPeriod, 4, seed ^ 0x51u) * 0.6f + Noise(x, y, seed ^ 0x19u) * 0.4f;
				if (dirt == kMud && n < 0.22f + 0.17f * float(mudLevel))
					c = Lerp({96.f, 66.f, 40.f}, {72.f, 50.f, 32.f}, Noise(x, y, 5u));
				else if (dirt == kMudLight && n < 0.10f + 0.10f * float(mudLevel))
					c = Lerp(c, {90.f, 62.f, 38.f}, 0.85f);
				else if (dirt == kSnow && n < 0.30f + 0.20f * float(snowLevel))
					c = Lerp({238.f, 244.f, 252.f}, {214.f, 226.f, 242.f}, Noise(x, y, 9u));
				else if (dirt == kDust && n < 0.18f + 0.14f * float(dustLevel))
					c = Lerp(c, {196.f, 178.f, 140.f}, 0.45f);
			}
			uint8_t *px = &m_atlas[(size_t(tile.y + row) * kAtlas + size_t(tile.x + col)) * 4];
			px[0] = uint8_t(std::clamp(c.r, 0.f, 255.f)), px[1] = uint8_t(std::clamp(c.g, 0.f, 255.f)), px[2] = uint8_t(std::clamp(c.b, 0.f, 255.f)), px[3] = 255;
		}
}

uint8_t AvatarModel::DirtOf(const Quad &q, const FVector3 &normal) const {
	const SurfaceFx &fx = m_look.fx;
	if (q.group == QuadGroup::Face || q.skinUv)
		return kClean;
	if ((fx.snow || fx.liveSnow) && normal.y > 0.6f && q.bone <= uint8_t(AvatarPart::ArmLeft))
		return kSnow;
	if (fx.mud || fx.liveMud) {
		const bool low = q.bone == uint8_t(AvatarPart::LegRight) || q.bone == uint8_t(AvatarPart::LegLeft) || q.bone >= 6;
		const float y = (q.p[0].y + q.p[2].y) * 0.5f;
		if (low)
			return y < m_rig.legBottom * 0.55f ? kMud : kMudLight;
		if (q.bone == uint8_t(AvatarPart::Body) && y < 0.1f)
			return kMudLight;
	}
	return fx.dust || fx.liveDust ? kDust : kClean;
}

// ── Cuisson ──────────────────────────────────────────────────────────────────

BakedQuad AvatarModel::BakeQuad(const Quad &q, const Tile &tile, const FVector3 &normal) const {
	BakedQuad b;
	b.p = q.p;
	b.n = normal;
	b.vn = q.smooth ? q.n : std::array<FVector3, 4>{normal, normal, normal, normal};
	b.t = q.t;
	b.gain = q.gain;
	b.chain = q.chain;
	b.bone = q.bone;
	b.skin = q.skin;
	b.triangle = q.p[2] == q.p[3];
	b.code = q.skinUv ? SurfaceCode::Matte : CodeOf(q.paint);
	// En vue subjective, la caméra est dans la tête : rien de ce qui l'entoure ne doit la couvrir.
	b.firstPerson = q.bone != uint8_t(AvatarPart::Head) && !(q.bone == uint8_t(AvatarPart::Body) && std::max(q.p[0].y, q.p[2].y) > m_rig.bodyTop + 0.03f);
	constexpr float inv = 1.f / float(kAtlas);
	const float invV = 1.f / float(m_height);
	if (q.canvas && m_canvas.on && q.paint == m_canvas.paint) {
		constexpr float kCorner = float(kAtlas - Canvas::kSide), kSpan = float(Canvas::kSide - 1);
		const auto r = voxel::AvatarPartBox(AvatarPart::Head).uv[5];
		for (size_t i = 0; i < 4; ++i) {
			const float x = m_canvas.skin ? (q.uv[i * 2] - r[0]) / (r[2] - r[0]) : (q.p[i].x - m_canvas.left) / m_canvas.width;
			const float y = m_canvas.skin ? (q.uv[i * 2 + 1] - r[1]) / (r[3] - r[1]) : (m_canvas.top - q.p[i].y) / m_canvas.height;
			b.uv[i * 2] = (kCorner + 0.5f + std::clamp(x, 0.f, 1.f) * kSpan) * inv, b.uv[i * 2 + 1] = (kCorner + 0.5f + std::clamp(y, 0.f, 1.f) * kSpan) * invV;
		}
		return b;
	}
	if (q.skinUv) {
		for (size_t i = 0; i < 8; ++i)
			b.uv[i] = q.uv[i] * (i & 1 ? invV : inv);
		return b;
	}
	if (const Region *r = q.image >= 0 ? RegionOf(q.image, q.paint.color) : nullptr) {
		for (size_t i = 0; i < 4; ++i) {
			b.uv[i * 2] = (float(r->x) + 0.5f + std::clamp(q.uv[i * 2], 0.f, 1.f) * float(r->w - 1)) * inv;
			b.uv[i * 2 + 1] = (float(r->y) + 0.5f + std::clamp(q.uv[i * 2 + 1], 0.f, 1.f) * float(r->h - 1)) * invV;
		}
		return b;
	}
	if (tile.mini) {
		for (size_t i = 0; i < 4; ++i)
			b.uv[i * 2] = (float(tile.x) + 1.f) * inv, b.uv[i * 2 + 1] = (float(tile.y) + 1.f) * invV;
		return b;
	}
	constexpr float kTexels = float(kTile) / 16.f;
	// Projection sur l'axe dominant : tous les pixels ont la même taille, celle d'un pixel de skin.
	const float ax = std::fabs(normal.x), ay = std::fabs(normal.y), az = std::fabs(normal.z);
	std::array<float, 4> u{}, v{};
	for (size_t i = 0; i < 4; ++i) {
		if (q.flow && q.image < 0) {
			u[i] = q.uv[i * 2], v[i] = q.uv[i * 2 + 1];
			continue;
		}
		const FVector3 &p = q.p[i];
		u[i] = (ax >= ay && ax >= az ? p.z : p.x) / kPixelSize;
		v[i] = (ay > ax && ay > az ? p.z : -p.y) / kPixelSize;
	}
	const auto fit = [](std::array<float, 4> &c, bool free) {
		const float lo = std::ranges::min(c), extent = std::max(std::ranges::max(c) - lo, 1e-4f);
		const float scale = extent > 15.9f ? 15.9f / extent : 1.f;
		float start = lo - std::floor(lo / 8.f) * 8.f; // les motifs se raccordent d'une pièce à l'autre
		if (!free || start + extent * scale > 15.95f)
			start = 0.05f;
		for (float &f : c)
			f = start + (f - lo) * scale;
	};
	if (q.paint.pattern == PatternType::VerticalGradient && (q.chain >= 0 || q.flow) && q.group != QuadGroup::Piece)
		for (size_t i = 0; i < 4; ++i)
			v[i] = 0.05f + q.t[i] * 15.8f;
	else if (q.paint.pattern == PatternType::VerticalGradient) {
		const float lo = std::ranges::min(v), extent = std::max(std::ranges::max(v) - lo, 1e-4f);
		for (float &f : v)
			f = 0.05f + (f - lo) / extent * 15.8f;
	} else
		fit(v, true);
	fit(u, true);
	for (size_t i = 0; i < 4; ++i)
		b.uv[i * 2] = (float(tile.x) + u[i] * kTexels) * inv, b.uv[i * 2 + 1] = (float(tile.y) + v[i] * kTexels) * invV;
	return b;
}

/// Face de skin sans aucun texel opaque : la seconde couche est souvent vide.
bool AvatarModel::Transparent(const Quad &q) const {
	const auto [u0, u1] = std::minmax({q.uv[0], q.uv[2], q.uv[4], q.uv[6]});
	const auto [v0, v1] = std::minmax({q.uv[1], q.uv[3], q.uv[5], q.uv[7]});
	for (int y = int(v0); y < int(std::ceil(v1)); ++y)
		for (int x = int(u0); x < int(std::ceil(u1)); ++x)
			if (m_atlas[(size_t(y) * kAtlas + size_t(x)) * 4 + 3] >= 128)
				return false;
	return true;
}

void AvatarModel::Bake(const Geometry &g, BakedMesh &out, int maxDetail) {
	std::vector<BakedQuad> glass;
	out.bones = g.bones;
	out.chains = g.chains;
	out.points = g.points;
	out.corners = g.corners;
	out.collide.assign(g.points.size(), 0);
	for (size_t i = 0; i < g.points.size(); ++i) {
		const SkinnedPoint &p = g.points[i];
		if (!p.collide)
			continue;
		const FVector3 rest = p.at + m_rig.Pivot(p.bone < 6 ? AvatarPart(p.bone) : AvatarPart::Body);
		for (uint8_t b = 0; b < 7; ++b) { // un membre déjà traversé au repos (articulation) ne repousse rien
			FVector3 at;
			if (b != p.bone && b != p.other && !m_limbs[b].Empty() && m_limbs[b].Inside(rest - m_rig.Pivot(b < 6 ? AvatarPart(b) : AvatarPart::Body), at) > 1.02f)
				out.collide[i] |= uint8_t(1u << b);
		}
	}
	out.quads.reserve(g.quads.size());
	for (const Quad &q : g.quads) {
		if (q.face || q.detail > maxDetail)
			continue;
		const FVector3 n = NormalOf(q.p);
		if (n.LengthSq() < 0.5f || (q.skinUv && Transparent(q)))
			continue;
		const bool mini = q.group == QuadGroup::Custom && q.paint.pattern == PatternType::None;
		const BakedQuad b = BakeQuad(q, q.skinUv ? Tile{} : TileFor(q.paint, DirtOf(q, n), mini), n);
		(b.code == SurfaceCode::Glass ? glass : out.quads).push_back(b);
	}
	out.glass = out.quads.size();
	out.quads.insert(out.quads.end(), glass.begin(), glass.end());
	for (const BakedQuad &q : out.quads)
		out.triangles += q.triangle ? 1 : 2;
}

void AvatarModel::PaintCanvas(const Geometry &g) {
	const Quad *first = nullptr;
	float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
	for (const Quad &q : g.quads)
		if (q.canvas && (!first || q.paint == first->paint)) {
			first = first ? first : &q;
			for (const FVector3 &p : q.p)
				x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
		}
	if (!first || x1 - x0 < 1e-3f || y1 - y0 < 1e-3f)
		return;
	m_canvas = {true, first->skinUv, first->paint, x0, y1, x1 - x0, y1 - y0};
	const Tile tile = m_canvas.skin ? Tile{} : TileFor(first->paint, DirtOf(*first, NormalOf(first->p)), false);
	const auto r = voxel::AvatarPartBox(AvatarPart::Head).uv[5];
	const bool ramp = first->paint.pattern == PatternType::VerticalGradient, screen = m_look.face.headShape == HeadShape::Crt;
	constexpr int kSide = Canvas::kSide, kCorner = kAtlas - kSide, kDot = 5; // un écran affiche de gros pixels
	const float texel = std::max(m_canvas.width, m_canvas.height) / float(kSide);
	const auto wrap = [](float v) { return int((v - std::floor(v / 16.f) * 16.f) * float(kTile) / 16.f) & (kTile - 1); };
	for (int row = 0; row < kSide; ++row)
		for (int col = 0; col < kSide; ++col) {
			const int c = screen ? col / kDot * kDot + kDot / 2 : col, l = screen ? row / kDot * kDot + kDot / 2 : row;
			const float u = (float(c) + 0.5f) / float(kSide), v = (float(l) + 0.5f) / float(kSide);
			// Le skin s'étire sur toute la face ; les autres matières gardent la taille de leurs motifs.
			const float x = m_canvas.skin ? (u * 2.f - 1.f) * m_rig.headW : m_canvas.left + u * m_canvas.width, y = m_canvas.skin ? (1.f - v) * m_rig.headH : m_canvas.top - v * m_canvas.height;
			const int tx = m_canvas.skin ? int(r[0] + (r[2] - r[0]) * u - (r[2] < r[0] ? 1e-3f : 0.f)) : tile.x + wrap(x / kPixelSize);
			const int ty = m_canvas.skin ? int(r[1] + (r[3] - r[1]) * v - (r[3] < r[1] ? 1e-3f : 0.f)) : tile.y + (ramp ? std::min(int(v * float(kTile)), kTile - 1) : wrap(-y / kPixelSize));
			const uint8_t *from = &m_atlas[(size_t(ty) * kAtlas + size_t(tx)) * 4];
			const sdl3::Color out = PaintMarks(m_look.face, m_rig, x, y, screen ? texel * float(kDot) : texel, {from[0], from[1], from[2], 255});
			uint8_t *to = &m_atlas[(size_t(kCorner + row) * kAtlas + size_t(kCorner + col)) * 4];
			to[0] = out.r, to[1] = out.g, to[2] = out.b, to[3] = from[3];
		}
}

// ── Images et membres ────────────────────────────────────────────────────────

const AvatarModel::Region *AvatarModel::RegionOf(int16_t image, const sdl3::Color &c) const {
	const uint32_t tint = uint32_t(c.r) | uint32_t(c.g) << 8 | uint32_t(c.b) << 16;
	for (const Region &r : m_regions)
		if (r.image == image && r.tint == tint)
			return &r;
	return nullptr;
}

/// Range chaque couple image et teinte sous les couleurs ; trop d'images : elles perdent en finesse.
void AvatarModel::PackImages() {
	for (const MeshPiece &p : m_look.pieces) {
		if (!p.visible)
			continue;
		for (const PieceMaterial &m : p.materials) {
			const auto it = std::ranges::find(m_look.images, m.image, &PieceImage::name);
			if (m.image.empty() || it == m_look.images.end() || !it->Valid())
				continue;
			const sdl3::Color c = m.role.empty() ? m.color : PaletteAt(m_look, m.role).color;
			const int16_t image = int16_t(it - m_look.images.begin());
			if (!RegionOf(image, c))
				m_regions.push_back({image, uint32_t(c.r) | uint32_t(c.g) << 8 | uint32_t(c.b) << 16, 0, 0, it->width, it->height});
		}
	}
	if (m_regions.empty())
		return;
	std::ranges::stable_sort(m_regions, std::ranges::greater{}, &Region::h);
	for (int shrink = 0; shrink < 8; ++shrink) {
		int x = 0, y = kAtlas, row = 0;
		for (Region &r : m_regions) { // étagères
			r.w = std::max(1, m_look.images[size_t(r.image)].width >> shrink), r.h = std::max(1, m_look.images[size_t(r.image)].height >> shrink);
			if (x + r.w > kAtlas)
				x = 0, y += row, row = 0;
			r.x = x, r.y = y;
			x += r.w, row = std::max(row, r.h);
		}
		if (y + row <= kAtlas * 2)
			break;
	}
	m_height = kAtlas * 2;
	m_atlas.resize(size_t(kAtlas) * size_t(m_height) * 4, 0);
	for (const Region &r : m_regions) {
		const PieceImage &i = m_look.images[size_t(r.image)];
		for (int y = 0; y < r.h; ++y)
			for (int x = 0; x < r.w; ++x) {
				const uint8_t *from = &(*i.pixels)[(size_t(y * i.height / r.h) * size_t(i.width) + size_t(x * i.width / r.w)) * 4];
				uint8_t *to = &m_atlas[(size_t(r.y + y) * kAtlas + size_t(r.x + x)) * 4];
				for (int k = 0; k < 3; ++k)
					to[k] = uint8_t(uint32_t(from[k]) * (r.tint >> (8 * k) & 255u) / 255u);
				to[3] = from[3];
			}
	}
}

float LimbProfile::Inside(const FVector3 &p, FVector3 &out) const noexcept {
	if (Empty() || p.y < low || p.y > high)
		return 2.f;
	const float at = (p.y - low) / (high - low) * float(kSlices - 1);
	const size_t i = std::min(size_t(at), kSlices - 2);
	const float t = at - float(i);
	const Slice &a = slices[i], &b = slices[i + 1];
	const auto mix = [t](float x, float y) { return x + (y - x) * t; };
	const float cx = mix(a.cx, b.cx), cz = mix(a.cz, b.cz), hx = std::max(mix(a.hx, b.hx), 1e-3f), hz = std::max(mix(a.hz, b.hz), 1e-3f);
	const float dx = p.x - cx, dz = p.z - cz, k = std::hypot(dx / hx, dz / hz);
	out = k > 0.02f ? FVector3{cx + dx / k, p.y, cz + dz / k} : FVector3{cx, p.y, cz - hz};
	return k;
}

std::array<LimbProfile, 7> MakeLimbProfiles(const BodyShape &body) {
	std::array<LimbProfile, 7> out;
	for (uint8_t b = 0; b < 7; ++b) {
		const physics::Surface &skin = body.Limb(b);
		if (skin.Empty())
			continue;
		LimbProfile &l = out[b];
		const FVector3 pivot = body.Pivot(b);
		l.low = skin.Bounds().min.y - pivot.y, l.high = skin.Bounds().max.y - pivot.y;
		if (l.Empty())
			continue;
		std::array<std::array<float, 4>, LimbProfile::kSlices> box;
		box.fill({1e9f, -1e9f, 1e9f, -1e9f});
		const auto indices = skin.Indices();
		const auto vertices = skin.Vertices();
		const float unit = float(LimbProfile::kSlices - 1) / (l.high - l.low);
		for (size_t t = 0; t < indices.size(); t += 3) // là où chaque arête coupe chaque hauteur
			for (size_t e = 0; e < 3; ++e) {
				FVector3 p = vertices[indices[t + e]] - pivot, q = vertices[indices[t + (e + 1) % 3]] - pivot;
				if (p.y > q.y)
					std::swap(p, q);
				const float from = (p.y - l.low) * unit, to = (q.y - l.low) * unit;
				for (int s = std::max(0, int(std::ceil(from - 1e-3f))); s <= std::min(int(LimbProfile::kSlices) - 1, int(std::floor(to + 1e-3f))); ++s) {
					const FVector3 c = p + (q - p) * (to - from > 1e-4f ? std::clamp((float(s) - from) / (to - from), 0.f, 1.f) : 0.f);
					auto &x = box[size_t(s)];
					x = {std::min(x[0], c.x), std::max(x[1], c.x), std::min(x[2], c.z), std::max(x[3], c.z)};
				}
			}
		for (size_t s = 0; s < box.size(); ++s)
			if (box[s][1] >= box[s][0])
				l.slices[s] = {(box[s][0] + box[s][1]) * 0.5f, (box[s][2] + box[s][3]) * 0.5f, (box[s][1] - box[s][0]) * 0.5f, (box[s][3] - box[s][2]) * 0.5f};
	}
	return out;
}

/// Lumière ambiante reçue par chaque coin, d'après une grille grossière du corps au repos.
void AvatarModel::Occlude(BakedMesh &mesh) const {
	std::vector<BoneMatrix> bones;
	PoseBones(m_rig, mesh.bones, {}, bones);
	FVector3 mn(1e9f), mx(-1e9f);
	std::vector<std::array<FVector3, 4>> at(mesh.glass);
	for (size_t i = 0; i < mesh.glass; ++i)
		for (size_t k = 0; k < 4; ++k) {
			const FVector3 p = at[i][k] = bones[mesh.quads[i].bone].Point(mesh.quads[i].p[k]);
			mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
			mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
		}
	if (!(mx.x >= mn.x))
		return;
	const FVector3 span = mx - mn;
	const float cell = std::max(0.036f * m_rig.gs, std::max({span.x, span.y, span.z}) / 90.f), inv = 1.f / cell;
	mn = mn - FVector3(cell * 0.5f);
	const int nx = int(span.x * inv) + 2, ny = int(span.y * inv) + 2, nz = int(span.z * inv) + 2;
	std::vector<uint8_t> full(size_t(nx) * size_t(ny) * size_t(nz), 0);
	const auto cellOf = [&](const FVector3 &p) -> int {
		const FVector3 c = (p - mn) * inv;
		if (c.x < 0.f || c.y < 0.f || c.z < 0.f || c.x >= float(nx) || c.y >= float(ny) || c.z >= float(nz))
			return -1;
		return (int(c.y) * nz + int(c.z)) * nx + int(c.x);
	};
	for (const auto &p : at) {
		const int nu = 1 + int(std::max((p[1] - p[0]).Length(), (p[2] - p[3]).Length()) * inv), nv = 1 + int(std::max((p[3] - p[0]).Length(), (p[2] - p[1]).Length()) * inv);
		for (int j = 0; j < nv; ++j)
			for (int i = 0; i < nu; ++i) {
				const float u = (float(i) + 0.5f) / float(nu), v = (float(j) + 0.5f) / float(nv);
				const FVector3 a = p[0] + (p[1] - p[0]) * u, b = p[3] + (p[2] - p[3]) * u;
				if (const int c = cellOf(a + (b - a) * v); c >= 0)
					full[size_t(c)] = 1;
			}
	}
	static const std::vector<FVector3> kDirections = [] {
		std::vector<FVector3> d;
		for (int i = 0; i < 18; ++i) { // spirale de Fibonacci
			const float y = 1.f - (float(i) + 0.5f) / 9.f, r = std::sqrt(1.f - y * y), a = float(i) * 2.3999632f;
			d.push_back({std::cos(a) * r, y, std::sin(a) * r});
		}
		return d;
	}();
	const float invScale = 1.f / std::max(m_rig.gs, 1e-3f);
	std::unordered_map<uint64_t, float> known; // un coin partagé n'est calculé qu'une fois
	known.reserve(mesh.glass);
	for (size_t i = 0; i < mesh.glass; ++i) {
		BakedQuad &q = mesh.quads[i];
		for (size_t k = 0; k < 4; ++k) {
			const FVector3 n = bones[q.bone].Dir(q.vn[k]) * invScale, p = at[i][k];
			const auto bits = [](float f, float unit) { return uint64_t(int64_t(f * unit + 2048.5f) & 0xFFF); };
			const uint64_t key = bits(p.x, 400.f) | bits(p.y, 400.f) << 12 | bits(p.z, 400.f) << 24 | (bits(n.x, 4.f) & 15) << 36 | (bits(n.y, 4.f) & 15) << 40 | (bits(n.z, 4.f) & 15) << 44;
			if (const auto it = known.find(key); it != known.end()) {
				q.ao[k] = it->second;
				continue;
			}
			float open = 0.f, total = 0.f;
			const FVector3 from = p + n * (cell * 1.7f);
			for (const FVector3 &d : kDirections) {
				const float w = n.Dot(d);
				if (w < 0.15f)
					continue;
				total += w;
				float block = 0.f;
				for (const float far : {1.f, 2.4f, 4.4f})
					if (const int c = cellOf(from + d * (cell * far)); c >= 0 && full[size_t(c)]) {
						block = 1.f - far * 0.16f;
						break;
					}
				open += w * (1.f - block);
			}
			q.ao[k] = known[key] = total > 0.f ? std::clamp(open / total, 0.f, 1.f) : 1.f;
		}
	}
}

void AvatarModel::FindLights(const Geometry &g) {
	std::array<AvatarLight, 256> sum{};
	for (const Quad &q : g.quads) {
		if (q.paint.mat != MaterialType::Emissive || q.face)
			continue;
		const float area = ((q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]).Length() + (q.p[2] - q.p[0]).Cross(q.p[3] - q.p[0]).Length()) * 0.5f;
		const float w = area * std::max(q.paint.emission, 0.3f);
		AvatarLight &l = sum[q.bone];
		l.bone = q.bone;
		l.at = l.at + (q.p[0] + q.p[2]) * (0.5f * w);
		l.color = l.color + FVector3{float(q.paint.color.r), float(q.paint.color.g), float(q.paint.color.b)} * (w / 255.f);
		l.strength += w;
	}
	for (AvatarLight &l : sum)
		if (l.strength > 0.03f) {
			l.at = l.at * (1.f / l.strength);
			l.color = (l.color - FVector3{1.f, 1.f, 1.f}) * (1.f / l.strength);
			l.strength = std::min(l.strength * 1.6f, 0.8f);
			m_lights.push_back(l);
		}
	std::ranges::sort(m_lights, std::ranges::greater{}, &AvatarLight::strength);
	if (const size_t most = size_t(BudgetLimits{}.maxEmitters); m_lights.size() > most)
		m_lights.resize(most);
}

/// Coupe les faces des jambes (ou des bras) à quelques hauteurs du pli : chaque bande suit ensuite la courbe du pli.
void AvatarModel::CutHinges(BakedMesh &mesh, int cuts, bool legs) const {
	const HingeJoint knee = legs ? m_rig.Knee() : m_rig.Elbow();
	if (knee.Empty() || cuts < 1)
		return;
	const uint8_t right = uint8_t(legs ? AvatarPart::LegRight : AvatarPart::ArmRight);
	const auto leg = [right](uint8_t bone) { return bone == right || bone == right + 1; };
	std::array<FVector3, voxel::kAvatarParts> pivot;
	for (size_t i = 0; i < pivot.size(); ++i)
		pivot[i] = m_rig.Pivot(AvatarPart(i));
	const float hip = pivot[right].y;
	std::vector<float> planes; // de haut en bas, repère du corps
	for (int i = 0; i < cuts; ++i)
		planes.push_back(hip + knee.y + knee.half * (cuts == 1 ? 0.f : 1.f - 2.f * float(i) / float(cuts - 1)));
	const auto rest = [&](const SkinnedPoint &s) { return s.at + pivot[s.bone]; };

	struct Corner {
		FVector3 p, out, n;
		float ao = 1.f, u = 0.f, v = 0.f, t = 0.f, y = 0.f;
		uint32_t point = 0;
	};
	std::unordered_map<uint64_t, uint32_t> known; // une arête commune donne un seul sommet ajusté
	const auto between = [&](uint32_t a, uint32_t b, float t, size_t plane) -> uint32_t {
		if (a > b)
			std::swap(a, b), t = 1.f - t;
		const auto [it, fresh] = known.try_emplace(uint64_t(a) << 34 | uint64_t(b) << 4 | plane, uint32_t(mesh.points.size()));
		if (!fresh)
			return it->second;
		const SkinnedPoint from = mesh.points[a], to = mesh.points[b];
		std::array<float, voxel::kAvatarParts> weight{};
		weight[from.bone] += (1.f - t) * (1.f - from.mix), weight[from.mix > 0.f ? from.other : from.bone] += (1.f - t) * from.mix;
		weight[to.bone] += t * (1.f - to.mix), weight[to.mix > 0.f ? to.other : to.bone] += t * to.mix;
		const size_t first = size_t(std::ranges::max_element(weight) - weight.begin());
		const float main = std::exchange(weight[first], 0.f);
		const size_t second = size_t(std::ranges::max_element(weight) - weight.begin());
		const FVector3 at = rest(from) + (rest(to) - rest(from)) * t;
		SkinnedPoint s;
		s.bone = uint8_t(first), s.other = uint8_t(second), s.mix = weight[second] / std::max(main + weight[second], 1e-6f);
		s.at = at - pivot[first], s.atOther = at - pivot[second];
		s.collide = from.collide && to.collide;
		mesh.points.push_back(s);
		mesh.collide.push_back(uint8_t(mesh.collide[a] & mesh.collide[b]));
		return it->second;
	};

	std::vector<BakedQuad> quads;
	quads.reserve(mesh.quads.size() * 5 / 4);
	size_t glass = 0;
	std::vector<Corner> shape, above, below;
	const auto emit = [&](const BakedQuad &q, const std::vector<Corner> &c) {
		for (size_t i = 1; i + 1 < c.size(); i += 2) { // éventail de quadrilatères, un triangle s'il reste un coin
			const bool triangle = i + 2 >= c.size();
			const std::array<const Corner *, 4> k{&c[0], &c[i], &c[i + 1], &c[triangle ? i + 1 : i + 2]};
			if ((k[1]->p - k[0]->p).Cross(k[2]->p - k[0]->p).LengthSq() + (k[2]->p - k[0]->p).Cross(k[3]->p - k[0]->p).LengthSq() < 1e-14f)
				continue;
			BakedQuad piece = q;
			piece.triangle = triangle;
			for (size_t j = 0; j < 4; ++j)
				piece.p[j] = k[j]->p, piece.out[j] = k[j]->out, piece.vn[j] = k[j]->n, piece.ao[j] = k[j]->ao, piece.t[j] = k[j]->t, piece.uv[j * 2] = k[j]->u, piece.uv[j * 2 + 1] = k[j]->v;
			if (q.skin >= 0) {
				piece.skin = int32_t(mesh.corners.size());
				for (const Corner *j : k)
					mesh.corners.push_back(j->point);
			}
			quads.push_back(piece);
		}
	};
	for (size_t i = 0; i < mesh.quads.size(); ++i) {
		if (i == mesh.glass)
			glass = quads.size();
		const BakedQuad &q = mesh.quads[i];
		const size_t sides = q.triangle ? 3 : 4;
		bool moves = q.skin < 0 && leg(q.bone), known6 = true;
		for (size_t k = 0; q.skin >= 0 && k < sides; ++k) {
			const SkinnedPoint &s = mesh.points[mesh.corners[size_t(q.skin) + k]];
			moves = moves || leg(s.bone) || (s.mix > 0.f && leg(s.other));
			known6 = known6 && s.bone < voxel::kAvatarParts && s.other < voxel::kAvatarParts;
		}
		if (!moves || !known6) {
			quads.push_back(q);
			continue;
		}
		shape.clear();
		for (size_t k = 0; k < sides; ++k) {
			Corner c{q.p[k], q.out[k], q.vn[k], q.ao[k], q.uv[k * 2], q.uv[k * 2 + 1], q.t[k], 0.f, 0};
			if (q.skin >= 0)
				c.point = mesh.corners[size_t(q.skin) + k], c.y = rest(mesh.points[c.point]).y;
			else
				c.y = c.p.y + hip;
			shape.push_back(c);
		}
		bool cut = false;
		for (size_t p = 0; p < planes.size(); ++p) {
			constexpr float kNear = 2e-4f;
			const auto [lo, hi] = std::ranges::minmax(shape, {}, &Corner::y);
			if (lo.y > planes[p] - kNear || hi.y < planes[p] + kNear)
				continue;
			above.clear(), below.clear();
			for (size_t k = 0; k < shape.size(); ++k) {
				const Corner &a = shape[k], &b = shape[(k + 1) % shape.size()];
				const float da = a.y - planes[p], db = b.y - planes[p];
				if (da > -kNear)
					above.push_back(a);
				if (da < kNear)
					below.push_back(a);
				if (!((da >= kNear && db <= -kNear) || (da <= -kNear && db >= kNear)))
					continue;
				const float t = da / (da - db);
				Corner c;
				c.p = a.p + (b.p - a.p) * t, c.out = a.out + (b.out - a.out) * t;
				c.n = (a.n + (b.n - a.n) * t).Normalized();
				const auto mix = [t](float x, float y) { return x + (y - x) * t; };
				c.ao = mix(a.ao, b.ao), c.u = mix(a.u, b.u), c.v = mix(a.v, b.v), c.t = mix(a.t, b.t), c.y = planes[p];
				if (q.skin >= 0)
					c.point = between(a.point, b.point, t, p);
				above.push_back(c), below.push_back(c);
			}
			cut = true;
			emit(q, above);
			std::swap(shape, below);
		}
		if (cut)
			emit(q, shape);
		else
			quads.push_back(q);
	}
	mesh.glass = mesh.glass >= mesh.quads.size() ? quads.size() : glass;
	mesh.quads = std::move(quads);
	mesh.triangles = 0;
	for (const BakedQuad &q : mesh.quads)
		mesh.triangles += q.triangle ? 1 : 2;
}

namespace {

/// De loin, les coins voisins d'un même os se confondent et les faces devenues plates disparaissent. Les pièces
/// modelées l'ont déjà fait (`EmitPiece`) ; les voxels peints ont leur propre pas.
void MergeNearby(Geometry &g, int lod) {
	std::unordered_map<uint64_t, FVector3> kept;
	std::erase_if(g.quads, [&](Quad &q) {
		if (q.group == QuadGroup::Custom || q.group == QuadGroup::Piece || q.skin >= 0 || q.skinUv)
			return false;
		const float cell = q.group == QuadGroup::Face || q.group == QuadGroup::Body ? (lod == 1 ? 0.f : 0.04f) : lod == 1 ? 0.018f : 0.075f;
		if (cell == 0.f)
			return false;
		const auto place = [&](const FVector3 &p) {
			const auto c = [&](float f) { return uint64_t(int64_t(std::floor(f / cell)) + 2048) & 0xFFF; };
			return c(p.x) | c(p.y) << 12 | c(p.z) << 24 | uint64_t(q.bone) << 36 | uint64_t(q.group) << 44;
		};
		std::array<uint64_t, 4> at{};
		for (size_t i = 0; i < 4; ++i) {
			at[i] = place(q.p[i]);
			q.p[i] = kept.try_emplace(at[i], q.p[i]).first->second;
		}
		// Un côté réduit à un point laisse un triangle : le coin en double passe en dernier.
		for (size_t i = 0; i < 3 && at[2] != at[3]; ++i)
			if (at[i] == at[(i + 1) % 4] || (i == 0 && at[3] == at[0])) {
				const size_t turn = i == 0 && at[3] == at[0] ? 1 : (i + 2) % 4;
				const Quad from = q;
				const auto was = at;
				for (size_t k = 0; k < 4; ++k) {
					const size_t o = (k + turn) % 4;
					at[k] = was[o], q.p[k] = from.p[o], q.t[k] = from.t[o], q.n[k] = from.n[o];
					q.uv[k * 2] = from.uv[o * 2], q.uv[k * 2 + 1] = from.uv[o * 2 + 1];
				}
				break;
			}
		return at[0] == at[1] || at[1] == at[2] || at[0] == at[2] || (at[2] != at[3] && (at[3] == at[0] || at[1] == at[3]));
	});
}

} // namespace

AvatarModel::AvatarModel(const Appearance &appearance, std::span<const uint8_t> skin, uint64_t hash, const ModelScope &scope)
	: m_look(appearance), m_rig(MakeRigGeom(appearance)), m_hash(hash), m_built(std::clamp(scope.lods, 1, kLods)), m_faceless(!scope.Whole()), m_atlas(size_t(kAtlas) * kAtlas * 4, 0) {
	if (skin.size() < 64 * 64 * 4)
		m_look.wearSkin = false; // image illisible : le corps modulaire
	if (m_look.wearSkin)
		for (size_t y = 0; y < 64; ++y)
			std::memcpy(&m_atlas[y * kAtlas * 4], &skin[y * 64 * 4], 64 * 4);
	if (std::ranges::any_of(m_look.pieces, &MeshPiece::visible)) {
		const BodyShape body(m_look);
		m_placed = PlacePieces(m_look, body);
		m_limbs = MakeLimbProfiles(body);
		PackImages();
	}
	int largest = 0;
	for (const CustomVoxelLayer &l : m_look.customLayers)
		largest = std::max({largest, l.grid.sx, l.grid.sy, l.grid.sz});
	for (int lod = 0; lod < m_built; ++lod) {
		GeometryOptions o;
		o.hideBody = scope.hideBody;
		o.onlyPart = scope.onlyPart;
		o.onlySocket = scope.onlySocket;
		o.onlyPiece = scope.onlyPiece;
		o.placed = &m_placed;
		o.voxelStep = largest >= 8 << lod ? 1 << lod : 1;
		o.lod = lod;
		Geometry g = BuildGeometry(m_look, o);
		if (m_rig.soft)
			DrapeLayers(g, m_rig);
		if (lod == 0)
			PaintCanvas(g);
		if (lod > 0)
			MergeNearby(g, lod);
		Bake(g, m_lods[size_t(lod)], lod == 2 ? 0 : 1);
		if (m_rig.soft)
			Occlude(m_lods[size_t(lod)]);
		if (lod == 0)
			FindLights(g);
	}
	// Toutes les couleurs que le visage peut prendre entrent dans l'atlas une fois pour toutes.
	const auto registerFace = [&](const ExpressionState &e, int lod) {
		GeometryOptions o;
		o.lod = lod;
		o.faceOnly = true;
		o.expression = e;
		for (const Quad &q : BuildGeometry(m_look, o).quads)
			(void)TileFor(q.paint, kClean, false);
	};
	for (uint8_t e = 0; !m_faceless && e < uint8_t(Expression::Count); ++e)
		for (const float blink : {0.f, 1.f})
			registerFace({.expression = Expression(e), .blink = blink}, 1);
	for (uint8_t m = 1; !m_faceless && m < uint8_t(MicroExpression::Count); ++m)
		registerFace({.micro = MicroExpression(m)}, 1);
	if (!m_faceless) // détails que les niveaux inférieurs n'ont pas
		registerFace({}, 0);
	// Directions du contour : moyenne des normales des faces qui partagent un coin.
	if (m_look.fx.outline) {
		BakedMesh &mesh = m_lods[0];
		const auto key = [](uint8_t bone, const FVector3 &p) {
			const auto q = [](float f) { return uint64_t(int64_t(std::lround(f * 500.f)) & 0x3FFFF); };
			return q(p.x) | q(p.y) << 18 | q(p.z) << 36 | uint64_t(bone) << 54;
		};
		std::unordered_map<uint64_t, FVector3> sum;
		for (const BakedQuad &q : mesh.quads)
			for (const FVector3 &p : q.p) {
				FVector3 &s = sum[key(q.bone, p)];
				if (s.Dot(q.n) < s.Length() * 0.98f || s.LengthSq() == 0.f)
					s = s + q.n;
			}
		for (BakedQuad &q : mesh.quads)
			for (size_t i = 0; i < 4; ++i) {
				if (q.vn[i].Dot(q.n) < 0.9999f) { // surface lisse : sa normale suffit
					q.out[i] = q.vn[i];
					continue;
				}
				const FVector3 s = sum[key(q.bone, q.p[i])];
				const float len = s.Length();
				q.out[i] = len > 1e-4f ? s * (std::min(1.7f, len) / len) : q.n;
			}
	}
	for (int lod = 0; lod < m_built; ++lod)
		for (const bool legs : {false, true})
			CutHinges(m_lods[size_t(lod)], lod == 0 ? 5 : lod == 1 ? 3 : 1, legs);
}

std::vector<BakedQuad> AvatarModel::Face(const ExpressionState &expression) const {
	if (m_faceless)
		return {};
	GeometryOptions o;
	o.faceOnly = true;
	o.expression = expression;
	const Geometry g = BuildGeometry(m_look, o);
	std::vector<BakedQuad> out, glass;
	out.reserve(g.quads.size());
	for (const Quad &q : g.quads) {
		const FVector3 n = NormalOf(q.p);
		const Tile *tile = FindTile(q.paint, kClean);
		if (tile && n.LengthSq() > 0.5f)
			(q.paint.mat == MaterialType::Glass ? glass : out).push_back(BakeQuad(q, *tile, n));
	}
	out.insert(out.end(), glass.begin(), glass.end());
	return out;
}

std::shared_ptr<const AvatarModel> AvatarCache::Acquire(const Appearance &appearance, std::span<const uint8_t> skin) {
	const uint64_t hash = AppearanceHash(appearance);
	if (auto known = m_models[hash].lock())
		return known;
	std::erase_if(m_models, [](const auto &e) { return e.second.expired(); });
	auto model = std::make_shared<const AvatarModel>(appearance, skin, hash);
	m_models[hash] = model;
	return model;
}
std::shared_ptr<const AvatarModel> AvatarCache::Request(uint64_t hash, const std::shared_ptr<const Appearance> &appearance,
														const std::function<std::vector<uint8_t>()> &skin) {
	if (const auto it = m_models.find(hash); it != m_models.end())
		if (auto known = it->second.lock())
			return known;
	if (const auto it = m_baking.find(hash); it != m_baking.end()) {
		if (!it->second->done.load(std::memory_order_acquire))
			return nullptr;
		auto model = std::move(it->second->model);
		m_baking.erase(it);
		std::erase_if(m_models, [](const auto &e) { return e.second.expired(); });
		m_models[hash] = model;
		return model;
	}
	if (m_baking.size() > 16) // apparences abandonnées avant d'avoir servi
		std::erase_if(m_baking, [](const auto &e) { return e.second->done.load(std::memory_order_acquire); });
	auto job = std::make_shared<Baking>();
	m_baking[hash] = job;
	jobs::ThreadPool::Global().Submit([job, appearance, hash, pixels = skin()] {
		job->model = std::make_shared<const AvatarModel>(*appearance, pixels, hash);
		job->done.store(true, std::memory_order_release);
	});
	return nullptr;
}
size_t AvatarCache::Alive() const {
	return size_t(std::ranges::count_if(m_models, [](const auto &e) { return !e.second.expired(); }));
}

float StyleTint(const SurfaceFx &fx) noexcept { return 2.f + (fx.celShading ? 1.f : 0.f) + (fx.dithering ? 2.f : 0.f); }

// ── Personnage animé ─────────────────────────────────────────────────────────

void AvatarInstance::SetModel(std::shared_ptr<const AvatarModel> model) {
	if (model == m_model)
		return;
	m_model = std::move(model);
	m_faceKey = ~0ull;
	m_face.clear();
	m_reset = true;
}

FVector3 AvatarInstance::At(size_t bone, const FVector3 &p, FVector3 *normal) const noexcept {
	const BoneMatrix &m = m_bones[bone];
	const size_t limb = bone - kFirstHinge;
	const FVector3 at = limb < kHinges && m_bend[limb] > 0.f ? m_hinges[limb].Bend(p, m_bend[limb], normal) : p;
	if (normal)
		*normal = m.Dir(*normal);
	return m.Point(at);
}

BoneMatrix AvatarInstance::Tip(size_t bone) const noexcept {
	BoneMatrix m = m_bones[bone];
	const size_t limb = bone - kFirstHinge;
	if (limb >= kHinges || m_bend[limb] <= 0.f)
		return m;
	const HingeJoint &h = m_hinges[limb];
	const FVector3 low{0.f, h.y - h.half, 0.f};
	FVector3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
	const FVector3 at = h.Bend(low, m_bend[limb]);
	for (FVector3 *axis : {&x, &y, &z})
		(void)h.Bend(low, m_bend[limb], axis);
	const FVector3 origin = m.Point(at - y * low.y);
	return {m.Dir(x), m.Dir(y), m.Dir(z), origin};
}

void AvatarInstance::Simulate(const AvatarFrame &f, const BakedMesh &mesh) {
	m_chains.resize(mesh.chains.size());
	if (mesh.chains.empty())
		return;
	const float cy = std::cos(f.yaw), sy = std::sin(f.yaw);
	const auto toWorld = [&](const FVector3 &p) { return FVector3{p.x * cy - p.z * sy, p.y, p.x * sy + p.z * cy} + f.origin; };
	const auto toBody = [&](const FVector3 &w) {
		const FVector3 p = w - f.origin;
		return FVector3{p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
	};
	const float dt = std::clamp(f.dt, 0.f, 0.066f);
	const FVector3 moved = f.origin - m_lastOrigin;
	const bool reset = m_reset || moved.LengthSq() > 9.f || !f.simulate;
	const FVector3 velocity = reset || dt < 1e-4f ? FVector3{} : moved * (1.f / dt);
	m_lastOrigin = f.origin;
	m_reset = !f.simulate;
	const int steps = std::clamp(int(std::lround(dt * 60.f)), dt > 0.f ? 1 : 0, 4);
	const RigGeom &rg = m_model->Rig();
	const BoneMatrix &torso = m_bones[size_t(AvatarPart::Body)];
	const float inv2 = 1.f / std::max(rg.gs * rg.gs, 1e-4f);
	// Jambe la plus en arrière : une cape ne la traverse pas.
	float kick = 0.f;
	if (f.pose && rg.HumanLegs())
		for (size_t leg = 0; leg < 2; ++leg) { // recul de la cuisse, ou de toute la jambe quand le tibia part en arrière
			const float thigh = f.pose->rotation[size_t(AvatarPart::LegRight) + leg].x, back = -std::sin(thigh);
			kick = std::max({kick, back, (back - std::sin(thigh - m_bend[2 + leg])) * 0.5f});
		}
	for (size_t c = 0; c < mesh.chains.size(); ++c) {
		const Chain &ch = mesh.chains[c];
		ChainState &st = m_chains[c];
		const size_t n = std::min<size_t>(ch.nodes, Chain::kMaxNodes);
		std::array<FVector3, Chain::kMaxNodes> rest{}, target{};
		for (size_t i = 0; i < n; ++i) {
			rest[i] = At(ch.bone, ch.rest[i]);
			const float t = float(i) / float(n - 1);
			const float amp = (ch.wave > 0.f ? ch.wave * t : 0.014f * (1.f - ch.stiffness) * t) * rg.gs;
			const float s = std::sin(f.time * ch.waveSpeed - t * 4.2f + ch.phase) * amp;
			target[i] = rest[i] + (ch.wave > 0.f && ch.vertical ? FVector3{0, s, 0} : ch.wave > 0.f ? FVector3{s, 0, 0} : FVector3{s * 0.4f, 0, s});
		}
		if (reset) {
			for (size_t i = 0; i < n; ++i)
				st.pos[i] = st.prev[i] = toWorld(f.simulate ? target[i] : rest[i]);
		}
		const float keep = 0.80f + 0.17f * std::clamp(ch.damping, 0.f, 1.f), pull = 0.02f + 0.20f * ch.stiffness * ch.stiffness;
		const float drag = 0.0105f * (1.15f - ch.stiffness) * (ch.grounded ? 0.3f : 1.f);
		for (int step = 0; step < steps; ++step) {
			st.pos[0] = st.prev[0] = toWorld(target[0]);
			for (size_t i = 1; i < n; ++i) {
				const float t = float(i) / float(n - 1);
				const FVector3 v = (st.pos[i] - st.prev[i]) * keep;
				st.prev[i] = st.pos[i];
				st.pos[i] = st.pos[i] + v + (toWorld(target[i]) - st.pos[i]) * pull - velocity * (drag * t);
			}
			for (int pass = 0; pass < 2; ++pass)
				for (size_t i = 1; i < n; ++i) {
					const FVector3 d = st.pos[i] - st.pos[i - 1];
					const float len = d.Length(), want = (rest[i] - rest[i - 1]).Length();
					if (len > 1e-5f)
						st.pos[i] = st.pos[i - 1] + d * (want / len);
				}
			if (ch.grounded || ch.keepOut)
				for (size_t i = 1; i < n; ++i) {
					FVector3 b = toBody(st.pos[i]);
					if (ch.grounded)
						b.y = rest[i].y;
					if (ch.keepOut && !ch.grounded && ch.bone <= uint8_t(AvatarPart::Body)) {
						const FVector3 d = b - torso.t;
						const float z = d.Dot(torso.z) * inv2, y = d.Dot(torso.y) * inv2;
						const float room = rg.TorsoDepth() + 0.03f + (y < 0.f && ch.keepOut > 0 ? kick * -y : 0.f);
						if (y < rg.bodyTop && z * float(ch.keepOut) < room)
							b = b + torso.z * ((room - z * float(ch.keepOut)) * float(ch.keepOut));
					}
					st.pos[i] = toWorld(b);
				}
		}
		for (size_t i = 0; i < n; ++i)
			st.offset[i] = f.simulate ? toBody(st.pos[i]) - rest[i] : FVector3{};
	}
}

/// Place les sommets ajustés : os, chaîne souple, puis hors des membres en mouvement.
void AvatarInstance::Skin(const BakedMesh &mesh, bool collide) {
	m_points.resize(mesh.points.size());
	const float gs = m_model->Rig().gs, inv2 = 1.f / std::max(gs * gs, 1e-4f);
	for (size_t i = 0; i < mesh.points.size(); ++i) {
		const SkinnedPoint &s = mesh.points[i];
		FVector3 p = At(s.bone, s.at);
		if (s.mix > 0.f)
			p = p + (At(s.other, s.atOther) - p) * s.mix;
		m_points[i] = p;
	}
	std::vector<uint8_t> done;
	for (const BakedQuad &q : mesh.quads) {
		if (q.skin < 0 || q.chain < 0 || size_t(q.chain) >= m_chains.size())
			continue;
		if (done.empty())
			done.assign(m_points.size(), 0);
		const ChainState &st = m_chains[size_t(q.chain)];
		const float last = float(m_model->Mesh(0).chains[size_t(q.chain)].nodes - 1);
		for (size_t k = 0; k < 4; ++k) {
			const uint32_t v = mesh.corners[size_t(q.skin) + k];
			if (std::exchange(done[v], uint8_t(1)))
				continue;
			const float at = std::clamp(q.t[k], 0.f, 1.f) * last;
			const size_t n = std::min(size_t(at), size_t(last) - 1);
			m_points[v] = m_points[v] + (st.offset[n] + (st.offset[n + 1] - st.offset[n]) * (at - float(n))) * q.gain;
		}
	}
	if (!collide)
		return;
	const std::array<LimbProfile, 7> &limbs = m_model->Limbs();
	for (size_t i = 0; i < m_points.size(); ++i)
		for (uint8_t mask = mesh.collide[i], b = 0; mask; mask = uint8_t(mask >> 1), ++b) {
			if (!(mask & 1))
				continue;
			const BoneMatrix &m = m_bones[b];
			const FVector3 d = m_points[i] - m.t;
			FVector3 local{d.Dot(m.x) * inv2, d.Dot(m.y) * inv2, d.Dot(m.z) * inv2}, out;
			if (const size_t limb = size_t(b) - kFirstHinge; limb < kHinges && m_bend[limb] > 0.f)
				local = m_hinges[limb].Unbend(local, m_bend[limb]);
			if (limbs[b].Inside(local, out) < 1.f)
				m_points[i] = At(b, out);
		}
}

void AvatarInstance::Place(const BakedMesh &mesh, const BakedQuad &q, const std::array<FVector3, 4> &from, std::array<FVector3, 4> &w, std::array<FVector3, 4> &n) const {
	n = from;
	const float unit = 1.f / std::max(m_model->Rig().gs, 1e-3f);
	for (size_t i = 0; i < 4; ++i) {
		w[i] = At(q.bone, q.p[i], &n[i]);
		n[i] = n[i] * unit;
		if (q.skin >= 0)
			w[i] = m_points[mesh.corners[size_t(q.skin) + i]];
	}
	const bool linked = q.chain >= 0 && size_t(q.chain) < m_chains.size();
	if (linked && q.skin < 0) {
		const ChainState &st = m_chains[size_t(q.chain)];
		const float last = float(m_model->Mesh(0).chains[size_t(q.chain)].nodes - 1);
		for (size_t i = 0; i < 4; ++i) {
			const float at = std::clamp(q.t[i], 0.f, 1.f) * last;
			const size_t k = std::min(size_t(at), size_t(last) - 1);
			w[i] = w[i] + (st.offset[k] + (st.offset[k + 1] - st.offset[k]) * (at - float(k))) * q.gain;
		}
	}
	if (linked || q.skin >= 0) {
		if (const FVector3 bent = NormalOf(w); bent.LengthSq() > 0.5f) { // chaque coin tourne autant que la face
			FVector3 flat = q.n;
			(void)At(q.bone, (q.p[0] + q.p[1] + q.p[2] + q.p[3]) * 0.25f, &flat);
			const FVector3 turn = bent - flat * unit;
			for (FVector3 &x : n)
				x = (x + turn).Normalized();
		}
	}
}

void AvatarInstance::Emit(const BakedMesh &mesh, const BakedQuad &q, bool firstPerson, std::vector<voxel::ModelVertex> &out) const {
	if (firstPerson && !q.firstPerson)
		return;
	std::array<FVector3, 4> w, n;
	Place(mesh, q, q.vn, w, n);
	const auto push = [&](size_t i) {
		const FVector3 x = n[i] * PackSurface(q.code, q.ao[i]);
		out.push_back({w[i].x, w[i].y, w[i].z, x.x, x.y, x.z, q.uv[i * 2], q.uv[i * 2 + 1]});
	};
	push(0), push(1), push(2);
	if (!q.triangle)
		push(0), push(2), push(3);
}

AvatarRanges AvatarInstance::Build(const AvatarFrame &f, std::vector<voxel::ModelVertex> &out) {
	AvatarRanges r;
	r.opaqueFirst = r.glassFirst = uint32_t(out.size());
	if (!m_model)
		return r;
	const BakedMesh &mesh = m_model->Mesh(f.lod);
	for (size_t i = 0; i < kHinges; ++i) {
		m_hinges[i] = m_model->Rig().Hinge(kFirstHinge + i);
		m_bend[i] = f.pose && !m_hinges[i].Empty() ? BendOf(*f.pose, kFirstHinge + i) : 0.f;
	}
	PoseBones(m_model->Rig(), mesh.bones, {f.pose, f.walkPhase, f.time, f.deploy, f.flap}, m_bones);
	Simulate(f, m_model->Mesh(0));
	Skin(mesh, f.lod < 2 && f.simulate);
	// Le visage n'est recalculé que lorsque son état change.
	const bool ownFace = f.lod < 2 && !(f.firstPerson) && !(m_model->Look().wearSkin && m_model->Look().skinFace);
	if (ownFace) {
		ExpressionState e = f.expression;
		const int lx = int(std::lround(std::clamp(e.lookX, -1.f, 1.f) * 3.f)), ly = int(std::lround(std::clamp(e.lookY, -1.f, 1.f) * 2.f));
		const int blink = int(std::lround(std::clamp(e.blink, 0.f, 1.f) * 4.f)), pupil = int(std::lround(std::clamp(e.pupil, 0.5f, 1.5f) * 6.f));
		const uint64_t key = uint64_t(e.expression) | uint64_t(e.micro) << 8 | uint64_t(blink) << 16 | uint64_t(pupil) << 24 | uint64_t(lx + 8) << 32 | uint64_t(ly + 8) << 40;
		if (key != m_faceKey) {
			m_faceKey = key;
			e.lookX = float(lx) / 3.f, e.lookY = float(ly) / 2.f, e.blink = float(blink) / 4.f, e.pupil = float(pupil) / 6.f;
			m_face = m_model->Face(e);
		}
	}
	out.reserve(out.size() + size_t(mesh.triangles) * 3 + m_face.size() * 6);
	for (size_t i = 0; i < mesh.glass; ++i)
		Emit(mesh, mesh.quads[i], f.firstPerson, out);
	size_t faceGlass = 0;
	if (ownFace)
		for (; faceGlass < m_face.size() && m_face[faceGlass].code != SurfaceCode::Glass; ++faceGlass)
			Emit(mesh, m_face[faceGlass], false, out);
	if (f.lod == 0 && !f.firstPerson && m_model->Look().fx.outline) { // contour : coque retournée
		const float grow = 0.016f * m_model->Rig().gs;
		for (size_t i = 0; i < mesh.glass; ++i) {
			const BakedQuad &q = mesh.quads[i];
			std::array<FVector3, 4> w, away;
			Place(mesh, q, q.out, w, away);
			for (size_t k = 0; k < 4; ++k)
				w[k] = w[k] + away[k] * grow;
			const FVector3 n = NormalOf(w) * -PackSurface(SurfaceCode::Outline, 1.f);
			const auto push = [&](size_t k) { out.push_back({w[k].x, w[k].y, w[k].z, n.x, n.y, n.z, q.uv[k * 2], q.uv[k * 2 + 1]}); };
			push(0), push(2), push(1); // sens inverse : vue de l'intérieur
			if (!q.triangle)
				push(0), push(3), push(2);
		}
	}
	r.opaqueCount = uint32_t(out.size()) - r.opaqueFirst;
	r.glassFirst = uint32_t(out.size());
	for (size_t i = mesh.glass; i < mesh.quads.size(); ++i)
		Emit(mesh, mesh.quads[i], f.firstPerson, out);
	if (ownFace)
		for (; faceGlass < m_face.size(); ++faceGlass)
			Emit(mesh, m_face[faceGlass], false, out);
	r.glassCount = uint32_t(out.size()) - r.glassFirst;
	return r;
}

} // namespace voxelia::avatar
