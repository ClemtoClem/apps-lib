#pragma once
// Orgues, harmoniums et accordéons : neuf jeux tirés ensemble, cabine tournante, percussion.
#include <daw/plugins/wavetable.hpp>

#include "common.hpp"

namespace {

constexpr size_t kStops = 9;

struct OrganVoice : PolyVoice {
	std::array<std::array<float, 3>, kStops> phase{}; ///< jusqu'à trois rangs légèrement désaccordés
	float click = 0.f, bell = 0.f, bellPhase = 0.f;
};

/// Deux rotors dont la vitesse change avec inertie : effet Doppler et ouverture pour l'aigu, simple ombre pour le grave.
class Rotary {
public:
	void Prepare(float rate) {
		for (audio::DelayLine &d : m_delay)
			d = audio::DelayLine(size_t(rate * 0.004f) + 4);
		Reset();
	}
	void Reset() noexcept {
		for (audio::DelayLine &d : m_delay)
			d.Clear();
		m_low = {};
		m_horn = m_drum = 0.f;
		m_hornHz = m_drumHz = 0.f;
	}
	/// `speed` : 0 arrêt, 1 lent, 2 rapide.
	void Process(float *l, float *r, size_t n, float rate, int speed) noexcept {
		constexpr float kHorn[] = {0.f, 0.8f, 6.8f}, kDrum[] = {0.f, 0.7f, 5.7f};
		const auto s = size_t(std::clamp(speed, 0, 2));
		m_hornHz += (kHorn[s] - m_hornHz) * (1.f - std::exp(-float(n) / (0.5f * rate)));
		m_drumHz += (kDrum[s] - m_drumHz) * (1.f - std::exp(-float(n) / (1.6f * rate)));
		const float depth = std::min(m_hornHz / 0.8f, 1.f), split = 1.f - std::exp(-kTwoPi * 800.f / rate), middle = 0.0012f * rate, sweep = 0.00042f * rate * depth;
		for (size_t i = 0; i < n; ++i) {
			const std::array<float *, 2> side = {l + i, r + i};
			for (size_t c = 0; c < 2; ++c) {
				float &low = m_low[c];
				low += (*side[c] - low) * split;
				m_delay[c].Write(*side[c] - low);
				const float turn = m_horn + 0.25f * float(c), wave = Sine(turn), drum = Sine(m_drum + 0.25f * float(c));
				*side[c] = m_delay[c].Tap(middle + sweep * wave) * (1.f - 0.3f * depth * (0.5f + 0.5f * Sine(turn + 0.25f))) + low * (1.f - 0.16f * depth * (0.5f + 0.5f * drum));
			}
			m_horn += m_hornHz / rate;
			m_horn -= m_horn >= 1.f ? 1.f : 0.f;
			m_drum += m_drumHz / rate;
			m_drum -= m_drum >= 1.f ? 1.f : 0.f;
		}
	}

private:
	std::array<audio::DelayLine, 2> m_delay{audio::DelayLine(8), audio::DelayLine(8)};
	std::array<float, 2> m_low{};
	float m_horn = 0.f, m_drum = 0.f, m_hornHz = 0.f, m_drumHz = 0.f;
};

struct OrganModel {
	float gain; ///< aligne les modèles entre eux, d’après leur niveau mesuré
	float attack, release;
	float chiff;			  ///< crachement du tuyau ou clic du contact
	int ranks = 1;			  ///< rangs par jeu
	float cents = 0.f;		  ///< écart entre rangs
	float breath = 0.f;
};

struct Organ final : Polyphonic<OrganVoice, 16> {
	using Model = OrganModel;
	static constexpr std::string_view kId = "organ", kCategory = "keys";
	static constexpr std::string_view kModels[] = {"tonewheel", "transistor", "principal", "flutes", "reeds", "harmonium", "accordion", "bandoneon", "theatre", "calliope"};
	static constexpr std::string_view kHarmonics[] = {"second", "third"};
	static constexpr std::string_view kSpeeds[] = {"stopped", "slow", "fast"};
	/// Hauteur de chaque jeu, rapportée au huit pieds.
	static constexpr std::array<float, kStops> kFeet = {0.5f, 1.5f, 1.f, 2.f, 3.f, 4.f, 5.f, 6.f, 8.f};
	/// Dans l'ordre de `kModels`. En fin de liste seulement : les projets gardent le rang.
	static constexpr Model kTable[] = {
		{0.99f, 0.002f, 0.01f, 1.f},
		{0.78f, 0.002f, 0.015f, 0.4f},
		{0.81f, 0.045f, 0.12f, 0.7f, 2, 1.2f, 0.01f},
		{0.93f, 0.06f, 0.14f, 0.9f, 1, 0.f, 0.03f},
		{0.99f, 0.03f, 0.09f, 0.2f, 1, 0.f, 0.01f},
		{0.77f, 0.07f, 0.12f, 0.f, 2, 3.5f, 0.02f},
		{0.99f, 0.03f, 0.07f, 0.f, 3, 13.f, 0.01f},
		{0.77f, 0.035f, 0.07f, 0.f, 2, 1.5f, 0.01f},
		{0.97f, 0.05f, 0.12f, 0.5f, 2, 3.f, 0.01f},
		{1.01f, 0.03f, 0.08f, 1.5f, 1, 0.f, 0.12f},
	};
	static_assert(std::size(kTable) == std::size(kModels));
	enum : size_t { kModel, kFirst, kPercussion = kFirst + kStops, kPercussionDecay, kPercussionHarmonic, kClick, kDetune, kVibrato, kVibratoRate, kRotary, kDrive, kHall, kSpread, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"model", 0.f, float(std::size(kModels) - 1), 0.f, Scale::Choice, Unit::None, kModels},
		{"foot_16", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_quint", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_8", 0.f, 1.f, 1.f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_4", 0.f, 1.f, 0.2f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_nazard", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_2", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_tierce", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_larigot", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_1", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"percussion", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "attack"},
		{"percussion_decay", 0.05f, 2.f, 0.3f, Scale::Logarithmic, Unit::Seconds, {}, "attack"},
		{"percussion_harmonic", 0.f, 1.f, 1.f, Scale::Choice, Unit::None, kHarmonics, "attack"},
		{"click", 0.f, 1.f, 0.35f, Scale::Linear, Unit::Percent, {}, "attack"},
		{"detune", 0.f, 2.f, 1.f, Scale::Linear, Unit::Percent, {}, "modulation"}, // écart entre rangs
		{"vibrato", 0.f, 100.f, 0.f, Scale::Linear, Unit::Cents, {}, "modulation"},
		{"vibrato_rate", 0.1f, 12.f, 6.f, Scale::Logarithmic, Unit::Hertz, {}, "modulation"},
		{"rotary", 0.f, 2.f, 0.f, Scale::Choice, Unit::None, kSpeeds, "modulation"},
		{"drive", 0.f, 1.f, 0.1f, Scale::Linear, Unit::Percent, {}, "output"},
		{"hall", 0.f, 1.f, 0.1f, Scale::Linear, Unit::Percent, {}, "output"},
		{"spread", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent, {}, "output"},
		{"velocity", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};
	[[nodiscard]] const Model &Current() const noexcept { return kTable[Index()]; }

	void Prepare() override {
		m_waves = &Waves();
		m_rotary.Prepare(Rate());
		m_hall.Prepare(Rate());
	}
	void Reset() noexcept override {
		Polyphonic::Reset();
		m_rotary.Reset();
		m_hall.Reset();
		m_random = Random(1899);
		m_noise = audio::Noise(audio::NoiseColor::White, 57);
		m_lfo = 0.f;
		m_drive.Forget();
	}
	void Update() noexcept override {
		for (OrganVoice &v : m_voices)
			if (v.Active())
				v.amp.Configure(Rate(), Current().attack, 1.f, 1.f, Current().release);
	}
	void Start(OrganVoice &v, bool stolen) noexcept override {
		const Model &m = Current();
		v.amp.Configure(Rate(), m.attack, 1.f, 1.f, m.release);
		bool alone = true; // la percussion ne sonne que sur la première touche d'un jeu lié
		for (const OrganVoice &other : m_voices)
			alone = alone && (&other == &v || !other.Active() || other.Released());
		if (!stolen)
			for (auto &rank : v.phase)
				for (float &p : rank)
					p = m_random.Unit();
		v.bell = alone ? P(kPercussion) * 0.9f : 0.f;
		v.bellPhase = 0.f;
		v.click = P(kClick) * m.chiff * 0.35f;
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		const Model &m = Current();
		std::array<float, kBlock> left{}, right{};
		std::array<float, kStops> stop;
		float power = 0.f;
		for (size_t k = 0; k < kStops; ++k) {
			stop[k] = P(kFirst + k) * P(kFirst + k);
			power += stop[k] * stop[k];
		}
		// Tirer un jeu enrichit le son sans doubler son niveau.
		const float level = 0.26f * m.gain / std::sqrt(std::max(power, 0.25f)) / std::sqrt(float(m.ranks));
		const float wobble = std::exp2(P(kVibrato) / 1200.f * Sine(m_lfo));
		m_lfo += P(kVibratoRate) * float(n) / Rate();
		m_lfo -= std::floor(m_lfo);
		const float fall = std::exp(-1.f / ((m.attack < 0.01f ? 0.003f : 0.025f) * Rate())), ding = std::exp(-6.9078f / (P(kPercussionDecay) * 2.f * Rate()));
		for (OrganVoice &v : m_voices) {
			if (!v.Active())
				continue;
			std::array<float, kBlock> a{}, b{};
			const float hz = audio::KeyFrequency(v.key) * wobble;
			for (size_t k = 0; k < kStops; ++k) {
				if (stop[k] < 1e-4f)
					continue;
				float pitch = hz * kFeet[k];
				if (Index() == 0) // au bout de la rangée de roues, l'orgue reprend celles de l'octave d'en dessous
					while (pitch > 5920.f)
						pitch *= 0.5f;
				for (int q = 0; q < m.ranks; ++q) {
					const float offset = m.ranks == 1 ? 0.f : 2.f * float(q) / float(m.ranks - 1) - 1.f;
					const float step = std::min(pitch * std::exp2(offset * m.cents * P(kDetune) / 1200.f) / Rate(), 0.45f);
					const float *table = m_waves->Table(Index(), WaveBank::Mip(step));
					const audio::StereoGain pan = audio::Pan(std::clamp(offset * 0.7f + (k % 2 == 0 ? 0.25f : -0.25f), -1.f, 1.f) * P(kSpread));
					const float gl = stop[k] * pan.left * 1.414f, gr = stop[k] * pan.right * 1.414f;
					float phase = v.phase[k][size_t(q)];
					for (size_t i = 0; i < n; ++i) {
						const float x = WaveBank::Read(table, phase);
						a[i] += x * gl;
						b[i] += x * gr;
						phase += step;
						phase -= phase >= 1.f ? 1.f : 0.f;
					}
					v.phase[k][size_t(q)] = phase;
				}
			}
			const float gain = Touch(v, P(kVelocity)) * level, bellStep = std::min(hz * (Int(kPercussionHarmonic) == 0 ? 2.f : 3.f) / Rate(), 0.45f);
			for (size_t i = 0; i < n; ++i) {
				const float noise = m_noise.Next(), env = v.amp.Next(), strike = v.bell * Sine(v.bellPhase), air = noise * (v.click + m.breath);
				v.bellPhase += bellStep;
				v.bellPhase -= v.bellPhase >= 1.f ? 1.f : 0.f;
				v.bell *= ding;
				v.click *= fall;
				left[i] += (a[i] + strike + air) * env * gain * v.pan.left;
				right[i] += (b[i] + strike + air) * env * gain * v.pan.right;
			}
		}
		m_drive.Begin(1.f + 5.f * P(kDrive) * P(kDrive), n, Rate());
		for (size_t i = 0; i < n; ++i) {
			const float drive = m_drive.Next(), makeup = P(kLevel) / std::sqrt(drive);
			left[i] = std::tanh(left[i] * drive) * makeup;
			right[i] = std::tanh(right[i] * drive) * makeup;
		}
		if (Int(kRotary) > 0 || m_turning) {
			m_rotary.Process(left.data(), right.data(), n, Rate(), Int(kRotary));
			m_turning = true; // une fois branchée, la cabine ralentit puis s'arrête : pas de saut
		}
		m_hall.Add(left.data(), right.data(), l, r, n, P(kHall) * 0.24f, 0.85f, 0.3f);
	}

private:
	[[nodiscard]] size_t Index() const noexcept { return std::min(size_t(Int(kModel)), std::size(kTable) - 1); }
	/// Un cycle par modèle, partagé par toutes les instances et calculé hors du thread audio.
	static const WaveBank &Waves() {
		static const WaveBank bank = [] {
			WaveBank out;
			out.Build(std::size(kModels), [](size_t model, std::span<audio::Complex> bins) {
				const auto bell = [](float h, float center, float width) { return std::exp(-0.5f * (h - center) * (h - center) / (width * width)); };
				for (size_t h = 1; h <= 96; ++h) {
					const float k = float(h), odd = h % 2 == 1 ? 1.f : 0.f;
					float x = 0.f;
					switch (model) {
					case 0: x = h == 1 ? 1.f : h == 2 ? 0.012f : h == 3 ? 0.008f : 0.f; break; // roue presque pure
					case 1: x = odd / std::pow(k, 1.25f) + (1.f - odd) * 0.12f / k; break;
					case 2: x = std::exp(-0.52f * (k - 1.f)) * (h <= 12 ? 1.f : 0.f); break;
					case 3: x = h == 1 ? 1.f : h <= 7 ? (odd * 0.16f + 0.035f) * std::exp(-0.35f * (k - 1.f)) : 0.f; break;
					case 4: x = (0.55f + 0.9f * bell(k, 4.5f, 3.f)) / std::pow(k, 0.65f) * std::exp(-k / 28.f); break;
					case 5: x = (0.6f + 0.6f * bell(k, 5.f, 2.5f)) / std::pow(k, 0.95f) * std::exp(-k / 30.f); break;
					case 6: x = (0.5f + 0.7f * bell(k, 4.f, 2.2f)) / std::pow(k, 0.8f) * std::exp(-k / 26.f); break;
					case 7: x = (odd * 0.9f + 0.35f) * (0.6f + 0.6f * bell(k, 6.f, 3.f)) / std::pow(k, 0.85f) * std::exp(-k / 24.f); break;
					case 8: x = h == 1 ? 1.f : std::exp(-1.05f * (k - 1.f)) * (h <= 8 ? 0.9f : 0.f); break;
					default: x = h == 1 ? 1.f : h == 2 ? 0.16f : h == 3 ? 0.08f : 0.f; break;
					}
					bins[h] = {0.f, -x};
				}
			});
			return out;
		}();
		return bank;
	}

	const WaveBank *m_waves = nullptr;
	Rotary m_rotary;
	Room m_hall;
	Ramp m_drive;
	Random m_random{1899};
	audio::Noise m_noise{audio::NoiseColor::White, 57};
	float m_lfo = 0.f;
	bool m_turning = false;
};

} // namespace
