#include "sdl3/render/canvas.hpp"
#include "sdl3/io/filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <mutex>

#include <SDL3/SDL.h>

#include <core/log.hpp>
#include <core/string.hpp>
#include <diagnostics/trace.hpp>

namespace sdl3 {

namespace {
constexpr int kAtlasSize = 1024, kMaxAtlasSize = 4096;

constexpr float Pi() noexcept { return 3.14159265358979f; }

std::mutex gIconMutex;
std::vector<char32_t> &IconCodepoints() {
	static std::vector<char32_t> icons;
	return icons;
}

sdl3::FColor ToF(Color c) { return sdl3::FColor{float(c.r) / 255.f, float(c.g) / 255.f, float(c.b) / 255.f, float(c.a) / 255.f}; }
} // namespace

Color MixColor(Color a, Color b, float t) noexcept {
	auto m = [t](uint8_t x, uint8_t y) { return static_cast<uint8_t>(std::lround(float(x) + (float(y) - float(x)) * t)); };
	return Color{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

void Canvas::RegisterIcons(std::initializer_list<char32_t> codepoints) {
	std::scoped_lock lock(gIconMutex);
	auto &v = IconCodepoints();
	for (char32_t c : codepoints)
		if (std::ranges::find(v, c) == v.end())
			v.push_back(c);
}

namespace {
/// Enregistre une icône ; vrai si elle était nouvelle (absente des pages déjà construites).
bool RegisterIcon(char32_t cp) {
	std::scoped_lock lock(gIconMutex);
	auto &v = IconCodepoints();
	if (std::ranges::find(v, cp) != v.end())
		return false;
	v.push_back(cp);
	return true;
}
} // namespace

Canvas::Canvas() = default;
Canvas::~Canvas() = default;

bool Canvas::Init(sdl3::Renderer &renderer, const CanvasFontSet &fonts, float scale) {
	m_renderer = &renderer;
	m_scale = scale;
	auto ttf = sdl3::TtfContext::Create();
	if (!ttf) {
		core::log::Error("SDL_ttf : {}", ttf.Error());
		return false;
	}
	m_ttf.emplace(std::move(ttf.Value()));
	auto usable = [](const std::string &p) { return !p.empty() && sdl3::Font::Open(String(p), 12.f).IsOk(); };
	const CanvasFontSet defaults = DefaultFontSet();
	m_paths[0] = usable(fonts.regular) ? fonts.regular : defaults.regular;
	if (m_paths[0].empty()) {
		core::log::Error("aucune police TTF trouvée");
		return false;
	}
	const auto choose = [&](const std::string &wanted, const std::string &other) { return usable(wanted) ? wanted : other.empty() ? m_paths[0] : other; };
	m_paths[1] = choose(fonts.bold, DeriveBold(m_paths[0]));
	m_paths[2] = choose(fonts.mono, defaults.mono);
	m_paths[3] = usable(fonts.icons) ? fonts.icons : defaults.icons;
	return Page(CanvasFont::Regular, 16.f) != nullptr;
}

void Canvas::AddFallbackFont(const std::string &path, int face, const std::string &bold) {
	FallbackFont added{path, face, bold};
	if (path.empty() || std::ranges::find(m_fallbacks, added) != m_fallbacks.end())
		return;
	m_fallbacks.push_back(std::move(added));
	m_glyphsDirty = true; // caractères déjà cherchés : à rastériser avec cette police
}

const FallbackFont *Canvas::Fallback(size_t index) const {
	if (index < m_fallbacks.size())
		return &m_fallbacks[index];
	const std::vector<FallbackFont> &chain = FallbackChain();
	index -= m_fallbacks.size();
	return index < chain.size() ? &chain[index] : nullptr;
}

CanvasFont Canvas::AddFont(const std::string &path) {
	for (size_t i = 4; i < m_paths.size(); ++i)
		if (m_paths[i] == path)
			return CanvasFont(i);
	if (m_paths.size() >= 254 || path.empty() || !sdl3::Font::Open(String(path), 12.f).IsOk())
		return CanvasFont::Regular;
	m_paths.push_back(path);
	return CanvasFont(m_paths.size() - 1);
}

void Canvas::SetScale(float scale) {
	if (scale != m_scale) {
		m_scale = scale;
		++m_metricsVersion;
		m_pages.clear(); // les pages sont rastérisées à la taille physique
		m_current = nullptr;
	}
}

Canvas::CanvasFontPage *Canvas::Page(CanvasFont font, float logicalSize) {
	if (font == CanvasFont::Icons && m_paths[3].empty())
		return nullptr;
	const int px = std::clamp(static_cast<int>(std::lround(logicalSize * m_scale)), 6, 160);
	const int key = int(font) * 1000 + px;
	if (auto it = m_pages.find(key); it != m_pages.end())
		return it->second.get();
	auto page = std::make_unique<CanvasFontPage>();
	page->font = font;
	page->pixelSize = px;
	if (!BuildPage(*page))
		return nullptr;
	CanvasFontPage *raw = page.get();
	m_pages.emplace(key, std::move(page));
	return raw;
}

std::optional<Canvas::Glyph> Canvas::AddGlyph(CanvasFontPage &page, sdl3::Font &face, uint32_t cp, float dy, sdl3::Surface *surface) {
	if (!face.HasGlyph(cp))
		return std::nullopt;
	auto metrics = face.GlyphMetricsOf(cp);
	if (!metrics)
		return std::nullopt;
	Glyph g{};
	g.advance = float(metrics->advance);
	g.dy = dy;
	if (cp == U' ' || cp == 0xA0 || cp == 0x3000)
		return g;
	std::string utf8;
	unicode::AppendUtf8(utf8, cp);
	auto surf = face.RenderBlended(String(utf8), sdl3::Color{255, 255, 255, 255});
	if (!surf)
		return std::nullopt;
	const int w = surf.Value().GetWidth(), h = surf.Value().GetHeight(), size = page.atlasSize;
	if (page.penX + w + 2 > size) {
		page.penX = 0;
		page.penY += page.rowH + 2;
		page.rowH = 0;
	}
	if (page.penY + h > size || w + 2 > size) {
		// Atlas plein : page plus grande à la prochaine image (vidée si elle est déjà au maximum).
		m_atlasSizes[int(page.font) * 1000 + page.pixelSize] = std::min(size * 2, kMaxAtlasSize);
		return std::nullopt;
	}
	SDL_Rect dst{page.penX, page.penY, w, h};
	if (surface) {
		SDL_SetSurfaceBlendMode(surf.Value().Get(), SDL_BLENDMODE_NONE);
		SDL_BlitSurface(surf.Value().Get(), nullptr, surface->Get(), &dst);
	} else {
		SDL_Surface *rgba = SDL_ConvertSurface(surf.Value().Get(), SDL_PIXELFORMAT_RGBA32);
		if (!rgba)
			return std::nullopt;
		// Région neuve de l'atlas : les quads déjà en attente ne la lisent pas.
		SDL_UpdateTexture(page.atlas->Get(), &dst, rgba->pixels, rgba->pitch);
		SDL_DestroySurface(rgba);
	}
	g.u0 = float(page.penX) / float(size);
	g.v0 = float(page.penY) / float(size);
	g.u1 = float(page.penX + w) / float(size);
	g.v1 = float(page.penY + h) / float(size);
	g.w = float(w);
	g.h = float(h);
	page.penX += w + 2;
	page.rowH = std::max(page.rowH, h);
	return g;
}

bool Canvas::BuildPage(CanvasFontPage &page) {
	DIAG_ZONE("Canvas::BuildPage");
	const size_t fontIndex = static_cast<size_t>(page.font);
	auto font = sdl3::Font::Open(String(m_paths[fontIndex]), float(page.pixelSize));
	if (!font) {
		core::log::Error("police {} : {}", m_paths[fontIndex], font.Error());
		return false;
	}
	page.font0.emplace(std::move(font.Value()));
	if (const auto it = m_atlasSizes.find(int(page.font) * 1000 + page.pixelSize); it != m_atlasSizes.end())
		page.atlasSize = it->second;
	auto atlasSurf = sdl3::Surface::Create(page.atlasSize, page.atlasSize, sdl3::PixelFormat::RGBA32);
	if (!atlasSurf)
		return false;
	sdl3::Surface &atlas = atlasSurf.Value();
	SDL_FillSurfaceRect(atlas.Get(), nullptr, 0);
	const int whiteSize = 4 * page.atlasSize / kAtlasSize; // même coordonnée (kWhiteUV) quelle que soit la taille
	const SDL_Rect white{0, 0, whiteSize, whiteSize};	   // texel blanc commun à toutes les pages
	SDL_FillSurfaceRect(atlas.Get(), &white, SDL_MapSurfaceRGBA(atlas.Get(), 255, 255, 255, 255));
	page.lineHeight = float(page.font0->Height());
	page.penX = whiteSize + 2;
	page.rowH = whiteSize;
	if (page.font == CanvasFont::Icons) {
		std::vector<char32_t> icons;
		{
			std::scoped_lock lock(gIconMutex);
			icons = IconCodepoints();
		}
		for (char32_t cp : icons)
			if (auto g = AddGlyph(page, *page.font0, uint32_t(cp), 0.f, &atlas))
				page.extra.InsertOrAssign(uint32_t(cp), *g);
	} else {
		for (uint32_t cp = 32; cp < 256; ++cp) {
			if (cp >= 127 && cp < 160)
				continue;
			if (auto g = AddGlyph(page, *page.font0, cp, 0.f, &atlas))
				page.latin[cp] = *g;
		}
	}
	auto tex = sdl3::Texture::CreateFromSurface(*m_renderer, atlas);
	if (!tex)
		return false;
	tex.Value().SetBlendMode(sdl3::BlendMode::BLEND);
	tex.Value().SetScaleMode(SDL_SCALEMODE_LINEAR);
	page.atlas.emplace(std::move(tex.Value()));
	return true;
}

const Canvas::Glyph *Canvas::FindGlyph(CanvasFontPage &page, uint32_t cp) {
	if (cp < 256 && page.font != CanvasFont::Icons)
		return page.latin[cp].advance > 0 ? &page.latin[cp] : &page.latin[uint32_t('?')];
	if (const Glyph *g = page.extra.Find(cp))
		return g;
	if (page.font == CanvasFont::Icons)
		return nullptr;
	const Glyph *unknown = &page.latin[uint32_t('?')];
	if (page.missing.contains(cp) || !page.atlas)
		return unknown;
	// Premier passage de ce caractère : ajouté à l'atlas existant (police du texte, puis replis
	// ouverts à la même taille, lignes de base alignées).
	const int key = int(page.font) * 1000 + page.pixelSize;
	const auto full = [&] {
		const auto it = m_atlasSizes.find(key);
		return it != m_atlasSizes.end() && (it->second > page.atlasSize || page.penY + page.rowH > page.atlasSize);
	};
	std::optional<Glyph> g = AddGlyph(page, *page.font0, cp, 0.f, nullptr);
	for (size_t f = 0; !g && !full(); ++f) {
		const FallbackFont *fallback = Fallback(f);
		if (!fallback)
			break;
		if (page.fallbacks.size() <= f)
			page.fallbacks.resize(f + 1);
		if (!page.fallbacks[f]) {
			const bool bold = page.font == CanvasFont::Bold && !fallback->bold.empty();
			auto opened = sdl3::Font::OpenFace(String(bold ? fallback->bold : fallback->path), float(page.pixelSize), fallback->face);
			if (!opened)
				continue;
			page.fallbacks[f].emplace(std::move(opened.Value()));
		}
		g = AddGlyph(page, *page.fallbacks[f], cp, float(page.font0->Ascent() - page.fallbacks[f]->Ascent()), nullptr);
	}
	if (g) {
		page.extra.InsertOrAssign(cp, *g);
		return page.extra.Find(cp);
	}
	page.missing.insert(cp);
	return unknown;
}

void Canvas::Begin() {
	if (m_iconsDirty) { // icônes nouvelles : les pages d'icônes seront refaites avec elles
		std::erase_if(m_pages, [](const auto &entry) { return entry.second->font == CanvasFont::Icons; });
		m_iconsDirty = false;
	}
	if (m_languageVersion != TextLanguageVersion()) {
		m_languageVersion = TextLanguageVersion();
		m_glyphsDirty = true;
	}
	if (m_glyphsDirty) { // autres polices de repli : pages de texte refaites à la demande
		std::erase_if(m_pages, [](const auto &entry) { return entry.second->font != CanvasFont::Icons; });
		m_glyphsDirty = false;
		++m_metricsVersion;
	}
	for (auto it = m_pages.begin(); it != m_pages.end();) { // pages pleines : refaites plus grandes
		const auto size = m_atlasSizes.find(it->first);
		const CanvasFontPage &page = *it->second;
		const bool full = size != m_atlasSizes.end() && (size->second > page.atlasSize || page.penY + page.rowH > page.atlasSize);
		m_metricsVersion += full;
		it = full ? m_pages.erase(it) : std::next(it);
	}
	m_width = float(m_renderer->GetOutputWidth()) / m_scale;
	m_height = float(m_renderer->GetOutputHeight()) / m_scale;
	m_drawCalls = 0;
	m_transform = {};
	m_transforms.clear();
	m_vertices.clear();
	m_indices.clear();
	m_current = nullptr;
	m_atlasCurrent = false;
	EnsureSolidTexture();
}

void Canvas::End() {
	Flush();
	m_renderer->ClearClipRect();
	m_clips.clear();
}

void Canvas::EnsureSolidTexture() {
	if (m_current && m_atlasCurrent)
		return;
	if (CanvasFontPage *p = Page(CanvasFont::Regular, 16.f); p && p->atlas) {
		UseTexture(&*p->atlas);
		m_atlasCurrent = true;
	}
}

void Canvas::Flush() {
	if (m_indices.empty() || !m_current)
		return;
	m_renderer->RenderGeometry(*m_current, m_vertices, m_indices);
	++m_drawCalls;
	m_vertices.clear();
	m_indices.clear();
}

void Canvas::UseTexture(sdl3::Texture *tex) {
	if (tex == m_current)
		return;
	Flush();
	m_current = tex;
}

FPoint Canvas::Transform(float x, float y) const noexcept {
	const Affine &t = m_transform;
	return {t.a * x + t.c * y + t.tx, t.b * x + t.d * y + t.ty};
}

FPoint Canvas::Physical(float x, float y) const noexcept {
	const FPoint p = Transform(x, y);
	return {p.x * m_scale, p.y * m_scale};
}

void Canvas::PushRotation(float degrees, float cx, float cy) {
	m_transforms.push_back(m_transform);
	const double r = double(degrees) * std::numbers::pi / 180.0;
	const float co = float(std::cos(r)), si = float(std::sin(r));
	// R(p) = c + rot(p − c), puis la transformation courante.
	const Affine rot{co, si, -si, co, cx - co * cx + si * cy, cy - si * cx - co * cy};
	const Affine &t = m_transform;
	m_transform = {t.a * rot.a + t.c * rot.b, t.b * rot.a + t.d * rot.b, t.a * rot.c + t.c * rot.d, t.b * rot.c + t.d * rot.d,
				   t.a * rot.tx + t.c * rot.ty + t.tx, t.b * rot.tx + t.d * rot.ty + t.ty};
}

void Canvas::PopRotation() {
	if (m_transforms.empty())
		return;
	m_transform = m_transforms.back();
	m_transforms.pop_back();
}

void Canvas::Vertex(float x, float y, Color c) { m_vertices.push_back({Physical(x, y), ToF(c), {kWhiteUV, kWhiteUV}}); }

void Canvas::Quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, Color c) {
	const int base = static_cast<int>(m_vertices.size());
	const sdl3::FColor fc = ToF(c);
	m_vertices.push_back({Physical(x0, y0), fc, {u0, v0}});
	m_vertices.push_back({Physical(x1, y0), fc, {u1, v0}});
	m_vertices.push_back({Physical(x1, y1), fc, {u1, v1}});
	m_vertices.push_back({Physical(x0, y1), fc, {u0, v1}});
	const int idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
	m_indices.insert(m_indices.end(), idx, idx + 6);
}

void Canvas::QuadColors(float x0, float y0, float x1, float y1, Color c00, Color c10, Color c11, Color c01) {
	const int base = static_cast<int>(m_vertices.size());
	Vertex(x0, y0, c00);
	Vertex(x1, y0, c10);
	Vertex(x1, y1, c11);
	Vertex(x0, y1, c01);
	const int idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
	m_indices.insert(m_indices.end(), idx, idx + 6);
}

void Canvas::Triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c) {
	const int base = static_cast<int>(m_vertices.size());
	Vertex(x0, y0, c);
	Vertex(x1, y1, c);
	Vertex(x2, y2, c);
	m_indices.insert(m_indices.end(), {base, base + 1, base + 2});
}

void Canvas::FillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c) {
	if (c.a == 0)
		return;
	EnsureSolidTexture();
	Triangle(x0, y0, x1, y1, x2, y2, c);
}

void Canvas::FillRect(const FRect &r, Color c) {
	if (r.w <= 0 || r.h <= 0 || c.a == 0)
		return;
	EnsureSolidTexture();
	Quad(r.x, r.y, r.x + r.w, r.y + r.h, kWhiteUV, kWhiteUV, kWhiteUV, kWhiteUV, c);
}

void Canvas::FillGradientV(const FRect &r, Color top, Color bottom) {
	if (r.w <= 0 || r.h <= 0)
		return;
	EnsureSolidTexture();
	QuadColors(r.x, r.y, r.x + r.w, r.y + r.h, top, top, bottom, bottom);
}

void Canvas::FillGradientH(const FRect &r, Color left, Color right) {
	if (r.w <= 0 || r.h <= 0)
		return;
	EnsureSolidTexture();
	QuadColors(r.x, r.y, r.x + r.w, r.y + r.h, left, right, right, left);
}

void Canvas::StrokeRect(const FRect &r, Color c, float t) {
	FillRect({r.x, r.y, r.w, t}, c);
	FillRect({r.x, r.y + r.h - t, r.w, t}, c);
	FillRect({r.x, r.y + t, t, r.h - 2 * t}, c);
	FillRect({r.x + r.w - t, r.y + t, t, r.h - 2 * t}, c);
}

void Canvas::FillRoundRect(const FRect &r, float radius, Color c) {
	radius = std::min({radius, r.w * 0.5f, r.h * 0.5f});
	if (radius < 0.75f) {
		FillRect(r, c);
		return;
	}
	if (r.w <= 0 || r.h <= 0 || c.a == 0)
		return;
	EnsureSolidTexture();
	FillRect({r.x + radius, r.y, r.w - 2 * radius, r.h}, c);
	FillRect({r.x, r.y + radius, radius, r.h - 2 * radius}, c);
	FillRect({r.Right() - radius, r.y + radius, radius, r.h - 2 * radius}, c);
	const int seg = std::clamp(int(radius * m_scale * 0.6f), 3, 12);
	const float cx[4] = {r.x + radius, r.Right() - radius, r.Right() - radius, r.x + radius};
	const float cy[4] = {r.y + radius, r.y + radius, r.Bottom() - radius, r.Bottom() - radius};
	const float start[4] = {Pi(), 1.5f * Pi(), 0.f, 0.5f * Pi()};
	for (int k = 0; k < 4; ++k)
		for (int i = 0; i < seg; ++i) {
			const float a0 = start[k] + 0.5f * Pi() * float(i) / float(seg);
			const float a1 = start[k] + 0.5f * Pi() * float(i + 1) / float(seg);
			Triangle(cx[k], cy[k], cx[k] + std::cos(a0) * radius, cy[k] + std::sin(a0) * radius, cx[k] + std::cos(a1) * radius,
					 cy[k] + std::sin(a1) * radius, c);
		}
}

void Canvas::StrokeRoundRect(const FRect &r, float radius, Color c, float t) {
	radius = std::min({radius, r.w * 0.5f, r.h * 0.5f});
	FillRect({r.x + radius, r.y, r.w - 2 * radius, t}, c);
	FillRect({r.x + radius, r.Bottom() - t, r.w - 2 * radius, t}, c);
	FillRect({r.x, r.y + radius, t, r.h - 2 * radius}, c);
	FillRect({r.Right() - t, r.y + radius, t, r.h - 2 * radius}, c);
	if (radius < 0.75f)
		return;
	const int seg = std::clamp(int(radius * m_scale * 0.6f), 3, 12);
	const float cx[4] = {r.x + radius, r.Right() - radius, r.Right() - radius, r.x + radius};
	const float cy[4] = {r.y + radius, r.y + radius, r.Bottom() - radius, r.Bottom() - radius};
	const float start[4] = {Pi(), 1.5f * Pi(), 0.f, 0.5f * Pi()};
	const float rr = radius - t * 0.5f;
	for (int k = 0; k < 4; ++k)
		for (int i = 0; i < seg; ++i) {
			const float a0 = start[k] + 0.5f * Pi() * float(i) / float(seg);
			const float a1 = start[k] + 0.5f * Pi() * float(i + 1) / float(seg);
			Line(cx[k] + std::cos(a0) * rr, cy[k] + std::sin(a0) * rr, cx[k] + std::cos(a1) * rr, cy[k] + std::sin(a1) * rr, c, t);
		}
}

void Canvas::FillCircle(float cx, float cy, float radius, Color c) {
	if (radius <= 0 || c.a == 0)
		return;
	EnsureSolidTexture();
	const int seg = std::clamp(int(radius * m_scale), 8, 48);
	for (int i = 0; i < seg; ++i) {
		const float a0 = 2.f * Pi() * float(i) / float(seg), a1 = 2.f * Pi() * float(i + 1) / float(seg);
		Triangle(cx, cy, cx + std::cos(a0) * radius, cy + std::sin(a0) * radius, cx + std::cos(a1) * radius, cy + std::sin(a1) * radius, c);
	}
}

void Canvas::Line(float x0, float y0, float x1, float y1, Color c, float t) {
	EnsureSolidTexture();
	const float dx = x1 - x0, dy = y1 - y0;
	const float len = std::sqrt(dx * dx + dy * dy);
	if (len < 1e-4f)
		return;
	const float nx = -dy / len * t * 0.5f, ny = dx / len * t * 0.5f;
	const int base = static_cast<int>(m_vertices.size());
	Vertex(x0 + nx, y0 + ny, c);
	Vertex(x1 + nx, y1 + ny, c);
	Vertex(x1 - nx, y1 - ny, c);
	Vertex(x0 - nx, y0 - ny, c);
	const int idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
	m_indices.insert(m_indices.end(), idx, idx + 6);
}

void Canvas::Polyline(const float *xy, size_t points, Color c, float t) {
	for (size_t i = 1; i < points; ++i)
		Line(xy[2 * (i - 1)], xy[2 * (i - 1) + 1], xy[2 * i], xy[2 * i + 1], c, t);
}

std::vector<uint32_t> Canvas::TriangulatePolygon(const float *xy, size_t points) {
	std::vector<uint32_t> out;
	if (points < 3)
		return out;
	const auto X = [&](uint32_t i) { return double(xy[2 * i]); };
	const auto Y = [&](uint32_t i) { return double(xy[2 * i + 1]); };
	double area = 0; // aire signée : sens des sommets
	for (size_t i = 0, j = points - 1; i < points; j = i++)
		area += X(uint32_t(j)) * Y(uint32_t(i)) - X(uint32_t(i)) * Y(uint32_t(j));
	const double sign = area >= 0 ? 1.0 : -1.0;
	std::vector<uint32_t> ring(points);
	for (size_t i = 0; i < points; ++i)
		ring[i] = uint32_t(i);
	const auto cross = [&](uint32_t a, uint32_t b, uint32_t c) { return ((X(b) - X(a)) * (Y(c) - Y(a)) - (Y(b) - Y(a)) * (X(c) - X(a))) * sign; };
	const auto inside = [&](uint32_t p, uint32_t a, uint32_t b, uint32_t c) {
		return cross(a, b, p) >= 0 && cross(b, c, p) >= 0 && cross(c, a, p) >= 0;
	};
	out.reserve((points - 2) * 3);
	size_t guard = points * points; // polygone non simple : pas de boucle infinie
	while (ring.size() > 3 && guard-- > 0) {
		bool clipped = false;
		for (size_t i = 0; i < ring.size(); ++i) {
			const uint32_t a = ring[(i + ring.size() - 1) % ring.size()], b = ring[i], c = ring[(i + 1) % ring.size()];
			if (cross(a, b, c) <= 0) // sommet rentrant (ou aligné) : pas une oreille
				continue;
			bool ear = true;
			for (uint32_t p : ring)
				if (p != a && p != b && p != c && inside(p, a, b, c)) {
					ear = false;
					break;
				}
			if (!ear)
				continue;
			out.insert(out.end(), {a, b, c});
			ring.erase(ring.begin() + std::ptrdiff_t(i));
			clipped = true;
			break;
		}
		if (!clipped) { // dégénéré (sommets alignés, auto-intersection) : éventail du reste
			for (size_t i = 1; i + 1 < ring.size(); ++i)
				out.insert(out.end(), {ring[0], ring[i], ring[i + 1]});
			return out;
		}
	}
	if (ring.size() == 3)
		out.insert(out.end(), {ring[0], ring[1], ring[2]});
	return out;
}

void Canvas::FillPolygon(const float *xy, size_t points, Color c) {
	if (c.a == 0 || points < 3)
		return;
	EnsureSolidTexture();
	const std::vector<uint32_t> tris = TriangulatePolygon(xy, points);
	for (size_t i = 0; i + 2 < tris.size(); i += 3)
		Triangle(xy[2 * tris[i]], xy[2 * tris[i] + 1], xy[2 * tris[i + 1]], xy[2 * tris[i + 1] + 1], xy[2 * tris[i + 2]], xy[2 * tris[i + 2] + 1], c);
}

void Canvas::StrokePolygon(const float *xy, size_t points, Color c, float t) {
	if (points < 2)
		return;
	Polyline(xy, points, c, t);
	Line(xy[2 * (points - 1)], xy[2 * (points - 1) + 1], xy[0], xy[1], c, t);
}

float Canvas::Text(float x, float y, std::string_view s, Color c, float size, CanvasFont font) {
	CanvasFontPage *page = Page(font, size);
	if (!page || !page->atlas)
		return 0.f;
	UseTexture(&*page->atlas);
	m_atlasCurrent = true;
	float penX = x * m_scale;
	const float top = std::round(y * m_scale);
	for (size_t i = 0; i < s.size();) {
		const char32_t cp = unicode::DecodeUtf8(s, i);
		if (cp == U'\n')
			continue;
		if (cp == U'\t') { // tabulation : quatre espaces (même largeur que MeasureText)
			if (const Glyph *space = FindGlyph(*page, uint32_t(' ')))
				penX += space->advance * 4.f;
			continue;
		}
		const Glyph *g = FindGlyph(*page, static_cast<uint32_t>(cp));
		if (!g)
			continue;
		if (g->w > 0) {
			const float gx = std::round(penX);
			const float gy = top + g->dy;
			Quad(gx / m_scale, gy / m_scale, (gx + g->w) / m_scale, (gy + g->h) / m_scale, g->u0, g->v0, g->u1, g->v1, c);
		}
		penX += g->advance;
	}
	return penX / m_scale - x;
}

float Canvas::TextCentered(const FRect &r, std::string_view s, Color c, float size, CanvasFont font) {
	const float w = MeasureText(s, size, font);
	if (w <= r.w + 0.5f)
		return Text(r.x + (r.w - w) * 0.5f, r.y + (r.h - LineHeight(size, font)) * 0.5f, s, c, size, font);
	// Plus large que sa boîte : aligné à gauche et rogné (le début du texte reste lisible).
	PushClip(r);
	const float drawn = Text(r.x, r.y + (r.h - LineHeight(size, font)) * 0.5f, s, c, size, font);
	PopClip();
	return drawn;
}

bool Canvas::Icon(const FRect &r, char32_t cp, Color c, float size) {
	CanvasFontPage *page = Page(CanvasFont::Icons, size);
	if (!page || !page->atlas)
		return false;
	const Glyph *g = page->extra.Find(uint32_t(cp));
	if (!g || g->w <= 0) {
		// Icône jamais enregistrée : elle le devient, et l'atlas est refait à la prochaine image
		// (pas maintenant : des quads en attente utilisent encore la texture actuelle).
		if (RegisterIcon(cp))
			m_iconsDirty = true;
		return false;
	}
	UseTexture(&*page->atlas);
	m_atlasCurrent = true;
	const float w = g->w / m_scale, h = g->h / m_scale;
	const float x = std::round((r.x + (r.w - w) * 0.5f) * m_scale) / m_scale;
	const float y = std::round((r.y + (r.h - h) * 0.5f) * m_scale) / m_scale;
	Quad(x, y, x + w, y + h, g->u0, g->v0, g->u1, g->v1, c);
	return true;
}

float Canvas::MeasureText(std::string_view s, float size, CanvasFont font) {
	CanvasFontPage *page = Page(font, size);
	if (!page)
		return 0.f;
	float w = 0;
	for (size_t i = 0; i < s.size();) {
		const char32_t cp = unicode::DecodeUtf8(s, i);
		if (const Glyph *g = FindGlyph(*page, cp == U'\t' ? uint32_t(' ') : static_cast<uint32_t>(cp)))
			w += g->advance * (cp == U'\t' ? 4.f : 1.f);
	}
	return w / m_scale;
}

float Canvas::LineHeight(float size, CanvasFont font) {
	CanvasFontPage *page = Page(font, size);
	return page ? page->lineHeight / m_scale : size;
}

std::string Canvas::Ellipsize(std::string_view s, float maxWidth, float size, CanvasFont font) {
	if (MeasureText(s, size, font) <= maxWidth)
		return std::string(s);
	const float ell = MeasureText("…", size, font);
	std::string out;
	float w = 0;
	CanvasFontPage *page = Page(font, size);
	if (!page)
		return std::string(s);
	for (size_t i = 0; i < s.size();) {
		const size_t start = i;
		const char32_t cp = unicode::DecodeUtf8(s, i);
		const Glyph *g = FindGlyph(*page, static_cast<uint32_t>(cp));
		const float gw = g ? g->advance / m_scale : 0;
		if (w + gw + ell > maxWidth)
			break;
		w += gw;
		out.append(s.substr(start, i - start));
	}
	return out + "…";
}

void Canvas::Image(sdl3::Texture &tex, const FRect &dst, Color tint) {
	Flush();
	sdl3::Texture *previous = m_current;
	const bool previousAtlas = m_atlasCurrent;
	m_current = &tex;
	Quad(dst.x, dst.y, dst.x + dst.w, dst.y + dst.h, 0, 0, 1, 1, tint);
	Flush();
	m_current = previous;
	m_atlasCurrent = previousAtlas;
}

void Canvas::SetTarget(sdl3::Texture *target) {
	Flush();
	if (target)
		m_renderer->SetTarget(*target);
	else
		m_renderer->ResetTarget();
}

void Canvas::SetRenderState(SDL_GPURenderState *state) {
	Flush();
	m_renderer->SetGpuRenderState(state);
}

void Canvas::ImageRegion(sdl3::Texture &tex, float texW, float texH, const FRect &src, const FRect &dst, bool flipH, Color tint) {
	UseTexture(&tex);
	m_atlasCurrent = false;
	float u0 = src.x / texW, u1 = (src.x + src.w) / texW;
	if (flipH)
		std::swap(u0, u1);
	Quad(dst.x, dst.y, dst.x + dst.w, dst.y + dst.h, u0, src.y / texH, u1, (src.y + src.h) / texH, tint);
}

void Canvas::TexturedQuad(sdl3::Texture &tex, const float xy[8], const float uv[8], Color tint) {
	UseTexture(&tex);
	m_atlasCurrent = false;
	const int base = static_cast<int>(m_vertices.size());
	const sdl3::FColor fc = ToF(tint);
	for (int i = 0; i < 4; ++i)
		m_vertices.push_back({Physical(xy[2 * i], xy[2 * i + 1]), fc, {uv[2 * i], uv[2 * i + 1]}});
	const int idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
	m_indices.insert(m_indices.end(), idx, idx + 6);
}

namespace {

/// Rectangle de découpe en pixels couvrant entièrement `r` (origine arrondie vers le bas,
/// extrémité vers le haut) : une zone à position fractionnaire ne perd pas sa dernière ligne.
sdl3::Rect PixelClip(const FRect &r, float scale) {
	const int x0 = int(std::floor(r.x * scale)), y0 = int(std::floor(r.y * scale));
	const int x1 = int(std::ceil((r.x + r.w) * scale)), y1 = int(std::ceil((r.y + r.h) * scale));
	return sdl3::Rect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

} // namespace

void Canvas::PushClip(const FRect &r, bool intersect) {
	Flush();
	const FRect clip = m_clips.empty() || !intersect ? r : m_clips.back().Intersect(r);
	m_clips.push_back(clip);
	m_renderer->SetClipRect(PixelClip(clip, m_scale));
}

void Canvas::PopClip() {
	Flush();
	if (!m_clips.empty())
		m_clips.pop_back();
	if (m_clips.empty()) {
		m_renderer->ClearClipRect();
	} else {
		m_renderer->SetClipRect(PixelClip(m_clips.back(), m_scale));
	}
}

} // namespace sdl3
