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
#include "voxelia/core/parameters.hpp"

namespace voxelia {

// ── Réglages globaux (dossier de configuration : settings.json) ─────────
// Les valeurs initialisées ici sont les valeurs par défaut ; celles des nombres, et leurs bornes, sont
// dans `parameters.hpp`.
struct Settings {
	// Graphismes
	int viewDistance = parameters::graphics::kViewDistance.value;
	int verticalDistance = parameters::graphics::kVerticalDistance.value;
	float fov = parameters::graphics::kFov.value;
	bool vsync = true;
	float fogStart = parameters::graphics::kFogStart.value; // fraction de la distance de vue
	float brightness = parameters::graphics::kBrightness.value;
	bool showEntities = true;
	int entityRenderRadius = parameters::graphics::kEntityRenderRadius.value;
	/// Nombre maximal d'entités (pnj, animaux, monstres) qui peuvent apparaître
	/// autour du joueur.
	int maxEntities = parameters::graphics::kMaxEntities.value;
	/// Intervalle (en blocs) entre deux niveaux de détail des textures : au-delà de
	/// `textureLodInterval` blocs on saute un pixel de plus, etc.
	float textureLodInterval = parameters::graphics::kTextureLodInterval.value;
	/// Intensité des réflexions spéculaires (nombre de rebonds d'un rayon lumineux).
	float reflectionBounces = parameters::graphics::kReflectionBounces.value;
	bool connectedGlass = true; // vitres voisines réunies sous un seul cadre
	bool sunShadows = true; // ombres portées du soleil près du joueur
	// Commandes
	float sensitivity = parameters::controls::kSensitivity.value; // milli-radians par pixel
	bool invertY = false;
	float flySpeed = parameters::controls::kFlySpeed.value;
	float sprintFlySpeed = parameters::controls::kSprintFlySpeed.value;
	// Audio
	float masterVolume = parameters::audio::kMasterVolume.value;
	float musicVolume = parameters::audio::kMusicVolume.value;
	float effectsVolume = parameters::audio::kEffectsVolume.value;
	bool menuMusic = true;
	bool shuffleMusic = true;
	// Interface
	float uiScale = parameters::graphics::kUiScale.value;
	bool showDebug = false;
	bool showTips = true;
	std::string language; // « fr », « en » ; vide : langue du système
	bool menuBackground = true;
	// Performances
	int simulationDistance = parameters::performance::kSimulationDistance.value;
	int entityQueryRadius = parameters::performance::kEntityQueryRadius.value;
	int maxPendingLoads = parameters::performance::kMaxPendingLoads.value;
	int maxPendingMeshes = parameters::performance::kMaxPendingMeshes.value;
	int uploadBudgetMB = parameters::performance::kUploadBudget.value;
	// Jouabilité
	int difficulty = parameters::gameplay::kDifficulty.value; // 0 normal, 1 difficile (plus d'ennemis, plus de vie)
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
	int gameMode = parameters::world::kGameMode.value; // 0 survie, 1 créatif
	int difficulty = parameters::world::kDifficulty.value; // 0 paisible (aucun monstre), 1 normale, 2 difficile
	bool cheats = true;
	int generator = parameters::world::kGenerator.value; // voxel::GeneratorType
	std::string scriptGenerator; // générateur de plugin (« vanilla:islands ») appliqué après la base ; vide : aucun
	float relief = parameters::world::kRelief.value;
	std::string terrain; // réglages complets du générateur (JSON, phase 6) ; vide : générateur + relief
	uint64_t seed = 0;
	bool creatures = true;
	bool trees = true;
	bool dayCycle = true;
	int dayLengthMinutes = parameters::world::kDayLength.value;
	float startTime = parameters::world::kStartTime.value;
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
