#pragma once
// Claviers à cordes, lames ou anches : synthèse additive par partiels amortis.
#include "common.hpp"

namespace {

struct PianoVoice : PolyVoice {
	ModalBank<48> strings;
	audio::BiQuad knock;
	float hammer = 0.f, fall = 0.f; ///< bruit de marteau : niveau et déclin par échantillon
};

enum class Source : uint8_t {
	Strings, ///< cordes par paires, frappées ou pincées
	Tine,	 ///< lame et diapason : une cloche brève sur un son presque pur
	Reed,	 ///< anche frappée : harmoniques pleins, grondants quand on joue fort
	Rods,	 ///< tiges de métal encastrées
};

struct PianoModel {
	float gain; ///< aligne les modèles entre eux, d’après leur niveau mesuré
	Source source;
	float bright, hold;		  ///< étendue du spectre ; durée des cordes
	float detune, root;		  ///< écart entre cordes jumelles ; part de la fondamentale
	float hammer, fall, knock; ///< bruit de l'attaque : niveau, secondes, Hz
	float place = 0.121f;	  ///< point de frappe, en part de corde
	float force = 0.f;		  ///< > 0 : la mécanique joue toujours à cette force
	float stiff = 1.f;
};

/// Pianos, pianos électriques, clavecin et clavicorde.
struct Piano final : Polyphonic<PianoVoice, 24> {
	using Model = PianoModel;
	static constexpr std::string_view kId = "piano", kCategory = "keys";
	static constexpr std::string_view kModels[] = {"grand", "upright", "felt", "electric", "harpsichord", "honky_tonk", "electric_grand", "wurlitzer", "clavinet", "clavichord", "toy_piano", "prepared"};
	/// Dans l'ordre de `kModels`. En fin de liste seulement : les projets gardent le rang.
	static constexpr Model kTable[] = {
		{1.f, Source::Strings, 1.f, 1.f, 1.f, 1.f, 1.f, 0.012f, 380.f},
		{1.f, Source::Strings, 0.85f, 0.7f, 2.2f, 0.7f, 1.f, 0.012f, 380.f},
		{1.f, Source::Strings, 0.4f, 0.65f, 1.f, 1.f, 1.6f, 0.012f, 380.f},
		{1.f, Source::Tine, 0.8f, 0.8f, 1.f, 1.f, 0.25f, 0.012f, 380.f},
		{1.f, Source::Strings, 2.2f, 0.45f, 1.f, 1.f, 1.f, 0.003f, 3500.f, 0.17f, 0.7f},
		{1.28f, Source::Strings, 0.95f, 0.65f, 9.f, 0.7f, 1.2f, 0.012f, 420.f},
		{0.71f, Source::Strings, 1.4f, 0.9f, 0.6f, 0.8f, 0.4f, 0.006f, 900.f, 0.11f, 0.f, 0.6f},
		{0.76f, Source::Reed, 1.f, 0.5f, 1.f, 1.f, 0.3f, 0.01f, 500.f},
		{0.92f, Source::Strings, 2.6f, 0.32f, 0.3f, 0.8f, 0.7f, 0.002f, 2600.f, 0.06f, 0.f, 0.5f},
		{1.04f, Source::Strings, 1.6f, 0.28f, 1.2f, 0.6f, 0.5f, 0.004f, 1500.f, 0.08f, 0.f, 0.6f},
		{1.23f, Source::Rods, 1.f, 0.16f, 1.f, 1.f, 1.6f, 0.006f, 1900.f},
		{2.08f, Source::Strings, 1.3f, 0.13f, 6.f, 0.5f, 2.2f, 0.02f, 700.f, 0.21f, 0.f, 8.f},
	};
	static_assert(std::size(kTable) == std::size(kModels));
	enum : size_t { kModel, kHardness, kDecay, kDetune, kInharmonicity, kHammer, kRelease, kResonance, kWidth, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"model", 0.f, float(std::size(kModels) - 1), 0.f, Scale::Choice, Unit::None, kModels},
		{"hardness", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},
		{"sustain_time", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None},
		{"detune", 0.f, 20.f, 1.5f, Scale::Linear, Unit::Cents},
		{"inharmonicity", 0.f, 4.f, 1.f, Scale::Linear, Unit::None},
		{"hammer", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent},
		{"release", 0.02f, 4.f, 0.25f, Scale::Logarithmic, Unit::Seconds},
		{"resonance", 0.f, 1.f, 0.25f, Scale::Linear, Unit::Percent},
		{"width", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent},
		{"velocity", 0.f, 1.f, 0.85f, Scale::Linear, Unit::Percent},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain},
	};

	void Prepare() override { m_body.Prepare(Rate()); }
	void Reset() noexcept override {
		Polyphonic::Reset();
		m_body.Reset();
		m_noise = audio::Noise(audio::NoiseColor::White, 11);
	}
	void Update() noexcept override {
		for (PianoVoice &v : m_voices)
			if (v.Active())
				v.amp.Configure(Rate(), 0.0008f, 1.f, 1.f, P(kRelease));
	}
	void Start(PianoVoice &v, bool) noexcept override {
		v.amp.Configure(Rate(), 0.0008f, 1.f, 1.f, P(kRelease));
		v.amp.Reset(); // les cordes repartent de zéro : l'enveloppe aussi
		v.amp.NoteOn();
		v.strings.Clear();
		const Model &m = kTable[std::min(size_t(Int(kModel)), std::size(kTable) - 1)];
		const float hz = audio::KeyFrequency(v.key), octave = (v.key - 60.f) / 12.f;
		const float force = m.force > 0.f ? m.force : v.velocity; // un clavecin pince toujours pareil
		const float touch = m.force > 0.f ? 1.f : Touch(v, P(kVelocity));
		// Dureté du marteau et force du jeu : pente du spectre.
		const float bright = m.bright * (0.35f + 1.3f * P(kHardness)) * (0.35f + 0.9f * force);
		const float stiff = 0.00035f * std::exp2(octave * 1.2f) * P(kInharmonicity) * m.stiff;
		const float hold = 7.f * std::exp2(-octave * 0.85f) * m.hold * P(kDecay);
		const float side = std::clamp(octave / 3.f, -1.f, 1.f) * P(kWidth) * 0.5f, spread = P(kWidth) * 0.35f;
		const float cents = P(kDetune) * m.detune * 0.5f;
		if (m.source == Source::Tine) { // peu de partiels, une cloche brève qui sort avec la force
			const float tine = force * force * (0.25f + 0.5f * P(kHardness));
			const float gl = 0.5f - side * 0.5f, gr = 0.5f + side * 0.5f;
			v.strings.Add(Rate(), hz, hold * 0.9f, gl, gr);
			v.strings.Add(Rate(), hz * 2.f, hold * 0.5f, gl * 0.28f * bright, gr * 0.28f * bright);
			v.strings.Add(Rate(), hz * 3.f, hold * 0.3f, gl * 0.12f * bright, gr * 0.12f * bright);
			v.strings.Add(Rate(), hz * 6.27f, hold * 0.09f, gl * tine * 0.5f, gr * tine * 0.5f);
			v.strings.Add(Rate(), hz * 17.5f, hold * 0.03f, gl * tine * 0.25f, gr * tine * 0.25f);
		} else if (m.source == Source::Reed) {
			const float gl = 0.5f - side * 0.5f, gr = 0.5f + side * 0.5f, drop = std::clamp(0.16f + 0.42f * bright * std::exp2(-octave * 0.3f), 0.05f, 0.8f);
			float level = 0.75f;
			for (int p = 1; p <= 14; ++p, level *= drop)
				v.strings.Add(Rate(), hz * float(p), hold / (1.f + 0.45f * float(p - 1)), gl * level, gr * level, p % 2 == 0 ? 0.25f : 0.f);
		} else if (m.source == Source::Rods) {
			constexpr float kRatios[] = {1.f, 2.756f, 5.404f, 8.933f, 13.34f}, kGains[] = {0.8f, 0.42f, 0.26f, 0.14f, 0.07f};
			const float gl = 0.5f - side * 0.5f, gr = 0.5f + side * 0.5f;
			for (size_t p = 0; p < std::size(kRatios); ++p) {
				const float level = kGains[p] * (p == 0 ? 1.f : std::min(bright, 1.5f));
				v.strings.Add(Rate(), hz * kRatios[p], hold / (1.f + 0.7f * float(p)), gl * level, gr * level);
			}
		} else {
			constexpr size_t kPartials = 24;
			const float root = m.stiff > 1.f ? hz / std::sqrt(1.f + stiff) : hz; // une corde lestée reste accordée
			std::array<float, kPartials> level;
			float power = 0.f;
			for (size_t p = 0; p < kPartials; ++p) {
				const float n = float(p + 1), strike = std::fabs(Sine(0.5f * n * m.place)) + 0.03f;
				const float slope = std::exp(-(n - 1.f) * 0.42f * std::exp2(octave * 0.55f) / std::max(bright, 0.05f));
				level[p] = strike * slope * (p == 0 ? m.root : 1.f) / std::sqrt(n);
				power += level[p] * level[p];
			}
			const float scale = 0.62f / std::sqrt(std::max(power, 1e-6f));
			for (size_t p = 0; p < kPartials; ++p) {
				const float n = float(p + 1), f = root * n * std::sqrt(1.f + stiff * n * n), life = hold / (1.f + 0.32f * float(p));
				const float bend = std::exp2(cents / 1200.f), a = level[p] * scale;
				const float place = std::clamp(side + (p % 2 == 0 ? spread : -spread), -1.f, 1.f) * 0.5f;
				// Deux cordes : l'une s'éteint vite, l'autre chante. Leur battement fait vivre la tenue.
				v.strings.Add(Rate(), f * bend, life * 0.45f, a * (0.5f - place) * 0.6f, a * (0.5f + place) * 0.6f);
				v.strings.Add(Rate(), f / bend, life, a * (0.5f + place * 0.4f) * 0.4f, a * (0.5f - place * 0.4f) * 0.4f);
			}
		}
		v.pan.left *= touch * m.gain;
		v.pan.right *= touch * m.gain;
		v.hammer = P(kHammer) * (0.1f + 0.5f * force) * m.hammer * 0.35f;
		v.fall = std::exp(-1.f / (m.fall * Rate()));
		v.knock.Reset();
		v.knock.Design(audio::BiQuadKind::BandPass, Rate(), std::clamp(m.knock * std::exp2(octave * 0.5f) * (0.6f + bright * 0.5f), 80.f, 9000.f), 0.8f);
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		std::array<float, kBlock> left{}, right{};
		for (PianoVoice &v : m_voices) {
			if (!v.Active())
				continue;
			for (size_t i = 0; i < n; ++i) {
				float a = 0.f, b = 0.f;
				v.strings.Step(a, b);
				if (v.hammer > 1e-5f) {
					const float x = v.knock.Step(m_noise.Next()) * v.hammer;
					v.hammer *= v.fall;
					a += x;
					b += x;
				}
				const float env = v.amp.Next();
				left[i] += a * env * v.pan.left;
				right[i] += b * env * v.pan.right;
			}
			if (v.strings.Energy() < 2e-5f)
				v.amp.Reset();
		}
		const float level = P(kLevel) * 0.6f;
		for (size_t i = 0; i < n; ++i) {
			left[i] *= level;
			right[i] *= level;
		}
		m_body.Add(left.data(), right.data(), l, r, n, P(kResonance) * 0.35f, 0.15f, 0.7f);
	}

private:
	Room m_body;
	audio::Noise m_noise{audio::NoiseColor::White, 11};
};

} // namespace
