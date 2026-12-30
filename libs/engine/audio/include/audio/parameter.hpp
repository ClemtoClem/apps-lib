#pragma once
/**
 * @file parameter.hpp
 * @brief Paramètres automatisables partagés entre l'interface et le thread audio.
 *
 * Un `ParamInfo` décrit un réglage (bornes, défaut, échelle, unité) ; un `ParamSet` en porte les
 * valeurs dans des atomiques : l'interface écrit la valeur de base (`Set`), le séquenceur pose
 * par-dessus la valeur d'automation (`Automate` / `Release`), le DSP lit la valeur effective
 * (`Get`). Aucun verrou, aucune allocation après la construction.
 */
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace audio {

/// Répartition des valeurs sur la course d'un potard.
enum class ParamScale : uint8_t {
	Linear,
	Logarithmic, ///< fréquences, temps : chaque octave occupe la même course (bornes > 0)
	Fader,		 ///< gain linéaire dont la course suit les décibels (0 : silence)
	Integer,
	Toggle,
	Choice, ///< index dans `ParamInfo::choices`
	Steps,	///< pas de séquenceur : le bit `i` allume le pas `i` (24 pas au plus, exacts en `float`)
};

enum class ParamUnit : uint8_t {
	None, Decibel, Gain, Hertz, Seconds, Percent, Semitones, Cents, Ratio, Bpm, Pan,
	Key, ///< numéro MIDI, affiché en nom de note
	Degrees,
	Count, ///< nombre entier
};

struct ParamInfo {
	std::string_view id; ///< identifiant stable (fichiers de projet, automation, traduction)
	float min = 0.f, max = 1.f, def = 0.f;
	ParamScale scale = ParamScale::Linear;
	ParamUnit unit = ParamUnit::None;
	std::span<const std::string_view> choices{}; ///< identifiants des choix (`Choice`)
	std::string_view group{};					 ///< famille du réglage, pour l'interface ; facultatif
};

/// Nombre de pas d'un réglage `Steps`.
[[nodiscard]] int StepCount(const ParamInfo &info) noexcept;
/// Valeur bornée, arrondie si l'échelle est discrète ; une valeur non finie devient le défaut.
[[nodiscard]] float ClampParam(const ParamInfo &info, float value) noexcept;
/// Position 0…1 de `value` sur la course du potard, et inverse.
[[nodiscard]] float ToNormalized(const ParamInfo &info, float value) noexcept;
[[nodiscard]] float FromNormalized(const ParamInfo &info, float position) noexcept;
/// Valeur lisible avec son unité (« 440 Hz », « -3.0 dB », « 120 ms », « 50 % »). Un choix rend son
/// identifiant (à traduire par l'interface).
[[nodiscard]] std::string FormatParam(const ParamInfo &info, float value);
/// Valeur tapée au clavier, bornée ; rien si le texte n'est pas une valeur de ce réglage. Lit tout ce
/// qu'écrit `FormatParam`, avec ou sans unité, virgule ou point : « -7,5 dB », « 1.5 kHz », « 120 ms »,
/// « 30 L », « C#4 », « 4:1 ». Un gain accepte aussi un pourcentage (« 42 % »). Sans unité, celle qui
/// affiche `current` s'applique ; si la valeur sort alors des bornes, l'autre est essayée (« 800 » tapé
/// sur « 2.50 kHz » vaut 800 Hz).
[[nodiscard]] std::optional<float> ParseParam(const ParamInfo &info, std::string_view text, float current);

class ParamSet {
public:
	/// `infos` doit rester valide (tables statiques des instruments et effets).
	explicit ParamSet(std::span<const ParamInfo> infos);

	[[nodiscard]] size_t Count() const noexcept { return m_infos.size(); }
	[[nodiscard]] const ParamInfo &Info(size_t i) const noexcept { return m_infos[i]; }
	[[nodiscard]] std::span<const ParamInfo> Infos() const noexcept { return m_infos; }
	/// Rang du paramètre `id`, -1 s'il n'existe pas.
	[[nodiscard]] int Find(std::string_view id) const noexcept;

	/// Valeur de base (interface) : bornée ; ignorée si `i` est hors bornes.
	void Set(size_t i, float value) noexcept;
	bool Set(std::string_view id, float value) noexcept;
	[[nodiscard]] float Base(size_t i) const noexcept { return m_slots[i].base.load(std::memory_order_relaxed); }

	/// Valeur d'automation (thread audio), prioritaire jusqu'à `Release`.
	void Automate(size_t i, float value) noexcept;
	void Release(size_t i) noexcept { m_slots[i].automated.store(false, std::memory_order_release); }
	[[nodiscard]] bool Automated(size_t i) const noexcept { return m_slots[i].automated.load(std::memory_order_acquire); }

	/// Valeur effective : automation si elle est active, sinon valeur de base.
	[[nodiscard]] float Get(size_t i) const noexcept {
		const Slot &s = m_slots[i];
		return s.automated.load(std::memory_order_acquire) ? s.automation.load(std::memory_order_relaxed) : s.base.load(std::memory_order_relaxed);
	}
	[[nodiscard]] int GetInt(size_t i) const noexcept { return int(Get(i) + 0.5f); }
	[[nodiscard]] bool GetBool(size_t i) const noexcept { return Get(i) >= 0.5f; }

private:
	struct Slot {
		std::atomic<float> base{0.f}, automation{0.f};
		std::atomic<bool> automated{false};
	};
	std::span<const ParamInfo> m_infos;
	std::unique_ptr<Slot[]> m_slots;
};

// ── Mesures ─────────────────────────────────────────────────────────────────

/// Représentation conseillée d'une mesure publiée par un effet ou un instrument.
enum class OutputView : uint8_t {
	Value,	   ///< nombre avec son unité
	Level,	   ///< barre de niveau, en dB
	Reduction, ///< barre de réduction de gain, en dB (négatifs)
	Curve,	   ///< réponse en dB, points également espacés en octaves de 20 Hz à 20 kHz
	Spectrum,  ///< même axe, surface remplie
	Scope,	   ///< paires (x, y) dans [−1, 1] : figure de phase
};

/// Première et dernière fréquence des vues `Curve` et `Spectrum`.
inline constexpr float kViewLowHz = 20.f, kViewHighHz = 20000.f;

struct OutputInfo {
	std::string_view id;
	OutputView view = OutputView::Value;
	float min = 0.f, max = 1.f;
	ParamUnit unit = ParamUnit::None;
	size_t size = 1; ///< nombre de valeurs
};

/// Mesures écrites par le thread audio, lues par l'interface. Sans verrou : une courbe lue pendant
/// son écriture peut mêler deux instants, jamais une valeur invalide.
class OutputSet {
public:
	/// `infos` doit rester valide.
	explicit OutputSet(std::span<const OutputInfo> infos);

	[[nodiscard]] std::span<const OutputInfo> Infos() const noexcept { return m_infos; }
	void Set(size_t output, float value) noexcept { Write(output, {&value, 1}); }
	void Write(size_t output, std::span<const float> values) noexcept;
	[[nodiscard]] float Get(size_t output) const noexcept;
	void Read(size_t output, std::span<float> values) const noexcept;

private:
	std::span<const OutputInfo> m_infos;
	std::vector<size_t> m_offsets;
	std::unique_ptr<std::atomic<float>[]> m_values;
};

} // namespace audio
