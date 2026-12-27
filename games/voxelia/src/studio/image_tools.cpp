// Dessin et cartes sur image RGBA (voir image_tools.hpp).
#include "voxelia/studio/image_tools.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace voxelia::studio {

namespace {

uint8_t Byte(float v) { return uint8_t(std::lround(std::clamp(v, 0.f, 255.f))); }
float Luminance(const Pixel &p) { return 0.299f * float(p[0]) + 0.587f * float(p[1]) + 0.114f * float(p[2]); }
int Wrap(int v, int n) { return ((v % n) + n) % n; }

template <typename Fn> void Each(const Region &r, Fn &&fn) {
	for (int y = r.y0; y <= r.y1; ++y)
		for (int x = r.x0; x <= r.x1; ++x)
			fn(x, y);
}

/// Pinceau carré, centré comme celui du crayon.
void Dab(Bitmap image, const Region &clip, int x, int y, int size, const Pixel &color) {
	for (int dy = 0; dy < size; ++dy)
		for (int dx = 0; dx < size; ++dx)
			if (const int px = x + dx - size / 2, py = y + dy - size / 2; clip.Contains(px, py))
				image.Set(px, py, color);
}

void Hsv(const float rgb[3], float &h, float &s, float &v) {
	const float mx = std::max({rgb[0], rgb[1], rgb[2]}), mn = std::min({rgb[0], rgb[1], rgb[2]}), d = mx - mn;
	v = mx;
	s = mx > 0.f ? d / mx : 0.f;
	h = 0.f;
	if (d > 0.f)
		h = mx == rgb[0] ? std::fmod((rgb[1] - rgb[2]) / d + 6.f, 6.f) : mx == rgb[1] ? (rgb[2] - rgb[0]) / d + 2.f : (rgb[0] - rgb[1]) / d + 4.f;
	h *= 60.f;
}

void Rgb(float h, float s, float v, float rgb[3]) {
	const float c = v * s, x = c * (1.f - std::fabs(std::fmod(h / 60.f, 2.f) - 1.f)), m = v - c;
	const int k = int(h / 60.f) % 6;
	const float table[6][3] = {{c, x, 0}, {x, c, 0}, {0, c, x}, {0, x, c}, {x, 0, c}, {c, 0, x}};
	for (int i = 0; i < 3; ++i)
		rgb[i] = table[k][i] + m;
}

} // namespace

Pixel Bitmap::Get(int x, int y) const noexcept {
	Pixel p;
	std::memcpy(p.data(), data + (size_t(y) * size_t(width) + size_t(x)) * 4, 4);
	return p;
}
void Bitmap::Set(int x, int y, const Pixel &p) noexcept { std::memcpy(data + (size_t(y) * size_t(width) + size_t(x)) * 4, p.data(), 4); }

Region RegionBetween(int ax, int ay, int bx, int by, const Bitmap &image) noexcept {
	return {std::max(0, std::min(ax, bx)), std::max(0, std::min(ay, by)), std::min(image.width - 1, std::max(ax, bx)), std::min(image.height - 1, std::max(ay, by))};
}
Region WholeImage(const Bitmap &image) noexcept { return {0, 0, image.width - 1, image.height - 1}; }

void DrawShape(Bitmap image, const Region &clip, ImageShape shape, int ax, int ay, int bx, int by, int size, bool filled, const Pixel &color) {
	size = std::max(1, size);
	if (shape == ImageShape::Line) { // Bresenham
		const int dx = std::abs(bx - ax), dy = -std::abs(by - ay), sx = ax < bx ? 1 : -1, sy = ay < by ? 1 : -1;
		for (int x = ax, y = ay, e = dx + dy;;) {
			Dab(image, clip, x, y, size, color);
			if (x == bx && y == by)
				return;
			const int e2 = 2 * e;
			if (e2 >= dy) {
				e += dy;
				x += sx;
			}
			if (e2 <= dx) {
				e += dx;
				y += sy;
			}
		}
	}
	const int x0 = std::min(ax, bx), x1 = std::max(ax, bx), y0 = std::min(ay, by), y1 = std::max(ay, by);
	const float cx = float(x0 + x1) * 0.5f, cy = float(y0 + y1) * 0.5f, rx = float(x1 - x0) * 0.5f + 0.5f, ry = float(y1 - y0) * 0.5f + 0.5f;
	const auto inside = [&](int x, int y, float inset) {
		if (shape == ImageShape::Rectangle) {
			const int k = int(inset);
			return x >= x0 + k && x <= x1 - k && y >= y0 + k && y <= y1 - k;
		}
		const float ex = rx - inset, ey = ry - inset;
		if (ex <= 0.f || ey <= 0.f)
			return false;
		const float u = (float(x) - cx) / ex, v = (float(y) - cy) / ey;
		return u * u + v * v <= 1.f;
	};
	for (int y = std::max(y0, clip.y0); y <= std::min(y1, clip.y1); ++y)
		for (int x = std::max(x0, clip.x0); x <= std::min(x1, clip.x1); ++x)
			if (inside(x, y, 0.f) && (filled || !inside(x, y, float(size))))
				image.Set(x, y, color);
}

void DrawGradient(Bitmap image, const Region &clip, int ax, int ay, int bx, int by, bool radial, const Pixel &from, const Pixel &to) {
	const float dx = float(bx - ax), dy = float(by - ay), length2 = dx * dx + dy * dy;
	Each(clip, [&](int x, int y) {
		const float px = float(x - ax), py = float(y - ay);
		const float t = length2 <= 0.f ? 0.f : std::clamp(radial ? std::sqrt((px * px + py * py) / length2) : (px * dx + py * dy) / length2, 0.f, 1.f);
		Pixel p;
		for (size_t k = 0; k < 4; ++k)
			p[k] = Byte(float(from[k]) + (float(to[k]) - float(from[k])) * t);
		image.Set(x, y, p);
	});
}

void Shade(Bitmap image, const Region &clip, int x, int y, int size, int amount) {
	for (int dy = 0; dy < size; ++dy)
		for (int dx = 0; dx < size; ++dx) {
			const int px = x + dx - size / 2, py = y + dy - size / 2;
			if (!clip.Contains(px, py))
				continue;
			Pixel p = image.Get(px, py);
			for (size_t k = 0; k < 3; ++k)
				p[k] = Byte(float(p[k]) + float(amount));
			image.Set(px, py, p);
		}
}

int ReplaceColor(Bitmap image, const Region &clip, const Pixel &from, const Pixel &to) {
	int n = 0;
	Each(clip, [&](int x, int y) {
		if (image.Get(x, y) == from) {
			image.Set(x, y, to);
			++n;
		}
	});
	return n;
}

void Adjust(Bitmap image, const Region &clip, const Adjustment &a) {
	if (a.Neutral())
		return;
	const float gain = a.contrast >= 0.f ? 1.f + a.contrast * 2.f : 1.f + a.contrast;
	Each(clip, [&](int x, int y) {
		Pixel p = image.Get(x, y);
		float rgb[3], h, s, v;
		for (int k = 0; k < 3; ++k)
			rgb[k] = std::clamp((float(p[size_t(k)]) / 255.f - 0.5f) * gain + 0.5f + a.brightness, 0.f, 1.f);
		Hsv(rgb, h, s, v);
		Rgb(std::fmod(h + a.hue + 720.f, 360.f), std::clamp(s * (1.f + a.saturation), 0.f, 1.f), v, rgb);
		for (int k = 0; k < 3; ++k)
			p[size_t(k)] = Byte(rgb[k] * 255.f);
		image.Set(x, y, p);
	});
}

void ApplyFilter(Bitmap image, const Region &clip, ImageFilter filter, uint32_t seed) {
	std::vector<uint8_t> copy(image.data, image.data + size_t(image.width) * size_t(image.height) * 4);
	const Bitmap source{copy.data(), image.width, image.height};
	uint32_t random = seed * 2654435761u + 1u;
	Each(clip, [&](int x, int y) {
		Pixel p = source.Get(x, y);
		switch (filter) {
		case ImageFilter::Invert:
			for (size_t k = 0; k < 3; ++k)
				p[k] = uint8_t(255 - p[k]);
			break;
		case ImageFilter::Grayscale: p[0] = p[1] = p[2] = Byte(Luminance(p)); break;
		case ImageFilter::Blur:
		case ImageFilter::Sharpen: {
			float sum[4] = {}, weight = 0.f; // couleurs pondérées par l'opacité : pas de halo noir
			for (int dy = -1; dy <= 1; ++dy)
				for (int dx = -1; dx <= 1; ++dx) {
					const Pixel q = source.Get(Wrap(x + dx, image.width), Wrap(y + dy, image.height));
					for (int k = 0; k < 3; ++k)
						sum[k] += float(q[size_t(k)]) * float(q[3]);
					sum[3] += float(q[3]);
					weight += 1.f;
				}
			if (filter == ImageFilter::Blur) {
				if (sum[3] > 0.f)
					for (int k = 0; k < 3; ++k)
						p[size_t(k)] = Byte(sum[k] / sum[3]);
				p[3] = Byte(sum[3] / weight);
			} else if (sum[3] > 0.f) {
				for (int k = 0; k < 3; ++k)
					p[size_t(k)] = Byte(float(p[size_t(k)]) * 2.f - sum[k] / sum[3]);
			}
			break;
		}
		case ImageFilter::Noise: {
			random = random * 1664525u + 1013904223u;
			const float d = (float(random >> 24) / 255.f - 0.5f) * 32.f;
			for (size_t k = 0; k < 3; ++k)
				p[k] = Byte(float(p[k]) + d);
			break;
		}
		case ImageFilter::FlipX: p = source.Get(clip.x0 + clip.x1 - x, y); break;
		case ImageFilter::FlipY: p = source.Get(x, clip.y0 + clip.y1 - y); break;
		case ImageFilter::Tile: p = source.Get(clip.x0 + Wrap(x - clip.x0 + clip.Width() / 2, clip.Width()), clip.y0 + Wrap(y - clip.y0 + clip.Height() / 2, clip.Height())); break;
		case ImageFilter::Count: break;
		}
		image.Set(x, y, p);
	});
}

std::vector<uint8_t> Rotated(const Bitmap &image) {
	std::vector<uint8_t> out(size_t(image.width) * size_t(image.height) * 4);
	const Bitmap turned{out.data(), image.height, image.width};
	for (int y = 0; y < image.height; ++y)
		for (int x = 0; x < image.width; ++x)
			Bitmap(turned).Set(image.height - 1 - y, x, image.Get(x, y));
	return out;
}

std::vector<uint8_t> HeightFromColor(const Bitmap &image, bool invert) {
	std::vector<uint8_t> out(size_t(image.width) * size_t(image.height) * 4);
	Bitmap map{out.data(), image.width, image.height};
	float low = 255.f, high = 0.f;
	Each(WholeImage(image), [&](int x, int y) {
		if (const Pixel p = image.Get(x, y); p[3]) {
			low = std::min(low, Luminance(p));
			high = std::max(high, Luminance(p));
		}
	});
	const float scale = high > low ? 255.f / (high - low) : 0.f;
	Each(WholeImage(image), [&](int x, int y) {
		const Pixel p = image.Get(x, y);
		const float h = p[3] ? (scale > 0.f ? (Luminance(p) - low) * scale : 128.f) : 0.f;
		const uint8_t v = Byte(invert && p[3] ? 255.f - h : h);
		map.Set(x, y, {v, v, v, 255});
	});
	return out;
}

std::vector<uint8_t> NormalFromHeight(const Bitmap &height, float strength) {
	std::vector<uint8_t> out(size_t(height.width) * size_t(height.height) * 4);
	Bitmap map{out.data(), height.width, height.height};
	const auto at = [&](int x, int y) { return Luminance(height.Get(Wrap(x, height.width), Wrap(y, height.height))) / 255.f; };
	Each(WholeImage(height), [&](int x, int y) {
		const float dx = (at(x - 1, y) - at(x + 1, y)) * strength, dy = (at(x, y + 1) - at(x, y - 1)) * strength;
		const float n = 1.f / std::sqrt(dx * dx + dy * dy + 1.f);
		map.Set(x, y, {Byte((dx * n * 0.5f + 0.5f) * 255.f), Byte((dy * n * 0.5f + 0.5f) * 255.f), Byte((n * 0.5f + 0.5f) * 255.f), 255});
	});
	return out;
}

std::vector<uint8_t> OcclusionFromHeight(const Bitmap &height, float strength) {
	std::vector<uint8_t> out(size_t(height.width) * size_t(height.height) * 4);
	Bitmap map{out.data(), height.width, height.height};
	const auto at = [&](int x, int y) { return Luminance(height.Get(Wrap(x, height.width), Wrap(y, height.height))) / 255.f; };
	Each(WholeImage(height), [&](int x, int y) {
		const float here = at(x, y);
		float hidden = 0.f, weight = 0.f;
		for (int dy = -2; dy <= 2; ++dy)
			for (int dx = -2; dx <= 2; ++dx) {
				if (dx == 0 && dy == 0)
					continue;
				const float w = 1.f / std::sqrt(float(dx * dx + dy * dy));
				hidden += std::max(0.f, at(x + dx, y + dy) - here) * w;
				weight += w;
			}
		const uint8_t v = Byte(255.f * (1.f - std::clamp(hidden / weight * strength, 0.f, 1.f)));
		map.Set(x, y, {v, v, v, 255});
	});
	return out;
}

std::vector<uint8_t> DepthFromModel(const voxel::Model &model, voxel::BoxFace side, int width, int height) {
	std::vector<uint8_t> out(size_t(width) * size_t(height) * 4, 0);
	std::vector<voxel::ModelQuad> quads;
	voxel::BuildQuads(model, {}, quads);
	if (quads.empty() || width <= 0 || height <= 0)
		return out;
	// Axes de l'image : droite (u) et bas (v) tels qu'on les voit en regardant la face ; d : vers l'observateur.
	const int axis = int(side) / 2;
	const float toward = int(side) % 2 == 0 ? 1.f : -1.f;
	const auto project = [&](const math::FVector3 &p) -> math::FVector3 {
		switch (axis) {
		case 0: return {-p.z * toward, -p.y, p.x * toward};
		case 1: return {p.x, p.z * toward, p.y * toward};
		default: return {p.x * toward, -p.y, p.z * toward};
		}
	};
	math::FVector3 lo(std::numeric_limits<float>::max()), hi(std::numeric_limits<float>::lowest());
	for (const voxel::ModelQuad &q : quads)
		for (const math::FVector3 &p : q.p) {
			const math::FVector3 s = project(p);
			for (int k = 0; k < 3; ++k) {
				lo[k] = std::min(lo[k], s[k]);
				hi[k] = std::max(hi[k], s[k]);
			}
		}
	// Même échelle sur les deux axes, modèle centré.
	const float scale = std::min(float(width) / std::max(1e-4f, hi.x - lo.x), float(height) / std::max(1e-4f, hi.y - lo.y));
	const float ox = (float(width) - (hi.x - lo.x) * scale) * 0.5f, oy = (float(height) - (hi.y - lo.y) * scale) * 0.5f;
	std::vector<float> depth(size_t(width) * size_t(height), std::numeric_limits<float>::lowest());
	const auto triangle = [&](math::FVector3 a, math::FVector3 b, math::FVector3 c) {
		for (math::FVector3 *p : {&a, &b, &c}) {
			p->x = (p->x - lo.x) * scale + ox;
			p->y = (p->y - lo.y) * scale + oy;
		}
		const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
		if (std::fabs(area) < 1e-6f)
			return;
		const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x})))), x1 = std::min(width - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
		const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y})))), y1 = std::min(height - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
		for (int y = y0; y <= y1; ++y)
			for (int x = x0; x <= x1; ++x) {
				const float px = float(x) + 0.5f, py = float(y) + 0.5f;
				const float w1 = ((px - a.x) * (c.y - a.y) - (py - a.y) * (c.x - a.x)) / area, w2 = ((b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x)) / area;
				if (w1 < -1e-4f || w2 < -1e-4f || w1 + w2 > 1.0001f)
					continue;
				float &d = depth[size_t(y) * size_t(width) + size_t(x)];
				d = std::max(d, a.z + (b.z - a.z) * w1 + (c.z - a.z) * w2);
			}
	};
	for (const voxel::ModelQuad &q : quads) {
		const math::FVector3 a = project(q.p[0]), b = project(q.p[1]), c = project(q.p[2]), d = project(q.p[3]);
		triangle(a, b, c);
		triangle(a, c, d);
	}
	Bitmap map{out.data(), width, height};
	const float range = hi.z - lo.z;
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x)
			if (const float d = depth[size_t(y) * size_t(width) + size_t(x)]; d > std::numeric_limits<float>::lowest()) {
				const uint8_t v = range > 1e-5f ? Byte((d - lo.z) / range * 255.f) : uint8_t(255);
				map.Set(x, y, {v, v, v, 255});
			}
	return out;
}

} // namespace voxelia::studio
