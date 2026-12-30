#pragma once
/**
 * @file service.hpp
 * @brief Tout ce qu'il faut à une application graphique pour être pilotée par des requêtes JSON :
 *        ses méthodes (`Api`), l'interface (`UiDriver`) et la socket locale (`Server`).
 *
 * @code{.cpp}
 * bool OnInit() override {
 *     m_service = std::make_unique<remote::AppService>(*this, "notes", "A note-taking application.");
 *     m_service->Driver().AddLayer("main", [this] { return m_ui.get(); });
 *     m_service->Methods().Change("document.save", "Saves the note.", {}, [this](const remote::Args &) -> remote::Reply { … });
 *     if (m_options.remote)
 *         (void)m_service->Start();      // fermé tant que l'utilisateur ne l'a pas demandé
 *     return true;
 * }
 * void OnBeforeEvents() override { m_service->BeforeEvents(); }
 * void OnFrameDrawn() override { m_service->FrameDrawn(); }
 * @endcode
 */
#include <functional>
#include <string>

#include <remote/server.hpp>

#include "driver.hpp"

namespace remote {

class AppService {
public:
	AppService(app::Application &app, std::string application, std::string summary);
	AppService(const AppService &) = delete;
	AppService &operator=(const AppService &) = delete;

	[[nodiscard]] Api &Methods() noexcept { return m_api; }
	[[nodiscard]] UiDriver &Driver() noexcept { return m_driver; }

	/// Ouvre la socket ; rend son chemin ou la raison de l'échec.
	Result<std::filesystem::path, std::string> Start(const std::filesystem::path &directory = SocketDirectory()) { return m_server.Start(directory); }
	void Stop() { m_server.Stop(); }
	[[nodiscard]] bool Running() const noexcept { return m_server.Listening(); }
	[[nodiscard]] const std::filesystem::path &Path() const noexcept { return m_server.Path(); }
	[[nodiscard]] size_t Clients() const noexcept { return m_server.ClientCount(); }

	void BeforeEvents();
	void FrameDrawn() { m_driver.FrameDrawn(); }

private:
	Api m_api;
	UiDriver m_driver;
	Server m_server;
};

} // namespace remote
