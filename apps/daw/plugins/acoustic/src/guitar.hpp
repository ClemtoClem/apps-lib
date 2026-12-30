#pragma once
// Guitares, basses, harpes, luths et cordes frappées : corde pincée de Karplus-Strong étendue.
#include "common.hpp"

namespace {

/// Corde : ligne de retard bouclée sur un filtre doux et un passe-tout d'accord.
struct Wire {
	std::vector<float> line;
	size_t at = 0, length = 100;
	float tune = 0.f, allpass = 0.f, lastIn = 0.f, low = 0.f, keep = 0.99f, soft = 0.5f;

	/// `seconds` : durée pour perdre 60 dB.
	void Tune(float rate, float hz, float softness, float seconds) noexcept {
		soft = softness;
		keep = std::pow(10.f, -3.f / std::max(seconds * hz, 1.f));
		// Longueur entière, retard du filtre de boucle, et passe-tout pour la fraction.
		const float delay = rate / hz - soft;
		length = std::clamp<size_t>(size_t(std::max(delay - 0.1f, 2.f)), 2, line.size() - 1);
		const float rest = std::clamp(delay - float(length), 0.f, 1.2f);
		tune = (1.f - rest) / (1.f + rest);
		allpass = lastIn = low = 0.f;
		at = 0;
	}
	/// Pincement : bruit adouci, creusé à la position du doigt.
	void Pluck(Random &random, float smooth, float position) noexcept {
		const auto gap = std::max<size_t>(size_t(position * float(length)), 1);
		float state = 0.f, mean = 0.f;
		for (size_t i = 0; i < length; ++i) {
			state += (random.Signed() - state) * smooth;
			line[i] = state;
		}
		for (size_t i = length; i-- > gap;)
			line[i] -= 0.9f * line[i - gap];
		float power = 1e-6f;
		for (size_t i = 0; i < length; ++i)
			mean += line[i] / float(length);
		for (size_t i = 0; i < length; ++i) {
			line[i] -= mean; // une composante continue tournerait sans fin
			power += line[i] * line[i] / float(length);
		}
		const float scale = 0.32f / std::sqrt(power);
		for (size_t i = 0; i < length; ++i)
			line[i] *= scale;
	}
	/// Rend la vibration entendue ; `pickup` : part vue en un second point, d'où un creux caractéristique.
	[[nodiscard]] float Step(float pickup, float &raw) noexcept {
		const float out = line[at];
		const float filtered = keep * ((1.f - soft) * out + soft * low);
		low = out;
		allpass = tune * (filtered - allpass) + lastIn;
		lastIn = filtered;
		line[at] = allpass;
		const float x = out - pickup * line[(at + length / 5) % length];
		at = at + 1 == length ? 0 : at + 1;
		raw = out;
		return x;
	}
};

struct StringVoice : PolyVoice {
	std::array<Wire, 2> wires; ///< la seconde sert aux chœurs (cordes doublées)
	size_t wait = 0;
	float left = 1.f, right = 1.f;
	audio::BiQuad knock;
	float hit = 0.f, fall = 0.f;	 ///< bruit de l'ongle, du plectre ou du maillet
	float peak = 0.f, edge = 0.f;	 ///< grésillement du chevalet : crête suivie, passe-haut
	float again = 0.f;				 ///< échantillons avant de repincer
};

enum class Amp : uint8_t { Body, Clean, Lead };
enum class Course : uint8_t { Single, Unison, Octave }; ///< cordes simples, doublées, ou doublées à l’octave

struct StringModel {
	float gain; ///< aligne les modèles entre eux, d’après leur niveau mesuré
	float bright, seconds;				///< éclat ; durée au mi grave aigu (touche 52)
	Amp amp;
	std::array<float, 3> tone;			///< Hz — caisse : trois résonances ; ampli : coupe-bas, bosse, coupe-haut
	float octave = 0.f, pickup = 0.f;	///< demi-tons ajoutés ; part du second micro
	Course course = Course::Single;
	float ring = 1.f;					///< relâchement : les cordes d'une harpe continuent de sonner
	float hit = 0.f, hitHz = 1000.f;	///< bruit de l'attaque
	float buzz = 0.f;					///< cordes qui frisent sur le chevalet
};

/// Position du médiator, étouffement, caisse ou micro : la corde est commune, la table fait l'instrument.
struct Guitar final : Polyphonic<StringVoice, 16> {
	using Model = StringModel;
	static constexpr std::string_view kId = "guitar", kCategory = "strings";
	static constexpr std::string_view kModels[] = {
		"nylon", "steel", "electric_clean", "electric_lead", "electric_bass", "jazz_guitar", "twelve_string", "resonator", "pedal_steel", "acoustic_bass", "fretless_bass",
		"slap_bass", "harp", "lute", "banjo", "ukulele", "mandolin", "bouzouki", "balalaika", "charango", "oud", "kora", "sitar", "tanpura", "koto", "guzheng", "pipa",
		"shamisen", "zither", "dulcimer", "cimbalom",
	};
	/// Dans l'ordre de `kModels`. En fin de liste seulement : les projets gardent le rang.
	static constexpr Model kTable[] = {
		{1.f, 0.45f, 2.2f, Amp::Body, {98.f, 205.f, 420.f}},
		{1.f, 0.85f, 4.f, Amp::Body, {108.f, 220.f, 2600.f}},
		{1.f, 0.8f, 6.f, Amp::Clean, {80.f, 2300.f, 6500.f}, 0.f, 0.5f},
		{1.f, 0.9f, 8.f, Amp::Lead, {80.f, 2300.f, 4600.f}, 0.f, 0.5f},
		{1.f, 0.45f, 6.f, Amp::Clean, {35.f, 700.f, 3800.f}, -12.f, 0.5f},
		{1.57f, 0.35f, 4.5f, Amp::Clean, {80.f, 700.f, 2800.f}, 0.f, 0.3f},
		{0.60f, 0.9f, 4.f, Amp::Body, {108.f, 220.f, 2900.f}, 0.f, 0.f, Course::Octave},
		{0.86f, 0.95f, 2.6f, Amp::Body, {190.f, 480.f, 1900.f}, 0.f, 0.f, Course::Single, 1.f, 0.15f, 2400.f},
		{1.08f, 0.75f, 9.f, Amp::Clean, {90.f, 1800.f, 6200.f}, 0.f, 0.35f},
		{0.96f, 0.3f, 1.7f, Amp::Body, {65.f, 110.f, 230.f}, -12.f, 0.f, Course::Single, 1.f, 0.35f, 420.f},
		{0.98f, 0.32f, 6.f, Amp::Clean, {35.f, 520.f, 2600.f}, -12.f, 0.25f, Course::Single, 1.f, 0.f, 1000.f, 0.25f},
		{0.67f, 1.f, 5.f, Amp::Clean, {40.f, 2700.f, 7600.f}, -12.f, 0.3f, Course::Single, 1.f, 1.f, 2300.f},
		{0.86f, 0.5f, 4.6f, Amp::Body, {150.f, 320.f, 900.f}, 0.f, 0.f, Course::Single, 14.f},
		{0.76f, 0.6f, 1.8f, Amp::Body, {130.f, 290.f, 760.f}, 0.f, 0.f, Course::Unison},
		{1.34f, 1.f, 0.7f, Amp::Body, {330.f, 640.f, 2500.f}, 0.f, 0.f, Course::Single, 1.f, 0.5f, 800.f},
		{1.32f, 0.5f, 0.9f, Amp::Body, {270.f, 530.f, 1100.f}},
		{0.80f, 0.9f, 1.3f, Amp::Body, {210.f, 480.f, 2200.f}, 0.f, 0.f, Course::Unison, 1.f, 0.2f, 3000.f},
		{0.70f, 0.95f, 2.f, Amp::Body, {150.f, 380.f, 2400.f}, 0.f, 0.f, Course::Octave, 1.f, 0.2f, 3000.f},
		{1.30f, 0.75f, 0.9f, Amp::Body, {240.f, 500.f, 1900.f}, 0.f, 0.f, Course::Single, 1.f, 0.2f, 1800.f},
		{0.81f, 0.8f, 1.1f, Amp::Body, {290.f, 610.f, 1900.f}, 0.f, 0.f, Course::Unison},
		{0.88f, 0.5f, 1.3f, Amp::Body, {110.f, 240.f, 620.f}, 0.f, 0.f, Course::Unison, 1.f, 0.3f, 900.f},
		{0.89f, 0.75f, 2.6f, Amp::Body, {120.f, 300.f, 1300.f}, 0.f, 0.f, Course::Single, 10.f, 0.15f, 1200.f, 0.15f},
		{0.69f, 1.f, 4.5f, Amp::Body, {180.f, 460.f, 2800.f}, 0.f, 0.f, Course::Single, 12.f, 0.15f, 3200.f, 0.9f},
		{0.67f, 0.9f, 8.f, Amp::Body, {140.f, 340.f, 2100.f}, 0.f, 0.f, Course::Single, 18.f, 0.f, 1000.f, 1.f},
		{0.90f, 0.85f, 2.4f, Amp::Body, {180.f, 420.f, 1600.f}, 0.f, 0.f, Course::Single, 10.f, 0.25f, 2600.f},
		{0.80f, 0.97f, 4.f, Amp::Body, {160.f, 380.f, 2300.f}, 0.f, 0.f, Course::Single, 14.f, 0.2f, 3400.f},
		{1.17f, 0.9f, 1.1f, Amp::Body, {240.f, 560.f, 2100.f}, 0.f, 0.f, Course::Single, 1.f, 0.35f, 2800.f},
		{1.33f, 0.9f, 0.6f, Amp::Body, {310.f, 720.f, 1800.f}, 0.f, 0.f, Course::Single, 1.f, 1.f, 1000.f, 0.5f},
		{0.60f, 0.9f, 3.5f, Amp::Body, {190.f, 440.f, 2500.f}, 0.f, 0.f, Course::Unison, 14.f, 0.15f, 3000.f},
		{0.60f, 0.8f, 3.f, Amp::Body, {170.f, 400.f, 1700.f}, 0.f, 0.f, Course::Unison, 14.f, 0.5f, 1600.f},
		{0.56f, 0.9f, 4.f, Amp::Body, {130.f, 320.f, 2000.f}, 0.f, 0.f, Course::Unison, 16.f, 0.7f, 1200.f},
	};
	static_assert(std::size(kTable) == std::size(kModels));
	enum : size_t { kModel, kPick, kPosition, kDecay, kBrightness, kMute, kStrum, kDrive, kTranspose, kBody, kRelease, kSpread, kVelocity, kLevel, kTremolo };
	static constexpr Param kParams[] = {
		{"model", 0.f, float(std::size(kModels) - 1), 1.f, Scale::Choice, Unit::None, kModels},
		{"pick", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent},			  // dureté : doigt … médiator
		{"pick_position", 0.02f, 0.5f, 0.14f, Scale::Linear, Unit::Percent}, // depuis le chevalet
		{"sustain_time", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None},
		{"brightness", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent},
		{"palm_mute", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent},
		{"strum", 0.f, 0.08f, 0.012f, Scale::Linear, Unit::Seconds}, // écart entre deux cordes d'un accord
		{"drive", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent},
		{"transpose", -24.f, 24.f, 0.f, Scale::Integer, Unit::Semitones},
		{"body", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent},
		{"release", 0.01f, 2.f, 0.12f, Scale::Logarithmic, Unit::Seconds},
		{"spread", 0.f, 1.f, 0.4f, Scale::Linear, Unit::Percent},
		{"velocity", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain},
		{"tremolo_picking", 0.f, 20.f, 0.f, Scale::Linear, Unit::Hertz}, // corde repincée tant que la note est tenue
	};
	[[nodiscard]] const Model &Current() const noexcept { return kTable[std::min(size_t(Int(kModel)), std::size(kTable) - 1)]; }

	void Prepare() override {
		for (StringVoice &v : m_voices)
			for (Wire &w : v.wires)
				w.line.assign(size_t(Rate() / 16.f) + 8, 0.f);
		m_room.Prepare(Rate());
	}
	void Reset() noexcept override {
		Polyphonic::Reset();
		for (SmoothFilter &f : m_body)
			f.Reset();
		m_cabinet.Reset();
		m_room.Reset();
		m_random = Random(515);
		m_noise = audio::Noise(audio::NoiseColor::White, 77);
		m_since = 1u << 30;
		m_strings = 0;
	}
	void Update() noexcept override {
		for (StringVoice &v : m_voices)
			if (v.Active())
				v.amp.Configure(Rate(), 0.0005f, 1.f, 1.f, P(kRelease) * Current().ring);
	}
	void Start(StringVoice &v, bool) noexcept override {
		// Notes arrivées ensemble : un accord, gratté corde après corde.
		m_strings = float(m_since) < 0.004f * Rate() ? m_strings + 1 : 0;
		m_since = 0;
		const Model &m = Current();
		v.wait = size_t(P(kStrum) * Rate() * float(m_strings));
		v.amp.Configure(Rate(), 0.0005f, 1.f, 1.f, P(kRelease) * m.ring);
		v.amp.Reset();
		v.amp.NoteOn();
		const float hz = std::max(audio::KeyFrequency(v.key + P(kTranspose) + m.octave), 17.f), mute = P(kMute);
		const float soft = std::clamp(0.5f - 0.48f * m.bright * (0.35f + P(kBrightness)) * (1.f - 0.8f * mute), 0.01f, 0.5f);
		const float seconds = m.seconds * P(kDecay) * std::exp2(-(v.key - 52.f) / 24.f) * (1.f - 0.93f * mute);
		const bool high = m.course == Course::Octave && v.key < 60.f; // au-dessus, la doublure est à l'unisson
		v.wires[0].Tune(Rate(), m.course == Course::Single ? hz : hz * 0.9988f, soft, seconds);
		v.wires[0].Pluck(m_random, Smooth(v), P(kPosition));
		if (m.course != Course::Single) {
			v.wires[1].Tune(Rate(), hz * (high ? 2.f : 1.f) * 1.0014f, soft, seconds * 0.9f);
			v.wires[1].Pluck(m_random, Smooth(v), P(kPosition));
		}
		v.peak = v.edge = 0.f;
		v.again = 0.f;
		Knock(v);
		const float gain = Touch(v, P(kVelocity)) * m.gain, side = std::clamp((v.key - 52.f) / 24.f, -1.f, 1.f) * P(kSpread) * 0.6f;
		v.left = v.pan.left * gain * (1.f - std::max(side, 0.f));
		v.right = v.pan.right * gain * (1.f + std::min(side, 0.f));
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		m_since = std::min<uint32_t>(m_since + uint32_t(n), 1u << 30);
		std::array<float, kBlock> left{}, right{};
		const Model &m = Current();
		const bool pair = m.course != Course::Single;
		const float follow = std::exp(-1.f / (0.05f * Rate())), edge = 1.f - std::exp(-kTwoPi * 1400.f / Rate());
		for (StringVoice &v : m_voices) {
			if (!v.Active())
				continue;
			if (P(kTremolo) > 0.5f && !v.Released() && v.wait == 0 && (v.again += float(n)) >= Rate() / P(kTremolo)) {
				v.again = 0.f;
				v.wires[0].Pluck(m_random, Smooth(v), P(kPosition));
				if (pair)
					v.wires[1].Pluck(m_random, Smooth(v), P(kPosition));
				Knock(v);
			}
			float loudest = 0.f;
			for (size_t i = 0; i < n; ++i) {
				if (v.wait > 0) {
					--v.wait;
					loudest = 1.f;
					continue;
				}
				float out = 0.f, x = v.wires[0].Step(m.pickup, out);
				if (pair) {
					float second = 0.f;
					x = 0.72f * (x + v.wires[1].Step(m.pickup, second));
					out = std::max(std::fabs(out), std::fabs(second));
				}
				if (m.buzz > 0.f) { // la corde touche le chevalet au sommet de sa course : une impulsion par période
					v.peak = std::max(std::fabs(x), v.peak * follow);
					const float touch = std::max(x - 0.45f * v.peak, 0.f) * 3.f * m.buzz;
					v.edge += (touch - v.edge) * edge;
					x += touch - v.edge;
				}
				if (v.hit > 1e-5f) {
					x += v.knock.Step(m_noise.Next()) * v.hit;
					v.hit *= v.fall;
				}
				x *= v.amp.Next();
				left[i] += x * v.left;
				right[i] += x * v.right;
				loudest = std::max(loudest, std::fabs(out));
			}
			if (loudest < 1e-5f && v.wires[0].length <= n)
				v.amp.Reset();
		}
		if (m.amp == Amp::Body) { // caisse : air, table, éclat
			for (size_t k = 0; k < m_body.size(); ++k) {
				m_body[k].Set(audio::BiQuadKind::Peak, Rate(), m.tone[k], k == 2 ? 0.9f : 2.2f, P(kBody) * (k == 2 ? 4.f : 8.f));
				m_body[k].Process(left.data(), right.data(), n);
			}
		} else {
			const bool lead = m.amp == Amp::Lead;
			const float drive = lead ? 4.f + P(kDrive) * 40.f : 1.f + P(kDrive) * 3.f, makeup = 0.9f / std::pow(drive, lead ? 0.55f : 0.3f);
			for (float *side : {left.data(), right.data()})
				for (size_t i = 0; i < n; ++i)
					side[i] = std::tanh(side[i] * drive + 0.12f * (lead ? 1.f : 0.f)) * makeup - (lead ? 0.119427f * makeup : 0.f);
			m_body[0].Set(audio::BiQuadKind::HighPass, Rate(), m.tone[0], 0.7f);
			m_body[1].Set(audio::BiQuadKind::Peak, Rate(), m.tone[1], 0.8f, P(kBody) * 6.f);
			m_cabinet.Set(audio::BiQuadKind::LowPass, Rate(), m.tone[2], 0.8f);
			m_body[0].Process(left.data(), right.data(), n);
			m_body[1].Process(left.data(), right.data(), n);
			m_cabinet.Process(left.data(), right.data(), n);
		}
		const float level = P(kLevel);
		for (size_t i = 0; i < n; ++i) {
			left[i] *= level;
			right[i] *= level;
		}
		m_room.Add(left.data(), right.data(), l, r, n, m.amp == Amp::Body ? P(kBody) * 0.12f : 0.f, 0.05f, 0.6f);
	}

private:
	/// Douceur du pincement selon la dureté du doigt et la force.
	[[nodiscard]] float Smooth(const StringVoice &v) const noexcept {
		const float hard = std::clamp(P(kPick) * 0.8f + v.velocity * 0.3f, 0.05f, 1.f);
		return 0.08f + 0.9f * hard * hard;
	}
	void Knock(StringVoice &v) noexcept {
		const Model &m = Current();
		v.hit = m.hit * (0.2f + 0.8f * v.velocity) * 0.9f;
		if (v.hit <= 0.f)
			return;
		v.fall = std::exp(-1.f / (0.006f * Rate()));
		v.knock.Reset();
		v.knock.Design(audio::BiQuadKind::BandPass, Rate(), m.hitHz, 0.9f);
	}

	std::array<SmoothFilter, 3> m_body;
	SmoothFilter m_cabinet;
	Room m_room;
	Random m_random{515};
	audio::Noise m_noise{audio::NoiseColor::White, 77};
	uint32_t m_since = 1u << 30;
	int m_strings = 0;
};

} // namespace
