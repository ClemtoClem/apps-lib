// Fenêtre « Serveurs » (voir window.hpp) : gestion des serveurs locaux dans une fenêtre à part.
#include "voxelia/servers/window.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <vector>

#include <core/hash.hpp>
#include <core/log.hpp>

#include <sdl3/render/image.hpp>
#include <ui/builder.hpp>
#include <ui/i18n.hpp>
#include <ui/icons.hpp>
#include <ui/retained.hpp>
#include <ui/ui.hpp>
#include <ui/window_frame.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/servers/manager.hpp"
#include "voxelia/ui/plugins.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia {

using MI = ui::icons::MaterialIcons;
using sdl3::Color;
using sdl3::Rgba;
namespace fs = std::filesystem;

namespace {

[[nodiscard]] char32_t Icon(MI i) { return ui::icons::Codepoint(i); }

[[nodiscard]] std::string_view StateText(servers::State st) {
	switch (st) {
	case servers::State::Stopped: return ui::Tr("server.state.stopped");
	case servers::State::Starting: return ui::Tr("server.state.starting");
	case servers::State::Running: return ui::Tr("server.state.running");
	case servers::State::Stopping: return ui::Tr("server.state.stopping");
	case servers::State::Failed: return ui::Tr("server.state.failed");
	}
	return "?";
}

[[nodiscard]] Color StateColor(servers::State st, const ui::Theme &th) {
	switch (st) {
	case servers::State::Running: return th.success;
	case servers::State::Starting:
	case servers::State::Stopping: return th.warning;
	case servers::State::Failed: return th.danger;
	default: return th.textDim;
	}
}

[[nodiscard]] std::string AddressText(uint16_t port) { return std::format("127.0.0.1:{}", port); }

[[nodiscard]] std::vector<std::string> RoleNames() {
	std::vector<std::string> out;
	for (size_t i = 0; i < kRoleCount; ++i)
		out.emplace_back(ui::Tr(RoleLabel(Role(i))));
	return out;
}

/// Couleur d'une ligne de console (commandes, erreurs, avertissements) : mots cherchés dans les langues du jeu.
[[nodiscard]] Color ConsoleColor(std::string_view l, const ui::Theme &th) {
	if (l.starts_with(">"))
		return th.accentHover;
	const std::string low = String(std::string(l)).ToLower();
	for (const char *w : {"erreur", "error", "échec", "impossible", "introuvable", "failed", "cannot", "not found", "エラー", "失敗", "できません", "見つかりません", "错误", "失败", "无法", "找不到"})  // i18n: mots cherchés, jamais affichés
		if (low.find(w) != std::string::npos)
			return Rgba(255, 140, 140);
	for (const char *w : {"attention", "avertissement", "warning", "ignoré", "ignored", "警告", "無視", "忽略"})  // i18n: mots cherchés, jamais affichés
		if (low.find(w) != std::string::npos)
			return Rgba(236, 190, 100);
	return th.text;
}

} // namespace

struct ServersWindow::Impl {
	explicit Impl(fs::path root, fs::path plugins) : manager(std::move(root), std::move(plugins)) {}

	sdl3::Window window;
	sdl3::Renderer renderer;
	sdl3::Canvas canvas;
	std::unique_ptr<ui::Context> ui;
	std::unique_ptr<ui::WindowChrome> chrome;
	std::unique_ptr<ui::Ui> page; // interface retenue (factory builder), reconstruite quand les données changent

	servers::Manager manager;
	std::string selected; // serveur sélectionné
	int tab = 0;		  // onglet actif
	bool creating = false;
	uint64_t dirty = 1; // +1 à chaque action (reconstruction)

	// Formulaire de création (valeurs liées par référence).
	servers::NewServer draft;
	std::string seedText, adminPassword, createProblem;

	// Textes du serveur sélectionné (commités par « Entrée »).
	std::string nameText, motdText, rulesText;
	std::string textInitFor;

	// Console + commande.
	std::string commandLine;

	// « Jouer » : rôle choisi pour se connecter en propriétaire.
	int joinRole = int(Role::Survival);

	// Mots de passe des rôles (jamais relus : saisis puis effacés).
	std::array<std::string, kRoleCount> rolePasswords{};

	std::string screenshot;
	int screenshotDelay = 0;
	uint64_t titleVersion = 0; // traductions du titre donné au système
};

ServersWindow::ServersWindow(App &app) : m_app(app) {}

ServersWindow::~ServersWindow() { Close(); }

sdl3::WindowID ServersWindow::WindowId() const noexcept { return m_window ? m_window->GetId() : 0; }

void ServersWindow::Raise() {
	if (m_window)
		m_window->Raise();
}

bool ServersWindow::Open() {
	if (m_impl) {
		Raise();
		return true;
	}
	auto impl = std::make_unique<Impl>(m_app.opt.data / "servers", m_app.opt.plugins);
	auto window = sdl3::Window::Create(String(ui::Tr("server.window.title")), 1180, 760,
									   sdl3::windowFlags::RESIZABLE | sdl3::windowFlags::HIGH_PIXEL_DENSITY | sdl3::windowFlags::BORDERLESS);
	if (!window) {
		core::log::Error("serveurs : {}", window.Error());
		return false;
	}
	impl->window = std::move(window.Value());
	auto renderer = sdl3::Renderer::CreateOnGpuDevice(m_app.Device().Get(), impl->window);
	if (!renderer) {
		core::log::Error("serveurs : {}", renderer.Error());
		return false;
	}
	impl->renderer = std::move(renderer.Value());
	impl->renderer.SetVSync(sdl3::Renderer::VSync(1));
	const float scale = impl->window.DisplayScale();
	if (!impl->canvas.Init(impl->renderer, sdl3::DefaultFontSet(), (scale > 0 ? scale : 1.f) * m_app.settings.uiScale))
		return false;
	impl->ui = std::make_unique<ui::Context>(impl->canvas, m_app.Events());
	impl->ui->Style() = style::Theme();
	impl->ui->Style().rowHeight = 28;
	impl->ui->SetWindow(impl->window.GetId());
	impl->chrome = std::make_unique<ui::WindowChrome>(impl->window.Get());
	// Interface retenue (factory builder + feuille CSS + i18n), filtrée sur cette fenêtre.
	impl->page = std::make_unique<ui::Ui>(impl->canvas, m_app.Events());
	impl->page->SetImmediateContext(impl->ui.get());
	style::Apply(*impl->page, style::Theme());
	impl->page->SetTranslator(&ui::I18n());
	impl->page->SetWindow(impl->window.GetId());
	m_window = &impl->window;
	m_window->StartTextInput();
	m_closeBindingId = m_app.Events().Bind(sdl3::EventType::WINDOW_CLOSE_REQUESTED, [this](const sdl3::Event &ev) {
		if (m_window && ev.Window().windowID == m_window->GetId())
			m_closeRequested = true;
	});
	m_impl = std::move(impl);
	return true;
}

void ServersWindow::Close() {
	if (!m_impl)
		return;
	if (m_closeBindingId) {
		m_app.Events().Unbind(m_closeBindingId);
		m_closeBindingId = 0;
	}
	m_closeRequested = false;
	if (m_window)
		m_window->StopTextInput();
	m_impl.reset();
	m_window = nullptr;
}

void ServersWindow::RequestScreenshot(std::string path, int delayFrames) {
	if (!m_impl)
		return;
	m_impl->screenshot = std::move(path);
	m_impl->screenshotDelay = delayFrames;
}

void ServersWindow::Frame(float dt) {
	if (m_closeRequested) {
		Close();
		return;
	}
	if (!m_impl)
		return;
	Impl &s = *m_impl;
	App &app = m_app;

	s.manager.Update(double(sdl3::GetTicksMS()) / 1000.0);
	if (!s.selected.empty() && !s.manager.Find(s.selected))
		s.selected.clear();
	// Sélection par défaut : le premier serveur (évite un panneau de détail vide).
	if (s.selected.empty() && !s.manager.All().empty())
		s.selected = s.manager.All().front()->id;
	// Textes du serveur sélectionné : posés une fois (pas de réinitialisation pendant la saisie).
	if (s.textInitFor != s.selected) {
		s.textInitFor = s.selected;
		if (servers::Server *srv = s.manager.Find(s.selected)) {
			s.nameText = srv->config.name;
			s.motdText = srv->config.motd;
			s.rulesText = srv->config.rules;
		} else {
			s.nameText.clear();
			s.motdText.clear();
			s.rulesText.clear();
		}
	}

	// Signature des données affichées : reconstruction seulement si elle change (l'état des
	// widgets — saisie en cours, onglets — est conservé entre deux images).
	uint64_t key = 1469598103934665603ull;
	const auto mix = [&](uint64_t v) { key = key * 1099511628211ull ^ v; };
	for (const auto &ptr : s.manager.All()) {
		mix(core::HashString(ptr->id));
		mix(uint64_t(ptr->state));
		for (const servers::PlayerStat &p : ptr->stats.players) {
			mix(core::HashString(p.name));
			mix(uint64_t(p.role));
		}
	}
	mix(core::HashString(s.selected));
	mix(uint64_t(s.tab));
	mix(uint64_t(s.creating));
	mix(s.dirty);
	mix(i18n::I18n().Version());
	if (s.titleVersion != i18n::I18n().Version()) {
		s.titleVersion = i18n::I18n().Version();
		s.window.SetTitle(String(ui::Tr("server.window.title")));
	}

	const ui::Theme th = style::Theme();

	s.page->Rebuild(key, [&]() -> ui::WidgetBuilder {
		servers::Server *srv = s.manager.Find(s.selected);

		auto stat = [](std::string_view label, std::string id) {
			return ui::Column().Class("srv-stat").Gap(2).Children({
				ui::Label(label).FontSize(11.f).Opacity(0.7f).Ellipsis(),
				ui::Text("—").Id(std::move(id)).FontSize(20.f).Bold().Ellipsis(),
			});
		};

		auto powerButtons = [&](servers::Server &sv) {
			const bool on = sv.Online();
			return ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
				ui::SuccessButton(ui::Tr("server.action.start")).Disabled(on || sv.state == servers::State::Starting).OnClick([&] {
					s.manager.Start(sv);
					++s.dirty;
				}),
				ui::Button(ui::Tr("server.action.stop")).Disabled(!on).OnClick([&] {
					s.manager.Stop(sv);
					++s.dirty;
				}),
				ui::Button(ui::Tr("server.action.restart")).Disabled(sv.state == servers::State::Starting).OnClick([&] {
					s.manager.Restart(sv);
					++s.dirty;
				}),
				ui::DangerButton(ui::Tr("server.action.force_stop")).Disabled(!on && sv.state != servers::State::Starting).OnClick([&] {
					s.manager.Kill(sv);
					++s.dirty;
				}),
				ui::ToolButton(Icon(MI::DELETE)).Tooltip(std::string(ui::Tr("server.action.trash"))).Disabled(on || sv.state == servers::State::Starting).OnClick([&] {
					(void)s.manager.Trash(sv);
					s.selected.clear();
					++s.dirty;
				}),
			});
		};

		auto serverCard = [&](servers::Server &sv) {
			const bool sel = sv.id == s.selected;
			ui::WidgetBuilder card = ui::Column().Gap(4).Class("srv-card").Padding(4);
			if (sel)
				card.Class("selected");
			card.Children({
				ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
					ui::Badge(std::string(StateText(sv.state)), StateColor(sv.state, th)),
					ui::Spacer(),
					ui::Label(sv.Online() ? i18n::TrN("server.players.count", int64_t(sv.stats.players.size())) : std::string{}).Class("muted").FontSize(12.f),
				}),
				ui::MenuButton(sv.config.name, AddressText(sv.config.port), Icon(MI::DNS)).OnClick([&] {
					s.selected = sv.id;
					s.tab = 0;
					++s.dirty;
				}),
			});
			return card;
		};

		ui::WidgetBuilder list = ui::Column().Gap(8);
		if (s.manager.All().empty())
			list.Child(ui::EmptyState(Icon(MI::DNS), ui::Tr("net.no.server"), ui::Tr("net.create.a.first.server.to.play.online")));
		for (const auto &ptr : s.manager.All())
			list.Child(serverCard(*ptr));

		ui::WidgetBuilder left = ui::Column().Width(340).Class("srv-side").Padding(12).Gap(10).Children({
			ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
				ui::Column().Grow().Gap(1).Children({
					ui::Heading(ui::Tr("net.local.servers")),
					ui::Label(i18n::TrN("server.local.count", int64_t(s.manager.All().size()))).Class("muted").FontSize(12.f),
				}),
				ui::PrimaryButton(ui::Tr("ui.action.create")).OnClick([&] {
					s.creating = true;
					s.draft = servers::NewServer{};
					s.seedText.clear();
					s.adminPassword.clear();
					s.createProblem.clear();
					++s.dirty;
				}),
			}),
			ui::Scroll().Grow().Child(std::move(list)),
		});

		// ── Détail du serveur sélectionné ──
		ui::WidgetBuilder detail;
		if (!srv) {
			detail = ui::Column().Grow().Class("srv-main").Padding(14).Gap(10).Children({
				ui::EmptyState(Icon(MI::DNS), ui::Tr("net.select.a.server"), ui::Tr("ui.or.create.it.with.the.create.button")),
			});
		} else {
			servers::Server &sv = *srv;
			ui::WidgetBuilder header = ui::Column().Class("srv-header").Padding(12).Gap(8).Children({
				ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({
					ui::Badge(std::string(StateText(sv.state)), StateColor(sv.state, th)),
					ui::Heading(sv.config.name).Grow(),
					powerButtons(sv),
				}),
				ui::Row().Gap(14).AlignItems(ui::Align::Center).Children({
					ui::Label(AddressText(sv.config.port)).Class("muted").FontSize(12.f),
					ui::Label(i18n::TrN("server.players.count_max", int64_t(sv.stats.players.size()), sv.config.maxPlayers)).Class("muted").FontSize(12.f),
					ui::Label(sv.config.motd).Class("muted").FontSize(12.f).Ellipsis().Grow(),
				}),
			});

			auto play = [&] {
				net::JoinRequest r;
				r.host = "127.0.0.1";
				r.port = sv.runtime.port;
				r.name = app.settings.playerName;
				r.skin = app.settings.playerSkin;
				r.role = Role(std::clamp(s.joinRole, 0, int(kRoleCount) - 1));
				r.ownerToken = sv.runtime.token; // serveur de cette machine : tous les rôles sont ouverts
				app.Join(std::move(r));
			};

			// Onglet 0 : vue d'ensemble (stats, jouer, console).
			auto overview = [&]() {
				ui::WidgetBuilder col = ui::Column().Grow().Gap(10);
				col.Child(ui::Row().Gap(10).Wrap().Children({
					stat(ui::Tr("server.stat.tps"), "stat.tps"),
					stat(ui::Tr("server.stat.frame_time"), "stat.ms"),
					stat(ui::Tr("server.stat.memory"), "stat.mem"),
					stat(ui::Tr("world.chunks"), "stat.chunks"),
					stat(ui::Tr("world.entities"), "stat.entities"),
					stat(ui::Tr("ui.players"), "stat.players"),
					stat(ui::Tr("server.stat.uptime"), "stat.uptime"),
				}));
				col.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
					ui::Label(ui::Tr("ui.play.as")).Class("muted").FontSize(12.f),
					ui::ComboBox().Options(RoleNames()).Bind(s.joinRole).FitWidth().MinWidth(150.f).MaxWidth(300.f),
					ui::PrimaryButton(ui::Tr("ui.menu.play")).Disabled(!sv.Online()).OnClick([&] { play(); }),
					ui::Spacer(),
					ui::Label(i18n::Localize(sv.problem)).Color(th.danger).FontSize(12.f).Ellipsis(),
				}));
				if (!sv.Online() && sv.console.empty()) {
					// Serveur arrêté : panneau d'accueil avec l'action principale.
					col.Child(ui::Column().Class("srv-console").Padding(24).Grow().AlignItems(ui::Align::Center).Gap(12).Children({
						ui::Spacer(),
						ui::Label(ui::Tr("net.server.is.stopped")).FontSize(20.f).Bold(),
						ui::Label(ui::Tr("world.start.it.to.play.online.and.see.its.console.players.and"))
							.Class("muted").FontSize(13.f).WordWrap().MaxWidth(460.f),
						ui::SuccessButton(ui::Tr("net.start.server")).OnClick([&] {
							s.manager.Start(sv);
							++s.dirty;
						}),
						ui::Spacer(),
					}));
					return col;
				}
				col.Child(ui::Column().Class("srv-console").Padding(8).Grow().Gap(6).Children({
					ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
						ui::Label(ui::Tr("studio.console")).Class("muted").FontSize(12.f),
						ui::Spacer(),
						ui::Badge(sv.Online() ? ui::Tr("net.connected.2") : ui::Tr("ui.stopped"), sv.Online() ? th.success : th.textDim),
					}),
					ui::Custom([&s, th](sdl3::Canvas &c, const sdl3::FRect &r) {
						servers::Server *running = s.manager.Find(s.selected);
						if (!running)
							return;
						if (running->console.empty()) {
							c.TextCentered(r, ui::Tr(running->Online() ? "server.console.empty" : "server.console.stopped"), th.textDim, 13);
							return;
						}
						const float lh = 17.f;
						const int fit = std::max(1, int(r.h / lh));
						const auto &lines = running->console;
						const int shown = std::min<int>(int(lines.size()), fit);
						const size_t start = lines.size() - size_t(shown);
						float y = std::max(r.y + 2.f, r.Bottom() - float(shown) * lh - 2.f);
						for (size_t i = start; i < lines.size() && y < r.Bottom(); ++i, y += lh)
							c.Text(r.x + 8, y, lines[i], ConsoleColor(lines[i], th), 13, sdl3::CanvasFont::Mono);
					}).Grow(),
					ui::Row().Gap(6).Children({
						ui::LineEdit().Bind(s.commandLine).Placeholder(std::string(ui::Tr("server.console.placeholder"))).Grow().OnSubmit([&] {
							if (servers::Server *running = s.manager.Find(s.selected)) {
								s.manager.Command(*running, s.commandLine);
								s.commandLine.clear();
							}
						}),
						ui::Button(ui::Tr("ui.send")).OnClick([&] {
							if (servers::Server *running = s.manager.Find(s.selected)) {
								s.manager.Command(*running, s.commandLine);
								s.commandLine.clear();
							}
						}),
					}),
				}));
				return col;
			};

			// Onglet 1 : joueurs.
			auto players = [&]() {
				ui::WidgetBuilder body = ui::Column().Class("page").Gap(12);
				body.Child(ui::Section(ui::Tr("net.connected"), Icon(MI::PEOPLE)));
				if (sv.stats.players.empty())
					body.Child(ui::Label(ui::Tr("ui.nobody.yet")).Class("muted").FontSize(13.f));
				for (const servers::PlayerStat &p : sv.stats.players) {
					body.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
						ui::Label(p.name).Grow().FontSize(13.f),
						ui::Badge(std::string(ui::Tr(RoleLabel(p.role))), th.info),
						ui::Label(std::format("{} · {}", i18n::Fmt("server.player.ping", int(p.ping)), p.position)).Class("muted").FontSize(12.f),
						ui::Button(ui::Tr("server.action.kick")).Class("small").Disabled(!sv.Online()).OnClick([&, name = p.name] {
							s.manager.Command(sv, std::format("/kick {}", name));
							++s.dirty;
						}),
						ui::DangerButton(ui::Tr("server.action.ban")).Class("small").Disabled(!sv.Online()).OnClick([&, name = p.name] {
							s.manager.Command(sv, std::format("/ban {}", name));
							++s.dirty;
						}),
					}));
				}
				body.Child(ui::Section(ui::Tr("net.known.accounts"), Icon(MI::ACCOUNT_CIRCLE)));
				if (sv.accounts.All().empty())
					body.Child(ui::Label(ui::Tr("net.no.registered.account")).Class("muted").FontSize(13.f));
				for (auto &[lowerName, acc] : sv.accounts.All()) {
					body.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
						ui::Label(acc.name).Grow().FontSize(13.f),
						ui::ComboBox().Options(RoleNames()).SelectedIndex(int(acc.role)).FitWidth().MinWidth(150.f).MaxWidth(300.f).Disabled(sv.Online()).OnIndexChanged([&, name = lowerName](int idx) {
							if (servers::Server *s2 = s.manager.Find(s.selected))
								if (net::Account *a = s2->accounts.Find(name))
									a->role = Role(std::clamp(idx, 0, int(kRoleCount) - 1));
							s.manager.SaveAccounts(sv);
							++s.dirty;
						}),
						ui::Badge(acc.banned ? ui::Tr("net.banned") : (acc.whitelisted ? ui::Tr("net.whitelisted") : ui::Tr("ui.open")),
								  acc.banned ? th.danger : (acc.whitelisted ? th.success : th.textDim)),
						ui::Label(i18n::Fmt("server.account.hours", int(acc.playSeconds / 3600.0))).Class("muted").FontSize(12.f),
					}));
				}
				return body;
			};

			// Onglet 2 : commandes et autorisations.
			auto commands = [&]() {
				ui::WidgetBuilder body = ui::Column().Class("page").Gap(10);
				body.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
					ui::Switch().Selected(sv.config.cheats).OnClick([&] {
						s.manager.SetProperty(sv, "cheats", sv.config.cheats ? "false" : "true");
						++s.dirty;
					}),
					ui::Label(ui::Tr("ui.commands.and.cheats")).Grow().FontSize(13.f),
					ui::Button(ui::Tr("ui.action.reset_all")).Disabled(sv.Online()).OnClick([&] {
						s.manager.ResetCommand(sv, "all");
						++s.dirty;
					}),
				}));
				static constexpr std::string_view kShort[] = {"server.role_short.visitor", "server.role_short.survival", "server.role_short.creative", "server.role_short.developer", "server.role_short.admin"};
				std::string lastCategory;
				for (const servers::CommandRow &row : sv.commands) {
					if (row.category != lastCategory) {
						lastCategory = row.category;
						body.Child(ui::Section(i18n::Localize(lastCategory), Icon(MI::TUNE)));
					}
					ui::WidgetBuilder boxes = ui::Row().Gap(2);
					for (size_t i = 0; i < kRoleCount; ++i) {
						const Role role = Role(i);
						const RoleMask bit = MaskOf(role);
						boxes.Child(ui::Checkbox(std::string(ui::Tr(kShort[i])))
										.Selected((row.roles & bit) != 0)
										.Tooltip(std::string(ui::Tr(RoleLabel(role))))
										.OnClick([&, id = row.id, mask = row.roles, bit] {
											s.manager.SetCommandRoles(sv, id, mask ^ bit);
											++s.dirty;
										}));
					}
					ui::WidgetBuilder line = ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
						ui::Column().Grow().Gap(1).Children({
							ui::Label(row.id).FontSize(13.f).Class("key"),
							ui::Label(std::format("{} {}", i18n::Localize(row.usage), row.blocked ? ui::Tr("ui.disabled.by.cheats") : "")).Class("muted").FontSize(11.f).Ellipsis(),
						}),
						boxes,
						ui::Switch().Selected(row.enabled).Tooltip(std::string(ui::Tr("ui.enabled.disabled"))).OnClick([&, id = row.id] {
							s.manager.SetCommandEnabled(sv, id, !row.enabled);
							++s.dirty;
						}),
						row.modified ? ui::ToolButton(Icon(MI::REPLAY)).Tooltip(std::string(ui::Tr("ui.action.reset"))).OnClick([&, id = row.id] {
							s.manager.ResetCommand(sv, id);
							++s.dirty;
						}) : ui::WidgetBuilder(ui::Box().Width(30)),
					});
					body.Child(std::move(line));
				}
				return body;
			};

			// Onglet 3 : paramètres.
			auto settings = [&]() {
				// Chaque valeur est suivie du bouton qui lui rend celle par défaut (grisé quand elle l'a déjà).
				static const net::ServerConfig defaults;
				constexpr float kResetW = 28.f;
				auto withReset = [&](ui::WidgetBuilder control, const char *propKey, bool isDefault) {
					return ui::Row().Gap(6).AlignItems(ui::Align::Center).Justify(ui::Justify::End).Children({std::move(control),
						ui::ToolButton(Icon(MI::RESTART_ALT)).Id(std::format("property.{}.reset", propKey)).Width(kResetW).Height(kResetW).Disabled(isDefault)
							.Tooltip(std::string(ui::Tr("ui.plugins.setting_reset"))).OnClick([&, propKey] {
								s.manager.SetProperty(sv, propKey, defaults.Get(propKey).value_or(""));
								++s.dirty;
							})});
				};
				auto num = [&](const char *propKey, const math::I32Parameter &p, int cur) {
					return withReset(ui::SpinBox(p.Float()).Value(float(cur)).Width(120.f).Height(kResetW).OnChange([&, propKey](float v) {
						s.manager.SetProperty(sv, propKey, std::to_string(int(std::lround(v))));
						++s.dirty;
					}), propKey, cur == p.value);
				};
				auto flag = [&](const char *propKey, bool cur) {
					return withReset(ui::Switch().Selected(cur).OnClick([&, propKey, cur] {
						s.manager.SetProperty(sv, propKey, cur ? "false" : "true");
						++s.dirty;
					}), propKey, defaults.Get(propKey) == (cur ? "true" : "false"));
				};
				auto text = [](ui::WidgetBuilder control) { // sans valeur par défaut : aligné sur les autres
					return ui::Row().Gap(6).AlignItems(ui::Align::Center).Justify(ui::Justify::End).Children({std::move(control), ui::Box().Width(kResetW)});
				};
				auto row = [](std::string_view title, std::string_view desc, ui::WidgetBuilder control) {
					return ui::SettingRow(title, desc).Child(std::move(control));
				};
				ui::WidgetBuilder body = ui::Column().Class("page").Gap(10);
				body.Child(ui::Section(ui::Tr("ui.general"), Icon(MI::SETTINGS)));
				body.Child(row(ui::Tr("ui.name"), ui::Tr("ui.enter.to.save"), text(ui::LineEdit().Bind(s.nameText).Width(220.f).OnSubmit([&] {
					s.manager.SetProperty(sv, "name", s.nameText);
					++s.dirty;
				}))));
				body.Child(row(ui::Tr("ui.welcome.message"), ui::Tr("ui.enter.to.save"), text(ui::LineEdit().Bind(s.motdText).Width(220.f).OnSubmit([&] {
					s.manager.SetProperty(sv, "motd", s.motdText);
					++s.dirty;
				}))));
				body.Child(row(ui::Tr("ui.rules"), ui::Tr("ui.shown.by.rules"), text(ui::LineEdit().Bind(s.rulesText).Width(220.f).OnSubmit([&] {
					s.manager.SetProperty(sv, "rules", s.rulesText);
					++s.dirty;
				}))));
				body.Child(row(ui::Tr("net.port"), ui::Tr("world.on.next.start"), num("port", parameters::server::kPort, sv.config.port)));
				body.Child(row(ui::Tr("ui.max.players"), {}, num("maxPlayers", parameters::server::kMaxPlayers, sv.config.maxPlayers)));
				body.Child(row(ui::Tr("ui.view.distance"), {}, num("viewDistance", parameters::server::kViewDistance, sv.config.viewDistance)));
				body.Child(row(ui::Tr("world.difficulty"), ui::Tr("world.difficulty.order"), num("difficulty", parameters::world::kDifficulty, sv.config.difficulty)));
				body.Child(ui::Section(ui::Tr("ui.security.and.access"), Icon(MI::LOCK)));
				body.Child(row(ui::Tr("net.whitelist"), {}, flag("whitelist", sv.config.whitelist)));
				body.Child(row(ui::Tr("net.require.password"), {}, flag("requirePassword", sv.config.requirePassword)));
				body.Child(row(ui::Tr("ui.player.combat"), {}, flag("pvp", sv.config.pvp)));
				body.Child(row(ui::Tr("net.visible.on.local.network"), {}, flag("announce", sv.config.announce)));
				body.Child(row(ui::Tr("ui.commands.and.cheats"), {}, flag("cheats", sv.config.cheats)));
				body.Child(ui::Section(ui::Tr("ui.maintenance"), Icon(MI::SCHEDULE)));
				// Réglage de la fenêtre de gestion, hors des propriétés : il a sa propre remise à zéro.
				auto toggleAutoStart = [&] {
					s.manager.SetAutoStart(sv, !sv.config.autoStart);
					++s.dirty;
				};
				body.Child(row(ui::Tr("server.auto_start"), {}, ui::Row().Gap(6).AlignItems(ui::Align::Center).Justify(ui::Justify::End).Children({
					ui::Switch().Id("server.auto_start").Selected(sv.config.autoStart).OnClick(toggleAutoStart),
					ui::ToolButton(Icon(MI::RESTART_ALT)).Id("server.auto_start.reset").Width(kResetW).Height(kResetW).Disabled(sv.config.autoStart == defaults.autoStart)
						.Tooltip(std::string(ui::Tr("ui.plugins.setting_reset"))).OnClick(toggleAutoStart)})));
				body.Child(row(ui::Tr("ui.auto.save.min"), {}, num("autoSaveMinutes", parameters::server::kAutoSaveMinutes, sv.config.autoSaveMinutes)));
				body.Child(row(ui::Tr("ui.full.backup.h"), ui::Tr("ui.never"), num("backupHours", parameters::server::kBackupHours, sv.config.backupHours)));
				body.Child(row(ui::Tr("ui.backups.kept"), {}, num("keepBackups", parameters::server::kKeepBackups, sv.config.keepBackups)));
				body.Child(row(ui::Tr("ui.stop.when.empty.min"), ui::Tr("ui.never"), num("idleStopMinutes", parameters::server::kIdleStopMinutes, sv.config.idleStopMinutes)));
				body.Child(ui::Section(ui::Tr("net.roles"), Icon(MI::PEOPLE)));
				for (size_t i = 0; i < kRoleCount; ++i) {
					const Role role = Role(i);
					body.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
						ui::Label(ui::Tr(RoleLabel(role))).Width(110.f).FontSize(13.f),
						ui::Switch().Selected(sv.config.roles[i].open).OnClick([&, i] {
							s.manager.SetProperty(sv, std::format("open.{}", RoleId(Role(i))), sv.config.roles[i].open ? "false" : "true");
							++s.dirty;
						}),
						ui::Label(ui::Tr("ui.open.to.all")).Class("muted").FontSize(11.f).Width(90.f),
						ui::LineEdit().Bind(s.rolePasswords[i]).Password().Placeholder(std::string(ui::Tr("net.role.password.2"))).Grow(),
						ui::Button(ui::Tr("ui.set")).Class("small").OnClick([&, i] {
							s.manager.SetRolePassword(sv, Role(i), s.rolePasswords[i]);
							s.rolePasswords[i].clear();
							++s.dirty;
						}),
					}));
				}
				return body;
			};

			// Onglet 4 : plugins.
			auto plugins = [&]() {
				ui::WidgetBuilder body = ui::Column().Class("page").Gap(10);
				body.Child(ui::Section(ui::Tr("net.server.plugins"), Icon(MI::EXTENSION)));
				// États qu'auront les plugins au prochain démarrage de ce serveur.
				std::vector<voxel::PluginInfo> plan = app.content.plugins.Plugins();
				voxel::ResolvePlugins(plan, servers::Manager::PluginChoice(sv));
				for (const style::PluginGroup &group : style::GroupPlugins(plan)) {
					body.Child(ui::Label(ui::Tr(group.title)).Class("muted").FontSize(12.f));
					for (const voxel::PluginInfo *m : group.plugins)
						body.Child(ui::SettingRow(m->name, std::format("{} · {} · {}", m->version, style::PluginKindLabel(*m), style::PluginStateText(plan, *m))).Child(
							style::PluginSwitch(plan, *m, false, std::string(ui::Tr("server.plugins.next_start")), [&, id = m->id](bool on) {
								s.manager.SetPlugin(sv, app.content.plugins.Plugins(), id, on);
								++s.dirty;
							})));
				}
				return body;
			};

			// Onglet 5 : sauvegardes.
			auto backups = [&]() {
				ui::WidgetBuilder body = ui::Column().Class("page").Gap(10);
				body.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
					ui::Section(ui::Tr("ui.backups.title"), Icon(MI::ARCHIVE)),
					ui::Spacer(),
					ui::PrimaryButton(ui::Tr("ui.create.backup")).Disabled(sv.Online()).OnClick([&] {
						if (const auto r = net::MakeBackup(sv.dir, {}, sv.config.keepBackups); !r)
							sv.problem = r.Error();
						++s.dirty;
					}),
				}));
				const std::vector<net::BackupInfo> all = net::ListBackups(sv.dir);
				if (all.empty())
					body.Child(ui::Label(ui::Tr("ui.no.backup")).Class("muted").FontSize(13.f));
				for (const net::BackupInfo &b : all)
					body.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
						ui::Column().Grow().Gap(1).Children({
							ui::Label(b.name.empty() ? b.id : b.name).FontSize(13.f),
							ui::Label(std::format("{} · {}", b.date, i18n::FormatBytes(b.bytes))).Class("muted").FontSize(11.f),
						}),
						ui::Button(ui::Tr("ui.action.restore")).Class("small").Disabled(sv.Online()).OnClick([&, id = b.id] {
							if (const auto r = net::RestoreBackup(sv.dir, id); !r)
								sv.problem = r.Error();
							++s.dirty;
						}),
						ui::DangerButton(ui::Tr("ui.action.delete")).Class("small").Disabled(sv.Online()).OnClick([&, id = b.id] {
							(void)net::DeleteBackup(sv.dir, id);
							++s.dirty;
						}),
					}));
				return body;
			};

			// Onglet 6 : activité.
			auto activity = [&]() {
				ui::WidgetBuilder body = ui::Column().Class("page").Gap(10);
				body.Child(ui::Section(ui::Tr("ui.recent.activity"), Icon(MI::HISTORY)));
				const std::vector<net::ActivityEntry> all = net::ReadActivity(sv.dir, 100);
				if (all.empty())
					body.Child(ui::Label(ui::Tr("ui.nothing.yet")).Class("muted").FontSize(13.f));
				for (const net::ActivityEntry &e : all)
					body.Child(ui::Row().Gap(8).Children({
						ui::Label(e.time).Class("muted").FontSize(11.f).Width(120.f),
						ui::Label(i18n::Localize(e.action)).FontSize(12.f).Width(150.f).Ellipsis(),
						ui::Label(i18n::Localize(e.detail)).Class("muted").FontSize(12.f).Ellipsis(),
					}));
				return body;
			};

			ui::WidgetBuilder content;
			switch (s.tab) {
			case 0: content = overview(); break;
			case 1: content = ui::Scroll().Grow().Child(players()); break;
			case 2: content = ui::Scroll().Grow().Child(commands()); break;
			case 3: content = ui::Scroll().Grow().Child(settings()); break;
			case 4: content = ui::Scroll().Grow().Child(plugins()); break;
			case 5: content = ui::Scroll().Grow().Child(backups()); break;
			default: content = ui::Scroll().Grow().Child(activity()); break;
			}

			detail = ui::Column().Grow().Class("srv-main").Padding(14).Gap(10).Children({
				std::move(header),
				ui::TabBar().Tabs({ui::Tr("ui.overview"), ui::Tr("ui.players"), ui::Tr("ui.commands"), ui::Tr("ui.menu.settings"), ui::Tr("ui.content"), ui::Tr("ui.backups.title"), ui::Tr("ui.activity")}).Bind(s.tab),
				std::move(content),
			});
		}

		ui::WidgetBuilder root = ui::Row().Grow().Padding(8).Gap(8).Children({std::move(left), std::move(detail)});
		if (s.creating) {
			// Assistant de création : la modale est la racine (elle fige et masque le contenu).
			auto field = [](std::string_view title, ui::WidgetBuilder control) {
				return ui::Column().Gap(3).Children({ui::Label(title).Class("muted").FontSize(12.f), std::move(control)});
			};
			ui::WidgetBuilder form = ui::Column().Gap(10).Children({
				field(ui::Tr("net.server.name"), ui::LineEdit().Bind(s.draft.name)),
				field(ui::Tr("ui.welcome.message"), ui::LineEdit().Bind(s.draft.motd)),
				ui::Row().Gap(10).Children({
					field(ui::Tr("net.port.0.free"), ui::SpinBox(parameters::server::kNewPort.Float()).Value(float(s.draft.port)).OnChange([&](float v) { s.draft.port = int(v); })),
					field(ui::Tr("ui.max.players"), ui::SpinBox(parameters::server::kMaxPlayers.Float()).Value(float(s.draft.maxPlayers)).OnChange([&](float v) { s.draft.maxPlayers = int(v); })),
				}),
				ui::Row().Gap(10).Children({
					field(ui::Tr("world.difficulty"), ui::SpinBox(parameters::world::kDifficulty.Float()).Value(float(s.draft.difficulty)).OnChange([&](float v) { s.draft.difficulty = int(v); })),
					field(ui::Tr("world.seed.placeholder"), ui::LineEdit().Bind(s.seedText)),
				}),
				ui::Row().Gap(10).Children({
					ui::Switch().Selected(s.draft.cheats).OnClick([&] { s.draft.cheats = !s.draft.cheats; }),
					ui::Label(ui::Tr("ui.commands.and.cheats")).FontSize(13.f),
					ui::Switch().Selected(s.draft.creatures).OnClick([&] { s.draft.creatures = !s.draft.creatures; }),
					ui::Label(ui::Tr("world.creatures")).FontSize(13.f),
					ui::Switch().Selected(s.draft.trees).OnClick([&] { s.draft.trees = !s.draft.trees; }),
					ui::Label(ui::Tr("world.trees")).FontSize(13.f),
				}),
				field(ui::Tr("net.role_password.optional_admin"), ui::LineEdit().Bind(s.adminPassword).Password()),
				ui::Label(ui::Tr("net.roles.open.to.all.others.require.a.password.or")).Class("muted").FontSize(12.f).WordWrap(),
				ui::Row().Gap(10).Children({
					[&] {
						ui::WidgetBuilder b = ui::Row().Gap(6);
						for (size_t i = 0; i < kRoleCount; ++i)
							b.Child(ui::Switch().Selected(s.draft.open[i]).OnClick([&, i] { s.draft.open[i] = !s.draft.open[i]; }));
						return b;
					}(),
					ui::Label(ui::Tr("net.visitor.survival.creative.developer.administrator")).Class("muted").FontSize(11.f).Width(220.f).WordWrap(),
				}),
			});
			if (!s.createProblem.empty())
				form.Child(ui::Label(i18n::Localize(s.createProblem)).Color(th.danger).FontSize(13.f).WordWrap());
			ui::WidgetBuilder modal = ui::Modal().Title(std::string(ui::Tr("net.create.server"))).Id("create.modal").OnClose([&] {
				s.creating = false;
				++s.dirty;
			}).Width(560)
				.Child(ui::Column().Gap(10).Children({
					ui::Scroll().MaxHeight(420.f).Child(std::move(form)),
					ui::Separator(),
					ui::Row().Class("footer").Gap(8).AlignItems(ui::Align::Center).Children({
						ui::Spacer(),
						ui::Button(ui::Tr("ui.action.cancel")).OnClick([&] {
							s.creating = false;
							++s.dirty;
						}),
						ui::PrimaryButton(ui::Tr("ui.action.create")).OnClick([&] {
							s.draft.seed = s.seedText;
							s.draft.adminPassword = s.adminPassword;
							if (const auto id = s.manager.Create(s.draft); id) {
								s.selected = id.Value();
								s.tab = 0;
								s.creating = false;
								s.createProblem.clear();
							} else {
								s.createProblem = id.Error();
							}
							++s.dirty;
						}),
					}),
				}));
			return modal;
		}
		return root;
	});

	// Valeurs vivantes : mises à jour sans reconstruire l'arbre (les saisies gardent le focus).
	auto setText = [&](std::string_view id, std::string text) {
		if (ui::Widget w = s.page->Find(id))
			w.SetText(std::move(text));
	};
	if (servers::Server *srv = s.manager.Find(s.selected)) {
		if (srv->Online()) {
			const servers::LiveStats &st = srv->stats;
			setText("stat.tps", i18n::FormatNumber(double(st.tps), 1));
			setText("stat.ms", i18n::FormatNumber(double(st.ms), 1));
			setText("stat.mem", i18n::FormatBytes(uint64_t(std::max<int64_t>(0, st.memory))));
			setText("stat.chunks", i18n::FormatNumber(double(st.chunks)));
			setText("stat.entities", i18n::FormatNumber(double(st.entities)));
			setText("stat.players", std::format("{}/{}", st.players.size(), st.maxPlayers));
			const int64_t up = st.uptime;
			setText("stat.uptime", std::format("{}:{:02}:{:02}", up / 3600, (up / 60) % 60, up % 60));
		}
	}

	// ── Rendu ────────────────────────────────────────────────────────────
	s.renderer.SetDrawColor(sdl3::Color{16, 18, 24, 255});
	s.renderer.Clear();
	s.canvas.Begin();
	ui::Context &u = *s.ui;
	u.Begin(dt);
	const float W = s.canvas.Width(), H = s.canvas.Height();
	ui::WindowFrameOptions frame;
	frame.title = ui::Tr("server.window.title");
	frame.icon = Icon(MI::DNS);
	const ui::FrameButton gameButton[] = {{.id = "game", .icon = Icon(MI::GAMEPAD), .tooltip = ui::Tr("server.window.game")}};
	frame.right = gameButton;
	if (s.chrome) {
		frame.maximized = s.chrome->Maximized();
		frame.focused = s.chrome->Focused();
	}
	const ui::WindowFrameResult fr = ui::WindowFrame(u, {0, 0, W, H}, frame);
	const float top = s.chrome ? fr.layout.content.y : 0.f;
	if (s.chrome) {
		s.chrome->Update(fr.layout, s.canvas.Scale());
		if (fr.action == ui::FrameAction::Custom) {
			if (fr.custom == "game")
				m_app.FocusGame();
		} else if (s.chrome->Apply(fr.action)) {
			m_closeRequested = true;
			u.End();
			s.canvas.End();
			return;
		}
	}
	// Fond de la fenêtre : uni, pour que les panneaux surélevés se détachent.
	s.canvas.FillRect({0, top, W, H - top}, style::kCanvas);
	s.page->Present(dt, {0, top, W, H - top});
	u.End();
	s.canvas.End();
	if (!s.screenshot.empty() && --s.screenshotDelay <= 0) {
		if (auto pixels = s.renderer.ReadPixels())
			(void)sdl3::ImgSavePng(pixels.Value(), String(s.screenshot));
		s.screenshot.clear();
	}
	s.renderer.Present();
}

} // namespace voxelia
