// actions.cpp — Commandes nommées (menus, barres, raccourcis), édition, import et export.
#include "daw/app.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <sdl3/io/dialog.hpp>

#include "daw/demo.hpp"

namespace daw {

void DawApp::RegisterActions() {
	using ui::KeyChord;
	const auto add = [this](const char *id, KeyChord chord, std::function<void()> run) {
		m_keymap.Add(id, chord);
		m_actions.push_back({id, std::move(run)});
	};
	const auto key = [](SDL_Keycode code) { return static_cast<sdl3::keyboard::Key>(code); };
	const auto ctrl = [&](SDL_Keycode code, bool shift = false) { return KeyChord(key(code), true, shift); };

	add("new", ctrl(SDLK_N), [this] { NewProject(); });
	add("open", ctrl(SDLK_O), [this] { OpenDialog(); });
	add("save", ctrl(SDLK_S), [this] { Save(false); });
	add("save_as", ctrl(SDLK_S, true), [this] { Save(true); });
	add("import", ctrl(SDLK_I), [this] { ImportDialog(); });
	add("export", ctrl(SDLK_E), [this] { ShowDialog(Dialog::Export); });
	add("close", ctrl(SDLK_W), [this] { RequestClose(m_current); });
	add("demo", {}, [this] { AddEditor(MakeDemo()); });
	add("quit", ctrl(SDLK_Q), [this] {
		if (OnCloseRequested())
			RequestQuit();
	});

	add("undo", ctrl(SDLK_Z), [this] {
		m_pending = {};
		if (E().doc.Undo())
			Sync(E());
	});
	add("redo", ctrl(SDLK_Z, true), [this] {
		if (E().doc.Redo())
			Sync(E());
	});
	add("cut", ctrl(SDLK_X), [this] { CutCopy(true); });
	add("copy", ctrl(SDLK_C), [this] { CutCopy(false); });
	add("paste", ctrl(SDLK_V), [this] { Paste(); });
	add("duplicate", ctrl(SDLK_D), [this] { Duplicate(); });
	add("delete", KeyChord(key(SDLK_DELETE)), [this] { DeleteSelection(); });
	add("select_all", ctrl(SDLK_A), [this] { SelectAll(); });
	add("quantize", ctrl(SDLK_U), [this] { Quantize(); });
	add("transpose_up", KeyChord(key(SDLK_UP), true), [this] { E().notes.Transpose(1); });
	add("transpose_down", KeyChord(key(SDLK_DOWN), true), [this] { E().notes.Transpose(-1); });
	add("octave_up", KeyChord(key(SDLK_UP), true, true), [this] { E().notes.Transpose(12); });
	add("octave_down", KeyChord(key(SDLK_DOWN), true, true), [this] { E().notes.Transpose(-12); });

	add("play", KeyChord(key(SDLK_SPACE)), [this] { TogglePlay(); });
	add("stop", KeyChord(key(SDLK_ESCAPE)), [this] { Stop(); });
	add("start", KeyChord(key(SDLK_HOME)), [this] { SeekTo(0.0); });
	add("record", KeyChord(key(SDLK_F12)), [this] { ToggleRecord(); });
	add("loop", ctrl(SDLK_L), [this] {
		P().loop = !P().loop;
		Commit("loop");
	});
	add("metronome", ctrl(SDLK_M), [this] {
		m_settings.metronome = !m_settings.metronome;
		m_engine->SetMetronome(m_settings.metronome);
		SaveSettings();
	});
	add("panic", ctrl(SDLK_PERIOD), [this] {
		m_held.fill(0);
		StopAudition();
		m_engine->Panic();
	});
	add("keyboard_up", KeyChord(key(SDLK_PAGEUP)), [this] { m_octave = std::min(m_octave + 1, 7); });
	add("keyboard_down", KeyChord(key(SDLK_PAGEDOWN)), [this] { m_octave = std::max(m_octave - 1, 0); });

	const auto panel = [&](const char *id, SDL_Keycode code) {
		add(std::format("view_{}", id).c_str(), KeyChord(key(code)), [this, id = std::string(id)] {
			m_dock.Toggle(id);
			++m_structure;
		});
	};
	panel("song", SDLK_F5);
	panel("beat", SDLK_F6);
	panel("pianoroll", SDLK_F7);
	panel("automation", SDLK_F8);
	panel("mixer", SDLK_F9);
	panel("analysis", SDLK_F10);
	panel("plugins", SDLK_F11);
	panel("browser", SDLK_F2);
	panel("inspector", SDLK_F4);
	add("reset_layout", {}, [this] { m_dock.Reset(DefaultDock()); });
	const auto zoom = [this](double factor) {
		Editor &e = E();
		ui::TimeAxis &axis = m_focusPanel == "pianoroll" ? e.rollAxis : m_focusPanel == "automation" ? e.curveAxis : e.songAxis;
		const sdl3::FRect area = m_focusPanel == "pianoroll" ? e.notes.grid : m_focusPanel == "automation" ? e.curve.area : e.lanes.area;
		if (factor > 0.0)
			axis.Zoom(factor, area.x + area.w * 0.5f, area);
		else
			axis.Fit(area.w);
	};
	add("zoom_in", ctrl(SDLK_PLUS), [zoom] { zoom(1.4); });
	add("zoom_out", ctrl(SDLK_MINUS), [zoom] { zoom(1.0 / 1.4); });
	add("zoom_fit", ctrl(SDLK_0), [zoom] { zoom(0.0); });
	add("follow", {}, [this] {
		m_settings.follow = !m_settings.follow;
		SaveSettings();
	});

	add("remote", {}, [this] { SetRemote(!m_service->Running()); });
	add("audio_settings", ctrl(SDLK_COMMA), [this] { ShowDialog(Dialog::Audio); });
	add("shortcuts", {}, [this] { ShowDialog(Dialog::Shortcuts); });
	add("guide", KeyChord(key(SDLK_F1)), [this] { ShowDialog(Dialog::Guide); });
	add("about", {}, [this] { ShowDialog(Dialog::About); });
}

void DawApp::Run(std::string_view id) {
	const auto it = std::ranges::find(m_actions, id, &Action::id);
	if (it != m_actions.end())
		m_inbox->Post(it->run); // hors du rappel du widget : l'action peut remplacer tout l'arbre
}

ui::MenuItem DawApp::MenuAction(std::string_view id, bool enabled) {
	ui::MenuItem item;
	item.label = T(std::format("daw.action.{}", id));
	if (const ui::KeyMap::Binding *b = m_keymap.Find(id); b && b->chord.Valid())
		item.shortcut = b->chord.ToString();
	item.enabled = enabled;
	item.action = [this, id = std::string(id)] { Run(id); };
	return item;
}

ui::MenuItem DawApp::MenuToggle(std::string_view id, bool checked, std::string_view group) {
	ui::MenuItem item = MenuAction(id);
	item.checkable = true;
	item.checked = checked;
	item.radioGroup = group;
	return item;
}

void DawApp::Shortcuts() {
	for (const sdl3::Keycode code : Events().PressedKeycodes()) {
		if (!Events().KeycodeJustPressed(code))
			continue;
		const auto key = static_cast<sdl3::keyboard::Key>(code);
		if (!m_capturing.empty()) { // boîte des raccourcis : la prochaine combinaison est retenue
			const bool modifier = code >= SDLK_LCTRL && code <= SDLK_RGUI;
			if (modifier)
				continue;
			if (code != SDLK_ESCAPE) {
				const ui::KeyChord chord(key, Events().Ctrl(), Events().Shift(), Events().Alt());
				if (const std::string_view other = m_keymap.Conflict(chord, m_capturing); !other.empty())
					m_keymap.Set(other, {});
				m_keymap.Set(m_capturing, chord);
				m_settings.keymap = m_keymap.Serialize();
				SaveSettings();
			}
			m_capturing.clear();
			++m_structure;
			return;
		}
		if (m_dialog != Dialog::None) {
			if (code == SDLK_ESCAPE) { // comme « Annuler » : une fermeture en cours est abandonnée
				m_quitting = false;
				ShowDialog(Dialog::None);
			}
			return;
		}
		if (m_entry.open) { // le champ traite ses touches lui-même
			if (code == SDLK_ESCAPE)
				m_entry.Cancel();
			continue;
		}
		const std::string_view action = m_keymap.Match(key, Events().Ctrl(), Events().Shift(), Events().Alt());
		// Dans un champ de saisie, seules les commandes de fichier et de vue restent actives.
		if (action.empty() || (m_ui->Typing() && !(Events().Ctrl() && (action == "save" || action == "save_as" || action == "open" || action == "new"))))
			continue;
		Run(action);
	}
}

// ── Édition ─────────────────────────────────────────────────────────────────

namespace {

std::vector<Id> SelectedClips(const Editor &e) {
	std::vector<Id> ids;
	for (const uint64_t id : e.lanes.Selection())
		ids.push_back(Id(id));
	return ids;
}

} // namespace

void DawApp::CutCopy(bool cut) {
	Editor &e = E();
	Clipboard copied;
	if (m_focusPanel == "pianoroll") {
		std::vector<ui::NoteItem> notes = e.notes.Selection();
		if (notes.empty())
			return;
		const int64_t first = std::ranges::min(notes, {}, &ui::NoteItem::start).start;
		Clipboard::Notes out;
		for (const ui::NoteItem &n : notes)
			out.notes.push_back({n.start - first, n.length, n.key, n.velocity, n.pan});
		copied.data = std::move(out);
	} else if (m_focusPanel == "automation") {
		Clipboard::Points out;
		for (const ui::CurvePoint &q : e.curve.Selection())
			out.points.push_back({q.tick, q.value, q.kind});
		if (!out.points.empty())
			copied.data = std::move(out);
	} else if (m_focusPanel == "mixer") {
		const ChannelState *c = P().FindChannel(e.channel);
		Clipboard::Effects out;
		for (const EffectState &x : c->effects)
			if (e.effect == 0 || x.id == e.effect) {
				out.effects.push_back(x);
				for (const Id id : x.samples.ids)
					if (const Sample *s = P().FindSample(id))
						out.samples.emplace(id, *s);
			}
		if (!out.effects.empty())
			copied.data = std::move(out);
	} else if (const std::vector<Id> clips = SelectedClips(e); m_focusPanel == "song" && !clips.empty()) {
		copied = CopyClips(P(), clips);
	} else if (e.track != 0) {
		copied = CopyTracks(P(), std::span(&e.track, 1));
	}
	if (copied.Empty())
		return;
	m_clipboard = std::move(copied);
	if (cut)
		DeleteSelection();
	Say(T(cut ? "daw.message.cut" : "daw.message.copied"));
}

void DawApp::Paste() {
	Editor &e = E();
	Project &p = P();
	if (const auto *notes = std::get_if<Clipboard::Notes>(&m_clipboard.data)) {
		if (e.noteClip == 0)
			return;
		std::vector<ui::NoteItem> items;
		for (const Note &n : notes->notes)
			items.push_back({n.start, n.length, n.key, n.velocity, n.pan, true});
		const double head = ClipPlayhead(e.noteClip);
		e.notes.Paste(items, head >= 0.0 ? e.rollAxis.SnapDown(head) : e.rollAxis.Snap(std::max(0.0, e.rollAxis.scroll)));
	} else if (const auto *curve = std::get_if<Clipboard::Points>(&m_clipboard.data)) {
		if (!e.curve.enabled)
			return;
		std::vector<ui::CurvePoint> items;
		for (const Point &q : curve->points)
			items.push_back({q.tick, q.value, q.kind});
		const double head = ClipPlayhead(e.curveClip);
		e.curve.Paste(items, head >= 0.0 ? e.curveAxis.SnapDown(head) : e.curveAxis.Snap(std::max(0.0, e.curveAxis.scroll)));
	} else if (std::holds_alternative<Clipboard::Clips>(m_clipboard.data)) {
		const auto lane = std::ranges::find(e.laneTracks, e.track);
		const std::vector<Id> fresh = PasteClips(p, m_clipboard, lane == e.laneTracks.end() ? 0 : int(lane - e.laneTracks.begin()), e.songAxis.Snap(std::max(0.0, SongTick())));
		Commit("paste");
		for (ui::ClipItem &c : e.lanes.clips)
			c.selected = std::ranges::contains(fresh, Id(c.id));
	} else if (std::holds_alternative<Clipboard::Tracks>(m_clipboard.data)) {
		if (const std::vector<Id> fresh = PasteTracks(p, m_clipboard); !fresh.empty())
			e.track = fresh.front();
		Commit("paste");
	} else if (std::holds_alternative<Clipboard::Effects>(m_clipboard.data)) {
		(void)PasteEffects(p, m_clipboard, e.channel);
		Commit("paste");
	}
	++m_libraryVersion;
}

void DawApp::SelectAll() {
	if (m_focusPanel == "pianoroll")
		E().notes.SelectAll(true);
	else if (m_focusPanel == "automation")
		E().curve.SelectAll(true);
	else
		E().lanes.SelectAll(true);
}

void DawApp::DeleteSelection() {
	Editor &e = E();
	Project &p = P();
	if (m_focusPanel == "pianoroll") {
		e.notes.EraseSelection();
		return;
	}
	if (m_focusPanel == "automation") {
		e.curve.EraseSelection();
		return;
	}
	if (m_focusPanel == "mixer") {
		if (e.effect != 0)
			p.RemoveEffect(e.effect);
		else
			p.RemoveChannel(e.channel);
		Commit("delete");
		return;
	}
	const std::vector<Id> clips = SelectedClips(e);
	if (m_focusPanel == "song" && !clips.empty())
		for (Track &t : p.tracks)
			std::erase_if(t.clips, [&](const Clip &c) { return std::ranges::contains(clips, c.id); });
	else if (m_focusPanel == "song" || m_focusPanel == "beat")
		p.RemoveTrack(e.track);
	else
		return;
	Commit("delete");
}

void DawApp::Duplicate() {
	Editor &e = E();
	Project &p = P();
	if (m_focusPanel == "pianoroll") {
		const std::vector<ui::NoteItem> notes = e.notes.Selection();
		if (notes.empty())
			return;
		int64_t from = notes.front().start, to = 0;
		for (const ui::NoteItem &n : notes) {
			from = std::min(from, n.start);
			to = std::max(to, n.start + n.length);
		}
		std::vector<ui::NoteItem> items = notes;
		for (ui::NoteItem &n : items)
			n.start -= from;
		e.notes.Paste(items, from + e.rollAxis.Snap(double(to - from)));
		return;
	}
	if (m_focusPanel == "automation") {
		e.curve.DuplicateSelection();
		return;
	}
	const std::vector<Id> clips = SelectedClips(e);
	if (m_focusPanel != "beat" && !clips.empty()) {
		int64_t from = kMaxTick, to = 0;
		for (const Id id : clips) {
			const Clip *c = p.FindClip(id);
			from = std::min(from, c->start);
			to = std::max(to, c->End());
		}
		std::vector<Id> fresh;
		for (const Id id : clips) {
			Track *owner = nullptr;
			Clip copy = *p.FindClip(id, &owner);
			copy.id = p.NewId();
			copy.start += to - from;
			fresh.push_back(copy.id);
			owner->clips.push_back(std::move(copy));
		}
		Commit("duplicate");
		for (ui::ClipItem &c : e.lanes.clips)
			c.selected = std::ranges::contains(fresh, Id(c.id));
		return;
	}
	if (const Id copy = p.DuplicateTrack(e.track); copy != 0) {
		e.track = copy;
		Commit("duplicate");
	}
}

void DawApp::Quantize() { E().notes.Quantize(std::max<int64_t>(1, E().rollAxis.snap)); }

Id DawApp::AddTrack(TrackKind kind, Place place, const InstrumentState *state, std::string name) {
	Project &p = P();
	if (name.empty())
		name = std::format("{} {}", T(std::format("daw.track.{}", TrackKindId(kind))), std::ranges::count(p.tracks, kind, &Track::kind) + 1);
	Track &t = p.AddTrack(kind, place, std::move(name));
	if (kind == TrackKind::Instrument)
		t.instrument = state ? *state : FactoryState(place == Place::Beat ? "kick" : "electric_piano");
	const Id id = t.id;
	E().track = id;
	if (kind == TrackKind::Beat)
		E().beat = id;
	E().inspectChannel = false;
	Commit("add.track");
	return id;
}

void DawApp::SelectTrack(Id id) {
	Editor &e = E();
	if (!P().FindTrack(id))
		return;
	e.track = id;
	e.inspectChannel = false;
	const auto it = std::ranges::find(e.laneTracks, id);
	e.lanes.activeLane = it == e.laneTracks.end() ? -1 : int(it - e.laneTracks.begin());
	if (P().FindTrack(id)->kind == TrackKind::Beat)
		e.beat = id;
	if (const Clip *c = e.ClipAt(e.clip); c && !std::ranges::contains(P().FindTrack(id)->clips, c->id, &Clip::id))
		e.clip = 0;
}

void DawApp::SetInstrument(Id track, const InstrumentState &state, std::string_view name) {
	Track *t = P().FindTrack(track);
	if (!t || t->kind != TrackKind::Instrument)
		return;
	SampleSlots sounds = state.samples;
	const bool bank = state.kind == audio::InstrumentKind::SoundFont;
	if (sounds.ids.empty() && bank == (t->instrument.kind == audio::InstrumentKind::SoundFont)) // les sons chargés restent disponibles
		sounds = t->instrument.samples;
	t->instrument = state;
	t->instrument.samples = std::move(sounds);
	if (!name.empty())
		t->name = name;
	P().DropDangling();
	Commit("instrument");
}

void DawApp::OpenClip(Id id) {
	Editor &e = E();
	const auto it = e.where.find(id);
	if (it == e.where.end())
		return;
	const Track &t = P().tracks[it->second.first];
	SelectTrack(t.id);
	switch (t.kind) {
		case TrackKind::Instrument:
			e.noteClip = id;
			ShowPanel("pianoroll");
			break;
		case TrackKind::Automation:
			e.curveClip = id;
			ShowPanel("automation");
			break;
		case TrackKind::Beat:
			e.beat = t.id;
			ShowPanel("beat");
			break;
		case TrackKind::Audio:
			e.clip = id;
			ShowPanel("inspector");
			break;
	}
}

void DawApp::SetSnap(ui::TimeAxis &axis, int index) {
	const int64_t bar = P().BarTicks();
	const std::array<int64_t, 9> steps = {bar, kBeat * 2, kBeat, kBeat / 2, kBeat / 4, kBeat / 8, kBeat / 3, kBeat / 6, 1};
	axis.snap = steps[size_t(std::clamp(index, 0, 8))];
	axis.magnet = true;
}

// ── Import ──────────────────────────────────────────────────────────────────

void DawApp::AddAudioClip(Id sample, int lane, int64_t tick) {
	Editor &e = E();
	Project &p = P();
	const Sample *s = p.FindSample(sample);
	if (!s)
		return;
	if (s->data->program) { // un programme se joue, il ne se pose pas
		SetProgram(0, Sample(*s), m_focusPanel == "beat" ? Place::Beat : Place::Song);
		return;
	}
	Track *t = lane >= 0 && size_t(lane) < e.laneTracks.size() ? p.FindTrack(e.laneTracks[size_t(lane)]) : nullptr;
	if (!t || t->kind != TrackKind::Audio)
		t = &p.AddTrack(TrackKind::Audio, Place::Song, s->name);
	Clip c;
	c.id = p.NewId();
	c.sample = sample;
	c.start = tick >= 0 ? tick : e.songAxis.Snap(std::max(0.0, SongTick()));
	c.length = std::max<int64_t>(1, p.Ticks(s->data->Seconds()));
	e.track = t->id;
	e.clip = c.id;
	t->clips.push_back(std::move(c));
	Commit("import");
}

void DawApp::ImportAudio(const std::filesystem::path &path, int lane, int64_t tick) {
	if (std::error_code ec; std::filesystem::is_directory(path, ec)) {
		AddSoundFontFolder(path);
		return;
	}
	if (IsSoundFont(path)) {
		const Track *under = lane >= 0 && size_t(lane) < E().laneTracks.size() ? P().FindTrack(E().laneTracks[size_t(lane)]) : nullptr;
		AddSoundFont(path, under && under->kind == TrackKind::Instrument ? under->id : 0);
		return;
	}
	jobs::ThreadPool::Global().Submit([inbox = m_inbox, this, path, lane, tick, serial = E().serial] {
		auto loaded = std::make_shared<Result<Sample, std::string>>(LoadSample(path));
		inbox->Post([this, path, lane, tick, serial, loaded] {
			if (!*loaded) {
				Say(i18n::Fmt("daw.message.import.failed", path.filename().string(), loaded->Error()), true);
				return;
			}
			if (E().serial != serial)
				return;
			const Id id = P().AddSample(std::move(**loaded));
			++m_libraryVersion;
			AddAudioClip(id, lane, tick);
			Say(i18n::Fmt("daw.message.imported", path.filename().string()));
		});
	});
}

void DawApp::ImportDialog() {
	sdl3::dialog::ShowOpenFile(
		[inbox = m_inbox, this](const sdl3::DialogResult &r, int) {
			for (const String &f : r.files)
				inbox->Post([this, path = std::filesystem::path(f.CStr())] { ImportAudio(path); });
		},
		Window(), {{String(T("daw.file.audio")), "wav;ogg;mp3;flac;opus;aif;aiff"}, {String(T("daw.file.soundfont")), "sf2"}}, String(m_settings.folder), true);
}

// ── Dépôts ──────────────────────────────────────────────────────────────────
// Charges : « preset:<id> », « sample:<n> », « file:<chemin> », « effect:<id> », « track:<n> »,
// « soundfont:<rang>:<banque> ».

namespace {

std::pair<std::string_view, std::string_view> SplitPayload(std::string_view payload) {
	const size_t colon = payload.find(':');
	return colon == std::string_view::npos ? std::pair(payload, std::string_view{}) : std::pair(payload.substr(0, colon), payload.substr(colon + 1));
}
Id ToId(std::string_view text) {
	Id id = 0;
	std::from_chars(text.data(), text.data() + text.size(), id);
	return id;
}

} // namespace

void DawApp::DropOnSong(const std::string &payload, int lane, int64_t tick) {
	const auto [kind, value] = SplitPayload(payload);
	const Id under = lane >= 0 && size_t(lane) < E().laneTracks.size() ? E().laneTracks[size_t(lane)] : 0;
	if (kind == "sample")
		AddAudioClip(ToId(value), lane, E().songAxis.Snap(double(tick)));
	else if (kind == "file")
		ImportAudio(std::filesystem::path(value), lane, E().songAxis.Snap(double(tick)));
	else
		DropOnTrack(payload, under);
}

void DawApp::DropOnTrack(const std::string &payload, Id track) {
	const auto [kind, value] = SplitPayload(payload);
	Project &p = P();
	const Track *t = p.FindTrack(track);
	if (kind == "track") {
		const Id moved = ToId(value);
		const Track *source = p.FindTrack(moved);
		if (!t || !source || moved == track || source->place != t->place)
			return;
		const std::vector<Id> order = p.TracksIn(t->place);
		p.MoveTrack(moved, int(std::ranges::find(order, track) - std::ranges::find(order, moved)));
		Commit("move.track");
	} else if (kind == "preset") {
		const auto apply = [&](const Preset &preset) {
			const std::string name = preset.factory ? T(preset.name) : preset.name;
			if (!preset.soundFont.empty()) {
				UsePreset(preset, track);
				return;
			}
			if (t && t->kind == TrackKind::Instrument)
				SetInstrument(track, preset.state, name);
			else
				AddTrack(TrackKind::Instrument, t && t->place == Place::Beat ? Place::Beat : m_focusPanel == "beat" ? Place::Beat : Place::Song, &preset.state, name);
		};
		for (const std::vector<Preset> *list : {&FactoryPresets(), static_cast<const std::vector<Preset> *>(&m_pluginPresets), static_cast<const std::vector<Preset> *>(&m_userPresets)})
			for (const Preset &preset : *list)
				if (preset.id == value) {
					apply(preset);
					return;
				}
	} else if (kind == "soundfont") {
		const auto [rank, path] = SplitPayload(value);
		UseProgram(std::string(path), ToId(rank), track);
	} else if (const Sample *sound = kind == "sample" ? p.FindSample(ToId(value)) : nullptr; sound && sound->data->program) {
		SetProgram(track, Sample(*sound), t ? t->place : m_focusPanel == "beat" ? Place::Beat : Place::Song);
	} else if (sound) {
		if (t && t->kind == TrackKind::Instrument) {
			// Un instrument à sons le reçoit dans son premier emplacement libre ; les autres deviennent un échantillonneur.
			const size_t slots = audio::InstrumentInfo(t->instrument.kind).samples;
			if (slots > 1) {
				size_t slot = 0;
				while (slot + 1 < slots && t->instrument.samples.At(slot) != 0)
					++slot;
				SetSample({Target::Kind::Instrument, track, 0, {}}, slot, ToId(value));
				return;
			}
			const bool keep = slots == 1 && t->instrument.kind != audio::InstrumentKind::DrumKit && t->instrument.kind != audio::InstrumentKind::SoundFont;
			InstrumentState state = keep ? t->instrument : FactoryState("sampler");
			state.samples.Set(0, ToId(value));
			SetInstrument(track, state);
		} else {
			AddAudioClip(ToId(value), -1, -1);
		}
	} else if (kind == "file") {
		const std::filesystem::path path(value);
		if (IsSoundFont(path)) {
			AddSoundFont(path, t && t->kind == TrackKind::Instrument ? track : 0);
			return;
		}
		if (!t || t->kind != TrackKind::Instrument) {
			ImportAudio(path);
			return;
		}
		LoadFileSample(path, [this, track](Id id) { DropOnTrack(std::format("sample:{}", id), track); });
	}
}

void DawApp::LoadFileSample(const std::filesystem::path &path, std::function<void(Id)> done) {
	jobs::ThreadPool::Global().Submit([inbox = m_inbox, this, path, done = std::move(done), serial = E().serial] {
		auto loaded = std::make_shared<Result<Sample, std::string>>(LoadSample(path));
		inbox->Post([this, path, done, serial, loaded] {
			if (!*loaded) {
				Say(i18n::Fmt("daw.message.import.failed", path.filename().string(), loaded->Error()), true);
			} else if (E().serial == serial) { // un autre projet a pu passer devant pendant le décodage
				const Id id = P().AddSample(std::move(**loaded));
				++m_libraryVersion;
				done(id);
			}
		});
	});
}

void DawApp::SetSample(const Target &owner, size_t slot, Id sample) {
	SampleSlots *slots = nullptr;
	if (Track *t = owner.kind == Target::Kind::Instrument ? P().FindTrack(owner.owner) : nullptr)
		slots = &t->instrument.samples;
	else if (EffectState *e = owner.kind == Target::Kind::Effect ? P().FindEffect(owner.owner) : nullptr)
		slots = &e->samples;
	const Sample *sound = P().FindSample(sample);
	if (!slots || slot >= kMaxSampleSlots || (sample != 0 && (!sound || sound->data->program)))
		return;
	slots->Set(slot, sample);
	Commit("sample");
}

void DawApp::DropOnSlot(const std::string &payload, const Target &owner, size_t slot) {
	const auto [kind, value] = SplitPayload(payload);
	if (kind == "sample")
		SetSample(owner, slot, ToId(value));
	else if (kind == "file")
		LoadFileSample(std::filesystem::path(value), [this, owner, slot](Id id) { SetSample(owner, slot, id); });
}

void DawApp::DropOnChannel(const std::string &payload, Id channel) {
	const auto [kind, value] = SplitPayload(payload);
	audio::EffectKind effect{};
	if (kind == "effect" && audio::EffectFromId(value, effect)) {
		if (const EffectState *e = P().AddEffect(channel, effect))
			E().effect = e->id;
		E().channel = channel;
		E().inspectChannel = true;
		Commit("add.effect");
	} else if (kind == "track") {
		if (Track *t = P().FindTrack(ToId(value))) { // la piste sort par ce canal
			t->channel = channel;
			Commit("route");
		}
	}
}

// ── Export ──────────────────────────────────────────────────────────────────

void DawApp::StartExport() {
	static constexpr std::array<audio::SampleFormat, 3> kFormats = {audio::SampleFormat::Pcm16, audio::SampleFormat::Pcm24, audio::SampleFormat::Float32};
	static constexpr std::array<int, 4> kRates = {44100, 48000, 88200, 96000};
	m_export.format = kFormats[size_t(std::clamp(m_exportFormat, 0, 2))];
	m_export.sampleRate = kRates[size_t(std::clamp(m_exportRate, 0, 3))];
	m_export.loopOnly = m_exportRange == 1;
	m_export.safetyLimiter = m_settings.safetyLimiter;
	const char *extension = m_export.raw ? ".pcm" : ".wav";
	const std::filesystem::path start = (E().doc.path.empty() ? std::filesystem::path(m_settings.folder) : E().doc.path.parent_path()) /
										((E().doc.path.empty() ? (P().title.empty() ? T("daw.untitled") : P().title) : E().doc.path.stem().string()) + extension);
	sdl3::dialog::ShowSaveFile(
		[inbox = m_inbox, this, extension, snapshot = E().doc.Snapshot(), options = m_export](const sdl3::DialogResult &r, int) mutable {
			if (!r.Ok())
				return;
			options.path = r.First().CStr();
			if (options.path.extension() != extension)
				options.path += extension;
			inbox->Post([this, inbox, snapshot, options] {
				m_exportStop = {};
				m_exportProgress = std::make_shared<std::atomic<float>>(0.f);
				++m_structure;
				jobs::ThreadPool::Global().Submit([inbox, this, snapshot, options, stop = m_exportStop.get_token(), progress = m_exportProgress] {
					auto done = std::make_shared<Result<ExportReport, std::string>>(ExportProject(*snapshot, options, stop, progress.get()));
					inbox->Post([this, done, stop, options] {
						m_exportProgress.reset();
						ShowDialog(Dialog::None);
						if (!*done) {
							Say(stop.stop_requested() ? T("daw.message.export.cancelled") : i18n::Fmt("daw.message.export.failed", done->Error()), true);
							return;
						}
						const ExportReport &report = **done;
						const bool clipped = report.peak > 1.f && options.format != audio::SampleFormat::Float32;
						const std::string peak = std::format("{:.1f}", 20.f * std::log10(std::max(report.peak, 1e-6f)));
						Say(i18n::Fmt(clipped ? "daw.message.export.clipped" : "daw.message.export.done", report.files.front().filename().string(), peak), clipped);
					});
				});
			});
		},
		Window(), {{String(T("daw.file.audio")), m_export.raw ? "pcm" : "wav"}}, String(start.string()));
}

} // namespace daw
