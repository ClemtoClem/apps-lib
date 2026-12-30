#pragma once
// Synthèse granulaire à partir d’un son déposé.
#include "common.hpp"

namespace {

struct GrainVoice : PolyVoice {
	double head = 0.0;	///< lecture, en trames du son
	float wait = 0.f;	///< échantillons avant le prochain grain
};

struct Granular final : Polyphonic<GrainVoice, 8> {
	static constexpr std::string_view kId = "granular", kCategory = "synth";
	static constexpr size_t kSounds = 1;
	enum : size_t { kPosition, kScan, kSpray, kSize, kDensity, kShape, kReverse, kRoot, kPitch, kPitchSpray, kOctaves, kSpread, kAttack, kDecay, kSustain, kRelease, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"position", 0.f, 1.f, 0.2f, Scale::Linear, Unit::Percent, {}, "grains"},
		{"scan", -2.f, 2.f, 0.25f, Scale::Linear, Unit::Percent, {}, "grains"}, // vitesse d'avance : 0 fige, 100 % suit le son
		{"spray", 0.f, 1.f, 0.05f, Scale::Linear, Unit::Seconds, {}, "grains"},
		{"grain_size", 0.005f, 0.5f, 0.09f, Scale::Logarithmic, Unit::Seconds, {}, "grains"},
		{"density", 1.f, 100.f, 28.f, Scale::Logarithmic, Unit::Hertz, {}, "grains"},
		{"shape", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "grains"}, // 0 : cloche, 1 : attaque sèche
		{"reverse_chance", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "grains"},
		{"root_key", 0.f, 127.f, 60.f, Scale::Integer, Unit::Key, {}, "tuning"},
		{"pitch", -24.f, 24.f, 0.f, Scale::Integer, Unit::Semitones, {}, "tuning"},
		{"pitch_spray", 0.f, 12.f, 0.05f, Scale::Linear, Unit::Semitones, {}, "tuning"},
		{"octaves", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "tuning"}, // part de grains à l'octave
		{"spread", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent, {}, "tuning"},
		{"attack", 0.001f, 8.f, 0.15f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"decay", 0.005f, 8.f, 0.5f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"sustain", 0.f, 1.f, 0.9f, Scale::Linear, Unit::Percent, {}, "envelope"},
		{"release", 0.005f, 8.f, 0.8f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"velocity", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};

	void Prepare() override {
		m_sound = Sample();
		if (m_sound && m_sound->Frames() >= 64)
			return;
		// Sans son déposé : une nappe harmonique de quatre secondes, accordée au do central.
		m_texture.sampleRate = Rate();
		const auto length = size_t(Rate() * 4.f);
		m_texture.left.assign(length, 0.f);
		m_texture.right.assign(length, 0.f);
		Random random(99);
		for (int h = 1; h <= 14; ++h) {
			const float hz = audio::KeyFrequency(60.f) * float(h), swell = random.Unit(), rate = 0.25f * float(1 + h % 3);
			const float a = random.Unit(), b = random.Unit(), gain = 0.4f / std::pow(float(h), 1.1f);
			for (size_t i = 0; i < length; ++i) {
				const float t = float(i) / Rate(), level = gain * (0.55f + 0.45f * Sine(swell + rate * t));
				m_texture.left[i] += level * Sine(a + std::fmod(hz * t, 1.f));
				m_texture.right[i] += level * Sine(b + std::fmod(hz * t, 1.f));
			}
		}
		m_sound = &m_texture;
	}
	void Update() noexcept override {
		for (GrainVoice &v : m_voices)
			if (v.Active())
				Configure(v);
	}
	void Start(GrainVoice &v, bool) noexcept override {
		Configure(v);
		v.head = double(P(kPosition)) * double(m_sound->Frames());
		v.wait = 0.f;
	}
	void Reset() noexcept override {
		Polyphonic::Reset();
		for (Grain &g : m_grains)
			g.voice = nullptr;
		m_random = Random(2026);
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		const double length = double(m_sound->Frames());
		for (GrainVoice &v : m_voices) {
			if (!v.Active())
				continue;
			const float level = Touch(v, P(kVelocity)) * P(kLevel) * 0.5f / std::sqrt(std::max(P(kDensity) * P(kSize), 1.f));
			for (size_t i = 0; i < n; ++i) {
				if ((v.wait -= 1.f) <= 0.f) {
					Spawn(v, i);
					v.wait += Rate() / P(kDensity) * (0.75f + 0.5f * m_random.Unit()); // un peu d'irrégularité évite un bourdon
				}
				m_env[i] = v.amp.Next() * level;
			}
			v.head += double(P(kScan)) * double(n) * double(m_sound->sampleRate / Rate());
			v.head -= std::floor(v.head / length) * length;
			for (Grain &g : m_grains) {
				if (g.voice != &v)
					continue;
				for (size_t i = g.start; i < n && g.voice; ++i) {
					float a = 0.f, b = 0.f;
					m_sound->Read(g.at, a, b);
					const float t = g.age / g.length, window = Window(t) * m_env[i];
					l[i] += a * window * g.left * v.pan.left;
					r[i] += b * window * g.right * v.pan.right;
					g.at += double(g.speed);
					if (++g.age >= g.length)
						g.voice = nullptr;
				}
				g.start = 0;
			}
			if (!v.Active())
				for (Grain &g : m_grains)
					if (g.voice == &v)
						g.voice = nullptr;
		}
	}

private:
	struct Grain {
		const GrainVoice *voice = nullptr;
		double at = 0.0;
		float speed = 1.f, age = 0.f, length = 1.f, left = 1.f, right = 1.f;
		size_t start = 0; ///< premier échantillon dans le bloc de sa naissance
	};
	void Configure(GrainVoice &v) noexcept { v.amp.Configure(Rate(), P(kAttack), P(kDecay), P(kSustain), P(kRelease)); }
	[[nodiscard]] float Window(float t) const noexcept {
		const float bell = 0.5f - 0.5f * Sine(t + 0.25f), dry = std::min(t * 40.f, 1.f) * (1.f - t) * (1.f - t);
		return bell + (dry - bell) * P(kShape);
	}
	void Spawn(const GrainVoice &v, size_t frame) noexcept {
		Grain *grain = nullptr;
		for (Grain &g : m_grains)
			if (!g.voice) {
				grain = &g;
				break;
			}
		if (!grain)
			return; // nuage plein : le grain est sauté
		float semitones = v.key - P(kRoot) + P(kPitch) + m_random.Signed() * P(kPitchSpray);
		if (m_random.Unit() < P(kOctaves))
			semitones += m_random.Unit() < 0.5f ? 12.f : -12.f;
		const float speed = audio::PitchRatio(semitones) * m_sound->sampleRate / Rate();
		const audio::StereoGain pan = audio::Pan(m_random.Signed() * P(kSpread));
		const double length = double(m_sound->Frames());
		double at = v.head + double(m_random.Signed() * P(kSpray) * m_sound->sampleRate);
		at -= std::floor(at / length) * length;
		const bool back = m_random.Unit() < P(kReverse);
		const float size = std::max(P(kSize) * Rate(), 16.f);
		*grain = {.voice = &v, .at = back ? at + double(size * speed) : at, .speed = back ? -speed : speed, .age = 0.f, .length = size, .left = pan.left * 1.414f, .right = pan.right * 1.414f, .start = frame};
	}

	const Sound *m_sound = nullptr;
	Sound m_texture;
	std::array<Grain, 256> m_grains{};
	std::array<float, kBlock> m_env{};
	Random m_random{2026};
};

} // namespace
