#pragma once
// Voxelia — contenu chargé depuis les plugins : blocs, objets, recettes, skins, rigs, texture-tableau.
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <dataio/json.hpp>
#include <sdl3/render/image_ops.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/content/biomes.hpp"
#include "voxelia/common.hpp"
#include "voxelia/core/features.hpp"
#include "voxelia/core/settings.hpp"

namespace voxelia {

// ── Contenu : plugins, registre de blocs, texture-tableau ────────────────────
/// Skin du joueur enregistré par un plugin via le script `voxel.skin`.
struct SkinDef {
	std::string id;		// « vanilla:prince » (qualifié)
	std::string name;	// « prince » (affichage)
	std::string texture; // « vanilla:skins/skin_prince » (résolu dans textures/skins)
	std::string plugin;	 // plugin propriétaire
};

/// Modèle d'entité (rig) pour le rendu en jeu : associe un kind d'entité à un rig.
struct EntityRig {
	std::string model; // identifiant qualifié du rig (« vanilla:biped »)
	float scale = 1.f; // facteur d'échelle appliqué au modèle
	float yaw = 0.f;   // rotation propre au modèle (degrés)
	float height = 1.f; // hauteur de la créature (maillages : leur taille dans le jeu)
	std::vector<std::string> skins; // images au choix : chaque individu en reçoit une (vide : `skin` seulement)
	std::string skin;  // expression de texture du skin (« vanilla:…^colorize(…) »)
	// Shaders de l'entité (JSON « shaders ») : liseré, émissif, opacité, pulsation.
	float rim = 0.18f, emissive = 0.f, opacity = 1.f, pulse = 0.f;
	std::string animationTemplate;
	std::vector<std::string> materials; // images des matières suivantes du maillage (la première est `skin`)
	math::FVector3 offset{};			// déplacement du modèle, en blocs, dans le repère de la créature
	dataio::NodePtr appearance, accessories; // corps de personnage et accessoires (avatar/npc.hpp) ; nuls : aucun
	int variants = 1;					// individus différents
};

/// Caméra associée à une entité (JSON « camera ») : utilisée par le Studio pour la cadrer.
struct EntityCamera {
	float distance = 4.f, height = 1.f, fov = 70.f;
	math::FVector3 offset{};
	std::string follow = "body";
};

/// Nom d'affichage d'un identifiant de skin : « vanilla:skins/skin_prince » → « prince ».
[[nodiscard]] inline std::string SkinName(std::string_view id) {
	const size_t colon = id.rfind(':');
	std::string_view tail = colon == std::string_view::npos ? id : id.substr(colon + 1);
	const size_t slash = tail.rfind('/');
	if (slash != std::string_view::npos)
		tail = tail.substr(slash + 1);
	if (tail.starts_with("skin_"))
		tail.remove_prefix(5);
	return std::string(tail);
}

/// Recette de fabrication (chargée depuis `recipes/*.json` des plugins) :
/// sans forme (`ingredients`) ou avec motif (`pattern` + `key`).
struct Recipe {
	std::string id;
	std::vector<std::string> pattern;		   // lignes du motif (vide : sans forme)
	std::map<char, std::string> key;		   // caractère → bloc ou « #étiquette »
	std::vector<std::string> ingredients;	   // sans forme
	std::string result;						   // bloc résultant
	int count = 1;
};

/// Objet d'inventaire : 0 = vide ; < `kItemBase` : bloc (`BlockId`) ; ≥ `kItemBase` :
/// objet des plugins (`items/*.json`, indice + `kItemBase`).
using ItemId = uint32_t;
inline constexpr ItemId kItemBase = 0x10000;
[[nodiscard]] constexpr bool IsBlockItem(ItemId id) noexcept { return id != 0 && id < kItemBase; }

/// Objet déclaré par un plugin (`items/*.json`, `"type": "item"`).
/// Outil / arme porté par un objet (« tool » du JSON : pioche, hache, pelle, épée…).
struct ToolDef {
	std::string kind;	// « pickaxe », « axe », « shovel », « sword »…
	float speed = 1.f;  // multiplicateur de vitesse de minage
	int damage = 1;		// dégâts de base (arme)
	int level = 0;		// palier (bois 0, pierre 1, fer 2…) : blocs nécessitant un niveau
};

struct ItemDef {
	std::string name;		 // « vanilla:leather_helmet »
	std::string displayName; // « Casque en cuir »
	std::string plugin;
	std::vector<std::string> tags;
	int maxStack = 64;
	std::string armorSlot; // « head », « chest », « legs », « feet » (vide : pas une armure)
	int armorPoints = 0;
	std::vector<uint8_t> icon; // RGBA 16×16 (vide : pas d'image)
	uint16_t layer = 0; // couche de l'icône (0 : aucune) — objet au sol
	sdl3::Color color{160, 160, 170, 255}; // couleur moyenne de l'icône (armure portée)
	std::optional<ToolDef> tool;		  // outil / arme (vide : objet ordinaire)
	[[nodiscard]] bool HasTag(std::string_view t) const noexcept;
	[[nodiscard]] bool IsTool() const noexcept { return tool.has_value(); }
	/// L'outil convient au bloc (son `kind` correspond, ou outil à main nulle : 1×).
	[[nodiscard]] float MiningSpeed(std::string_view bestTool) const noexcept;
};

/// Emplacements d'armure (ordre des cases de l'inventaire).
enum class ArmorSlot : uint8_t { Head, Chest, Legs, Feet, Count };
[[nodiscard]] std::optional<ArmorSlot> ParseArmorSlot(std::string_view id) noexcept;

/// Pile d'objets : un objet (bloc ou objet de plugin) et un nombre.
struct ItemStack {
	ItemId id = 0;
	int count = 0;
	[[nodiscard]] bool Empty() const noexcept { return count <= 0 || id == 0; }
};

struct Content {
	voxel::PluginManager plugins;
	voxel::BlockRegistry blocks;
	std::shared_ptr<const voxel::MeshContext> meshContext;
	bool connectedTextures = true; // réglage « verre unifié »
	std::vector<uint8_t> textureLayers; // RGBA voxel::kTextureSize² par couche
	uint32_t layerCount = 0;
	std::vector<voxel::Renderer::LayerAnimation> layerAnimations; // par couche (textures animées)
	std::vector<voxel::Renderer::LayerSurface> layerSurfaces;	  // par couche (brillance, grain, relief)
	std::array<uint16_t, 10> crackLayers{};						 // fissures du minage
	// Couches d'environnement (ciel et météo) ; 0xFFFF : texture absente.
	uint16_t skyCloudLayer = 0xFFFF, weatherRainLayer = 0xFFFF, weatherSnowLayer = 0xFFFF;
	uint16_t leafLayer = 0xFFFF, petalLayer = 0xFFFF; // feuille et pétale qui tombent
	std::vector<std::string> missingNames;						 // textures introuvables
	std::vector<voxel::BlockId> hotbarCandidates;
	std::vector<Recipe> recipes; // recettes de fabrication
	std::vector<std::pair<std::string, std::string>> smelting; // four : objet → résultat (recettes « smelting »)
	size_t missingTextures = 0;
	double loadSeconds = 0;
	uint64_t revision = 0; // incrémenté à chaque chargement / rechargement du contenu
	core::RobinMap<std::string, uint16_t, core::Hasher<std::string>> layerOf;
	size_t syncedBlocks = 0;
	std::vector<SkinDef> skins; // skins enregistrés par les scripts des plugins
	std::vector<ItemDef> items; // objets des plugins (hors blocs)
	std::map<std::string, ItemId, std::less<>> itemIds;
	std::map<std::string, EntityRig, std::less<>> entityRigs;  // kind → rig (rendu en jeu)
	std::map<std::string, voxel::Model, std::less<>> rigModels; // rig qualifié → modèle
	std::map<std::string, fs::path, std::less<>> rigTextures;	 // image des modèles en maillage
	std::map<std::string, dataio::NodePtr, std::less<>> contentDefs; // « block:vanilla:tnt » → JSON résolu
	// Templates JSON des plugins : entités, squelettes de rigs et jeux d'animations.
	std::map<std::string, dataio::NodePtr, std::less<>> entityTemplates;
	std::map<std::string, dataio::NodePtr, std::less<>> rigTemplates;
	std::map<std::string, dataio::NodePtr, std::less<>> animationTemplates;
	BiomeTable biomes; // biomes nommés par les plugins (world/biome_rules/)
	FeatureRegistry features; // fonctionnalités déclarées par les plugins (features/*.json)

	/// Erreurs des plugins : noms inconnus (images, objets, blocs, modèles, sons…), une par ligne.
	[[nodiscard]] std::vector<std::string> Check(const std::function<bool(std::string_view)> &hasSound = {}) const;
	/// Dépendances qui empêchent un plugin de se charger ou qui ne peuvent jamais être satisfaites.
	struct PluginProblem {
		std::string plugin, message;
	};
	[[nodiscard]] static std::vector<PluginProblem> CheckPlugins(const std::vector<voxel::PluginInfo> &list);
	/// Vrai si `name` (« menagerie:deer_pelt ») appartient à une dépendance facultative qui n'est pas active.
	[[nodiscard]] bool FromAbsentOptional(std::string_view name) const;
	/// Son d'un évènement du jeu (« hurt », « pickup »…), choisi par les plugins (config.json, « sounds »).
	[[nodiscard]] std::string SoundFor(std::string_view event) const;
	/// Objet par nom (bloc d'abord, puis objet de plugin) ; 0 si inconnu.
	[[nodiscard]] ItemId FindItem(std::string_view name) const;
	[[nodiscard]] const ItemDef *Item(ItemId id) const noexcept;
	[[nodiscard]] std::string ItemName(ItemId id) const;
	[[nodiscard]] std::string ItemLabel(ItemId id) const;
	/// Nom d'un objet traduit par celui qui le lira (`i18n::Msg`), pour les messages d'un serveur.
	[[nodiscard]] std::string ItemMessage(ItemId id) const;
	[[nodiscard]] int MaxStack(ItemId id) const noexcept;
	/// Parcourt les textes visibles des plugins avec leur clé : « block.vanilla.stone.name », « plugin.edit.setting.max_x.label »…
	void VisitTexts(const std::function<void(const std::string &key, std::string &text)> &visit);
	/// Charge les catalogues du jeu et des plugins dans la langue `code` (vide : celle du système), puis traduit
	/// les textes des plugins. Appelable à tout moment : langue changée, plugins rechargés.
	void ApplyLanguage(std::string_view code = {});
	/// Traduit ces textes dans la langue courante ; sans traduction, le texte du JSON (`displayName`…) reste.
	void LocalizeTexts();
	/// Même chose pour une liste de plugins relue sur le disque, avant de l'afficher ou de la comparer.
	void LocalizePlugins(std::vector<voxel::PluginInfo> &list);
	std::map<std::string, std::string, std::less<>> sourceTexts; // clé → texte du JSON
	/// Charge les objets des plugins (`items/*.json`) et leurs icônes.
	void LoadItems();

	/// Plugins voulus par le joueur ou par un serveur ; le contenu de base est toujours demandé.
	[[nodiscard]] static voxel::PluginSelection Selection(std::set<std::string> disabled = {}, std::string game = {}, bool server = false);
	bool Load(const fs::path &pluginsDir, voxel::PluginSelection selection, jobs::ThreadPool &pool);
	bool SyncNewBlocks();
	/// Rechargement à chaud des définitions (JSON des blocs, alias de textures) et des
	/// textures, dans le même registre (identifiants stables) : à suivre d'un remaillage.
	bool ReloadDefinitions(jobs::ThreadPool &pool);
	/// Recalcule les couches des textures dont l'image source est l'un de `files` ;
	/// retourne le nombre de couches mises à jour.
	size_t ReloadTextureFiles(std::span<const fs::path> files);
	/// Couches de texture et tables de maillage (étapes communes au chargement et au rechargement).
	size_t BuildLayers(jobs::ThreadPool &pool);
	void AppendItemLayers();
	/// Aspects des couches : rugosité et grain des blocs, cartes de normales « <texture>_n.png » (une couche de plus chacune).
	void BuildSurfaces();
	/// Images des textures unifiées (verre) : dessinées d'après l'image du bloc seul.
	void BuildConnectedTiles();
	std::map<std::pair<uint16_t, uint8_t>, uint16_t> m_connectedTiles; // (couche, cadre) → première image
	/// Téléverse les textures des blocs et leurs animations.
	void UploadTextures(voxel::Renderer &renderer) const {
		(void)renderer.SetBlockTextures(textureLayers, layerCount);
		(void)renderer.SetLayerAnimations(layerAnimations);
		(void)renderer.SetLayerSurfaces(layerSurfaces);
	}
	/// Enregistre un skin (remplace si l'identifiant existe déjà).
	void RegisterSkin(SkinDef skin);
	[[nodiscard]] const SkinDef *FindSkin(std::string_view id) const noexcept;
	/// Chemin d'image d'un skin, ou `nullopt` si introuvable.
	[[nodiscard]] std::optional<fs::path> SkinTexturePath(std::string_view texture) const;
	/// Texture de la skin du joueur `id` (skin déclarée, ou texture directe) ; à défaut, celle de
	/// la première skin du catalogue — l'avatar n'est jamais invisible faute de skin choisie.
	[[nodiscard]] std::optional<fs::path> PlayerSkinPath(std::string_view id) const;
	/// Pixels de ce skin au format 64×64 RGBA ; vide si l'image est illisible.
	[[nodiscard]] std::vector<uint8_t> PlayerSkinPixels(std::string_view id) const;
	/// Charge les templates JSON (`templates/**/*.json`) des plugins.
	void LoadTemplates();
	/// Charge les définitions d'entités (un fichier par entité dans `entities/`, + ancien `creatures/`),
	/// résout les templates et normalise le format (shape, collision, assets, shaders, camera, light…).
	void LoadEntityDefinitions();
	/// Charge les rigs des créatures (kind → rig) et les modèles rig des plugins (templates/rigs, models).
	void LoadEntityRigs();
	/// Charge les définitions brutes (blocs, objets, recettes, entités résolues) pour `content.get`/`content.list`.
	void LoadContentDefinitions();
	/// Caméra déclarée par l'entité (JSON « camera », défauts sinon).
	[[nodiscard]] EntityCamera EntityCameraOf(std::string_view kind) const;
	/// Résout le skin d'une entité en image RGBA pleine résolution (compose + teinte).
	[[nodiscard]] std::optional<sdl3::Surface> EntitySkinImage(const EntityRig &rig) const;
	/// Récupère le rig d'un kind d'entité (ou `nullptr`).
	[[nodiscard]] const EntityRig *FindEntityRig(std::string_view kind) const noexcept;
};

} // namespace voxelia
