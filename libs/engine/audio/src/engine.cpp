#include "audio/engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#if defined(__SSE2__)
#include <xmmintrin.h>
#endif

namespace audio {

namespace {
constexpr ParamInfo kTransportInfos[Plan::kTransportCount] = {{"bpm", 20.f, 400.f, 120.f, ParamScale::Linear, ParamUnit::Bpm}};
constexpr float kGateSeconds = 0.004f; ///< fondu des extraits interrompus
constexpr double kMinFade = 0.002;
/// Marge des comparaisons de ticks : absorbe l'arrondi des cumuls, bien moins qu'une trame.
constexpr double kTickSlack = 1e-7;

/// Les nombres dénormalisés des queues d'effets coûtent cent fois plus cher : mis à zéro pendant le rendu.
class FlushDenormals {
public:
#if defined(__SSE2__)
	FlushDenormals() noexcept : m_saved(_mm_getcsr()) { _mm_setcsr(m_saved | 0x8040u); }
	~FlushDenormals() { _mm_setcsr(m_saved); }

private:
	unsigned m_saved;
#elif defined(__aarch64__)
	FlushDenormals() noexcept {
		__asm__ __volatile__("mrs %0, fpcr" : "=r"(m_saved));
		__asm__ __volatile__("msr fpcr, %0" : : "r"(m_saved | (uint64_t{1} << 24)));
	}
	~FlushDenormals() { __asm__ __volatile__("msr fpcr, %0" : : "r"(m_saved)); }

private:
	uint64_t m_saved = 0;
#else
	FlushDenormals() noexcept {}
	~FlushDenormals() {}
#endif
public:
	FlushDenormals(const FlushDenormals &) = delete;
	FlushDenormals &operator=(const FlushDenormals &) = delete;
};
} // namespace

std::span<const ParamInfo> Plan::TransportInfos() noexcept { return kTransportInfos; }

Engine::Engine(float sampleRate) : m_rate(sampleRate), m_loudness(sampleRate) {
	// Tout ce que `Render` indexe est dimensionné ici, une fois.
	m_noteCursor.resize(kMaxTracks);
	m_regionCursor.resize(kMaxTracks);
	m_events.resize(kMaxTracks);
	m_eventCount.resize(kMaxTracks);
	m_laneHint.resize(kMaxLanes);
}

Engine::~Engine() {
	// Plus aucun thread audio à ce stade.
	while (const auto command = m_commands.Pop()) {
		if (command->type == Command::Type::Swap)
			delete static_cast<Plan *>(command->data);
		else if (command->type == Command::Type::Preview)
			delete static_cast<PreviewSlot *>(command->data);
	}
	Collect();
	delete m_pending;
	delete m_retired;
	delete m_preview;
}

// ── Côté interface ──────────────────────────────────────────────────────────

bool Engine::Send(const Command &command) noexcept {
	if (m_commands.Push(command))
		return true;
	m_dropped.fetch_add(1, std::memory_order_relaxed);
	return false;
}

bool Engine::Publish(std::unique_ptr<Plan> plan) {
	if (!plan)
		return false;
	if (plan->tracks.size() > kMaxTracks)
		plan->tracks.resize(kMaxTracks);
	if (plan->lanes.size() > kMaxLanes)
		plan->lanes.resize(kMaxLanes);
	if (!plan->transport)
		plan->transport = std::make_shared<ParamSet>(kTransportInfos);
	std::erase_if(plan->lanes, [](const AutomationLane &l) { return !l.target || l.param >= l.target->Count() || l.segments.empty(); });
	for (TrackPlan &t : plan->tracks) {
		if (!t.strip)
			t.strip = std::make_shared<Strip>(m_rate);
		std::erase_if(t.notes, [](const ScoreNote &n) { return n.length <= 0; });
		std::erase_if(t.regions, [](const AudioRegion &r) { return !r.sample || r.sample->Frames() == 0 || r.length <= 0 || r.speed <= 0.0; });
		std::ranges::stable_sort(t.notes, {}, &ScoreNote::start);
		std::ranges::stable_sort(t.regions, {}, &AudioRegion::start);
	}
	for (AutomationLane &l : plan->lanes)
		std::ranges::stable_sort(l.segments, {}, &AutomationSegment::start);
	if (!plan->graph) {
		std::vector<Channel> master(1);
		master[0].strip = std::make_shared<Strip>(m_rate);
		auto graph = MixGraph::Build(std::move(master), m_rate);
		if (!graph)
			return false;
		plan->graph = std::move(*graph);
	}
	Plan *raw = plan.get();
	if (!Send({.type = Command::Type::Swap, .data = raw}))
		return false;
	(void)plan.release();
	return true;
}

void Engine::PreviewSample(SamplePtr sample, float gain) {
	auto slot = std::make_unique<PreviewSlot>();
	slot->sample = std::move(sample);
	slot->gain = gain;
	if (Send({.type = Command::Type::Preview, .data = slot.get()}))
		(void)slot.release();
}

void Engine::PreviewInstrument(std::shared_ptr<Instrument> instrument) {
	auto slot = std::make_unique<PreviewSlot>();
	slot->instrument = std::move(instrument);
	if (Send({.type = Command::Type::Preview, .data = slot.get()}))
		(void)slot.release();
}

void Engine::SetMetronome(bool on, float gain) noexcept {
	m_metronomeGain.store(gain, std::memory_order_relaxed);
	m_metronome.store(on, std::memory_order_relaxed);
}

void Engine::Collect() noexcept {
	while (const auto garbage = m_garbage.Pop()) {
		delete garbage->plan;
		delete garbage->preview;
	}
}

void Engine::Tap(std::span<float> left, std::span<float> right) const noexcept {
	const size_t n = std::min({left.size(), right.size(), kTapFrames});
	const size_t head = m_tapHead.load(std::memory_order_acquire);
	for (size_t i = 0; i < n; ++i) {
		const size_t at = (head + kTapFrames - n + i) % kTapFrames;
		left[i] = m_tapLeft[at].load(std::memory_order_relaxed);
		right[i] = m_tapRight[at].load(std::memory_order_relaxed);
	}
}

// ── Côté audio ──────────────────────────────────────────────────────────────

void Engine::Discard(const Garbage &garbage) noexcept {
	// File pleine : l'interface ne ramasse plus rien. Mieux vaut perdre la mémoire que bloquer ici.
	(void)m_garbage.Push(garbage);
}

void Engine::PushEvent(size_t track, const NoteEvent &event) noexcept {
	uint32_t &count = m_eventCount[track];
	auto &events = m_events[track];
	if (count == kMaxEvents) {
		if (event.type == NoteEvent::Type::On)
			return;
		--count; // un relâchement ne se perd pas : la note resterait coincée
	}
	size_t at = count++;
	while (at > 0 && events[at - 1].frame > event.frame) {
		events[at] = events[at - 1];
		--at;
	}
	events[at] = event;
}

void Engine::ReleaseNotes(uint32_t frame) noexcept {
	for (size_t i = 0; i < m_noteCount; ++i)
		PushEvent(m_notes[i].track, {.type = NoteEvent::Type::Off, .key = m_notes[i].key, .frame = frame, .id = m_notes[i].id});
	m_noteCount = 0;
}

void Engine::ReleaseRegions() noexcept {
	for (RegionVoice &v : m_regions)
		v.releasing = true;
}

void Engine::ReleaseLanes() noexcept {
	if (m_plan)
		for (const AutomationLane &lane : m_plan->lanes)
			lane.target->Release(lane.param);
}

void Engine::StartRegion(size_t track, size_t index, double tick, size_t frame) noexcept {
	const AudioRegion &r = m_plan->tracks[track].regions[index];
	RegionVoice *voice = nullptr;
	for (RegionVoice &v : m_regions)
		if (!v.active) {
			voice = &v;
			break;
		}
	if (!voice)
		return;
	*voice = RegionVoice{};
	const double native = double(r.sample->sampleRate);
	voice->play = {.sample = r.sample.get(),
				   .start = r.reverse ? 0.0 : std::clamp(r.offset * native, 0.0, double(r.sample->Frames())),
				   .end = r.reverse ? std::clamp(double(r.sample->Frames()) - r.offset * native, 0.0, double(r.sample->Frames())) : double(r.sample->Frames()),
				   .speed = r.speed * native / double(m_rate),
				   .loop = r.loop,
				   .reverse = r.reverse,
				   .fadeIn = std::max(double(r.fadeIn), kMinFade) * double(m_rate),
				   .fadeOut = std::max(double(r.fadeOut), kMinFade) * double(m_rate)};
	const double length = double(r.length) / m_ticksPerFrame;
	voice->total = r.loop ? length : std::min(length, voice->play.Length());
	voice->index = std::max(tick - double(r.start), 0.0) / m_ticksPerFrame;
	voice->gate = voice->index > 0.0 ? 0.f : 1.f; // reprise au milieu : ouverture en douceur
	voice->gain = r.gain;
	voice->track = uint32_t(track);
	voice->region = r.id;
	voice->wait = uint32_t(frame);
	voice->active = true;
}

void Engine::Locate(double tick, bool chaseRegions) noexcept {
	m_tick = tick;
	if (!m_plan)
		return;
	const auto at = int64_t(std::ceil(tick - kTickSlack));
	for (size_t t = 0; t < m_plan->tracks.size(); ++t) {
		const TrackPlan &track = m_plan->tracks[t];
		m_noteCursor[t] = size_t(std::ranges::lower_bound(track.notes, at, {}, &ScoreNote::start) - track.notes.begin());
		m_regionCursor[t] = size_t(std::ranges::lower_bound(track.regions, at, {}, &AudioRegion::start) - track.regions.begin());
		if (!chaseRegions)
			continue;
		for (size_t i = 0; i < m_regionCursor[t]; ++i) { // extraits commencés avant : repris en cours
			const AudioRegion &r = track.regions[i];
			if (r.start + r.length <= at)
				continue;
			const bool alive = std::ranges::any_of(m_regions, [&](const RegionVoice &v) { return v.active && !v.releasing && v.track == t && v.region == r.id; });
			if (!alive)
				StartRegion(t, i, tick, 0);
		}
	}
}

void Engine::Adopt() noexcept {
	Plan *next = m_pending;
	m_pending = nullptr;
	ReleaseLanes();
	const auto trackOf = [&](uint32_t old) -> int {
		const TrackPlan &from = m_plan->tracks[old];
		for (size_t t = 0; t < next->tracks.size(); ++t)
			if (next->tracks[t].id == from.id)
				return next->tracks[t].instrument == from.instrument ? int(t) : -1;
		return -1;
	};
	if (m_plan) {
		// Notes en cours : gardées si la note existe encore, relâchées sinon.
		size_t kept = 0;
		for (size_t i = 0; i < m_noteCount; ++i) {
			ActiveNote note = m_notes[i];
			const int t = trackOf(note.track);
			if (t < 0)
				continue; // piste ou instrument disparu : plus rien à relâcher
			note.track = uint32_t(t);
			const auto &notes = next->tracks[size_t(t)].notes;
			const auto first = std::ranges::lower_bound(notes, note.start, {}, &ScoreNote::start);
			const auto same = std::find_if(first, notes.end(), [&](const ScoreNote &n) { return n.start != note.start || n.key == note.key; });
			if (same != notes.end() && same->start == note.start) {
				note.end = double(same->start + same->length);
				m_notes[kept++] = note;
			} else {
				PushEvent(size_t(t), {.type = NoteEvent::Type::Off, .key = note.key, .id = note.id});
			}
		}
		m_noteCount = kept;
		// Extraits : transférés s'ils lisent toujours le même son au même endroit.
		for (RegionVoice &v : m_regions) {
			if (!v.active)
				continue;
			int t = -1;
			const TrackPlan &from = m_plan->tracks[v.track];
			for (size_t i = 0; i < next->tracks.size(); ++i)
				if (next->tracks[i].id == from.id)
					t = int(i);
			if (t < 0) {
				v.active = false;
				continue;
			}
			v.track = uint32_t(t);
			if (v.releasing)
				continue;
			const auto &regions = next->tracks[size_t(t)].regions;
			const auto now = std::ranges::find(regions, v.region, &AudioRegion::id);
			const auto old = std::ranges::find(from.regions, v.region, &AudioRegion::id);
			const bool same = now != regions.end() && old != from.regions.end() && now->sample == old->sample && now->start == old->start && now->offset == old->offset &&
							  now->speed == old->speed && now->loop == old->loop && now->reverse == old->reverse && double(now->start + now->length) > m_tick;
			if (!same) {
				v.releasing = true;
				continue;
			}
			v.gain = now->gain;
			const double length = double(now->length) / m_ticksPerFrame;
			// Raccourci en deçà de la lecture : il reste de quoi s'éteindre sans clic.
			v.total = std::max(now->loop ? length : std::min(length, v.play.Length()), v.index + kMinFade * double(m_rate));
			v.play.fadeIn = std::max(double(now->fadeIn), kMinFade) * double(m_rate);
			v.play.fadeOut = std::max(double(now->fadeOut), kMinFade) * double(m_rate);
		}
		m_retired = m_plan.release();
		m_retireFrames = size_t(m_rate * kGateSeconds) + 2 * kBlockFrames;
	}
	m_plan.reset(next);
	std::ranges::fill(m_laneHint, size_t{0});
	Locate(m_tick, m_playing);
}

void Engine::Handle(const Command &c) noexcept {
	const auto trackById = [&](uint32_t id) -> int {
		if (m_plan)
			for (size_t t = 0; t < m_plan->tracks.size(); ++t)
				if (m_plan->tracks[t].id == id && m_plan->tracks[t].instrument)
					return int(t);
		return -1;
	};
	switch (c.type) {
	case Command::Type::Swap:
		m_pending = static_cast<Plan *>(c.data);
		break;
	case Command::Type::Play:
		if (!m_playing && m_plan) {
			m_playing = true;
			m_played = 0;
			m_ticksPerFrame = double(m_plan->transport->Get(Plan::kBpm)) * double(kTicksPerBeat) / 60.0 / double(m_rate);
			Locate(m_tick, true);
		}
		break;
	case Command::Type::Pause:
		m_playing = false;
		ReleaseNotes(0);
		ReleaseRegions();
		ReleaseLanes();
		break;
	case Command::Type::Seek:
		ReleaseNotes(0);
		ReleaseRegions();
		if (!m_playing)
			ReleaseLanes();
		Locate(std::max(c.tick, 0.0), m_playing);
		break;
	case Command::Type::NoteOn:
	case Command::Type::NoteOff:
		if (const int t = trackById(c.track); t >= 0) {
			const uint32_t id = kLiveNote | c.key;
			PushEvent(size_t(t), {.type = NoteEvent::Type::Off, .key = c.key, .id = id}); // touche répétée
			if (c.type == Command::Type::NoteOn)
				PushEvent(size_t(t), {.type = NoteEvent::Type::On, .key = c.key, .id = id, .velocity = c.value});
		}
		break;
	case Command::Type::Preview:
		if (m_preview)
			Discard({.preview = m_preview});
		m_preview = static_cast<PreviewSlot *>(c.data);
		m_previewIndex = 0.0;
		m_previewEventCount = 0;
		break;
	case Command::Type::PreviewOn:
	case Command::Type::PreviewOff:
		if (m_previewEventCount < m_previewEvents.size())
			m_previewEvents[m_previewEventCount++] = {
				.type = c.type == Command::Type::PreviewOn ? NoteEvent::Type::On : NoteEvent::Type::Off, .key = c.key, .id = kLiveNote | c.key, .velocity = c.value};
		break;
	case Command::Type::PreviewStop:
		if (m_preview)
			Discard({.preview = m_preview});
		m_preview = nullptr;
		break;
	case Command::Type::Panic:
		m_noteCount = 0;
		for (RegionVoice &v : m_regions)
			v.active = false;
		if (m_plan) {
			for (size_t t = 0; t < m_plan->tracks.size(); ++t) {
				m_eventCount[t] = 0;
				if (m_plan->tracks[t].instrument)
					m_plan->tracks[t].instrument->Reset();
			}
			m_plan->graph->Reset();
		}
		if (m_preview)
			Discard({.preview = m_preview});
		m_preview = nullptr;
		break;
	}
}

void Engine::Automate() noexcept {
	for (size_t i = 0; i < m_plan->lanes.size(); ++i) {
		const AutomationLane &lane = m_plan->lanes[i];
		const auto after = std::upper_bound(lane.segments.begin(), lane.segments.end(), m_tick + kTickSlack, [](double tick, const AutomationSegment &s) { return tick < double(s.start); });
		if (after == lane.segments.begin()) {
			lane.target->Release(lane.param);
			continue;
		}
		const AutomationSegment &s = *(after - 1);
		if (s.curve.Empty())
			continue;
		const double at = double(s.shift - s.start);
		const double local = m_tick < double(s.end) ? s.repeat.Fold(m_tick + kTickSlack + at) : s.repeat.FoldBefore(double(s.end) + at);
		lane.target->Automate(lane.param, s.curve.ValueAt(float(local), m_laneHint[i]));
	}
}

/// Déclenche ce qui tombe dans `[startTick, endTick)`, trames `from` … `from + frames` du bloc.
void Engine::Sequence(size_t from, size_t frames, double startTick, double endTick, double beatsFrom) noexcept {
	const auto frameOf = [&](double tick) {
		const double f = std::ceil((tick - startTick) / m_ticksPerFrame - 1e-6);
		return uint32_t(from + size_t(std::clamp(f, 0.0, double(frames > 0 ? frames - 1 : 0))));
	};
	// Fins d'abord : une note répétée relâche la précédente avant de repartir.
	for (size_t i = 0; i < m_noteCount;) {
		const ActiveNote &note = m_notes[i];
		if (note.end < endTick - kTickSlack) {
			PushEvent(note.track, {.type = NoteEvent::Type::Off, .key = note.key, .frame = frameOf(note.end), .id = note.id});
			m_notes[i] = m_notes[--m_noteCount];
		} else {
			++i;
		}
	}
	for (size_t t = 0; t < m_plan->tracks.size(); ++t) {
		const TrackPlan &track = m_plan->tracks[t];
		for (size_t &cursor = m_noteCursor[t]; cursor < track.notes.size() && double(track.notes[cursor].start) < endTick - kTickSlack; ++cursor) {
			const ScoreNote &n = track.notes[cursor];
			if (!track.instrument)
				continue;
			const uint32_t id = m_nextNote++ & ~kLiveNote, frame = frameOf(double(n.start));
			const double end = double(n.start + n.length);
			if (m_noteCount == kMaxNotes)
				continue;
			PushEvent(t, {.type = NoteEvent::Type::On, .key = n.key, .frame = frame, .id = id, .velocity = n.velocity, .pan = n.pan});
			if (end < endTick - kTickSlack)
				PushEvent(t, {.type = NoteEvent::Type::Off, .key = n.key, .frame = std::max(frameOf(end), frame), .id = id});
			else
				m_notes[m_noteCount++] = {.track = uint32_t(t), .id = id, .start = n.start, .end = end, .key = n.key};
		}
		for (size_t &cursor = m_regionCursor[t]; cursor < track.regions.size() && double(track.regions[cursor].start) < endTick - kTickSlack; ++cursor)
			StartRegion(t, cursor, double(track.regions[cursor].start), frameOf(double(track.regions[cursor].start)));
	}
	if (m_metronome.load(std::memory_order_relaxed)) {
		const double beat = double(kTicksPerBeat * 4) / double(std::max(m_plan->beatUnit, 1));
		for (double b = std::ceil((beatsFrom - kTickSlack) / beat); b * beat < endTick - kTickSlack && m_clickCount < m_clicks.size(); b += 1.0)
			m_clicks[m_clickCount++] = {frameOf(b * beat), int64_t(b) % std::max(m_plan->beatsPerBar, 1) == 0};
	}
}

/// Avance le transport d'un bloc, en repliant la boucle à la trame près.
void Engine::Advance(size_t frames) noexcept {
	size_t done = 0;
	const bool looping = m_plan->loop && double(m_plan->loopEnd - m_plan->loopStart) > m_ticksPerFrame * 16.0;
	double beatsFrom = m_tick;
	while (done < frames) {
		const double start = m_tick;
		const bool wraps = looping && start < double(m_plan->loopEnd);
		const bool bounded = wraps || m_plan->stopAtEnd;
		const double limit = wraps ? double(m_plan->loopEnd) : double(m_plan->length);
		size_t n = frames - done;
		const double left = bounded ? std::max(std::ceil((limit - start) / m_ticksPerFrame - 1e-6), 0.0) : double(n) + 1.0;
		const bool reached = left <= double(n);
		if (reached)
			n = size_t(left);
		const double end = reached ? limit : start + double(n) * m_ticksPerFrame;
		if (n > 0)
			Sequence(done, n, start, end, beatsFrom);
		done += n;
		m_played += n;
		m_tick = end;
		if (!reached)
			return;
		const auto frame = uint32_t(std::min(done, frames - 1));
		ReleaseNotes(frame);
		ReleaseRegions();
		if (!wraps) {
			// Les courbes gardent leur dernière valeur sur les queues : un fondu final automatisé ne
			// remonte pas. Pause, Seek ou un nouveau plan rendent la main aux réglages.
			m_playing = false;
			return;
		}
		const double restart = double(m_plan->loopStart);
		Locate(restart, false);
		for (size_t t = 0; t < m_plan->tracks.size(); ++t) { // extraits qui enjambent le début de boucle
			const auto &regions = m_plan->tracks[t].regions;
			for (size_t i = 0; i < m_regionCursor[t]; ++i)
				if (regions[i].start + regions[i].length > m_plan->loopStart)
					StartRegion(t, i, restart, done);
		}
		// La fraction de trame dépassée est reportée : la boucle ne dérive pas au fil des tours.
		m_tick = restart + std::max(start + double(n) * m_ticksPerFrame - limit, 0.0);
		beatsFrom = restart;
	}
}

void Engine::RenderRegions(size_t track, float *left, float *right) noexcept {
	const float step = 1.f / (kGateSeconds * m_rate);
	for (RegionVoice &v : m_regions) {
		if (!v.active || v.track != track)
			continue;
		size_t i = std::min<size_t>(v.wait, kBlockFrames);
		v.wait = 0;
		for (; i < kBlockFrames; ++i) {
			v.gate = std::clamp(v.gate + (v.releasing ? -step : step), 0.f, 1.f);
			if ((v.releasing && v.gate <= 0.f) || !v.play.Mix(v.index, v.total, v.gain * v.gate, left[i], right[i])) {
				v.active = false;
				break;
			}
			v.index += 1.0;
		}
	}
}

void Engine::RenderMonitor(float *left, float *right) noexcept {
	if (m_preview) {
		if (m_preview->instrument) {
			std::array<float, kBlockFrames> l, r;
			m_preview->instrument->Process({m_previewEvents.data(), m_previewEventCount}, l.data(), r.data(), kBlockFrames, {.bpm = m_outBpm.load(std::memory_order_relaxed)});
			for (size_t i = 0; i < kBlockFrames; ++i) {
				left[i] += l[i] * m_preview->gain;
				right[i] += r[i] * m_preview->gain;
			}
		}
		if (m_preview->sample) {
			const SamplePlayback play{.sample = m_preview->sample.get(),
									  .end = double(m_preview->sample->Frames()),
									  .speed = double(m_preview->sample->sampleRate / m_rate),
									  .fadeIn = 48.0,
									  .fadeOut = 96.0};
			for (size_t i = 0; i < kBlockFrames; ++i, m_previewIndex += 1.0)
				if (!play.Mix(m_previewIndex, 0.0, m_preview->gain, left[i], right[i]))
					break;
		}
	}
	m_previewEventCount = 0;
	const float gain = m_metronomeGain.load(std::memory_order_relaxed);
	size_t click = 0;
	for (size_t i = 0; i < kBlockFrames; ++i) {
		for (; click < m_clickCount && m_clicks[click].frame <= i; ++click) {
			const float hz = m_clicks[click].accent ? 1760.f : 1175.f;
			m_metronomeVoices.Play({.from = hz, .to = hz, .duration = 0.05f, .level = gain, .attack = 0.001f});
		}
		float send = 0.f;
		m_metronomeVoices.Mix(m_rate, left[i], right[i], send);
	}
	m_clickCount = 0;
}

void Engine::Block() noexcept {
	// Un plan n'est adopté qu'avant toute autre commande du bloc (les évènements déjà posés désignent
	// les pistes par rang) et une fois le précédent rendu ; d'ici là la file attend, dans l'ordre.
	for (bool untouched = true;;) {
		if (m_pending) {
			if (m_retired || !untouched)
				break;
			Adopt();
		}
		const auto command = m_commands.Pop();
		if (!command)
			break;
		Handle(*command);
		untouched = untouched && command->type == Command::Type::Swap;
	}
	std::array<float, kBlockFrames> monitorLeft{}, monitorRight{};
	std::array<float, kBlockFrames> outLeft{}, outRight{};
	uint32_t voices = 0;
	if (m_plan) {
		if (m_playing)
			Automate();
		const float bpm = m_plan->transport->Get(Plan::kBpm);
		m_ticksPerFrame = double(bpm) * double(kTicksPerBeat) / 60.0 / double(m_rate);
		m_outBpm.store(bpm, std::memory_order_relaxed);
		const Transport transport{.bpm = bpm, .beat = m_tick / double(kTicksPerBeat), .playing = m_playing};
		if (m_playing)
			Advance(kBlockFrames);

		MixGraph &graph = *m_plan->graph;
		graph.Begin(kBlockFrames);
		const bool anySolo = std::ranges::any_of(m_plan->tracks, [](const TrackPlan &t) { return t.strip->Soloed(); });
		for (size_t t = 0; t < m_plan->tracks.size(); ++t) {
			const TrackPlan &track = m_plan->tracks[t];
			std::array<float, kBlockFrames> left{}, right{};
			if (track.instrument) {
				track.instrument->Process({m_events[t].data(), m_eventCount[t]}, left.data(), right.data(), kBlockFrames, transport);
				voices += uint32_t(track.instrument->ActiveVoices());
			}
			m_eventCount[t] = 0;
			RenderRegions(t, left.data(), right.data());
			track.strip->Process(left.data(), right.data(), kBlockFrames, !anySolo || track.strip->Soloed());
			graph.Add(track.channel, left.data(), right.data(), kBlockFrames);
		}
		graph.Process(kBlockFrames, transport);
		std::copy_n(graph.Left(0), kBlockFrames, outLeft.data());
		std::copy_n(graph.Right(0), kBlockFrames, outRight.data());

		const size_t tap = std::min<size_t>(m_tapChannel.load(std::memory_order_relaxed), graph.ChannelCount() - 1);
		const size_t head = m_tapHead.load(std::memory_order_relaxed);
		for (size_t i = 0; i < kBlockFrames; ++i) {
			m_tapLeft[(head + i) % kTapFrames].store(graph.Left(tap)[i], std::memory_order_relaxed);
			m_tapRight[(head + i) % kTapFrames].store(graph.Right(tap)[i], std::memory_order_relaxed);
		}
		m_tapHead.store((head + kBlockFrames) % kTapFrames, std::memory_order_release);
	}
	for (const RegionVoice &v : m_regions)
		voices += v.active ? 1u : 0u;
	if (m_safety.load(std::memory_order_relaxed))
		for (size_t i = 0; i < kBlockFrames; ++i)
			m_limiter.Process(outLeft[i], outRight[i], m_rate);
	m_loudness.Process(outLeft.data(), outRight.data(), kBlockFrames);
	RenderMonitor(monitorLeft.data(), monitorRight.data());
	for (size_t i = 0; i < kBlockFrames; ++i) {
		const float l = outLeft[i] + monitorLeft[i], r = outRight[i] + monitorRight[i];
		// Garde-fou : une valeur non finie ne doit jamais atteindre les enceintes.
		m_fifo[i * 2] = std::isfinite(l) ? l : 0.f;
		m_fifo[i * 2 + 1] = std::isfinite(r) ? r : 0.f;
	}
	if (m_retired) {
		if (m_retireFrames <= kBlockFrames) {
			Discard({.plan = m_retired});
			m_retired = nullptr;
		} else {
			m_retireFrames -= kBlockFrames;
		}
	}
	m_outVoices.store(voices, std::memory_order_relaxed);
	m_outTick.store(m_tick, std::memory_order_relaxed);
	m_outPlayed.store(m_played, std::memory_order_relaxed);
	m_outPlaying.store(m_playing, std::memory_order_release);
}

void Engine::Render(std::span<float> interleaved) noexcept {
	const FlushDenormals guard;
	const auto begin = std::chrono::steady_clock::now();
	const size_t frames = interleaved.size() / 2;
	size_t computed = 0;
	for (size_t done = 0; done < frames;) {
		if (m_fifoRead == kBlockFrames) {
			Block();
			computed += kBlockFrames;
			m_fifoRead = 0;
		}
		const size_t n = std::min(frames - done, kBlockFrames - m_fifoRead);
		std::copy_n(m_fifo.data() + m_fifoRead * 2, n * 2, interleaved.data() + done * 2);
		m_fifoRead += n;
		done += n;
	}
	if (frames == 0)
		return;
	const double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
	// Un petit appel peut calculer un bloc entier dont la suite servira plus tard : on rapporte au
	// son réellement calculé.
	const auto load = float(spent * double(m_rate) / double(std::max(frames, computed)));
	m_outLoad.store(m_outLoad.load(std::memory_order_relaxed) * 0.9f + load * 0.1f, std::memory_order_relaxed);
	if (load > 1.f)
		m_outOverloads.fetch_add(1, std::memory_order_relaxed);
}

} // namespace audio
