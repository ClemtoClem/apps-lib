// Définitions de mute/core/bot.hpp
#include "mute/core/bot.hpp"

#include <algorithm>
#include <cmath>

namespace mute {

namespace {

float Flat(const FVector3 &a, const FVector3 &b) { return std::hypot(a.x - b.x, a.z - b.z); }

bool Clear(const MissionSimulation &sim, const FVector3 &from, const FVector3 &to) {
	const FVector3 delta = to - from;
	const float d = delta.Length();
	physics::RayFilter solid;
	solid.bodies = false;
	return d < 0.1f || !sim.Physics().Raycast({from, delta / d}, d, solid);
}

} // namespace

void Bot::Notice(const MissionSimulation &sim, const PlayerView &me, float dt) {
	m_alarm = std::max(0.f, m_alarm - dt);
	m_threat.reset();
	const FVector3 eye = me.feet + FVector3{0.f, me.eyeHeight, 0.f};
	float best = 14.f;
	for (const MonsterView &m : sim.Monsters()) {
		const float d = m.feet.Distance(me.feet);
		if (d >= best || std::abs(m.feet.y - me.feet.y) > 2.f)
			continue;
		// Entendue à travers une cloison si elle est proche ; vue de plus loin.
		if (d > (m_plan == Plan::Hide ? 4.5f : 7.f) && !Clear(sim, eye, m.feet + FVector3{0.f, 1.f, 0.f}))
			continue;
		best = d;
		m_threat = m;
	}
	const bool hunted = m_threat && (m_threat->state == AIState::Chase || m_threat->state == AIState::Attack || m_threat->state == AIState::Scream);
	m_fright = hunted ? m_fright + dt : 0.f; // il lui faut un instant pour réagir
	if (m_fright > 0.35f)
		m_alarm = 3.5f;
}

bool Bot::Go(const MissionSimulation &sim, const PlayerView &me, const FVector3 &goal, float close, PlayerSimInput &out) {
	if (Flat(me.feet, goal) < close && std::abs(me.feet.y - goal.y) < 1.4f)
		return true;
	const NavGrid &nav = sim.Level().nav;
	if (m_repath <= 0.f || m_pathGoal.Distance(goal) > 0.8f) {
		m_repath = 2.f;
		m_pathGoal = goal;
		m_path = nav.FindPath(me.feet, goal);
		m_step = 0;
	}
	while (m_step < m_path.size() && Flat(me.feet, m_path[m_step]) < 0.32f)
		++m_step;
	if (m_step >= m_path.size())
		return true;
	const FVector3 at = m_path[m_step];
	m_yaw = std::atan2(-(at.x - me.feet.x), -(at.z - me.feet.z));
	m_pitch = 0.f;
	out.moveForward = 1.f;
	if (m_dodge > 0.f) // coincé contre un meuble ou un objet
		out.moveRight = m_dice.Chance(0.5f) ? 1.f : -1.f;
	// Porte fermée sur le chemin : il l'ouvre d'un appui.
	const Aim aim = sim.AimOf(m_player);
	if (aim.kind == Aim::Kind::Door && aim.distance < 1.6f && m_press <= 0.f)
		for (const DoorView &d : sim.Doors())
			if (d.id == aim.id && d.open < 0.05f && Flat(me.feet, d.door->center) < 1.7f) {
				out.flags |= net::kInputInteract;
				m_press = 0.5f;
			}
	return false;
}

void Bot::Choose(const MissionSimulation &sim, const PlayerView &me) {
	m_choose = 1.f;
	const LevelData &level = sim.Level();
	for (const PlayerView &p : sim.Players())
		if (p.downed && p.id != me.id && !m_threat && p.feet.Distance(me.feet) < 40.f) {
			m_plan = Plan::Revive;
			m_mate = p.id;
			return;
		}
	if (me.heldItem != 0) {
		m_plan = Plan::Return;
		return;
	}
	// Assez d'objets sur la plateforme, ou de quoi atteindre l'objectif : il presse le bouton.
	const PlatformView deck = sim.Platform();
	const net::MissionState &mission = sim.Mission();
	const auto sells = [&](int count) { return !deck.running && deck.count >= count && me.feet.Distance(level.extractionCenter) < 14.f; };
	if (sells(3) || (mission.phase == net::kPhaseDeployed && mission.collected + deck.value >= mission.quota && sells(1))) {
		m_plan = Plan::Sell;
		return;
	}
	if (mission.phase == net::kPhaseExtraction) {
		m_plan = Plan::Return;
		return;
	}
	m_plan = Plan::Loot;
	if (const auto current = sim.Item(m_item); current && current->state == net::kItemWorld && !level.InExtraction(current->center))
		return;
	m_item = 0;
	float best = -1e9f;
	for (const ItemView &i : sim.Items()) {
		if (const int room = level.RoomAt(i.center); IsTool(i.kind) || (room >= 0 && level.rooms[size_t(room)].annex != 0))
			continue; // il ne répare rien : ce que ferme une panne est hors de sa portée
		if (i.state != net::kItemWorld || ItemDef(i.kind).massKg > sim.ActiveRules()[Rule::Carry] || level.InExtraction(i.center) || std::find(m_ignored.begin(), m_ignored.end(), i.id) != m_ignored.end())
			continue;
		const float score = float(i.value) * 0.012f - i.center.Distance(me.feet) - 9.f * std::abs(i.center.y - me.feet.y) / 3.f + m_dice.Range(0.f, 14.f);
		if (score > best) {
			best = score;
			m_item = i.id;
		}
	}
	if (m_item == 0)
		m_plan = sells(1) ? Plan::Sell : Plan::Return;
}

PlayerSimInput Bot::Think(const MissionSimulation &sim, float dt) {
	PlayerSimInput out;
	const auto view = sim.Player(m_player);
	if (!view || view->downed)
		return out;
	const PlayerView &me = *view;
	const LevelData &level = sim.Level();
	m_choose -= dt;
	m_repath -= dt;
	m_press -= dt;
	m_dodge -= dt;
	Notice(sim, me, dt);

	const bool moving = std::hypot(me.velocity.x, me.velocity.z) > 0.4f;
	const bool dark = m_threat && m_threat->species == Species::Moth;
	bool lamp = !dark;
	if (m_alarm > 0.f && m_threat && m_plan != Plan::Hide) {
		if (m_threat->species == Species::Shade && m_threat->feet.Distance(me.feet) < 9.f) {
			// Face à Shade, on tient bon et on l'éclaire.
			const FVector3 to = m_threat->feet - me.feet;
			out.yaw = m_yaw = std::atan2(-to.x, -to.z);
			out.moveForward = -0.7f;
			out.flags |= net::kInputLamp;
			return out;
		}
		// Une cachette proche, hors de vue ; sinon le camion.
		m_plan = Plan::Flee;
		m_goal = level.extractionCenter;
		float best = 11.f;
		for (const math::FAABB &spot : level.hideSpots) {
			const FVector3 c{(spot.min.x + spot.max.x) * 0.5f, spot.min.y, (spot.min.z + spot.max.z) * 0.5f};
			const float d = c.Distance(me.feet);
			if (d < best && c.Distance(m_threat->feet) > d + 1.f && !Clear(sim, m_threat->feet + FVector3{0.f, 1.2f, 0.f}, c + FVector3{0.f, 0.4f, 0.f})) {
				best = d;
				m_goal = c;
			}
		}
	} else if (m_plan != Plan::Hide && (m_choose <= 0.f || m_plan == Plan::Flee)) {
		Choose(sim, me);
	}

	switch (m_plan) {
	case Plan::Flee:
		out.flags |= net::kInputSprint;
		lamp = lamp && m_goal.Distance(me.feet) > 4.f;
		if (Go(sim, me, m_goal, 0.7f, out)) {
			m_plan = level.InExtraction(me.feet) ? Plan::Return : Plan::Hide;
			m_hide = 9.f;
		}
		break;
	case Plan::Hide: {
		// Replié, lampe éteinte, jusqu'au départ de la créature.
		lamp = false;
		out.flags |= net::kInputCrouch;
		const FVector3 to{m_goal.x - me.feet.x, 0.f, m_goal.z - me.feet.z};
		if (to.Length() > 0.15f) {
			m_yaw = std::atan2(-to.x, -to.z);
			out.moveForward = std::min(1.f, to.Length() * 2.f);
		}
		m_hide = m_threat ? std::max(m_hide, 4.f) : m_hide;
		if ((m_hide -= dt) <= 0.f || me.health < 1.f) {
			m_plan = Plan::Loot;
			m_alarm = 0.f;
		}
		break;
	}
	case Plan::Revive: {
		const auto mate = sim.Player(m_mate);
		if (!mate || !mate->downed) {
			m_choose = 0.f;
			m_plan = Plan::Loot;
			break;
		}
		if (me.heldItem != 0 && m_press <= 0.f) {
			out.flags |= net::kInputInteract;
			m_press = 0.5f;
		} else if (Go(sim, me, mate->feet, 1.5f, out)) {
			const FVector3 to = mate->feet + FVector3{0.f, 0.3f, 0.f} - me.feet - FVector3{0.f, me.eyeHeight, 0.f};
			m_yaw = std::atan2(-to.x, -to.z);
			m_pitch = std::atan2(to.y, std::hypot(to.x, to.z));
			out.moveForward = 0.f;
			out.flags |= net::kInputInteract;
		}
		break;
	}
	case Plan::Return:
		if (Go(sim, me, level.extractionCenter, 0.9f, out)) {
			m_pitch = -0.9f;
			if (me.heldItem != 0 && m_press <= 0.f) {
				out.flags |= net::kInputInteract;
				m_press = 0.6f;
				m_choose = 0.7f;
			} else if (m_threat && m_threat->feet.Distance(me.feet) < 11.f) {
				m_choose = std::max(m_choose, 0.5f); // à l'abri, il attend qu'elle s'éloigne
			}
		}
		break;
	case Plan::Sell: {
		const FVector3 inward = level.extractionCenter - level.console, post = level.console + inward * (0.75f / std::max(0.1f, std::hypot(inward.x, inward.z)));
		if (Go(sim, me, level.nav.Nearest(post, 1.5f), 0.45f, out) || Flat(me.feet, level.console) < 0.9f) {
			const FVector3 to = level.console + FVector3{0.f, 0.95f, 0.f} - me.feet - FVector3{0.f, me.eyeHeight, 0.f};
			m_yaw = std::atan2(-to.x, -to.z);
			m_pitch = std::atan2(to.y, std::hypot(to.x, to.z));
			out.moveForward = 0.f;
			if (sim.AimOf(m_player).kind == Aim::Kind::Button && m_press <= 0.f) {
				out.flags |= net::kInputInteract;
				m_press = 0.6f;
				m_choose = 0.3f;
			}
		}
		break;
	}
	case Plan::Loot: {
		const auto item = sim.Item(m_item);
		if (!item) {
			m_choose = 0.f;
			break;
		}
		const FVector3 floor{item->center.x, level.nav.Nearest(item->center, 2.f).y, item->center.z};
		if (Go(sim, me, level.nav.Nearest(floor, 2.5f), 0.5f, out) || Flat(me.feet, item->center) < 1.1f) {
			const FVector3 to = item->center - me.feet - FVector3{0.f, me.eyeHeight, 0.f};
			m_yaw = std::atan2(-to.x, -to.z);
			m_pitch = std::atan2(to.y, std::hypot(to.x, to.z));
			out.moveForward = 0.f;
			m_stuck += dt;
			const Aim aim = sim.AimOf(m_player);
			if (aim.kind == Aim::Kind::Item && m_press <= 0.f) {
				out.flags |= net::kInputInteract;
				m_press = 0.5f;
				m_choose = 0.3f;
			}
			if (m_stuck > 3.f) { // hors d'atteinte (gravats, objet tombé) : un autre
				m_ignored.push_back(m_item);
				m_item = 0;
				m_stuck = 0.f;
			}
		}
		break;
	}
	}
	if (out.moveForward > 0.5f && !moving) {
		m_stuck += dt;
		if (m_stuck > 1.2f) {
			m_dodge = 0.5f;
			m_repath = 0.f;
			m_stuck = m_plan == Plan::Loot ? m_stuck : 0.f;
		}
		if (m_stuck > 6.f && m_item != 0) {
			m_ignored.push_back(m_item);
			m_item = 0;
			m_stuck = 0.f;
			m_choose = 0.f;
		}
	} else if (moving) {
		m_stuck = 0.f;
	}
	// Une créature rôde sans l'avoir repéré : il avance accroupi, lampe éteinte.
	if (m_threat && m_alarm <= 0.f && m_plan != Plan::Hide && m_threat->feet.Distance(me.feet) < 8.f && m_threat->state != AIState::Chase) {
		out.flags |= net::kInputCrouch;
		lamp = lamp && m_threat->species == Species::Shade;
	}
	if (lamp)
		out.flags |= net::kInputLamp;
	out.yaw = m_yaw;
	out.pitch = m_pitch;
	return out;
}

std::string Bot::Describe() const {
	static constexpr const char *kPlans[] = {"loot", "return", "flee", "hide", "revive", "sell"};
	return std::string(kPlans[size_t(m_plan)]) + " item " + std::to_string(m_item) + (m_threat ? std::string(" ! ") + SpeciesDef(m_threat->species).id : "") +
		   (m_step < m_path.size() ? " -> (" + std::to_string(m_path[m_step].x) + " " + std::to_string(m_path[m_step].y) + " " + std::to_string(m_path[m_step].z) + ")" : " .");
}

SimulationReport SimulateMission(const MissionSetup &setup, int players) {
	MissionSimulation sim;
	sim.Reset(setup, GameMode::Solo);
	std::vector<Bot> bots;
	for (int i = 1; i <= players; ++i) {
		(void)sim.AddPlayer(uint16_t(i), "bot-" + std::to_string(i));
		bots.emplace_back(uint16_t(i), uint64_t(setup.seed) * 31u + uint64_t(i));
	}
	sim.BeginMission();
	SimulationReport r;
	r.quota = sim.Mission().quota;
	float calm = 0.f;
	int steps = 0;
	for (; !sim.MissionEnded() && steps < 60 * 60 * 40; ++steps) {
		if (steps % 3 == 0) // vingt décisions par seconde suffisent
			for (size_t i = 0; i < bots.size(); ++i)
				sim.SetPlayerInput(uint16_t(i + 1), bots[i].Think(sim, 3.f * kSimDt));
		sim.Step(kSimDt);
		for (const SimEvent &ev : sim.TakeEvents()) {
			r.downs += ev.type == SimEvent::Type::Downed;
			r.hunts += ev.type == SimEvent::Type::Alert;
			r.screams += ev.type == SimEvent::Type::Scream;
		}
		const float tension = sim.Mission().tension;
		r.tension += tension;
		calm = tension < 0.1f ? calm + kSimDt : 0.f;
		r.longestCalm = std::max(r.longestCalm, calm);
	}
	r.success = sim.Mission().phase == net::kPhaseSuccess;
	r.seconds = sim.Mission().elapsedSeconds;
	r.collected = sim.Mission().collected;
	r.broken = sim.Mission().brokenItems;
	r.monsters = int(sim.Monsters().size());
	r.tension /= float(std::max(1, steps));
	return r;
}

} // namespace mute
