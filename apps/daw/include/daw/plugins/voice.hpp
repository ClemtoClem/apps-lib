#pragma once
/**
 * @file voice.hpp
 * @brief Socle des instruments polyphoniques : attribution des voix, enveloppe d'amplitude, sinus
 *        rapide, faisceau de modes amortis. Un instrument dérive `Polyphonic<SaVoix, N>` et n'écrit que `Start` et `Render`.
 */
#include "daw/plugins/sdk.hpp"

namespace daw::plugin {

/// Sinus d'une phase en tours, précis à 10⁻⁶ près : la boucle qui l'appelle reste vectorisable.
[[nodiscard]] inline float Sine(float turns) noexcept {
	const float x = turns - std::floor(turns + 0.5f); // [−0,5 ; 0,5]
	const float y = x * (8.f - 16.f * std::fabs(x)), a = std::fabs(y); // parabole, puis correction
	return y * (0.785396f + a * (0.19636825f + a * (0.01737692f + a * 0.00085879f)));
}

/// Faisceau de sinus amortis (cordes, membranes, cymbales), calculé quatre par quatre. `Add` à la
/// frappe ; les partiels sous-audibles ou au-delà de la bande sont ignorés.
template <size_t N> class ModalBank {
	static_assert(N % 8 == 0);

public:
	void Clear() noexcept {
		m_count = 0;
		m_re.fill(0.f);
		m_im.fill(0.f);
	}
	/// `seconds` : durée pour perdre 60 dB ; `left` / `right` : amplitudes ; `phase` en tours.
	void Add(float rate, float hz, float seconds, float left, float right, float phase = 0.f) noexcept {
		if (m_count >= N || hz >= rate * 0.45f || hz < 10.f || std::fabs(left) + std::fabs(right) < 1e-6f)
			return;
		const float keep = std::exp(-6.9078f / std::max(seconds * rate, 1.f));
		const size_t i = m_count++;
		m_cos[i] = keep * std::cos(kTwoPi * hz / rate);
		m_sin[i] = keep * std::sin(kTwoPi * hz / rate);
		m_left[i] = left;
		m_right[i] = right;
		m_re[i] = std::cos(kTwoPi * phase);
		m_im[i] = std::sin(kTwoPi * phase);
	}
	void Step(float &left, float &right) noexcept {
		std::array<float, 8> l{}, r{};
		for (size_t b = 0; b < m_count; b += 8)
			for (size_t k = 0; k < 8; ++k) {
				const size_t i = b + k;
				const float re = m_re[i] * m_cos[i] - m_im[i] * m_sin[i], im = m_re[i] * m_sin[i] + m_im[i] * m_cos[i];
				m_re[i] = re;
				m_im[i] = im;
				l[k] += im * m_left[i];
				r[k] += im * m_right[i];
			}
		for (size_t k = 0; k < 8; ++k) {
			left += l[k];
			right += r[k];
		}
	}
	/// Amplitude restante, borne supérieure.
	[[nodiscard]] float Energy() const noexcept {
		float sum = 0.f;
		for (size_t i = 0; i < m_count; ++i)
			sum += (std::fabs(m_re[i]) + std::fabs(m_im[i])) * (std::fabs(m_left[i]) + std::fabs(m_right[i]));
		return sum;
	}

private:
	alignas(16) std::array<float, N> m_re{}, m_im{}, m_cos{}, m_sin{}, m_left{}, m_right{};
	size_t m_count = 0;
};

/// Champs que le socle remplit ; la voix d'un instrument en dérive.
struct PolyVoice {
	audio::Adsr amp;
	uint32_t id = 0;
	float key = 60.f, velocity = 1.f;
	audio::StereoGain pan{1.f, 1.f}; ///< 1 au centre
	[[nodiscard]] bool Active() const noexcept { return amp.Active(); }
	[[nodiscard]] bool Released() const noexcept { return amp.Released(); }
};

template <typename V, size_t N> class Polyphonic : public Instrument {
public:
	void NoteOn(const Note &note) noexcept override {
		bool stolen = false;
		V &v = m_voices.Allocate(&stolen);
		if (!stolen)
			v.amp.Reset();
		v.id = note.id;
		v.key = float(note.key);
		v.velocity = note.velocity;
		const audio::StereoGain pan = audio::Pan(note.pan);
		v.pan = {pan.left * 1.41421356f, pan.right * 1.41421356f};
		v.amp.NoteOn();
		Start(v, stolen);
	}
	void NoteOff(const Note &note) noexcept override {
		for (V &v : m_voices)
			if (v.Active() && v.id == note.id)
				Release(v);
	}
	void AllOff() noexcept override {
		for (V &v : m_voices)
			if (v.Active())
				Release(v);
	}
	void Reset() noexcept override {
		for (V &v : m_voices)
			v.amp.Reset();
	}
	[[nodiscard]] size_t Voices() const noexcept override { return m_voices.ActiveCount(); }

protected:
	/// Règle `v.amp` et les oscillateurs. `stolen` : la voix jouait encore, ses phases sont à garder.
	virtual void Start(V &v, bool stolen) noexcept = 0;
	virtual void Release(V &v) noexcept { v.amp.NoteOff(); }
	/// Gain d'une vélocité pour une sensibilité 0…1.
	[[nodiscard]] static float Touch(const V &v, float sensitivity) noexcept { return 1.f + sensitivity * (v.velocity - 1.f); }

	audio::VoiceBank<V, N> m_voices;
};

} // namespace daw::plugin
