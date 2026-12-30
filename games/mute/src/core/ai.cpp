// Définitions de mute/core/ai.hpp
#include "mute/core/ai.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace mute {

namespace {

constexpr float kSuspicious = 0.45f;   ///< attention à partir de laquelle elle vient voir
constexpr float kScreamSeconds = 2.2f;
constexpr float kScreamRest = 28.f;	   ///< temps minimal entre deux cris
constexpr float kPauseSeconds = 1.6f;  ///< écoute sur place à chaque point fouillé
constexpr int kSearchPoints = 3;
constexpr float kForget = 0.35f;	   ///< curiosité perdue par seconde sans rien percevoir

float FlatDistance(const math::FVector3 &a, const math::FVector3 &b) { return std::hypot(a.x - b.x, a.z - b.z); }

} // namespace

const char *AIStateName(AIState state) noexcept {
	static constexpr std::array<const char *, size_t(AIState::Count)> kNames = {"patrol", "investigate", "search", "chase", "attack", "scream", "retreat"};
	return kNames[std::min(size_t(state), kNames.size() - 1)];
}

void MonsterBrain::Enter(AIState next) noexcept {
	m_state = next;
	m_time = 0.f;
	m_struck = false;
	m_pause = 0.f;
}

void MonsterBrain::Lure(const math::FVector3 &goal) noexcept {
	if (m_state == AIState::Patrol)
		m_goal = goal;
}

void MonsterBrain::MoveOn(const math::FVector3 &goal) noexcept {
	m_goal = goal;
	m_target = 0;
	m_awareness = m_interest = 0.f;
	Enter(AIState::Patrol);
}

void MonsterBrain::Withdraw(const math::FVector3 &away, float seconds) noexcept {
	m_goal = away;
	m_retreat = seconds;
	m_target = 0;
	m_awareness = 0.f;
	Enter(AIState::Retreat);
}

void MonsterBrain::Mirror(AIState state, uint16_t target, float awareness, const math::FVector3 &goal) noexcept {
	if (state != m_state)
		m_time = 0.f;
	m_state = state;
	m_target = target;
	m_awareness = awareness;
	m_goal = goal;
}

Intent MonsterBrain::Update(float dt, const Senses &in, const SpeciesDefinition &def) {
	Intent out;
	m_time += dt;
	m_recovery = std::max(0.f, m_recovery - dt);
	m_screamRest = std::max(0.f, m_screamRest - dt);

	// Attention : monte à la vue, retombe lentement sinon.
	const bool sees = in.seenPlayer != 0 && in.visibility > 0.f;
	if (sees)
		m_awareness = std::min(1.f, m_awareness + in.visibility * def.alert * dt);
	else if (!Hunting())
		m_awareness = std::max(0.f, m_awareness - 0.22f * dt);

	// Curiosité : un bruit net l'emporte en un instant, un pas à peine audible doit se répéter.
	const float lampAway = in.lamp && def.lightRange > 0.f ? std::min(1.f, FlatDistance(in.self, in.lampAt) / def.lightRange) : 1.f;
	const float stir = std::max(in.heard ? 2.f + 0.6f * std::max(0.f, in.heardDb - def.hearingDb) : 0.f, in.lamp ? 0.5f + 1.5f * (1.f - lampAway) : 0.f);
	m_interest = std::clamp(m_interest + (stir > 0.f ? stir * def.alert : -kForget) * dt, 0.f, 2.f);
	const bool curious = m_interest >= 1.f || m_state != AIState::Patrol; // déjà en alerte, elle suit le moindre indice

	const auto hunt = [&](uint16_t player, const math::FVector3 &at) {
		m_target = player;
		m_goal = at;
		m_blind = 0.f;
		m_awareness = 1.f;
		out.spotted = true;
		if (def.screamDb > 0.f && m_screamRest <= 0.f) {
			m_screamRest = kScreamRest;
			out.screamed = true;
			Enter(AIState::Scream);
		} else {
			Enter(AIState::Chase);
		}
	};

	// La lumière chasse celles qui la craignent, quoi qu'elles fassent.
	if (def.fearsLight && in.glare > 0.5f && m_state != AIState::Retreat) {
		const math::FVector3 away{in.self.x - in.glareFrom.x, 0.f, in.self.z - in.glareFrom.z};
		const float len = std::max(0.1f, std::hypot(away.x, away.z));
		Withdraw(in.self + away * (9.f / len), 3.5f);
	}

	// Perceptions qui interrompent une occupation calme.
	if (m_state == AIState::Patrol || m_state == AIState::Investigate || m_state == AIState::Search) {
		if (sees && m_awareness >= 1.f && in.mayChase) {
			hunt(in.seenPlayer, in.seenAt);
		} else if (curious && in.heard && in.heardPlayer != 0 && in.heardDb >= def.chargeDb && in.mayChase) {
			hunt(in.heardPlayer, in.heardAt);
		} else if (sees && m_awareness >= kSuspicious) {
			m_goal = in.seenAt;
			if (m_state != AIState::Investigate)
				Enter(AIState::Investigate);
		} else if (curious && in.heard) {
			m_goal = in.heardAt;
			if (m_state != AIState::Investigate)
				Enter(AIState::Investigate);
		} else if (curious && in.lamp) {
			// Une lampe proche et vue de près devient une proie.
			if (in.mayChase && in.lampPlayer != 0 && lampAway < 0.45f && m_interest >= 1.8f) {
				hunt(in.lampPlayer, in.lampAt);
			} else {
				m_goal = in.lampAt;
				if (m_state != AIState::Investigate)
					Enter(AIState::Investigate);
			}
		}
	}

	switch (m_state) {
	case AIState::Patrol:
		out.move = true;
		out.goal = m_goal;
		out.speed = def.patrolSpeed;
		out.wantsGoal = in.arrived;
		break;
	case AIState::Investigate:
		out.move = true;
		out.goal = m_goal;
		out.speed = def.searchSpeed;
		if (in.arrived || m_time > 25.f) {
			m_searches = 0;
			Enter(AIState::Search);
			m_pause = kPauseSeconds;
		}
		break;
	case AIState::Search:
		// Écoute, va à un point voisin, écoute encore.
		if (m_pause > 0.f) {
			m_pause -= dt;
			if (m_pause <= 0.f) {
				if (++m_searches > kSearchPoints) {
					Enter(AIState::Patrol);
					out.wantsGoal = true;
				} else {
					out.wantsGoal = true;
				}
			}
		} else {
			out.move = true;
			out.goal = m_goal;
			out.speed = def.searchSpeed * 0.8f;
			if (in.arrived)
				m_pause = kPauseSeconds;
		}
		break;
	case AIState::Scream:
		out.face = true;
		out.toward = m_goal;
		if (m_time >= kScreamSeconds)
			Enter(AIState::Chase);
		break;
	case AIState::Chase: {
		if (!in.targetAlive && m_time > 0.3f) { // les sens ont un léger retard sur la décision
			m_target = 0;
			m_searches = 0;
			Enter(AIState::Search);
			m_pause = kPauseSeconds;
			break;
		}
		const bool lit = in.lamp && in.lampPlayer == m_target;
		const bool noisy = in.heard && in.heardPlayer == m_target;
		const bool seen = sees && in.seenPlayer == m_target;
		if (seen || lit || noisy) {
			m_goal = seen ? in.seenAt : lit ? in.lampAt : in.heardAt;
			m_blind = 0.f;
		} else {
			m_blind += dt;
			if (in.arrived)
				m_blind += dt * 1.5f; // sur place, plus rien : elle abandonne plus vite
		}
		m_awareness = std::max(0.3f, 1.f - m_blind / def.memory);
		if (m_blind >= def.memory) {
			m_target = 0;
			m_searches = 0;
			Enter(AIState::Search);
			m_pause = kPauseSeconds;
			break;
		}
		out.move = true;
		out.goal = m_goal;
		out.speed = m_recovery > 0.f ? def.patrolSpeed : def.chaseSpeed;
		// Aveugle, elle frappe au jugé si elle a entendu sa proie il y a un instant.
		if (in.targetDistance <= def.reach && m_recovery <= 0.f && m_blind < 0.8f)
			Enter(AIState::Attack);
		break;
	}
	case AIState::Attack:
		out.face = true;
		out.toward = in.targetAt;
		if (!m_struck && m_time >= def.windup) {
			m_struck = true;
			m_recovery = def.recovery;
			out.strike = in.targetAlive && in.targetDistance <= def.reach * 1.15f;
			if (out.strike && def.fleeAfterHit > 0.f) {
				const math::FVector3 away{in.self.x - in.targetAt.x, 0.f, in.self.z - in.targetAt.z};
				const float len = std::max(0.1f, std::hypot(away.x, away.z));
				Withdraw(in.self + away * (12.f / len), def.fleeAfterHit);
				break;
			}
		}
		if (m_time >= def.windup + 0.35f)
			Enter(AIState::Chase);
		break;
	case AIState::Retreat:
		out.move = true;
		out.goal = m_goal;
		out.speed = def.chaseSpeed;
		m_retreat -= dt;
		if (in.arrived)
			out.wantsGoal = true;
		if (m_retreat <= 0.f) {
			Enter(AIState::Patrol);
			out.wantsGoal = true;
		}
		break;
	case AIState::Count: break;
	}
	return out;
}

} // namespace mute
