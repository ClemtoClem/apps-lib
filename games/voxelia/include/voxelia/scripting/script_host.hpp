#pragma once
// Voxelia — hôte de scripts : interpréteur des mods et liaisons vers le jeu (modules voxel, world, entity, player, game…).
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <dataio/json.hpp>
#include <ecs/ecs.hpp>
#include <events/events.hpp>
#include <script/script.hpp>
#include <stdlib/stdlib.hpp>
#include <math/noise.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/core/settings.hpp"

namespace voxelia {

class Game;

/// Source du module de script `name` d'un mod : « mod:nom » lit `<mod>/lib/nom.script` (points :
/// sous-dossiers, `init.script` pour un dossier) ; sans préfixe, `currentMod`. Un mod n'importe
/// que lui-même ou ses dépendances déclarées dans mod.json, et jamais un mod désactivé.
[[nodiscard]] Result<std::string, std::string> LoadModModule(const voxel::ModManager &mods, std::string_view currentMod, std::string_view name);

/// Conversion d'un nœud JSON (définitions des mods) en valeur Script.
[[nodiscard]] script::Value ScriptValueFromJson(const dataio::NodePtr &j);
[[nodiscard]] dataio::NodePtr ScriptValueToJson(const script::Value &v);

// ── Hôte de scripts : interpréteur + liaisons vers le jeu ─────────────────
class ScriptHost {
public:
	ScriptHost(Game &game, const ModSettingsStore &modSettings);
	void LoadMods(const voxel::ModManager &mods);
	std::string RunConsole(const std::string &line);
	/// Exécute un fichier source dans l'interpréteur de la partie (Studio).
	std::string RunSource(const std::string &source, const std::string &name);
	/// Émet un évènement ; vrai si un gestionnaire a renvoyé `false` (action par défaut annulée).
	/// Les paramètres des gestionnaires sont liés par nom aux clés de la table (`fn(x, y, z, block)`).
	bool Emit(std::string_view name, const script::Value &payload);
	/// Clic sur un objet du jeu : gestionnaires `voxel.interact(cible, fn)` dont la cible est
	/// l'une de `targets` (« core:lamp », « #door », « block », « entity », « * »), puis la
	/// fonction globale `call` déclarée par le bloc ; vrai si l'action par défaut est annulée.
	bool Interact(std::span<const std::string> targets, const script::Value &event, std::string_view call = {});
	[[nodiscard]] size_t InteractionCount() const noexcept { return m_interactions.size(); }
	void Tick(float dt);
	[[nodiscard]] size_t HookCount() const;
	[[nodiscard]] size_t SystemCount() const noexcept { return m_systems.size(); }
	[[nodiscard]] size_t CommandCount() const noexcept { return m_commands.size(); }
	[[nodiscard]] script::Interpreter &Vm() noexcept { return m_vm; }
	/// `import "mod:nom"` des scripts de la partie (voir voxelia::LoadModModule).
	[[nodiscard]] Result<std::string, std::string> LoadModModule(std::string_view name) const;
	/// Comportement de créature enregistré par `voxel.behavior(nom, fn(e, params, dt))` :
	/// vide s'il est inconnu, sinon vrai si le comportement a pris la main (les suivants attendent).
	std::optional<bool> RunBehavior(std::string_view id, ecs::Entity e, const script::Value &params, float dt);
	[[nodiscard]] bool HasBehavior(std::string_view id) const { return m_behaviors.contains(id); }
	[[nodiscard]] size_t BehaviorCount() const noexcept { return m_behaviors.size(); }
	/// Ticks aléatoires de blocs (`voxel.block_tick(cible, fn(x, y, z, block))`) : cible
	/// « core:fire » (genre) ou « #flammable » (étiquette).
	struct BlockTick {
		std::string target;
		script::Value fn;
		bool failed = false;
	};
	[[nodiscard]] const std::vector<BlockTick> &BlockTicks() const noexcept { return m_blockTicks; }
	void RunBlockTick(size_t index, int x, int y, int z, const std::string &block);
	/// Générateurs de terrain écrits en script (`voxel.generator(id, fn(ox, oy, oz, seed) [, options])`),
	/// déclarés aussi dans mod.json (`generators`) pour être proposés à la création d'un monde.
	[[nodiscard]] bool HasGenerator(std::string_view id) const { return m_generators.contains(id); }
	[[nodiscard]] std::vector<std::string> GeneratorIds() const;
	/// Complète le chunk neuf `coord` (module `gen` lié à `voxels` le temps de l'appel) ; faux si le
	/// générateur est inconnu ou a échoué (il est alors désactivé, une seule erreur journalisée).
	bool RunGenerator(std::string_view id, const voxel::IVec3 &coord, std::span<voxel::BlockId> voxels, uint64_t seed);
	/// Point d'apparition proposé par le générateur (`options.spawn(seed)` → [x, y, z]) ; vide sinon.
	[[nodiscard]] std::optional<math::FVector3> GeneratorSpawn(std::string_view id, uint64_t seed);
	/// Biome donné par le générateur (« biome: fn(x, z, seed) ») ; vide s'il n'en décrit pas.
	[[nodiscard]] std::string GeneratorBiome(std::string_view id, int x, int z, uint64_t seed);

	/// Appelle la fonction globale `name` d'un objet (« onUse » des définitions) ; faux si absente.
	bool CallItemFunction(std::string_view name, const script::Value &payload);

	struct Command {
		std::string id, usage, description, mod;
		script::Value fn;
	};
	[[nodiscard]] const std::vector<Command> &Commands() const noexcept { return m_commands; }
	std::string RunModCommand(const Command &c, const std::vector<std::string> &words);

private:
	void BindApi();
	void BindStructures(); // structure.*, formula.* (scripting/structure_api.cpp)
	void BindGenerators(); // voxel.generator, gen.* (scripting/generator_api.cpp)
	script::Value EntityValue(ecs::Entity e) const;
	ecs::Entity ToEntity(const script::Value &v) const;
	script::Value SettingValue(std::string_view id) const;

	Game &m_game;
	const ModSettingsStore &m_modSettings;
	const voxel::ModManager *m_mods = nullptr;
	script::Interpreter m_vm;
	std::shared_ptr<stdlib::Session> m_stdlib; ///< bibliothèque standard (profil confiné)
	events::NamedEvents<script::Value> m_hooks;
	std::vector<events::Connection> m_connections;
	struct System {
		std::string name;
		script::Value fn;
		bool failed = false;
		bool perPlayer = false;
	};
	std::vector<System> m_systems;
	bool m_playerScope = false; // système « par joueur » en cours
	std::vector<Command> m_commands;
	struct Interaction {
		std::string target, mod;
		script::Value fn;
	};
	std::vector<Interaction> m_interactions;
	struct Behavior {
		script::Value fn;
		bool failed = false;
	};
	std::map<std::string, Behavior, std::less<>> m_behaviors;
	std::vector<BlockTick> m_blockTicks;
	struct Generator {
		script::Value fn, spawn, biome;
		bool failed = false;
	};
	std::map<std::string, Generator, std::less<>> m_generators;
	/// Chunk en cours de génération (module `gen`) : valide seulement pendant RunGenerator.
	struct GenChunk {
		voxel::IVec3 origin{};
		std::span<voxel::BlockId> voxels;
		uint64_t seed = 0;
		bool active = false;
	} m_gen;
	std::map<uint64_t, std::unique_ptr<math::SimplexNoise>> m_genNoise; ///< bruits par graine
	std::map<std::string, voxel::BlockId, std::less<>> m_genBlocks;	  ///< noms → identifiants
	bool m_cancelled = false; // un gestionnaire de l'évènement courant a renvoyé `false`
	std::string m_currentMod;
};

} // namespace voxelia
