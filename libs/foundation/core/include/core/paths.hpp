#pragma once
/**
 * @file paths.hpp
 * @brief Dossier des données utilisateur (sauvegardes, mondes, captures) selon le système.
 *
 * | Système  | Dossier d'une application                                              |
 * |----------|------------------------------------------------------------------------|
 * | Linux    | `$XDG_DATA_HOME/apps-lib/<app>`, sinon `~/.local/share/apps-lib/<app>` |
 * | Windows  | `%APPDATA%\apps-lib\<app>`                                             |
 * | Android  | `<stockage interne de l'application>/apps-lib/<app>`                   |
 * | macOS    | `~/Library/Application Support/apps-lib/<app>`                         |
 *
 * Aucune application n'écrit dans le dossier courant. Si le dossier personnel est inconnu,
 * le dossier temporaire du système sert de dernier recours.
 */
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace core {

enum class Platform { Linux, Windows, Android, Apple };

/// Système pour lequel le programme est compilé.
[[nodiscard]] constexpr Platform CurrentPlatform() noexcept {
#if defined(_WIN32)
	return Platform::Windows;
#elif defined(__ANDROID__)
	return Platform::Android;
#elif defined(__APPLE__)
	return Platform::Apple;
#else
	return Platform::Linux;
#endif
}

/// Variable d'environnement, ou texte vide.
using EnvLookup = std::function<std::string(const char *name)>;

/// Dossier `apps-lib` d'un système donné ; vide si l'environnement ne permet pas de le situer.
/// `package` : nom du paquet Android (« org.exemple.jeu »).
[[nodiscard]] std::filesystem::path UserDataRoot(Platform platform, const EnvLookup &env, std::string_view package = {});

/// Dossier `apps-lib` du système courant (jamais vide, pas créé).
[[nodiscard]] std::filesystem::path UserDataRoot();

/// Dossier de données de l'application `app` (pas créé).
[[nodiscard]] std::filesystem::path AppDataDir(std::string_view app);

} // namespace core
