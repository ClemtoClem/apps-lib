// Petites textures procédurales répétables.
#include "gamekit/tile.hpp"

#include <algorithm>
#include <cmath>

namespace gamekit {

namespace {
float Linearize(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
} // namespace

uint32_t CellHash(int x, int y, uint32_t seed) noexcept {
	uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed;
	h = (h ^ (h >> 13)) * 1274126177u;
	return h ^ (h >> 16);
}

float CellHash01(int x, int y, uint32_t seed) noexcept { return float(CellHash(x, y, seed) & 0xFFFFFF) / 16777215.f; }

float CellNoise(float x, float y, uint32_t seed, int period) noexcept {
	const int xi = int(std::floor(x)), yi = int(std::floor(y));
	const float xf = x - float(xi), yf = y - float(yi);
	const float u = xf * xf * (3.f - 2.f * xf), v = yf * yf * (3.f - 2.f * yf);
	const auto wrap = [period](int c) { return period > 0 ? ((c % period) + period) % period : c; };
	const auto h = [&](int a, int b) { return CellHash01(wrap(a), wrap(b), seed); };
	const float a = h(xi, yi), b = h(xi + 1, yi), c = h(xi, yi + 1), d = h(xi + 1, yi + 1);
	return (a + (b - a) * u) * (1.f - v) + (c + (d - c) * u) * v;
}

std::vector<uint8_t> PaintTile(int size, uint32_t rgb, const std::function<float(int, int)> &shade) {
	std::vector<uint8_t> pixels(size_t(size) * size_t(size) * 4);
	const float base[3] = {float((rgb >> 16) & 0xFF) / 255.f, float((rgb >> 8) & 0xFF) / 255.f, float(rgb & 0xFF) / 255.f};
	uint8_t *p = pixels.data();
	for (int y = 0; y < size; ++y)
		for (int x = 0; x < size; ++x, p += 4) {
			const float v = shade(x, y);
			for (int k = 0; k < 3; ++k)
				p[k] = uint8_t(std::clamp(Linearize(base[k] * v), 0.f, 1.f) * 255.f + 0.5f);
			p[3] = 255;
		}
	return pixels;
}

} // namespace gamekit
