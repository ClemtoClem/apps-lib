#pragma once
/**
 * @file i18n.hpp
 * @brief Internationalisation : traducteur clé → texte, catalogues JSON par langue et
 *        découverte automatique du dossier `i18n/` ou `lang/` d'une application.
 *
 * Un catalogue de langue est un fichier JSON par langue (`fr.json`, `en.json`, `ja.json`…) :
 * @code{.json}
 * {
 *   "locale": "en",
 *   "language": "English",
 *   "strings": {
 *     "worldsettings.daylen": "Day length",
 *     "sandbox.faces": "{} faces"
 *   }
 * }
 * @endcode
 * Le dossier est trouvé automatiquement dans l'arborescence de l'application (`i18n/` ou
 * `lang/`), à partir du dossier courant, du dossier de l'exécutable et de leurs parents.
 * Les langues disponibles sont découvertes à partir des fichiers `<code>.json` du dossier.
 *
 * Le code applicatif utilise les clés (`i18n::Tr("worldsettings.daylen")` ou `ui::Tr(...)`) ;
 * la langue des sources (`fr.json`) est chargée comme les autres et sert de repli.
 */
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <core/result.hpp>

namespace i18n {

/// Traducteur de chaînes (table clé → traduction), avec repli sur la clé.
class Translator {
public:
	/// Ajoute (ou remplace) une traduction.
	void Add(std::string key, std::string translation) {
		m_table[std::move(key)] = std::move(translation);
		++m_version;
	}

	/// Traduction de `key`, ou `key` elle-même si absente.
	[[nodiscard]] std::string_view Tr(std::string_view key) const {
		const std::string *found = Find(key);
		return found ? std::string_view(*found) : key;
	}
	/// Traduction de `key`, ou nullptr si absente.
	[[nodiscard]] const std::string *Find(std::string_view key) const {
		const auto it = m_table.find(std::string(key));
		return it == m_table.end() ? nullptr : &it->second;
	}

	[[nodiscard]] bool Contains(std::string_view key) const { return Find(key) != nullptr; }
	[[nodiscard]] size_t Size() const noexcept { return m_table.size(); }
	void Clear() noexcept {
		m_table.clear();
		m_locale.clear();
		m_language.clear();
		++m_version;
	}

	/// Remplace la table par le contenu d'un document JSON : objet `strings` (sinon l'objet
	/// racine entier, hors clés de métadonnées `locale`/`language`), `locale` et `language`
	/// facultatifs. Rend le nombre de chaînes chargées ; la table est inchangée en cas d'erreur.
	Result<size_t, std::string> LoadJson(std::string_view json);
	/// Comme LoadJson, depuis un fichier.
	Result<size_t, std::string> LoadFile(const std::filesystem::path &path);
	/// Superpose le contenu d'un document JSON à la table existante (les clés absentes du
	/// document conservent leur valeur) : utilisé pour le repli sur la langue des sources.
	Result<size_t, std::string> MergeJson(std::string_view json);
	/// Comme MergeJson, depuis un fichier.
	Result<size_t, std::string> MergeFile(const std::filesystem::path &path);

	/// Renseigne le code et le nom de la langue chargée (utilisé par `LoadLanguage`).
	void SetLocale(std::string locale, std::string language = {});

	/// Code de la langue chargée (« fr », « en »…), vide si inconnu.
	[[nodiscard]] const std::string &Locale() const noexcept { return m_locale; }
	/// Nom de la langue, dans cette langue (« Français », « English »…).
	[[nodiscard]] const std::string &Language() const noexcept { return m_language; }
	/// Augmente à chaque modification : l'interface sait quand réappliquer les textes.
	[[nodiscard]] uint64_t Version() const noexcept { return m_version; }
	/// Table clé → texte (lecture seule), pour l'audit et les tests de complétude.
	[[nodiscard]] const std::unordered_map<std::string, std::string> &Table() const noexcept { return m_table; }

private:
	std::unordered_map<std::string, std::string> m_table;
	std::string m_locale, m_language;
	uint64_t m_version = 1;
};

/// Traducteur global (partagé par les applications).
[[nodiscard]] Translator &I18n() noexcept;

/// Traduction globale de `key` (repli sur la clé).
[[nodiscard]] std::string_view Tr(std::string_view key);

// ── Langues et catalogues ─────────────────────────────────────────────────────

struct LanguageInfo {
	std::string code; ///< code ISO 639-1 / BCP 47 : « fr », « en », « zh »…
	std::string name; ///< nom dans la langue elle-même (« Français », « English »…)
};

/// Nom natif usuel d'un code de langue (repli si le fichier JSON ne fournit pas `language`).
[[nodiscard]] std::string LanguageName(std::string_view code);

/// Langues préférées du système, dans l'ordre (variables `LANGUAGE`, `LC_ALL`, `LC_MESSAGES`,
/// `LANG` ; codes normalisés « fr », « en-US »…). Utiliser `ui::SystemLanguages()` sous SDL3
/// pour la source native du système.
[[nodiscard]] std::vector<std::string> SystemLanguages();

/// Langue de `available` la plus proche des langues `preferred` (le pays éventuel est ignoré) ;
/// `fallback` si aucune ne correspond.
[[nodiscard]] std::string_view PickLanguage(std::span<const std::string> preferred, std::span<const LanguageInfo> available,
											std::string_view fallback = "en") noexcept;
/// Indice de `code` dans `available` (0, la langue des sources par convention, si inconnu).
[[nodiscard]] size_t LanguageIndex(std::span<const LanguageInfo> available, std::string_view code) noexcept;

/// Répertoire de ressources de l'exécutable courant (vide si indéterminable).
[[nodiscard]] std::filesystem::path ExecutableDirectory();

/// Cherche automatiquement le répertoire de traductions (`i18n/` ou `lang/`) d'une application.
/// Ordre de recherche : dossiers `searchRoots`, dossier courant et ses parents, dossier de
/// l'exécutable et ses parents. Pour chaque racine, examine `i18n/`/`lang/` directement,
/// `<racine>/<appName>/`, `<racine>/{apps,games,examples}/<appName>/` puis une recherche
/// bornée dans l'arborescence si nécessaire. Rend un chemin vide si aucun dossier n'est trouvé.
[[nodiscard]] std::filesystem::path FindDirectory(std::string_view appName = {},
												  std::span<const std::filesystem::path> searchRoots = {});

/// Liste les fichiers `<code>.json` d'un répertoire de traductions (ordre alphabétique).
[[nodiscard]] std::vector<std::filesystem::path> LanguageFiles(const std::filesystem::path &directory);
/// Découvre les langues disponibles dans `directory` à partir des fichiers `<code>.json` et
/// de leur champ `language`. La langue source est placée en tête, les autres par code.
[[nodiscard]] std::vector<LanguageInfo> DiscoverLanguages(const std::filesystem::path &directory,
														  std::string_view source = "fr");

/// Charge la langue `code` dans le traducteur global : lit `directory/<code>.json` et, si
/// `source` est non vide et différent de `code`, superpose `directory/<source>.json` comme
/// repli. Si `code == source` et que le fichier source n'existe pas, vide la table (ancien
/// comportement « langue des sources »). Faux si le fichier demandé manque ou est invalide
/// (la langue précédente reste chargée).
bool LoadLanguage(std::string_view code, const std::filesystem::path &directory, std::string_view source = "fr");
/// Langue chargée dans le traducteur global (`source` si aucune langue chargée).
[[nodiscard]] std::string_view CurrentLanguage(std::string_view source = "fr") noexcept;

// ── Configuration automatique d'une application ───────────────────────────────

struct SetupOptions {
	std::string appName;                    ///< nom du dossier de l'application (« sandbox », « voxelia »…)
	std::string source = "fr";              ///< langue des sources (souvent `fr`)
	std::string fallback = "en";            ///< langue choisie si aucune langue préférée n'est disponible
	std::string language;                   ///< langue explicite (`--lang=…`) ; vide : préférences système
	std::vector<std::string> preferred;     ///< langues préférées (sinon `SystemLanguages()`)
	std::filesystem::path directory;        ///< répertoire explicite ; vide : découverte automatique
	std::vector<std::filesystem::path> searchRoots; ///< racines supplémentaires pour la découverte
};

struct SetupResult {
	bool ok = false;                        ///< vrai si un catalogue a été trouvé et chargé
	std::filesystem::path directory;        ///< dossier `i18n/` ou `lang/` retenu
	std::string language;                   ///< langue effectivement chargée
	std::vector<LanguageInfo> languages;    ///< langues découvertes dans le dossier
};

/// Découvre le dossier de traductions, les langues disponibles et charge la langue demandée
/// (ou la mieux adaptée aux préférences / au repli). Met à jour `LanguageDirectory()`,
/// `Languages()` et `CurrentLanguage()`. En cas d'échec, la configuration précédente reste.
[[nodiscard]] SetupResult Setup(const SetupOptions &options);

/// Dossier `i18n/`/`lang/` retenu par `Setup`, ou vide.
[[nodiscard]] const std::filesystem::path &LanguageDirectory() noexcept;
/// Langues découvertes par `Setup` (ou par `LoadLanguage` sur un dossier).
[[nodiscard]] const std::vector<LanguageInfo> &Languages() noexcept;

// ── Aides de formatage ────────────────────────────────────────────────────────

/// Mêmes accolades (« {} », « {:g} »…, dans le même ordre) : une traduction est formatable
/// comme son motif source (le projet est compilé sans exceptions : un motif faux arrêterait tout).
[[nodiscard]] bool SamePlaceholders(std::string_view source, std::string_view translated);

/// Traduit `key` puis formate le résultat avec `args` (mêmes règles que `std::format`).
template <typename... Args> [[nodiscard]] std::string Fmt(std::string_view key, Args &&...args) {
	std::string out;
	std::vformat_to(std::back_inserter(out), Tr(key), std::make_format_args(args...));
	return out;
}

/// Traduit `key` puis remplace son premier « {} » par `argument` (motif clé → texte).
[[nodiscard]] std::string FmtArg(std::string_view key, std::string_view argument);

/// Traduction puis formatage en utilisant la clé elle-même comme motif de repli : à réserver
/// aux appels historiques où la clé est encore un texte source (`ui::TrF`).
template <typename... Args> [[nodiscard]] std::string TrF(std::format_string<Args...> source, Args &&...args) {
	const std::string_view text = source.get();
	std::string_view pattern = Tr(text);
	// Ancien usage : la clé est un texte source avec des accolades ; on retombe sur lui si la
	// traduction n'a pas gardé les mêmes champs. Une clé sémantique n'a pas d'accolades.
	if (text.find('{') != std::string_view::npos && !SamePlaceholders(text, pattern))
		pattern = text;
	std::string out;
	std::vformat_to(std::back_inserter(out), pattern, std::make_format_args(args...));
	return out;
}

/// Motif choisi à l'exécution avec un seul « {} » : traduit puis complété par `argument`.
[[nodiscard]] std::string TrArg(std::string_view source, std::string_view argument);

/// Traductions d'une liste de libellés (vues valides tant que l'objet vit).
struct TrList {
	explicit TrList(std::span<const std::string_view> source);
	std::vector<std::string> storage;
	std::vector<std::string_view> views;
};

} // namespace i18n
