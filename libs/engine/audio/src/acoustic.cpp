// Définitions de audio/acoustic.cpp
#include "audio/acoustic.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace audio {

namespace {
constexpr float kFloorDb = -120.f;
constexpr float kMaxOcclusionLowPass = 400.f;

float DirectivityGain(const AcousticSource &source, const math::FVector3 &fromSourceToProbe) noexcept {
	const float d = std::clamp(source.directivity, 0.f, 1.f);
	if (d <= 0.f || source.direction.LengthSq() < 1e-8f)
		return 1.f;
	const float cosA = source.direction.Normalized().Dot(fromSourceToProbe);
	// Lobe cardioïde : 1 devant, (1 − d) derrière.
	return std::max(0.f, (1.f - d) * 0.5f + (1.f + d) * 0.5f * cosA);
}
} // namespace

const char *NoiseKindName(NoiseSourceKind kind) noexcept {
	switch (kind) {
	case NoiseSourceKind::Impact: return "impact";
	case NoiseSourceKind::Footstep: return "footstep";
	case NoiseSourceKind::Voice: return "voice";
	case NoiseSourceKind::Machine: return "machine";
	case NoiseSourceKind::Alarm: return "alarm";
	case NoiseSourceKind::Enemy: return "enemy";
	case NoiseSourceKind::Other: return "other";
	}
	return "other";
}

float AcousticField::DbToPower(float db) noexcept {
	return std::pow(10.f, std::clamp(db, kFloorDb, 200.f) / 10.f);
}

float AcousticField::PowerToDb(float power) noexcept {
	return power > 1e-12f ? 10.f * std::log10(power) : kFloorDb;
}

void AcousticField::SetSurfaceLoss(physics::UserId user, float lossDb) {
	m_surfaceLoss[user] = std::clamp(lossDb, 0.f, 120.f);
}

void AcousticField::ClearSurfaceLoss() { m_surfaceLoss.clear(); }

void AcousticField::SetSource(const AcousticSource &source) {
	if (!source.active) {
		RemoveSource(source.id);
		return;
	}
	m_sources[source.id] = source;
}

void AcousticField::RemoveSource(uint32_t id) { m_sources.erase(id); }

const AcousticSource *AcousticField::FindSource(uint32_t id) const noexcept {
	const auto it = m_sources.find(id);
	return it == m_sources.end() ? nullptr : &it->second;
}

std::vector<AcousticSource> AcousticField::Sources() const {
	std::vector<AcousticSource> out;
	out.reserve(m_sources.size());
	for (const auto &[id, source] : m_sources)
		out.push_back(source);
	return out;
}

OcclusionResult AcousticField::QueryOcclusion(const math::FVector3 &from, const math::FVector3 &to) const noexcept {
	OcclusionResult result;
	const math::FVector3 delta = to - from;
	const float distance = delta.Length();
	if (!m_world || distance <= std::max(0.001f, m_config.minOcclusionDistance))
		return result;
	const math::FVector3 dir = delta / distance;
	// Repère perpendiculaire pour décaler les rayons latéraux (largeur de tête).
	math::FVector3 side = dir.Cross({0.f, 1.f, 0.f});
	if (side.LengthSq() < 1e-6f)
		side = dir.Cross({1.f, 0.f, 0.f});
	side = side.Normalized();
	const int rays = std::clamp(m_config.occlusionRays, 1, 5);
	result.rays = rays;
	const physics::RayFilter filter{.bodies = false,
									.dynamicBodies = false,
									.ignoreBody = -1,
									.ignoreUser = physics::kWorld};
	float totalLoss = 0.f;
	int blocked = 0;
	const float eps = 0.02f;
	// Origine et arrivée reculées de `eps` pour ne pas toucher le mur qui porte la source.
	const float maxDist = std::max(0.01f, distance - eps * 2.f);
	for (int i = 0; i < rays; ++i) {
		const float offset = rays == 1 || i == 0 ? 0.f : (i % 2 == 1 ? 1.f : -1.f) * m_config.headRadius;
		const math::FVector3 origin = from + dir * eps + side * offset;
		const math::FVector3 target = to - dir * eps + side * offset;
		const math::FVector3 rayVec = target - origin;
		const float rayLen = rayVec.Length();
		if (rayLen <= 0.01f)
			continue;
		const math::FRay ray{origin, rayVec / rayLen};
		const auto hit = m_world->Raycast(ray, std::min(rayLen, maxDist), filter);
		if (!hit)
			continue;
		++blocked;
		float loss = m_config.wallTransmissionDb;
		if (const auto it = m_surfaceLoss.find(hit->user); it != m_surfaceLoss.end())
			loss = it->second;
		totalLoss += std::max(0.f, loss);
	}
	result.blockedRays = blocked;
	if (blocked <= 0 || rays <= 0)
		return result;
	// Plusieurs rayons bloqués = mur plus épais/plus atténuant : moyenne additive bornée.
	const float averageLoss = totalLoss / float(rays);
	result.pathLossDb = averageLoss;
	result.transmission = std::clamp(std::pow(10.f, -averageLoss / 10.f), 0.f, 1.f);
	const float fraction = result.BlockedFraction();
	result.lowPassHz = std::clamp(20000.f * std::pow(kMaxOcclusionLowPass / 20000.f, fraction), kMaxOcclusionLowPass, 20000.f);
	return result;
}

AcousticProbe AcousticField::Probe(const AcousticSource &source, const math::FVector3 &point) const noexcept {
	AcousticProbe probe;
	probe.sourceId = source.id;
	probe.kind = source.kind;
	probe.position = source.position;
	const math::FVector3 delta = source.position - point;
	probe.distance = delta.Length();
	if (probe.distance > 1e-4f)
		probe.direction = delta / probe.distance;
	const float ref = std::max(0.05f, source.referenceDistance);
	const math::FVector3 fromSource = probe.distance > 1e-4f ? -probe.direction : math::FVector3{};
	const float directivity = DirectivityGain(source, fromSource);
	probe.sourceDb = source.levelDb;
	probe.directivityDb = 20.f * std::log10(std::max(1e-4f, directivity));
	// Décroissance en 1/max(d, ref).
	const float clamped = std::max(ref, std::max(probe.distance, 0.05f));
	const float distanceLossDb = 20.f * std::log10(clamped / ref);
	float fadeDb = 0.f;
	if (probe.distance >= source.maxDistance) {
		fadeDb = -200.f;
	} else if (probe.distance > source.maxDistance * 0.85f) {
		const float t = (source.maxDistance - probe.distance) / (source.maxDistance * 0.15f);
		fadeDb = 20.f * std::log10(std::max(1e-4f, t));
	}
	probe.geometricDb = probe.sourceDb + probe.directivityDb - distanceLossDb + fadeDb;

	const OcclusionResult occ = probe.geometricDb > kFloorDb ? QueryOcclusion(source.position, point) : OcclusionResult{};
	probe.pathLossDb = occ.pathLossDb;
	probe.effectiveDb = probe.geometricDb - probe.pathLossDb;
	probe.occlusion = 1.f - occ.transmission;
	probe.lowPassHz = std::min(std::clamp(source.lowPassHz, 100.f, 20000.f), occ.lowPassHz);
	probe.audible = probe.effectiveDb > kFloorDb && probe.distance < source.maxDistance;
	if (!probe.audible)
		probe.effectiveDb = kFloorDb;
	return probe;
}

AcousticEvaluation AcousticField::Evaluate(const math::FVector3 &point, std::vector<AcousticProbe> *probes) const {
	AcousticEvaluation out;
	out.ambientFloorDb = m_config.ambientFloorDb;
	if (probes)
		probes->clear();
	std::array<float, kNoiseKindCount> powers{};
	float totalPower = DbToPower(m_config.ambientFloorDb);
	float peakPower = 0.f;
	for (const auto &[id, source] : m_sources) {
		if (!source.active)
			continue;
		const AcousticProbe probe = Probe(source, point);
		if (probes)
			probes->push_back(probe);
		const float power = probe.audible ? DbToPower(probe.effectiveDb) : 0.f;
		if (power > 1e-12f) {
			++out.audibleSources;
			totalPower += power;
			const size_t kind = std::min(size_t(probe.kind), kNoiseKindCount - 1);
			powers[kind] += power;
			if (power > peakPower) {
				peakPower = power;
				out.peakDb = probe.effectiveDb;
				out.dominantId = probe.sourceId;
				out.dominantPosition = probe.position;
				out.dominantDirection = probe.direction;
				out.dominantKind = probe.kind;
			}
		}
	}
	out.totalDb = PowerToDb(totalPower);
	if (out.audibleSources == 0)
		out.peakDb = kFloorDb;
	for (size_t i = 0; i < kNoiseKindCount; ++i)
		out.kindDb[i] = powers[i] > 1e-12f ? PowerToDb(powers[i]) : kFloorDb;
	return out;
}

float AcousticField::TotalDbAt(const math::FVector3 &point) const noexcept {
	float total = DbToPower(m_config.ambientFloorDb);
	for (const auto &[id, source] : m_sources) {
		if (!source.active)
			continue;
		const AcousticProbe probe = Probe(source, point);
		if (probe.audible)
			total += DbToPower(probe.effectiveDb);
	}
	return PowerToDb(total);
}

float AcousticField::KindDbAt(const math::FVector3 &point, NoiseSourceKind kind) const noexcept {
	float total = 0.f;
	for (const auto &[id, source] : m_sources) {
		if (!source.active || source.kind != kind)
			continue;
		const AcousticProbe probe = Probe(source, point);
		if (probe.audible)
			total += DbToPower(probe.effectiveDb);
	}
	return PowerToDb(total);
}

AcousticProbe AcousticField::LoudestAt(const math::FVector3 &point) const noexcept {
	AcousticProbe best;
	best.effectiveDb = kFloorDb;
	float bestPower = 0.f;
	for (const auto &[id, source] : m_sources) {
		if (!source.active)
			continue;
		const AcousticProbe probe = Probe(source, point);
		const float power = probe.audible ? DbToPower(probe.effectiveDb) : 0.f;
		if (power > bestPower) {
			bestPower = power;
			best = probe;
		}
	}
	return best;
}

math::FVector3 AcousticField::LoudestPoint(const math::FVector3 &origin, float radius, int samples) const {
	math::FVector3 best = origin;
	float bestDb = TotalDbAt(origin);
	const int n = std::max(1, samples);
	for (int i = 0; i < n; ++i) {
		const float a = 2.f * std::numbers::pi_v<float> * float(i) / float(n);
		for (int ring = 1; ring <= 2; ++ring) {
			const float r = radius * float(ring) / 2.f;
			const math::FVector3 p = origin + math::FVector3{std::cos(a) * r, 0.f, std::sin(a) * r};
			const float db = TotalDbAt(p);
			if (db > bestDb) {
				bestDb = db;
				best = p;
			}
		}
	}
	return best;
}

} // namespace audio
