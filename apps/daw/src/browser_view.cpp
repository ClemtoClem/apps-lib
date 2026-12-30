// browser_view.cpp — Navigateur : préréglages, effets, sons du projet, fichiers, projets récents.
#include "daw/app.hpp"

#include <algorithm>
#include <cctype>
#include <format>

#include <i18n/i18n.hpp>

namespace daw {

namespace {

std::string Lower(std::string_view text) {
	std::string out(text);
	std::ranges::transform(out, out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return out;
}

} // namespace

void DawApp::ReadFolder(const std::filesystem::path &folder) {
	std::vector<std::filesystem::path> folders, files;
	std::error_code ec;
	for (auto it = std::filesystem::directory_iterator(folder, std::filesystem::directory_options::skip_permission_denied, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
		if (it->path().filename().string().starts_with('.'))
			continue;
		std::error_code kind;
		if (it->is_directory(kind))
			folders.push_back(it->path());
		else if (IsAudioFile(it->path()) || IsSoundFont(it->path()) || it->path().extension() == ".sounddb")
			files.push_back(it->path());
	}
	if (ec) {
		Say(i18n::Fmt("daw.message.folder.failed", folder.string()), true);
		return;
	}
	std::ranges::sort(folders);
	std::ranges::sort(files);
	m_folders = std::move(folders);
	m_files = std::move(files);
	m_settings.folder = folder.string();
	++m_libraryVersion;
}

ui::WidgetBuilder DawApp::MakeBrowser() {
	const std::string filter = Lower(m_search);
	const auto matches = [&](std::string_view name) { return filter.empty() || Lower(name).contains(filter); };
	/// Ligne : clic pour écouter, double-clic ou « + » pour ajouter, glisser pour déposer.
	const auto row = [this](std::string id, Icon icon, const std::string &name, std::string payload, std::function<void()> listen, std::function<void()> add) {
		ui::WidgetBuilder line = ui::Row().Id("browser." + id).Height(24.f).Shrink(0.f).AlignItems(ui::Align::Center);
		ui::WidgetBuilder label = ui::Selectable(name).Icon(Glyph(icon)).Grow().Height(24.f).Ellipsis().Tooltip(name).OnClick(std::move(listen));
		if (!payload.empty())
			label.Draggable(std::move(payload)).DragLabel(name);
		if (add) {
			label.OnMouseEvent([this, add](const ui::PointerEvent &e) {
				if (e.kind == ui::PointerEvent::Kind::Press && e.clicks % 2 == 0 && e.button == sdl3::MouseButton::Left)
					m_inbox->Post(add);
			});
		}
		line.Child(std::move(label));
		if (add)
			line.Child(ui::ToolButton(Glyph(Icon::ADD)).Width(22.f).Height(22.f).Shrink(0.f).Tooltip(T("daw.browser.add")).OnClick([this, add] { m_inbox->Post(add); }));
		return line;
	};
	const auto section = [&](std::string id, std::string title, bool open, std::vector<ui::WidgetBuilder> rows) {
		// Une recherche a ses propres volets, toujours ouverts : ceux de la liste gardent leur état.
		ui::WidgetBuilder s = ui::Expander(title).Id((filter.empty() ? "browser.section." : "browser.found.") + id).Open(open || !filter.empty());
		for (ui::WidgetBuilder &r : rows)
			s.Child(std::move(r));
		return s;
	};
	ui::WidgetBuilder content = ui::Column().Gap(3.f).Padding(math::Sides{6.f, 4.f, 6.f, 8.f});

	// ── Instruments ─────────────────────────────────────────────────────
	const auto presetRow = [&](const Preset &p) {
		const std::string name = p.factory ? T(p.name) : p.name;
		return row(p.id, p.category == "daw.category.drums" ? Icon::ALBUM : Icon::PIANO, name, "preset:" + p.id, [this, p] { Audition(p); },
				   [this, p, name] {
					   if (!p.soundFont.empty()) {
						   UsePreset(p, 0);
						   return;
					   }
					   AddTrack(TrackKind::Instrument, m_focusPanel == "beat" || (p.category == "daw.category.drums" && p.previewKey == 60) ? Place::Beat : Place::Song, &p.state, name);
				   });
	};
	std::vector<std::string> categories;
	std::vector<const Preset *> presets;
	for (const std::vector<Preset> *list : {&FactoryPresets(), static_cast<const std::vector<Preset> *>(&m_pluginPresets)})
		for (const Preset &p : *list) {
			presets.push_back(&p);
			if (!std::ranges::contains(categories, p.category))
				categories.push_back(p.category);
		}
	for (const std::string &category : categories) {
		std::vector<ui::WidgetBuilder> rows;
		for (const Preset *p : presets)
			if (p->category == category && (matches(T(p->name)) || matches(T(category))))
				rows.push_back(presetRow(*p));
		if (!rows.empty())
			content.Child(section(category, T(category), category == "daw.category.drums" || category == "daw.category.keys", std::move(rows)));
	}
	std::vector<ui::WidgetBuilder> user;
	for (const Preset &p : m_userPresets)
		if (matches(p.name))
			user.push_back(presetRow(p));
	if (!user.empty())
		content.Child(section("user", T("daw.category.user"), true, std::move(user)));

	// ── Banques SoundFont ───────────────────────────────────────────────
	std::vector<ui::WidgetBuilder> banks;
	constexpr size_t kMaxFound = 100; // par banque, pendant une recherche
	for (const SoundFontFile &file : m_soundFonts) {
		const std::string path = file.path.string(), title = file.Title();
		const auto programs = file.font->Presets();
		const bool open = m_openFont == path;
		if (filter.empty()) {
			ui::WidgetBuilder line = ui::Row().Id("browser.bank." + path).Height(24.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
				ui::Selectable(title).Icon(Glyph(open ? Icon::KEYBOARD_ARROW_DOWN : Icon::KEYBOARD_ARROW_RIGHT)).Grow().Height(24.f).Ellipsis().Tooltip(path).OnClick([this, path, open] {
					m_inbox->Post([this, path, open] {
						m_openFont = open ? std::string() : path;
						++m_libraryVersion;
					});
				}),
				ui::Text(std::format("{}", programs.size())).Class("hint").Shrink(0.f),
			});
			std::error_code ec;
			if (std::ranges::contains(m_settings.soundFonts, std::filesystem::absolute(file.path, ec).string()))
				line.Child(ui::ToolButton(Glyph(Icon::CLOSE)).Width(22.f).Height(22.f).Shrink(0.f).Tooltip(T("daw.soundfont.remove")).OnClick([this, path] { m_inbox->Post([this, path] { RemoveSoundFont(path); }); }));
			banks.push_back(std::move(line));
		}
		// Le titre de la banque ne répond à la recherche que si aucun de ses programmes n'y répond.
		const bool named = !filter.empty() && matches(title) && std::ranges::none_of(programs, [&](const auto &p) { return matches(ProgramLabel(p)); });
		size_t shown = 0;
		for (size_t i = 0; i < programs.size() && (filter.empty() ? open : shown < kMaxFound); ++i) {
			const std::string label = ProgramLabel(programs[i]);
			if (!filter.empty() && !named && !matches(label))
				continue;
			if (++shown == 1 && !filter.empty()) // plusieurs banques ont souvent les mêmes noms de programmes
				banks.push_back(ui::Text(title).Class("hint").Height(22.f).Shrink(0.f).Ellipsis().Tooltip(path));
			banks.push_back(row(std::format("soundfont.{}.{}", i, path), programs[i].bank == 128 ? Icon::ALBUM : Icon::PIANO, label, std::format("soundfont:{}:{}", i, path),
								[this, path, i] { m_inbox->Post([this, path, i] { AuditionProgram(path, i); }); }, [this, path, i] { UseProgram(path, i, 0); }));
		}
	}
	if (filter.empty()) {
		for (const std::string &folder : m_settings.soundFontFolders)
			banks.push_back(ui::Row().Id("browser.bankfolder." + folder).Height(24.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
				ui::Text(folder).Class("hint").Grow().Ellipsis().Tooltip(folder),
				ui::ToolButton(Glyph(Icon::CLOSE)).Width(22.f).Height(22.f).Shrink(0.f).Tooltip(T("daw.soundfont.folder.remove")).OnClick([this, folder] { m_inbox->Post([this, folder] { RemoveSoundFontFolder(folder); }); }),
			}));
		banks.push_back(ui::Button(T("daw.soundfont.import")).Id("browser.bank.add").Icon(Glyph(Icon::ADD)).Height(26.f).OnClick([this] { m_inbox->Post([this] { SoundFontDialog(); }); }));
		banks.push_back(ui::Button(T("daw.soundfont.folder")).Id("browser.bank.folder").Icon(Glyph(Icon::FOLDER)).Height(26.f).OnClick([this] { m_inbox->Post([this] { SoundFontFolderDialog(); }); }));
	}
	if (!banks.empty())
		content.Child(section("soundfonts", T("daw.browser.soundfonts"), true, std::move(banks)));

	// ── Effets ──────────────────────────────────────────────────────────
	std::vector<ui::WidgetBuilder> effects;
	std::vector<std::pair<std::string, std::vector<std::string>>> families; // famille → types
	for (const audio::EffectKind kind : audio::EffectKinds()) {
		const audio::NodeInfo info = audio::EffectInfo(kind);
		const std::string family = CategoryText(info.id, info.category);
		auto it = std::ranges::find(families, family, &std::pair<std::string, std::vector<std::string>>::first);
		if (it == families.end())
			it = families.insert(it, {family, {}});
		it->second.emplace_back(info.id);
	}
	for (const auto &[family, ids] : families) {
		bool titled = false;
		for (const std::string &id : ids)
			if (const std::string name = EffectText(id); matches(name) || matches(family)) {
				if (!std::exchange(titled, true))
					effects.push_back(ui::Text(family).Class("hint").Height(20.f).Shrink(0.f).Margin(math::Sides{4.f, 4.f, 0.f, 0.f}));
				effects.push_back(row("effect." + id, Icon::TUNE, name, "effect:" + id, {}, [this, id] { DropOnChannel("effect:" + id, E().channel); }));
			}
	}
	if (!effects.empty())
		content.Child(section("effects", T("daw.browser.effects"), false, std::move(effects)));

	// ── Sons du projet ──────────────────────────────────────────────────
	std::vector<ui::WidgetBuilder> samples;
	for (const auto &[id, s] : P().samples)
		if (matches(s.name))
			samples.push_back(row(std::format("sample.{}", id), s.data->program ? Icon::PIANO : Icon::GRAPHIC_EQ, s.name, std::format("sample:{}", id), [this, data = s.data] { AuditionSample(data); }, [this, id = id] { AddAudioClip(id, -1, -1); }));
	if (samples.empty() && filter.empty())
		samples.push_back(ui::Label(T("daw.browser.samples.empty")).Class("hint").WordWrap());
	if (!samples.empty())
		content.Child(section("samples", T("daw.browser.samples"), true, std::move(samples)));

	// ── Fichiers ────────────────────────────────────────────────────────
	std::vector<ui::WidgetBuilder> files;
	const std::filesystem::path folder = m_settings.folder;
	if (filter.empty()) {
		files.push_back(ui::Text(folder.string()).Class("hint").Ellipsis().Tooltip(folder.string()));
		if (folder.has_parent_path() && folder != folder.root_path())
			files.push_back(row("folder.up", Icon::ARROW_UPWARD, "..", {}, [this, up = folder.parent_path()] { m_inbox->Post([this, up] { ReadFolder(up); }); }, {}));
		for (const std::filesystem::path &f : m_folders)
			files.push_back(row("folder." + f.string(), Icon::FOLDER, f.filename().string(), {}, [this, f] { m_inbox->Post([this, f] { ReadFolder(f); }); }, {}));
	}
	for (const std::filesystem::path &f : m_files) {
		const std::string name = f.filename().string();
		if (!matches(name))
			continue;
		if (f.extension() == ".sounddb")
			files.push_back(row("file." + name, Icon::LIBRARY_MUSIC, name, {}, {}, [this, f] { OpenProject(f); }));
		else if (IsSoundFont(f))
			files.push_back(row("file." + name, Icon::QUEUE_MUSIC, name, "file:" + f.string(), {}, [this, f] { AddSoundFont(f); }));
		else
			files.push_back(row("file." + name, Icon::AUDIO_FILE, name, "file:" + f.string(), [this, f] { AuditionFile(f); }, [this, f] { ImportAudio(f); }));
	}
	if (!files.empty())
		content.Child(section("files", T("daw.browser.files"), false, std::move(files)));

	// ── Projets récents ─────────────────────────────────────────────────
	std::vector<ui::WidgetBuilder> recent;
	for (const std::string &path : m_settings.recent)
		if (const std::string name = std::filesystem::path(path).filename().string(); matches(name))
			recent.push_back(row("recent." + path, Icon::HISTORY, name, {}, {}, [this, path] { OpenProject(path); }));
	if (!recent.empty())
		content.Child(section("recent", T("daw.menu.recent"), false, std::move(recent)));

	return ui::Column().Children({
		ui::Row().Class("bar").Height(36.f).Shrink(0.f).Padding(math::Sides{6.f, 4.f, 6.f, 4.f}).Gap(4.f).AlignItems(ui::Align::Center).Children({
			ui::LineEdit().Id("browser.search").Grow().Height(27.f).Placeholder(T("daw.browser.search")).Bind(m_search),
			Tool(Icon::STOP, "daw.browser.stop", [this] { StopAudition(); }),
		}),
		ui::Scroll().Id("browser.scroll").Grow().Child(std::move(content)),
	});
}

} // namespace daw
