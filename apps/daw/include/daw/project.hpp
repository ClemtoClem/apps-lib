#pragma once
/**
 * @file project.hpp
 * @brief Modèle d'un morceau : pistes, extraits, motifs, automation, canaux de mixage et sons
 *        embarqués. Données pures, copiables (instantanés d'annulation), sans interface ni moteur.
 *
 * Les temps sont en ticks entiers (`audio::kTicksPerBeat` par noire). Les réglages sont des tableaux
 * de valeurs réelles alignés sur les `audio::ParamInfo` de leur propriétaire ; les fichiers les
 * désignent par leur identifiant, jamais par leur rang.
 */
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <audio/engine.hpp>

namespace daw {

using Id = uint32_t; ///< unique dans un projet ; 0 : aucun (ou le canal master)
inline constexpr Id kMaster = 0;
inline constexpr int64_t kBeat = audio::kTicksPerBeat;
inline constexpr int kMaxSteps = 128;
/// Dernier tick utilisable : borne les fichiers abîmés et les gestes extrêmes.
inline constexpr int64_t kMaxTick = kBeat * 4 * 10000;

/// Valeurs alignées sur une table de `ParamInfo`.
using Values = std::vector<float>;
[[nodiscard]] Values DefaultValues(std::span<const audio::ParamInfo> infos);
/// Rang de `id` dans la table, -1 s'il est inconnu.
[[nodiscard]] int FindParam(std::span<const audio::ParamInfo> infos, std::string_view id) noexcept;

struct Note {
	int64_t start = 0, length = kBeat;
	int key = 60;
	float velocity = 0.8f, pan = 0.f;
	bool operator==(const Note &) const = default;
};

struct Point {
	int64_t tick = 0;
	float value = 0.f; ///< valeur réelle du paramètre visé
	math::CurveKeyKind kind = math::CurveKeyKind::Linear;
	bool operator==(const Point &) const = default;
};

/// Extrait posé sur une piste. Le type de la piste dit quels champs comptent.
struct Clip {
	Id id = 0;
	int64_t start = 0, length = kBeat * 4;
	std::string name;
	bool muted = false;
	Id group = 0;	   ///< piste Beat dont c'est le motif (pistes de l'éditeur de beats)
	int64_t shift = 0; ///< extrait de beat ou d'automation répétée : tick du motif joué au début
	std::vector<Note> notes;
	std::vector<Point> points;
	// Son
	Id sample = 0;
	double offset = 0.0; ///< secondes sautées au début du son
	float gain = 1.f, pitch = 0.f; ///< gain linéaire ; demi-tons (la vitesse suit)
	bool loop = false, reverse = false; ///< `loop` : son, ou motif d'automation, répété quand l'extrait est étiré
	int64_t loopFrom = 0, loopTo = 0;	///< motif d'automation, en ticks de sa courbe ; gardé même éteint
	float fadeIn = 0.f, fadeOut = 0.f; ///< secondes

	[[nodiscard]] int64_t End() const noexcept { return start + length; }
	/// Motif d'automation répété ; inactif si l'extrait n'en a pas.
	[[nodiscard]] math::RepeatZone Motif() const noexcept { return loop && loopTo > loopFrom ? math::RepeatZone{loopFrom, loopTo} : math::RepeatZone{}; }
	/// Tick de la courbe joué au début de l'extrait.
	[[nodiscard]] int64_t CurveShift() const noexcept { return Motif().Active() ? shift : 0; }
	/// Avance le début de l'extrait de `ticks` dans son motif, sans changer ce qu'on entend ensuite.
	void AdvanceMotif(int64_t ticks) noexcept;
	/// Allume ou éteint la répétition ; sans zone valable, le motif est tout l'extrait.
	void RepeatMotif(bool on) noexcept;
	/// Encadre et répète `[from, to)`.
	void RepeatMotif(int64_t from, int64_t to) noexcept;
	bool operator==(const Clip &) const = default;
};

enum class TrackKind : uint8_t { Instrument, Audio, Automation, Beat };
[[nodiscard]] std::string_view TrackKindId(TrackKind kind) noexcept;
/// Une piste vit dans le morceau, ou dans l'éditeur de beats (jouée par chaque piste Beat).
enum class Place : uint8_t { Song, Beat };

/// Désigne un réglage automatisable.
struct Target {
	enum class Kind : uint8_t { None, Transport, Track, Instrument, Channel, Effect, Send };
	Kind kind = Kind::None;
	Id owner = 0; ///< piste, canal ou effet
	Id extra = 0; ///< `Send` : canal d'arrivée
	std::string param;
	[[nodiscard]] explicit operator bool() const noexcept { return kind != Kind::None; }
	bool operator==(const Target &) const = default;
};
[[nodiscard]] std::string_view TargetKindId(Target::Kind kind) noexcept;

/// Sons de l'utilisateur donnés à un instrument ou à un effet, par emplacement ; 0 : vide.
struct SampleSlots {
	std::vector<Id> ids; ///< sans zéro final
	[[nodiscard]] Id At(size_t slot = 0) const noexcept { return slot < ids.size() ? ids[slot] : 0; }
	void Set(size_t slot, Id sample);
	bool operator==(const SampleSlots &) const = default;
};
/// Plus grand nombre d'emplacements qu'un type peut demander.
inline constexpr size_t kMaxSampleSlots = 64;

struct InstrumentState {
	audio::InstrumentKind kind = audio::InstrumentKind::PolySynth;
	Values values = DefaultValues(audio::InstrumentParams(audio::InstrumentKind::PolySynth));
	SampleSlots samples;
	bool operator==(const InstrumentState &) const = default;
};
[[nodiscard]] InstrumentState MakeInstrumentState(audio::InstrumentKind kind);

struct Track {
	Id id = 0;
	TrackKind kind = TrackKind::Instrument;
	Place place = Place::Song;
	std::string name;
	std::string color = "DodgerBlue"; ///< nom de `sdl3::Color::FromName`
	Values strip = DefaultValues(audio::Strip::Infos());
	Id channel = kMaster;
	InstrumentState instrument;
	std::vector<Clip> clips;
	Target target;						  ///< automation
	int steps = 16;						  ///< Beat : longueur du motif
	int64_t stepTicks = kBeat / 4;		  ///< Beat : durée d'un pas
	int stepKey = 60;					  ///< touche posée par la grille de pas

	[[nodiscard]] bool Muted() const noexcept { return strip[audio::Strip::kMute] >= 0.5f; }
	[[nodiscard]] bool Soloed() const noexcept { return strip[audio::Strip::kSolo] >= 0.5f; }
	[[nodiscard]] int64_t PatternLength() const noexcept { return stepTicks * steps; }
	bool operator==(const Track &) const = default;
};

struct EffectState {
	Id id = 0;
	audio::EffectKind kind = audio::EffectKind::Equalizer;
	Values values = DefaultValues(audio::EffectParams(audio::EffectKind::Equalizer));
	SampleSlots samples;
	bool operator==(const EffectState &) const = default;
};
struct SendState {
	Id target = kMaster;
	float amount = 1.f;
	bool operator==(const SendState &) const = default;
};
struct ChannelState {
	Id id = 0;
	std::string name;
	std::string color = "SlateGray";
	Values strip = DefaultValues(audio::Strip::Infos());
	std::vector<EffectState> effects;
	std::vector<SendState> sends;
	bool operator==(const ChannelState &) const = default;
};

/// Son embarqué ; les données immuables sont partagées par tous les instantanés et tous les projets.
struct Sample {
	std::string name;
	audio::SamplePtr data;
	std::shared_ptr<const audio::WaveformPeaks> peaks;
	bool operator==(const Sample &) const = default;
};
[[nodiscard]] Sample MakeSample(std::string name, audio::SampleBuffer data);

struct Project {
	std::string title;
	Id nextId = 1;
	Values transport = DefaultValues(audio::Plan::TransportInfos());
	int beatsPerBar = 4, beatUnit = 4;
	bool loop = false;
	int64_t loopStart = 0, loopEnd = kBeat * 16;
	std::vector<Track> tracks;
	std::vector<ChannelState> channels; ///< le master en tête
	std::map<Id, Sample> samples;

	Project(); ///< master seul
	bool operator==(const Project &) const = default;

	[[nodiscard]] float Bpm() const noexcept { return transport[audio::Plan::kBpm]; }
	/// Une mesure en ticks, selon la signature.
	[[nodiscard]] int64_t BarTicks() const noexcept { return kBeat * 4 * beatsPerBar / beatUnit; }
	[[nodiscard]] double Seconds(int64_t ticks) const noexcept { return double(ticks) * 60.0 / (double(Bpm()) * double(kBeat)); }
	[[nodiscard]] int64_t Ticks(double seconds) const noexcept;
	/// Fin du dernier extrait, arrondie à la mesure ; au moins une mesure.
	[[nodiscard]] int64_t Length() const noexcept;

	[[nodiscard]] Id NewId() noexcept { return nextId++; }
	[[nodiscard]] Track *FindTrack(Id id) noexcept;
	[[nodiscard]] const Track *FindTrack(Id id) const noexcept { return const_cast<Project *>(this)->FindTrack(id); }
	[[nodiscard]] ChannelState *FindChannel(Id id) noexcept;
	[[nodiscard]] const ChannelState *FindChannel(Id id) const noexcept { return const_cast<Project *>(this)->FindChannel(id); }
	[[nodiscard]] EffectState *FindEffect(Id id, ChannelState **owner = nullptr) noexcept;
	[[nodiscard]] Clip *FindClip(Id id, Track **owner = nullptr) noexcept;
	[[nodiscard]] const Clip *FindClip(Id id) const noexcept { return const_cast<Project *>(this)->FindClip(id); }
	[[nodiscard]] const Sample *FindSample(Id id) const noexcept;
	/// Id des pistes d'un lieu, dans l'ordre d'affichage.
	[[nodiscard]] std::vector<Id> TracksIn(Place place) const;

	// ── Réglages ────────────────────────────────────────────────────────
	/// Valeur et description du réglage visé ; `{nullptr, nullptr}` s'il n'existe plus.
	[[nodiscard]] std::pair<float *, const audio::ParamInfo *> Resolve(const Target &target) noexcept;

	// ── Modifications (l'appelant valide ensuite l'instantané) ──────────
	Track &AddTrack(TrackKind kind, Place place, std::string name);
	/// Retire la piste ; pour une piste Beat, aussi ses motifs. Les automations orphelines perdent leur cible.
	void RemoveTrack(Id id);
	/// Double d'une piste, inséré après elle ; pour une piste Beat, ses motifs sont doublés aussi. 0 si inconnue.
	Id DuplicateTrack(Id id);
	/// Déplace une piste de `delta` rangs parmi celles de son lieu.
	void MoveTrack(Id id, int delta);
	ChannelState &AddChannel(std::string name);
	/// Les pistes et départs du canal reviennent au master, qui ne se retire pas.
	void RemoveChannel(Id id);
	EffectState *AddEffect(Id channel, audio::EffectKind kind);
	void RemoveEffect(Id id);
	/// Vrai si un départ `from` → `to` ne crée pas de cycle et n'existe pas encore.
	[[nodiscard]] bool CanSend(Id from, Id to) const;
	/// Ajoute un son, ou rend l'identifiant de celui qui partage déjà ces données.
	Id AddSample(Sample sample);
	[[nodiscard]] bool SampleUsed(Id id) const noexcept;
	/// Motif d'une piste pour la piste Beat `group`, créé au besoin si `create`.
	Clip *Pattern(Track &track, Id group, bool create);
	/// Coupe l'extrait au tick absolu `at`. Rend la partie droite, 0 si `at` n'est pas à l'intérieur.
	Id SplitClip(Id id, int64_t at);
	/// Change les bornes d'un extrait ; reculer le début découvre ou masque le contenu sans le décaler.
	void ResizeClip(Id id, int64_t start, int64_t length);
	/// Retire les cibles et références devenues invalides.
	void DropDangling();
	/// Suit les types d'effets et d'instruments dont la fiche a changé (plugin rechargé) : les réglages
	/// gardent leur valeur, par identifiant. Faux si rien n'était à reprendre.
	bool Upgrade();
};

/// Type `id`, ou un remplaçant muet s'il est inconnu (plugin absent) : il retient les réglages `names`,
/// pour que le projet se réenregistre sans rien perdre.
[[nodiscard]] audio::EffectKind EffectOrPlaceholder(std::string_view id, std::span<const std::string> names);
[[nodiscard]] audio::InstrumentKind InstrumentOrPlaceholder(std::string_view id, std::span<const std::string> names);

/// Courbe d'un extrait d'automation (ticks relatifs à l'extrait → valeur réelle).
[[nodiscard]] math::Curve ToCurve(std::span<const Point> points);

/// Rend un projet lu d'un fichier inoffensif : bornes, identifiants uniques, références valides,
/// départs sans cycle. Le nombre de corrections est rendu.
int Sanitize(Project &project);

/// Couleurs proposées aux pistes et canaux (noms de `sdl3::Color::FromName`).
[[nodiscard]] std::span<const std::string_view> TrackColors() noexcept;

} // namespace daw
