#pragma once
/**
 * @file engine.hpp
 * @brief Moteur musical temps réel : séquenceur à la trame près, pistes d'instruments et d'extraits
 *        sonores, automation, table de mixage, métronome et préécoute hors master.
 *
 * L'interface décrit le morceau par un `Plan` immuable et le publie ; le thread audio l'adopte entre
 * deux blocs sans couper les notes en cours et rend l'ancien, libéré par `Collect`. Tout échange
 * passe par des files sans verrou : `Render` n'alloue pas, ne verrouille pas et n'attend jamais.
 *
 *   audio::Engine engine(48000.f);
 *   engine.Publish(std::move(plan));
 *   engine.Play();
 *   engine.Render(interleaved);   // rappel du périphérique, ou rendu hors ligne
 *   engine.Collect();             // une fois par image, côté interface
 */
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <math/curve.hpp>

#include "audio/instrument.hpp"
#include "audio/mixer.hpp"
#include "audio/spsc.hpp"

namespace audio {

inline constexpr int64_t kTicksPerBeat = 48; ///< ticks par noire (une mesure à 4/4 : 192)

struct ScoreNote {
	int64_t start = 0, length = kTicksPerBeat; ///< ticks
	uint8_t key = 60;
	float velocity = 1.f, pan = 0.f;
};

/// Extrait sonore posé sur la ligne de temps.
struct AudioRegion {
	uint32_t id = 0; ///< unique dans la piste : reconnaît l'extrait d'un plan au suivant
	SamplePtr sample;
	int64_t start = 0, length = 0; ///< ticks
	double offset = 0.0;		   ///< début de lecture, en secondes du son
	float gain = 1.f;
	double speed = 1.0; ///< 1 : vitesse d'origine (la hauteur suit)
	bool loop = false, reverse = false;
	float fadeIn = 0.f, fadeOut = 0.f; ///< secondes (au moins 2 ms, anti-clic)
};

struct TrackPlan {
	uint32_t id = 0;
	std::shared_ptr<Strip> strip;
	std::shared_ptr<Instrument> instrument; ///< facultatif (piste d'extraits)
	std::vector<ScoreNote> notes;			///< triées par `Publish`
	std::vector<AudioRegion> regions;		///< triées par `Publish`
	size_t channel = 0;						///< rang dans le graphe
};

struct AutomationSegment {
	int64_t start = 0, end = 0;
	math::Curve curve{}; ///< ticks depuis `start` → valeur du paramètre
	int64_t shift = 0;	 ///< tick de la courbe joué à `start`
	math::RepeatZone repeat{}; ///< motif rejoué jusqu'à `end`, en ticks de la courbe
};
/// Courbes d'un paramètre. La dernière valeur tient après chaque segment, et sur les queues à la fin
/// automatique du morceau ; avant le premier, et à la pause, le réglage de l'interface reprend la main.
struct AutomationLane {
	std::shared_ptr<ParamSet> target;
	size_t param = 0;
	std::vector<AutomationSegment> segments; ///< triés par `Publish`
};

struct Plan {
	enum TransportParam : size_t { kBpm, kTransportCount };
	[[nodiscard]] static std::span<const ParamInfo> TransportInfos() noexcept;

	std::vector<TrackPlan> tracks;
	std::shared_ptr<MixGraph> graph;
	std::vector<AutomationLane> lanes;
	std::shared_ptr<ParamSet> transport; ///< tempo (`TransportInfos`)
	int beatsPerBar = 4, beatUnit = 4;	 ///< signature
	int64_t length = 0;					 ///< fin du morceau
	bool stopAtEnd = true;
	bool loop = false;
	int64_t loopStart = 0, loopEnd = 0;
};

class Engine {
public:
	explicit Engine(float sampleRate);
	~Engine();
	Engine(const Engine &) = delete;
	Engine &operator=(const Engine &) = delete;

	[[nodiscard]] float SampleRate() const noexcept { return m_rate; }

	// ── Interface (un seul thread) ──────────────────────────────────────
	/// Faux si la file est pleine (thread audio arrêté) : le plan est alors libéré, à republier.
	bool Publish(std::unique_ptr<Plan> plan);
	void Play() noexcept { Send({.type = Command::Type::Play}); }
	void Pause() noexcept { Send({.type = Command::Type::Pause}); }
	void Seek(double tick) noexcept { Send({.type = Command::Type::Seek, .tick = tick}); }
	/// Note jouée à la main sur la piste `track`.
	void NoteOn(uint32_t track, uint8_t key, float velocity) noexcept { Send({.type = Command::Type::NoteOn, .key = key, .track = track, .value = velocity}); }
	void NoteOff(uint32_t track, uint8_t key) noexcept { Send({.type = Command::Type::NoteOff, .key = key, .track = track}); }
	/// Préécoute d'un son ou d'un instrument sur le bus d'écoute : jamais dans le master ni l'export.
	void PreviewSample(SamplePtr sample, float gain = 0.8f);
	void PreviewInstrument(std::shared_ptr<Instrument> instrument);
	void PreviewNoteOn(uint8_t key, float velocity) noexcept { Send({.type = Command::Type::PreviewOn, .key = key, .value = velocity}); }
	void PreviewNoteOff(uint8_t key) noexcept { Send({.type = Command::Type::PreviewOff, .key = key}); }
	void StopPreview() noexcept { Send({.type = Command::Type::PreviewStop}); }
	/// Coupe tout : notes, extraits, queues d'effets.
	void Panic() noexcept { Send({.type = Command::Type::Panic}); }
	void SetMetronome(bool on, float gain = 0.5f) noexcept;
	/// Limiteur de sécurité (−0,2 dBFS) en sortie du master.
	void SetSafetyLimiter(bool on) noexcept { m_safety.store(on, std::memory_order_relaxed); }
	/// Canal observé par `Tap` (rang dans le graphe ; 0 : master).
	void SetTapChannel(size_t channel) noexcept { m_tapChannel.store(uint32_t(channel), std::memory_order_relaxed); }
	/// Libère ce que le thread audio a rendu. À appeler régulièrement.
	void Collect() noexcept;

	// ── Lecture d'état (tout thread) ────────────────────────────────────
	[[nodiscard]] bool Playing() const noexcept { return m_outPlaying.load(std::memory_order_acquire); }
	[[nodiscard]] double Tick() const noexcept { return m_outTick.load(std::memory_order_relaxed); }
	[[nodiscard]] float Bpm() const noexcept { return m_outBpm.load(std::memory_order_relaxed); }
	/// Part du temps réel consommée par `Render` (1 : à la limite), lissée.
	[[nodiscard]] float Load() const noexcept { return m_outLoad.load(std::memory_order_relaxed); }
	/// Appels de `Render` plus longs que le son qu'ils produisent.
	[[nodiscard]] uint32_t Overloads() const noexcept { return m_outOverloads.load(std::memory_order_relaxed); }
	[[nodiscard]] uint32_t Voices() const noexcept { return m_outVoices.load(std::memory_order_relaxed); }
	/// Commandes perdues faute de place.
	[[nodiscard]] uint32_t DroppedCommands() const noexcept { return m_dropped.load(std::memory_order_relaxed); }
	/// Trames jouées depuis le départ jusqu'à l'arrêt automatique en fin de morceau.
	[[nodiscard]] uint64_t PlayedFrames() const noexcept { return m_outPlayed.load(std::memory_order_relaxed); }
	[[nodiscard]] float Lufs() const noexcept { return m_loudness.Lufs(); }
	/// Derniers échantillons du canal observé (`left` et `right` de même taille ≤ `kTapFrames`).
	void Tap(std::span<float> left, std::span<float> right) const noexcept;
	static constexpr size_t kTapFrames = 8192;

	// ── Thread audio ────────────────────────────────────────────────────
	/// Remplit des trames stéréo entrelacées. Le résultat ne dépend pas du découpage des appels.
	void Render(std::span<float> interleaved) noexcept;

private:
	struct Command {
		enum class Type : uint8_t { Swap, Play, Pause, Seek, NoteOn, NoteOff, Preview, PreviewOn, PreviewOff, PreviewStop, Panic };
		Type type = Type::Play;
		uint8_t key = 60;
		uint32_t track = 0;
		float value = 0.f;
		double tick = 0.0;
		void *data = nullptr; ///< `Plan` ou `PreviewSlot`, propriété transmise
	};
	struct PreviewSlot {
		SamplePtr sample;
		std::shared_ptr<Instrument> instrument;
		float gain = 1.f;
	};
	struct Garbage {
		Plan *plan = nullptr;
		PreviewSlot *preview = nullptr;
	};
	struct ActiveNote {
		uint32_t track = 0, id = 0; ///< `track` : rang dans le plan
		int64_t start = 0;
		double end = 0.0;
		uint8_t key = 60;
	};
	struct RegionVoice {
		SamplePlayback play;
		uint32_t track = 0, region = 0;
		double index = 0.0, total = 0.0;
		float gain = 1.f, gate = 1.f;
		uint32_t wait = 0; ///< trames avant le départ, dans le bloc courant
		bool active = false, releasing = false;
	};
	struct Click {
		uint32_t frame = 0;
		bool accent = false;
	};
	static constexpr size_t kMaxEvents = 192, kMaxNotes = 512, kMaxRegions = 128;
	static constexpr uint32_t kLiveNote = 0x80000000u;

	bool Send(const Command &command) noexcept;
	void Handle(const Command &command) noexcept;
	void Adopt() noexcept;
	void Block() noexcept;
	void Advance(size_t frames) noexcept;
	void Sequence(size_t from, size_t frames, double startTick, double endTick, double beatsFrom) noexcept;
	void Locate(double tick, bool chaseRegions) noexcept;
	void StartRegion(size_t track, size_t region, double tick, size_t frame) noexcept;
	void ReleaseNotes(uint32_t frame) noexcept;
	void ReleaseRegions() noexcept;
	void ReleaseLanes() noexcept;
	void Automate() noexcept;
	void PushEvent(size_t track, const NoteEvent &event) noexcept;
	void RenderRegions(size_t track, float *left, float *right) noexcept;
	void RenderMonitor(float *left, float *right) noexcept;
	void Discard(const Garbage &garbage) noexcept;

	float m_rate;
	SpscQueue<Command, 1024> m_commands;
	SpscQueue<Garbage, 1024> m_garbage;

	// Thread audio
	std::unique_ptr<Plan> m_plan;
	Plan *m_pending = nullptr;	///< adopté dès que `m_retired` est rendu
	Plan *m_retired = nullptr;	///< ses sons s'éteignent encore
	size_t m_retireFrames = 0;
	PreviewSlot *m_preview = nullptr;
	double m_previewIndex = 0.0;
	bool m_playing = false;
	double m_tick = 0.0, m_ticksPerFrame = 0.001;
	uint64_t m_played = 0;
	uint32_t m_nextNote = 1;
	std::vector<size_t> m_noteCursor, m_regionCursor; ///< par piste, réservés à la construction
	std::vector<std::array<NoteEvent, kMaxEvents>> m_events;
	std::vector<uint32_t> m_eventCount;
	std::vector<size_t> m_laneHint;
	std::array<ActiveNote, kMaxNotes> m_notes{};
	size_t m_noteCount = 0;
	std::array<RegionVoice, kMaxRegions> m_regions{};
	std::array<Click, 8> m_clicks{};
	size_t m_clickCount = 0;
	std::array<NoteEvent, 32> m_previewEvents{};
	size_t m_previewEventCount = 0;
	VoicePool<4> m_metronomeVoices{Waveform::Sine};
	Limiter m_limiter{0.977f, 0.2f};
	LoudnessMeter m_loudness;
	std::array<float, kBlockFrames * 2> m_fifo{};
	size_t m_fifoRead = kBlockFrames; ///< trames déjà servies du bloc courant

	// Échanges
	std::atomic<bool> m_outPlaying{false}, m_metronome{false}, m_safety{false};
	std::atomic<float> m_metronomeGain{0.5f};
	std::atomic<uint32_t> m_tapChannel{0}, m_outOverloads{0}, m_outVoices{0}, m_dropped{0};
	std::atomic<double> m_outTick{0.0};
	std::atomic<uint64_t> m_outPlayed{0};
	std::atomic<float> m_outBpm{120.f}, m_outLoad{0.f};
	std::array<std::atomic<float>, kTapFrames> m_tapLeft{}, m_tapRight{};
	std::atomic<size_t> m_tapHead{0};
};

/// Bornes du moteur : pistes et courbes d'automation prises en compte par `Publish`.
inline constexpr size_t kMaxTracks = 256, kMaxLanes = 1024;

} // namespace audio
