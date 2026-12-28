// Catalogues de Voxelia : mêmes clés et mêmes champs dans les quatre langues, clés des
// sources présentes, chargement et repli.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>

#include "voxelia/content/content.hpp"

namespace {

const std::filesystem::path kCatalog = std::filesystem::path("games/voxelia/i18n");

std::set<std::string> KeysInSource(const std::string &path) {
	std::ifstream in(path);
	const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	std::set<std::string> keys;
	for (const std::string_view marker : {"ui::Tr(\"", "ui::TrF(\"", "ui::TrN(\"", "i18n::Fmt(\"", "i18n::Tr(\""}) {
		for (size_t at = src.find(marker); at != std::string::npos; at = src.find(marker, at + 1)) {
			size_t i = at + marker.size();
			std::string key;
			for (; i < src.size() && src[i] != '"'; ++i)
				key += src[i] == '\\' ? src[++i] : src[i];
			if (key.find('.') != std::string::npos)
				keys.insert(key);
		}
	}
	return keys;
}

} // namespace

TEST(Voxelia_I18nCatalogsCompleteAndConsistent) {
	std::vector<std::string> files;
	for (const char *code : {"fr", "en", "ja", "zh-CN"})
		files.push_back(std::string(code) + ".json");
	std::set<std::string> reference;
	for (const std::string &file : files) {
		const std::filesystem::path path = kCatalog / file;
		REQUIRE(std::filesystem::exists(path));
		REQUIRE(std::filesystem::exists(path));
		i18n::Translator tr;
		REQUIRE(tr.LoadFile(path).IsOk());
		CHECK_EQ(tr.Locale(), path.stem().string());
		CHECK(!tr.Language().empty());
		std::set<std::string> keys;
		for (const auto &[key, value] : tr.Table()) {
			CHECK(!value.empty());
			keys.insert(key);
		}
		if (reference.empty()) {
			reference = keys;
		} else {
			CHECK(keys == reference);
		}
	}
	CHECK(reference.size() > 700);
}

TEST(Voxelia_I18nPlaceholdersMatch) {
	i18n::Translator source;
	REQUIRE(source.LoadFile(kCatalog / "fr.json").IsOk());
	for (const char *code : {"en", "ja", "zh-CN"}) {
		i18n::Translator tr;
		REQUIRE(tr.LoadFile(kCatalog / (std::string(code) + ".json")).IsOk());
		for (const auto &[key, text] : tr.Table()) {
			const std::string *reference = source.Find(key);
			REQUIRE(reference != nullptr);
			if (!i18n::SamePlaceholders(*reference, text)) {
				std::printf("  champs différents pour %s (%s)\n", key.c_str(), code);
				CHECK(false);
			}
		}
	}
}

TEST(Voxelia_I18nSourceKeysExistAndSwitch) {
	i18n::SetupOptions options;
	options.appName = "voxelia";
	options.source = "fr";
	options.fallback = "en";
	options.language = "en";
	const i18n::SetupResult setup = i18n::Setup(options);
	REQUIRE(setup.ok);
	REQUIRE(setup.languages.size() == 4u);
	i18n::Translator fr;
	REQUIRE(fr.LoadFile(setup.directory / "fr.json").IsOk());
	size_t checked = 0;
	for (const char *file : {"games/voxelia/src/game/hud.cpp", "games/voxelia/src/game/hud_view.cpp", "games/voxelia/src/game/forms.cpp",
							 "games/voxelia/src/app/menus.cpp", "games/voxelia/src/studio/studio.cpp", "games/voxelia/src/studio/panels.cpp"})
		for (const std::string &key : KeysInSource(file)) {
			if (key.starts_with("studio.plugins.new") || key.ends_with(".") || key.ends_with(".x") || key.find("{}") != std::string::npos)
				continue; // clés construites à l'exécution
			if (!i18n::I18n().Contains(key) || !fr.Contains(key)) {
				std::printf("  clé absente du catalogue : %s (%s)\n", key.c_str(), file);
				CHECK(false);
			}
			++checked;
		}
	CHECK(checked > 200);
	// Changement de langue à chaud : japonais, puis chinois simplifié.
	REQUIRE(i18n::LoadLanguage("ja", setup.directory, "fr"));
	CHECK_EQ(i18n::CurrentLanguage(), std::string_view("ja"));
	CHECK(i18n::Tr("ui.inventory.title") != std::string_view("Inventory"));
	REQUIRE(i18n::LoadLanguage("zh-CN", setup.directory, "fr"));
	CHECK_EQ(i18n::CurrentLanguage(), std::string_view("zh-CN"));
	CHECK(i18n::Tr("ui.inventory.title") != std::string_view("Inventory"));
}

// Chaque texte visible des plugins a sa clé dans les quatre langues, et change de langue sans recharger.
TEST(Voxelia_I18nPluginTextsTranslatedAndSwitch) {
	jobs::ThreadPool pool{4};
	voxelia::Content content;
	REQUIRE(content.Load("games/voxelia/plugins", {}, pool));
	const voxel::BlockId stone = content.blocks.Find("vanilla:stone");
	content.ApplyLanguage("fr");
	CHECK(content.sourceTexts.size() > 4000);
	for (const voxel::PluginInfo &plugin : content.plugins.Plugins())
		for (const char *code : {"fr", "en", "ja", "zh-CN"}) {
			i18n::Translator tr;
			REQUIRE(tr.LoadFile(plugin.directory / "i18n" / (std::string(code) + ".json")).IsOk());
			const std::string prefix = "." + plugin.id + ".";
			for (const auto &[key, text] : content.sourceTexts)
				if (const size_t dot = key.find('.'); key.compare(dot, prefix.size(), prefix) == 0 && !tr.Contains(text) && !i18n::I18n().Contains(text)) {
					std::printf("  %s : clé absente de %s\n", key.c_str(), code);
					CHECK(false);
				}
		}
	content.ApplyLanguage("ja");
	CHECK_EQ(content.blocks.Get(stone).displayName, std::string("石"));
	const std::string message = content.ItemMessage(voxelia::ItemId(stone));
	content.ApplyLanguage("en");
	CHECK_EQ(content.blocks.Get(stone).displayName, std::string("Stone"));
	CHECK_EQ(i18n::Localize(message), std::string("Stone"));
	content.ApplyLanguage("fr");
	CHECK_EQ(content.blocks.Get(stone).displayName, std::string("Pierre"));
}
