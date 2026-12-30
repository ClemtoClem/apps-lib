#pragma once
/**
 * @file offline.hpp
 * @brief Rendu hors ligne déterministe d'un `Plan` et encodage WAV (aucun accès disque ici : les
 *        octets sont rendus à l'appelant).
 */
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include <core/result.hpp>

#include "audio/engine.hpp"

namespace audio {

struct RenderOptions {
	float sampleRate = 48000.f;		///< celui des nœuds du plan
	double startTick = 0.0;
	double tailSeconds = 6.0;		///< durée maximale de la fin (échos, réverbération) ; 0 : coupe net
	bool safetyLimiter = false;
	std::stop_token stop{};
	std::function<void(float)> progress{}; ///< 0…1, appelée depuis le thread de rendu
};

/// Reçoit des trames stéréo entrelacées ; rend faux pour abandonner (disque plein…).
using RenderSink = std::function<bool(std::span<const float>)>;

/// Joue `plan` du début à la fin, boucle ignorée, et livre les trames à `sink`. La latence du graphe
/// est retirée ; la fin s'arrête dès que le son est retombé sous −80 dB. Rend le nombre de trames.
/// Les nœuds du plan doivent être neufs et ne pas servir ailleurs au même moment.
[[nodiscard]] Result<uint64_t, std::string> RenderOffline(std::unique_ptr<Plan> plan, const RenderOptions &options, const RenderSink &sink);
/// Même rendu, en mémoire (trames entrelacées).
[[nodiscard]] Result<std::vector<float>, std::string> RenderToBuffer(std::unique_ptr<Plan> plan, const RenderOptions &options = {});

enum class SampleFormat : uint8_t { Pcm16, Pcm24, Float32 };
[[nodiscard]] constexpr size_t BytesPerSample(SampleFormat f) noexcept { return f == SampleFormat::Pcm16 ? 2 : f == SampleFormat::Pcm24 ? 3 : 4; }

/// Ajoute à `out` les échantillons en petit-boutiste. Les formats entiers saturent à ±1.
void EncodeSamples(std::span<const float> samples, SampleFormat format, std::vector<std::byte> &out);
/// En-tête RIFF/WAVE (44 octets, 58 en flottant) pour `frames` trames.
[[nodiscard]] std::vector<std::byte> WavHeader(SampleFormat format, uint16_t channels, uint32_t sampleRate, uint64_t frames);

} // namespace audio
