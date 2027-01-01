// Définitions de mute/render/surface_painter.hpp
#include "mute/render/surface_painter.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

#include <generator/Pattern.hpp>
#include <jobs/jobs.hpp>

namespace mute {

namespace {

using math::FVector3;
using generator::PatternKind;

struct Base {
	std::optional<PatternKind> pattern;
	uint32_t first, second;
	float period; ///< mètres couverts par une répétition du motif
	SurfaceLook look;
};

FVector3 Rgb(uint32_t hex) { return {float((hex >> 16) & 255) / 255.f, float((hex >> 8) & 255) / 255.f, float(hex & 255) / 255.f}; }

const Base &BaseOf(Surface s) {
	using P = PatternKind;
	static const std::array<Base, size_t(Surface::Count)> kBases = {{
		{P::Concrete, 0x7a7b7c, 0x5c5d5f, 2.56f, {0.92f, 0.f, 0.006f}},	   // Concrete
		{P::Concrete, 0x55565a, 0x3e3f43, 2.56f, {0.85f, 0.f, 0.006f}},	   // DarkConcrete
		{P::Tiles, 0xa9a28f, 0x5d584d, 1.28f, {0.42f, 0.f, 0.004f}},	   // Tiles
		{P::Tiles, 0xbfc4bf, 0x747b76, 0.64f, {0.3f, 0.f, 0.003f}},		   // WhiteTiles
		{P::Marble, 0x8b8b7b, 0x7a7a6a, 1.28f, {0.5f, 0.f, 0.001f}},	   // Linoleum
		{P::Fabric, 0x5a5446, 0x484338, 0.32f, {1.f, 0.f, 0.004f}},		   // Carpet
		{P::Planks, 0x7c5a3a, 0x46301e, 1.28f, {0.55f, 0.f, 0.004f}},	   // Parquet
		{P::Marble, 0xb8b3a8, 0x7f7b74, 2.56f, {0.22f, 0.f, 0.f}},		   // Marble
		{P::Tiles, 0x6b7075, 0x33363a, 2.56f, {0.5f, 0.7f, 0.004f}},	   // MetalPlate
		{P::Concrete, 0xb3ab98, 0xa39b88, 2.56f, {0.95f, 0.f, 0.002f}},	   // Plaster
		{P::Concrete, 0xb0ae9c, 0xa3a18f, 2.56f, {0.75f, 0.f, 0.0015f}},   // PaintedWall
		{P::Stripes, 0xb5a56c, 0xa7965e, 0.32f, {0.9f, 0.f, 0.001f}},	   // Wallpaper
		{P::Brick, 0x7a4838, 0x847d72, 1.28f, {0.95f, 0.f, 0.014f}},	   // Brick
		{P::Brushed, 0x7d8478, 0x6b7267, 1.28f, {0.6f, 0.35f, 0.003f}},	   // MetalPanel
		{P::Tiles, 0xb7b5a9, 0x86847a, 2.56f, {0.97f, 0.f, 0.008f}},	   // CeilingPanel
		{P::Brushed, 0x7b8187, 0x565c62, 1.28f, {0.45f, 0.8f, 0.001f}},	   // Steel
		{std::nullopt, 0xb48d24, 0x26262a, 0.64f, {0.6f, 0.2f, 0.f}},	   // Hazard
		{P::Wood, 0x75512f, 0x4a321e, 1.28f, {0.6f, 0.f, 0.002f}},		   // Wood
		{std::nullopt, 0x2a3336, 0x2a3336, 1.28f, {0.08f, 0.1f, 0.f}},	   // Glass
		{P::Concrete, 0x41454a, 0x24272b, 1.28f, {0.94f, 0.f, 0.01f}},	   // Asphalt
		{P::Stone, 0x7e7a70, 0x403d37, 2.56f, {0.9f, 0.f, 0.012f}},		   // Cobble
		{P::Grass, 0x3c5128, 0x182411, 2.56f, {1.f, 0.f, 0.015f}},		   // Grass
		{P::Stone, 0x8f887a, 0x4b463e, 2.56f, {0.95f, 0.f, 0.016f}},	   // StoneBlock
		{P::Stone, 0x4a5157, 0x2b3135, 1.28f, {0.82f, 0.05f, 0.008f}},	   // Slate
	}};
	return kBases[std::min(size_t(s), kBases.size() - 1)];
}

float Hash(int x, int y, uint64_t seed) {
	uint64_t h = (uint64_t(uint32_t(x)) * 0x9e3779b97f4a7c15ull) ^ (uint64_t(uint32_t(y)) * 0xc2b2ae3d27d4eb4full) ^ (seed * 0x165667b19e3779f9ull);
	h ^= h >> 29;
	h *= 0xbf58476d1ce4e5b9ull;
	h ^= h >> 32;
	return float(h & 0xffffff) / 16777215.f;
}

float Smooth(float lo, float hi, float x) {
	const float t = std::clamp((x - lo) / (hi - lo), 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}

FVector3 Mix(const FVector3 &a, const FVector3 &b, float t) { return a + (b - a) * std::clamp(t, 0.f, 1.f); }

} // namespace

SurfacePainter::SurfacePainter(uint32_t size, uint64_t seed, float height) : m_size(size), m_seed(seed), m_height(height) {
	m_dirt = Field(3, 3, 5, seed + 1);
	m_patch = Field(4, 4, 6, seed + 2);
	m_crack = Cracks(6, seed + 3);
	m_streak = Field(46, 2, 3, seed + 4);
	m_fine = Field(64, 64, 2, seed + 5);
}

std::vector<float> SurfacePainter::Field(int freqX, int freqY, int octaves, uint64_t seed) const {
	const size_t n = m_size;
	std::vector<float> out(n * n);
	jobs::ParallelFor(0, n, 32, [&](size_t from, size_t to) {
		for (size_t y = from; y < to; ++y)
			for (size_t x = 0; x < n; ++x) {
				float sum = 0.f, total = 0.f, weight = 1.f;
				int fx = freqX, fy = freqY;
				for (int o = 0; o < octaves; ++o, fx *= 2, fy *= 2, weight *= 0.52f) {
					const float px = float(x) / float(n) * float(fx), py = float(y) / float(n) * float(fy);
					const int ix = int(px), iy = int(py);
					const float tx = Smooth(0.f, 1.f, px - float(ix)), ty = Smooth(0.f, 1.f, py - float(iy));
					const auto at = [&](int a, int b) { return Hash((ix + a) % fx, (iy + b) % fy, seed + uint64_t(o) * 101u); };
					const float top = at(0, 0) + (at(1, 0) - at(0, 0)) * tx, bottom = at(0, 1) + (at(1, 1) - at(0, 1)) * tx;
					sum += (top + (bottom - top) * ty) * weight;
					total += weight;
				}
				out[y * n + x] = sum / total;
			}
	});
	return out;
}

std::vector<float> SurfacePainter::Cracks(int cells, uint64_t seed) const {
	// Bords de cellules irrégulières (distance aux deux germes les plus proches), légèrement tordus.
	const size_t n = m_size;
	std::vector<float> out(n * n);
	jobs::ParallelFor(0, n, 32, [&](size_t from, size_t to) {
		for (size_t y = from; y < to; ++y)
			for (size_t x = 0; x < n; ++x) {
				const size_t i = y * n + x;
				const float px = float(x) / float(n) * float(cells) + 0.5f * (m_patch[i] - 0.5f), py = float(y) / float(n) * float(cells) + 0.5f * (m_dirt[i] - 0.5f);
				const int ix = int(std::floor(px)), iy = int(std::floor(py));
				float near = 9.f, next = 9.f;
				for (int b = -1; b <= 1; ++b)
					for (int a = -1; a <= 1; ++a) {
						const int cx = ((ix + a) % cells + cells) % cells, cy = ((iy + b) % cells + cells) % cells;
						const float dx = float(ix + a) + Hash(cx, cy, seed) - px, dy = float(iy + b) + Hash(cx, cy, seed + 7) - py, d = std::sqrt(dx * dx + dy * dy);
						if (d < near)
							next = std::exchange(near, d);
						else
							next = std::min(next, d);
					}
				out[i] = next - near;
			}
	});
	return out;
}

SurfaceLook SurfacePainter::LookOf(const SurfaceKey &key) noexcept {
	SurfaceLook look = BaseOf(key.surface).look;
	if (key.wear == Wear::Rust || key.wear == Wear::Burnt || key.wear == Wear::Overgrown) {
		look.roughness = look.roughness * 0.4f + 0.55f;
		look.metallic *= 0.4f;
		look.bump = std::max(look.bump, 0.006f);
	} else if (key.wear == Wear::Flooded && key.role == SurfaceRole::Floor) {
		look.roughness = std::min(look.roughness, 0.4f);
	}
	return look;
}

std::vector<uint8_t> SurfacePainter::Paint(const SurfaceKey &key) const {
	const Base &base = BaseOf(key.surface);
	const size_t n = m_size;
	const FVector3 first = Rgb(base.first), second = Rgb(base.second);
	const uint32_t tile = std::max<uint32_t>(8, uint32_t(std::lround(base.period / kSurfaceSpan * float(n))));
	std::optional<generator::Pattern> pattern;
	if (base.pattern)
		pattern.emplace(*base.pattern, tile, m_seed + uint64_t(key.surface));
	const bool wall = key.role == SurfaceRole::Wall, floor = key.role == SurfaceRole::Floor;
	const bool brittle = key.surface == Surface::Concrete || key.surface == Surface::DarkConcrete || key.surface == Surface::Plaster || key.surface == Surface::PaintedWall ||
						 key.surface == Surface::Wallpaper || key.surface == Surface::Tiles || key.surface == Surface::WhiteTiles || key.surface == Surface::Marble ||
						 key.surface == Surface::StoneBlock || key.surface == Surface::Brick || key.surface == Surface::Slate;
	std::vector<uint8_t> out(n * n * 4);
	jobs::ParallelFor(0, n, 32, [&](size_t from, size_t to) {
		for (size_t y = from; y < to; ++y) {
			const float up = (1.f - (float(y) + 0.5f) / float(n)) * kSurfaceSpan; // mètres au-dessus du sol (mur)
			const float below = std::max(0.f, m_height - up);					  // mètres sous le plafond
			for (size_t x = 0; x < n; ++x) {
				const size_t i = y * n + x;
				const float dirt = m_dirt[i], patch = m_patch[i], crack = m_crack[i], streak = m_streak[i], fine = m_fine[i];
				FVector3 c;
				float height = 0.6f;
				if (pattern) {
					const generator::Pattern::Texel &t = pattern->Texels()[(y % tile) * tile + x % tile];
					c = Mix(first, second, t.mix) * t.shade;
					height = t.height;
				} else if (key.surface == Surface::Hazard) {
					c = ((x + y) / (tile / 2)) % 2 == 0 ? first : second;
				} else {
					c = first;
				}
				if (wall && key.surface == Surface::PaintedWall) { // soubassement de couloir : vert d'hôpital sous un filet sombre
					if (up < 1.2f)
						c = Mix(c, Rgb(0x5d6f62), 0.85f);
					if (up > 1.18f && up < 1.24f)
						c = c * 0.55f;
				}
				if (wall && key.surface == Surface::MetalPanel) { // joints et rivets
					const float px = float(x) / float(n) * kSurfaceSpan, joint = std::abs(std::remainder(px, 1.28f));
					if (joint < 0.012f || std::abs(std::remainder(up - 0.6f, 1.6f)) < 0.01f) {
						c = c * 0.45f;
						height *= 0.3f;
					}
					if (std::abs(joint - 0.05f) < 0.012f && std::abs(std::remainder(up, 0.32f)) < 0.012f)
						c = c * 1.3f;
				}
				if (key.role == SurfaceRole::Ceiling && key.surface == Surface::CeilingPanel)
					c = c * (1.f - 0.35f * Smooth(0.35f, 0.0f, fine)); // trous acoustiques
				// Détails propres à chaque matière : veines, joints, marques et matière vivante.
				const float u = (float(x) + 0.5f) / float(n), v = (float(y) + 0.5f) / float(n);
				const float px = u * kSurfaceSpan, pz = v * kSurfaceSpan;
				switch (key.surface) {
				case Surface::Wallpaper: { // papier peint à motif damassé et lés collés
					const float wx = px * 1.9f, wy = up * 1.9f;
					const float motif = std::abs(std::sin(wx * kPi) * std::sin(wy * kPi)) * (0.55f + 0.45f * std::cos((wx + wy) * kPi));
					c = c * (0.86f + 0.18f * Smooth(0.25f, 0.75f, motif));
					if (std::abs(std::remainder(px, 0.53f)) < 0.006f)
						c = c * 0.86f; // lé
					if (std::abs(std::remainder(wy, 0.42f)) < 0.004f)
						c = c * 0.93f;
					break;
				}
				case Surface::Parquet:
					if (floor) { // lames cirées, clous et joints plus sombres
						const float seam = std::min(std::abs(std::remainder(pz, 0.213f)), std::abs(std::remainder(px, 0.86f)));
						if (seam < 0.012f)
							c = c * 0.62f;
						if (std::abs(std::remainder(px + 0.43f * std::floor(pz / 0.213f), 0.86f)) < 0.04f && std::abs(std::remainder(pz, 0.213f)) < 0.07f)
							c = c * 0.78f;
					}
					break;
				case Surface::Tiles:
				case Surface::WhiteTiles:
					if (height < 0.42f)
						c = Mix(c, Rgb(0x24231f), 0.55f); // joint sale
					else if (height > 0.7f) { // éclat de carrelage
						const float chip = Smooth(0.78f, 0.82f, patch + 0.04f * fine);
						c = Mix(c, Rgb(0x8d8677), 0.35f * chip);
						height *= 1.f - 0.25f * chip;
					}
					break;
				case Surface::Brick:
					if (height < 0.35f) // mortier et efflorescence
						c = Mix(c, Rgb(0x66645d), 0.35f + 0.25f * fine);
					if (patch > 0.72f && height >= 0.35f)
						c = Mix(c, Rgb(0xaaa395), 0.22f * fine); // salpêtre
					break;
				case Surface::Concrete:
				case Surface::DarkConcrete:
					if (wall) { // banches de coffrage, trous d'aiguilles et reprises
						if (std::abs(std::remainder(px, 1.28f)) < 0.012f || std::abs(std::remainder(up, 0.64f)) < 0.009f)
							c = c * 0.76f;
						if (std::abs(std::remainder(px + 0.32f, 1.28f)) < 0.035f && std::abs(std::remainder(up, 0.64f)) < 0.035f)
							c = Mix(c, Rgb(0x303235), 0.72f);
					}
					if (floor) { // fissures fines et poussière dans les angles
						const float hairline = Smooth(0.03f, 0.008f, m_crack[i] * 0.5f + 0.03f * fine);
						c = Mix(c, Rgb(0x222322), 0.55f * hairline);
						height *= 1.f - 0.4f * hairline;
					}
					break;
				case Surface::Asphalt: { // agrégats, rustines de goudron et traces de pneus
					const float aggregate = Smooth(0.58f, 0.86f, fine);
					c = Mix(c, Rgb(0x8b8c88), 0.22f * aggregate);
					const float patchMask = Smooth(0.57f, 0.67f, patch);
					c = Mix(c, Rgb(0x17191c), 0.42f * patchMask);
					const float tar = Smooth(0.02f, 0.006f, std::abs(m_crack[i] - 0.025f + 0.012f * fine));
					c = Mix(c, Rgb(0x111214), 0.75f * tar);
					height = std::max(0.18f, height * (1.f - 0.45f * tar));
					if (floor) { // ligne de marquage délavée, par bandes
						const float line = std::abs(std::remainder(px - 0.48f, 2.56f));
						const float dash = std::fmod(pz, 1.6f) < 0.95f ? 1.f : 0.f;
						if (line < 0.075f && dash > 0.5f)
							c = Mix(c, Rgb(0xc3b37a), 0.58f * (0.55f + 0.45f * fine));
					}
					break;
				}
				case Surface::Grass: { // herbe haute, terre à nu, fleurs sauvages
					const float earth = Smooth(0.55f, 0.72f, patch + 0.05f * (fine - 0.5f));
					c = Mix(c, Mix(Rgb(0x3c3020), Rgb(0x231b12), fine), 0.72f * earth);
					const float blade = Smooth(0.5f, 0.85f, fine * 0.6f + dirt * 0.4f);
					c = Mix(c, Rgb(0x5b7434), 0.36f * blade * (1.f - earth));
					const float flower = Smooth(0.86f, 0.93f, m_streak[i] * 0.55f + m_patch[i] * 0.45f);
					c = Mix(c, Mix(Rgb(0xe4dfc7), Rgb(0xd4b454), fine), 0.8f * flower * (1.f - earth));
					height = std::clamp(0.35f + 0.65f * blade * (1.f - 0.6f * earth) + 0.15f * flower, 0.f, 1.f);
					break;
				}
				case Surface::Cobble: { // pavés irréguliers, joints de terre et mousse
					const float joint = 1.f - Smooth(0.18f, 0.42f, height);
					c = Mix(c, Rgb(0x37342c), 0.75f * joint);
					const float moss = joint * Smooth(0.45f, 0.7f, patch + 0.1f * fine);
					c = Mix(c, Mix(Rgb(0x46542c), Rgb(0x26301a), fine), 0.85f * moss);
					c = c * (0.86f + 0.22f * Smooth(0.2f, 0.9f, height));
					break;
				}
				case Surface::StoneBlock: { // assises de pierre de taille : blocs décalés, joints profonds, lichen et suie
					const float sx = wall ? px : px, sy = wall ? up : pz;
					const float course = 0.44f, block = 0.88f;
					const int row = int(std::floor(sy / course));
					const float ox = (row & 1) ? block * 0.5f : 0.f;
					const float bx = (sx + ox) / block, by = sy / course;
					const float fx = bx - std::floor(bx), fy = by - std::floor(by);
					const float ex = std::min(fx, 1.f - fx) * block, ey = std::min(fy, 1.f - fy) * course;
					const float edge = std::min(ex, ey);
					const float mortar = 1.f - Smooth(0.012f, 0.036f, edge);
					const float bevel = 1.f - Smooth(0.018f, 0.075f, edge);
					const float face = Hash(int(std::floor(bx)) + 13, row, 3481);
					c = Mix(Rgb(0x9a9283), Rgb(0x6c665b), face);
					c = c * (0.78f + 0.3f * fine + 0.12f * (dirt - 0.5f));
					c = Mix(c, Rgb(0x48433c), 0.88f * mortar);
					c = Mix(c, Rgb(0x5e594f), 0.42f * bevel * (1.f - mortar));
					height = std::clamp(0.58f + 0.36f * (1.f - mortar) - 0.18f * bevel + 0.1f * (fine - 0.5f), 0.f, 1.f);
					const float moss = mortar * Smooth(0.42f, 0.7f, patch + 0.08f * fine);
					c = Mix(c, Mix(Rgb(0x4e5c34), Rgb(0x2a341c), fine), 0.62f * moss);
					const float lichen = Smooth(0.56f, 0.76f, patch + 0.08f * fine) * (1.f - mortar);
					c = Mix(c, Mix(Rgb(0x6b7455), Rgb(0x8e9076), fine), 0.3f * lichen);
					if (wall)
						c = Mix(c, Rgb(0x221f1c), 0.42f * std::exp(-up * 2.2f));
					break;
				}
				case Surface::Slate: { // dalles et ardoises rectangulaires superposées, reflets froids
					const float sx = wall ? px : px, sy = wall ? up : pz;
					const float tw = 0.56f, th = 0.34f;
					const int row = int(std::floor(sy / th));
					const float ox = (row & 1) ? tw * 0.5f : 0.f;
					const float bx = (sx + ox) / tw, by = sy / th;
					const float fx = bx - std::floor(bx), fy = by - std::floor(by);
					const float ex = std::min(fx, 1.f - fx) * tw, ey = std::min(fy, 1.f - fy) * th;
					const float joint = 1.f - Smooth(0.007f, 0.022f, std::min(ex, ey));
					const float h = Hash(int(std::floor(bx)) + 17, row, 991);
					c = Mix(Rgb(0x343b43), Rgb(0x4c565e), h);
					c = c * (0.82f + 0.3f * fine);
					c = Mix(c, Rgb(0x1b2025), 0.88f * joint);
					const float sheen = (1.f - joint) * Smooth(0.62f, 0.82f, fine + 0.2f * h);
					c = Mix(c, Rgb(0x77838c), 0.22f * sheen);
					height = std::clamp(0.6f - 0.42f * joint + 0.1f * h + 0.06f * (fine - 0.5f), 0.f, 1.f);
					break;
				}
				default: break;
				}
				if (wall && up < 0.26f) { // coups de pied, traces de chariot, poussière au ras du sol
					const float scuff = Smooth(0.22f, 0.0f, up) * (0.35f + 0.45f * std::abs(fine - 0.5f) * 2.f);
					c = Mix(c, Rgb(0x1c1a17), 0.38f * scuff);
				}
				if (wall && below < 0.22f) // auréole sous le plafond
					c = Mix(c, Rgb(0x25231f), 0.32f * Smooth(0.22f, 0.0f, below) * (0.5f + dirt));

				// Années d'abandon : crasse, coulures, fissures.
				c = c * (0.62f + 0.55f * dirt) * (0.9f + 0.2f * fine);
				const FVector3 grime = Rgb(0x2a2620);
				if (wall) {
					c = Mix(c, grime, 0.6f * std::exp(-up * 5.f) * (0.5f + dirt));
					const float run = Smooth(0.6f, 0.78f, streak) * std::exp(-below * (0.5f + 1.2f * dirt));
					c = Mix(c, Rgb(0x3d3122), 0.6f * run);
				} else if (floor) {
					c = Mix(c, grime, 0.55f * Smooth(0.52f, 0.72f, patch));
				} else {
					const float ring = std::abs(patch - 0.62f);
					c = Mix(c, Rgb(0x6b5233), 0.5f * Smooth(0.03f, 0.f, ring) + 0.22f * Smooth(0.6f, 0.7f, patch));
				}
				if (brittle) { // seulement là où la paroi a travaillé
					const float strained = Smooth(0.52f, 0.62f, dirt);
					if (strained > 0.f) {
						const float open = strained * Smooth(0.022f, 0.006f, crack);
						c = c * (1.f - 0.6f * open);
						height *= 1.f - 0.8f * open;
					}
				}
				// Enduit et papier peint qui se décollent.
				if (wall && (key.surface == Surface::Plaster || key.surface == Surface::Wallpaper || key.surface == Surface::PaintedWall)) {
					const float bare = Smooth(0.66f, 0.68f, patch + 0.04f * fine);
					c = Mix(c, Rgb(0x6f695e) * (0.75f + 0.4f * fine), bare);
					height *= 1.f - 0.5f * bare;
				}

				switch (key.wear) {
				case Wear::Rust: {
					const float m = std::max(Smooth(0.47f, 0.6f, patch), wall ? 0.9f * Smooth(0.56f, 0.72f, streak) * std::exp(-below * 0.55f) : 0.f);
					c = Mix(c, Mix(Rgb(0x7d5a34), Rgb(0x3a2a1a), fine * 0.6f + dirt * 0.5f), m);
					height = height * (1.f - 0.5f * m) + 0.5f * m * fine;
					break;
				}
				case Wear::Overgrown: {
					const float reach = wall ? 0.12f * std::max(0.f, 1.6f - up) : floor ? 0.06f : -0.04f;
					const float m = Smooth(0.5f, 0.6f, patch + reach + 0.1f * (fine - 0.5f));
					c = Mix(c, Mix(Rgb(0x46552a), Rgb(0x222c16), fine), 0.92f * m);
					height = std::max(height * (1.f - m), m * (0.5f + 0.5f * fine));
					break;
				}
				case Wear::Flooded: {
					if (wall) {
						const float tide = 0.42f + 0.1f * dirt;
						c = Mix(c, Rgb(0x2c2f25), up < tide ? 0.6f : 0.75f * std::exp(-(up - tide) * 34.f));
						c = Mix(c, Rgb(0x39402c), 0.5f * Smooth(0.5f, 0.75f, streak) * std::exp(-below * 0.35f));
					} else {
						c = c * (0.72f + 0.2f * dirt);
						c = Mix(c, Rgb(0x343527), 0.6f * Smooth(0.45f, 0.65f, patch));
					}
					break;
				}
				case Wear::Burnt: {
					const float rise = wall ? 0.16f * Smooth(0.f, m_height, up) : floor ? 0.02f : 0.14f;
					const float m = Smooth(0.42f, 0.62f, patch + rise + 0.06f * (fine - 0.5f));
					c = Mix(c, Rgb(0x100f0e) * (0.7f + 0.8f * fine), 0.94f * m);
					height *= 1.f - 0.45f * m * fine;
					break;
				}
				default: break;
				}
				uint8_t *q = &out[i * 4];
				q[0] = uint8_t(std::clamp(c.x, 0.f, 1.f) * 255.f);
				q[1] = uint8_t(std::clamp(c.y, 0.f, 1.f) * 255.f);
				q[2] = uint8_t(std::clamp(c.z, 0.f, 1.f) * 255.f);
				q[3] = uint8_t(std::clamp(height, 0.f, 1.f) * 255.f);
			}
		}
	});
	return out;
}

} // namespace mute
