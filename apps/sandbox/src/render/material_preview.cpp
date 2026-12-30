#include "sandbox/render/material_preview.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "sandbox/render/scene_view.hpp"

namespace sandbox {

namespace {

using math::FVector3;

FVector3 Mul(const FVector3 &a, const FVector3 &b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
FVector3 Mix(const FVector3 &a, const FVector3 &b, float t) { return a + (b - a) * t; }

/// Studio imaginaire : sol sombre, horizon clair, plafond doux et une grande fenêtre.
FVector3 Studio(const FVector3 &d, float roughness) {
	const float up = std::clamp(d.y * 0.5f + 0.5f, 0.f, 1.f);
	const FVector3 sky = d.y > 0.f ? Mix({0.62f, 0.66f, 0.72f}, {0.24f, 0.30f, 0.42f}, std::sqrt(d.y)) : Mix({0.30f, 0.29f, 0.28f}, {0.07f, 0.07f, 0.08f}, std::sqrt(-d.y));
	const FVector3 mean = Mix({0.12f, 0.12f, 0.12f}, {0.50f, 0.54f, 0.60f}, up);
	const FVector3 window = FVector3{-0.55f, 0.62f, 0.56f};
	const float edge = std::lerp(0.93f, 0.35f, roughness), soft = std::lerp(0.02f, 0.6f, roughness);
	const float light = std::clamp((d.Dot(window) - edge) / soft, 0.f, 1.f) * std::lerp(5.f, 0.6f, roughness);
	return Mix(sky, mean, roughness) + FVector3{light, light * 0.97f, light * 0.9f};
}

uint8_t ToByte(float linear) {
	const float c = std::clamp(linear, 0.f, 1.f);
	const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
	return uint8_t(s * 255.f + 0.5f);
}

} // namespace

Picture MaterialPreview(const modeling::Material &material, const std::filesystem::path &folder, int size) {
	constexpr int kSub = 2;
	const sdl3::Material surface = SurfaceFor(material);
	const MaterialImage image = BuildMaterialImage(material, folder, 128);
	std::array<float, 256> linear;
	for (size_t i = 0; i < linear.size(); ++i)
		linear[i] = sdl3::Srgb(uint8_t(i), 0, 0).x;
	const auto texel = [&](float u, float v) -> std::pair<FVector3, float> {
		if (image.Empty())
			return {{1.f, 1.f, 1.f}, 0.f};
		const size_t x = std::min(size_t((u - std::floor(u)) * float(image.width)), size_t(image.width - 1));
		const size_t y = std::min(size_t((v - std::floor(v)) * float(image.height)), size_t(image.height - 1));
		const uint8_t *p = image.rgba.data() + (y * image.width + x) * 4;
		return {{linear[p[0]], linear[p[1]], linear[p[2]]}, float(p[3]) / 255.f};
	};
	Picture out{size, size, std::vector<uint8_t>(size_t(size) * size_t(size) * 4, 0)};
	const float radius = 0.94f;
	for (int py = 0; py < size; ++py)
		for (int px = 0; px < size; ++px) {
			FVector3 sum{};
			float cover = 0.f;
			for (int s = 0; s < kSub * kSub; ++s) {
				const float x = ((float(px) + (float(s % kSub) + 0.5f) / kSub) / float(size) * 2.f - 1.f) / radius;
				const float y = (1.f - (float(py) + (float(s / kSub) + 0.5f) / kSub) / float(size) * 2.f) / radius;
				const float r2 = x * x + y * y;
				if (r2 >= 1.f)
					continue;
				FVector3 n{x, y, std::sqrt(1.f - r2)};
				// Une répétition du motif couvre un quart de tour : assez grand pour être reconnu.
				const float u = std::atan2(n.x, n.z) / (math::PI * 0.5f), v = -std::asin(std::clamp(n.y, -1.f, 1.f)) / (math::PI * 0.5f);
				const auto [tex, height] = texel(u, v);
				if (surface.bump != 0.f && !image.Empty()) { // pente du relief, exagérée pour rester lisible
					const float step = 1.f / float(image.width);
					const float strength = std::copysign(std::min(std::abs(surface.bump) * 60.f, 1.5f), surface.bump);
					n.x -= (texel(u + step, v).second - height) * strength;
					n.y += (texel(u, v + step).second - height) * strength;
					n = n.Normalized();
				}
				const FVector3 base = Mul(surface.color, tex);
				FVector3 color;
				float alpha = 1.f;
				if (surface.unlit) {
					color = base;
				} else {
					const FVector3 key = FVector3{-0.55f, 0.62f, 0.56f};
					const float ndl = std::max(0.f, n.Dot(key)), ndv = std::max(1e-3f, n.z);
					const FVector3 diffuse = Mul(base, FVector3{1.f, 0.97f, 0.92f} * (ndl * 0.95f) + Studio(n, 1.f) * 0.55f) * (1.f - surface.metallic);
					const FVector3 f0 = Mix({0.04f, 0.04f, 0.04f}, base, surface.metallic);
					const float grazing = std::pow(1.f - ndv, 5.f) * (1.f - surface.roughness * 0.7f);
					const FVector3 fresnel = Mix(f0, {1.f, 1.f, 1.f}, grazing);
					const FVector3 mirror = n * (2.f * n.z) - FVector3{0.f, 0.f, 1.f};
					color = diffuse + Mul(Studio(mirror, surface.roughness), fresnel);
					const FVector3 glow = Mul(surface.emissive, tex);
					color += glow * std::min(1.f, 1.6f / std::max({glow.x, glow.y, glow.z, 1e-3f}));
					alpha = std::clamp(surface.opacity + fresnel.x * (1.f - surface.opacity), 0.f, 1.f);
				}
				sum += color * alpha;
				cover += alpha;
			}
			if (cover <= 0.f)
				continue;
			uint8_t *p = out.rgba.data() + (size_t(py) * size_t(size) + size_t(px)) * 4;
			p[0] = ToByte(sum.x / cover);
			p[1] = ToByte(sum.y / cover);
			p[2] = ToByte(sum.z / cover);
			p[3] = uint8_t(std::clamp(cover / float(kSub * kSub), 0.f, 1.f) * 255.f + 0.5f);
		}
	return out;
}

} // namespace sandbox
