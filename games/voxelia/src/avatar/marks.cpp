// Marques du visage : joues, peintures, maquillage, cicatrice, moustaches et barbe naissante.
//
// Elles ne sont que de la couleur. Le devant de la tête (`Quad::canvas`) prend sa texture dans une petite image propre
// au personnage : la matière de la peau, sur laquelle `PaintMarks` pose chaque marque avec des bords doux.
#include <algorithm>
#include <cmath>

#include "voxelia/avatar/marks.hpp"

namespace voxelia::avatar {

namespace {

float Noise(int x, int y, uint32_t seed) {
	uint32_t h = seed ^ (uint32_t(x) * 374761393u) ^ (uint32_t(y) * 668265263u);
	h = (h ^ (h >> 13)) * 1274126177u;
	return float((h ^ (h >> 16)) & 0xFFFF) / 65535.f;
}
float Step(float x, float from, float to) {
	const float t = std::clamp((x - from) / (to - from), 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}
/// Distance au segment `a`–`b` et position le long de lui (0 à 1).
struct Near {
	float distance, along;
};
Near ToSegment(float x, float y, float ax, float ay, float bx, float by) {
	const float dx = bx - ax, dy = by - ay, t = std::clamp(((x - ax) * dx + (y - ay) * dy) / std::max(dx * dx + dy * dy, 1e-9f), 0.f, 1.f);
	return {std::hypot(x - ax - dx * t, y - ay - dy * t), t};
}

struct Ink {
	float r, g, b;
	void Lay(sdl3::Color c, float alpha, float shade = 1.f) {
		alpha = std::clamp(alpha, 0.f, 1.f);
		r += (std::min(float(c.r) * shade, 255.f) - r) * alpha, g += (std::min(float(c.g) * shade, 255.f) - g) * alpha, b += (std::min(float(c.b) * shade, 255.f) - b) * alpha;
	}
};

} // namespace

bool HasMarks(const Face &f) noexcept { return f.blush || f.warPaint || f.scar || f.makeup || f.whiskers || f.beard == BeardStyle::Stubble; }

sdl3::Color PaintMarks(const Face &f, const RigGeom &rg, float x, float y, float texel, sdl3::Color skin) {
	Ink ink{float(skin.r), float(skin.g), float(skin.b)};
	const float s = rg.hs, hh = rg.headH, side = std::fabs(x);
	const int ix = int(std::floor(x / texel)), iy = int(std::floor(y / texel));
	const bool screen = f.headShape == HeadShape::Crt; // la joue d'un écran est plus haute et plus en dehors
	const auto line = [&](const Near &n, float half) { return std::clamp((half - n.distance) / texel + 0.5f, 0.f, 1.f); };

	if (f.beard == BeardStyle::Stubble && !screen) {
		const float d = std::asin(std::clamp(side / std::max(rg.headW, 0.01f), 0.f, 1.f)), under = hh * (0.215f + f.mouthOffsetY * 0.55f);
		const float top = d < 0.36f ? under : under + (hh * 0.46f - under) * std::min(1.f, (d - 0.36f) / 0.85f);
		const float lip = std::exp(-std::pow((y - under - hh * 0.165f) / (hh * 0.030f), 2.f)) * (1.f - Step(side, 0.055f * s, 0.095f * s)); // sous le nez
		const float area = std::max(1.f - Step(y, top - hh * 0.05f, top + hh * 0.03f), lip * 0.8f);
		const float speck = Noise(ix / 2, iy / 2, 41u);
		ink.Lay(f.hair == HairStyle::None ? sdl3::Color{90, 70, 55, 255} : f.hairColor, area * (0.20f + (speck > 0.62f ? 0.42f : speck > 0.35f ? 0.16f : 0.f)), 0.85f);
	}
	if (f.blush) { // deux nuages, plus denses au centre
		const float cx = (screen ? 0.155f : 0.150f) * s, cy = hh * (screen ? 0.40f : 0.335f), dx = (side - cx) / (0.056f * s), dy = (y - cy + (side - cx) * 0.18f) / (0.034f * s);
		const float d = dx * dx + dy * dy;
		ink.Lay(f.blushColor, 0.68f * std::exp(-d * 0.95f) * Step(3.4f - d, 0.f, 1.6f));
	}
	if (f.makeup) { // fard : au-dessus de l'œil, étiré vers la tempe
		const float ox = 0.108f * s * f.eyeSpacing, ey = hh * 0.61f + f.eyeHeight * hh * 0.5f, ew = 0.08f * s * f.eyeSize, eh = 0.075f * s * f.eyeSize;
		const float dx = (side - ox - ew * 0.14f) / (ew * 0.98f), dy = (y - ey - eh * 0.34f - (side - ox) * 0.30f) / (eh * 0.72f);
		ink.Lay(f.makeupColor, 0.86f * (1.f - Step(dx * dx + dy * dy, 0.35f, 1.15f)));
	}
	if (f.warPaint) { // traits au doigt : bords irréguliers, matière qui s'épuise
		const auto stroke = [&](float ax, float ay, float bx, float by, float half) {
			const Near n = ToSegment(side, y, ax, ay, bx, by);
			const float ragged = half * (1.f - 0.45f * n.along) + (Noise(iy / 2, int(half * 900.f), 7u) - 0.5f) * 0.008f * s;
			const float dry = 1.f - 0.55f * Step(n.along, 0.55f, 1.f) * Step(Noise(ix, iy / 5, 19u), 0.35f, 0.8f);
			ink.Lay(f.warPaintColor, line(n, ragged) * 0.92f * dry, 0.94f + 0.12f * Noise(ix, iy / 6, 23u));
		};
		stroke(0.090f * s, hh * 0.415f, 0.205f * s, hh * 0.440f, 0.0115f * s);
		stroke(0.095f * s, hh * 0.345f, 0.195f * s, hh * 0.350f, 0.0105f * s);
		stroke(0.105f * s, hh * 0.280f, 0.180f * s, hh * 0.262f, 0.0090f * s);
		stroke(0.f, hh * 0.850f, 0.f, hh * 0.715f, 0.0130f * s);
	}
	if (f.scar) {
		const float ax = 0.095f * s, ay = hh * 0.53f, bx = 0.165f * s, by = hh * 0.315f;
		const Near n = ToSegment(x, y, ax, ay, bx, by);
		const float thick = 0.0066f * s * (0.35f + 0.65f * std::sin(3.14159f * std::clamp(n.along, 0.02f, 0.98f)));
		ink.Lay(f.scarColor, 0.40f * (1.f - Step(n.distance, thick, thick + 0.011f * s)), 0.78f);
		ink.Lay(f.scarColor, line(n, thick), 1.16f);
		const float len = std::hypot(bx - ax, by - ay), ux = (bx - ax) / len, uy = (by - ay) / len;
		for (int k = 1; k <= 3; ++k) { // points de suture
			const float t = 0.25f * float(k), cx = ax + (bx - ax) * t, cy = ay + (by - ay) * t, r = 0.0135f * s;
			ink.Lay(f.scarColor, 0.70f * line(ToSegment(x, y, cx - uy * r, cy + ux * r, cx + uy * r, cy - ux * r), 0.0019f * s), 0.62f);
		}
	}
	if (f.whiskers && !screen) {
		for (int k = -1; k <= 1; ++k) {
			const float ay = hh * 0.345f + float(k) * 0.017f * s, by = hh * 0.355f + float(k) * 0.052f * s;
			const auto hair = [&](float yy) { return ToSegment(side, yy, 0.105f * s, ay, 0.245f * s, by); };
			ink.Lay({40, 32, 30, 255}, 0.30f * line(hair(y + 0.0045f * s), 0.0030f * s));
			const Near n = hair(y);
			ink.Lay({250, 249, 244, 255}, 0.95f * line(n, 0.0034f * s * (1.f - 0.55f * n.along)));
			ink.Lay({52, 40, 38, 255}, 0.75f * std::clamp((0.0044f * s - std::hypot(side - 0.094f * s, y - ay)) / texel + 0.5f, 0.f, 1.f));
		}
	}
	const auto byte = [](float v) { return uint8_t(std::clamp(v, 0.f, 255.f)); };
	return {byte(ink.r), byte(ink.g), byte(ink.b), 255};
}

} // namespace voxelia::avatar
