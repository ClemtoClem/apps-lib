#pragma once
/**
 * @file plugins.hpp
 * @brief Découverte et chargement du contenu des plugins.
 *
 * Un plugin est un dossier contenant `plugin.json` (identifiant, nom, version) et,
 * facultativement, un dossier par famille de définitions (`DefinitionFiles`) :
 * `blocks/` (blocs), `textures/` (alias de textures), `world/` (structures) ;
 * `config.json` (valeurs fusionnées : un plugin chargé plus tard remplace une clé de
 * premier niveau) et `src/` (code, que l'application compile et charge comme elle l'entend).
 *
 * `plugin.json` dit aussi ce qu'est le plugin (`kind`) et de quoi il a besoin (`dependencies`,
 * `optionalDependencies`) ; `ResolvePlugins` en déduit l'ordre de chargement et ce qui est actif.
 *
 * La configuration fusionnée et la liste des plugins sont reportées dans la base du
 * monde (tables `config` et `plugins`) : elles s'interrogent ensuite en SQL.
 */
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <core/robin_map.hpp>
#include <dataio/json.hpp>

#include "blocks.hpp"

namespace voxel {

class WorldStorage;

/// Générateur de terrain déclaré par un plugin dans `plugin.json` (`generators`) et écrit dans son
/// code : la déclaration le rend proposable avant de charger ce code.
struct PluginGenerator {
	std::string id;			 ///< qualifié (« vanilla:islands »)
	std::string name;		 ///< nom affiché
	std::string description;
	std::string base = "empty"; ///< terrain de départ : empty, normal, flat, amplified, archipelago
	bool hidden = false;		 ///< sert à une dimension : jamais proposé pour un nouveau monde
};

/// Paramètre déclaré par un plugin dans `plugin.json` (`settings`).
struct PluginSetting {
	std::string id;
	std::string type; // int, float, bool, string
	std::string label, description, group, unit;
	dataio::NodePtr defaultValue;
	double min = 0, max = 1;
	bool advanced = false;
};

/// Rôle d'un plugin. Une bibliothèque ne sert qu'aux autres : elle est chargée quand l'un d'eux la
/// demande. Un jeu donne les règles d'une partie : un seul est actif à la fois.
enum class PluginKind : uint8_t { Normal, Library, Game };

/// Écriture de `kind` dans `plugin.json` : normal, library, game, et server, server_library,
/// server_game pour un plugin réservé aux serveurs.
struct PluginKindName {
	std::string_view name;
	PluginKind kind;
	bool serverOnly;
};
inline constexpr std::array<PluginKindName, 6> kPluginKinds{{{"normal", PluginKind::Normal, false},
															 {"library", PluginKind::Library, false},
															 {"game", PluginKind::Game, false},
															 {"server", PluginKind::Normal, true},
															 {"server_library", PluginKind::Library, true},
															 {"server_game", PluginKind::Game, true}}};
[[nodiscard]] std::string_view PluginKindId(PluginKind kind, bool serverOnly) noexcept;

/// Pourquoi un plugin est actif ou non.
enum class PluginState : uint8_t {
	Active,
	Disabled,			// coupé par l'utilisateur
	Unused,				// bibliothèque que rien d'actif ne demande
	NotChosen,			// jeu qui n'est pas celui choisi
	ServerOnly,			// réservé aux serveurs
	MissingDependency,	// `blockedBy` n'est pas installé
	InactiveDependency, // `blockedBy` est installé mais inactif
	Cycle,				// dépend de lui-même à travers `blockedBy`
};

struct PluginInfo {
	std::string id;
	std::string name;
	std::string version;
	std::string description;
	std::filesystem::path directory;
	bool enabled = true; // actif : `state` dit pourquoi il ne l'est pas
	PluginKind kind = PluginKind::Normal;
	bool serverOnly = false;
	PluginState state = PluginState::Active;
	std::string blockedBy; // dépendance en cause
	int priority = 0; // ordre de chargement, à dépendances égales
	std::vector<std::filesystem::path> sources; // fichiers de `src/`
	size_t blockCount = 0;
	std::string author, category;
	std::vector<std::string> dependencies;		   // sans elles, le plugin reste inactif
	std::vector<std::string> optionalDependencies; // chargées avant lui si elles sont actives
	std::vector<std::string> tags;
	std::vector<PluginSetting> settings;
	std::vector<PluginGenerator> generators;
	std::vector<std::string> addedBlocks; // ajoutés après coup (numérotation des vieux mondes)
	bool hasConfig = false; // config.json présent
};

/// Plugins voulus par l'application.
struct PluginSelection {
	std::set<std::string> disabled; // plugins normaux coupés
	std::string game{};				// jeu choisi ; vide : aucun
	std::set<std::string> required{}; // toujours demandés, même coupés (contenu de base)
	bool server = false;			// serveur : les plugins qui lui sont réservés sont permis
};

/// Trie les plugins (dépendances d'abord, puis bibliothèques, jeux et plugins normaux, puis priorité
/// et identifiant) et calcule `enabled`, `state` et `blockedBy`.
void ResolvePlugins(std::vector<PluginInfo> &plugins, const PluginSelection &selection);

/// Allume ou éteint un plugin dans `selection`. Allumer allume aussi ses dépendances obligatoires et,
/// pour un jeu, remplace celui qui était choisi. Éteindre garde le choix fait pour les plugins qui en
/// dépendent : ils reviennent avec lui.
void SelectPlugin(const std::vector<PluginInfo> &plugins, PluginSelection &selection, std::string_view id, bool on);

struct TextureSource {
	std::string id;					// « vanilla:stone »
	std::filesystem::path path;		// image principale
	std::string compose;			// expression de composition (`a.png^(b.png^tint(r,g,b))`)
	std::filesystem::path baseDir;	// dossier du plugin (chemins relatifs de `compose`)
	std::array<uint8_t, 4> color{}; // couleur procédurale
	bool procedural = false;
	std::string biomeTint;			// « grass », « foliage »…
	float reflectivity = 0.f;		// 0 mat, 1 miroir (métaux, verre, glace)
	int animFrames = 0;				// images de la bande animée (0 : d'après ses dimensions)
	float animFps = 0.f;			// images par seconde (0 : 8) ; négatif : image fixe
};

/// Réglage d'une image animée : fichier `<image>.anim.json` à côté de l'image
/// (`{"fps": 8, "frames": 0}`), ou clé « animation » de assets.json.
struct TextureAnimation {
	int frames = 1;		   // images de la bande (empilées verticalement)
	int frameHeight = 0;   // hauteur d'une image (pixels)
	float fps = 8.f;
};
/// Découpage d'une bande `width` × `height` : images carrées empilées (ou deux fois plus larges
/// que hautes pour un fichier « _animated »). `frames` > 0 : nombre imposé. 1 image : fixe.
[[nodiscard]] TextureAnimation DetectAnimation(int width, int height, std::string_view stem, int frames = 0, float fps = 0.f);
/// Chemin du réglage d'animation d'une image.
[[nodiscard]] std::filesystem::path AnimationFile(const std::filesystem::path &image);
bool SaveTextureAnimation(const std::filesystem::path &image, float fps, int frames);

/// Structure préfabriquée : blocs définis par des couches ASCII (`world/`, type « structure »).
struct Structure {
	std::string id;			// « vanilla:house » (qualifié)
	int anchor[3] = {0, 0, 0}; // décalage de l'origine dans la structure
	bool replaceSolid = false;
	std::map<char, std::string> palette;	  // caractère → nom de bloc qualifié
	std::map<char, uint8_t> orient;		  // caractère → orientation (0 = identité)
	std::vector<std::vector<std::string>> layers; // couches (haut → bas) → lignes (z) → colonnes (x)
};

/// Fichiers de définitions d'une famille : `<folder>.json`, puis les `*.json` du dossier `<folder>`,
/// sous-dossiers compris si `recursive`, dans l'ordre des chemins. Les réglages d'animation
/// (`*.anim.json`) n'en sont pas. Un fichier contient une définition ou une liste ; le nom des
/// fichiers est libre, c'est la clé « type » qui dit ce qu'est chaque définition.
[[nodiscard]] std::vector<std::filesystem::path> DefinitionFiles(const std::filesystem::path &plugin, std::string_view folder, bool recursive = true);
/// Définitions d'un fichier (vide si illisible, l'erreur est journalisée).
[[nodiscard]] std::vector<dataio::NodePtr> LoadDefinitions(const std::filesystem::path &file);

class PluginManager {
public:
	/// Parcourt `pluginsDir` ; tous les plugins sont listés, `selection` dit lesquels sont actifs.
	size_t Discover(const std::filesystem::path &pluginsDir, const PluginSelection &selection = {});
	[[nodiscard]] const std::vector<PluginInfo> &Plugins() const noexcept { return m_plugins; }
	[[nodiscard]] std::vector<PluginInfo> &Plugins() noexcept { return m_plugins; }

	/// Charge blocs et configuration des plugins activés. Retourne le nombre de blocs.
	size_t LoadContent(BlockRegistry &blocks);
	[[nodiscard]] const dataio::NodePtr &Config() const noexcept { return m_config; }

	/// Résout un nom de texture qualifié vers sa source (alias, puis `textures/blocks/<nom>.png`…).
	[[nodiscard]] std::optional<TextureSource> ResolveTexture(std::string_view qualified) const;

	/// Structures préfabriquées des plugins (`world/`, type « structure »).
	[[nodiscard]] const std::vector<Structure> &Structures() const noexcept { return m_structures; }
	[[nodiscard]] const Structure *FindStructure(std::string_view id) const noexcept;

	/// Reporte la liste des plugins et la configuration aplatie (`player.speed`) dans la base.
	void SyncToDatabase(WorldStorage &storage) const;

	[[nodiscard]] const PluginInfo *Find(std::string_view id) const noexcept;

private:
	std::vector<PluginInfo> m_plugins;
	dataio::NodePtr m_config = dataio::Node::MakeObject();
	core::RobinMap<std::string, TextureSource, core::Hasher<std::string>> m_textureAliases;
	std::vector<Structure> m_structures;
};

} // namespace voxel
