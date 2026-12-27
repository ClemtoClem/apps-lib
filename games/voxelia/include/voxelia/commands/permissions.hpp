#pragma once
// Rôles des joueurs et autorisations : qui peut lancer quelle commande et faire quelle action.
// Chaque commande a des rôles autorisés par défaut et un état « activée ». L'administrateur change les
// deux ; seuls les changements sont enregistrés (permissions.json du monde).
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace voxelia {

/// Du moins au plus puissant.
enum class Role : uint8_t { Visitor, Survival, Creative, Developer, Admin, Count };
inline constexpr size_t kRoleCount = size_t(Role::Count);

/// Ensemble de rôles (un bit par rôle).
using RoleMask = uint8_t;
[[nodiscard]] constexpr RoleMask MaskOf(Role r) noexcept { return RoleMask(1u << uint8_t(r)); }
inline constexpr RoleMask kEveryone = 0x1F;
inline constexpr RoleMask kPlayers = 0x1E;	 // tous sauf le visiteur
inline constexpr RoleMask kBuilders = 0x1C;	 // créatif, développeur, administrateur
inline constexpr RoleMask kDevelopers = 0x18; // développeur, administrateur
inline constexpr RoleMask kAdmins = 0x10;

[[nodiscard]] std::string_view RoleId(Role r) noexcept;	   // « admin »
[[nodiscard]] std::string_view RoleLabel(Role r) noexcept; // clé i18n du nom
[[nodiscard]] std::string_view RoleHelp(Role r) noexcept;  // clé i18n de ce que le rôle permet
/// Les mêmes, à traduire par le lecteur (`i18n::Msg`) : messages, réponses de commandes, journaux.
[[nodiscard]] std::string RoleText(Role r);
[[nodiscard]] std::string RoleHelpText(Role r);
[[nodiscard]] std::optional<Role> ParseRole(std::string_view text) noexcept;
/// Mode de jeu d'un rôle : 0 survie, 1 créatif, 2 visiteur (regarde sans toucher).
[[nodiscard]] int RoleGameMode(Role r) noexcept;
/// Rôles d'un masque (ids), séparés par des virgules ; « tout le monde » ou « personne » : à traduire par le lecteur (`i18n::Msg`).
[[nodiscard]] std::string MaskText(RoleMask mask);

/// Actions réglables comme des commandes (« action.build »…).
struct AbilityInfo {
	std::string_view id, label, description; // libellé et description : clés i18n
	RoleMask roles;
};
[[nodiscard]] std::span<const AbilityInfo> Abilities() noexcept;

class Permissions {
public:
	struct Rule {
		std::optional<RoleMask> roles;
		std::optional<bool> enabled;
	};
	/// Défauts d'une commande ou d'une action (enregistrés au démarrage).
	void Declare(std::string id, RoleMask roles, bool cheat = false);
	[[nodiscard]] bool Known(std::string_view id) const { return m_defaults.contains(id); }

	[[nodiscard]] RoleMask Roles(std::string_view id) const;
	[[nodiscard]] RoleMask DefaultRoles(std::string_view id) const;
	/// Activée par l'administrateur (indépendamment des triches).
	[[nodiscard]] bool Enabled(std::string_view id) const;
	[[nodiscard]] bool IsCheat(std::string_view id) const;
	/// Coupée parce que les triches le sont.
	[[nodiscard]] bool BlockedByCheats(std::string_view id) const { return !cheats && IsCheat(id); }
	/// Activée, et permise à ce rôle.
	[[nodiscard]] bool Allowed(std::string_view id, Role role) const;
	[[nodiscard]] bool Modified(std::string_view id) const { return m_rules.contains(id); }

	void SetRoles(std::string_view id, RoleMask mask);
	void SetEnabled(std::string_view id, bool on);
	void Reset(std::string_view id);
	void ResetAll() { m_rules.clear(), ++m_revision; }
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }

	void Load(const std::filesystem::path &file);
	bool Save() const;
	[[nodiscard]] std::string ToJson() const;
	void FromJson(std::string_view json);

	bool cheats = true; // « commandes et triche » du monde ou du serveur

private:
	struct Default {
		RoleMask roles = kEveryone;
		bool cheat = false;
	};
	/// Garde l'essentiel : `perm` et `help` restent toujours utilisables par un administrateur.
	[[nodiscard]] static bool Protected(std::string_view id) noexcept { return id == "perm" || id == "help"; }
	std::map<std::string, Default, std::less<>> m_defaults;
	std::map<std::string, Rule, std::less<>> m_rules;
	std::filesystem::path m_file;
	uint64_t m_revision = 0;
};

} // namespace voxelia
