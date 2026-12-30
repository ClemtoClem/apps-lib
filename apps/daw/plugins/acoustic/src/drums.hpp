#pragma once
// Batterie acoustique.
#include "common.hpp"

namespace {

/// Batterie acoustique : modes d'une peau circulaire, timbre de caisse claire, cymbales aux partiels
/// serrés. L'instrument natif « drum_kit » est, lui, une batterie électronique.
struct Drums final : Instrument {
	static constexpr std::string_view kId = "drums", kCategory = "drums";
	enum : size_t { kKickTune, kKickDamp, kKickLevel, kSnareTune, kWires, kSnareLevel, kTomTune, kTomDamp, kTomLevel, kHatDecay, kHatLevel, kCymbalDecay, kCymbalLevel, kStick, kHuman, kRoom, kRoomSize, kWidth, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"kick_tune", -12.f, 12.f, 0.f, Scale::Linear, Unit::Semitones, {}, "kick"},
		{"kick_damping", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent, {}, "kick"},
		{"kick_level", 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain, {}, "kick"},
		{"snare_tune", -12.f, 12.f, 0.f, Scale::Linear, Unit::Semitones, {}, "snare"},
		{"snare_wires", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "snare"},
		{"snare_level", 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain, {}, "snare"},
		{"tom_tune", -12.f, 12.f, 0.f, Scale::Linear, Unit::Semitones, {}, "tom"},
		{"tom_damping", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent, {}, "tom"},
		{"tom_level", 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain, {}, "tom"},
		{"hat_decay", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None, {}, "cymbals"},
		{"hat_level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "cymbals"},
		{"cymbal_decay", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None, {}, "cymbals"},
		{"cymbal_level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "cymbals"},
		{"stick", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "output"},
		{"humanize", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent, {}, "output"},
		{"room", 0.f, 1.f, 0.25f, Scale::Linear, Unit::Percent, {}, "output"},
		{"room_size", 0.f, 1.f, 0.35f, Scale::Linear, Unit::Percent, {}, "output"},
		{"width", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent, {}, "output"},
		{"velocity", 0.f, 1.f, 0.9f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};

	void Prepare() override { m_room.Prepare(Rate()); }
	void Reset() noexcept override {
		for (Hit &h : m_hits)
			h.active = false;
		m_room.Reset();
		m_random = Random(808);
		m_noise = audio::Noise(audio::NoiseColor::White, 21);
		m_next = 0;
	}
	void NoteOff(const Note &) noexcept override {}
	void AllOff() noexcept override {}
	[[nodiscard]] size_t Voices() const noexcept override { return size_t(std::ranges::count_if(m_hits, &Hit::active)); }

	void NoteOn(const Note &note) noexcept override {
		const float human = P(kHuman), force = std::clamp((1.f + P(kVelocity) * (note.velocity - 1.f)) * (1.f + 0.12f * human * m_random.Signed()), 0.f, 1.2f);
		const float drift = human * 0.15f * m_random.Signed(); // demi-tons
		const int key = note.key;
		switch (key) {
		case 35: case 36: Skin(note.pan, 0.f, force * P(kKickLevel) * 1.25f, 56.f, P(kKickTune) + drift, 0.55f * (1.2f - P(kKickDamp)), 0.35f, 3200.f, 0.006f, 0.5f); break;
		case 37: Stick(note.pan, 0.15f, force * P(kSnareLevel), 1750.f, 0.05f); break;
		case 38: case 40: case 39: Snare(note.pan, force, drift + (key == 40 ? 1.f : 0.f), key == 40); break;
		case 41: Tom(note.pan, force, 82.f, drift, 0.45f); break;
		case 43: Tom(note.pan, force, 98.f, drift, 0.3f); break;
		case 45: Tom(note.pan, force, 118.f, drift, 0.15f); break;
		case 47: Tom(note.pan, force, 138.f, drift, -0.05f); break;
		case 48: Tom(note.pan, force, 160.f, drift, -0.2f); break;
		case 50: Tom(note.pan, force, 185.f, drift, -0.35f); break;
		case 42: case 44: case 46: {
			for (Hit &h : m_hits) // un charleston frappé étouffe le précédent
				if (h.active && h.hat)
					h.choke = true;
			const float open = key == 46 ? 1.f : 0.f;
			Cymbal(note.pan, -0.35f, force * P(kHatLevel) * (key == 44 ? 0.5f : 0.75f), 410.f, (0.07f + 0.8f * open) * P(kHatDecay), 0.9f, 6800.f, true);
			break;
		}
		case 51: case 59: Cymbal(note.pan, 0.4f, force * P(kCymbalLevel) * 0.6f, 330.f, 2.2f * P(kCymbalDecay), 0.35f, 5200.f, false); break;
		case 53: Stick(note.pan, 0.4f, force * P(kCymbalLevel) * 0.8f, 1050.f, 1.4f * P(kCymbalDecay)); break;
		case 56: Stick(note.pan, 0.1f, force * P(kCymbalLevel), 560.f, 0.25f); break;
		case 49: case 52: case 55: case 57: Cymbal(note.pan, key == 49 ? -0.45f : 0.5f, force * P(kCymbalLevel), key == 55 ? 420.f : 260.f, (key == 55 ? 1.2f : 2.8f) * P(kCymbalDecay), 1.f, 3600.f, false); break;
		default: { // autres octaves : même disposition que la première
			constexpr uint8_t kCycle[12] = {36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 49};
			Note same = note;
			same.key = kCycle[size_t(key % 12)];
			NoteOn(same);
			break;
		}
		}
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		std::array<float, kBlock> left{}, right{};
		const float fade = std::exp(-1.f / (0.012f * Rate()));
		for (Hit &h : m_hits) {
			if (!h.active)
				continue;
			for (size_t i = 0; i < n; ++i) {
				float a = 0.f, b = 0.f;
				h.modes.Step(a, b);
				// Le bruit d'une cymbale gonfle un instant avant de retomber.
				h.rise += (1.f - h.rise) * h.swell;
				const float x = h.filter.Step(m_noise.Next()) * h.noise * h.rise, click = h.click * m_noise.Next();
				h.noise *= h.noiseFall;
				h.click *= h.clickFall;
				a += (x + click) * h.left;
				b += (x + click) * h.right;
				if (h.choke)
					h.gain *= fade;
				left[i] += a * h.gain;
				right[i] += b * h.gain;
			}
			h.active = h.gain > 1e-4f && (h.modes.Energy() > 3e-5f || h.noise > 1e-4f || h.click > 1e-4f);
		}
		const float level = P(kLevel);
		for (size_t i = 0; i < n; ++i) {
			left[i] = audio::SoftClip(left[i], 1.2f) * level;
			right[i] = audio::SoftClip(right[i], 1.2f) * level;
		}
		m_room.Add(left.data(), right.data(), l, r, n, P(kRoom) * 0.4f, P(kRoomSize), 0.45f);
	}

private:
	struct Hit {
		ModalBank<48> modes;
		audio::BiQuad filter;
		float noise = 0.f, noiseFall = 0.f, click = 0.f, clickFall = 0.f, rise = 1.f, swell = 1.f, gain = 1.f, left = 0.7f, right = 0.7f;
		bool active = false, hat = false, choke = false;
	};
	Hit &Next(float pan, float place) noexcept {
		Hit &h = m_hits[m_next++ % m_hits.size()];
		const audio::StereoGain side = audio::Pan(std::clamp(pan + place * P(kWidth), -1.f, 1.f));
		h.modes.Clear();
		h.filter.Reset();
		h.noise = h.click = 0.f;
		h.noiseFall = h.clickFall = 0.f;
		h.rise = h.swell = h.gain = 1.f;
		h.left = side.left;
		h.right = side.right;
		h.active = true;
		h.hat = h.choke = false;
		return h;
	}
	[[nodiscard]] float Fall(float seconds) const noexcept { return std::exp(-6.9078f / std::max(seconds * Rate(), 1.f)); }
	/// Peau frappée : rapports des modes d'une membrane idéale, les hauts s'éteignent plus vite.
	Hit &Skin(float pan, float place, float force, float hz, float tune, float seconds, float overtones, float clickHz, float clickSeconds, float noise) noexcept {
		constexpr float kRatios[] = {1.f, 1.593f, 2.136f, 2.296f, 2.653f, 2.918f, 3.156f, 3.501f};
		Hit &h = Next(pan, place);
		const float base = hz * audio::PitchRatio(tune);
		for (size_t k = 0; k < std::size(kRatios); ++k) {
			const float gain = force * (k == 0 ? 0.95f : overtones * 0.6f / float(k)) * (k == 0 ? 1.f : 0.4f + 0.6f * force);
			h.modes.Add(Rate(), base * kRatios[k], seconds / (1.f + 0.55f * float(k)), gain * h.left, gain * h.right);
		}
		// La peau tendue par le coup sonne plus haut un instant : un second mode, bref, donne ce glissement.
		h.modes.Add(Rate(), base * 1.35f, seconds * 0.18f, force * 0.6f * h.left, force * 0.6f * h.right);
		h.filter.Design(audio::BiQuadKind::LowPass, Rate(), clickHz * (0.5f + P(kStick)), 0.7f);
		h.noise = force * noise * (0.4f + P(kStick));
		h.noiseFall = Fall(clickSeconds * 5.f);
		return h;
	}
	void Tom(float pan, float force, float hz, float drift, float place) noexcept {
		Skin(pan, place, force * P(kTomLevel) * 0.9f, hz, P(kTomTune) + drift, 0.9f * (1.15f - P(kTomDamp)), 0.5f, 2600.f, 0.008f, 0.3f);
	}
	void Snare(float pan, float force, float drift, bool rim) noexcept {
		Skin(pan, 0.05f, force * P(kSnareLevel) * 0.6f, 186.f, P(kSnareTune) + drift, 0.28f, 0.9f, 5000.f, 0.004f, 0.6f);
		Hit &wires = Next(pan, 0.05f);
		wires.filter.Design(audio::BiQuadKind::BandPass, Rate(), 3300.f + 1800.f * force, 0.45f);
		wires.noise = force * P(kSnareLevel) * P(kWires) * 1.5f;
		wires.noiseFall = Fall(0.16f + 0.22f * P(kWires));
		if (rim)
			Stick(pan, 0.05f, force * P(kSnareLevel) * 0.7f, 1250.f, 0.07f);
	}
	/// Bois ou métal bref : bord de caisse, cloche, dôme de cymbale.
	void Stick(float pan, float place, float force, float hz, float seconds) noexcept {
		constexpr float kRatios[] = {1.f, 1.51f, 2.43f, 3.76f, 5.1f};
		Hit &h = Next(pan, place);
		for (size_t k = 0; k < std::size(kRatios); ++k) {
			const float gain = force * 0.45f / float(k + 1);
			h.modes.Add(Rate(), hz * kRatios[k], seconds / (1.f + 0.4f * float(k)), gain * h.left, gain * h.right);
		}
		h.click = force * 0.25f * P(kStick);
		h.clickFall = Fall(0.006f);
	}
	void Cymbal(float pan, float place, float force, float hz, float seconds, float wash, float washHz, bool hat) noexcept {
		Hit &h = Next(pan, place);
		Random shape(uint32_t(hz) * 7919u + 13u); // même cymbale à chaque coup
		for (int k = 0; k < 44; ++k) {
			const float ratio = 1.f + 0.9f * float(k) * (0.75f + 0.5f * shape.Unit()), gain = force * 0.05f * (0.4f + shape.Unit()) * (ratio * hz < 1500.f ? 0.4f : 1.f);
			const float side = 0.35f * shape.Signed() * P(kWidth);
			h.modes.Add(Rate(), hz * ratio, seconds * (0.4f + 0.6f * shape.Unit()) / (1.f + ratio * 0.02f), gain * h.left * (1.f - side), gain * h.right * (1.f + side), shape.Unit());
		}
		h.filter.Design(audio::BiQuadKind::HighPass, Rate(), washHz * (0.7f + 0.4f * force), 0.7f);
		h.noise = force * wash * 0.4f;
		h.noiseFall = Fall(seconds * 0.8f);
		h.rise = hat ? 1.f : 0.25f;
		h.swell = 1.f - std::exp(-1.f / (0.02f * Rate()));
		h.click = force * 0.3f * P(kStick);
		h.clickFall = Fall(0.004f);
		h.hat = hat;
	}

	std::array<Hit, 24> m_hits{};
	Room m_room;
	Random m_random{808};
	audio::Noise m_noise{audio::NoiseColor::White, 21};
	size_t m_next = 0;
};

} // namespace
