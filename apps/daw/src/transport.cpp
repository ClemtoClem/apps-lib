// transport.cpp — Moteur audio, lecture, enregistrement, jeu au clavier et écoute des sons.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>

namespace daw {

void DawApp::OpenEngine() {
	m_output.Close(); // le rappel ne doit plus viser l'ancien moteur
	const float rate = float(m_settings.sampleRate);
	if (!m_engine || m_engine->SampleRate() != rate) {
		m_engine = std::make_unique<audio::Engine>(rate);
		for (const auto &e : m_editors)
			e->doc.plans = PlanBuilder(rate);
		m_publishedSerial = 0;
	}
	m_engine->SetMetronome(m_settings.metronome);
	m_engine->SetSafetyLimiter(m_settings.safetyLimiter);
	m_outputError.clear();
	if (m_options.silent)
		return;
	if (auto opened = m_output.Open(*m_engine, m_settings.outputDevice, m_settings.bufferFrames); !opened) {
		m_outputError = opened.Error();
		Say(i18n::Fmt("daw.message.no.output", m_outputError), true);
	}
}

// ── Transport ───────────────────────────────────────────────────────────────

void DawApp::Play() {
	Publish();
	if (m_engine->Playing())
		return;
	Editor &e = E();
	const double end = double(m_publishedScope.mode == PlayScope::Mode::Song ? e.doc.project.Length() : 0);
	e.start = m_engine->Tick();
	if (end > 0.0 && e.start >= end - 0.5) {
		e.start = 0.0;
		m_engine->Seek(0.0);
	}
	m_engine->Play();
}

void DawApp::Stop() {
	Editor &e = E();
	if (m_recording)
		FinishRecording();
	if (!m_engine->Playing()) // second appui : retour au début, et silence
		e.start = 0.0;
	m_engine->Pause();
	if (e.start == 0.0 && !m_engine->Playing())
		m_engine->Panic();
	m_engine->Seek(e.start);
}

void DawApp::TogglePlay() {
	if (!m_engine->Playing()) {
		Play();
		return;
	}
	if (m_recording)
		FinishRecording();
	m_engine->Pause();
}

void DawApp::SeekTo(double tick) {
	E().start = std::max(0.0, tick);
	m_engine->Seek(E().start);
}

void DawApp::SetScope(PlayScope::Mode mode) {
	if (E().doc.scope.mode == mode)
		return;
	m_engine->Pause();
	E().doc.scope.mode = mode;
	SeekTo(0.0);
}

double DawApp::SongTick() const { return m_publishedScope.mode == PlayScope::Mode::Song ? m_engine->Tick() : -1.0; }

double DawApp::ClipPlayhead(Id id) {
	const Clip *clip = E().ClipAt(id);
	if (!clip)
		return -1.0;
	const double tick = m_engine->Tick();
	if (m_publishedScope.mode == PlayScope::Mode::Clip)
		return m_publishedScope.focus == id ? tick : -1.0;
	if (m_publishedScope.mode == PlayScope::Mode::Beat)
		return clip->group == m_publishedScope.focus ? tick : -1.0;
	if (clip->group == 0)
		return tick >= double(clip->start) && tick < double(clip->End()) ? clip->Motif().Fold(tick - double(clip->start - clip->CurveShift())) : -1.0;
	const Track *beat = P().FindTrack(clip->group);
	if (beat)
		for (const Clip &c : beat->clips)
			if (tick >= double(c.start) && tick < double(c.End()))
				return std::fmod(tick - double(c.start) + double(c.shift), double(beat->PatternLength()));
	return -1.0;
}

int DawApp::BeatStep() {
	const Track *beat = P().FindTrack(E().beat);
	if (!beat || !m_engine->Playing())
		return -1;
	const double tick = m_engine->Tick();
	if (m_publishedScope.mode == PlayScope::Mode::Beat)
		return int(tick / double(beat->stepTicks));
	if (m_publishedScope.mode == PlayScope::Mode::Song)
		for (const Clip &c : beat->clips)
			if (tick >= double(c.start) && tick < double(c.End()))
				return int(std::fmod(tick - double(c.start) + double(c.shift), double(beat->PatternLength())) / double(beat->stepTicks));
	return -1;
}

// ── Enregistrement ──────────────────────────────────────────────────────────

void DawApp::ToggleRecord() {
	if (m_recording) {
		Stop();
		return;
	}
	const Track *t = P().FindTrack(E().track);
	if (!t || t->place != Place::Song || (t->kind != TrackKind::Instrument && t->kind != TrackKind::Audio)) {
		Say(T("daw.message.record.hint"), true);
		return;
	}
	SetScope(PlayScope::Mode::Song);
	if (t->kind == TrackKind::Audio) {
		if (auto started = m_input.Start(m_engine->SampleRate(), m_settings.inputDevice); !started) {
			Say(i18n::Fmt("daw.message.no.input", started.Error()), true);
			return;
		}
	}
	m_recording = true;
	m_recordTrack = t->id;
	m_takes.clear();
	Play();
	m_recordStart = E().start;
}

void DawApp::FinishRecording() {
	m_recording = false;
	Project &p = P();
	Track *t = p.FindTrack(m_recordTrack);
	const double now = m_engine->Tick();
	if (m_input.Active()) {
		audio::SampleBuffer take = m_input.Stop();
		if (!t || take.Frames() < 256)
			return;
		// Le son entendu par l'interprète et celui qu'il joue sont décalés d'environ deux tampons.
		const double latency = 2.0 * double(m_output.BlockFrames()) / double(m_engine->SampleRate());
		Clip c;
		c.id = p.NewId();
		c.start = int64_t(m_recordStart);
		c.offset = std::min(latency, take.Seconds() * 0.5);
		c.length = std::max<int64_t>(1, p.Ticks(take.Seconds() - c.offset));
		c.sample = p.AddSample(MakeSample(i18n::Fmt("daw.record.name", p.samples.size() + 1), std::move(take)));
		E().clip = c.id;
		t->clips.push_back(std::move(c));
		++m_libraryVersion;
		Commit("record");
		return;
	}
	if (!t || m_takes.empty())
		return;
	const double bar = double(p.BarTicks());
	double from = m_takes.front().start, to = from;
	for (Take &k : m_takes) {
		if (k.end < k.start) // touche encore tenue, ou lecture revenue au début de la boucle
			k.end = std::max(now, k.start + double(kBeat) / 4.0);
		from = std::min(from, k.start);
		to = std::max(to, k.end);
	}
	Clip c;
	c.id = p.NewId();
	c.start = int64_t(std::floor(from / bar) * bar);
	c.length = std::max<int64_t>(p.BarTicks(), int64_t(std::ceil(to / bar) * bar) - c.start);
	for (const Take &k : m_takes)
		c.notes.push_back({int64_t(k.start) - c.start, std::max<int64_t>(1, int64_t(k.end - k.start)), k.key, k.velocity, 0.f});
	E().clip = E().noteClip = c.id;
	t->clips.push_back(std::move(c));
	m_takes.clear();
	Commit("record");
}

// ── Jeu à la main ───────────────────────────────────────────────────────────

void DawApp::NoteOn(int key, float velocity) {
	if (key < 0 || key > 127)
		return;
	const Track *t = P().FindTrack(E().track);
	// Un extrait ouvert dans le piano roll s'écoute avec l'instrument de sa piste.
	if (m_focusPanel == "pianoroll")
		if (const auto it = E().where.find(E().noteClip); it != E().where.end())
			t = &P().tracks[it->second.first];
	if (!t || t->kind != TrackKind::Instrument)
		return;
	m_held[size_t(key)] = 1;
	m_engine->NoteOn(t->id, uint8_t(key), velocity);
	if (m_recording && t->id == m_recordTrack && m_engine->Playing())
		m_takes.push_back({key, m_engine->Tick(), -1.0, velocity});
}

void DawApp::NoteOff(int key) {
	if (key < 0 || key > 127 || !m_held[size_t(key)])
		return;
	m_held[size_t(key)] = 0;
	for (const Track &t : P().tracks) // la piste choisie a pu changer pendant la note
		if (t.kind == TrackKind::Instrument)
			m_engine->NoteOff(t.id, uint8_t(key));
	if (m_recording)
		for (Take &k : m_takes)
			if (k.key == key && k.end < 0.0)
				k.end = m_engine->Tick();
}

void DawApp::TypingKeyboard() {
	// Deux octaves sur les positions physiques des touches : identique en AZERTY et en QWERTY.
	static constexpr std::array<std::pair<SDL_Scancode, int>, 29> kKeys = {{
		{SDL_SCANCODE_Z, 0}, {SDL_SCANCODE_S, 1}, {SDL_SCANCODE_X, 2}, {SDL_SCANCODE_D, 3}, {SDL_SCANCODE_C, 4}, {SDL_SCANCODE_V, 5}, {SDL_SCANCODE_G, 6}, {SDL_SCANCODE_B, 7},
		{SDL_SCANCODE_H, 8}, {SDL_SCANCODE_N, 9}, {SDL_SCANCODE_J, 10}, {SDL_SCANCODE_M, 11}, {SDL_SCANCODE_Q, 12}, {SDL_SCANCODE_2, 13}, {SDL_SCANCODE_W, 14}, {SDL_SCANCODE_3, 15},
		{SDL_SCANCODE_E, 16}, {SDL_SCANCODE_R, 17}, {SDL_SCANCODE_5, 18}, {SDL_SCANCODE_T, 19}, {SDL_SCANCODE_6, 20}, {SDL_SCANCODE_Y, 21}, {SDL_SCANCODE_7, 22}, {SDL_SCANCODE_U, 23},
		{SDL_SCANCODE_I, 24}, {SDL_SCANCODE_9, 25}, {SDL_SCANCODE_O, 26}, {SDL_SCANCODE_0, 27}, {SDL_SCANCODE_P, 28},
	}};
	const bool allowed = !m_ui->Typing() && m_dialog == Dialog::None && (Events().Mods() & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0;
	for (size_t i = 0; i < kKeys.size(); ++i) {
		const bool down = Events().KeyScan(kKeys[i].first).IsDown();
		if (down && allowed && m_typed[i] < 0) {
			m_typed[i] = std::clamp(m_octave * 12 + 12 + kKeys[i].second, 0, 127);
			NoteOn(m_typed[i], m_velocity);
		} else if (!down && m_typed[i] >= 0) {
			NoteOff(std::exchange(m_typed[i], -1));
		}
	}
}

// ── Écoute du navigateur (bus séparé du master) ─────────────────────────────

void DawApp::StopAudition() {
	m_engine->StopPreview();
	m_auditionOff = -1.0;
	m_auditionId.clear();
}

void DawApp::Audition(const Preset &preset) {
	StopAudition();
	if (!preset.soundFont.empty()) {
		AuditionProgram(preset.soundFont.string(), 0);
		return;
	}
	std::vector<audio::SamplePtr> sounds(audio::InstrumentInfo(preset.state.kind).samples);
	for (size_t i = 0; i < sounds.size(); ++i)
		if (const Sample *s = P().FindSample(preset.state.samples.At(i)))
			sounds[i] = s->data;
	std::shared_ptr<audio::Instrument> instrument = audio::MakeInstrument(preset.state.kind, m_engine->SampleRate(), sounds);
	for (size_t i = 0; i < preset.state.values.size(); ++i)
		instrument->Params().Set(i, preset.state.values[i]);
	AuditionInstrument(std::move(instrument), preset.previewKey);
	m_auditionId = preset.id;
}

void DawApp::AuditionFile(const std::filesystem::path &path) {
	m_auditionId = path.string();
	jobs::ThreadPool::Global().Submit([inbox = m_inbox, this, path] {
		auto loaded = LoadSample(path);
		inbox->Post([this, path, sample = loaded ? loaded->data : nullptr, error = loaded ? std::string() : loaded.Error()] {
			if (m_auditionId != path.string()) // un autre son a été demandé entre-temps
				return;
			if (!sample) {
				Say(i18n::Fmt("daw.message.import.failed", path.filename().string(), error), true);
				return;
			}
			AuditionSample(sample);
			m_auditionId = path.string();
		});
	});
}

} // namespace daw
