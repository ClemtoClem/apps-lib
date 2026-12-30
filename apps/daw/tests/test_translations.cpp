// test_translations.cpp — Chaque langue porte tous les textes, avec les mêmes emplacements.
#include <cpp-maker/test.hpp>

#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include <dataio/json.hpp>
#include <sdl3/core/structs.hpp>

#include "daw/presets.hpp"
#include "daw/project.hpp"

namespace {

const std::filesystem::path kRoot = std::filesystem::path(__FILE__).parent_path().parent_path();
using Texts = std::map<std::string, std::string>;

Texts Read(const char *code) {
	Texts out;
	const auto root = dataio::LoadJsonFile((kRoot / "i18n" / (std::string(code) + ".json")).string());
	if (!root)
		return out;
	if (const dataio::NodePtr strings = (*root)->Get("strings"))
		for (const auto &[key, text] : strings->AsObject())
			out.emplace(std::string(key), std::string(text->AsString()));
	return out;
}

/// Emplacements `{…}` d'un texte, dans l'ordre.
std::vector<std::string> Slots(const std::string &text) {
	static const std::regex slot("\\{[^}]*\\}");
	return {std::sregex_token_iterator(text.begin(), text.end(), slot), {}};
}

/// Clés écrites dans le code (entières), et libellés d'historique donnés à `Commit`.
std::set<std::string> SourceKeys() {
	std::set<std::string> out;
	static const std::regex whole("\"(daw\\.[a-z0-9_.-]*[a-z0-9_])\""), label("(?:Commit|RemoteEdit)\\(\"([a-z.]+)\""), action("add\\(\"([a-z_]+)\"");
	for (const char *folder : {"src", "include/daw"})
		for (const auto &entry : std::filesystem::recursive_directory_iterator(kRoot / folder)) {
			if (!entry.is_regular_file())
				continue;
			std::ifstream file(entry.path());
			const std::string code{std::istreambuf_iterator<char>(file), {}};
			for (std::sregex_iterator it(code.begin(), code.end(), whole), end; it != end; ++it)
				out.insert((*it)[1]);
			for (std::sregex_iterator it(code.begin(), code.end(), label), end; it != end; ++it)
				out.insert("daw.edit." + (*it)[1].str());
			for (std::sregex_iterator it(code.begin(), code.end(), action), end; it != end; ++it)
				out.insert("daw.action." + (*it)[1].str());
		}
	return out;
}

} // namespace

TEST(Translations, EveryLanguageIsComplete) {
	const Texts source = Read("fr");
	CHECK(source.size() > 300);
	for (const char *code : {"en", "ja", "zh-CN"}) {
		const Texts texts = Read(code);
		CHECK_EQ(texts.size(), source.size());
		for (const auto &[key, text] : source) {
			const auto it = texts.find(key);
			const bool good = it != texts.end() && !it->second.empty() && Slots(it->second) == Slots(text);
			CHECK(good);
			if (!good)
				std::printf("%s : %s\n", code, key.c_str());
		}
	}
}

TEST(Translations, EveryKeyOfTheCodeExists) {
	std::set<std::string> keys = SourceKeys();
	CHECK(keys.size() > 200);
	const auto params = [&](std::span<const audio::ParamInfo> infos) {
		for (const audio::ParamInfo &i : infos) {
			keys.insert(std::format("daw.param.{}", i.id));
			for (const std::string_view choice : i.choices)
				if (choice.front() < '0' || choice.front() > '9')
					keys.insert(std::format("daw.choice.{}", choice));
		}
	};
	params(audio::Strip::Infos());
	params(audio::Plan::TransportInfos());
	for (size_t k = 0; k < audio::kInstrumentKinds; ++k) {
		params(audio::InstrumentParams(audio::InstrumentKind(k)));
		keys.insert(std::format("daw.instrument.{}", audio::InstrumentId(audio::InstrumentKind(k))));
	}
	for (size_t k = 0; k < audio::kEffectKinds; ++k) {
		params(audio::EffectParams(audio::EffectKind(k)));
		keys.insert(std::format("daw.effect.{}", audio::EffectId(audio::EffectKind(k))));
	}
	for (const daw::TrackKind kind : {daw::TrackKind::Instrument, daw::TrackKind::Audio, daw::TrackKind::Automation, daw::TrackKind::Beat})
		keys.insert(std::format("daw.track.{}", daw::TrackKindId(kind)));
	for (const daw::Preset &p : daw::FactoryPresets()) {
		keys.insert(p.name);
		keys.insert(p.category);
	}
	for (const char *panel : {"song", "beat", "pianoroll", "automation", "mixer", "analysis", "plugins", "browser", "inspector"}) {
		keys.insert(std::format("daw.panel.{}", panel));
		keys.insert(std::format("daw.action.view_{}", panel));
	}
	const Texts source = Read("fr");
	for (const std::string &key : keys) {
		CHECK(source.contains(key));
		if (!source.contains(key))
			std::printf("absente : %s\n", key.c_str());
	}
}

TEST(Model, TrackColorsAreKnownAndDistinct) {
	std::set<uint32_t> seen;
	for (const std::string_view name : daw::TrackColors()) {
		const auto color = sdl3::Color::FromName(name);
		CHECK(color.has_value());
		if (color)
			seen.insert(uint32_t(color->r) << 16 | uint32_t(color->g) << 8 | color->b);
	}
	CHECK_EQ(seen.size(), daw::TrackColors().size());
}
