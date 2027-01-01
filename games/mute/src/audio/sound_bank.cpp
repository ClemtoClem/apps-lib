// Définitions de mute/audio/sound_bank.hpp
#include "mute/audio/sound_bank.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <utility>

#include <audio/dsp.hpp>
#include <jobs/jobs.hpp>

namespace mute {

namespace {

constexpr float kTau = 2.f * kPi;

float Smooth(float x) {
	x = std::clamp(x, 0.f, 1.f);
	return x * x * (3.f - 2.f * x);
}

/// Bande de travail : on y additionne résonances, souffles et éclats.
class Tape {
public:
	Tape(float seconds, uint64_t seed) : m_dice(seed), m_out(size_t(seconds * kSoundRate), 0.f) {}

	[[nodiscard]] float Seconds() const { return float(m_out.size()) / kSoundRate; }
	[[nodiscard]] Dice &Random() { return m_dice; }
	float Noise() { return m_dice.Unit() * 2.f - 1.f; }

	/// Mode propre d'un objet frappé : sinus amorti (`decay` : temps pour perdre 60 dB).
	void Mode(float at, float hz, float decay, float level) {
		const float k = 6.9f / std::max(decay, 0.001f), phase = m_dice.Unit() * 0.6f;
		Each(at, decay * 1.2f, [&](float t) { return level * std::sin(kTau * hz * t + phase) * std::exp(-t * k) * Smooth(t * 1500.f); });
	}
	/// Objet frappé : plusieurs modes, légèrement désaccordés à chaque prise.
	void Struck(float at, float pitch, float level, std::initializer_list<std::array<float, 3>> modes) {
		for (const auto &[hz, decay, gain] : modes)
			Mode(at, hz * pitch * m_dice.Range(0.985f, 1.015f), decay * m_dice.Range(0.85f, 1.15f), level * gain * m_dice.Range(0.7f, 1.f));
	}
	/// Bruit entre `low` et `high` Hz ; `envelope(t, u)` avec u = t / durée.
	template <typename Envelope> void Air(float at, float seconds, float low, float high, float level, Envelope &&envelope, float q = 0.7f) {
		audio::BiQuad hp, lp;
		hp.Design(audio::BiQuadKind::HighPass, kSoundRate, low, q);
		lp.Design(audio::BiQuadKind::LowPass, kSoundRate, high, q);
		Each(at, seconds, [&](float t) { return level * lp.Step(hp.Step(Noise())) * envelope(t, t / seconds); });
	}
	void Burst(float at, float seconds, float low, float high, float level) {
		const float k = 6.9f / seconds;
		Air(at, seconds, low, high, level, [k](float t, float) { return std::exp(-t * k) * Smooth(t * 2000.f); });
	}
	/// Pluie d'éclats : `make(t)` appelé `count` fois, de plus en plus rare.
	template <typename Make> void Shower(int count, float at, float spread, Make &&make) {
		for (int i = 0; i < count; ++i) {
			const float u = m_dice.Unit();
			make(at + spread * u * u);
		}
	}
	/// Corde vocale : impulsions à la hauteur `pitch(t)` Hz, rugueuses, filtrées par `formants`
	/// {fréquence, largeur q, gain}. `envelope(t, u)`.
	template <typename Pitch, typename Envelope>
	void Voice(float at, float seconds, Pitch &&pitch, float rough, float breath, std::initializer_list<std::array<float, 3>> formants, Envelope &&envelope, float level) {
		std::vector<std::pair<audio::BiQuad, float>> bands;
		for (const auto &[hz, q, gain] : formants) {
			audio::BiQuad f;
			f.Design(audio::BiQuadKind::BandPass, kSoundRate, hz * m_dice.Range(0.95f, 1.05f), q);
			bands.emplace_back(f, gain);
		}
		float phase = 0.f, jitter = 0.f, strength = 1.f;
		Each(at, seconds, [&](float t) {
			phase += pitch(t) * (1.f + jitter) / kSoundRate;
			if (phase >= 1.f) {
				phase -= 1.f;
				jitter = rough * 0.35f * Noise();
				strength = 1.f - rough * m_dice.Unit();
			}
			const float glottal = (phase < 0.6f ? std::sin(kPi * phase / 0.6f) : 0.f) * 2.f - 0.76f;
			const float source = glottal * strength + breath * Noise();
			float v = 0.12f * source;
			for (auto &[band, gain] : bands)
				v += gain * band.Step(source);
			return level * v * envelope(t, t / seconds);
		});
	}
	/// Ton qui glisse de `from` à `to` Hz.
	void Tone(float at, float seconds, float from, float to, float level, float attack = 0.005f, float harmonics = 0.f) {
		float phase = 0.f;
		Each(at, seconds, [&](float t) {
			const float u = t / seconds;
			phase += from * std::pow(to / from, u) / kSoundRate;
			const float w = std::sin(kTau * phase) + harmonics * std::sin(kTau * phase * 2.f) + harmonics * 0.5f * std::sin(kTau * phase * 3.f);
			return level * w * Smooth(t / attack) * Smooth((1.f - u) * 3.f);
		});
	}
	template <typename Fn> void Each(float at, float seconds, Fn &&fn) {
		const size_t first = size_t(std::max(at, 0.f) * kSoundRate), count = size_t(seconds * kSoundRate);
		for (size_t i = 0; i < count && first + i < m_out.size(); ++i)
			m_out[first + i] += fn(float(i) / kSoundRate);
	}
	void Drive(float k) {
		Normalize(1.f);
		for (float &v : m_out)
			v = std::tanh(k * v);
	}
	void Filter(audio::BiQuadKind kind, float hz, float q = 0.7071f, float gainDb = 0.f) {
		audio::BiQuad f;
		f.Design(kind, kSoundRate, hz, q, gainDb);
		f.Process(m_out);
	}
	void Normalize(float peak) {
		float top = 1e-6f;
		for (const float v : m_out)
			top = std::max(top, std::abs(v));
		for (float &v : m_out)
			v *= peak / top;
	}
	std::vector<float> Finish() {
		Normalize(0.9f);
		const size_t fade = std::min<size_t>(m_out.size() / 4, 480);
		for (size_t i = 0; i < fade; ++i)
			m_out[m_out.size() - 1 - i] *= float(i) / float(fade);
		return std::move(m_out);
	}
	/// Replie `overlap` secondes de fin sur le début (fondu à puissance constante).
	std::vector<float> FinishLoop(float overlap) {
		const size_t n = size_t(overlap * kSoundRate), keep = m_out.size() - n;
		for (size_t i = 0; i < n; ++i) {
			const float k = float(i) / float(n);
			m_out[i] = m_out[i] * std::sqrt(k) + m_out[keep + i] * std::sqrt(1.f - k);
		}
		m_out.resize(keep);
		Normalize(0.9f);
		return std::move(m_out);
	}

private:
	Dice m_dice;
	std::vector<float> m_out;
};

const auto kSwell = [](float, float u) { return std::sin(kPi * std::clamp(u, 0.f, 1.f)); };
const auto kFallAway = [](float t, float u) { return Smooth(t * 30.f) * Smooth((1.f - u) * 2.2f); };

// ── Pas d'un robot : talon, semelle, et un soupçon de servomoteur ────────────

std::vector<float> Step(FloorKind floor, uint64_t seed) {
	Tape t(floor == FloorKind::Water ? 0.42f : floor == FloorKind::Metal ? 0.4f : 0.24f, seed);
	const float pitch = t.Random().Range(0.92f, 1.08f), toe = t.Random().Range(0.05f, 0.075f);
	t.Tone(0.f, 0.13f, 950.f * pitch, 1240.f * pitch, 0.02f, 0.03f, 0.3f);
	switch (floor) {
	case FloorKind::Tile:
		t.Struck(0.f, pitch, 0.8f, {{92.f, 0.09f, 1.f}, {410.f, 0.05f, 0.35f}, {2250.f, 0.035f, 0.22f}});
		t.Burst(0.f, 0.035f, 900.f, 6500.f, 0.5f);
		t.Burst(toe, 0.05f, 1200.f, 7000.f, 0.28f);
		break;
	case FloorKind::Carpet:
		t.Struck(0.f, pitch, 0.7f, {{74.f, 0.1f, 1.f}, {130.f, 0.06f, 0.4f}});
		t.Burst(0.f, 0.08f, 120.f, 900.f, 0.35f);
		t.Air(toe, 0.1f, 500.f, 2200.f, 0.08f, kSwell);
		break;
	case FloorKind::Wood:
		t.Struck(0.f, pitch, 0.9f, {{96.f, 0.14f, 1.f}, {182.f, 0.11f, 0.7f}, {345.f, 0.07f, 0.45f}, {620.f, 0.05f, 0.2f}});
		t.Burst(0.f, 0.04f, 400.f, 3000.f, 0.25f);
		t.Struck(toe, pitch * 1.1f, 0.3f, {{182.f, 0.08f, 1.f}, {520.f, 0.05f, 0.5f}});
		break;
	case FloorKind::Metal:
		t.Struck(0.f, pitch, 0.8f, {{118.f, 0.22f, 1.f}, {287.f, 0.3f, 0.5f}, {713.f, 0.24f, 0.35f}, {1390.f, 0.16f, 0.2f}, {2310.f, 0.1f, 0.12f}});
		t.Burst(0.f, 0.03f, 1000.f, 7000.f, 0.3f);
		t.Struck(toe, pitch, 0.22f, {{713.f, 0.18f, 1.f}, {1880.f, 0.1f, 0.6f}});
		break;
	case FloorKind::Water:
		t.Struck(0.f, pitch, 0.4f, {{82.f, 0.09f, 1.f}});
		t.Air(0.f, 0.26f, 500.f, 5200.f, 0.7f, [](float s, float u) { return Smooth(s * 60.f) * std::pow(1.f - u, 2.f); });
		t.Shower(9, 0.05f, 0.3f, [&](float at) {
			const float hz = t.Random().Range(420.f, 1300.f);
			t.Tone(at, 0.035f, hz, hz * 1.6f, 0.14f);
		});
		break;
	default:
		t.Struck(0.f, pitch, 0.8f, {{84.f, 0.11f, 1.f}, {168.f, 0.06f, 0.4f}});
		t.Burst(0.f, 0.04f, 700.f, 4200.f, 0.4f);
		t.Shower(5, 0.02f, 0.09f, [&](float at) { t.Burst(at, 0.012f, 1500.f, 6000.f, 0.12f); }); // grains de béton
		break;
	}
	return t.Finish();
}

std::vector<float> Impact(SurfaceMaterial material, uint64_t seed) {
	Tape t(material == SurfaceMaterial::Metal ? 1.1f : material == SurfaceMaterial::Glass ? 0.6f : 0.4f, seed);
	const float pitch = t.Random().Range(0.9f, 1.1f);
	switch (material) {
	case SurfaceMaterial::Glass:
		t.Struck(0.f, pitch, 1.f, {{1730.f, 0.42f, 0.7f}, {2680.f, 0.36f, 0.5f}, {4170.f, 0.28f, 0.35f}, {6240.f, 0.18f, 0.2f}, {320.f, 0.05f, 0.5f}});
		t.Burst(0.f, 0.02f, 1500.f, 9000.f, 0.6f);
		break;
	case SurfaceMaterial::Metal:
		t.Struck(0.f, pitch, 1.f, {{143.f, 0.5f, 0.8f}, {292.f, 0.9f, 0.6f}, {747.f, 0.8f, 0.5f}, {1312.f, 0.6f, 0.35f}, {2140.f, 0.45f, 0.25f}, {3390.f, 0.3f, 0.15f}});
		t.Burst(0.f, 0.03f, 800.f, 8000.f, 0.6f);
		break;
	case SurfaceMaterial::Electronics:
		t.Struck(0.f, pitch, 1.f, {{210.f, 0.08f, 1.f}, {640.f, 0.07f, 0.5f}, {1450.f, 0.05f, 0.3f}});
		t.Burst(0.f, 0.05f, 600.f, 5000.f, 0.6f);
		t.Shower(6, 0.03f, 0.22f, [&](float at) { t.Struck(at, pitch, 0.18f, {{2100.f, 0.03f, 1.f}, {3300.f, 0.02f, 0.6f}}); }); // pièces qui ballottent
		break;
	case SurfaceMaterial::Wood:
		t.Struck(0.f, pitch, 1.f, {{128.f, 0.16f, 1.f}, {256.f, 0.12f, 0.7f}, {470.f, 0.08f, 0.45f}, {890.f, 0.05f, 0.2f}});
		t.Burst(0.f, 0.03f, 500.f, 3500.f, 0.35f);
		break;
	case SurfaceMaterial::Plastic: // canard creux : toc mat et bref
		t.Struck(0.f, pitch, 1.f, {{270.f, 0.055f, 1.f}, {590.f, 0.035f, 0.55f}, {1180.f, 0.022f, 0.25f}});
		t.Burst(0.f, 0.025f, 450.f, 2600.f, 0.35f);
		break;
	case SurfaceMaterial::Fabric: // étoffe posée : simple choc sourd
		t.Struck(0.f, pitch * 0.8f, 1.f, {{86.f, 0.09f, 1.f}, {164.f, 0.06f, 0.4f}});
		t.Burst(0.f, 0.06f, 90.f, 900.f, 0.35f);
		break;
	case SurfaceMaterial::Concrete: // pierre qui s'effrite
		t.Struck(0.f, pitch, 1.f, {{102.f, 0.11f, 1.f}, {285.f, 0.09f, 0.7f}, {690.f, 0.06f, 0.4f}});
		t.Burst(0.f, 0.045f, 400.f, 4200.f, 0.5f);
		t.Shower(7, 0.02f, 0.12f, [&](float at) { t.Burst(at, 0.012f, 900.f, 5000.f, 0.18f); });
		break;
	case SurfaceMaterial::Paper: // page posée : froissement sec et feutré
		t.Air(0.f, 0.11f, 700.f, 5200.f, 0.75f, [](float s, float u) { return Smooth(s * 80.f) * std::pow(1.f - u, 1.5f); });
		t.Burst(0.f, 0.025f, 400.f, 2400.f, 0.25f);
		break;
	default:
		t.Struck(0.f, pitch, 1.f, {{205.f, 0.07f, 0.9f}, {890.f, 0.16f, 0.6f}, {1420.f, 0.13f, 0.4f}, {2450.f, 0.09f, 0.25f}});
		t.Burst(0.f, 0.03f, 900.f, 7000.f, 0.5f);
		break;
	}
	return t.Finish();
}

std::vector<float> Break(SurfaceMaterial material, uint64_t seed) {
	Tape t(1.5f, seed);
	const auto shards = [&](int count, float lo, float hi, float decay, float level) {
		t.Shower(count, 0.02f, 1.1f, [&](float at) {
			const float hz = t.Random().Range(lo, hi), gain = level * t.Random().Range(0.2f, 1.f) * (1.2f - at * 0.7f);
			t.Struck(at, 1.f, gain, {{hz, decay, 1.f}, {hz * 1.58f, decay * 0.7f, 0.5f}});
		});
	};
	switch (material) {
	case SurfaceMaterial::Glass:
		t.Burst(0.f, 0.4f, 1800.f, 11000.f, 1.f);
		shards(46, 2100.f, 7800.f, 0.14f, 0.45f);
		break;
	case SurfaceMaterial::Metal:
		t.Struck(0.f, 1.f, 1.f, {{98.f, 0.9f, 1.f}, {233.f, 1.2f, 0.7f}, {611.f, 1.f, 0.5f}, {1520.f, 0.7f, 0.35f}});
		t.Burst(0.f, 0.2f, 300.f, 6000.f, 0.8f);
		shards(12, 500.f, 2600.f, 0.3f, 0.3f);
		break;
	case SurfaceMaterial::Electronics:
		t.Burst(0.f, 0.25f, 400.f, 7000.f, 1.f);
		shards(24, 900.f, 4200.f, 0.05f, 0.35f);
		t.Each(0.05f, 0.7f, [&](float s) { // court-circuit
			return 0.4f * std::tanh(6.f * std::sin(kTau * 100.f * s)) * (t.Noise() > 0.2f + s ? 1.f : 0.f) * std::exp(-s * 4.f);
		});
		break;
	case SurfaceMaterial::Wood:
		t.Struck(0.f, 1.f, 1.f, {{110.f, 0.2f, 1.f}, {260.f, 0.15f, 0.7f}, {540.f, 0.1f, 0.4f}});
		t.Shower(22, 0.f, 0.35f, [&](float at) { t.Burst(at, 0.03f, 500.f, 5000.f, 0.5f); });
		shards(8, 220.f, 900.f, 0.08f, 0.3f);
		break;
	case SurfaceMaterial::Plastic: // fêlure sèche, morceaux légers
		t.Burst(0.f, 0.16f, 900.f, 6500.f, 0.8f);
		t.Struck(0.f, 1.f, 0.8f, {{310.f, 0.08f, 1.f}, {820.f, 0.07f, 0.55f}});
		shards(16, 900.f, 3600.f, 0.045f, 0.3f);
		break;
	case SurfaceMaterial::Fabric: // déchirure
		t.Air(0.f, 0.55f, 700.f, 5000.f, 0.9f, [](float s, float u) { return Smooth(s * 40.f) * std::pow(1.f - u, 1.4f) * (0.6f + 0.4f * std::sin(kTau * 34.f * s)); });
		t.Struck(0.f, 1.f, 0.5f, {{140.f, 0.1f, 1.f}});
		break;
	case SurfaceMaterial::Concrete: // bloc qui s'écroule
		t.Struck(0.f, 1.f, 0.9f, {{68.f, 0.35f, 1.f}, {170.f, 0.2f, 0.7f}, {420.f, 0.1f, 0.3f}});
		t.Shower(34, 0.f, 0.8f, [&](float at) { t.Burst(at, 0.04f, 350.f, 4000.f, 0.45f * (1.2f - at * 0.8f)); });
		shards(12, 200.f, 1200.f, 0.07f, 0.3f);
		break;
	case SurfaceMaterial::Paper: // feuille déchirée : long crissement léger
		t.Air(0.f, 0.55f, 900.f, 6000.f, 0.9f, [](float s, float u) { return Smooth(s * 30.f) * std::pow(1.f - u, 1.2f) * (0.65f + 0.35f * std::sin(kTau * 41.f * s)); });
		t.Shower(10, 0.05f, 0.45f, [&](float at) { t.Burst(at, 0.012f, 1400.f, 6000.f, 0.16f); });
		break;
	default:
		t.Burst(0.f, 0.22f, 700.f, 8000.f, 1.f);
		t.Struck(0.f, 1.f, 0.8f, {{180.f, 0.1f, 1.f}, {760.f, 0.14f, 0.5f}});
		shards(34, 1100.f, 4300.f, 0.07f, 0.45f);
		break;
	}
	return t.Finish();
}

/// Objet glissé sur une surface : le timbre reste propre au matériau, la surface module le niveau.
std::vector<float> Slide(SurfaceMaterial material, uint64_t seed) {
	Tape t(material == SurfaceMaterial::Metal || material == SurfaceMaterial::Glass ? 0.9f : 0.62f, seed);
	const float speed = t.Random().Range(0.85f, 1.15f);
	const auto scrape = [&](float lo, float hi, float level, auto &&shape) {
		t.Air(0.f, t.Seconds() * 0.86f, lo, hi, level, shape);
	};
	const auto dragShape = [](float s, float u) { return Smooth(s * 24.f) * Smooth((1.f - u) * 4.f) * (0.72f + 0.28f * std::sin(kTau * 7.f * s)); };
	switch (material) {
	case SurfaceMaterial::Glass:
		scrape(1800.f, 10000.f, 0.65f, dragShape);
		t.Shower(14, 0.02f, 0.55f, [&](float at) { t.Tone(at, 0.04f, t.Random().Range(2200.f, 4200.f) * speed, 3000.f * speed, 0.14f, 0.002f, 0.2f); });
		break;
	case SurfaceMaterial::Ceramic:
		scrape(900.f, 6500.f, 0.7f, dragShape);
		t.Shower(12, 0.02f, 0.52f, [&](float at) { t.Burst(at, 0.014f, 1600.f, 7400.f, 0.28f); });
		t.Struck(0.f, 1.f, 0.35f, {{560.f * speed, 0.08f, 1.f}, {1420.f, 0.05f, 0.4f}});
		break;
	case SurfaceMaterial::Metal: // métal glissé : criard, résonant, très présent
		t.Struck(0.f, 1.f, 0.9f, {{214.f * speed, 0.42f, 0.8f}, {478.f * speed, 0.36f, 0.65f}, {1160.f, 0.32f, 0.55f}, {2290.f, 0.25f, 0.42f}, {3820.f, 0.18f, 0.3f}});
		scrape(700.f, 9000.f, 0.85f, dragShape);
		t.Shower(9, 0.04f, 0.55f, [&](float at) { t.Struck(at, speed, 0.2f, {{1850.f, 0.12f, 1.f}, {3100.f, 0.08f, 0.6f}}); });
		break;
	case SurfaceMaterial::Electronics:
		scrape(550.f, 4500.f, 0.45f, dragShape);
		t.Shower(18, 0.02f, 0.5f, [&](float at) { t.Struck(at, 1.f, 0.16f, {{2100.f, 0.025f, 1.f}, {3200.f, 0.02f, 0.5f}}); });
		break;
	case SurfaceMaterial::Wood:
		scrape(180.f, 2600.f, 0.75f, dragShape);
		t.Struck(0.f, 1.f, 0.55f, {{118.f, 0.14f, 1.f}, {246.f, 0.09f, 0.55f}, {520.f, 0.06f, 0.25f}});
		break;
	case SurfaceMaterial::Plastic:
		scrape(500.f, 3600.f, 0.5f, dragShape);
		t.Tone(0.04f, 0.24f, 620.f * speed, 760.f * speed, 0.22f, 0.015f, 0.25f);
		break;
	case SurfaceMaterial::Fabric:
		scrape(90.f, 1300.f, 0.55f, dragShape);
		break;
	case SurfaceMaterial::Concrete:
		scrape(320.f, 5000.f, 0.8f, dragShape);
		t.Shower(22, 0.02f, 0.55f, [&](float at) { t.Burst(at, 0.018f, 800.f, 5000.f, 0.24f); });
		break;
	case SurfaceMaterial::Paper: // feuille traînée : froissement continu
		scrape(900.f, 6200.f, 0.42f, [](float s, float u) { return Smooth(s * 20.f) * Smooth((1.f - u) * 4.f) * (0.55f + 0.45f * std::sin(kTau * 11.f * s)); });
		break;
	default: scrape(300.f, 4000.f, 0.6f, dragShape); break;
	}
	return t.Finish();
}

// ── Portes et gravats ────────────────────────────────────────────────────────

/// Gond grippé : le métal accroche et relâche, à un rythme qui varie avec la vitesse du vantail.
std::vector<float> Creak(bool steel, float seconds, uint64_t seed) {
	Tape t(seconds, seed);
	const float base = steel ? 52.f : 78.f, wander = t.Random().Range(0.7f, 1.3f), a = t.Random().Unit() * 6.f;
	const auto pitch = [=](float s) { return base * (1.f + 0.55f * std::sin(wander * 3.1f * s + a) + 0.25f * std::sin(wander * 8.7f * s)); };
	const auto swing = [&](float s, float u) { return Smooth(s * 6.f) * Smooth((1.f - u) * 3.f) * (0.45f + 0.55f * std::abs(std::sin(wander * 2.3f * s + a))); };
	if (steel)
		t.Voice(0.f, seconds, pitch, 0.8f, 0.1f, {{640.f, 14.f, 1.f}, {1480.f, 18.f, 0.8f}, {2370.f, 20.f, 0.5f}}, swing, 1.f);
	else
		t.Voice(0.f, seconds, pitch, 0.7f, 0.08f, {{820.f, 12.f, 1.f}, {1240.f, 16.f, 0.8f}, {2900.f, 14.f, 0.35f}}, swing, 1.f);
	t.Struck(0.f, 1.f, 0.35f, {{steel ? 1900.f : 1100.f, 0.05f, 1.f}, {310.f, 0.06f, 0.8f}}); // la clenche
	return t.Finish();
}

std::vector<float> Door(bool slam, uint64_t seed) {
	Tape t(slam ? 1.2f : 0.35f, seed);
	t.Struck(0.f, 1.f, 1.f, {{slam ? 58.f : 104.f, slam ? 0.5f : 0.12f, 1.f}, {142.f, slam ? 0.35f : 0.1f, 0.7f}, {388.f, 0.12f, 0.35f}});
	t.Burst(0.f, slam ? 0.12f : 0.04f, 250.f, slam ? 5000.f : 2600.f, slam ? 0.7f : 0.3f);
	t.Struck(slam ? 0.02f : 0.05f, 1.f, 0.3f, {{1750.f, 0.05f, 1.f}, {2900.f, 0.04f, 0.6f}});
	if (slam)
		t.Shower(9, 0.05f, 0.5f, [&](float at) { t.Struck(at, 1.f, 0.16f, {{t.Random().Range(500.f, 1500.f), 0.06f, 1.f}}); }); // l'huisserie tremble
	return t.Finish();
}

/// Porte ou tiroir de meuble, du loquet au battement.
std::vector<float> Cabinet(SoundId id, uint64_t seed) {
	const bool shut = id >= SoundId::CabinetShutWood;
	const SoundId like = shut ? SoundId(uint8_t(id) - uint8_t(SoundId::CabinetShutWood) + uint8_t(SoundId::CabinetOpenWood)) : id;
	Tape t(shut ? 0.55f : 0.8f, seed);
	const float p = t.Random().Range(0.93f, 1.07f);
	const auto roll = [](float s, float u) { return Smooth(s * 14.f) * Smooth((1.f - u) * 5.f) * (0.75f + 0.25f * std::sin(kTau * 19.f * s)); };
	switch (like) {
	case SoundId::CabinetOpenWood:
		if (shut) { // panneau creux qui bat, puis rebond
			t.Struck(0.f, p, 1.f, {{128.f, 0.1f, 1.f}, {262.f, 0.08f, 0.6f}, {610.f, 0.04f, 0.3f}});
			t.Burst(0.f, 0.03f, 300.f, 2600.f, 0.3f);
			t.Struck(0.09f, p * 1.05f, 0.22f, {{142.f, 0.06f, 1.f}, {540.f, 0.03f, 0.4f}});
			break;
		}
		t.Struck(0.f, p, 0.7f, {{420.f, 0.03f, 1.f}, {1150.f, 0.02f, 0.5f}}); // le loquet à bille
		t.Voice(0.06f, 0.6f, [=](float s) { return (96.f + 70.f * s) * p; }, 0.5f, 0.1f, {{760.f, 10.f, 1.f}, {1320.f, 14.f, 0.6f}}, [](float s, float u) { return Smooth(s * 8.f) * Smooth((1.f - u) * 3.f); }, 0.5f);
		break;
	case SoundId::CabinetOpenMetal:
		if (shut) { // tôle mince : claque et vibre
			t.Struck(0.f, p, 1.f, {{176.f, 0.22f, 1.f}, {412.f, 0.2f, 0.8f}, {905.f, 0.15f, 0.5f}, {1830.f, 0.09f, 0.25f}});
			t.Burst(0.f, 0.025f, 600.f, 6000.f, 0.4f);
			t.Struck(0.07f, p, 0.35f, {{1450.f, 0.04f, 1.f}, {2600.f, 0.03f, 0.5f}});
			break;
		}
		t.Struck(0.f, p, 0.9f, {{1320.f, 0.035f, 1.f}, {2480.f, 0.03f, 0.5f}, {330.f, 0.09f, 0.7f}}); // la poignée à crémone
		t.Voice(0.08f, 0.6f, [=](float s) { return (58.f + 46.f * s) * p; }, 0.6f, 0.1f, {{690.f, 14.f, 1.f}, {1560.f, 18.f, 0.6f}}, [](float s, float u) { return Smooth(s * 8.f) * Smooth((1.f - u) * 3.f); }, 0.55f);
		t.Struck(0.1f, p, 0.25f, {{205.f, 0.25f, 1.f}, {455.f, 0.18f, 0.6f}});
		break;
	case SoundId::CabinetOpenGlass:
		if (shut) {
			t.Struck(0.f, p, 1.f, {{820.f, 0.09f, 1.f}, {1960.f, 0.12f, 0.6f}, {3350.f, 0.07f, 0.3f}, {240.f, 0.05f, 0.6f}});
			break;
		}
		t.Struck(0.f, p, 0.6f, {{2100.f, 0.03f, 1.f}, {980.f, 0.05f, 0.7f}});
		t.Air(0.05f, 0.45f, 900.f, 4200.f, 0.16f, roll);
		t.Struck(0.45f, p, 0.3f, {{1240.f, 0.14f, 1.f}, {2870.f, 0.1f, 0.5f}});
		break;
	case SoundId::FridgeOpen:
		if (shut) { // joint et masse de la porte, bouteilles qui tintent
			t.Struck(0.f, p, 1.f, {{74.f, 0.12f, 1.f}, {150.f, 0.09f, 0.6f}});
			t.Burst(0.f, 0.05f, 150.f, 1400.f, 0.35f);
			t.Shower(5, 0.02f, 0.16f, [&](float at) { t.Struck(at, t.Random().Range(0.9f, 1.15f), 0.12f, {{2350.f, 0.08f, 1.f}, {3900.f, 0.05f, 0.4f}}); });
			break;
		}
		t.Air(0.f, 0.2f, 250.f, 2600.f, 0.8f, [](float s, float u) { return Smooth(s * 40.f) * (1.f - u) * (1.f - u); }); // l'aimant décolle
		t.Struck(0.02f, p, 0.7f, {{96.f, 0.1f, 1.f}, {210.f, 0.06f, 0.5f}});
		t.Shower(5, 0.12f, 0.45f, [&](float at) { t.Struck(at, t.Random().Range(0.9f, 1.15f), 0.14f, {{2350.f, 0.09f, 1.f}, {3900.f, 0.05f, 0.4f}}); });
		break;
	case SoundId::DrawerOpenWood:
		t.Air(0.f, shut ? 0.16f : 0.55f, 160.f, 1900.f, shut ? 0.35f : 0.8f, roll);
		t.Struck(shut ? 0.13f : 0.52f, p, shut ? 1.f : 0.5f, {{150.f, 0.08f, 1.f}, {330.f, 0.06f, 0.6f}, {720.f, 0.03f, 0.25f}});
		break;
	default: // tiroir d'acier sur ses galets
		t.Air(0.f, shut ? 0.18f : 0.58f, 500.f, 4600.f, shut ? 0.25f : 0.45f, roll);
		t.Shower(shut ? 6 : 16, 0.f, shut ? 0.14f : 0.52f, [&](float at) { t.Struck(at, t.Random().Range(0.9f, 1.1f), 0.16f, {{880.f, 0.03f, 1.f}, {1720.f, 0.025f, 0.5f}}); });
		t.Struck(shut ? 0.14f : 0.55f, p, shut ? 1.f : 0.55f, {{190.f, 0.2f, 1.f}, {438.f, 0.16f, 0.8f}, {1010.f, 0.1f, 0.4f}});
		break;
	}
	return t.Finish();
}

std::vector<float> Rubble(bool fall, uint64_t seed) {
	Tape t(fall ? 2.4f : 0.7f, seed);
	t.Shower(fall ? 60 : 9, 0.f, fall ? 1.7f : 0.35f, [&](float at) {
		const float size = t.Random().Unit(), level = (0.25f + 0.75f * size) * (fall ? 1.2f - at * 0.5f : 1.f);
		t.Struck(at, 1.f, 0.5f * level, {{70.f + 190.f * (1.f - size), 0.09f, 1.f}, {600.f + 900.f * (1.f - size), 0.03f, 0.4f}});
		t.Burst(at, 0.05f, 400.f, 4500.f, 0.45f * level);
	});
	t.Air(0.f, t.Seconds(), 200.f, 2600.f, fall ? 0.25f : 0.1f, [](float, float u) { return Smooth(u * 8.f) * (1.f - u); }); // poussière qui coule
	return t.Finish();
}

// ── Créatures ────────────────────────────────────────────────────────────────

/// Claquements de langue du Listener : il sonde le noir, comme une chauve-souris.
void Clicks(Tape &t, float at, int count, float gap, float shrink, float level) {
	for (int i = 0; i < count; ++i) {
		t.Struck(at, t.Random().Range(0.94f, 1.06f), level, {{1880.f, 0.018f, 1.f}, {3120.f, 0.012f, 0.7f}, {620.f, 0.02f, 0.5f}});
		at += gap;
		gap *= shrink;
	}
}

/// Battement d'ailes de la Moth.
void Flutter(Tape &t, float at, float seconds, float rate, float level) {
	const float wobble = t.Random().Range(0.8f, 1.2f);
	t.Air(at, seconds, 180.f, 2400.f, level, [=](float s, float u) {
		const float beat = std::abs(std::sin(kPi * rate * s + 0.8f * std::sin(wobble * 5.f * s)));
		return std::pow(beat, 3.f) * Smooth(u * 6.f) * Smooth((1.f - u) * 4.f);
	});
}

/// Pattes griffues du Crawler.
void Scratch(Tape &t, float at, int count, float spread, float level) {
	for (int i = 0; i < count; ++i) {
		const float when = at + spread * (float(i) + t.Random().Unit() * 0.7f) / float(count);
		t.Burst(when, 0.018f, 2200.f, 9000.f, level * t.Random().Range(0.4f, 1.f));
		t.Struck(when, t.Random().Range(0.8f, 1.2f), level * 0.4f, {{1350.f, 0.02f, 1.f}});
	}
}

std::vector<float> Growl(Species species, uint64_t seed) {
	Tape t(species == Species::Howler ? 2.6f : 1.9f, seed);
	const float p = t.Random().Range(0.9f, 1.1f);
	switch (species) {
	case Species::Listener:
		Clicks(t, 0.02f, t.Random().Int(9, 14), 0.13f, 0.88f, 0.9f);
		t.Voice(0.7f, 1.1f, [=](float s) { return 46.f * p - 8.f * s; }, 0.7f, 0.25f, {{310.f, 4.f, 1.f}, {980.f, 6.f, 0.4f}}, kSwell, 0.5f);
		break;
	case Species::Moth:
		Flutter(t, 0.f, 1.8f, 23.f * p, 1.f);
		t.Shower(12, 0.2f, 1.2f, [&](float at) { t.Tone(at, 0.045f, 3300.f * p, 2500.f * p, 0.22f, 0.004f, 0.4f); });
		break;
	case Species::Watcher:
		t.Voice(0.f, 1.8f, [=](float s) { return (38.f + 7.f * std::sin(2.2f * s)) * p; }, 0.85f, 0.18f, {{190.f, 3.f, 1.f}, {520.f, 5.f, 0.7f}, {1500.f, 6.f, 0.2f}}, kSwell, 1.f);
		t.Drive(2.2f);
		t.Filter(audio::BiQuadKind::LowPass, 900.f);
		break;
	case Species::Crawler:
		t.Air(0.f, 1.f, 2300.f, 7800.f, 0.7f, [](float s, float u) { return Smooth(s * 12.f) * Smooth((1.f - u) * 2.f) * (0.6f + 0.4f * std::sin(kTau * 31.f * s)); });
		Scratch(t, 0.8f, 11, 0.9f, 0.8f);
		break;
	case Species::Howler:
		t.Voice(0.f, 2.5f, [=](float s) { return (150.f + 46.f * std::sin(1.15f * s) + 5.f * std::sin(kTau * 5.2f * s)) * p; }, 0.25f, 0.2f, {{430.f, 6.f, 1.f}, {1050.f, 8.f, 0.6f}, {2500.f, 8.f, 0.2f}}, kSwell, 1.f);
		break;
	case Species::Serpent: // un long sifflement qui fait vibrer le sol
		t.Air(0.f, 1.85f, 320.f, 2200.f, 0.75f, [=](float s, float u) { return Smooth(s * 10.f) * Smooth((1.f - u) * 2.2f) * (0.55f + 0.45f * std::sin(kTau * 5.5f * s)); }, 1.8f);
		t.Voice(0.1f, 1.7f, [=](float s) { return (58.f + 18.f * std::sin(1.6f * s)) * p; }, 0.7f, 0.45f, {{210.f, 4.f, 1.f}, {640.f, 6.f, 0.6f}, {1700.f, 5.f, 0.25f}}, kSwell, 0.9f);
		t.Drive(1.5f);
		t.Filter(audio::BiQuadKind::LowPass, 1300.f);
		break;
	case Species::Shade: // un murmure sans mots
		t.Air(0.f, 1.8f, 700.f, 2600.f, 1.f, [=](float s, float u) { return std::sin(kPi * u) * (0.25f + 0.75f * std::pow(std::abs(std::sin(kTau * 2.7f * p * s + 1.3f * std::sin(9.f * s))), 2.f)); });
		t.Air(0.f, 1.8f, 3500.f, 7000.f, 0.35f, [=](float s, float u) { return std::sin(kPi * u) * std::pow(std::abs(std::sin(kTau * 1.9f * p * s)), 8.f); });
		break;
	case Species::Skeleton: // os qui s'entrechoquent
		t.Shower(16, 0.f, 0.75f, [&](float at) { t.Struck(at, t.Random().Range(0.8f, 1.35f), 0.62f, {{1180.f, 0.02f, 1.f}, {2260.f, 0.014f, 0.6f}, {420.f, 0.035f, 0.4f}}); });
		t.Struck(0.04f, 1.f, 0.8f, {{186.f, 0.09f, 1.f}, {440.f, 0.06f, 0.5f}});
		break;
	case Species::Doll: { // boîte à musique désaccordée et petit rire
		const float notes[] = {784.f, 988.f, 1175.f, 988.f, 1319.f, 1568.f, 1175.f};
		for (int i = 0; i < 7; ++i)
			t.Tone(0.04f + 0.21f * float(i), 0.3f, notes[i] * p, notes[i] * p, 0.34f, 0.004f, 0.25f);
		t.Voice(0.75f, 0.75f, [=](float s) { return (520.f + 160.f * std::sin(11.f * s)) * p; }, 0.25f, 0.3f, {{1500.f, 6.f, 1.f}, {2800.f, 7.f, 0.5f}}, kSwell, 0.35f);
		break;
	}
	case Species::Reaper: // glas lointain et murmure
		t.Struck(0.f, 0.72f, 1.f, {{72.f, 1.3f, 1.f}, {144.f, 1.f, 0.6f}, {293.f, 0.75f, 0.35f}, {510.f, 0.5f, 0.2f}});
		t.Voice(0.1f, 1.5f, [=](float s) { return (52.f + 8.f * std::sin(2.1f * s)) * p; }, 0.9f, 0.4f, {{220.f, 4.f, 1.f}, {640.f, 5.f, 0.4f}}, kSwell, 0.55f);
		break;
	case Species::FleshMass: // gargouillis de chair
		t.Air(0.f, 1.75f, 90.f, 950.f, 0.8f, [=](float s, float u) { return Smooth(s * 7.f) * Smooth((1.f - u) * 2.f) * (0.55f + 0.45f * std::sin(kTau * 2.4f * s + std::sin(6.f * s))); }, 1.4f);
		t.Voice(0.1f, 1.55f, [=](float s) { return (58.f + 16.f * std::sin(4.3f * s)) * p; }, 0.75f, 0.5f, {{260.f, 4.f, 1.f}, {760.f, 5.f, 0.6f}}, kSwell, 0.65f);
		t.Shower(8, 0.1f, 1.25f, [&](float at) { t.Tone(at, 0.065f, 280.f * t.Random().Range(0.7f, 1.45f), 520.f, 0.16f, 0.004f, 0.2f); });
		break;
	case Species::Banshee: // lamentation aiguë
		t.Voice(0.f, 2.05f, [=](float s) { return (340.f + 90.f * std::sin(2.4f * s) + 14.f * std::sin(kTau * 5.8f * s)) * p; }, 0.35f, 0.25f, {{780.f, 5.f, 1.f}, {1650.f, 6.f, 0.7f}, {2900.f, 7.f, 0.4f}}, kSwell, 1.f);
		t.Air(0.f, 2.f, 600.f, 3000.f, 0.35f, kSwell);
		break;
	case Species::Gargoyle: // pierre qui grince
		t.Air(0.f, 1.65f, 120.f, 850.f, 0.9f, [=](float s, float u) { return Smooth(s * 6.f) * Smooth((1.f - u) * 2.f) * (0.45f + 0.4f * std::abs(std::sin(kTau * 7.f * s))); }, 1.3f);
		t.Struck(0.15f, p, 0.8f, {{95.f, 0.35f, 1.f}, {260.f, 0.22f, 0.5f}, {740.f, 0.15f, 0.25f}});
		t.Shower(5, 0.2f, 0.9f, [&](float at) { t.Burst(at, 0.025f, 1800.f, 6000.f, 0.25f); });
		break;
	case Species::Ghoul: // cliquetis et souffle rauque
		Clicks(t, 0.05f, 10, 0.06f, 0.95f, 0.85f);
		t.Air(0.1f, 1.25f, 500.f, 3400.f, 0.65f, [=](float s, float u) { return Smooth(s * 10.f) * (1.f - u) * (0.5f + 0.5f * std::sin(kTau * 17.f * s)); }, 1.1f);
		t.Voice(0.3f, 1.f, [=](float s) { return (115.f + 30.f * std::sin(5.f * s)) * p; }, 0.8f, 0.5f, {{420.f, 6.f, 1.f}, {1100.f, 7.f, 0.5f}}, kSwell, 0.55f);
		break;
	case Species::Spectre: // souffle vide et murmures
		t.Air(0.f, 1.8f, 500.f, 3200.f, 0.8f, [=](float s, float u) { return std::sin(kPi * u) * (0.25f + 0.75f * std::pow(std::abs(std::sin(kTau * 2.3f * s + 1.7f * std::sin(7.f * s))), 2.f)); }, 1.1f);
		t.Air(0.1f, 1.6f, 2800.f, 7000.f, 0.3f, [=](float s, float u) { return std::sin(kPi * u) * std::pow(std::abs(std::sin(kTau * 1.4f * s)), 8.f); });
		break;
	case Species::AnimatedArmor: // plaques qui s'entrechoquent
		t.Shower(5, 0.f, 0.85f, [&](float at) { t.Struck(at, t.Random().Range(0.8f, 1.25f), 0.6f, {{180.f, 0.35f, 1.f}, {420.f, 0.28f, 0.5f}, {890.f, 0.2f, 0.35f}, {1620.f, 0.12f, 0.2f}}); });
		t.Voice(0.2f, 1.3f, [=](float) { return 74.f * p; }, 0.9f, 0.3f, {{240.f, 3.f, 1.f}, {560.f, 4.f, 0.5f}}, kSwell, 0.5f);
		break;
	case Species::Zombie: // gémissement sourd
		t.Voice(0.05f, 1.7f, [=](float s) { return (92.f + 14.f * std::sin(1.4f * s)) * p; }, 0.75f, 0.35f, {{340.f, 4.f, 1.f}, {830.f, 5.f, 0.6f}, {1500.f, 6.f, 0.25f}}, kSwell, 0.95f);
		t.Air(0.1f, 1.4f, 220.f, 1300.f, 0.3f, kSwell);
		break;
	case Species::FleshHead: // glapissement étouffé
		t.Voice(0.f, 0.95f, [=](float s) { return (135.f + 55.f * std::sin(7.f * s)) * p; }, 0.8f, 0.55f, {{480.f, 5.f, 1.f}, {1180.f, 6.f, 0.5f}}, kSwell, 0.85f);
		t.Air(0.f, 0.85f, 300.f, 2400.f, 0.45f, kSwell);
		break;
	default: break;
	}
	return t.Finish();
}

/// Elle vient de repérer quelqu'un.
std::vector<float> Alert(Species species, uint64_t seed) {
	Tape t(1.4f, seed);
	const float p = t.Random().Range(0.93f, 1.07f);
	switch (species) {
	case Species::Listener:
		Clicks(t, 0.f, 16, 0.05f, 0.93f, 1.f);
		t.Voice(0.3f, 1.f, [=](float s) { return (95.f + 210.f * Smooth(s * 3.f)) * p; }, 0.8f, 0.5f, {{900.f, 4.f, 1.f}, {2100.f, 5.f, 0.8f}}, kFallAway, 0.9f);
		t.Drive(1.6f);
		break;
	case Species::Moth:
		t.Voice(0.f, 0.9f, [=](float s) { return (1250.f + 500.f * std::sin(38.f * s)) * p; }, 0.3f, 0.2f, {{2600.f, 3.f, 1.f}, {4400.f, 4.f, 0.6f}}, kFallAway, 0.7f);
		Flutter(t, 0.1f, 1.2f, 34.f, 0.8f);
		break;
	case Species::Watcher:
		t.Voice(0.f, 1.3f, [=](float s) { return (62.f + 46.f * std::sin(kPi * std::min(s, 1.f))) * p; }, 0.9f, 0.35f, {{260.f, 3.f, 1.f}, {780.f, 4.f, 0.9f}, {2300.f, 5.f, 0.4f}}, kFallAway, 1.f);
		t.Drive(3.f);
		break;
	case Species::Crawler:
		t.Air(0.f, 0.7f, 1800.f, 9000.f, 1.f, [](float s, float u) { return Smooth(s * 40.f) * (1.f - u) * (0.5f + 0.5f * std::sin(kTau * 48.f * s)); });
		t.Voice(0.f, 0.5f, [=](float s) { return (640.f - 380.f * s) * p; }, 0.7f, 0.5f, {{1900.f, 4.f, 1.f}, {3300.f, 5.f, 0.6f}}, kFallAway, 0.7f);
		Scratch(t, 0.45f, 14, 0.7f, 0.6f);
		break;
	case Species::Howler:
		t.Voice(0.f, 1.3f, [=](float s) { return (210.f + 330.f * Smooth(s * 1.6f)) * p; }, 0.35f, 0.3f, {{560.f, 5.f, 1.f}, {1350.f, 6.f, 0.8f}, {2900.f, 7.f, 0.4f}}, kFallAway, 1.f);
		break;
	case Species::Serpent:
		t.Air(0.f, 1.25f, 450.f, 3600.f, 0.95f, [](float s, float u) { return Smooth(s * 25.f) * Smooth((1.f - u) * 3.f) * (0.5f + 0.5f * std::sin(kTau * 27.f * s)); }, 1.4f);
		t.Voice(0.f, 1.1f, [=](float s) { return (92.f + 28.f * std::sin(kTau * 3.1f * s)) * p; }, 0.8f, 0.6f, {{320.f, 4.f, 1.f}, {920.f, 5.f, 0.6f}}, kFallAway, 0.9f);
		break;
	case Species::Shade:
		t.Air(0.f, 1.2f, 500.f, 4500.f, 1.f, [](float, float u) { return std::pow(u, 2.f) * Smooth((1.f - u) * 9.f); }); // inspiration qui s'arrête net
		t.Voice(0.75f, 0.5f, [=](float) { return 88.f * p; }, 0.9f, 1.4f, {{700.f, 4.f, 1.f}, {1700.f, 4.f, 0.7f}}, kFallAway, 0.6f);
		break;
	case Species::Skeleton:
		t.Shower(22, 0.f, 0.8f, [&](float at) { t.Struck(at, t.Random().Range(0.9f, 1.5f), 0.6f, {{1400.f, 0.012f, 1.f}, {2600.f, 0.01f, 0.6f}, {520.f, 0.03f, 0.4f}}); });
		t.Tone(0.f, 0.25f, 880.f * p, 420.f * p, 0.25f, 0.005f, 0.3f);
		break;
	case Species::Doll:
		t.Tone(0.f, 0.42f, 1568.f * p, 1568.f * p, 0.5f, 0.003f, 0.3f);
		t.Tone(0.12f, 0.5f, 2093.f * p, 1975.f * p, 0.4f, 0.003f, 0.2f);
		t.Voice(0.2f, 0.8f, [=](float s) { return (680.f + 220.f * std::sin(14.f * s)) * p; }, 0.2f, 0.25f, {{1800.f, 6.f, 1.f}, {3200.f, 7.f, 0.5f}}, kFallAway, 0.35f);
		break;
	case Species::Reaper:
		t.Struck(0.f, 0.6f, 1.f, {{58.f, 1.5f, 1.f}, {116.f, 1.1f, 0.7f}, {233.f, 0.8f, 0.4f}});
		t.Air(0.05f, 1.2f, 140.f, 1200.f, 0.7f, [](float, float u) { return Smooth(u * 5.f) * std::pow(1.f - u, 1.5f); }, 1.2f);
		break;
	case Species::FleshMass:
		t.Air(0.f, 1.25f, 100.f, 1500.f, 1.f, [=](float s, float u) { return Smooth(s * 12.f) * Smooth((1.f - u) * 2.f) * (0.5f + 0.5f * std::sin(kTau * 11.f * s)); }, 1.2f);
		t.Voice(0.f, 1.1f, [=](float s) { return (92.f + 48.f * std::sin(8.f * s)) * p; }, 0.8f, 0.55f, {{310.f, 4.f, 1.f}, {900.f, 5.f, 0.6f}}, kFallAway, 0.75f);
		t.Shower(9, 0.05f, 0.9f, [&](float at) { t.Tone(at, 0.07f, 340.f * t.Random().Range(0.7f, 1.5f), 640.f, 0.2f, 0.003f, 0.25f); });
		break;
	case Species::Banshee:
		t.Voice(0.f, 1.35f, [=](float s) { return (520.f + 520.f * Smooth(s * 1.8f) + 24.f * std::sin(kTau * 8.f * s)) * p; }, 0.3f, 0.25f, {{1150.f, 5.f, 1.f}, {2400.f, 6.f, 0.8f}, {3800.f, 7.f, 0.4f}}, kFallAway, 1.f);
		t.Drive(1.5f);
		break;
	case Species::Gargoyle:
		t.Struck(0.f, 0.68f, 1.f, {{74.f, 0.6f, 1.f}, {190.f, 0.35f, 0.6f}, {560.f, 0.2f, 0.35f}});
		t.Air(0.f, 1.2f, 150.f, 1900.f, 0.85f, [](float s, float u) { return Smooth(s * 8.f) * Smooth((1.f - u) * 2.f) * (0.5f + 0.5f * std::sin(kTau * 19.f * s)); }, 1.2f);
		t.Shower(7, 0.05f, 0.8f, [&](float at) { t.Burst(at, 0.025f, 1600.f, 6500.f, 0.3f); });
		break;
	case Species::Ghoul:
		t.Air(0.f, 0.8f, 800.f, 6500.f, 1.f, [](float s, float u) { return Smooth(s * 50.f) * (1.f - u) * (0.5f + 0.5f * std::sin(kTau * 42.f * s)); });
		t.Voice(0.f, 0.75f, [=](float s) { return (230.f - 120.f * s) * p; }, 0.85f, 0.45f, {{640.f, 5.f, 1.f}, {1600.f, 6.f, 0.6f}}, kFallAway, 0.8f);
		Clicks(t, 0.3f, 9, 0.045f, 0.95f, 0.6f);
		break;
	case Species::Spectre:
		t.Air(0.f, 1.3f, 600.f, 5200.f, 1.f, [=](float s, float u) { return std::sin(kPi * std::min(1.f, u * 1.3f)) * std::pow(std::abs(std::sin(kTau * 3.4f * s + 1.2f * std::sin(11.f * s))), 2.f) * (1.f - u * 0.4f); }, 1.2f);
		t.Voice(0.2f, 0.9f, [=](float s) { return (430.f - 140.f * s) * p; }, 0.5f, 0.5f, {{920.f, 6.f, 1.f}, {2100.f, 7.f, 0.6f}}, kFallAway, 0.4f);
		break;
	case Species::AnimatedArmor:
		t.Struck(0.f, 0.85f, 1.f, {{140.f, 0.5f, 1.f}, {318.f, 0.42f, 0.7f}, {760.f, 0.3f, 0.5f}, {1480.f, 0.2f, 0.3f}});
		t.Struck(0.22f, 1.05f, 0.75f, {{210.f, 0.4f, 1.f}, {520.f, 0.3f, 0.6f}, {1120.f, 0.2f, 0.3f}});
		t.Air(0.05f, 0.9f, 300.f, 2600.f, 0.35f, kFallAway);
		break;
	case Species::Zombie:
		t.Voice(0.f, 1.25f, [=](float s) { return (110.f + 45.f * Smooth(s * 2.f)) * p; }, 0.85f, 0.4f, {{390.f, 4.f, 1.f}, {930.f, 5.f, 0.65f}}, kFallAway, 0.95f);
		t.Air(0.05f, 1.1f, 260.f, 1800.f, 0.45f, kFallAway);
		break;
	case Species::FleshHead:
		t.Voice(0.f, 0.85f, [=](float s) { return (240.f + 120.f * std::sin(12.f * s)) * p; }, 0.8f, 0.55f, {{610.f, 5.f, 1.f}, {1550.f, 6.f, 0.6f}}, kFallAway, 0.9f);
		t.Air(0.f, 0.8f, 350.f, 3600.f, 0.6f, kFallAway);
		break;
	default: break;
	}
	return t.Finish();
}

std::vector<float> Pace(Species species, uint64_t seed) {
	Tape t(0.42f, seed);
	const float p = t.Random().Range(0.9f, 1.1f);
	switch (species) {
	case Species::Listener: // pied nu, plâtre qui frotte
		t.Struck(0.f, p, 0.9f, {{92.f, 0.1f, 1.f}, {240.f, 0.05f, 0.4f}});
		t.Air(0.05f, 0.24f, 900.f, 3600.f, 0.22f, kSwell);
		break;
	case Species::Moth: Flutter(t, 0.f, 0.4f, 21.f, 1.f); break;
	case Species::Watcher: // un poids énorme, puis le sol qui répond
		t.Struck(0.f, p, 1.f, {{41.f, 0.34f, 1.f}, {78.f, 0.2f, 0.7f}, {165.f, 0.1f, 0.3f}});
		t.Burst(0.f, 0.08f, 150.f, 1300.f, 0.3f);
		t.Struck(0.09f, p, 0.12f, {{1240.f, 0.12f, 1.f}});
		break;
	case Species::Crawler: Scratch(t, 0.f, 5, 0.2f, 1.f); break;
	case Species::Howler:
		t.Struck(0.f, p, 0.8f, {{70.f, 0.14f, 1.f}, {205.f, 0.05f, 0.3f}});
		t.Burst(0.04f, 0.06f, 1500.f, 5000.f, 0.16f); // ongles
		break;
	case Species::Serpent:
		t.Struck(0.f, p * 0.7f, 1.f, {{38.f, 0.32f, 1.f}, {72.f, 0.18f, 0.7f}, {190.f, 0.08f, 0.35f}});
		t.Air(0.02f, 0.36f, 500.f, 3200.f, 0.55f, [](float s, float u) { return Smooth(s * 14.f) * (1.f - u) * (0.5f + 0.5f * std::sin(kTau * 23.f * s)); }, 1.2f);
		break;
	case Species::Shade: t.Air(0.f, 0.4f, 300.f, 1700.f, 1.f, kSwell); break; // étoffe traînée
	case Species::Skeleton: // os secs qui cliquettent
		t.Struck(0.f, p * 1.2f, 0.8f, {{1240.f, 0.025f, 1.f}, {2320.f, 0.018f, 0.6f}, {360.f, 0.04f, 0.45f}});
		t.Shower(3, 0.03f, 0.1f, [&](float at) { t.Struck(at, p, 0.5f, {{1680.f, 0.014f, 1.f}, {420.f, 0.03f, 0.5f}}); });
		break;
	case Species::Doll: // petits talons de porcelaine
		t.Struck(0.f, p * 1.5f, 0.75f, {{1650.f, 0.02f, 1.f}, {2860.f, 0.014f, 0.6f}, {620.f, 0.035f, 0.3f}});
		t.Tone(0.f, 0.08f, 1480.f * p, 1720.f * p, 0.14f, 0.004f, 0.2f);
		break;
	case Species::Reaper: // froissement lourd et cloche sourde
		t.Air(0.f, 0.4f, 150.f, 1500.f, 0.75f, kSwell);
		t.Struck(0.f, p * 0.55f, 0.7f, {{48.f, 0.26f, 1.f}, {92.f, 0.16f, 0.6f}});
		break;
	case Species::FleshMass: // pas mou et humide
		t.Struck(0.f, p * 0.6f, 0.9f, {{58.f, 0.22f, 1.f}, {118.f, 0.14f, 0.7f}, {290.f, 0.08f, 0.35f}});
		t.Air(0.02f, 0.3f, 240.f, 1900.f, 0.55f, [](float s, float u) { return Smooth(s * 20.f) * (1.f - u) * (0.5f + 0.5f * std::sin(kTau * 28.f * s)); }, 1.4f);
		break;
	case Species::Banshee: // glissement d'étoffe portée par le vent
		t.Air(0.f, 0.4f, 350.f, 2600.f, 0.9f, [](float s, float u) { return Smooth(s * 8.f) * (1.f - u) * (0.6f + 0.4f * std::sin(kTau * 9.f * s)); }, 1.0f);
		break;
	case Species::Gargoyle: // pas de pierre lourd
		t.Struck(0.f, p * 0.8f, 1.f, {{62.f, 0.2f, 1.f}, {158.f, 0.1f, 0.6f}, {460.f, 0.06f, 0.35f}});
		t.Burst(0.f, 0.07f, 400.f, 3000.f, 0.3f);
		break;
	case Species::Ghoul: // course griffue
		Scratch(t, 0.f, 7, 0.22f, 1.f);
		t.Air(0.f, 0.3f, 900.f, 4000.f, 0.3f, kSwell);
		break;
	case Species::Spectre: // souffle presque silencieux
		t.Air(0.f, 0.42f, 500.f, 2400.f, 0.8f, [](float s, float u) { return kSwell(0.f, u) * (0.5f + 0.5f * std::sin(kTau * 4.f * s)); }, 1.2f);
		break;
	case Species::AnimatedArmor: // cliquetis métallique
		t.Struck(0.f, p, 1.f, {{128.f, 0.22f, 1.f}, {312.f, 0.18f, 0.65f}, {760.f, 0.13f, 0.45f}, {1520.f, 0.08f, 0.25f}});
		t.Burst(0.f, 0.025f, 1200.f, 7000.f, 0.3f);
		t.Struck(0.07f, p * 1.15f, 0.3f, {{640.f, 0.1f, 1.f}, {1640.f, 0.07f, 0.5f}});
		break;
	case Species::Zombie: // pas traînant
		t.Struck(0.f, p * 0.85f, 0.9f, {{68.f, 0.16f, 1.f}, {150.f, 0.08f, 0.5f}});
		t.Air(0.05f, 0.28f, 300.f, 2200.f, 0.35f, [](float s, float u) { return Smooth(s * 18.f) * (1.f - u); });
		break;
	case Species::FleshHead: // bond visqueux
		t.Struck(0.f, p * 1.2f, 0.8f, {{110.f, 0.08f, 1.f}, {280.f, 0.06f, 0.5f}});
		t.Air(0.f, 0.22f, 450.f, 3200.f, 0.55f, [](float s, float u) { return Smooth(s * 25.f) * (1.f - u); }, 1.5f);
		break;
	default: t.Air(0.f, 0.4f, 300.f, 1700.f, 1.f, kSwell); break;
	}
	return t.Finish();
}

/// Présence continue, entendue seulement de près.
std::vector<float> Breath(Species species, uint64_t seed) {
	constexpr float kOverlap = 0.5f;
	Tape t(5.f + kOverlap, seed);
	const auto lungs = [](float every, float phase) {
		return [=](float s, float) {
			const float u = std::fmod(s / every + phase, 1.f);
			return u < 0.4f ? std::sin(kPi * u / 0.4f) : u < 0.5f ? 0.f : 0.75f * std::sin(kPi * (u - 0.5f) / 0.5f);
		};
	};
	const float seconds = t.Seconds();
	switch (species) {
	case Species::Listener:
		t.Air(0.f, seconds, 500.f, 1900.f, 0.35f, lungs(2.5f, 0.f));
		for (float at = 0.3f; at < 4.6f; at += t.Random().Range(0.5f, 1.3f))
			Clicks(t, at, t.Random().Int(1, 3), 0.09f, 1.f, 0.8f);
		break;
	case Species::Moth: Flutter(t, 0.f, seconds, 17.f, 1.f); break;
	case Species::Watcher:
		t.Air(0.f, seconds, 120.f, 760.f, 1.f, lungs(2.5f, 0.f));
		t.Voice(0.f, seconds, [](float s) { return 33.f + 3.f * std::sin(kTau * 0.4f * s); }, 0.9f, 0.1f, {{170.f, 3.f, 1.f}}, lungs(2.5f, 0.5f), 0.45f);
		break;
	case Species::Crawler:
		t.Air(0.f, seconds, 2600.f, 6500.f, 0.3f, lungs(0.625f, 0.f));
		for (float at = 0.1f; at < 4.8f; at += t.Random().Range(0.25f, 0.8f))
			Scratch(t, at, 3, 0.12f, 0.7f);
		break;
	case Species::Howler:
		t.Air(0.f, seconds, 400.f, 1500.f, 0.6f, lungs(1.667f, 0.f));
		t.Voice(0.f, seconds, [](float s) { return 205.f + 22.f * std::sin(kTau * 0.6f * s); }, 0.3f, 0.3f, {{520.f, 7.f, 1.f}, {1180.f, 8.f, 0.5f}}, lungs(1.667f, 0.5f), 0.4f);
		break;
	case Species::Serpent:
		t.Air(0.f, seconds, 650.f, 3800.f, 0.85f, [](float s, float) { return 0.45f + 0.35f * std::sin(kTau * 0.42f * s) * std::sin(kTau * 0.17f * s); }, 1.7f);
		t.Voice(0.f, seconds, [](float s) { return 52.f + 7.f * std::sin(kTau * 0.35f * s); }, 0.85f, 0.25f, {{190.f, 4.f, 1.f}}, lungs(3.2f, 0.f), 0.35f);
		break;
	case Species::Shade:
		t.Air(0.f, seconds, 380.f, 1300.f, 1.f, lungs(5.f / 3.f, 0.f), 1.4f);
		t.Air(0.f, seconds, 2200.f, 5200.f, 0.22f, lungs(5.f / 3.f, 0.08f));
		break;
	case Species::Skeleton:
		t.Air(0.f, seconds, 900.f, 3800.f, 0.45f, lungs(2.f, 0.f), 1.f);
		for (float at = 0.2f; at < 4.6f; at += t.Random().Range(0.4f, 1.1f))
			t.Struck(at, t.Random().Range(0.9f, 1.4f), 0.35f, {{1280.f, 0.02f, 1.f}, {2460.f, 0.014f, 0.5f}});
		break;
	case Species::Doll:
		t.Air(0.f, seconds, 500.f, 2600.f, 0.35f, lungs(3.2f, 0.f));
		for (float at = 0.3f; at < 4.3f; at += 1.45f)
			t.Tone(at, 0.3f, 1175.f + 120.f * std::sin(at * 5.f), 1175.f, 0.2f, 0.004f, 0.25f);
		break;
	case Species::Reaper:
		t.Air(0.f, seconds, 120.f, 900.f, 0.9f, [](float s, float) { return 0.4f + 0.3f * std::sin(kTau * 0.2f * s); }, 1.5f);
		t.Voice(0.f, seconds, [](float s) { return 44.f + 4.f * std::sin(kTau * 0.3f * s); }, 0.9f, 0.3f, {{180.f, 3.f, 1.f}}, lungs(5.f, 0.f), 0.35f);
		break;
	case Species::FleshMass:
		t.Air(0.f, seconds, 100.f, 1100.f, 1.f, [](float s, float) { return 0.45f + 0.3f * std::sin(kTau * 0.4f * s) * std::sin(kTau * 0.17f * s); }, 1.5f);
		for (float at = 0.1f; at < 4.5f; at += t.Random().Range(0.3f, 0.8f))
			t.Tone(at, 0.07f, 300.f * t.Random().Range(0.7f, 1.3f), 520.f, 0.2f, 0.004f, 0.2f);
		break;
	case Species::Banshee:
		t.Air(0.f, seconds, 700.f, 3200.f, 0.8f, [](float s, float) { return 0.45f + 0.3f * std::sin(kTau * 0.18f * s); }, 1.3f);
		t.Voice(0.f, seconds, [](float s) { return 310.f + 28.f * std::sin(kTau * 0.5f * s); }, 0.4f, 0.25f, {{820.f, 5.f, 1.f}, {1750.f, 6.f, 0.6f}}, lungs(2.5f, 0.f), 0.22f);
		break;
	case Species::Gargoyle:
		t.Air(0.f, seconds, 100.f, 700.f, 0.9f, [](float s, float) { return 0.45f + 0.35f * std::abs(std::sin(kTau * 0.25f * s)); }, 1.4f);
		t.Struck(0.f, 1.f, 0.4f, {{84.f, 0.5f, 1.f}, {210.f, 0.3f, 0.5f}});
		break;
	case Species::Ghoul:
		t.Air(0.f, seconds, 400.f, 3200.f, 1.f, lungs(0.833f, 0.f), 1.f);
		for (float at = 0.1f; at < 4.6f; at += t.Random().Range(0.2f, 0.6f))
			Clicks(t, at, 2, 0.045f, 1.f, 0.45f);
		break;
	case Species::Spectre:
		t.Air(0.f, seconds, 500.f, 2800.f, 0.9f, [](float s, float) { return 0.35f + 0.3f * std::pow(std::abs(std::sin(kTau * 0.21f * s)), 2.f); }, 1.2f);
		t.Air(0.f, seconds, 2600.f, 6200.f, 0.25f, [](float s, float) { return 0.2f + 0.2f * std::sin(kTau * 0.45f * s); });
		break;
	case Species::AnimatedArmor:
		t.Air(0.f, seconds, 110.f, 900.f, 0.7f, lungs(5.f, 0.f), 1.3f);
		t.Voice(0.f, seconds, [](float s) { return 68.f + 4.f * std::sin(kTau * 0.25f * s); }, 0.9f, 0.25f, {{250.f, 3.f, 1.f}, {560.f, 4.f, 0.4f}}, lungs(5.f, 0.5f), 0.32f);
		break;
	case Species::Zombie:
		t.Air(0.f, seconds, 240.f, 1500.f, 1.f, lungs(1.667f, 0.f), 1.2f);
		t.Voice(0.f, seconds, [](float s) { return 98.f + 10.f * std::sin(kTau * 0.4f * s); }, 0.8f, 0.35f, {{360.f, 4.f, 1.f}, {850.f, 5.f, 0.5f}}, lungs(1.667f, 0.5f), 0.4f);
		break;
	case Species::FleshHead:
		t.Air(0.f, seconds, 280.f, 2200.f, 0.9f, lungs(0.833f, 0.f), 1.3f);
		t.Air(0.f, seconds, 120.f, 900.f, 0.5f, [](float s, float) { return 0.4f + 0.25f * std::sin(kTau * 0.6f * s); }, 1.4f);
		break;
	default: break;
	}
	return t.FinishLoop(kOverlap);
}

/// Hurlement du Howler : il traverse l'étage.
std::vector<float> Scream(uint64_t seed) {
	Tape t(2.8f, seed);
	const float p = t.Random().Range(0.94f, 1.06f);
	const auto rise = [=](float s) { return (300.f + 480.f * Smooth(s * 1.8f) - 260.f * Smooth((s - 1.5f) * 0.9f) + 16.f * std::sin(kTau * 6.4f * s)) * p; };
	const auto shape = [](float s, float u) { return Smooth(s * 9.f) * Smooth((1.f - u) * 2.f); };
	t.Voice(0.f, 2.7f, rise, 0.45f, 0.35f, {{780.f, 4.f, 1.f}, {1650.f, 5.f, 0.9f}, {3100.f, 6.f, 0.6f}}, shape, 1.f);
	t.Voice(0.02f, 2.6f, [&](float s) { return rise(s) * 0.503f; }, 0.7f, 0.2f, {{420.f, 4.f, 1.f}, {1100.f, 5.f, 0.5f}}, shape, 0.5f);
	t.Drive(1.8f);
	return t.Finish();
}

std::vector<float> Make(SoundId id, size_t take) {
	const uint64_t seed = 0x5eed0000ull + uint64_t(id) * 977u + take * 131u;
	const auto from = [&](SoundId first) { return int(id) - int(first); };
	if (id <= SoundId::StepWater)
		return Step(FloorKind(from(SoundId::StepHard)), seed);
	for (size_t i = 0; i < size_t(SurfaceMaterial::Count); ++i) {
		const SurfaceMaterial m = SurfaceMaterial(i);
		if (id == ImpactSound(m))
			return Impact(m, seed);
		if (id == BreakSound(m))
			return Break(m, seed);
		if (id == SlideSound(m))
			return Slide(m, seed);
	}
	if (id >= SoundId::CabinetOpenWood && id <= SoundId::DrawerShutMetal)
		return Cabinet(id, seed);
	if (id >= SoundId::GrowlListener && id <= SoundId::GrowlFleshHead)
		return Growl(Species(from(SoundId::GrowlListener)), seed);
	if (id >= SoundId::AlertListener && id <= SoundId::AlertFleshHead)
		return Alert(Species(from(SoundId::AlertListener)), seed);
	if (id >= SoundId::PaceListener && id <= SoundId::PaceFleshHead)
		return Pace(Species(from(SoundId::PaceListener)), seed);
	if (id >= SoundId::BreathListener && id <= SoundId::BreathFleshHead)
		return Breath(Species(from(SoundId::BreathListener)), seed);
	const auto tape = [&](float seconds, auto &&play) {
		Tape t(seconds, seed);
		play(t);
		return t.Finish();
	};
	switch (id) {
	case SoundId::Crack:
		return tape(0.35f, [](Tape &t) {
			t.Shower(7, 0.f, 0.12f, [&](float at) { t.Burst(at, 0.014f, 1600.f, 9000.f, 0.8f); });
			t.Struck(0.f, 1.f, 0.4f, {{3150.f, 0.05f, 1.f}, {1240.f, 0.05f, 0.6f}});
		});
	case SoundId::DoorCreakWood: return Creak(false, 1.5f, seed);
	case SoundId::DoorCreakSteel: return Creak(true, 1.8f, seed);
	case SoundId::DoorClose: return Door(false, seed);
	case SoundId::DoorSlam: return Door(true, seed);
	case SoundId::RubbleHit: return Rubble(false, seed);
	case SoundId::RubbleFall: return Rubble(true, seed);
	case SoundId::Scream: return Scream(seed);
	case SoundId::Swing: return tape(0.45f, [](Tape &t) { t.Air(0.f, 0.4f, 260.f, 1900.f, 1.f, [](float, float u) { return std::pow(std::sin(kPi * u), 3.f); }); });
	case SoundId::Hit:
		return tape(0.7f, [](Tape &t) { // tôle enfoncée
			t.Struck(0.f, 1.f, 1.f, {{66.f, 0.2f, 1.f}, {173.f, 0.3f, 0.7f}, {540.f, 0.35f, 0.4f}, {1210.f, 0.25f, 0.25f}});
			t.Burst(0.f, 0.09f, 300.f, 6000.f, 0.8f);
			t.Shower(8, 0.05f, 0.4f, [&](float at) { t.Burst(at, 0.01f, 3000.f, 10000.f, 0.25f); });
		});
	case SoundId::LampClick:
		return tape(0.08f, [](Tape &t) {
			t.Struck(0.f, 1.f, 0.7f, {{2600.f, 0.012f, 1.f}, {1500.f, 0.015f, 0.6f}});
			t.Struck(0.03f, 1.f, 0.4f, {{3100.f, 0.01f, 1.f}});
		});
	case SoundId::Grab:
		return tape(0.28f, [](Tape &t) {
			t.Tone(0.f, 0.2f, 330.f, 610.f, 0.3f, 0.03f, 0.5f);
			t.Struck(0.18f, 1.f, 0.6f, {{420.f, 0.04f, 1.f}, {1300.f, 0.02f, 0.5f}});
		});
	case SoundId::Drop:
		return tape(0.25f, [](Tape &t) {
			t.Tone(0.f, 0.16f, 560.f, 300.f, 0.25f, 0.02f, 0.5f);
			t.Struck(0.02f, 1.f, 0.6f, {{180.f, 0.07f, 1.f}});
		});
	case SoundId::Extract:
		return tape(1.f, [](Tape &t) {
			t.Tone(0.f, 0.16f, 587.f, 587.f, 0.5f, 0.01f, 0.2f);
			t.Tone(0.15f, 0.7f, 880.f, 880.f, 0.6f, 0.01f, 0.2f);
		});
	case SoundId::Alarm: // klaxon du camion
		return tape(1.8f, [](Tape &t) {
			for (int k = 0; k < 2; ++k)
				t.Voice(0.85f * float(k), 0.7f, [](float) { return 233.f; }, 0.1f, 0.05f, {{700.f, 3.f, 1.f}, {1400.f, 4.f, 0.7f}}, [](float s, float u) { return Smooth(s * 40.f) * Smooth((1.f - u) * 12.f); }, 1.f);
			t.Drive(2.f);
		});
	case SoundId::Downed:
		return tape(1.4f, [](Tape &t) {
			t.Tone(0.f, 1.2f, 420.f, 38.f, 0.8f, 0.01f, 0.6f);
			t.Struck(0.25f, 1.f, 1.f, {{62.f, 0.3f, 1.f}, {330.f, 0.3f, 0.4f}});
		});
	case SoundId::Revived:
		return tape(1.f, [](Tape &t) {
			t.Tone(0.f, 0.7f, 60.f, 520.f, 0.6f, 0.05f, 0.5f);
			t.Tone(0.68f, 0.25f, 1040.f, 1040.f, 0.4f);
		});
	case SoundId::RadioOn:
	case SoundId::RadioOff:
		return tape(0.12f, [&](Tape &t) {
			t.Burst(0.f, 0.09f, 900.f, 4200.f, 0.6f);
			t.Tone(0.f, 0.05f, id == SoundId::RadioOn ? 1150.f : 860.f, id == SoundId::RadioOn ? 1400.f : 700.f, 0.4f);
		});
	case SoundId::UiMove: return tape(0.05f, [](Tape &t) { t.Struck(0.f, 1.f, 1.f, {{1250.f, 0.025f, 1.f}, {2600.f, 0.012f, 0.3f}}); });
	case SoundId::UiConfirm:
		return tape(0.3f, [](Tape &t) {
			t.Tone(0.f, 0.08f, 520.f, 520.f, 0.6f);
			t.Tone(0.07f, 0.2f, 780.f, 780.f, 0.6f);
		});
	case SoundId::UiDeny:
		return tape(0.28f, [](Tape &t) {
			t.Tone(0.f, 0.11f, 196.f, 190.f, 0.7f, 0.005f, 0.6f);
			t.Tone(0.13f, 0.13f, 165.f, 160.f, 0.7f, 0.005f, 0.6f);
		});
	case SoundId::PhoneTone:
		return tape(0.55f, [](Tape &t) {
			t.Tone(0.f, 0.5f, 440.f, 440.f, 0.7f, 0.012f, 0.35f);
			t.Tone(0.f, 0.5f, 480.f, 480.f, 0.35f, 0.012f, 0.2f);
		});
	case SoundId::PhoneHangup:
		return tape(0.22f, [](Tape &t) {
			t.Struck(0.f, 1.f, 0.8f, {{620.f, 0.035f, 1.f}, {1250.f, 0.02f, 0.6f}, {190.f, 0.07f, 0.5f}});
			t.Burst(0.f, 0.03f, 500.f, 3800.f, 0.35f);
			t.Tone(0.06f, 0.12f, 196.f, 180.f, 0.25f, 0.01f, 0.2f);
		});
	case SoundId::PhoneRing: {
		Tape t(2.4f, seed);
		for (int k = 0; k < 3; ++k) {
			const float at = 0.12f + 0.72f * float(k);
			t.Tone(at, 0.28f, 1180.f, 1190.f, 0.7f, 0.008f, 0.55f);
			t.Tone(at + 0.02f, 0.26f, 1480.f, 1490.f, 0.38f, 0.008f, 0.3f);
			t.Air(at, 0.24f, 2000.f, 5200.f, 0.22f, kSwell);
		}
		t.Filter(audio::BiQuadKind::HighPass, 600.f, 0.75f);
		return t.FinishLoop(0.2f);
	}
	case SoundId::FireAlarm: { // bruiteur 555 : deux tons carrés, avec le tremblement d'un buzzer
		Tape t(4.8f, seed);
		float phase = 0.f;
		t.Each(0.f, 4.8f, [&](float s) {
			const float cycle = std::fmod(s, 0.9f);
			const float hz = cycle < 0.42f ? 3100.f : cycle < 0.48f ? 0.f : 2480.f;
			phase += hz / kSoundRate;
			const float sq = std::sin(kTau * phase) >= 0.f ? 1.f : -1.f;
			const float gate = cycle < 0.48f ? 1.f : 0.72f;
			return 0.5f * gate * sq * (0.82f + 0.18f * std::sin(kTau * 7.f * s));
		});
		t.Filter(audio::BiQuadKind::BandPass, 2700.f, 1.6f, 2.f);
		t.Drive(1.2f);
		return t.FinishLoop(0.25f);
	}
	case SoundId::Sprinkler: {
		Tape t(4.5f, seed);
		t.Air(0.f, 4.5f, 900.f, 7200.f, 0.7f, [](float s, float) { return 0.75f + 0.25f * std::sin(kTau * 1.3f * s); }, 0.8f);
		for (float at = 0.2f; at < 4.2f; at += t.Random().Range(0.12f, 0.35f))
			t.Burst(at, 0.04f, 1800.f, 8000.f, 0.18f);
		t.Filter(audio::BiQuadKind::HighPass, 500.f);
		return t.FinishLoop(0.4f);
	}
	case SoundId::Machine: {
		Tape t(4.5f, seed);
		t.Each(0.f, 4.5f, [&](float s) { // 50 Hz et ses harmoniques, arbre légèrement voilé
			float v = 0.f;
			for (int h = 1; h <= 7; ++h)
				v += std::sin(kTau * 50.f * float(h) * s + float(h * h)) / float(h);
			return v * (0.8f + 0.2f * std::sin(kTau * 6.f * s));
		});
		t.Air(0.f, 4.5f, 180.f, 1500.f, 1.3f, [](float s, float) { return 0.7f + 0.3f * std::sin(kTau * 12.f * s); });
		return t.FinishLoop(0.5f);
	}
	case SoundId::Hum: {
		Tape t(4.5f, seed);
		t.Each(0.f, 4.5f, [](float s) { return std::tanh(3.f * std::sin(kTau * 100.f * s)) * 0.5f + 0.3f * std::sin(kTau * 300.f * s) + 0.2f * std::sin(kTau * 1100.f * s); });
		t.Shower(24, 0.f, 4.f, [&](float at) { t.Burst(at, 0.01f, 2500.f, 9000.f, 0.7f); });
		return t.FinishLoop(0.5f);
	}
	case SoundId::Drip: {
		Tape t(8.3f, seed);
		for (float at = 0.4f; at < 7.6f; at += t.Random().Range(0.5f, 1.9f)) {
			const float hz = t.Random().Range(700.f, 1500.f);
			t.Tone(at, 0.05f, hz, hz * 1.9f, 0.7f, 0.002f);
			t.Tone(at + 0.07f, 0.03f, hz * 1.3f, hz * 2.2f, 0.25f, 0.002f);
		}
		return t.FinishLoop(0.3f);
	}
	case SoundId::FarGroan:
		return tape(3.4f, [](Tape &t) { // la charpente travaille
			const float hz = t.Random().Range(38.f, 62.f);
			t.Voice(0.f, 3.3f, [=](float s) { return hz * (1.f + 0.2f * std::sin(1.7f * s)); }, 0.5f, 0.15f, {{230.f, 9.f, 1.f}, {410.f, 12.f, 0.7f}, {890.f, 14.f, 0.3f}}, kSwell, 1.f);
			t.Filter(audio::BiQuadKind::LowPass, 650.f);
		});
	case SoundId::FarBang:
		return tape(1.8f, [](Tape &t) {
			t.Struck(0.f, t.Random().Range(0.8f, 1.2f), 1.f, {{74.f, 0.6f, 1.f}, {188.f, 0.9f, 0.7f}, {437.f, 0.8f, 0.4f}, {912.f, 0.5f, 0.2f}});
			t.Burst(0.f, 0.1f, 200.f, 2500.f, 0.5f);
		});
	case SoundId::FarCreak: return Creak(false, 2.2f, seed);
	case SoundId::Engine: {
		Tape t(6.5f, seed);
		float phase = 0.f;
		t.Each(0.f, 6.5f, [&](float s) { // gros diesel : allumages à 38 Hz, un cylindre sur six plus faible
			phase += (38.f + 1.1f * std::sin(kTau * 0.37f * s)) / kSoundRate;
			const float cycle = phase - std::floor(phase), weak = int(phase) % 6 == 0 ? 0.6f : 1.f;
			return weak * std::exp(-cycle * 5.f) * std::sin(kTau * 2.f * cycle) + 0.35f * std::sin(kTau * phase * 0.5f);
		});
		t.Filter(audio::BiQuadKind::LowPass, 320.f);
		t.Filter(audio::BiQuadKind::HighPass, 28.f); // les allumages poussent tous du même côté
		t.Drive(1.4f);
		t.Air(0.f, 6.5f, 60.f, 700.f, 0.5f, [](float s, float) { return 0.8f + 0.2f * std::sin(kTau * 0.23f * s); }); // pneus sur l'asphalte
		t.Air(0.f, 6.5f, 900.f, 3200.f, 0.035f, [](float, float) { return 1.f; }); // air le long de la caisse
		return t.FinishLoop(0.5f);
	}
	case SoundId::Rattle:
		return tape(0.7f, [](Tape &t) {
			t.Struck(0.f, t.Random().Range(0.85f, 1.15f), 0.7f, {{92.f, 0.25f, 1.f}, {211.f, 0.2f, 0.6f}, {540.f, 0.12f, 0.3f}});
			t.Shower(7, 0.02f, 0.35f, [&](float at) { t.Struck(at, t.Random().Range(0.8f, 1.3f), 0.22f, {{1250.f, 0.07f, 1.f}, {2750.f, 0.05f, 0.5f}}); });
		});
	case SoundId::RepairHydraulic: // cliquet, puis l'écrou qui cède
		return tape(0.7f, [](Tape &t) {
			const float p = t.Random().Range(0.9f, 1.1f);
			for (int k = 0; k < 5; ++k)
				t.Struck(0.055f * float(k), p, 0.5f, {{1480.f, 0.03f, 1.f}, {2650.f, 0.02f, 0.5f}, {420.f, 0.04f, 0.6f}});
			t.Struck(0.32f, p, 1.f, {{186.f, 0.16f, 1.f}, {473.f, 0.2f, 0.5f}, {1130.f, 0.12f, 0.25f}});
			t.Air(0.32f, 0.28f, 300.f, 1400.f, 0.2f, kSwell);
		});
	case SoundId::RepairElectrical: // vis qui tourne, contact qui claque
		return tape(0.6f, [](Tape &t) {
			for (int k = 0; k < 3; ++k)
				t.Air(0.12f * float(k), 0.09f, 1200.f, 3600.f, 0.45f, kSwell);
			t.Struck(0.42f, t.Random().Range(0.9f, 1.1f), 0.8f, {{880.f, 0.03f, 1.f}, {2100.f, 0.02f, 0.5f}, {260.f, 0.05f, 0.7f}});
			t.Each(0.44f, 0.08f, [](float s) { return 0.3f * std::tanh(5.f * std::sin(kTau * 100.f * s)) * std::exp(-s * 40.f); });
		});
	case SoundId::RepairElectronic: // pointes de touche, bip du multimètre
		return tape(0.5f, [](Tape &t) {
			t.Struck(0.f, 1.f, 0.6f, {{1900.f, 0.015f, 1.f}, {3100.f, 0.01f, 0.5f}});
			t.Struck(0.09f, 1.f, 0.5f, {{2200.f, 0.015f, 1.f}});
			t.Tone(0.2f, 0.09f, 1320.f, 1320.f, 0.3f);
			t.Tone(0.33f, 0.07f, t.Random().Range(1500.f, 1900.f), 1760.f, 0.22f);
		});
	case SoundId::PowerUp: // relais, puis la machine prend son régime
		return tape(2.2f, [](Tape &t) {
			t.Struck(0.f, 1.f, 1.f, {{120.f, 0.18f, 1.f}, {540.f, 0.12f, 0.6f}, {1650.f, 0.05f, 0.4f}});
			t.Tone(0.12f, 2.f, 38.f, 100.f, 0.55f, 0.4f, 0.6f);
			t.Air(0.2f, 1.9f, 150.f, 900.f, 0.35f, kSwell);
		});
	case SoundId::Bolt: // gros pêne motorisé
		return tape(0.8f, [](Tape &t) {
			t.Air(0.f, 0.3f, 250.f, 1800.f, 0.4f, kSwell);
			t.Struck(0.3f, t.Random().Range(0.94f, 1.06f), 1.f, {{96.f, 0.25f, 1.f}, {231.f, 0.3f, 0.6f}, {688.f, 0.2f, 0.35f}, {1510.f, 0.1f, 0.2f}});
		});
	case SoundId::LiftGate: // croisillons qui se replient, puis la butée
		return tape(1.2f, [](Tape &t) {
			t.Shower(18, 0.f, 0.8f, [&](float at) { t.Struck(at, t.Random().Range(0.8f, 1.2f), 0.25f, {{920.f, 0.05f, 1.f}, {2050.f, 0.04f, 0.5f}}); });
			t.Struck(0.82f, 1.f, 1.f, {{118.f, 0.2f, 1.f}, {342.f, 0.25f, 0.5f}, {790.f, 0.15f, 0.25f}});
		});
	case SoundId::PlatformStart: // le balayage monte d'une octave
		return tape(1.3f, [](Tape &t) {
			t.Tone(0.f, 0.05f, 880.f, 880.f, 0.3f);
			t.Tone(0.08f, 1.1f, 164.f, 330.f, 0.6f, 0.15f, 0.25f);
			t.Air(0.08f, 1.1f, 500.f, 2400.f, 0.12f, kSwell);
		});
	case SoundId::PlatformBeam: {
		Tape t(3.4f, seed);
		t.Each(0.f, 3.4f, [](float s) { // quinte tenue, battement lent
			const float beat = 0.75f + 0.25f * std::sin(kTau * 3.f * s);
			return beat * (std::sin(kTau * 165.f * s) + 0.5f * std::sin(kTau * 247.f * s) + 0.25f * std::sin(kTau * 330.f * s));
		});
		return t.FinishLoop(0.4f);
	}
	case SoundId::FleshBurst: // éclatement mou et humide d'une tête charnue
		return tape(1.3f, [](Tape &t) {
			t.Struck(0.f, 0.8f, 1.f, {{52.f, 0.35f, 1.f}, {118.f, 0.25f, 0.8f}, {290.f, 0.16f, 0.5f}});
			t.Burst(0.f, 0.16f, 120.f, 4200.f, 0.9f);
			t.Air(0.04f, 0.75f, 220.f, 2400.f, 0.55f, [](float s, float) { return std::exp(-s * 5.f) * (0.5f + 0.5f * std::sin(kTau * 18.f * s)); }, 1.2f);
			t.Shower(10, 0.02f, 0.5f, [&](float at) { t.Burst(at, 0.03f, 500.f, 3500.f, 0.35f); });
		});
	default: return tape(0.05f, [](Tape &) {});
	}
}

size_t TakesOf(SoundId id) {
	if (IsLoop(id) || id == SoundId::PowerUp || id == SoundId::PlatformStart)
		return 1;
	if (id >= SoundId::LampClick)
		return id >= SoundId::FarGroan ? 3 : 1;
	if (id <= SoundId::StepWater)
		return 6;
	return id == SoundId::Scream || id == SoundId::DoorSlam || (id >= SoundId::AlertListener && id <= SoundId::AlertShade) ? 2 : 4;
}

} // namespace

bool IsLoop(SoundId id) noexcept {
	return (id >= SoundId::BreathListener && id <= SoundId::BreathFleshHead) || (id >= SoundId::Machine && id <= SoundId::Engine) || id == SoundId::PlatformBeam ||
		   id == SoundId::PhoneRing || id == SoundId::FireAlarm || id == SoundId::Sprinkler;
}

SoundId FurnitureSound(PropKind furniture, bool open) noexcept {
	const auto shapes = CompartmentsOf(furniture);
	const bool drawer = !shapes.empty() && shapes.front().motion == LeafMotion::Drawer;
	const SurfaceMaterial walls = shapes.empty() ? SurfaceMaterial::Wood : shapes.front().material;
	SoundId id = SoundId::CabinetOpenWood;
	if (furniture == PropKind::Fridge)
		id = SoundId::FridgeOpen;
	else if (walls == SurfaceMaterial::Glass)
		id = SoundId::CabinetOpenGlass;
	else if (walls == SurfaceMaterial::Metal)
		id = drawer ? SoundId::DrawerOpenMetal : SoundId::CabinetOpenMetal;
	else if (drawer)
		id = SoundId::DrawerOpenWood;
	return open ? id : SoundId(uint8_t(id) + uint8_t(SoundId::CabinetShutWood) - uint8_t(SoundId::CabinetOpenWood));
}

ContactSoundSpec ContactSound(SurfaceMaterial object, SurfaceMaterial surface, bool slide) noexcept {
	ContactSoundSpec spec;
	spec.id = slide ? SlideSound(object) : ImpactSound(object);
	spec.lowPassHz = ContactLowPassHz(object, surface);
	switch (surface) {
	case SurfaceMaterial::Metal:
		spec.pitch = 1.08f;
		spec.gain = object == SurfaceMaterial::Metal ? 1.32f : 1.12f;
		break;
	case SurfaceMaterial::Glass:
		spec.pitch = 1.05f;
		spec.gain = 1.02f;
		break;
	case SurfaceMaterial::Ceramic:
		spec.pitch = 1.0f;
		spec.gain = 0.98f;
		break;
	case SurfaceMaterial::Concrete:
		spec.pitch = 0.92f;
		spec.gain = 1.0f;
		break;
	case SurfaceMaterial::Wood:
		spec.pitch = 0.94f;
		spec.gain = 0.86f;
		break;
	case SurfaceMaterial::Plastic:
		spec.pitch = 0.97f;
		spec.gain = 0.78f;
		break;
	case SurfaceMaterial::Electronics:
		spec.pitch = 0.98f;
		spec.gain = 0.82f;
		break;
	case SurfaceMaterial::Fabric:
		spec.pitch = 0.8f;
		spec.gain = 0.52f;
		break;
	default: break;
	}
	if (slide)
		spec.gain *= object == SurfaceMaterial::Metal && surface == SurfaceMaterial::Metal ? 1.15f : 0.85f;
	return spec;
}

namespace {

/// Plus fort dixième de seconde d'un son, en valeur efficace.
float Loudest(std::span<const float> samples) {
	const size_t window = size_t(kSoundRate) / 10;
	double sum = 0.0, best = 0.0;
	for (size_t i = 0; i < samples.size(); ++i) {
		sum += double(samples[i]) * double(samples[i]);
		if (i >= window)
			sum -= double(samples[i - window]) * double(samples[i - window]);
		best = std::max(best, sum);
	}
	return float(std::sqrt(best / double(window)));
}

/// Niveau à ne pas dépasser (dB, valeur efficace) : à crête égale, un son dense paraît bien plus fort qu'un tintement.
float CeilingDb(SoundId id) {
	if (id == SoundId::ImpactFabric)
		return -12.f;
	if (id == SoundId::ImpactPaper || id == SoundId::BreakPaper)
		return -15.f;
	if (id == SoundId::SlideMetal)
		return -9.f; // celui qu'on redoute
	if (id == SoundId::SlidePaper)
		return -20.f;
	if (id >= SoundId::SlideGlass && id <= SoundId::SlideConcrete)
		return -17.f;
	if (id >= SoundId::RepairHydraulic)
		return -13.f;
	const bool contact = id >= SoundId::ImpactGlass && id <= SoundId::BreakConcrete, furniture = id >= SoundId::CabinetOpenWood && id <= SoundId::DrawerShutMetal;
	return contact || furniture ? -9.f : 0.f;
}

} // namespace

SoundBank::SoundBank() {
	std::vector<std::pair<SoundId, size_t>> work;
	for (size_t i = 0; i < size_t(SoundId::Count); ++i) {
		m_takes[i].resize(TakesOf(SoundId(i)));
		for (size_t take = 0; take < m_takes[i].size(); ++take)
			work.emplace_back(SoundId(i), take);
	}
	jobs::ParallelFor(0, work.size(), 1, [&](size_t i) {
		std::vector<float> &take = m_takes[size_t(work[i].first)][work[i].second];
		take = Make(work[i].first, work[i].second);
		if (work[i].first == SoundId::ImpactPaper || work[i].first == SoundId::BreakPaper) {
			float peak = 0.f;
			for (const float v : take)
				peak = std::max(peak, std::abs(v));
			if (peak > 1e-6f)
				for (float &v : take)
					v *= 0.9f / peak;
			return;
		}
		if (const float level = Loudest(take), most = std::pow(10.f, CeilingDb(work[i].first) / 20.f); level > most)
			for (float &v : take)
				v *= most / level;
	});
}

std::span<const float> SoundBank::Take(SoundId id, size_t index) const noexcept {
	const auto &takes = m_takes[std::min(size_t(id), m_takes.size() - 1)];
	return takes.empty() ? std::span<const float>{} : std::span<const float>(takes[index % takes.size()]);
}

} // namespace mute
