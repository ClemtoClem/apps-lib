#pragma once
// Voxelia — hôte des plugins C++ (.so) : chargement dynamique, évènements,
// systèmes, commandes, comportements, générateurs et API native appelée par les plugins.
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <dataio/json.hpp>
#include <ecs/ecs.hpp>
#include <math/noise.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/core/settings.hpp"
#include "voxelia/plugins/host.hpp"

namespace voxelia {

class Game;

/// Conversion d'un nœud JSON (définitions des plugins) en valeur dynamique.
[[nodiscard]] Value ValueFromJson(const dataio::NodePtr &j);
[[nodiscard]] dataio::NodePtr ValueToJson(const Value &v);

/// Hôte de plugins : charge les bibliothèques partagées des plugins et relaie leur API.
class PluginHost {
public:
	using ApiResult = Result<Value, std::string>;
	using ApiFn = std::function<ApiResult(std::span<const Value>)>;

	PluginHost(Game &game, const PluginSettingsStore &pluginSettings);
	~PluginHost();
	PluginHost(const PluginHost &) = delete;
	PluginHost &operator=(const PluginHost &) = delete;

	/// Construit (via cpp-maker) puis charge les plugins activés.
	void LoadPlugins(const voxel::PluginManager &plugins);
	/// Construit et recharge les plugins (rechargement à chaud, Studio).
	void ReloadPlugins(const voxel::PluginManager &plugins);
	/// Taille du journal d'erreurs de chargement (dernier LoadPlugins).
	[[nodiscard]] const std::vector<std::string> &LoadErrors() const noexcept { return m_errors; }
	[[nodiscard]] size_t PluginCount() const noexcept { return m_plugins.size(); }
	[[nodiscard]] const std::vector<std::string> &LoadedPlugins() const noexcept { return m_loadedPlugins; }

	std::string RunConsole(const std::string &line);
	/// Émet un évènement ; vrai si un gestionnaire a renvoyé `false` (action par défaut annulée).
	bool Emit(std::string_view name, const Value &payload);
	/// Clic sur un objet du jeu : gestionnaires `voxel.interact(cible, fn)` puis fonction
	/// globale enregistrée par `voxel.function` ; vrai si l'action par défaut est annulée.
	bool Interact(std::span<const std::string> targets, const Value &event, std::string_view call = {});
	[[nodiscard]] size_t InteractionCount() const noexcept { return m_interactions.size(); }
	void Tick(float dt);
	[[nodiscard]] size_t TimerCount() const noexcept { return m_timers.size(); }
	[[nodiscard]] size_t HookCount() const;
	[[nodiscard]] size_t SystemCount() const noexcept { return m_systems.size(); }
	[[nodiscard]] size_t CommandCount() const noexcept { return m_commands.size(); }

	/// Comportement de créature enregistré par `voxel.behavior` : vide s'il est inconnu,
	/// sinon vrai si le comportement a pris la main.
	std::optional<bool> RunBehavior(std::string_view id, ecs::Entity e, const Value &params, float dt);
	[[nodiscard]] bool HasBehavior(std::string_view id) const { return m_behaviors.contains(id); }
	[[nodiscard]] size_t BehaviorCount() const noexcept { return m_behaviors.size(); }

	struct BlockTick {
		std::string target, plugin;
		Value fn;
		bool failed = false;
	};
	[[nodiscard]] const std::vector<BlockTick> &BlockTicks() const noexcept { return m_blockTicks; }
	void RunBlockTick(size_t index, int x, int y, int z, const std::string &block);

	[[nodiscard]] bool HasGenerator(std::string_view id) const { return m_generators.contains(id); }
	[[nodiscard]] std::vector<std::string> GeneratorIds() const;
	bool RunGenerator(std::string_view id, const voxel::IVec3 &coord, std::span<voxel::BlockId> voxels, uint64_t seed);
	[[nodiscard]] std::optional<math::FVector3> GeneratorSpawn(std::string_view id, uint64_t seed);
	[[nodiscard]] std::string GeneratorBiome(std::string_view id, int x, int z, uint64_t seed);

	/// Appelle la fonction globale enregistrée `name` (« onUse » des définitions) ; faux si absente.
	bool CallItemFunction(std::string_view name, const Value &payload);

	struct Command {
		std::string id, usage, description, plugin;
		Value fn;
	};
	[[nodiscard]] const std::vector<Command> &Commands() const noexcept { return m_commands; }
	std::string RunPluginCommand(const Command &c, const std::vector<std::string> &words);

	// ── API native (appelée par les plugins via la table HostApi) ────────────────────────
	void RegisterApi(std::string_view key, ApiFn fn);
	void RegisterModule(std::string_view module, std::vector<std::pair<std::string, ApiFn>> fns);
	[[nodiscard]] int ResolveApi(std::string_view key);
	Value CallApi(int id, std::span<const Value> args);
	void SetActivePlugin(std::string_view plugin);

private:
	struct Plugin {
		std::string id;
		void *state = nullptr;
		void (*setState)(void *) = nullptr;
		void (*init)(void *) = nullptr;
		void (*destroy)(void *) = nullptr;
	};
	struct Hook {
		std::string plugin;
		Value fn;
	};
	struct System {
		std::string name, plugin;
		Value fn;
		bool failed = false;
		bool perPlayer = false;
	};
	struct Interaction {
		std::string target, plugin;
		Value fn;
	};
	struct Behavior {
		std::string plugin;
		Value fn;
		bool failed = false;
	};
	struct NamedFunction {
		std::string plugin;
		Value fn;
	};
	struct Generator {
		std::string plugin;
		Value fn, spawn, biome;
		bool failed = false;
	};
	struct Service {
		std::string plugin;
		Value fn;
	};

	void BindApi();
	void RunTimers(float dt);
	void BindStructures();
	void BindGenerators();
	[[nodiscard]] const Plugin *FindPlugin(std::string_view plugin) const;
	void ActivatePlugin(const Plugin &p);
	/// Appelle une fonction d'un plugin, en activant son état et en rattrapant ses erreurs.
	[[nodiscard]] Result<Value, std::string> CallFunction(std::string_view plugin, const Value &fn, std::span<const Value> args);
	[[nodiscard]] Result<Value, std::string> CallEvent(std::string_view plugin, const Value &fn, const Value &payload);
	/// Bruit de la graine du monde combinée à celle demandée par le plugin.
	const math::SimplexNoise &Noise(double seed);
	void BindHostApi();
	void ClearRegistrations();
	void DestroyPlugins() noexcept;
	void LoadError(std::string message);
	Value EntityValue(ecs::Entity e) const;
	ecs::Entity ToEntity(const Value &v) const;
	Value SettingValue(std::string_view id) const;
	bool LoadPlugin(const voxel::PluginInfo &plugin);

	Game &m_game;
	const PluginSettingsStore &m_pluginSettings;
	const voxel::PluginManager *m_manager = nullptr;
	std::string m_currentPlugin;
	std::map<std::string, std::vector<Hook>, std::less<>> m_hooks;
	std::vector<System> m_systems;
	bool m_playerScope = false;
	std::vector<Command> m_commands;
	std::vector<Interaction> m_interactions;
	std::map<std::string, Behavior, std::less<>> m_behaviors;
	std::map<std::string, NamedFunction, std::less<>> m_functions;
	std::vector<BlockTick> m_blockTicks;
	std::map<std::string, Generator, std::less<>> m_generators;
	std::map<std::string, std::vector<Service>, std::less<>> m_services;
	struct Timer {
		std::string plugin;
		Value fn;
		double due = 0, every = 0; ///< every : 0, une seule fois
	};
	std::map<uint64_t, Timer> m_timers;
	uint64_t m_nextTimer = 1;
	double m_clock = 0; ///< temps de jeu simulé (à l'arrêt pendant une pause)
	std::vector<Plugin> m_plugins;
	std::vector<std::string> m_loadedPlugins;
	std::vector<std::string> m_errors;
	std::vector<ApiFn> m_api;
	std::map<std::string, int, std::less<>> m_apiIds;
	HostApi m_hostApi;
	std::map<uint64_t, std::unique_ptr<math::SimplexNoise>> m_genNoise;
	GenChunk m_gen; ///< morceau confié au générateur en cours (voxels nuls : aucun)
	/// Définitions JSON déjà converties pour content.get, avec leur nœud d'origine.
	std::map<std::string, std::pair<dataio::NodePtr, Value>, std::less<>> m_defCache;
};

} // namespace voxelia
