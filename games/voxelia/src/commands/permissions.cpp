// Rôles et autorisations (voir permissions.hpp).
#include <algorithm>
#include <fstream>
#include <iterator>

#include <dataio/json.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/commands/permissions.hpp"

namespace voxelia {

namespace {
struct RoleInfo {
	std::string_view id, label, help;
	int mode;
};
constexpr RoleInfo kRoles[kRoleCount] = {
	{"visitor", "net.role.visitor", "world.watches.the.world.and.chats.without.touching.anything", 2},
	{"survival", "ui.survival.player", "ui.plays.survival.gathers.crafts.fights", 0},
	{"creative", "ui.creative.player", "ui.builds.freely.flies.has.all.blocks", 1},
	{"developer", "net.role.developer", "studio.builds.tests.plugins.runs.scripts", 1},
	{"admin", "net.role.administrator", "net.manages.the.server.players.and.permissions", 1},
};
} // namespace

std::string_view RoleId(Role r) noexcept { return kRoles[std::min(size_t(r), kRoleCount - 1)].id; }
std::string_view RoleLabel(Role r) noexcept { return kRoles[std::min(size_t(r), kRoleCount - 1)].label; }
std::string_view RoleHelp(Role r) noexcept { return kRoles[std::min(size_t(r), kRoleCount - 1)].help; }
std::string RoleText(Role r) { return i18n::Msg(RoleLabel(r)); }
std::string RoleHelpText(Role r) { return i18n::Msg(RoleHelp(r)); }
int RoleGameMode(Role r) noexcept { return kRoles[std::min(size_t(r), kRoleCount - 1)].mode; }

std::optional<Role> ParseRole(std::string_view text) noexcept {
	static constexpr std::pair<std::string_view, Role> kNames[] = {
		{"visiteur", Role::Visitor}, {"spectator", Role::Visitor}, {"survie", Role::Survival}, {"joueur", Role::Survival}, {"player", Role::Survival},
		{"créatif", Role::Creative}, {"creatif", Role::Creative}, {"dev", Role::Developer}, {"développeur", Role::Developer},  // i18n: noms de rôles acceptés en saisie
		{"developpeur", Role::Developer}, {"administrateur", Role::Admin}, {"op", Role::Admin},
	};
	for (size_t i = 0; i < kRoleCount; ++i)
		if (text == kRoles[i].id)
			return Role(i);
	for (const auto &[name, role] : kNames)
		if (text == name)
			return role;
	return std::nullopt;
}

std::string MaskText(RoleMask mask) {
	if ((mask & kEveryone) == kEveryone)
		return i18n::Msg("role.mask.everyone");
	std::string out;
	for (size_t i = 0; i < kRoleCount; ++i)
		if (mask & MaskOf(Role(i)))
			out += (out.empty() ? "" : ", ") + std::string(kRoles[i].id);
	return out.empty() ? i18n::Msg("role.mask.nobody") : out;
}

std::span<const AbilityInfo> Abilities() noexcept {
	static constexpr AbilityInfo kAbilities[] = {
		{"action.build", "action.build.label", "action.build.description", kPlayers},
		{"action.interact", "action.interact.label", "action.interact.description", kPlayers},
		{"action.attack", "action.attack.label", "action.attack.description", kPlayers},
		{"action.pvp", "action.pvp.label", "action.pvp.description", kPlayers},
		{"action.pickup", "action.pickup.label", "action.pickup.description", kPlayers},
		{"action.drop", "action.drop.label", "action.drop.description", kPlayers},
		{"action.chat", "action.chat.label", "action.chat.description", kEveryone},
		{"action.fly", "action.fly.label", "action.fly.description", RoleMask(kBuilders | MaskOf(Role::Visitor))},
	};
	return kAbilities;
}

void Permissions::Declare(std::string id, RoleMask roles, bool cheat) { m_defaults[std::move(id)] = {roles, cheat}; }

RoleMask Permissions::DefaultRoles(std::string_view id) const {
	const auto it = m_defaults.find(id);
	return it == m_defaults.end() ? kAdmins : it->second.roles;
}

RoleMask Permissions::Roles(std::string_view id) const {
	if (const auto it = m_rules.find(id); it != m_rules.end() && it->second.roles)
		return Protected(id) ? RoleMask(*it->second.roles | kAdmins) : *it->second.roles;
	return DefaultRoles(id);
}

bool Permissions::Enabled(std::string_view id) const {
	if (Protected(id))
		return true;
	const auto it = m_rules.find(id);
	return it == m_rules.end() || it->second.enabled.value_or(true);
}

bool Permissions::IsCheat(std::string_view id) const {
	const auto it = m_defaults.find(id);
	return it != m_defaults.end() && it->second.cheat;
}

bool Permissions::Allowed(std::string_view id, Role role) const { return Enabled(id) && !BlockedByCheats(id) && (Roles(id) & MaskOf(role)) != 0; }

void Permissions::SetRoles(std::string_view id, RoleMask mask) {
	m_rules[std::string(id)].roles = RoleMask(mask & kEveryone);
	++m_revision;
}

void Permissions::SetEnabled(std::string_view id, bool on) {
	if (Protected(id))
		return;
	m_rules[std::string(id)].enabled = on;
	++m_revision;
}

void Permissions::Reset(std::string_view id) {
	if (const auto it = m_rules.find(id); it != m_rules.end())
		m_rules.erase(it);
	++m_revision;
}

std::string Permissions::ToJson() const {
	dataio::NodePtr root = dataio::Node::MakeObject();
	for (const auto &[id, rule] : m_rules) {
		dataio::NodePtr o = dataio::Node::MakeObject();
		if (rule.roles) {
			dataio::NodePtr list = dataio::Node::MakeArray();
			for (size_t i = 0; i < kRoleCount; ++i)
				if (*rule.roles & MaskOf(Role(i)))
					list->Push(dataio::Node::MakeString(RoleId(Role(i))));
			o->Set("roles", std::move(list));
		}
		if (rule.enabled)
			o->Set("enabled", dataio::Node::MakeBool(*rule.enabled));
		root->Set(id, std::move(o));
	}
	return dataio::WriteJson(root, 2).CStr();
}

void Permissions::FromJson(std::string_view json) {
	m_rules.clear();
	++m_revision;
	auto parsed = dataio::ParseJson(json);
	if (!parsed || !parsed.Value()->IsObject())
		return;
	for (const auto &[id, o] : parsed.Value()->AsObject()) {
		Rule rule;
		if (const dataio::NodePtr roles = o->Get("roles"); roles && roles->IsArray()) {
			RoleMask mask = 0;
			for (const dataio::NodePtr &r : roles->AsArray())
				if (const auto role = ParseRole(r->AsString()))
					mask |= MaskOf(*role);
			rule.roles = mask;
		}
		if (const dataio::NodePtr on = o->Get("enabled"); on && on->IsBool())
			rule.enabled = on->AsBool(true);
		if (rule.roles || rule.enabled)
			m_rules[std::string(std::string_view(id))] = rule;
	}
}

void Permissions::Load(const std::filesystem::path &file) {
	m_file = file;
	std::ifstream in(file, std::ios::binary);
	FromJson(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
}

bool Permissions::Save() const {
	if (m_file.empty())
		return false;
	std::error_code ec;
	std::filesystem::create_directories(m_file.parent_path(), ec);
	// Écriture à côté puis remplacement : jamais de fichier à moitié écrit.
	const auto tmp = std::filesystem::path(m_file.string() + ".tmp");
	{
		std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
		out << ToJson();
		if (!out)
			return false;
	}
	std::filesystem::rename(tmp, m_file, ec);
	return !ec;
}

} // namespace voxelia
