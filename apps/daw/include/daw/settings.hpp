#pragma once
/// @file settings.hpp — Préférences de l'application (JSON dans le dossier de configuration).
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace daw {

struct Settings {
	std::string language;		  ///< vide : langue du système
	std::string theme = "midnight"; ///< « midnight », « light », « contrast »
	std::string outputDevice, inputDevice; ///< vides : périphériques du système
	int sampleRate = 48000;
	int bufferFrames = 256;
	bool metronome = false, safetyLimiter = true, follow = true;
	std::string keymap;			  ///< raccourcis modifiés (`ui::KeyMap::Serialize`)
	std::string folder;			  ///< dossier montré par le navigateur
	std::vector<std::string> soundFonts; ///< banques `.sf2` ajoutées par l'utilisateur
	std::vector<std::string> soundFontFolders; ///< dossiers de banques, relus au lancement
	std::set<std::string> disabledPlugins;
	bool watchPlugins = true;	  ///< recompile un plugin dès que sa source change
	std::vector<std::string> recent;

	static constexpr size_t kMaxRecent = 12;
	void AddRecent(const std::filesystem::path &path);
	/// Fichier absent ou illisible : valeurs par défaut.
	[[nodiscard]] static Settings Load(const std::filesystem::path &file);
	bool Save(const std::filesystem::path &file) const;
};

/// Dossier de configuration et dossier des préréglages de l'utilisateur.
[[nodiscard]] std::filesystem::path ConfigFile(std::string_view name);
[[nodiscard]] std::filesystem::path PresetDirectory();

} // namespace daw
