// plugin_test.cpp — Essai des plugins sans fenêtre : `daw --test-plugins[=id,…]`.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <format>

#include <i18n/i18n.hpp>

#include "daw/plugins/host.hpp"

namespace daw {

namespace {

constexpr float kRate = 48000.f;

struct Outcome {
	float peak = 0.f;
	double load = 0.0; ///< part du temps réel
	std::vector<float> sound;
	std::string problem; ///< vide : tout va bien
};

audio::SamplePtr TestSound(float hz) {
	audio::SampleBuffer s{.sampleRate = kRate, .left = std::vector<float>(24000), .right = std::vector<float>(24000)};
	for (size_t i = 0; i < s.left.size(); ++i)
		s.left[i] = s.right[i] = 0.5f * std::sin(6.2831853f * hz * float(i) / kRate) * std::exp(-float(i) / 8000.f);
	return std::make_shared<const audio::SampleBuffer>(std::move(s));
}

/// Réglages d'un passage : au défaut, à un bout, ou tirés au sort.
enum class Pass : uint8_t { Default, Low, High, Mixed };

void Apply(audio::ParamSet &set, Pass pass, size_t from) {
	plugin::Random random(12345);
	for (size_t i = from; i < set.Count(); ++i) {
		const audio::ParamInfo &p = set.Info(i);
		if (pass == Pass::Low)
			set.Set(i, p.min);
		else if (pass == Pass::High)
			set.Set(i, p.max);
		else if (pass == Pass::Mixed)
			set.Set(i, audio::FromNormalized(p, random.Unit()));
	}
}

void Measure(Outcome &out, std::span<const float> l, std::span<const float> r) {
	for (size_t i = 0; i < l.size(); ++i) {
		out.peak = std::max({out.peak, std::fabs(l[i]), std::fabs(r[i])});
		out.sound.push_back(l[i]);
		out.sound.push_back(r[i]);
	}
}

constexpr size_t kLength = size_t(kRate) * 3 / 4 / plugin::kBlock * plugin::kBlock;

Outcome RunEffect(audio::EffectKind kind, Pass pass, std::span<const audio::SamplePtr> sounds) {
	Outcome out;
	const auto fx = audio::MakeEffect(kind, kRate, sounds);
	Apply(fx->Params(), pass, audio::Effect::kFirstOwn);
	fx->Params().Set(audio::Effect::kMix, 1.f);
	audio::Noise noise;
	std::vector<float> l(kLength), r(kLength);
	for (size_t i = 0; i < kLength; ++i) { // impulsion, bruit et sinus, puis silence : les queues doivent s'éteindre sans diverger
		const float t = float(i) / kRate, x = i == 0 ? 1.f : t < 0.4f ? 0.25f * noise.Next() + 0.4f * std::sin(6.2831853f * 220.f * t) : 0.f;
		l[i] = x;
		r[i] = x * 0.7f;
	}
	const auto begin = std::chrono::steady_clock::now();
	for (size_t i = 0; i < kLength; i += plugin::kBlock)
		fx->Process(l.data() + i, r.data() + i, plugin::kBlock, {.bpm = 120.f, .beat = double(i) / double(kRate) * 2.0, .playing = true});
	out.load = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count() * double(kRate) / double(kLength);
	Measure(out, l, r);
	fx->Reset();
	std::vector<float> quiet(plugin::kBlock), silent(plugin::kBlock);
	fx->Process(quiet.data(), silent.data(), plugin::kBlock);
	return out;
}

Outcome RunInstrument(audio::InstrumentKind kind, Pass pass, std::span<const audio::SamplePtr> sounds) {
	Outcome out;
	const auto instrument = audio::MakeInstrument(kind, kRate, sounds);
	Apply(instrument->Params(), pass, 0);
	std::vector<float> l(kLength), r(kLength);
	const auto begin = std::chrono::steady_clock::now();
	uint32_t id = 1;
	for (size_t i = 0, block = 0; i < kLength; i += plugin::kBlock, ++block) {
		std::vector<audio::NoteEvent> events;
		using Type = audio::NoteEvent::Type;
		if (block % 32 == 0 && i < kLength / 2) { // un accord qui monte, une touche par percussion
			events.push_back({.type = Type::Off, .key = 0, .frame = 0, .id = id});
			for (const int step : {0, 4, 7})
				events.push_back({.type = Type::On, .key = uint8_t(size_t(36 + step) + (block / 32) % 48), .frame = uint32_t(step * 5), .id = ++id, .velocity = 0.8f});
		}
		if (i >= kLength / 2 && i < kLength / 2 + plugin::kBlock)
			events.push_back({.type = Type::AllOff});
		instrument->Process(events, l.data() + i, r.data() + i, plugin::kBlock, {.bpm = 120.f, .beat = double(i) / double(kRate) * 2.0, .playing = true});
	}
	out.load = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count() * double(kRate) / double(kLength);
	Measure(out, l, r);
	instrument->Reset();
	if (instrument->ActiveVoices() != 0)
		out.problem = i18n::Tr("daw.plugin.test.voices");
	return out;
}

template <typename Kind, typename Run> std::string Check(const audio::NodeInfo &info, Kind kind, bool audible, const std::shared_ptr<std::atomic<uint32_t>> &faults, Run run, std::string &report) {
	std::vector<audio::SamplePtr> sounds(info.samples);
	for (size_t i = 0; i < sounds.size(); ++i)
		sounds[i] = TestSound(220.f + 110.f * float(i));
	double load = 0.0;
	for (const Pass pass : {Pass::Default, Pass::Low, Pass::High, Pass::Mixed}) {
		faults->store(0);
		const Outcome a = run(kind, pass, sounds);
		if (faults->load() > 0)
			return i18n::Fmt("daw.plugin.test.invalid", int(pass));
		if (!a.problem.empty())
			return a.problem;
		if (a.peak > 4096.f) // +72 dB : tous les gains d'une chaîne au maximum s'ajoutent, sans diverger
			return i18n::Fmt("daw.plugin.test.loud", int(pass), a.peak);
		if (pass == Pass::Default) {
			if (audible && a.peak < 1e-4f)
				return std::string(i18n::Tr("daw.plugin.test.silent"));
			report = std::format("{:.2f}", a.peak);
		}
		if (pass == Pass::Default || pass == Pass::Mixed)
			if (run(kind, pass, sounds).sound != a.sound)
				return std::string(i18n::Tr("daw.plugin.test.random"));
		load = std::max(load, a.load);
	}
	(void)run(kind, Pass::Mixed, {}); // aucun son déposé : doit rester sans danger
	if (faults->load() > 0)
		return i18n::Fmt("daw.plugin.test.invalid", -1);
	report += std::format("  {:.1f} %", load * 100.0);
	return {};
}

} // namespace

int TestPlugins(const std::filesystem::path &root, const std::vector<std::string> &ids) {
	PluginHost host(root);
	host.Scan();
	i18n::SetOverlayDirectories(host.Catalogs());
	(void)i18n::LoadLanguage(i18n::CurrentLanguage("fr"), i18n::LanguageDirectory(), "fr");
	(void)host.LoadReady();
	int failures = 0, count = 0;
	for (const std::string &id : ids)
		if (!host.Find(id)) {
			std::printf("✗ %s : %s\n", id.c_str(), std::string(i18n::Tr("daw.plugin.test.unknown")).c_str());
			++failures;
		}
	for (const Plugin &p : host.Plugins()) {
		if (!ids.empty() && std::ranges::find(ids, p.id) == ids.end())
			continue;
		if (p.status != Plugin::Status::Loaded) {
			const std::string why = p.error.empty() ? std::string(i18n::Tr(std::format("daw.plugin.status.{}", PluginStatusId(p.status)))) : p.error;
			std::printf("✗ %s : %s\n", p.id.c_str(), why.c_str());
			++failures;
			continue;
		}
		for (const std::string &type : p.types) {
			std::string report, problem;
			++count;
			std::fflush(stdout); // si le plugin fait tomber ce processus, le bilan dit lequel
			if (audio::EffectKind e{}; audio::EffectFromId(type, e))
				problem = Check(audio::EffectInfo(e), e, true, p.faults, RunEffect, report);
			else if (audio::InstrumentKind i{}; audio::InstrumentFromId(type, i))
				problem = Check(audio::InstrumentInfo(i), i, audio::InstrumentInfo(i).samples == 0, p.faults, RunInstrument, report);
			std::printf("%s %-32s %s\n", problem.empty() ? "✓" : "✗", type.c_str(), problem.empty() ? report.c_str() : problem.c_str());
			failures += problem.empty() ? 0 : 1;
		}
	}
	std::printf("%s\n", i18n::Fmt("daw.plugin.test.summary", count, failures).c_str());
	return failures == 0 ? 0 : 1;
}

} // namespace daw
