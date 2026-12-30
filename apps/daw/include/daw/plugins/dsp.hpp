#pragma once
/**
 * @file dsp.hpp
 * @brief Briques prêtes à l'emploi pour les plugins, au-dessus de `engine.audio` : filtre à réglages
 *        lissés, filtre à balayer, courbe de réponse étalée, pentes de Butterworth, limiteur à anticipation, calcul de
 *        gain d'un compresseur, voix réparties en stéréo. Rien n'alloue après `Prepare`.
 */
#include "daw/plugins/sdk.hpp"

namespace daw::plugin {

/// Paire stéréo d'un filtre biquad dont les réglages glissent sans clic : `Set` une fois par bloc.
class SmoothFilter {
public:
	void Set(audio::BiQuadKind kind, float rate, float hz, float q, float gainDb = 0.f) noexcept {
		const float target = std::log2(std::clamp(hz, 10.f, rate * 0.49f));
		if (!m_ready || kind != m_kind) { // un autre type de filtre n'a pas de chemin vers le nouveau
			m_octave = target;
			m_q = q;
			m_gain = gainDb;
			m_kind = kind;
			m_ready = true;
			Design(rate);
			return;
		}
		if (std::fabs(target - m_octave) + std::fabs(q - m_q) + std::fabs(gainDb - m_gain) < 1e-4f)
			return;
		constexpr float kGlide = 0.15f; // ≈ 8 ms à 48 kHz
		m_octave += (target - m_octave) * kGlide;
		m_q += (q - m_q) * kGlide;
		m_gain += (gainDb - m_gain) * kGlide;
		Design(rate);
	}
	void Process(float *l, float *r, size_t n) noexcept {
		for (size_t i = 0; i < n; ++i) {
			l[i] = m_left.Step(l[i]);
			r[i] = m_right.Step(r[i]);
		}
	}
	[[nodiscard]] float Left(float x) noexcept { return m_left.Step(x); }
	[[nodiscard]] float Right(float x) noexcept { return m_right.Step(x); }
	[[nodiscard]] float ResponseDb(float rate, float hz) const noexcept { return m_left.ResponseDb(rate, hz); }
	void Reset() noexcept {
		m_left.Reset();
		m_right.Reset();
		m_ready = false;
	}

private:
	void Design(float rate) noexcept {
		m_left.Design(m_kind, rate, std::exp2(m_octave), m_q, m_gain);
		m_right.CopyDesign(m_left);
	}
	audio::BiQuad m_left, m_right;
	audio::BiQuadKind m_kind = audio::BiQuadKind::Peak;
	float m_octave = 10.f, m_q = 0.7f, m_gain = 0.f;
	bool m_ready = false;
};

/// Filtre à variables d'état (passe-bas ou passe-bande à 0 dB au centre) pour une coupure balayée par
/// une enveloppe ou un LFO : même réponse qu'`audio::BiQuad`, mais il reste stable quand ses réglages
/// sautent d'une tranche à l'autre, là où un biquad très résonant s'emballe.
class SweepFilter {
public:
	enum class Kind : uint8_t { LowPass, BandPass };
	void Set(Kind kind, float rate, float hz, float q) noexcept {
		const float g = std::tan(0.5f * kTwoPi * std::clamp(hz, 1.f, rate * 0.49f) / rate);
		m_kind = kind;
		m_damp = 1.f / std::max(q, 0.01f);
		m_a1 = 1.f / (1.f + g * (g + m_damp));
		m_a2 = g * m_a1;
		m_a3 = g * m_a2;
	}
	/// Reprend les réglages d'un autre filtre (second côté d'une paire) sans toucher à l'état.
	void CopyDesign(const SweepFilter &o) noexcept {
		m_kind = o.m_kind;
		m_damp = o.m_damp;
		m_a1 = o.m_a1;
		m_a2 = o.m_a2;
		m_a3 = o.m_a3;
	}
	[[nodiscard]] float Step(float x) noexcept {
		const float in = x - m_low, band = m_a1 * m_band + m_a2 * in, low = m_low + m_a2 * m_band + m_a3 * in;
		m_band = 2.f * band - m_band;
		m_low = 2.f * low - m_low;
		return m_kind == Kind::LowPass ? low : m_damp * band;
	}
	void Reset() noexcept { m_band = m_low = 0.f; }

private:
	float m_a1 = 1.f, m_a2 = 0.f, m_a3 = 0.f, m_damp = 1.41421356f;
	float m_band = 0.f, m_low = 0.f; ///< états des deux intégrateurs
	Kind m_kind = Kind::LowPass;
};

/// Publie une courbe de réponse quelques points par bloc : coût constant, image complète en ≈ 20 ms.
class CurveWriter {
public:
	/// `response` : fréquence (Hz) → dB.
	template <typename F> void Write(std::span<float> out, F &&response, size_t points = 8) noexcept {
		for (size_t k = 0; k < points; ++k) {
			out[m_next] = response(ViewHz(m_next, out.size()));
			m_next = (m_next + 1) % out.size();
		}
	}

private:
	size_t m_next = 0;
};

/// Passe-bas ou passe-haut de Butterworth d'ordre 1 à 16 (6 à 96 dB par octave), résonance réglable.
class SlopeFilter {
public:
	static constexpr size_t kMaxOrder = 16;
	void Set(bool high, size_t order, float rate, float hz, float resonance) noexcept {
		order = std::clamp<size_t>(order, 1, kMaxOrder);
		m_odd = order % 2 == 1;
		m_pairs = order / 2;
		m_high = high;
		const auto kind = high ? audio::BiQuadKind::HighPass : audio::BiQuadKind::LowPass;
		for (size_t k = 0; k < m_pairs; ++k) {
			float q = 0.5f / std::cos(0.5f * kTwoPi * float(2 * k + 1) / float(2 * order));
			if (m_odd)
				q = 0.5f / std::cos(0.5f * kTwoPi * float(k + 1) / float(order));
			if (k + 1 == m_pairs) // la cellule la plus aiguë porte la résonance
				q *= resonance;
			m_cells[k].Set(kind, rate, hz, q);
		}
		m_cutoff += (std::log2(std::clamp(hz, 10.f, rate * 0.49f)) - m_cutoff) * (m_ready ? 0.15f : 1.f);
		m_ready = true;
		const float t = std::tan(0.5f * kTwoPi * std::exp2(m_cutoff) / rate);
		m_one = t / (1.f + t);
	}
	void Process(float *l, float *r, size_t n) noexcept {
		if (m_odd)
			for (size_t i = 0; i < n; ++i) {
				l[i] = First(l[i], m_state[0]);
				r[i] = First(r[i], m_state[1]);
			}
		for (size_t k = 0; k < m_pairs; ++k)
			m_cells[k].Process(l, r, n);
	}
	[[nodiscard]] float ResponseDb(float rate, float hz) const noexcept {
		float db = 0.f;
		for (size_t k = 0; k < m_pairs; ++k)
			db += m_cells[k].ResponseDb(rate, hz);
		if (m_odd) {
			const float ratio = std::tan(0.5f * kTwoPi * std::min(hz, rate * 0.49f) / rate) * (1.f - m_one) / std::max(m_one, 1e-9f);
			db -= 10.f * std::log10(1.f + (m_high ? 1.f / std::max(ratio * ratio, 1e-12f) : ratio * ratio));
		}
		return db;
	}
	void Reset() noexcept {
		for (SmoothFilter &c : m_cells)
			c.Reset();
		m_state = {};
		m_ready = false;
	}

private:
	[[nodiscard]] float First(float x, float &state) const noexcept {
		const float v = (x - state) * m_one, low = v + state;
		state = low + v;
		return m_high ? x - low : low;
	}
	std::array<SmoothFilter, kMaxOrder / 2> m_cells;
	std::array<float, 2> m_state{};
	float m_one = 0.5f, m_cutoff = 10.f;
	size_t m_pairs = 1;
	bool m_odd = false, m_high = false, m_ready = false;
};

/// Réduction (dB ≥ 0) d'un compresseur à coude doux pour un niveau d'entrée en dB.
[[nodiscard]] inline float Compression(float levelDb, float threshold, float ratio, float knee = 6.f) noexcept {
	const float over = levelDb - threshold, slope = 1.f - 1.f / std::max(ratio, 1.f);
	if (over <= -0.5f * knee)
		return 0.f;
	return over >= 0.5f * knee ? over * slope : slope * (over + 0.5f * knee) * (over + 0.5f * knee) / (2.f * knee);
}

/// Limiteur à anticipation : le gain descend avant la crête, sans jamais dépasser le plafond.
class LookaheadLimiter {
public:
	static constexpr size_t kWindow = 96;
	[[nodiscard]] static constexpr size_t Latency() noexcept { return kWindow - 1; }
	void Prepare() {
		for (audio::DelayLine &d : m_delay)
			d = audio::DelayLine(kWindow);
		Reset();
	}
	void Reset() noexcept {
		for (audio::DelayLine &d : m_delay)
			d.Clear();
		m_average.fill(1.f);
		m_sum = double(kWindow);
		m_envelope = 1.f;
		m_head = m_count = m_at = 0;
		m_clock = 0;
	}
	/// `release` : coefficient par échantillon. Rend le gain appliqué.
	float Step(float &l, float &r, float ceiling, float release) noexcept {
		const float peak = std::max(std::fabs(l), std::fabs(r)), wanted = peak > ceiling ? ceiling / peak : 1.f;
		while (m_count > 0 && At(m_count - 1).value >= wanted) // minimum glissant
			--m_count;
		At(m_count++) = {wanted, m_clock};
		if (m_clock - At(0).time >= kWindow) {
			m_head = (m_head + 1) % m_queue.size();
			--m_count;
		}
		++m_clock;
		m_envelope = std::min(At(0).value, m_envelope + (1.f - m_envelope) * release);
		m_sum += double(m_envelope) - double(m_average[m_at]);
		m_average[m_at] = m_envelope;
		m_at = (m_at + 1) % kWindow;
		const float gain = float(m_sum / double(kWindow));
		m_delay[0].Write(l);
		m_delay[1].Write(r);
		l = std::clamp(m_delay[0].Tap(float(kWindow - 1)) * gain, -ceiling, ceiling);
		r = std::clamp(m_delay[1].Tap(float(kWindow - 1)) * gain, -ceiling, ceiling);
		return gain;
	}

private:
	struct Entry {
		float value = 1.f;
		uint64_t time = 0;
	};
	[[nodiscard]] Entry &At(size_t i) noexcept { return m_queue[(m_head + i) % m_queue.size()]; }
	std::array<audio::DelayLine, 2> m_delay;
	std::array<Entry, kWindow + 1> m_queue{};
	std::array<float, kWindow> m_average{};
	size_t m_head = 0, m_count = 0, m_at = 0;
	uint64_t m_clock = 0;
	double m_sum = 0.0;
	float m_envelope = 1.f;
};

/// Ondulation supprimée : filtre coupe-continu, à placer après une distorsion asymétrique.
class DcBlocker {
public:
	[[nodiscard]] float Step(float x, float rate) noexcept {
		const float y = x - m_in + (1.f - 31.4f / rate) * m_out; // 5 Hz
		m_in = x;
		return m_out = y;
	}
	void Reset() noexcept { m_in = m_out = 0.f; }

private:
	float m_in = 0.f, m_out = 0.f;
};

} // namespace daw::plugin
