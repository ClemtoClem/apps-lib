#pragma once
/**
 * @file capture.hpp
 * @brief Capture microphone : tampon sans verrou producteur (thread audio) → consommateur
 *        (boucle de jeu), normalisation mono, gain, noise gate à hystérésis et limiteur doux.
 *
 * Le format normalisé en sortie est **mono `float` à 48 kHz** (les blocs du périphérique
 * peuvent arriver dans n'importe quel format/entrelacement ; `PushInterleaved` fait le
 * downmix et les conversions sont faites par `sdl3::AudioStream` côté plateforme).
 *
 *   audio::CaptureProcessor capture;
 *   capture.Configure({.gain = 1.5f, .gateThresholdDb = -42.f});
 *   // thread audio (callback SDL) :
 *   capture.PushInterleaved(interleavedSamples, channels);
 *   // thread jeu, chaque image :
 *   std::array<float, 960> mono;
 *   const size_t got = capture.Pop(mono);
 *   const audio::CaptureFrame frame = capture.ProcessMono(std::span(mono).first(got));
 *   if (frame.voiceActive) … // envoyer la voix sur le réseau
 *
 * Toutes les métriques (`Metrics`) sont atomiques et lisibles depuis n'importe quel thread.
 */
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace audio {

/// Format et réglages de la capture. Le sample rate est documentaire : le processeur traite
/// des échantillons déjà à cette fréquence (48 000 Hz par défaut, mono).
struct CaptureConfig {
	int sampleRate = 48000;
	/// Gain linéaire appliqué avant le gate (1 = neutre).
	float gain = 1.f;
	/// Seuil d'ouverture du gate en dBFS (−90 … 0). En dessous, la voie est coupée.
	float gateThresholdDb = -50.f;
	/// Hystérésis de fermeture : le gate se ferme sous `seuil − hystérésis`.
	float gateHysteresisDb = 4.f;
	/// Lissage d'ouverture / fermeture du gate (secondes).
	float gateAttackSeconds = 0.004f;
	float gateReleaseSeconds = 0.090f;
	/// Écrêtage doux de sécurité (0.98 = −0.2 dBFS ≈ 0).
	float limiterThreshold = 0.98f;
	/// Filtre passe-haut léger contre le souffle et les bruits de manipulation (Hz, 0 = aucun).
	float highPassHz = 70.f;
};

/// Mesures d'un bloc traité.
struct CaptureFrame {
	float rmsDb = -120.f;	  ///< RMS du bloc après gain, avant gate (dBFS)
	float peakDb = -120.f;	  ///< crête après gain (dBFS)
	float outputDb = -120.f;  ///< RMS du bloc effectivement émis (dBFS)
	float gateGain = 1.f;	  ///< 0 … 1 : ouverture courante du gate
	bool voiceActive = false; ///< le gate est ouvert et le bloc dépasse le seuil
	size_t samples = 0;		  ///< nombre d'échantillons traités
};

/// État lisible sans verrou.
struct CaptureMetrics {
	float rmsDb = -120.f;
	float peakDb = -120.f;
	float outputDb = -120.f;
	float gateGain = 0.f;
	uint64_t processedSamples = 0;
	uint64_t droppedSamples = 0; ///< échantillons perdus parce que la file était pleine
	bool gateOpen = false;
	bool clip = false;
};

class CaptureProcessor {
public:
	/// Capacité de la file sans verrou : puissance de deux ≥ 1024 (1 s à 48 kHz par défaut).
	explicit CaptureProcessor(CaptureConfig config = {}, size_t ringCapacity = 32768);

	/// Change les réglages (thread principal, hors traitement audio simultané).
	void Configure(const CaptureConfig &config) noexcept;
	[[nodiscard]] const CaptureConfig &Config() const noexcept { return m_config; }

	/// Thread audio : downmix `interleaved` (n'importe quel nombre de canaux ≥ 1) en mono et
	/// pousse dans la file sans verrou. Les échantillons en trop sont abandonnés et comptés.
	void PushInterleaved(std::span<const float> interleaved, int channels) noexcept;
	/// Variante mono directe.
	void PushMono(std::span<const float> monos) noexcept;

	/// Thread jeu : retire jusqu'à `out.size()` échantillons mono bruts de la file.
	[[nodiscard]] size_t Pop(std::span<float> out) noexcept;
	/// Nombre d'échantillons disponibles dans la file.
	[[nodiscard]] size_t Available() const noexcept;

	/// Traite un bloc mono en place (gain, passe-haut, gate, limiteur) et met à jour les mesures.
	CaptureFrame ProcessMono(std::span<float> io) noexcept;
	/// Raccourci Pop + ProcessMono dans `out` (retourne le bloc traité dans `out.first(n)`).
	size_t Read(std::span<float> out, CaptureFrame *frame = nullptr) noexcept;

	[[nodiscard]] CaptureMetrics Metrics() const noexcept;
	/// Remet l'état du gate, des filtres et les compteurs à zéro (la file est vidée).
	void Reset() noexcept;

private:
	void ResetDsp() noexcept;

	CaptureConfig m_config;
	std::vector<float> m_ring;
	size_t m_mask = 0;
	alignas(64) std::atomic<size_t> m_head{0};
	alignas(64) std::atomic<size_t> m_tail{0};
	alignas(64) std::atomic<uint64_t> m_dropped{0};

	// État DSP réservé au thread consommateur.
	float m_gateGain = 0.f;
	bool m_gateOpen = false;
	float m_env = 0.f;
	float m_hpPrevIn = 0.f, m_hpPrevOut = 0.f;
	float m_hpCoeff = 0.f;
	std::atomic<uint64_t> m_processed{0};

	std::atomic<float> m_rmsDb{-120.f};
	std::atomic<float> m_peakDb{-120.f};
	std::atomic<float> m_outputDb{-120.f};
	std::atomic<float> m_outGate{0.f};
	std::atomic<bool> m_clip{false};
	std::atomic<bool> m_gateOpenFlag{false};
};

/// Calcule le gain du noise gate à partir du niveau RMS d'un bloc (dBFS), avec hystérésis.
/// Exposé pour les tests de calibration.
[[nodiscard]] bool GateShouldOpen(float blockRmsDb, float thresholdDb, bool wasOpen, float hysteresisDb) noexcept;

} // namespace audio
