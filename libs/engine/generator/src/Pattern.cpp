#include "generator/Pattern.hpp"

#include <algorithm>
#include <cmath>

#include <math/noise.hpp>

namespace generator {

namespace {

constexpr std::array<std::string_view, kPatternKinds.size()> kNames = {"checker", "stripes", "wood", "planks", "brick", "tiles", "stone", "concrete", "marble", "fabric", "grass", "brushed"};

float Smooth(float a, float b, float x) {
	const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
int Wrap(int i, int period) { return ((i % period) + period) % period; }

/// Bruit de valeur périodique : `px`×`py` cellules sur l'image, d'où le raccord sans couture.
struct Noise {
	uint64_t seed;

	[[nodiscard]] float Value(float u, float v, int px, int py, int layer = 0) const {
		const float x = u * float(px), y = v * float(py), fx = std::floor(x), fy = std::floor(y);
		const float tx = Smooth(0.f, 1.f, x - fx), ty = Smooth(0.f, 1.f, y - fy);
		const auto at = [&](int i, int j) { return math::Hash01(Wrap(int(fx) + i, px), Wrap(int(fy) + j, py), layer, seed); };
		return Lerp(Lerp(at(0, 0), at(1, 0), tx), Lerp(at(0, 1), at(1, 1), tx), ty);
	}
	/// Octaves cumulées, 0..1.
	[[nodiscard]] float Fractal(float u, float v, int px, int py, int octaves, int layer = 0) const {
		float sum = 0.f, weight = 0.5f, total = 0.f;
		for (int o = 0; o < octaves; ++o, px *= 2, py *= 2, weight *= 0.5f) {
			sum += Value(u, v, px, py, layer * 16 + o) * weight;
			total += weight;
		}
		return sum / total;
	}
};

/// Distance au joint d'un appareillage de `columns`×`rows` blocs, rangs décalés de `shift`.
struct Block {
	float edge; ///< distance au bord du bloc, en part de la hauteur d'un rang
	int column, row;
	float u, v; ///< position dans le bloc, 0..1
};
Block Bond(float u, float v, int columns, int rows, float shift, float aspect) {
	const float y = v * float(rows);
	const int row = Wrap(int(std::floor(y)), rows);
	const float x = u * float(columns) + float(row) * shift;
	const float fu = x - std::floor(x), fv = y - std::floor(y);
	return {std::min(std::min(fu, 1.f - fu) * aspect, std::min(fv, 1.f - fv)), Wrap(int(std::floor(x)), columns), row, fu, fv};
}

Pattern::Texel WoodGrain(const Noise &noise, float u, float v, int layer, int rings) {
	// Cernes étirés dans le sens du bois (u), déformés par un bruit lent, et fibres fines.
	const float warp = noise.Fractal(u, v, 2, 4, 3, layer);
	const float wave = 0.5f + 0.5f * std::sin((v * float(rings) + warp * 1.7f) * 2.f * math::PI);
	const float fibre = noise.Fractal(u, v, 6, 96, 3, layer + 1);
	const float dark = Smooth(0.35f, 1.f, wave) * 0.7f + (1.f - fibre) * 0.3f;
	return {dark * 0.75f, 0.92f + 0.16f * (fibre - 0.5f), 1.f - dark * 0.5f};
}

Pattern::Texel Shade(PatternKind kind, const Noise &noise, float u, float v) {
	switch (kind) {
	case PatternKind::Checker: {
		const bool odd = (int(std::floor(u * 2.f)) + int(std::floor(v * 2.f))) & 1;
		return {odd ? 1.f : 0.f, 1.f, 1.f};
	}
	case PatternKind::Stripes: return {std::fmod(v * 4.f, 1.f) < 0.5f ? 0.f : 1.f, 1.f, 1.f};
	case PatternKind::Wood: return WoodGrain(noise, u, v, 1, 9);
	case PatternKind::Planks: {
		const Block b = Bond(u, v, 1, 6, 0.37f, 6.f);
		// Chaque lame lit une autre zone du bois ; son décalage reste périodique en u.
		Pattern::Texel t = WoodGrain(noise, u, v, 3 + b.row, 14);
		const float joint = Smooth(0.f, 0.045f, b.edge);
		t.shade *= Lerp(0.78f, 1.08f, math::Hash01(b.column, b.row, 7, noise.seed)) * Lerp(0.35f, 1.f, joint);
		t.height = Lerp(0.f, 0.75f + 0.25f * t.height, joint);
		return t;
	}
	case PatternKind::Brick: {
		const float wobble = (noise.Fractal(u, v, 24, 24, 2, 5) - 0.5f) * 0.05f;
		const Block b = Bond(u, v, 4, 8, 0.5f, 2.f);
		const float brick = Smooth(0.06f, 0.11f, b.edge + wobble);
		const float grain = noise.Fractal(u, v, 32, 32, 3, 6);
		const float tone = Lerp(0.74f, 1.12f, math::Hash01(b.column, b.row, 3, noise.seed));
		return {1.f - brick, Lerp(0.85f + 0.2f * grain, tone * (0.8f + 0.35f * grain), brick), brick * (0.8f + 0.2f * grain)};
	}
	case PatternKind::Tiles: {
		const Block b = Bond(u, v, 4, 4, 0.f, 1.f);
		const float tile = Smooth(0.02f, 0.035f, b.edge);
		const float cloud = noise.Fractal(u, v, 8, 8, 3, 8);
		return {1.f - tile, Lerp(0.95f, 1.03f, math::Hash01(b.column, b.row, 9, noise.seed)) * (0.95f + 0.08f * cloud), Lerp(0.f, 1.f, Smooth(0.02f, 0.06f, b.edge))};
	}
	case PatternKind::Stone: {
		// Cellules de Voronoï périodiques : le joint est là où deux germes sont à égale distance.
		constexpr int kCells = 5;
		const float x = u * float(kCells), y = v * float(kCells);
		const int cx = int(std::floor(x)), cy = int(std::floor(y));
		float f1 = 9.f, f2 = 9.f;
		int id = 0;
		for (int j = -2; j <= 2; ++j)
			for (int i = -2; i <= 2; ++i) {
				const int px = Wrap(cx + i, kCells), py = Wrap(cy + j, kCells);
				const float dx = float(cx + i) + 0.15f + 0.7f * math::Hash01(px, py, 1, noise.seed) - x;
				const float dy = float(cy + j) + 0.15f + 0.7f * math::Hash01(px, py, 2, noise.seed) - y;
				const float d = std::sqrt(dx * dx + dy * dy);
				if (d < f1) {
					f2 = f1;
					f1 = d;
					id = py * kCells + px;
				} else {
					f2 = std::min(f2, d);
				}
			}
		const float grain = noise.Fractal(u, v, 12, 12, 5, 11);
		const float stone = Smooth(0.05f, 0.14f, f2 - f1 + (grain - 0.5f) * 0.06f);
		const float tone = Lerp(0.72f, 1.1f, math::Hash01(id, 0, 4, noise.seed));
		return {1.f - stone, Lerp(0.8f, tone, stone) * (0.75f + 0.45f * grain), stone * (0.6f + 0.4f * Smooth(0.f, 0.6f, f2 - f1)) * (0.8f + 0.2f * grain)};
	}
	case PatternKind::Concrete: {
		const float cloud = noise.Fractal(u, v, 4, 4, 5, 12), grain = noise.Value(u, v, 160, 160, 13);
		const float pit = Smooth(0.86f, 0.93f, noise.Value(u, v, 40, 40, 14)); // bulles d'air
		return {Smooth(0.35f, 0.75f, cloud) * 0.6f, (0.9f + 0.14f * cloud + 0.08f * (grain - 0.5f)) * (1.f - 0.3f * pit), (0.85f + 0.15f * grain) * (1.f - 0.7f * pit)};
	}
	case PatternKind::Marble: {
		const float warp = noise.Fractal(u, v, 3, 3, 5, 15);
		const float line = std::fabs(std::sin((u * 2.f + v + warp * 2.6f) * math::PI)); // veines : zéros d'un sinus déformé
		const float thin = std::fabs(std::sin((u - v * 2.f + noise.Fractal(u, v, 5, 5, 4, 16) * 3.f) * math::PI));
		const float vein = std::max(1.f - Smooth(0.f, 0.22f, line), (1.f - Smooth(0.f, 0.07f, thin)) * 0.5f);
		return {vein * (0.35f + 0.65f * warp), 0.94f + 0.08f * warp, 1.f};
	}
	case PatternKind::Fabric: {
		constexpr float kThreads = 24.f;
		const float x = u * kThreads, y = v * kThreads;
		const bool over = (int(std::floor(x)) + int(std::floor(y))) & 1; // fil de chaîne ou de trame dessus
		const float across = std::sin((over ? x - std::floor(x) : y - std::floor(y)) * math::PI);
		const float along = std::sin((over ? y - std::floor(y) : x - std::floor(x)) * math::PI);
		const float bulge = std::sqrt(std::max(0.f, across)) * (0.55f + 0.45f * along);
		return {over ? 1.f : 0.f, (0.6f + 0.42f * bulge) * (0.94f + 0.12f * noise.Value(u, v, 96, 96, 17)), bulge};
	}
	case PatternKind::Grass: {
		const float patch = noise.Fractal(u, v, 4, 4, 4, 18);
		const float blades = noise.Fractal(u, v, 90, 30, 2, 19) * 0.5f + noise.Fractal(u, v, 30, 90, 2, 20) * 0.5f;
		return {Smooth(0.3f, 0.7f, patch), 0.62f + 0.75f * Smooth(0.25f, 0.75f, blades), blades};
	}
	case PatternKind::Brushed: {
		const float line = noise.Value(u, v, 3, 256, 21) * 0.6f + noise.Value(u, v, 7, 128, 22) * 0.4f;
		return {0.f, 0.86f + 0.2f * line, line};
	}
	}
	return {};
}

} // namespace

std::string_view PatternName(PatternKind kind) noexcept { return size_t(kind) < kNames.size() ? kNames[size_t(kind)] : std::string_view(); }

std::optional<PatternKind> PatternFromName(std::string_view name) noexcept {
	const auto it = std::ranges::find(kNames, name);
	return it == kNames.end() ? std::nullopt : std::optional(PatternKind(it - kNames.begin()));
}

Pattern::Pattern(PatternKind kind, uint32_t size, uint64_t seed) : m_kind(kind), m_size(std::max(size, 8u)) {
	m_texels.resize(size_t(m_size) * m_size);
	const Noise noise{seed};
	for (uint32_t j = 0; j < m_size; ++j)
		for (uint32_t i = 0; i < m_size; ++i) {
			Texel t = Shade(kind, noise, (float(i) + 0.5f) / float(m_size), (float(j) + 0.5f) / float(m_size));
			t.mix = std::clamp(t.mix, 0.f, 1.f);
			t.height = std::clamp(t.height, 0.f, 1.f);
			m_texels[size_t(j) * m_size + i] = t;
		}
}

std::vector<uint8_t> Pattern::Colorize(const math::FVector3 &first, const math::FVector3 &second, bool heightInAlpha) const {
	std::vector<uint8_t> out;
	out.reserve(m_texels.size() * 4);
	const auto byte = [](float v) { return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
	for (const Texel &t : m_texels) {
		const math::FVector3 c = (first * (1.f - t.mix) + second * t.mix) * t.shade;
		out.insert(out.end(), {byte(c.x), byte(c.y), byte(c.z), heightInAlpha ? byte(t.height) : uint8_t(255)});
	}
	return out;
}

} // namespace generator
