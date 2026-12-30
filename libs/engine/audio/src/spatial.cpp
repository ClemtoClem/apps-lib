// Définitions de audio/spatial.hpp
#include "audio/spatial.hpp"

#include <algorithm>
#include <cmath>

namespace audio {

namespace {
constexpr float kSpeedOfSound = 343.f;
constexpr float kHeadWidth = 0.175f; ///< largeur moyenne d'une tête (m)
constexpr float kMaxItdSeconds = kHeadWidth / kSpeedOfSound;

/// Passe-bas à un pôle sous occlusion : le mur étouffe surtout les aigus.
float OcclusionCutoff(float baseHz, float occlusion) noexcept {
	const float o = std::clamp(occlusion, 0.f, 1.f);
	const float open = std::clamp(baseHz, 400.f, 20000.f);
	const float closed = 320.f;
	// Interpolation logarithmique : 0 → base, 1 → 320 Hz.
	return open * std::pow(closed / open, o * o);
}
} // namespace

SpatialParams Spatializer::Evaluate(const SpatialSource &source) const noexcept {
	SpatialParams p;
	p.occlusion = std::clamp(source.occlusion, 0.f, 1.f);
	const math::FVector3 toSource = source.position - m_listener.position;
	p.distance = toSource.Length();
	if (source.radio) {
		// Canal radio : centré, indépendant de la position, légèrement compressé.
		p.gainLeft = source.gain * 0.7f;
		p.gainRight = source.gain * 0.7f;
		p.cutoffHz = 3000.f;
		p.attenuation = 1.f;
		p.audible = source.gain > 0.f;
		return p;
	}
	const math::FVector3 dir = p.distance > 1e-4f ? toSource / p.distance : math::FVector3{};
	const math::FVector3 right = m_listener.Right();
	const math::FVector3 forward = m_listener.Forward();
	const float rightDot = dir.Dot(right);
	const float forwardDot = dir.Dot(forward);
	p.pan = std::clamp(rightDot, -1.f, 1.f);
	p.azimuth = std::atan2(rightDot, forwardDot);

	const float ref = std::max(0.05f, std::min(source.referenceDistance, m_referenceDistance * 4.f));
	const float rolloff = std::max(0.f, source.rolloff);
	float attenuation = 1.f;
	if (p.distance > ref)
		attenuation = 1.f / (1.f + rolloff * (p.distance - ref));
	const float maxDistance = std::min(source.maxDistance, m_maxDistance);
	if (p.distance >= maxDistance)
		attenuation = 0.f;
	else if (p.distance > maxDistance * 0.85f) // fondu doux sur les 15 % derniers mètres
		attenuation *= (maxDistance - p.distance) / (maxDistance * 0.15f);
	// Occlusion : jusqu'à −14 dB et étouffement des aigus.
	attenuation *= std::pow(10.f, -14.f * p.occlusion / 20.f);
	p.attenuation = std::clamp(attenuation, 0.f, 1.f);

	// Panoramique à puissance constante (ILD), adouci à proximité immédiate.
	const float pan = p.pan * std::clamp(p.distance / 0.5f, 0.f, 1.f);
	const float angle = (pan + 1.f) * 0.25f * 3.14159265f;
	const float g = std::max(0.f, source.gain) * p.attenuation;
	p.gainLeft = g * std::cos(angle);
	p.gainRight = g * std::sin(angle);

	// ITD : l'oreille du côté opposé reçoit le son plus tard.
	const float itd = kMaxItdSeconds * std::abs(p.pan) * m_sampleRate;
	if (p.pan > 0.f)
		p.delayLeftSamples = itd;
	else
		p.delayRightSamples = itd;
	p.cutoffHz = OcclusionCutoff(source.lowPassHz, p.occlusion);
	p.audible = g > 1e-5f;
	return p;
}

SpatialVoice::SpatialVoice(float sampleRate) : m_spatial(sampleRate) {
	// Portée et distance de référence viennent de la source : un cri peut porter à 90 m.
	m_spatial.SetReferenceDistance(100.f);
	m_spatial.SetMaxDistance(1000.f);
	Reset();
}

void SpatialVoice::Reset() noexcept {
	m_delayL.Clear();
	m_delayR.Clear();
	m_lowL.Reset();
	m_lowR.Reset();
	m_bandL.Reset();
	m_bandR.Reset();
	m_radio = false;
	m_started = false;
}

void SpatialVoice::Process(const SpatialSource &source, const ListenerPose &listener, float sampleRate, std::span<const float> in, std::span<float> outL,
						   std::span<float> outR, bool add) noexcept {
	if (in.size() != outL.size() || in.size() != outR.size())
		return;
	m_spatial.SetListener(listener);
	m_spatial.SetSampleRate(sampleRate);
	const SpatialParams p = m_spatial.Evaluate(source);
	const bool radio = source.radio;
	if (radio != m_radio) {
		m_radio = radio;
		m_started = false;
		m_bandL.Reset();
		m_bandR.Reset();
		m_lowL.Reset();
		m_lowR.Reset();
		m_delayL.Clear();
		m_delayR.Clear();
	}
	if (!m_started) { // premier bloc : aucune position précédente à rejoindre
		m_started = true;
		m_last = p;
	}
	const SpatialParams from = m_last;
	m_last = p;
	if (!p.audible && !from.audible) {
		if (!add) {
			std::ranges::fill(outL, 0.f);
			std::ranges::fill(outR, 0.f);
		}
		return;
	}
	// Gains et retards glissent d'un bloc à l'autre : un marcheur ou un auditeur qui tourne la tête
	// ne fait entendre aucun palier.
	const float step = in.empty() ? 0.f : 1.f / float(in.size());
	const auto put = [&](size_t i, float left, float right) {
		if (add) {
			outL[i] += left;
			outR[i] += right;
		} else {
			outL[i] = left;
			outR[i] = right;
		}
	};
	if (radio) {
		// Bande radio : passe-bande 300–3000 Hz des deux côtés.
		m_bandL.Design(BiQuadKind::BandPass, sampleRate, 1200.f, 0.65f);
		m_bandR.CopyDesign(m_bandL);
		for (size_t i = 0; i < in.size(); ++i) {
			const float k = float(i + 1) * step;
			put(i, m_bandL.Step(in[i]) * 1.6f * std::lerp(from.gainLeft, p.gainLeft, k), m_bandR.Step(in[i]) * 1.6f * std::lerp(from.gainRight, p.gainRight, k));
		}
		return;
	}
	m_lowL.Design(BiQuadKind::LowPass, sampleRate, p.cutoffHz, 0.7071f);
	m_lowR.CopyDesign(m_lowL);
	constexpr float kDelayLimit = float(kMaxDelay - 2);
	for (size_t i = 0; i < in.size(); ++i) {
		const float k = float(i + 1) * step;
		m_delayL.Write(m_lowL.Step(in[i]) * std::lerp(from.gainLeft, p.gainLeft, k));
		m_delayR.Write(m_lowR.Step(in[i]) * std::lerp(from.gainRight, p.gainRight, k));
		put(i, m_delayL.Tap(std::clamp(std::lerp(from.delayLeftSamples, p.delayLeftSamples, k), 0.f, kDelayLimit)),
			m_delayR.Tap(std::clamp(std::lerp(from.delayRightSamples, p.delayRightSamples, k), 0.f, kDelayLimit)));
	}
}

} // namespace audio
