#include "sandbox/render/scene_view.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

#include <sdl3/render/image_ops.hpp>

#include "sandbox/game/session.hpp"

namespace sandbox {

namespace fs = std::filesystem;

sdl3::LinearColor Linear(const modeling::Color &c) noexcept {
	const auto byte = [](float v) { return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
	return sdl3::Srgb(byte(c.r), byte(c.g), byte(c.b));
}

sdl3::Lighting LightingFor(const Document &doc, bool lamps) {
	const EnvironmentSettings &e = doc.Environment();
	sdl3::Lighting lighting;
	const float hour = (e.sunHour - 12.f) / 12.f * math::PI; // 6 h → est, 18 h → ouest
	lighting.sun.direction = math::FVector3{-std::sin(hour), -0.9f + 0.35f * std::abs(std::sin(hour)), -0.45f};
	lighting.sun.intensity = e.sunIntensity;
	lighting.sun.color = Linear(e.sunColor);
	if (const math::FAABB box = doc.Bounds(); box.min.x <= box.max.x) {
		lighting.sun.shadowCenter = box.Center();
		lighting.sun.shadowExtent = std::clamp(box.Extent().Length() * 1.2f, 4.f, 120.f);
	}
	sdl3::Environment &env = lighting.environment;
	env.zenith = Linear(e.zenith);
	env.horizon = Linear(e.horizon);
	env.ground = Linear(e.ground);
	env.intensity = e.ambient;
	env.showSun = false;
	env.background = Linear(e.horizon);
	env.fogColor = Linear(e.fog);
	env.fogDensity = e.fogDensity;
	lighting.exposure = e.exposure;
	if (lamps)
		for (const Entity &ent : doc.Entities())
			if (ent.behavior.light && doc.IsVisible(ent))
				game::AddLamp(ent.behavior, ent.transform, doc.WorldBounds(ent).Center(), lighting);
	return lighting;
}

fs::path MaterialFolder(const std::string &documentPath) { return documentPath.empty() ? fs::path() : fs::path(documentPath).parent_path(); }

std::optional<generator::PatternKind> PatternOf(const modeling::Material &material) noexcept {
	if (material.pattern)
		return material.pattern;
	return material.kind == modeling::MaterialKind::Checker ? std::optional(generator::PatternKind::Checker) : std::nullopt;
}

bool TintedByImage(const modeling::Material &material) noexcept { return material.image.IsEmpty() && PatternOf(material).has_value(); }

MaterialImage BuildMaterialImage(const modeling::Material &material, const fs::path &folder, uint32_t size) {
	MaterialImage out;
	const bool relief = material.bump != 0.f;
	if (!material.image.IsEmpty()) {
		fs::path file(std::string_view(material.image));
		if (file.is_relative())
			file = folder / file;
		auto loaded = sdl3::LoadImageRgba(file);
		if (!loaded) {
			out.error = Phrase("sandbox.msg.detail", file.string(), loaded.Error());
			return out;
		}
		const sdl3::Surface &surface = loaded.Value();
		const int w = surface.GetWidth(), h = surface.GetHeight();
		if (w <= 0 || h <= 0 || w > 8192 || h > 8192) {
			out.error = Phrase("sandbox.msg.pixels.at.most.8192", file.string(), w, h);
			return out;
		}
		out.width = uint32_t(w);
		out.height = uint32_t(h);
		out.rgba.resize(size_t(w) * size_t(h) * 4);
		for (int row = 0; row < h; ++row)
			std::copy_n(surface.Pixels() + size_t(row) * size_t(surface.Pitch()), size_t(w) * 4, out.rgba.data() + size_t(row) * size_t(w) * 4);
		if (relief) // la clarté de l'image sert de hauteur
			for (size_t i = 0; i < out.rgba.size(); i += 4)
				out.rgba[i + 3] = uint8_t((out.rgba[i] * 77 + out.rgba[i + 1] * 150 + out.rgba[i + 2] * 29) >> 8);
		return out;
	}
	const auto kind = PatternOf(material);
	if (!kind)
		return out;
	// Le bruit d'un motif ne dépend pas des couleurs : calculé une seule fois par taille.
	static std::mutex mutex;
	static std::map<std::pair<generator::PatternKind, uint32_t>, generator::Pattern> cache;
	const std::scoped_lock lock(mutex);
	const generator::Pattern &pattern = cache.try_emplace({*kind, size}, *kind, size).first->second;
	const auto vec = [](const modeling::Color &c) { return math::FVector3{c.r, c.g, c.b}; };
	const bool placeholder = !material.pattern; // ancien damier d'attente : noir et violet
	out.rgba = placeholder ? pattern.Colorize({0.05f, 0.05f, 0.12f}, {0.62f, 0.12f, 0.8f}) : pattern.Colorize(vec(material.color), vec(material.accent), relief);
	out.width = out.height = pattern.Size();
	return out;
}

sdl3::Material SurfaceFor(const modeling::Material &src, float opacity) {
	const modeling::Color c = src.color;
	const sdl3::LinearColor tint = TintedByImage(src) ? sdl3::LinearColor{1.f, 1.f, 1.f} : Linear(c);
	sdl3::Material m;
	switch (src.kind) {
	case modeling::MaterialKind::Metal: m = sdl3::Material::Metal(tint, src.roughness); break;
	case modeling::MaterialKind::Glass:
		m = sdl3::Material::Glass(tint, c.a < 1.f ? c.a : 0.35f);
		if (src.roughness != modeling::Material{}.roughness) // valeur d'origine : verre poli
			m.roughness = src.roughness;
		break;
	case modeling::MaterialKind::Emissive: m = sdl3::Material::Emissive(tint, src.strength); break;
	case modeling::MaterialKind::Unlit: m = sdl3::Material::Unlit(tint); break;
	case modeling::MaterialKind::Plastic: m = sdl3::Material::Plastic(tint, src.roughness); break;
	case modeling::MaterialKind::Checker: m = sdl3::Material::Unlit(tint); break;
	case modeling::MaterialKind::Pbr: m = sdl3::Material::Pbr(tint, src.metallic, src.roughness); break;
	}
	m.doubleSided = true; // faces visibles des deux côtés, comme dans SketchUp
	m.bump = src.bump;
	m.opacity = std::min(opacity, src.kind == modeling::MaterialKind::Glass ? m.opacity : c.a);
	if (m.opacity < 1.f)
		m.castShadow = false;
	return m;
}

} // namespace sandbox
