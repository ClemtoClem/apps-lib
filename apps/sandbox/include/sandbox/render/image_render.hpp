#pragma once
/**
 * @file image_render.hpp
 * @brief Image finale de la scène : prise de vue commune aux deux moteurs, lancer de rayons en
 *        tâche de fond, réduction d'une image suréchantillonnée, export glTF.
 *
 * Le moteur temps réel passe par `Viewport::RenderImage` (il lui faut le GPU et le fil principal) ;
 * tout ce qui est ici fonctionne sans fenêtre.
 */
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

#include <core/core.hpp>
#include <pathtrace/pathtrace.hpp>
#include <sdl3/render/scene3d.hpp>

#include "sandbox/document/document.hpp"

namespace sandbox {

/// Image RGBA 8 bits, depuis le haut.
struct Picture {
	int width = 0, height = 0;
	std::vector<uint8_t> rgba;

	[[nodiscard]] bool Empty() const noexcept { return rgba.empty(); }
};

/// Réduit une image `factor` fois plus grande : moyenne en lumière linéaire (bords justes).
[[nodiscard]] Picture Downsample(const Picture &source, int factor);
/// Écrit l'image ; l'extension choisit le format (.png, .jpg, .webp). NONE : succès.
[[nodiscard]] Option<String> SavePicture(const Picture &picture, const std::filesystem::path &file);

/// Scène du document pour le lancer de rayons : géométrie visible, matériaux et leurs images,
/// ciel, soleil et lampes. `warnings` reçoit les images illisibles.
[[nodiscard]] pathtrace::Scene TraceScene(const Document &doc, const std::filesystem::path &folder, std::vector<String> *warnings = nullptr);
[[nodiscard]] pathtrace::Camera TraceCamera(const sdl3::Camera3D &camera);

/// Rendu par lancer de rayons, sur ses propres threads. L'image s'affine à chaque passe et reste
/// exploitable à tout moment ; le document peut être modifié pendant ce temps (la scène est copiée
/// par `Start`).
class ImageTracer {
public:
	~ImageTracer();
	/// Lance un rendu ; celui en cours est abandonné. `threads` : 0 pour tous les cœurs sauf deux.
	void Start(const Document &doc, const std::filesystem::path &folder, const sdl3::Camera3D &camera, const RenderSettings &settings, unsigned threads = 0);
	/// Arrête le calcul ; l'image obtenue est conservée.
	void Stop();
	[[nodiscard]] bool Running() const noexcept { return m_running.load(std::memory_order_acquire); }
	/// Passes terminées et demandées.
	[[nodiscard]] int Samples() const noexcept { return m_samples.load(std::memory_order_acquire); }
	[[nodiscard]] int Target() const noexcept { return m_target; }
	[[nodiscard]] double Seconds() const noexcept { return m_seconds.load(std::memory_order_relaxed); }
	/// Dernière image publiée. Faux, `out` inchangée, si elle a déjà été rendue (`version`).
	bool Latest(Picture &out, uint64_t &version) const;
	/// Images de matériaux illisibles du dernier rendu.
	[[nodiscard]] const std::vector<String> &Warnings() const noexcept { return m_warnings; }

private:
	std::jthread m_thread;
	std::atomic<bool> m_cancel{false}, m_running{false};
	std::atomic<int> m_samples{0};
	std::atomic<double> m_seconds{0.0};
	int m_target = 0;
	std::vector<String> m_warnings;
	mutable std::mutex m_mutex; ///< protège l'image publiée
	Picture m_picture;
	uint64_t m_version = 0;
};

/// Exporte la scène visible en glTF 2.0 (`.gltf`, `.bin` et images à côté) : un nœud par groupe,
/// matériaux physiques. NONE : succès.
[[nodiscard]] Option<String> ExportGltf(const Document &doc, const std::filesystem::path &file, const std::filesystem::path &folder);

} // namespace sandbox
