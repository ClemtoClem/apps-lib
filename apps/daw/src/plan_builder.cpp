#include "daw/plan_builder.hpp"

#include <algorithm>

namespace daw {

namespace {

void Load(audio::ParamSet &set, const Values &values) {
	for (size_t i = 0; i < values.size() && i < set.Count(); ++i)
		set.Set(i, values[i]);
}

template <typename Map, typename Keep> void Prune(Map &map, Keep keep) {
	std::erase_if(map, [&](const auto &entry) { return !keep(entry.first); });
}

/// Sons des emplacements qu'attend un type ; un emplacement vide reste nul.
std::vector<audio::SamplePtr> Sounds(const Project &p, const SampleSlots &slots, size_t count) {
	std::vector<audio::SamplePtr> out(std::min(count, kMaxSampleSlots));
	for (size_t i = 0; i < out.size(); ++i)
		if (const Sample *s = p.FindSample(slots.At(i)))
			out[i] = s->data;
	return out;
}

audio::ScoreNote ToScore(const Note &n, int64_t start, int64_t length) {
	return {.start = start, .length = length, .key = uint8_t(std::clamp(n.key, 0, 127)), .velocity = n.velocity, .pan = n.pan};
}

/// Notes d'un motif répété sous un extrait de beat.
void Repeat(const Clip &pattern, int64_t patternLength, const Clip &clip, std::vector<audio::ScoreNote> &out) {
	const int64_t phase = ((clip.shift % patternLength) + patternLength) % patternLength;
	for (int64_t base = clip.start - phase; base < clip.End(); base += patternLength)
		for (const Note &n : pattern.notes) {
			const int64_t start = base + n.start;
			if (n.start >= patternLength || start < clip.start || start >= clip.End())
				continue;
			out.push_back(ToScore(n, start, std::min(n.length, clip.End() - start)));
		}
}

} // namespace

std::shared_ptr<audio::MixGraph> PlanBuilder::Graph(const Project &p) {
	Shape shape;
	m_channelIndex.clear();
	for (size_t i = 0; i < p.channels.size(); ++i)
		m_channelIndex[p.channels[i].id] = i;
	std::vector<audio::Channel> channels;
	for (const ChannelState &c : p.channels) {
		audio::Channel out;
		std::shared_ptr<audio::Strip> &strip = m_channels[c.id];
		if (!strip)
			strip = std::make_shared<audio::Strip>(m_rate);
		Load(strip->Params(), c.strip);
		out.strip = strip;
		shape.ids.insert(shape.ids.end(), {c.id, Id(c.effects.size()), Id(c.sends.size())});
		for (const EffectState &e : c.effects) {
			EffectNode &node = m_effects[e.id];
			const audio::NodeInfo info = audio::EffectInfo(e.kind);
			std::vector<audio::SamplePtr> sounds = Sounds(p, e.samples, info.samples);
			if (!node.effect || node.effect->Kind() != e.kind || node.generation != info.generation || node.samples != sounds) {
				node = {.effect = audio::MakeEffect(e.kind, m_rate, sounds), .samples = std::move(sounds), .generation = info.generation, .serial = ++m_serial};
			}
			Load(node.effect->Params(), e.values);
			out.inserts.push_back(node.effect);
			shape.ids.insert(shape.ids.end(), {e.id, node.serial});
		}
		for (const SendState &s : c.sends) {
			std::shared_ptr<audio::ParamSet> &params = m_sends[{c.id, s.target}];
			if (!params)
				params = std::make_shared<audio::ParamSet>(audio::Send::Infos());
			params->Set(size_t(0), s.amount);
			const auto target = m_channelIndex.find(s.target);
			if (target == m_channelIndex.end())
				continue;
			out.sends.push_back({target->second, params});
			shape.ids.push_back(s.target);
		}
		channels.push_back(std::move(out));
	}
	if (!m_graph || shape != m_shape) {
		auto built = audio::MixGraph::Build(std::move(channels), m_rate);
		if (!built)
			return nullptr;
		m_graph = *built;
		m_shape = std::move(shape);
	}
	return m_graph;
}

std::unique_ptr<audio::Plan> PlanBuilder::Build(const Project &p, const PlayScope &scope) {
	// Oublie les nœuds disparus (le plan en cours garde les siens).
	Prune(m_tracks, [&](Id id) { return p.FindTrack(id) != nullptr; });
	Prune(m_channels, [&](Id id) { return p.FindChannel(id) != nullptr; });
	Prune(m_effects, [&](Id id) { return const_cast<Project &>(p).FindEffect(id) != nullptr; });
	Prune(m_sends, [&](const std::pair<Id, Id> &key) {
		const ChannelState *c = p.FindChannel(key.first);
		return c && std::ranges::find(c->sends, key.second, &SendState::target) != c->sends.end();
	});

	auto plan = std::make_unique<audio::Plan>();
	plan->graph = Graph(p);
	if (!plan->graph)
		return nullptr;
	Load(*m_transport, p.transport);
	plan->transport = m_transport;
	plan->beatsPerBar = p.beatsPerBar;
	plan->beatUnit = p.beatUnit;

	const bool song = scope.mode == PlayScope::Mode::Song;
	const Track *focusBeat = scope.mode == PlayScope::Mode::Beat ? p.FindTrack(scope.focus) : nullptr;
	const Clip *focusClip = scope.mode == PlayScope::Mode::Clip ? p.FindClip(scope.focus) : nullptr;
	const auto soloed = [&](Place place) { return std::ranges::any_of(p.tracks, [&](const Track &t) { return t.place == place && t.kind != TrackKind::Automation && t.Soloed(); }); };
	const bool songSolo = soloed(Place::Song), beatSolo = soloed(Place::Beat);
	// Le muet et le solo d'une piste Beat retiennent ses motifs : ses pistes servent à d'autres beats.
	const auto silent = [&](const Track &t) {
		if (scope.only != 0 && t.place == Place::Song && t.id != scope.only)
			return true;
		return t.Muted() || ((t.place == Place::Song ? songSolo : beatSolo) && !t.Soloed());
	};

	for (const Track &t : p.tracks) {
		if (t.kind == TrackKind::Automation || t.kind == TrackKind::Beat)
			continue;
		if (plan->tracks.size() == audio::kMaxTracks)
			break;
		TrackNode &node = m_tracks[t.id];
		if (!node.strip)
			node.strip = std::make_shared<audio::Strip>(m_rate);
		Load(node.strip->Params(), t.strip);
		node.strip->Params().Set(size_t(audio::Strip::kSolo), 0.f); // résolu ici, pistes Beat comprises
		// Dans son propre éditeur, un motif s'entend même si un solo du morceau le tairait.
		const bool audible = song || t.place == Place::Beat ? !silent(t) : !t.Muted();
		node.strip->Params().Set(size_t(audio::Strip::kMute), audible ? 0.f : 1.f);

		audio::TrackPlan out;
		out.id = t.id;
		out.strip = node.strip;
		if (const auto it = m_channelIndex.find(t.channel); it != m_channelIndex.end())
			out.channel = it->second;
		if (t.kind == TrackKind::Instrument) {
			const audio::NodeInfo info = audio::InstrumentInfo(t.instrument.kind);
			std::vector<audio::SamplePtr> sounds = Sounds(p, t.instrument.samples, info.samples);
			if (!node.instrument || node.instrument->Kind() != t.instrument.kind || node.generation != info.generation || node.samples != sounds) {
				node.instrument = audio::MakeInstrument(t.instrument.kind, m_rate, sounds);
				node.samples = std::move(sounds);
				node.generation = info.generation;
			}
			Load(node.instrument->Params(), t.instrument.values);
			out.instrument = node.instrument;
		}

		if (song && t.place == Place::Song) {
			for (const Clip &c : t.clips) {
				if (c.muted)
					continue;
				if (t.kind == TrackKind::Instrument) {
					for (const Note &n : c.notes)
						if (n.start < c.length)
							out.notes.push_back(ToScore(n, c.start + n.start, std::min(n.length, c.length - n.start)));
				} else if (const Sample *sample = p.FindSample(c.sample)) {
					out.regions.push_back({.id = c.id, .sample = sample->data, .start = c.start, .length = c.length, .offset = c.offset, .gain = c.gain,
										   .speed = double(audio::PitchRatio(c.pitch)), .loop = c.loop, .reverse = c.reverse, .fadeIn = c.fadeIn, .fadeOut = c.fadeOut});
				}
			}
		} else if (song) {
			for (const Track &beat : p.tracks) {
				if (beat.kind != TrackKind::Beat || silent(beat))
					continue;
				const auto pattern = std::ranges::find(t.clips, beat.id, &Clip::group);
				if (pattern == t.clips.end())
					continue;
				for (const Clip &c : beat.clips)
					if (!c.muted)
						Repeat(*pattern, beat.PatternLength(), c, out.notes);
			}
		} else if (focusBeat && t.place == Place::Beat) {
			if (const auto pattern = std::ranges::find(t.clips, focusBeat->id, &Clip::group); pattern != t.clips.end())
				for (const Note &n : pattern->notes)
					if (n.start < focusBeat->PatternLength())
						out.notes.push_back(ToScore(n, n.start, std::min(n.length, focusBeat->PatternLength() - n.start)));
		} else if (focusClip && std::ranges::find(t.clips, focusClip->id, &Clip::id) != t.clips.end()) {
			for (const Note &n : focusClip->notes)
				if (n.start < focusClip->length)
					out.notes.push_back(ToScore(n, n.start, std::min(n.length, focusClip->length - n.start)));
		}
		plan->tracks.push_back(std::move(out));
	}

	if (song) {
		for (const Track &t : p.tracks) {
			if (t.kind != TrackKind::Automation || t.Muted() || !t.target)
				continue;
			auto [set, index] = Live(t.target);
			if (!set)
				continue;
			audio::AutomationLane lane{.target = std::move(set), .param = index, .segments = {}};
			for (const Clip &c : t.clips)
				if (!c.muted && !c.points.empty())
					lane.segments.push_back({.start = c.start, .end = c.End(), .curve = ToCurve(c.points), .shift = c.CurveShift(), .repeat = c.Motif()});
			if (!lane.segments.empty())
				plan->lanes.push_back(std::move(lane));
		}
		plan->length = p.Length();
		plan->loop = scope.loop && p.loop;
		plan->loopStart = p.loopStart;
		plan->loopEnd = p.loopEnd;
	} else {
		plan->length = focusBeat ? focusBeat->PatternLength() : focusClip ? focusClip->length : p.BarTicks();
		plan->loop = true;
		plan->loopStart = 0;
		plan->loopEnd = plan->length;
	}
	return plan;
}

std::pair<std::shared_ptr<audio::ParamSet>, size_t> PlanBuilder::Live(const Target &target) const {
	std::shared_ptr<audio::ParamSet> set;
	switch (target.kind) {
		case Target::Kind::None: break;
		case Target::Kind::Transport: set = m_transport; break;
		case Target::Kind::Track:
			if (const auto it = m_tracks.find(target.owner); it != m_tracks.end() && it->second.strip)
				set = it->second.strip->SharedParams();
			break;
		case Target::Kind::Instrument:
			if (const auto it = m_tracks.find(target.owner); it != m_tracks.end() && it->second.instrument)
				set = it->second.instrument->SharedParams();
			break;
		case Target::Kind::Channel:
			if (const auto it = m_channels.find(target.owner); it != m_channels.end())
				set = it->second->SharedParams();
			break;
		case Target::Kind::Effect:
			if (const auto it = m_effects.find(target.owner); it != m_effects.end() && it->second.effect)
				set = it->second.effect->SharedParams();
			break;
		case Target::Kind::Send:
			if (const auto it = m_sends.find({target.owner, target.extra}); it != m_sends.end())
				set = it->second;
			break;
	}
	const int index = set ? set->Find(target.param) : -1;
	if (index < 0)
		return {nullptr, 0};
	return {std::move(set), size_t(index)};
}

void PlanBuilder::Apply(const Target &target, float value) {
	if (auto [set, index] = Live(target); set)
		set->Set(index, value);
}

std::shared_ptr<audio::OutputSet> PlanBuilder::Outputs(const Target &target) const {
	if (target.kind == Target::Kind::Effect)
		if (const auto it = m_effects.find(target.owner); it != m_effects.end() && it->second.effect)
			return it->second.effect->Outputs();
	if (target.kind == Target::Kind::Instrument)
		if (const auto it = m_tracks.find(target.owner); it != m_tracks.end() && it->second.instrument)
			return it->second.instrument->Outputs();
	return nullptr;
}

audio::Strip *PlanBuilder::TrackStrip(Id track) const {
	const auto it = m_tracks.find(track);
	return it == m_tracks.end() ? nullptr : it->second.strip.get();
}
audio::Strip *PlanBuilder::ChannelStrip(Id channel) const {
	const auto it = m_channels.find(channel);
	return it == m_channels.end() ? nullptr : it->second.get();
}
size_t PlanBuilder::ChannelIndex(Id channel) const {
	const auto it = m_channelIndex.find(channel);
	return it == m_channelIndex.end() ? 0 : it->second;
}

} // namespace daw
