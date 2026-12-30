// Traductions de l'interface de Sandbox : fichiers apps/sandbox/i18n/<code>.json.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>

#include <ui/i18n.hpp>

#include "sandbox/modeling/parametric/parameter.hpp"
#include "sandbox/phrase.hpp"

namespace {

/// Clés `"sandbox.…"` écrites en entier dans un source. Celles finies par un point sont des
/// préfixes (`"sandbox.pattern." + nom`), complétés à l'exécution.
void CollectKeys(const std::filesystem::path &file, std::map<std::string, std::string> &keys) {
	std::ifstream in(file);
	const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	constexpr std::string_view kMarker = "\"sandbox.";
	for (size_t at = src.find(kMarker); at != std::string::npos; at = src.find(kMarker, at + 1)) {
		const size_t end = src.find('"', at + 1);
		const std::string key = src.substr(at + 1, end - at - 1);
		if (src.substr(at < 3 ? 0 : at - 3, 3) == "Tr(") // affiché : jamais un format
			keys[key + " "] = file.string();
		if (!key.ends_with('.') && key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._") == std::string::npos)
			keys.emplace(key, file.string());
	}
}

/// Ce qui commence par « sandbox. » sans être un texte : les formats de fichiers.
const std::set<std::string> kFormats = {"sandbox.project", "sandbox.document", "sandbox.object"};

} // namespace

TEST(Sandbox_EveryTextIsTranslated) {
	const auto setup = i18n::Setup({.appName = "sandbox", .source = "fr", .fallback = "en", .language = "en"});
	REQUIRE(setup.ok);
	CHECK_EQ(setup.directory.filename().string(), std::string("i18n"));
	CHECK_EQ(ui::CurrentLanguage(), std::string_view("en"));
	ui::Translator fr;
	REQUIRE(fr.LoadFile(setup.directory / "fr.json").IsOk());
	std::map<std::string, std::string> keys;
	for (const char *folder : {"apps/sandbox/src", "apps/sandbox/include"})
		for (const auto &entry : std::filesystem::recursive_directory_iterator(folder))
			if (entry.path().extension() == ".cpp" || entry.path().extension() == ".hpp")
				CollectKeys(entry.path(), keys);
	CHECK(keys.size() > 900);
	for (const std::string &format : kFormats)
		CHECK(!keys.contains(format + " "));
	for (const auto &[key, file] : keys) {
		if (key.ends_with(' '))
			continue;
		const std::string *translated = ui::I18n().Find(key);
		const std::string *source = fr.Find(key);
		if (!translated && !source && kFormats.contains(key))
			continue;
		CHECK(translated != nullptr);
		CHECK(source != nullptr);
		if (!translated || !source)
			std::printf("  traduction manquante : %s (%s)\n", key.c_str(), file.c_str());
		else if (!ui::SamePlaceholders(*source, *translated)) {
			CHECK(false);
			std::printf("  champs différents : %s\n", key.c_str());
		}
	}
	CHECK_EQ(ui::TrF("sandbox.modifiers.result", 6, 12), std::string("6 base faces → 12 displayed faces"));
	REQUIRE(i18n::LoadLanguage("fr", setup.directory, "fr"));
	CHECK_EQ(ui::TrF("sandbox.modifiers.result", 6, 12), std::string("6 faces de base → 12 faces affichées"));
}

// Les paramètres créés par l'éditeur portent un nom traduit : il doit rester un identificateur.
TEST(Sandbox_ParameterNamesAreIdentifiersInEveryLanguage) {
	const auto setup = i18n::Setup({.appName = "sandbox", .source = "fr", .fallback = "en", .language = "en"});
	REQUIRE(setup.ok);
	for (const char *language : {"en", "fr"}) {
		REQUIRE(i18n::LoadLanguage(language, setup.directory, "fr"));
		for (const char *stem : {"width", "height", "radius", "length", "depth", "angle", "chamfer"}) {
			const std::string *name = ui::I18n().Find(std::string("sandbox.param.") + stem);
			REQUIRE(name != nullptr);
			CHECK(modeling::parametric::IsValidParameterName(*name + "_1"));
		}
	}
}

TEST(Sandbox_PhrasesFollowTheLanguageNamesDoNot) {
	const auto setup = i18n::Setup({.appName = "sandbox", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	CHECK(sandbox::IsKey("sandbox.fillet"));
	CHECK(!sandbox::IsKey("Mur nord"));
	CHECK(!sandbox::IsKey("sandbox. note"));
	const String name = sandbox::DefaultName("sandbox.name.extrusion", "?");
	const String phrase = sandbox::Phrase("sandbox.msg.inserted.faces", "sandbox.name.arch", 7); // un argument peut être une clé
	const std::string french = i18n::Localize(phrase);
	CHECK(french.find('7') != std::string::npos);
	CHECK(french.find("sandbox.") == std::string::npos);
	REQUIRE(i18n::LoadLanguage("en", setup.directory, "fr"));
	const std::string english = i18n::Localize(phrase);
	CHECK(english != french);
	CHECK(english.find("sandbox.") == std::string::npos);
	CHECK(name == "Extrusion");
	CHECK(sandbox::DefaultName("sandbox.absent.key", "Repli {}", 3) == "Repli 3");
}
