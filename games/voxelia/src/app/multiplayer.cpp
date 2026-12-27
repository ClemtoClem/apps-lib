// Écrans du jeu en réseau (voir multiplayer.hpp).
#include <algorithm>
#include <format>

#include <ui/i18n.hpp>
#include <ui/icons.hpp>
#include <ui/retained.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/app/multiplayer.hpp"

namespace voxelia {

namespace {

using MI = ui::icons::MaterialIcons;
[[nodiscard]] char32_t Icon(MI i) { return ui::icons::Codepoint(i); }

[[nodiscard]] std::vector<std::string> RoleNames() {
	std::vector<std::string> out;
	for (size_t i = 0; i < kRoleCount; ++i)
		out.emplace_back(ui::Tr(RoleLabel(Role(i))));
	return out;
}

[[nodiscard]] std::string AddressText(std::string_view host, uint16_t port) {
	const bool v6 = host.find(':') != std::string_view::npos;
	return port == net::kDefaultPort && !v6 ? std::string(host) : std::format("{}{}{}:{}", v6 ? "[" : "", host, v6 ? "]" : "", port);
}

void Open(App &app) {
	MultiplayerState &m = app.multiplayer;
	if (m.loaded)
		return;
	m.loaded = true;
	m.saved = net::LoadServers(app.ServerListFile());
	if (m.name.empty())
		m.name = app.settings.playerName;
}

/// Remplit le formulaire avec un serveur de la liste.
void Pick(App &app, std::string_view host, uint16_t port) {
	app.multiplayer.address = AddressText(host, port);
	app.multiplayer.problem.clear();
	app.formsDirty = true;
}

void Connect(App &app) {
	MultiplayerState &m = app.multiplayer;
	net::JoinRequest r;
	if (!net::ValidName(m.name))
		m.problem = "ui.pseudo.validation";
	else if (!net::ParseAddress(m.address, r.host, r.port))
		m.problem = "net.error.address_example";
	else
		m.problem.clear();
	if (!m.problem.empty()) {
		app.formsDirty = true;
		return;
	}
	r.name = m.name;
	r.role = Role(std::clamp(m.role, 0, int(kRoleCount) - 1));
	r.skin = app.settings.playerSkin;
	r.accountPassword = std::exchange(m.accountPassword, {}); // les mots de passe ne sont pas gardés
	r.rolePassword = std::exchange(m.rolePassword, {});
	if (app.settings.playerName != m.name) {
		app.settings.playerName = m.name;
		app.settings.Save(app.settingsFile);
	}
	app.Join(std::move(r));
}

void SaveServer(App &app) {
	MultiplayerState &m = app.multiplayer;
	net::SavedServer s;
	if (!net::ParseAddress(m.address, s.host, s.port)) {
		m.problem = "net.error.address_unreadable";
	} else {
		s.label = m.address;
		if (m.lan)
			for (const net::ServerBeacon &b : m.lan->Found())
				if (b.address == s.host && b.port == s.port)
					s.label = b.name;
		s.name = m.name;
		s.role = Role(std::clamp(m.role, 0, int(kRoleCount) - 1));
		std::erase_if(m.saved, [&](const net::SavedServer &o) { return o.host == s.host && o.port == s.port; });
		m.saved.insert(m.saved.begin(), std::move(s));
		(void)net::SaveServers(app.ServerListFile(), m.saved);
		m.problem.clear();
	}
	app.formsDirty = true;
}

ui::WidgetBuilder Field(std::string_view title, ui::WidgetBuilder control) {
	return ui::Column().Gap(3).Children({ui::Label(title).Class("muted").FontSize(12), std::move(control)});
}

ui::WidgetBuilder SavedList(App &app) {
	MultiplayerState &m = app.multiplayer;
	ui::WidgetBuilder list = ui::Column().Gap(4);
	if (m.saved.empty())
		list.Child(ui::EmptyState(Icon(MI::DNS), ui::Tr("net.no.saved.server"), ui::Tr("net.enter.an.address.on.the.right.then.save")));
	for (size_t i = 0; i < m.saved.size(); ++i) {
		const net::SavedServer s = m.saved[i];
		list.Child(ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
			ui::MenuButton(s.label, std::format("{} · {}", AddressText(s.host, s.port), ui::Tr(RoleLabel(s.role))), Icon(MI::DNS)).Id(std::format("multi.saved.{}", i)).Grow().OnClick([&app, s] {
				app.multiplayer.role = int(s.role);
				if (!s.name.empty())
					app.multiplayer.name = s.name;
				Pick(app, s.host, s.port);
			}),
			ui::ToolButton(Icon(MI::DELETE)).Tooltip(std::string(ui::Tr("ui.remove.from.list"))).OnClick([&app, i] {
				auto &saved = app.multiplayer.saved;
				if (i < saved.size())
					saved.erase(saved.begin() + ptrdiff_t(i));
				(void)net::SaveServers(app.ServerListFile(), saved);
				app.formsDirty = true;
			}),
		}));
	}
	return list;
}

ui::WidgetBuilder LanList(App &app) {
	ui::WidgetBuilder list = ui::Column().Gap(4);
	const auto *lan = app.multiplayer.lan.get();
	if (!lan || lan->Found().empty()) {
		list.Child(ui::EmptyState(Icon(MI::LAN), ui::Tr("net.no.server.on.the.network"), ui::Tr("ui.search.continues.automatically")));
		return list;
	}
	for (size_t i = 0; i < lan->Found().size(); ++i) {
		const net::ServerBeacon b = lan->Found()[i];
		list.Child(ui::MenuButton(b.name, std::format("{} · {}{}", AddressText(b.address, b.port), i18n::Fmt("net.lan.players", b.players, b.maxPlayers), b.motd.empty() ? "" : " · " + b.motd),
								  Icon(b.whitelist ? MI::LOCK : MI::LAN))
					   .Id(std::format("multi.lan.{}", i))
					   .OnClick([&app, b] { Pick(app, b.address, b.port); }));
	}
	return list;
}

} // namespace

ui::WidgetBuilder BuildMultiplayerModal(App &app) {
	Open(app);
	MultiplayerState &m = app.multiplayer;
	ui::WidgetBuilder left = ui::Column().Class("page").Gap(14).Children({
		ui::Column().Gap(6).Children({ui::Section(ui::Tr("net.my.servers"), Icon(MI::DNS)), ui::Column().Class("card").Child(SavedList(app))}),
		ui::Column().Gap(6).Children({ui::Section(ui::Tr("net.on.local.network"), Icon(MI::LAN)), ui::Column().Class("card").Child(LanList(app))}),
	});
	ui::WidgetBuilder form = ui::Column().Class("card").Gap(10).Children({
		Field(ui::Tr("net.server.address"), ui::LineEdit().Id("multi.address").Bind(m.address).Placeholder("192.168.1.20:25650").OnSubmit([&app] { Connect(app); })),
		Field(ui::Tr("ui.username"), ui::LineEdit().Id("multi.name").Bind(m.name).Placeholder(std::string(ui::Tr("ui.username_placeholder"))).OnSubmit([&app] { Connect(app); })),
		Field(ui::Tr("net.account_password"), ui::LineEdit().Id("multi.password").Bind(m.accountPassword).Password().Placeholder(std::string(ui::Tr("ui.optional.protects.your.username"))).OnSubmit([&app] { Connect(app); })),
		Field(ui::Tr("net.join.as"), ui::ComboBox().Id("multi.role").Options(RoleNames()).FitWidth().MinWidth(150.f).MaxWidth(340.f).Bind(m.role)),
		ui::Label(ui::Tr(RoleHelp(Role(std::clamp(m.role, 0, int(kRoleCount) - 1))))).Id("multi.rolehelp").Class("muted").FontSize(12).WordWrap().Height(52),
		Field(ui::Tr("net.role.password"), ui::LineEdit().Id("multi.rolepassword").Bind(m.rolePassword).Password().Placeholder(std::string(ui::Tr("net.if.the.server.requires.one"))).OnSubmit([&app] { Connect(app); })),
	});
	if (!m.problem.empty())
		form.Child(ui::Label(ui::Tr(m.problem)).Color(app.Ui().Style().danger).FontSize(13).WordWrap());
	return ui::Modal().Title(std::string(ui::Tr("ui.menu.multiplayer"))).Id("multiplayer").OnClose([&app] { app.screen = Screen::Main; }).Width(1000).Height(640)
		.Child(ui::Column().Gap(10).Children({
			ui::Row().Gap(16).Grow().Children({ui::Scroll().Grow().Child(std::move(left)), ui::Scroll().Width(380).Child(std::move(form))}),
			ui::Separator(),
			ui::Row().Class("footer").Gap(8).AlignItems(ui::Align::Center).Children({
				ui::Button(ui::Tr("net.manage.my.servers")).Id("multi.manage").OnClick([&app] { app.OpenServers(); }),
				ui::Spacer(),
				ui::Button(ui::Tr("ui.action.close")).OnClick([&app] { app.screen = Screen::Main; }),
				ui::Button(ui::Tr("ui.action.save")).Id("multi.save").OnClick([&app] { SaveServer(app); }),
				ui::PrimaryButton(ui::Tr("ui.action.connect")).Id("multi.join").OnClick([&app] { Connect(app); }),
			}),
		}));
}

ui::WidgetBuilder BuildConnectingModal(App &app) {
	const bool closed = !app.client || app.client->GetStage() == net::Client::Stage::Closed;
	auto back = [&app] {
		app.client.reset();
		app.screen = Screen::Multiplayer;
	};
	ui::WidgetBuilder body = ui::Column().Gap(12).Children({
		ui::Label(app.client ? app.client->Status() : std::string(ui::Tr("net.disconnected"))).Id("connect.status").WordWrap(),
	});
	if (!closed)
		body.Child(ui::ProgressBar().Indeterminate());
	ui::WidgetBuilder buttons = ui::Row().Class("footer").Gap(8).Children({ui::Spacer(), ui::Button(ui::Tr(closed ? "net.connecting.back" : "ui.action.cancel")).Id("connect.back").OnClick(back)});
	if (closed && app.client)
		buttons.Child(ui::PrimaryButton(ui::Tr("ui.action.retry")).Id("connect.retry").OnClick(back).Hidden());
	body.Child(std::move(buttons));
	return ui::Modal().Title(std::string(ui::Tr(closed ? "net.connecting.ended" : "net.connecting.title"))).Id("connecting").OnClose(back).Width(480).Child(std::move(body));
}

ui::WidgetBuilder BuildRemotePauseModal(App &app) {
	std::string players;
	if (app.client)
		for (const auto &[name, role] : app.client->Players())
			players += std::format("{}{} ({})", players.empty() ? "" : ", ", name, ui::Tr(RoleLabel(role)));
	auto resume = [&app] {
		app.screen = Screen::Playing;
		app.CaptureMouse(true);
	};
	return ui::Modal().Title(std::string(ui::Tr("ui.pause"))).Id("pause").OnClose(resume).Width(460)
		.Child(ui::Column().Gap(6).Children({
			ui::Text(app.client ? i18n::Fmt("net.pause.server_role", app.client->ServerName(), ui::Tr(RoleLabel(app.game ? app.game->PlayerRole(app.game->Player()) : Role::Survival))) : std::string{}).Class("muted").FontSize(13),
			ui::Label(players).Class("muted").FontSize(13).WordWrap(),
			ui::MenuButton(ui::Tr("ui.resume"), ui::Tr("ui.the.game.continues.while.paused"), Icon(MI::PLAY_ARROW)).Id("pause.resume").OnClick(resume),
			ui::MenuButton(ui::Tr("ui.menu.settings"), ui::Tr("ui.graphics.controls.audio.interface"), Icon(MI::SETTINGS)).Id("pause.settings").OnClick([&app] {
				app.draft = app.settings;
				app.settingsReturn = Screen::Paused;
				app.screen = Screen::Settings;
			}),
			ui::MenuButton(ui::Tr("ui.menu.open_studio"), "F10", Icon(MI::VIEW_IN_AR)).Id("pause.studio").OnClick([&app] { app.OpenStudio(); }),
			ui::MenuButton(ui::Tr("net.my.servers"), "F9", Icon(MI::DNS)).Id("pause.servers").OnClick([&app] { app.OpenServers(); }),
			ui::MenuButton(ui::Tr("net.leave.server"), ui::Tr("net.your.character.is.kept.by.the.server"), Icon(MI::EXIT_TO_APP)).Id("pause.quit").OnClick([&app] { app.LeaveGame(); }),
		}));
}

void UpdateMultiplayer(App &app, double now) {
	MultiplayerState &m = app.multiplayer;
	if (app.screen != Screen::Multiplayer) {
		m.lan.reset(); // la recherche ne tourne que dans cet écran
	} else {
		if (!m.lan)
			m.lan = std::make_unique<net::LanSearch>();
		m.lan->Update(now);
		if (m.lan->Revision() != m.lanRevision) {
			m.lanRevision = m.lan->Revision();
			app.formsDirty = true;
		}
		if (ui::Widget w = app.formsUi->Find("multi.rolehelp"))
			w.SetText(std::string(ui::Tr(RoleHelp(Role(std::clamp(m.role, 0, int(kRoleCount) - 1))))));
	}
	if (app.screen == Screen::Connecting) {
		if (ui::Widget w = app.formsUi->Find("connect.status"); w && app.client)
			w.SetText(app.client->Status());
		const bool closed = !app.client || app.client->GetStage() == net::Client::Stage::Closed;
		if (closed != bool(app.formsUi->Find("connect.retry")))
			app.formsDirty = true;
	}
}

} // namespace voxelia
