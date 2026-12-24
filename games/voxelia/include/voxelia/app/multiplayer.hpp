#pragma once
// Écrans du jeu en réseau : choix du serveur, connexion, pause d'une partie en ligne.
#include <memory>
#include <string>
#include <vector>

#include <ui/builder.hpp>

#include "voxelia/net/client.hpp"

namespace voxelia {

class App;

/// État de l'écran « Multijoueur ».
struct MultiplayerState {
	std::vector<net::SavedServer> saved;
	std::unique_ptr<net::LanSearch> lan;
	uint64_t lanRevision = 0;
	bool loaded = false;
	std::string address, name, accountPassword, rolePassword; // formulaire
	int role = int(Role::Survival);
	std::string problem; // pourquoi on ne peut pas se connecter
};

[[nodiscard]] ui::WidgetBuilder BuildMultiplayerModal(App &app);
[[nodiscard]] ui::WidgetBuilder BuildConnectingModal(App &app);
/// Pause d'une partie en ligne : le monde appartient au serveur, rien à enregistrer ici.
[[nodiscard]] ui::WidgetBuilder BuildRemotePauseModal(App &app);
/// À chaque image : recherche sur le réseau local, textes de connexion.
void UpdateMultiplayer(App &app, double now);

} // namespace voxelia
