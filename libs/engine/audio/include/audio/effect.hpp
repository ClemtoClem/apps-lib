#pragma once
/**
 * @file effect.hpp
 * @brief Effets d'insertion stéréo : égaliseur, filtre à LFO, écho (libre ou calé au tempo),
 *        réverbération, saturation, compresseur, chorus et limiteur à anticipation.
 *
 * Tous partagent deux réglages, « enabled » et « mix » : couper un effet est un fondu, jamais un
 * clic, et son signal sec suit la même latence que son signal traité. `Process` n'alloue rien.
 */
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "audio/dsp.hpp"
#include "audio/node.hpp"
#include "audio/parameter.hpp"
#include "audio/sample.hpp"
#include "audio/synth.hpp"

namespace audio {

/// Rang d'un type dans le registre : les types natifs, puis ceux de `RegisterEffect`.
enum class EffectKind : uint16_t { Equalizer, Filter, Delay, Reverb, Drive, Compressor, Chorus, Limiter };
inline constexpr size_t kEffectKinds = 8; ///< types natifs

/// Plus grand bloc traité d'un seul tenant par les effets et le mélangeur.
inline constexpr size_t kBlockFrames = 64;

class Effect {
public:
	enum CommonParam : size_t { kEnabled, kMix, kFirstOwn }; ///< communs, puis les réglages propres

	virtual ~Effect() = default;
	Effect(const Effect &) = delete;
	Effect &operator=(const Effect &) = delete;

	[[nodiscard]] EffectKind Kind() const noexcept { return m_kind; }
	[[nodiscard]] ParamSet &Params() noexcept { return *m_params; }
	[[nodiscard]] const std::shared_ptr<ParamSet> &SharedParams() const noexcept { return m_params; }

	/// Mesures publiées par l'effet (réduction de gain, spectre…), lisibles de tout thread.
	[[nodiscard]] const std::shared_ptr<OutputSet> &Outputs() const noexcept { return m_outputs; }

	/// Traite `frames` échantillons en place ; `transport` : tempo et position au début du bloc.
	void Process(float *left, float *right, size_t frames, const Transport &transport = {}) noexcept;
	/// Retard introduit, en échantillons ; constant pendant la vie de l'effet.
	[[nodiscard]] size_t Latency() const noexcept { return m_latency; }
	/// Oublie tout l'historique (queues, retards, enveloppes).
	void Reset() noexcept;

protected:
	Effect(EffectKind kind, std::span<const ParamInfo> infos, float sampleRate, size_t latency = 0, std::span<const OutputInfo> outputs = {});
	/// Remplace le bloc (au plus `kBlockFrames`) par le signal entièrement traité.
	virtual void Run(float *left, float *right, size_t frames, const Transport &transport) noexcept = 0;
	virtual void Clear() noexcept = 0;
	[[nodiscard]] float P(size_t i) const noexcept { return m_params->Get(i); }

	float m_rate;

private:
	EffectKind m_kind;
	size_t m_latency;
	std::shared_ptr<ParamSet> m_params;
	std::shared_ptr<OutputSet> m_outputs;
	Smoother m_wet;
	bool m_asleep = false, m_primed = false;
	std::array<DelayLine, 2> m_dry;
};

[[nodiscard]] std::string_view EffectId(EffectKind kind) noexcept; ///< « equalizer »…
bool EffectFromId(std::string_view id, EffectKind &out) noexcept;
[[nodiscard]] std::span<const ParamInfo> EffectParams(EffectKind kind) noexcept;
[[nodiscard]] NodeInfo EffectInfo(EffectKind kind) noexcept;
/// `samples` : sons de l'utilisateur, par emplacement (`NodeInfo::samples`) ; facultatifs.
[[nodiscard]] std::unique_ptr<Effect> MakeEffect(EffectKind kind, float sampleRate, std::span<const SamplePtr> samples = {});

// ── Registre (tout thread sauf audio) ───────────────────────────────────────
using EffectFactory = std::function<std::unique_ptr<Effect>(EffectKind kind, std::span<const ParamInfo> params, std::span<const OutputInfo> outputs, float sampleRate, std::span<const SamplePtr> samples)>;
/// Les deux réglages communs à tous les effets, à mettre en tête de `NodeInfo::params`.
[[nodiscard]] std::array<ParamInfo, Effect::kFirstOwn> CommonEffectParams(float mix = 1.f) noexcept;
/// Ajoute un type, ou change le code d'un type connu : même fiche, le rang est gardé ; fiche différente,
/// un nouveau rang remplace l'ancien (`CurrentEffect`). Fabrique vide : le type reste connu, indisponible.
EffectKind RegisterEffect(const NodeInfo &info, EffectFactory factory);
/// Rang qui remplace `kind` aujourd'hui (lui-même le plus souvent).
[[nodiscard]] EffectKind CurrentEffect(EffectKind kind) noexcept;
/// Tous les types courants, natifs d'abord.
[[nodiscard]] std::vector<EffectKind> EffectKinds();

/// Gain (dB) de l'égaliseur à `hz` pour des réglages donnés : courbe de réponse de l'interface.
[[nodiscard]] float EqualizerResponseDb(const ParamSet &params, float sampleRate, float hz) noexcept;

} // namespace audio
