#pragma once
/**
 * @file runner.hpp
 * @brief Exécution d'une ligne de commande scriptx : interpréteur + bibliothèque standard.
 *
 * Les sorties passent par des fonctions (stdout/stderr par défaut) pour que les tests capturent
 * tout ; l'entrée de la console est un flux quelconque.
 */
#include <functional>
#include <istream>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <string_view>

#include <script/script.hpp>
#include <stdlib/stdlib.hpp>

#include "cli.hpp"

namespace scriptx {

/// Sorties d'une exécution (vides : stdout / stderr).
struct Io {
	std::function<void(std::string_view)> out;
	std::function<void(std::string_view)> err;
	std::istream *in = nullptr; ///< entrée de la console et de `-` (défaut : std::cin)
	bool tty = false;			///< console « humaine » : invite, bannière, couleurs
};

/// Codes de sortie.
inline constexpr int kExitOk = 0;
inline constexpr int kExitError = 1;
inline constexpr int kExitUsage = 2;

class Runner {
public:
	explicit Runner(CommandLine cl, Io io = {});
	~Runner();
	Runner(const Runner &) = delete;
	Runner &operator=(const Runner &) = delete;

	/// Exécute la commande ; rend le code de sortie du processus.
	int Run();

	/// Console interactive sur `in` (les définitions persistent d'une entrée à l'autre).
	int Repl(std::istream &in);

	/// Interpréteur de la session (créé au premier besoin).
	[[nodiscard]] script::Interpreter &Vm();

private:
	void Setup(std::filesystem::path script, std::vector<std::string> args, std::vector<std::filesystem::path> roots, bool gui);
	int Execute(std::string source, const std::string &name);
	int RunProject();
	int RunModule();
	/// Affiche l'erreur (avec la ligne fautive) ; rend le code de sortie correspondant.
	int Report(const script::ScriptError &error);
	void Out(std::string_view s) const;
	void Err(std::string_view s) const;

	CommandLine m_cl;
	Io m_io;
	std::unique_ptr<script::Interpreter> m_vm;
	std::shared_ptr<stdlib::Session> m_session;
	std::map<std::string, std::string, std::less<>> m_sources; ///< nom de fichier → source (messages d'erreur)
	std::set<std::string, std::less<>> m_builtins;			   ///< globales prédéfinies (masquées par :vars)
};

/// Vrai si `code` est incomplet (bloc, liste, appel ou chaîne non refermés) : la console attend
/// la suite sur la ligne suivante.
[[nodiscard]] bool IsIncomplete(std::string_view code);

/// Interrompt l'exécution en cours, s'il y en a une (sûr depuis un gestionnaire de signal).
void InterruptActive() noexcept;

/// Vrai pendant qu'un programme s'exécute (faux quand la console attend une entrée).
[[nodiscard]] bool IsRunning() noexcept;

} // namespace scriptx
