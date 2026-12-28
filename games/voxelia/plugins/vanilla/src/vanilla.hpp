#pragma once
/**
 * @file vanilla.hpp
 * @brief Outils partagés par les règles du plugin vanilla, et liste de ses modules.
 *
 * Un module = un fichier = une fonction `RegisterX()`, appelée par main.cpp. L'état d'un module vit dans une
 * structure `State<T>()` : il appartient à la partie, pas au processus.
 */
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <voxelia/plugins/sdk.hpp>

namespace vanilla {

using namespace voxelia::sdk;

// ── Noms traduits ───────────────────────────────────────────────────────────

/// Nom d'une définition (« block », « item », « entity »), traduit par celui qui le lit.
[[nodiscard]] std::string NameMessage(std::string_view category, std::string_view id);
/// Nom d'un objet : le sien, sinon celui du bloc qu'il pose.
[[nodiscard]] std::string ItemMessage(std::string_view id);
/// Titre d'une fenêtre : le nom traduit de son bloc, sinon le « title » de la définition.
[[nodiscard]] std::string TitleMessage(std::string_view block, std::string_view title);

// ── Petits outils ───────────────────────────────────────────────────────────

inline constexpr Cell kNeighbours[] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

[[nodiscard]] inline double DistanceSq(Vec3 a, Vec3 b) noexcept { return (a - b).LengthSq(); }
/// Nombre au hasard dans une plage JSON [min, max].
[[nodiscard]] inline double Between(const Value &range) { return range[0].AsNumber() + Random() * (range[1].AsNumber() - range[0].AsNumber()); }
[[nodiscard]] inline Cell CellOf(Vec3 p) noexcept { return {p.X(), p.Y(), p.Z()}; }
[[nodiscard]] inline Value BlockDef(std::string_view block) { return content::Get("block", block); }
/// Mode créatif ou spectateur : les créatures et les dimensions laissent le joueur tranquille.
[[nodiscard]] inline bool Untouchable() { return game::Mode() != "survival"; }

/// Bloc visé par le joueur, depuis son œil.
[[nodiscard]] std::optional<world::Hit> Aim(Entity who, double reach);
/// Sol entre deux altitudes : bloc plein avec de l'air au-dessus, cherché de haut en bas.
[[nodiscard]] std::optional<int> GroundBetween(int x, int z, int top, int bottom);

// ── Créatures ───────────────────────────────────────────────────────────────

/// Minuterie rangée dans une propriété de l'entité ; rend le temps restant.
double Timer(Entity e, std::string_view key, double dt);
/// Marche vers `target` en le regardant ; rend la distance horizontale.
double GoToward(Entity e, Vec3 target, double speed);
/// Coup au corps à corps si la cible est à portée (« damage », « effect »).
void Melee(Entity e, Entity target, const Value &params, double dt);

// ── Explosions et feu ───────────────────────────────────────────────────────

/// Allume une TNT (mèche de sa définition).
void IgniteTnt(Cell at);
/// Explosion physique ; les TNT atteintes s'allument à leur tour. `grief` : casse des blocs.
void Explode(Vec3 at, double radius, double damage, bool grief);
/// Explosion d'une créature : ne casse des blocs que si la règle « mobGriefing » le permet.
void MobExplosion(Vec3 at, double radius, double damage);

// ── Modules ─────────────────────────────────────────────────────────────────

void RegisterCommands();
void RegisterTnt();
void RegisterAmbience();
void RegisterBiomes();
void RegisterBlocks();
void RegisterClimbing();
void RegisterContainers();
void RegisterCreatures();
void RegisterSpawning();
void RegisterDimensions();
void RegisterInverted();
void RegisterLiving();
void RegisterFragmented();
void RegisterCore();
void RegisterVoid();
void RegisterDoors();
void RegisterFire();
void RegisterFurnace();
void RegisterInteractions();
void RegisterIslands();
void RegisterItems();
void RegisterNpcs();
void RegisterSkins();
void RegisterPortals();
void RegisterSurvival();
void RegisterWorldgen();

} // namespace vanilla
