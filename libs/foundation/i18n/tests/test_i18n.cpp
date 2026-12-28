#include <cpp-maker/test.hpp>

#include <algorithm>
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

TEST(I18n_PlaceholdersReorderAndEscape) {
	CHECK(i18n::SamePlaceholders("{} par {}", "{1} {0}"));
	CHECK(!i18n::SamePlaceholders("{} par {}", "{0} {0}"));
	CHECK(!i18n::SamePlaceholders("{} {}", "{0} {}")); // numéros et champs automatiques mêlés
	CHECK(i18n::SamePlaceholders("{{x}} {}", "{} {{x}}"));
	CHECK(!i18n::SamePlaceholders("{", "{")); // mal formé : jamais formatable
}

TEST(I18n_FallbackChainOverlaysAndBadFields) {
	const std::filesystem::path root = TempTree("apps-lib-i18n-chain");
	Write(root / "app" / "fr.json", R"({"locale":"fr","strings":{"a.fr":"fr","a.en":"fr","a.ja":"fr","a.n":"{} sur {}"}})");
	Write(root / "app" / "en.json", R"({"locale":"en","strings":{"a.en":"en","a.ja":"en","a.n":"{} of {}"}})");
	Write(root / "app" / "ja.json", R"({"locale":"ja","language":"日本語","strings":{"a.ja":"日本","a.n":"{} だけ"}})");
	Write(root / "plugin" / "en.json", R"({"locale":"en","strings":{"block.m.x.name":"Stone","a.ja":"plugin"}})");
	i18n::CatalogRequest request{.code = "ja", .source = "fr", .fallback = "en", .directory = root / "app", .overlays = {root / "plugin"}};
	i18n::Catalog catalog = i18n::BuildCatalog(request);
	REQUIRE(catalog.ok);
	CHECK_EQ(catalog.translator.Tr("a.ja"), std::string_view("日本")); // l'application prime sur le plugin
	CHECK_EQ(catalog.translator.Tr("a.en"), std::string_view("en"));
	CHECK_EQ(catalog.translator.Tr("a.fr"), std::string_view("fr"));
	CHECK_EQ(catalog.translator.Tr("block.m.x.name"), std::string_view("Stone"));
	CHECK_EQ(catalog.translator.Tr("a.n"), std::string_view("{} of {}")); // champs faux : écartée
	CHECK_EQ(catalog.problems.size(), size_t(1));
	const uint64_t version = i18n::I18n().Version();
	REQUIRE(i18n::InstallCatalog(std::move(catalog)));
	CHECK(i18n::I18n().Version() > version);
	CHECK_EQ(i18n::Tr("a.absente"), std::string_view("a.absente"));
	CHECK_EQ(i18n::Tr("Texte. Source"), std::string_view("Texte. Source")); // pas une clé
	CHECK(i18n::MissingKeys() == std::vector<std::string>{"a.absente"});
	// La langue demandée passe après le repli, même si c'est la langue des sources.
	request.code = "fr";
	CHECK_EQ(i18n::BuildCatalog(request).translator.Tr("a.en"), std::string_view("fr"));
	request.code = "xx";
	CHECK(!i18n::InstallCatalog(i18n::BuildCatalog(request)));
	CHECK_EQ(i18n::CurrentLanguage(), std::string_view("ja"));
	// Une langue apportée par un plugin seul est proposée et se charge ; le reste vient du repli.
	Write(root / "plugin" / "br.json", R"({"locale":"br","language":"Brezhoneg","strings":{"block.m.x.name":"Maen"}})");
	request.code = "br";
	i18n::Catalog breton = i18n::BuildCatalog(request);
	REQUIRE(breton.ok);
	CHECK_EQ(breton.translator.Tr("block.m.x.name"), std::string_view("Maen"));
	CHECK_EQ(breton.translator.Tr("a.en"), std::string_view("en"));
	CHECK_EQ(breton.translator.Language(), std::string("Brezhoneg"));
	REQUIRE(i18n::InstallCatalog(std::move(breton)));
	CHECK(std::ranges::contains(i18n::Languages(), std::string("br"), &i18n::LanguageInfo::code));
	std::filesystem::remove_all(root);
}

TEST(I18n_LanguageNames) {
	CHECK_EQ(i18n::LanguageName("pt-BR"), std::string("Português (Brasil)"));
	CHECK_EQ(i18n::LanguageName("de-AT"), std::string("Deutsch"));
	CHECK_EQ(i18n::LanguageName("tlh"), std::string("tlh"));
	CHECK(i18n::ValidLanguageCode("pt-BR"));
	CHECK(!i18n::ValidLanguageCode("../en"));
	CHECK(!i18n::ValidLanguageCode(""));
}

TEST(I18n_PluralsAndFormats) {
	CHECK_EQ(i18n::PluralCategory("fr", 0), std::string_view("one"));
	CHECK_EQ(i18n::PluralCategory("en", 0), std::string_view("other"));
	CHECK_EQ(i18n::PluralCategory("fr-FR", 2'000'000), std::string_view("many"));
	CHECK_EQ(i18n::PluralCategory("zh-CN", 1), std::string_view("other"));
	CHECK_EQ(i18n::PluralCategory("ru", 22), std::string_view("few"));
	const std::filesystem::path root = TempTree("apps-lib-i18n-plural");
	Write(root / "fr.json", R"({"locale":"fr","strings":{"w.one":"{} monde","w.other":"{} mondes"}})");
	Write(root / "en.json", R"({"locale":"en","strings":{"w.one":"{} world","w.other":"{} worlds"}})");
	Write(root / "ja.json", R"({"locale":"ja","strings":{"w.one":"{} 個","w.other":"{} 個"}})");
	REQUIRE(i18n::LoadLanguage("fr", root));
	CHECK_EQ(i18n::TrN("w", 0), std::string("0 monde"));
	CHECK_EQ(i18n::TrN("w", 1500), std::string("1\u202F500 mondes"));
	CHECK_EQ(i18n::FormatNumber(-1234567.891, 2), std::string("-1\u202F234\u202F567,89"));
	CHECK_EQ(i18n::FormatPercent(0.5), std::string("50\u00A0%"));
	CHECK_EQ(i18n::FormatBytes(1536 * 1024), std::string("1,5 Mo"));
	CHECK_EQ(i18n::FormatDate(2026, 12, 5), std::string("05/12/2026"));
	CHECK_EQ(i18n::FormatTime(14, 5), std::string("14:05"));
	REQUIRE(i18n::LoadLanguage("en", root));
	CHECK_EQ(i18n::TrN("w", 1), std::string("1 world"));
	CHECK_EQ(i18n::FormatNumber(1234.5, 1), std::string("1,234.5"));
	CHECK_EQ(i18n::FormatDate(2026, 12, 5), std::string("12/05/2026"));
	CHECK_EQ(i18n::FormatTime(0, 5), std::string("12:05 AM"));
	REQUIRE(i18n::LoadLanguage("ja", root));
	CHECK_EQ(i18n::TrN("w", 1), std::string("1 個"));
	CHECK_EQ(i18n::FormatDate(2026, 12, 5), std::string("2026/12/05"));
	// Pseudo-localisation : champs gardés, texte allongé.
	REQUIRE(i18n::LoadLanguage(i18n::kPseudoLanguage, root));
	CHECK(i18n::SamePlaceholders("{} worlds", i18n::Tr("w.other")));
	CHECK(i18n::Tr("w.other").size() > std::string_view("{} worlds").size());
	std::filesystem::remove_all(root);
}

TEST(I18n_TransportableMessages) {
	const std::filesystem::path root = TempTree("apps-lib-i18n-msg");
	Write(root / "fr.json", R"json({"locale":"fr","strings":{"m.join":"{} rejoint la partie ({})","m.role":"administrateur","m.pos":"en {:.1f}, à {:02}:{:02}","m.n.one":"{} bloc","m.n.other":"{} blocs"}})json");
	Write(root / "ja.json", R"json({"locale":"ja","strings":{"m.join":"{1}の{0}が参加","m.role":"管理者","m.pos":"{:.1f}、{:02}:{:02}","m.n.one":"{} 個","m.n.other":"{} 個"}})json");
	const std::string join = i18n::Msg("m.join", "Ada", i18n::Msg("m.role"));
	REQUIRE(i18n::LoadLanguage("fr", root));
	CHECK_EQ(i18n::Localize("> " + join + " !"), std::string("> Ada rejoint la partie (administrateur) !"));
	CHECK_EQ(i18n::Localize(i18n::Msg("m.pos", 1.25f, 7, 5)), std::string("en 1.2, à 07:05"));
	CHECK_EQ(i18n::Localize(i18n::Msg("m.n", 1)) + i18n::Localize(i18n::Msg("m.n", 3)), std::string("1 bloc3 blocs"));
	REQUIRE(i18n::LoadLanguage("ja", root)); // même chaîne, autre lecteur, autre ordre
	CHECK_EQ(i18n::Localize(join), std::string("管理者のAdaが参加"));
	// Données hostiles ou tronquées : jamais d'arrêt, plus aucune marque.
	CHECK_EQ(i18n::Localize("texte {} brut"), std::string("texte {} brut"));
	CHECK_EQ(i18n::Localize(i18n::Msg("m.pos", "x{}", "{:9}")), std::string("x{}、{:9}:"));
	for (size_t n = 0; n <= join.size(); ++n)
		CHECK(i18n::Localize(std::string_view(join).substr(0, n)).find_first_of("\x1D\x1E\x1F") == std::string::npos);
	(void)i18n::Localize(std::string(5000, '\x1E'));
	CHECK_EQ(i18n::Localize(i18n::StripControls(join)), std::string("m.joinAdam.role"));
	std::filesystem::remove_all(root);
}
