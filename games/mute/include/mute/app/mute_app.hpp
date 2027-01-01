#pragma once
/// @file mute_app.hpp
/// @brief Application graphique MUTE : menus, lobby, HUD, monde 3D et boucle de jeu.
#include <memory>
#include <string>

#include <app/app.hpp>

#include "mute/core/world.hpp"

namespace mute {

struct LaunchOptions {
	enum class Start : uint8_t { Menu, Solo, Host, Connect } start = Start::Menu;
	std::string connectAddress = "127.0.0.1";
	uint16_t connectPort = 0; ///< 0 : celui des réglages
	std::string nickname;	  ///< vide : celui des réglages
	std::string language;	  ///< vide : celle des réglages
	MissionSetup mission;
	bool remote = false;	  ///< accepte les requêtes JSON (`apps/pilot`) ; la souris n'est alors jamais capturée
	std::string remoteFolder; ///< vide : dossier habituel
	bool missionChosen = false; ///< lieu, difficulté ou graine imposés en ligne de commande
	std::string loadPath; ///< sauvegarde à reprendre au démarrage (`--load`)
};

class MuteApp final : public app::Application {
public:
	explicit MuteApp(LaunchOptions options = {});
	~MuteApp() override;

protected:
	bool OnInit() override;
	void OnUpdate(double frameSeconds) override;
	void OnBeforeEvents() override;
	void OnFrameDrawn() override;
	void OnOffscreen() override;
	void OnRender(const sdl3::FRect &area, double alpha) override;
	void OnShutdown() override;
	bool OnCloseRequested() override;

private:
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

} // namespace mute
