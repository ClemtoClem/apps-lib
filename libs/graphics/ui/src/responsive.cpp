#include "ui/responsive.hpp"

#include <algorithm>
#include <cmath>

namespace ui {
namespace {

sdl3::FRect NormalizeSafeArea(float width, float height, float dpiScale, sdl3::FRect area) {
	if (area.w <= 0.f || area.h <= 0.f)
		return {0.f, 0.f, width, height};
	// SDL_GetWindowSafeArea renvoie des coordonnées en pixels de la fenêtre ; le reste
	// du Viewport est en points logiques. On ne divise que si l'écart est significatif.
	if (dpiScale > 1.01f && (area.x + area.w > width + 0.5f || area.y + area.h > height + 0.5f)) {
		area.x /= dpiScale;
		area.y /= dpiScale;
		area.w /= dpiScale;
		area.h /= dpiScale;
	}
	const float x = std::clamp(area.x, 0.f, width);
	const float y = std::clamp(area.y, 0.f, height);
	const float w = std::clamp(area.w, 0.f, width - x);
	const float h = std::clamp(area.h, 0.f, height - y);
	if (w <= 0.f || h <= 0.f)
		return {0.f, 0.f, width, height};
	return {x, y, w, h};
}

} // namespace

sdl3::FRect Viewport::Bounds() const noexcept {
	if (safeArea.w > 0.f && safeArea.h > 0.f)
		return safeArea;
	return {0.f, 0.f, width, height};
}

SafeInsets Viewport::Insets() const noexcept {
	const sdl3::FRect b = Bounds();
	return {b.x, b.y, std::max(0.f, width - b.Right()), std::max(0.f, height - b.Bottom())};
}

sdl3::FRect Viewport::BoundedContent(float maxWidth, float maxHeight) const noexcept {
	const sdl3::FRect b = Bounds();
	const float w = maxWidth > 0.f ? std::min(b.w, maxWidth) : b.w;
	const float h = maxHeight > 0.f ? std::min(b.h, maxHeight) : b.h;
	return {b.x + (b.w - w) * 0.5f, b.y + (b.h - h) * 0.5f, w, h};
}

Breakpoint ClassifyBreakpoint(float width, float height, const ViewportConfig &config) {
	const float shortSide = std::min(width, height);
	if (shortSide < config.compactMax)
		return Breakpoint::Compact;
	if (shortSide < config.mediumMax)
		return Breakpoint::Medium;
	return Breakpoint::Expanded;
}

Viewport MakeViewport(float width, float height, float dpiScale, sdl3::FRect safeArea, const ViewportConfig &config) {
	Viewport v;
	v.width = std::max(width, 1.f);
	v.height = std::max(height, 1.f);
	v.dpiScale = dpiScale > 0.f ? dpiScale : 1.f;
	v.pixelWidth = v.width * v.dpiScale;
	v.pixelHeight = v.height * v.dpiScale;
	v.portrait = v.height >= v.width;
	v.breakpoint = ClassifyBreakpoint(v.width, v.height, config);
	v.safeArea = NormalizeSafeArea(v.width, v.height, v.dpiScale, safeArea);

	const float referenceWidth = v.portrait ? config.portraitWidth : config.landscapeWidth;
	const float referenceHeight = v.portrait ? config.portraitHeight : config.landscapeHeight;
	const float fit = std::min(v.width / referenceWidth, v.height / referenceHeight);
	v.scale = std::clamp(std::isfinite(fit) ? fit : 1.f, config.minScale, config.maxScale);
	return v;
}

Viewport DetectViewport(const sdl3::Window &window, const ViewportConfig &config) {
	const sdl3::Point logical = window.GetSize();
	const sdl3::Point physical = window.SizeInPixels();
	const float dpi = window.DisplayScale() > 0.f ? window.DisplayScale() : 1.f;
	sdl3::FRect safe{0.f, 0.f, static_cast<float>(logical.x), static_cast<float>(logical.y)};
	if (const auto area = window.SafeArea())
		safe = {static_cast<float>(area->x), static_cast<float>(area->y), static_cast<float>(area->w), static_cast<float>(area->h)};
	Viewport v = MakeViewport(static_cast<float>(logical.x), static_cast<float>(logical.y), dpi, safe, config);
	if (physical.x > 0 && physical.y > 0) {
		v.pixelWidth = static_cast<float>(physical.x);
		v.pixelHeight = static_cast<float>(physical.y);
	}
	return v;
}

} // namespace ui
