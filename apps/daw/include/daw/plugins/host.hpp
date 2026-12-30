#pragma once
/**
 * @file host.hpp
 * @brief Hôte des plugins audio : découverte des dossiers, compilation par cpp-maker, chargement des
 *        bibliothèques, inscription de leurs effets et instruments au registre de `engine.audio`, et
 *        rechargement quand leurs sources changent.
 *
 * Un plugin est un dossier `<racine>/<id>/` : `plugin.json` (présentation), `plugin.toml` (cible
 * cpp-maker), `src/`, et au besoin les dossiers `i18n` et `presets`. Ses types portent l'identifiant
 * `<plugin>:<type>`. Tout s'exécute sur le thread de l'interface, sauf cpp-maker (autre processus) et
 * le traitement du son. Ouvrir un projet ne charge jamais de code : seuls comptent les plugins installés.
 */
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>
#include <sdl3/io/command_runner.hpp>

#include "daw/plugins/sdk.hpp"
#include "daw/project.hpp"

namespace daw {

struct Plugin {
	enum class Status : uint8_t {
		Disabled, ///< coupé par l'utilisateur
		Missing,  ///< bibliothèque absente ou plus vieille que ses sources
		Building,
		Loaded,
		Failed, ///< voir `error`
	};
	std::string id; ///< nom du dossier et de la cible cpp-maker
	std::filesystem::path directory, library;
	std::string name, description; ///< clés de traduction, ou textes
	std::string author, version;
	bool enabled = true;
	Status status = Status::Missing;
	std::string error;				 ///< texte traduit de l'échec
	std::vector<std::string> types;	 ///< `<plugin>:<type>` inscrits
	std::filesystem::file_time_type loaded{}; ///< date de la bibliothèque en service
	std::shared_ptr<std::atomic<uint32_t>> faults = std::make_shared<std::atomic<uint32_t>>(0); ///< blocs non finis remplacés par du silence
};
[[nodiscard]] std::string_view PluginStatusId(Plugin::Status status) noexcept;

/// Dossier des plugins livrés avec l'application (à côté de `i18n/`).
[[nodiscard]] std::filesystem::path PluginDirectory();

class PluginHost {
public:
	/// `root` : dossier des plugins ; les bibliothèques vont dans `<root>_bin`.
	explicit PluginHost(std::filesystem::path root);
	PluginHost(const PluginHost &) = delete;
	PluginHost &operator=(const PluginHost &) = delete;

	/// Relit les dossiers (plugin ajouté, retiré, renommé). `disabled` : identifiants coupés.
	void Scan(const std::set<std::string> &disabled = {});
	/// Charge tout ce qui est compilé et à jour. Rend le nombre de bibliothèques (re)chargées.
	size_t LoadReady();
	/// Coupe ou rétablit un plugin : ses types restent connus des projets, sans produire de son.
	void SetEnabled(std::string_view id, bool enabled);
	/// Force le rechargement d'une bibliothèque compilée.
	bool Reload(std::string_view id);

	/// Compile des plugins en arrière-plan (vide : tous ceux qui ne sont pas à jour). `test` : les essaie
	/// ensuite dans un autre processus. Faux si une compilation est en cours ou s'il n'y a rien à faire.
	bool Build(std::vector<std::string> ids, bool test = false);
	void CancelBuild() { m_runner.Cancel(); }
	[[nodiscard]] bool Building() const noexcept { return m_runner.Running(); }
	/// La dernière compilation (et l'essai demandé) a réussi.
	[[nodiscard]] bool Succeeded() const noexcept { return m_runner.Succeeded(); }

	/// À chaque image : suit la compilation, et surveille les sources une fois par seconde (`watch` :
	/// recompile dès qu'elles changent). Vrai si des types ont changé : projets et catalogues à reprendre.
	bool Update(double seconds, bool watch);

	[[nodiscard]] const std::vector<Plugin> &Plugins() const noexcept { return m_plugins; }
	[[nodiscard]] const Plugin *Find(std::string_view id) const noexcept;
	[[nodiscard]] const std::filesystem::path &Root() const noexcept { return m_root; }
	/// Vrai si cpp-maker et le projet source sont là : une application installée n'a que les bibliothèques.
	[[nodiscard]] bool CanBuild() const noexcept { return !m_project.empty(); }
	/// Augmente quand la liste, un état ou un type change.
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }
	[[nodiscard]] sdl3::CommandRunner &Log() noexcept { return m_runner; }
	/// Dossiers `i18n` et `presets` des plugins actifs.
	[[nodiscard]] std::vector<std::filesystem::path> Catalogs() const;
	[[nodiscard]] std::vector<std::filesystem::path> Presets() const;

	/// Crée un plugin compilable à partir d'un modèle (effet ou instrument). `id` : minuscules, chiffres
	/// et « _ ». Rend une erreur traduite si le nom est pris ou invalide.
	[[nodiscard]] Result<std::string, std::string> Create(std::string_view id, bool instrument);

private:
	[[nodiscard]] Plugin *Edit(std::string_view id) noexcept;
	[[nodiscard]] bool UpToDate(const Plugin &plugin) const;
	bool Load(Plugin &plugin);
	void Withdraw(Plugin &plugin, std::span<const std::string> kept);
	void Finish();

	std::filesystem::path m_root, m_project;
	std::vector<Plugin> m_plugins;
	sdl3::CommandRunner m_runner;
	std::vector<std::string> m_building;
	std::set<std::string> m_attempted; ///< sources dont la compilation a échoué : attendent une nouvelle modification
	std::filesystem::file_time_type m_started{};
	double m_nextScan = 0.0, m_clock = 0.0;
	uint64_t m_revision = 1;
};

/// Essaie des plugins (vide : tous) sans fenêtre : réglages au défaut et à leurs bornes, silence, bruit,
/// impulsion, notes ; sortie finie et bornée, même résultat à chaque passage. Bilan sur la sortie
/// standard ; rend le code de sortie du programme. Lancé dans un processus à part, qu'un plugin fautif
/// peut faire tomber sans emporter l'application.
[[nodiscard]] int TestPlugins(const std::filesystem::path &root, const std::vector<std::string> &ids);

// ── Textes ──────────────────────────────────────────────────────────────────

/// Nom d'un type (« equalizer », « modulation:flanger »), d'une famille, d'un réglage, d'un groupe, d'un
/// choix ou d'une mesure du type `kind`. Le catalogue du plugin passe avant celui de l'application ; un
/// identifiant terminé par `_<n>` sans traduction propre prend celle de sa racine, suivie du numéro.
[[nodiscard]] std::string EffectText(std::string_view kind);
[[nodiscard]] std::string InstrumentText(std::string_view kind);
[[nodiscard]] std::string CategoryText(std::string_view kind, std::string_view category);
[[nodiscard]] std::string ParamText(std::string_view kind, std::string_view param);
[[nodiscard]] std::string GroupText(std::string_view kind, std::string_view group);
[[nodiscard]] std::string ChoiceText(std::string_view kind, std::string_view choice);
[[nodiscard]] std::string OutputText(std::string_view kind, std::string_view output);
/// Nom de l'emplacement de son `slot` (à partir de 0) : `plugin.<plugin>.slot.<type>_<n>`, sinon « Son n ».
[[nodiscard]] std::string SlotText(std::string_view kind, size_t slot, size_t count);

} // namespace daw
