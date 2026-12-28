#pragma once
// Voxelia — réglages globaux, réglages d'un monde et paramètres des plugins (fichiers JSON).
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <dataio/json.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/common.hpp"

namespace voxelia {

// ── Réglages globaux (dossier de configuration : settings.json) ─────────
// Les valeurs initialisées ici sont les valeurs par défaut (bouton « défaut »).
struct Settings {
	// Graphismes
	int viewDistance = 8;
	int verticalDistance = 3;
	float fov = 75.f;
	bool vsync = true;
	float fogStart = 0.55f; // fraction de la distance de vue
	float brightness = 1.f;
	bool showEntities = true;
	int entityRenderRadius = 3;
	/// Nombre maximal d'entités (pnj, animaux, monstres) qui peuvent apparaître
	/// autour du joueur.
	int maxEntities = 64;
	/// Intervalle (en blocs) entre deux niveaux de détail des textures : au-delà de
	/// `textureLodInterval` blocs on saute un pixel de plus, etc. (16 par défaut).
	float textureLodInterval = 16.f;
	/// Intensité des réflexions spéculaires (nombre de rebonds d'un rayon lumineux).
	float reflectionBounces = 2.f;
	bool connectedGlass = true; // vitres voisines réunies sous un seul cadre
	bool sunShadows = true; // ombres portées du soleil près du joueur
	// Commandes
	float sensitivity = 2.5f; // milli-radians par pixel
	bool invertY = false;
	float flySpeed = 11.f;
	float sprintFlySpeed = 32.f;
	// Audio
	float masterVolume = 0.8f;
	float musicVolume = 0.5f;
	float effectsVolume = 0.8f;
	bool menuMusic = true;
	bool shuffleMusic = true;
	// Interface
	float uiScale = 1.f;
	bool showDebug = false;
	bool showTips = true;
	std::string language; // « fr », « en » ; vide : langue du système
	bool menuBackground = true;
	// Performances
	int simulationDistance = 4;
	int entityQueryRadius = 1;
	int maxPendingLoads = 48;
	int maxPendingMeshes = 24;
	int uploadBudgetMB = 16;
	// Jouabilité
	int difficulty = 0; // 0 normal, 1 difficile (plus d'ennemis, plus de vie)
	// État
	std::string lastWorld = "default";
	std::string playerName; // pseudo en multijoueur
	std::string playerSkin; // skin du joueur (identifiant qualifié)
	std::set<std::string> disabledPlugins;
	std::string game; // plugin « jeu » choisi (vide : aucun)

	static Settings Load(const fs::path &file);
	bool Save(const fs::path &file) const;
};

// ── Réglages d'un monde (worlds/<nom>/world.json) ─────────────────────────
struct WorldSettings {
	std::string name = "Nouveau monde";
	std::string description;
	int gameMode = 1; // 0 survie, 1 créatif
	int difficulty = 1; // 0 paisible (aucun monstre), 1 normale, 2 difficile
	bool cheats = true;
	int generator = 0; // voxel::GeneratorType
	std::string scriptGenerator; // générateur de plugin (« vanilla:islands ») appliqué après la base ; vide : aucun
	float relief = 1.f;
	std::string terrain; // réglages complets du générateur (JSON, phase 6) ; vide : générateur + relief
	uint64_t seed = 0;
	bool creatures = true;
	bool trees = true;
	bool dayCycle = true;
	int dayLengthMinutes = 10;
	float startTime = 0.3f;
	std::string created, lastPlayed;
	double playSeconds = 0;
	std::string dimension; // dimension où se trouve le joueur ; vide : monde ordinaire

	static std::optional<WorldSettings> Load(const fs::path &worldDir);
	bool Save(const fs::path &worldDir) const;
	[[nodiscard]] voxel::TerrainSettings Terrain() const;
};

/// Choisit le générateur de plugin `g` pour un monde neuf : identifiant et terrain de départ.
void UsePluginGenerator(WorldSettings &w, const voxel::PluginGenerator &g);
/// Générateur déclaré par un plugin activé (`plugin.json`), ou nul.
[[nodiscard]] const voxel::PluginGenerator *FindPluginGenerator(const voxel::PluginManager &plugins, std::string_view id);

/// Nom de dossier sûr dérivé d'un nom de monde.
[[nodiscard]] std::string WorldFolderName(std::string_view name);
[[nodiscard]] std::string NowText();

// ── Paramètres des plugins (dossier de configuration : mod_settings.json) ────
class PluginSettingsStore {
public:
	void Load(const fs::path &file);
	bool Save(const fs::path &file) const;
	[[nodiscard]] dataio::NodePtr Get(const voxel::PluginInfo &plugin, const voxel::PluginSetting &s) const;
	void Set(const std::string &plugin, const std::string &id, dataio::NodePtr value);
	void Reset(const std::string &plugin, const std::string &id);
	void ResetPlugin(const std::string &plugin);
	[[nodiscard]] bool IsOverridden(const std::string &plugin, const std::string &id) const;
	[[nodiscard]] dataio::NodePtr &Raw() noexcept { return m_values; }

private:
	dataio::NodePtr m_values = dataio::Node::MakeObject();
};

} // namespace voxelia
