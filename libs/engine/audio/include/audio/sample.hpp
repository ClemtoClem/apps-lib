#pragma once
/**
 * @file sample.hpp
 * @brief Échantillons sonores en mémoire et leur lecture : interpolation cubique, vitesse et
 *        hauteur, boucle, sens inverse, fondus anti-clic. Le décodage des fichiers est l'affaire de
 *        l'appelant (`sdl3::AudioDecoder`) ; la lecture n'alloue rien.
 */
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace audio {

struct SoundProgram; // soundfont.hpp

/// Son stéréo décodé, immuable une fois partagé avec le moteur (`SamplePtr`).
struct SampleBuffer {
	float sampleRate = 48000.f;
	std::vector<float> left, right;
	/// Programme d'une banque SoundFont, à la place d'une forme d'onde (`left` et `right` sont alors vides).
	std::shared_ptr<const SoundProgram> program{};

	/// Depuis des trames entrelacées ; mono dupliqué, canaux au-delà de deux ignorés.
	[[nodiscard]] static SampleBuffer FromInterleaved(std::span<const float> data, size_t channels, float sampleRate);

	[[nodiscard]] size_t Frames() const noexcept { return left.size(); }
	[[nodiscard]] double Seconds() const noexcept { return sampleRate > 0.f ? double(left.size()) / double(sampleRate) : 0.0; }
	/// Valeur à la position fractionnaire `position` (interpolation de Hermite) ; silence au-dehors.
	void Read(double position, float &outLeft, float &outRight) const noexcept;
};
using SamplePtr = std::shared_ptr<const SampleBuffer>;

/// Rapport de vitesse d'un décalage en demi-tons.
[[nodiscard]] float PitchRatio(float semitones) noexcept;

/// Réduction pour l'affichage : minimum et maximum de chaque tranche (canaux réunis).
struct WaveformPeaks {
	size_t framesPerPeak = 256;
	std::vector<float> low, high;
	[[nodiscard]] static WaveformPeaks Build(const SampleBuffer &sample, size_t framesPerPeak = 256);
};

/// Lecture d'un extrait `[start, end)` d'un échantillon, à vitesse quelconque.
struct SamplePlayback {
	const SampleBuffer *sample = nullptr;
	double start = 0.0, end = 0.0; ///< trames de l'échantillon
	double speed = 1.0;			   ///< trames lues par trame produite (> 0)
	bool loop = false, reverse = false;
	double fadeIn = 0.0, fadeOut = 0.0; ///< trames produites (au moins 1 ms à la lecture d'une région)

	/// Ajoute à `left` / `right` la trame produite `index` (0 : début de l'extrait). `total` : longueur
	/// voulue en trames produites (fondu de sortie) ; 0 : longueur naturelle. Faux après la fin.
	bool Mix(double index, double total, float gain, float &left, float &right) const noexcept;
	/// Longueur naturelle en trames produites (une boucle entière).
	[[nodiscard]] double Length() const noexcept { return speed > 0.0 ? (end - start) / speed : 0.0; }
};

} // namespace audio
