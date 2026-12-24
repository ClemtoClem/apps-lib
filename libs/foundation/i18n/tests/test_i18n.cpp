#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include <i18n/i18n.hpp>

namespace {

std::filesystem::path TempTree(const char *name) {
	const std::filesystem::path root = std::filesystem::temp_directory_path() / name;
	std::error_code ec;
	std::filesystem::remove_all(root, ec);
	return root;
}

void Write(const std::filesystem::path &path, const char *text) {
	std::filesystem::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << text;
}

} // namespace

TEST(I18n_TranslatorJsonAndMerge) {
	i18n::Translator tr;
	const uint64_t v0 = tr.Version();
	auto loaded = tr.LoadJson(R"({"locale":"en","language":"English","strings":{"worldsettings.daylen":"Day length","n":3}})");
	REQUIRE(loaded.IsOk());
	CHECK_EQ(loaded.Value(), 1u);
	CHECK_EQ(tr.Locale(), std::string("en"));
	CHECK_EQ(tr.Language(), std::string("English"));
	CHECK(tr.Version() > v0);
	CHECK_EQ(tr.Tr("worldsettings.daylen"), std::string_view("Day length"));
	CHECK_EQ(tr.Tr("absent"), std::string_view("absent"));
	CHECK(tr.Find("absent") == nullptr);
	// Document plat : les métadonnées ne deviennent pas des clés.
	REQUIRE(tr.LoadJson(R"({"locale":"fr","language":"Français","ok":"Valider"})").IsOk());
	CHECK_EQ(tr.Tr("ok"), std::string_view("Valider"));
	CHECK(!tr.Contains("locale"));
	CHECK_EQ(tr.Locale(), std::string("fr"));
	// Erreur : table inchangée.
	CHECK(tr.LoadJson("[1, 2]").IsError());
	CHECK(tr.LoadJson("{ pas du json").IsError());
	CHECK_EQ(tr.Tr("ok"), std::string_view("Valider"));
	// Fusion : les clés absentes du complément sont conservées.
	REQUIRE(tr.MergeJson(R"({"strings":{"ok":"Valider !","autre":"Autre"}})").IsOk());
	CHECK_EQ(tr.Tr("ok"), std::string_view("Valider !"));
	CHECK_EQ(tr.Tr("autre"), std::string_view("Autre"));
}

TEST(I18n_FormatAndPlaceholders) {
	CHECK(i18n::SamePlaceholders("{} sur {:g}", "{} of {:g}"));
	CHECK(!i18n::SamePlaceholders("{} sur {}", "{} of"));
	CHECK(!i18n::SamePlaceholders("{}", "{ oops"));
	i18n::I18n().LoadJson(R"({"strings":{"sandbox.faces":"{} faces · {} edges","menu.file":"File"}})");
	CHECK_EQ(i18n::Fmt("sandbox.faces", 6, 12), std::string("6 faces · 12 edges"));
	CHECK_EQ(i18n::TrF("{} faces", 3), std::string("3 faces")); // repli sur la clé-motif
	CHECK_EQ(i18n::TrArg("Frame {}", "x"), std::string("Frame x"));
	constexpr std::string_view keys[] = {"menu.file", "absent"};
	const i18n::TrList list(keys);
	CHECK_EQ(list.views[0], std::string_view("File"));
	CHECK_EQ(list.views[1], std::string_view("absent"));
}

TEST(I18n_DiscoversLangOrI18nDirectory) {
	const std::filesystem::path root = TempTree("apps-lib-i18n-discovery");
	Write(root / "repo" / "apps" / "demo" / "lang" / "fr.json", R"({"locale":"fr","language":"Français","strings":{"hello":"Bonjour"}})");
	Write(root / "repo" / "apps" / "demo" / "lang" / "en.json", R"({"locale":"en","language":"English","strings":{"hello":"Hello"}})");
	Write(root / "repo" / "apps" / "demo" / "lang" / "ja.json", R"({"locale":"ja","language":"日本語","strings":{"hello":"こんにちは"}})");
	Write(root / "repo" / "games" / "other" / "i18n" / "fr.json", R"({"locale":"fr","strings":{"x":"x"}})");
	Write(root / "repo" / "games" / "other" / "i18n" / "en.json", R"({"locale":"en","strings":{"x":"y"}})");

	const std::filesystem::path demo = i18n::FindDirectory("demo", std::span<const std::filesystem::path>(&root, 1));
	CHECK_EQ(demo, root / "repo" / "apps" / "demo" / "lang");
	const std::filesystem::path other = i18n::FindDirectory("other", std::span<const std::filesystem::path>(&root, 1));
	CHECK_EQ(other, root / "repo" / "games" / "other" / "i18n");
	CHECK(i18n::FindDirectory("inconnue", std::span<const std::filesystem::path>(&root, 1)).empty());

	const auto languages = i18n::DiscoverLanguages(demo, "fr");
	REQUIRE(languages.size() == 3u);
	CHECK_EQ(languages[0].code, std::string("fr"));
	CHECK_EQ(languages[1].code, std::string("en"));
	CHECK_EQ(languages[2].code, std::string("ja"));
	CHECK_EQ(languages[2].name, std::string("日本語"));

	const i18n::SetupResult setup = i18n::Setup({.appName = "demo",
												 .source = "fr",
												 .fallback = "en",
												 .language = "",
												 .preferred = {"ja-JP", "en"},
												 .directory = {},
												 .searchRoots = {root}});
	REQUIRE(setup.ok);
	CHECK_EQ(setup.directory, demo);
	CHECK_EQ(setup.language, std::string("ja"));
	CHECK_EQ(i18n::CurrentLanguage(), std::string_view("ja"));
	CHECK_EQ(i18n::Tr("hello"), std::string_view("こんにちは"));
	CHECK_EQ(i18n::LanguageDirectory(), demo);
	REQUIRE(i18n::Languages().size() == 3u);
	std::filesystem::remove_all(root);
}

TEST(I18n_LoadLanguageFallbackAndAtomicity) {
	const std::filesystem::path root = TempTree("apps-lib-i18n-load");
	Write(root / "fr.json", R"({"locale":"fr","language":"Français","strings":{"common.ok":"Valider","common.onlyFr":"Seulement"}})");
	Write(root / "en.json", R"({"locale":"en","language":"English","strings":{"common.ok":"Confirm"}})");
	REQUIRE(i18n::LoadLanguage("en", root));
	CHECK_EQ(i18n::CurrentLanguage(), std::string_view("en"));
	CHECK_EQ(i18n::Tr("common.ok"), std::string_view("Confirm"));
	CHECK_EQ(i18n::Tr("common.onlyFr"), std::string_view("Seulement")); // repli sur la source
	CHECK(!i18n::LoadLanguage("xx", root)); // fichier absent : langue précédente gardée
	CHECK_EQ(i18n::CurrentLanguage(), std::string_view("en"));
	CHECK_EQ(i18n::Tr("common.ok"), std::string_view("Confirm"));
	CHECK(!i18n::LoadLanguage("../en", root)); // jamais un chemin
	REQUIRE(i18n::LoadLanguage("fr", root));
	CHECK_EQ(i18n::Tr("common.ok"), std::string_view("Valider"));
	std::filesystem::remove_all(root);
}
