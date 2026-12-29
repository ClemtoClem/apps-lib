#include "voxelia/avatar/mesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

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
		while (m_look.wearSkin && m_nextCell % kCells < kSkinCells && m_nextCell / kCells < kSkinCells)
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
	b.triangle = q.p[2] == q.p[3];
	b.code = q.skinUv ? SurfaceCode::Matte : CodeOf(q.paint);
	// En vue subjective, la caméra est dans la tête : rien de ce qui l'entoure ne doit la couvrir.
	b.firstPerson = q.bone != uint8_t(AvatarPart::Head) && !(q.bone == uint8_t(AvatarPart::Body) && std::max(q.p[0].y, q.p[2].y) > m_rig.bodyTop + 0.03f);
	constexpr float inv = 1.f / float(kAtlas);
	if (q.skinUv) {
		for (size_t i = 0; i < 8; ++i)
			b.uv[i] = q.uv[i] * inv;
		return b;
	}
	if (tile.mini) {
		for (size_t i = 0; i < 4; ++i)
			b.uv[i * 2] = (float(tile.x) + 1.f) * inv, b.uv[i * 2 + 1] = (float(tile.y) + 1.f) * inv;
		return b;
	}
	constexpr float kTexels = float(kTile) / 16.f;
	// Projection sur l'axe dominant : tous les pixels ont la même taille, celle d'un pixel de skin.
	const float ax = std::fabs(normal.x), ay = std::fabs(normal.y), az = std::fabs(normal.z);
	std::array<float, 4> u{}, v{};
	for (size_t i = 0; i < 4; ++i) {
		if (q.flow) {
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
	if (q.paint.pattern == PatternType::VerticalGradient && (q.chain >= 0 || q.flow))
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
		b.uv[i * 2] = (float(tile.x) + u[i] * kTexels) * inv, b.uv[i * 2 + 1] = (float(tile.y) + v[i] * kTexels) * inv;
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

AvatarModel::AvatarModel(const Appearance &appearance, std::span<const uint8_t> skin, uint64_t hash, const ModelScope &scope)
	: m_look(appearance), m_rig(MakeRigGeom(appearance)), m_hash(hash), m_built(std::clamp(scope.lods, 1, kLods)), m_faceless(!scope.Whole()), m_atlas(size_t(kAtlas) * kAtlas * 4, 0) {
	if (skin.size() < 64 * 64 * 4)
		m_look.wearSkin = false; // image illisible : le corps modulaire
	if (m_look.wearSkin)
		for (size_t y = 0; y < 64; ++y)
			std::memcpy(&m_atlas[y * kAtlas * 4], &skin[y * 64 * 4], 64 * 4);
	int largest = 0;
	for (const CustomVoxelLayer &l : m_look.customLayers)
		largest = std::max({largest, l.grid.sx, l.grid.sy, l.grid.sz});
	for (int lod = 0; lod < m_built; ++lod) {
		GeometryOptions o;
		o.hideBody = scope.hideBody;
		o.onlyPart = scope.onlyPart;
		o.onlySocket = scope.onlySocket;
		o.voxelStep = largest >= 8 << lod ? 1 << lod : 1;
		o.lod = lod;
		const Geometry g = BuildGeometry(m_look, o);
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
		kick = std::max({0.f, -std::sin(f.pose->rotation[size_t(AvatarPart::LegRight)].x), -std::sin(f.pose->rotation[size_t(AvatarPart::LegLeft)].x)});
	for (size_t c = 0; c < mesh.chains.size(); ++c) {
		const Chain &ch = mesh.chains[c];
		ChainState &st = m_chains[c];
		const BoneMatrix &m = m_bones[ch.bone];
		const size_t n = std::min<size_t>(ch.nodes, Chain::kMaxNodes);
		std::array<FVector3, Chain::kMaxNodes> rest{}, target{};
		for (size_t i = 0; i < n; ++i) {
			rest[i] = m.Point(ch.rest[i]);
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

void AvatarInstance::Emit(const BakedQuad &q, bool firstPerson, std::vector<voxel::ModelVertex> &out) const {
	if (firstPerson && !q.firstPerson)
		return;
	const BoneMatrix &m = m_bones[q.bone];
	std::array<FVector3, 4> w;
	for (size_t i = 0; i < 4; ++i)
		w[i] = m.Point(q.p[i]);
	const float unit = 1.f / std::max(m_model->Rig().gs, 1e-3f);
	std::array<FVector3, 4> n;
	for (size_t i = 0; i < 4; ++i)
		n[i] = m.Dir(q.vn[i]) * unit;
	if (q.chain >= 0 && size_t(q.chain) < m_chains.size()) {
		const ChainState &st = m_chains[size_t(q.chain)];
		const float last = float(m_model->Mesh(0).chains[size_t(q.chain)].nodes - 1);
		for (size_t i = 0; i < 4; ++i) {
			const float at = std::clamp(q.t[i], 0.f, 1.f) * last;
			const size_t k = std::min(size_t(at), size_t(last) - 1);
			w[i] = w[i] + (st.offset[k] + (st.offset[k + 1] - st.offset[k]) * (at - float(k))) * q.gain;
		}
		if (const FVector3 bent = NormalOf(w); bent.LengthSq() > 0.5f) { // chaque coin tourne autant que la face
			const FVector3 turn = bent - m.Dir(q.n) * unit;
			for (FVector3 &x : n)
				x = (x + turn).Normalized();
		}
	}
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
	PoseBones(m_model->Rig(), mesh.bones, {f.pose, f.walkPhase, f.time, f.deploy, f.flap}, m_bones);
	Simulate(f, m_model->Mesh(0));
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
		Emit(mesh.quads[i], f.firstPerson, out);
	size_t faceGlass = 0;
	if (ownFace)
		for (; faceGlass < m_face.size() && m_face[faceGlass].code != SurfaceCode::Glass; ++faceGlass)
			Emit(m_face[faceGlass], false, out);
	if (f.lod == 0 && !f.firstPerson && m_model->Look().fx.outline) { // contour : coque retournée
		const float grow = 0.016f;
		for (size_t i = 0; i < mesh.glass; ++i) {
			BakedQuad hull = mesh.quads[i];
			for (size_t k = 0; k < 4; ++k)
				hull.p[k] = hull.p[k] + hull.out[k] * grow;
			if (hull.triangle)
				hull.p = {hull.p[0], hull.p[2], hull.p[1], hull.p[1]}, hull.t = {hull.t[0], hull.t[2], hull.t[1], hull.t[1]};
			else
				std::swap(hull.p[1], hull.p[3]), std::swap(hull.t[1], hull.t[3]);
			hull.n = -hull.n;
			hull.vn = {hull.n, hull.n, hull.n, hull.n};
			hull.code = SurfaceCode::Outline;
			Emit(hull, false, out);
		}
	}
	r.opaqueCount = uint32_t(out.size()) - r.opaqueFirst;
	r.glassFirst = uint32_t(out.size());
	for (size_t i = mesh.glass; i < mesh.quads.size(); ++i)
		Emit(mesh.quads[i], f.firstPerson, out);
	if (ownFace)
		for (; faceGlass < m_face.size(); ++faceGlass)
			Emit(m_face[faceGlass], false, out);
	r.glassCount = uint32_t(out.size()) - r.glassFirst;
	return r;
}

} // namespace voxelia::avatar
