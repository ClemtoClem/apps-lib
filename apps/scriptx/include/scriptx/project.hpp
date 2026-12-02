#pragma once
/**
 * @file project.hpp
 * @brief Projets scriptx : un dossier, un point d'entrée et des dossiers d'import.
 *
 * Le manifeste `scriptx.toml` est facultatif :
 *
 *   [project]
 *   name = "meteo"
 *   version = "0.1.0"
 *   description = "Relevés météo"
 *   entry = "src/main.script"      # défaut : main.script, sinon src/main.script
 *   paths = ["src", "lib"]         # dossiers d'import (défaut : la racine et le dossier de l'entrée)
 *   args = ["--ville", "Lyon"]     # arguments par défaut (remplacés par ceux de la ligne de commande)
 *   gui = true                     # false : refuse l'ouverture de fenêtres
 */
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>

namespace scriptx {

inline constexpr std::string_view kManifest = "scriptx.toml";

struct Project {
	std::filesystem::path root;				  ///< dossier du projet (absolu)
	std::string name;						  ///< nom (défaut : nom du dossier)
	std::string version;
	std::string description;
	std::filesystem::path entry;			  ///< fichier principal (absolu)
	std::vector<std::filesystem::path> paths; ///< dossiers d'import, dans l'ordre de recherche (absolus)
	std::vector<std::string> args;			  ///< arguments par défaut
	bool gui = true;
};

/// Charge le projet du dossier `dir` (manifeste facultatif) ; échoue sans point d'entrée.
[[nodiscard]] Result<Project, std::string> LoadProject(const std::filesystem::path &dir);

/// Crée un projet minimal dans `dir` (qui doit être absent ou vide) : manifeste, point d'entrée,
/// module d'exemple et README. Rend la liste des fichiers créés.
[[nodiscard]] Result<std::vector<std::filesystem::path>, std::string> CreateProject(const std::filesystem::path &dir);

} // namespace scriptx
