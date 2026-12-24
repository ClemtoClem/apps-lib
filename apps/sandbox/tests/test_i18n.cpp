// Traductions de l'interface de Sandbox : fichiers apps/sandbox/i18n/<code>.json.
#include <cpp-maker/test.hpp>

#include <fstream>
#include <set>
#include <string>

#include <ui/i18n.hpp>

namespace {

/// Textes à traduire des sources : arguments littéraux de `ui::Tr("…")`, `ui::TrF("…"`,
/// `ui::TrArg("…"` et des items de menu `Item("…"` (traduits par l'aide `Item`).
std::set<std::string> SourceKeys(const std::string &path) {
	std::ifstream in(path);
	const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	std::set<std::string> keys;
	for (const std::string_view marker : {"ui::Tr(\"", "ui::TrF(\"", "ui::TrArg(\"", " Item(\"", "\tItem(\""})
		for (size_t at = src.find(marker); at != std::string::npos; at = src.find(marker, at + 1)) {
			std::string key;
			size_t i = at + marker.size();
			for (; i < src.size() && src[i] != '"'; ++i)
				key += src[i] == '\\' ? src[++i] : src[i];
			// Littéraux concaténés sur plusieurs lignes : « "…" \n "…" ».
			while (true) {
				size_t j = i + 1;
				while (j < src.size() && (src[j] == ' ' || src[j] == '\t' || src[j] == '\n'))
					++j;
				if (j >= src.size() || src[j] != '"')
					break;
				for (i = j + 1; i < src.size() && src[i] != '"'; ++i)
					key += src[i] == '\\' ? src[++i] : src[i];
			}
			keys.insert(key);
		}
	return keys;
}

} // namespace

TEST(Sandbox_EnglishTranslationCoversInterface) {
	const auto setup = i18n::Setup({.appName = "sandbox", .source = "fr", .fallback = "en", .language = "en"});
	REQUIRE(setup.ok);
	CHECK_EQ(setup.directory.filename().string(), std::string("i18n"));
	CHECK_EQ(ui::CurrentLanguage(), std::string_view("en"));
	ui::Translator fr;
	REQUIRE(fr.LoadFile(setup.directory / "fr.json").IsOk());
	size_t checked = 0;
	for (const char *file : {"apps/sandbox/src/app/interface.cpp", "apps/sandbox/src/app/tray.cpp", "apps/sandbox/src/app/sandbox_app.cpp"})
		for (const std::string &key : SourceKeys(file)) {
			const std::string *translated = ui::I18n().Find(key);
			const std::string *source = fr.Find(key);
			if (key.size() > 1) { // « X », « Z » : identiques dans toutes les langues
				CHECK(translated != nullptr);
				CHECK(source != nullptr);
				if (!translated)
					std::printf("  traduction manquante : « %s » (%s)\n", key.c_str(), file);
			}
			if (translated && source)
				CHECK(ui::SamePlaceholders(*source, *translated));
			++checked;
		}
	CHECK(checked > 100);
	CHECK_EQ(ui::TrF("sandbox.faces.edges", 6, 12), std::string("6 faces · 12 edges"));
	REQUIRE(i18n::LoadLanguage("fr", setup.directory, "fr"));
	CHECK_EQ(ui::TrF("sandbox.faces.edges", 6, 12), std::string("6 faces · 12 arêtes"));
}
