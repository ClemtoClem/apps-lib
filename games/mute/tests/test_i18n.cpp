// Traductions de MUTE : games/mute/i18n/<code>.json.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include <ui/i18n.hpp>

#include "mute/core/items.hpp"
#include "mute/core/level.hpp"
#include "mute/core/props.hpp"
#include "mute/core/rules.hpp"
#include "mute/core/systems.hpp"
#include "mute/core/types.hpp"

namespace {

/// Clés `"mute.…"` d'un source ; celles finies par un point sont des préfixes complétés à l'exécution.
void CollectKeys(const std::filesystem::path &file, std::map<std::string, std::string> &keys) {
	std::ifstream in(file);
	const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	constexpr std::string_view kMarker = "\"mute.";
	for (size_t at = src.find(kMarker); at != std::string::npos; at = src.find(kMarker, at + 1)) {
		const std::string key = src.substr(at + 1, src.find('"', at + 1) - at - 1);
		if (key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._") == std::string::npos)
			keys.emplace(key, file.string());
	}
}

} // namespace

TEST(I18n, EveryTextIsTranslated) {
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "en"});
	REQUIRE(setup.ok);
	ui::Translator fr, en;
	REQUIRE(fr.LoadFile(setup.directory / "fr.json").IsOk());
	REQUIRE(en.LoadFile(setup.directory / "en.json").IsOk());
	std::map<std::string, std::string> keys;
	for (const char *folder : {"games/mute/src", "games/mute/include"})
		for (const auto &entry : std::filesystem::recursive_directory_iterator(folder))
			if (entry.path().extension() == ".cpp" || entry.path().extension() == ".hpp")
				CollectKeys(entry.path(), keys);
	const auto family = [&](const std::string &prefix, std::initializer_list<const char *> suffixes, const char *from) {
		for (const char *suffix : suffixes)
			keys.emplace(prefix + suffix, from);
	};
	for (int i = 0; i < int(mute::MapId::Count); ++i)
		family(std::string("mute.map.") + mute::MapName(mute::MapId(i)), {"", ".trait", ".text", ".brief"}, "lieu");
	for (int i = 0; i < int(mute::Difficulty::Count); ++i)
		family(std::string("mute.difficulty.") + mute::DifficultyName(mute::Difficulty(i)), {"", ".text"}, "difficulté");
	for (int i = 0; i < int(mute::Species::Count); ++i)
		for (const char *prefix : {"mute.sub.growl.", "mute.sub.pace."})
			family(prefix + std::string(mute::SpeciesDef(mute::Species(i)).id), {""}, "créature");
	for (int i = 0; i < int(mute::Species::Count); ++i)
		family(std::string("mute.species.") + mute::SpeciesDef(mute::Species(i)).id, {""}, "créature");
	for (size_t i = 0; i < mute::kRules; ++i)
		family(std::string("mute.rule.") + mute::SpecOf(mute::Rule(i)).id, {"", ".text"}, "règle");
	for (size_t i = 0; i < mute::kRobotTraits; ++i)
		family(std::string("mute.robot.") + mute::ScaleOf(mute::RobotTrait(i)).id, {"", ".text", ".unit"}, "axe du robot");
	for (size_t i = 0; i < mute::kMonsterTraits; ++i)
		family(std::string("mute.trait.") + mute::ScaleOf(mute::MonsterTrait(i)).id, {"", ".text", ".unit"}, "axe de créature");
	for (int i = 0; i < int(mute::ItemKind::Count); ++i)
		keys.emplace(mute::ItemDef(mute::ItemKind(i)).nameKey, "objet");
	for (int i = 0; i < int(mute::RoomKind::Count); ++i)
		family(std::string("mute.room.") + mute::RoomName(mute::RoomKind(i)), {""}, "pièce");
	for (int i = 0; i < int(mute::SystemKind::Count); ++i)
		family(std::string("mute.system.") + mute::SystemDef(mute::SystemKind(i)).id, {""}, "installation");
	for (int i = 0; i < int(mute::SystemEffect::Count); ++i)
		for (const char *prefix : {"mute.effect.", "mute.say.effect."})
			family(prefix + std::string(mute::EffectName(mute::SystemEffect(i))), {""}, "effet");
	family("mute.prop.tool_locker", {""}, "meuble");
	CHECK(keys.size() > 200);
	for (const auto &[key, file] : keys) {
		if (key.ends_with('.')) // préfixe : au moins un texte commence ainsi
			continue;
		const std::string *a = fr.Find(key), *b = en.Find(key);
		CHECK(a && b);
		if (!a || !b)
			std::printf("  traduction manquante : %s (%s)\n", key.c_str(), file.c_str());
		else if (!ui::SamePlaceholders(*a, *b)) {
			CHECK(false);
			std::printf("  champs différents : %s\n", key.c_str());
		}
	}
}
