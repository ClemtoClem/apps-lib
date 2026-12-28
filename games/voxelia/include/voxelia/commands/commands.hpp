#pragma once
// Commandes du jeu : solo, serveur, console d'administration. Chacune a un rôle minimal par défaut et un
// état « activée », modifiables par l'administrateur (`Permissions`).
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <ecs/ecs.hpp>
#include <math/math.hpp>
#include <voxel/types.hpp>

#include "voxelia/commands/permissions.hpp"

namespace voxelia {

class Game;
struct PlayerRef;

/// Qui lance la commande, et avec quoi.
struct CommandContext {
	Game &game;
	ecs::Entity sender; // nul : console du serveur
	std::string name;	// pseudo, ou « console »
	Role role = Role::Admin;
	std::string label;			   // nom tapé
	std::vector<std::string> args; // mots (guillemets : un seul mot)
	std::string rest;			   // texte après le nom

	[[nodiscard]] bool Console() const noexcept { return !sender; }
	[[nodiscard]] std::string Arg(size_t i, std::string_view fallback = {}) const { return i < args.size() ? args[i] : std::string(fallback); }
	[[nodiscard]] double Number(size_t i, double fallback) const;
	/// Texte à partir du mot `i`.
	[[nodiscard]] std::string From(size_t i) const;
	[[nodiscard]] math::FVector3 Position() const;
	/// Joueurs désignés : pseudo, @s (soi), @p (le plus proche), @a (tous), @r (au hasard). Vide : soi.
	[[nodiscard]] std::vector<PlayerRef> Targets(std::string_view token) const;
	/// Créatures et objets : @e, @e[type=vanilla:sheep,r=20], ou un genre.
	[[nodiscard]] std::vector<ecs::Entity> Entities(std::string_view token) const;
	/// Trois mots à partir de `i` ; « ~ » : relatif à la position. Faux si illisible.
	[[nodiscard]] bool Coordinates(size_t i, math::FVector3 &out) const;
	[[nodiscard]] bool Cell(size_t i, math::IVec3 &out) const;
};

struct CommandDef {
	std::string_view id, aliases; // autres noms, séparés par des espaces
	std::string_view category;	  // « general », « world »… (`CommandCategoryLabel`)
	RoleMask roles = kPlayers;
	bool cheat = false;	 // coupée quand « commandes et triche » l'est
	bool server = false; // seulement sur un serveur
	std::string (*run)(CommandContext &) = nullptr;
};

/// Textes d'une commande, à traduire par le lecteur (`i18n::Msg`) : clés « command.<id>.usage » et « .description ».
[[nodiscard]] std::string CommandUsage(const CommandDef &command);
[[nodiscard]] std::string CommandDescription(const CommandDef &command);
/// Nom d'une catégorie (« general », « world »…) : clé « command.category.<id> ».
[[nodiscard]] std::string CommandCategoryLabel(std::string_view category);

[[nodiscard]] const std::vector<CommandDef> &AllCommands();
/// Commande de ce nom ou alias ; nul si inconnue.
[[nodiscard]] const CommandDef *FindCommand(std::string_view name);
/// Enregistre les autorisations par défaut des commandes et des actions.
void DeclareCommands(Permissions &permissions);
/// Début du mot de passe dans « /password … », « /setpassword joueur … », « /rolepassword rôle … » ; npos : pas une de ces commandes.
[[nodiscard]] size_t PasswordAt(std::string_view line);
/// La même ligne, mot de passe caché : pour les journaux.
[[nodiscard]] std::string HidePassword(std::string_view line);
/// Découpe une ligne en mots (« "a b" » : un mot).
[[nodiscard]] std::vector<std::string> SplitWords(std::string_view line);

namespace commands { // listes par thème, réunies par AllCommands()
void AddGeneral(std::vector<CommandDef> &out);
void AddPlayers(std::vector<CommandDef> &out);
void AddWorld(std::vector<CommandDef> &out);
void AddServer(std::vector<CommandDef> &out);
void AddDeveloper(std::vector<CommandDef> &out);
/// Mémoire des commandes d'une partie : réponses, demandes de téléportation, annulations.
struct Memory;
} // namespace commands

} // namespace voxelia
