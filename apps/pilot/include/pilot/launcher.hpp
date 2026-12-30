#pragma once
/**
 * @file launcher.hpp
 * @brief Lancement d'une application pilotable, détachée du service : elle lui survit.
 */
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>
#include <remote/server.hpp>

namespace pilot {

/// Application du dépôt qui comprend `--remote`.
struct AppInfo {
	std::string_view name;	  ///< nom de l'exécutable
	std::string_view summary; ///< pour le modèle : en anglais
};
inline constexpr AppInfo kApps[] = {
	{"daw", "Music studio: compose with tracks, notes, beats, synthesizers and effects, mix, export WAV"},
	{"sandbox", "3D modeler and small game editor: build scenes from solids, materials, lights and scripts, export OBJ/STL/PLY"},
	{"mute", "Cooperative horror/extraction game: read the state of a game, walk the robot, reach any menu, set up a scene to look at"},
	{"rea", "Reverse-engineering workbench: inspect any compiled program (ELF, PE/.NET, Mach-O, WebAssembly, Java/DEX/APK, bytecode, console ROM, archives), list functions/entities/strings/imports, explain hardening and entropy, decompile x86-64 to C, scan YARA, export reports and drive Ghidra/JADX/apktool/Frida/ADB"},
};

/// Environnement sans les chemins d'un paquet snap, `NOM=valeur` : lancée depuis le terminal d'un éditeur installé
/// en snap, une application chargerait sinon les bibliothèques de ce paquet et s'arrêterait aussitôt.
[[nodiscard]] std::vector<std::string> CleanEnvironment(const std::vector<std::string> &variables);

struct LaunchRequest {
	std::string app;					///< l'un de `kApps`
	std::vector<std::string> arguments; ///< options en plus de `--remote`
	std::filesystem::path binaries;		///< dossier des exécutables
	std::filesystem::path sockets;		///< dossier des sockets
	std::chrono::milliseconds timeout = std::chrono::seconds(60);
};

/// Lance l'application et attend qu'elle écoute. Son texte de sortie va dans `<sockets>/<app>.log`.
[[nodiscard]] Result<remote::Instance, remote::Error> Launch(const LaunchRequest &request);

/// Dossier de l'exécutable en cours, où sont aussi les applications.
[[nodiscard]] std::filesystem::path BinaryDirectory(std::string_view argv0);

} // namespace pilot
