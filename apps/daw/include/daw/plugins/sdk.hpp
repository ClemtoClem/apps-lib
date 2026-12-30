#pragma once
/**
 * @file sdk.hpp
 * @brief Kit de développement des plugins audio : effets et instruments compilés en bibliothèques
 *        chargées par l'application, rechargées à chaud quand leur source change.
 *
 *   #include <daw/plugins/sdk.hpp>
 *   using namespace daw::plugin;
 *
 *   struct Gain final : Effect {
 *       static constexpr std::string_view kId = "gain", kCategory = "utility";
 *       enum : size_t { kLevel };
 *       static constexpr Param kParams[] = {{"level", 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain}};
 *       void Process(float *l, float *r, size_t n) noexcept override {
 *           for (size_t i = 0; i < n; ++i) { l[i] *= P(kLevel); r[i] *= P(kLevel); }
 *       }
 *   };
 *   DAW_PLUGIN(Gain)
 *
 * Règles : `Prepare` peut allouer, tout le reste s'exécute sur le thread audio et ne doit ni allouer,
 * ni verrouiller, ni attendre, ni lancer d'exception. Les briques de `engine.audio` (filtres, retards,
 * enveloppes, voix, convolution, suréchantillonnage) conviennent. Les réglages « enabled » et « mix »
 * sont ajoutés à chaque effet par l'application, qui s'occupe aussi des fondus et de la latence.
 */
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

#include <audio/convolution.hpp>
#include <audio/dsp.hpp>
#include <audio/instrument.hpp>
#include <audio/node.hpp>
#include <audio/sample.hpp>
#include <audio/synth.hpp>

namespace daw::plugin {

/// Version du contrat binaire : l'application refuse une bibliothèque compilée pour une autre.
inline constexpr uint32_t kAbi = 1;

using Param = audio::ParamInfo;
using Scale = audio::ParamScale;
using Unit = audio::ParamUnit;
using Output = audio::OutputInfo;
using View = audio::OutputView;
using Note = audio::NoteEvent;
using Transport = audio::Transport;
using Sound = audio::SampleBuffer;
using Choices = std::span<const std::string_view>;

inline constexpr float kTwoPi = 6.28318530718f;
/// Plus grand bloc confié d'un seul tenant à un plugin.
inline constexpr size_t kBlock = 64;

/// Ce que l'application prête à un nœud ; valable pendant toute sa vie.
struct Host {
	float rate = 48000.f;
	const float *params = nullptr;		   ///< valeurs effectives, relues à chaque bloc
	std::span<const std::span<float>> outputs; ///< une tranche par mesure déclarée
	std::span<const audio::SamplePtr> sounds;
	Transport transport;
};

/// Base commune des effets et des instruments.
class Node {
public:
	virtual ~Node() = default;
	Node(const Node &) = delete;
	Node &operator=(const Node &) = delete;

	void Bind(const Host &host) noexcept { m_host = &host; }
	/// Une fois, avant tout son, hors du thread audio : allocations et tables. `Rate()`, `P()` et
	/// `Sample()` sont déjà valides.
	virtual void Prepare() {}
	/// Oublie tout l'historique (queues, retards, voix).
	virtual void Reset() noexcept {}

protected:
	Node() = default;
	[[nodiscard]] float Rate() const noexcept { return m_host->rate; }
	/// Valeur effective du réglage de rang `i` dans `kParams`, automation comprise.
	[[nodiscard]] float P(size_t i) const noexcept { return m_host->params[i]; }
	[[nodiscard]] int Int(size_t i) const noexcept { return int(std::lround(P(i))); }
	[[nodiscard]] bool On(size_t i) const noexcept { return P(i) >= 0.5f; }
	/// Pas `step` d'un réglage `Scale::Steps`.
	[[nodiscard]] bool Step(size_t i, int step) const noexcept { return ((uint32_t(P(i)) >> uint32_t(step)) & 1u) != 0; }
	[[nodiscard]] const Transport &Time() const noexcept { return m_host->transport; }
	/// Durée d'une noire, en échantillons.
	[[nodiscard]] double BeatFrames() const noexcept { return 60.0 * double(Rate()) / double(std::max(Time().bpm, 1.f)); }
	/// Son déposé par l'utilisateur dans l'emplacement `slot`, nullptr s'il est vide.
	[[nodiscard]] const Sound *Sample(size_t slot = 0) const noexcept { return slot < m_host->sounds.size() ? m_host->sounds[slot].get() : nullptr; }
	/// Publie une mesure de `kOutputs` ; une courbe s'écrit dans `Curve(i)`.
	void Show(size_t output, float value) noexcept { m_host->outputs[output][0] = value; }
	[[nodiscard]] std::span<float> Curve(size_t output) noexcept { return m_host->outputs[output]; }

private:
	const Host *m_host = nullptr;
};

class Effect : public Node {
public:
	/// Remplace `frames` ≤ `kBlock` échantillons par le signal entièrement traité.
	virtual void Process(float *left, float *right, size_t frames) noexcept = 0;
	/// Retard introduit, en échantillons, lu une fois après `Prepare`.
	[[nodiscard]] virtual size_t Latency() const noexcept { return 0; }
};

class Instrument : public Node {
public:
	/// Début de bloc : moment de relire les réglages.
	virtual void Update() noexcept {}
	virtual void NoteOn(const Note &note) noexcept = 0;
	/// Relâche la note lancée avec le même `id`.
	virtual void NoteOff(const Note &note) noexcept = 0;
	virtual void AllOff() noexcept = 0;
	/// Ajoute `frames` ≤ `kBlock` échantillons au contenu de `left` et `right`.
	virtual void Render(float *left, float *right, size_t frames) noexcept = 0;
	[[nodiscard]] virtual size_t Voices() const noexcept { return 0; }
};

// ── Déclaration ─────────────────────────────────────────────────────────────

/// Fiche d'un type exporté. `kId` : identifiant stable ; `kCategory` : famille du menu ; `kParams`,
/// `kOutputs` : tables facultatives ; `kSounds` : emplacements de sons ; `kMix` : mélange par défaut.
struct Type {
	std::string_view id, category;
	std::span<const Param> params;
	std::span<const Output> outputs;
	size_t sounds = 0;
	float mix = 1.f;
	Effect *(*effect)() = nullptr;		   ///< l'un des deux
	Instrument *(*instrument)() = nullptr;
	void (*destroy)(Node *) = nullptr;	   ///< dans la bibliothèque qui a alloué
};

struct Module {
	uint32_t abi = kAbi;
	/// Empreinte des structures partagées : détecte un SDK et une application désaccordés.
	uint32_t layout = uint32_t(sizeof(Type) * 31 + sizeof(Param) * 17 + sizeof(Output) * 13 + sizeof(Host) * 7 + sizeof(Note) * 5 + sizeof(Sound));
	std::span<const Type> types;
};

template <typename T> [[nodiscard]] constexpr Type Describe() noexcept {
	Type t;
	t.id = T::kId;
	t.category = T::kCategory;
	if constexpr (requires { T::kParams; })
		t.params = T::kParams;
	if constexpr (requires { T::kOutputs; })
		t.outputs = T::kOutputs;
	if constexpr (requires { T::kSounds; })
		t.sounds = T::kSounds;
	if constexpr (requires { T::kMix; })
		t.mix = T::kMix;
	if constexpr (std::is_base_of_v<Effect, T>)
		t.effect = []() -> Effect * { return new T(); };
	else
		t.instrument = []() -> Instrument * { return new T(); };
	t.destroy = [](Node *node) { delete node; };
	return t;
}

template <typename... T> [[nodiscard]] const Module &ModuleOf() noexcept {
	static constexpr std::array<Type, sizeof...(T)> kTypes = {Describe<T>()...};
	static constexpr Module kModule{.types = kTypes};
	return kModule;
}

using EntryPoint = const Module *(*)();

/// Point d'entrée de la bibliothèque : la liste de ses types, une fois par plugin.
#define DAW_PLUGIN(...)                                                                                                                              \
	extern "C" __attribute__((visibility("default"))) const daw::plugin::Module *daw_plugin();                                                       \
	extern "C" const daw::plugin::Module *daw_plugin() { return &daw::plugin::ModuleOf<__VA_ARGS__>(); }

// ── Aides ───────────────────────────────────────────────────────────────────

/// Valeur lissée une fois par bloc et interpolée par échantillon : `Begin` au début du bloc, `Next`
/// par échantillon. Le premier bloc saute à la cible.
class Ramp {
public:
	void Begin(float target, size_t frames, float rate, float seconds = 0.02f) noexcept {
		if (!m_ready) {
			m_value = target;
			m_ready = true;
		}
		const float reach = std::fabs(target - m_value) < 1e-6f ? target : m_value + (target - m_value) * (1.f - std::exp(-float(frames) / (seconds * rate)));
		m_step = frames > 0 ? (reach - m_value) / float(frames) : 0.f;
	}
	[[nodiscard]] float Next() noexcept { return m_value += m_step; }
	[[nodiscard]] float Value() const noexcept { return m_value; }
	void Forget() noexcept { m_ready = false; }

private:
	float m_value = 0.f, m_step = 0.f;
	bool m_ready = false;
};

/// Suiveur d'enveloppe à montée et descente distinctes (secondes).
class Follower {
public:
	void Configure(float rate, float attack, float release) noexcept {
		m_attack = 1.f - std::exp(-1.f / std::max(attack * rate, 1e-3f));
		m_release = 1.f - std::exp(-1.f / std::max(release * rate, 1e-3f));
	}
	[[nodiscard]] float Next(float input) noexcept { return m_value += (input - m_value) * (input > m_value ? m_attack : m_release); }
	[[nodiscard]] float Value() const noexcept { return m_value; }
	void Reset(float value = 0.f) noexcept { m_value = value; }

private:
	float m_attack = 1.f, m_release = 1.f, m_value = 0.f;
};

/// Fréquence du point `i` d'une vue `Curve` ou `Spectrum` de `count` points.
[[nodiscard]] inline float ViewHz(size_t i, size_t count) noexcept {
	return audio::kViewLowHz * std::pow(audio::kViewHighHz / audio::kViewLowHz, float(i) / float(count > 1 ? count - 1 : 1));
}

/// Divisions rythmiques proposées par les effets calés au tempo, et leur durée en noires.
inline constexpr std::array<std::string_view, 12> kDivisions = {"1/1", "1/2", "1/2t", "1/4d", "1/4", "1/4t", "1/8d", "1/8", "1/8t", "1/16", "1/16t", "1/32"};
inline constexpr std::array<float, 12> kDivisionBeats = {4.f, 2.f, 4.f / 3.f, 1.5f, 1.f, 2.f / 3.f, 0.75f, 0.5f, 1.f / 3.f, 0.25f, 1.f / 6.f, 0.125f};
[[nodiscard]] inline float DivisionBeats(int index) noexcept { return kDivisionBeats[size_t(std::clamp(index, 0, 11))]; }

/// Générateur pseudo-aléatoire du thread audio, reproductible : deux exports donnent le même fichier.
class Random {
public:
	explicit Random(uint32_t seed = 0x9E3779B9u) noexcept : m_state(seed ? seed : 1u) {}
	[[nodiscard]] uint32_t Bits() noexcept {
		m_state ^= m_state << 13;
		m_state ^= m_state >> 17;
		m_state ^= m_state << 5;
		return m_state;
	}
	/// [0, 1)
	[[nodiscard]] float Unit() noexcept { return float(Bits() >> 8) * (1.f / 16777216.f); }
	/// [−1, 1)
	[[nodiscard]] float Signed() noexcept { return Unit() * 2.f - 1.f; }

private:
	uint32_t m_state;
};

} // namespace daw::plugin
