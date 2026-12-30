// demo_song.cpp — Morceau de démonstration : cinq minutes en la mineur à 122 BPM, entièrement synthétisées.
//
// Le morceau est décrit par des données (plan, grille d'accords, mélodies, motifs de batterie) que
// `Song` transforme en pistes, extraits, automations et mixage. Il est complet avec les effets
// natifs ; les effets de plugins sont transparents tant que leur plugin manque.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <i18n/i18n.hpp>

#include "daw/demo.hpp"
#include "daw/presets.hpp"

namespace daw {

namespace {

using audio::EffectKind;
using Curve = math::CurveKeyKind;
using Settings = std::initializer_list<std::pair<std::string_view, float>>;

constexpr int64_t kBar = kBeat * 4, kStep = kBeat / 4;

std::string Name(std::string_view key) { return std::string(i18n::Tr(key)); }

// ── Plan du morceau ─────────────────────────────────────────────────────────

struct Section {
	std::string_view name; ///< clé de traduction
	int start, bars;
	std::string_view chords; ///< une mesure par mot ; « . » prolonge, « a/b » change à mi-mesure
	[[nodiscard]] constexpr int End() const noexcept { return start + bars; }
};

constexpr std::string_view kVerseChords = "Am7 . Fmaj7 . C9 . G Em7", kRiseChords = "Dm7 Em7 Fmaj7 G Dm7 Em7 Fmaj7 Esus/E7", kHookChords = "Fmaj7 G Em7 Am7 Fmaj7 G C E7",
						   kBridgeChords = "Dm9 . Am7 . Bbmaj7 . Esus E7";

constexpr Section kIntro{"daw.demo.section.intro", 0, 12, "Am9 . Fmaj7 . C9 . G Em7 Fmaj7 G Em7 Am7"};
constexpr Section kVerse1{"daw.demo.section.verse", 12, 16, kVerseChords};
constexpr Section kRise1{"daw.demo.section.rise", 28, 8, kRiseChords};
constexpr Section kChorus1{"daw.demo.section.chorus", 36, 16, kHookChords};
constexpr Section kInterlude{"daw.demo.section.interlude", 52, 4, "Fmaj7 G Em7 Am7"};
constexpr Section kVerse2{"daw.demo.section.verse", 56, 16, kVerseChords};
constexpr Section kRise2{"daw.demo.section.rise", 72, 8, kRiseChords};
constexpr Section kChorus2{"daw.demo.section.chorus", 80, 16, kHookChords};
constexpr Section kBridge{"daw.demo.section.bridge", 96, 16, kBridgeChords};
constexpr Section kBuild{"daw.demo.section.build", 112, 8, "Dm7 . Em7 . Fmaj7 G Esus E7"};
constexpr Section kFinal{"daw.demo.section.final", 120, 24, kHookChords};
constexpr Section kOutro{"daw.demo.section.outro", 144, 8, "Fmaj7 G Em7 Am7 Fmaj7 G Am9 ."};
constexpr std::array kPlan = {kIntro, kVerse1, kRise1, kChorus1, kInterlude, kVerse2, kRise2, kChorus2, kBridge, kBuild, kFinal, kOutro};
constexpr int kBars = kOutro.End();

// ── Harmonie ────────────────────────────────────────────────────────────────

struct Chord {
	std::string_view name;
	int bass;				   ///< note de la basse
	std::array<int, 4> tones; ///< classes de hauteur ; −1 : trois sons
};
constexpr std::array<Chord, 12> kChords = {{
	{"Am9", 33, {9, 0, 4, 11}},
	{"Am7", 33, {9, 0, 4, 7}},
	{"Fmaj7", 29, {5, 9, 0, 4}},
	{"C9", 36, {0, 4, 7, 2}},
	{"C", 36, {0, 4, 7, -1}},
	{"G", 31, {7, 11, 2, -1}},
	{"Em7", 28, {4, 7, 11, 2}},
	{"Dm7", 38, {2, 5, 9, 0}},
	{"Dm9", 38, {2, 5, 9, 4}},
	{"Bbmaj7", 34, {10, 2, 5, 9}},
	{"Esus", 28, {4, 9, 11, -1}},
	{"E7", 28, {4, 8, 11, 2}},
}};

using Voicing = std::vector<int>; ///< touches croissantes

/// Accord réalisé près du précédent : chaque voix bouge le moins possible, sans frottement de
/// demi-ton ni tierce basse boueuse.
Voicing Voice(const Chord &chord, const Voicing &previous) {
	Voicing best;
	int least = std::numeric_limits<int>::max();
	Voicing keys;
	const auto rate = [&] {
		Voicing sorted = keys;
		std::ranges::sort(sorted);
		int cost = std::max(0, sorted.back() - sorted.front() - 15) * 4;
		for (size_t i = 1; i < sorted.size(); ++i) {
			const int gap = sorted[i] - sorted[i - 1];
			cost += gap < 2 ? 40 : gap < 4 && sorted[i] < 58 ? 6 : 0;
		}
		for (const int key : sorted) {
			int nearest = std::abs(key - 64) / 2;
			if (!previous.empty()) {
				nearest = 99;
				for (const int from : previous)
					nearest = std::min(nearest, std::abs(key - from));
			}
			cost += nearest + std::abs(key - 63) / 5;
		}
		if (cost < least) {
			least = cost;
			best = std::move(sorted);
		}
	};
	const auto place = [&](const auto &self, size_t tone) -> void {
		if (tone == chord.tones.size() || chord.tones[tone] < 0) {
			rate();
			return;
		}
		for (int key = 48 + chord.tones[tone]; key <= 76; key += 12)
			if (key >= 52) {
				keys.push_back(key);
				self(self, tone + 1);
				keys.pop_back();
			}
	};
	place(place, 0);
	return best;
}

/// Accord tenu d'une demi-mesure.
struct Harmony {
	const Chord *chord = nullptr;
	Voicing voicing;
	bool fresh = true; ///< l'accord change ici
};

std::vector<Harmony> BuildHarmony() {
	std::vector<Harmony> out;
	const auto find = [](std::string_view name) { return &*std::ranges::find(kChords, name, &Chord::name); };
	for (const Section &s : kPlan) {
		std::vector<std::string_view> words;
		for (std::string_view rest = s.chords; !rest.empty();) {
			const size_t space = std::min(rest.find(' '), rest.size());
			words.push_back(rest.substr(0, space));
			rest.remove_prefix(std::min(space + 1, rest.size()));
		}
		for (int bar = 0; bar < s.bars; ++bar) {
			const std::string_view word = words[size_t(bar) % words.size()];
			const size_t slash = word.find('/');
			for (int half = 0; half < 2; ++half) {
				const bool held = word == "." || (half == 1 && slash == std::string_view::npos);
				Harmony h;
				if (held) {
					h = out.back();
					h.fresh = false;
				} else {
					h.chord = find(half == 0 ? word.substr(0, slash) : word.substr(slash + 1));
					h.voicing = Voice(*h.chord, out.empty() ? Voicing{} : out.back().voicing);
				}
				out.push_back(std::move(h));
			}
		}
	}
	return out;
}

// ── Mélodies : mesure, pas (seizième), durée en pas, touche ─────────────────

struct Tone {
	int bar, step, length, key;
};
/// Refrain : la montée sur trois croches pointées est l'accroche, reprise à chaque refrain.
constexpr std::array kHook = std::to_array<Tone>({
	{0, 0, 3, 81}, {0, 3, 3, 84}, {0, 6, 4, 81}, {0, 10, 2, 79}, {0, 12, 4, 81}, {1, 0, 7, 83}, {1, 8, 5, 79}, {1, 14, 2, 76},
	{2, 0, 3, 79}, {2, 3, 3, 83}, {2, 6, 4, 79}, {2, 10, 2, 74}, {2, 12, 4, 76}, {3, 0, 9, 76}, {3, 10, 2, 72}, {3, 12, 2, 74}, {3, 14, 2, 76},
	{4, 0, 3, 81}, {4, 3, 3, 84}, {4, 6, 4, 81}, {4, 10, 2, 79}, {4, 12, 4, 81}, {5, 0, 3, 83}, {5, 3, 3, 84}, {5, 6, 6, 86}, {5, 12, 4, 83},
	{6, 0, 7, 84}, {6, 8, 4, 79}, {6, 12, 4, 76}, {7, 0, 4, 76}, {7, 4, 4, 80}, {7, 8, 6, 83}, {7, 14, 2, 80},
});
/// Contre-chant du refrain, en blanches dans le médium.
constexpr std::array kCounter = std::to_array<Tone>({
	{0, 0, 8, 72}, {0, 8, 8, 69}, {1, 0, 6, 71}, {1, 6, 10, 74}, {2, 0, 8, 71}, {2, 8, 8, 67}, {3, 0, 12, 69}, {3, 12, 4, 67},
	{4, 0, 8, 69}, {4, 8, 8, 72}, {5, 0, 6, 74}, {5, 6, 10, 71}, {6, 0, 12, 72}, {6, 12, 4, 67}, {7, 0, 8, 68}, {7, 8, 8, 71},
});
constexpr std::array kVerse = std::to_array<Tone>({
	{0, 4, 3, 76}, {0, 7, 1, 74}, {0, 8, 4, 72}, {0, 12, 2, 71}, {0, 14, 2, 69}, {1, 0, 6, 69}, {1, 8, 4, 72}, {1, 12, 4, 76},
	{2, 0, 6, 76}, {2, 6, 2, 72}, {2, 8, 6, 69}, {2, 14, 2, 67}, {3, 0, 8, 69}, {3, 12, 4, 72},
	{4, 4, 3, 79}, {4, 7, 1, 76}, {4, 8, 4, 74}, {4, 12, 4, 72}, {5, 0, 6, 72}, {5, 8, 4, 76}, {5, 12, 4, 79},
	{6, 0, 8, 74}, {6, 8, 5, 71}, {6, 14, 2, 72}, {7, 0, 9, 71}, {7, 12, 4, 74},
});
/// Seconde phrase des couplets : même départ, fin qui monte vers le pont.
constexpr std::array kVerseAnswer = std::to_array<Tone>({
	{0, 2, 2, 76}, {0, 4, 3, 76}, {0, 7, 1, 74}, {0, 8, 4, 72}, {0, 12, 4, 76}, {1, 0, 8, 81}, {1, 10, 2, 79}, {1, 12, 4, 76},
	{2, 0, 4, 77}, {2, 4, 2, 76}, {2, 6, 2, 74}, {2, 8, 6, 72}, {2, 14, 2, 69}, {3, 0, 6, 72}, {3, 8, 4, 69}, {3, 12, 4, 72},
	{4, 4, 3, 76}, {4, 7, 1, 79}, {4, 8, 6, 79}, {4, 14, 2, 76}, {5, 0, 6, 74}, {5, 8, 4, 72}, {5, 12, 4, 76},
	{6, 0, 4, 74}, {6, 4, 4, 79}, {6, 8, 8, 83}, {7, 0, 8, 79}, {7, 8, 6, 76},
});
constexpr std::array kRise = std::to_array<Tone>({
	{0, 0, 4, 69}, {0, 4, 4, 74}, {0, 8, 6, 77}, {0, 14, 2, 76}, {1, 0, 4, 71}, {1, 4, 4, 76}, {1, 8, 6, 79}, {1, 14, 2, 77},
	{2, 0, 4, 72}, {2, 4, 4, 77}, {2, 8, 6, 81}, {2, 14, 2, 79}, {3, 0, 7, 79}, {3, 8, 7, 74},
	{4, 0, 4, 69}, {4, 4, 4, 74}, {4, 8, 6, 77}, {4, 14, 2, 76}, {5, 0, 4, 71}, {5, 4, 4, 76}, {5, 8, 6, 79}, {5, 14, 2, 77},
	{6, 0, 4, 81}, {6, 4, 4, 79}, {6, 8, 4, 77}, {6, 12, 4, 76}, {7, 0, 8, 76}, {7, 8, 4, 80},
});
constexpr std::array kBell = std::to_array<Tone>({
	{0, 0, 10, 81}, {0, 10, 6, 77}, {1, 0, 8, 76}, {1, 8, 8, 74}, {2, 0, 10, 72}, {2, 10, 6, 76}, {3, 0, 8, 71}, {3, 8, 8, 69},
	{4, 0, 10, 74}, {4, 10, 6, 77}, {5, 0, 8, 81}, {5, 8, 8, 77}, {6, 0, 8, 76}, {6, 8, 8, 81}, {7, 0, 12, 80}, {7, 12, 4, 83},
});
/// Réponses de la cloche dans les silences du second couplet.
constexpr std::array kBellAnswer = std::to_array<Tone>({
	{1, 6, 2, 88}, {1, 10, 2, 83}, {1, 14, 2, 84}, {3, 8, 2, 88}, {3, 10, 2, 84}, {3, 12, 4, 81}, {5, 6, 2, 88}, {5, 10, 2, 91}, {5, 14, 2, 86}, {7, 8, 2, 83}, {7, 10, 2, 86}, {7, 12, 4, 88},
});
/// Coda : l'accroche, puis le repos sur la tonique.
constexpr std::array kCoda = std::to_array<Tone>({
	{4, 0, 3, 81}, {4, 3, 3, 84}, {4, 6, 4, 81}, {4, 10, 2, 79}, {4, 12, 4, 81}, {5, 0, 8, 83}, {5, 8, 8, 79}, {6, 0, 24, 81},
});

// ── Batterie ────────────────────────────────────────────────────────────────

enum Drum : size_t { kKick, kRim, kClosedHat, kSnare, kClap, kOpenHat, kShaker, kLowTom, kHighTom, kCowbell, kDeepKick, kDrumCount };

/// Motif d'un fût : un chiffre par pas, sa force de 1 à 9 ; « . » silence ; les espaces ne comptent pas.
struct Lane {
	Drum drum;
	std::string_view steps;
	int swing = 0; ///< retard des doubles croches faibles, en ticks
};
struct Beat {
	std::string_view name;
	int steps;
	int64_t stepTicks;
	std::vector<Lane> lanes;
};

/// Ordre des pistes de beat dans le morceau.
enum BeatId : size_t { kBeatIntro, kBeatVerse, kBeatPercussion, kBeatRise, kBeatChorus, kBeatBridge, kBeatRoll, kBeatFinal, kBeatFill, kBeatCount };

std::vector<Beat> Beats() {
	std::vector<Beat> b(kBeatCount);
	b[kBeatIntro] = {"daw.demo.beat.intro", 32, kStep, {{kKick, "8......... .5.... 8........5......"}, {kRim, "....6.......4..5 ....6..3....6..."}, {kClosedHat, "..4...5...4...6. ..4...5...4.3.6.", 1}}};
	b[kBeatVerse] = {"daw.demo.beat.verse",
					 32,
					 kStep,
					 {{kKick, "8.....4.7....... 8..4..4.7.....3."},
					  {kSnare, "....7.......7... ....7..2....7..2"},
					  {kClosedHat, "7.436.437.436.45 7.436.437.436.33", 1},
					  {kOpenHat, "................ ..............5."}}};
	b[kBeatPercussion] = {"daw.demo.beat.percussion", 32, kStep, {{kShaker, "5364536453645364 5364536453645374", 1}, {kCowbell, "......4......... ......4...3....."}, {kRim, "...4......4..... ...4......4..5.."}}};
	b[kBeatRise] = {"daw.demo.beat.rise", 32, kStep, {{kKick, "8...8...8...8... 8...8...8...8.6."}, {kClap, "............7... ............7..4"}, {kClosedHat, "6354635463546354 6354635463546556", 1}, {kLowTom, "................ ..........4.5.6."}}};
	b[kBeatChorus] = {"daw.demo.beat.chorus",
					  32,
					  kStep,
					  {{kKick, "9...9...9...9... 9...9...9...9..5"},
					   {kSnare, "....8.......8... ....8.......8..3"},
					   {kClap, "....9.......9... ....9.......9..."},
					   {kClosedHat, "63.463.463.463.4 63.463.463.46344", 1},
					   {kOpenHat, "..7...7...7...7. ..7...7...7...7."}}};
	// Pont : mesure à demi-allure, charleston en triolets de double croche.
	b[kBeatBridge] = {"daw.demo.beat.bridge",
					  48,
					  kBeat / 6,
					  {{kDeepKick, "9...............6....... 9.......5..............."},
					   {kSnare, "............8........... ............8..........."},
					   {kRim, "......................4. ....4................5.."},
					   {kClosedHat, "6.4.5.6.4.5.6.4.5.6.4543 6.4.5.6.4.5.6.4543654321"}}};
	b[kBeatRoll] = {"daw.demo.beat.roll",
					128,
					kStep,
					{{kKick, "7...7...7...7... 7...7...7...7... 7...7...7...7... 7...7...7...7... 8...8...8...8... 8...8...8...8... 8.8.8.8.8.8.8.8. 8.8.8.8........."},
					 {kSnare, "3.......3....... 3.......3....... 4...4...4...4... 4...4...4...4... 4.4.4.4.5.5.5.5. 5.5.5.5.5.5.5.5. 4545565656676767 78787878........"},
					 {kClap, "................ ................ ................ ............5... ....5.......5... ....5.......5... ....6.......6... ................"},
					 {kShaker, "................ ................ 4.3.4.3.4.3.4.3. 4.3.4.3.4.3.4.3. 5343534353435343 5343534353435343 6454645464546454 65656565........"}}};
	b[kBeatFinal] = {"daw.demo.beat.final",
					 32,
					 kStep,
					 {{kKick, "9...9...9...9.5. 9...9..59...9.55"},
					  {kSnare, "....9..3....9... ....9..3.3..9..4"},
					  {kClap, "....9.......9... ....9.......9.5."},
					  {kClosedHat, "6354635463546354 6354635463546354", 1},
					  {kOpenHat, "..8...8...8...8. ..8...8...8...8."},
					  {kCowbell, "3..3..3...3.3... 3..3..3...3.3..."}}};
	b[kBeatFill] = {"daw.demo.beat.fill", 16, kStep, {{kKick, "9.....7........."}, {kSnare, "....8.5588......"}, {kHighTom, "..........88...."}, {kLowTom, "............8788"}}};
	return b;
}

// ── Construction ────────────────────────────────────────────────────────────

class Song {
public:
	Project Build() {
		m_project.title = Name("daw.demo.title");
		m_project.transport[audio::Plan::kBpm] = 122.f;
		m_project.loopStart = kChorus1.start * kBar;
		m_project.loopEnd = kChorus1.End() * kBar;
		Channels();
		Tracks();
		Drums();
		Bass();
		Chords();
		Arpeggio();
		Melodies();
		Clouds();
		Transitions();
		Automation();
		return std::move(m_project);
	}

private:
	/// Réglage à écrire dans une automation : mesure (fractionnaire), valeur, forme vers la clé suivante.
	struct Key {
		double bar;
		float value;
		Curve kind = Curve::Exponential;
	};

	// ── Outils ──────────────────────────────────────────────────────────────

	Id Channel(std::string_view name, std::string_view color, float volume) {
		ChannelState &c = m_project.AddChannel(Name(name));
		c.color = color;
		c.strip[audio::Strip::kVolume] = volume;
		return c.id;
	}
	Id Effect(Id channel, EffectKind kind, Settings settings) {
		EffectState *e = m_project.AddEffect(channel, kind);
		const auto infos = audio::EffectParams(kind);
		for (const auto &[id, value] : settings)
			if (const int i = FindParam(infos, id); i >= 0)
				e->values[size_t(i)] = audio::ClampParam(infos[size_t(i)], value);
		return e->id;
	}
	/// Effet d'un plugin fourni ; transparent, réglages gardés, si le plugin n'est pas chargé.
	Id Plugin(Id channel, std::string_view type, Settings settings) {
		std::vector<std::string> names;
		for (const auto &[id, value] : settings)
			names.emplace_back(id);
		return Effect(channel, EffectOrPlaceholder(type, names), settings);
	}
	Id AddTrack(TrackKind kind, std::string_view name, std::string_view color) {
		Track &t = m_project.AddTrack(kind, Place::Song, Name(name));
		t.color = color;
		return t.id;
	}
	Id Player(std::string_view name, std::string_view color, std::string_view preset, Id channel, float volume, float pan, Settings settings) {
		const Id id = AddTrack(TrackKind::Instrument, name, color);
		Track &t = *m_project.FindTrack(id);
		t.instrument = FactoryState(preset);
		const auto infos = audio::InstrumentParams(t.instrument.kind);
		for (const auto &[param, value] : settings)
			if (const int i = FindParam(infos, param); i >= 0)
				t.instrument.values[size_t(i)] = audio::ClampParam(infos[size_t(i)], value);
		t.channel = channel;
		t.strip[audio::Strip::kVolume] = volume;
		t.strip[audio::Strip::kPan] = pan;
		return id;
	}
	/// Extrait vide ; la référence vaut jusqu'au prochain ajout sur la même piste.
	Clip &Extract(Id track, int bar, int bars, std::string_view name) {
		Clip c;
		c.id = m_project.NewId();
		c.start = bar * kBar;
		c.length = bars * kBar;
		c.name = name.empty() ? std::string() : Name(name);
		std::vector<Clip> &clips = m_project.FindTrack(track)->clips;
		clips.push_back(std::move(c));
		return clips.back();
	}
	/// Petit écart de jeu, le même à chaque construction.
	float Touch() noexcept {
		m_random = m_random * 1664525u + 1013904223u;
		return (float(m_random >> 16) / 65535.f - 0.5f) * 0.1f;
	}
	/// `at` et `length` en pas depuis le début de l'extrait ; `late` en ticks.
	void Play(Clip &clip, int at, int length, int key, float velocity, int late = 0, float pan = 0.f) {
		clip.notes.push_back({at * kStep + late, std::max<int64_t>(length * kStep - 1 - late, 2), key, std::clamp(velocity + Touch(), 0.05f, 1.f), pan});
	}
	[[nodiscard]] const Harmony &At(int bar, int step = 0) const { return m_harmony[size_t(bar * 2 + (step >= 8 ? 1 : 0))]; }

	/// Phrase de huit mesures posée à `bar` ; `transform` donne la touche jouée.
	template <typename F> void Phrase(Clip &clip, int from, std::span<const Tone> tones, float velocity, int late, F transform) {
		for (const Tone &t : tones) {
			const float accent = t.step % 8 == 0 ? 0.08f : t.step % 4 == 0 ? 0.04f : t.step % 2 == 0 ? 0.f : -0.05f;
			// Les notes longues arrivent un rien en retard, les levées restent sur la grille.
			Play(clip, (from + t.bar) * 16 + t.step, t.length, transform(t), velocity + accent, late + (t.length >= 6 ? 1 : 0));
		}
	}
	static int Same(const Tone &t) noexcept { return t.key; }

	void Automate(std::string_view name, const Target &target, std::initializer_list<std::vector<Key>> passages) {
		const Id id = AddTrack(TrackKind::Automation, name, "Khaki");
		m_project.FindTrack(id)->target = target;
		for (const std::vector<Key> &keys : passages)
			Curves(id, keys);
	}
	void Curves(Id track, const std::vector<Key> &keys) {
		const int first = int(std::floor(keys.front().bar)), last = int(std::ceil(keys.back().bar));
		Clip &c = Extract(track, first, last - first, {});
		for (const Key &k : keys)
			c.points.push_back({std::llround((k.bar - first) * double(kBar)), k.value, k.kind});
	}

	// ── Mixage ──────────────────────────────────────────────────────────────

	void Channels() {
		m_drums = Channel("daw.demo.drums", "Gold", 0.8f);
		m_low = Channel("daw.demo.low", "Salmon", 0.8f);
		m_chords = Channel("daw.demo.chords", "MediumSlateBlue", 1.f);
		m_leads = Channel("daw.demo.leads", "SkyBlue", 0.8f);
		m_clouds = Channel("daw.demo.clouds", "Turquoise", 1.f);
		m_moves = Channel("daw.demo.transitions", "Orchid", 0.8f);
		m_echo = Channel("daw.demo.echo", "YellowGreen", 0.7f);
		m_room = Channel("daw.demo.room", "SandyBrown", 0.7f);
		m_hall = Channel("daw.demo.hall", "Emerald", 0.8f);
		const auto send = [&](Id from, Id to, float amount) { m_project.FindChannel(from)->sends.push_back({to, amount}); };
		send(m_drums, m_room, 0.22f);
		send(m_drums, m_hall, 0.035f);
		send(m_chords, m_room, 0.15f);
		send(m_chords, m_hall, 0.22f);
		send(m_chords, m_echo, 0.08f);
		send(m_leads, m_room, 0.12f);
		send(m_leads, m_hall, 0.2f);
		send(m_leads, m_echo, 0.2f);
		send(m_clouds, m_hall, 0.5f);
		send(m_clouds, m_echo, 0.25f);
		send(m_moves, m_hall, 0.4f);
		send(m_echo, m_hall, 0.25f);

		m_drumFilter = Effect(m_drums, EffectKind::Filter, {{"filter_type", 1.f}, {"cutoff", 20.f}, {"resonance", 0.8f}});
		(void)Plugin(m_drums, "saturation:tape", {{"drive", 5.f}, {"speed", 2.f}, {"wow", 0.f}, {"flutter", 0.f}, {"output", -3.4f}});
		(void)Effect(m_drums, EffectKind::Compressor, {{"threshold", -14.f}, {"ratio", 3.f}, {"attack", 0.02f}, {"release", 0.12f}, {"makeup", 2.f}});

		(void)Effect(m_low, EffectKind::Drive, {{"drive", 6.f}, {"tone", 5000.f}, {"output", -3.f}, {"mix", 0.5f}});
		(void)Effect(m_low, EffectKind::Compressor, {{"threshold", -18.f}, {"ratio", 4.f}, {"makeup", 2.f}});

		m_chordFilter = Effect(m_chords, EffectKind::Filter, {{"cutoff", 14000.f}, {"resonance", 0.9f}});
		(void)Effect(m_chords, EffectKind::Equalizer, {{"low_freq", 180.f}, {"low_gain", -9.f}, {"mid1_freq", 380.f}, {"mid1_gain", -2.5f}});
		(void)Effect(m_chords, EffectKind::Chorus, {{"rate", 0.45f}, {"depth", 0.35f}, {"mix", 0.35f}});
		(void)Plugin(m_chords, "stereo:widener", {{"width", 1.35f}, {"low_mono", 180.f}});
		m_stutter = Plugin(m_chords, "glitch:stutter", {{"enabled", 0.f}, {"mix", 1.f}, {"pattern", 65535.f}, {"step_length", 7.f}, {"repeat", 4.f}, {"decay", 0.1f}, {"gate", 0.8f}});

		(void)Effect(m_leads, EffectKind::Equalizer, {{"low_freq", 220.f}, {"low_gain", -8.f}, {"mid2_freq", 3000.f}, {"mid2_gain", 1.5f}});
		(void)Effect(m_leads, EffectKind::Compressor, {{"threshold", -20.f}, {"ratio", 2.5f}, {"attack", 0.015f}, {"makeup", 2.f}});

		(void)Effect(m_clouds, EffectKind::Equalizer, {{"low_freq", 250.f}, {"low_gain", -8.f}});
		(void)Effect(m_clouds, EffectKind::Chorus, {{"rate", 0.25f}, {"depth", 0.6f}, {"mix", 0.4f}});
		(void)Plugin(m_clouds, "modulation:phaser", {{"mix", 0.25f}, {"rate", 0.12f}, {"depth", 0.6f}, {"center", 1200.f}, {"feedback", 0.3f}, {"spread", 0.6f}});
		(void)Plugin(m_clouds, "convolution:reverb", {{"mix", 0.25f}, {"space", 4.f}, {"predelay", 0.02f}, {"low_cut", 250.f}});

		(void)Effect(m_echo, EffectKind::Delay, {{"mix", 1.f}, {"sync", 6.f}, {"feedback", 0.42f}, {"tone", 4200.f}, {"ping_pong", 1.f}});
		(void)Effect(m_echo, EffectKind::Equalizer, {{"low_freq", 300.f}, {"low_gain", -12.f}});
		(void)Effect(m_room, EffectKind::Reverb, {{"mix", 1.f}, {"room_size", 0.25f}, {"damping", 0.55f}, {"pre_delay", 0.004f}, {"low_cut", 220.f}, {"width", 0.8f}});
		(void)Effect(m_hall, EffectKind::Reverb, {{"mix", 1.f}, {"room_size", 0.88f}, {"damping", 0.35f}, {"pre_delay", 0.035f}, {"low_cut", 280.f}, {"width", 1.f}});

		(void)Effect(kMaster, EffectKind::Equalizer, {{"low_freq", 65.f}, {"low_gain", -1.5f}, {"mid1_freq", 750.f}, {"mid1_gain", -1.5f}, {"mid1_q", 0.7f}, {"high_freq", 6000.f}, {"high_gain", 2.5f}});
		(void)Effect(kMaster, EffectKind::Compressor, {{"threshold", -14.f}, {"ratio", 1.8f}, {"attack", 0.03f}, {"release", 0.2f}, {"makeup", 1.f}});
		(void)Effect(kMaster, EffectKind::Limiter, {{"gain", 1.5f}, {"ceiling", -2.f}, {"release", 0.12f}});
	}

	/// En tête, ce qui ouvre le morceau ; puis les autres beats, les instruments du grave à l'aigu et,
	/// à la fin, les automations.
	void Tracks() {
		for (const Beat &b : Beats()) {
			m_beats.push_back(AddTrack(TrackKind::Beat, b.name, "Gold"));
			if (m_beats.size() > 1)
				continue;
			m_pad = Player("daw.preset.warm_pad", "MediumSlateBlue", "warm_pad", m_chords, 0.6f, 0.f, {{"cutoff", 1700.f}});
			m_arp = Player("daw.demo.arpeggio", "MediumSlateBlue", "pluck", m_chords, 0.75f, 0.f, {{"cutoff", 1500.f}});
		}
		// `octave` et `sub_level` à zéro : les touches écrites sont les hauteurs entendues.
		m_bass = Player("daw.preset.round_bass", "Salmon", "round_bass", m_low, 0.8f, 0.f, {{"octave", 0.f}, {"sub_level", 0.f}, {"cutoff", 420.f}, {"drive", 0.3f}, {"filter_amount", 0.42f}, {"filter_decay", 0.22f}, {"release", 0.06f}});
		m_sub = Player("daw.preset.sub_bass", "Salmon", "sub_bass", m_low, 0.5f, 0.f, {{"octave", 0.f}, {"sub_level", 0.f}, {"attack", 0.02f}, {"release", 0.2f}});
		m_keys = Player("daw.preset.electric_piano", "MediumSlateBlue", "electric_piano", m_chords, 0.7f, -0.12f, {{"cutoff", 3800.f}});
		m_stabs = Player("daw.demo.stabs", "MediumSlateBlue", "saw_lead", m_chords, 0.62f, 0.1f, {{"cutoff", 2200.f}, {"filter_amount", 0.4f}, {"filter_decay", 0.18f}, {"filter_sustain", 0.1f}, {"decay", 0.25f}, {"sustain", 0.25f}, {"release", 0.12f}});
		m_soft = Player("daw.demo.lead.soft", "SkyBlue", "square_lead", m_leads, 0.42f, 0.f, {{"osc1_wave", 2.f}, {"cutoff", 2400.f}, {"sub_level", 0.f}, {"glide", 0.05f}, {"lfo_depth", 0.1f}, {"attack", 0.012f}, {"release", 0.15f}});
		m_lead = Player("daw.demo.lead.hook", "SkyBlue", "square_lead", m_leads, 0.42f, 0.f, {{"sub_level", 0.15f}, {"cutoff", 6500.f}, {"glide", 0.03f}, {"release", 0.12f}});
		m_left = Player("daw.demo.lead.left", "SkyBlue", "saw_lead", m_leads, 0.42f, -0.85f, {{"osc2_detune", 11.f}, {"cutoff", 6500.f}});
		m_right = Player("daw.demo.lead.right", "SkyBlue", "saw_lead", m_leads, 0.42f, 0.85f, {{"osc2_detune", 17.f}, {"cutoff", 7500.f}});
		m_counter = Player("daw.demo.lead.counter", "SkyBlue", "organ", m_leads, 0.4f, 0.3f, {{"attack", 0.05f}, {"release", 0.25f}, {"velocity", 0.6f}});
		m_glass = Player("daw.preset.glass_pad", "Turquoise", "glass_pad", m_clouds, 0.7f, 0.f, {});
		m_bell = Player("daw.demo.bell", "Turquoise", "glass_pad", m_clouds, 0.95f, 0.15f, {{"osc1_wave", 0.f}, {"attack", 0.002f}, {"decay", 1.2f}, {"sustain", 0.f}, {"release", 1.4f}, {"velocity", 0.9f}});
		m_impact = Player("daw.demo.impact", "Orchid", "drum_kit", m_moves, 0.7f, 0.f, {{"drum_decay", 2.2f}});
		m_riser = Player("daw.demo.riser", "Orchid", "wind", m_moves, 0.6f, 0.f, {{"attack", 6.f}, {"release", 0.12f}, {"key_track", 0.f}, {"lfo_rate", 4.f}, {"lfo_depth", 0.06f}, {"resonance", 2.f}});
		m_fall = Player("daw.demo.fall", "Orchid", "wind", m_moves, 0.45f, 0.f, {{"attack", 0.01f}, {"decay", 2.4f}, {"sustain", 0.f}, {"release", 1.5f}, {"key_track", 0.f}, {"filter_type", 0.f}, {"cutoff", 300.f}, {"filter_amount", 0.8f}, {"filter_attack", 0.002f}, {"filter_decay", 2.2f}, {"filter_sustain", 0.f}, {"lfo_depth", 0.f}, {"resonance", 0.8f}});
	}

	// ── Batterie ────────────────────────────────────────────────────────────

	void Drums() {
		struct Setup {
			std::string_view name, preset;
			float volume, pan;
			std::vector<std::pair<std::string_view, float>> settings;
		};
		const std::array<Setup, kDrumCount> setups = {{
			{"daw.preset.kick", "kick", 0.85f, 0.f, {{"tune", 3.f}, {"tone", 0.5f}, {"drum_decay", 0.7f}, {"snap", 0.6f}, {"drive", 0.12f}}},
			{"daw.preset.rim", "rim", 0.55f, 0.35f, {}},
			{"daw.preset.closed_hat", "closed_hat", 0.85f, 0.22f, {}},
			{"daw.preset.snare", "snare", 0.75f, 0.f, {{"tone", 0.55f}}},
			{"daw.preset.clap", "clap", 0.5f, -0.08f, {}},
			{"daw.preset.open_hat", "open_hat", 0.65f, -0.2f, {{"drum_decay", 0.55f}}},
			{"daw.demo.shaker", "closed_hat", 0.55f, -0.45f, {{"tune", 5.f}, {"drum_decay", 0.7f}, {"tone", 0.6f}}},
			{"daw.demo.tom.low", "tom", 0.7f, -0.35f, {{"tune", -3.f}}},
			{"daw.demo.tom.high", "tom", 0.7f, 0.35f, {{"tune", 3.f}}},
			{"daw.preset.cowbell", "cowbell", 0.35f, 0.5f, {{"tune", 2.f}}},
			{"daw.demo.kick.deep", "kick", 0.85f, 0.f, {{"tune", 1.f}, {"tone", 0.35f}, {"drum_decay", 1.9f}, {"snap", 0.3f}, {"drive", 0.2f}}},
		}};
		std::array<Id, kDrumCount> ids{};
		for (size_t i = 0; i < kDrumCount; ++i) {
			const Setup &s = setups[i];
			Track &t = m_project.AddTrack(TrackKind::Instrument, Place::Beat, Name(s.name));
			t.instrument = FactoryState(s.preset);
			for (const auto &[id, value] : s.settings)
				if (const int k = FindParam(audio::InstrumentParams(t.instrument.kind), id); k >= 0)
					t.instrument.values[size_t(k)] = value;
			t.channel = m_drums;
			t.strip[audio::Strip::kVolume] = s.volume;
			t.strip[audio::Strip::kPan] = s.pan;
			ids[i] = t.id;
		}
		const std::vector<Beat> beats = Beats();
		for (size_t b = 0; b < beats.size(); ++b) {
			Track &beat = *m_project.FindTrack(m_beats[b]);
			beat.steps = beats[b].steps;
			beat.stepTicks = beats[b].stepTicks;
			for (const Lane &lane : beats[b].lanes) {
				Clip &pattern = *m_project.Pattern(*m_project.FindTrack(ids[lane.drum]), m_beats[b], true);
				int step = 0;
				for (const char c : lane.steps) {
					if (c == ' ')
						continue;
					if (c != '.')
						pattern.notes.push_back({step * beats[b].stepTicks + (step % 2 ? lane.swing : 0), beats[b].stepTicks - lane.swing, 60, float(c - '0') / 9.f, 0.f});
					++step;
				}
			}
		}
		const auto on = [&](BeatId beat, int bar, int bars, const Section &s) { (void)Extract(m_beats[beat], bar, bars, s.name); };
		on(kBeatIntro, 4, 7, kIntro);
		on(kBeatPercussion, 6, 6, kIntro);
		on(kBeatFill, 11, 1, kIntro);
		for (const int half : {0, 8}) { // une relance toutes les huit mesures
			on(kBeatVerse, kVerse1.start + half, half ? 8 : 7, kVerse1);
			on(kBeatVerse, kVerse2.start + half, half ? 8 : 7, kVerse2);
			on(kBeatChorus, kChorus1.start + half, 7, kChorus1);
			on(kBeatChorus, kChorus2.start + half, 7, kChorus2);
		}
		for (const Section &s : {kVerse1, kVerse2})
			on(kBeatFill, s.start + 7, 1, s);
		for (const Section &s : {kChorus1, kChorus2})
			for (const int bar : {7, 15})
				on(kBeatFill, s.start + bar, 1, s);
		for (const Section &s : {kRise1, kRise2})
			on(kBeatRise, s.start, 7, s); // dernière mesure presque nue : le refrain tombe de plus haut
		on(kBeatVerse, kInterlude.start, kInterlude.bars, kInterlude);
		on(kBeatPercussion, kInterlude.start, kInterlude.bars + kVerse2.bars, kVerse2);
		on(kBeatPercussion, kChorus2.start, kChorus2.bars, kChorus2);
		on(kBeatBridge, kBridge.start + 4, 12, kBridge);
		on(kBeatRoll, kBuild.start, kBuild.bars, kBuild);
		on(kBeatFinal, kFinal.start, 7, kFinal);
		on(kBeatFinal, kFinal.start + 8, 7, kFinal);
		on(kBeatFinal, kFinal.start + 16, 7, kFinal);
		for (const int bar : {7, 15, 23})
			on(kBeatFill, kFinal.start + bar, 1, kFinal);
		on(kBeatPercussion, kFinal.start, kFinal.bars, kFinal);
		on(kBeatIntro, kOutro.start, 6, kOutro);
		on(kBeatPercussion, kOutro.start, 4, kOutro);
	}

	// ── Basse ───────────────────────────────────────────────────────────────

	/// Note de la gamme qui mène à `root` : juste au-dessous si l'on monte, juste au-dessus sinon.
	static int Approach(int from, int root) noexcept {
		constexpr uint32_t kScale = 0b101010110101; // la mineur naturel, do = bit 0
		const int way = root > from ? -1 : 1;
		int key = root + way;
		while (!(kScale >> uint32_t(key % 12) & 1u))
			key += way;
		return key;
	}
	struct Pluck {
		int step, length, interval;
		float velocity;
	};
	void BassLine(const Section &s, std::span<const Pluck> pattern, float velocity, float swell = 0.f, int skipLast = 0) {
		Clip &c = Extract(m_bass, s.start, s.bars, s.name);
		for (int bar = 0; bar < s.bars - skipLast; ++bar)
			for (const Pluck &n : pattern) {
				const int root = At(s.start + bar, n.step).chord->bass, next = s.start + bar + 1 < kBars ? At(s.start + bar + 1).chord->bass : root;
				const int key = n.step >= 14 && next != root ? Approach(root, next) : root + n.interval;
				Play(c, bar * 16 + n.step, n.length, key, velocity * n.velocity + swell * float(bar) / float(s.bars));
			}
	}
	void Bass() {
		static constexpr std::array kWalk = std::to_array<Pluck>({{0, 5, 0, 1.f}, {6, 2, 0, 0.75f}, {10, 4, 7, 0.85f}, {14, 2, 12, 0.75f}});
		static constexpr std::array kBusy = std::to_array<Pluck>({{0, 3, 0, 1.f}, {3, 2, 0, 0.7f}, {6, 2, 12, 0.85f}, {8, 2, 0, 0.9f}, {11, 1, 7, 0.65f}, {12, 2, 7, 0.8f}, {14, 2, 12, 0.75f}});
		static constexpr std::array kPulse = std::to_array<Pluck>({{0, 2, 0, 0.9f}, {2, 2, 0, 0.7f}, {4, 2, 0, 0.8f}, {6, 2, 0, 0.7f}, {8, 2, 0, 0.85f}, {10, 2, 0, 0.7f}, {12, 2, 0, 0.8f}, {14, 2, 0, 0.75f}});
		static constexpr std::array kDrive = std::to_array<Pluck>({{0, 2, 0, 0.9f}, {2, 2, 0, 1.f}, {4, 1, 0, 0.75f}, {6, 2, 12, 0.95f}, {8, 2, 0, 0.85f}, {10, 2, 0, 1.f}, {12, 1, 7, 0.75f}, {14, 2, 12, 0.9f}});
		static constexpr std::array kHold = std::to_array<Pluck>({{0, 12, 0, 1.f}, {12, 2, 7, 0.7f}, {14, 2, 12, 0.7f}});
		BassLine(kVerse1, kWalk, 0.85f);
		BassLine(kRise1, kPulse, 0.7f, 0.25f, 1);
		BassLine(kChorus1, kDrive, 0.9f);
		BassLine(kInterlude, kWalk, 0.8f);
		BassLine(kVerse2, kBusy, 0.85f);
		BassLine(kRise2, kPulse, 0.7f, 0.25f, 1);
		BassLine(kChorus2, kDrive, 0.92f);
		BassLine(kBuild, kPulse, 0.55f, 0.4f, 1);
		BassLine(kFinal, kDrive, 0.95f);
		Section coda = kOutro;
		coda.bars = 6;
		BassLine(coda, kHold, 0.75f);

		// Basse profonde : pont, et assise des refrains.
		Clip &bridge = Extract(m_sub, kBridge.start, kBridge.bars, kBridge.name);
		for (int bar = 0; bar < kBridge.bars; ++bar)
			Play(bridge, bar * 16, 15, At(kBridge.start + bar).chord->bass, bar % 2 ? 0.7f : 0.85f);
		Clip &end = Extract(m_sub, kOutro.start + 6, 2, kOutro.name);
		Play(end, 0, 28, 33, 0.8f);
	}

	// ── Accords ─────────────────────────────────────────────────────────────

	/// Accords tenus jusqu'au changement suivant. Transposés, ils laissent de côté les voix à un
	/// demi-ton de celles de la nappe principale.
	void Hold(Id track, const Section &s, float velocity, int shift = 0) {
		Clip &c = Extract(track, s.start, s.bars, s.name);
		for (int half = 0; half < s.bars * 2;) {
			const Harmony &h = m_harmony[size_t(s.start * 2 + half)];
			int length = 1;
			while (half + length < s.bars * 2 && !m_harmony[size_t(s.start * 2 + half + length)].fresh)
				++length;
			for (size_t v = 0; v < h.voicing.size(); ++v)
				if (shift == 0 || std::ranges::none_of(h.voicing, [&](int key) { return std::abs(key - h.voicing[v] - shift) == 1; }))
					Play(c, half * 8, length * 8, h.voicing[v] + shift, velocity, 0, (float(v) - 1.5f) * 0.3f); // voix étalées dans l'image
			half += length;
		}
	}
	/// Accords rythmés ; les voix hautes arrivent un tick plus tard, comme sous la main.
	void Comp(Id track, const Section &s, std::span<const Pluck> pattern, float velocity, int skipLast = 0) {
		Clip &c = Extract(track, s.start, s.bars, s.name);
		for (int bar = 0; bar < s.bars - skipLast; ++bar)
			for (const Pluck &n : pattern) {
				const Voicing &keys = At(s.start + bar, n.step).voicing;
				for (size_t v = 0; v < keys.size(); ++v)
					Play(c, bar * 16 + n.step, n.length, keys[v] + n.interval, velocity * n.velocity, n.length >= 4 && v >= 2 ? 1 : 0, (float(v) - 1.5f) * 0.15f);
			}
	}
	void Chords() {
		static constexpr std::array kBallad = std::to_array<Pluck>({{0, 6, 0, 1.f}, {7, 2, 0, 0.7f}, {10, 5, 0, 0.85f}});
		static constexpr std::array kPush = std::to_array<Pluck>({{0, 3, 0, 1.f}, {4, 2, 0, 0.7f}, {6, 3, 0, 0.85f}, {10, 2, 0, 0.75f}, {12, 4, 0, 0.9f}});
		static constexpr std::array kHookRhythm = std::to_array<Pluck>({{0, 2, 0, 1.f}, {3, 2, 0, 0.85f}, {6, 3, 0, 0.95f}, {10, 2, 0, 0.8f}, {12, 3, 0, 0.9f}});
		Hold(m_pad, kIntro, 0.6f);
		Hold(m_pad, kVerse1, 0.42f);
		Hold(m_pad, kRise1, 0.62f);
		Hold(m_pad, kChorus1, 0.7f);
		Hold(m_pad, kInterlude, 0.5f);
		Hold(m_pad, kVerse2, 0.45f);
		Hold(m_pad, kRise2, 0.65f);
		Hold(m_pad, kChorus2, 0.75f);
		Hold(m_pad, kBuild, 0.7f);
		Hold(m_pad, kFinal, 0.8f);
		Hold(m_pad, kOutro, 0.6f);
		Comp(m_keys, kVerse1, kBallad, 0.7f);
		Comp(m_keys, kRise1, kPush, 0.75f, 1);
		Comp(m_keys, kInterlude, kBallad, 0.7f);
		Comp(m_keys, kVerse2, kPush, 0.68f);
		Comp(m_keys, kRise2, kPush, 0.8f, 1);
		Comp(m_keys, kOutro, kBallad, 0.6f, 2);
		Comp(m_stabs, kChorus1, kHookRhythm, 0.75f);
		Comp(m_stabs, kChorus2, kHookRhythm, 0.8f);
		Comp(m_stabs, kBuild, kHookRhythm, 0.6f, 1);
		Comp(m_stabs, kFinal, kHookRhythm, 0.85f);
	}

	/// Accord égrené : `every` pas par note, une octave plus haut, dessin de `kShape`.
	void Run(const Section &s, int from, int bars, int every, float velocity, float swell = 0.f, int octaves = 1) {
		static constexpr std::array<int, 8> kShape = {0, 1, 2, 3, 4, 3, 2, 1};
		Clip &c = Extract(m_arp, s.start + from, bars, s.name);
		for (int step = 0; step < bars * 16; step += every) {
			const Voicing &keys = At(s.start + from + step / 16, step % 16).voicing;
			const int n = int(keys.size()), rank = kShape[size_t(step / every) % kShape.size()] % (n + 1);
			const int key = keys[size_t(rank % n)] + 12 * (octaves + rank / n);
			const float accent = step % 8 == 0 ? 0.12f : step % 4 == 0 ? 0.05f : 0.f;
			Play(c, step, every, key, velocity + accent + swell * float(step) / float(bars * 16), step % 2 ? 1 : 0);
		}
	}
	void Arpeggio() {
		Run(kIntro, 6, 6, 2, 0.45f, 0.2f);
		Run(kVerse1, 8, 8, 2, 0.4f);
		Run(kRise1, 0, 7, 2, 0.45f, 0.25f);
		Run(kChorus1, 0, 16, 1, 0.55f);
		Run(kInterlude, 0, 4, 2, 0.6f);
		Run(kVerse2, 0, 16, 2, 0.45f);
		Run(kRise2, 0, 7, 1, 0.42f, 0.25f);
		Run(kChorus2, 0, 16, 1, 0.58f);
		Run(kBridge, 8, 8, 2, 0.35f);
		Run(kBuild, 0, 8, 1, 0.35f, 0.45f);
		Run(kFinal, 0, 16, 1, 0.6f);
		Run(kFinal, 16, 8, 1, 0.66f);
		Run(kOutro, 0, 6, 2, 0.5f, -0.2f);
	}

	// ── Mélodies ────────────────────────────────────────────────────────────

	void Melodies() {
		for (const Section &s : {kVerse1, kVerse2}) {
			Clip &c = Extract(m_soft, s.start, s.bars, s.name);
			Phrase(c, 0, kVerse, 0.75f, 0, Same);
			Phrase(c, 8, kVerseAnswer, 0.8f, 0, Same);
		}
		for (const Section &s : {kRise1, kRise2})
			Phrase(Extract(m_soft, s.start, s.bars, s.name), 0, kRise, 0.8f, 0, Same);

		// Refrains : la même accroche, chaque fois plus entourée.
		for (const Section &s : {kChorus1, kChorus2, kFinal}) {
			Clip &c = Extract(m_lead, s.start, s.bars, s.name);
			for (int bar = 0; bar < s.bars; bar += 8)
				Phrase(c, bar, kHook, 0.8f, 0, Same);
		}
		// Doublures aux deux bords : légèrement désaccordées et décalées l'une de l'autre.
		const auto lower = [this](int start) {
			return [this, start](const Tone &t) { // note de l'accord au moins une tierce sous le chant
				const Chord &chord = *At(start + t.bar, t.step).chord;
				for (int key = t.key - 3;; --key)
					if (std::ranges::find(chord.tones, key % 12) != chord.tones.end())
						return key;
			};
		};
		for (const auto &[track, late] : {std::pair(m_left, 0), std::pair(m_right, 1)}) {
			Clip &second = Extract(track, kChorus2.start, kChorus2.bars, kChorus2.name);
			Phrase(second, 0, kHook, 0.6f, late, Same);
			Phrase(second, 8, kHook, 0.68f, late, Same);
			Clip &last = Extract(track, kFinal.start, kFinal.bars, kFinal.name);
			for (int bar = 0; bar < kFinal.bars; bar += 8)
				Phrase(last, bar, kHook, 0.72f, late, lower(kFinal.start + bar));
			Phrase(last, 16, kHook, 0.6f, late, Same);
		}
		Clip &second = Extract(m_counter, kChorus2.start + 8, 8, kChorus2.name);
		Phrase(second, 0, kCounter, 0.7f, 0, Same);
		Clip &last = Extract(m_counter, kFinal.start, kFinal.bars, kFinal.name);
		for (int bar = 0; bar < kFinal.bars; bar += 8)
			Phrase(last, bar, kCounter, 0.78f, 0, Same);
	}

	/// Nappe de verre et cloche : introduction, réponses, pont et coda.
	void Clouds() {
		const std::span<const Tone> opening = std::span(kHook).first(17); // les quatre premières mesures de l'accroche
		Hold(m_glass, kIntro, 0.55f, 12);
		Hold(m_glass, kBridge, 0.75f);
		Hold(m_glass, kOutro, 0.55f, 12);
		Phrase(Extract(m_bell, kIntro.start + 8, 4, kIntro.name), 0, opening, 0.6f, 0, Same);
		Phrase(Extract(m_bell, kInterlude.start, 4, kInterlude.name), 0, opening, 0.65f, 0, Same);
		Clip &answers = Extract(m_bell, kVerse2.start, kVerse2.bars, kVerse2.name);
		Phrase(answers, 0, kBellAnswer, 0.5f, 0, Same);
		Phrase(answers, 8, kBellAnswer, 0.55f, 0, Same);
		Clip &bridge = Extract(m_bell, kBridge.start, kBridge.bars, kBridge.name);
		Phrase(bridge, 0, kBell, 0.75f, 0, Same);
		Phrase(bridge, 8, kBell, 0.8f, 0, Same);
		Phrase(bridge, 8, kBell, 0.5f, 1, [this](const Tone &t) { // reprise harmonisée
			const Chord &chord = *At(kBridge.start + 8 + t.bar, t.step).chord;
			int key = t.key - 3;
			while (std::ranges::find(chord.tones, key % 12) == chord.tones.end())
				--key;
			return key;
		});
		Clip &coda = Extract(m_bell, kOutro.start, kOutro.bars, kOutro.name);
		Phrase(coda, 0, opening, 0.65f, 0, Same);
		Phrase(coda, 0, kCoda, 0.6f, 0, Same);
	}

	// ── Transitions ─────────────────────────────────────────────────────────

	void Transitions() {
		constexpr int kBoom = 36, kCrash = 49;
		for (const auto &[bar, boom, crash] : std::to_array<std::array<float, 3>>({{float(kVerse1.start), 0.5f, 0.6f}, {float(kChorus1.start), 0.8f, 0.9f}, {float(kChorus1.start + 8), 0.f, 0.7f}, {float(kInterlude.start), 0.f, 0.6f},
																				   {float(kVerse2.start), 0.f, 0.5f}, {float(kChorus2.start), 0.8f, 0.95f}, {float(kChorus2.start + 8), 0.f, 0.75f}, {float(kBridge.start), 0.9f, 0.7f},
																				   {float(kFinal.start), 0.95f, 1.f}, {float(kFinal.start + 8), 0.f, 0.8f}, {float(kFinal.start + 16), 0.8f, 0.95f}, {float(kOutro.start), 0.6f, 0.7f}, {float(kOutro.start + 6), 0.8f, 0.6f}})) {
			Clip &c = Extract(m_impact, int(bar), 1, {});
			if (boom > 0.f)
				Play(c, 0, 8, kBoom, boom);
			Play(c, 0, 8, kCrash, crash);
		}
		for (const auto &[end, bars] : std::to_array<std::pair<int, int>>({{kVerse1.start, 4}, {kChorus1.start, 4}, {kChorus2.start, 4}, {kFinal.start, 8}})) {
			Clip &c = Extract(m_riser, end - bars, bars, {});
			Play(c, 0, bars * 16 - 1, 60, 0.85f);
		}
		for (const int bar : {kChorus1.start, kChorus2.start, kBridge.start, kFinal.start, kOutro.start}) {
			Clip &c = Extract(m_fall, bar, 2, {});
			Play(c, 0, 24, 60, 0.85f);
		}
	}

	// ── Automations ─────────────────────────────────────────────────────────

	void Automation() {
		const auto effect = [](Id owner, const char *param) { return Target{Target::Kind::Effect, owner, 0, param}; };
		Automate("daw.demo.filter", effect(m_chordFilter, "cutoff"),
				 {{{0., 420.f}, {8., 2600.f}, {11., 5000.f}, {12., 7000.f}},
				  {{28., 1800.f}, {34., 9000.f}, {36., 14000.f}},
				  {{72., 1500.f}, {78., 9000.f}, {80., 14000.f}},
				  {{104., 700.f}, {112., 900.f}, {118., 5000.f}, {120., 14000.f}},
				  {{144., 12000.f}, {150., 2500.f}, {152., 900.f}}});
		Automate("daw.demo.drum_filter", effect(m_drumFilter, "cutoff"), {{{33., 20.f}, {34.9, 420.f}, {36., 20.f, Curve::Constant}}, {{77., 20.f}, {78.9, 420.f}, {80., 20.f, Curve::Constant}}, {{116., 20.f}, {119.6, 700.f}, {120., 20.f, Curve::Constant}}});
		// Relief : les couplets et le pont en retrait, chaque refrain un cran plus haut.
		Automate("daw.demo.level", {Target::Kind::Channel, kMaster, 0, "volume"},
				 {{{0., 0.9f}, {12., 0.8f, Curve::Constant}, {28., 0.8f, Curve::Linear}, {35.5, 0.88f, Curve::Constant}, {36., 0.94f, Curve::Constant}, {52., 0.84f, Curve::Constant}, {56., 0.8f, Curve::Constant}, {72., 0.8f, Curve::Linear}, {79.5, 0.88f, Curve::Constant},
				   {80., 0.96f, Curve::Constant}, {96., 0.9f, Curve::Constant}, {112., 0.8f, Curve::Linear}, {119.5, 0.95f, Curve::Constant}, {120., 1.f, Curve::Constant}, {144., 0.9f, Curve::Constant}, {152., 0.9f}}});
		Automate("daw.demo.riser_sweep", {Target::Kind::Instrument, m_riser, 0, "cutoff"}, {{{8., 400.f}, {12., 4000.f}}, {{32., 350.f}, {36., 7000.f}}, {{76., 350.f}, {80., 7000.f}}, {{112., 250.f}, {120., 9000.f}}});

		// Pompage : les accords s'effacent sous chaque grosse caisse des refrains.
		const Id pump = AddTrack(TrackKind::Automation, "daw.demo.pump", "Khaki");
		m_project.FindTrack(pump)->target = {Target::Kind::Channel, m_chords, 0, "volume"};
		for (const Section &s : {kChorus1, kChorus2, kFinal}) {
			Clip &c = Extract(pump, s.start, s.bars, s.name);
			c.points = {{0, 0.42f, Curve::Smooth}, {kBeat * 5 / 8, 1.f, Curve::Constant}};
			c.RepeatMotif(0, kBeat); // un temps, répété sur toute la section
		}

		// L'arpège se promène d'un bord à l'autre, plus vite dans les refrains.
		const Id pan = AddTrack(TrackKind::Automation, "daw.demo.arp_pan", "Khaki");
		m_project.FindTrack(pan)->target = {Target::Kind::Track, m_arp, 0, "pan"};
		for (const Section &s : kPlan) {
			const bool chorus = s.chords == kHookChords;
			const int64_t half = chorus ? kBar : kBar * 2;
			Clip &c = Extract(pan, s.start, s.bars, {});
			float side = chorus ? 0.7f : 0.5f;
			for (int64_t at = 0; at <= s.bars * kBar; at += half, side = -side)
				c.points.push_back({at, side, Curve::Smooth});
		}

		// Queues de réverbération et d'écho lancées sur les fins de phrase.
		const Id hall = AddTrack(TrackKind::Automation, "daw.demo.throw.hall", "Khaki"), echo = AddTrack(TrackKind::Automation, "daw.demo.throw.echo", "Khaki");
		m_project.FindTrack(hall)->target = {Target::Kind::Send, m_leads, m_hall, "amount"};
		m_project.FindTrack(echo)->target = {Target::Kind::Send, m_leads, m_echo, "amount"};
		for (const int bar : {19, 27, 35, 51, 63, 71, 79, 95, 143})
			Curves(hall, {{double(bar), 0.2f, Curve::Smooth}, {bar + 0.5, 0.75f, Curve::Smooth}, {bar + 0.9, 0.75f, Curve::Smooth}, {bar + 1., 0.2f}});
		for (const int bar : {15, 23, 35, 43, 59, 67, 79, 87, 95, 127, 135, 143})
			Curves(echo, {{double(bar), 0.2f, Curve::Smooth}, {bar + 0.4, 0.7f, Curve::Smooth}, {bar + 0.9, 0.7f, Curve::Smooth}, {bar + 1., 0.2f}});

		Automate("daw.demo.stutter", effect(m_stutter, "enabled"), {{{79., 1.f, Curve::Constant}, {79.75, 0.f, Curve::Constant}, {80., 0.f}}, {{119., 1.f, Curve::Constant}, {119.75, 0.f, Curve::Constant}, {120., 0.f}}});
	}

	Project m_project;
	std::vector<Harmony> m_harmony = BuildHarmony();
	std::vector<Id> m_beats; ///< par `BeatId`
	Id m_drums = 0, m_low = 0, m_chords = 0, m_leads = 0, m_clouds = 0, m_moves = 0, m_echo = 0, m_room = 0, m_hall = 0;
	Id m_drumFilter = 0, m_chordFilter = 0, m_stutter = 0;
	Id m_bass = 0, m_sub = 0, m_pad = 0, m_keys = 0, m_stabs = 0, m_arp = 0, m_soft = 0, m_lead = 0, m_left = 0, m_right = 0, m_counter = 0, m_glass = 0, m_bell = 0, m_impact = 0, m_riser = 0, m_fall = 0;
	uint32_t m_random = 20261229u;
};

} // namespace

Project MakeDemo() { return Song().Build(); }

} // namespace daw
