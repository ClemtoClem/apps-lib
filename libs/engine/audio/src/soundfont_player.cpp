#include "soundfont_player.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <tuple>
#include <utility>

namespace audio {

namespace {

enum Param : size_t { kTranspose, kTune, kAttackScale, kDecayScale, kReleaseScale, kBrightness, kModWheel, kExpression, kWidth, kVelocity, kLevel, kPitchBend, kReverb, kRoomSize, kDamping, kChorus, kChorusRate, kChorusDepth };
constexpr ParamInfo kInfos[] = {
	{"transpose", -36.f, 36.f, 0.f, ParamScale::Integer, ParamUnit::Semitones},
	{"tune", -1.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Semitones},
	{"attack_scale", 0.25f, 8.f, 1.f, ParamScale::Logarithmic, ParamUnit::None},
	{"decay_scale", 0.25f, 8.f, 1.f, ParamScale::Logarithmic, ParamUnit::None},
	{"release_scale", 0.25f, 8.f, 1.f, ParamScale::Logarithmic, ParamUnit::None},
	{"brightness", 0.f, 1.f, 0.5f, ParamScale::Linear, ParamUnit::Percent},
	{"mod_wheel", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent},
	{"expression", 0.f, 1.f, 1.f, ParamScale::Linear, ParamUnit::Percent},
	{"width", 0.f, 1.f, 1.f, ParamScale::Linear, ParamUnit::Percent},
	{"velocity", 0.f, 1.f, 1.f, ParamScale::Linear, ParamUnit::Percent},
	{"level", 0.f, 2.f, 1.f, ParamScale::Fader, ParamUnit::Gain},
	{"pitch_bend", -24.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Semitones},
	{"reverb", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent, {}, "space"},
	{"room_size", 0.f, 1.f, 0.5f, ParamScale::Linear, ParamUnit::Percent, {}, "space"},
	{"damping", 0.f, 1.f, 0.4f, ParamScale::Linear, ParamUnit::Percent, {}, "space"},
	{"chorus", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent, {}, "space"},
	{"chorus_rate", 0.05f, 5.f, 0.4f, ParamScale::Logarithmic, ParamUnit::Hertz, {}, "space"},
	{"chorus_depth", 0.f, 1.f, 0.5f, ParamScale::Linear, ParamUnit::Percent, {}, "space"},
};

constexpr size_t kStep = 32;			///< tranche de contrôle : enveloppes, hauteur et filtre
constexpr float kSilence = 1.6e-5f;		///< −96 dB
constexpr float kRangeDb = 96.f;		///< dynamique parcourue en une durée de déclin : la norme dit 100, les lecteurs de référence 96
constexpr float kFilterOpen = 13500.f;	///< centièmes : au-delà, le filtre est contourné
constexpr float kOutput = 0.5f;			///< marge d'accord : un son plein tient sous le maximum
/// Les cartes de référence n'appliquent que 40 % de l'atténuation écrite, et les banques sont réglées sur elles.
constexpr float kAttenuationScale = 0.4f;
/// Renfort permis à une atténuation négative, en centibels : la réserve qu'un lecteur MIDI garde avec
/// son volume de canal à 100 sur 127.
constexpr float kBoost = 41.5f;
/// Part d'une région envoyée à la réverbération et au chorus quand la banque n'écrit rien, ce qui est
/// le cas de la plupart : le bouton doit agir quand même. Son envoi, de 0 à 100 %, fait le reste.
constexpr float kBaseSend = 0.5f;
constexpr float kTwoPi = 2.f * std::numbers::pi_v<float>;
constexpr float kChorusDelay = 0.012f, kChorusSweep = 0.008f; ///< secondes

/// Durée d'un générateur en « timecents ».
[[nodiscard]] float Seconds(float timecents) noexcept { return timecents <= -32000.f ? 0.f : std::exp2(timecents / 1200.f); }
/// Fréquence d'un générateur en centièmes absolus (0 : 8,176 Hz).
[[nodiscard]] float Hertz(float cents) noexcept { return 8.1757989f * std::exp2(cents / 1200.f); }

/// Courbe concave de la norme : raide près du maximum, en décibels.
[[nodiscard]] float Concave(float x) noexcept { return x >= 1.f ? 1.f : x <= 0.f ? 0.f : std::min(-(40.f / 96.f) * std::log10(1.f - x), 1.f); }

[[nodiscard]] float Convex(float x) noexcept { return 1.f - Concave(1.f - x); }

/// Valeur d'une source de lien : −1…1 ou 0…1 selon son codage.
[[nodiscard]] float Source(uint16_t code, float key, float velocity, float wheel, float expression) noexcept {
	const int index = code & 0x7F;
	float raw = 0.f; // 0…127
	if (code & 0x80) {
		switch (index) {
		case 1: raw = wheel; break;
		case 11: raw = expression; break;
		case 7: raw = 127.f; break;
		case 8: case 10: raw = 64.f; break;
		default: break;
		}
	} else {
		switch (index) {
		case 0: return 1.f; // aucune source : constante
		case 2: raw = velocity; break;
		case 3: raw = key; break;
		case 14: raw = 64.f; break; // molette de hauteur au centre
		case 16: raw = 2.f; break;	// son étendue, en demi-tons
		default: break;
		}
	}
	const bool negative = (code & 0x100) != 0, bipolar = (code & 0x200) != 0;
	const int curve = code >> 10;
	if (curve == 0 || curve == 3) {
		float x = raw / 128.f;
		if (curve == 3)
			x = raw >= 64.f ? 1.f : 0.f;
		if (negative)
			x = 1.f - x;
		return bipolar ? 2.f * x - 1.f : x;
	}
	const auto shape = [&](float x) { return curve == 1 ? Concave(x) : Convex(x); };
	const float x = raw / 127.f, way = negative ? 1.f - x : x;
	if (!bipolar)
		return shape(way);
	const float centered = 2.f * way - 1.f;
	return centered >= 0.f ? shape(centered) : -shape(-centered);
}

} // namespace

std::span<const ParamInfo> SoundFontPlayer::Infos() noexcept { return kInfos; }

SoundFontPlayer::SoundFontPlayer(float rate, SamplePtr sound)
	: Instrument(InstrumentKind::SoundFont, kInfos, rate), m_sound(std::move(sound)), m_program(m_sound ? m_sound->program.get() : nullptr),
	  m_rooms{Reverb(rate), Reverb(rate, 23.f)}, m_chorusLine(size_t((kChorusDelay + kChorusSweep) * rate) + 8) {
	static_assert(std::size(kInfos) == kParams && kStep <= std::tuple_size_v<decltype(Send::input)>);
	for (Reverb &r : m_rooms)
		r.SetMix(1.f);
}

void SoundFontPlayer::Reset() noexcept {
	for (Voice &v : m_voices)
		v.active = false;
	for (Reverb &r : m_rooms)
		r.Reset();
	m_chorusLine.Clear();
	m_chorusPhase = 0.f;
	m_bend = Params().Get(kPitchBend);
	m_reverb.amount = m_chorus.amount = 0.f;
}

void SoundFontPlayer::Envelope::Advance(float seconds) noexcept {
	while (seconds > 0.f) {
		const auto timed = [&](float length, Stage next) {
			const float left = length - elapsed;
			if (left > seconds) {
				elapsed += seconds;
				seconds = 0.f;
			} else {
				seconds -= std::max(left, 0.f);
				elapsed = 0.f;
				stage = next;
			}
		};
		switch (stage) {
		case Stage::Delay: timed(delay, Stage::Attack); break;
		case Stage::Attack:
			timed(attack, Stage::Hold);
			value = stage == Stage::Attack ? elapsed / attack : 1.f;
			break;
		case Stage::Hold: timed(hold, Stage::Decay); break;
		case Stage::Decay:
			value -= decay > 0.f ? seconds / decay : 1.f;
			seconds = 0.f;
			if (value <= sustain) {
				value = sustain;
				stage = Stage::Sustain;
			}
			break;
		case Stage::Release:
			value -= release > 0.f ? seconds / release : 1.f;
			if (value <= 0.f) {
				value = 0.f;
				stage = Stage::Done;
			}
			seconds = 0.f;
			break;
		case Stage::Sustain:
		case Stage::Done: seconds = 0.f; break;
		}
	}
}

void SoundFontPlayer::Update(const Transport &) noexcept {
	for (size_t i = 0; i < kParams; ++i)
		m_p[i] = Params().Get(i);
	if (m_voices.ActiveCount() == 0)
		m_bend = m_p[kPitchBend]; // rien à plier : la première note part à sa hauteur
	m_reverb.target = m_p[kReverb];
	m_chorus.target = m_p[kChorus];
	for (Reverb &r : m_rooms) {
		r.SetRoomSize(m_p[kRoomSize]);
		r.SetDamping(m_p[kDamping]);
	}
	const std::array<float, 2> controls{std::round(m_p[kModWheel] * 127.f), std::round(m_p[kExpression] * 127.f)};
	if (std::exchange(m_controls, controls) != controls)
		for (Voice &v : m_voices)
			if (v.active)
				Modulate(v);
}

/// Générateurs effectifs d'une voix : ceux de la région, plus ses liens.
void SoundFontPlayer::Modulate(Voice &v) const noexcept {
	for (size_t g = 0; g < kSfGenerators; ++g)
		v.values[g] = float(v.region->generators[g]);
	v.values[size_t(SfGen::Attenuation)] *= kAttenuationScale;
	const auto source = [&](uint16_t code) { return Source(code, float(v.key), float(v.velocity), m_controls[0], m_controls[1]); };
	for (const SoundModulator &m : v.region->modulators) {
		float x = source(m.source) * source(m.amountSource) * float(m.amount);
		if (m.transform == 2)
			x = std::fabs(x);
		v.values[m.destination] += x;
	}
}

void SoundFontPlayer::Handle(const NoteEvent &event) noexcept {
	if (!m_program)
		return;
	if (event.type != NoteEvent::Type::On) {
		for (Voice &v : m_voices)
			if (v.active && (event.type == NoteEvent::Type::AllOff || v.id == event.id))
				Release(v);
		return;
	}
	const int key = std::clamp(int(event.key) + int(std::lround(m_p[kTranspose])), 0, 127);
	const int velocity = std::clamp(int(std::lround(127.f * (1.f + m_p[kVelocity] * (event.velocity - 1.f)))), 1, 127);
	++m_batch;
	for (const SoundRegion &r : m_program->regions)
		if (key >= r.keyLow && key <= r.keyHigh && velocity >= r.velocityLow && velocity <= r.velocityHigh)
			Start(r, event, key, velocity);
}

void SoundFontPlayer::Start(const SoundRegion &region, const NoteEvent &event, int key, int velocity) noexcept {
	const SoundRecording &recording = m_program->recordings[region.recording];
	const auto frames = int64_t(recording.data.size());
	/// Position dans l'enregistrement, décalages fin et grossier compris.
	const auto at = [&](int64_t base, SfGen fine, SfGen coarse) { return size_t(std::clamp<int64_t>(base + region.Get(fine) + 32768 * int64_t(region.Get(coarse)), 0, frames)); };
	const size_t start = at(0, SfGen::StartOffset, SfGen::StartCoarse), end = at(frames, SfGen::EndOffset, SfGen::EndCoarse);
	if (start + 1 >= end)
		return;
	if (const int group = region.Get(SfGen::ExclusiveClass); group != 0) // charleston fermé : coupe l'ouvert
		for (Voice &v : m_voices)
			if (v.active && v.batch != m_batch && v.region->Get(SfGen::ExclusiveClass) == group && !v.choked) {
				Release(v);
				v.volume.release = 0.05f; // −60 dB en 30 ms environ
				v.choked = true;
			}
	Voice &v = m_voices.Allocate();
	v = {};
	v.region = &region;
	v.recording = &recording;
	v.id = event.id;
	v.batch = m_batch;
	v.pan = event.pan;
	v.key = uint8_t(region.Get(SfGen::KeyNumber) >= 0 ? region.Get(SfGen::KeyNumber) : key);
	v.velocity = uint8_t(region.Get(SfGen::Velocity) > 0 ? region.Get(SfGen::Velocity) : velocity);
	v.position = double(start);
	v.end = end;
	v.loopStart = at(recording.loopStart, SfGen::LoopStartOffset, SfGen::LoopStartCoarse);
	v.loopEnd = std::min(at(recording.loopEnd, SfGen::LoopEndOffset, SfGen::LoopEndCoarse), end);
	if ((region.Get(SfGen::SampleModes) & 1) == 0 || v.loopStart + 1 >= v.loopEnd)
		v.loopEnd = 0; // pas de boucle
	Modulate(v);
	const auto get = [&](SfGen g) { return v.values[size_t(g)]; };
	const float away = 60.f - float(v.key);
	const auto shape = [&](Envelope &e, SfGen delay, SfGen attack, SfGen hold, SfGen decay, SfGen release, SfGen keyHold, SfGen keyDecay) {
		e.delay = Seconds(get(delay));
		e.attack = Seconds(get(attack)) * m_p[kAttackScale];
		e.hold = Seconds(get(hold) + away * get(keyHold));
		e.decay = Seconds(get(decay) + away * get(keyDecay)) * m_p[kDecayScale];
		e.release = Seconds(get(release)) * m_p[kReleaseScale];
		e.Start();
	};
	shape(v.volume, SfGen::VolEnvDelay, SfGen::VolEnvAttack, SfGen::VolEnvHold, SfGen::VolEnvDecay, SfGen::VolEnvRelease, SfGen::KeyToVolHold, SfGen::KeyToVolDecay);
	shape(v.modulation, SfGen::ModEnvDelay, SfGen::ModEnvAttack, SfGen::ModEnvHold, SfGen::ModEnvDecay, SfGen::ModEnvRelease, SfGen::KeyToModHold, SfGen::KeyToModDecay);
	v.volume.sustain = 1.f - std::clamp(get(SfGen::VolEnvSustain) / (kRangeDb * 10.f), 0.f, 1.f);
	v.modulation.sustain = 1.f - std::clamp(get(SfGen::ModEnvSustain) / 1000.f, 0.f, 1.f);
	// Une attaque plus courte qu'une tranche part au plein niveau : la frappe garde son mordant.
	v.fresh = v.volume.delay < 0.002f && v.volume.attack < 0.002f;
	if (v.fresh) {
		v.volume.stage = Envelope::Stage::Hold;
		v.volume.value = 1.f;
	}
	v.active = true;
}

void SoundFontPlayer::Release(Voice &v) noexcept {
	using Stage = Envelope::Stage;
	if (v.volume.stage < Stage::Release) {
		if (v.volume.stage <= Stage::Attack) // l'attaque est en amplitude, la suite en décibels
			v.volume.value = 1.f + 20.f * std::log10(std::max(v.volume.value, 1e-5f)) / kRangeDb;
		v.volume.stage = Stage::Release;
	}
	if (v.modulation.stage < Stage::Release) {
		if (v.modulation.stage <= Stage::Attack)
			v.modulation.value = Convex(v.modulation.value);
		v.modulation.stage = Stage::Release;
	}
}

void SoundFontPlayer::Render(float *left, float *right, size_t frames) noexcept {
	for (size_t done = 0; done < frames;) {
		const size_t n = std::min(kStep, frames - done);
		const float glide = std::min(float(n) / (0.005f * m_rate), 1.f);
		m_bend += (m_p[kPitchBend] - m_bend) * glide;
		for (Send *s : {&m_reverb, &m_chorus}) {
			s->on = s->target > 0.f || s->amount > 1e-5f;
			std::fill_n(s->input.begin(), n, 0.f);
		}
		for (Voice &v : m_voices)
			if (v.active)
				RenderVoice(v, left + done, right + done, n);
		RenderSpace(left + done, right + done, n);
		done += n;
	}
}

/// Ajoute la réverbération et le chorus des envois de la tranche. Éteints, ils ne coûtent rien et
/// repartent d'un état vide.
void SoundFontPlayer::RenderSpace(float *left, float *right, size_t frames) noexcept {
	const float glide = std::min(float(frames) / (0.01f * m_rate), 1.f);
	/// Dosage au début de la tranche et pas par échantillon.
	const auto ramp = [&](Send &s) {
		const float from = s.amount;
		s.amount += (s.target - s.amount) * glide;
		return std::pair(from, (s.amount - from) / float(frames));
	};
	if (m_reverb.on) {
		std::array<float, kStep> a, b;
		for (size_t i = 0; i < frames; ++i)
			a[i] = b[i] = m_reverb.input[i] * 0.025f; // les huit peignes s'additionnent
		m_rooms[0].Process(a.data(), frames);
		m_rooms[1].Process(b.data(), frames);
		auto [amount, step] = ramp(m_reverb);
		for (size_t i = 0; i < frames; ++i, amount += step) {
			left[i] += a[i] * amount;
			right[i] += b[i] * amount;
		}
		if (m_reverb.target <= 0.f && m_reverb.amount <= 1e-5f) {
			m_reverb.amount = 0.f;
			for (Reverb &r : m_rooms)
				r.Reset();
		}
	}
	if (m_chorus.on) {
		const float turn = m_p[kChorusRate] / m_rate, base = kChorusDelay * m_rate, sweep = m_p[kChorusDepth] * kChorusSweep * m_rate;
		auto [amount, step] = ramp(m_chorus);
		for (size_t i = 0; i < frames; ++i, amount += step) {
			m_chorusLine.Write(m_chorus.input[i]);
			left[i] += m_chorusLine.Tap(base + sweep * (0.5f + 0.5f * std::sin(kTwoPi * m_chorusPhase))) * amount;
			right[i] += m_chorusLine.Tap(base + sweep * (0.5f + 0.5f * std::cos(kTwoPi * m_chorusPhase))) * amount; // en quadrature : largeur
			m_chorusPhase += turn;
			m_chorusPhase -= std::floor(m_chorusPhase);
		}
		if (m_chorus.target <= 0.f && m_chorus.amount <= 1e-5f) {
			m_chorus.amount = 0.f;
			m_chorusLine.Clear();
		}
	}
}

void SoundFontPlayer::RenderVoice(Voice &v, float *left, float *right, size_t frames) noexcept {
	const auto get = [&](SfGen g) { return v.values[size_t(g)]; };
	const float seconds = float(frames) / m_rate;
	/// Triangle −1…1 qui part de zéro après son délai.
	const auto lfo = [&](SfGen delay, SfGen rate) {
		const float t = v.age - Seconds(get(delay));
		if (t <= 0.f)
			return 0.f;
		const float turns = t * Hertz(get(rate)) + 0.25f, phase = turns - std::floor(turns);
		return 1.f - 4.f * std::fabs(phase - 0.5f);
	};
	const float sway = lfo(SfGen::ModLfoDelay, SfGen::ModLfoRate), vibrato = lfo(SfGen::VibLfoDelay, SfGen::VibLfoRate);
	const float bend = v.modulation.stage == Envelope::Stage::Attack ? Convex(v.modulation.value) : v.modulation.value;

	// Hauteur.
	const int rootKey = v.region->Get(SfGen::RootKey) >= 0 ? v.region->Get(SfGen::RootKey) : int(v.recording->rootKey);
	const float cents = (float(v.key) - float(rootKey)) * get(SfGen::ScaleTuning) + 100.f * get(SfGen::CoarseTune) + get(SfGen::FineTune) + float(v.recording->correction) + 100.f * (m_p[kTune] + m_bend) +
						bend * get(SfGen::ModEnvToPitch) + sway * get(SfGen::ModLfoToPitch) + vibrato * get(SfGen::VibLfoToPitch);
	const double speed = std::exp2(double(std::clamp(cents, -12000.f, 12000.f)) / 1200.0) * double(v.recording->sampleRate) / double(m_rate);

	// Filtre.
	const float cutoff = std::clamp(get(SfGen::FilterCutoff) + bend * get(SfGen::ModEnvToFilter) + sway * get(SfGen::ModLfoToFilter), 1500.f, kFilterOpen) + (m_p[kBrightness] - 0.5f) * 9600.f;
	const float resonance = std::clamp(get(SfGen::FilterQ), 0.f, 960.f);
	const bool filtered = cutoff < kFilterOpen || resonance > 0.f;
	float makeup = 1.f;
	if (filtered) {
		const float q = 0.70711f * std::pow(10.f, resonance / 200.f);
		makeup = std::sqrt(0.70711f / q);
		if (!v.filtered || std::fabs(cutoff - v.cutoff) > 2.f) {
			v.filter.Design(BiQuadKind::LowPass, m_rate, std::clamp(Hertz(cutoff), 20.f, m_rate * 0.45f), q);
			v.cutoff = cutoff;
		}
	}
	v.filtered = filtered;

	// Volume à la fin de la tranche ; il y va en ligne droite.
	v.volume.Advance(seconds);
	v.modulation.Advance(seconds);
	v.age += seconds;
	const float envelope = v.volume.stage == Envelope::Stage::Done ? 0.f : v.volume.stage <= Envelope::Stage::Attack ? v.volume.value : FromDb((v.volume.value - 1.f) * kRangeDb);
	const float gain = envelope * FromDb(0.1f * (sway * get(SfGen::ModLfoToVolume) - std::max(get(SfGen::Attenuation), -kBoost))) * makeup * m_p[kLevel] * kOutput;
	const StereoGain pan = Pan(std::clamp(get(SfGen::Pan) / 500.f * m_p[kWidth] + v.pan, -1.f, 1.f));
	const float goalLeft = gain * pan.left, goalRight = gain * pan.right;
	if (v.fresh) {
		v.left = goalLeft;
		v.right = goalRight;
		v.fresh = false;
	}
	const float stepLeft = (goalLeft - v.left) / float(frames), stepRight = (goalRight - v.right) / float(frames);

	const std::vector<float> &data = v.recording->data;
	const bool looping = v.loopEnd > 0 && !(v.region->Get(SfGen::SampleModes) == 3 && v.Released());
	const size_t limit = looping ? v.loopEnd : v.end;
	const double span = double(v.loopEnd) - double(v.loopStart);
	const auto fetch = [&](size_t i) { return i < limit ? data[i] : looping ? data[v.loopStart + (i - v.loopEnd) % (v.loopEnd - v.loopStart)] : 0.f; };
	const auto weight = [&](SfGen send) { return kBaseSend + (1.f - kBaseSend) * std::clamp(get(send) / 1000.f, 0.f, 1.f); };
	const float toReverb = m_reverb.on ? weight(SfGen::ReverbSend) : 0.f, toChorus = m_chorus.on ? weight(SfGen::ChorusSend) : 0.f;
	const bool sent = m_reverb.on || m_chorus.on;
	for (size_t i = 0; i < frames; ++i) {
		if (v.position >= double(limit)) {
			if (!looping) {
				v.active = false;
				return;
			}
			v.position = double(v.loopStart) + std::fmod(v.position - double(v.loopStart), span);
		}
		const auto index = size_t(v.position);
		const float t = float(v.position - double(index));
		const float a = index > 0 ? data[index - 1] : 0.f, b = data[index];
		const bool inside = index + 2 < limit;
		const float c = inside ? data[index + 1] : fetch(index + 1), d = inside ? data[index + 2] : fetch(index + 2);
		float x = b + 0.5f * t * (c - a + t * (2.f * a - 5.f * b + 4.f * c - d + t * (3.f * (b - c) + d - a)));
		if (filtered)
			x = v.filter.Step(x);
		v.left += stepLeft;
		v.right += stepRight;
		left[i] += x * v.left;
		right[i] += x * v.right;
		if (sent) {
			const float mono = 0.5f * x * (v.left + v.right);
			m_reverb.input[i] += mono * toReverb;
			m_chorus.input[i] += mono * toChorus;
		}
		v.position += speed;
	}
	// Un palier inaudible ne remontera pas.
	if (v.volume.stage == Envelope::Stage::Done || (v.volume.stage >= Envelope::Stage::Decay && envelope < kSilence))
		v.active = false;
}

} // namespace audio
