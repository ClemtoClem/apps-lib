/// Moteur musical : paramètres, instruments, effets, routage, séquenceur, rendu hors ligne.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

#include "audio/engine.hpp"
#include "audio/offline.hpp"

namespace {

constexpr float kRate = 48000.f;

/// 1 à chaque trame : rend mesurables gains, retards et positions.
audio::SamplePtr Constant(size_t frames, float value = 1.f) {
	auto s = std::make_shared<audio::SampleBuffer>();
	s->sampleRate = kRate;
	s->left.assign(frames, value);
	s->right.assign(frames, value);
	return s;
}

audio::Channel MakeChannel(std::vector<audio::Send> sends = {}, std::vector<std::shared_ptr<audio::Effect>> inserts = {}) {
	audio::Channel c;
	c.strip = std::make_shared<audio::Strip>(kRate);
	c.sends = std::move(sends);
	c.inserts = std::move(inserts);
	return c;
}

audio::TrackPlan SynthTrack(uint32_t id, std::vector<audio::ScoreNote> notes, audio::InstrumentKind kind = audio::InstrumentKind::PolySynth) {
	audio::TrackPlan t;
	t.id = id;
	t.instrument = audio::MakeInstrument(kind, kRate);
	t.notes = std::move(notes);
	return t;
}

std::unique_ptr<audio::Plan> MakePlan(std::vector<audio::TrackPlan> tracks, int64_t length) {
	auto p = std::make_unique<audio::Plan>();
	p->tracks = std::move(tracks);
	p->length = length;
	return p;
}

/// Première trame dont l'amplitude dépasse `threshold`.
size_t Onset(const std::vector<float> &interleaved, float threshold = 1e-4f) {
	for (size_t i = 0; i < interleaved.size(); ++i)
		if (std::fabs(interleaved[i]) > threshold)
			return i / 2;
	return interleaved.size() / 2;
}

bool Finite(const std::vector<float> &v) {
	return std::ranges::all_of(v, [](float x) { return std::isfinite(x); });
}

std::unique_ptr<audio::Plan> Song() {
	std::vector<audio::TrackPlan> tracks;
	std::vector<audio::ScoreNote> melody, beat;
	for (int i = 0; i < 8; ++i) {
		melody.push_back({.start = i * 24, .length = 20, .key = uint8_t(60 + i), .velocity = 0.8f});
		beat.push_back({.start = i * 24, .length = 12, .key = uint8_t(i % 2 ? 42 : 36)});
	}
	tracks.push_back(SynthTrack(1, melody));
	tracks.push_back(SynthTrack(2, beat, audio::InstrumentKind::DrumKit));
	tracks.push_back(SynthTrack(3, {{.start = 0, .length = 192, .key = 36}}, audio::InstrumentKind::MonoSynth));
	auto plan = MakePlan(std::move(tracks), 192);
	audio::AutomationLane lane;
	lane.target = plan->tracks[0].instrument->SharedParams();
	lane.param = size_t(lane.target->Find("cutoff"));
	audio::AutomationSegment seg{.start = 0, .end = 192};
	seg.curve.AddKey({0.f, 300.f, math::CurveKeyKind::Exponential});
	seg.curve.AddKey({192.f, 9000.f});
	lane.segments.push_back(std::move(seg));
	plan->lanes.push_back(std::move(lane));
	return plan;
}

} // namespace

TEST(Param, NormalizedRoundTrip) {
	for (const audio::InstrumentKind kind : {audio::InstrumentKind::PolySynth, audio::InstrumentKind::DrumKit, audio::InstrumentKind::MonoSynth, audio::InstrumentKind::Sampler})
		for (const audio::ParamInfo &info : audio::InstrumentParams(kind)) {
			CHECK(info.def >= info.min && info.def <= info.max);
			CHECK_NEAR(audio::FromNormalized(info, 0.f), info.min, 1e-3f);
			CHECK_NEAR(audio::FromNormalized(info, 1.f), info.max, info.max * 1e-4f + 1e-3f);
			CHECK_NEAR(audio::FromNormalized(info, audio::ToNormalized(info, info.def)), info.def, std::fabs(info.def) * 1e-3f + 1e-3f);
		}
	const audio::ParamInfo &cutoff = audio::InstrumentParams(audio::InstrumentKind::PolySynth)[9];
	CHECK_EQ(audio::ClampParam(cutoff, std::nanf("")), cutoff.def);
	CHECK_EQ(audio::ClampParam(cutoff, 1e9f), cutoff.max);
}

TEST(Param, AutomationOverridesThenReleases) {
	audio::ParamSet p(audio::Strip::Infos());
	p.Set(audio::Strip::kVolume, 0.5f);
	p.Automate(audio::Strip::kVolume, 1.5f);
	CHECK_EQ(p.Get(audio::Strip::kVolume), 1.5f);
	CHECK_EQ(p.Base(audio::Strip::kVolume), 0.5f);
	p.Release(audio::Strip::kVolume);
	CHECK_EQ(p.Get(audio::Strip::kVolume), 0.5f);
	CHECK(!p.Set("unknown", 1.f));
}

TEST(Instrument, SoundThenSilence) {
	for (const audio::InstrumentKind kind : {audio::InstrumentKind::PolySynth, audio::InstrumentKind::DrumKit, audio::InstrumentKind::MonoSynth, audio::InstrumentKind::Sampler}) {
		const auto inst = audio::MakeInstrument(kind, kRate, Constant(4800, 0.5f));
		std::vector<float> l(512), r(512);
		const audio::NoteEvent on{.type = audio::NoteEvent::Type::On, .key = 60, .frame = 100, .id = 7};
		inst->Process({&on, 1}, l.data(), r.data(), 512);
		CHECK(std::ranges::all_of(l.begin(), l.begin() + 100, [](float x) { return x == 0.f; })); // rien avant la trame demandée
		CHECK(audio::Peak(l) > 1e-3f);
		CHECK(inst->ActiveVoices() > 0);
		const audio::NoteEvent off{.type = audio::NoteEvent::Type::Off, .key = 60, .frame = 0, .id = 7};
		inst->Process({&off, 1}, l.data(), r.data(), 512);
		for (int i = 0; i < 1000; ++i) {
			inst->Process({}, l.data(), r.data(), 512);
			CHECK(Finite(l) && Finite(r));
		}
		CHECK_EQ(inst->ActiveVoices(), 0u);
		CHECK_EQ(audio::Peak(l), 0.f);
		audio::InstrumentKind back{};
		CHECK(audio::InstrumentFromId(audio::InstrumentId(kind), back) && back == kind);
	}
}

TEST(Instrument, ExtremeSettingsStayFinite) {
	for (const audio::InstrumentKind kind : {audio::InstrumentKind::PolySynth, audio::InstrumentKind::DrumKit, audio::InstrumentKind::MonoSynth, audio::InstrumentKind::Sampler})
		for (const float position : {0.f, 1.f}) {
			const auto inst = audio::MakeInstrument(kind, kRate, Constant(480));
			for (size_t i = 0; i < inst->Params().Count(); ++i)
				inst->Params().Set(i, audio::FromNormalized(inst->Params().Info(i), position));
			std::vector<float> l(512), r(512);
			for (uint32_t n = 0; n < 60; ++n) {
				const audio::NoteEvent on{.type = audio::NoteEvent::Type::On, .key = uint8_t(n * 2), .frame = n, .id = n};
				inst->Process({&on, 1}, l.data(), r.data(), 512);
				CHECK(Finite(l) && Finite(r));
			}
		}
}

TEST(Effect, FiniteBypassAndLatency) {
	for (size_t k = 0; k < audio::kEffectKinds; ++k) {
		const auto kind = audio::EffectKind(k);
		for (const float position : {0.f, 1.f}) {
			const auto fx = audio::MakeEffect(kind, kRate);
			for (size_t i = audio::Effect::kFirstOwn; i < fx->Params().Count(); ++i)
				fx->Params().Set(i, audio::FromNormalized(fx->Params().Info(i), position));
			audio::Noise noise;
			std::vector<float> l(256), r(256);
			for (int b = 0; b < 200; ++b) {
				for (size_t i = 0; i < l.size(); ++i)
					l[i] = r[i] = noise.Next() * 0.5f;
				fx->Process(l.data(), r.data(), l.size(), {.bpm = 120.f});
				CHECK(Finite(l) && Finite(r));
			}
		}
		// Coupé, l'effet rend le signal intact, retardé de sa seule latence.
		const auto fx = audio::MakeEffect(kind, kRate);
		fx->Params().Set(audio::Effect::kEnabled, 0.f);
		std::vector<float> l(256, 0.f), r(256, 0.f);
		l[10] = r[10] = 1.f;
		fx->Process(l.data(), r.data(), l.size(), {.bpm = 120.f});
		CHECK_NEAR(l[10 + fx->Latency()], 1.f, 1e-6f);
		audio::EffectKind back{};
		CHECK(audio::EffectFromId(audio::EffectId(kind), back) && back == kind);
	}
}

TEST(Effect, LimiterHoldsCeiling) {
	const auto fx = audio::MakeEffect(audio::EffectKind::Limiter, kRate);
	fx->Params().Set("ceiling", -6.f);
	fx->Params().Set("gain", 12.f);
	std::vector<float> l(4800), r(4800);
	for (size_t i = 0; i < l.size(); ++i)
		l[i] = r[i] = std::sin(float(i) * 0.05f) * (i % 1200 < 40 ? 1.f : 0.2f);
	fx->Process(l.data(), r.data(), l.size(), {.bpm = 120.f});
	CHECK(audio::Peak(l) <= audio::FromDb(-6.f) + 1e-5f);
	CHECK(audio::Peak(l) > audio::FromDb(-7.f));
}

TEST(Effect, DelaySyncedToTempo) {
	const auto fx = audio::MakeEffect(audio::EffectKind::Delay, kRate);
	fx->Params().Set("mix", 1.f);
	fx->Params().Set("sync", 2.f); // noire
	fx->Params().Set("ping_pong", 0.f);
	std::vector<float> l(48000, 0.f), r(48000, 0.f);
	l[0] = r[0] = 1.f;
	fx->Process(l.data(), r.data(), l.size(), {.bpm = 120.f}); // noire à 120 : 24 000 trames
	const size_t first = size_t(std::ranges::find_if(l, [](float x) { return std::fabs(x) > 1e-3f; }) - l.begin());
	CHECK(first >= 23999 && first <= 24001);
}

TEST(Mixer, RejectsCyclesAndUnknownTargets) {
	std::vector<audio::Channel> c;
	c.push_back(MakeChannel());
	c.push_back(MakeChannel({{.target = 2}}));
	c.push_back(MakeChannel({{.target = 1}, {.target = 0}}));
	CHECK(audio::MixGraph::Build(std::move(c), kRate).IsError());
	std::vector<audio::Channel> u;
	u.push_back(MakeChannel());
	u.push_back(MakeChannel({{.target = 9}}));
	CHECK(audio::MixGraph::Build(std::move(u), kRate).IsError());
	CHECK(audio::MixGraph::Build({}, kRate).IsError());
}

TEST(Mixer, RoutesThroughBusAndSolo) {
	// 1 → bus 3 (départ 0,5) → master ; 2 → master.
	auto half = std::make_shared<audio::ParamSet>(audio::Send::Infos());
	half->Set(size_t{0}, 0.5f);
	std::vector<audio::Channel> c;
	c.push_back(MakeChannel());
	c.push_back(MakeChannel({{.target = 3, .params = half}}));
	c.push_back(MakeChannel({{.target = 0}}));
	c.push_back(MakeChannel({{.target = 0}}));
	const auto strip1 = c[1].strip, strip2 = c[2].strip, bus = c[3].strip;
	auto graph = audio::MixGraph::Build(std::move(c), kRate);
	CHECK(graph.IsOk());
	const std::vector<float> one(audio::kBlockFrames, 1.f), four(audio::kBlockFrames, 4.f);
	const auto run = [&] {
		for (int i = 0; i < 200; ++i) {
			(*graph)->Begin(audio::kBlockFrames);
			(*graph)->Add(1, one.data(), one.data(), audio::kBlockFrames);
			(*graph)->Add(2, four.data(), four.data(), audio::kBlockFrames);
			(*graph)->Process(audio::kBlockFrames, {.bpm = 120.f});
		}
		return (*graph)->Left(0)[audio::kBlockFrames - 1];
	};
	CHECK_NEAR(run(), 4.5f, 1e-3f);
	bus->Params().Set(audio::Strip::kSolo, 1.f); // le bus et sa source seulement
	CHECK_NEAR(run(), 0.5f, 1e-3f);
	bus->Params().Set(audio::Strip::kSolo, 0.f);
	strip1->Params().Set(audio::Strip::kSolo, 1.f); // la source, par son bus
	CHECK_NEAR(run(), 0.5f, 1e-3f);
	strip1->Params().Set(audio::Strip::kSolo, 0.f);
	strip2->Params().Set(audio::Strip::kMute, 1.f);
	CHECK_NEAR(run(), 0.5f, 1e-3f);
	CHECK_NEAR(bus->Meter().Read().peakLeft, 0.5f, 0.05f);
}

TEST(Mixer, CompensatesLatency) {
	// Le canal 1 porte un limiteur (71 trames), le canal 2 rien : l'impulsion doit rester alignée.
	std::vector<std::shared_ptr<audio::Effect>> fx;
	fx.push_back(audio::MakeEffect(audio::EffectKind::Limiter, kRate));
	const size_t latency = fx[0]->Latency();
	std::vector<audio::Channel> c;
	c.push_back(MakeChannel());
	c.push_back(MakeChannel({{.target = 0}}, std::move(fx)));
	c.push_back(MakeChannel({{.target = 0}}));
	auto graph = audio::MixGraph::Build(std::move(c), kRate);
	CHECK(graph.IsOk());
	CHECK_EQ((*graph)->Latency(), latency);
	std::vector<float> out;
	for (int b = 0; b < 4; ++b) {
		std::vector<float> in(audio::kBlockFrames, 0.f);
		if (b == 0)
			in[5] = 0.25f;
		(*graph)->Begin(audio::kBlockFrames);
		for (const size_t ch : {size_t{0}, size_t{1}, size_t{2}})
			(*graph)->Add(ch, in.data(), in.data(), audio::kBlockFrames);
		(*graph)->Process(audio::kBlockFrames, {.bpm = 120.f});
		out.insert(out.end(), (*graph)->Left(0), (*graph)->Left(0) + audio::kBlockFrames);
	}
	for (size_t i = 0; i < out.size(); ++i)
		CHECK_NEAR(out[i], i == 5 + latency ? 0.75f : 0.f, 1e-3f);
}

TEST(Engine, NotesStartOnTheExactFrame) {
	// 120 bpm : 500 trames par tick. Un échantillonneur sans attaque marque la trame de départ.
	for (const int64_t tick : {0, 1, 7, 48, 95}) {
		audio::TrackPlan t;
		t.id = 1;
		audio::AudioRegion r;
		r.id = 1;
		r.sample = Constant(48000);
		r.start = tick;
		r.length = 48;
		t.regions.push_back(r);
		std::vector<audio::TrackPlan> tracks;
		tracks.push_back(std::move(t));
		const auto out = audio::RenderToBuffer(MakePlan(std::move(tracks), 192), {.tailSeconds = 0.0});
		CHECK(out.IsOk());
		CHECK_EQ(out->size(), size_t(192 * 500 * 2));
		CHECK_EQ(Onset(*out, 0.f), size_t(tick * 500 + 1)); // la première trame du fondu vaut zéro
	}
}

TEST(Engine, DeterministicWhateverTheBufferSize) {
	std::vector<std::vector<float>> renders;
	for (const size_t buffer : {size_t{64}, size_t{97}, size_t{1024}}) {
		audio::Engine engine(kRate);
		CHECK(engine.Publish(Song()));
		engine.Play();
		std::vector<float> out;
		while (out.size() < 96000 * 2) {
			std::vector<float> chunk(buffer * 2);
			engine.Render(chunk);
			out.insert(out.end(), chunk.begin(), chunk.end());
		}
		out.resize(96000 * 2);
		renders.push_back(std::move(out));
	}
	CHECK(audio::Peak(renders[0]) > 0.05f);
	CHECK(renders[0] == renders[1]);
	CHECK(renders[0] == renders[2]);
}

TEST(Engine, OfflineRenderIsReproducibleAndClean) {
	const auto a = audio::RenderToBuffer(Song(), {.safetyLimiter = true}), b = audio::RenderToBuffer(Song(), {.safetyLimiter = true});
	CHECK(a.IsOk() && b.IsOk());
	CHECK(*a == *b);
	CHECK(Finite(*a));
	CHECK(audio::Peak(*a) <= 1.f);
	CHECK(audio::Peak(*a) > 0.05f);
	CHECK(a->size() >= size_t(192 * 500 * 2));
}

TEST(Engine, LoopsWithoutDrift) {
	// Boucle d'une noire : un coup par tour, à 24 000 trames d'intervalle.
	audio::TrackPlan t;
	t.id = 1;
	audio::AudioRegion r;
	r.id = 1;
	r.sample = Constant(480);
	r.start = 48;
	r.length = 12;
	t.regions.push_back(r);
	std::vector<audio::TrackPlan> tracks;
	tracks.push_back(std::move(t));
	auto plan = MakePlan(std::move(tracks), 192);
	plan->loop = true;
	plan->loopStart = 48;
	plan->loopEnd = 96;
	audio::Engine engine(kRate);
	CHECK(engine.Publish(std::move(plan)));
	engine.Seek(48.0);
	engine.Play();
	std::vector<float> out(24000 * 2 * 5);
	engine.Render(out);
	std::vector<size_t> onsets;
	for (size_t i = 1; i < out.size() / 2; ++i)
		if (out[i * 2] > 0.f && out[(i - 1) * 2] == 0.f)
			onsets.push_back(i);
	CHECK_EQ(onsets.size(), 5u);
	for (size_t i = 0; i < onsets.size(); ++i)
		CHECK_EQ(onsets[i], i * 24000 + 1);
	CHECK(engine.Playing());
}

TEST(Engine, AutomationDrivesThenRestores) {
	audio::TrackPlan t;
	t.id = 1;
	audio::AudioRegion r;
	r.id = 1;
	r.sample = Constant(48000 * 4);
	r.length = 192;
	t.regions.push_back(r);
	t.strip = std::make_shared<audio::Strip>(kRate);
	const auto params = t.strip->SharedParams();
	std::vector<audio::TrackPlan> tracks;
	tracks.push_back(std::move(t));
	auto plan = MakePlan(std::move(tracks), 192);
	audio::AutomationSegment seg{.start = 0, .end = 96};
	seg.curve.AddKey({0.f, 0.f});
	seg.curve.AddKey({96.f, 1.f});
	plan->lanes.push_back({.target = params, .param = audio::Strip::kVolume, .segments = {std::move(seg)}});
	audio::Engine engine(kRate);
	CHECK(engine.Publish(std::move(plan)));
	engine.Play();
	std::vector<float> out(96000 * 2);
	engine.Render(out);
	CHECK_NEAR(out[24000 * 2], 0.5f, 0.02f);	 // mi-course
	CHECK_NEAR(out[70000 * 2], 1.f, 1e-3f);		 // la dernière valeur tient
	engine.Pause();
	params->Set(audio::Strip::kVolume, 0.3f);
	std::vector<float> rest(256);
	engine.Render(rest);
	CHECK(!params->Automated(audio::Strip::kVolume));
	CHECK_EQ(params->Get(audio::Strip::kVolume), 0.3f);
}

TEST(Engine, PlanSwapKeepsSoundingAndFreesTheOldOne) {
	const auto sample = Constant(48000 * 4);
	const auto strip = std::make_shared<audio::Strip>(kRate);
	const auto make = [&](float gain) {
		audio::TrackPlan t;
		t.id = 5;
		t.strip = strip;
		audio::AudioRegion r;
		r.id = 9;
		r.sample = sample;
		r.length = 192;
		r.gain = gain;
		t.regions.push_back(r);
		std::vector<audio::TrackPlan> tracks;
		tracks.push_back(std::move(t));
		return MakePlan(std::move(tracks), 192);
	};
	audio::Engine engine(kRate);
	engine.Publish(make(0.5f));
	engine.Play();
	std::vector<float> out(9600 * 2);
	engine.Render(out);
	for (int i = 0; i < 20; ++i)
		engine.Publish(make(0.5f));
	engine.Render(out);
	CHECK(std::ranges::all_of(out, [](float x) { return std::fabs(x - 0.5f) < 1e-4f; })); // aucune coupure
	engine.Collect();
	CHECK_EQ(strip.use_count(), 2); // ici et dans le plan courant
	audio::TrackPlan empty;
	empty.id = 5;
	empty.strip = strip;
	std::vector<audio::TrackPlan> tracks;
	tracks.push_back(std::move(empty));
	engine.Publish(MakePlan(std::move(tracks), 192));
	engine.Render(out);
	CHECK_EQ(out.back(), 0.f); // extrait retiré : éteint, en fondu
	float step = 0.f;
	for (size_t i = 2; i < out.size(); i += 2)
		step = std::max(step, std::fabs(out[i] - out[i - 2]));
	CHECK(step < 0.01f);
	engine.Collect();
	CHECK_EQ(sample.use_count(), 1); // plus aucun plan ne le retient
}

TEST(Engine, PreviewAndMetronomeStayOutOfTheMaster) {
	audio::Engine engine(kRate);
	auto plan = MakePlan({}, 192);
	std::vector<audio::Channel> master;
	master.push_back(MakeChannel());
	const auto strip = master[0].strip;
	plan->graph = *audio::MixGraph::Build(std::move(master), kRate);
	engine.Publish(std::move(plan));
	engine.SetMetronome(true);
	engine.PreviewSample(Constant(4800, 0.4f));
	engine.Play();
	std::vector<float> out(4800 * 2);
	engine.Render(out);
	CHECK(audio::Peak(out) > 0.3f);
	CHECK_EQ(strip->Meter().Read().peakLeft, 0.f);
}

TEST(Engine, StopsAtTheEndAndReleasesLiveNotes) {
	std::vector<audio::TrackPlan> tracks;
	tracks.push_back(SynthTrack(1, {{.start = 0, .length = 4000, .key = 60}}));
	audio::Engine engine(kRate);
	engine.Publish(MakePlan(std::move(tracks), 48));
	engine.Play();
	std::vector<float> out(24000 * 2);
	engine.Render(out);
	CHECK(!engine.Playing());
	CHECK_EQ(engine.PlayedFrames(), 24000u);
	CHECK_NEAR(engine.Tick(), 48.0, 1e-6);
	std::vector<float> tail(48000 * 4);
	engine.Render(tail);
	CHECK_EQ(engine.Voices(), 0u);
	engine.NoteOn(1, 64, 1.f);
	engine.Render(out);
	CHECK_EQ(engine.Voices(), 1u);
	engine.NoteOff(1, 64);
	engine.Render(tail);
	CHECK_EQ(engine.Voices(), 0u);
}

TEST(Engine, CommandsFromAnotherThread) {
	audio::Engine engine(kRate);
	std::atomic<bool> stop{false};
	std::vector<float> out(512);
	std::thread device([&] {
		while (!stop.load()) {
			engine.Render(out);
			std::this_thread::yield();
		}
	});
	for (int i = 0; i < 200; ++i) {
		engine.Publish(Song());
		if (i % 3 == 0)
			engine.Play();
		if (i % 7 == 0)
			engine.Seek(double(i % 192));
		engine.NoteOn(1, uint8_t(40 + i % 40), 0.8f);
		if (i % 11 == 0)
			engine.PreviewSample(Constant(480));
		engine.Collect();
		std::this_thread::sleep_for(std::chrono::microseconds(200));
	}
	stop.store(true);
	device.join();
	engine.Collect();
	CHECK_EQ(engine.DroppedCommands(), 0u);
}

TEST(Offline, WavHeaderAndEncoding) {
	const auto text = [](const std::vector<std::byte> &h, size_t at) { return std::string(reinterpret_cast<const char *>(h.data()) + at, 4); };
	const auto word = [](const std::vector<std::byte> &h, size_t at) {
		uint32_t v = 0;
		std::memcpy(&v, h.data() + at, 4);
		return v;
	};
	const auto pcm = audio::WavHeader(audio::SampleFormat::Pcm16, 2, 44100, 1000);
	CHECK_EQ(pcm.size(), 44u);
	CHECK_EQ(text(pcm, 0), "RIFF");
	CHECK_EQ(word(pcm, 4), 36u + 4000u);
	CHECK_EQ(text(pcm, 36), "data");
	CHECK_EQ(word(pcm, 40), 4000u);
	const auto real = audio::WavHeader(audio::SampleFormat::Float32, 2, 48000, 10);
	CHECK_EQ(real.size(), 58u);
	CHECK_EQ(text(real, 50), "data");
	std::vector<std::byte> bytes;
	const float samples[] = {0.f, 1.f, -2.f};
	audio::EncodeSamples(samples, audio::SampleFormat::Pcm16, bytes);
	CHECK_EQ(bytes.size(), 6u);
	int16_t values[3];
	std::memcpy(values, bytes.data(), 6);
	CHECK_EQ(values[1], 32767);
	CHECK_EQ(values[2], -32767);
	bytes.clear();
	audio::EncodeSamples(samples, audio::SampleFormat::Pcm24, bytes);
	CHECK_EQ(bytes.size(), 9u);
}

TEST(Offline, LatencyIsTrimmedAndCancelStops) {
	std::vector<std::shared_ptr<audio::Effect>> fx;
	fx.push_back(audio::MakeEffect(audio::EffectKind::Limiter, kRate));
	std::vector<audio::Channel> master;
	master.push_back(MakeChannel({}, std::move(fx)));
	const auto make = [&](std::shared_ptr<audio::MixGraph> graph) {
		audio::TrackPlan t;
		t.id = 1;
		audio::AudioRegion r;
		r.id = 1;
		r.sample = Constant(4800, 0.5f);
		r.start = 48;
		r.length = 48;
		t.regions.push_back(r);
		std::vector<audio::TrackPlan> tracks;
		tracks.push_back(std::move(t));
		auto p = MakePlan(std::move(tracks), 96);
		p->graph = std::move(graph);
		return p;
	};
	const auto out = audio::RenderToBuffer(make(*audio::MixGraph::Build(std::move(master), kRate)), {.tailSeconds = 0.0});
	CHECK(out.IsOk());
	CHECK_EQ(out->size(), size_t(48000 * 2));
	const size_t onset = Onset(*out, 0.f);
	CHECK(onset >= 24000 && onset <= 24002);
	std::stop_source stop;
	stop.request_stop();
	CHECK(audio::RenderToBuffer(make({}), {.stop = stop.get_token()}).IsError());
}
