// Définitions de mute/app/screens.hpp
#include "mute/app/screens.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>
#include <sdl3/render/image.hpp>
#include <ui/icons.hpp>
#include <ui/tool_style.hpp>

#include "mute/app/style.hpp"
#include "mute/core/save.hpp"
#include "screen_parts.hpp"

namespace mute {

using namespace parts;

/// Textures du schéma de manette, chargées depuis `assets/textures/gamepad/` (images SDL test).
struct PadImageCache {
	sdl3::Renderer *renderer = nullptr;
	std::optional<sdl3::Texture> front, back, face_abxy, face_axby, face_bayx, face_sony;
	std::optional<sdl3::Texture> button, axis, wired, wireless;

	void Ensure(sdl3::Renderer &ren) {
		if (renderer == &ren)
			return;
		renderer = &ren;
		front.reset(); back.reset(); face_abxy.reset(); face_axby.reset(); face_bayx.reset(); face_sony.reset();
		button.reset(); axis.reset(); wired.reset(); wireless.reset();
		const auto load = [&](std::optional<sdl3::Texture> &slot, const char *name) {
			const std::string path = ResolveAsset(std::string("textures/gamepad/") + name).string();
			if (auto loaded = sdl3::ImgLoadTexture(ren, String(path)); loaded.IsOk())
				slot.emplace(std::move(loaded.Value()));
		};
		load(front, "gamepad_front.png");
		load(back, "gamepad_back.png");
		load(face_abxy, "gamepad_face_abxy.png");
		load(face_axby, "gamepad_face_axby.png");
		load(face_bayx, "gamepad_face_bayx.png");
		load(face_sony, "gamepad_face_sony.png");
		load(button, "gamepad_button.png");
		load(axis, "gamepad_axis.png");
		load(wired, "gamepad_wired.png");
		load(wireless, "gamepad_wireless.png");
	}
};

namespace {

/// Ligne plate qui se met à vibrer avec le son du jeu : la signature de MUTE.
WidgetBuilder NoiseLine(Shell &s) {
	return ui::Custom([&s](sdl3::Canvas &c, const sdl3::FRect &r) {
		std::vector<float> xy;
		const float mid = r.y + r.h * 0.5f, power = std::clamp(s.level * 1.4f, 0.f, 1.f);
		for (int i = 0; i <= 96; ++i) {
			const float u = float(i) / 96.f, window = std::sin(u * kPi);
			const float wave = std::sin(u * 61.f + s.time * 7.f) * 0.6f + std::sin(u * 113.f - s.time * 11.f) * 0.4f;
			xy.push_back(r.x + u * r.w);
			xy.push_back(mid + wave * window * window * power * r.h * 0.5f);
		}
		c.Polyline(xy.data(), xy.size() / 2, style::kAccent, 1.5f);
	}).Height(34.f).PassThrough();
}

// ── Accueil ──────────────────────────────────────────────────────────────────

WidgetBuilder Entry(Shell &s, std::string_view id, Kind kind, bool major = false) {
	return ui::Row().Id(Key("menu.", id)).Class("entry").Height(major ? 42.f : 36.f).Shrink(0.f).Padding(math::Sides{16.f, 0.f, 12.f, 0.f}).AlignItems(ui::Align::Center)
		.Cursor(sdl3::SystemCursor::POINTER).OnClick([&s, kind] { s.Do(kind); }).Child(ui::Text(Key("mute.menu.", id)).FontSize(major ? 19.f : 15.f).PassThrough());
}

WidgetBuilder LanguagePicker(Shell &s) {
	std::vector<std::string> names;
	int current = 0;
	for (const i18n::LanguageInfo &l : i18n::Languages()) {
		if (l.code == s.settings.language)
			current = int(names.size());
		names.push_back(l.name);
	}
	return ui::ComboBox().Id("language").Options(std::move(names)).SelectedIndex(current).Width(150.f).OnIndexChanged([&s](int i) {
		if (i >= 0 && size_t(i) < i18n::Languages().size())
			s.Do(Kind::Language, 0, i18n::Languages()[size_t(i)].code);
	});
}

std::string MicStatus(const Shell &s) {
	if (!s.settings.micEnabled)
		return T("mute.mic.off");
	return s.micOpen ? i18n::Fmt("mute.mic.level", int(std::max(-90.f, s.micDb))) : T("mute.mic.missing");
}

WidgetBuilder MainMenu(Shell &s) {
	return ui::Row().Children({
		ui::Column().Width(430.f).Shrink(0.f).Padding(math::Sides{46.f, 0.f, 30.f, 26.f}).Gap(2.f).Children({
			ui::Spacer(),
			ui::Text("MUTE").FontSize(92.f).PassThrough(),
			NoiseLine(s).Margin(math::Sides{2.f, 0.f, 60.f, 2.f}),
			ui::Text("mute.menu.pitch").Class("dim").WordWrap().Margin(math::Sides{2.f, 0.f, 0.f, 22.f}),
			Entry(s, "solo", Kind::Solo, true), Entry(s, "host", Kind::Host, true), Entry(s, "join", Kind::OpenJoin, true),
			ui::Row().Shrink(0.f).BindShown([] { return SaveExists(DefaultSavePath().string()); }).Child(Entry(s, "resume", Kind::ResumeSave)),
			ui::Box().Height(10.f).Shrink(0.f),
			Entry(s, "modes", Kind::OpenModes), Entry(s, "server", Kind::OpenServer), Entry(s, "settings", Kind::OpenSettings), Entry(s, "credits", Kind::OpenCredits), Entry(s, "quit", Kind::Quit),
			ui::Spacer(),
			Notice(s),
		}),
		ui::Spacer(),
		ui::Column().Width(340.f).Shrink(0.f).Padding(math::Sides{0.f, 0.f, 26.f, 26.f}).Gap(8.f).Children({
			ui::Spacer(),
			ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({ui::Spacer(), Icon(MI::PERSON, 16.f), ui::Text("").BindText([&s] { return s.settings.nickname; }).PassThrough()}),
			ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({ui::Spacer(), Icon(s.micOpen ? MI::MIC : MI::MIC_OFF, 16.f), ui::Text("").BindText([&s] { return MicStatus(s); }).PassThrough()}),
			ui::Row().Children({ui::Spacer(), LanguagePicker(s)}),
		}),
	});
}

WidgetBuilder Boot(Shell &s) {
	return ui::Column().Justify(ui::Justify::Center).AlignItems(ui::Align::Center).Gap(18.f).Background(style::kInk).Children({
		ui::Text("MUTE").FontSize(64.f), ui::Text(s.notice.empty() ? std::string("mute.boot") : s.notice).Class("dim"),
	});
}

// ── Salon ────────────────────────────────────────────────────────────────────

/// Plan d'évacuation en vue cavalière, un étage au-dessus de l'autre.
void DrawPlan(sdl3::Canvas &c, const sdl3::FRect &r, const Shell &s) {
	if (s.plan.empty())
		return;
	const auto project = [&](float x, float z, int storey) { return sdl3::FPoint{(x - z) * 0.866f, (x + z) * 0.42f - float(storey) * s.planLift}; };
	float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
	const auto corners = [&](const PlanRoom &p) {
		return std::array{project(p.box.min.x, p.box.min.z, p.storey), project(p.box.max.x, p.box.min.z, p.storey), project(p.box.max.x, p.box.max.z, p.storey), project(p.box.min.x, p.box.max.z, p.storey)};
	};
	for (const PlanRoom &p : s.plan)
		for (const sdl3::FPoint &q : corners(p)) {
			x0 = std::min(x0, q.x), x1 = std::max(x1, q.x);
			y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
		}
	const float k = std::min((r.w - 20.f) / std::max(1.f, x1 - x0), (r.h - 16.f) / std::max(1.f, y1 - y0));
	const float ox = r.x + (r.w - (x1 - x0) * k) * 0.5f - x0 * k, oy = r.y + (r.h - (y1 - y0) * k) * 0.5f - y0 * k;
	for (int storey = 0; storey < s.storeys; ++storey)
		for (const PlanRoom &p : s.plan) {
			if (p.storey != storey)
				continue;
			float xy[8];
			const auto q = corners(p);
			for (size_t i = 0; i < 4; ++i) {
				xy[i * 2] = ox + q[i].x * k;
				xy[i * 2 + 1] = oy + q[i].y * k;
			}
			c.FillPolygon(xy, 4, p.exit ? sdl3::WithAlpha(style::kAmber, 120) : p.open ? sdl3::WithAlpha(style::kAccent, 34) : sdl3::WithAlpha(style::kPlate, 205));
			c.StrokePolygon(xy, 4, p.exit ? style::kAmber : sdl3::WithAlpha(style::kAccent, p.open ? 210 : 120), 1.f);
		}
}

WidgetBuilder PlaceList(Shell &s) {
	WidgetBuilder list = ui::Column().Gap(2.f);
	for (int i = 0; i < int(MapId::Count); ++i) {
		const std::string id = MapName(MapId(i));
		const bool chosen = s.mission.map == MapId(i);
		WidgetBuilder row = ui::Column().Id("place." + id).Class("pick").Gap(3.f).Shrink(0.f).Padding(math::Sides{12.f, 8.f, 8.f, 8.f})
								.Children({ui::Text("mute.map." + id).FontSize(14.f).PassThrough(), Dim("mute.map." + id + ".trait").Ellipsis()});
		if (chosen)
			row.Class("selected");
		if (s.Leads())
			row.Cursor(sdl3::SystemCursor::POINTER).OnClick([&s, i] {
				s.mission.map = MapId(i);
				s.Do(Kind::SetMission);
			});
		else if (!chosen)
			row.Opacity(0.35f);
		list.Child(std::move(row));
	}
	return list;
}

/// Modes enregistrés ; celui de la mission vient en tête s'il n'en fait pas partie.
WidgetBuilder CustomPicker(Shell &s) {
	std::vector<std::string> names;
	int current = s.modes.library.Find(s.mission.custom.name);
	const bool foreign = current < 0;
	if (foreign) {
		names.push_back(DifficultyLabel(s.mission));
		current = 0;
	}
	for (const CustomMode &m : s.modes.library.All())
		names.push_back(m.name);
	return ui::ComboBox().Id("difficulty.custom").Options(std::move(names)).SelectedIndex(current).Width(230.f).OnIndexChanged([&s, foreign](int i) {
		if (i >= int(foreign))
			s.Do(Kind::ChooseCustom, i - int(foreign));
	});
}

WidgetBuilder MissionSheet(Shell &s) {
	const std::string id = MapName(s.mission.map);
	std::vector<ui::Segment> levels;
	for (int i = 0; i < int(Difficulty::Count); ++i)
		levels.push_back({Key("mute.difficulty.", DifficultyName(Difficulty(i)))});
	const std::string level = DifficultyName(s.mission.difficulty);
	WidgetBuilder sheet = ui::Column().Gap(7.f).Grow().MinWidth(0.f);
	sheet.Children({
		ui::Text("mute.map." + id).FontSize(26.f).WordWrap().Shrink(0.f),
		ui::Text("mute.map." + id + ".text").Class("dim").WordWrap().Shrink(0.f),
		ui::Custom([&s](sdl3::Canvas &c, const sdl3::FRect &r) { DrawPlan(c, r, s); }).Id("plan").Grow().MinHeight(52.f).PassThrough(),
		ui::Row().Gap(18.f).Shrink(0.f).Children({
			Dim(i18n::Fmt("mute.lobby.size", s.storeys, s.plan.size())), ui::Spacer(),
			ui::Row().Gap(7.f).AlignItems(ui::Align::Center).Children({ui::Box().Width(10.f).Height(10.f).Background(style::kAmber), Dim("mute.lobby.exit")}),
		}),
		Divider(),
	});
	WidgetBuilder tune = ui::ToolButton(ui::icons::Codepoint(MI::TUNE)).Id("modes.open").Tooltip("mute.lobby.modes").OnClick([&s] { s.Do(Kind::OpenModes); });
	if (s.Leads())
		sheet.Child(ui::Row().Gap(8.f).Shrink(0.f).AlignItems(ui::Align::Center).Child(ui::Segments("difficulty", std::move(levels), int(s.mission.difficulty), [&s](int i) {
			if (Difficulty(i) == Difficulty::Custom)
				return s.Do(Kind::ChooseCustom, -1);
			s.mission.difficulty = Difficulty(i);
			s.Do(Kind::SetMission);
		}).Grow().MinWidth(0.f)).Child(std::move(tune)));
	else
		sheet.Child(ui::Row().Gap(8.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({ui::Text(DifficultyLabel(s.mission)).FontSize(16.f).Ellipsis().MinWidth(0.f), ui::Spacer(), std::move(tune)}));
	// Taille de la carte : petite (actuelle), moyenne ou grande.
	if (s.Leads()) {
		sheet.Child(ui::Row().Gap(8.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
			ui::Text("mute.lobby.map_size").Class("dim"),
			ui::Segments("map_size", {{"mute.size.small"}, {"mute.size.medium"}, {"mute.size.large"}}, int(s.mission.mapSize), [&s](int i) {
				s.mission.mapSize = MapSize(std::clamp(i, 0, int(MapSize::Count) - 1));
				s.Do(Kind::SetMission);
			}).Grow().MinWidth(0.f),
		}));
		sheet.Child(Dim(std::string("mute.size.") + MapSizeName(s.mission.mapSize) + ".text").WordWrap().Shrink(0.f));
		sheet.Child(ui::Row().Gap(12.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
			ui::Text("mute.lobby.rounds").Class("dim"),
			ui::SpinBox(5.f, 20.f, 1.f).ShowValue(0).Id("rounds").Width(92.f).BindValue([&s] { return float(s.mission.rounds == 0 ? MissionRounds(s.mission) : s.mission.rounds); }, [&s](float v) {
				s.mission.rounds = uint8_t(std::clamp(int(std::lround(v)), 5, 20));
				s.Do(Kind::SetMission);
			}),
			Dim(i18n::Fmt("mute.lobby.campaign", int(s.mission.campaignLevel))),
		}));
	} else {
		sheet.Child(ui::Row().Gap(8.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
			ui::Text("mute.lobby.map_size").Class("dim"),
			ui::Text(std::string("mute.size.") + MapSizeName(s.mission.mapSize)).FontSize(14.f).Ellipsis().Grow().MinWidth(0.f),
		}));
	}
	if (s.Leads() && s.mission.difficulty == Difficulty::Custom)
		sheet.Child(ui::Row().Gap(12.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({CustomPicker(s), Dim("mute.difficulty.custom.text").WordWrap().Grow().MinWidth(0.f)}));
	else
		sheet.Child(Dim("mute.difficulty." + level + ".text").WordWrap().Shrink(0.f));
	const bool fixed = s.mission.quota != 0;
	if (s.Leads()) {
		WidgetBuilder quota = ui::Row().Gap(12.f).AlignItems(ui::Align::Center).Shrink(0.f).Children({
			ui::Text("mute.lobby.quota").Class("dim"),
			ui::Segments("quota", {{"mute.lobby.quota.auto"}, {"mute.lobby.quota.fixed"}}, fixed ? 1 : 0, [&s](int i) {
				s.mission.quota = i == 0 ? 0u : 5000u;
				s.Do(Kind::SetMission);
			}).Width(210.f),
		});
		if (fixed)
			quota.Child(ui::SpinBox(500.f, 60000.f, 250.f).ShowValue(0).Id("quota.value").Width(130.f).BindValue([&s] { return float(s.mission.quota); }, [&s](float v) {
				s.mission.quota = uint32_t(std::max(500.f, v));
				s.Do(Kind::SetMission);
			}));
		quota.Children({
			ui::Spacer(), Dim(i18n::Fmt("mute.lobby.building", s.mission.seed % 100000u)),
			ui::ToolButton(ui::icons::Codepoint(MI::CASINO)).Id("reroll").Tooltip("mute.lobby.reroll").OnClick([&s] {
				s.mission = NextMission(s.mission, false, false);
				s.Do(Kind::SetMission);
			}),
		});
		sheet.Child(std::move(quota));
	} else {
		sheet.Child(Dim(fixed ? i18n::Fmt("mute.lobby.quota.is", style::Number(s.mission.quota)) : T("mute.lobby.quota.auto.text")).WordWrap().Shrink(0.f));
	}
	return sheet;
}

WidgetBuilder Squad(Shell &s) {
	WidgetBuilder side = ui::Column().Class("plate").Width(310.f).Shrink(0.f).Padding(16.f).Gap(8.f);
	side.Child(ui::Row().AlignItems(ui::Align::Center).Children({ui::Text("mute.lobby.squad").Class("accent").FontSize(12.f), ui::Spacer(), Dim(std::format("{} / {}", s.members.size(), s.maxPlayers))}));
	for (const Member &m : s.members) {
		WidgetBuilder row = ui::Row().Gap(10.f).Height(32.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
			Icon(m.host ? MI::STAR : m.ready ? MI::CHECK_CIRCLE : MI::RADIO_BUTTON_UNCHECKED).Class(m.ready ? "accent" : "dim"),
			ui::Text(m.name).Ellipsis().Grow().MinWidth(0.f),
			Dim(m.host ? "mute.lobby.host" : m.ready ? "mute.lobby.ready" : "mute.lobby.waiting"),
		});
		if (s.mode == GameMode::Host && !m.self)
			row.Child(ui::ToolButton(ui::icons::Codepoint(MI::PERSON_REMOVE)).Tooltip("mute.lobby.kick").OnClick([&s, id = m.id] { s.Do(Kind::Kick, id); }));
		side.Child(std::move(row));
	}
	if (s.members.size() < 2)
		side.Child(Dim(s.mode == GameMode::Host ? "mute.lobby.alone" : "mute.lobby.nobody").WordWrap());
	side.Children({Divider(), ui::Text("mute.lobby.chat").Class("accent").FontSize(12.f)});
	WidgetBuilder lines = ui::Scroll().Id("chat").Grow().Gap(4.f).MinHeight(40.f);
	for (const std::string &line : s.chat)
		lines.Child(ui::Text(line).FontSize(13.f).WordWrap().Shrink(0.f));
	const auto send = [&s] {
		if (!s.draft.empty())
			s.Do(Kind::Chat, 0, s.draft);
		s.draft.clear();
	};
	side.Children({std::move(lines), ui::Row().Gap(6.f).Shrink(0.f).Children({
		ui::LineEdit().Id("chat.input").Bind(s.draft).Placeholder("mute.lobby.chat.hint").Grow().MinWidth(0.f).OnSubmit(send),
		ui::ToolButton(ui::icons::Codepoint(MI::SEND)).Id("chat.send").Tooltip("mute.lobby.chat.send").OnClick(send),
	})});
	return side;
}

bool EveryoneReady(const Shell &s) {
	return std::ranges::all_of(s.members, [](const Member &m) { return m.ready; });
}

WidgetBuilder Lobby(Shell &s) {
	WidgetBuilder top = TopBar(s, s.Online() ? "mute.lobby.title" : "mute.lobby.title.solo", "mute.back.menu");
	if (!s.address.empty())
		top.Children({Dim("mute.lobby.address"), ui::Text(s.address).Id("address"),
					  ui::ToolButton(ui::icons::Codepoint(MI::CONTENT_COPY)).Id("copy").Tooltip("mute.lobby.copy").OnClick([&s] { s.Do(Kind::CopyAddress); })});
	WidgetBuilder body = ui::Row().Grow().MinHeight(0.f).Gap(16.f).Padding(math::Sides{20.f, 16.f, 20.f, 10.f}).Children({
		ui::Scroll().Class("plate").Width(272.f).Shrink(0.f).Padding(8.f).Child(PlaceList(s)),
		ui::Column().Class("plate").Grow().MinWidth(0.f).Padding(20.f).Child(MissionSheet(s)),
	});
	if (s.Online())
		body.Child(Squad(s));
	WidgetBuilder foot = ui::Row().Class("bar").Height(66.f).Shrink(0.f).Gap(14.f).Padding(math::Sides{20.f, 0.f, 20.f, 0.f}).AlignItems(ui::Align::Center).Child(ui::Column().Grow().MinWidth(0.f).Child(Notice(s)));
	if (s.Leads()) {
		const bool ready = EveryoneReady(s);
		if (!ready)
			foot.Child(Dim("mute.lobby.notready"));
		foot.Child(ui::PrimaryButton(ready ? "mute.lobby.launch" : "mute.lobby.launch.anyway").Id("launch").MinWidth(190.f).OnClick([&s] { s.Do(Kind::Launch); }));
	} else {
		const auto me = std::ranges::find_if(s.members, [](const Member &m) { return m.self; });
		const bool ready = me != s.members.end() && me->ready;
		foot.Child(Dim(ready ? "mute.lobby.wait.host" : "mute.lobby.wait.you"));
		foot.Child((ready ? ui::Button("mute.lobby.unready") : ui::PrimaryButton("mute.lobby.ready.set")).Id("ready").MinWidth(190.f).OnClick([&s] { s.Do(Kind::ToggleReady); }));
	}
	return ui::Column().Children({std::move(top), std::move(body), std::move(foot)});
}

// ── Rejoindre, serveur ───────────────────────────────────────────────────────

/// « mall/hard » annoncé par l'hôte → « Centre commercial, difficile ».
std::string MissionLabel(std::string_view info) {
	const size_t cut = info.find('/');
	const MapId map = MapFromName(info.substr(0, cut), MapId::Count);
	if (map == MapId::Count || cut == std::string_view::npos)
		return {};
	return T(Key("mute.map.", MapName(map))) + ", " + T(Key("mute.difficulty.", DifficultyName(DifficultyFromName(info.substr(cut + 1)))));
}

WidgetBuilder Join(Shell &s) {
	WidgetBuilder list = ui::Scroll().Grow().Gap(4.f).MinHeight(80.f);
	for (const net::lan::Found &g : s.games) {
		const bool full = g.advert.players >= g.advert.maxPlayers;
		list.Child(ui::Row().Id(std::format("game.{}", g.advert.sessionId)).Class("pick").Gap(14.f).Shrink(0.f).Padding(math::Sides{12.f, 10.f, 12.f, 10.f}).AlignItems(ui::Align::Center)
					   .Cursor(sdl3::SystemCursor::POINTER).OnClick([&s, address = g.address, port = int(g.advert.tcpPort)] { s.Do(Kind::Connect, port, address); })
					   .Children({
						   ui::Column().Grow().MinWidth(0.f).Gap(3.f).PassThrough().Children({ui::Text(g.advert.name).FontSize(15.f).Ellipsis().PassThrough(), Dim(MissionLabel(g.advert.info))}),
						   Dim(g.advert.started ? "mute.join.started" : full ? "mute.join.full" : "mute.join.open"),
						   ui::Text(std::format("{} / {}", g.advert.players, g.advert.maxPlayers)).PassThrough(),
						   Dim(g.address),
					   }));
	}
	if (s.games.empty())
		list.Child(ui::Column().Gap(8.f).Padding(20.f).AlignItems(ui::Align::Center).Children({Icon(MI::CELL_TOWER, 34.f).Class("dim"), Dim("mute.join.searching").WordWrap().TextAlign(ui::TextAlign::Center)}));
	const auto connect = [&s] {
		const int port = std::atoi(s.joinPort.c_str());
		s.Do(Kind::Connect, port > 0 && port < 65536 ? port : 0, s.joinAddress);
	};
	return ui::Column().Children({
		TopBar(s, "mute.join.title", "mute.back.menu"),
		ui::Column().Grow().MinHeight(0.f).Padding(20.f).AlignItems(ui::Align::Center).Child(ui::Column().Class("plate").Width(ui::Length::Pct(100.f)).MaxWidth(760.f).Grow().MinHeight(0.f).Padding(22.f).Gap(14.f).Children({
			Heading("mute.join.lan"), std::move(list), Heading("mute.join.direct"),
			ui::Row().Gap(10.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
				ui::LineEdit().Id("join.address").Bind(s.joinAddress).Placeholder("mute.join.address").Grow().MinWidth(0.f).OnSubmit(connect),
				ui::LineEdit().Id("join.port").Bind(s.joinPort).Placeholder("mute.join.port").Width(100.f).OnSubmit(connect),
				ui::PrimaryButton(s.joining ? "mute.join.connecting" : "mute.join.connect").Id("connect").MinWidth(150.f).Disabled(s.joining).OnClick(connect),
			}),
			Notice(s),
		})),
	});
}

WidgetBuilder Server(Shell &s) {
	WidgetBuilder log = ui::Scroll().Id("log").Grow().MinHeight(80.f).Gap(4.f);
	for (const std::string &line : s.serverLog)
		log.Child(ui::Text(line).FontSize(13.f).WordWrap().Shrink(0.f));
	WidgetBuilder panel = ui::Column().Class("plate").Width(ui::Length::Pct(100.f)).MaxWidth(760.f).Grow().MinHeight(0.f).Padding(22.f).Gap(14.f);
	panel.Child(ui::Text("mute.server.text").Class("dim").WordWrap().Shrink(0.f));
	if (s.serverRunning)
		panel.Child(ui::Row().Gap(24.f).Shrink(0.f).Children({
			ui::Text(i18n::Fmt("mute.server.address", s.address)).Class("accent"),
			ui::Text(i18n::Fmt("mute.server.players", s.serverPlayers, s.settings.maxPlayers)),
		}));
	panel.Children({std::move(log), Notice(s), ui::Row().Shrink(0.f).Children({
		ui::Spacer(),
		s.serverRunning ? ui::DangerButton("mute.server.stop").Id("server.stop").OnClick([&s] { s.Do(Kind::StopServer); })
						: ui::PrimaryButton("mute.server.start").Id("server.start").OnClick([&s] { s.Do(Kind::StartServer); }),
	})});
	return ui::Column().Children({TopBar(s, "mute.server.title", "mute.back.menu"), ui::Column().Grow().MinHeight(0.f).Padding(20.f).AlignItems(ui::Align::Center).Child(std::move(panel))});
}

// ── Réglages ─────────────────────────────────────────────────────────────────

WidgetBuilder Setting(std::string_view id, WidgetBuilder control) {
	return ui::SettingRow(Key("mute.set.", id), Key("mute.set.", id) + ".text").Shrink(0.f).Children({std::move(control)});
}
template <typename V> WidgetBuilder Slide(Shell &s, std::string_view id, V Settings::*field, float lo, float hi, float step, int decimals, std::string_view suffix, float scale = 1.f) {
	return Setting(id, ui::Slider(lo, hi).Id(Key("set.", id)).Step(step).ShowValue(decimals, suffix).Width(290.f).BindValue([&s, field, scale] { return float(s.settings.*field) * scale; }, [&s, field, scale](float v) {
		s.settings.*field = V(v / scale);
		s.Do(Kind::Settings);
	}));
}
WidgetBuilder Toggle(Shell &s, std::string_view id, bool Settings::*field) {
	return Setting(id, ui::Switch().Id(Key("set.", id)).BindChecked([&s, field] { return s.settings.*field; }, [&s, field](bool on) {
		s.settings.*field = on;
		s.Do(field == &Settings::micEnabled ? Kind::OpenMicrophone : Kind::Settings);
	}));
}

/// Vumètre : niveau, crête, et seuil au-delà duquel on est entendu.
WidgetBuilder MicMeter(Shell &s) {
	return ui::Custom([&s](sdl3::Canvas &c, const sdl3::FRect &r) {
		const auto at = [&](float db) { return r.x + r.w * std::clamp((db + 80.f) / 80.f, 0.f, 1.f); };
		const float gate = at(s.settings.micGateDb), level = at(s.micDb);
		c.FillRect(r, style::kInk);
		c.FillRect({r.x, r.y, std::min(level, gate) - r.x, r.h}, sdl3::WithAlpha(style::kDim, 150));
		if (level > gate)
			c.FillRect({gate, r.y, level - gate, r.h}, style::kAccent);
		c.FillRect({at(s.micPeakDb) - 1.f, r.y, 2.f, r.h}, style::kText);
		c.FillRect({gate - 1.f, r.y - 4.f, 2.f, r.h + 8.f}, style::kAmber);
		c.StrokeRect(r, style::kEdge);
	}).Id("mic.meter").Height(18.f).Width(290.f).PassThrough();
}

WidgetBuilder AudioSettings(Shell &s) {
	std::vector<std::string> devices{T("mute.set.device.default")};
	devices.insert(devices.end(), s.microphones.begin(), s.microphones.end());
	const int device = std::clamp(s.settings.microphoneDevice + 1, 0, int(devices.size()) - 1);
	WidgetBuilder page = ui::Column().Gap(2.f);
	page.Children({Heading("mute.set.section.mic"), Toggle(s, "mic", &Settings::micEnabled)});
	if (s.settings.micEnabled)
		page.Children({
			Setting("device", ui::ComboBox().Id("set.device").Options(std::move(devices)).SelectedIndex(device).Width(290.f).OnIndexChanged([&s](int i) {
				s.settings.microphoneDevice = i - 1;
				s.Do(Kind::OpenMicrophone);
			})),
			Setting("test", ui::Column().Gap(6.f).AlignItems(ui::Align::End).Children({MicMeter(s), ui::Text("").Class("small").BindText([&s] {
				if (!s.micOpen)
					return s.micError.empty() ? T("mute.mic.missing") : s.micError;
				return i18n::Fmt(s.micGate ? "mute.mic.heard" : "mute.mic.gated", int(std::max(-90.f, s.micDb)));
			})})),
			Slide(s, "gain", &Settings::micGain, 0.f, 4.f, 0.05f, 2, "×"),
			Slide(s, "gate", &Settings::micGateDb, -80.f, 0.f, 1.f, 0, " dB"),
			Toggle(s, "loopback", &Settings::micLoopback),
			Setting("voicemode", ui::Segments("set.voicemode", {{"mute.set.voicemode.ptt"}, {"mute.set.voicemode.open"}}, int(s.settings.voiceMode), [&s](int i) {
				s.settings.voiceMode = VoiceMode(i);
				s.Do(Kind::Settings);
			}).Width(290.f)),
		});
	page.Children({
		ui::Box().Height(14.f).Shrink(0.f), Heading("mute.set.section.volume"),
		Slide(s, "master", &Settings::masterVolume, 0.f, 100.f, 1.f, 0, " %", 100.f), Slide(s, "sfx", &Settings::sfxVolume, 0.f, 100.f, 1.f, 0, " %", 100.f),
		Slide(s, "voice", &Settings::voiceVolume, 0.f, 150.f, 1.f, 0, " %", 100.f), Slide(s, "music", &Settings::musicVolume, 0.f, 100.f, 1.f, 0, " %", 100.f),
		Toggle(s, "spatial", &Settings::spatialAudio),
	});
	return page;
}

WidgetBuilder Port(Shell &s, std::string_view id, uint16_t Settings::*field) {
	return Setting(id, ui::SpinBox(1024.f, 65535.f).ShowValue(0).Id(Key("set.", id)).Width(150.f).BindValue([&s, field] { return float(s.settings.*field); }, [&s, field](float v) {
		s.settings.*field = uint16_t(v);
		s.Do(Kind::Settings);
	}));
}

WidgetBuilder NetworkSettings(Shell &s) {
	return ui::Column().Gap(2.f).Children({
		Setting("nickname", ui::LineEdit().Id("set.nickname").Bind(s.settings.nickname).Width(220.f).OnEdited([&s] { s.Do(Kind::Settings); })),
		Port(s, "tcp", &Settings::tcpPort), Port(s, "udp", &Settings::udpPort),
		Slide(s, "players", &Settings::maxPlayers, 2.f, float(kMaxSquad), 1.f, 0, ""),
		Setting("bitrate", ui::Segments("set.bitrate", {{"64 kbit/s"}, {"256 kbit/s"}}, s.settings.voiceBitrateKbps > 64 ? 1 : 0, [&s](int i) {
			s.settings.voiceBitrateKbps = i == 0 ? 64 : 256;
			s.Do(Kind::Settings);
		}).Width(290.f)),
		Slide(s, "jitter", &Settings::jitterPackets, 1.f, 12.f, 1.f, 0, " × 20 ms"),
	});
}

WidgetBuilder PlaySettings(Shell &s) {
	return ui::Column().Gap(2.f).Children({
		Setting("language", LanguagePicker(s)),
		Slide(s, "sensitivity", &Settings::mouseSensitivity, 0.02f, 0.6f, 0.01f, 2, "°"), Slide(s, "fov", &Settings::fov, 55.f, 110.f, 1.f, 0, "°"),
		Toggle(s, "subtitles", &Settings::subtitles), Toggle(s, "indicators", &Settings::accessibilityNoise),
		Slide(s, "brightness", &Settings::brightness, 60.f, 180.f, 1.f, 0, " %", 100.f),
		Setting("quality", ui::Segments("set.quality", {{"mute.set.quality.low"}, {"mute.set.quality.medium"}, {"mute.set.quality.high"}}, s.settings.quality, [&s](int i) {
			s.settings.quality = i;
			s.Do(Kind::Settings);
		}).Width(290.f)),
		Toggle(s, "fullscreen", &Settings::fullscreen),
	});
}

std::string ControlActionName(GameAction action) { return T(std::string("mute.control.") + ActionId(action)); }
std::string ControlGestureName(sdl3::ButtonEvent gesture) { return T(std::string("mute.control.gesture.") + GestureId(gesture)); }
std::string ControlPadName(PadElement element) { return PadElementLabel(element); }

PadElement CurrentPadElement(const Shell &s) {
	const PadElement selected = ToPadElement(s.padSelected);
	if (IsPadElement(selected))
		return selected;
	return kPadElementOrder.front();
}

std::string PadElementSummary(const ControlsConfig &cfg, PadElement element) {
	std::string out;
	for (size_t g = 0; g < kControlGestureCount; ++g)
		for (size_t a = 0; a < size_t(GameAction::Count); ++a)
			if (cfg.actions[a].pad[g] == element) {
				if (!out.empty())
					out += " / ";
				out += ControlActionName(GameAction(a));
				break;
			}
	return out;
}

std::string PadElementBindingsText(const Shell &s, PadElement element) {
	const ControlsConfig &cfg = s.settings.controls;
	std::string out;
	for (size_t g = 0; g < kControlGestureCount; ++g) {
		std::string actions;
		for (size_t a = 0; a < size_t(GameAction::Count); ++a)
			if (cfg.actions[a].pad[g] == element) {
				if (!actions.empty())
					actions += ", ";
				actions += ControlActionName(GameAction(a));
			}
		if (!actions.empty()) {
			if (!out.empty())
				out += "\n";
			out += ControlGestureName(GestureAt(g)) + " : " + actions;
		}
	}
	return out.empty() ? T("mute.controls.gamepad.unbound") : out;
}

WidgetBuilder ControlCell(Shell &s, GameAction action, size_t gesture, bool pad) {
	const uint64_t id = (uint64_t(pad) << 24) | (uint64_t(int(action)) << 8) | uint64_t(int(gesture));
	const auto capturing = [&s, action, gesture, pad] {
		return s.captureAction == int(action) && s.captureGesture == int(gesture) && s.capturePad == pad;
	};
	WidgetBuilder cell = ui::Row().Id(std::format("ctl.{}", id)).Class("control-key").Height(28.f).Width(126.f).Shrink(0.f).AlignItems(ui::Align::Center).Justify(ui::Justify::Center)
							  .Cursor(sdl3::SystemCursor::POINTER).OnClick([&s, action, gesture, pad] {
								  s.captureAction = int(action);
								  s.captureGesture = int(gesture);
								  s.capturePad = pad;
								  s.padListen = false;
								  s.Do(Command::Kind::Controls);
							  });
	cell.Child(ui::Text("").FontSize(12.f).Ellipsis().PassThrough().BindText([&s, action, gesture, pad, capturing] {
		if (capturing())
			return T("mute.controls.wait");
		const ActionBinding &b = s.settings.controls.actions[size_t(action)];
		return pad ? ControlPadName(b.pad[gesture]) : KeyChordLabel(b.keys[gesture], s.settings.controls.layout);
	}));
	return cell;
}

WidgetBuilder ControlTable(Shell &s, bool pad) {
	WidgetBuilder table = ui::Column().Gap(3.f).Width(ui::Length::Pct(100.f));
	table.Child(ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Padding(math::Sides{2.f, 0.f, 2.f, 4.f}).Children({
		ui::Text("mute.controls.action").Class("dim").FontSize(12.f).Grow().MinWidth(0.f),
		ui::Text("mute.controls.simple").Class("dim").FontSize(12.f).Width(126.f).TextAlign(ui::TextAlign::Center),
		ui::Text("mute.controls.double").Class("dim").FontSize(12.f).Width(126.f).TextAlign(ui::TextAlign::Center),
		ui::Text("mute.controls.long").Class("dim").FontSize(12.f).Width(126.f).TextAlign(ui::TextAlign::Center),
	}));
	for (size_t a = 0; a < size_t(GameAction::Count); ++a) {
		const GameAction action = GameAction(a);
		table.Child(ui::Row().Gap(6.f).Height(32.f).AlignItems(ui::Align::Center).Children({
			ui::Text("").FontSize(13.f).Grow().MinWidth(0.f).Ellipsis().BindText([action] { return ControlActionName(action); }),
			ControlCell(s, action, 0, pad),
			ControlCell(s, action, 1, pad),
			ControlCell(s, action, 2, pad),
		}));
	}
	return table;
}

WidgetBuilder PadImageWidget(Shell &s) {
	return ui::Custom([&s](sdl3::Canvas &c, const sdl3::FRect &r) {
		if (!s.padImages)
			s.padImages = std::make_shared<PadImageCache>();
		PadImageCache &img = *s.padImages;
		img.Ensure(c.Renderer());
		c.FillRect(r, sdl3::WithAlpha(style::kInk, 120));
		const float scale = std::min(r.w / 512.f, r.h / 317.f);
		const float w = 512.f * scale, h = 317.f * scale;
		const float ox = r.x + (r.w - w) * 0.5f, oy = r.y + (r.h - h) * 0.5f;
		s.padImageX = ox;
		s.padImageY = oy;
		s.padImageW = w;
		s.padImageH = h;
		const auto px = [&](float x) { return ox + x * scale; };
		const auto py = [&](float y) { return oy + y * scale; };
		const auto rect = [&](float x, float y, float rw, float rh) { return sdl3::FRect{px(x), py(y), rw * scale, rh * scale}; };
		const bool front = !s.padBack;
		const PadElement selected = CurrentPadElement(s);
		const float dz = s.settings.controls.gamepadDeadzone;
		const sdl3::Color bodyTint = sdl3::Rgba(214, 220, 212, 235);
		const sdl3::Color activeTint = sdl3::Rgba(120, 232, 164, 255);
		const sdl3::Color selectedTint = sdl3::Rgba(143, 201, 174, 190);
		auto &body = front ? img.front : img.back;
		if (body && *body) {
			c.Image(*body, {ox, oy, w, h}, bodyTint);
		} else { // repli si les images ne sont pas disponibles
			c.FillRoundRect({px(30), py(40), 452.f * scale, 230.f * scale}, 24.f * scale, sdl3::WithAlpha(style::kPlate, 230));
			c.StrokeRoundRect({px(30), py(40), 452.f * scale, 230.f * scale}, 24.f * scale, style::kEdge, 1.5f);
		}
		if (front) {
			std::optional<sdl3::Texture> *face = &img.face_abxy;
			switch (s.gamepadType) {
			case SDL_GAMEPAD_TYPE_PS3:
			case SDL_GAMEPAD_TYPE_PS4:
			case SDL_GAMEPAD_TYPE_PS5: face = &img.face_sony; break;
			case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
			case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
			case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
			case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: face = &img.face_bayx; break;
			default: break;
			}
			if (*face && **face)
				c.Image(**face, rect(363.f, 118.f, 103.f, 80.f));
		}
		for (const PadElement element : PadElementOrder()) {
			const PadElementImageAnchor anchor = PadElementImage(element);
			if (anchor.front != front)
				continue;
			const float cx = px(anchor.x), cy = py(anchor.y);
			const bool active = PadElementActive(element, s.padDown, s.padAxes, dz);
			const bool isSelected = element == selected;
			if (IsPadButton(element)) {
				if (img.button && *img.button) {
					if (active || isSelected)
						c.Image(*img.button, {cx - 25.f * scale, cy - 25.f * scale, 50.f * scale, 50.f * scale}, active ? activeTint : selectedTint);
				} else {
					c.FillCircle(cx, cy, 14.f * scale, active ? style::kAccent : isSelected ? style::kAmber : sdl3::WithAlpha(style::kDim, 140));
				}
			} else if (img.axis && *img.axis) {
				if (active || isSelected) {
					c.PushRotation(anchor.angle, cx, cy);
					c.Image(*img.axis, {cx - 25.f * scale, cy - 25.f * scale, 50.f * scale, 50.f * scale}, active ? activeTint : selectedTint);
					c.PopRotation();
				}
			}
			if (isSelected)
				c.StrokeRoundRect({cx - 28.f * scale, cy - 28.f * scale, 56.f * scale, 56.f * scale}, 5.f * scale, style::kAccent, 2.f);
			else if (active && !IsPadButton(element) && !(img.axis && *img.axis))
				c.StrokeRoundRect({cx - 22.f * scale, cy - 22.f * scale, 44.f * scale, 44.f * scale}, 4.f * scale, style::kAccent, 1.5f);
		}
		if (s.gamepadConnected) {
			auto &link = img.wired;
			if (link && *link)
				c.Image(*link, rect(486.f, 8.f, 17.f, 16.f), style::kAccent);
		}
	}).Id("pad.image").Width(512.f).Height(317.f).AlignSelf(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER)
		.OnMouseEvent([&s](const ui::PointerEvent &e) {
			if (e.kind != ui::PointerEvent::Kind::Click && e.kind != ui::PointerEvent::Kind::Press)
				return;
			if (s.padImageW <= 0.f || s.padImageH <= 0.f)
				return;
			const float x = (e.position.x - s.padImageX) / s.padImageW * 512.f;
			const float y = (e.position.y - s.padImageY) / s.padImageH * 317.f;
			const PadElement hit = PadElementAtImagePoint(x, y, !s.padBack);
			if (IsPadElement(hit) && s.padSelected != int(hit)) {
				s.padSelected = int(hit);
				s.padListen = false;
				s.Do(Command::Kind::Controls);
			}
		});
}

WidgetBuilder PadElementChip(Shell &s, PadElement element) {
	const bool selected = CurrentPadElement(s) == element;
	WidgetBuilder chip = ui::Row().Id(std::format("pad.el.{}", int(element))).Class("pick").Height(28.f).Grow().MinWidth(0.f)
							.Padding(math::Sides{7.f, 0.f, 7.f, 0.f}).Gap(6.f).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER)
							.OnClick([&s, element] {
								s.padSelected = int(element);
								s.padListen = false;
								s.Do(Command::Kind::Controls);
							});
	if (selected)
		chip.Class("selected");
	chip.Children({
		ui::Text("").Class("dim").FontSize(10.f).PassThrough().BindText([&s, element] {
			return PadElementActive(element, s.padDown, s.padAxes, s.settings.controls.gamepadDeadzone) ? std::string("●") : std::string("○");
		}),
		ui::Text("").FontSize(12.f).Grow().MinWidth(0.f).Ellipsis().PassThrough().BindText([element] { return PadElementLabel(element); }),
		ui::Text("").Class("dim").FontSize(11.f).Width(100.f).TextAlign(ui::TextAlign::Right).Ellipsis().PassThrough().BindText([&s, element] {
			return PadElementSummary(s.settings.controls, element);
		}),
	});
	return chip;
}

WidgetBuilder PadElementGrid(Shell &s) {
	WidgetBuilder grid = ui::Column().Gap(3.f).Width(ui::Length::Pct(100.f));
	const auto &order = kPadElementOrder;
	for (size_t i = 0; i < order.size(); i += 3) {
		WidgetBuilder row = ui::Row().Gap(4.f).Width(ui::Length::Pct(100.f));
		for (size_t c = 0; c < 3; ++c) {
			if (i + c < order.size())
				row.Child(PadElementChip(s, order[i + c]));
			else
				row.Child(ui::Box().Grow().MinWidth(0.f));
		}
		grid.Child(std::move(row));
	}
	return grid;
}

WidgetBuilder PadElementPanel(Shell &s) {
	ControlsConfig &cfg = s.settings.controls;
	const PadElement selected = CurrentPadElement(s);
	WidgetBuilder panel = ui::Column().Gap(8.f).Width(ui::Length::Pct(100.f)).Padding(math::Sides{12.f, 10.f, 12.f, 10.f}).Class("plate");
	panel.Child(ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
		ui::Button("◀").Id("pad.prev").Width(44.f).OnClick([&s, selected] {
			s.padSelected = int(StepPadElement(selected, -1));
			s.padListen = false;
			s.Do(Command::Kind::Controls);
		}),
		ui::Text("").FontSize(14.f).Grow().MinWidth(0.f).Ellipsis().TextAlign(ui::TextAlign::Center).BindText([&s] {
			return i18n::Fmt("mute.controls.gamepad.element", PadElementLabel(CurrentPadElement(s)));
		}),
		ui::Button("▶").Id("pad.next").Width(44.f).OnClick([&s, selected] {
			s.padSelected = int(StepPadElement(selected, 1));
			s.padListen = false;
			s.Do(Command::Kind::Controls);
		}),
	}));
	panel.Child(ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
		ui::Text("").Class("dim").FontSize(12.f).Grow().MinWidth(0.f).Ellipsis().BindText([&s] {
			const PadElement e = CurrentPadElement(s);
			return i18n::Fmt("mute.controls.gamepad.value", PadElementValue(e, s.padDown, s.padAxes));
		}),
		ui::Button("").Id("pad.listen").BindText([&s] {
			return s.padListen ? T("mute.controls.gamepad.listening.short") : T("mute.controls.gamepad.listen");
		}).OnClick([&s] {
			s.padListen = !s.padListen;
			s.captureAction = -1;
			s.Do(Command::Kind::Controls);
		}),
	}));
	panel.Child(ui::Text("").FontSize(12.f).BindText([&s] {
		return PadElementBindingsText(s, CurrentPadElement(s));
	}).WordWrap());
	if (s.padMode == 0) {
		panel.Child(ui::Text("mute.controls.gamepad.test.text").Class("dim").FontSize(11.f).WordWrap());
	} else {
		const int actionCount = int(GameAction::Count);
		const int actionIndex = std::clamp(s.padBindAction, 0, actionCount - 1);
		const auto stepAction = [&s, actionCount](int delta) {
			s.padBindAction = ((s.padBindAction + delta) % actionCount + actionCount) % actionCount;
			s.Do(Command::Kind::Controls);
		};
		panel.Child(ui::Text("mute.controls.gamepad.bind.text").Class("dim").FontSize(11.f).WordWrap());
		panel.Child(ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
			ui::Text("mute.controls.gamepad.bind.action").Class("dim").FontSize(12.f).Width(170.f),
			ui::Button("◀").Id("pad.action.prev").Width(40.f).OnClick([stepAction] { stepAction(-1); }),
			ui::Text("").FontSize(13.f).Grow().MinWidth(0.f).Ellipsis().TextAlign(ui::TextAlign::Center).BindText([&s] {
				return ControlActionName(GameAction(size_t(std::clamp(s.padBindAction, 0, int(GameAction::Count) - 1))));
			}),
			ui::Button("▶").Id("pad.action.next").Width(40.f).OnClick([stepAction] { stepAction(1); }),
		}));
		panel.Child(ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
			ui::Text("mute.controls.gamepad.bind.gesture").Class("dim").FontSize(12.f).Width(170.f),
			ui::Segments("pad.gesture", {{"mute.controls.simple"}, {"mute.controls.double"}, {"mute.controls.long"}}, s.padBindGesture, [&s](int i) {
				s.padBindGesture = std::clamp(i, 0, int(kControlGestureCount) - 1);
				s.Do(Command::Kind::Controls);
			}).Width(260.f),
		}));
		panel.Child(ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({
			ui::PrimaryButton("mute.controls.gamepad.bind.assign").Id("pad.assign").OnClick([&s, selected] {
				const GameAction action = GameAction(size_t(std::clamp(s.padBindAction, 0, int(GameAction::Count) - 1)));
				const size_t gesture = size_t(std::clamp(s.padBindGesture, 0, int(kControlGestureCount) - 1));
				BindPadElement(s.settings.controls, selected, action, gesture);
				s.padSelected = int(StepPadElement(selected, 1));
				s.padListen = false;
				s.Do(Command::Kind::Controls);
			}),
			ui::Button("mute.controls.gamepad.bind.skip").Id("pad.skip").OnClick([&s, selected] {
				s.padSelected = int(StepPadElement(selected, 1));
				s.Do(Command::Kind::Controls);
			}),
			ui::Button("mute.controls.gamepad.bind.clear").Id("pad.clear").OnClick([&s, selected] {
				ClearPadElement(s.settings.controls, selected);
				s.Do(Command::Kind::Controls);
			}),
		}));
		(void)actionIndex;
		(void)cfg;
	}
	return panel;
}

void SetPadRemapElement(Shell &s) {
	if (kPadElementOrder.empty()) {
		s.padSelected = -1;
		return;
	}
	const PadElement element = kPadElementOrder[size_t(std::clamp(s.padRemapStep, 0, int(kPadElementOrder.size()) - 1))];
	s.padSelected = int(element);
	s.padBack = !PadElementImage(element).front;
}

void StopPadRemap(Shell &s) {
	s.padRemap = false;
	s.padRemapStep = 0;
	s.padRemapDone = false;
	s.padRemapBinding.clear();
	s.Do(Command::Kind::Controls);
}

void StartPadRemap(Shell &s) {
	s.padRemap = true;
	s.padRemapStep = 0;
	s.padRemapDone = false;
	s.padRemapBinding.clear();
	s.captureAction = -1;
	s.padListen = false;
	SetPadRemapElement(s);
	s.Do(Command::Kind::Controls);
}

void AdvancePadRemap(Shell &s, int delta) {
	if (!s.padRemap)
		return;
	const int next = s.padRemapStep + delta;
	if (next < 0)
		return;
	if (next >= int(kPadElementOrder.size())) {
		// Fin de l'assistant : le mapping courant est conservé.
		s.padRemap = false;
		s.padRemapStep = 0;
		s.padRemapDone = true;
		s.padRemapBinding.clear();
		s.Do(Command::Kind::Controls);
		return;
	}
	s.padRemapStep = next;
	SetPadRemapElement(s);
	s.Do(Command::Kind::Controls);
}

WidgetBuilder PadRemapPanel(Shell &s) {
	const int total = int(kPadElementOrder.size());
	const int step = std::clamp(s.padRemapStep, 0, std::max(0, total - 1));
	const PadElement element = kPadElementOrder[size_t(step)];
	const bool button = IsPadButton(element);
	const bool trigger = element == PadElement::AxisLeftTrigger || element == PadElement::AxisRightTrigger;
	WidgetBuilder panel = ui::Column().Class("plate").Padding(math::Sides{14.f, 10.f, 14.f, 10.f}).Gap(8.f).Width(ui::Length::Pct(100.f));
	panel.Child(ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
		ui::Text("").Class("accent").FontSize(13.f).BindText([&s, total] {
			return i18n::Fmt("mute.controls.gamepad.remap.progress", std::min(s.padRemapStep + 1, total), total);
		}),
		ui::Text("mute.controls.gamepad.remap.navblocked").Class("dim").FontSize(11.f).Grow().MinWidth(0.f).WordWrap(),
	}));
	panel.Child(ui::Text("").FontSize(16.f).BindText([&s, step, button, trigger] {
		const PadElement current = kPadElementOrder[size_t(step)];
		if (button) {
			if (current == PadElementOf(sdl3::GamepadButton::LEFT_STICK))
				return i18n::Fmt("mute.controls.gamepad.remap.press.stick", T("mute.controls.gamepad.remap.stick.left"));
			if (current == PadElementOf(sdl3::GamepadButton::RIGHT_STICK))
				return i18n::Fmt("mute.controls.gamepad.remap.press.stick", T("mute.controls.gamepad.remap.stick.right"));
			return i18n::Fmt("mute.controls.gamepad.remap.press", PadElementLabel(current));
		}
		if (trigger)
			return T(current == PadElement::AxisLeftTrigger ? "mute.controls.gamepad.remap.pull.left" : "mute.controls.gamepad.remap.pull.right");
		const bool right = current == PadElement::AxisRightXNegative || current == PadElement::AxisRightXPositive ||
						   current == PadElement::AxisRightYNegative || current == PadElement::AxisRightYPositive;
		const char *const stick = right ? "mute.controls.gamepad.remap.stick.right" : "mute.controls.gamepad.remap.stick.left";
		const char *direction = "mute.controls.gamepad.remap.dir.up";
		switch (current) {
		case PadElement::AxisLeftXNegative:
		case PadElement::AxisRightXNegative: direction = "mute.controls.gamepad.remap.dir.left"; break;
		case PadElement::AxisLeftXPositive:
		case PadElement::AxisRightXPositive: direction = "mute.controls.gamepad.remap.dir.right"; break;
		case PadElement::AxisLeftYNegative:
		case PadElement::AxisRightYNegative: direction = "mute.controls.gamepad.remap.dir.up"; break;
		case PadElement::AxisLeftYPositive:
		case PadElement::AxisRightYPositive: direction = "mute.controls.gamepad.remap.dir.down"; break;
		default: break;
		}
		return i18n::Fmt("mute.controls.gamepad.remap.move", T(stick), T(direction));
	}).WordWrap());
	panel.Child(ui::Text("").Class("dim").FontSize(12.f).BindText([&s] {
		return i18n::Fmt("mute.controls.gamepad.remap.current", s.padRemapBinding.empty() ? std::string("—") : s.padRemapBinding);
	}).WordWrap());
	panel.Child(ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
		ui::Button("mute.controls.gamepad.remap.prev").Id("pad.remap.prev").OnClick([&s] { AdvancePadRemap(s, -1); }),
		ui::Button("mute.controls.gamepad.remap.skip").Id("pad.remap.skip").OnClick([&s] { AdvancePadRemap(s, 1); }),
		ui::Spacer(),
		ui::Button("mute.controls.gamepad.remap.cancel").Id("pad.remap.cancel").OnClick([&s] { StopPadRemap(s); }),
	}));
	return panel;
}

WidgetBuilder ControlsGamepad(Shell &s) {
	ControlsConfig &cfg = s.settings.controls;
	WidgetBuilder page = ui::Column().Gap(8.f).Width(ui::Length::Pct(100.f));
	if (s.padRemap) {
		page.Child(PadRemapPanel(s));
		page.Child(PadImageWidget(s));
		page.Child(ui::Text("").Class("dim").FontSize(12.f).AlignSelf(ui::Align::Center).BindText([&s] {
			return i18n::Fmt("mute.controls.gamepad.live", s.padAxes[0], s.padAxes[1], s.padAxes[2], s.padAxes[3], std::clamp(s.padAxes[4], 0.f, 1.f), std::clamp(s.padAxes[5], 0.f, 1.f));
		}));
		page.Child(ui::Text("mute.controls.gamepad.elements").Class("dim").FontSize(12.f));
		page.Child(PadElementGrid(s));
		return page;
	}
	page.Child(ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
		Icon(MI::GAMEPAD, 20.f).Class(s.gamepadConnected ? "accent" : "dim").Width(20.f).Height(20.f),
		ui::Text("").FontSize(14.f).Grow().MinWidth(0.f).Ellipsis().BindText([&s] {
			return s.gamepadConnected ? i18n::Fmt("mute.controls.gamepad.connected", s.gamepadName) : T("mute.controls.gamepad.none");
		}),
		ui::Button("mute.controls.gamepad.refresh").OnClick([&s] { s.Do(Command::Kind::GamepadRefresh); }),
	}));
	page.Child(ui::Row().Gap(12.f).AlignItems(ui::Align::Center).Children({
		ui::Text("mute.controls.gamepad.enabled").Class("dim").Grow(),
		ui::Switch().BindChecked([&s] { return s.settings.controls.gamepadEnabled; }, [&s](bool on) {
			s.settings.controls.gamepadEnabled = on;
			s.Do(Command::Kind::Controls);
		}),
	}));
	page.Child(ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
		ui::Text("mute.controls.gamepad.deadzone").Class("dim").Width(190.f),
		ui::Slider(0.f, 0.6f).Id("controls.deadzone").Step(0.05f).ShowValue(0, " %").Width(210.f)
			.BindValue([&s] { return s.settings.controls.gamepadDeadzone * 100.f; }, [&s](float v) {
				s.settings.controls.gamepadDeadzone = v / 100.f;
				s.Do(Command::Kind::Controls);
			}),
		ui::Text("mute.controls.gamepad.look").Class("dim").Width(150.f),
		ui::Slider(0.5f, 8.f).Id("controls.look").Step(0.1f).ShowValue(1).Width(170.f)
			.BindValue([&s] { return s.settings.controls.gamepadLookSpeed; }, [&s](float v) {
				s.settings.controls.gamepadLookSpeed = v;
				s.Do(Command::Kind::Controls);
			}),
	}));
	page.Child(ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
		ui::Text("mute.controls.gamepad.invert").Class("dim").Grow(),
		ui::Switch().BindChecked([&s] { return s.settings.controls.invertLookY; }, [&s](bool on) {
			s.settings.controls.invertLookY = on;
			s.Do(Command::Kind::Controls);
		}),
	}));
	page.Child(ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
		ui::Text("mute.controls.gamepad.remap.text").Class("dim").FontSize(12.f).Grow().MinWidth(0.f).WordWrap(),
		ui::PrimaryButton("mute.controls.gamepad.remap").Id("pad.remap").Disabled(!s.gamepadConnected).OnClick([&s] { StartPadRemap(s); }),
	}));
	page.Child(ui::Segments("pad.view", {{"mute.controls.gamepad.byelement"}, {"mute.controls.gamepad.byaction"}}, s.padView, [&s](int i) {
		s.padView = std::clamp(i, 0, 1);
		s.captureAction = -1;
		s.padListen = false;
		s.Do(Command::Kind::Controls);
	}).Width(ui::Length::Pct(100.f)));
	if (s.padView == 0) {
		page.Child(ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
			ui::Segments("pad.mode", {{"mute.controls.gamepad.test"}, {"mute.controls.gamepad.bind"}}, s.padMode, [&s](int i) {
				s.padMode = std::clamp(i, 0, 1);
				s.padListen = false;
				s.captureAction = -1;
				if (s.padMode == 1 && !IsPadElement(ToPadElement(s.padSelected)))
					s.padSelected = int(kPadElementOrder.front());
				s.Do(Command::Kind::Controls);
			}).Width(320.f),
			ui::Spacer(),
			ui::Button("").Id("pad.side").BindText([&s] {
				return s.padBack ? T("mute.controls.gamepad.side.back") : T("mute.controls.gamepad.side.front");
			}).OnClick([&s] {
				s.padBack = !s.padBack;
				s.Do(Command::Kind::Controls);
			}),
		}));
		page.Child(PadImageWidget(s));
		page.Child(ui::Text("").Class("dim").FontSize(12.f).AlignSelf(ui::Align::Center).BindText([&s] {
			return i18n::Fmt("mute.controls.gamepad.live", s.padAxes[0], s.padAxes[1], s.padAxes[2], s.padAxes[3], std::clamp(s.padAxes[4], 0.f, 1.f), std::clamp(s.padAxes[5], 0.f, 1.f));
		}));
		page.Child(PadElementPanel(s));
		page.Child(ui::Text("mute.controls.gamepad.elements").Class("dim").FontSize(12.f));
		page.Child(PadElementGrid(s));
	} else {
		page.Child(ui::Text("mute.controls.gamepad.mapping").Class("dim").FontSize(12.f).WordWrap());
		page.Child(ControlTable(s, true));
	}
	(void)cfg;
	return page;
}

WidgetBuilder ControlsScreen(Shell &s) {
	ControlsConfig &cfg = s.settings.controls;
	WidgetBuilder banner = ui::Row().Class("alarm").Padding(math::Sides{14.f, 7.f, 14.f, 8.f}).Gap(8.f).BindShown([&s] { return s.captureAction >= 0 || s.padListen; }).Children({
		ui::Text("").FontSize(13.f).BindText([&s] {
			if (s.padListen)
				return T("mute.controls.gamepad.listening");
			if (s.captureAction < 0 || size_t(s.captureAction) >= size_t(GameAction::Count))
				return std::string{};
			const std::string action = ControlActionName(GameAction(s.captureAction));
			const std::string gesture = ControlGestureName(GestureAt(size_t(std::clamp(s.captureGesture, 0, int(kControlGestureCount) - 1))));
			return i18n::Fmt(s.capturePad ? "mute.controls.capture.pad" : "mute.controls.capture.key", action, gesture);
		}),
	});
	WidgetBuilder tabs = ui::Segments("controls.tabs", {{"mute.controls.tab.keyboard", ui::icons::Codepoint(MI::KEYBOARD)}, {"mute.controls.tab.gamepad", ui::icons::Codepoint(MI::GAMEPAD)}}, s.controlsTab,
									 [&s](int i) {
										 s.controlsTab = i;
										 s.captureAction = -1;
										 s.padListen = false;
										 s.padRemap = false;
										 s.padRemapStep = 0;
										 s.padRemapDone = false;
										 s.padRemapBinding.clear();
										 s.Do(Command::Kind::Controls);
									 }).Width(ui::Length::Pct(100.f));
	WidgetBuilder page = ui::Column().Gap(8.f).Width(ui::Length::Pct(100.f));
	if (s.controlsTab == 0) {
		const KeyboardLayout current = cfg.layout;
		page.Child(ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
			ui::Text("mute.controls.layout").Class("dim").Grow(),
			ui::Segments("controls.layout", {{"AZERTY"}, {"QWERTY"}}, int(current), [&s](int i) {
				s.settings.controls.layout = i == 1 ? KeyboardLayout::Qwerty : KeyboardLayout::Azerty;
				s.Do(Command::Kind::Controls);
			}).Width(220.f),
			ui::Button("mute.controls.reset").OnClick([&s] {
				s.settings.controls.ResetDefaults();
				s.captureAction = -1;
				s.padListen = false;
				s.padRemap = false;
				s.padRemapStep = 0;
				s.padRemapDone = false;
				s.padRemapBinding.clear();
				s.Do(Command::Kind::Controls);
			}),
		}));
		page.Child(ui::Text("mute.controls.keyboard.text").Class("dim").FontSize(12.f).WordWrap());
		page.Child(ControlTable(s, false));
	} else {
		page.Child(ControlsGamepad(s));
	}
	page.Child(ui::Text("mute.controls.hint").Class("dim").FontSize(11.f).WordWrap());
	return ui::Column().Gap(10.f).Width(ui::Length::Pct(100.f)).Children({std::move(banner), std::move(tabs), std::move(page)});
}

WidgetBuilder SettingsScreen(Shell &s) {
	WidgetBuilder page = s.settingsTab == 0 ? AudioSettings(s) : s.settingsTab == 1 ? NetworkSettings(s) : s.settingsTab == 2 ? PlaySettings(s) : ControlsScreen(s);
	return ui::Column().Children({
		TopBar(s, "mute.menu.settings", "mute.back"),
		ui::Column().Grow().MinHeight(0.f).Padding(20.f).Gap(12.f).AlignItems(ui::Align::Center).Children({
			ui::Segments("tabs", {{"mute.set.tab.audio", ui::icons::Codepoint(MI::HEADPHONES)}, {"mute.set.tab.network", ui::icons::Codepoint(MI::LAN)}, {"mute.set.tab.play", ui::icons::Codepoint(MI::SPORTS_ESPORTS)},
								  {"mute.set.tab.controls", ui::icons::Codepoint(MI::GAMEPAD)}}, s.settingsTab,
						 [&s](int i) {
							 s.settingsTab = i;
							 s.captureAction = -1;
							 s.padListen = false;
							 s.padRemap = false;
							 s.padRemapStep = 0;
							 s.Do(Command::Kind::Controls);
						 }).Width(ui::Length::Pct(100.f)).MaxWidth(820.f),
			ui::Scroll().Id("settings").Class("plate").Width(ui::Length::Pct(100.f)).MaxWidth(820.f).Grow().MinHeight(0.f).Padding(math::Sides{22.f, 14.f, 22.f, 14.f}).Child(std::move(page)),
		}),
	});
}

WidgetBuilder Credits(Shell &s) {
	WidgetBuilder text = ui::Column().Class("plate").Width(ui::Length::Pct(100.f)).MaxWidth(720.f).Padding(28.f).Gap(12.f);
	for (const char *part : {"game", "assets", "sound", "engine"})
		text.Children({Heading(Key("mute.credits.", part)), ui::Text(Key("mute.credits.", part) + ".text").Class("dim").WordWrap()});
	return ui::Column().Children({TopBar(s, "mute.menu.credits", "mute.back.menu"), ui::Column().Grow().Padding(20.f).AlignItems(ui::Align::Center).Child(std::move(text))});
}

// ── Trajet, pause, bilan ─────────────────────────────────────────────────────

WidgetBuilder Transit(Shell &s) {
	const std::string id = MapName(s.mission.map);
	WidgetBuilder line = ui::Row().Gap(14.f).AlignItems(ui::Align::Center).Children({
		ui::ProgressBar().Grow().Height(6.f).BindValue([&s] { return s.missionState.evacuation; }),
		ui::Text("").BindText([&s] { return style::Clock((1.f - s.missionState.evacuation) * kTransitSeconds + 0.9f); }),
	});
	WidgetBuilder card = ui::Column().Class("plate").Width(620.f).Padding(20.f).Gap(9.f).Children({
		ui::Row().AlignItems(ui::Align::Center).Children({ui::Text("mute.map." + id).FontSize(22.f), ui::Spacer(), Dim(DifficultyLabel(s.mission))}),
		ui::Text("mute.map." + id + ".brief").Class("dim").WordWrap(),
		ui::Text("").Class("amber").BindText([&s] { return i18n::Fmt("mute.transit.quota", style::Number(s.missionState.quota)); }),
		std::move(line),
		ui::Row().AlignItems(ui::Align::Center).Children({Dim(std::format("mute.tip.{}", s.mission.seed % 14u)).WordWrap().Grow().MinWidth(0.f)}),
	});
	if (s.Leads())
		card.Child(ui::Row().Children({ui::Spacer(), ui::Button("mute.transit.skip").Id("arrive").OnClick([&s] { s.Do(Kind::Arrive); })}));
	return ui::Column().AlignItems(ui::Align::Center).Padding(26.f).Children({ui::Spacer(), std::move(card)});
}

WidgetBuilder Pause(Shell &s) {
	WidgetBuilder menu = ui::Column().Class("plate").Width(400.f).Shrink(0.f).Padding(22.f).Gap(8.f).Children({
		ui::Text(s.Online() ? "mute.pause.online" : "mute.pause.title").FontSize(20.f), Dim(s.Online() ? "mute.pause.online.text" : "mute.pause.text").WordWrap(), Divider(),
		ui::PrimaryButton("mute.pause.resume").Id("resume").OnClick([&s] { s.Do(Kind::Resume); }),
		ui::Button("mute.menu.settings").Id("settings").OnClick([&s] { s.Do(Kind::OpenSettings); }),
	});
	if (!s.address.empty())
		menu.Child(ui::Button("mute.pause.copy").Id("copy").OnClick([&s] { s.Do(Kind::CopyAddress); }));
	const auto quick = [&s](std::string_view id, float Settings::*field, float lo, float hi, float step, int decimals, std::string_view suffix, float scale) {
		return ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({ui::Text(Key("mute.set.", id)).Class("dim").Width(130.f), ui::Slider(lo, hi).Id(Key("quick.", id)).Grow().MinWidth(0.f).Step(step).ShowValue(decimals, suffix)
			.BindValue([&s, field, scale] { return s.settings.*field * scale; }, [&s, field, scale](float v) {
				s.settings.*field = v / scale;
				s.Do(Kind::Settings);
			})});
	};
	menu.Children({Divider(), quick("master", &Settings::masterVolume, 0.f, 100.f, 1.f, 0, " %", 100.f), quick("brightness", &Settings::brightness, 60.f, 180.f, 1.f, 0, " %", 100.f),
				   quick("sensitivity", &Settings::mouseSensitivity, 0.02f, 0.6f, 0.01f, 2, "°", 1.f), Divider()});
	if (s.Leads())
		menu.Child(ui::Button("mute.pause.save").Id("save").OnClick([&s] { s.Do(Kind::SaveGame); }));
	if (s.Leads())
		menu.Child(ui::Button("mute.pause.lobby").Id("abandon").OnClick([&s] { s.Do(Kind::Abandon); }));
	menu.Child(ui::DangerButton(s.mode == GameMode::Host ? "mute.pause.close" : "mute.pause.leave").Id("leave").OnClick([&s] { s.Do(Kind::Leave); }));
	return ui::Column().Background({6, 8, 8, 150}).Justify(ui::Justify::Center).AlignItems(ui::Align::Center).Child(std::move(menu));
}

WidgetBuilder Figure(std::string_view key, std::string value, std::string_view tone = {}) {
	WidgetBuilder number = ui::Text(value).FontSize(24.f);
	if (!tone.empty())
		number.Class(std::string(tone));
	return ui::Column().Grow().MinWidth(0.f).Gap(4.f).Children({Dim(key), std::move(number)});
}

WidgetBuilder Report(Shell &s) {
	const net::MissionResult &r = s.result;
	uint32_t broken = 0;
	for (const net::PlayerTally &p : r.players)
		broken += p.brokenValue;
	constexpr float kWide = 88.f;
	const auto cell = [](std::string text, bool head) { return (head ? Dim(text) : ui::Text(text)).Width(kWide).Shrink(0.f).TextAlign(ui::TextAlign::Right); };
	WidgetBuilder table = ui::Column().Gap(6.f).Child(ui::Row().Gap(8.f).Children({
		Dim("mute.report.robot").Grow().MinWidth(0.f), cell("mute.report.brought", true), cell("mute.report.items", true), cell("mute.report.broken", true), cell("mute.report.noises", true), cell("mute.report.downs", true),
		cell("mute.report.revives", true), cell("mute.report.distance", true),
	}));
	for (const net::PlayerTally &p : r.players)
		table.Children({Divider(), ui::Row().Gap(8.f).AlignItems(ui::Align::Center).Children({
			ui::Row().Grow().MinWidth(0.f).Gap(8.f).AlignItems(ui::Align::Center).Children({Icon(p.alive ? MI::CHECK : MI::CLOSE, 16.f).Class(p.alive ? "accent" : "rust"), ui::Text(p.name).Ellipsis().Grow().MinWidth(0.f).Class(p.id == s.self ? "accent" : "")}),
			cell(style::Number(p.collectedValue), false), cell(std::to_string(p.items), false), cell(style::Number(p.brokenValue), false), cell(std::to_string(p.noises), false), cell(std::to_string(p.downs), false),
			cell(std::to_string(p.revives), false), cell(std::format("{:.0f} m", double(p.distance)), false),
		})});
	WidgetBuilder actions = ui::Row().Gap(10.f).Shrink(0.f).AlignItems(ui::Align::Center);
	actions.Child(ui::Button("mute.report.leave").Id("leave").OnClick([&s] { s.Do(Kind::Leave); }));
	actions.Child(ui::Spacer());
	if (s.Leads())
		actions.Children({ui::Button("mute.report.again").Id("replay.same").OnClick([&s] { s.Do(Kind::Replay, 0); }), ui::PrimaryButton("mute.report.lobby").Id("replay.new").OnClick([&s] { s.Do(Kind::Replay, 1); })});
	else
		actions.Child(Dim("mute.report.wait"));
	const bool won = r.success != 0;
	return ui::Column().Background({6, 8, 8, 170}).Justify(ui::Justify::Center).AlignItems(ui::Align::Center).Child(ui::Column().Class("plate").Width(880.f).Padding(28.f).Gap(16.f).SlideIn(0.35f).Children({
		ui::Row().AlignItems(ui::Align::End).Children({ui::Text(won ? "mute.report.won" : "mute.report.lost").FontSize(34.f).Class(won ? "accent" : "rust"), ui::Spacer(), Dim(Key("mute.map.", MapName(s.mission.map)))}),
		ui::Text(won ? "mute.report.won.text" : "mute.report.lost.text").Class("dim").WordWrap(),
		ui::Row().Gap(18.f).Children({
			Figure("mute.report.extracted", style::Number(r.collected) + " / " + style::Number(r.quota), won ? "accent" : "amber"), Figure("mute.report.lostvalue", style::Number(broken), broken > 0 ? "rust" : ""),
			Figure("mute.report.noise", std::to_string(r.noiseEvents)), Figure("mute.report.time", style::Clock(r.elapsedSeconds)),
		}),
		std::move(table), Divider(), std::move(actions),
	}));
}

} // namespace

std::string DifficultyLabel(const MissionSetup &mission) {
	return mission.difficulty == Difficulty::Custom && !mission.custom.name.empty() ? mission.custom.name : Key("mute.difficulty.", DifficultyName(mission.difficulty));
}

void Shell::SetPlan(const LevelData &site) {
	plan.clear();
	storeys = 1;
	float height = 0.f;
	for (const Room &room : site.rooms) {
		if (room.storey < 0) // les sous-sols se découvrent sur place
			continue;
		plan.push_back({room.box, room.storey, room.kind == RoomKind::Atrium || room.kind == RoomKind::Corridor || room.kind == RoomKind::Stairs, room.Contains(site.extractionCenter)});
		storeys = std::max(storeys, room.storey + 1);
		height = std::max(height, room.box.max.z - site.Bounds().min.z);
	}
	planLift = std::max(7.f, height * 0.42f);
	++planVersion;
}

uint64_t ScreenKey(const Shell &s) {
	ui::Signature k;
	k.Add(int(s.page)).Add(s.settings.language).Add(i18n::I18n().Version()).Add(int(s.mode)).Add(s.noticeBad).Add(s.address);
	switch (s.page) {
	case Page::Boot: k.Add(s.notice); break;
	case Page::Main: k.Add(s.micOpen); break;
	case Page::Lobby:
	case Page::Transit:
		k.Add(int(s.mission.map)).Add(int(s.mission.mapSize)).Add(int(s.mission.difficulty)).Add(s.mission.seed).Add(s.Leads() ? uint32_t(s.mission.quota != 0) : s.mission.quota).Add(s.planVersion).Add(s.chat.size()).Add(s.maxPlayers);
		for (const Member &m : s.members)
			k.Add(m.id).Add(m.name).Add(m.ready);
		if (!s.chat.empty())
			k.Add(s.chat.back());
		k.Add(s.mission.custom.name).Add(s.modes.Version());
		break;
	case Page::Modes: k.Add(s.modes.Version()).Add(s.modes.tab).Add(s.modes.subject).Add(int(s.modesFrom)).Add(s.asking.has_value()); break;
	case Page::Join:
		k.Add(s.joining);
		for (const net::lan::Found &g : s.games)
			k.Add(g.advert.sessionId).Add(g.advert.name).Add(g.advert.info).Add(int(g.advert.players)).Add(g.advert.started).Add(g.address);
		break;
	case Page::Server: k.Add(s.serverRunning).Add(s.serverLog.size()).Add(s.serverPlayers).Add(s.serverLog.empty() ? std::string{} : s.serverLog.back()); break;
	case Page::Settings:
		k.Add(s.settingsTab).Add(s.settings.micEnabled).Add(int(s.settings.voiceMode)).Add(s.settings.voiceBitrateKbps).Add(s.settings.quality).Add(s.settings.microphoneDevice).Add(s.microphones.size());
		k.Add(s.controlsTab).Add(s.captureAction).Add(s.captureGesture).Add(s.capturePad).Add(int(s.settings.controls.layout)).Add(s.gamepadConnected);
		k.Add(s.padSelected).Add(s.padMode).Add(s.padView).Add(s.padBindAction).Add(s.padBindGesture).Add(s.padBack).Add(s.padListen);
		k.Add(s.padRemap).Add(s.padRemapStep).Add(s.padRemapDone);
		break;
	case Page::Report: k.Add(s.result.collected).Add(s.result.players.size()).Add(int(s.mission.seed)); break;
	default: break;
	}
	return k.value;
}

ui::WidgetBuilder BuildScreen(Shell &s) {
	switch (s.page) {
	case Page::Boot: return Boot(s);
	case Page::Main: return MainMenu(s);
	case Page::Join: return Join(s);
	case Page::Lobby: return Lobby(s);
	case Page::Server: return Server(s);
	case Page::Settings: return SettingsScreen(s);
	case Page::Credits: return Credits(s);
	case Page::Transit: return Transit(s);
	case Page::Pause: return Pause(s);
	case Page::Report: return Report(s);
	case Page::Modes: return BuildModes(s);
	case Page::Game:
	case Page::Count: break;
	}
	return ui::Box().PassThrough();
}

} // namespace mute
