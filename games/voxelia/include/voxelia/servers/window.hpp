#pragma once
// Fenêtre « Serveurs » : gère les serveurs locaux dans une fenêtre à part, à côté du jeu et
// du Studio. On y crée, démarre, arrête et configure des serveurs Voxelia, on lit leur
// console et on gère leurs joueurs, commandes, réglages, plugins et sauvegardes.
#include <memory>
#include <string>

#include <sdl3/sdl3.hpp>

namespace voxelia {

class App;

/// Fenêtre de gestion des serveurs locaux (troisième fenêtre, après le jeu et le Studio).
class ServersWindow {
public:
	explicit ServersWindow(App &app);
	~ServersWindow();
	bool Open();
	void Close();
	[[nodiscard]] bool IsOpen() const noexcept { return m_window != nullptr; }
	[[nodiscard]] sdl3::WindowID WindowId() const noexcept;
	void Frame(float dt);
	void Raise();
	/// Capture de la fenêtre dans `path` après `delayFrames` images (tests automatisés).
	void RequestScreenshot(std::string path, int delayFrames = 1);

private:
	struct Impl;
	App &m_app;
	std::unique_ptr<Impl> m_impl;
	sdl3::Window *m_window = nullptr; // non possédée (appartient à Impl)
	bool m_closeRequested = false;	  // fermeture demandée (détectée via EventsManager)
	size_t m_closeBindingId = 0;
};

} // namespace voxelia
