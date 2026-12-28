#pragma once
/**
 * @file definitions.hpp
 * @brief Définitions des plugins sur le disque : inventaire par genre (schema.hpp), lecture et écriture
 *        d'une définition sans toucher au reste de son fichier, création, renommage, suppression.
 *        Aucune interface ici ; `ScanDefinitions` peut tourner sur un thread de fond.
 */
#include <cstdint>
#include <map>
#include <stop_token>
#include <utility>

#include <core/result.hpp>

#include "schema.hpp"

namespace voxelia::studio {

struct Definition {
	static constexpr size_t kWholeFile = SIZE_MAX;
	std::string kind;
	std::string id;		// qualifié (« vanilla:stone ») ; un seul par plugin (plugin.json) : celui du plugin
	std::string plugin;
	std::string name;	// nom affiché (peut être vide)
	std::filesystem::path file;
	size_t index = kWholeFile; // rang dans la liste du fichier

	[[nodiscard]] std::string Key() const { return kind + " " + id; }
};

using PluginFolders = std::vector<std::pair<std::string, std::filesystem::path>>; // identifiant, dossier

/// Toutes les définitions, triées par genre puis par nom.
[[nodiscard]] std::vector<Definition> ScanDefinitions(const SchemaRegistry &schemas, const PluginFolders &plugins, const std::stop_token &stop = {});

/// Contenu, retrouvé par son nom si le fichier a changé (`definition.index` est corrigé).
[[nodiscard]] Result<dataio::NodePtr, std::string> ReadDefinition(Definition &definition);
/// Remplace la définition dans son fichier ; commentaires et voisines sont gardés. Message en cas d'échec.
[[nodiscard]] std::optional<std::string> WriteDefinition(Definition &definition, const dataio::NodePtr &value);
/// Ajoute une définition au plugin (fichier prévu par le genre, créé au besoin).
[[nodiscard]] Result<Definition, std::string> CreateDefinition(const KindSchema &kind, std::string_view plugin, const std::filesystem::path &directory,
															   std::string_view id, const dataio::NodePtr &value);
/// Retire la définition ; le fichier part avec sa dernière définition.
[[nodiscard]] std::optional<std::string> RemoveDefinition(Definition &definition);

/// Clé i18n d'un champ visible, déduite de sa place : « block.vanilla.stone.name », « plugin.demo.setting.speed.label ».
/// Un élément de liste est désigné par son `id`, sinon par son rang.
[[nodiscard]] std::string TextKey(std::string_view kind, std::string_view plugin, const dataio::NodePtr &value, std::string_view path);
/// Écrit des textes (clé → texte ; vide : retiré) dans le catalogue `i18n/<langue>.json` d'un plugin, créé au besoin.
[[nodiscard]] std::optional<std::string> WriteTexts(const std::filesystem::path &directory, std::string_view language,
													const std::map<std::string, std::string, std::less<>> &texts);

/// Définition de départ d'un genre.
[[nodiscard]] dataio::NodePtr NewDefinition(const KindSchema &kind, std::string_view id);
/// Identifiant propre : minuscules, chiffres, « _ », « / » et « . ».
[[nodiscard]] std::string CleanId(std::string_view text);

} // namespace voxelia::studio
