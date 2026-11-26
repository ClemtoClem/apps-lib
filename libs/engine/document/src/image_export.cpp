// Export des pages en images : rasterisation d'une `DisplayList` via un renderer logiciel SDL.
#include "document/image_export.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <vector>

#include <sdl3/render/canvas.hpp>
#include <sdl3/render/image.hpp>
#include <sdl3/render/render.hpp>

#include "document/render.hpp"

namespace doc {

namespace {

constexpr int kEllipseSegments = 48;

/// Couleur du moteur, opacité du segment appliquée.
sdl3::Color Px(Color c, double opacity = 1.0) {
	return sdl3::Color(c.r, c.g, c.b, uint8_t(std::clamp(double(c.a) * opacity, 0.0, 255.0)));
}

/// Substituts des trois familles standard, aux mêmes métriques (comme l'affichage de scribe).
std::span<const std::string_view> Substitutes(pdf::StandardFont font) {
	static constexpr std::string_view kSans[] = {"Nimbus Sans", "Liberation Sans", "Arimo", "Arial"};
	static constexpr std::string_view kSerif[] = {"Nimbus Roman", "Liberation Serif", "Tinos", "Times New Roman"};
	static constexpr std::string_view kMono[] = {"Nimbus Mono PS", "Liberation Mono", "Cousine", "Courier New"};
	const size_t family = size_t(font) / 4;
	return family == 0 ? std::span<const std::string_view>(kSans)
					   : family == 1 ? std::span<const std::string_view>(kSerif) : std::span<const std::string_view>(kMono);
}

/// Rasterise une page (points → pixels au facteur `scale`) sur un `sdl3::Canvas`.
struct Raster {
	sdl3::Canvas &canvas;
	sdl3::Renderer &renderer;
	const DocumentView &view;
	const ImageExportOptions &options;
	float scale = 1.f;
	std::map<ResourceId, sdl3::Texture> textures;
	std::map<std::pair<int, const void *>, sdl3::CanvasFont> faces;

	sdl3::CanvasFont Font(const pdf::FontRef &font) {
		const auto key = std::pair{font.face ? -1 : int(font.standard), static_cast<const void *>(font.face.get())};
		if (const auto it = faces.find(key); it != faces.end())
			return it->second;
		sdl3::CanvasFont out = pdf::IsBold(font.standard) ? sdl3::CanvasFont::Bold : sdl3::CanvasFont::Regular;
		pdf::FontRef file = font;
		if (!file.face && options.fonts) // police standard : substitut installé aux mêmes métriques
			for (std::string_view family : Substitutes(font.standard))
				if (pdf::FontRef r = options.fonts->Resolve(family, pdf::IsBold(font.standard), pdf::IsItalic(font.standard)); r.face) {
					file = r;
					break;
				}
		if (file.face) {
			const sdl3::CanvasFont added = canvas.AddFont(file.face->Path().string());
			if (int(added) >= 4) // fichier accepté par le canevas
				out = added;
		}
		faces.emplace(key, out);
		return out;
	}

	void Ellipse(const sdl3::FRect &r, bool fill, sdl3::Color color, float width) {
		const float cx = r.x + r.w / 2.f, cy = r.y + r.h / 2.f;
		const float rx = r.w / 2.f, ry = r.h / 2.f;
		std::vector<float> pts;
		pts.reserve(size_t(kEllipseSegments) * 2);
		for (int i = 0; i <= kEllipseSegments; ++i) {
			const float a = float(i) / kEllipseSegments * 2.f * std::numbers::pi_v<float>;
			pts.push_back(cx + std::cos(a) * rx);
			pts.push_back(cy + std::sin(a) * ry);
		}
		if (fill)
			for (size_t i = 0; i + 1 < pts.size() / 2; ++i)
				canvas.FillTriangle(cx, cy, pts[2 * i], pts[2 * i + 1], pts[2 * i + 2], pts[2 * i + 3], color);
		else
			for (size_t i = 0; i + 1 < pts.size() / 2; ++i)
				canvas.Line(pts[2 * i], pts[2 * i + 1], pts[2 * i + 2], pts[2 * i + 3], color, width);
	}

	void Text(const DrawCommand &c) {
		const float sizePx = float(c.size) * scale;
		const float baseline = float(c.baseline) * scale;
		const sdl3::Color color = Px(c.color);
		if (sizePx < 3.5f) { // zoom arrière : texte figuré par des barres
			const float x = float(c.rect.x) * scale;
			canvas.FillRect({x, baseline - sizePx * 0.5f, float(c.rect.w) * scale, std::max(1.f, sizePx * 0.4f)},
							sdl3::Color(color.r, color.g, color.b, 90));
			return;
		}
		const sdl3::CanvasFont face = Font(c.font);
		const double ascent = c.font.Ascent(c.size); // points
		const float top = baseline - float(ascent) * scale;
		// Mot par mot, aux abscisses des métriques du moteur : les largeurs concordent.
		size_t start = 0;
		while (start < c.text.size()) {
			while (start < c.text.size() && c.text[start] == ' ')
				++start;
			if (start >= c.text.size())
				break;
			size_t end = c.text.find(' ', start);
			if (end == std::string::npos)
				end = c.text.size();
			const double offset = c.font.TextWidth(std::string_view(c.text).substr(0, start), c.size);
			canvas.Text(float(c.rect.x + offset) * scale, top, std::string_view(c.text).substr(start, end - start), color, sizePx, face);
			start = end;
		}
	}

	void Image(const DrawCommand &c) {
		const sdl3::FRect r{float(c.rect.x) * scale, float(c.rect.y) * scale, float(c.rect.w) * scale, float(c.rect.h) * scale};
		sdl3::Texture *tex = nullptr;
		if (auto it = textures.find(c.image); it != textures.end())
			tex = &it->second;
		else if (const ImageResource *img = view.FindResource(c.image)) {
			auto surface = sdl3::Surface::FromRgba8(img->rgba, int(img->width), int(img->height));
			if (surface) {
				auto texture = sdl3::Texture::CreateFromSurface(renderer, surface.Value());
				if (texture)
					tex = &textures.emplace(c.image, std::move(texture.Value())).first->second;
			}
		}
		if (tex)
			canvas.Image(*tex, r, sdl3::Color(255, 255, 255, uint8_t(std::clamp(c.opacity, 0.0, 1.0) * 255)));
	}

	void Draw(const DisplayList &list) {
		canvas.Begin();
		canvas.FillRect({0.f, 0.f, float(list.width) * scale, float(list.height) * scale}, sdl3::Color(255, 255, 255, 255));
		for (const DrawCommand &c : list.commands) {
			const bool rotated = c.rotation != 0.0;
			if (rotated)
				canvas.PushRotation(float(c.rotation), float(c.pivotX) * scale, float(c.pivotY) * scale);
			const sdl3::FRect r{float(c.rect.x) * scale, float(c.rect.y) * scale, float(c.rect.w) * scale, float(c.rect.h) * scale};
			const float width = std::max(1.f, float(c.lineWidth) * scale);
			switch (c.kind) {
			case DrawKind::FillRect: canvas.FillRect(r, Px(c.color, c.opacity)); break;
			case DrawKind::StrokeRect: canvas.StrokeRect(r, Px(c.color, c.opacity), width); break;
			case DrawKind::Line: canvas.Line(r.x, r.y, r.x + r.w, r.y + r.h, Px(c.color, c.opacity), width); break;
			case DrawKind::FillEllipse: Ellipse(r, true, Px(c.color, c.opacity), width); break;
			case DrawKind::StrokeEllipse: Ellipse(r, false, Px(c.color, c.opacity), width); break;
			case DrawKind::FillPolygon:
			case DrawKind::StrokePolygon: {
				std::vector<float> xy(c.points.size());
				for (size_t i = 0; i + 1 < c.points.size(); i += 2) {
					xy[i] = float(c.points[i]) * scale;
					xy[i + 1] = float(c.points[i + 1]) * scale;
				}
				if (c.kind == DrawKind::FillPolygon)
					canvas.FillPolygon(xy.data(), xy.size() / 2, Px(c.color, c.opacity));
				else
					canvas.StrokePolygon(xy.data(), xy.size() / 2, Px(c.color, c.opacity), width);
				break;
			}
			case DrawKind::Text: Text(c); break;
			case DrawKind::Image: Image(c); break;
			}
			if (rotated)
				canvas.PopRotation();
		}
		canvas.End();
	}
};

/// Rasterise la page en surface RGBA (le rendu est dans la surface du renderer logiciel).
DocResult<sdl3::Surface> RenderPageSurface(const DocumentView &view, const LayoutResult &layout, size_t page, const ImageExportOptions &o) {
	if (page == 0 || page > layout.pages.size())
		return Failure(ErrorCode::NotFound, std::format("page {} hors limites", page));
	const DisplayList list = RenderPage(view, layout, page - 1);
	const double scale = o.dpi / 72.0;
	const int w = std::max(1, int(std::ceil(list.width * scale)));
	const int h = std::max(1, int(std::ceil(list.height * scale)));
	auto surface = sdl3::Surface::Create(w, h);
	if (!surface)
		return Failure(ErrorCode::Io, std::format("surface indisponible : {}", std::string_view(surface.Error())));
	auto renderer = sdl3::Renderer::CreateSoftware(surface.Value());
	if (!renderer)
		return Failure(ErrorCode::Io, std::format("renderer logiciel indisponible : {}", std::string_view(renderer.Error())));
	sdl3::Canvas canvas;
	const sdl3::CanvasFontSet base{o.regularFont, o.boldFont, o.monoFont, o.iconFont};
	if (!canvas.Init(renderer.Value(), base))
		return Failure(ErrorCode::Io, "initialisation du canevas logiciel impossible");
	Raster r{canvas, renderer.Value(), view, o, float(scale), {}, {}};
	r.Draw(list);
	return Ok(std::move(surface.Value()));
}

Status SaveSurface(sdl3::Surface &surface, const std::filesystem::path &path, bool jpeg, int quality) {
	// Écriture atomique : temporaire puis renommage.
	const std::filesystem::path tmp = path.string() + ".tmp";
	const bool ok = jpeg ? bool(sdl3::ImgSaveJpg(surface, tmp.string().c_str(), quality))
						 : bool(sdl3::ImgSavePng(surface, tmp.string().c_str()));
	if (!ok) {
		std::error_code ec;
		std::filesystem::remove(tmp, ec);
		return Failure(ErrorCode::Io, std::format("encodage de {} impossible", path.string()));
	}
	std::error_code ec;
	std::filesystem::rename(tmp, path, ec);
	if (ec) {
		std::filesystem::remove(tmp, ec);
		return Failure(ErrorCode::Io, std::format("écriture de {} impossible", path.string()));
	}
	return Success();
}

bool WantsJpeg(const std::filesystem::path &path, bool fallback) {
	const std::string ext = path.extension().string();
	return ext == ".jpg" || ext == ".jpeg" ? true : ext == ".png" ? false : fallback;
}

} // namespace

Status SavePageImage(const DocumentView &view, const LayoutResult &layout, size_t page, const std::filesystem::path &path,
					 const ImageExportOptions &options) {
	auto surface = RenderPageSurface(view, layout, page, options);
	if (!surface)
		return Err(surface.Error());
	return SaveSurface(surface.Value(), path, WantsJpeg(path, options.jpeg), options.quality);
}

DocResult<size_t> SavePageImages(const DocumentView &view, const LayoutResult &layout, const std::filesystem::path &directory,
								 std::string_view base, const ImageExportOptions &options) {
	std::error_code ec;
	std::filesystem::create_directories(directory, ec);
	if (ec)
		return Failure(ErrorCode::Io, std::format("dossier {} inaccessible : {}", directory.string(), ec.message()));
	const std::string ext = options.jpeg ? ".jpg" : ".png";
	size_t written = 0;
	for (size_t i = 1; i <= layout.pages.size(); ++i) {
		const std::filesystem::path path = directory / std::format("{}-{}{}", base, i, ext);
		if (auto s = SavePageImage(view, layout, i, path, options); !s)
			return Err(s.Error());
		++written;
	}
	return Ok(written);
}

} // namespace doc
