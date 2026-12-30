#include "daw/document.hpp"

#include <algorithm>

namespace daw {

Document::Document(Project initial, float sampleRate) : project(std::move(initial)), plans(sampleRate), m_current(std::make_shared<const Project>(project)), m_saved(m_current) {}

bool Document::Commit(std::string_view label, std::string_view merge) {
	if (project == *m_current)
		return false;
	const auto now = std::chrono::steady_clock::now();
	const bool same = !merge.empty() && merge == m_merge && now - m_last < std::chrono::seconds(1) && !m_undo.empty();
	if (!same) {
		m_undo.push_back({m_current, std::string(label)});
		if (m_undo.size() > kMaxSteps)
			m_undo.pop_front();
	}
	m_merge = merge;
	m_last = now;
	m_redo.clear();
	m_current = std::make_shared<const Project>(project);
	++m_revision;
	return true;
}

bool Document::Undo() {
	if (m_undo.empty())
		return false;
	Step step = std::move(m_undo.back());
	m_undo.pop_back();
	m_redo.push_back({std::exchange(m_current, std::move(step.state)), std::move(step.label)});
	project = *m_current;
	m_merge.clear();
	++m_revision;
	return true;
}

bool Document::Redo() {
	if (m_redo.empty())
		return false;
	Step step = std::move(m_redo.back());
	m_redo.pop_back();
	m_undo.push_back({std::exchange(m_current, std::move(step.state)), std::move(step.label)});
	project = *m_current;
	m_merge.clear();
	++m_revision;
	return true;
}

void Document::Upgrade() {
	std::map<const Project *, std::shared_ptr<const Project>> done; // un instantané partagé le reste
	const auto upgrade = [&](std::shared_ptr<const Project> &state) {
		auto &fresh = done[state.get()];
		if (!fresh) {
			Project copy = *state;
			fresh = copy.Upgrade() ? std::make_shared<const Project>(std::move(copy)) : state;
		}
		state = fresh;
	};
	upgrade(m_current);
	upgrade(m_saved);
	for (std::deque<Step> *steps : {&m_undo, &m_redo})
		for (Step &s : *steps)
			upgrade(s.state);
	(void)project.Upgrade();
	++m_revision; // même fiche, code neuf : les nœuds vivants sont à refaire
}

// ── Presse-papiers ──────────────────────────────────────────────────────────

namespace {

void Take(const Project &from, Id sample, std::map<Id, Sample> &out) {
	if (const Sample *s = from.FindSample(sample))
		out.emplace(sample, *s);
}
void Take(const Project &from, const SampleSlots &slots, std::map<Id, Sample> &out) {
	for (const Id id : slots.ids)
		Take(from, id, out);
}

using IdMap = std::map<Id, Id>;

IdMap Import(Project &to, const std::map<Id, Sample> &samples) {
	IdMap map;
	for (const auto &[id, s] : samples)
		map[id] = to.AddSample(s);
	return map;
}
Id Mapped(const IdMap &map, Id id) {
	const auto it = map.find(id);
	return it == map.end() ? 0 : it->second;
}
SampleSlots Mapped(const IdMap &map, const SampleSlots &slots) {
	SampleSlots out;
	for (size_t i = 0; i < slots.ids.size(); ++i)
		out.Set(i, Mapped(map, slots.ids[i]));
	return out;
}

} // namespace

Clipboard CopyTracks(const Project &from, std::span<const Id> ids) {
	Clipboard::Tracks out;
	for (const Track &t : from.tracks) {
		if (std::ranges::find(ids, t.id) == ids.end())
			continue;
		out.tracks.push_back(t);
		Take(from, t.instrument.samples, out.samples);
		for (const Clip &c : t.clips)
			Take(from, c.sample, out.samples);
	}
	for (const Track &t : from.tracks) {
		if (t.place != Place::Beat || std::ranges::find(ids, t.id) != ids.end())
			continue;
		Track used = t;
		std::erase_if(used.clips, [&](const Clip &c) { return c.notes.empty() || std::ranges::find(ids, c.group) == ids.end(); });
		if (used.clips.empty())
			continue;
		Take(from, t.instrument.samples, out.samples);
		out.patterns.push_back(std::move(used));
	}
	if (out.tracks.empty())
		return {};
	return {.data = std::move(out), .origin = &from};
}

Clipboard CopyClips(const Project &from, std::span<const Id> ids) {
	Clipboard::Clips out;
	std::vector<Id> owners;
	int64_t first = kMaxTick;
	int lane = 0, firstLane = -1;
	for (const Track &t : from.tracks) {
		if (t.place != Place::Song)
			continue;
		bool any = false;
		for (const Clip &c : t.clips) {
			if (std::ranges::find(ids, c.id) == ids.end())
				continue;
			any = true;
			out.clips.emplace_back(int(owners.size()), c);
			first = std::min(first, c.start);
		}
		if (any) {
			if (firstLane < 0)
				firstLane = lane;
			out.lanes.push_back(lane - firstLane);
			owners.push_back(t.id);
		}
		++lane;
	}
	if (out.clips.empty())
		return {};
	for (auto &[index, c] : out.clips)
		c.start -= first;
	Clipboard tracks = CopyTracks(from, owners);
	out.source = std::move(std::get<Clipboard::Tracks>(tracks.data));
	for (Track &t : out.source.tracks)
		t.clips.clear();
	return {.data = std::move(out), .origin = &from};
}

std::vector<Id> PasteTracks(Project &to, const Clipboard &from) {
	const auto *content = std::get_if<Clipboard::Tracks>(&from.data);
	if (!content)
		return {};
	const bool same = from.origin == &to;
	const IdMap samples = Import(to, content->samples);
	IdMap tracks;
	std::vector<Id> fresh;
	const auto renew = [&](Track &t) {
		t.id = to.NewId();
		t.instrument.samples = Mapped(samples, t.instrument.samples);
		if (!same || !to.FindChannel(t.channel))
			t.channel = kMaster;
		for (Clip &c : t.clips) {
			c.id = to.NewId();
			c.sample = Mapped(samples, c.sample);
		}
	};
	for (const Track &source : content->tracks) {
		Track t = source;
		// Une piste de l'éditeur de beats garde ses motifs dans son projet, pas ailleurs.
		if (t.place == Place::Beat && !same)
			t.clips.clear();
		renew(t);
		tracks[source.id] = t.id;
		fresh.push_back(t.id);
		to.tracks.push_back(std::move(t));
	}
	for (const Id id : fresh) {
		Track &t = *to.FindTrack(id);
		if (t.target.kind == Target::Kind::Track || t.target.kind == Target::Kind::Instrument) {
			if (const Id owner = Mapped(tracks, t.target.owner))
				t.target.owner = owner;
			else if (!same)
				t.target = {};
		} else if (!same && t.target.kind != Target::Kind::Transport) {
			t.target = {};
		}
	}
	for (const Track &source : content->patterns) {
		// Même instrument déjà présent : il reçoit les motifs ; sinon la piste est recréée.
		const SampleSlots sounds = Mapped(samples, source.instrument.samples);
		auto host = std::ranges::find_if(to.tracks, [&](const Track &t) {
			return t.place == Place::Beat && t.name == source.name && t.instrument.kind == source.instrument.kind && t.instrument.values == source.instrument.values &&
				   t.instrument.samples == sounds;
		});
		if (host == to.tracks.end()) {
			Track t = source;
			t.clips.clear();
			renew(t);
			to.tracks.push_back(std::move(t));
			host = to.tracks.end() - 1;
		}
		for (Clip c : source.clips) {
			c.group = Mapped(tracks, c.group);
			if (c.group == 0)
				continue;
			c.id = to.NewId();
			host->clips.push_back(std::move(c));
		}
	}
	to.DropDangling();
	return fresh;
}

std::vector<Id> PasteClips(Project &to, const Clipboard &from, int lane, int64_t at) {
	const auto *content = std::get_if<Clipboard::Clips>(&from.data);
	if (!content)
		return {};
	const bool same = from.origin == &to;
	const IdMap samples = Import(to, content->source.samples);
	const std::vector<Id> song = to.TracksIn(Place::Song);
	std::vector<Id> hosts;
	for (size_t i = 0; i < content->lanes.size(); ++i) {
		const Track &source = content->source.tracks[i];
		const size_t wanted = size_t(std::max(0, lane + content->lanes[i]));
		// Un beat ne vaut que par ses motifs : hors de son projet, il arrive avec eux.
		const bool reusable = source.kind != TrackKind::Beat || same;
		const Track *there = wanted < song.size() ? to.FindTrack(song[wanted]) : nullptr;
		if (reusable && there && there->kind == source.kind) {
			hosts.push_back(there->id);
			continue;
		}
		if (const Track *own = same ? to.FindTrack(source.id) : nullptr; own && own->kind == source.kind) {
			hosts.push_back(own->id);
			continue;
		}
		Clipboard::Tracks one{.tracks = {source}, .patterns = {}, .samples = content->source.samples};
		if (source.kind == TrackKind::Beat)
			for (Track t : content->source.patterns) {
				std::erase_if(t.clips, [&](const Clip &c) { return c.group != source.id; });
				if (!t.clips.empty())
					one.patterns.push_back(std::move(t));
			}
		const std::vector<Id> made = PasteTracks(to, {.data = std::move(one), .origin = from.origin});
		hosts.push_back(made.empty() ? 0 : made.front());
	}
	std::vector<Id> fresh;
	for (const auto &[index, source] : content->clips) {
		Track *host = to.FindTrack(hosts[size_t(index)]);
		if (!host)
			continue;
		Clip c = source;
		c.id = to.NewId();
		c.start = std::clamp<int64_t>(c.start + at, 0, kMaxTick);
		c.sample = Mapped(samples, c.sample);
		fresh.push_back(c.id);
		host->clips.push_back(std::move(c));
	}
	(void)to.Upgrade();
	return fresh;
}

std::vector<Id> PasteEffects(Project &to, const Clipboard &from, Id channel) {
	const auto *content = std::get_if<Clipboard::Effects>(&from.data);
	ChannelState *c = to.FindChannel(channel);
	std::vector<Id> fresh;
	if (!content || !c)
		return fresh;
	const IdMap samples = Import(to, content->samples);
	for (EffectState e : content->effects) {
		e.id = to.NewId();
		e.samples = Mapped(samples, e.samples);
		fresh.push_back(e.id);
		c->effects.push_back(std::move(e));
	}
	(void)to.Upgrade(); // copié avant le rechargement d'un plugin
	return fresh;
}

} // namespace daw
