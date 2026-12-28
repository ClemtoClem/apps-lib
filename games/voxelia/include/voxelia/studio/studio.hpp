#pragma once
// Voxelia — Voxelia Studio : IDE des plugins dans une seconde fenêtre.
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include <sdl3/sdl3.hpp>

#include "voxelia/content/hotreload.hpp"

namespace voxelia {

class App;

// ── Voxelia Studio : IDE dans une seconde fenêtre ─────────────────────────
class Studio {
public:
	explicit Studio(App &app);
	~Studio();
	bool Open();
	void Close();
	[[nodiscard]] bool IsOpen() const noexcept { return m_window != nullptr; }
	[[nodiscard]] sdl3::WindowID WindowId() const noexcept;
	void Frame(float dt);
	void Raise();
	/// Enregistre la prochaine image du Studio en PNG.
	/// Capture la fenêtre du Studio dans `path` après `delayFrames` images (panneaux remplis).
	void RequestScreenshot(std::string path, int delayFrames = 1);
	/// Glisser simulé dans la fenêtre du Studio (tests automatisés) : de (x0, y0) à (x1, y1).
	void SimulateDrag(float x0, float y0, float x1, float y1, int delayFrames, uint16_t mods = 0, std::string typed = {}); ///< touches maintenues, texte tapé après
	/// Ouvre un fichier dans un onglet (à la prochaine image).
	void QueueOpen(fs::path path);
	/// Des fichiers des plugins ont été rechargés à chaud (caches, catalogue, documents ouverts).
	void FilesChanged(const FileChanges &changes);
	/// Une compilation de plugins vient de finir : erreurs reportées dans les documents ouverts.
	void BuildFinished();
	/// Active l'onglet `id` du dock, quelle que soit sa région (« 3d » : vue 3D plein écran).
	void ActivateTab(std::string_view id);
	/// Active (ou coupe) l'édition des blocs dans la vue 3D (pinceau).
	void SetWorldEdit(bool on = true);
	/// Avant de détruire la partie : annule les chargements de panneaux et attend leur
	/// thread (il lit la base du monde).
	void ReleaseGame();

private:
	struct Impl;
	App &m_app;
	std::unique_ptr<Impl> m_impl;
	sdl3::Window *m_window = nullptr; // non possédée (appartient à Impl)
	bool m_closeRequested = false;	  // fermeture demandée (détectée via EventsManager)
	size_t m_closeBindingId = 0;	  // liaison EventsManager de fermeture de fenêtre
};

} // namespace voxelia
