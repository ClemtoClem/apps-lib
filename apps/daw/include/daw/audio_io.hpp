#pragma once
/**
 * @file audio_io.hpp
 * @brief Ponts entre `engine.audio` et le matériel ou le disque : sortie par rappel SDL, prise de
 *        son, décodage de fichiers, export WAV / PCM / pistes séparées.
 */
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include <audio/offline.hpp>
#include <core/result.hpp>
#include <sdl3/input/audio.hpp>

#include "daw/project.hpp"

namespace daw {

/// Sortie temps réel. SDL appelle `Engine::Render` depuis son thread. Sans périphérique, `Drive` fait
/// avancer le moteur en silence : le transport et les vumètres restent utilisables.
class AudioOutput {
public:
	AudioOutput() = default;
	~AudioOutput() { Close(); }
	AudioOutput(const AudioOutput &) = delete;
	AudioOutput &operator=(const AudioOutput &) = delete;

	/// `device` : nom du périphérique, vide pour celui du système ; un nom disparu retombe sur le système.
	/// `engine` doit vivre jusqu'à `Close`.
	[[nodiscard]] Result<bool, std::string> Open(audio::Engine &engine, const std::string &device, int bufferFrames);
	void Close();
	[[nodiscard]] bool Active() const noexcept { return bool(m_stream); }
	/// À chaque image, si `Active()` est faux.
	void Drive(audio::Engine &engine, float dt);

	/// Taille du bloc réellement demandé par le périphérique (trames).
	[[nodiscard]] int BlockFrames() const noexcept { return m_context.block.load(std::memory_order_relaxed); }
	/// Appels trop espacés pour que le son soit continu (estimation : SDL ne signale pas les manques).
	[[nodiscard]] uint32_t Xruns() const noexcept { return m_context.late.load(std::memory_order_relaxed); }

private:
	struct Context {
		audio::Engine *engine = nullptr;
		std::array<float, 512> buffer{};
		std::chrono::steady_clock::time_point last{};
		double covered = 0.0; ///< secondes de son fournies par l'appel précédent
		std::atomic<int> block{0};
		std::atomic<uint32_t> late{0};
	};
	static void Fill(void *user, SDL_AudioStream *stream, int needed, int total);
	Context m_context;
	sdl3::AudioStream m_stream;
	double m_silent = 0.0;
};

/// Prise de son stéréo.
class AudioInput {
public:
	[[nodiscard]] Result<bool, std::string> Start(float sampleRate, const std::string &device = {});
	/// À chaque image : vide la file du périphérique. Rend la crête reçue depuis le dernier appel.
	float Poll();
	[[nodiscard]] audio::SampleBuffer Stop();
	[[nodiscard]] bool Active() const noexcept { return bool(m_stream); }
	[[nodiscard]] double Seconds() const noexcept { return m_rate > 0.f ? double(m_data.size() / 2) / double(m_rate) : 0.0; }

private:
	sdl3::AudioStream m_stream;
	std::vector<float> m_data;
	float m_rate = 48000.f;
};

/// Décode un fichier (WAV, OGG, MP3, FLAC… selon SDL3_mixer). `sdl3::MixerContext` doit exister. Tout thread.
[[nodiscard]] Result<Sample, std::string> LoadSample(const std::filesystem::path &path);
/// Extensions reconnues par le navigateur et le glisser-déposer.
[[nodiscard]] bool IsAudioFile(const std::filesystem::path &path);

struct ExportOptions {
	std::filesystem::path path; ///< fichier ; en pistes séparées, base des noms (`base - piste.wav`)
	audio::SampleFormat format = audio::SampleFormat::Pcm24;
	int sampleRate = 48000;
	bool stems = false;
	bool raw = false;		///< PCM sans en-tête
	bool loopOnly = false;	///< zone de boucle seulement
	bool safetyLimiter = false;
	double tailSeconds = 6.0;
	double gainDb = 0.0;	///< gain appliqué au mixage rendu (avant encodage), en dB
};
struct ExportReport {
	std::vector<std::filesystem::path> files;
	double seconds = 0.0;
	float peak = 0.f; ///< crête linéaire de tous les fichiers ; > 1 : écrêtage en format entier
};
/// Rend le projet hors ligne. Déterministe : mêmes octets pour le même projet. Tout thread.
/// Un export interrompu ou en erreur ne laisse aucun fichier partiel.
[[nodiscard]] Result<ExportReport, std::string> ExportProject(const Project &project, const ExportOptions &options, std::stop_token stop = {}, std::atomic<float> *progress = nullptr);

} // namespace daw
