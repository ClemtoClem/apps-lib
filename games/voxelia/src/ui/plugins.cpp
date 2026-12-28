// Voxelia — présentation des plugins (voir plugins.hpp).
#include <algorithm>
#include <format>

#include <i18n/i18n.hpp>
#include <ui/i18n.hpp>

#include "voxelia/ui/plugins.hpp"

namespace voxelia::style {

using State = voxel::PluginState;
using Kind = voxel::PluginKind;

std::string PluginKindLabel(const voxel::PluginInfo &p) { return std::string(ui::Tr(std::format("plugin.kind.{}", voxel::PluginKindId(p.kind, p.serverOnly)))); }

std::string PluginStateText(const std::vector<voxel::PluginInfo> &list, const voxel::PluginInfo &p) {
	const auto nameOf = [&](const std::string &id) {
		const auto it = std::ranges::find(list, id, &voxel::PluginInfo::id);
		return it == list.end() || it->name.empty() ? id : it->name;
	};
	switch (p.state) {
	case State::Active: {
		if (p.kind != Kind::Library)
			return std::string(ui::Tr("ui.plugins.state.enabled"));
		std::string users;
		for (const voxel::PluginInfo &q : list)
			if (q.enabled && (std::ranges::contains(q.dependencies, p.id) || std::ranges::contains(q.optionalDependencies, p.id)))
				users += (users.empty() ? "" : ", ") + nameOf(q.id);
		return users.empty() ? std::string(ui::Tr("ui.base.content.always.enabled")) : i18n::Fmt("plugin.state.used_by", users);
	}
	case State::Disabled: return std::string(ui::Tr("ui.plugins.state.disabled"));
	case State::Unused: return std::string(ui::Tr("plugin.state.unused"));
	case State::NotChosen: return std::string(ui::Tr("plugin.state.not_chosen"));
	case State::ServerOnly: return std::string(ui::Tr("plugin.state.server_only"));
	case State::MissingDependency: return i18n::Fmt("plugin.state.missing", p.blockedBy);
	case State::InactiveDependency: return i18n::Fmt("plugin.state.inactive", nameOf(p.blockedBy));
	case State::Cycle: return i18n::Fmt("plugin.state.cycle", nameOf(p.blockedBy));
	}
	return {};
}

sdl3::Color PluginStateColor(const ui::Theme &th, const voxel::PluginInfo &p) {
	switch (p.state) {
	case State::Active: return th.success;
	case State::MissingDependency:
	case State::Cycle: return th.danger;
	case State::InactiveDependency: return th.warning;
	default: return th.textDim;
	}
}

bool PluginSwitchable(const voxel::PluginInfo &p) {
	return p.kind != Kind::Library && p.state != State::ServerOnly && p.state != State::MissingDependency && p.state != State::Cycle;
}

ui::WidgetBuilder PluginSwitch(const std::vector<voxel::PluginInfo> &list, const voxel::PluginInfo &p, bool locked, std::string lockedHint, std::function<void(bool)> toggle) {
	if (p.kind == Kind::Library)
		return ui::Label(ui::Tr("plugin.automatic")).Class("muted").FontSize(12.f).Tooltip(PluginStateText(list, p));
	const bool usable = PluginSwitchable(p);
	std::string hint = !usable ? PluginStateText(list, p) : !lockedHint.empty() ? std::move(lockedHint) : std::string(ui::Tr(p.kind == Kind::Game ? "plugin.switch.game" : "studio.enable.or.disable.the.plugin"));
	return ui::Switch().Selected(p.enabled).Disabled(locked || !usable).Tooltip(std::move(hint)).OnClick([toggle = std::move(toggle), on = p.enabled] { toggle(!on); });
}

std::vector<PluginGroup> GroupPlugins(const std::vector<voxel::PluginInfo> &list) {
	std::vector<PluginGroup> groups{{"plugin.group.games", {}}, {"plugin.group.plugins", {}}, {"plugin.group.libraries", {}}};
	for (const voxel::PluginInfo &p : list)
		groups[p.kind == Kind::Game ? 0 : p.kind == Kind::Normal ? 1 : 2].plugins.push_back(&p);
	std::erase_if(groups, [](const PluginGroup &g) { return g.plugins.empty(); });
	return groups;
}

} // namespace voxelia::style
