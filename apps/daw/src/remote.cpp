// remote.cpp — API JSON de l'application : projets, interface, lecture, catalogues.
//
// Les textes de l'API sont en anglais, sans traduction : ils décrivent un protocole à des programmes. Ce que l'utilisateur
// voit (bandeau, menu) passe par les catalogues, comme le reste.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>

#include "daw/demo.hpp"
#include "daw/remote_json.hpp"
#include "daw/storage.hpp"

namespace daw {

using remote::Args;
using remote::Done;
using remote::Error;
using remote::ErrorCode;
using remote::Json;
using remote::Object;
using remote::Outcome;
using remote::Reply;
using remote::Wait;

namespace {

constexpr std::string_view kSummary = "A music studio (digital audio workstation): projects made of instrument, audio, beat and automation tracks, played through a mixer with effects, and exported to WAV.";

constexpr std::string_view kGuide = R"(# How a project works
- A project (document, file *.sounddb) has tracks, mixer channels and embedded sounds. Several projects can be open; every method acts on the current one (document.select).
- Every object has a numeric id, unique in its project: tracks, clips, channels, effects, sounds. The master channel is always 0.
- Positions and durations are numbers of beats; a beat is a quarter note, whatever the time signature. The first beat of the song is 0. In 4/4 a bar lasts 4 beats, so bar n starts at (n-1)*4. Resolution: 1/48 beat.
- Track kinds: 'instrument' (clips hold notes, played by a synthesizer, a drum or a SoundFont), 'audio' (clips play sounds), 'automation' (clips hold a curve that moves one parameter), 'beat' (clips play a pattern).
- A beat track repeats a pattern of 'steps' steps of 'step_length' beats. The pattern is made of rows: the tracks whose place is 'beat', shared by all the beat tracks, one drum or note each. beat.set_steps writes a row, for example "X...x...X...x...". Then clip.add on the beat track (place 'song') plays the pattern; a longer clip repeats it.
- Tracks go to a mixer channel (master by default); a channel has a chain of effects and sends to other channels; everything ends in the master.
- A parameter is designated by a path: "track:3/volume", "instrument:3/cutoff", "channel:0/pan", "effect:12/mix", "send:2>0/amount", "transport/bpm". param.list shows those of an owner ("instrument:3"). Values are real values (440 for 440 Hz, 0.5 for a gain) or texts with a unit ("-6 dB", "2.5 kHz", "120 ms"); choices are given by name.
- An automation track targets one parameter; its clips are curves of points [at, value, shape].

# Working method
1. app.state, then project.get to see what exists.
2. catalog.presets (or catalog.instruments, catalog.effects) to choose sounds; catalog.params to know their parameters.
3. track.add, clip.add with its notes, beat.set_steps, channel.add, effect.add, param.set.
4. transport.play then transport.levels to check that something sounds and that the master stays under 0 dB; ui.screenshot to look at the result.
5. document.save with an absolute path; document.export to render a WAV.
Each change is one undo step (document.undo). Nothing is saved until document.save.

# Precautions
- File paths are absolute. An existing file is only replaced with "overwrite": true.
- Do not open the system file dialogs (menus Open, Save as, Import…): they are outside of the application and cannot be driven. document.open, document.save, sample.import and document.export do the same work.
- The user may be working at the same time: read again before a large change, and do not close or discard projects that are not yours.

# Interface
Panels: song (arrangement), beat (pattern editor), pianoroll (notes), automation (curves), mixer, analysis (spectrum, loudness), plugins, browser (presets, effects, files), inspector (settings of the selected track, clip or channel). panels.show brings one to the front; clip.open shows a clip in its editor.
)";

/// Actions qui ouvriraient une boîte du système, qu'un programme ne peut pas conduire, et leur remplaçante.
constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kReplaced = {
	{{"open", "document.open"}, {"save_as", "document.save"}, {"import", "sample.import"}, {"export", "document.export"}, {"quit", "app.quit"}}};

bool Contains(std::string_view text, std::string_view query) {
	const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
	return std::ranges::search(text, query, {}, lower, lower).begin() != text.end() || query.empty();
}

/// Exécute `make` en arrière-plan ; le résultat apparaît, sur le thread de l'interface, dans l'objet rendu.
template <typename Make> auto Background(const std::shared_ptr<Inbox> &inbox, Make make) {
	using T = decltype(make());
	auto slot = std::make_shared<std::optional<T>>();
	jobs::ThreadPool::Global().Submit([inbox, slot, make = std::move(make)] {
		auto value = std::make_shared<T>(make());
		inbox->Post([slot, value] { slot->emplace(std::move(*value)); });
	});
	return slot;
}

/// Chemin absolu d'un fichier existant.
std::optional<Error> CheckInputPath(const std::filesystem::path &path) {
	std::error_code ec;
	if (!path.is_absolute())
		return Error{ErrorCode::InvalidParams, std::format("the path must be absolute: {}", path.string())};
	if (!std::filesystem::is_regular_file(path, ec))
		return Error{ErrorCode::NotFound, std::format("no such file: {}", path.string())};
	return std::nullopt;
}

const Error kOtherDocument{ErrorCode::Refused, "another document became the current one meanwhile; nothing was changed"};

} // namespace

// ── Service ─────────────────────────────────────────────────────────────────

void DawApp::SetupRemote() {
	m_service = std::make_unique<remote::AppService>(*this, "daw", std::string(kSummary));
	m_service->Driver().AddLayer("main", [this] { return m_ui.get(); });
	remote::Api &api = m_service->Methods();
	std::string guide(kGuide);
	guide += remote::UiDriver::Guide();
	api.SetGuide(std::move(guide));
	RemoteDocuments(api);
	RemoteInterface(api);
	RemoteTransport(api);
	RemoteCatalog(api);
	RemoteTracks(api);
	RemoteClips(api);
	RemoteParams(api);
	RemoteMixer(api);
}

void DawApp::SetRemote(bool on) {
	if (on == m_service->Running())
		return;
	if (!on) {
		m_service->Stop();
		Say(T("daw.message.remote.off"));
	} else if (const auto path = m_options.remoteFolder.empty() ? m_service->Start() : m_service->Start(m_options.remoteFolder); path) {
		Say(T("daw.message.remote.on"));
	} else {
		Say(i18n::Fmt("daw.message.remote.failed", path.Error()), true);
	}
	++m_structure;
}

Outcome DawApp::RemoteEdit(std::string_view label, const std::function<Outcome(Project &)> &change) {
	Editor &e = E();
	if (m_pending) { // un réglage tourné à la main garde sa propre étape
		m_pending = {};
		Commit("param");
	}
	Outcome result = change(e.doc.project);
	if (!result) {
		e.doc.project = *e.doc.Snapshot();
		return result;
	}
	e.doc.project.DropDangling();
	Commit(label);
	return result;
}

remote::Task DawApp::RemoteAfter(int frames, std::function<Json()> reply) {
	for (int i = 0; i < frames; ++i)
		co_yield Wait();
	co_yield Done(reply());
}

// ── Projets ─────────────────────────────────────────────────────────────────

Json DawApp::RemoteDocument(size_t index) {
	const Editor &e = *m_editors[index];
	const Document &d = e.doc;
	return Object({{"index", index},
				   {"current", index == m_current},
				   {"title", !d.path.empty() ? d.path.stem().string() : !d.project.title.empty() ? d.project.title : T("daw.untitled")},
				   {"path", d.path.empty() ? remote::Value(nullptr) : remote::Value(d.path.string())},
				   {"modified", d.Dirty()},
				   {"can_undo", d.CanUndo()},
				   {"can_redo", d.CanRedo()},
				   {"length", ToBeats(d.project.Length())}});
}

remote::Task DawApp::RemoteOpen(std::filesystem::path path) {
	std::error_code ec;
	for (size_t i = 0; i < m_editors.size(); ++i)
		if (!m_editors[i]->doc.path.empty() && std::filesystem::equivalent(m_editors[i]->doc.path, path, ec)) {
			SelectEditor(i);
			co_yield Done(RemoteDocument(i));
			co_return;
		}
	const auto loaded = Background(m_inbox, [path] { return LoadProject(path); });
	while (!*loaded)
		co_yield Wait();
	if (!**loaded) {
		co_yield Done(Error{ErrorCode::Failed, std::format("{} could not be opened: {}", path.string(), (*loaded)->Error())});
		co_return;
	}
	AdoptProject(std::move(***loaded), path);
	co_yield Done(RemoteDocument(m_current));
}

remote::Task DawApp::RemoteSave(std::filesystem::path path, bool overwrite) {
	const uint64_t serial = E().serial;
	while (FindEditor(serial) && FindEditor(serial)->saving)
		co_yield Wait();
	Editor *e = FindEditor(serial);
	if (!e) {
		co_yield Done(Error{ErrorCode::NotFound, "the document was closed meanwhile"});
		co_return;
	}
	if (path.empty())
		path = e->doc.path;
	if (path.empty()) {
		co_yield Done(Error{ErrorCode::InvalidParams, "this document has no file yet: give 'path'"});
		co_return;
	}
	if (path.extension() != kProjectExtension)
		path += kProjectExtension;
	std::error_code ec;
	const bool own = !e->doc.path.empty() && std::filesystem::equivalent(e->doc.path, path, ec);
	if (const auto problem = own ? std::nullopt : remote::CheckOutputPath(path, overwrite)) {
		co_yield Done(*problem);
		co_return;
	}
	SaveTo(*e, path);
	while ((e = FindEditor(serial)) && e->saving)
		co_yield Wait();
	if (!e || !e->saveError.empty()) {
		co_yield Done(Error{ErrorCode::Failed, std::format("{} could not be written: {}", path.string(), e ? e->saveError : "the document was closed meanwhile")});
		co_return;
	}
	co_yield Done(RemoteDocument(size_t(std::ranges::find(m_editors, serial, &Editor::serial) - m_editors.begin())));
}

remote::Task DawApp::RemoteExport(ExportOptions options, bool overwrite) {
	const std::string extension = options.raw ? ".pcm" : ".wav";
	if (options.path.extension() != extension)
		options.path += extension;
	if (const auto problem = remote::CheckOutputPath(options.path, overwrite || options.stems)) {
		co_yield Done(*problem);
		co_return;
	}
	if (options.stems && !overwrite) { // un fichier par piste : « nom - piste.wav »
		std::error_code ec;
		const std::string prefix = options.path.stem().string() + " - ";
		for (const auto &entry : std::filesystem::directory_iterator(options.path.parent_path(), ec))
			if (entry.path().filename().string().starts_with(prefix) && entry.path().extension() == extension) {
				co_yield Done(Error{ErrorCode::Refused, std::format("{} exists; choose another name or pass \"overwrite\": true", entry.path().string())});
				co_return;
			}
	}
	if (m_exportProgress) {
		co_yield Done(Error{ErrorCode::Refused, "an export is already running"});
		co_return;
	}
	m_exportStop = {};
	m_exportProgress = std::make_shared<std::atomic<float>>(0.f);
	++m_structure;
	const auto done = Background(m_inbox, [snapshot = E().doc.Snapshot(), options, stop = m_exportStop.get_token(), progress = m_exportProgress] { return ExportProject(*snapshot, options, stop, progress.get()); });
	while (!*done)
		co_yield Wait();
	m_exportProgress.reset();
	++m_structure;
	if (!**done) {
		co_yield Done(Error{ErrorCode::Failed, std::format("the export failed: {}", (*done)->Error())});
		co_return;
	}
	const ExportReport &report = ***done;
	const bool clipped = report.peak > 1.f && options.format != audio::SampleFormat::Float32;
	co_yield Done(Object({{"files", remote::List(report.files, [](const std::filesystem::path &f) { return remote::Value(f.string()); })},
						  {"seconds", report.seconds},
						  {"peak_db", std::round(audio::ToDb(report.peak) * 10.f) / 10.f},
						  {"clipped", clipped}}));
}

void DawApp::RemoteDocuments(remote::Api &api) {
	const auto index = [] { return remote::Int("index", "Rank given by document.list. Default: the current document").AtLeast(0); };
	const auto missing = [](int64_t i) { return Error{ErrorCode::NotFound, std::format("no document {}; see document.list", i)}; };

	api.Read("document.list", "Lists the open projects.", {}, [this](const Args &) -> Reply {
		Json out = dataio::Node::MakeArray();
		for (size_t i = 0; i < m_editors.size(); ++i)
			out->Push(RemoteDocument(i));
		return Object({{"documents", out}, {"recent_files", remote::Strings(m_settings.recent)}});
	});
	api.Change("document.new", "Opens a new unsaved project, which becomes the current one.",
			   {remote::Text("content", "'template': a piano track, a beat track and three drum rows; 'empty': nothing but the master channel; 'demo': the complete demonstration song").OneOf({"template", "empty", "demo"}).Default("template")},
			   [this](const Args &a) -> Reply {
				   const std::string content = a.Str("content");
				   AddEditor(content == "empty" ? Project() : content == "demo" ? MakeDemo() : MakeTemplate());
				   return RemoteDocument(m_current);
			   });
	api.Change("document.open", "Opens a project file (.sounddb), or shows it if it is already open.", {remote::Text("path", "Absolute path").Required()}, [this](const Args &a) -> Reply {
		const std::filesystem::path path = a.Str("path");
		if (const auto problem = CheckInputPath(path))
			return *problem;
		if (path.extension() != kProjectExtension)
			return Error{ErrorCode::InvalidParams, std::format("a project file ends with {}; use sample.import for a sound", kProjectExtension)};
		return RemoteOpen(path);
	});
	api.Change("document.save", "Saves the current project and returns once the file is written.",
			   {remote::Text("path", "Absolute path of the file (.sounddb). Default: the file of the project"), remote::Flag("overwrite", "Replace another existing file").Default(false)},
			   [this](const Args &a) -> Reply { return RemoteSave(a.Str("path"), a.Bool("overwrite")); });
	api.Change("document.close", "Closes a project. Refused if it has unsaved changes, unless 'discard' is true.", {index(), remote::Flag("discard", "Lose the unsaved changes").Default(false)}, [this, missing](const Args &a) -> Reply {
		const auto i = size_t(a.Int("index", int64_t(m_current)));
		if (i >= m_editors.size())
			return missing(int64_t(i));
		if (m_editors[i]->saving)
			return Error{ErrorCode::Refused, "this document is being saved; try again"};
		if (m_editors[i]->doc.Dirty() && !a.Bool("discard"))
			return Error{ErrorCode::Refused, "this document has unsaved changes: call document.save, or pass \"discard\": true to lose them"};
		m_quitting = false;
		if (m_dialog == Dialog::Unsaved)
			ShowDialog(Dialog::None);
		CloseEditor(i);
		return RemoteDocument(m_current);
	});
	api.Change("document.select", "Makes a project the current one.", {index().Required()}, [this, missing](const Args &a) -> Reply {
		if (size_t(a.Int("index")) >= m_editors.size())
			return missing(a.Int("index"));
		SelectEditor(size_t(a.Int("index")));
		return RemoteDocument(m_current);
	});
	api.Change("document.undo", "Undoes the last changes of the current project, whoever made them.", {remote::Int("count", "Number of steps").Between(1, 200).Default(1)}, [this](const Args &a) -> Reply {
		m_pending = {};
		int64_t done = 0;
		while (done < a.Int("count") && E().doc.Undo())
			++done;
		Sync(E());
		return Object({{"undone", done}, {"document", RemoteDocument(m_current)}});
	});
	api.Change("document.redo", "Redoes undone changes.", {remote::Int("count", "Number of steps").Between(1, 200).Default(1)}, [this](const Args &a) -> Reply {
		int64_t done = 0;
		while (done < a.Int("count") && E().doc.Redo())
			++done;
		Sync(E());
		return Object({{"redone", done}, {"document", RemoteDocument(m_current)}});
	});
	api.Change("document.export", "Renders the current project to a WAV file (or raw PCM) and returns the files with their peak level. Takes several seconds for a long song.",
			   {remote::Text("path", "Absolute path of the file; with 'stems', files are named '<name> - <track>.wav'").Required(), remote::Text("format", "Sample format").OneOf({"pcm16", "pcm24", "float32"}).Default("pcm24"),
				remote::Int("sample_rate", "Sampling rate in Hz").Between(8000, 192000).Default(48000), remote::Flag("stems", "One file per track instead of one mix").Default(false),
				remote::Flag("loop_only", "Render the loop range only").Default(false), remote::Flag("limiter", "Apply the safety limiter (-0.2 dBFS)").Default(false),
				remote::Flag("raw", "Raw PCM without a header").Default(false), remote::Number("tail", "Longest reverberation tail kept after the end, in seconds").Between(0, 60).Default(6),
				remote::Number("gain_db", "Extra gain on the rendered mix, in dB (before encoding)").Between(-48, 48).Default(0),
				remote::Flag("overwrite", "Replace existing files").Default(false)},
			   [this](const Args &a) -> Reply {
				   ExportOptions o;
				   o.path = a.Str("path");
				   const std::string format = a.Str("format");
				   o.format = format == "pcm16" ? audio::SampleFormat::Pcm16 : format == "float32" ? audio::SampleFormat::Float32 : audio::SampleFormat::Pcm24;
				   o.sampleRate = int(a.Int("sample_rate"));
				   o.stems = a.Bool("stems");
				   o.loopOnly = a.Bool("loop_only");
				   o.safetyLimiter = a.Bool("limiter");
				   o.raw = a.Bool("raw");
				   o.tailSeconds = a.Number("tail");
				   o.gainDb = a.Number("gain_db");
				   return RemoteExport(std::move(o), a.Bool("overwrite"));
			   });
}

// ── Interface ───────────────────────────────────────────────────────────────

Json DawApp::RemoteState() {
	static constexpr std::array<std::string_view, 8> kDialogs = {"", "rename", "unsaved", "export", "audio", "shortcuts", "guide", "about"};
	const Editor &e = E();
	std::vector<std::string> panels;
	for (const ui::DockTab &t : m_dock.catalog)
		if (m_dock.Shown(t.id))
			panels.push_back(t.id);
	Json out = Object({{"document", RemoteDocument(m_current)}, {"document_count", m_editors.size()}, {"transport", RemoteTransportState()}, {"visible_panels", remote::Strings(panels)}, {"selected_track", e.track}});
	if (e.clip != 0)
		remote::Put(out, "selected_clip", e.clip);
	if (e.inspectChannel)
		remote::Put(out, "selected_channel", e.channel);
	if (m_dialog != Dialog::None)
		remote::Put(out, "dialog", kDialogs[size_t(m_dialog)]);
	if (m_time < m_messageUntil)
		remote::Put(out, "message", Object({{"text", m_message}, {"warning", m_messageWarning}}));
	remote::Put(out, "language", m_settings.language.empty() ? std::string(i18n::CurrentLanguage()) : m_settings.language);
	return out;
}

void DawApp::RemoteInterface(remote::Api &api) {
	std::vector<std::string> panels;
	for (const char *id : {"song", "beat", "pianoroll", "automation", "mixer", "analysis", "plugins", "browser", "inspector"})
		panels.emplace_back(id);

	api.Read("app.state", "Current document, playback, visible panels, selection, open dialog and last message.", {}, [this](const Args &) -> Reply { return RemoteState(); });
	api.Change("app.quit", "Quits the application. Refused if a project has unsaved changes, unless 'discard' is true.", {remote::Flag("discard", "Lose the unsaved changes").Default(false)}, [this](const Args &a) -> Reply {
		std::vector<std::string> unsaved;
		for (const auto &e : m_editors)
			if (e->doc.Dirty())
				unsaved.push_back(TitleOf(*e));
		if (!unsaved.empty() && !a.Bool("discard"))
			return Error{ErrorCode::Refused, "some documents have unsaved changes: save them, or pass \"discard\": true to lose them", Object({{"unsaved", remote::Strings(unsaved)}})};
		m_inbox->Post([this] { RequestQuit(); });
		return Object({{"quitting", true}});
	});
	api.Read("actions.list", "Lists the commands of the menus, with their visible name and keyboard shortcut.", {}, [this](const Args &) -> Reply {
		return Object({{"actions", remote::List(m_actions, [this](const Action &action) {
							Json out = Object({{"id", action.id}, {"label", T(std::format("daw.action.{}", action.id))}});
							if (const ui::KeyMap::Binding *b = m_keymap.Find(action.id); b && b->chord.Valid())
								remote::Put(out, "shortcut", b->chord.ToString());
							if (const auto it = std::ranges::find(kReplaced, action.id, &std::pair<std::string_view, std::string_view>::first); it != kReplaced.end())
								remote::Put(out, "use_instead", it->second);
							return out;
						})}});
	});
	api.Change("actions.run", "Runs a command of actions.list, as if chosen in the menus. Editing commands act on the selection of the panel used last.", {remote::Text("action", "Id of the command").Required()}, [this](const Args &a) -> Reply {
		const std::string id = a.Str("action");
		if (std::ranges::find(m_actions, id, &Action::id) == m_actions.end()) {
			std::vector<std::string> known;
			for (const Action &action : m_actions)
				known.push_back(action.id);
			return Error{ErrorCode::NotFound, std::format("no action '{}'", id), Object({{"closest", remote::Strings(remote::Closest(id, known))}})};
		}
		if (const auto it = std::ranges::find(kReplaced, id, &std::pair<std::string_view, std::string_view>::first); it != kReplaced.end())
			return Error{ErrorCode::Refused, std::format("this command opens a dialog made for the user: call {}", it->second)};
		if (id == "save" && E().doc.path.empty())
			return Error{ErrorCode::Refused, "this document has no file yet: call document.save with a path"};
		if (id == "close" && E().doc.Dirty())
			return Error{ErrorCode::Refused, "this document has unsaved changes: call document.close"};
		if (id == "remote")
			return Error{ErrorCode::Refused, "only the user can close the remote access"};
		Run(id);
		return RemoteAfter(2, [this] { return RemoteState(); });
	});
	api.Change("panels.show", "Brings a panel to the front.", {remote::Text("panel", "Panel").OneOf(std::move(panels)).Required()}, [this](const Args &a) -> Reply {
		ShowPanel(a.Str("panel"));
		return RemoteAfter(2, [this] { return RemoteState(); });
	});
}

// ── Lecture ─────────────────────────────────────────────────────────────────

Json DawApp::RemoteTransportState() {
	const Project &p = P();
	const PlayScope::Mode mode = E().doc.scope.mode;
	return Object({{"playing", m_engine->Playing()},
				   {"position", std::round(m_engine->Tick() / double(kBeat) * 1000.0) / 1000.0},
				   {"scope", mode == PlayScope::Mode::Song ? "song" : mode == PlayScope::Mode::Beat ? "beat" : "clip"},
				   {"recording", m_recording},
				   {"tempo", p.Bpm()},
				   {"time_signature", std::format("{}/{}", p.beatsPerBar, p.beatUnit)},
				   {"loop", p.loop},
				   {"loop_start", ToBeats(p.loopStart)},
				   {"loop_end", ToBeats(p.loopEnd)},
				   {"metronome", m_settings.metronome}});
}

void DawApp::RemoteTransport(remote::Api &api) {
	const auto state = [this] { return RemoteTransportState(); };
	api.Read("transport.state", "Playback state; positions in beats.", {}, [state](const Args &) -> Reply { return state(); });
	api.Change("transport.play", "Starts playing the song, the pattern of a beat track, or a clip alone.",
			   {remote::Number("from", "Starting position in beats. Default: where it stopped").Between(0, kMaxBeat), remote::Int("beat", "Beat track to play alone, in a loop"), remote::Int("clip", "Clip of notes to play alone, in a loop")},
			   [this, state](const Args &a) -> Reply {
				   PlayScope::Mode mode = PlayScope::Mode::Song;
				   if (a.Has("beat")) {
					   const Track *t = P().FindTrack(Id(a.Int("beat")));
					   if (!t || t->kind != TrackKind::Beat)
						   return Error{ErrorCode::NotFound, std::format("no beat track {}", a.Int("beat"))};
					   E().beat = t->id;
					   mode = PlayScope::Mode::Beat;
				   } else if (a.Has("clip")) {
					   Track *owner = nullptr;
					   if (!P().FindClip(Id(a.Int("clip")), &owner) || owner->kind != TrackKind::Instrument)
						   return Error{ErrorCode::NotFound, std::format("no clip of notes {}", a.Int("clip"))};
					   E().noteClip = Id(a.Int("clip"));
					   mode = PlayScope::Mode::Clip;
				   }
				   SetScope(mode);
				   if (a.Has("from"))
					   SeekTo(a.Number("from") * double(kBeat));
				   Play();
				   return RemoteAfter(3, state);
			   });
	api.Change("transport.stop", "Stops playing and goes back to where it started; ends a recording.", {remote::Flag("rewind", "Go back to the beginning of the song").Default(false)}, [this, state](const Args &a) -> Reply {
		if (m_engine->Playing() || m_recording)
			Stop();
		if (a.Bool("rewind"))
			SeekTo(0.0);
		return RemoteAfter(3, state);
	});
	api.Change("transport.seek", "Moves the playhead.", {remote::Number("at", "Position in beats").Between(0, kMaxBeat).Required()}, [this, state](const Args &a) -> Reply {
		SeekTo(a.Number("at") * double(kBeat));
		return RemoteAfter(3, state);
	});
	api.Read("transport.levels", "Current levels of the mixer channels in dBFS (peak, rms; -120 is silence) and momentary loudness of the master in LUFS. Meaningful while playing.", {}, [this](const Args &) -> Reply {
		const auto db = [](float v) { return std::round(audio::ToDb(v) * 10.f) / 10.f; };
		return Object({{"playing", m_engine->Playing()},
					   {"position", std::round(m_engine->Tick() / double(kBeat) * 1000.0) / 1000.0},
					   {"loudness_lufs", std::round(m_engine->Lufs() * 10.f) / 10.f},
					   {"voices", m_engine->Voices()},
					   {"processor_load", std::round(m_engine->Load() * 100.f) / 100.f},
					   {"channels", remote::List(P().channels, [&](const ChannelState &c) {
							audio::Strip *strip = E().doc.plans.ChannelStrip(c.id);
							const audio::MeterReading r = strip ? strip->Meter().Read() : audio::MeterReading{};
							return Object({{"id", c.id}, {"name", c.id == kMaster ? std::string("master") : c.name}, {"peak_db", db(std::max(r.peakLeft, r.peakRight))}, {"rms_db", db(std::max(r.rmsLeft, r.rmsRight))}, {"clipped", r.clipped}});
						})}});
	});
}

// ── Catalogues ──────────────────────────────────────────────────────────────

remote::Task DawApp::RemotePrograms(std::filesystem::path path) {
	const auto opened = Background(m_inbox, [path] { return OpenSoundFont(path); });
	while (!*opened)
		co_yield Wait();
	const SoundFontFile &file = **opened;
	if (!file.font) {
		co_yield Done(Error{ErrorCode::Failed, std::format("{} could not be read: {}", path.string(), file.error)});
		co_return;
	}
	Json programs = dataio::Node::MakeArray();
	for (size_t i = 0; i < file.font->Presets().size(); ++i) {
		const audio::SoundFontPreset &p = file.font->Presets()[i];
		programs->Push(Object({{"program", i}, {"name", p.name}, {"midi_bank", p.bank}, {"midi_program", p.program}}));
	}
	co_yield Done(Object({{"title", file.Title()}, {"programs", programs}}));
}

void DawApp::RemoteCatalog(remote::Api &api) {
	const auto query = [] { return remote::Text("query", "Keep the entries whose id, name or category contains this text"); };
	const auto matches = [](const Args &a, std::initializer_list<std::string> texts) { return std::ranges::any_of(texts, [&](const std::string &t) { return Contains(t, a.Str("query")); }); };

	api.Read("catalog.presets", "Ready-made instruments for track.add and track.set_instrument.", {query()}, [this, matches](const Args &a) -> Reply {
		Json out = dataio::Node::MakeArray();
		for (const std::vector<Preset> *list : {&FactoryPresets(), static_cast<const std::vector<Preset> *>(&m_pluginPresets), static_cast<const std::vector<Preset> *>(&m_userPresets)})
			for (const Preset &p : *list) {
				const std::string name = p.factory ? T(p.name) : p.name, category = T(p.category);
				if (matches(a, {p.id, name, category}))
					out->Push(Object({{"id", p.id}, {"name", name}, {"category", category}, {"instrument", audio::InstrumentId(p.state.kind)}}));
			}
		return Object({{"presets", out}});
	});
	api.Read("catalog.instruments", "Types of instruments. Each can be shaped with its parameters (catalog.params).", {query()}, [matches](const Args &a) -> Reply {
		Json out = dataio::Node::MakeArray();
		for (const audio::InstrumentKind kind : audio::InstrumentKinds()) {
			const audio::NodeInfo info = audio::InstrumentInfo(kind);
			const std::string id(info.id), name = InstrumentText(id), category = CategoryText(id, info.category);
			if (info.available && matches(a, {id, name, category}))
				out->Push(Object({{"id", id}, {"name", name}, {"category", category}, {"sample_slots", info.samples}}));
		}
		return Object({{"instruments", out}});
	});
	api.Read("catalog.effects", "Types of effects for effect.add.", {query()}, [matches](const Args &a) -> Reply {
		Json out = dataio::Node::MakeArray();
		for (const audio::EffectKind kind : audio::EffectKinds()) {
			const audio::NodeInfo info = audio::EffectInfo(kind);
			const std::string id(info.id), name = EffectText(id), category = CategoryText(id, info.category);
			if (info.available && matches(a, {id, name, category}))
				out->Push(Object({{"id", id}, {"name", name}, {"category", category}, {"sample_slots", info.samples}}));
		}
		return Object({{"effects", out}});
	});
	api.Read("catalog.params", "Parameters of a type of instrument or effect: range, unit, choices, default.", {remote::Text("instrument", "Id given by catalog.instruments"), remote::Text("effect", "Id given by catalog.effects")}, [](const Args &a) -> Reply {
		audio::InstrumentKind instrument{};
		audio::EffectKind effect{};
		const bool sound = a.Has("instrument");
		const std::string id = a.Str(sound ? "instrument" : "effect");
		if (sound ? !audio::InstrumentFromId(id, instrument) : !audio::EffectFromId(id, effect))
			return Error{ErrorCode::NotFound, a.Has("instrument") || a.Has("effect") ? std::format("unknown type '{}'", id) : "give 'instrument' or 'effect'"};
		return Object({{"type", id}, {"params", remote::List(sound ? audio::InstrumentParams(instrument) : audio::EffectParams(effect), [&](const audio::ParamInfo &i) {
							Json out = ParamInfoJson(i);
							remote::Put(out, "name", ParamText(id, i.id));
							return out;
						})}});
	});
	api.Read("catalog.soundfonts", "SoundFont banks known by the application. Their programs can play a track: see 'soundfont' in track.add.", {}, [this](const Args &) -> Reply {
		Json out = dataio::Node::MakeArray();
		for (const SoundFontFile &f : m_soundFonts)
			if (f.font)
				out->Push(Object({{"path", f.path.string()}, {"title", f.Title()}, {"program_count", f.font->Presets().size()}}));
		return Object({{"soundfonts", out}});
	});
	api.Read("catalog.soundfont", "Programs of a SoundFont bank (.sf2).", {remote::Text("path", "Absolute path").Required()}, [this](const Args &a) -> Reply {
		if (const auto problem = CheckInputPath(a.Str("path")))
			return *problem;
		return RemotePrograms(a.Str("path"));
	});
	api.Change("sample.import", "Decodes a sound file (WAV, OGG, MP3, FLAC) into the current project and returns its id, for clip.add on an audio track or sample.assign.", {remote::Text("path", "Absolute path").Required()}, [this](const Args &a) -> Reply {
		const std::filesystem::path path = a.Str("path");
		if (const auto problem = CheckInputPath(path))
			return *problem;
		if (IsSoundFont(path))
			return Error{ErrorCode::InvalidParams, "a SoundFont is not imported: pass it as 'soundfont' to track.add"};
		return RemoteImport(path);
	});
}

remote::Task DawApp::RemoteImport(std::filesystem::path path) {
	const uint64_t serial = E().serial;
	const auto loaded = Background(m_inbox, [path] { return LoadSample(path); });
	while (!*loaded)
		co_yield Wait();
	if (!**loaded) {
		co_yield Done(Error{ErrorCode::Failed, std::format("{} could not be read: {}", path.string(), (*loaded)->Error())});
		co_return;
	}
	if (E().serial != serial) {
		co_yield Done(kOtherDocument);
		co_return;
	}
	++m_libraryVersion;
	co_yield remote::Step(RemoteEdit("import", [&](Project &p) -> Outcome {
		const Id id = p.AddSample(std::move(***loaded));
		return Ok(SampleJson(id, *p.FindSample(id)));
	}));
}

remote::Task DawApp::RemoteWithProgram(RemoteVoice voice, std::string_view label, std::function<Outcome(Project &, const RemoteVoice &)> change) {
	const uint64_t serial = E().serial;
	const auto loaded = Background(m_inbox, [path = voice.font, program = voice.program]() -> Result<Sample, std::string> {
		const SoundFontFile file = OpenSoundFont(path);
		if (!file.font)
			return Err(file.error);
		if (program >= file.font->Presets().size())
			return Err(std::format("no program {} (the bank has {})", program, file.font->Presets().size()));
		return LoadProgram(*file.font, program);
	});
	while (!*loaded)
		co_yield Wait();
	if (!**loaded) {
		co_yield Done(Error{ErrorCode::Failed, std::format("{}: {}", voice.font.string(), (*loaded)->Error())});
		co_return;
	}
	if (E().serial != serial) {
		co_yield Done(kOtherDocument);
		co_return;
	}
	++m_libraryVersion;
	co_yield remote::Step(RemoteEdit(label, [&](Project &p) -> Outcome {
		if (voice.name.empty())
			voice.name = (***loaded).name;
		voice.state.samples.Set(0, p.AddSample(std::move(***loaded)));
		return change(p, voice);
	}));
}

} // namespace daw
