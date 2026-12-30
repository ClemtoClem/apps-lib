// interface.cpp — Fenêtre : menus, transport, onglets de projets, espace ancrable, état, boîtes.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>

namespace daw {

namespace {

constexpr std::array<std::string_view, 9> kPanels = {"song", "beat", "pianoroll", "automation", "mixer", "analysis", "plugins", "browser", "inspector"};
constexpr std::array<int, 4> kRates = {44100, 48000, 88200, 96000};
constexpr std::array<int, 7> kBuffers = {64, 128, 256, 512, 1024, 2048, 4096};

/// Feuille de style déduite du thème : seules les formes sont fixées ici.
std::string Css(const ui::Theme &t) {
	std::string css = R"(
:root { color: $text; font-size: 13px; accent-color: $accent; widget-color: $widget; widget-hover-color: $hover; widget-active-color: $active; }
.bar { background-color: $title; }
.lcd { background-color: $back; border-radius: 5px; }
.lcd-main { font-size: 19px; font-weight: 700; color: $accent; }
.lcd-small { font-size: 11px; color: $dim; }
.param-name { font-size: 11px; color: $dim; }
.param-value { font-size: 11px; color: $text; }
.hint { font-size: 12px; color: $dim; }
.warn { font-size: 12px; font-weight: 700; color: $danger; }
.status { background-color: $title; font-size: 12px; color: $dim; }
.header { background-color: $panel; }
.header-active { background-color: $active; }
.strip { background-color: $panel; border-radius: 5px; }
.strip-active { background-color: $active; border-radius: 5px; }
.slot { background-color: $widget; border-radius: 4px; font-size: 11px; }
.slot-active { background-color: $hover; border-radius: 4px; font-size: 11px; font-weight: 700; }
.mini { font-size: 11px; border-radius: 4px; padding: 0px; background-color: $widget; }
.mini:hover { background-color: $hover; }
.mute:checked { background-color: $danger; color: $accentText; }
.solo:checked { background-color: $warning; color: $accentText; }
.seg { font-size: 12px; border-radius: 4px; background-color: $widget; }
.seg:hover { background-color: $hover; }
.seg:checked { background-color: $accent; color: $accentText; }
.group { background-color: $title; border-radius: 6px; }
.title { font-size: 15px; font-weight: 700; }
.dock-tabs { background-color: $title; }
.dock-body { background-color: $back; }
.docktab { background-color: $title; border-radius: 4px; }
.docktab:hover { background-color: $hover; }
.docktab:checked { background-color: $panel; color: $accent; }
.project { background-color: $panel; border-radius: 5px; font-size: 12px; }
.project-active { background-color: $active; border-radius: 5px; font-size: 12px; }
)";
	const auto hex = [](sdl3::Color c) { return std::format("#{:02x}{:02x}{:02x}", c.r, c.g, c.b); };
	const std::pair<std::string_view, sdl3::Color> colors[] = {{"$accentText", t.accentText}, {"$accent", t.accent}, {"$widget", t.widget}, {"$hover", t.widgetHover}, {"$active", t.widgetActive},
															   {"$title", t.title}, {"$text", t.text}, {"$dim", t.textDim}, {"$back", t.background}, {"$panel", t.panel},
															   {"$danger", t.danger}, {"$warning", t.warning}};
	for (const auto &[name, color] : colors)
		for (size_t at = css.find(name); at != std::string::npos; at = css.find(name, at))
			css.replace(at, name.size(), hex(color));
	return css;
}

ui::MenuItem Separator() {
	ui::MenuItem item;
	item.separator = true;
	return item;
}

ui::WidgetBuilder Divider() { return ui::Separator().Vertical().Width(9.f).Height(26.f).Shrink(0.f); }

} // namespace

// ── Briques ─────────────────────────────────────────────────────────────────

sdl3::Color DawApp::NamedColor(std::string_view name) const { return sdl3::Color::FromName(name).value_or(Theme().info); }

ui::WidgetBuilder DawApp::Tool(Icon icon, std::string_view tooltipKey, std::function<void()> run) const {
	return ui::ToolButton(Glyph(icon)).Width(28.f).Height(28.f).Shrink(0.f).Tooltip(T(tooltipKey)).OnClick(std::move(run));
}

ui::WidgetBuilder DawApp::ActionButton(Icon icon, std::string_view action) {
	std::string tip = T(std::format("daw.action.{}", action));
	if (const ui::KeyMap::Binding *b = m_keymap.Find(action); b && b->chord.Valid())
		tip += std::format(" ({})", b->chord.ToString());
	return ui::ToolButton(Glyph(icon)).Width(30.f).Height(30.f).Shrink(0.f).Tooltip(tip).OnClick([this, id = std::string(action)] { Run(id); });
}

ui::WidgetBuilder DawApp::SnapBox(ui::TimeAxis &axis, std::string id) {
	std::vector<std::string> options = {T("daw.snap.bar"), "1/2", "1/4", "1/8", "1/16", "1/32", "1/8t", "1/16t", T("daw.snap.free")};
	return ui::Row().Gap(5.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
		ui::Text(T("daw.snap")).Class("hint"),
		ui::ComboBox().Id(id).Width(92.f).Height(26.f).Options(std::move(options)).BindIndex(
			[this, ax = &axis] {
				const std::array<int64_t, 9> steps = {P().BarTicks(), kBeat * 2, kBeat, kBeat / 2, kBeat / 4, kBeat / 8, kBeat / 3, kBeat / 6, 1};
				const auto it = std::ranges::find(steps, ax->snap);
				return it == steps.end() ? 8 : int(it - steps.begin());
			},
			[this, ax = &axis](int i) { SetSnap(*ax, i); }),
		ui::ToolButton(Glyph(Icon::GRID_ON)).Id(id + ".magnet").Width(26.f).Height(26.f).Shrink(0.f).Tooltip(T("daw.snap.magnet")).BindChecked([ax = &axis] { return ax->Step() > 1; }).OnClick([ax = &axis] {
			ax->magnet = ax->Step() <= 1;
			if (ax->snap <= 1) // « Libre » : rallumer l'aimant demande un pas
				ax->snap = kBeat / 4;
		}),
	});
}

ui::WidgetBuilder DawApp::ZoomButtons(ui::TimeAxis &, std::string_view panel) {
	const auto button = [&](Icon icon, const char *action) {
		return Tool(icon, std::format("daw.action.{}", action), [this, action, panel = std::string(panel)] {
			m_focusPanel = panel;
			Run(action);
		});
	};
	return ui::Row().Shrink(0.f).Children({button(Icon::ZOOM_OUT, "zoom_out"), button(Icon::ZOOM_IN, "zoom_in"), button(Icon::FIT_SCREEN, "zoom_fit")});
}

ui::WidgetBuilder DawApp::ColorMenu(std::string_view current, std::function<void(std::string_view)> pick) const {
	ui::WidgetBuilder row = ui::Row().Wrap().Gap(4.f);
	for (const std::string_view name : TrackColors())
		row.Child(ui::Box().Width(20.f).Height(20.f).Shrink(0.f).BorderRadius(math::Corners{4.f}).Background(NamedColor(name)).Border(math::Sides{name == current ? 2.f : 0.f}, Theme().text)
					  .OnButtonLeft([pick, name] { pick(name); }));
	return row;
}

void DawApp::Say(std::string text, bool warning) {
	m_message = std::move(text);
	m_messageWarning = warning;
	m_messageUntil = m_time + (warning ? 8.0 : 4.0);
}

void DawApp::SaveSettings() {
	if (!m_options.isolated && !m_settings.Save(ConfigFile("settings.json")))
		Say(T("daw.message.settings.failed"), true);
}

void DawApp::ShowPanel(std::string_view id) {
	if (m_dock.Reveal(id))
		++m_structure;
	m_focusPanel = id;
}

void DawApp::SetLanguage(const std::string &code) { m_nextLanguage = code; }

void DawApp::ApplyTheme() {
	const ui::Theme theme = m_settings.theme == "light" ? ui::LightTheme() : m_settings.theme == "contrast" ? ui::ContrastTheme() : ui::MidnightTheme();
	Ui().Style() = theme;
	m_ui->SetTheme(theme);
	m_ui->ClearSheets();
	m_ui->Sheet(ui::StyleSheet::Parse(Css(theme), "daw"));
	++m_structure;
}

// ── Montage ─────────────────────────────────────────────────────────────────

ui::DockState DawApp::DefaultDock() const {
	ui::DockState s;
	s.regions[0] = ui::DockRegion({"browser"}, "browser", 180.f);
	s.regions[1] = ui::DockRegion({"song", "beat", "pianoroll", "automation"}, "song", 500.f);
	s.regions[2] = ui::DockRegion({"inspector"}, "inspector", 780.f);
	s.regions[3] = ui::DockRegion({"mixer", "analysis", "plugins"}, "mixer", 550.f);
	return s;
}

/// (Re)lit les titres traduits ; l'arbre suit à la prochaine image.
void DawApp::BuildInterface() {
	static constexpr std::array<Icon, 9> kIcons = {Icon::QUEUE_MUSIC, Icon::GRID_VIEW, Icon::PIANO, Icon::SHOW_CHART, Icon::TUNE, Icon::GRAPHIC_EQ, Icon::EXTENSION, Icon::LIBRARY_MUSIC, Icon::SETTINGS_INPUT_COMPONENT};
	m_dock.catalog.clear();
	for (size_t i = 0; i < kPanels.size(); ++i)
		m_dock.catalog.push_back({std::string(kPanels[i]), T(std::format("daw.panel.{}", kPanels[i])), Glyph(kIcons[i]), false, false});
	m_dock.Retitle();
	for (const auto &e : m_editors) { // libellés portés par les modèles de vue
		e->synced = 0;
		Sync(*e);
	}
	m_title.clear();
	++m_libraryVersion;
	++m_structure;
}

uint64_t DawApp::RootKey() {
	if (m_dock.TakeChanged())
		++m_structure;
	ui::Signature key;
	key.Add(m_structure).Add(m_current).Add(m_editors.size()).Add(int(m_dialog)).Add(m_entry.version).Add(m_settings.metronome).Add(m_settings.follow).Add(m_libraryVersion);
	for (const auto &e : m_editors)
		key.Add(TitleOf(*e));
	const Document &d = E().doc;
	key.Add(d.CanUndo()).Add(d.CanRedo()).Add(std::string(d.UndoLabel())).Add(std::string(d.RedoLabel())).Add(d.project.loop).Add(d.project.beatsPerBar).Add(d.project.beatUnit);
	return key.value;
}

uint64_t DawApp::PanelKey(std::string_view id) {
	Editor &e = E();
	ui::Signature key;
	key.Add(std::string(id)).Add(e.serial);
	if (id == "browser")
		return key.Add(m_search).Add(m_libraryVersion).Add(e.doc.project.samples.size()).value;
	if (id == "plugins")
		return key.Add(m_plugins->Revision()).Add(m_plugins->Building()).Add(m_plugin).Add(m_pluginTab).Add(m_pluginFile).Add(m_pluginErrorLine).Add(m_settings.watchPlugins).value;
	key.Add(e.doc.Revision());
	if (id == "song" || id == "beat")
		key.Add(e.track).Add(e.beat).Add(int(e.lanes.tool)).Add(e.lanes.laneHeight);
	else if (id == "pianoroll")
		key.Add(e.noteClip).Add(int(e.notes.tool)).Add(m_ghosts);
	else if (id == "automation")
		key.Add(e.curveClip).Add(int(e.curve.newKind));
	else if (id == "mixer")
		key.Add(e.channel).Add(e.effect);
	else if (id == "inspector")
		key.Add(e.track).Add(e.clip).Add(e.channel).Add(e.effect).Add(e.inspectChannel).Add(m_soundFonts.size());
	else if (id == "analysis")
		key.Add(m_analysisChannel);
	return key.value;
}

ui::WidgetBuilder DawApp::MakePanel(std::string_view id) {
	ui::WidgetBuilder body = id == "song"		  ? MakeSong()
							 : id == "beat"		  ? MakeBeat()
							 : id == "pianoroll"  ? MakeRoll()
							 : id == "automation" ? MakeAutomation()
							 : id == "mixer"	  ? MakeMixer()
							 : id == "analysis"	  ? MakeAnalysis()
							 : id == "plugins"	  ? MakePlugins()
							 : id == "browser"	  ? MakeBrowser()
												  : MakeInspector();
	return body.Id("panel." + std::string(id)).Grow();
}

void DawApp::UpdatePanels() {
	if (m_ui->Dragging()) // un geste vise le nœud en place : l'arbre attend son relâchement
		return;
	Sync(E());
	const uint64_t root = RootKey();
	if (m_ui->NeedsRebuild(root)) {
		m_panelKeys.clear();
		(void)m_ui->Rebuild(root, [this] {
			ui::WidgetBuilder tree = ui::Column().Id("root").Width(ui::Length::Pct(100.f)).Height(ui::Length::Pct(100.f)).Children({
				MakeMenus(),
				MakeTransport(),
				MakeProjectTabs(),
				m_dock.Build([this](std::string_view id) {
					m_panelKeys[std::string(id)] = PanelKey(id);
					return MakePanel(id);
				}).Grow(),
				MakeStatus(),
				ui::Box().Id("language.menu").Height(0.f).Shrink(0.f).ContextMenu(LanguageItems()), // ouvert par la barre de titre
			});
			ui::WidgetBuilder stack = ui::Box().Display(ui::Display::Stack).Width(ui::Length::Pct(100.f)).Height(ui::Length::Pct(100.f)).Child(std::move(tree));
			if (m_dialog != Dialog::None)
				stack.Child(MakeDialog());
			if (m_entry.open)
				stack.Child(ui::EntryBubble(m_entry, Theme()));
			return stack;
		});
		return;
	}
	for (auto &[id, key] : m_panelKeys)
		if (const uint64_t now = PanelKey(id); now != key) {
			key = now;
			(void)m_ui->Patch("panel." + id, MakePanel(id));
		}
}

// ── Menus ───────────────────────────────────────────────────────────────────

/// Langues disponibles, dans leur propre langue ; la langue courante est cochée.
std::vector<ui::MenuItem> DawApp::LanguageItems() {
	std::vector<ui::MenuItem> items;
	for (const i18n::LanguageInfo &l : i18n::Languages()) {
		ui::MenuItem item;
		item.label = l.name;
		item.checkable = true;
		item.checked = i18n::CurrentLanguage("fr") == l.code;
		item.radioGroup = "language";
		item.action = [this, code = l.code] { SetLanguage(code); };
		items.push_back(std::move(item));
	}
	return items;
}

void DawApp::TitleButtons(std::vector<ui::FrameButton> &, std::vector<ui::FrameButton> &right) {
	const bool open = m_ui->MenuOpen("language.menu");
	if (Events().MouseButton(uint8_t(SDL_BUTTON_LEFT)).IsJustPressed()) // l'appui ferme la liste : un second clic ne doit pas la rouvrir
		m_languageWasOpen = open;
	right.push_back({.id = "language", .icon = Glyph(Icon::LANGUAGE), .tooltip = i18n::Tr("daw.menu.language"), .active = open});
}

void DawApp::OnTitleButton(std::string_view id) {
	if (id != "language" || std::exchange(m_languageWasOpen, false))
		return;
	const sdl3::FRect button = TitleButtonBounds(id);
	(void)m_ui->OpenMenu("language.menu", {button.x, button.Bottom() + 4.f});
}

ui::WidgetBuilder DawApp::MakeMenus() {
	const Document &doc = E().doc;
	const auto parent = [](std::string_view key, std::vector<ui::MenuItem> children) {
		ui::MenuItem item;
		item.label = T(key);
		item.enabled = !children.empty();
		item.children = std::move(children);
		return item;
	};
	std::vector<ui::MenuItem> recent;
	for (const std::string &path : m_settings.recent) {
		ui::MenuItem item;
		item.label = std::filesystem::path(path).filename().string();
		item.action = [this, path] { m_inbox->Post([this, path] { OpenProject(path); }); };
		recent.push_back(std::move(item));
	}
	std::vector<ui::MenuItem> file = {MenuAction("new"), MenuAction("open"), parent("daw.menu.recent", std::move(recent)), MenuAction("demo"), Separator(), MenuAction("save"), MenuAction("save_as"),
									  Separator(), MenuAction("import"), MenuAction("export"), Separator(), MenuAction("close"), MenuAction("quit")};
	ui::MenuItem undo = MenuAction("undo", doc.CanUndo()), redo = MenuAction("redo", doc.CanRedo());
	if (doc.CanUndo())
		undo.label = i18n::Fmt("daw.menu.undo.named", T(doc.UndoLabel()));
	if (doc.CanRedo())
		redo.label = i18n::Fmt("daw.menu.redo.named", T(doc.RedoLabel()));
	std::vector<ui::MenuItem> edit = {std::move(undo), std::move(redo), Separator(), MenuAction("cut"), MenuAction("copy"), MenuAction("paste"), MenuAction("duplicate"), MenuAction("delete"), MenuAction("select_all"),
									  Separator(), MenuAction("quantize"), MenuAction("transpose_up"), MenuAction("transpose_down"), MenuAction("octave_up"), MenuAction("octave_down"), Separator(), MenuAction("shortcuts")};
	std::vector<ui::MenuItem> view;
	for (const std::string_view id : kPanels)
		view.push_back(MenuToggle(std::format("view_{}", id), m_dock.Shown(id)));
	view.push_back(Separator());
	for (const char *id : {"zoom_in", "zoom_out", "zoom_fit"})
		view.push_back(MenuAction(id));
	view.push_back(MenuToggle("follow", m_settings.follow));
	view.push_back(Separator());
	view.push_back(MenuAction("reset_layout"));

	std::vector<ui::MenuItem> transport = {MenuAction("play"), MenuAction("stop"), MenuAction("start"), MenuAction("record"), Separator(), MenuToggle("loop", doc.project.loop),
										   MenuToggle("metronome", m_settings.metronome), Separator(), MenuAction("keyboard_up"), MenuAction("keyboard_down"), MenuAction("panic")};
	std::vector<ui::MenuItem> themes;
	for (const char *name : {"midnight", "light", "contrast"}) {
		ui::MenuItem item;
		item.label = T(std::format("daw.theme.{}", name));
		item.checkable = true;
		item.checked = m_settings.theme == name;
		item.radioGroup = "theme";
		item.action = [this, name] { m_nextTheme = name; };
		themes.push_back(std::move(item));
	}
	std::vector<ui::MenuItem> settings = {MenuAction("audio_settings"), MenuAction("shortcuts"), Separator(), parent("daw.menu.language", LanguageItems()), parent("daw.menu.theme", std::move(themes)),
										  Separator(), MenuToggle("remote", m_service->Running())};
	std::vector<ui::MenuItem> help = {MenuAction("guide"), MenuAction("shortcuts"), Separator(), MenuAction("about")};
	return ui::MenuBar().Id("menus").Class("bar").Height(30.f).Shrink(0.f).Menus({{T("daw.menu.file"), std::move(file)}, {T("daw.menu.edit"), std::move(edit)}, {T("daw.menu.view"), std::move(view)},
																				 {T("daw.menu.transport"), std::move(transport)}, {T("daw.menu.settings"), std::move(settings)}, {T("daw.menu.help"), std::move(help)}});
}

// ── Transport ───────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::MakeTransport() {
	const auto lit = [](ui::WidgetBuilder button, std::function<bool()> on) { return std::move(button.BindChecked(std::move(on))); };
	const auto playing = [this] { return m_engine->Playing(); };
	ui::WidgetBuilder buttons = ui::Row().Gap(2.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
		ActionButton(Icon::SKIP_PREVIOUS, "start"),
		ActionButton(Icon::PLAY_ARROW, "play").BindShown([playing] { return !playing(); }),
		lit(ActionButton(Icon::PAUSE, "play"), playing).BindShown(playing),
		ActionButton(Icon::STOP, "stop"),
		lit(ActionButton(Icon::FIBER_MANUAL_RECORD, "record"), [this] { return m_recording; }).Color(Theme().danger),
		lit(ActionButton(Icon::LOOP, "loop"), [this] { return P().loop; }),
		lit(ActionButton(Icon::TIMER, "metronome"), [this] { return m_settings.metronome; }),
	});

	// Position : mesure.temps.tick, durée et échantillons.
	const auto position = [this] { return E().songAxis.Format(int64_t(m_engine->Tick()), 3); };
	const auto time = [this] {
		const double s = P().Seconds(int64_t(m_engine->Tick()));
		return std::format("{}:{:06.3f}", int(s) / 60, std::fmod(s, 60.0));
	};
	const auto samples = [this] { return std::format("{} {}", int64_t(P().Seconds(int64_t(m_engine->Tick())) * double(m_engine->SampleRate())), T("daw.transport.samples")); };
	ui::WidgetBuilder lcd = ui::Row().Class("lcd").Height(38.f).Width(250.f).Shrink(0.f).Padding(math::Sides{10.f, 2.f, 10.f, 2.f}).Gap(10.f).AlignItems(ui::Align::Center).Children({
		ui::Text("").Class("lcd-main").Width(104.f).BindText(position).Tooltip(T("daw.transport.position")),
		ui::Column().Grow().Children({ui::Text("").Class("lcd-small").BindText(time), ui::Text("").Class("lcd-small").BindText(samples)}),
	});

	const Target bpm{Target::Kind::Transport, 0, 0, "bpm"};
	ui::WidgetBuilder tempo = ui::Column().Shrink(0.f).Gap(1.f).AlignItems(ui::Align::Center).Children({
		ui::SpinBox(20.f, 400.f, 1.f).Id("bpm").Width(84.f).Height(24.f).BindValue([this, bpm] { return Value(bpm); }, [this, bpm](float v) { SetValue(bpm, v); }).ContextMenu(ParamMenu(bpm)),
		ui::Text("BPM").Class("lcd-small"),
	});
	std::vector<std::pair<int, int>> signatures = {{2, 4}, {3, 4}, {4, 4}, {5, 4}, {6, 8}, {7, 8}, {9, 8}, {12, 8}};
	const std::pair<int, int> own{P().beatsPerBar, P().beatUnit};
	if (!std::ranges::contains(signatures, own))
		signatures.push_back(own);
	std::vector<std::string> names;
	for (const auto &[count, unit] : signatures)
		names.push_back(std::format("{}/{}", count, unit));
	ui::WidgetBuilder signature = ui::Column().Shrink(0.f).Gap(1.f).AlignItems(ui::Align::Center).Children({
		ui::ComboBox().Id("signature").Width(70.f).Height(24.f).Options(std::move(names)).BindIndex(
			[this, signatures] { return int(std::ranges::find(signatures, std::pair(P().beatsPerBar, P().beatUnit)) - signatures.begin()); },
			[this, signatures](int i) {
				std::tie(P().beatsPerBar, P().beatUnit) = signatures[size_t(i)];
				Commit("signature");
			}),
		ui::Text(T("daw.transport.signature")).Class("lcd-small"),
	});

	// Ce que joue le transport.
	const auto scope = [&](PlayScope::Mode mode, const char *key) {
		return ui::ToggleButton(T(key)).Class("seg").Height(26.f).Tooltip(T(std::string(key) + ".tip")).BindChecked([this, mode] { return E().doc.scope.mode == mode; }).OnClick([this, mode] { SetScope(mode); });
	};
	ui::WidgetBuilder scopes = ui::Row().Gap(2.f).Shrink(0.f).Children({scope(PlayScope::Mode::Song, "daw.scope.song"), scope(PlayScope::Mode::Beat, "daw.scope.beat"), scope(PlayScope::Mode::Clip, "daw.scope.clip")});

	ui::WidgetBuilder views = ui::Row().Gap(1.f).Shrink(0.f);
	for (const ui::DockTab &t : m_dock.catalog)
		views.Child(ui::ToolButton(t.icon).Width(28.f).Height(28.f).Shrink(0.f).Tooltip(t.title).BindChecked([this, id = t.id] { return m_dock.Shown(id); }).OnClick([this, id = t.id] { Run("view_" + id); }));

	// Charge, incidents et niveau général.
	const auto incidents = [this] { return m_engine->Overloads() + m_output.Xruns(); };
	ui::WidgetBuilder load = ui::Column().Width(92.f).Shrink(0.f).Gap(3.f).Children({
		ui::Text("").Class("lcd-small").BindText([this] { return std::format("CPU {:.0f} %", double(m_engine->Load()) * 100.0); }),
		ui::ProgressBar().Height(6.f).BindValue([this] { return std::clamp(m_engine->Load(), 0.f, 1.f); }),
		ui::Text("").Class("lcd-small").Tooltip(T("daw.transport.xrun")).BindText([incidents] { return std::format("XRUN {}", incidents()); }),
	});
	const Target master{Target::Kind::Channel, kMaster, 0, "volume"};
	const auto meter = [this] {
		const audio::Strip *s = E().doc.plans.ChannelStrip(kMaster);
		const audio::MeterReading r = s ? const_cast<audio::Strip *>(s)->Meter().Read() : audio::MeterReading{};
		return ui::LevelReading{r.peakLeft, r.peakRight, r.rmsLeft, r.rmsRight, r.clipped};
	};
	ui::WidgetBuilder output = ui::Row().Gap(6.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
		ParamKnob(master, 32.f, false).Id("master.knob"),
		ui::Column().Width(150.f).Gap(2.f).Children({
			ui::LevelMeter({.read = meter, .onResetClip = [this] { if (audio::Strip *s = E().doc.plans.ChannelStrip(kMaster)) s->Meter().ResetClip(); }, .horizontal = true}).Height(18.f),
			ui::Text("").Class("lcd-small").BindText([this, master] { return std::format("{} · {:.1f} LUFS", ValueText(master), double(m_engine->Lufs())); }),
		}),
	});
	// La barre défile plutôt que de rogner ses derniers contrôles sur une petite fenêtre.
	return ui::Row().Id("transport").Class("bar").Height(48.f).Shrink(0.f).Padding(math::Sides{8.f, 4.f, 8.f, 4.f}).Gap(6.f).AlignItems(ui::Align::Center).OverflowX(ui::Overflow::Hidden).Children({
		std::move(buttons), std::move(lcd), std::move(tempo), std::move(signature), Divider(), std::move(scopes), Divider(), std::move(views), ui::Spacer(), std::move(load), std::move(output)});
}

ui::WidgetBuilder DawApp::MakeProjectTabs() {
	ui::WidgetBuilder row = ui::Row().Id("projects").Class("bar").Height(30.f).Shrink(0.f).Padding(math::Sides{8.f, 0.f, 8.f, 4.f}).Gap(4.f).AlignItems(ui::Align::Center);
	for (size_t i = 0; i < m_editors.size(); ++i) {
		const std::string title = TitleOf(*m_editors[i]);
		row.Child(ui::Row().Id(std::format("project.{}", m_editors[i]->serial)).Class(i == m_current ? "project-active" : "project").Height(26.f).Padding(math::Sides{10.f, 0.f, 4.f, 0.f}).Gap(4.f)
					  .AlignItems(ui::Align::Center).Children({
						  ui::Text(title).PassThrough().Tooltip(m_editors[i]->doc.path.string()),
						  ui::ToolButton(Glyph(Icon::CLOSE)).Width(20.f).Height(20.f).Tooltip(T("daw.action.close")).OnClick([this, i] { m_inbox->Post([this, i] { RequestClose(i); }); }),
					  })
					  .OnButtonLeft([this, i] { m_inbox->Post([this, i] { SelectEditor(i); }); }));
	}
	row.Child(Tool(Icon::ADD, "daw.action.new", [this] { Run("new"); }).Width(24.f).Height(24.f));
	return row;
}

ui::WidgetBuilder DawApp::MakeStatus() {
	const auto shown = [this] { return m_time < m_messageUntil; };
	const auto device = [this] {
		if (!m_output.Active())
			return T("daw.status.silent");
		const double ms = 1000.0 * double(m_output.BlockFrames()) / double(m_engine->SampleRate());
		return std::format("{:g} kHz · {} · {:.1f} ms", double(m_engine->SampleRate()) / 1000.0, m_output.BlockFrames(), ms);
	};
	const auto keyboard = [this] {
		const Track *t = P().FindTrack(E().track);
		return i18n::Fmt("daw.status.keyboard", ui::KeyName(m_octave * 12 + 12), t ? t->name : std::string("—"));
	};
	return ui::Row().Id("status").Class("status").Height(24.f).Shrink(0.f).Padding(math::Sides{10.f, 0.f, 10.f, 0.f}).Gap(16.f).AlignItems(ui::Align::Center).Children({
		ui::Text("").Class("warn").BindText([this] { return m_message; }).BindShown([this, shown] { return shown() && m_messageWarning; }),
		ui::Text("").BindText([this] { return m_message; }).BindShown([this, shown] { return shown() && !m_messageWarning; }),
		ui::Text(T("daw.status.hint")).BindShown([shown] { return !shown(); }),
		ui::Spacer(),
		ui::Text("").BindText([this] { return i18n::Fmt("daw.status.remote", m_service->Clients()); }).BindShown([this] { return m_service->Running(); }).Tooltip(T("daw.status.remote.hint")),
		ui::Text("").BindText([this] { return i18n::Fmt("daw.status.voices", m_engine->Voices()); }),
		ui::Text("").BindText(keyboard),
		ui::Text("").BindText(device).Tooltip(T("daw.status.device")),
	});
}

// ── Boîtes ──────────────────────────────────────────────────────────────────

void DawApp::ShowDialog(Dialog dialog) {
	m_dialog = dialog;
	m_capturing.clear();
	++m_structure;
}

void DawApp::AskName(std::string_view titleKey, std::string initial, std::function<void(const std::string &)> done) {
	m_nameTitle = T(titleKey);
	m_nameText = std::move(initial);
	m_nameDone = std::move(done);
	ShowDialog(Dialog::Rename);
}

ui::WidgetBuilder DawApp::MakeDialog() {
	const auto close = [this] { ShowDialog(Dialog::None); };
	const auto modal = [&](std::string title, float width) { return ui::Modal().Id("dialog").Title(title).Width(width).Gap(10.f).OnClose(close); };
	const auto footer = [](std::initializer_list<ui::WidgetBuilder> buttons) { return ui::Row().Gap(8.f).Height(34.f).Justify(ui::Justify::End).Children(buttons); };
	const auto cancel = [&] { return ui::Button(T("daw.common.cancel")).OnClick(close); };
	const auto row = [](std::string_view key, ui::WidgetBuilder control) { return ui::Row().Height(30.f).Gap(10.f).AlignItems(ui::Align::Center).Children({ui::Text(T(key)).Grow(), std::move(control)}); };

	switch (m_dialog) {
		case Dialog::None: break;
		case Dialog::Rename: {
			const auto accept = [this] {
				const auto done = std::exchange(m_nameDone, nullptr);
				ShowDialog(Dialog::None);
				if (done && !m_nameText.empty())
					done(m_nameText);
			};
			return modal(m_nameTitle, 380.f).Children({
				ui::LineEdit().Id("dialog.name").Height(30.f).Bind(m_nameText).AutoFocus().OnSubmit(accept),
				footer({cancel(), ui::PrimaryButton(T("daw.common.ok")).OnClick(accept)}),
			});
		}
		case Dialog::Unsaved: {
			const std::string name = m_closing < m_editors.size() ? TitleOf(*m_editors[m_closing]) : std::string();
			const auto abort = [this] {
				m_quitting = false;
				ShowDialog(Dialog::None);
			};
			return modal(T("daw.unsaved.title"), 440.f).OnClose(abort).Children({
				ui::Label(i18n::Fmt("daw.unsaved.text", name)).WordWrap(),
				footer({
					ui::Button(T("daw.common.cancel")).OnClick(abort),
					ui::DangerButton(T("daw.unsaved.discard")).OnClick([this] {
						ShowDialog(Dialog::None);
						m_inbox->Post([this] { CloseEditor(m_closing); });
					}),
					ui::PrimaryButton(T("daw.action.save")).OnClick([this] {
						ShowDialog(Dialog::None);
						m_inbox->Post([this] {
							if (m_closing < m_editors.size()) {
								E().closeAfterSave = true;
								Save(false);
							}
						});
					}),
				}),
			});
		}
		case Dialog::Export: {
			if (m_exportProgress)
				return modal(T("daw.export.title"), 440.f).CloseButton(false).Children({
					ui::Label(T("daw.export.running")),
					ui::ProgressBar().Height(12.f).BindValue([progress = m_exportProgress] { return progress->load(std::memory_order_relaxed); }),
					footer({ui::Button(T("daw.common.cancel")).OnClick([this] { m_exportStop.request_stop(); })}),
				});
			const auto combo = [](std::vector<std::string> options, int &index) { return ui::ComboBox().Width(210.f).Height(28.f).Options(std::move(options)).Bind(index); };
			return modal(T("daw.export.title"), 460.f).Children({
				row("daw.export.format", combo({T("daw.export.pcm16"), T("daw.export.pcm24"), T("daw.export.float32")}, m_exportFormat)),
				row("daw.export.rate", combo({"44,1 kHz", "48 kHz", "88,2 kHz", "96 kHz"}, m_exportRate)),
				row("daw.export.range", combo({T("daw.export.song"), T("daw.export.loop")}, m_exportRange)),
				row("daw.export.stems", ui::Switch().Bind(m_export.stems)),
				row("daw.export.raw", ui::Switch().Bind(m_export.raw)),
				ui::Label(T("daw.export.note")).Class("hint").WordWrap(),
				footer({cancel(), ui::PrimaryButton(T("daw.export.start")).OnClick([this] { m_inbox->Post([this] { StartExport(); }); })}),
			});
		}
		case Dialog::Audio: {
			const auto devices = [&](std::vector<sdl3::AudioDeviceInfo> list, std::string Settings::*field) {
				std::vector<std::string> names = {T("daw.audio.default")};
				for (const sdl3::AudioDeviceInfo &d : list)
					names.emplace_back(d.name.CStr());
				const auto it = std::ranges::find(names, m_settings.*field);
				const int index = (m_settings.*field).empty() || it == names.end() ? 0 : int(it - names.begin());
				return ui::ComboBox().Width(290.f).Height(28.f).Options(names).SelectedIndex(index).OnIndexChanged([this, names, field](int i) {
					m_settings.*field = i <= 0 ? std::string() : names[size_t(i)];
					SaveSettings();
					m_inbox->Post([this] { OpenEngine(); });
				});
			};
			std::vector<std::string> buffers, rates;
			for (const int b : kBuffers)
				buffers.push_back(std::format("{} — {:.1f} ms", b, 1000.0 * b / m_settings.sampleRate));
			for (const int r : kRates)
				rates.push_back(std::format("{:g} kHz", r / 1000.0));
			const auto buffer = std::ranges::find(kBuffers, m_settings.bufferFrames);
			return modal(T("daw.audio.title"), 520.f).Children({
				row("daw.audio.output", devices(sdl3::EnumeratePlaybackDevices(), &Settings::outputDevice)),
				row("daw.audio.input", devices(sdl3::EnumerateRecordingDevices(), &Settings::inputDevice)),
				row("daw.audio.buffer", ui::ComboBox().Width(290.f).Height(28.f).Options(std::move(buffers)).SelectedIndex(buffer == kBuffers.end() ? 2 : int(buffer - kBuffers.begin())).OnIndexChanged([this](int i) {
					m_settings.bufferFrames = kBuffers[size_t(std::clamp(i, 0, int(kBuffers.size()) - 1))];
					SaveSettings();
					m_inbox->Post([this] { OpenEngine(); });
				})),
				row("daw.audio.rate", ui::ComboBox().Width(290.f).Height(28.f).Options(std::move(rates)).SelectedIndex(int(std::ranges::find(kRates, m_settings.sampleRate) - kRates.begin())).OnIndexChanged([this](int i) {
					m_settings.sampleRate = kRates[size_t(std::clamp(i, 0, int(kRates.size()) - 1))];
					SaveSettings();
					m_inbox->Post([this] { OpenEngine(); });
				})),
				row("daw.audio.limiter", ui::Switch().BindChecked([this] { return m_settings.safetyLimiter; }, [this](bool on) {
					m_settings.safetyLimiter = on;
					m_engine->SetSafetyLimiter(on);
					SaveSettings();
				})),
				ui::Label(m_outputError.empty() ? T("daw.audio.note") : i18n::Fmt("daw.message.no.output", m_outputError)).Class(m_outputError.empty() ? "hint" : "warn").WordWrap(),
				footer({ui::Button(T("daw.audio.test")).Icon(Glyph(Icon::VOLUME_UP)).OnClick([this] { Audition(*std::ranges::find(FactoryPresets(), std::string("factory/electric_piano"), &Preset::id)); }), ui::PrimaryButton(T("daw.common.close")).OnClick(close)}),
			});
		}
		case Dialog::Shortcuts: {
			ui::WidgetBuilder list = ui::Column().Gap(2.f);
			for (const ui::KeyMap::Binding &b : m_keymap.Bindings()) {
				const bool waiting = m_capturing == b.action;
				list.Child(ui::Row().Height(28.f).Gap(8.f).AlignItems(ui::Align::Center).Children({
					ui::Text(T(std::format("daw.action.{}", b.action))).Grow().Ellipsis(),
					ui::Button(waiting ? T("daw.shortcuts.press") : b.chord.Valid() ? b.chord.ToString() : "—").Width(190.f).Height(24.f).OnClick([this, id = b.action] {
						m_capturing = id;
						++m_structure;
					}),
					Tool(Icon::UNDO, "daw.shortcuts.reset", [this, id = b.action] {
						m_keymap.Reset(id);
						m_settings.keymap = m_keymap.Serialize();
						SaveSettings();
						++m_structure;
					}).Width(24.f).Height(24.f),
				}));
			}
			return modal(T("daw.action.shortcuts"), 560.f).Height(620.f).Children({
				ui::Label(T("daw.shortcuts.note")).Class("hint").WordWrap(),
				ui::Scroll().Id("shortcuts.list").Grow().Child(std::move(list)),
				footer({ui::Button(T("daw.shortcuts.reset.all")).OnClick([this] {
							m_keymap.ResetAll();
							m_settings.keymap.clear();
							SaveSettings();
							++m_structure;
						}),
						ui::PrimaryButton(T("daw.common.close")).OnClick(close)}),
			});
		}
		case Dialog::Guide: {
			ui::WidgetBuilder text = ui::Column().Gap(6.f);
			for (const char *part : {"start", "song", "beat", "roll", "automation", "mixer", "browser", "record", "export"}) {
				text.Child(ui::Label(T(std::format("daw.guide.{}.title", part))).Class("title"));
				text.Child(ui::Label(T(std::format("daw.guide.{}.text", part))).WordWrap());
			}
			return modal(T("daw.action.guide"), 720.f).Height(640.f).Children({ui::Scroll().Id("guide.text").Grow().Child(std::move(text)), footer({ui::PrimaryButton(T("daw.common.close")).OnClick(close)})});
		}
		case Dialog::About:
			return modal(T("daw.action.about"), 440.f).Children({
				ui::Heading("DAW 0.1.0"),
				ui::Label(T("daw.about.text")).WordWrap(),
				ui::Label(T("daw.about.credits")).Class("hint").WordWrap(),
				footer({ui::PrimaryButton(T("daw.common.close")).OnClick(close)}),
			});
	}
	return ui::Box();
}

} // namespace daw
