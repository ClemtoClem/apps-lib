// Bibliothèque standard du script : installation des modules, chargeur de projet.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

#include "internal.hpp"

namespace stdlib {

namespace {

constexpr ModuleInfo kModules[] = {
	{"sys", "arguments, environnement, plateforme, sortie (exit), entrée standard"},
	{"time", "horloges, dates, formatage, pause"},
	{"random", "générateur reproductible : entiers, flottants, choix, mélange, gaussienne"},
	{"fs", "fichiers et dossiers : lire, écrire, lister, parcourir, copier, supprimer"},
	{"path", "chemins : joindre, découper, extension, chemin absolu"},
	{"json", "analyse et écriture JSON"},
	{"csv", "analyse et écriture CSV"},
	{"text", "chaînes : remplacer, découper, rechercher, remplir, répéter, casse"},
	{"re", "expressions régulières (ECMAScript)"},
	{"array", "tableaux numériques natifs (float64) aux opérations vectorisées"},
	{"sql", "base de données embarquée (tables, index, SQL)"},
	{"archive", "archives ZIP, 7z, TAR, GZIP… : lister, lire, extraire, créer"},
	{"pdf", "création de documents PDF : pages, texte, formes, images"},
	{"image", "images RGBA : charger, créer, pixels, PNG"},
	{"dsp", "signal audio : oscillateurs, fenêtres, FFT, filtres"},
	{"noise", "bruit simplex 2D/3D, fbm, ridged"},
	{"process", "commandes du système : exécuter, lire la sortie"},
	{"gui", "fenêtre, widgets et dessin 2D"},
	{"storage", "fichiers d'un dossier confiné : texte, JSON, liste, suppression"},
};

constexpr std::string_view kSandboxed[] = {"time", "random", "json", "csv", "text", "re", "array", "noise", "dsp"};

std::string ReadFile(const std::filesystem::path &p) {
	std::ifstream in(p, std::ios::binary);
	return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

} // namespace

void Session::Out(std::string_view s) const {
	if (options.out)
		options.out(s);
	else {
		std::fwrite(s.data(), 1, s.size(), stdout);
		std::fflush(stdout);
	}
}

void Session::Err(std::string_view s) const {
	if (options.err)
		options.err(s);
	else {
		std::fwrite(s.data(), 1, s.size(), stderr);
		std::fflush(stderr);
	}
}

std::span<const ModuleInfo> Modules() noexcept { return kModules; }

std::span<const std::string_view> SandboxedModules() noexcept { return kSandboxed; }

bool Allowed(const Options &options, std::string_view name) noexcept {
	if (name == "storage" && options.storage.empty())
		return false; // sans dossier, rien à offrir
	if (!options.modules.empty() && std::ranges::find(options.modules, name) == options.modules.end())
		return false;
	if (options.profile == Profile::Sandboxed)
		return name == "storage" || std::ranges::find(kSandboxed, name) != std::end(kSandboxed);
	return true;
}

std::shared_ptr<Session> Install(script::Interpreter &vm, Options options) {
	auto session = std::make_shared<Session>();
	session->options = std::move(options);
	if (session->options.profile == Profile::Full)
		vm.SetPrint([s = session.get()](std::string_view text) {
			s->Out(text);
			s->Out("\n");
		});
	Registrar reg(vm, *session);
	RegisterSys(reg, session);
	RegisterFiles(reg);
	RegisterData(reg);
	RegisterText(reg);
	RegisterArray(reg);
	RegisterDocuments(reg);
	RegisterMedia(reg);
	RegisterGui(reg, session);
	RegisterStorage(reg, session);
	return session;
}

bool IsExit(const script::ScriptError &error) noexcept { return error.message.find(kExitMarker) != std::string::npos; }

std::function<Result<std::string, std::string>(std::string_view)> ProjectLoader(std::vector<std::filesystem::path> roots) {
	return [roots = std::move(roots)](std::string_view name) -> Result<std::string, std::string> {
		if (name.empty() || name.find("..") != std::string_view::npos)
			return Err(std::string("nom de module invalide"));
		std::string rel(name);
		for (char &c : rel)
			if (c == '.')
				c = '/';
		std::error_code ec;
		for (const std::filesystem::path &root : roots) {
			const std::filesystem::path candidates[] = {root / (rel + ".script"), root / rel / "init.script"};
			for (const std::filesystem::path &candidate : candidates)
				if (std::filesystem::is_regular_file(candidate, ec))
					return Ok(ReadFile(candidate));
		}
		std::string searched;
		for (const std::filesystem::path &root : roots)
			searched += (searched.empty() ? "" : ", ") + root.string();
		return Err(std::format("module introuvable (cherché dans : {})", searched.empty() ? std::string("aucun dossier") : searched));
	};
}

} // namespace stdlib
