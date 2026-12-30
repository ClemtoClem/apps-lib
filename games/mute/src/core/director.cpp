// Définitions de mute/core/director.hpp
#include "mute/core/director.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace mute {

namespace {

constexpr float kSiegeLimit = 26.f; ///< une créature ne campe pas plus longtemps devant une cachette

} // namespace

uint32_t QuotaFor(uint32_t lootValue, const Rules &rules, int players) noexcept {
	static constexpr std::array<float, 4> kSquad = {0.52f, 0.68f, 0.8f, 0.9f};
	const float squad = kSquad[size_t(std::clamp(players, 1, 4) - 1)];
	return uint32_t(std::lround(float(lootValue) * rules[Rule::Quota] * squad / 50.f)) * 50u;
}

void Director::Reset(const Rules &rules, int rooms) noexcept {
	*this = {};
	m_rooms = rooms;
	m_rules = rules;
}

int Director::MonsterCap(int players) const noexcept {
	return std::max(1, std::min(m_rules.Int(Rule::Most) - (players <= 1 ? 1 : 0), 1 + m_rooms / 4));
}

int Director::StartCount(int players) const noexcept { return std::min(m_rules.Int(Rule::Start), (MonsterCap(players) + 1) / 2); }

Director::Orders Director::Update(float dt, const Input &in) noexcept {
	Orders out;
	// La tension suit vite ce qui se passe et retombe lentement.
	const float rate = in.pressure > m_tension ? 0.55f : 0.07f;
	m_tension += std::clamp(in.pressure - m_tension, -rate * dt, rate * dt);
	m_phaseTime += dt;
	m_sinceSpawn += dt;
	m_quiet = in.pressure > 0.12f ? 0.f : m_quiet + dt;

	m_siege = in.pressure > 0.2f && in.pressure < 0.55f ? m_siege + dt : std::max(0.f, m_siege - 2.f * dt);
	const auto enter = [&](Phase next) {
		m_phase = next;
		m_phaseTime = 0.f;
	};
	switch (m_phase) {
	case Phase::Build:
		if (m_tension > 0.82f)
			enter(Phase::Peak);
		break;
	case Phase::Peak:
		if (m_phaseTime > 14.f || in.pressure < 0.35f) {
			enter(Phase::Relax);
			out.leave = true;
		}
		break;
	case Phase::Relax:
		if (m_phaseTime > m_rules[Rule::Rest])
			enter(Phase::Build);
		break;
	}
	if (m_siege > kSiegeLimit) {
		m_siege = 0.f;
		enter(Phase::Relax);
		out.leave = true;
	}
	const bool building = m_phase == Phase::Build || in.evacuating;
	const float interval = in.evacuating ? m_rules[Rule::Interval] * 0.4f : m_rules[Rule::Interval];
	if (building && in.elapsed > m_rules[Rule::Grace] && in.monsters < MonsterCap(in.players) && m_sinceSpawn > interval) {
		m_sinceSpawn = 0.f;
		out.spawn = true;
	}
	if (building && in.elapsed > m_rules[Rule::Grace] && m_quiet > m_rules[Rule::Quiet]) {
		m_quiet = m_rules[Rule::Quiet] * 0.4f; // si elle n'est pas encore là, on insiste un peu plus tard
		out.visit = true;
	}
	return out;
}

} // namespace mute
