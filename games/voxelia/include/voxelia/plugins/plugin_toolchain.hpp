#pragma once
/**
 * @file plugin_toolchain.hpp
 * @brief Compilation des plugins (fiches `plugin.toml`) par cpp-maker, au lancement et depuis le Studio.
 */
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <core/core.hpp>
#include <sdl3/io/process.hpp>

namespace voxelia {

/// Cible cpp-maker d'un plugin.
struct PluginTarget {
	std::string name;					///< nom de la cible : celui du dossier
	std::filesystem::path directory;	///< dossier du plugin
	std::filesystem::path projectRoot; ///< dossier de project.toml
	std::filesystem::path library;		///< bibliothèque produite (`<out>/<nom>.so`)
};

struct PluginBuildResult {
	bool ok = false;
	std::filesystem::path library;
	std::string log; ///< sortie de cpp-maker ; vide si rien n'était à compiler
};

[[nodiscard]] Result<PluginTarget, std::string> FindPluginTarget(const std::filesystem::path &pluginDir);
/// Fiche `plugin.toml` d'un plugin neuf : SDK du jeu, bibliothèque dans `plugins_bin` à côté du dossier des plugins.
[[nodiscard]] std::string PluginToml(const std::filesystem::path &pluginDir);
/// Vrai si la bibliothèque est plus récente que les sources du plugin et les en-têtes du SDK.
[[nodiscard]] bool PluginUpToDate(const PluginTarget &target);
/// Compile le plugin si ses sources ont changé.
[[nodiscard]] PluginBuildResult BuildPluginLibrary(const std::filesystem::path &pluginDir);

/// Projet cpp-maker qui contient `from` ; vide s'il n'y en a pas.
[[nodiscard]] std::filesystem::path FindProjectRoot(const std::filesystem::path &from);
/// Programme cpp-maker : variable CPP_MAKER, sinon celui du PATH.
[[nodiscard]] std::filesystem::path FindCppMaker();
/// Commande `cpp-maker <args>` dans le projet, prête pour sdl3::Process.
[[nodiscard]] sdl3::ProcessOptions CppMakerCommand(const std::filesystem::path &projectRoot, const std::vector<std::string> &args);

/// Exécute des commandes en arrière-plan, l'une après l'autre, jusqu'à la première qui échoue. Leur sortie
/// arrive ligne par ligne (terminal du Studio, recompilation à chaud).
class CommandRunner {
public:
	struct Command {
		std::string title; ///< ligne affichée avant la sortie (« $ cpp-maker build core »)
		sdl3::ProcessOptions options;
	};

	CommandRunner() = default;
	~CommandRunner() { Cancel(); }
	CommandRunner(const CommandRunner &) = delete;
	CommandRunner &operator=(const CommandRunner &) = delete;

	/// Lance `commands` ; faux si une exécution est déjà en cours.
	bool Start(std::vector<Command> commands);
	/// Arrête l'exécution en cours et attend sa fin.
	void Cancel();
	[[nodiscard]] bool Running() const noexcept { return m_running; }
	/// Reprend la sortie reçue ; vrai une fois, quand l'exécution vient de finir. À appeler à chaque image.
	bool Poll();
	/// Toutes les commandes de la dernière exécution ont réussi.
	[[nodiscard]] bool Succeeded() const noexcept { return m_succeeded; }

	[[nodiscard]] const std::vector<std::string> &Lines() const noexcept { return m_lines; }
	/// Change à chaque ligne reçue ou effacée.
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }
	/// Sortie de la dernière exécution seulement.
	[[nodiscard]] std::string LastOutput() const;
	void Print(std::string line);
	void Clear();

private:
	void Run(std::stop_token stop, const std::vector<Command> &commands);

	std::jthread m_thread;
	std::mutex m_mutex;
	std::vector<std::string> m_received; // protégé par m_mutex
	bool m_finished = false, m_result = false; // protégés par m_mutex
	bool m_running = false, m_succeeded = false;
	std::vector<std::string> m_lines;
	size_t m_lastStart = 0; // première ligne de la dernière exécution
	uint64_t m_revision = 0;
};

/// Commandes qui compilent des plugins ; `test` : puis les essaient dans un monde jetable (`voxelia --test-plugins`,
/// un autre processus : un plugin qui plante n'emporte pas le jeu). Vide : aucun n'a de code à compiler.
[[nodiscard]] std::vector<CommandRunner::Command> PluginBuildCommands(const std::vector<std::filesystem::path> &pluginDirs, bool test);

/// Essaie des plugins (avec leurs dépendances) dans un monde jetable, sans fenêtre, et écrit le bilan sur la
/// sortie standard. `steps` : commandes lancées ensuite (« /elevator build »), et « wait N » (N secondes de jeu). Rend le code de sortie du programme : 0 si aucune erreur n'est signalée.
[[nodiscard]] int TestPlugins(const std::filesystem::path &pluginsDir, const std::vector<std::string> &ids, std::string_view language, std::span<const std::string> steps = {});

} // namespace voxelia
