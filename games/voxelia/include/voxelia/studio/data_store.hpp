#pragma once
/**
 * @file data_store.hpp
 * @brief Données des plugins ouvertes dans le Studio : schémas, inventaire relevé en arrière-plan, documents
 *        avec annulation, noms proposés par genre de champ, défauts relevés. Aucune interface ici.
 */
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <jobs/jobs.hpp>

#include "voxelia/studio/definitions.hpp"

namespace voxelia::studio {

class Workbench;

/// Définition ouverte.
struct DataDocument {
	Definition definition;
	dataio::NodePtr value;
	std::map<std::string, std::string, std::less<>> texts; // textes saisis (clé i18n → texte), écrits dans le catalogue à l'enregistrement
	std::string language;								   // langue de ces textes
	struct State {
		dataio::NodePtr value;
		std::map<std::string, std::string, std::less<>> texts;
	};
	std::vector<State> undo, redo;
	std::vector<SchemaIssue> issues;
	bool dirty = false;
	uint64_t version = 1; // change à chaque modification
	std::string lastEdit; // les retouches d'un même champ font une seule étape
	uint64_t lastTime = 0;
};

class DataStore {
public:
	explicit DataStore(Workbench &bench) : m_bench(bench) {}

	/// À chaque image : relevé en arrière-plan quand les fichiers ou la liste des plugins changent.
	void Update();
	void Refresh() noexcept { m_stale = true; }
	/// Fichiers modifiés : les documents intacts sont relus.
	void FilesChanged();

	[[nodiscard]] bool Ready() const noexcept { return m_scan.Get() != nullptr; }
	[[nodiscard]] const SchemaRegistry &Schemas() const noexcept;
	[[nodiscard]] const std::vector<Definition> &Definitions() const noexcept;
	[[nodiscard]] const Definition *Find(std::string_view key) const noexcept;
	[[nodiscard]] uint64_t Version() const noexcept { return m_version; }

	// ── Documents ──
	/// Ouvre une définition par sa clé (« block vanilla:stone ») ; attend la fin du relevé s'il est en cours.
	void Open(std::string_view key, std::string_view path = {});
	[[nodiscard]] DataDocument *Current() noexcept { return m_current; }
	[[nodiscard]] const DataDocument *Current() const noexcept { return m_current; }
	/// Champ à montrer après une ouverture (une fois).
	[[nodiscard]] std::string TakeFocus() { return std::exchange(m_focus, {}); }
	[[nodiscard]] std::vector<std::string> Unsaved() const;
	/// Modifie le document ; `field` regroupe les retouches d'un même champ.
	void Edit(DataDocument &doc, std::string_view field, const std::function<void(const dataio::NodePtr &)> &change);
	/// Texte montré pour un champ visible : la saisie en cours, sinon la traduction de la clé écrite dans le JSON.
	[[nodiscard]] static std::string Text(const DataDocument &doc, const dataio::NodePtr &value);
	/// Change le texte d'un champ visible : le JSON garde (ou reçoit) sa clé, le texte ira au catalogue de la langue en cours.
	void SetText(DataDocument &doc, std::string_view path, std::string text);
	void Undo(DataDocument &doc);
	void Redo(DataDocument &doc);
	bool Save(DataDocument &doc);
	void SaveAll();
	void Revert(DataDocument &doc);

	// ── Fichiers ──
	bool Create(std::string_view kind, std::string_view plugin, std::string_view id, const dataio::NodePtr &value = nullptr);
	void Remove(const std::string &key);

	/// Valeurs proposées pour un champ (identifiants, textures, sons, fichiers, fonctions).
	[[nodiscard]] std::shared_ptr<const std::vector<std::string>> Options(const FieldSchema &field, std::string_view plugin);
	/// La valeur désigne-t-elle quelque chose de connu ? Vrai si le champ n'a pas de liste.
	[[nodiscard]] bool Known(const FieldSchema &field, std::string_view plugin, std::string_view value);
	/// Ligne où une fonction C++ est déclarée.
	[[nodiscard]] std::optional<std::pair<std::filesystem::path, int>> FindFunction(std::string_view name) const;

private:
	struct Scan {
		SchemaRegistry schemas;
		std::vector<Definition> definitions;
		std::map<std::string, std::vector<std::string>> files; // plugin → ressources, chemins relatifs
		std::vector<std::pair<std::string, std::pair<std::filesystem::path, int>>> functions;
		std::vector<std::pair<std::string, SchemaIssue>> issues; // clé de la définition, défaut
		std::vector<std::filesystem::path> issueFiles;
	};
	[[nodiscard]] static std::shared_ptr<const Scan> Read(const PluginFolders &plugins, const std::filesystem::path &schemas, const std::stop_token &stop);
	[[nodiscard]] PluginFolders Folders() const;
	void Changed(DataDocument &doc);
	/// Les textes saisis rejoignent `i18n/<langue>.json` du plugin.
	bool WriteTexts(const DataDocument &doc);
	/// La clé appartient au catalogue du plugin (et non au jeu ou à un autre plugin, où elle ne se change pas d'ici).
	[[nodiscard]] bool OwnsKey(const DataDocument &doc, std::string_view key) const;

	Workbench &m_bench;
	jobs::AsyncValue<std::shared_ptr<const Scan>> m_scan;
	bool m_stale = true;
	uint64_t m_version = 0, m_stamp = 0;
	std::map<std::string, std::unique_ptr<DataDocument>, std::less<>> m_documents;
	DataDocument *m_current = nullptr;
	std::string m_pending, m_pendingPath, m_focus;
	struct Choices {
		std::shared_ptr<const std::vector<std::string>> list;
		std::set<std::string, std::less<>> known;
	};
	std::map<std::string, Choices> m_choices;
	uint64_t m_choicesVersion = 0, m_contentRevision = 0;
};

} // namespace voxelia::studio
