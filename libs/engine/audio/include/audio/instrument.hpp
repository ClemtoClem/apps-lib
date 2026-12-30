#pragma once
/**
 * @file instrument.hpp
 * @brief Instruments natifs jouables par le séquenceur : synthétiseur polyphonique soustractif,
 *        batterie synthétique, basse / lead monophonique, échantillonneur et lecteur de SoundFont.
 *
 * Un instrument reçoit des évènements de note datés à la trame près et remplit un bloc stéréo.
 * Après `Prepare`, `Process` n'alloue rien et ne prend aucun verrou ; les réglages se changent
 * à tout moment par `Params()` depuis un autre thread.
 */
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "audio/node.hpp"
#include "audio/parameter.hpp"
#include "audio/sample.hpp"

namespace audio {

/// Rang d'un type dans le registre : les types natifs, puis ceux de `RegisterInstrument`.
enum class InstrumentKind : uint16_t { PolySynth, DrumKit, MonoSynth, Sampler, SoundFont };
inline constexpr size_t kInstrumentKinds = 5; ///< types natifs

struct NoteEvent {
	enum class Type : uint8_t { On, Off, AllOff };
	Type type = Type::On;
	uint8_t key = 60;	 ///< numéro MIDI (60 : do central, 261,63 Hz)
	uint32_t frame = 0;	 ///< position dans le bloc
	uint32_t id = 0;	 ///< `Off` vise la note lancée avec ce même identifiant
	float velocity = 1.f; ///< 0…1
	float pan = 0.f;	 ///< −1…1
};

/// Fréquence d'une touche MIDI (la 69 = 440 Hz).
[[nodiscard]] float KeyFrequency(float key) noexcept;

class Instrument {
public:
	virtual ~Instrument() = default;
	Instrument(const Instrument &) = delete;
	Instrument &operator=(const Instrument &) = delete;

	[[nodiscard]] InstrumentKind Kind() const noexcept { return m_kind; }
	/// Partagé : l'automation et l'interface gardent les réglages vivants.
	[[nodiscard]] ParamSet &Params() noexcept { return *m_params; }
	[[nodiscard]] const std::shared_ptr<ParamSet> &SharedParams() const noexcept { return m_params; }

	/// Mesures publiées par l'instrument, lisibles de tout thread.
	[[nodiscard]] const std::shared_ptr<OutputSet> &Outputs() const noexcept { return m_outputs; }

	/// Remplace le contenu de `left` / `right` (`frames` échantillons). `events` : triés par trame ;
	/// `transport` : tempo et position au début du bloc.
	void Process(std::span<const NoteEvent> events, float *left, float *right, size_t frames, const Transport &transport = {}) noexcept;
	/// Coupe toutes les voix immédiatement.
	virtual void Reset() noexcept = 0;
	[[nodiscard]] virtual size_t ActiveVoices() const noexcept = 0;

protected:
	Instrument(InstrumentKind kind, std::span<const ParamInfo> infos, float sampleRate, std::span<const OutputInfo> outputs = {})
		: m_rate(sampleRate), m_kind(kind), m_params(std::make_shared<ParamSet>(infos)), m_outputs(std::make_shared<OutputSet>(outputs)) {}
	/// Début de bloc : relit les réglages.
	virtual void Update(const Transport &transport) noexcept = 0;
	virtual void Handle(const NoteEvent &event) noexcept = 0;
	/// Ajoute `frames` échantillons.
	virtual void Render(float *left, float *right, size_t frames) noexcept = 0;

	float m_rate;

private:
	InstrumentKind m_kind;
	std::shared_ptr<ParamSet> m_params;
	std::shared_ptr<OutputSet> m_outputs;
};

[[nodiscard]] std::string_view InstrumentId(InstrumentKind kind) noexcept; ///< « poly_synth »…
/// Rend faux (et laisse `out`) si `id` est inconnu.
bool InstrumentFromId(std::string_view id, InstrumentKind &out) noexcept;
[[nodiscard]] std::span<const ParamInfo> InstrumentParams(InstrumentKind kind) noexcept;
[[nodiscard]] NodeInfo InstrumentInfo(InstrumentKind kind) noexcept;
/// `samples` : son de l'échantillonneur, couche ajoutée aux percussions… ; facultatifs.
[[nodiscard]] std::unique_ptr<Instrument> MakeInstrument(InstrumentKind kind, float sampleRate, std::span<const SamplePtr> samples = {});
[[nodiscard]] inline std::unique_ptr<Instrument> MakeInstrument(InstrumentKind kind, float sampleRate, const SamplePtr &sample) {
	return MakeInstrument(kind, sampleRate, std::span(&sample, 1));
}

// ── Registre (tout thread sauf audio) : mêmes règles que `RegisterEffect` ───
using InstrumentFactory =
	std::function<std::unique_ptr<Instrument>(InstrumentKind kind, std::span<const ParamInfo> params, std::span<const OutputInfo> outputs, float sampleRate, std::span<const SamplePtr> samples)>;
InstrumentKind RegisterInstrument(const NodeInfo &info, InstrumentFactory factory);
[[nodiscard]] InstrumentKind CurrentInstrument(InstrumentKind kind) noexcept;
[[nodiscard]] std::vector<InstrumentKind> InstrumentKinds();

} // namespace audio
