// Modules `archive` (foundation.archive) et `pdf` (foundation.pdf).
#include <archive/archive.hpp>
#include <pdf/writer.hpp>
#include <sdl3/render/image_ops.hpp>

#include "internal.hpp"

namespace stdlib {

namespace {

std::string Describe(const archive::ArchiveError &e) { return std::string(e.Describe()); }

/// Document PDF en construction : la page courante reçoit les dessins.
struct PdfDoc {
	pdf::Writer writer;
	size_t page = SIZE_MAX;
	pdf::Canvas *Page() { return page == SIZE_MAX ? nullptr : &writer.Page(page); }
};

pdf::StandardFont FontOf(const std::optional<std::string> &name) {
	static constexpr std::pair<std::string_view, pdf::StandardFont> kFonts[] = {
		{"helvetica", pdf::StandardFont::Helvetica},	 {"helvetica-bold", pdf::StandardFont::HelveticaBold},
		{"helvetica-italic", pdf::StandardFont::HelveticaOblique}, {"times", pdf::StandardFont::TimesRoman},
		{"times-bold", pdf::StandardFont::TimesBold},	 {"times-italic", pdf::StandardFont::TimesItalic},
		{"courier", pdf::StandardFont::Courier},		 {"courier-bold", pdf::StandardFont::CourierBold},
	};
	if (name)
		for (const auto &[n, f] : kFonts)
			if (n == *name)
				return f;
	return pdf::StandardFont::Helvetica;
}

Result<pdf::Canvas *, std::string> PageOf(PdfDoc &d) {
	if (pdf::Canvas *c = d.Page())
		return Ok(c);
	return Err(std::string("aucune page : appelez d'abord page(largeur, hauteur)"));
}

} // namespace

void RegisterDocuments(Registrar &vm) {
	vm.RegisterNativeModule("archive", [](script::Interpreter &) {
		return Table("archive")
			// archive.list(fichier) → [{path, size, packed, dir, method, mtime}] (format détecté).
			.Fn("list", [](std::string path) -> Result<Value, std::string> {
				auto a = archive::Archive::Open(String(path));
				if (!a)
					return Err(Describe(a.Error()));
				List out;
				for (const archive::EntryInfo &e : a.Value().Entries()) {
					Map m;
					m.emplace("path", Value(std::string(e.path)));
					m.emplace("size", Value(static_cast<double>(e.size)));
					m.emplace("packed", Value(static_cast<double>(e.packedSize)));
					m.emplace("dir", Value(e.IsDirectory()));
					m.emplace("method", Value(std::string(e.method)));
					m.emplace("mtime", Value(static_cast<double>(e.modifiedTime)));
					out.emplace_back(std::move(m));
				}
				return Ok(Value(std::move(out)));
			})
			// archive.read(fichier, entrée) → contenu (texte, octets bruts).
			.Fn("read", [](std::string path, std::string entry) -> Result<Value, std::string> {
				auto a = archive::Archive::Open(String(path));
				if (!a)
					return Err(Describe(a.Error()));
				auto bytes = a.Value().Read(String(entry));
				if (!bytes)
					return Err(Describe(bytes.Error()));
				return Ok(Value(std::string(bytes.Value().begin(), bytes.Value().end())));
			})
			// archive.extract(fichier, dossier) → nombre de fichiers extraits.
			.Fn("extract", [](std::string path, std::string dir) -> Result<Value, std::string> {
				auto a = archive::Archive::Open(String(path));
				if (!a)
					return Err(Describe(a.Error()));
				auto stats = a.Value().ExtractAll(String(dir));
				if (!stats)
					return Err(Describe(stats.Error()));
				return Ok(Value(static_cast<double>(stats.Value().files)));
			})
			// archive.pack(fichier_ou_dossier, archive) : format d'après l'extension (.zip, .7z, .tar.gz…).
			.Fn("pack", [](std::string source, std::string target) -> Result<Value, std::string> {
				auto n = archive::PackPath(String(source), String(target));
				if (!n)
					return Err(Describe(n.Error()));
				return Ok(Value(static_cast<double>(n.Value())));
			})
			.Build();
	});

	vm.RegisterNativeModule("pdf", [](script::Interpreter &) {
		auto cls = std::make_shared<NativeClass<PdfDoc>>("PdfDocument");
		cls->Method("page", [](PdfDoc &d, std::optional<double> w, std::optional<double> h) {
				d.writer.AddPage(w.value_or(595.0), h.value_or(842.0)); // A4 en points par défaut
				d.page = d.writer.PageCount() - 1;
				return static_cast<double>(d.page);
			})
			.Method("page_count", [](PdfDoc &d) { return static_cast<double>(d.writer.PageCount()); })
			// doc.text(x, y, texte [, taille, couleur, police]) : y = ligne de base, origine en haut à gauche.
			.Method("text", [](PdfDoc &d, double x, double y, Value text, std::optional<double> size, Value color,
							   std::optional<std::string> font) -> Result<Value, std::string> {
				auto c = PageOf(d);
				if (!c)
					return Err(c.Error());
				c.Value()->Text(x, y, FontOf(font), size.value_or(12.0), text.ToString(), ColorOf(color));
				return Ok(Value());
			})
			.Method("line", [](PdfDoc &d, double x1, double y1, double x2, double y2, Value color, std::optional<double> width) -> Result<Value, std::string> {
				auto c = PageOf(d);
				if (!c)
					return Err(c.Error());
				c.Value()->Line(x1, y1, x2, y2, ColorOf(color), width.value_or(1.0));
				return Ok(Value());
			})
			// doc.rect(x, y, w, h, couleur [, plein]) : plein par défaut, sinon contour.
			.Method("rect", [](PdfDoc &d, double x, double y, double w, double h, Value color, std::optional<bool> fill) -> Result<Value, std::string> {
				auto c = PageOf(d);
				if (!c)
					return Err(c.Error());
				if (fill.value_or(true))
					c.Value()->FillRect(x, y, w, h, ColorOf(color));
				else
					c.Value()->StrokeRect(x, y, w, h, ColorOf(color), 1.0);
				return Ok(Value());
			})
			.Method("ellipse", [](PdfDoc &d, double x, double y, double w, double h, Value color) -> Result<Value, std::string> {
				auto c = PageOf(d);
				if (!c)
					return Err(c.Error());
				c.Value()->Save();
				c.Value()->SetFillColor(ColorOf(color));
				c.Value()->Ellipse(x, y, w, h);
				c.Value()->Fill();
				c.Value()->Restore();
				return Ok(Value());
			})
			// doc.image(fichier, x, y, w, h) : PNG / JPEG / BMP incorporés.
			.Method("image", [](PdfDoc &d, std::string path, double x, double y, double w, double h) -> Result<Value, std::string> {
				auto c = PageOf(d);
				if (!c)
					return Err(c.Error());
				auto img = sdl3::LoadImageRgba(path);
				if (!img)
					return Err(std::format("image illisible : {}", path));
				const sdl3::Surface &s = img.Value();
				const auto bytes = static_cast<size_t>(s.GetWidth()) * static_cast<size_t>(s.GetHeight()) * 4;
				auto id = d.writer.AddImage(static_cast<uint32_t>(s.GetWidth()), static_cast<uint32_t>(s.GetHeight()), std::span<const uint8_t>(s.Pixels(), bytes));
				if (!id)
					return Err(id.Error().message);
				c.Value()->DrawImage(id.Value(), x, y, w, h);
				return Ok(Value());
			})
			.Method("link", [](PdfDoc &d, double x, double y, double w, double h, std::string uri) -> Result<Value, std::string> {
				auto c = PageOf(d);
				if (!c)
					return Err(c.Error());
				c.Value()->Link(x, y, w, h, std::move(uri));
				return Ok(Value());
			})
			.Method("bookmark", [](PdfDoc &d, std::string title) {
				if (d.page != SIZE_MAX)
					d.writer.AddBookmark(std::move(title), d.page);
			})
			.Method("save", [](PdfDoc &d, std::string path) -> Result<Value, std::string> {
				auto r = d.writer.Save(path);
				if (!r)
					return Err(r.Error().message);
				return Ok(Value(static_cast<double>(r.Value())));
			});
		return Table("pdf")
			.Fn("new", [cls] { return cls->Wrap(std::make_shared<PdfDoc>()); })
			.Set("Document", Value(cls->Class()))
			.Build();
	});
}

} // namespace stdlib
