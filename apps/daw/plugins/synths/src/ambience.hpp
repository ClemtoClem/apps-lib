#pragma once
// Ambiances et bruitages : nappes de bruit, pluie de grains et hauteurs mobiles, décrites par une table.
#include "common.hpp"

namespace {

/// Bande de bruit entretenue, dont le niveau et la couleur ondulent.
struct Bed {
	float level = 0.f, hz = 1000.f, q = 0.7f;
	float rate = 0.f, depth = 0.f; ///< houle du niveau : Hz, part
	float drift = 0.f;			   ///< octaves de balancement de la couleur
	bool chop = false;			   ///< houle en impulsions (pales, bielles)
};

/// Événements brefs semés au hasard ou à intervalle fixe.
struct Seeds {
	float level = 0.f, rate = 0.f;	   ///< par seconde
	float low = 1000.f, high = 2000.f; ///< Hz
	float seconds = 0.02f, chirp = 0.f; ///< durée ; octaves parcourues
	float noise = 0.f;				   ///< 0 : son pur, 1 : bruit coloré
	float order = 0.f;				   ///< 0 : au hasard, 1 : régulier
	int burst = 1;					   ///< événements par salve
	float gap = 0.05f;				   ///< secondes dans la salve
};

/// Hauteur continue : alarme, laser, montée.
struct Lead {
	float level = 0.f, hz = 440.f;
	float slide = 0.f, slideSeconds = 1.f; ///< octaves parcourues ; vers la note si négatif
	float wobble = 0.f, rate = 1.f;		   ///< octaves, Hz
	float saw = 0.f;					   ///< 0 : sinus, 1 : dent de scie
	float pulse = 0.f, open = 0.5f;		   ///< coupure périodique : Hz, part ouverte
};

struct Scene {
	float gain; ///< aligne les scènes entre elles, d'après leur niveau mesuré
	std::array<Bed, 2> beds;
	Seeds seeds;
	Lead lead;
	float attack, decay, release; ///< secondes ; `decay` nul : le son tient
};

struct SceneVoice : PolyVoice {
	struct Grain {
		float phase = 0.f, step = 0.f, ratio = 1.f, level = 0.f, fall = 0.f, rise = 0.f, left = 0.f, right = 0.f, noise = 0.f;
		audio::BiQuad color;
	};
	std::array<std::array<SweepFilter, 2>, 2> filter; ///< par nappe, puis par côté
	std::array<float, 2> swell{}, wander{};
	std::array<Grain, 24> grains{};
	size_t next = 0;
	float wait = 0.f, age = 0.f, phase = 0.f, wobble = 0.f, gate = 0.f, pitch = 1000.f, place = 0.f;
	int left = 0;
};

/// La touche transpose la scène : do central pour la hauteur naturelle.
struct Ambience final : Polyphonic<SceneVoice, 6> {
	static constexpr std::string_view kId = "ambience", kCategory = "effects";
	static constexpr std::string_view kScenes[] = {
		"rain", "thunder", "wind", "sea", "stream", "birds", "crickets", "campfire", "applause", "helicopter", "train", "heartbeat", "vinyl",
		"telephone", "siren", "laser", "riser", "impact", "gunshot", "ghost",
	};
	/// Dans l'ordre de `kScenes`. En fin de liste seulement : les projets gardent le rang.
	static constexpr Scene kTable[] = {
		{1.f, {{{0.5f, 5200.f, 0.5f, 0.13f, 0.2f, 0.2f}, {0.25f, 900.f, 0.5f, 0.09f, 0.2f}}}, {0.35f, 60.f, 2500.f, 8000.f, 0.012f, 0.3f, 0.6f}, {}, 0.8f, 0.f, 1.5f},
		{2.2f, {{{2.2f, 90.f, 0.6f, 1.7f, 0.6f, 0.8f}, {0.7f, 420.f, 0.5f, 3.1f, 0.7f, 1.f}}}, {1.4f, 5.f, 60.f, 260.f, 0.35f, -0.6f, 1.f}, {}, 0.02f, 5.f, 2.5f},
		{2.8f, {{{0.9f, 520.f, 2.6f, 0.16f, 0.5f, 1.1f}, {0.35f, 1400.f, 3.5f, 0.23f, 0.7f, 0.9f}}}, {}, {}, 1.2f, 0.f, 1.8f},
		{1.1f, {{{1.f, 700.f, 0.4f, 0.11f, 0.85f, 0.9f}, {0.45f, 3600.f, 0.5f, 0.11f, 0.95f, 0.5f}}}, {}, {}, 1.f, 0.f, 2.f},
		{1.3f, {{{0.3f, 1500.f, 0.6f, 0.5f, 0.3f, 0.4f}, {0.2f, 3800.f, 0.7f, 0.37f, 0.3f, 0.3f}}}, {0.5f, 38.f, 450.f, 1700.f, 0.045f, 0.55f}, {}, 0.5f, 0.f, 1.f},
		{1.4f, {{{0.03f, 2500.f, 0.5f, 0.1f, 0.3f}, {}}}, {0.6f, 1.5f, 2400.f, 5200.f, 0.07f, 0.45f, 0.f, 0.f, 5, 0.09f}, {}, 0.3f, 0.f, 0.8f},
		{3.f, {{{0.03f, 4200.f, 0.6f, 0.1f, 0.2f}, {}}}, {0.4f, 2.1f, 4300.f, 4700.f, 0.014f, 0.f, 0.f, 0.8f, 4, 0.021f}, {}, 0.4f, 0.f, 0.8f},
		{2.3f, {{{0.5f, 240.f, 0.6f, 0.9f, 0.35f, 0.4f}, {0.1f, 2600.f, 0.5f, 1.3f, 0.5f}}}, {0.9f, 16.f, 1200.f, 6000.f, 0.006f, 0.f, 1.f}, {}, 0.6f, 0.f, 1.2f},
		{2.f, {{{0.12f, 1700.f, 0.5f, 0.2f, 0.2f}, {}}}, {0.6f, 190.f, 900.f, 2400.f, 0.012f, 0.f, 1.f}, {}, 0.5f, 0.f, 1.5f},
		{2.f, {{{1.6f, 110.f, 0.7f, 11.f, 0.95f, 0.f, true}, {0.35f, 1300.f, 0.6f, 11.f, 0.8f, 0.f, true}}}, {}, {0.12f, 96.f, 0.f, 1.f, 0.f, 1.f, 1.f}, 1.f, 0.f, 1.5f},
		{1.3f, {{{0.9f, 320.f, 0.6f, 0.f, 0.f}, {0.6f, 1900.f, 0.7f, 5.6f, 0.95f, 0.f, true}}}, {0.7f, 2.8f, 160.f, 300.f, 0.05f, 0.f, 1.f, 1.f, 2, 0.11f}, {}, 0.8f, 0.f, 1.5f},
		{0.95f, {{{0.02f, 100.f, 0.7f}, {}}}, {1.6f, 1.15f, 48.f, 56.f, 0.13f, -0.7f, 0.f, 1.f, 2, 0.24f}, {}, 0.01f, 0.f, 0.3f},
		{2.2f, {{{0.07f, 3800.f, 0.4f, 0.55f, 0.3f}, {0.12f, 70.f, 0.6f, 0.55f, 0.5f}}}, {0.5f, 9.f, 1500.f, 7000.f, 0.0025f, 0.f, 1.f}, {}, 0.1f, 0.f, 0.3f},
		{0.45f, {}, {}, {0.5f, 950.f, 0.f, 1.f, 0.14f, 20.f, 0.12f, 0.33f, 0.66f}, 0.003f, 0.f, 0.05f},
		{0.65f, {}, {}, {0.5f, 820.f, 0.f, 1.f, 0.42f, 0.32f, 0.3f}, 0.05f, 0.f, 0.3f},
		{2.f, {}, {}, {0.7f, 320.f, 3.2f, 0.09f, 0.f, 1.f, 0.5f}, 0.001f, 0.35f, 0.1f},
		{1.2f, {{{0.5f, 700.f, 1.2f, 0.f, 0.f, 0.f}, {0.3f, 3000.f, 0.7f, 0.f, 0.f}}}, {}, {0.35f, 220.f, -3.f, 4.f, 0.f, 1.f, 0.7f}, 3.5f, 0.f, 0.15f},
		{0.9f, {{{1.6f, 140.f, 0.6f}, {0.6f, 2200.f, 0.5f}}}, {}, {1.1f, 42.f, 1.6f, 0.07f}, 0.001f, 2.4f, 1.f},
		{0.5f, {{{1.6f, 900.f, 0.4f}, {1.2f, 3500.f, 0.4f}}}, {}, {0.9f, 70.f, 2.f, 0.02f}, 0.0005f, 0.45f, 0.3f},
		{0.7f, {{{0.08f, 900.f, 2.f, 0.2f, 0.5f, 0.6f}, {}}}, {}, {0.4f, 520.f, -0.3f, 1.5f, 0.05f, 5.2f, 0.05f}, 0.6f, 0.f, 0.9f},
	};
	static_assert(std::size(kTable) == std::size(kScenes));
	enum : size_t { kSceneParam, kIntensity, kDensity, kColor, kSpeed, kAttack, kRelease, kSpread, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"scene", 0.f, float(std::size(kScenes) - 1), 0.f, Scale::Choice, Unit::None, kScenes},
		{"intensity", 0.f, 2.f, 1.f, Scale::Linear, Unit::Percent}, // part des événements face au fond
		{"density", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None},
		{"brightness", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},
		{"speed", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None},
		{"attack_scale", 0.05f, 8.f, 1.f, Scale::Logarithmic, Unit::None},
		{"release_scale", 0.05f, 8.f, 1.f, Scale::Logarithmic, Unit::None},
		{"spread", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent},
		{"velocity", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain},
	};
	[[nodiscard]] const Scene &Current() const noexcept { return kTable[std::min(size_t(Int(kSceneParam)), std::size(kTable) - 1)]; }

	void Reset() noexcept override {
		Polyphonic::Reset();
		m_random = Random(6060);
		m_noise = audio::Noise(audio::NoiseColor::White, 67);
	}
	void Update() noexcept override {
		for (SceneVoice &v : m_voices)
			if (v.Active())
				Configure(v);
	}
	void Start(SceneVoice &v, bool stolen) noexcept override {
		Configure(v);
		v.age = v.phase = v.wait = v.wobble = v.gate = 0.f;
		v.left = 0;
		for (size_t b = 0; b < 2; ++b) {
			v.swell[b] = Current().beds[b].chop ? 0.f : m_random.Unit();
			v.wander[b] = m_random.Unit();
			if (!stolen)
				for (SweepFilter &f : v.filter[b])
					f.Reset();
		}
		if (!stolen)
			for (SceneVoice::Grain &g : v.grains)
				g.level = 0.f;
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		const Scene &s = Current();
		const float color = std::exp2((P(kColor) - 0.5f) * 3.f), speed = P(kSpeed), wide = P(kSpread);
		for (SceneVoice &v : m_voices) {
			if (!v.Active())
				continue;
			std::array<float, kBlock> left{}, right{};
			const float ratio = audio::PitchRatio(v.key - 60.f);
			for (size_t b = 0; b < 2; ++b) {
				const Bed &bed = s.beds[b];
				if (bed.level <= 0.f)
					continue;
				v.wander[b] = Wrap(v.wander[b] + bed.rate * 0.618f * speed * float(n) / Rate());
				const float hz = std::clamp(bed.hz * ratio * color * std::exp2(bed.drift * 0.5f * Sine(v.wander[b])), 25.f, Rate() * 0.42f);
				v.filter[b][0].Set(SweepFilter::Kind::BandPass, Rate(), hz, bed.q);
				v.filter[b][1].CopyDesign(v.filter[b][0]);
				const float step = bed.rate * speed / Rate();
				for (size_t i = 0; i < n; ++i) {
					const float wave = bed.chop ? std::exp(-5.f * v.swell[b]) * 1.6f : 0.5f + 0.5f * Sine(v.swell[b]);
					v.swell[b] = Wrap(v.swell[b] + step);
					const float gain = bed.level * (1.f - bed.depth + bed.depth * wave), a = m_noise.Next(), c = m_noise.Next();
					left[i] += v.filter[b][0].Step(a) * gain;
					right[i] += v.filter[b][1].Step(a + (c - a) * wide) * gain;
				}
			}
			if (s.seeds.level > 0.f && !v.Released()) {
				v.wait -= float(n);
				while (v.wait <= 0.f) {
					if (v.left <= 0) { // nouvelle salve : sa hauteur et sa place
						v.left = s.seeds.burst;
						v.pitch = s.seeds.low * std::pow(s.seeds.high / s.seeds.low, m_random.Unit());
						v.place = m_random.Signed() * wide;
					}
					Sow(v, s.seeds, ratio * color);
					const float loose = 1.f + (1.f - s.seeds.order) * (m_random.Unit() * 1.6f - 0.8f);
					v.wait += std::max((--v.left > 0 ? s.seeds.gap / speed : loose / (s.seeds.rate * P(kDensity) * speed)) * Rate(), 8.f);
				}
			}
			for (SceneVoice::Grain &g : v.grains) {
				if (g.level < 1e-5f)
					continue;
				for (size_t i = 0; i < n; ++i) {
					const float tone = Sine(g.phase), x = (tone + (g.color.Step(m_noise.Next()) * 2.5f - tone) * g.noise) * g.level * g.rise;
					g.phase = Wrap(g.phase + g.step);
					g.step *= g.ratio;
					g.level *= g.fall;
					g.rise += (1.f - g.rise) * 0.02f; // attaque adoucie : 1 ms
					left[i] += x * g.left;
					right[i] += x * g.right;
				}
			}
			if (s.lead.level > 0.f)
				Whistle(v, s.lead, ratio, left, right, n);
			const float gain = Touch(v, P(kVelocity)) * P(kLevel) * s.gain;
			for (size_t i = 0; i < n; ++i) {
				const float env = v.amp.Next() * gain;
				l[i] += left[i] * env * v.pan.left;
				r[i] += right[i] * env * v.pan.right;
			}
			v.age += float(n) / Rate();
		}
	}

private:
	void Configure(SceneVoice &v) noexcept {
		const Scene &s = Current();
		v.amp.Configure(Rate(), s.attack * P(kAttack), s.decay > 0.f ? s.decay * P(kRelease) : 1.f, s.decay > 0.f ? 0.f : 1.f, s.release * P(kRelease));
	}
	void Sow(SceneVoice &v, const Seeds &s, float ratio) noexcept {
		SceneVoice::Grain &g = v.grains[v.next++ % v.grains.size()];
		const float hz = std::clamp((s.burst > 1 ? v.pitch * (1.f + 0.06f * m_random.Signed()) : s.low * std::pow(s.high / s.low, m_random.Unit())) * ratio, 20.f, Rate() * 0.4f);
		const float seconds = s.seconds * (0.7f + 0.6f * m_random.Unit() * (1.f - s.order)), place = s.burst > 1 ? v.place : m_random.Signed() * P(kSpread);
		const audio::StereoGain pan = audio::Pan(place);
		g.phase = 0.f;
		g.step = hz / Rate();
		g.ratio = std::exp2(s.chirp / (seconds * Rate()));
		g.level = s.level * P(kIntensity) * (0.35f + 0.65f * m_random.Unit() * (1.f - s.order) + 0.65f * s.order);
		g.fall = std::exp(-4.f / (seconds * Rate()));
		g.rise = 0.f;
		g.noise = s.noise;
		g.left = pan.left;
		g.right = pan.right;
		g.color.Reset();
		g.color.Design(audio::BiQuadKind::BandPass, Rate(), hz, 0.8f);
	}
	void Whistle(SceneVoice &v, const Lead &s, float ratio, std::array<float, kBlock> &left, std::array<float, kBlock> &right, size_t n) noexcept {
		const float speed = P(kSpeed), at = v.age * speed / s.slideSeconds;
		// Montée : la hauteur part d'en bas et rejoint la note. Chute : elle part d'en haut et s'y pose.
		const float slide = s.slide < 0.f ? s.slide * std::max(1.f - at, 0.f) : s.slide * std::exp(-at);
		const float step = std::min(s.hz * ratio * std::exp2(slide + s.wobble * Sine(v.wobble)) / Rate(), 0.45f), level = s.level * P(kIntensity);
		v.wobble = Wrap(v.wobble + s.rate * speed * float(n) / Rate());
		for (size_t i = 0; i < n; ++i) {
			const float raw = 2.f * v.phase - 1.f, x = (Sine(v.phase) + (raw - Sine(v.phase)) * s.saw) * level;
			v.phase = Wrap(v.phase + step);
			const float open = s.pulse <= 0.f || Wrap((v.age + float(i) / Rate()) * s.pulse * speed) < s.open ? 1.f : 0.f;
			v.gate += (open - v.gate) * 0.01f;
			left[i] += x * v.gate;
			right[i] += x * v.gate;
		}
	}

	Random m_random{6060};
	audio::Noise m_noise{audio::NoiseColor::White, 67};
};

} // namespace
