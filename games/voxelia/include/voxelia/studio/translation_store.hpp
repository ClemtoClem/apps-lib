#pragma once
/**
 * @file translation_store.hpp
 * @brief Textes d'un plugin (ou du jeu) dans toutes les langues : lecture, relevé, modification, enregistrement.
 *
 * Les clés viennent de trois sources, réunies à l'ouverture : les catalogues `i18n/<langue>.json`, les textes
 * visibles des définitions JSON (`Content::VisitTexts`) et les clés citées par le code C++. Un texte ajouté dans une
 * définition ou dans le code apparaît donc de lui-même parmi les textes à traduire.
 */
#include <filesystem>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>
#include <dataio/node.hpp>
#include <i18n/i18n.hpp>

namespace voxelia::studio {

/// Clés i18n littérales des sources C++ d'un dossier : `Msg("…")`, `Tr("…")`, `Fmt("…")`, `Has("…")`…
[[nodiscard]] std::set<std::string> CodeTextKeys(const std::filesystem::path &root);

/// Crée `<code>.json`, vide, dans chacun des dossiers `i18n/` donnés qui ne l'a pas. Rend le nombre de fichiers créés.
[[nodiscard]] Result<size_t, std::string> CreateLanguage(std::string_view code, std::string_view name, std::span<const std::filesystem::path> directories);

class TranslationStore {
public:
	struct Catalog {
		std::filesystem::path file;
		std::string code, language;
		std::map<std::string, std::string, std::less<>> texts;
		bool dirty = false;

		[[nodiscard]] std::string_view Text(std::string_view key) const {
			const auto it = texts.find(key);
			return it == texts.end() ? std::string_view() : std::string_view(it->second);
		}

	private:
		friend class TranslationStore;
		std::string source;
		dataio::NodePtr root;
	};

	/// `json` : textes visibles des définitions (clé → texte écrit dans le JSON) ; `code` : clés citées par les sources.
	/// Rend les fichiers illisibles : ils ne sont ni affichés ni réécrits.
	std::vector<std::string> Open(const std::filesystem::path &directory, std::span<const i18n::LanguageInfo> languages,
								  std::map<std::string, std::string, std::less<>> json, const std::set<std::string> &code);
	/// Écrit les catalogues modifiés, sans leurs textes vides. Rend un message d'erreur, ou rien.
	[[nodiscard]] std::string Save();

	[[nodiscard]] const std::vector<Catalog> &Catalogs() const noexcept { return m_catalogs; }
	[[nodiscard]] const Catalog *Find(std::string_view code) const;
	/// Toutes les clés, triées.
	[[nodiscard]] const std::set<std::string, std::less<>> &Keys() const noexcept { return m_keys; }
	/// Texte écrit dans le JSON de la définition ; vide : la clé vient d'ailleurs.
	[[nodiscard]] std::string_view JsonText(std::string_view key) const;
	/// Texte de référence d'une clé : `code`, sinon le JSON, sinon la première langue qui l'a.
	[[nodiscard]] std::string_view Reference(std::string_view key, std::string_view code) const;
	[[nodiscard]] size_t Missing(std::string_view code) const;
	/// Clé suivante sans texte dans cette langue, après `from` (en boucle) ; vide : tout est traduit.
	[[nodiscard]] std::string NextMissing(std::string_view code, std::string_view from) const;
	/// Les champs `{}` diffèrent de la référence : le jeu ignorerait cette traduction.
	[[nodiscard]] bool WrongFields(std::string_view key, std::string_view code, std::string_view reference) const;

	void Set(std::string_view key, std::string_view code, std::string text);
	void Add(std::string key) { m_keys.insert(std::move(key)); }
	void Erase(std::string_view key);
	[[nodiscard]] bool Dirty() const;
	void Clear();

private:
	std::vector<Catalog> m_catalogs;
	std::map<std::string, std::string, std::less<>> m_json;
	std::set<std::string, std::less<>> m_keys;
};

} // namespace voxelia::studio
