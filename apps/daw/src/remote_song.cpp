// remote_song.cpp — API JSON : morceau, pistes, extraits, réglages et mixage.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>

#include "daw/remote_json.hpp"

namespace daw {

using remote::Args;
using remote::Error;
using remote::ErrorCode;
using remote::Json;
using remote::Object;
using remote::Outcome;
using remote::Param;
using remote::Reply;

namespace {

Error Missing(std::string_view what, int64_t id) { return {ErrorCode::NotFound, std::format("no {} {} in the current document; see project.get", what, id)}; }
Error Invalid(std::string message) { return {ErrorCode::InvalidParams, std::move(message)}; }
Id ToId(const Args &a, std::string_view name) { return a.Int(name) >= 0 && a.Int(name) < int64_t(UINT32_MAX) ? Id(a.Int(name)) : UINT32_MAX; }

std::vector<Param> Join(std::vector<Param> a, std::vector<Param> b) {
	a.insert(a.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end()));
	return a;
}

/// Réglages de tranche acceptés par track.set et channel.set.
std::vector<Param> StripParams() {
	return {remote::Anything("volume", "Volume: linear gain (1 is 0 dB) or a text such as \"-6 dB\""), remote::Anything("pan", "From -1 (left) to 1 (right), or a text such as \"30 L\""), remote::Flag("mute", "Silence it"), remote::Flag("solo", "Hear it alone")};
}

std::optional<Error> ReadStrip(Values &strip, const Args &a) {
	const auto infos = audio::Strip::Infos();
	for (const auto &[name, slot] : {std::pair{"volume", audio::Strip::kVolume}, {"pan", audio::Strip::kPan}, {"mute", audio::Strip::kMute}, {"solo", audio::Strip::kSolo}})
		if (a.Has(name)) {
			const auto v = ReadParam(infos[slot], a.Node(name), strip[slot]);
			if (!v)
				return v.Error();
			strip[slot] = *v;
		}
	return std::nullopt;
}

/// Réglages donnés par identifiant : `{"cutoff": "2 kHz"}`.
std::optional<Error> ReadParams(std::span<const audio::ParamInfo> infos, Values &values, const Json &fields) {
	for (const auto &[key, value] : fields->AsObject()) {
		const int i = FindParam(infos, key.CStr());
		if (i < 0) {
			std::vector<std::string> known;
			for (const audio::ParamInfo &info : infos)
				known.emplace_back(info.id);
			Error error = Invalid(std::format("no parameter '{}'; see catalog.params", key.CStr()));
			error.data = Object({{"closest", remote::Strings(remote::Closest(key.CStr(), known))}});
			return error;
		}
		const auto v = ReadParam(infos[size_t(i)], value, values[size_t(i)]);
		if (!v)
			return v.Error();
		values[size_t(i)] = *v;
	}
	return std::nullopt;
}

std::optional<Error> ReadColor(std::string &color, const Args &a) {
	if (!a.Has("color"))
		return std::nullopt;
	if (!sdl3::Color::FromName(a.Str("color"))) {
		Error error = Invalid(std::format("unknown color '{}'; use a CSS color name", a.Str("color")));
		error.data = Object({{"suggestions", remote::List(TrackColors(), [](std::string_view c) { return remote::Value(c); })}});
		return error;
	}
	color = a.Str("color");
	return std::nullopt;
}

Param ColorParam() { return remote::Text("color", "CSS color name, such as DodgerBlue"); }

/// Les notes qui dépassent allongent l'extrait jusqu'à la mesure suivante, comme dans le piano roll.
void Contain(const Project &p, const Track &t, Clip &c) {
	int64_t end = 0;
	for (const Note &n : c.notes)
		end = std::max(end, n.start + n.length);
	const int64_t bar = std::max<int64_t>(1, p.BarTicks());
	if (t.place == Place::Song && end > c.length)
		c.length = (end + bar - 1) / bar * bar;
}

std::optional<Error> ReadBeat(Project &p, Track &t, const Args &a) {
	if (!a.Has("steps") && !a.Has("step_length"))
		return std::nullopt;
	if (t.kind != TrackKind::Beat)
		return Invalid("'steps' and 'step_length' apply to beat tracks");
	if (a.Has("steps"))
		t.steps = int(a.Int("steps"));
	if (a.Has("step_length"))
		t.stepTicks = std::clamp<int64_t>(ToTicks(a.Number("step_length")), 1, kBeat * 4);
	for (Track &row : p.tracks)
		if (row.place == Place::Beat)
			if (Clip *c = p.Pattern(row, t.id, false))
				c->length = t.PatternLength();
	return std::nullopt;
}

std::optional<Error> ReadRoute(const Project &p, Track &t, const Args &a) {
	if (!a.Has("channel"))
		return std::nullopt;
	if (t.kind == TrackKind::Automation)
		return Invalid("an automation track has no output channel");
	if (!p.FindChannel(ToId(a, "channel")))
		return Missing("channel", a.Int("channel"));
	t.channel = ToId(a, "channel");
	return std::nullopt;
}

std::optional<Error> ReadTarget(Project &p, Track &t, const Args &a) {
	if (!a.Has("target"))
		return std::nullopt;
	if (t.kind != TrackKind::Automation)
		return Invalid("'target' applies to automation tracks");
	const auto target = ParseTargetPath(a.Str("target"));
	const audio::ParamInfo *info = target ? p.Resolve(*target).second : nullptr;
	if (!info)
		return Error{ErrorCode::NotFound, std::format("no parameter '{}'; paths look like \"track:3/volume\", see param.list", a.Str("target"))};
	t.target = *target;
	for (Clip &c : t.clips) // une courbe reprise reste dans les bornes du nouveau réglage
		for (Point &q : c.points)
			q.value = audio::ClampParam(*info, q.value);
	return std::nullopt;
}

} // namespace

// ── Pistes ──────────────────────────────────────────────────────────────────

Result<DawApp::RemoteVoice, Error> DawApp::FindVoice(const Args &a) {
	if (int(a.Has("preset")) + int(a.Has("instrument")) + int(a.Has("soundfont")) > 1)
		return Err(Invalid("give only one of 'preset', 'instrument' and 'soundfont'"));
	RemoteVoice voice;
	if (a.Has("preset")) {
		const std::string id = a.Str("preset");
		std::vector<std::string> known;
		const Preset *found = nullptr;
		for (const std::vector<Preset> *list : {&FactoryPresets(), static_cast<const std::vector<Preset> *>(&m_pluginPresets), static_cast<const std::vector<Preset> *>(&m_userPresets)})
			for (const Preset &p : *list) {
				known.push_back(p.id);
				if (!found && (p.id == id || p.id == "factory/" + id))
					found = &p;
			}
		if (!found)
			return Err(Error{ErrorCode::NotFound, std::format("no preset '{}'; see catalog.presets", id), Object({{"closest", remote::Strings(remote::Closest(id, known))}})});
		voice.state = found->state;
		voice.name = found->factory ? T(found->name) : found->name;
		voice.font = found->soundFont;
	} else if (a.Has("instrument")) {
		audio::InstrumentKind kind{};
		if (!audio::InstrumentFromId(a.Str("instrument"), kind) || !audio::InstrumentInfo(kind).available)
			return Err(Error{ErrorCode::NotFound, std::format("no instrument '{}'; see catalog.instruments", a.Str("instrument"))});
		voice.state = MakeInstrumentState(kind);
		voice.name = InstrumentText(a.Str("instrument"));
	} else if (a.Has("soundfont")) {
		voice.font = a.Str("soundfont");
		std::error_code ec;
		if (!voice.font.is_absolute() || !std::filesystem::is_regular_file(voice.font, ec))
			return Err(Error{ErrorCode::NotFound, std::format("'soundfont' must be the absolute path of an existing file: {}", voice.font.string())});
		voice.program = size_t(a.Int("program"));
		voice.state = ProgramState(0);
	} else {
		voice.state = FactoryState(a.Str("place") == "beat" ? "kick" : "electric_piano");
	}
	if (a.Has("params"))
		if (const auto problem = ReadParams(audio::InstrumentParams(voice.state.kind), voice.state.values, a.Node("params")))
			return Err(*problem);
	return Ok(std::move(voice));
}

void DawApp::RemoteTracks(remote::Api &api) {
	const auto voiceParams = [] {
		return std::vector<Param>{remote::Text("preset", "Id given by catalog.presets"), remote::Text("instrument", "Id given by catalog.instruments, with its default settings"), remote::Text("soundfont", "Absolute path of a .sf2 bank"),
								  remote::Int("program", "Rank of the program in the bank (catalog.soundfont)").AtLeast(0).Default(0), remote::Fields("params", "Settings changed from the preset, by parameter id: {\"cutoff\": \"2 kHz\"}")};
	};
	const auto beatParams = [] {
		return std::vector<Param>{remote::Int("steps", "Beat tracks: number of steps of the pattern").Between(1, kMaxSteps), remote::Number("step_length", "Beat tracks: length of a step in beats (0.25 is a sixteenth note)").Between(1.0 / double(kBeat), 4)};
	};
	const auto track = [] { return remote::Int("track", "Id of the track").Required(); };

	api.Read("project.get", "The whole song: tempo, signature, loop, tracks, mixer channels and sounds. clip.get gives the notes and curves.", {remote::Flag("clips", "List the clips of each track, without their content").Default(true)}, [this](const Args &a) -> Reply {
		const Project &p = P();
		return Object({{"title", p.title},
					   {"tempo", p.Bpm()},
					   {"beats_per_bar", p.beatsPerBar},
					   {"beat_unit", p.beatUnit},
					   {"bar_length", ToBeats(p.BarTicks())},
					   {"length", ToBeats(p.Length())},
					   {"seconds", std::round(p.Seconds(p.Length()) * 100.0) / 100.0},
					   {"loop", p.loop},
					   {"loop_start", ToBeats(p.loopStart)},
					   {"loop_end", ToBeats(p.loopEnd)},
					   {"tracks", remote::List(p.tracks, [&](const Track &t) { return TrackJson(p, t, a.Bool("clips")); })},
					   {"channels", remote::List(p.channels, [&](const ChannelState &c) { return ChannelJson(p, c); })},
					   {"samples", remote::List(p.samples, [](const auto &entry) { return SampleJson(entry.first, entry.second); })}});
	});
	api.Change("project.set", "Changes the settings of the song.",
			   {remote::Text("title", "Title"), remote::Number("tempo", "Quarter notes per minute").Between(20, 400), remote::Int("beats_per_bar", "Upper number of the time signature").Between(1, 16), remote::Int("beat_unit", "Lower number of the time signature: 2, 4, 8 or 16"),
				remote::Flag("loop", "Play the loop range in a loop"), remote::Number("loop_start", "Start of the loop range, in beats").Between(0, kMaxBeat), remote::Number("loop_end", "End of the loop range").Between(0, kMaxBeat)},
			   [this](const Args &a) -> Reply {
				   const bool signature = a.Has("beats_per_bar") || a.Has("beat_unit"), loop = a.Has("loop") || a.Has("loop_start") || a.Has("loop_end");
				   auto done = RemoteEdit(signature ? "signature" : loop ? "loop" : a.Has("tempo") ? "param" : "rename", [&](Project &p) -> Outcome {
					   p.title = a.Str("title", p.title);
					   p.transport[audio::Plan::kBpm] = a.Float("tempo", p.Bpm());
					   p.beatsPerBar = int(a.Int("beats_per_bar", p.beatsPerBar));
					   p.beatUnit = int(a.Int("beat_unit", p.beatUnit));
					   if (p.beatUnit != 2 && p.beatUnit != 4 && p.beatUnit != 8 && p.beatUnit != 16)
						   return Err(Invalid("'beat_unit' is 2, 4, 8 or 16"));
					   p.loop = a.Bool("loop", p.loop);
					   if (a.Has("loop_start"))
						   p.loopStart = ToTicks(a.Number("loop_start"));
					   if (a.Has("loop_end"))
						   p.loopEnd = ToTicks(a.Number("loop_end"));
					   if (p.loopEnd <= p.loopStart)
						   return Err(Invalid("the loop must end after its start"));
					   return Ok(Object());
				   });
				   if (!done)
					   return done;
				   return RemoteTransportState();
			   });

	api.Read("track.get", "One track with the list of its clips.", {track()}, [this](const Args &a) -> Reply {
		const Track *t = P().FindTrack(ToId(a, "track"));
		return t ? Reply(TrackJson(P(), *t, true)) : Reply(Missing("track", a.Int("track")));
	});
	api.Change("track.add", "Adds a track and returns it. An instrument track takes its sound from 'preset', 'instrument' or 'soundfont' (default: an electric piano, or a kick for a row of the beats).",
			   Join(Join({remote::Text("kind", "Kind of track").OneOf({"instrument", "audio", "automation", "beat"}).Required(), remote::Text("place", "'song', or 'beat' for a row of the beat patterns (instruments only)").OneOf({"song", "beat"}).Default("song"), remote::Text("name", "Name. Default: the name of the sound"), ColorParam(),
						  remote::Int("channel", "Mixer channel it goes to. Default: 0, the master"), remote::Text("target", "Automation tracks: path of the parameter to move, such as \"instrument:3/cutoff\"")},
						 voiceParams()),
					Join(beatParams(), StripParams())),
			   [this](const Args &a) -> Reply {
				   const std::string kindName = a.Str("kind");
				   const TrackKind kind = kindName == "audio" ? TrackKind::Audio : kindName == "automation" ? TrackKind::Automation : kindName == "beat" ? TrackKind::Beat : TrackKind::Instrument;
				   const Place place = a.Str("place") == "beat" ? Place::Beat : Place::Song;
				   if (place == Place::Beat && kind != TrackKind::Instrument)
					   return Invalid("only instrument tracks can be rows of the beats");
				   if (kind != TrackKind::Instrument && (a.Has("preset") || a.Has("instrument") || a.Has("soundfont") || a.Has("params")))
					   return Invalid("only instrument tracks have a sound");
				   if (kind == TrackKind::Automation && !a.Has("target"))
					   return Invalid("an automation track needs a 'target'");
				   const auto add = [this, a, kind, place](Project &p, const RemoteVoice &voice) -> Outcome {
					   std::string name = a.Str("name", voice.name);
					   if (name.empty())
						   name = std::format("{} {}", T(std::format("daw.track.{}", TrackKindId(kind))), std::ranges::count(p.tracks, kind, &Track::kind) + 1);
					   Track &t = p.AddTrack(kind, place, std::move(name));
					   if (kind == TrackKind::Instrument)
						   t.instrument = voice.state;
					   if (const auto problem = ReadColor(t.color, a))
						   return Err(*problem);
					   if (const auto problem = ReadRoute(p, t, a))
						   return Err(*problem);
					   if (const auto problem = ReadBeat(p, t, a))
						   return Err(*problem);
					   if (const auto problem = ReadTarget(p, t, a))
						   return Err(*problem);
					   if (kind == TrackKind::Automation && !a.Has("name"))
						   t.name = TargetName(t.target);
					   if (const auto problem = ReadStrip(t.strip, a))
						   return Err(*problem);
					   E().track = t.id;
					   if (kind == TrackKind::Beat)
						   E().beat = t.id;
					   E().inspectChannel = false;
					   return Ok(TrackJson(p, t, true));
				   };
				   if (kind != TrackKind::Instrument)
					   return RemoteEdit("add.track", [&](Project &p) { return add(p, {}); });
				   auto voice = FindVoice(a);
				   if (!voice)
					   return voice.Error();
				   if (!voice->font.empty())
					   return RemoteWithProgram(std::move(*voice), "add.track", add);
				   return RemoteEdit("add.track", [&](Project &p) { return add(p, *voice); });
			   });
	api.Change("track.set", "Changes a track; what is not given is kept.",
			   Join(Join({track(), remote::Text("name", "Name"), ColorParam(), remote::Int("channel", "Mixer channel it goes to"), remote::Text("target", "Automation tracks: path of the parameter to move"),
						  remote::Anything("step_key", "Rows of the beats: key played by the steps, a MIDI number or a name")},
						 beatParams()),
					StripParams()),
			   [this](const Args &a) -> Reply {
				   const char *label = a.Has("steps") || a.Has("step_length") ? "beat.length" : a.Has("channel") ? "route" : a.Has("name") ? "rename" : a.Has("color") ? "color" : a.Has("target") ? "automation" : "param";
				   return RemoteEdit(label, [&](Project &p) -> Outcome {
					   Track *t = p.FindTrack(ToId(a, "track"));
					   if (!t)
						   return Err(Missing("track", a.Int("track")));
					   t->name = a.Str("name", t->name);
					   if (const auto problem = ReadColor(t->color, a))
						   return Err(*problem);
					   if (const auto problem = ReadRoute(p, *t, a))
						   return Err(*problem);
					   if (const auto problem = ReadBeat(p, *t, a))
						   return Err(*problem);
					   if (const auto problem = ReadTarget(p, *t, a))
						   return Err(*problem);
					   if (const auto problem = ReadStrip(t->strip, a))
						   return Err(*problem);
					   if (a.Has("step_key")) {
						   const auto note = ReadNote(remote::Array({0, 1, a.Node("step_key")}));
						   if (!note)
							   return Err(note.Error());
						   t->stepKey = note->key;
					   }
					   return Ok(TrackJson(p, *t, false));
				   });
			   });
	api.Change("track.set_instrument", "Replaces the sound of an instrument track.", Join({track()}, voiceParams()), [this](const Args &a) -> Reply {
		const Track *t = P().FindTrack(ToId(a, "track"));
		if (!t || t->kind != TrackKind::Instrument)
			return Missing("instrument track", a.Int("track"));
		if (!a.Has("preset") && !a.Has("instrument") && !a.Has("soundfont"))
			return Invalid("give 'preset', 'instrument' or 'soundfont'; param.set changes the current sound");
		auto voice = FindVoice(a);
		if (!voice)
			return voice.Error();
		const auto set = [id = t->id](Project &p, const RemoteVoice &v) -> Outcome {
			Track *found = p.FindTrack(id);
			if (!found)
				return Err(Missing("track", id));
			SampleSlots sounds = v.state.samples;
			const bool bank = v.state.kind == audio::InstrumentKind::SoundFont;
			if (sounds.ids.empty() && bank == (found->instrument.kind == audio::InstrumentKind::SoundFont)) // les sons chargés restent disponibles
				sounds = found->instrument.samples;
			found->instrument = v.state;
			found->instrument.samples = std::move(sounds);
			return Ok(TrackJson(p, *found, false));
		};
		if (!voice->font.empty())
			return RemoteWithProgram(std::move(*voice), "instrument", set);
		return RemoteEdit("instrument", [&](Project &p) { return set(p, *voice); });
	});
	api.Change("track.remove", "Removes a track with its clips; for a beat track, also its patterns.", {track()}, [this](const Args &a) -> Reply {
		return RemoteEdit("delete", [&](Project &p) -> Outcome {
			if (!p.FindTrack(ToId(a, "track")))
				return Err(Missing("track", a.Int("track")));
			p.RemoveTrack(ToId(a, "track"));
			return Ok(Object({{"removed", a.Int("track")}}));
		});
	});
	api.Change("track.duplicate", "Copies a track with its clips, just after it.", {track()}, [this](const Args &a) -> Reply {
		return RemoteEdit("duplicate", [&](Project &p) -> Outcome {
			const Id copy = p.DuplicateTrack(ToId(a, "track"));
			return copy ? Outcome(Ok(TrackJson(p, *p.FindTrack(copy), true))) : Outcome(Err(Missing("track", a.Int("track"))));
		});
	});
	api.Change("track.move", "Changes the rank of a track among those of the same place.", {track(), remote::Int("index", "New rank, from 0").AtLeast(0).Required()}, [this](const Args &a) -> Reply {
		return RemoteEdit("move.track", [&](Project &p) -> Outcome {
			const Track *t = p.FindTrack(ToId(a, "track"));
			if (!t)
				return Err(Missing("track", a.Int("track")));
			const Place place = t->place;
			const Id id = t->id;
			const std::vector<Id> order = p.TracksIn(place);
			const auto to = std::min<int64_t>(a.Int("index"), int64_t(order.size()) - 1);
			p.MoveTrack(id, int(to - (std::ranges::find(order, id) - order.begin())));
			return Ok(Object({{"order", remote::List(p.TracksIn(place), [](Id i) { return remote::Value(i); })}}));
		});
	});
	api.Change("track.select", "Selects a track, shown by the inspector and played by the keyboard.", {track()}, [this](const Args &a) -> Reply {
		if (!P().FindTrack(ToId(a, "track")))
			return Missing("track", a.Int("track"));
		SelectTrack(ToId(a, "track"));
		return Object({{"selected_track", E().track}});
	});
	api.Change("beat.set_steps", "Writes the pattern of one row for one beat track, replacing what it had. In a text, one character per step: X loud, x normal, o soft, . or - off (spaces and | are ignored).",
			   {remote::Int("row", "Row: a track whose place is 'beat'").Required(), remote::Int("beat", "Beat track. Default: the only one, or the one shown in the beat panel"), remote::Anything("steps", "Text such as \"X..x..x.\", or a list of velocities from 0 to 1").Required(), remote::Anything("key", "Key played. Default: the one of the row (step_key)")},
			   [this](const Args &a) -> Reply {
				   return RemoteEdit("steps", [&](Project &p) -> Outcome {
					   Track *row = p.FindTrack(ToId(a, "row"));
					   if (!row || row->place != Place::Beat)
						   return Err(Error{ErrorCode::NotFound, std::format("track {} is not a row of the beats; add one with track.add and \"place\": \"beat\"", a.Int("row"))});
					   Id beatId = a.Has("beat") ? ToId(a, "beat") : E().beat;
					   if (!a.Has("beat") && !p.FindTrack(beatId))
						   if (const auto it = std::ranges::find(p.tracks, TrackKind::Beat, &Track::kind); it != p.tracks.end())
							   beatId = it->id;
					   const Track *beat = p.FindTrack(beatId);
					   if (!beat || beat->kind != TrackKind::Beat)
						   return Err(Missing("beat track", a.Int("beat")));
					   int key = row->stepKey;
					   if (a.Has("key")) {
						   const auto note = ReadNote(remote::Array({0, 1, a.Node("key")}));
						   if (!note)
							   return Err(note.Error());
						   key = note->key;
					   }
					   const int64_t stepTicks = beat->stepTicks, length = beat->PatternLength();
					   auto notes = ReadSteps(a.Node("steps"), stepTicks, key);
					   if (!notes)
						   return Err(notes.Error());
					   if (!notes->empty() && notes->back().start >= length)
						   return Err(Invalid(std::format("this beat has {} steps; change it with track.set", beat->steps)));
					   Clip *pattern = p.Pattern(*row, beatId, true);
					   pattern->notes = std::move(*notes);
					   return Ok(ClipJson(p, *row, *pattern, true));
				   });
			   });
}

// ── Extraits ────────────────────────────────────────────────────────────────

void DawApp::RemoteClips(remote::Api &api) {
	const auto clip = [] { return remote::Int("clip", "Id of the clip").Required(); };
	const auto range = [] {
		return std::vector<Param>{remote::Number("from", "Only the notes that start at or after this position, in beats from the start of the clip").Between(0, kMaxBeat), remote::Number("to", "Only the notes that start before this position").Between(0, kMaxBeat), remote::Anything("low", "Lowest key concerned"), remote::Anything("high", "Highest key concerned")};
	};
	/// Notes visées par `from`, `to`, `low`, `high`.
	const auto chosen = [](const Args &a) -> Result<std::function<bool(const Note &)>, Error> {
		const auto key = [&](const char *name, int fallback) -> Result<int, Error> {
			if (!a.Has(name))
				return Ok(fallback);
			const auto note = ReadNote(remote::Array({0, 1, a.Node(name)}));
			return note ? Result<int, Error>(Ok(note->key)) : Err(note.Error());
		};
		const auto low = key("low", 0), high = key("high", 127);
		if (!low || !high)
			return Err(!low ? low.Error() : high.Error());
		return Ok(std::function<bool(const Note &)>([from = ToTicks(a.Number("from")), to = a.Has("to") ? ToTicks(a.Number("to")) : kMaxTick + 1, l = *low, h = *high](const Note &n) { return n.start >= from && n.start < to && n.key >= l && n.key <= h; }));
	};
	const auto notesOf = [](Project &p, const Args &a, Track **owner) -> Result<Clip *, Error> {
		Clip *c = p.FindClip(ToId(a, "clip"), owner);
		if (!c || (*owner)->kind != TrackKind::Instrument)
			return Err(Missing("clip of notes", a.Int("clip")));
		return Ok(c);
	};

	api.Read("clip.get", "One clip with its notes ([start, length, key, velocity]) or its curve ([at, value, shape]).", {clip()}, [this](const Args &a) -> Reply {
		Track *owner = nullptr;
		const Clip *c = P().FindClip(ToId(a, "clip"), &owner);
		return c ? Reply(ClipJson(P(), *owner, *c, true)) : Reply(Missing("clip", a.Int("clip")));
	});
	api.Change("clip.add", "Adds a clip to a track of the song and returns it. By default it is long enough for its notes, points or sound, and a beat clip plays the pattern once.", Join({remote::Int("track", "Id of the track").Required()}, ClipParams()), [this](const Args &a) -> Reply {
		return RemoteEdit("add.clip", [&](Project &p) -> Outcome {
			Track *t = p.FindTrack(ToId(a, "track"));
			if (!t)
				return Err(Missing("track", a.Int("track")));
			if (t->place == Place::Beat)
				return Err(Invalid("this track is a row of the beats: write its pattern with beat.set_steps"));
			if (t->kind == TrackKind::Audio && !a.Has("sample"))
				return Err(Invalid("a clip of an audio track needs a 'sample'"));
			Clip c;
			c.id = p.NewId();
			const int64_t bar = p.BarTicks();
			c.length = t->kind == TrackKind::Beat ? t->PatternLength() : t->kind == TrackKind::Automation ? bar * 4 : bar;
			if (const auto problem = ReadClip(p, *t, c, a))
				return Err(*problem);
			if (!a.Has("length"))
				Contain(p, *t, c);
			if (t->kind == TrackKind::Automation) {
				if (!a.Has("length") && !c.points.empty() && c.points.back().tick > c.length)
					c.length = (c.points.back().tick + bar - 1) / bar * bar;
				if (const auto [value, info] = p.Resolve(t->target); value && c.points.empty())
					c.points.push_back({0, *value, math::CurveKeyKind::Linear});
			}
			E().track = t->id;
			E().clip = c.id;
			Json out = ClipJson(p, *t, c, false);
			t->clips.push_back(std::move(c));
			return Ok(std::move(out));
		});
	});
	api.Change("clip.set", "Changes a clip; what is not given is kept. 'track' moves it to another track of the same kind.", Join({clip(), remote::Int("track", "Track to move it to")}, ClipParams()), [this](const Args &a) -> Reply {
		return RemoteEdit(a.Has("notes") ? "notes" : a.Has("points") ? "automation" : a.Has("start") || a.Has("track") ? "move.clip" : "clip", [&](Project &p) -> Outcome {
			Track *owner = nullptr;
			Clip *c = p.FindClip(ToId(a, "clip"), &owner);
			if (!c)
				return Err(Missing("clip", a.Int("clip")));
			if (const auto problem = ReadClip(p, *owner, *c, a))
				return Err(*problem);
			if (a.Has("notes") && !a.Has("length"))
				Contain(p, *owner, *c);
			if (a.Has("track") && ToId(a, "track") != owner->id) {
				Track *to = p.FindTrack(ToId(a, "track"));
				if (!to || to->kind != owner->kind || to->place != owner->place || owner->place != Place::Song)
					return Err(Invalid(std::format("a clip can only move to another track of kind '{}' of the song", TrackKindId(owner->kind))));
				Clip moved = std::move(*c);
				std::erase_if(owner->clips, [&](const Clip &x) { return &x == c; });
				if (const audio::ParamInfo *info = p.Resolve(to->target).second)
					for (Point &q : moved.points)
						q.value = audio::ClampParam(*info, q.value);
				to->clips.push_back(std::move(moved));
				owner = to;
				c = &to->clips.back();
			}
			return Ok(ClipJson(p, *owner, *c, false));
		});
	});
	api.Change("clip.remove", "Removes clips.", {remote::ArrayOf("clips", remote::Type::Int, "Ids of the clips").Required()}, [this](const Args &a) -> Reply {
		return RemoteEdit("delete", [&](Project &p) -> Outcome {
			for (const Json &id : a.Items("clips")) {
				Track *owner = nullptr;
				const Clip *c = p.FindClip(Id(id->AsInt()), &owner);
				if (!c)
					return Err(Missing("clip", id->AsInt()));
				std::erase_if(owner->clips, [&](const Clip &x) { return &x == c; });
			}
			return Ok(Object({{"removed", a.Items("clips").size()}}));
		});
	});
	api.Change("clip.split", "Cuts a clip in two.", {clip(), remote::Number("at", "Position of the cut, in beats from the start of the song").Between(0, kMaxBeat).Required()}, [this](const Args &a) -> Reply {
		return RemoteEdit("split", [&](Project &p) -> Outcome {
			Track *owner = nullptr;
			if (!p.FindClip(ToId(a, "clip"), &owner) || owner->place != Place::Song)
				return Err(Missing("clip", a.Int("clip")));
			const Id right = p.SplitClip(ToId(a, "clip"), ToTicks(a.Number("at")));
			if (right == 0)
				return Err(Invalid("the position is outside of the clip"));
			return Ok(Object({{"left", ClipJson(p, *owner, *p.FindClip(ToId(a, "clip")), false)}, {"right", ClipJson(p, *owner, *p.FindClip(right), false)}}));
		});
	});
	api.Change("clip.duplicate", "Copies a clip on the same track, one or several times in a row.",
			   {clip(), remote::Int("count", "Number of copies").Between(1, 256).Default(1), remote::Number("at", "Start of the first copy, in beats. Default: the end of the clip").Between(0, kMaxBeat), remote::Number("spacing", "Beats between the starts of two copies. Default: the length of the clip").Between(0, kMaxBeat)},
			   [this](const Args &a) -> Reply {
				   return RemoteEdit("duplicate", [&](Project &p) -> Outcome {
					   Track *owner = nullptr;
					   const Clip *source = p.FindClip(ToId(a, "clip"), &owner);
					   if (!source || owner->place != Place::Song)
						   return Err(Missing("clip", a.Int("clip")));
					   const Clip model = *source;
					   const int64_t first = a.Has("at") ? ToTicks(a.Number("at")) : model.End(), spacing = a.Has("spacing") ? ToTicks(a.Number("spacing")) : model.length;
					   if (first + spacing * (a.Int("count") - 1) > kMaxTick)
						   return Err(Invalid("the copies would go beyond the longest song"));
					   Json out = dataio::Node::MakeArray();
					   for (int64_t i = 0; i < a.Int("count"); ++i) {
						   Clip c = model;
						   c.id = p.NewId();
						   c.start = first + spacing * i;
						   out->Push(ClipJson(p, *owner, c, false));
						   owner->clips.push_back(std::move(c));
					   }
					   return Ok(Object({{"clips", out}}));
				   });
			   });
	api.Change("clip.open", "Shows a clip in its editor: piano roll, automation, beat or inspector.", {clip()}, [this](const Args &a) -> Reply {
		if (!E().ClipAt(ToId(a, "clip")))
			return Missing("clip", a.Int("clip"));
		OpenClip(ToId(a, "clip"));
		return RemoteAfter(2, [this] { return RemoteState(); });
	});
	api.Change("notes.add", "Adds notes to a clip of an instrument track; the clip grows if needed.", {clip(), remote::ArrayOf("notes", remote::Type::Any, "Notes [start, length, key, velocity, pan], positions in beats from the start of the clip; the key is a MIDI number or a name such as \"C#4\"").Required()}, [this, notesOf](const Args &a) -> Reply {
		return RemoteEdit("notes", [&](Project &p) -> Outcome {
			Track *owner = nullptr;
			auto c = notesOf(p, a, &owner);
			if (!c)
				return Err(c.Error());
			for (const Json &n : a.Items("notes")) {
				auto note = ReadNote(n);
				if (!note)
					return Err(note.Error());
				(*c)->notes.push_back(*note);
			}
			std::ranges::stable_sort((*c)->notes, {}, &Note::start);
			Contain(p, *owner, **c);
			return Ok(ClipJson(p, *owner, **c, false));
		});
	});
	api.Change("notes.remove", "Removes the notes of a clip that match every given limit; all of them without any.", Join({clip()}, range()), [this, notesOf, chosen](const Args &a) -> Reply {
		return RemoteEdit("notes", [&](Project &p) -> Outcome {
			Track *owner = nullptr;
			auto c = notesOf(p, a, &owner);
			auto match = chosen(a);
			if (!c || !match)
				return Err(!c ? c.Error() : match.Error());
			const size_t removed = std::erase_if((*c)->notes, *match);
			return Ok(Object({{"removed", removed}, {"note_count", (*c)->notes.size()}}));
		});
	});
	api.Change("notes.change", "Transforms the notes of a clip that match every given limit.",
			   Join(Join({clip()}, range()), {remote::Int("transpose", "Semitones").Between(-127, 127).Default(0), remote::Number("shift", "Beats, negative to go earlier").Between(-kMaxBeat, kMaxBeat).Default(0), remote::Number("scale_velocity", "Factor applied to the velocities").Between(0, 10).Default(1),
											  remote::Number("scale_length", "Factor applied to the lengths").Between(0, 100).Default(1), remote::Number("quantize", "Round the starts to a multiple of this length, in beats").Between(1.0 / double(kBeat), 64)}),
			   [this, notesOf, chosen](const Args &a) -> Reply {
				   return RemoteEdit("notes", [&](Project &p) -> Outcome {
					   Track *owner = nullptr;
					   auto c = notesOf(p, a, &owner);
					   auto match = chosen(a);
					   if (!c || !match)
						   return Err(!c ? c.Error() : match.Error());
					   const int64_t grid = a.Has("quantize") ? std::max<int64_t>(1, ToTicks(a.Number("quantize"))) : 0, shift = ToTicks(a.Number("shift"));
					   size_t changed = 0;
					   for (Note &n : (*c)->notes) {
						   if (!(*match)(n))
							   continue;
						   ++changed;
						   n.key += int(a.Int("transpose"));
						   n.start += shift;
						   if (grid > 0)
							   n.start = (n.start + grid / 2) / grid * grid;
						   if (n.key < 0 || n.key > 127 || n.start < 0 || n.start > kMaxTick)
							   return Err(Invalid("a note would leave the keyboard or start before its clip"));
						   n.velocity = std::clamp(n.velocity * a.Float("scale_velocity"), 0.f, 1.f);
						   n.length = std::clamp<int64_t>(std::llround(double(n.length) * a.Number("scale_length")), 1, kMaxTick);
					   }
					   std::ranges::stable_sort((*c)->notes, {}, &Note::start);
					   Contain(p, *owner, **c);
					   return Ok(Object({{"changed", changed}, {"clip", ClipJson(p, *owner, **c, false)}}));
				   });
			   });
}

// ── Réglages ────────────────────────────────────────────────────────────────

Json DawApp::RemoteParam(const Target &target, bool info) {
	const auto [slot, i] = P().Resolve(target);
	Json out = info ? ParamInfoJson(*i) : Object();
	remote::Put(out, "param", TargetPath(target));
	remote::Put(out, "name", ParamName(target));
	const auto [live, index] = E().doc.plans.Live(target);
	if (i->scale == audio::ParamScale::Steps) {
		std::vector<int> on;
		for (int s = 0; s < audio::StepCount(*i); ++s)
			if ((uint32_t(*slot) >> uint32_t(s)) & 1u)
				on.push_back(s);
		remote::Put(out, "value", remote::List(on, [](int s) { return remote::Value(s); }));
	} else if (i->scale == audio::ParamScale::Choice) {
		remote::Put(out, "value", audio::FormatParam(*i, *slot));
	} else if (i->scale == audio::ParamScale::Toggle) {
		remote::Put(out, "value", *slot >= 0.5f);
	} else {
		remote::Put(out, "value", *slot);
		remote::Put(out, "text", audio::FormatParam(*i, *slot));
	}
	if (live && live->Automated(index))
		remote::Put(out, "automated_value", audio::FormatParam(*i, live->Get(index)));
	return out;
}

void DawApp::RemoteParams(remote::Api &api) {
	const auto unknown = [](const std::string &path) { return Error{ErrorCode::NotFound, std::format("no parameter '{}' in the current document; paths look like \"instrument:3/cutoff\", see param.list", path)}; };

	api.Read("param.list", "Parameters of a track, an instrument, a channel, an effect, a send or the transport, with their value and range.", {remote::Text("owner", "\"track:3\", \"instrument:3\", \"channel:0\", \"effect:12\", \"send:2>0\" or \"transport\"").Required()}, [this](const Args &a) -> Reply {
		auto owner = ParseTargetPath(a.Str("owner"));
		const auto infos = owner ? OwnerParams(P(), *owner) : std::span<const audio::ParamInfo>{};
		if (infos.empty())
			return Error{ErrorCode::NotFound, std::format("no owner '{}' in the current document", a.Str("owner"))};
		return Object({{"params", remote::List(infos, [&](const audio::ParamInfo &i) {
							owner->param = i.id;
							return RemoteParam(*owner, true);
						})}});
	});
	api.Read("param.get", "Values of parameters.", {remote::ArrayOf("params", remote::Type::Text, "Paths such as \"instrument:3/cutoff\"").Required()}, [this, unknown](const Args &a) -> Reply {
		Json out = dataio::Node::MakeArray();
		for (const std::string &path : a.Strings("params")) {
			const auto target = ParseTargetPath(path);
			if (!target || !P().Resolve(*target).first)
				return unknown(path);
			out->Push(RemoteParam(*target, false));
		}
		return Object({{"params", out}});
	});
	api.Change("param.set", "Changes parameters, in one undo step.", {remote::Fields("values", "Value of each path: {\"instrument:3/cutoff\": \"2 kHz\", \"track:3/volume\": 0.5}. A number is a real value, a text can have a unit, a choice is given by name, a toggle by true or false").Required()}, [this, unknown](const Args &a) -> Reply {
		std::vector<Target> changed;
		auto done = RemoteEdit("param", [&](Project &p) -> Outcome {
			for (const auto &[key, value] : a.Node("values")->AsObject()) {
				const auto target = ParseTargetPath(key.CStr());
				const auto [slot, info] = target ? p.Resolve(*target) : std::pair<float *, const audio::ParamInfo *>{};
				if (!slot)
					return Err(unknown(key.CStr()));
				const auto v = ReadParam(*info, value, *slot);
				if (!v)
					return Err(v.Error());
				*slot = *v;
				changed.push_back(*target);
			}
			return Ok(Object());
		});
		if (!done)
			return done;
		return Object({{"params", remote::List(changed, [this](const Target &t) { return RemoteParam(t, false); })}});
	});
	api.Change("sample.assign", "Gives a sound of the project to an instrument (sampler, drums with a layer…) or to an effect that uses one (convolution…).", {remote::Text("owner", "\"instrument:3\" or \"effect:12\"").Required(), remote::Int("slot", "Slot, from 0").Between(0, double(kMaxSampleSlots - 1)).Default(0), remote::Int("sample", "Id of the sound (sample.import); 0 empties the slot").AtLeast(0).Required()}, [this](const Args &a) -> Reply {
		return RemoteEdit("sample", [&](Project &p) -> Outcome {
			const auto owner = ParseTargetPath(a.Str("owner"));
			Track *t = owner && owner->kind == Target::Kind::Instrument ? p.FindTrack(owner->owner) : nullptr;
			EffectState *e = owner && owner->kind == Target::Kind::Effect ? p.FindEffect(owner->owner) : nullptr;
			if (!e && (!t || t->kind != TrackKind::Instrument))
				return Err(Error{ErrorCode::NotFound, std::format("no instrument or effect '{}'", a.Str("owner"))});
			const size_t slots = t ? audio::InstrumentInfo(t->instrument.kind).samples : audio::EffectInfo(e->kind).samples;
			if (size_t(a.Int("slot")) >= slots)
				return Err(Invalid(slots == 0 ? std::string("this type uses no sound; for an instrument, use 'sampler'") : std::format("slots go from 0 to {}", slots - 1)));
			const Sample *s = p.FindSample(ToId(a, "sample"));
			if (a.Int("sample") != 0 && (!s || s->data->program))
				return Err(Missing("sound", a.Int("sample")));
			(t ? t->instrument.samples : e->samples).Set(size_t(a.Int("slot")), ToId(a, "sample"));
			return Ok(Object({{"owner", a.Str("owner")}, {"slot", a.Int("slot")}, {"sample", a.Int("sample")}}));
		});
	});
}

// ── Mixage ──────────────────────────────────────────────────────────────────

void DawApp::RemoteMixer(remote::Api &api) {
	const auto channel = [] { return remote::Int("channel", "Id of the channel; 0 is the master").Required(); };
	const auto effect = [] { return remote::Int("effect", "Id of the effect").Required(); };

	api.Change("channel.add", "Adds a mixer channel, sent to the master.", Join({remote::Text("name", "Name").Required(), ColorParam(), remote::ArrayOf("tracks", remote::Type::Int, "Tracks to route to it")}, StripParams()), [this](const Args &a) -> Reply {
		return RemoteEdit("add.channel", [&](Project &p) -> Outcome {
			ChannelState &c = p.AddChannel(a.Str("name"));
			if (const auto problem = ReadColor(c.color, a))
				return Err(*problem);
			if (const auto problem = ReadStrip(c.strip, a))
				return Err(*problem);
			for (const Json &id : a.Items("tracks")) {
				Track *t = p.FindTrack(Id(id->AsInt()));
				if (!t || t->kind == TrackKind::Automation)
					return Err(Missing("track that sounds", id->AsInt()));
				t->channel = c.id;
			}
			return Ok(ChannelJson(p, c));
		});
	});
	api.Change("channel.set", "Changes a mixer channel; what is not given is kept.", Join({channel(), remote::Text("name", "Name"), ColorParam()}, StripParams()), [this](const Args &a) -> Reply {
		return RemoteEdit(a.Has("name") ? "rename" : a.Has("color") ? "color" : "param", [&](Project &p) -> Outcome {
			ChannelState *c = p.FindChannel(ToId(a, "channel"));
			if (!c)
				return Err(Missing("channel", a.Int("channel")));
			if (c->id == kMaster && a.Has("name"))
				return Err(Invalid("the master keeps its name"));
			c->name = a.Str("name", c->name);
			if (const auto problem = ReadColor(c->color, a))
				return Err(*problem);
			if (const auto problem = ReadStrip(c->strip, a))
				return Err(*problem);
			return Ok(ChannelJson(p, *c));
		});
	});
	api.Change("channel.remove", "Removes a mixer channel; its tracks go back to the master.", {channel()}, [this](const Args &a) -> Reply {
		return RemoteEdit("delete", [&](Project &p) -> Outcome {
			if (ToId(a, "channel") == kMaster)
				return Err(Invalid("the master cannot be removed"));
			if (!p.FindChannel(ToId(a, "channel")))
				return Err(Missing("channel", a.Int("channel")));
			p.RemoveChannel(ToId(a, "channel"));
			return Ok(Object({{"removed", a.Int("channel")}}));
		});
	});
	api.Change("effect.add", "Adds an effect to a mixer channel and returns it with its parameters.", {channel(), remote::Text("type", "Id given by catalog.effects").Required(), remote::Fields("params", "Settings by parameter id: {\"mix\": \"30 %\"}"), remote::Int("index", "Rank in the chain. Default: the end").AtLeast(0)}, [this](const Args &a) -> Reply {
		Id added = 0;
		auto done = RemoteEdit("add.effect", [&](Project &p) -> Outcome {
			ChannelState *c = p.FindChannel(ToId(a, "channel"));
			if (!c)
				return Err(Missing("channel", a.Int("channel")));
			audio::EffectKind kind{};
			if (!audio::EffectFromId(a.Str("type"), kind) || !audio::EffectInfo(kind).available)
				return Err(Error{ErrorCode::NotFound, std::format("no effect '{}'; see catalog.effects", a.Str("type"))});
			EffectState *e = p.AddEffect(c->id, kind);
			added = e->id;
			if (a.Has("params"))
				if (const auto problem = ReadParams(audio::EffectParams(kind), e->values, a.Node("params")))
					return Err(*problem);
			if (a.Has("index") && size_t(a.Int("index")) < c->effects.size())
				std::rotate(c->effects.begin() + a.Int("index"), c->effects.end() - 1, c->effects.end());
			return Ok(Object());
		});
		if (!done)
			return done;
		const Target owner{Target::Kind::Effect, added, 0, {}};
		return Object({{"id", added}, {"type", a.Str("type")}, {"params", remote::List(OwnerParams(P(), owner), [&](const audio::ParamInfo &i) { return RemoteParam({owner.kind, added, 0, std::string(i.id)}, false); })}});
	});
	api.Change("effect.move", "Changes the rank of an effect, or moves it to another channel.", {effect(), remote::Int("index", "New rank in the chain, from 0").AtLeast(0).Required(), remote::Int("channel", "Channel to move it to")}, [this](const Args &a) -> Reply {
		return RemoteEdit("move.effect", [&](Project &p) -> Outcome {
			ChannelState *from = nullptr;
			const EffectState *e = p.FindEffect(ToId(a, "effect"), &from);
			if (!e)
				return Err(Missing("effect", a.Int("effect")));
			ChannelState *to = a.Has("channel") ? p.FindChannel(ToId(a, "channel")) : from;
			if (!to)
				return Err(Missing("channel", a.Int("channel")));
			EffectState moved = *e;
			std::erase_if(from->effects, [&](const EffectState &x) { return x.id == moved.id; });
			to->effects.insert(to->effects.begin() + std::min<int64_t>(a.Int("index"), int64_t(to->effects.size())), std::move(moved));
			return Ok(ChannelJson(p, *to));
		});
	});
	api.Change("effect.remove", "Removes an effect.", {effect()}, [this](const Args &a) -> Reply {
		return RemoteEdit("delete", [&](Project &p) -> Outcome {
			if (!p.FindEffect(ToId(a, "effect")))
				return Err(Missing("effect", a.Int("effect")));
			p.RemoveEffect(ToId(a, "effect"));
			return Ok(Object({{"removed", a.Int("effect")}}));
		});
	});
	const auto from = [] { return remote::Int("from", "Channel that sends").Required(); };
	const auto to = [] { return remote::Int("to", "Channel that receives").Required(); };
	api.Change("send.add", "Sends a copy of a channel to another one, after its volume; for example to a shared reverb.", {from(), to(), remote::Anything("amount", "Linear gain or a text such as \"-12 dB\". Default: 0 dB")}, [this](const Args &a) -> Reply {
		return RemoteEdit("send", [&](Project &p) -> Outcome {
			if (!p.CanSend(ToId(a, "from"), ToId(a, "to")))
				return Err(Invalid("this send is impossible: unknown channel, already there, from the master, or it would make a loop"));
			SendState send{ToId(a, "to"), 1.f};
			if (a.Has("amount")) {
				const auto v = ReadParam(audio::Send::Infos().front(), a.Node("amount"), 1.f);
				if (!v)
					return Err(v.Error());
				send.amount = *v;
			}
			ChannelState *c = p.FindChannel(ToId(a, "from"));
			c->sends.push_back(send);
			return Ok(ChannelJson(p, *c));
		});
	});
	api.Change("send.remove", "Removes a send between two channels.", {from(), to()}, [this](const Args &a) -> Reply {
		return RemoteEdit("send", [&](Project &p) -> Outcome {
			ChannelState *c = p.FindChannel(ToId(a, "from"));
			if (!c || std::erase_if(c->sends, [&](const SendState &s) { return s.target == ToId(a, "to"); }) == 0)
				return Err(Error{ErrorCode::NotFound, std::format("no send from {} to {}", a.Int("from"), a.Int("to"))});
			return Ok(ChannelJson(p, *c));
		});
	});
}

} // namespace daw
