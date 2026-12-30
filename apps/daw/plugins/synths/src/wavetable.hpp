#pragma once
// Tables d’ondes : deux oscillateurs à balayage, unisson, filtre.
#include "common.hpp"

namespace {

constexpr size_t kFrames = 16; ///< cycles d’une banque
using Bank = WaveBank;

constexpr std::string_view kBanks[] = {"analog", "pulse_width", "harmonics", "vowels", "metallic", "own_sound"};

/// Banques d'usine : partagées par toutes les instances, calculées une fois hors du thread audio.
const std::array<Bank, 5> &FactoryBanks() {
	static const std::array<Bank, 5> banks = [] {
		std::array<Bank, 5> out;
		out[0].Build(kFrames, [](size_t f, std::span<audio::Complex> bins) { // sinus → triangle → scie → carré
			const float at = float(f) / float(kFrames - 1) * 3.f;
			for (size_t h = 1; h <= Bank::kHarmonics; ++h) {
				const float k = float(h), odd = h % 2 == 1 ? 1.f : 0.f;
				const float shapes[4] = {h == 1 ? 1.f : 0.f, odd * (h % 4 == 1 ? 0.81f : -0.81f) / (k * k), 0.64f / k, odd * 1.27f / k};
				const auto i = std::min(size_t(at), size_t{2});
				bins[h] = {0.f, -(shapes[i] + (shapes[i + 1] - shapes[i]) * (at - float(i)))};
			}
		});
		out[1].Build(kFrames, [](size_t f, std::span<audio::Complex> bins) { // impulsion de 50 % à 3 %
			const float width = 0.5f - 0.47f * float(f) / float(kFrames - 1);
			for (size_t h = 1; h <= Bank::kHarmonics; ++h)
				bins[h] = {0.f, -Sine(0.5f * float(h) * width) / float(h)};
		});
		out[2].Build(kFrames, [](size_t f, std::span<audio::Complex> bins) { // une bosse qui monte dans la série harmonique
			const float center = 1.f + float(f) * 1.6f;
			for (size_t h = 1; h <= 64; ++h)
				bins[h] = {0.f, -(std::exp(-0.5f * (float(h) - center) * (float(h) - center) / (0.6f + 0.05f * center)) + (h == 1 ? 0.35f : 0.f))};
		});
		out[3].Build(kFrames, [](size_t f, std::span<audio::Complex> bins) { // voyelles a → e → i → o → u (fondamentale de référence : 130 Hz)
			constexpr float kFormants[5][3] = {{730.f, 1090.f, 2440.f}, {530.f, 1840.f, 2480.f}, {270.f, 2290.f, 3010.f}, {570.f, 840.f, 2410.f}, {300.f, 870.f, 2240.f}};
			const float at = float(f) / float(kFrames - 1) * 4.f;
			const auto i = std::min(size_t(at), size_t{3});
			for (size_t h = 1; h <= 60; ++h) {
				const float hz = float(h) * 130.f;
				float gain = 0.02f;
				for (size_t k = 0; k < 3; ++k) {
					const float formant = kFormants[i][k] + (kFormants[i + 1][k] - kFormants[i][k]) * (at - float(i)), width = 70.f + 40.f * float(k);
					gain += (k == 0 ? 1.f : 0.55f) / (1.f + (hz - formant) * (hz - formant) / (width * width));
				}
				bins[h] = {0.f, -gain / std::sqrt(float(h))};
			}
		});
		out[4].Build(kFrames, [](size_t f, std::span<audio::Complex> bins) { // raies espacées, phases mêlées : cloches et verre
			Random random(77);
			for (size_t h = 1; h <= 200; ++h) {
				const float phase = random.Unit(), chance = random.Unit(), keep = float(f) / float(kFrames - 1);
				const float gain = h == 1 ? 1.f : (chance < 0.15f + 0.35f * keep ? keep / std::pow(float(h), 1.2f - 0.6f * keep) : 0.f);
				bins[h] = audio::Complex{Sine(phase), Sine(phase + 0.25f)} * gain;
			}
		});
		return out;
	}();
	return banks;
}

struct WaveVoice : PolyVoice {
	static constexpr size_t kUnison = 7;
	std::array<std::array<float, kUnison>, 2> phase{};
	float sub = 0.f;
	audio::Adsr mod;
	std::array<SweepFilter, 2> filter;
};

struct Wavetable final : Polyphonic<WaveVoice, 12> {
	static constexpr std::string_view kId = "wavetable", kCategory = "synth";
	static constexpr size_t kSounds = 1;
	enum : size_t {
		kBankA, kPositionA, kLevelA, kBankB, kPositionB, kPitchB, kLevelB, kSub, kVoices, kDetune, kSpread,
		kCutoff, kResonance, kFilterEnv, kKeyTrack, kAttack, kDecay, kSustain, kRelease, kModAttack, kModDecay, kModPosition,
		kLfoRate, kLfoPosition, kLfoCutoff, kLfoPitch, kVelocity, kLevel,
	};
	static constexpr Param kParams[] = {
		{"bank_1", 0.f, 5.f, 0.f, Scale::Choice, Unit::None, kBanks, "oscillator_1"},
		{"position_1", 0.f, 1.f, 0.66f, Scale::Linear, Unit::Percent, {}, "oscillator_1"},
		{"level_1", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent, {}, "oscillator_1"},
		{"bank_2", 0.f, 5.f, 3.f, Scale::Choice, Unit::None, kBanks, "oscillator_2"},
		{"position_2", 0.f, 1.f, 0.2f, Scale::Linear, Unit::Percent, {}, "oscillator_2"},
		{"pitch_2", -24.f, 24.f, 0.f, Scale::Integer, Unit::Semitones, {}, "oscillator_2"},
		{"level_2", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "oscillator_2"},
		{"sub", 0.f, 1.f, 0.2f, Scale::Linear, Unit::Percent, {}, "unison"},
		{"unison", 1.f, 7.f, 3.f, Scale::Integer, Unit::None, {}, "unison"},
		{"detune", 0.f, 100.f, 14.f, Scale::Linear, Unit::Cents, {}, "unison"},
		{"spread", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent, {}, "unison"},
		{"cutoff", 30.f, 18000.f, 9000.f, Scale::Logarithmic, Unit::Hertz, {}, "filter"},
		{"resonance", 0.5f, 12.f, 0.8f, Scale::Logarithmic, Unit::None, {}, "filter"},
		{"filter_amount", -1.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "filter"},
		{"key_track", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent, {}, "filter"},
		{"attack", 0.001f, 8.f, 0.01f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"decay", 0.005f, 8.f, 0.4f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"sustain", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent, {}, "envelope"},
		{"release", 0.005f, 8.f, 0.3f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"mod_attack", 0.001f, 8.f, 0.005f, Scale::Logarithmic, Unit::Seconds, {}, "modulation"},
		{"mod_decay", 0.005f, 8.f, 0.8f, Scale::Logarithmic, Unit::Seconds, {}, "modulation"},
		{"mod_position", -1.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "modulation"},
		{"lfo_rate", 0.02f, 20.f, 0.4f, Scale::Logarithmic, Unit::Hertz, {}, "modulation"},
		{"lfo_position", 0.f, 1.f, 0.15f, Scale::Linear, Unit::Percent, {}, "modulation"},
		{"lfo_cutoff", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "modulation"},
		{"vibrato", 0.f, 100.f, 0.f, Scale::Linear, Unit::Cents, {}, "modulation"},
		{"velocity", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};

	void Prepare() override {
		m_factory = &FactoryBanks();
		const Sound *sound = Sample();
		if (!sound || sound->Frames() < Bank::kHarmonics)
			return;
		// Son de l'utilisateur : seize morceaux répartis sur sa durée, chacun devient un cycle.
		const audio::FftPlan plan(Bank::kSize);
		m_own.Build(kFrames, [&](size_t f, std::span<audio::Complex> bins) {
			const size_t room = sound->Frames() > Bank::kSize ? sound->Frames() - Bank::kSize : 0, from = room * f / (kFrames - 1);
			std::vector<audio::Complex> work(Bank::kSize);
			for (size_t i = 0; i < Bank::kSize && from + i < sound->Frames(); ++i)
				work[i] = 0.5f * (sound->left[from + i] + sound->right[from + i]);
			plan.Forward(work);
			for (size_t h = 1; h <= Bank::kHarmonics; ++h)
				bins[h] = work[h];
		});
	}
	void Update() noexcept override {
		for (WaveVoice &v : m_voices)
			if (v.Active())
				Configure(v);
	}
	void Start(WaveVoice &v, bool stolen) noexcept override {
		if (!stolen) {
			for (auto &row : v.phase)
				for (float &p : row)
					p = m_random.Unit(); // phases libres : l'unisson ne démarre pas en bloc
			v.sub = 0.f;
			v.mod.Reset();
			for (SweepFilter &f : v.filter)
				f.Reset();
		}
		Configure(v);
		v.mod.NoteOn();
	}
	void Release(WaveVoice &v) noexcept override {
		v.amp.NoteOff();
		v.mod.NoteOff();
	}
	void Reset() noexcept override {
		Polyphonic::Reset();
		m_random = Random(4242);
		m_lfo = 0.f;
	}
	void Render(float *l, float *r, size_t frames) noexcept override {
		constexpr size_t kControl = 32;
		for (size_t done = 0; done < frames;) {
			const size_t n = std::min(kControl, frames - done);
			const float lfo = Sine(m_lfo);
			m_lfo = Wrap(m_lfo + P(kLfoRate) * float(n) / Rate());
			for (WaveVoice &v : m_voices)
				if (v.Active())
					RenderVoice(v, l + done, r + done, n, lfo);
			done += n;
		}
	}

private:
	void Configure(WaveVoice &v) noexcept {
		v.amp.Configure(Rate(), P(kAttack), P(kDecay), P(kSustain), P(kRelease));
		v.mod.Configure(Rate(), P(kModAttack), P(kModDecay), 0.f, P(kModDecay));
	}
	[[nodiscard]] const Bank &BankOf(int index) const noexcept {
		if (index >= 5)
			return m_own.Ready() ? m_own : (*m_factory)[0];
		return (*m_factory)[size_t(std::max(index, 0))];
	}
	void RenderVoice(WaveVoice &v, float *l, float *r, size_t n, float lfo) noexcept {
		std::array<float, 32> left{}, right{};
		const float mod = v.mod.Value();
		const int unison = std::clamp(Int(kVoices), 1, int(WaveVoice::kUnison));
		const float scale = 1.f / std::sqrt(float(unison)), pitch = v.key + lfo * P(kLfoPitch) / 100.f;
		for (size_t o = 0; o < 2; ++o) {
			const float level = P(o == 0 ? kLevelA : kLevelB);
			if (level <= 0.f)
				continue;
			const Bank &bank = BankOf(Int(o == 0 ? kBankA : kBankB));
			const float at = std::clamp(P(o == 0 ? kPositionA : kPositionB) + mod * P(kModPosition) + lfo * P(kLfoPosition), 0.f, 1.f) * float(kFrames - 1);
			const auto frame = std::min(size_t(at), kFrames - 2);
			const float blend = at - float(frame);
			for (int u = 0; u < unison; ++u) {
				const float offset = unison == 1 ? 0.f : 2.f * float(u) / float(unison - 1) - 1.f;
				const float step = std::min(audio::KeyFrequency(pitch + (o == 1 ? P(kPitchB) : 0.f) + offset * P(kDetune) * 0.005f) / Rate(), 0.49f);
				const size_t mip = Bank::Mip(step);
				const float *a = bank.Table(frame, mip), *b = bank.Table(frame + 1, mip);
				const audio::StereoGain pan = audio::Pan(offset * P(kSpread) * (o == 0 ? 1.f : -1.f));
				const float gl = level * scale * pan.left, gr = level * scale * pan.right;
				float phase = v.phase[o][size_t(u)];
				for (size_t i = 0; i < n; ++i) {
					const float ya = Bank::Read(a, phase), y = ya + (Bank::Read(b, phase) - ya) * blend;
					left[i] += y * gl;
					right[i] += y * gr;
					phase += step;
					phase -= phase >= 1.f ? 1.f : 0.f;
				}
				v.phase[o][size_t(u)] = phase;
			}
		}
		const float sub = P(kSub) * 0.7f, subStep = audio::KeyFrequency(pitch - 12.f) / Rate();
		const float cutoff = P(kCutoff) * std::exp2(mod * P(kFilterEnv) * 6.f + (v.key - 60.f) / 12.f * P(kKeyTrack) + lfo * P(kLfoCutoff) * 3.f);
		v.filter[0].Set(SweepFilter::Kind::LowPass, Rate(), std::clamp(cutoff, 20.f, Rate() * 0.45f), P(kResonance));
		v.filter[1].CopyDesign(v.filter[0]);
		const float gain = Touch(v, P(kVelocity)) * P(kLevel) * 0.32f;
		for (size_t i = 0; i < n; ++i) {
			const float low = Sine(v.sub) * sub, env = v.amp.Next() * gain;
			v.sub = Wrap(v.sub + subStep);
			(void)v.mod.Next();
			l[i] += v.filter[0].Step(left[i] + low) * env * v.pan.left;
			r[i] += v.filter[1].Step(right[i] + low) * env * v.pan.right;
		}
	}

	const std::array<Bank, 5> *m_factory = nullptr;
	Bank m_own;
	Random m_random{4242};
	float m_lfo = 0.f;
};

} // namespace
