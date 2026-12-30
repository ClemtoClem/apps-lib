#pragma once
// Lames, tubes, cloches, bols et timbales : percussions accordées par synthèse modale.
#include "common.hpp"

namespace {

struct MalletVoice : PolyVoice {
	ModalBank<16> modes;
	audio::BiQuad knock;
	float strike = 0.f, fall = 0.f; ///< bruit de la mailloche : niveau et déclin par échantillon
};

struct MalletModel {
	static constexpr size_t kModes = 8;
	float gain; ///< aligne les modèles entre eux, d’après leur niveau mesuré
	std::array<float, kModes> ratio, level; ///< 0 : mode absent
	float seconds;							///< durée du premier mode au do central
	float track;							///< octaves de durée perdues par octave montée
	float damp;								///< les modes aigus meurent d'autant plus vite
	float ring;								///< secondes après le relâchement
	float strike, strikeHz, strikeFall;		///< bruit de l'attaque
	float beat = 1.f;						///< battement des modes jumeaux, relatif au réglage
};

/// Une table de modes par instrument : rapports à la note, niveaux et durées.
struct Mallets final : Polyphonic<MalletVoice, 24> {
	using Model = MalletModel;
	static constexpr size_t kModes = Model::kModes;
	static constexpr std::string_view kId = "mallets", kCategory = "mallets";
	static constexpr std::string_view kModels[] = {
		"glockenspiel", "vibraphone", "marimba", "xylophone", "tubular_bells", "celesta", "music_box", "steel_drums", "kalimba", "timpani", "crotales",
		"singing_bowl", "handbells", "church_bell", "gamelan", "handpan", "balafon", "log_drum", "glass_bells", "temple_blocks", "lithophone",
	};
	/// Dans l'ordre de `kModels`. En fin de liste seulement : les projets gardent le rang.
	static constexpr Model kTable[] = {
		{0.77f, {1.f, 2.756f, 5.404f, 8.933f}, {1.f, 0.45f, 0.25f, 0.1f}, 4.5f, 0.5f, 0.9f, 2.5f, 0.5f, 6500.f, 0.002f},
		{0.88f, {1.f, 4.f, 9.9f}, {1.f, 0.22f, 0.05f}, 6.f, 0.5f, 1.6f, 0.35f, 0.25f, 900.f, 0.006f},
		{1.76f, {1.f, 3.93f, 9.2f}, {1.f, 0.3f, 0.08f}, 0.75f, 0.9f, 1.4f, 1.f, 0.5f, 550.f, 0.008f},
		{1.73f, {1.f, 3.f, 6.1f, 10.2f}, {1.f, 0.55f, 0.28f, 0.12f}, 0.45f, 0.7f, 0.9f, 1.f, 0.7f, 2200.f, 0.004f},
		{0.66f, {1.f, 2.f, 3.f, 4.17f, 5.43f, 6.79f, 8.21f}, {0.35f, 1.f, 0.85f, 0.5f, 0.32f, 0.2f, 0.12f}, 9.f, 0.4f, 0.35f, 1.2f, 0.35f, 2600.f, 0.004f},
		{0.81f, {1.f, 2.01f, 2.756f, 5.404f}, {1.f, 0.06f, 0.16f, 0.05f}, 2.4f, 0.5f, 1.4f, 0.6f, 0.2f, 1400.f, 0.004f},
		{0.64f, {1.f, 2.f, 6.27f, 17.5f}, {1.f, 0.12f, 0.24f, 0.08f}, 2.2f, 0.5f, 0.8f, 3.f, 0.35f, 5200.f, 0.0015f},
		{1.34f, {1.f, 2.01f, 3.02f, 4.08f, 5.1f, 6.2f}, {1.f, 0.75f, 0.35f, 0.24f, 0.12f, 0.07f}, 1.3f, 0.6f, 0.4f, 0.6f, 0.3f, 1500.f, 0.005f, 1.5f},
		{1.35f, {1.f, 2.02f, 5.7f, 9.8f}, {1.f, 0.12f, 0.24f, 0.07f}, 1.3f, 0.6f, 1.2f, 1.5f, 0.45f, 1800.f, 0.003f},
		{1.7f, {1.f, 1.504f, 1.742f, 2.f, 2.245f, 2.494f, 2.8f, 3.45f}, {1.f, 0.62f, 0.1f, 0.42f, 0.08f, 0.24f, 0.1f, 0.06f}, 1.5f, 0.5f, 0.35f, 1.2f, 0.9f, 240.f, 0.012f},
		{0.72f, {1.f, 2.756f, 5.404f}, {1.f, 0.32f, 0.12f}, 8.f, 0.4f, 0.8f, 6.f, 0.4f, 7500.f, 0.0015f},
		{1.12f, {1.f, 2.71f, 5.03f, 7.8f, 11.1f}, {1.f, 0.6f, 0.3f, 0.14f, 0.06f}, 14.f, 0.4f, 0.5f, 10.f, 0.15f, 1200.f, 0.006f, 2.5f},
		{0.86f, {1.f, 2.f, 3.01f, 4.2f, 5.4f}, {1.f, 0.4f, 0.28f, 0.12f, 0.06f}, 5.f, 0.4f, 0.7f, 0.5f, 0.35f, 3000.f, 0.003f},
		{1.17f, {0.5f, 1.f, 1.2f, 1.5f, 2.f, 2.5f, 3.f, 4.1f}, {0.45f, 1.f, 0.7f, 0.3f, 0.85f, 0.25f, 0.35f, 0.16f}, 12.f, 0.4f, 0.25f, 9.f, 0.6f, 1800.f, 0.008f, 1.4f},
		{1.09f, {1.f, 2.72f, 5.2f, 8.1f}, {1.f, 0.4f, 0.22f, 0.1f}, 4.5f, 0.5f, 0.8f, 0.5f, 0.45f, 2800.f, 0.004f, 5.f},
		{0.95f, {1.f, 2.f, 3.f, 4.93f, 6.4f}, {1.f, 0.55f, 0.4f, 0.1f, 0.05f}, 2.8f, 0.5f, 0.5f, 2.f, 0.35f, 700.f, 0.008f},
		{1.95f, {1.f, 3.8f, 8.7f}, {1.f, 0.42f, 0.18f}, 0.5f, 0.7f, 0.8f, 1.f, 0.8f, 1100.f, 0.008f, 2.f},
		{2.20f, {1.f, 2.3f, 3.9f, 5.8f}, {1.f, 0.3f, 0.14f, 0.05f}, 0.38f, 0.6f, 0.9f, 1.f, 0.6f, 420.f, 0.01f},
		{1.12f, {1.f, 2.32f, 4.25f, 6.63f, 9.38f}, {1.f, 0.42f, 0.26f, 0.12f, 0.06f}, 3.f, 0.5f, 0.6f, 2.5f, 0.2f, 5500.f, 0.0015f, 1.6f},
		{2.20f, {1.f, 2.4f, 3.65f}, {1.f, 0.35f, 0.15f}, 0.16f, 0.5f, 0.7f, 1.f, 0.6f, 900.f, 0.004f},
		{1.65f, {1.f, 2.756f, 5.404f, 8.933f}, {1.f, 0.5f, 0.24f, 0.1f}, 0.8f, 0.6f, 0.9f, 1.f, 0.7f, 3200.f, 0.003f},
	};
	static_assert(std::size(kTable) == std::size(kModels));
	enum : size_t { kModel, kHardness, kDecay, kStick, kDetune, kTremolo, kTremoloRate, kRelease, kHall, kWidth, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"model", 0.f, float(std::size(kModels) - 1), 2.f, Scale::Choice, Unit::None, kModels},
		{"hardness", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},
		{"sustain_time", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None},
		{"stick", 0.f, 1.f, 0.4f, Scale::Linear, Unit::Percent},
		{"detune", 0.f, 20.f, 1.5f, Scale::Linear, Unit::Cents}, // battement entre modes jumeaux
		{"tremolo", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent}, // moteur du vibraphone
		{"tremolo_rate", 0.5f, 12.f, 5.f, Scale::Logarithmic, Unit::Hertz},
		{"release_scale", 0.05f, 8.f, 1.f, Scale::Logarithmic, Unit::None}, // au plus court : lames étouffées à la main
		{"hall", 0.f, 1.f, 0.2f, Scale::Linear, Unit::Percent},
		{"width", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},
		{"velocity", 0.f, 1.f, 0.85f, Scale::Linear, Unit::Percent},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain},
	};
	[[nodiscard]] const Model &Current() const noexcept { return kTable[std::min(size_t(Int(kModel)), std::size(kTable) - 1)]; }

	void Prepare() override { m_hall.Prepare(Rate()); }
	void Reset() noexcept override {
		Polyphonic::Reset();
		m_hall.Reset();
		m_random = Random(303);
		m_noise = audio::Noise(audio::NoiseColor::White, 41);
		m_lfo = 0.f;
	}
	void Update() noexcept override {
		for (MalletVoice &v : m_voices)
			if (v.Active())
				v.amp.Configure(Rate(), 0.0005f, 1.f, 1.f, Current().ring * P(kRelease));
	}
	void Start(MalletVoice &v, bool) noexcept override {
		const Model &m = Current();
		v.amp.Configure(Rate(), 0.0005f, 1.f, 1.f, m.ring * P(kRelease));
		v.amp.Reset();
		v.amp.NoteOn();
		v.modes.Clear();
		const float hz = audio::KeyFrequency(v.key), octave = (v.key - 60.f) / 12.f, force = 0.3f + 0.7f * v.velocity;
		// Une mailloche dure et un coup fort réveillent les modes aigus.
		const float bright = std::clamp((0.3f + 1.4f * P(kHardness)) * (0.45f + 0.65f * force), 0.05f, 2.f);
		const float seconds = m.seconds * P(kDecay) * std::exp2(-octave * m.track), cents = P(kDetune) * m.beat * 0.5f / 1200.f;
		const float side = std::clamp(octave / 2.5f, -1.f, 1.f) * P(kWidth) * 0.45f;
		float power = 0.f;
		std::array<float, kModes> level{};
		for (size_t k = 0; k < kModes && m.ratio[k] > 0.f; ++k) {
			level[k] = m.level[k] * (k == 0 ? 1.f : std::pow(bright, 0.5f + 0.35f * float(k)));
			power += level[k] * level[k];
		}
		const float scale = 0.55f * m.gain / std::sqrt(std::max(power, 1e-6f)) * Touch(v, P(kVelocity));
		for (size_t k = 0; k < kModes && m.ratio[k] > 0.f; ++k) {
			const float life = seconds / (1.f + m.damp * float(k)), a = level[k] * scale, spread = (k % 2 == 0 ? 0.12f : -0.12f) * P(kWidth);
			const float place = std::clamp(side + spread, -0.5f, 0.5f), bend = std::exp2(cents);
			v.modes.Add(Rate(), hz * m.ratio[k] * bend, life, a * (0.5f - place) * 0.6f, a * (0.5f + place) * 0.6f, 0.f);
			v.modes.Add(Rate(), hz * m.ratio[k] / bend, life * 0.9f, a * (0.5f - place) * 0.4f, a * (0.5f + place) * 0.4f, 0.f);
		}
		v.strike = P(kStick) * m.strike * force * (0.5f + 0.8f * P(kHardness)) * m.gain;
		v.fall = std::exp(-1.f / (m.strikeFall * Rate()));
		v.knock.Reset();
		v.knock.Design(audio::BiQuadKind::BandPass, Rate(), std::min(m.strikeHz * (0.7f + 0.6f * P(kHardness)), Rate() * 0.4f), 0.8f);
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		std::array<float, kBlock> left{}, right{};
		for (MalletVoice &v : m_voices) {
			if (!v.Active())
				continue;
			for (size_t i = 0; i < n; ++i) {
				float a = 0.f, b = 0.f;
				v.modes.Step(a, b);
				if (v.strike > 1e-5f) {
					const float x = v.knock.Step(m_noise.Next()) * v.strike;
					v.strike *= v.fall;
					a += x;
					b += x;
				}
				const float env = v.amp.Next();
				left[i] += a * env * v.pan.left;
				right[i] += b * env * v.pan.right;
			}
			if (v.modes.Energy() < 2e-5f && v.strike <= 1e-5f)
				v.amp.Reset();
		}
		const float level = P(kLevel), depth = P(kTremolo) * 0.5f, step = P(kTremoloRate) / Rate();
		for (size_t i = 0; i < n; ++i) {
			const float wave = Sine(m_lfo), shift = Sine(m_lfo + 0.12f); // les palettes ne s'ouvrent pas toutes ensemble
			m_lfo += step;
			m_lfo -= m_lfo >= 1.f ? 1.f : 0.f;
			left[i] *= level * (1.f - depth + depth * wave);
			right[i] *= level * (1.f - depth + depth * shift);
		}
		m_hall.Add(left.data(), right.data(), l, r, n, P(kHall) * 0.3f, 0.7f, 0.35f);
	}

private:
	Room m_hall;
	Random m_random{303};
	audio::Noise m_noise{audio::NoiseColor::White, 41};
	float m_lfo = 0.f;
};

} // namespace
