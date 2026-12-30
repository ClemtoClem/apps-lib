// remote_json.cpp — Modèle d'un morceau en JSON, et lecture des valeurs données par un programme.
#include "daw/remote_json.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <utility>

#include <audio/dsp.hpp>

namespace daw {

using remote::Error;
using remote::ErrorCode;
using remote::Json;
using remote::Object;
using remote::Value;

namespace {

constexpr std::array<std::pair<std::string_view, math::CurveKeyKind>, 5> kShapes = {{{"constant", math::CurveKeyKind::Constant},
																					 {"linear", math::CurveKeyKind::Linear},
																					 {"cubic", math::CurveKeyKind::Cubic},
																					 {"smooth", math::CurveKeyKind::Smooth},
																					 {"exponential", math::CurveKeyKind::Exponential}}};
constexpr audio::ParamInfo kKeyInfo{.id = "key", .min = 0.f, .max = 127.f, .def = 60.f, .scale = audio::ParamScale::Integer, .unit = audio::ParamUnit::Key};

Error Bad(std::string message) { return {ErrorCode::InvalidParams, std::move(message)}; }

std::string_view UnitId(audio::ParamUnit unit) {
	using audio::ParamUnit;
	switch (unit) {
	case ParamUnit::None: break;
	case ParamUnit::Decibel: return "dB";
	case ParamUnit::Gain: return "gain";
	case ParamUnit::Hertz: return "Hz";
	case ParamUnit::Seconds: return "s";
	case ParamUnit::Percent: return "ratio (1 = 100 %)";
	case ParamUnit::Semitones: return "semitones";
	case ParamUnit::Cents: return "cents";
	case ParamUnit::Ratio: return "ratio";
	case ParamUnit::Bpm: return "BPM";
	case ParamUnit::Pan: return "pan (-1 left, 1 right)";
	case ParamUnit::Key: return "MIDI key";
	case ParamUnit::Degrees: return "degrees";
	case ParamUnit::Count: return "count";
	}
	return {};
}

std::string_view ScaleId(audio::ParamScale scale) {
	using audio::ParamScale;
	switch (scale) {
	case ParamScale::Linear: return "linear";
	case ParamScale::Logarithmic: return "logarithmic";
	case ParamScale::Fader: return "fader";
	case ParamScale::Integer: return "integer";
	case ParamScale::Toggle: return "toggle";
	case ParamScale::Choice: return "choice";
	case ParamScale::Steps: return "steps";
	}
	return {};
}

bool ReadId(std::string_view text, Id &out) {
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
	return error == std::errc{} && end == text.data() + text.size() && !text.empty();
}

/// Membres d'un élément écrit en tableau (dans l'ordre de `names`) ou en objet.
Result<std::vector<Json>, Error> Fields(const Json &value, std::span<const std::string_view> names, std::string_view what) {
	std::vector<Json> out(names.size(), dataio::Node::MakeNone());
	if (value->IsArray() && value->Size() <= names.size()) {
		for (size_t i = 0; i < value->Size(); ++i)
			out[i] = value->At(i);
		return Ok(std::move(out));
	}
	if (value->IsObject()) {
		for (const auto &[key, child] : value->AsObject()) {
			const auto it = std::ranges::find(names, std::string_view(key.CStr()));
			if (it == names.end()) {
				std::string known;
				for (const std::string_view name : names)
					known += (known.empty() ? "" : ", ") + std::string(name);
				return Err(Bad(std::format("unknown field '{}' in a {}; accepted: {}", key.CStr(), what, known)));
			}
			out[size_t(it - names.begin())] = child;
		}
		return Ok(std::move(out));
	}
	std::string order;
	for (const std::string_view name : names)
		order += (order.empty() ? "" : ", ") + std::string(name);
	return Err(Bad(std::format("a {} is an array [{}] (last ones optional) or an object with these fields", what, order)));
}

/// Position en temps lue dans un élément ; vide si ce n'est pas un nombre de `[0, kMaxBeat]`.
std::optional<double> Beat(const Json &value) {
	const double v = value->IsNumber() ? value->AsNumber() : -1.0;
	return v >= 0.0 && v <= kMaxBeat ? std::optional(v) : std::nullopt;
}

} // namespace

int64_t ToTicks(double beats) noexcept { return std::llround(std::clamp(beats, -kMaxBeat, kMaxBeat) * double(kBeat)); }

// ── Réglages ────────────────────────────────────────────────────────────────

std::string OwnerPath(const Target &t) {
	const std::string kind(TargetKindId(t.kind));
	switch (t.kind) {
	case Target::Kind::None: return {};
	case Target::Kind::Transport: return kind;
	case Target::Kind::Send: return std::format("{}:{}>{}", kind, t.owner, t.extra);
	default: return std::format("{}:{}", kind, t.owner);
	}
}

std::string TargetPath(const Target &t) { return t ? std::format("{}/{}", OwnerPath(t), t.param) : std::string(); }

std::optional<Target> ParseTargetPath(std::string_view path) {
	Target t;
	if (const size_t slash = path.find('/'); slash != std::string_view::npos) {
		t.param = path.substr(slash + 1);
		path = path.substr(0, slash);
	}
	const size_t colon = path.find(':');
	const std::string_view kind = path.substr(0, colon);
	for (const auto k : {Target::Kind::Transport, Target::Kind::Track, Target::Kind::Instrument, Target::Kind::Channel, Target::Kind::Effect, Target::Kind::Send})
		if (TargetKindId(k) == kind)
			t.kind = k;
	if (!t)
		return std::nullopt;
	if (t.kind == Target::Kind::Transport)
		return colon == std::string_view::npos ? std::optional(t) : std::nullopt;
	if (colon == std::string_view::npos)
		return std::nullopt;
	std::string_view owner = path.substr(colon + 1);
	if (t.kind == Target::Kind::Send) {
		const size_t arrow = owner.find('>');
		if (arrow == std::string_view::npos || !ReadId(owner.substr(arrow + 1), t.extra))
			return std::nullopt;
		owner = owner.substr(0, arrow);
	}
	return ReadId(owner, t.owner) ? std::optional(t) : std::nullopt;
}

std::span<const audio::ParamInfo> OwnerParams(Project &p, const Target &owner) {
	switch (owner.kind) {
	case Target::Kind::None: break;
	case Target::Kind::Transport: return audio::Plan::TransportInfos();
	case Target::Kind::Track: return p.FindTrack(owner.owner) ? audio::Strip::Infos() : std::span<const audio::ParamInfo>{};
	case Target::Kind::Channel: return p.FindChannel(owner.owner) ? audio::Strip::Infos() : std::span<const audio::ParamInfo>{};
	case Target::Kind::Instrument: {
		const Track *t = p.FindTrack(owner.owner);
		return t && t->kind == TrackKind::Instrument ? audio::InstrumentParams(t->instrument.kind) : std::span<const audio::ParamInfo>{};
	}
	case Target::Kind::Effect: {
		const EffectState *e = p.FindEffect(owner.owner);
		return e ? audio::EffectParams(e->kind) : std::span<const audio::ParamInfo>{};
	}
	case Target::Kind::Send: {
		const ChannelState *c = p.FindChannel(owner.owner);
		return c && std::ranges::contains(c->sends, owner.extra, &SendState::target) ? audio::Send::Infos() : std::span<const audio::ParamInfo>{};
	}
	}
	return {};
}

Json ParamInfoJson(const audio::ParamInfo &i) {
	Json out = Object({{"param", i.id}, {"scale", ScaleId(i.scale)}});
	if (i.scale == audio::ParamScale::Choice) {
		remote::Put(out, "choices", remote::List(i.choices, [](std::string_view c) { return Value(c); }));
		remote::Put(out, "default", audio::FormatParam(i, i.def));
	} else if (i.scale == audio::ParamScale::Steps) {
		remote::Put(out, "steps", audio::StepCount(i));
	} else if (i.scale == audio::ParamScale::Toggle) {
		remote::Put(out, "default", i.def >= 0.5f);
	} else {
		remote::Put(out, "min", i.min);
		remote::Put(out, "max", i.max);
		remote::Put(out, "default", i.def);
		if (const std::string_view unit = UnitId(i.unit); !unit.empty())
			remote::Put(out, "unit", unit);
	}
	if (!i.group.empty())
		remote::Put(out, "group", i.group);
	return out;
}

Result<float, Error> ReadParam(const audio::ParamInfo &i, const Json &value, float current) {
	const auto range = [&] {
		if (i.scale == audio::ParamScale::Choice) {
			std::string all;
			for (const std::string_view c : i.choices)
				all += (all.empty() ? "" : ", ") + std::string(c);
			return "one of: " + all;
		}
		if (i.scale == audio::ParamScale::Steps)
			return std::format("the list of the steps that are on, from 0 to {}", audio::StepCount(i) - 1);
		return std::format("from {} ({}) to {} ({})", i.min, audio::FormatParam(i, i.min), i.max, audio::FormatParam(i, i.max));
	};
	const auto refuse = [&] { return Err(Bad(std::format("'{}' does not accept {}; expected {}", i.id, remote::Compact(value), range()))); };
	if (value->IsBool())
		return i.scale == audio::ParamScale::Toggle ? Result<float, Error>(Ok(value->AsBool() ? 1.f : 0.f)) : refuse();
	if (value->IsString()) {
		const auto v = audio::ParseParam(i, value->AsString(), current);
		return v ? Result<float, Error>(Ok(*v)) : refuse();
	}
	if (value->IsArray() && i.scale == audio::ParamScale::Steps) {
		uint32_t mask = 0;
		for (const Json &step : value->AsArray()) {
			if (!step->IsInt() || step->AsInt() < 0 || step->AsInt() >= audio::StepCount(i))
				return refuse();
			mask |= 1u << uint32_t(step->AsInt());
		}
		return Ok(float(mask));
	}
	if (!value->IsNumber())
		return refuse();
	// Une petite marge : une valeur relue puis redonnée peut avoir été arrondie.
	const float v = value->AsFloat(), slack = (i.max - i.min) * 1e-4f;
	if (!std::isfinite(v) || v < i.min - slack || v > i.max + slack)
		return refuse();
	return Ok(audio::ClampParam(i, v));
}

// ── Notes, points, pas ──────────────────────────────────────────────────────

Result<Note, Error> ReadNote(const Json &value) {
	static constexpr std::array<std::string_view, 5> kNames = {"start", "length", "key", "velocity", "pan"};
	auto fields = Fields(value, kNames, "note");
	if (!fields)
		return Err(fields.Error());
	const auto &[start, length, key, velocity, pan] = std::tie((*fields)[0], (*fields)[1], (*fields)[2], (*fields)[3], (*fields)[4]);
	const auto at = Beat(start), lasts = Beat(length);
	if (!at || !lasts || *lasts <= 0.0)
		return Err(Bad(std::format("a note needs a start and a length in beats: {}", remote::Compact(value))));
	auto number = ReadParam(kKeyInfo, key, 60.f);
	if (!number)
		return Err(Bad(std::format("a note needs a key, a MIDI number from 0 to 127 or a name such as \"C#4\" (60 is C4): {}", remote::Compact(value))));
	const auto real = [&](const Json &n, double low, double high, double fallback) { return n->IsNone() ? fallback : n->IsNumber() && n->AsNumber() >= low && n->AsNumber() <= high ? n->AsNumber() : double(NAN); };
	const double v = real(velocity, 0.0, 1.0, 0.8), side = real(pan, -1.0, 1.0, 0.0);
	if (std::isnan(v) || std::isnan(side))
		return Err(Bad(std::format("velocity goes from 0 to 1 and pan from -1 to 1: {}", remote::Compact(value))));
	return Ok(Note{ToTicks(*at), std::max<int64_t>(1, ToTicks(*lasts)), int(*number), float(v), float(side)});
}

Result<Point, Error> ReadPoint(const Json &value, const audio::ParamInfo *info) {
	static constexpr std::array<std::string_view, 3> kNames = {"at", "value", "shape"};
	if (!info)
		return Err(Error{ErrorCode::Refused, "this automation track has no target; give it one first with track.set"});
	auto fields = Fields(value, kNames, "point");
	if (!fields)
		return Err(fields.Error());
	const auto at = Beat((*fields)[0]);
	if (!at)
		return Err(Bad(std::format("a point needs a position in beats: {}", remote::Compact(value))));
	auto v = ReadParam(*info, (*fields)[1], info->def);
	if (!v)
		return Err(v.Error());
	Point out{ToTicks(*at), *v, math::CurveKeyKind::Linear};
	if (const Json &shape = (*fields)[2]; !shape->IsNone()) {
		const auto it = std::ranges::find(kShapes, std::string_view(shape->AsString()), &std::pair<std::string_view, math::CurveKeyKind>::first);
		if (it == kShapes.end())
			return Err(Bad("the shape of a point is constant, linear, cubic, smooth or exponential"));
		out.kind = it->second;
	}
	return Ok(out);
}

Result<std::vector<Note>, Error> ReadSteps(const Json &value, int64_t stepTicks, int key) {
	std::vector<float> velocities;
	if (value->IsString()) {
		for (const char c : std::string_view(value->AsString())) {
			if (c == ' ' || c == '|') // séparateurs pour l'œil
				continue;
			if (c != 'X' && c != 'x' && c != 'o' && c != '.' && c != '-')
				return Err(Bad(std::format("'{}' is not a step: use X (loud), x (normal), o (soft), . or - (off); spaces and | are ignored", c)));
			velocities.push_back(c == 'X' ? 1.f : c == 'x' ? 0.8f : c == 'o' ? 0.45f : 0.f);
		}
	} else if (value->IsArray()) {
		for (const Json &n : value->AsArray()) {
			const double v = n->IsNumber() ? n->AsNumber() : -1.0;
			if (!(v >= 0.0 && v <= 1.0))
				return Err(Bad("steps given as a list are velocities from 0 (off) to 1"));
			velocities.push_back(float(v));
		}
	} else {
		return Err(Bad("steps are a text such as \"X..x..x.\" or a list of velocities"));
	}
	std::vector<Note> out;
	for (size_t i = 0; i < velocities.size(); ++i)
		if (velocities[i] > 0.f)
			out.push_back({int64_t(i) * stepTicks, stepTicks, key, velocities[i], 0.f});
	return Ok(std::move(out));
}

// ── Extraits ────────────────────────────────────────────────────────────────

std::vector<remote::Param> ClipParams() {
	return {remote::Number("start", "Position in beats from the start of the song").Between(0, kMaxBeat),
			remote::Number("length", "Duration in beats").Between(0, kMaxBeat),
			remote::Text("name", "Name shown on the clip"),
			remote::Flag("muted", "Do not play this clip"),
			remote::ArrayOf("notes", remote::Type::Any, "Instrument tracks: all the notes, each [start, length, key, velocity, pan], positions in beats from the start of the clip. Replaces the current ones"),
			remote::ArrayOf("points", remote::Type::Any, "Automation tracks: all the points, each [at, value, shape]; value is a real value of the target or a text such as \"-6 dB\"; shape is constant, linear (default), cubic, smooth or exponential and tells how to reach the next point. Replaces the current ones"),
			remote::Int("sample", "Audio tracks: id of the sound to play (sample.import)"),
			remote::Number("offset", "Audio: seconds skipped at the beginning of the sound").Between(0, 86400),
			remote::Number("gain", "Audio: linear gain").Between(0, 4),
			remote::Number("pitch", "Audio: transposition in semitones, the speed follows").Between(-48, 48),
			remote::Flag("reverse", "Audio: play the sound backwards"),
			remote::Number("fade_in", "Audio: seconds").Between(0, 60),
			remote::Number("fade_out", "Audio: seconds").Between(0, 60),
			remote::Flag("loop", "Audio: repeat the sound until the end of the clip. Automation: repeat the motif (loop_from to loop_to, the whole clip by default)"),
			remote::Number("loop_from", "Automation: start of the repeated motif, in beats from the start of its curve").Between(0, kMaxBeat),
			remote::Number("loop_to", "Automation: end of the repeated motif").Between(0, kMaxBeat)};
}

std::optional<Error> ReadClip(Project &p, const Track &track, Clip &clip, const remote::Args &a) {
	const auto only = [&](std::initializer_list<const char *> names, TrackKind kind) -> std::optional<Error> {
		for (const char *name : names)
			if (a.Has(name) && track.kind != kind)
				return Bad(std::format("'{}' does not apply to a clip of a track of kind '{}'", name, TrackKindId(track.kind)));
		return std::nullopt;
	};
	if (auto e = only({"notes"}, TrackKind::Instrument))
		return e;
	if (auto e = only({"points", "loop_from", "loop_to"}, TrackKind::Automation))
		return e;
	if (auto e = only({"sample", "offset", "gain", "pitch", "reverse", "fade_in", "fade_out"}, TrackKind::Audio))
		return e;
	if (a.Has("loop") && track.kind != TrackKind::Audio && track.kind != TrackKind::Automation)
		return Bad("'loop' applies to audio and automation clips; stretch a beat clip to repeat it");
	if (track.place == Place::Beat && (a.Has("start") || a.Has("length")))
		return Bad("the pattern of a beat row has the length of its beat; change it with track.set on the beat track");

	Clip c = clip;
	if (a.Has("start"))
		c.start = ToTicks(a.Number("start"));
	if (a.Has("length")) {
		c.length = ToTicks(a.Number("length"));
		if (c.length < 1)
			return Bad(std::format("the length must be at least one tick (1/{} beat)", kBeat));
	}
	if (a.Has("name"))
		c.name = a.Str("name");
	if (a.Has("muted"))
		c.muted = a.Bool("muted");
	if (a.Has("notes")) {
		c.notes.clear();
		for (const Json &n : a.Items("notes")) {
			auto note = ReadNote(n);
			if (!note)
				return note.Error();
			c.notes.push_back(*note);
		}
		std::ranges::stable_sort(c.notes, {}, &Note::start);
	}
	if (a.Has("points")) {
		const audio::ParamInfo *info = p.Resolve(track.target).second;
		c.points.clear();
		for (const Json &n : a.Items("points")) {
			auto point = ReadPoint(n, info);
			if (!point)
				return point.Error();
			c.points.push_back(*point);
		}
		std::ranges::stable_sort(c.points, {}, &Point::tick);
		for (size_t i = 1; i < c.points.size(); ++i)
			if (c.points[i].tick == c.points[i - 1].tick)
				return Bad(std::format("two points share the position {}; positions are rounded to 1/{} beat", ToBeats(c.points[i].tick), kBeat));
	}
	if (a.Has("sample")) {
		const Sample *s = p.FindSample(Id(a.Int("sample")));
		if (!s)
			return Error{ErrorCode::NotFound, std::format("no sound {}; see project.get or sample.import", a.Int("sample"))};
		if (s->data->program)
			return Bad("this sound is a SoundFont program: it is played by an instrument track");
		c.sample = Id(a.Int("sample"));
		if (!a.Has("length") && clip.sample == 0)
			c.length = std::max<int64_t>(1, p.Ticks(s->data->Seconds()));
	}
	c.offset = a.Number("offset", c.offset);
	c.gain = a.Float("gain", c.gain);
	c.pitch = a.Float("pitch", c.pitch);
	c.reverse = a.Bool("reverse", c.reverse);
	c.fadeIn = a.Float("fade_in", c.fadeIn);
	c.fadeOut = a.Float("fade_out", c.fadeOut);
	if (track.kind == TrackKind::Automation) {
		if (a.Has("loop_from") || a.Has("loop_to")) {
			const int64_t from = a.Has("loop_from") ? ToTicks(a.Number("loop_from")) : c.loopFrom, to = a.Has("loop_to") ? ToTicks(a.Number("loop_to")) : c.loopTo > from ? c.loopTo : c.length;
			if (to <= from)
				return Bad("the repeated motif must end after its start");
			c.RepeatMotif(from, to);
		}
		if (a.Has("loop") && a.Bool("loop") != c.Motif().Active())
			c.RepeatMotif(a.Bool("loop"));
	} else {
		c.loop = a.Bool("loop", c.loop);
	}
	clip = std::move(c);
	return std::nullopt;
}

Json ClipJson(const Project &p, const Track &t, const Clip &c, bool content) {
	Json out = Object({{"id", c.id}, {"track", t.id}});
	if (c.group != 0)
		remote::Put(out, "beat", c.group);
	else
		remote::Put(out, "start", ToBeats(c.start));
	remote::Put(out, "length", ToBeats(c.length));
	if (!c.name.empty())
		remote::Put(out, "name", c.name);
	if (c.muted)
		remote::Put(out, "muted", true);
	switch (t.kind) {
	case TrackKind::Instrument:
		if (!content) {
			remote::Put(out, "note_count", c.notes.size());
			break;
		}
		remote::Put(out, "notes", remote::List(c.notes, [](const Note &n) {
			Json note = remote::Array({ToBeats(n.start), ToBeats(n.length), n.key, n.velocity});
			if (n.pan != 0.f)
				note->Push(Value(n.pan).Node());
			return note;
		}));
		break;
	case TrackKind::Automation:
		if (content)
			remote::Put(out, "points", remote::List(c.points, [](const Point &q) {
				const auto shape = std::ranges::find(kShapes, q.kind, &std::pair<std::string_view, math::CurveKeyKind>::second);
				return remote::Array({ToBeats(q.tick), q.value, shape->first});
			}));
		else
			remote::Put(out, "point_count", c.points.size());
		if (c.Motif().Active()) {
			remote::Put(out, "loop", true);
			remote::Put(out, "loop_from", ToBeats(c.loopFrom));
			remote::Put(out, "loop_to", ToBeats(c.loopTo));
		}
		break;
	case TrackKind::Beat: break;
	case TrackKind::Audio: {
		remote::Put(out, "sample", c.sample);
		if (!content)
			break;
		if (const Sample *s = p.FindSample(c.sample))
			remote::Put(out, "sample_name", s->name);
		for (const auto &[key, value] : std::initializer_list<remote::Member>{{"offset", c.offset}, {"gain", c.gain}, {"pitch", c.pitch}, {"reverse", c.reverse}, {"loop", c.loop}, {"fade_in", c.fadeIn}, {"fade_out", c.fadeOut}})
			remote::Put(out, key, value);
		break;
	}
	}
	return out;
}

namespace {
void PutStrip(const Json &out, const Values &strip) {
	const auto infos = audio::Strip::Infos();
	remote::Put(out, "volume", audio::FormatParam(infos[audio::Strip::kVolume], strip[audio::Strip::kVolume]));
	remote::Put(out, "pan", strip[audio::Strip::kPan]);
	if (strip[audio::Strip::kMute] >= 0.5f)
		remote::Put(out, "mute", true);
	if (strip[audio::Strip::kSolo] >= 0.5f)
		remote::Put(out, "solo", true);
}
} // namespace

Json TrackJson(const Project &p, const Track &t, bool clips) {
	Json out = Object({{"id", t.id}, {"kind", TrackKindId(t.kind)}, {"place", t.place == Place::Beat ? "beat" : "song"}, {"name", t.name}, {"color", t.color}});
	if (t.kind == TrackKind::Automation) {
		remote::Put(out, "target", t.target ? Value(TargetPath(t.target)) : Value(nullptr));
	} else {
		remote::Put(out, "channel", t.channel);
		PutStrip(out, t.strip);
	}
	if (t.kind == TrackKind::Instrument) {
		remote::Put(out, "instrument", audio::InstrumentId(t.instrument.kind));
		if (std::ranges::any_of(t.instrument.samples.ids, [](Id id) { return id != 0; }))
			remote::Put(out, "samples", remote::List(t.instrument.samples.ids, [](Id id) { return Value(id); }));
		if (t.place == Place::Beat)
			remote::Put(out, "step_key", t.stepKey);
	}
	if (t.kind == TrackKind::Beat) {
		remote::Put(out, "steps", t.steps);
		remote::Put(out, "step_length", ToBeats(t.stepTicks));
		remote::Put(out, "beat_length", ToBeats(t.PatternLength()));
	}
	if (clips)
		remote::Put(out, "clips", remote::List(t.clips, [&](const Clip &c) { return ClipJson(p, t, c, false); }));
	else
		remote::Put(out, "clip_count", t.clips.size());
	return out;
}

Json ChannelJson(const Project &p, const ChannelState &c) {
	Json out = Object({{"id", c.id}, {"name", c.id == kMaster ? std::string("master") : c.name}, {"color", c.color}});
	PutStrip(out, c.strip);
	remote::Put(out, "effects", remote::List(c.effects, [](const EffectState &e) {
		Json effect = Object({{"id", e.id}, {"type", audio::EffectId(e.kind)}});
		if (!audio::EffectInfo(e.kind).available)
			remote::Put(effect, "missing_plugin", true);
		return effect;
	}));
	if (c.id != kMaster)
		remote::Put(out, "sends", remote::List(c.sends, [](const SendState &s) { return Object({{"to", s.target}, {"amount", audio::FormatParam(audio::Send::Infos().front(), s.amount)}}); }));
	std::vector<Id> tracks;
	for (const Track &t : p.tracks)
		if (t.channel == c.id && t.kind != TrackKind::Automation)
			tracks.push_back(t.id);
	remote::Put(out, "tracks", remote::List(tracks, [](Id id) { return Value(id); }));
	return out;
}

Json SampleJson(Id id, const Sample &s) {
	Json out = Object({{"id", id}, {"name", s.name}});
	if (s.data->program)
		remote::Put(out, "soundfont_program", true);
	else
		remote::Put(out, "seconds", s.data->Seconds());
	return out;
}

} // namespace daw
