#pragma once
// Voxelia — présentation des plugins : genre, état et interrupteur, communs aux menus, au Studio et aux serveurs.
#include <functional>
#include <string>
#include <vector>

#include <ui/retained.hpp>
#include <voxel/plugins.hpp>

namespace voxelia::style {

/// « Bibliothèque », « Jeu pour serveur »…
[[nodiscard]] std::string PluginKindLabel(const voxel::PluginInfo &plugin);
/// Pourquoi le plugin est actif ou non, en une phrase. `list` : tous les plugins, états calculés.
[[nodiscard]] std::string PluginStateText(const std::vector<voxel::PluginInfo> &list, const voxel::PluginInfo &plugin);
[[nodiscard]] sdl3::Color PluginStateColor(const ui::Theme &theme, const voxel::PluginInfo &plugin);
/// Vrai si l'utilisateur peut l'allumer ou l'éteindre lui-même (pas une bibliothèque, dépendances installées…).
[[nodiscard]] bool PluginSwitchable(const voxel::PluginInfo &plugin);
/// Interrupteur ; `toggle` reçoit la valeur voulue. Absent pour une bibliothèque, chargée à la demande.
[[nodiscard]] ui::WidgetBuilder PluginSwitch(const std::vector<voxel::PluginInfo> &list, const voxel::PluginInfo &plugin, bool locked, std::string lockedHint,
											 std::function<void(bool)> toggle);

/// Plugins d'une même section d'une liste : jeux, plugins, bibliothèques.
struct PluginGroup {
	const char *title; // clé i18n
	std::vector<const voxel::PluginInfo *> plugins;
};
[[nodiscard]] std::vector<PluginGroup> GroupPlugins(const std::vector<voxel::PluginInfo> &list);

} // namespace voxelia::style
