// Analyse de la ligne de commande de scriptx.
#include "scriptx/cli.hpp"

#include <charconv>
#include <format>
#include <system_error>

namespace scriptx {

namespace {

constexpr std::string_view kVersion = "0.1.0";

bool ParseCount(std::string_view text, uint64_t &out) {
	const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
	return ec == std::errc() && end == text.data() + text.size();
}

} // namespace

Result<CommandLine, std::string> ParseCommandLine(std::span<const std::string_view> args) {
	CommandLine cl;
	size_t i = 0;
	// Valeur d'une option (« -c code », « -I dossier ») : l'argument suivant.
	auto value = [&](std::string_view option) -> Result<std::string, std::string> {
		if (i + 1 >= args.size())
			return Err(std::format("l'option {} attend une valeur", option));
		return Ok(std::string(args[++i]));
	};
	// Cible trouvée : le reste des arguments appartient au programme.
	auto finish = [&](Mode mode, std::string target) -> Result<CommandLine, std::string> {
		cl.mode = mode;
		cl.target = std::move(target);
		for (size_t k = i + 1; k < args.size(); ++k)
			cl.args.emplace_back(args[k]);
		return Ok(std::move(cl));
	};

	for (; i < args.size(); ++i) {
		const std::string_view a = args[i];
		if (a == "-h" || a == "--help") {
			cl.mode = Mode::Help;
			return Ok(std::move(cl));
		}
		if (a == "-V" || a == "--version") {
			cl.mode = Mode::Version;
			return Ok(std::move(cl));
		}
		if (a == "--modules") {
			cl.mode = Mode::Modules;
			return Ok(std::move(cl));
		}
		if (a == "--no-gui")
			cl.gui = false;
		else if (a == "-i")
			cl.interactive = true;
		else if (a == "--check")
			cl.checkOnly = true;
		else if (a == "--time")
			cl.timing = true;
		else if (a == "--max-steps") {
			auto v = value(a);
			if (!v)
				return Err(v.Error());
			if (!ParseCount(v.Value(), cl.maxSteps))
				return Err(std::format("--max-steps : nombre entier attendu, reçu « {} »", v.Value()));
		} else if (a == "-I") {
			auto v = value(a);
			if (!v)
				return Err(v.Error());
			cl.paths.emplace_back(v.Value());
		} else if (a.starts_with("-I") && a.size() > 2) {
			cl.paths.emplace_back(a.substr(2));
		} else if (a == "-c" || a == "-m" || a == "--new") {
			auto v = value(a);
			if (!v)
				return Err(v.Error());
			return finish(a == "-c" ? Mode::Command : a == "-m" ? Mode::Module : Mode::New, v.Value());
		} else if (a == "-") {
			return finish(Mode::Stdin, {});
		} else if (a == "--") {
			if (i + 1 >= args.size())
				return Err(std::string("-- doit être suivi d'un fichier"));
			++i;
			std::error_code ec;
			return finish(std::filesystem::is_directory(args[i], ec) ? Mode::Project : Mode::File, std::string(args[i]));
		} else if (a.starts_with("-")) {
			return Err(std::format("option inconnue : {} (voir --help)", a));
		} else {
			std::error_code ec;
			return finish(std::filesystem::is_directory(a, ec) ? Mode::Project : Mode::File, std::string(a));
		}
	}
	return Ok(std::move(cl)); // aucune cible : console interactive
}

std::string Usage() {
	return std::format(R"(scriptx {} — interpréteur du langage script

UTILISATION
  scriptx [options]                       console interactive
  scriptx [options] fichier.script [args] exécute un fichier
  scriptx [options] dossier [args]        exécute un projet (scriptx.toml ou main.script)
  scriptx [options] -c "code" [args]      exécute une commande isolée
  scriptx [options] -m module [args]      exécute un module des chemins d'import
  scriptx [options] - [args]              exécute le programme lu sur l'entrée standard
  scriptx --new dossier                   crée un projet prêt à lancer

OPTIONS
  -i               ouvre la console après l'exécution (variables conservées)
  -I dossier       ajoute un dossier d'import (répétable)
  --check          analyse la syntaxe sans exécuter
  --no-gui         interdit l'ouverture de fenêtres (module gui)
  --time           affiche la durée d'exécution
  --max-steps N    arrête un programme qui dépasse N étapes (0 : illimité)
  --modules        liste les modules natifs importables
  -V, --version    version
  -h, --help       cette aide

Les arguments qui suivent la cible sont transmis au programme (sys.args).
Codes de sortie : 0 succès, 1 erreur du programme, 2 mauvaise utilisation,
sinon la valeur passée à sys.exit(code).
)",
					   kVersion);
}

std::string VersionText() { return std::format("scriptx {}", kVersion); }

} // namespace scriptx
