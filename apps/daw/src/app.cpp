// app.cpp — Cycle de vie, projets ouverts, enregistrement, report du modèle dans les vues.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <sdl3/io/dialog.hpp>
#include <ui/i18n.hpp>

#include "daw/demo.hpp"
#include "daw/storage.hpp"

namespace daw {

app::AppConfig WindowConfig(app::AppConfig config) {
	config.title = "DAW";
	config.width = 1600;
	config.height = 940;
	config.minWidth = 960;
	config.minHeight = 600;
	config.customFrame = true;
	config.icon = Glyph(ui::icons::MaterialIcons::GRAPHIC_EQ);
	config.audio = true;
	return config;
}

int RunDaw(app::AppConfig config, LaunchOptions options) {
	DawApp app(std::move(options));
	return app.app::Application::Run(WindowConfig(std::move(config))); // `DawApp::Run` lance une action
}

bool DawApp::OnInit() {
	if (!m_options.isolated)
		m_settings = Settings::Load(ConfigFile("settings.json"));
	if (!m_options.theme.empty())
		m_settings.theme = m_options.theme;
	i18n::SetupOptions setup;
	setup.appName = "daw";
	setup.source = "fr";
	setup.fallback = "en";
	setup.language = m_options.language.empty() ? m_settings.language : m_options.language;
	setup.preferred = ui::SystemLanguages();
	(void)i18n::Setup(setup);
	StartPlugins();

	if (auto decoders = sdl3::MixerContext::Create())
		m_decoders = Some(std::move(*decoders));
	m_typed.fill(-1);
	if (!m_options.isolated)
		m_userPresets = LoadUserPresets(PresetDirectory());
	if (!m_options.isolated)
		ScanSoundFonts();
	RegisterActions();
	m_keymap.Deserialize(m_settings.keymap);
	OpenEngine();

	m_ui = std::make_unique<ui::Ui>(Canvas(), Events());
	m_ui->SetImmediateContext(&Ui());
	ApplyTheme();
	SetupRemote();
	BuildInterface();
	if (m_options.isolated || !m_dock.Load(ConfigFile("layout.json"), 1))
		m_dock.Reset(DefaultDock());

	if (m_options.demo)
		AddEditor(MakeDemo());
	for (const auto &file : m_options.files) {
		if (file.extension() == kProjectExtension)
			OpenProject(file);
		else
			ImportAudio(file);
	}
	if (m_editors.empty())
		AddEditor(MakeTemplate());
	std::error_code ec;
	std::filesystem::path folder = m_settings.folder;
	if (folder.empty() || !std::filesystem::is_directory(folder, ec))
		folder = std::filesystem::current_path(ec);
	ReadFolder(folder);
	if (!m_options.view.empty()) {
		ShowPanel(m_options.view);
		const auto clip = std::ranges::find_if(E().lanes.clips, [&](const ui::ClipItem &c) {
			const Track *t = P().FindTrack(E().laneTracks[size_t(c.lane)]);
			return t->kind == (m_options.view == "automation" ? TrackKind::Automation : TrackKind::Instrument);
		});
		if (clip != E().lanes.clips.end() && (m_options.view == "pianoroll" || m_options.view == "automation"))
			OpenClip(Id(clip->id));
	}
	const std::array<std::pair<std::string_view, Dialog>, 5> dialogs = {
		{{"export", Dialog::Export}, {"audio", Dialog::Audio}, {"shortcuts", Dialog::Shortcuts}, {"guide", Dialog::Guide}, {"about", Dialog::About}}};
	for (const auto &[name, dialog] : dialogs)
		if (name == m_options.dialog)
			ShowDialog(dialog);
	if (m_options.play)
		Play();
	if (m_options.remote)
		SetRemote(true);
	return true;
}

void DawApp::OnShutdown() {
	SaveSettings();
	if (!m_options.isolated)
		m_dock.Save(ConfigFile("layout.json"), 1);
	m_plugins->CancelBuild();
	m_exportStop.request_stop();
	jobs::ThreadPool::Global().WaitIdle(); // un enregistrement en cours se termine
	m_output.Close();
	(void)m_input.Stop();
	m_service.reset();
	m_ui.reset();
	m_engine.reset();
}

void DawApp::OnUpdate(double seconds) {
	m_time += seconds;
	m_inbox->Run();
	UpdatePlugins(seconds);
	m_engine->Collect();
	m_output.Drive(*m_engine, float(seconds));
	for (const std::string &file : Events().DroppedFiles()) {
		if (std::filesystem::path(file).extension() == kProjectExtension) {
			OpenProject(file);
			continue;
		}
		const sdl3::FPoint at = Events().MousePosition();
		const int lane = E().lanes.LaneAt(at);
		ImportAudio(file, lane, lane >= 0 ? E().songAxis.Snap(double(E().lanes.TickAt(at))) : -1);
	}
	if (!m_nextLanguage.empty()) {
		m_settings.language = std::exchange(m_nextLanguage, {});
		(void)i18n::LoadLanguage(m_settings.language, i18n::LanguageDirectory(), "fr");
		SaveSettings();
		BuildInterface();
	}
	if (!m_nextTheme.empty()) {
		m_settings.theme = std::exchange(m_nextTheme, {});
		SaveSettings();
		ApplyTheme();
	}
	// Dernier panneau cliqué : cible des commandes d'édition.
	if (Events().MouseButton(uint8_t(SDL_BUTTON_LEFT)).IsJustPressed() || Events().MouseButton(uint8_t(SDL_BUTTON_RIGHT)).IsJustPressed()) {
		const sdl3::FPoint at = Events().MousePosition();
		for (const ui::DockTab &t : m_dock.catalog)
			if (const ui::Widget w = m_ui->Find("panel." + t.id); w && w.Bounds().Contains(at.x, at.y))
				m_focusPanel = t.id;
	}
	Shortcuts();
	TypingKeyboard();
	if (m_auditionOff >= 0.0 && m_time >= m_auditionOff) {
		m_engine->PreviewNoteOff(uint8_t(m_auditionKey));
		m_auditionOff = -1.0;
	}
	if (m_input.Active())
		(void)m_input.Poll();
	if (m_pending && !m_ui->Dragging()) {
		const Target done = std::exchange(m_pending, {});
		Commit("param", std::format("{}/{}/{}/{}", int(done.kind), done.owner, done.extra, done.param));
	}
	Sync(E());
	Publish();

	const bool playing = m_engine->Playing();
	if (m_wasPlaying && !playing && m_recording) // fin du morceau
		FinishRecording();
	m_wasPlaying = playing;
	if (playing && m_settings.follow && !m_ui->Dragging()) {
		if (const double tick = SongTick(); tick >= 0.0 && E().lanes.area.w > 0.f)
			E().songAxis.Follow(tick, E().lanes.area.w);
		if (const double tick = ClipPlayhead(E().noteClip); tick >= 0.0 && E().notes.grid.w > 0.f)
			E().rollAxis.Follow(tick, E().notes.grid.w);
	}
	const std::string title = TitleOf(E());
	if (title != m_title) {
		m_title = title;
		SetTitle(std::format("{} — DAW", title));
	}
}

void DawApp::OnRender(const sdl3::FRect &area, double) {
	UpdatePanels();
	m_ui->Present(FrameSeconds(), area);
}

bool DawApp::OnCloseRequested() {
	const auto dirty = std::ranges::find_if(m_editors, [](const auto &e) { return e->doc.Dirty(); });
	if (dirty == m_editors.end())
		return true;
	m_quitting = true;
	m_closing = size_t(dirty - m_editors.begin());
	SelectEditor(m_closing);
	ShowDialog(Dialog::Unsaved);
	return false;
}

// ── Projets ─────────────────────────────────────────────────────────────────

Editor *DawApp::FindEditor(uint64_t serial) noexcept {
	const auto it = std::ranges::find_if(m_editors, [&](const auto &e) { return e->serial == serial; });
	return it == m_editors.end() ? nullptr : it->get();
}

std::string DawApp::TitleOf(const Editor &e) const {
	std::string name = !e.doc.path.empty() ? e.doc.path.stem().string() : !e.doc.project.title.empty() ? e.doc.project.title : T("daw.untitled");
	return e.doc.Dirty() ? name + " •" : name;
}

void DawApp::AddEditor(Project project, std::filesystem::path path) {
	auto e = std::make_unique<Editor>(std::move(project), m_engine->SampleRate(), m_nextSerial++);
	e->doc.path = std::move(path);
	WireEditor(*e);
	const auto song = e->doc.project.TracksIn(Place::Song);
	e->track = song.empty() ? 0 : song.front();
	m_editors.push_back(std::move(e));
	SelectEditor(m_editors.size() - 1);
}

void DawApp::SelectEditor(size_t index) {
	if (index >= m_editors.size())
		return;
	if (m_recording)
		FinishRecording();
	m_current = index;
	Sync(E());
	Publish();
	++m_structure;
}

void DawApp::NewProject() { AddEditor(MakeTemplate()); }

void DawApp::OpenDialog() {
	sdl3::dialog::ShowOpenFile(
		[inbox = m_inbox, this](const sdl3::DialogResult &r, int) {
			for (const String &f : r.files)
				inbox->Post([this, path = std::filesystem::path(f.CStr())] { OpenProject(path); });
		},
		Window(), {{String(T("daw.file.project")), "sounddb"}}, String(E().doc.path.parent_path().string()), true);
}

void DawApp::OpenProject(const std::filesystem::path &path) {
	std::error_code ec;
	for (size_t i = 0; i < m_editors.size(); ++i)
		if (!m_editors[i]->doc.path.empty() && std::filesystem::equivalent(m_editors[i]->doc.path, path, ec)) {
			SelectEditor(i);
			return;
		}
	auto loaded = LoadProject(path);
	if (!loaded) {
		Say(i18n::Fmt("daw.message.open.failed", path.filename().string(), loaded.Error()), true);
		return;
	}
	AdoptProject(std::move(*loaded), path);
}

void DawApp::AdoptProject(Project project, const std::filesystem::path &path) {
	const bool replace = m_editors.size() == 1 && E().doc.path.empty() && !E().doc.Dirty() && !E().doc.CanUndo() && !m_options.demo;
	AddEditor(std::move(project), path);
	if (replace) {
		m_editors.erase(m_editors.begin());
		SelectEditor(0);
	}
	m_settings.AddRecent(path);
	++m_libraryVersion;
	SaveSettings();
}

void DawApp::Save(bool as) {
	Editor &e = E();
	if (!as && !e.doc.path.empty()) {
		SaveTo(e, e.doc.path);
		return;
	}
	const std::string start = e.doc.path.empty() ? (e.doc.project.title.empty() ? T("daw.untitled") : e.doc.project.title) + std::string(kProjectExtension) : e.doc.path.string();
	sdl3::dialog::ShowSaveFile(
		[inbox = m_inbox, this, serial = e.serial](const sdl3::DialogResult &r, int) {
			const std::string chosen = r.Ok() ? std::string(r.First().CStr()) : std::string();
			inbox->Post([this, serial, chosen] {
				Editor *target = FindEditor(serial);
				if (!target)
					return;
				if (chosen.empty()) { // annulé : ne ferme rien
					target->closeAfterSave = m_quitting = false;
					return;
				}
				std::filesystem::path path = chosen;
				if (path.extension() != kProjectExtension)
					path += kProjectExtension;
				SaveTo(*target, path);
			});
		},
		Window(), {{String(T("daw.file.project")), "sounddb"}}, String(start));
}

void DawApp::SaveTo(Editor &e, const std::filesystem::path &path) {
	if (e.saving)
		return;
	e.saving = true;
	// L'instantané est immuable : la musique et l'édition continuent pendant l'écriture.
	jobs::ThreadPool::Global().Submit([inbox = m_inbox, this, serial = e.serial, snapshot = e.doc.Snapshot(), path] {
		auto saved = SaveProject(*snapshot, path);
		inbox->Post([this, serial, snapshot, path, error = saved ? std::string() : saved.Error()] {
			Editor *target = FindEditor(serial);
			if (!target)
				return;
			target->saving = false;
			target->saveError = error;
			if (!error.empty()) {
				target->closeAfterSave = m_quitting = false;
				Say(i18n::Fmt("daw.message.save.failed", error), true);
				return;
			}
			target->doc.path = path;
			target->doc.MarkSaved(snapshot);
			m_settings.AddRecent(path);
			++m_libraryVersion;
			SaveSettings();
			Say(i18n::Fmt("daw.message.saved", path.filename().string()));
			if (target->closeAfterSave && !target->doc.Dirty())
				CloseEditor(size_t(std::ranges::find_if(m_editors, [&](const auto &x) { return x.get() == target; }) - m_editors.begin()));
			target = nullptr;
		});
	});
}

void DawApp::RequestClose(size_t index) {
	if (index >= m_editors.size())
		return;
	if (!m_editors[index]->doc.Dirty()) {
		CloseEditor(index);
		return;
	}
	m_closing = index;
	m_quitting = false;
	SelectEditor(index);
	ShowDialog(Dialog::Unsaved);
}

void DawApp::CloseEditor(size_t index) {
	if (index >= m_editors.size())
		return;
	if (m_recording)
		FinishRecording();
	m_engine->Pause();
	m_editors.erase(m_editors.begin() + std::ptrdiff_t(index));
	if (m_quitting) {
		const auto dirty = std::ranges::find_if(m_editors, [](const auto &e) { return e->doc.Dirty(); });
		if (dirty == m_editors.end()) {
			RequestQuit();
		} else {
			m_closing = size_t(dirty - m_editors.begin());
			ShowDialog(Dialog::Unsaved);
		}
	}
	if (m_editors.empty())
		AddEditor(MakeTemplate());
	SelectEditor(std::min(m_current >= index && m_current > 0 ? m_current - 1 : m_current, m_editors.size() - 1));
}

// ── Modèle ↔ vues ───────────────────────────────────────────────────────────

void DawApp::Commit(std::string_view label, std::string_view merge) {
	if (E().doc.Commit(std::format("daw.edit.{}", label), merge))
		Sync(E());
}

/// Branche les éditeurs génériques sur le projet. Seul le projet courant est affiché : les gestes le visent.
void DawApp::WireEditor(Editor &e) {
	Editor *ed = &e;
	e.songAxis.scale = 0.22;
	e.songAxis.snap = kBeat * 4;
	e.rollAxis.scale = 1.6;
	e.rollAxis.snap = kBeat / 4;
	e.curveAxis.scale = 0.9;
	e.curveAxis.snap = kBeat;

	// ── Morceau ─────────────────────────────────────────────────────────
	ui::ClipLanesModel &lanes = e.lanes;
	lanes.axis = &e.songAxis;
	lanes.playhead = [this] { return SongTick(); };
	lanes.loop = [ed](int64_t &a, int64_t &b) {
		a = ed->doc.project.loopStart;
		b = ed->doc.project.loopEnd;
		return ed->doc.project.loop;
	};
	lanes.paint = [this, ed](sdl3::Canvas &c, const sdl3::FRect &body, const ui::ClipItem &item) { PaintClip(*ed, c, body, item); };
	lanes.accepts = [ed](const ui::ClipItem &item, int lane) {
		if (lane < 0 || size_t(lane) >= ed->laneTracks.size())
			return false;
		const auto from = ed->where.find(Id(item.id));
		const Track *to = ed->doc.project.FindTrack(ed->laneTracks[size_t(lane)]);
		return from != ed->where.end() && to && ed->doc.project.tracks[from->second.first].kind == to->kind;
	};
	lanes.onCommit = [this, ed](std::span<const ui::ClipItem> changed, bool copies) {
		Project &p = ed->doc.project;
		std::vector<Id> fresh;
		for (const ui::ClipItem &item : changed) {
			Track *from = nullptr;
			const Clip *source = p.FindClip(Id(item.id), &from);
			Track *to = p.FindTrack(ed->laneTracks[size_t(item.lane)]);
			if (!source || !to)
				continue;
			if (copies) {
				Clip c = *source;
				c.id = p.NewId();
				c.start = item.start;
				fresh.push_back(c.id);
				to->clips.push_back(std::move(c));
			} else if (item.trimmed != 0 || (item.length != source->length && to == from)) {
				p.ResizeClip(Id(item.id), item.start, item.length);
			} else {
				Clip c = *source;
				c.start = item.start;
				std::erase_if(from->clips, [&](const Clip &x) { return x.id == c.id; });
				to->clips.push_back(std::move(c));
			}
		}
		ed->doc.Commit(copies ? "daw.edit.duplicate" : "daw.edit.move.clip");
		Sync(*ed);
		if (copies)
			for (ui::ClipItem &item : ed->lanes.clips)
				item.selected = std::ranges::contains(fresh, Id(item.id));
	};
	lanes.onOpen = [this](uint64_t id) { OpenClip(Id(id)); };
	lanes.onCreate = [this, ed](int lane, int64_t tick) {
		Project &p = ed->doc.project;
		Track *t = lane >= 0 && size_t(lane) < ed->laneTracks.size() ? p.FindTrack(ed->laneTracks[size_t(lane)]) : nullptr;
		if (!t)
			return;
		if (t->kind == TrackKind::Audio) {
			Say(T("daw.message.audio.hint"));
			return;
		}
		Clip c;
		c.id = p.NewId();
		c.start = tick;
		c.length = t->kind == TrackKind::Beat ? t->PatternLength() : t->kind == TrackKind::Automation ? p.BarTicks() * 4 : p.BarTicks();
		if (const auto [value, info] = p.Resolve(t->target); value)
			c.points.push_back({0, *value, math::CurveKeyKind::Linear});
		ed->track = t->id;
		ed->clip = c.id;
		t->clips.push_back(std::move(c));
		Commit("add.clip");
	};
	lanes.onSplit = [this, ed](uint64_t id, int64_t tick) {
		if (ed->doc.project.SplitClip(Id(id), tick) != 0)
			Commit("split");
	};
	lanes.onErase = [this, ed](uint64_t id) {
		for (Track &t : ed->doc.project.tracks)
			std::erase_if(t.clips, [&](const Clip &c) { return c.id == Id(id); });
		Commit("delete", "erase");
	};
	lanes.onSelect = [ed] {
		const std::vector<uint64_t> chosen = ed->lanes.Selection();
		ed->clip = chosen.size() == 1 ? Id(chosen.front()) : 0;
		if (const auto it = ed->where.find(ed->clip); it != ed->where.end())
			ed->track = ed->doc.project.tracks[it->second.first].id;
		ed->inspectChannel = false;
	};
	lanes.onLane = [this, ed](int lane) {
		if (lane >= 0 && size_t(lane) < ed->laneTracks.size())
			SelectTrack(ed->laneTracks[size_t(lane)]);
	};

	// ── Piano roll ──────────────────────────────────────────────────────
	ui::NoteGridModel &notes = e.notes;
	notes.axis = &e.rollAxis;
	notes.newLength = kBeat;
	notes.playhead = [this, ed] { return ClipPlayhead(ed->noteClip); };
	notes.onPreview = [this](int key, float velocity) { NoteOn(key, velocity); };
	notes.onPreviewEnd = [this](int key) { NoteOff(key); };
	notes.held = [this](int key) { return key >= 0 && key < 128 && m_held[size_t(key)] != 0; };
	notes.keyLabel = [ed](int key) -> std::string {
		const auto it = ed->where.find(ed->noteClip);
		if (it == ed->where.end())
			return {};
		const Track &t = ed->doc.project.tracks[it->second.first];
		const bool single = t.instrument.kind == audio::InstrumentKind::DrumKit && t.instrument.values.front() >= 0.5f; // un seul fût : hauteurs
		if (single || audio::InstrumentInfo(t.instrument.kind).category != "drums")
			return {};
		static constexpr std::array<std::pair<int, const char *>, 10> kPads = {{{36, "kick"}, {37, "rim"}, {38, "snare"}, {39, "clap"}, {42, "closed_hat"},
																				  {45, "tom"}, {46, "open_hat"}, {49, "crash"}, {56, "cowbell"}, {48, "tom"}}};
		const auto pad = std::ranges::find(kPads, key, &std::pair<int, const char *>::first);
		return pad == kPads.end() ? std::string() : T(std::format("daw.choice.{}", pad->second));
	};
	notes.onCommit = [this, ed] {
		Track *owner = nullptr;
		Clip *c = ed->doc.project.FindClip(ed->noteClip, &owner);
		if (!c)
			return;
		c->notes.clear();
		for (const ui::NoteItem &n : ed->notes.notes)
			c->notes.push_back({n.start, n.length, n.key, n.velocity, n.pan});
		const int64_t bar = ed->doc.project.BarTicks(), end = ed->notes.End();
		if (owner->place == Place::Song && end > c->length)
			c->length = (end + bar - 1) / bar * bar;
		Commit("notes");
	};

	// ── Automation ──────────────────────────────────────────────────────
	ui::CurveModel &curve = e.curve;
	curve.axis = &e.curveAxis;
	curve.playhead = [this, ed] { return ClipPlayhead(ed->curveClip); };
	curve.onCommit = [this, ed] {
		Track *owner = nullptr;
		Clip *c = ed->doc.project.FindClip(ed->curveClip, &owner);
		const auto [value, info] = owner ? ed->doc.project.Resolve(owner->target) : std::pair<float *, const audio::ParamInfo *>{};
		if (!c || !info)
			return;
		c->points.clear();
		for (const ui::CurvePoint &q : ed->curve.points)
			c->points.push_back({q.tick, audio::FromNormalized(*info, q.value), q.kind});
		Commit("automation");
	};
	curve.loop = [ed](int64_t &a, int64_t &b) {
		const Clip *c = ed->ClipAt(ed->curveClip);
		if (!c || c->loopTo <= c->loopFrom)
			return false;
		a = c->loopFrom;
		b = c->loopTo;
		return c->loop;
	};
	curve.onEdit = [this](int index, sdl3::FRect at) { TypePoint(index, at); };
	const auto infoOf = [ed]() -> const audio::ParamInfo * {
		const auto it = ed->where.find(ed->curveClip);
		return it == ed->where.end() ? nullptr : ed->doc.project.Resolve(ed->doc.project.tracks[it->second.first].target).second;
	};
	curve.format = [infoOf](float v) {
		const audio::ParamInfo *info = infoOf();
		return info ? audio::FormatParam(*info, audio::FromNormalized(*info, v)) : std::string();
	};
	// La courbe est tracée telle que le moteur la joue : interpolée en valeurs réelles, puis ramenée à
	// l'échelle du réglage. Elle n'est recalculée que si les points ont bougé.
	struct Cache {
		std::vector<ui::CurvePoint> points;
		const audio::ParamInfo *info = nullptr;
		math::Curve curve;
		size_t hint = 0;
	};
	curve.evaluate = [ed, infoOf, cache = std::make_shared<Cache>()](double tick) {
		const std::vector<ui::CurvePoint> &points = ed->curve.points;
		const audio::ParamInfo *info = infoOf();
		if (!info || points.empty())
			return 0.f;
		const auto same = [](const ui::CurvePoint &a, const ui::CurvePoint &b) { return a.tick == b.tick && a.value == b.value && a.kind == b.kind; };
		if (cache->info != info || !std::ranges::equal(cache->points, points, same)) {
			cache->info = info;
			cache->points = points;
			cache->curve.keys.clear();
			for (const ui::CurvePoint &q : points)
				cache->curve.keys.push_back({float(q.tick), audio::FromNormalized(*info, q.value), q.kind});
		}
		return audio::ToNormalized(*info, cache->curve.ValueAt(float(tick), cache->hint));
	};
}

void DawApp::Sync(Editor &e) {
	Project &p = e.doc.project;
	if (e.synced == e.doc.Revision() && e.syncedNotes == e.noteClip && e.syncedCurve == e.curveClip)
		return;
	const bool changed = e.synced != e.doc.Revision();
	e.synced = e.doc.Revision();

	if (changed) {
		e.where.clear();
		e.laneTracks = p.TracksIn(Place::Song);
		for (size_t t = 0; t < p.tracks.size(); ++t)
			for (size_t c = 0; c < p.tracks[t].clips.size(); ++c)
				e.where[p.tracks[t].clips[c].id] = {t, c};
		// Sélections : ce qui a disparu laisse place à un voisin plausible.
		if (!p.FindTrack(e.track))
			e.track = p.tracks.empty() ? 0 : p.tracks.front().id;
		if (const Track *beat = p.FindTrack(e.beat); !beat || beat->kind != TrackKind::Beat) {
			const auto it = std::ranges::find(p.tracks, TrackKind::Beat, &Track::kind);
			e.beat = it == p.tracks.end() ? 0 : it->id;
		}
		for (Id *clip : {&e.clip, &e.noteClip, &e.curveClip})
			if (!e.where.contains(*clip))
				*clip = 0;
		if (!p.FindChannel(e.channel))
			e.channel = kMaster;
		if (!p.FindEffect(e.effect))
			e.effect = 0;

		std::vector<Id> selected;
		for (const uint64_t id : e.lanes.Selection())
			selected.push_back(Id(id));
		e.lanes.clips.clear();
		e.lanes.lanes = int(e.laneTracks.size());
		for (size_t lane = 0; lane < e.laneTracks.size(); ++lane) {
			const Track &t = *p.FindTrack(e.laneTracks[lane]);
			for (const Clip &c : t.clips) {
				ui::ClipItem item;
				item.id = c.id;
				item.lane = int(lane);
				item.start = c.start;
				item.length = c.length;
				item.color = NamedColor(t.color);
				item.label = !c.name.empty() ? c.name : t.kind == TrackKind::Automation ? TargetName(t.target) : t.name;
				if (const Sample *s = p.FindSample(c.sample); s && c.name.empty())
					item.label = s->name;
				item.muted = c.muted || t.Muted();
				item.selected = std::ranges::contains(selected, c.id) || c.id == e.clip;
				e.lanes.clips.push_back(std::move(item));
			}
		}
		const int64_t beat = kBeat * 4 / p.beatUnit;
		for (ui::TimeAxis *axis : {&e.songAxis, &e.rollAxis, &e.curveAxis}) {
			axis->ticksPerBeat = beat;
			axis->beatsPerBar = p.beatsPerBar;
		}
		e.songAxis.length = p.Length() + p.BarTicks() * 8;
	}
	if (const auto it = std::ranges::find(e.laneTracks, e.track); it != e.laneTracks.end())
		e.lanes.activeLane = int(it - e.laneTracks.begin());
	else
		e.lanes.activeLane = -1;

	// ── Extrait du piano roll ───────────────────────────────────────────
	Track *owner = nullptr;
	const Clip *notes = p.FindClip(e.noteClip, &owner);
	e.notes.enabled = notes != nullptr;
	e.notes.placeholder = T("daw.roll.empty");
	std::vector<ui::NoteItem> items, ghosts;
	if (notes) {
		for (const Note &n : notes->notes)
			items.push_back({n.start, n.length, n.key, n.velocity, n.pan, false});
		e.notes.clipLength = notes->length;
		e.notes.color = NamedColor(owner->color);
		e.rollAxis.length = notes->length + (owner->place == Place::Song ? p.BarTicks() * 2 : 0);
		if (m_ghosts && owner->place == Place::Song)
			for (const Track &t : p.tracks)
				if (t.kind == TrackKind::Instrument && t.place == Place::Song && t.id != owner->id && audio::InstrumentInfo(t.instrument.kind).category != "drums")
					for (const Clip &c : t.clips)
						if (c.start < notes->End() && c.End() > notes->start)
							for (const Note &n : c.notes)
								if (const int64_t at = c.start + n.start - notes->start; at + n.length > 0 && at < notes->length)
									ghosts.push_back({at, n.length, n.key, n.velocity, 0.f, false});
	}
	const auto sameNote = [](const ui::NoteItem &a, const ui::NoteItem &b) {
		return a.start == b.start && a.length == b.length && a.key == b.key && a.velocity == b.velocity && a.pan == b.pan;
	};
	if (!std::ranges::equal(e.notes.notes, items, sameNote)) // égales : la sélection reste
		e.notes.notes = std::move(items);
	e.notes.ghosts = std::move(ghosts);
	if (e.syncedNotes != e.noteClip) {
		e.syncedNotes = e.noteClip;
		e.rollAxis.scroll = 0.0;
		e.notes.Center();
	}

	// ── Extrait d'automation ────────────────────────────────────────────
	owner = nullptr;
	const Clip *curve = p.FindClip(e.curveClip, &owner);
	const audio::ParamInfo *info = owner ? p.Resolve(owner->target).second : nullptr;
	e.curve.enabled = curve && info;
	e.curve.placeholder = T(!curve ? "daw.automation.empty" : "daw.automation.no.target");
	std::vector<ui::CurvePoint> points;
	if (curve && info) {
		for (const Point &q : curve->points)
			points.push_back({q.tick, audio::ToNormalized(*info, q.value), q.kind, false});
		e.curve.color = NamedColor(owner->color);
	}
	if (curve) {
		e.curve.clipLength = std::max<int64_t>(curve->length + curve->CurveShift(), 1);
		e.curveAxis.length = e.curve.clipLength + p.BarTicks();
	}
	const auto samePoint = [](const ui::CurvePoint &a, const ui::CurvePoint &b) { return a.tick == b.tick && std::abs(a.value - b.value) < 1e-5f && a.kind == b.kind; };
	if (!std::ranges::equal(e.curve.points, points, samePoint))
		e.curve.points = std::move(points);
	if (e.syncedCurve != e.curveClip) {
		e.syncedCurve = e.curveClip;
		e.curveAxis.scroll = 0.0;
	}
}

void DawApp::Publish(bool force) {
	Editor &e = E();
	PlayScope scope = e.doc.scope;
	if (scope.mode == PlayScope::Mode::Beat)
		scope.focus = e.beat;
	else if (scope.mode == PlayScope::Mode::Clip)
		scope.focus = e.noteClip;
	if (scope.mode != PlayScope::Mode::Song && scope.focus == 0)
		scope = {};
	if (!force && m_publishedSerial == e.serial && m_publishedRevision == e.doc.Revision() && scope == m_publishedScope)
		return;
	if (m_publishedSerial != e.serial) { // autre projet : rien ne doit déborder de l'ancien
		m_engine->Pause();
		m_engine->Panic();
		m_engine->Seek(e.start);
	}
	auto plan = e.doc.plans.Build(e.doc.project, scope);
	if (!plan || !m_engine->Publish(std::move(plan)))
		return; // file pleine : nouvel essai à la prochaine image
	m_publishedSerial = e.serial;
	m_publishedRevision = e.doc.Revision();
	m_publishedScope = scope;
	m_engine->SetTapChannel(e.doc.plans.ChannelIndex(m_analysisChannel));
}

} // namespace daw
