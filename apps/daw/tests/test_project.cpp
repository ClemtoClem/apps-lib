// Tests du cœur de l'application : modèle, fichier .sounddb, plans joués, export, historique,
// échanges entre projets. Aucun périphérique audio ni fenêtre.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <numbers>

#include <unistd.h>

#include "daw/audio_io.hpp"
#include <i18n/i18n.hpp>

#include "daw/demo.hpp"
#include "daw/document.hpp"
#include "daw/presets.hpp"
#include "daw/soundfont.hpp"
#include "daw/storage.hpp"

using namespace daw;

namespace {

constexpr int64_t kBar = kBeat * 4;

/// Dossier propre à chaque test, effacé à la fin.
struct TempDir {
	std::filesystem::path path;
	explicit TempDir(const char *name) : path(std::filesystem::temp_directory_path() / std::format("daw_test_{}_{}", name, ::getpid())) { std::filesystem::create_directories(path); }
	~TempDir() {
		std::error_code ec;
		std::filesystem::remove_all(path, ec);
	}
	TempDir(const TempDir &) = delete;
	TempDir &operator=(const TempDir &) = delete;
};

audio::SampleBuffer Tone(float seconds, float hz, bool stereo) {
	audio::SampleBuffer s;
	s.sampleRate = 48000.f;
	for (int i = 0; i < int(seconds * 48000.f); ++i) {
		const float phase = float(i) * hz * 2.f * std::numbers::pi_v<float> / 48000.f;
		s.left.push_back(0.5f * std::sin(phase));
		s.right.push_back(stereo ? 0.25f * std::cos(phase) : s.left.back());
	}
	return s;
}

/// Une piste audio jouant un son continu de deux secondes (120 BPM : une mesure).
Project ToneProject() {
	Project p;
	Track &t = p.AddTrack(TrackKind::Audio, Place::Song, "tone");
	Clip c;
	c.id = p.NewId();
	c.sample = p.AddSample(MakeSample("tone", Tone(2.f, 220.f, true)));
	c.length = kBar;
	t.clips.push_back(c);
	return p;
}

std::vector<float> Render(const Project &p, double tail = 0.0, const PlayScope &scope = {.loop = false}) {
	PlanBuilder builder(48000.f);
	auto r = audio::RenderToBuffer(builder.Build(p, scope), {.tailSeconds = tail});
	return r ? std::move(*r) : std::vector<float>{};
}

float Peak(std::span<const float> v) {
	float peak = 0.f;
	for (const float s : v)
		peak = std::max(peak, std::isfinite(s) ? std::abs(s) : INFINITY);
	return peak;
}

std::vector<char> Bytes(const std::filesystem::path &path) {
	std::ifstream f(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

bool SameSound(const Sample &a, const Sample &b) { return a.name == b.name && a.data->sampleRate == b.data->sampleRate && a.data->left == b.data->left && a.data->right == b.data->right; }

} // namespace

// ── Fichier de projet ───────────────────────────────────────────────────────

TEST(Storage, RoundTripKeepsEverything) {
	TempDir dir("roundtrip");
	Project p = MakeDemo();
	p.beatsPerBar = 7;
	p.beatUnit = 8;
	p.loop = true;
	const Id tone = p.AddSample(MakeSample("é 音", Tone(0.1f, 440.f, true)));
	Track &audioTrack = p.AddTrack(TrackKind::Audio, Place::Song, "audio");
	Clip c;
	c.id = p.NewId();
	c.sample = tone;
	c.offset = 0.0125;
	c.gain = 0.5f;
	c.pitch = -3.f;
	c.reverse = c.loop = c.muted = true;
	c.fadeIn = 0.01f;
	audioTrack.clips.push_back(c);

	CHECK(bool(SaveProject(p, dir.path / "a.sounddb")));
	auto loaded = LoadProject(dir.path / "a.sounddb");
	CHECK(bool(loaded));
	if (!loaded)
		return;
	// Les sons sont comparés par contenu ; le reste doit être identique champ à champ.
	CHECK_EQ(loaded->samples.size(), size_t(1));
	CHECK(SameSound(loaded->samples.at(tone), p.samples.at(tone)));
	loaded->samples = p.samples;
	CHECK(*loaded == p);
}

TEST(Storage, SamplesAreLosslessAndCompact) {
	audio::SampleBuffer pcm;
	pcm.left = {0.f, 0.5f, -1.f, 32767.f / 32768.f};
	pcm.right = pcm.left;
	const EncodedSample mono = EncodeSample(pcm);
	CHECK_EQ(mono.format, std::string("s16"));
	CHECK_EQ(mono.channels, 1);
	CHECK_EQ(mono.bytes.size(), size_t(8));
	auto back = DecodeSample(mono.format, mono.channels, 48000.f, mono.bytes);
	CHECK(bool(back) && back->left == pcm.left && back->right == pcm.right);

	const audio::SampleBuffer tone = Tone(0.01f, 500.f, true);
	const EncodedSample wide = EncodeSample(tone);
	CHECK_EQ(wide.format, std::string("f32"));
	auto same = DecodeSample(wide.format, wide.channels, 48000.f, wide.bytes);
	CHECK(bool(same) && same->left == tone.left && same->right == tone.right);
	CHECK(!DecodeSample("mp3", 2, 48000.f, wide.bytes));
	CHECK(!DecodeSample("f32", 0, 48000.f, wide.bytes));
}

TEST(Storage, RefusesDamagedFiles) {
	TempDir dir("damaged");
	const auto path = dir.path / "a.sounddb";
	CHECK(!LoadProject(path));
	CHECK(bool(SaveProject(MakeTemplate(), path)));
	std::vector<char> bytes = Bytes(path);
	bytes[bytes.size() / 2] = char(bytes[bytes.size() / 2] ^ 0x5a);
	std::ofstream(path, std::ios::binary | std::ios::trunc).write(bytes.data(), std::streamsize(bytes.size()));
	CHECK(!LoadProject(path));
}

TEST(Model, SanitizeRepairsHostileProjects) {
	Project p = MakeDemo();
	p.transport[0] = NAN;
	p.beatUnit = 3;
	p.tracks[0].id = p.tracks[1].id;		  // identifiant en double
	p.tracks[2].channel = 9999;				  // canal inconnu
	p.tracks[2].clips.front().length = -5;
	p.tracks[2].clips.front().notes.front().key = 999;
	p.tracks[2].clips.front().notes.front().velocity = INFINITY;
	p.channels[3].sends.push_back({p.channels[2].id, 1.f}); // boucle synths → space → synths
	p.tracks.back().steps = -1;
	CHECK(Sanitize(p) > 6);
	CHECK_EQ(Sanitize(p), 0);
	PlanBuilder builder(48000.f);
	CHECK(builder.Build(p) != nullptr);
}

// ── Montage ─────────────────────────────────────────────────────────────────

TEST(Model, SplitClipIsInaudible) {
	Project p = ToneProject();
	const std::vector<float> whole = Render(p);
	CHECK(Peak(whole) > 0.4f);
	const Id left = p.tracks[0].clips[0].id;
	CHECK_EQ(p.SplitClip(left, 0), Id(0));
	const Id right = p.SplitClip(left, kBeat * 2);
	CHECK(right != 0);
	CHECK_NEAR(p.FindClip(right)->offset, 1.0, 1e-9);
	CHECK_EQ(p.FindClip(right)->End(), kBar);
	const std::vector<float> cut = Render(p);
	CHECK_EQ(cut.size(), whole.size());
	// Hors du fondu croisé de 2 ms autour de la coupe, rien ne change.
	float worst = 0.f;
	for (size_t i = 0; i < whole.size(); ++i)
		if (std::abs(double(i / 2) - 48000.0) > 480.0)
			worst = std::max(worst, std::abs(whole[i] - cut[i]));
	CHECK(worst < 1e-3f);
}

TEST(Model, SplitKeepsNotesAndCurves) {
	Project p;
	const Id id = p.AddTrack(TrackKind::Automation, Place::Song, "a").id;
	Clip c;
	c.id = p.NewId();
	c.start = 96;
	c.length = 192;
	c.notes = {{0, 100, 60, 0.8f, 0.f}, {96, 48, 62, 0.8f, 0.f}};
	c.points = {{0, 0.f}, {192, 1.f}};
	p.FindTrack(id)->clips.push_back(c);
	const Id left = c.id, right = p.SplitClip(c.id, 96 + 48);
	CHECK_EQ(p.FindClip(left)->notes.size(), size_t(1));
	CHECK_EQ(p.FindClip(left)->notes[0].length, int64_t(48));
	CHECK_EQ(p.FindClip(right)->notes[0].start, int64_t(48));
	CHECK_NEAR(ToCurve(p.FindClip(left)->points).ValueAt(48.f), 0.25f, 1e-6f);
	CHECK_NEAR(ToCurve(p.FindClip(right)->points).ValueAt(0.f), 0.25f, 1e-6f);
	CHECK_NEAR(ToCurve(p.FindClip(right)->points).ValueAt(144.f), 1.f, 1e-6f);
	// Rogner par la gauche : le contenu restant ne bouge pas dans le temps.
	p.ResizeClip(right, 96 + 96, 96);
	CHECK_EQ(p.FindClip(right)->notes[0].start, int64_t(0));
	CHECK_NEAR(ToCurve(p.FindClip(right)->points).ValueAt(0.f), 0.5f, 1e-6f);
}

/// Motif d'automation : étirer, rogner, couper ou prolonger l'extrait ne décale jamais ce qu'il jouait.
TEST(Model, RepeatedMotifSurvivesClipEdits) {
	const auto heard = [](const Clip &c, double tick) { return ToCurve(c.points).ValueAt(float(c.Motif().Fold(tick - double(c.start - c.CurveShift())))); };
	const auto ramp = [](int64_t tick) { return float(tick % 48) / 48.f; };
	Project p;
	const Id track = p.AddTrack(TrackKind::Automation, Place::Song, "a").id;
	Clip c;
	c.id = p.NewId();
	c.start = 480;
	c.length = 48;
	c.points = {{0, 0.f}, {48, 1.f}};
	c.RepeatMotif(true); // sans marqueurs : tout l'extrait
	CHECK(c.Motif() == (math::RepeatZone{0, 48}));
	p.FindTrack(track)->clips.push_back(c);
	const auto check = [&](Id id) {
		const Clip &x = *p.FindClip(id);
		for (int64_t t = x.start; t < x.End(); t += 5)
			CHECK_NEAR(heard(x, double(t)), ramp(t), 1e-4f);
	};
	p.ResizeClip(c.id, 480, 480); // étiré à droite
	check(c.id);
	p.ResizeClip(c.id, 500, 460); // rogné à gauche, en plein motif
	CHECK_EQ(p.FindClip(c.id)->shift, int64_t(20));
	check(c.id);
	p.ResizeClip(c.id, 300, 660); // prolongé à gauche
	CHECK_EQ(p.FindClip(c.id)->start, int64_t(300));
	check(c.id);
	const Id right = p.SplitClip(c.id, 777);
	check(c.id);
	check(right);
	CHECK_EQ(p.FindClip(right)->points.size(), size_t(2)); // le motif reste modifiable des deux côtés
	CHECK(p.FindClip(right)->shift >= 0 && p.FindClip(right)->shift < 48);

	// Une attaque avant le motif n'est jouée qu'une fois.
	Clip intro;
	intro.length = 400;
	intro.points = {{0, 5.f, math::CurveKeyKind::Constant}, {48, 0.f}, {96, 1.f}};
	intro.RepeatMotif(48, 96);
	CHECK_NEAR(heard(intro, 10), 5.f, 1e-6f);
	CHECK_NEAR(heard(intro, 48 + 48 * 3 + 24), 0.5f, 1e-5f);
	intro.RepeatMotif(false);
	CHECK(!intro.Motif().Active());
	CHECK_NEAR(heard(intro, 300), 1.f, 1e-6f);
	intro.RepeatMotif(true); // les marqueurs sont restés
	CHECK(intro.Motif() == (math::RepeatZone{48, 96}));

	// Un beat prolongé à gauche garde sa place, motif en phase.
	Clip beat;
	beat.id = p.NewId();
	beat.start = kBar * 2;
	beat.length = kBar;
	p.FindTrack(track)->clips.push_back(beat);
	p.ResizeClip(beat.id, kBar, kBar * 2);
	CHECK_EQ(p.FindClip(beat.id)->start, kBar);
	CHECK_EQ(p.FindClip(beat.id)->length, kBar * 2);
	CHECK_EQ(p.FindClip(beat.id)->shift, -kBar);

	Project hostile;
	Track &t = hostile.AddTrack(TrackKind::Automation, Place::Song, "a");
	Clip bad;
	bad.loop = true;
	bad.loopFrom = INT64_MAX;
	bad.loopTo = -5;
	t.clips.push_back(bad);
	CHECK(Sanitize(hostile) > 0);
	CHECK(!hostile.tracks[0].clips[0].Motif().Active());
}

TEST(Model, TrackOrderAndRemoval) {
	Project p = MakeDemo();
	const std::vector<Id> song = p.TracksIn(Place::Song);
	p.MoveTrack(song[2], -2);
	CHECK_EQ(p.TracksIn(Place::Song)[0], song[2]);
	p.MoveTrack(song[2], 1);
	CHECK_EQ(p.TracksIn(Place::Song)[1], song[2]);
	p.MoveTrack(song[2], 100);
	CHECK_EQ(p.TracksIn(Place::Song).back(), song[2]);

	const Id beat = song[0];
	const Id copy = p.DuplicateTrack(beat);
	Track &drum = *p.FindTrack(p.TracksIn(Place::Beat)[0]);
	CHECK(p.Pattern(drum, copy, false) != nullptr);
	p.RemoveTrack(copy);
	CHECK(p.Pattern(drum, copy, false) == nullptr);
	CHECK(p.Pattern(drum, beat, false) != nullptr);

	// Retirer l'effet automatisé défait la liaison sans toucher à la piste.
	const auto lane = std::ranges::find(p.tracks, TrackKind::Automation, &Track::kind);
	p.RemoveEffect(lane->target.owner);
	CHECK(!std::ranges::find(p.tracks, TrackKind::Automation, &Track::kind)->target);
	CHECK_EQ(Sanitize(p), 0);
}

TEST(Model, SendsNeverLoop) {
	Project p;
	const Id a = p.AddChannel("a").id, b = p.AddChannel("b").id;
	CHECK(p.CanSend(a, b));
	p.FindChannel(a)->sends.push_back({b, 1.f});
	CHECK(!p.CanSend(b, a));
	CHECK(!p.CanSend(a, a));
	CHECK(!p.CanSend(a, b)); // déjà présent
	CHECK(!p.CanSend(kMaster, a));
	p.RemoveChannel(b);
	CHECK_EQ(p.FindChannel(a)->sends.size(), size_t(1));
}

// ── Plans joués ─────────────────────────────────────────────────────────────

TEST(Plan, BeatPatternsRepeatUnderTheirClips) {
	Project p;
	const Id beat = p.AddTrack(TrackKind::Beat, Place::Song, "beat").id;
	const Id kick = p.AddTrack(TrackKind::Instrument, Place::Beat, "kick").id;
	p.FindTrack(kick)->instrument = FactoryState("kick");
	p.Pattern(*p.FindTrack(kick), beat, true)->notes = {{0, 12, 60, 1.f, 0.f}, {96, 12, 60, 1.f, 0.f}};
	Clip c;
	c.id = p.NewId();
	c.start = kBar;
	c.length = kBar * 2 + kBeat;
	c.shift = kBeat * 2; // commence au milieu du motif
	p.FindTrack(beat)->clips.push_back(c);

	PlanBuilder builder(48000.f);
	auto plan = builder.Build(p);
	std::vector<int64_t> starts;
	for (const audio::ScoreNote &n : plan->tracks.at(0).notes)
		starts.push_back(n.start - kBar);
	std::ranges::sort(starts);
	CHECK(starts == std::vector<int64_t>({0, 96, 192, 288, 384}));

	auto alone = builder.Build(p, {.mode = PlayScope::Mode::Beat, .focus = beat});
	CHECK_EQ(alone->tracks.at(0).notes.size(), size_t(2));
	CHECK(alone->loop && alone->loopEnd == kBar);

	p.FindTrack(beat)->strip[audio::Strip::kMute] = 1.f;
	CHECK(builder.Build(p)->tracks.at(0).notes.empty());
}

TEST(Plan, NodesSurviveEdits) {
	Project p = MakeDemo();
	PlanBuilder builder(48000.f);
	auto a = builder.Build(p);
	p.tracks[2].clips[0].notes.clear();
	p.channels[1].strip[audio::Strip::kVolume] = 0.5f;
	auto b = builder.Build(p);
	CHECK(a->graph == b->graph);
	for (size_t i = 0; i < a->tracks.size(); ++i)
		CHECK(a->tracks[i].instrument == b->tracks[i].instrument && a->tracks[i].strip == b->tracks[i].strip);
	p.AddEffect(p.channels[1].id, audio::EffectKind::Chorus);
	CHECK(builder.Build(p)->graph != a->graph);
}

TEST(Plan, SoloMuteAndRouting) {
	Project p = ToneProject();
	const float level = Peak(Render(p));
	Track &other = p.AddTrack(TrackKind::Instrument, Place::Song, "other");
	other.strip[audio::Strip::kSolo] = 1.f;
	CHECK_NEAR(Peak(Render(p)), 0.f, 1e-6f);
	p.tracks[0].strip[audio::Strip::kSolo] = 1.f;
	CHECK_NEAR(Peak(Render(p)), level, 1e-4f);

	// La piste passe par un canal à −6 dB, puis par un départ coupé.
	ChannelState &bus = p.AddChannel("bus");
	bus.strip[audio::Strip::kVolume] = 0.5f;
	p.tracks[0].channel = bus.id;
	CHECK_NEAR(Peak(Render(p)), level * 0.5f, 5e-3f);
	bus.sends[0].amount = 0.f;
	CHECK_NEAR(Peak(Render(p)), 0.f, 1e-6f);
}

TEST(Plan, AutomationDrivesRealParameters) {
	Project p = ToneProject();
	const float level = Peak(Render(p));
	const Id lane = p.AddTrack(TrackKind::Automation, Place::Song, "volume").id;
	Clip c;
	c.id = p.NewId();
	c.length = kBar;
	c.points = {{0, 1.f, math::CurveKeyKind::Constant}, {kBeat * 2, 0.f, math::CurveKeyKind::Constant}};
	p.FindTrack(lane)->clips.push_back(c);
	CHECK_NEAR(Peak(Render(p)), level, 1e-4f); // sans cible : sans effet
	p.FindTrack(lane)->target = {Target::Kind::Track, p.tracks[0].id, 0, "volume"};
	const std::vector<float> out = Render(p);
	const std::span<const float> all(out);
	CHECK(Peak(all.first(out.size() / 2 - 2000)) > level * 0.98f);
	CHECK(Peak(all.last(out.size() / 2 - 8000)) < 1e-4f);
}

/// Le motif répété s'entend comme les mêmes points écrits à la main, et sa fin tient après l'extrait.
TEST(Plan, RepeatedAutomationSounds) {
	const auto render = [](bool repeated) {
		Project p = ToneProject();
		Track &lane = p.AddTrack(TrackKind::Automation, Place::Song, "volume");
		lane.target = {Target::Kind::Track, p.tracks[0].id, 0, "volume"};
		Clip c;
		c.id = p.NewId();
		c.length = kBar / 2;
		for (int64_t beat = 0; beat < (repeated ? 1 : 2); ++beat) {
			c.points.push_back({beat * kBeat, 0.f, math::CurveKeyKind::Constant});
			c.points.push_back({beat * kBeat + kBeat / 2, 1.f, math::CurveKeyKind::Constant});
		}
		if (repeated)
			c.RepeatMotif(0, kBeat);
		lane.clips.push_back(c);
		return Render(p);
	};
	const std::vector<float> loop = render(true), plain = render(false);
	CHECK_EQ(loop.size(), plain.size());
	// Au tick exact d'un point, la courbe écrite en clair change un bloc plus tard que la reprise : le
	// fondu de volume qui suit ce raccord (100 ms, stéréo entrelacée) n'est pas comparé.
	const size_t joint = loop.size() / 4;
	float worst = 0.f;
	for (size_t i = 0; i < std::min(loop.size(), plain.size()); ++i)
		if (i < joint || i >= joint + 9600)
			worst = std::max(worst, std::abs(loop[i] - plain[i]));
	CHECK(worst < 1e-3f);
	CHECK(Peak(std::span(loop).subspan(joint + 9600, 9600)) < 1e-3f); // la reprise se tait à nouveau
	CHECK(Peak(std::span(loop).last(loop.size() / 4)) > 0.05f); // après l'extrait : la dernière valeur, 1
}

TEST(Plan, DemoIsCleanAndDeterministic) {
	const Project p = MakeDemo();
	Project part = p;
	// Quatre mesures denses suffisent : couplet puis refrain.
	for (Track &t : part.tracks)
		if (t.place == Place::Song) {
			std::erase_if(t.clips, [](const Clip &c) { return c.End() <= kBar * 7 || c.start > kBar * 8; });
			for (Clip &c : t.clips) {
				const int64_t from = std::max(c.start, kBar * 7), to = std::min(c.End(), kBar * 9);
				const Id id = c.id;
				part.ResizeClip(id, from, to - from);
				part.FindClip(id)->start -= kBar * 7;
			}
		}
	const std::vector<float> a = Render(part, 1.0), b = Render(part, 1.0);
	CHECK(a.size() > 48000 * 4);
	CHECK(a == b);
	const float peak = Peak(a);
	CHECK(peak > 0.1f);
	CHECK(peak <= 1.f);
}

// ── Export ──────────────────────────────────────────────────────────────────

TEST(Export, WavAndStems) {
	TempDir dir("export");
	Project p = ToneProject();
	Track &synth = p.AddTrack(TrackKind::Instrument, Place::Song, "a/b");
	Clip c;
	c.id = p.NewId();
	c.notes = {{0, kBeat, 60, 1.f, 0.f}};
	synth.clips.push_back(c);

	ExportOptions o{.path = dir.path / "mix.wav", .format = audio::SampleFormat::Pcm16, .tailSeconds = 0.0};
	auto one = ExportProject(p, o);
	CHECK(bool(one));
	const std::vector<char> first = Bytes(o.path);
	CHECK_EQ(first.size(), size_t(44 + 96000 * 4));
	uint32_t dataBytes = 0;
	std::memcpy(&dataBytes, first.data() + 40, 4);
	CHECK_EQ(dataBytes, uint32_t(96000 * 4));
	CHECK(std::memcmp(first.data(), "RIFF", 4) == 0);
	CHECK(bool(ExportProject(p, o)));
	CHECK(Bytes(o.path) == first);

	o.stems = true;
	auto stems = ExportProject(p, o);
	CHECK(bool(stems) && stems->files.size() == 2);
	CHECK(std::filesystem::exists(dir.path / "mix - tone.wav"));
	CHECK(std::filesystem::exists(dir.path / "mix - a_b.wav"));

	// Annulé : ni fichier ni reste provisoire.
	std::stop_source stop;
	stop.request_stop();
	o.stems = false;
	o.path = dir.path / "cancelled.wav";
	CHECK(!ExportProject(p, o, stop.get_token()));
	CHECK(!std::filesystem::exists(o.path));
	CHECK(!std::filesystem::exists(dir.path / "cancelled.wav.part"));
	o.path = dir.path / "missing" / "x.wav";
	CHECK(!ExportProject(p, o));
}

// ── Historique et presse-papiers ────────────────────────────────────────────

TEST(Document, UndoRedoAndMerging) {
	Document d(MakeTemplate(), 48000.f);
	CHECK(!d.Commit("nothing"));
	CHECK(!d.Dirty());
	const Project before = d.project;
	d.project.title = "a";
	CHECK(d.Commit("rename", "title"));
	d.project.title = "ab";
	CHECK(d.Commit("rename", "title"));
	CHECK(d.Dirty());
	d.project.beatsPerBar = 3;
	CHECK(d.Commit("signature"));
	CHECK_EQ(d.UndoLabel(), std::string_view("signature"));
	CHECK(d.Undo());
	CHECK_EQ(d.project.title, std::string("ab"));
	CHECK(d.Undo()); // les deux saisies ne forment qu'une étape
	CHECK(d.project == before);
	CHECK(!d.Dirty());
	CHECK(!d.Undo());
	CHECK(d.Redo() && d.Redo() && !d.Redo());
	CHECK_EQ(d.project.beatsPerBar, 3);
	d.MarkSaved();
	CHECK(!d.Dirty());
}

/// Le morceau livré : cinq minutes, plusieurs beats, un refrain qui revient, et rien à réparer.
TEST(Demo, IsACompleteSong) {
	Project demo = MakeDemo();
	CHECK_EQ(Sanitize(demo), 0);
	int64_t end = 0;
	size_t beats = 0, automations = 0, choruses = 0;
	const std::string chorus(i18n::Tr("daw.demo.section.chorus"));
	for (const Track &t : demo.tracks) {
		beats += t.kind == TrackKind::Beat ? 1 : 0;
		automations += t.kind == TrackKind::Automation ? 1 : 0;
		if (t.place == Place::Song)
			for (const daw::Clip &c : t.clips)
				end = std::max(end, c.start + c.length);
		if (t.kind == TrackKind::Instrument && t.place == Place::Song)
			choruses = std::max(choruses, size_t(std::ranges::count(t.clips, chorus, &daw::Clip::name)));
	}
	const double seconds = double(end) / double(kBeat) * 60.0 / double(demo.transport[audio::Plan::kBpm]);
	CHECK(seconds > 290.0 && seconds < 310.0);
	CHECK(beats >= 6);
	CHECK(automations >= 5);
	CHECK(choruses >= 2);
	size_t effects = 0;
	for (const ChannelState &c : demo.channels)
		effects += c.effects.size();
	CHECK(effects >= 15);
	CHECK(MakeDemo() == MakeDemo()); // aucune part de hasard
}

TEST(Clipboard, MovesTracksBetweenProjects) {
	const Project demo = MakeDemo();
	Project from = demo;
	const Id sample = from.AddSample(MakeSample("s", Tone(0.05f, 300.f, false)));
	Track &sampler = *from.FindTrack(from.TracksIn(Place::Beat)[0]);
	sampler.instrument = FactoryState("sampler");
	sampler.instrument.samples.Set(0, sample);

	Project to = MakeTemplate();
	const Id beat = from.TracksIn(Place::Song)[0];
	const Clipboard copied = CopyTracks(from, std::span(&beat, 1));
	const std::vector<Id> pasted = PasteTracks(to, copied);
	CHECK_EQ(pasted.size(), size_t(1));
	CHECK_EQ(Sanitize(to), 0);
	// Le motif, son instrument et son échantillon ont suivi, avec les mêmes données partagées.
	size_t patterns = 0;
	for (Track &t : to.tracks)
		if (t.place == Place::Beat)
			if (const Clip *c = to.Pattern(t, pasted[0], false)) {
				++patterns;
				CHECK(!c->notes.empty());
				if (t.instrument.kind == audio::InstrumentKind::Sampler)
					CHECK(to.FindSample(t.instrument.samples.At()) && to.FindSample(t.instrument.samples.At())->data == from.FindSample(sample)->data);
			}
	CHECK_EQ(patterns, size_t(3));
	// Coller deux fois ne double ni les sons ni les fûts identiques.
	const size_t tracks = to.TracksIn(Place::Beat).size();
	(void)PasteTracks(to, copied);
	CHECK_EQ(to.samples.size(), size_t(1));
	CHECK_EQ(to.TracksIn(Place::Beat).size(), tracks);
}

TEST(Clipboard, PastesClipsOnMatchingLanes) {
	Project from = MakeDemo();
	const std::vector<Id> song = from.TracksIn(Place::Song);
	const std::vector<Id> ids = {from.FindTrack(song[0])->clips[0].id, from.FindTrack(song[2])->clips[0].id};
	const Clipboard copied = CopyClips(from, ids);
	// Même projet : mêmes pistes, tick demandé.
	const std::vector<Id> fresh = PasteClips(from, copied, 0, kBar * 20);
	CHECK_EQ(fresh.size(), size_t(2));
	Track *owner = nullptr;
	CHECK_EQ(from.FindClip(fresh[0], &owner)->start, kBar * 20);
	CHECK_EQ(owner->id, song[0]);
	CHECK_EQ(from.FindClip(fresh[1], &owner)->start, kBar * 22);
	CHECK_EQ(owner->id, song[2]);
	// Projet vide : les pistes sont recréées, motifs compris.
	Project to;
	CHECK_EQ(PasteClips(to, copied, 0, 0).size(), size_t(2));
	CHECK_EQ(to.TracksIn(Place::Song).size(), size_t(2));
	CHECK(!to.TracksIn(Place::Beat).empty());
	CHECK_EQ(Sanitize(to), 0);
}

// ── Préréglages ─────────────────────────────────────────────────────────────

TEST(Presets, FactoryPresetsSoundCleanAndUserPresetsRoundTrip) {
	for (const Preset &preset : FactoryPresets()) {
		if (preset.state.kind == audio::InstrumentKind::Sampler || preset.state.kind == audio::InstrumentKind::SoundFont) // muets sans son ni banque
			continue;
		Project p;
		Track &t = p.AddTrack(TrackKind::Instrument, Place::Song, "x");
		t.instrument = preset.state;
		Clip c;
		c.id = p.NewId();
		c.length = kBeat;
		c.notes = {{0, kBeat, preset.previewKey, 1.f, 0.f}};
		t.clips.push_back(c);
		const float peak = Peak(Render(p));
		if (!(peak > 0.02f && peak <= 1.f))
			std::printf("%s : crête %f\n", preset.id.c_str(), double(peak));
		CHECK(peak > 0.02f && peak <= 1.f);
	}
	TempDir dir("presets");
	const InstrumentState state = FactoryState("acid_bass");
	CHECK(bool(SaveUserPreset(dir.path, "Ma basse", state)));
	CHECK(bool(SaveUserPreset(dir.path, "Ma basse", state)));
	const std::vector<Preset> user = LoadUserPresets(dir.path);
	CHECK_EQ(user.size(), size_t(2));
	CHECK(!user.empty() && user[0].name == "Ma basse" && user[0].state == state);
}

// ── Banques SoundFont ───────────────────────────────────────────────────────

namespace {

/// Petite banque d'essai : un sinus bouclé à 440 Hz, écrite puis relue pour en avoir tous les réglages.
Sample Bank(int program, const char *name) {
	audio::SoundProgram p{.name = name, .font = "Essai", .bank = 0, .program = program, .regions = {}, .recordings = {}};
	audio::SoundRecording tone{.name = "la", .sampleRate = 44000.f, .rootKey = 69, .loopStart = 100, .loopEnd = 4100, .data = {}};
	for (int i = 0; i < 4400; ++i)
		tone.data.push_back(std::round(16000.f * std::sin(float(i) * 6.2831853f / 100.f)) / 32768.f);
	p.recordings.push_back(std::move(tone));
	audio::SoundRegion r;
	const auto set = [&](audio::SfGen g, int v) { r.generators[size_t(g)] = int16_t(v); };
	set(audio::SfGen::FilterCutoff, 13500);
	set(audio::SfGen::ScaleTuning, 100);
	set(audio::SfGen::SampleModes, 1);
	set(audio::SfGen::KeyNumber, -1);
	set(audio::SfGen::Velocity, -1);
	set(audio::SfGen::RootKey, -1);
	for (const audio::SfGen g : {audio::SfGen::VolEnvDelay, audio::SfGen::VolEnvAttack, audio::SfGen::VolEnvHold, audio::SfGen::VolEnvDecay, audio::SfGen::VolEnvRelease})
		set(g, -12000);
	p.regions.push_back(r);
	const auto font = audio::SoundFont::Open(audio::EncodeSoundFont(p));
	auto loaded = LoadProgram(*font, 0);
	return std::move(*loaded);
}

} // namespace

TEST(SoundFont, TravelsWithTheProject) {
	Project p;
	Track &t = p.AddTrack(TrackKind::Instrument, Place::Song, "Banque");
	const Id track = t.id;
	const Id program = p.AddSample(Bank(24, "Nylon"));
	CHECK_EQ(p.AddSample(Bank(24, "Nylon")), program); // même contenu, relu : pas de second exemplaire
	CHECK(p.AddSample(Bank(25, "Steel")) != program);
	p.FindTrack(track)->instrument = ProgramState(program);
	Clip c;
	c.id = p.NewId();
	c.length = kBeat * 4;
	c.notes = {{.start = 0, .length = kBeat * 3, .key = 69, .velocity = 1.f}};
	p.FindTrack(track)->clips.push_back(c);
	CHECK(p.SampleUsed(program));

	const auto file = std::filesystem::temp_directory_path() / std::format("daw-bank-{}.sounddb", std::filesystem::file_time_type::clock::now().time_since_epoch().count());
	REQUIRE(bool(SaveProject(p, file)));
	auto loaded = LoadProject(file);
	std::filesystem::remove(file);
	REQUIRE(bool(loaded));
	CHECK_EQ(int(loaded->FindTrack(track)->instrument.kind), int(audio::InstrumentKind::SoundFont));
	const Sample *back = loaded->FindSample(loaded->FindTrack(track)->instrument.samples.At());
	REQUIRE(back && back->data->program);
	CHECK(*back->data->program == *p.FindSample(program)->data->program);
	CHECK_EQ(back->name, std::string("Nylon"));

	// Il se fait entendre, à la bonne hauteur.
	PlanBuilder builder(48000.f);
	const auto mix = audio::RenderToBuffer(builder.Build(*loaded)); // stéréo entrelacée
	REQUIRE(bool(mix) && mix->size() > 2 * 52800);
	int crossings = 0;
	for (size_t i = 4800; i < 52800; ++i)
		crossings += (*mix)[2 * i - 2] < 0.f && (*mix)[2 * i] >= 0.f ? 1 : 0;
	CHECK_NEAR(crossings, 440, 1);
}

TEST(SoundFont, FilesPresetsAndFolders) {
	const auto folder = std::filesystem::temp_directory_path() / std::format("daw-fonts-{}", std::filesystem::file_time_type::clock::now().time_since_epoch().count());
	std::filesystem::create_directories(folder);
	const Sample sound = Bank(24, "Nylon");
	InstrumentState state = ProgramState(1);
	state.values[size_t(FindParam(audio::InstrumentParams(state.kind), "transpose"))] = 12.f;
	REQUIRE(bool(SaveUserPreset(folder, "Ma guitare", state, sound.data->program.get())));
	const std::vector<Preset> presets = LoadUserPresets(folder);
	REQUIRE(presets.size() == 1);
	CHECK_EQ(presets[0].state.values[size_t(FindParam(audio::InstrumentParams(state.kind), "transpose"))], 12.f);
	const SoundFontFile bank = OpenSoundFont(presets[0].soundFont);
	REQUIRE(bank.font != nullptr);
	CHECK_EQ(bank.Title(), std::string("Essai"));
	const auto program = LoadProgram(*bank.font, 0);
	REQUIRE(bool(program));
	CHECK(*program->data->program == *sound.data->program);

	std::error_code ec;
	std::filesystem::create_symlink(presets[0].soundFont, folder / "lien.sf2", ec);
	std::ofstream(folder / "faux.sf2") << "pas une banque";
	const std::array<std::filesystem::path, 2> folders = {folder, folder / "absent"};
	CHECK_EQ(FindSoundFonts(folders).size(), size_t(2)); // le lien et sa cible ne font qu'un
	std::filesystem::create_directories(folder / "a/b/c/d");
	std::ofstream(folder / "a/b/c/proche.SF2") << "x";
	std::ofstream(folder / "a/b/c/d/loin.sf2") << "x";
	CHECK_EQ(FindSoundFonts(folders).size(), size_t(3)); // sous-dossiers compris, jusqu'à trois niveaux
	CHECK(!OpenSoundFont(folder / "faux.sf2").error.empty());
	CHECK(!OpenSoundFont(folder / "absent.sf2").error.empty());
	std::filesystem::remove_all(folder);
}

TEST(Export, GainDbScalesRenderedMix) {
	TempDir dir("gain");
	Project p = ToneProject();
	ExportOptions o{.path = dir.path / "base.wav", .format = audio::SampleFormat::Pcm24, .tailSeconds = 0.0};
	const auto base = ExportProject(p, o);
	REQUIRE(bool(base));
	CHECK(base->peak > 0.01f);
	o.path = dir.path / "loud.wav";
	o.gainDb = 6.0;
	const auto loud = ExportProject(p, o);
	REQUIRE(bool(loud));
	CHECK_NEAR(loud->peak, base->peak * std::pow(10.f, 6.f / 20.f), base->peak * 0.02f);
	o.path = dir.path / "quiet.wav";
	o.gainDb = -12.0;
	const auto quiet = ExportProject(p, o);
	REQUIRE(bool(quiet));
	CHECK_NEAR(quiet->peak, base->peak * std::pow(10.f, -12.f / 20.f), base->peak * 0.02f);
	CHECK(std::filesystem::file_size(dir.path / "loud.wav") == std::filesystem::file_size(dir.path / "base.wav"));
}
