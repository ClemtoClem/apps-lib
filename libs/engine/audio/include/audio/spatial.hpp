#pragma once
/**
 * @file spatial.hpp
 * @brief Audio 3D directionnel : pose de l'auditeur, atténuation par distance, panoramique
 *        à puissance constante (ILD), retard interaural (ITD), passe-bas d'occlusion et voix
 *        radio non spatialisée à bande passante filtrée.
 *
 * `Spatializer::Evaluate` est une fonction pure (testable sans échantillons) ; `SpatialVoice`
 * porte l'état des filtres et des lignes de retard pour un émetteur continu.
 *
 *   audio::Spatializer spatial;
 *   spatial.SetListener({.position = listenerPos, .forward = lookDir});
 *   audio::SpatialSource src{.position = objectPos, .gain = 0.8f, .occlusion = 0.4f};
 *   audio::SpatialVoice voice;
 *   voice.Process(src, spatial.Listener(), 48000.f, mono, left, right);
 */
#include <array>

#include <math/math.hpp>

#include "audio/dsp.hpp"

namespace audio {

struct ListenerPose {
	math::FVector3 position{};
	math::FVector3 forward{0.f, 0.f, -1.f};
	math::FVector3 up{0.f, 1.f, 0.f};

	[[nodiscard]] math::FVector3 Right() const noexcept {
		const math::FVector3 r = forward.Normalized().Cross(up.Normalized());
		return r.LengthSq() > 1e-8f ? r.Normalized() : math::FVector3{1.f, 0.f, 0.f};
	}
	[[nodiscard]] math::FVector3 Forward() const noexcept { return forward.Normalized(); }
};

struct SpatialSource {
	math::FVector3 position{};
	/// Gain linéaire global (volume de la source).
	float gain = 1.f;
	/// Distance de référence (m) : pleine intensité en deçà.
	float referenceDistance = 1.f;
	/// Rayon d'action (m) : silence au-delà.
	float maxDistance = 45.f;
	/// Atténuation en 1 / (1 + rolloff · (d − ref)) au-delà de la distance de référence.
	float rolloff = 1.f;
	/// Occlusion 0 (dégagé) … 1 (mur plein) : réduit le gain et la fréquence de coupure.
	float occlusion = 0.f;
	/// Coupure passe-bas propre à la source (Hz), avant occlusion.
	float lowPassHz = 20000.f;
	/// Envoi vers la réverbération (0 … 1), utilisé par le mixeur.
	float reverbSend = 0.f;
	/// Voix radio : centrée, filtrée (300 Hz – 3 kHz), non atténuée par la distance.
	bool radio = false;
	/// Décalage de hauteur appliqué par le lecteur (documentaire ici, 1 = normal).
	float pitch = 1.f;
};

/// Résultat du calcul spatial pour une source.
struct SpatialParams {
	float gainLeft = 0.f, gainRight = 0.f; ///< gains à puissance constante (distance, occlusion, ILD)
	float delayLeftSamples = 0.f, delayRightSamples = 0.f;
	float cutoffHz = 20000.f; ///< fréquence du passe-bas d'occlusion
	float distance = 0.f;
	float pan = 0.f; ///< −1 (gauche) … +1 (droite)
	float azimuth = 0.f; ///< radians dans le plan horizontal de l'auditeur (0 devant)
	float attenuation = 0.f;
	float occlusion = 0.f;
	bool audible = false;
};

class Spatializer {
public:
	explicit Spatializer(float sampleRate = 48000.f) : m_sampleRate(sampleRate) {}

	void SetListener(const ListenerPose &pose) noexcept { m_listener = pose; }
	[[nodiscard]] const ListenerPose &Listener() const noexcept { return m_listener; }
	void SetSampleRate(float sampleRate) noexcept { m_sampleRate = sampleRate > 1000.f ? sampleRate : 48000.f; }
	[[nodiscard]] float SampleRate() const noexcept { return m_sampleRate; }
	void SetReferenceDistance(float m) noexcept { m_referenceDistance = m > 0.01f ? m : 0.01f; }
	void SetMaxDistance(float m) noexcept { m_maxDistance = m > 0.1f ? m : 0.1f; }

	/// Paramètres de spatialisation (pur, sans état).
	[[nodiscard]] SpatialParams Evaluate(const SpatialSource &source) const noexcept;

private:
	ListenerPose m_listener;
	float m_sampleRate = 48000.f;
	float m_referenceDistance = 1.f;
	float m_maxDistance = 45.f;
};

/// Voix spatiale avec état : filtre passe-bas par oreille et lignes de retard ITD.
class SpatialVoice {
public:
	explicit SpatialVoice(float sampleRate = 48000.f);

	/// Traite `in` (mono) et ajoute (ou écrit) le résultat dans `outL` / `outR` (même taille).
	void Process(const SpatialSource &source, const ListenerPose &listener, float sampleRate, std::span<const float> in, std::span<float> outL,
				 std::span<float> outR, bool add = true) noexcept;

	void Reset() noexcept;

private:
	static constexpr size_t kMaxDelay = 512;
	DelayLine m_delayL{kMaxDelay};
	DelayLine m_delayR{kMaxDelay};
	BiQuad m_lowL, m_lowR;
	BiQuad m_bandL, m_bandR;
	bool m_radio = false, m_started = false;
	SpatialParams m_last; ///< réglages du bloc précédent, que le suivant rejoint en douceur
	Spatializer m_spatial;
};

} // namespace audio
