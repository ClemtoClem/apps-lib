#pragma once
/**
 * @file stdlib.hpp
 * @brief Bibliothèque standard du langage script : modules natifs importables.
 *
 * `Install` enregistre dans un interpréteur les modules de la bibliothèque (C++), que les
 * scripts importent comme des modules de script :
 *
 *   const fs = import "fs"
 *   const json = import "json"
 *   let config = json.parse(fs.read("config.json"))
 *
 * | Module    | Contenu                                                                     |
 * |-----------|-----------------------------------------------------------------------------|
 * | `sys`     | arguments, environnement, plateforme, sortie (`exit`), entrée standard      |
 * | `time`    | horloges, dates, formatage, pause                                           |
 * | `random`  | générateur reproductible : entiers, flottants, choix, mélange, gaussienne   |
 * | `fs`      | fichiers et dossiers : lire, écrire, lister, parcourir, copier, supprimer   |
 * | `path`    | chemins : joindre, découper, extension, chemin absolu                       |
 * | `json`    | analyse et écriture JSON (`foundation.dataio`)                              |
 * | `csv`     | analyse et écriture CSV                                                     |
 * | `text`    | chaînes : remplacer, découper, rechercher, remplir, répéter, casse          |
 * | `re`      | expressions régulières (ECMAScript)                                         |
 * | `array`   | tableaux numériques natifs (float64) aux opérations vectorisées             |
 * | `sql`     | base de données embarquée (`foundation.sql`)                                |
 * | `archive` | archives ZIP, 7z, TAR, GZIP… (`foundation.archive`)                         |
 * | `pdf`     | création de documents PDF (`foundation.pdf`)                                |
 * | `image`   | images RGBA : charger, créer, pixels, PNG (`platform.sdl3`)                 |
 * | `dsp`     | signal audio : oscillateurs, fenêtres, FFT, filtres (`engine.audio`)        |
 * | `noise`   | bruit simplex 2D/3D, fbm, ridged (`foundation.math`)                        |
 * | `process` | commandes du système : exécuter, lire la sortie                             |
 * | `gui`     | fenêtre, interface (widgets) et dessin 2D (`graphics.app`, `graphics.ui`)   |
 * | `storage` | fichiers d'un seul dossier (`Options::storage`) : données persistantes      |
 *
 * Les modules qui ouvrent une fenêtre ne sont utilisables que si `Options::gui` est vrai.
 *
 * ## Profils
 *
 * `Profile::Full` (défaut) : tous les modules, pour les programmes de confiance (`scriptx`).
 * `Profile::Sandboxed` : code tiers (plugins d'un jeu, scripts d'un projet ouvert) — seulement les
 * modules sans accès au système (`SandboxedModules()` : calcul, texte, données, bruit, signal),
 * plus `storage` si un dossier est donné ; `time.sleep` est refusé (il figerait l'hôte) et
 * `print` n'est pas redirigé (l'hôte garde le sien).
 */
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>
#include <script/script.hpp>

namespace stdlib {

/// Étendue des modules offerts à une session.
enum class Profile : uint8_t {
	Full,	   ///< tous les modules (programmes de confiance)
	Sandboxed, ///< modules sans accès au système (code tiers)
};

/// Réglages d'une session (un interpréteur muni de la bibliothèque).
struct Options {
	std::vector<std::string> args;			   ///< `sys.args` (sans le nom du programme)
	std::filesystem::path script;			   ///< script principal (`sys.script`), vide en mode commande
	bool gui = true;						   ///< autorise le module `gui` (fenêtres)
	std::function<void(std::string_view)> out; ///< sortie standard (défaut : stdout)
	std::function<void(std::string_view)> err; ///< sortie d'erreur (défaut : stderr)
	Profile profile = Profile::Full;
	std::vector<std::string> modules;		   ///< liste blanche explicite (vide : celle du profil)
	std::filesystem::path storage;			   ///< dossier du module `storage` (vide : module absent)
	uint64_t storageQuota = 64ull << 20;	   ///< taille totale permise dans `storage` (octets)
};

/// État partagé par les modules d'une session.
struct Session {
	Options options;
	std::optional<int> exitCode; ///< `sys.exit(code)` demandé (l'exécution s'arrête)
	void Out(std::string_view s) const;
	void Err(std::string_view s) const;
};

/// Description d'un module de la bibliothèque (aide, complétion).
struct ModuleInfo {
	std::string_view name;
	std::string_view summary;
};

/// Modules de la bibliothèque, dans l'ordre de la documentation.
[[nodiscard]] std::span<const ModuleInfo> Modules() noexcept;

/// Modules du profil confiné : aucun accès aux fichiers, processus, fenêtres ni à l'environnement.
[[nodiscard]] std::span<const std::string_view> SandboxedModules() noexcept;

/// Vrai si `options` autorise le module `name` (profil, liste blanche, dossier de `storage`).
[[nodiscard]] bool Allowed(const Options &options, std::string_view name) noexcept;

/// Enregistre tous les modules dans `vm` et redirige `print` vers `options.out` ; rend la
/// session (à garder tant que l'interpréteur sert).
std::shared_ptr<Session> Install(script::Interpreter &vm, Options options = {});

/// Vrai si l'erreur provient de `sys.exit` (fin demandée, pas une erreur du programme).
[[nodiscard]] bool IsExit(const script::ScriptError &error) noexcept;

/// Chargeur des modules de script d'un projet : `import "outils"` cherche `outils.script`, puis
/// `outils/init.script`, dans chaque dossier de `roots` (dans l'ordre). Les points d'un nom
/// (« net.http ») désignent des sous-dossiers.
[[nodiscard]] std::function<Result<std::string, std::string>(std::string_view)> ProjectLoader(std::vector<std::filesystem::path> roots);

} // namespace stdlib
