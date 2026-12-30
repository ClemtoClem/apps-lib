// test_plugins.cpp — Plugins livrés : chargement, textes, justesse, remplacement et projets sans eux.
#include <cpp-maker/test.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <dataio/json.hpp>

#include "daw/plan_builder.hpp"
#include "daw/plugins/dsp.hpp"
#include "daw/plugins/host.hpp"
#include "daw/presets.hpp"
#include "daw/storage.hpp"

namespace {

using namespace daw;

const std::filesystem::path kRoot = std::filesystem::path(__FILE__).parent_path().parent_path();
constexpr float kRate = 48000.f;

/// Bibliothèques livrées, chargées une fois. Elles se compilent à part : `cpp-maker build release <id>…`.
PluginHost &Bundled() {
	static PluginHost host(kRoot / "plugins");
	static const bool once = [] {
		host.Scan();
		(void)host.LoadReady();
		return true;
	}();
	(void)once;
	return host;
}

using Texts = std::map<std::string, std::string>;
Texts Catalog(const std::filesystem::path &file) {
	Texts out;
	if (const auto root = dataio::LoadJsonFile(file.string()); root && *root) {
		const dataio::NodePtr strings = (*root)->Get("strings") ? (*root)->Get("strings") : *root;
		for (const auto &[key, text] : strings->AsObject())
			out.emplace(std::string(key), std::string(text->AsString()));
	}
	return out;
}

/// Choix d'un réglage d'instrument.
std::span<const std::string_view> Choices(audio::InstrumentKind kind, std::string_view param) {
	const auto infos = audio::InstrumentParams(kind);
	const auto it = std::ranges::find(infos, param, &audio::ParamInfo::id);
	return it == infos.end() ? std::span<const std::string_view>{} : it->choices;
}

/// Crête du spectre la plus forte à moins d'un demi-ton de `expected` : les cloches n'ont pas de période.
float Partial(std::span<const float> x, float expected) {
	float best = 0.f, found = expected;
	for (float cents = -50.f; cents <= 50.f; cents += 1.f) {
		const double hz = double(expected) * std::exp2(double(cents) / 1200.0), turn = 6.283185307179586 * hz / double(kRate);
		double re = 0.0, im = 0.0;
		for (size_t i = 0; i < x.size(); ++i) {
			const double w = 0.5 - 0.5 * std::cos(6.283185307179586 * double(i) / double(x.size()));
			re += w * double(x[i]) * std::cos(turn * double(i));
			im += w * double(x[i]) * std::sin(turn * double(i));
		}
		if (const auto power = float(re * re + im * im); power > best) {
			best = power;
			found = float(hz);
		}
	}
	return found;
}

/// Fréquence fondamentale par autocorrélation, cherchée à une quinte près autour de `expected`. Une
/// moyenne glissante écarte d'abord les partiels inharmoniques (marteau, lame), qui déplacent le sommet.
float Pitch(std::span<const float> raw, float expected) {
	std::vector<float> x(raw.size());
	const auto width = size_t(kRate / (expected * 4.f));
	double window = 0.0;
	for (size_t i = 0; i < x.size(); ++i) {
		window += double(raw[i]) - (i >= width ? double(raw[i - width]) : 0.0);
		x[i] = float(window);
	}
	const auto low = size_t(kRate / (expected * 1.5f)), high = size_t(kRate / (expected / 1.5f));
	std::vector<double> sums(high + 2);
	for (size_t lag = low - 1; lag <= high + 1; ++lag) {
		double sum = 0.0, a = 1e-12, b = 1e-12;
		for (size_t i = 0; i + high + 1 < x.size(); ++i) {
			sum += double(x[i]) * double(x[i + lag]);
			a += double(x[i]) * double(x[i]);
			b += double(x[i + lag]) * double(x[i + lag]);
		}
		sums[lag] = sum / std::sqrt(a * b);
	}
	const size_t best = size_t(std::max_element(sums.begin() + std::ptrdiff_t(low), sums.begin() + std::ptrdiff_t(high) + 1) - sums.begin());
	const double a = sums[best - 1], b = sums[best], c = sums[best + 1], bend = a - 2.0 * b + c;
	return kRate / float(double(best) + (std::fabs(bend) > 1e-12 ? 0.5 * (a - c) / bend : 0.0));
}

} // namespace

TEST(Plugins, EveryBundledPluginLoads) {
	CHECK(Bundled().Plugins().size() >= 14);
	for (const Plugin &p : Bundled().Plugins()) {
		CHECK(p.status == Plugin::Status::Loaded);
		if (p.status != Plugin::Status::Loaded)
			std::printf("%s : %s %s (cpp-maker build release %s)\n", p.id.c_str(), std::string(PluginStatusId(p.status)).c_str(), p.error.c_str(), p.id.c_str());
	}
}

TEST(Plugins, EveryTextIsTranslated) {
	std::set<std::string> missing;
	for (const char *language : {"fr", "en", "ja", "zh-CN"}) {
		const Texts app = Catalog(kRoot / "i18n" / (std::string(language) + ".json"));
		for (const Plugin &p : Bundled().Plugins()) {
			const Texts own = Catalog(p.directory / "i18n" / (std::string(language) + ".json"));
			const Texts source = Catalog(p.directory / "i18n" / "fr.json");
			CHECK_EQ(own.size(), source.size());
			const auto need = [&](const std::string &key) {
				if (const auto it = own.find(key); it == own.end() || it->second.empty())
					missing.insert(std::format("{} {}", language, key));
			};
			const auto lookup = [&](std::string_view family, std::string_view id) {
				if (id.empty() || (family == "choice" && id.front() >= '0' && id.front() <= '9'))
					return;
				const auto known = [&](std::string_view name) { return own.contains(std::format("plugin.{}.{}.{}", p.id, family, name)) || app.contains(std::format("daw.{}.{}", family, name)); };
				const size_t bar = id.rfind('_');
				const bool numbered = bar != std::string_view::npos && bar + 1 < id.size() && id.find_first_not_of("0123456789", bar + 1) == std::string_view::npos;
				if (!known(id) && !(numbered && known(id.substr(0, bar))))
					missing.insert(std::format("{} {}.{}{}", language, family, id, app.empty() ? " (catalogue absent)" : std::format(" [{}]", p.id)));
			};
			need(p.name);
			need(p.description);
			for (const std::string &type : p.types) {
				need(std::format("plugin.{}.{}", p.id, type.substr(type.find(':') + 1)));
				audio::EffectKind e{};
				audio::InstrumentKind i{};
				const audio::NodeInfo info = audio::EffectFromId(type, e) ? audio::EffectInfo(e) : audio::InstrumentFromId(type, i) ? audio::InstrumentInfo(i) : audio::NodeInfo{};
				lookup("category", info.category);
				for (const audio::ParamInfo &q : info.params) {
					lookup("param", q.id);
					lookup("group", q.group);
					for (const std::string_view choice : q.choices)
						lookup("choice", choice);
				}
				for (const audio::OutputInfo &o : info.outputs)
					lookup("output", o.id);
			}
		}
	}
	CHECK(missing.empty());
	for (const std::string &m : missing)
		std::printf("sans texte : %s\n", m.c_str());
}

TEST(Plugins, PitchedInstrumentsPlayInTune) {
	(void)Bundled();
	struct Case {
		const char *type;
		int key;
		std::vector<std::pair<const char *, float>> params;
	};
	std::vector<Case> cases = {{"synths:fm", 57, {}}, {"synths:wavetable", 57, {{"detune", 0.f}, {"sub", 0.f}}}, {"synths:granular", 60, {{"pitch_spray", 0.f}, {"position", 0.3f}}}};
	const auto models = [](const char *type, const char *param) {
		audio::InstrumentKind kind{};
		return audio::InstrumentFromId(type, kind) ? Choices(kind, param) : std::span<const std::string_view>{};
	};
	const auto pianos = models("acoustic:piano", "model"), guitars = models("acoustic:guitar", "model"), sections = models("acoustic:orchestra", "section");
	const auto mallets = models("acoustic:mallets", "model"), organs = models("acoustic:organ", "model");
	CHECK(pianos.size() >= 12 && guitars.size() >= 31 && sections.size() >= 44 && mallets.size() >= 21 && organs.size() >= 10);
	const auto rank = [](size_t i) { return float(i); };
	for (const int key : {45, 57, 72}) {
		for (size_t m = 0; m < pianos.size(); ++m)
			cases.push_back({"acoustic:piano", key, {{"model", rank(m)}, {"hammer", 0.f}, {"detune", 0.f}, {"hardness", 0.f}}});
		for (size_t m = 0; m < guitars.size(); ++m) // les basses sonnent une octave plus bas
			cases.push_back({"acoustic:guitar", guitars[m].ends_with("_bass") ? key + 12 : key, {{"model", rank(m)}, {"transpose", 0.f}}});
	}
	for (size_t s = 0; s < sections.size(); ++s)
		cases.push_back({"acoustic:orchestra", 69, {{"section", rank(s)}, {"players", 0.f}, {"vibrato_depth", 0.f}, {"ensemble", 0.f}, {"hall", 0.f}}});
	for (size_t m = 0; m < organs.size(); ++m)
		cases.push_back({"acoustic:organ", 60, {{"model", rank(m)}, {"hall", 0.f}, {"click", 0.f}, {"foot_16", 0.f}, {"foot_quint", 0.f}, {"detune", 0.f}}});
	for (size_t m = 0; m < mallets.size(); ++m)
		cases.push_back({"acoustic:mallets", 60, {{"model", rank(m)}, {"hall", 0.f}, {"stick", 0.f}, {"detune", 0.f}}});
	for (const float wave : {0.f, 1.f, 2.f, 3.f, 4.f})
		cases.push_back({"synths:chip", 60, {{"wave", wave}}});
	for (const float vowel : {0.f, 1.f, 2.f, 3.f, 4.f})
		cases.push_back({"synths:singer", 57, {{"voice_range", 2.f}, {"vowel_start", vowel}, {"vibrato", 0.f}, {"breath", 0.f}}});
	cases.push_back({"synths:additive", 57, {{"detune", 0.f}}});
	cases.push_back({"synths:string_machine", 57, {{"ensemble", 0.f}}});
	for (const Case &c : cases) {
		audio::InstrumentKind kind{};
		const bool found = audio::InstrumentFromId(c.type, kind) && audio::InstrumentInfo(kind).available;
		CHECK(found);
		if (!found)
			continue;
		const auto instrument = audio::MakeInstrument(kind, kRate);
		for (const auto &[param, value] : c.params)
			CHECK(instrument->Params().Set(param, value));
		std::vector<float> l(9600), r(9600);
		for (size_t i = 0; i < l.size(); i += audio::kBlockFrames) {
			const audio::NoteEvent on{.type = audio::NoteEvent::Type::On, .key = uint8_t(c.key), .frame = 0, .id = 1, .velocity = 0.7f};
			instrument->Process(i == 0 ? std::span(&on, 1) : std::span<const audio::NoteEvent>{}, l.data() + i, r.data() + i, audio::kBlockFrames);
		}
		const bool bass = std::string_view(c.type) == "acoustic:guitar" && guitars[size_t(c.params.front().second)].ends_with("_bass");
		const float expected = audio::KeyFrequency(float(c.key - (bass ? 12 : 0)));
		const bool bars = std::string_view(c.type) == "acoustic:mallets" || (std::string_view(c.type) == "acoustic:piano" && pianos[size_t(c.params.front().second)] == "toy_piano");
		const float hz = bars ? Partial(std::span(l).subspan(480), expected) : Pitch(std::span(l).subspan(2400), expected);
		const float cents = 1200.f * std::log2(hz / expected);
		CHECK(std::fabs(cents) < 12.f);
		if (std::fabs(cents) >= 12.f)
			std::printf("%s touche %d réglage %.0f : %.1f Hz au lieu de %.1f (%.0f cents)\n", c.type, c.key, double(c.params.empty() ? 0.f : c.params.front().second), double(hz), double(expected), double(cents));
	}
}

TEST(Plugins, SweepFilterMatchesTheBiquadAndStaysStable) {
	using plugin::SweepFilter;
	for (const auto &[kind, reference] : {std::pair{SweepFilter::Kind::LowPass, audio::BiQuadKind::LowPass}, std::pair{SweepFilter::Kind::BandPass, audio::BiQuadKind::BandPass}})
		for (const float hz : {90.f, 1200.f, 15000.f}) {
			SweepFilter sweep;
			audio::BiQuad fixed;
			sweep.Set(kind, kRate, hz, 4.f);
			fixed.Design(reference, kRate, hz, 4.f);
			float gap = 0.f;
			for (int i = 0; i < 4000; ++i) {
				const float x = i == 0 ? 1.f : 0.f;
				gap = std::max(gap, std::fabs(sweep.Step(x) - fixed.Step(x)));
			}
			CHECK(gap < 1e-3f);
		}
	// Coupure qui saute d'un bout à l'autre toutes les 16 trames, résonance maximale.
	plugin::Random random(7);
	SweepFilter filter;
	float peak = 0.f;
	for (int i = 0; i < 200000; ++i) {
		if (i % 16 == 0)
			filter.Set(SweepFilter::Kind::LowPass, kRate, 20.f * std::exp2(random.Unit() * 10.f), 12.f);
		peak = std::max(peak, std::fabs(filter.Step(random.Signed())));
	}
	CHECK(peak < 40.f);
}

TEST(Plugins, SequencerPlaysEachStepOnce) {
	(void)Bundled();
	audio::InstrumentKind kind{};
	REQUIRE(audio::InstrumentFromId("rhythm:drum_machine", kind));
	const auto machine = audio::MakeInstrument(kind, kRate);
	for (size_t i = 0; i < machine->Params().Count(); ++i)
		if (machine->Params().Info(i).id.starts_with("pattern_"))
			machine->Params().Set(i, 0.f);
	machine->Params().Set("pattern_4", 65535.f); // charleston fermé, à chaque pas
	machine->Params().Set("accent_level", 0.f);
	machine->Params().Set("humanize", 0.f);
	// 133 BPM : les pas tombent n'importe où dans les blocs.
	std::vector<float> l(size_t(kRate) * 4 / audio::kBlockFrames * audio::kBlockFrames), r(l.size());
	const double beats = 133.0 / 60.0 / double(kRate);
	for (size_t i = 0; i < l.size(); i += audio::kBlockFrames)
		machine->Process({}, l.data() + i, r.data() + i, audio::kBlockFrames, {.bpm = 133.f, .beat = double(i) * beats, .playing = true});
	int hits = 0;
	const auto window = size_t(0.002f * kRate);
	for (int64_t step = 0;; ++step) {
		const auto at = size_t(double(step) * 0.25 / beats);
		if (at + window * 2 >= l.size())
			break;
		float before = 0.f, after = 0.f;
		for (size_t i = 0; i < window; ++i) {
			before += at > window ? std::fabs(l[at - 1 - i]) : 0.f;
			after += std::fabs(l[at + 2 + i]);
		}
		CHECK(after > before * 3.f + 0.01f);
		hits += after > before * 3.f ? 1 : 0;
	}
	CHECK(hits >= 34);
	// À l'arrêt, plus rien ne part.
	machine->Reset();
	machine->Process({}, l.data(), r.data(), audio::kBlockFrames, {.bpm = 133.f, .beat = 0.0, .playing = false});
	CHECK_EQ(machine->ActiveVoices(), size_t{0});
}

TEST(Plugins, DisablingKeepsTheProject) {
	PluginHost &host = Bundled();
	Project p;
	EffectState *fx = nullptr;
	audio::EffectKind flanger{};
	REQUIRE(audio::EffectFromId("modulation:flanger", flanger));
	fx = p.AddEffect(kMaster, flanger);
	REQUIRE(fx != nullptr);
	const Id id = fx->id;
	const int rate = FindParam(audio::EffectParams(flanger), "rate");
	REQUIRE(rate >= 0);
	fx->values[size_t(rate)] = 1.25f;
	host.SetEnabled("modulation", false);
	(void)p.Upgrade();
	CHECK(!audio::EffectInfo(p.FindEffect(id)->kind).available);
	{ // le type absent laisse passer le son tel quel
		const auto muted = audio::MakeEffect(p.FindEffect(id)->kind, kRate, {});
		REQUIRE(muted != nullptr);
		std::vector<float> l(audio::kBlockFrames, 0.25f), r(audio::kBlockFrames, -0.5f);
		muted->Process(l.data(), r.data(), l.size());
		CHECK_EQ(l.back(), 0.25f);
		CHECK_EQ(r.back(), -0.5f);
	}
	host.SetEnabled("modulation", true);
	(void)p.Upgrade();
	const EffectState *back = p.FindEffect(id);
	CHECK(audio::EffectInfo(back->kind).available);
	CHECK_EQ(back->values[size_t(FindParam(audio::EffectParams(back->kind), "rate"))], 1.25f);
}

TEST(Plugins, UnknownTypesSurviveARoundTrip) {
	Project p;
	const std::vector<std::string> names = {"enabled", "mix", "warp"};
	EffectState *fx = p.AddEffect(kMaster, EffectOrPlaceholder("lost:warper", names));
	REQUIRE(fx != nullptr);
	fx->values[size_t(FindParam(audio::EffectParams(fx->kind), "warp"))] = 0.375f;
	fx->samples.Set(2, p.AddSample(MakeSample("tick", audio::SampleBuffer{.sampleRate = 48000.f, .left = std::vector<float>(64, 0.5f), .right = std::vector<float>(64, 0.5f)})));
	const std::filesystem::path file = std::filesystem::temp_directory_path() / std::format("daw-plugins-{}.sounddb", std::filesystem::file_time_type::clock::now().time_since_epoch().count());
	REQUIRE(bool(SaveProject(p, file)));
	const auto loaded = LoadProject(file);
	std::filesystem::remove(file);
	REQUIRE(bool(loaded));
	const EffectState &e = loaded->channels.front().effects.front();
	CHECK_EQ(audio::EffectId(e.kind), std::string_view("lost:warper"));
	CHECK_EQ(e.values[size_t(FindParam(audio::EffectParams(e.kind), "warp"))], 0.375f);
	CHECK(e.samples.At(0) == 0 && e.samples.At(1) == 0);
	const Sample *s = loaded->FindSample(e.samples.At(2));
	CHECK(s && s->name == "tick" && s->data->Frames() == 64);
}

TEST(Plugins, PresetsCoverEveryInstrument) {
	const std::vector<Preset> presets = PluginPresets(Bundled());
	size_t instruments = 0;
	for (const audio::InstrumentKind kind : audio::InstrumentKinds())
		if (const std::string id(audio::InstrumentId(kind)); id.contains(':')) {
			++instruments;
			CHECK(std::ranges::contains(presets, "plugin/" + id, &Preset::id));
		}
	CHECK(instruments >= 18);
}

/// Les banques livrées : textes connus, réglages valides, sons audibles et sans excès, un par modèle.
TEST(Plugins, EveryPresetIsNamedAndSounds) {
	const std::vector<Preset> presets = PluginPresets(Bundled());
	std::array<Texts, 4> catalogs;
	for (size_t i = 0; const char *language : {"fr", "en", "ja", "zh-CN"}) {
		catalogs[i] = Catalog(kRoot / "i18n" / (std::string(language) + ".json"));
		for (const Plugin &p : Bundled().Plugins())
			catalogs[i].merge(Catalog(p.directory / "i18n" / (std::string(language) + ".json")));
		++i;
	}
	std::set<std::string> ids;
	size_t banks = 0;
	for (const Preset &p : presets) {
		CHECK(ids.insert(p.id).second);
		for (const Texts &texts : catalogs) {
			CHECK(texts.contains(p.name));
			CHECK(texts.contains(p.category));
			if (!texts.contains(p.name) || !texts.contains(p.category))
				std::printf("sans texte : %s / %s\n", p.name.c_str(), p.category.c_str());
		}
		if (!p.id.contains('#'))
			continue;
		++banks;
		const auto instrument = audio::MakeInstrument(p.state.kind, kRate);
		for (size_t i = 0; i < p.state.values.size(); ++i)
			instrument->Params().Set(i, p.state.values[i]);
		std::vector<float> l(size_t(kRate) / audio::kBlockFrames * audio::kBlockFrames), r(l.size());
		for (size_t i = 0; i < l.size(); i += audio::kBlockFrames) {
			const audio::NoteEvent on{.type = audio::NoteEvent::Type::On, .key = uint8_t(p.previewKey), .frame = 0, .id = 1, .velocity = 0.8f};
			instrument->Process(i == 0 ? std::span(&on, 1) : std::span<const audio::NoteEvent>{}, l.data() + i, r.data() + i, audio::kBlockFrames);
		}
		float peak = 0.f;
		for (size_t i = 0; i < l.size(); ++i)
			peak = std::max({peak, std::fabs(l[i]), std::fabs(r[i])});
		CHECK(peak > 0.02f && peak < 2.f);
		if (!(peak > 0.02f && peak < 2.f))
			std::printf("%s : crête %.3f\n", p.name.c_str(), double(peak));
	}
	CHECK(banks >= 190);
	// Chaque modèle d'un instrument acoustique a son préréglage.
	for (const auto &[type, param] : {std::pair{"acoustic:piano", "model"}, {"acoustic:guitar", "model"}, {"acoustic:orchestra", "section"}, {"acoustic:mallets", "model"}, {"acoustic:organ", "model"}, {"acoustic:percussion", "kit"}, {"synths:ambience", "scene"}}) {
		audio::InstrumentKind kind{};
		REQUIRE(audio::InstrumentFromId(type, kind));
		const auto infos = audio::InstrumentParams(kind);
		const auto index = size_t(std::ranges::find(infos, std::string_view(param), &audio::ParamInfo::id) - infos.begin());
		for (size_t m = 0; m < Choices(kind, param).size(); ++m)
			CHECK(std::ranges::any_of(presets, [&](const Preset &p) { return p.id.contains('#') && p.state.kind == kind && p.state.values[index] == float(m); }));
	}
}

/// Le cycle de l'auteur d'un plugin. Il compile : à demander par `DAW_BUILD_PLUGINS=1`, en lançant le
/// programme de test directement (cpp-maker, déjà occupé à lancer les tests, refuserait).
TEST(Plugins, CreateBuildBreakRepairReload) {
	if (!std::getenv("DAW_BUILD_PLUGINS"))
		SKIP("compile un plugin : DAW_BUILD_PLUGINS=1");
	PluginHost host(kRoot / "plugins");
	host.Scan();
	REQUIRE(host.CanBuild());
	const std::string id = "essai_auteur";
	CHECK(!bool(host.Create("Pas Valide", false)));
	CHECK(!bool(host.Create("modulation", false))); // pris
	REQUIRE(bool(host.Create(id, true)));
	const auto wait = [&] {
		for (int i = 0; i < 6000 && host.Building(); ++i) {
			(void)host.Update(0.0, false);
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		if (!host.Succeeded())
			std::printf("%s\n", host.Log().LastOutput().c_str());
	};
	CHECK(host.Build({id}, false));
	wait();
	CHECK(host.Succeeded());
	CHECK(host.Find(id)->status == Plugin::Status::Loaded);
	const std::filesystem::path source = kRoot / "plugins" / id / "src" / "main.cpp";
	std::string code;
	{
		std::ifstream in(source);
		code.assign(std::istreambuf_iterator<char>(in), {});
	}
	const auto write = [&](const std::string &text) { std::ofstream(source) << text; };
	// Cassé : l'ancienne version reste en service, l'erreur est dite ; rien ne se relance tout seul.
	write(code + "\nint cassé(\n");
	(void)host.Update(2.0, true);
	CHECK(host.Building());
	wait();
	CHECK(!host.Succeeded());
	CHECK(host.Find(id)->status == Plugin::Status::Failed && !host.Find(id)->error.empty());
	audio::InstrumentKind kind{};
	CHECK(audio::InstrumentFromId(id + ":main", kind) && audio::InstrumentInfo(kind).available);
	(void)host.Update(2.0, true);
	CHECK(!host.Building());
	// Réparé, avec un réglage de plus : la surveillance recompile et remplace.
	const std::string level = "{\"level\", 0.f, 2.f, 0.7f, Scale::Fader, Unit::Gain},";
	const size_t at = code.find(level);
	REQUIRE(at != std::string::npos);
	const size_t before = audio::InstrumentParams(kind).size();
	std::string longer = code;
	longer.insert(at + level.size(), "\n\t\t{\"colour\", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},");
	write(longer);
	(void)host.Update(2.0, true);
	CHECK(host.Building());
	wait();
	CHECK(host.Find(id)->status == Plugin::Status::Loaded);
	CHECK(audio::InstrumentFromId(id + ":main", kind));
	CHECK_EQ(audio::InstrumentParams(kind).size(), before + 1);
	const std::filesystem::path library = host.Find(id)->library;
	host.SetEnabled(id, false);
	std::error_code ec;
	std::filesystem::remove_all(kRoot / "plugins" / id, ec);
	std::filesystem::remove(library, ec);
}
