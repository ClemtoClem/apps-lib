#pragma once
/**
 * @file cli.hpp
 * @brief Ligne de commande de `scriptx` (interpréteur du langage script, à la manière de `python3`).
 *
 *   scriptx                          console interactive (ou programme lu sur l'entrée standard)
 *   scriptx fichier.script [args…]   exécute un fichier
 *   scriptx dossier [args…]          exécute un projet (scriptx.toml ou main.script)
 *   scriptx -c "code" [args…]        exécute une commande isolée
 *   scriptx -m module [args…]        exécute un module trouvé dans les chemins d'import
 *   scriptx - [args…]                exécute le programme lu sur l'entrée standard
 *   scriptx --new dossier            crée un projet prêt à lancer
 */
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>

namespace scriptx {

/// Ce que la commande demande.
enum class Mode : uint8_t {
	Repl,	 ///< console interactive (aucune cible)
	File,	 ///< fichier source
	Project, ///< dossier de projet
	Command, ///< code passé par `-c`
	Module,	 ///< module passé par `-m`
	Stdin,	 ///< programme lu sur l'entrée standard (`-`)
	New,	 ///< création d'un projet (`--new`)
	Modules, ///< liste des modules natifs (`--modules`)
	Version, ///< `--version`
	Help,	 ///< `--help`
};

/// Ligne de commande analysée.
struct CommandLine {
	Mode mode = Mode::Repl;
	std::string target;						   ///< fichier, dossier, code ou nom de module selon `mode`
	std::vector<std::string> args;			   ///< arguments transmis au programme (`sys.args`)
	std::vector<std::filesystem::path> paths; ///< dossiers d'import ajoutés (`-I`)
	bool gui = true;						   ///< `--no-gui` : refuse l'ouverture de fenêtres
	bool interactive = false;				   ///< `-i` : console après l'exécution
	bool checkOnly = false;					   ///< `--check` : analyse sans exécuter
	bool timing = false;					   ///< `--time` : durée d'exécution sur la sortie d'erreur
	uint64_t maxSteps = 0;					   ///< `--max-steps N` : garde-fou (0 = illimité)
};

/// Analyse les arguments (sans le nom du programme). Tout ce qui suit la cible appartient au
/// programme exécuté, options comprises (`scriptx outil.script --verbose`).
[[nodiscard]] Result<CommandLine, std::string> ParseCommandLine(std::span<const std::string_view> args);

/// Texte de `--help`.
[[nodiscard]] std::string Usage();

/// Texte de `--version`.
[[nodiscard]] std::string VersionText();

} // namespace scriptx
