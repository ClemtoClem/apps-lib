#include "daw/project.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

#include <audio/soundfont.hpp>

namespace daw {

Values DefaultValues(std::span<const audio::ParamInfo> infos) {
	Values v;
	v.reserve(infos.size());
	for (const audio::ParamInfo &i : infos)
		v.push_back(i.def);
	return v;
}

int FindParam(std::span<const audio::ParamInfo> infos, std::string_view id) noexcept {
	const auto it = std::ranges::find(infos, id, &audio::ParamInfo::id);
	return it == infos.end() ? -1 : int(it - infos.begin());
}

std::string_view TrackKindId(TrackKind kind) noexcept {
	switch (kind) {
		case TrackKind::Instrument: return "instrument";
		case TrackKind::Audio: return "audio";
		case TrackKind::Automation: return "automation";
		case TrackKind::Beat: return "beat";
	}
	return "instrument";
}

std::string_view TargetKindId(Target::Kind kind) noexcept {
	switch (kind) {
		case Target::Kind::None: return "none";
		case Target::Kind::Transport: return "transport";
		case Target::Kind::Track: return "track";
		case Target::Kind::Instrument: return "instrument";
		case Target::Kind::Channel: return "channel";
		case Target::Kind::Effect: return "effect";
		case Target::Kind::Send: return "send";
	}
	return "none";
}

InstrumentState MakeInstrumentState(audio::InstrumentKind kind) { return {.kind = kind, .values = DefaultValues(audio::InstrumentParams(kind)), .samples = {}}; }

void SampleSlots::Set(size_t slot, Id sample) {
	if (slot >= kMaxSampleSlots)
		return;
	if (slot >= ids.size())
		ids.resize(slot + 1, 0);
	ids[slot] = sample;
	while (!ids.empty() && ids.back() == 0)
		ids.pop_back();
}

namespace {

/// Fiche d'un type dont le code manque : bornes inconnues, donc aucune.
template <typename Kind> Kind Placeholder(std::string_view id, std::span<const std::string> names, bool known, const audio::NodeInfo &info, Kind kind, Kind (*add)(const audio::NodeInfo &)) {
	std::vector<audio::ParamInfo> params(info.params.begin(), info.params.end());
	for (const std::string &name : names)
		if (FindParam(params, name) < 0)
			params.push_back({name, -1e9f, 1e9f, 0.f});
	if (known && (info.available || params.size() == info.params.size()))
		return kind;
	return add({.id = id, .category = info.category, .params = params, .outputs = info.outputs, .samples = kMaxSampleSlots});
}

Values Remapped(const Values &values, std::span<const audio::ParamInfo> from, std::span<const audio::ParamInfo> to) {
	Values out = DefaultValues(to);
	for (size_t i = 0; i < from.size() && i < values.size(); ++i)
		if (const int k = FindParam(to, from[i].id); k >= 0)
			out[size_t(k)] = audio::ClampParam(to[size_t(k)], values[i]);
	return out;
}

} // namespace

audio::EffectKind EffectOrPlaceholder(std::string_view id, std::span<const std::string> names) {
	audio::EffectKind kind{};
	const bool known = audio::EffectFromId(id, kind);
	const auto common = audio::CommonEffectParams();
	return Placeholder<audio::EffectKind>(id, names, known, known ? audio::EffectInfo(kind) : audio::NodeInfo{.id = id, .params = common}, kind, [](const audio::NodeInfo &info) {
		// Un type sans fabrique ne change pas de fiche : il passe d'abord par une fabrique de passage.
		(void)audio::RegisterEffect(info, [](auto...) { return std::unique_ptr<audio::Effect>(); });
		return audio::RegisterEffect(info, {});
	});
}

audio::InstrumentKind InstrumentOrPlaceholder(std::string_view id, std::span<const std::string> names) {
	audio::InstrumentKind kind{};
	const bool known = audio::InstrumentFromId(id, kind);
	return Placeholder<audio::InstrumentKind>(id, names, known, known ? audio::InstrumentInfo(kind) : audio::NodeInfo{}, kind, [](const audio::NodeInfo &info) {
		(void)audio::RegisterInstrument(info, [](auto...) { return std::unique_ptr<audio::Instrument>(); });
		return audio::RegisterInstrument(info, {});
	});
}

Sample MakeSample(std::string name, audio::SampleBuffer data) {
	Sample s;
	s.name = std::move(name);
	s.peaks = std::make_shared<const audio::WaveformPeaks>(audio::WaveformPeaks::Build(data));
	s.data = std::make_shared<const audio::SampleBuffer>(std::move(data));
	return s;
}

std::span<const std::string_view> TrackColors() noexcept {
	static constexpr std::array<std::string_view, 12> kColors = {"SkyBlue", "Emerald", "SandyBrown", "MediumSlateBlue", "Salmon", "Turquoise",
																 "Gold", "Orchid", "HotPink", "YellowGreen", "Khaki", "Coral"};
	return kColors;
}

math::Curve ToCurve(std::span<const Point> points) {
	math::Curve c;
	c.keys.reserve(points.size());
	for (const Point &p : points)
		c.keys.push_back({float(p.tick), p.value, p.kind});
	return c;
}

void Clip::AdvanceMotif(int64_t ticks) noexcept {
	const math::RepeatZone motif = Motif();
	shift += ticks;
	if (shift >= motif.to || (shift < 0 && motif.from == 0)) // même endroit du motif, une reprise plus tôt ou plus tard
		shift = int64_t(motif.Fold(double(shift)));
}
void Clip::RepeatMotif(bool on) noexcept {
	if (!on) {
		loop = false;
		return;
	}
	if (loopTo <= loopFrom)
		loopFrom = 0, loopTo = length;
	RepeatMotif(loopFrom, loopTo);
}
void Clip::RepeatMotif(int64_t from, int64_t to) noexcept {
	if (!Motif().Active()) // un extrait non répété joue sa courbe depuis le début
		shift = 0;
	loopFrom = std::max<int64_t>(from, 0);
	loopTo = std::max(to, loopFrom + 1);
	loop = true;
}

// ── Lecture ─────────────────────────────────────────────────────────────────

Project::Project() {
	ChannelState master;
	master.id = kMaster;
	channels.push_back(std::move(master));
}

int64_t Project::Ticks(double seconds) const noexcept { return int64_t(std::llround(seconds * double(Bpm()) * double(kBeat) / 60.0)); }

int64_t Project::Length() const noexcept {
	int64_t end = 0;
	for (const Track &t : tracks)
		if (t.place == Place::Song)
			for (const Clip &c : t.clips)
				end = std::max(end, c.End());
	const int64_t bar = std::max<int64_t>(1, BarTicks());
	return std::max(bar, (end + bar - 1) / bar * bar);
}

Track *Project::FindTrack(Id id) noexcept {
	const auto it = std::ranges::find(tracks, id, &Track::id);
	return id != 0 && it != tracks.end() ? &*it : nullptr;
}

ChannelState *Project::FindChannel(Id id) noexcept {
	const auto it = std::ranges::find(channels, id, &ChannelState::id);
	return it != channels.end() ? &*it : nullptr;
}

EffectState *Project::FindEffect(Id id, ChannelState **owner) noexcept {
	for (ChannelState &c : channels)
		for (EffectState &e : c.effects)
			if (e.id == id) {
				if (owner)
					*owner = &c;
				return &e;
			}
	return nullptr;
}

Clip *Project::FindClip(Id id, Track **owner) noexcept {
	if (id != 0)
		for (Track &t : tracks)
			for (Clip &c : t.clips)
				if (c.id == id) {
					if (owner)
						*owner = &t;
					return &c;
				}
	return nullptr;
}

const Sample *Project::FindSample(Id id) const noexcept {
	const auto it = samples.find(id);
	return it == samples.end() ? nullptr : &it->second;
}

std::vector<Id> Project::TracksIn(Place place) const {
	std::vector<Id> out;
	for (const Track &t : tracks)
		if (t.place == place)
			out.push_back(t.id);
	return out;
}

std::pair<float *, const audio::ParamInfo *> Project::Resolve(const Target &target) noexcept {
	const auto pick = [&](Values &values, std::span<const audio::ParamInfo> infos) -> std::pair<float *, const audio::ParamInfo *> {
		const int i = FindParam(infos, target.param);
		if (i < 0 || size_t(i) >= values.size())
			return {nullptr, nullptr};
		return {&values[size_t(i)], &infos[size_t(i)]};
	};
	switch (target.kind) {
		case Target::Kind::None: break;
		case Target::Kind::Transport: return pick(transport, audio::Plan::TransportInfos());
		case Target::Kind::Track:
			if (Track *t = FindTrack(target.owner))
				return pick(t->strip, audio::Strip::Infos());
			break;
		case Target::Kind::Instrument:
			if (Track *t = FindTrack(target.owner); t && t->kind == TrackKind::Instrument)
				return pick(t->instrument.values, audio::InstrumentParams(t->instrument.kind));
			break;
		case Target::Kind::Channel:
			if (ChannelState *c = FindChannel(target.owner))
				return pick(c->strip, audio::Strip::Infos());
			break;
		case Target::Kind::Effect:
			if (EffectState *e = FindEffect(target.owner))
				return pick(e->values, audio::EffectParams(e->kind));
			break;
		case Target::Kind::Send:
			if (ChannelState *c = FindChannel(target.owner); c && target.param == audio::Send::Infos().front().id)
				for (SendState &s : c->sends)
					if (s.target == target.extra)
						return {&s.amount, &audio::Send::Infos().front()};
			break;
	}
	return {nullptr, nullptr};
}

// ── Pistes ──────────────────────────────────────────────────────────────────

Track &Project::AddTrack(TrackKind kind, Place place, std::string name) {
	Track t;
	t.id = NewId();
	t.kind = kind;
	t.place = place;
	t.name = std::move(name);
	t.color = TrackColors()[tracks.size() % TrackColors().size()];
	tracks.push_back(std::move(t));
	return tracks.back();
}

void Project::RemoveTrack(Id id) {
	std::erase_if(tracks, [&](const Track &t) { return t.id == id; });
	for (Track &t : tracks)
		std::erase_if(t.clips, [&](const Clip &c) { return c.group == id; });
	DropDangling();
}

Id Project::DuplicateTrack(Id id) {
	const auto it = std::ranges::find(tracks, id, &Track::id);
	if (id == 0 || it == tracks.end())
		return 0;
	Track copy = *it;
	copy.id = NewId();
	for (Clip &c : copy.clips)
		c.id = NewId();
	const Id fresh = copy.id;
	tracks.insert(it + 1, std::move(copy));
	for (Track &t : tracks) {
		std::vector<Clip> added;
		for (const Clip &c : t.clips)
			if (c.group == id && t.place == Place::Beat) {
				added.push_back(c);
				added.back().id = NewId();
				added.back().group = fresh;
			}
		t.clips.insert(t.clips.end(), added.begin(), added.end());
	}
	return fresh;
}

void Project::MoveTrack(Id id, int delta) {
	const Track *track = FindTrack(id);
	if (!track)
		return;
	const Place place = track->place;
	auto at = [&] { return std::ranges::find(tracks, id, &Track::id); };
	for (; delta < 0; ++delta) {
		auto it = at(), previous = it;
		while (previous != tracks.begin() && (--previous)->place != place) {}
		if (previous == it || previous->place != place)
			return;
		std::rotate(previous, it, it + 1);
	}
	for (; delta > 0; --delta) {
		auto it = at(), next = it + 1;
		while (next != tracks.end() && next->place != place)
			++next;
		if (next == tracks.end())
			return;
		std::rotate(it, it + 1, next + 1);
	}
}

// ── Mixage ──────────────────────────────────────────────────────────────────

ChannelState &Project::AddChannel(std::string name) {
	ChannelState c;
	c.id = NewId();
	c.name = std::move(name);
	c.color = TrackColors()[(channels.size() * 5) % TrackColors().size()];
	c.sends.push_back({kMaster, 1.f});
	channels.push_back(std::move(c));
	return channels.back();
}

void Project::RemoveChannel(Id id) {
	if (id == kMaster)
		return;
	std::erase_if(channels, [&](const ChannelState &c) { return c.id == id; });
	for (Track &t : tracks)
		if (t.channel == id)
			t.channel = kMaster;
	for (ChannelState &c : channels) {
		const bool orphan = std::erase_if(c.sends, [&](const SendState &s) { return s.target == id; }) > 0;
		if (orphan && c.sends.empty() && c.id != kMaster)
			c.sends.push_back({kMaster, 1.f});
	}
	DropDangling();
}

EffectState *Project::AddEffect(Id channel, audio::EffectKind kind) {
	ChannelState *c = FindChannel(channel);
	if (!c)
		return nullptr;
	c->effects.push_back({NewId(), kind, DefaultValues(audio::EffectParams(kind)), {}});
	return &c->effects.back();
}

void Project::RemoveEffect(Id id) {
	for (ChannelState &c : channels)
		std::erase_if(c.effects, [&](const EffectState &e) { return e.id == id; });
	DropDangling();
}

bool Project::CanSend(Id from, Id to) const {
	const ChannelState *source = FindChannel(from);
	if (!source || !FindChannel(to) || from == kMaster || from == to)
		return false;
	if (std::ranges::any_of(source->sends, [&](const SendState &s) { return s.target == to; }))
		return false;
	std::vector<Id> open{to};
	std::set<Id> seen;
	while (!open.empty()) {
		const Id id = open.back();
		open.pop_back();
		if (id == from)
			return false;
		if (!seen.insert(id).second)
			continue;
		if (const ChannelState *c = FindChannel(id))
			for (const SendState &s : c->sends)
				open.push_back(s.target);
	}
	return true;
}

// ── Sons et extraits ────────────────────────────────────────────────────────

Id Project::AddSample(Sample sample) {
	const auto same = [&](const Sample &s) { // un programme relu de sa banque est un autre objet, au même contenu
		return s.data == sample.data || (s.data && sample.data && s.data->program && sample.data->program && *s.data->program == *sample.data->program);
	};
	for (const auto &[id, s] : samples)
		if (same(s))
			return id;
	const Id id = NewId();
	samples.emplace(id, std::move(sample));
	return id;
}

bool Project::SampleUsed(Id id) const noexcept {
	return std::ranges::any_of(tracks, [&](const Track &t) {
		return (t.kind == TrackKind::Instrument && std::ranges::contains(t.instrument.samples.ids, id)) || std::ranges::contains(t.clips, id, &Clip::sample);
	}) || std::ranges::any_of(channels, [&](const ChannelState &c) { return std::ranges::any_of(c.effects, [&](const EffectState &e) { return std::ranges::contains(e.samples.ids, id); }); });
}

Clip *Project::Pattern(Track &track, Id group, bool create) {
	const auto it = std::ranges::find(track.clips, group, &Clip::group);
	if (it != track.clips.end())
		return &*it;
	const Track *beat = FindTrack(group);
	if (!create || !beat || beat->kind != TrackKind::Beat || track.place != Place::Beat)
		return nullptr;
	Clip c;
	c.group = group;
	c.length = beat->PatternLength();
	c.id = NewId();
	track.clips.push_back(std::move(c));
	return &track.clips.back();
}

Id Project::SplitClip(Id id, int64_t at) {
	Track *track = nullptr;
	Clip *left = FindClip(id, &track);
	if (!left || at <= left->start || at >= left->End())
		return 0;
	const int64_t cut = at - left->start;
	Clip right = *left;
	right.id = NewId();
	right.start = at;
	right.length = left->length - cut;
	left->length = cut;
	if (left->Motif().Active()) // le motif reste entier des deux côtés
		right.AdvanceMotif(cut);
	else
		right.shift = left->shift + cut;
	if (left->sample != 0)
		right.offset = left->offset + Seconds(cut) * double(audio::PitchRatio(left->pitch));
	left->fadeOut = 0.f;
	right.fadeIn = 0.f;
	right.notes.clear();
	std::vector<Note> kept;
	for (Note n : left->notes) {
		if (n.start >= cut) {
			n.start -= cut;
			right.notes.push_back(n);
		} else {
			n.length = std::min(n.length, cut - n.start);
			kept.push_back(n);
		}
	}
	left->notes = std::move(kept);
	if (!left->points.empty() && !left->Motif().Active()) {
		right.loopFrom = right.loopTo = 0; // une zone éteinte ne désigne plus rien
		const float value = ToCurve(left->points).ValueAt(float(cut));
		const auto split = std::ranges::upper_bound(left->points, cut, {}, &Point::tick);
		const math::CurveKeyKind kind = split == left->points.begin() ? math::CurveKeyKind::Linear : (split - 1)->kind;
		right.points.assign(split, left->points.end());
		for (Point &p : right.points)
			p.tick -= cut;
		right.points.insert(right.points.begin(), {0, value, kind});
		left->points.erase(split, left->points.end());
		if (left->points.empty() || left->points.back().tick < cut)
			left->points.push_back({cut, value, kind});
	}
	const Id fresh = right.id;
	track->clips.push_back(std::move(right));
	return fresh;
}

void Project::ResizeClip(Id id, int64_t start, int64_t length) {
	Clip *c = FindClip(id);
	if (!c)
		return;
	const int64_t trimmed = start - c->start;
	c->start = std::clamp<int64_t>(start, 0, kMaxTick);
	c->length = std::clamp<int64_t>(length, 1, kMaxTick);
	if (trimmed == 0)
		return;
	if (c->Motif().Active()) {
		c->AdvanceMotif(trimmed);
		return;
	}
	c->shift += trimmed;
	if (c->sample != 0)
		c->offset += Seconds(trimmed) * double(audio::PitchRatio(c->pitch));
	if (c->offset < 0.0) { // avant le début du son : le vide devient un décalage
		const int64_t gap = std::min(c->length - 1, Ticks(-c->offset / double(audio::PitchRatio(c->pitch))));
		c->start += gap;
		c->length -= gap;
		c->offset = 0.0;
	}
	for (Note &n : c->notes)
		n.start -= trimmed;
	std::erase_if(c->notes, [](const Note &n) { return n.start < 0; });
	if (!c->points.empty()) {
		c->loopFrom = c->loopTo = 0; // une zone éteinte ne désigne plus rien
		const float value = ToCurve(c->points).ValueAt(float(trimmed));
		const auto first = std::ranges::upper_bound(c->points, trimmed, {}, &Point::tick);
		const math::CurveKeyKind kind = first == c->points.begin() ? math::CurveKeyKind::Linear : (first - 1)->kind;
		if (trimmed > 0) {
			c->points.erase(c->points.begin(), first);
			c->points.insert(c->points.begin(), {trimmed, value, kind});
		}
		for (Point &p : c->points)
			p.tick -= trimmed;
	}
}

void Project::DropDangling() {
	const auto prune = [&](SampleSlots &slots) {
		for (size_t i = slots.ids.size(); i-- > 0;)
			if (slots.At(i) != 0 && !samples.contains(slots.At(i)))
				slots.Set(i, 0);
	};
	for (ChannelState &c : channels)
		for (EffectState &e : c.effects)
			prune(e.samples);
	for (Track &t : tracks) {
		if (t.target && !Resolve(t.target).first)
			t.target = {};
		if (!FindChannel(t.channel))
			t.channel = kMaster;
		prune(t.instrument.samples);
		for (Clip &c : t.clips)
			if (c.sample != 0 && !samples.contains(c.sample))
				c.sample = 0;
	}
}

bool Project::Upgrade() {
	bool changed = false;
	for (Track &t : tracks)
		if (const audio::InstrumentKind now = audio::CurrentInstrument(t.instrument.kind); now != t.instrument.kind) {
			t.instrument.values = Remapped(t.instrument.values, audio::InstrumentParams(t.instrument.kind), audio::InstrumentParams(now));
			t.instrument.kind = now;
			changed = true;
		}
	for (ChannelState &c : channels)
		for (EffectState &e : c.effects)
			if (const audio::EffectKind now = audio::CurrentEffect(e.kind); now != e.kind) {
				e.values = Remapped(e.values, audio::EffectParams(e.kind), audio::EffectParams(now));
				e.kind = now;
				changed = true;
			}
	return changed;
}

// ── Assainissement ──────────────────────────────────────────────────────────

namespace {

struct Fixer {
	int count = 0;
	template <typename T> void Clamp(T &v, T lo, T hi) {
		const T fixed = std::clamp(v, lo, hi);
		if (fixed != v)
			v = fixed, ++count;
	}
	void Real(float &v, float lo, float hi, float def) {
		const float fixed = std::isfinite(v) ? std::clamp(v, lo, hi) : def;
		if (!(fixed == v))
			v = fixed, ++count;
	}
	void Params(Values &values, std::span<const audio::ParamInfo> infos) {
		if (values.size() != infos.size()) {
			Values full = DefaultValues(infos);
			std::copy_n(values.begin(), std::min(values.size(), full.size()), full.begin());
			values = std::move(full);
			++count;
		}
		for (size_t i = 0; i < infos.size(); ++i) {
			const float fixed = audio::ClampParam(infos[i], values[i]);
			if (!(fixed == values[i]))
				values[i] = fixed, ++count;
		}
	}
};

} // namespace

int Sanitize(Project &p) {
	Fixer fix;
	fix.Params(p.transport, audio::Plan::TransportInfos());
	fix.Clamp(p.beatsPerBar, 1, 16);
	if (p.beatUnit != 2 && p.beatUnit != 4 && p.beatUnit != 8 && p.beatUnit != 16)
		p.beatUnit = 4, ++fix.count;
	fix.Clamp<int64_t>(p.loopStart, 0, kMaxTick);
	fix.Clamp<int64_t>(p.loopEnd, p.loopStart + 1, kMaxTick + 1);

	// Identifiants : uniques, et le compteur au-delà du plus grand.
	Id top = 0;
	std::set<Id> used{0};
	const auto see = [&](Id id) { top = std::max(top, id < UINT32_MAX / 2 ? id : 0); };
	for (const Track &t : p.tracks) {
		see(t.id);
		for (const Clip &c : t.clips)
			see(c.id);
	}
	for (const ChannelState &c : p.channels) {
		see(c.id);
		for (const EffectState &e : c.effects)
			see(e.id);
	}
	for (const auto &[id, s] : p.samples)
		see(id);
	p.nextId = std::max(p.nextId < UINT32_MAX / 2 ? p.nextId : 1, top + 1);
	const auto claim = [&](Id &id) {
		if (id >= UINT32_MAX / 2 || !used.insert(id).second) {
			id = p.NewId();
			used.insert(id);
			++fix.count;
		}
	};
	for (const auto &[id, s] : p.samples)
		used.insert(id);
	fix.count += int(std::erase_if(p.samples, [](const auto &entry) { return entry.first == 0 || !entry.second.data; }));

	if (p.channels.empty() || p.channels.front().id != kMaster) {
		const auto master = std::ranges::find(p.channels, kMaster, &ChannelState::id);
		if (master != p.channels.end())
			std::rotate(p.channels.begin(), master, master + 1);
		else
			p.channels.insert(p.channels.begin(), ChannelState{});
		++fix.count;
	}
	for (size_t i = 0; i < p.channels.size(); ++i) {
		ChannelState &c = p.channels[i];
		if (i > 0)
			claim(c.id);
		fix.Params(c.strip, audio::Strip::Infos());
		for (EffectState &e : c.effects) {
			claim(e.id);
			fix.Params(e.values, audio::EffectParams(e.kind));
		}
	}
	// Départs : rajoutés un à un, ceux qui bouclent sont refusés.
	std::vector<std::vector<SendState>> wanted;
	for (ChannelState &c : p.channels)
		wanted.push_back(std::exchange(c.sends, {}));
	for (size_t i = 0; i < p.channels.size(); ++i)
		for (SendState s : wanted[i]) {
			if (!p.CanSend(p.channels[i].id, s.target)) {
				++fix.count;
				continue;
			}
			fix.Real(s.amount, audio::Send::Infos().front().min, audio::Send::Infos().front().max, 1.f);
			p.channels[i].sends.push_back(s);
		}

	for (Track &t : p.tracks) {
		claim(t.id);
		fix.Params(t.strip, audio::Strip::Infos());
		fix.Params(t.instrument.values, audio::InstrumentParams(t.instrument.kind));
		fix.Clamp(t.steps, 1, kMaxSteps);
		fix.Clamp<int64_t>(t.stepTicks, 1, kBeat * 4);
		fix.Clamp(t.stepKey, 0, 127);
	}
	for (Track &t : p.tracks) {
		if (t.place == Place::Beat && t.kind != TrackKind::Instrument)
			t.place = Place::Song, ++fix.count;
		std::set<Id> groups;
		fix.count += int(std::erase_if(t.clips, [&](const Clip &c) {
			if (t.place == Place::Song)
				return c.group != 0;
			const Track *beat = p.FindTrack(c.group);
			return !beat || beat->kind != TrackKind::Beat || !groups.insert(c.group).second;
		}));
		for (Clip &c : t.clips) {
			claim(c.id);
			fix.Clamp<int64_t>(c.start, 0, kMaxTick);
			fix.Clamp<int64_t>(c.length, 1, kMaxTick);
			fix.Clamp<int64_t>(c.shift, -kMaxTick, kMaxTick);
			fix.Clamp<int64_t>(c.loopFrom, 0, kMaxTick);
			fix.Clamp<int64_t>(c.loopTo, 0, kMaxTick);
			if (!std::isfinite(c.offset) || c.offset < 0.0)
				c.offset = 0.0, ++fix.count;
			fix.Real(c.gain, 0.f, 4.f, 1.f);
			fix.Real(c.pitch, -48.f, 48.f, 0.f);
			fix.Real(c.fadeIn, 0.f, 60.f, 0.f);
			fix.Real(c.fadeOut, 0.f, 60.f, 0.f);
			for (Note &n : c.notes) {
				fix.Clamp<int64_t>(n.start, 0, kMaxTick);
				fix.Clamp<int64_t>(n.length, 1, kMaxTick);
				fix.Clamp(n.key, 0, 127);
				fix.Real(n.velocity, 0.f, 1.f, 0.8f);
				fix.Real(n.pan, -1.f, 1.f, 0.f);
			}
			std::ranges::stable_sort(c.points, {}, &Point::tick);
			const auto [value, info] = p.Resolve(t.target);
			for (Point &q : c.points) {
				fix.Clamp<int64_t>(q.tick, 0, kMaxTick);
				if (info)
					fix.Real(q.value, info->min, info->max, info->def);
				else if (!std::isfinite(q.value))
					q.value = 0.f, ++fix.count;
			}
		}
	}
	p.DropDangling();
	return fix.count;
}

} // namespace daw
