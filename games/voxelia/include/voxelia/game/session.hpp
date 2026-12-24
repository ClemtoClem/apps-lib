#pragma once
// Liens d'une partie avec l'extérieur en multijoueur.
//  - `GameSink` (serveur) : ce que le jeu montre ou fait entendre part vers les clients ;
//  - `ServerControl` (serveur) : opérations d'administration (expulser, bannir, arrêter…) ;
//  - `ClientLink` (client) : ce que fait le joueur part vers le serveur.
// En solo, les trois sont absents.
#include <string>
#include <string_view>
#include <vector>

#include <ecs/ecs.hpp>
#include <math/math.hpp>
#include <script/script.hpp>
#include <sdl3/render/canvas.hpp>
#include <voxel/types.hpp>

#include "voxelia/commands/permissions.hpp"

namespace voxelia {

struct PlayerRef {
	ecs::Entity entity;
	std::string name;
	Role role = Role::Survival;
};

/// Sorties du jeu vers les clients. `to` nul : tous les joueurs.
class GameSink {
public:
	virtual ~GameSink() = default;
	virtual void Say(ecs::Entity to, std::string_view text, sdl3::Color color) = 0;
	virtual void Sound(std::string_view sound, const math::FVector3 &at, float volume) = 0;
	virtual void Ambient(ecs::Entity to, std::string_view sound, float volume, std::string_view channel, bool loop, float fadeIn, float fadeOut, bool music) = 0;
	virtual void StopAmbient(ecs::Entity to, std::string_view channel, float fadeOut) = 0;
	virtual void Particles(const math::IVec3 &at, voxel::BlockId block, int count, float speed, float size, float life) = 0;
	virtual void OpenUi(ecs::Entity to, std::string_view kind, const script::Value &spec) = 0;
	virtual void CloseUi(ecs::Entity to) = 0;
	virtual void Highlight(ecs::Entity to, std::string_view id, const math::FVector3 &min, const math::FVector3 &max, sdl3::Color color) = 0; // couleur transparente : effacer
	virtual void Swing(const math::IVec3 &root, voxel::BlockId from, uint8_t orient) = 0;
	virtual void Gesture(ecs::Entity who, int gesture) = 0;
	virtual void PostEffect(ecs::Entity to, std::string_view name, float strength) = 0;
};

/// Opérations d'un serveur : le texte rendu dit ce qui a été fait, ou pourquoi pas.
class ServerControl {
public:
	enum class Op : uint8_t {
		Kick, Ban, BanIp, Pardon, PardonIp, BanList, WhitelistAdd, WhitelistRemove, WhitelistOn, WhitelistOff, WhitelistList, SetRole, Accounts, AccountInfo,
		Mute, Unmute, Stop, CancelStop, Restart, Save, Backup, Backups, Stats, SetProperty, GetProperty, Properties, RolePassword, SetPassword, KickAll, History,
	};
	virtual ~ServerControl() = default;
	virtual std::string Run(Op op, const std::vector<std::string> &args, std::string_view by) = 0;
	/// Arrêt, maintenance… : nom affiché du serveur.
	[[nodiscard]] virtual std::string ServerName() const = 0;
};

/// Actions du joueur local vers le serveur.
class ClientLink {
public:
	virtual ~ClientLink() = default;
	virtual void Craft(std::string_view recipe) = 0;
	virtual void InventoryChanged() = 0; // l'inventaire local a été réarrangé
	virtual void SlotsChanged(const script::Value &items) = 0;
	virtual void SlotsClosed() = 0;
	virtual void FormSubmit(std::string_view form, const script::Value &values) = 0;
	virtual void FormClosed(std::string_view form) = 0;
	virtual void Command(std::string_view line) = 0; // commande ou message de discussion
	virtual void DropItem(uint32_t item, int count) = 0;
	[[nodiscard]] virtual std::string PlayerName() const = 0;
	[[nodiscard]] virtual std::string ServerName() const = 0;
	[[nodiscard]] virtual Role PlayerRole() const = 0;
	[[nodiscard]] virtual const std::vector<std::string> &Commands() const = 0; // commandes permises
};

} // namespace voxelia
