// Créatures : perceptions, déplacement sur la grille, coups, et ordres du directeur.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kThinkEvery = 0.1f; ///< perceptions dix fois par seconde
constexpr float kNear = 1.1f;		///< à cette distance, aucune cachette ne tient
constexpr float kSafeSpawn = 20.f;	///< chemin minimal entre une entrée et un robot (m)
constexpr float kApart = 11.f;		///< une ronde ordinaire ne vise pas plus près d'un robot (m)
constexpr float kVigilReach = 16.f;	///< elle se lasse à cette distance d'un robot qui ne donne plus signe de vie (m)
constexpr float kFarAway = 40.f;	///< durée pendant laquelle elle garde ensuite ses distances (s)
constexpr float kNeverSeen = -600.f;
constexpr float kLampReach = 15.f;	///< portée de la lampe d'origine (m)

float EarHeight(const SpeciesDefinition &def) { return def.half.y * 1.75f; }

} // namespace

bool MissionSimulation::Impl::ClearSight(const FVector3 &from, const FVector3 &to) const {
	const FVector3 delta = to - from;
	const float d = delta.Length();
	if (d < 0.05f)
		return true;
	physics::RayFilter solid;
	solid.bodies = false;
	const auto hit = physics.Raycast({from, delta / d}, d, solid);
	return !hit || hit->distance > d - 0.12f;
}

float MissionSimulation::Impl::Exposure(const PlayerC &p, const FVector3 &feet) const {
	const int room = level.RoomAt(feet);
	const float light = room >= 0 ? level.rooms[size_t(room)].light : 0.1f;
	return std::clamp(light + ((p.flags & net::kPlayerLamp) != 0 ? 0.6f * rules[Rule::Light] : 0.f), 0.f, 1.f);
}

bool MissionSimulation::Impl::Sheltered(const FVector3 &feet, float margin) const { return rules[Rule::Shelter] > 0.5f && level.InExtraction(feet, margin); }

bool MissionSimulation::Impl::Concealed(const PlayerC &p, const FVector3 &feet) const {
	if (p.health <= 0.f || (p.flags & net::kPlayerLamp) != 0)
		return false;
	return p.nook >= 0 ? containers[size_t(p.nook)].open < 0.5f : p.crouching && level.Hidden(feet);
}

uint16_t MissionSimulation::Impl::SpawnMonster(Species species, const FVector3 &feet, uint16_t forced) {
	const SpeciesDefinition &def = Def(species);
	const uint16_t id = forced != 0 ? forced : nextMonster++;
	physics::Body body;
	body.center = feet + FVector3{0.f, def.half.y + 0.03f, 0.f};
	const bool giant = species == Species::Serpent || species == Species::FleshMass;
	body.half = species == Species::FleshHead ? FVector3{0.2f, def.half.y, 0.2f}
				: giant ? FVector3{def.half.x, def.half.y, def.half.z} : FVector3{std::min(def.half.x, 0.3f), def.half.y, std::min(def.half.z, 0.3f)}; // les petites espèces passent les portes
	body.mass = species == Species::Serpent ? 380.f : species == Species::FleshMass ? 260.f : species == Species::FleshHead ? 14.f : 90.f;
	body.bounce = 0.f;
	body.friction = giant ? 0.7f : 0.6f;
	body.stepHeight = giant ? 0.5f : 0.36f;
	body.dynamic = !Client();
	body.user = kMonsterUser + id;
	body.ignoreUser = kCartUser; // elle passe outre : un chariot ne bouche pas un couloir
	MonsterC m;
	m.id = id;
	m.brain = MonsterBrain(species);
	m.brain.SetGoal(feet);
	m.arrived = true;
	m.growl = dice.Range(1.f, def.growlEvery);
	m.think = dice.Range(0.f, kThinkEvery);
	m.visits.assign(level.rooms.size(), kNeverSeen);
	m.patience = dice.Range(8.f, 14.f);
	m.rest = dice.Range(0.5f, 3.f);
	if (species == Species::FleshMass) {
		m.heads = 6;
		m.headTimer = 3.f;
	} else if (species == Species::FleshHead) {
		m.fuse = 3.4f;
		m.brain.Mirror(AIState::Chase, 0, 1.f, feet);
	}
	monsters[id] = ecs.Spawn(TransformC{feet, feet, 0.f, 0.f}, BodyC{physics.AddBody(body)}, std::move(m));
	return id;
}

void MissionSimulation::Impl::RemoveMonster(uint16_t id) {
	const auto it = monsters.find(id);
	if (it == monsters.end())
		return;
	physics.RemoveBody(ecs.Get<BodyC>(it->second)->id);
	ecs.Despawn(it->second);
	monsters.erase(it);
}

// ── Perceptions ──────────────────────────────────────────────────────────────

void MissionSimulation::Impl::Sense(MonsterC &m, const FVector3 &feet) {
	const SpeciesDefinition &def = Def(m.brain.Kind());
	Senses in;
	in.self = feet;
	const FVector3 ear = feet + FVector3{0.f, EarHeight(def), 0.f};

	// Ouïe : les machines couvrent les bruits plus faibles qu'elles.
	if ((m.sinceMask += kThinkEvery) > 1.f) { // ce fond varie lentement : une mesure par seconde suffit
		m.sinceMask = 0.f;
		m.mask = field.KindDbAt(ear, audio::NoiseSourceKind::Machine) - 8.f;
	}
	const float threshold = std::max(def.hearingDb, m.mask);
	const float voice = rules[Rule::Voice] > 0.f ? 20.f * std::log10(rules[Rule::Voice]) : -200.f;
	for (const Noise &n : noises) {
		const audio::AcousticSource *source = field.FindSource(n.source);
		if (!source || (source->kind == audio::NoiseSourceKind::Enemy && source->levelDb < 95.f))
			continue; // entre elles, seul le cri d'alerte compte
		const float d = std::max(1.f, source->position.Distance(ear)), shift = source->kind == audio::NoiseSourceKind::Voice ? voice : 0.f;
		if (source->levelDb + shift - 20.f * std::log10(d) < std::max(threshold, in.heardDb))
			continue; // trop loin même sans obstacle : inutile de sonder les murs
		const float db = field.Probe(*source, ear).effectiveDb + shift;
		if (db >= threshold && db > in.heardDb && FlatDistance(source->position, feet) > 0.6f) {
			in.heard = true;
			in.heardDb = db;
			in.heardAt = source->position;
			// Un robot à l'abri ou hors service s'entend, mais n'est pas une proie : elle va seulement voir.
			const PlayerC *author = Of<PlayerC>(players, n.player);
			in.heardPlayer = author && author->health > 0.f && !Sheltered(Of<TransformC>(players, n.player)->position) ? n.player : uint16_t(0);
		}
	}

	int hunting = 0;
	Each<MonsterC>(monsters, [&](uint16_t, TransformC &, physics::Body &, MonsterC &o) { hunting += o.brain.Hunting() && o.id != m.id && o.brain.Kind() != Species::FleshHead; });
	in.mayChase = hunting < rules.Int(Rule::Hunters);

	const FVector3 forward = ForwardXZ(m.yaw);
	const int room = level.RoomAt(feet);
	if (def.fearsLight && def.lightRange > 0.f && room >= 0 && level.rooms[size_t(room)].light > 0.6f) {
		in.glare = 0.7f;
		in.glareFrom = level.rooms[size_t(room)].box.Center();
	}
	const float beam = rules.Of(RobotTrait::Lamp) / kLampReach; // une lampe forte se voit de plus loin
	Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &body, PlayerC &p) {
		if (p.health <= 0.f)
			return;
		const bool shelter = Sheltered(t.position); // à l'abri, il n'est ni une proie ni un appât
		// Caché dans un meuble, c'est à sa porte qu'on le cherche et qu'on le surprend.
		const FVector3 at = Doorstep(p, t.position), eye = EyeOf(p, t.position), chest = t.position + FVector3{0.f, EyeHeight(p) * 0.6f, 0.f};
		const FVector3 to = eye - ear;
		const float d = to.Length();
		const bool target = !shelter && id == m.brain.Target();
		// Une cachette ne trompe pas celle qui vient de vous y voir entrer.
		const bool booth = p.nook >= 0 && size_t(p.nook) < containers.size() && Furniture(size_t(p.nook)).kind == PropKind::PhoneBooth;
		const bool searched = m.probe == id && d < 1.9f && !booth; // elle ouvre, ou se penche dessous ; la cabine fermée tient
		const bool hidden = Concealed(p, t.position) && (d > kNear || p.nook >= 0) && !searched && !(target && m.brain.Hunting() && m.brain.Blind() < 1.f);
		const bool clear = d < 40.f && (ClearSight(ear, eye) || (!p.crouching && ClearSight(ear, chest)));
		if (target) {
			in.targetAlive = true;
			in.targetAt = at;
			if (clear && !hidden && std::abs(at.y - feet.y) < 1.4f)
				in.targetDistance = FlatDistance(feet, at);
		}
		if (!clear)
			return;
		const bool lamp = (p.flags & net::kPlayerLamp) != 0;
		if (lamp && !shelter && !def.fearsLight && d < def.lightRange * beam && (!in.lamp || d < FlatDistance(in.lampAt, feet))) {
			in.lamp = true;
			in.lampAt = at;
			in.lampPlayer = id;
		}
		if (lamp && def.fearsLight && d < def.lightRange * beam && LookDirection(t.yaw, t.pitch).Dot(to / -d) > 0.94f) {
			in.glare = 1.f;
			in.glareFrom = eye;
		}
		if (def.sight <= 0.f || hidden || shelter)
			return;
		const float light = def.darkSight + (1.f - def.darkSight) * Exposure(p, t.position);
		// Le mouvement trahit : immobile, on ne se voit que de près.
		const float moving = std::min(1.f, std::hypot(body.velocity.x, body.velocity.z) / rules.Of(RobotTrait::Speed));
		const float range = def.sight * light * (p.crouching ? 0.65f : 1.f) * (p.sprinting ? 1.15f : 0.7f + 0.3f * moving);
		if (d > range || (d > 2.f && forward.Dot(to / d) < def.sightCos))
			return;
		const float visibility = 1.f / (0.3f + 2.f * std::pow(d / range, 1.5f));
		if (visibility > in.visibility) {
			in.visibility = visibility;
			in.seenPlayer = id;
			in.seenAt = at;
			in.seenDistance = d;
		}
	});
	m.senses = in;
}

// ── Déplacement ──────────────────────────────────────────────────────────────

bool MissionSimulation::Impl::CloseToPlayers(const FVector3 &point, float distance) const {
	bool close = false;
	Each<PlayerC>(players, [&](uint16_t, const TransformC &t, const physics::Body &, const PlayerC &) { close = close || (FlatDistance(t.position, point) < distance && std::abs(t.position.y - point.y) < 2.f); });
	return close;
}

float MissionSimulation::Impl::PathToPlayers(const FVector3 &from, float most) const {
	float best = most;
	Each<PlayerC>(players, [&](uint16_t, const TransformC &t, const physics::Body &, const PlayerC &) {
		if (t.position.Distance(from) >= best)
			return;
		if (const float path = level.nav.PathLength(from, t.position); path >= 0.f)
			best = std::min(best, path);
	});
	return best;
}

float MissionSimulation::Impl::ToPlayers(const FVector3 &from) const {
	float best = 1e9f;
	Each<PlayerC>(players, [&](uint16_t, const TransformC &t, const physics::Body &, const PlayerC &) {
		best = std::min(best, FlatDistance(t.position, from) + 3.f * std::abs(t.position.y - from.y)); // un étage vaut une dizaine de mètres
	});
	return best;
}

FVector3 MissionSimulation::Impl::NextRound(MonsterC &m, const FVector3 &from) {
	std::vector<std::pair<float, size_t>> order;
	for (size_t i = 0; i < level.rooms.size(); ++i) {
		const Room &r = level.rooms[i];
		if (r.kind == RoomKind::Stairs || r.kind == RoomKind::Bay || i >= m.visits.size())
			continue;
		const FVector3 c = r.box.Center();
		float score = 0.1f * std::min(clock - m.visits[i], 400.f) - 0.6f * FlatDistance(c, from) - 3.f * std::abs(r.box.min.y - from.y) + dice.Range(0.f, 10.f);
		Each<MonsterC>(monsters, [&](uint16_t, const TransformC &, const physics::Body &, const MonsterC &o) {
			if (o.id != m.id && r.Contains(o.brain.Goal()))
				score -= 15.f; // chacune son secteur
		});
		order.push_back({score, i});
	}
	std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
	const float apart = m.away > 0.f ? kSafeSpawn : kApart;
	int searched = 0;
	for (size_t k = 0; k < order.size() && searched < 6; ++k) {
		const math::FAABB &b = level.rooms[order[k].second].box;
		const FVector3 p = level.nav.Nearest({dice.Range(b.min.x + 0.7f, b.max.x - 0.7f), b.min.y, dice.Range(b.min.z + 0.7f, b.max.z - 0.7f)}, 3.f);
		if (level.nav.Walkable(p) && FlatDistance(p, from) > 2.5f && ToPlayers(p) > apart) {
			if (!level.nav.FindPath(from, p).empty())
				return p;
			++searched;
			m.visits[order[k].second] = clock; // murée par des gravats : elle n'y revient pas de sitôt
		}
	}
	return PatrolPoint(from, false);
}

std::optional<FVector3> MissionSimulation::Impl::FarPoint(const FVector3 &from) {
	const float now = ToPlayers(from);
	std::vector<std::pair<float, FVector3>> order;
	for (const Room &r : level.rooms) {
		if (r.kind == RoomKind::Stairs || r.kind == RoomKind::Bay)
			continue;
		const FVector3 p = level.nav.Nearest(FVector3{r.box.Center().x, r.box.min.y, r.box.Center().z} + FVector3{dice.Range(-1.f, 1.f), 0.f, dice.Range(-1.f, 1.f)}, 3.f);
		if (const float d = ToPlayers(p); level.nav.Walkable(p) && d > now + 3.f)
			order.push_back({std::min(d, 38.f) - 0.25f * FlatDistance(p, from) + dice.Range(0.f, 6.f), p});
	}
	std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
	std::optional<FVector3> fallback;
	for (size_t k = 0; k < std::min<size_t>(order.size(), 8); ++k) {
		const std::vector<FVector3> path = level.nav.FindPath(from, order[k].second);
		if (path.empty())
			continue;
		bool clear = true;
		FVector3 a = from;
		for (const FVector3 &b : path) {
			const int steps = 1 + int(a.Distance(b));
			for (int i = 1; i <= steps && clear; ++i) // on ne quitte pas quelqu'un en lui marchant dessus
				clear = ToPlayers(a + (b - a) * (float(i) / float(steps))) > std::min(3.f, now - 0.5f);
			a = b;
		}
		if (clear)
			return order[k].second;
		if (!fallback)
			fallback = order[k].second;
	}
	return fallback;
}

FVector3 MissionSimulation::Impl::PatrolPoint(const FVector3 &from, bool nearPlayers) {
	if (nearPlayers && !players.empty()) {
		auto it = players.begin();
		std::advance(it, dice.Int(0, int(players.size()) - 1));
		const FVector3 at = ecs.Get<TransformC>(it->second)->position;
		for (int i = 0; i < 12; ++i) {
			const float a = dice.Range(0.f, 2.f * kPi), r = dice.Range(9.f, 16.f); // à portée d'oreille, pas sur eux
			const FVector3 p = level.nav.Nearest(at + FVector3{std::cos(a) * r, 0.f, std::sin(a) * r}, 2.f);
			if (level.nav.Walkable(p))
				return p;
		}
	}
	// Une pièce au hasard, de préférence au même étage, à l'écart des robots.
	FVector3 best = from;
	for (int i = 0; i < 8 && !level.rooms.empty(); ++i) {
		const Room &r = level.rooms[size_t(dice.Int(0, int(level.rooms.size()) - 1))];
		if (r.kind == RoomKind::Stairs || r.kind == RoomKind::Bay)
			continue;
		const FVector3 p = level.nav.Nearest({dice.Range(r.box.min.x + 0.7f, r.box.max.x - 0.7f), r.box.min.y, dice.Range(r.box.min.z + 0.7f, r.box.max.z - 0.7f)}, 3.f);
		if (!level.nav.Walkable(p) || FlatDistance(p, from) < 4.f || CloseToPlayers(p, kApart))
			continue;
		best = p;
		if (std::abs(p.y - from.y) < 1.f || dice.Chance(0.25f))
			break;
	}
	return best;
}

void MissionSimulation::Impl::Walk(MonsterC &m, TransformC &t, physics::Body &body, const Intent &intent, float dt) {
	const FVector3 feet = t.position;
	FVector3 wish{};
	m.repath -= dt;
	m.arrived = false;
	if (intent.move && intent.speed > 0.f) {
		if (m.repath <= 0.f || m.pathGoal.Distance(intent.goal) > 1.f) {
			m.path = level.nav.FindPath(feet, intent.goal);
			m.step = 0;
			const uint16_t door = m.barred ? m.barrier.door : uint16_t(0);
			// Aucun passage : elle va jusqu'à ce qui le barre, meuble ou porte bloquée.
			m.barred = m.path.empty() && m.brain.State() != AIState::Patrol && m.brain.State() != AIState::Retreat;
			if (m.barred) {
				m.path = level.nav.Approach(feet, intent.goal, m.barrier);
				m.barred = !m.path.empty();
				if (m.barrier.door != door)
					m.bangs = 0;
			}
			m.pathGoal = intent.goal;
			m.repath = m.brain.Hunting() ? 0.35f : 1.2f;
		}
		while (m.step < m.path.size() && FlatDistance(feet, m.path[m.step]) < 0.3f && std::abs(feet.y - m.path[m.step].y) < 0.9f)
			++m.step;
		if (m.step < m.path.size()) {
			const FVector3 to = m.path[m.step] - feet;
			const float len = std::max(0.01f, std::hypot(to.x, to.z));
			wish = FVector3{to.x / len, 0.f, to.z / len} * intent.speed;
		} else {
			// Au bout du chemin, elle finit à vue si la proie est juste là.
			const FVector3 to = intent.goal - feet;
			const float len = std::hypot(to.x, to.z);
			if (m.barred && FlatDistance(m.barrier.at, feet) < 1.7f && (m.brain.Hunting() || m.bangs < 3))
				Batter(m, feet, dt);
			else if (m.brain.Hunting() && len > 0.5f && len < 1.6f)
				wish = FVector3{to.x / len, 0.f, to.z / len} * intent.speed;
			else
				m.arrived = true;
		}
		// Portes : elle les pousse, et patiente le temps qu'elles s'ouvrent.
		for (size_t i = 0; i < doors.size() && wish.LengthSq() > 0.f; ++i) {
			const FVector3 to = level.doors[i].center - feet;
			const float d = std::hypot(to.x, to.z);
			if (d > 1.15f || std::abs(to.y) > 1.f || doors[i].open > 0.6f || (d > 0.4f && to.Dot(wish) < 0.35f * d * intent.speed))
				continue;
			if (Locked(level.doors[i]) || (!doors[i].opening && Obstacle(i) >= 0))
				continue; // bloquée : elle passera ailleurs
			UseDoor(i, true, false, m.brain.Hunting(), 0);
			wish = {};
		}
		// Coincée (objet, autre créature) : nouveau chemin, puis abandon.
		const float advance = std::hypot(body.velocity.x, body.velocity.z);
		m.stuck = wish.LengthSq() > 0.1f && advance < 0.25f * intent.speed ? m.stuck + dt : 0.f;
		// Accrochée au montant d'une porte ou au coin d'un meuble : un pas de côté, là où la voie est libre.
		if (m.stuck > 0.4f && m.dodging <= 0.f) {
			const FVector3 dir = wish / wish.Length(), side{-dir.z, 0.f, dir.x};
			for (const float off : {0.12f, -0.12f, 0.25f, -0.25f, 0.4f, -0.4f}) {
				physics::Body tried = body;
				tried.center += side * off + dir * 0.3f + FVector3{0.f, 0.25f, 0.f};
				if (physics.Blocked(tried, Of<BodyC>(monsters, m.id)->id))
					continue;
				m.dodge = side * (off > 0.f ? 1.f : -1.f);
				m.dodging = std::abs(off) / intent.speed + 0.2f;
				break;
			}
		}
		if ((m.dodging -= dt) > 0.f && wish.LengthSq() > 0.f)
			wish = (m.dodge * 0.9f + wish / wish.Length() * 0.3f) * intent.speed;
		if (m.stuck > 1.5f && m.repath > 0.2f)
			m.repath = 0.f;
		if (m.stuck > 4.f) {
			m.stuck = 0.f;
			m.arrived = true;
		}
	}
	// Le camion est un refuge : aucune n'y pose le pied, même lancée.
	if (rules[Rule::Shelter] > 0.5f && wish.LengthSq() > 0.f) {
		const FVector3 dir = wish / wish.Length(), in = level.extractionCenter - feet;
		if (level.InExtraction(feet + dir * 0.7f, 0.6f) && dir.Dot({in.x, 0.f, in.z}) > 0.f) {
			wish = {};
			m.arrived = true;
		}
	}
	FVector3 look = wish;
	if (intent.face)
		look = {intent.toward.x - feet.x, 0.f, intent.toward.z - feet.z};
	if (look.LengthSq() > 0.01f) {
		const float turn = WrapAngle(std::atan2(-look.x, -look.z) - m.yaw);
		m.yaw = WrapAngle(m.yaw + std::clamp(turn, -5.5f * dt, 5.5f * dt));
		wish *= std::max(0.25f, std::cos(turn)); // elle ralentit pour tourner
	}
	const float k = std::min(1.f, dt * 9.f);
	body.velocity.x += (wish.x - body.velocity.x) * k;
	body.velocity.z += (wish.z - body.velocity.z) * k;
	m.speed = std::hypot(body.velocity.x, body.velocity.z);
	t.yaw = m.yaw;
}

/// Devant une porte bloquée ou un meuble en travers, elle cogne : il tient, mais tout l'étage l'entend.
void MissionSimulation::Impl::Batter(MonsterC &m, const FVector3 &feet, float dt) {
	const FVector3 to = m.barrier.at - feet;
	const float turn = WrapAngle(std::atan2(-to.x, -to.z) - m.yaw);
	m.yaw = WrapAngle(m.yaw + std::clamp(turn, -5.f * dt, 5.f * dt));
	if ((m.bang -= dt) > 0.f)
		return;
	m.bang = dice.Range(0.7f, 1.5f) * (m.brain.Hunting() ? 1.f : 1.6f);
	++m.bangs;
	if (m.barrier.door != 0) {
		for (size_t i = 0; i < doors.size(); ++i)
			if (const Door &d = level.doors[i]; d.id == m.barrier.door) {
				const FVector3 at = d.center + FVector3{0.f, 1.2f, 0.f};
				MakeNoise(audio::NoiseSourceKind::Enemy, at, 72.f, 0.4f, 2500.f, 0);
				SimEvent &ev = Emit(SimEvent::Type::DoorStuck, at, 72.f);
				ev.subject = d.id;
				if (const int prop = Obstacle(i); prop >= 0)
					ev.kind = uint8_t(level.props[size_t(prop)].kind);
				ev.detail = uint8_t(d.surface == Surface::Steel ? SurfaceMaterial::Metal : SurfaceMaterial::Wood);
			}
		return;
	}
	size_t hit = level.props.size();
	float best = 2.5f;
	for (size_t i = 0; i < level.props.size(); ++i)
		if (const float d = FlatDistance(level.props[i].position, m.barrier.at); Movable(level.props[i].kind) && d < best && std::abs(level.props[i].position.y - feet.y) < 1.5f) {
			best = d;
			hit = i;
		}
	if (hit < level.props.size())
		TellProp(SimEvent::Type::PropKnock, hit, 68.f, 0.35f, 0);
}

void MissionSimulation::Impl::UpdateMonsters(float dt) {
	// Signe de vie d'un robot : bouger, parler, éclairer, faire du bruit.
	Each<PlayerC>(players, [&](uint16_t, TransformC &, physics::Body &body, PlayerC &p) {
		const bool sign = p.health > 0.f && (std::hypot(body.velocity.x, body.velocity.z) > 0.3f || (p.flags & (net::kPlayerLamp | net::kPlayerSpeaking)) != 0 || p.ownNoise > 15.f);
		p.still = sign ? 0.f : p.still + dt;
	});
	std::vector<uint16_t> removed;
	std::vector<FVector3> pendingHeads;
	for (const auto &[id, entity] : monsters) {
		TransformC &t = *ecs.Get<TransformC>(entity);
		MonsterC &m = *ecs.Get<MonsterC>(entity);
		physics::Body &body = physics.GetBody(ecs.Get<BodyC>(entity)->id);
		const SpeciesDefinition &def = Def(m.brain.Kind());
		t.position = body.center - FVector3{0.f, body.half.y, 0.f};
		if (def.kind == Species::FleshHead) { // tête détachée : file droit sur le robot le plus proche puis éclate
			m.fuse -= dt;
			uint16_t prey = 0;
			FVector3 goal = t.position;
			float best = 1e9f;
			Each<PlayerC>(players, [&](uint16_t pid, TransformC &pt, physics::Body &, PlayerC &p) {
				if (p.health <= 0.f || Sheltered(pt.position))
					return;
				const float d = FlatDistance(pt.position, t.position) + 2.f * std::abs(pt.position.y - t.position.y);
				if (d < best) {
					best = d;
					prey = pid;
					goal = pt.position;
				}
			});
			Intent intent;
			if (prey != 0) {
				intent.move = true;
				intent.goal = goal;
				intent.speed = def.chaseSpeed;
				intent.face = true;
				intent.toward = goal;
			}
			Walk(m, t, body, intent, dt);
			m.stride += m.speed * dt;
			bool burst = m.fuse <= 0.f;
			Each<PlayerC>(players, [&](uint16_t, TransformC &pt, physics::Body &, PlayerC &p) {
				if (p.health > 0.f && !Sheltered(pt.position) && FlatDistance(pt.position, t.position) < 1.5f && std::abs(pt.position.y - t.position.y) < 1.6f)
					burst = true;
			});
			if (burst) {
				const FVector3 at = t.position + FVector3{0.f, 0.25f, 0.f};
				MakeNoise(audio::NoiseSourceKind::Enemy, at, 102.f, 0.8f, 5200.f, 0);
				SimEvent &ev = Emit(SimEvent::Type::FleshBurst, at, 100.f);
				ev.subject = id;
				ev.kind = uint8_t(Species::FleshHead);
				ev.value = 2.8f;
				Each<PlayerC>(players, [&](uint16_t pid, TransformC &pt, physics::Body &, PlayerC &p) {
					if (p.health <= 0.f || Sheltered(pt.position))
						return;
					const float d = FlatDistance(pt.position, t.position);
					if (d > 2.8f || std::abs(pt.position.y - t.position.y) > 2.f)
						return;
					const float damage = 32.f * (1.f - 0.45f * d / 2.8f);
					(void)Hurt(pid, damage, at);
				});
				removed.push_back(id);
			}
			continue;
		}
		if ((m.think -= dt) <= 0.f) {
			m.think += kThinkEvery;
			Sense(m, t.position);
		}
		m.senses.self = t.position;
		m.senses.arrived = m.arrived;
		m.away = std::max(0.f, m.away - dt);
		if (const int room = level.RoomAt(t.position); room >= 0 && size_t(room) < m.visits.size())
			m.visits[size_t(room)] = clock;
		if (def.kind == Species::FleshMass) {
			if (m.heads == 0) { // toutes ses têtes sont parties : la masse s'affaisse puis éclate
				if (m.fuse <= 0.f)
					m.fuse = 2.6f;
				if ((m.fuse -= dt) <= 0.f) {
					const FVector3 at = t.position + FVector3{0.f, def.half.y * 0.6f, 0.f};
					MakeNoise(audio::NoiseSourceKind::Enemy, at, 106.f, 1.f, 4200.f, 0);
					SimEvent &ev = Emit(SimEvent::Type::FleshBurst, at, 104.f);
					ev.subject = id;
					ev.kind = uint8_t(Species::FleshMass);
					ev.value = 3.4f;
					Each<PlayerC>(players, [&](uint16_t pid, TransformC &pt, physics::Body &, PlayerC &p) {
						if (p.health <= 0.f || Sheltered(pt.position))
							return;
						const float d = FlatDistance(pt.position, t.position);
						if (d <= 3.4f && std::abs(pt.position.y - t.position.y) < 2.2f)
							(void)Hurt(pid, 38.f, at);
					});
					removed.push_back(id);
					continue;
				}
			} else {
				m.headTimer -= dt;
				if (m.headTimer <= 0.f && m.brain.Hunting() && m.brain.Target() != 0) {
					int active = 0;
					Each<MonsterC>(monsters, [&](uint16_t, TransformC &, physics::Body &, MonsterC &o) { active += o.brain.Kind() == Species::FleshHead ? 1 : 0; });
					if (active < 3) {
						const TransformC *prey = Of<TransformC>(players, m.brain.Target());
						FVector3 dir = prey ? FVector3{prey->position.x - t.position.x, 0.f, prey->position.z - t.position.z} : ForwardXZ(m.yaw);
						const float dl = std::hypot(dir.x, dir.z);
						dir = dl > 0.05f ? dir / dl : ForwardXZ(m.yaw);
						const FVector3 side{-dir.z, 0.f, dir.x};
						FVector3 at = level.nav.Nearest(t.position + dir * 0.85f + side * (dice.Chance(0.5f) ? 0.4f : -0.4f), 2.f);
						if (!level.nav.Walkable(at) || FlatDistance(at, t.position) < 0.3f)
							at = level.nav.Nearest(t.position + dir * 0.7f, 2.f);
						pendingHeads.push_back(at);
						--m.heads;
						m.headTimer = 4.5f;
						SimEvent &ev = Emit(SimEvent::Type::Growl, t.position + FVector3{0.f, def.half.y, 0.f}, def.growlDb);
						ev.subject = id;
						ev.kind = uint8_t(Species::FleshMass);
						ev.player = m.brain.Target();
					}
				}
			}
		}
		// Plus rien à entendre ni à voir autour d'elle : elle se lasse, et va chercher ailleurs.
		if (m.brain.State() == AIState::Patrol || m.brain.State() == AIState::Search) {
			bool near = false, sign = false;
			Each<PlayerC>(players, [&](uint16_t, TransformC &pt, physics::Body &, PlayerC &p) {
				if (FlatDistance(pt.position, t.position) > kVigilReach || std::abs(pt.position.y - t.position.y) > 2.f)
					return;
				near = true;
				sign = sign || p.still < 0.5f;
			});
			m.quiet = !near || sign ? 0.f : m.quiet + dt;
			if (m.quiet > m.patience && m.away <= 0.f) {
				m.quiet = 0.f;
				m.patience = dice.Range(8.f, 14.f);
				if (const auto far = FarPoint(t.position)) {
					m.away = kFarAway;
					m.rest = dice.Range(1.5f, 4.f);
					m.repath = 0.f;
					m.arrived = m.senses.arrived = false;
					m.brain.MoveOn(*far);
				}
			}
		}
		// La lumière crue du camion les repousse toutes.
		if (m.brain.State() != AIState::Retreat && Sheltered(t.position, 3.5f)) {
			m.brain.Withdraw(PatrolPoint(t.position, false), 10.f);
			m.repath = 0.f;
		}
		// La cachette qu'elle fouille, ou celle où elle a vu entrer sa proie : elle en arrache la porte avant de frapper.
		const bool chasing = m.brain.Hunting() && m.brain.Target() != 0;
		if (const PlayerC *prey = Of<PlayerC>(players, chasing ? m.brain.Target() : m.probe);
			prey && prey->nook >= 0 && size_t(prey->nook) < containers.size() && Furniture(size_t(prey->nook)).kind != PropKind::PhoneBooth &&
			FlatDistance(Doorstep(*prey, {}), t.position) < (chasing ? def.reach + 0.3f : 1.1f))
			UseContainer(size_t(prey->nook), true, false, true, 0);
		const Intent intent = m.brain.Update(dt, m.senses, def);
		const auto tell = [&](SimEvent::Type type, float db) {
			SimEvent &ev = Emit(type, t.position + FVector3{0.f, def.half.y * 1.5f, 0.f}, db);
			ev.subject = id;
			ev.kind = uint8_t(def.kind);
			ev.player = m.brain.Target();
		};
		if (intent.wantsGoal) {
			if (m.brain.State() == AIState::Search) {
				// Elle fouille autour d'elle ; parfois, elle se penche sur la bonne cachette.
				const float a = dice.Range(0.f, 2.f * kPi), r = dice.Range(1.5f, 4.5f);
				FVector3 goal = level.nav.Nearest(t.position + FVector3{std::cos(a) * r, 0.f, std::sin(a) * r}, 3.f);
				m.probe = 0;
				Each<PlayerC>(players, [&](uint16_t pid, TransformC &pt, physics::Body &, PlayerC &p) {
					const bool booth = p.nook >= 0 && size_t(p.nook) < containers.size() && Furniture(size_t(p.nook)).kind == PropKind::PhoneBooth;
					const FVector3 at = Doorstep(p, pt.position);
					if (!booth && Concealed(p, pt.position) && at.Distance(t.position) < 4.5f && dice.Chance(rules[Rule::Finds] * 0.5f)) {
						goal = at;
						m.probe = pid;
					}
				});
				m.brain.SetGoal(goal);
				m.repath = 0.f;
			} else if (m.probe = 0; m.brain.State() == AIState::Retreat || (m.rest -= dt) <= 0.f) {
				// Ronde : une courte écoute à chaque étape, puis une autre pièce, jusqu'à avoir fait le tour du bâtiment.
				m.rest = dice.Range(0.8f, 2.6f);
				m.brain.SetGoal(m.away <= 0.f && dice.Chance(rules[Rule::Stalk]) ? PatrolPoint(t.position, true) : NextRound(m, t.position));
				m.repath = 0.f;
			}
		}
		if (intent.spotted)
			tell(SimEvent::Type::Alert, def.growlDb + 8.f);
		if (intent.screamed) {
			MakeNoise(audio::NoiseSourceKind::Enemy, t.position + FVector3{0.f, 1.8f, 0.f}, def.screamDb, 2.f, 9000.f, 0);
			tell(SimEvent::Type::Scream, def.screamDb);
		}
		if (intent.strike) {
			const uint16_t prey = m.brain.Target();
			// Crawler se retire en frappant : sa proie est celle de ses derniers sens.
			uint16_t victim = prey;
			if (victim == 0)
				Each<PlayerC>(players, [&](uint16_t pid, TransformC &pt, physics::Body &, PlayerC &p) {
					if (p.health > 0.f && FlatDistance(Doorstep(p, pt.position), m.senses.targetAt) < 0.5f)
						victim = pid;
				});
			tell(SimEvent::Type::Swing, 62.f);
			if (const TransformC *pt = Of<TransformC>(players, victim); pt && Sheltered(pt->position))
				victim = 0; // il a atteint le camion à temps
			if (victim != 0 && Hurt(victim, def.damage, t.position))
				Each<MonsterC>(monsters, [&](uint16_t, TransformC &ot, physics::Body &, MonsterC &o) {
					// Proie à terre : elles s'en vont, un coéquipier a une chance d'intervenir.
					if (o.brain.Target() == victim || o.id == id)
						o.brain.Withdraw(PatrolPoint(ot.position, false), 12.f);
				});
		}
		Walk(m, t, body, intent, dt);
		m.stride += m.speed * dt;
		if (m.stride > def.stride) {
			m.stride = 0.f;
			const float db = def.stepDb + (m.brain.Hunting() ? 5.f : 0.f) + (def.flies ? 0.f : 0.6f * FloorNoiseDb(level.FloorAt(t.position)));
			MakeNoise(audio::NoiseSourceKind::Enemy, t.position, db, 0.2f, 2000.f, 0);
			tell(SimEvent::Type::Footstep, db);
			events.back().player = 0;
			events.back().detail = uint8_t(level.FloorAt(t.position));
		}
		if ((m.growl -= dt) <= 0.f) {
			m.growl = def.growlEvery * dice.Range(0.6f, 1.4f) * (m.brain.Hunting() ? 0.45f : 1.f);
			// Au loin, le Howler hurle parfois pour lui-même ; ce cri-là n'alerte personne.
			const bool howl = def.screamDb > 0.f && !m.brain.Hunting() && dice.Chance(0.3f);
			const float db = howl ? 90.f : def.growlDb;
			MakeNoise(audio::NoiseSourceKind::Enemy, t.position + FVector3{0.f, def.half.y, 0.f}, db, howl ? 2.f : 1.f, 3000.f, 0);
			tell(howl ? SimEvent::Type::Scream : SimEvent::Type::Growl, db);
		}
	}
	for (const FVector3 &at : pendingHeads)
		(void)SpawnMonster(Species::FleshHead, at);
	for (const uint16_t id : removed)
		RemoveMonster(id);
}

// ── Directeur ────────────────────────────────────────────────────────────────

void MissionSimulation::Impl::Direct(float dt) {
	Director::Input in;
	in.players = int(players.size());
	in.monsters = int(monsters.size());
	in.elapsed = mission.elapsedSeconds;
	in.evacuating = mission.phase == net::kPhaseExtraction;
	Each<MonsterC>(monsters, [&](uint16_t, TransformC &mt, physics::Body &, MonsterC &m) {
		const float threat = Def(m.brain.Kind()).threat;
		Each<PlayerC>(players, [&](uint16_t id, TransformC &pt, physics::Body &, PlayerC &p) {
			if (p.health <= 0.f)
				return;
			const float d = FlatDistance(mt.position, pt.position);
			float pressure = std::clamp(1.f - d / 16.f, 0.f, 1.f) * 0.5f * threat;
			if (std::abs(mt.position.y - pt.position.y) > 2.f)
				pressure *= 0.3f;
			if (m.brain.Hunting() && m.brain.Target() == id)
				pressure = 0.55f + 0.45f * std::clamp(1.f - d / 18.f, 0.f, 1.f);
			in.pressure = std::max(in.pressure, pressure);
		});
	});
	in.pressure = std::min(1.f, in.pressure);
	const Director::Orders orders = director.Update(dt, in);
	if (orders.leave)
		Each<MonsterC>(monsters, [&](uint16_t, TransformC &t, physics::Body &, MonsterC &m) {
			if (!m.brain.Hunting())
				m.brain.Withdraw(PatrolPoint(t.position, false), 8.f);
		});
	if (orders.visit) {
		MonsterC *closest = nullptr;
		float best = 1e9f;
		Each<MonsterC>(monsters, [&](uint16_t, TransformC &t, physics::Body &, MonsterC &m) {
			Each<PlayerC>(players, [&](uint16_t, TransformC &pt, physics::Body &, PlayerC &) {
				const float d = t.position.Distance(pt.position);
				if (m.brain.State() == AIState::Patrol && m.away <= 0.f && d < best) {
					best = d;
					closest = &m;
				}
			});
		});
		if (closest)
			closest->brain.Lure(PatrolPoint(closest->senses.self, true));
	}
	if (!orders.spawn || level.enemySpawns.empty())
		return;
	// Une entrée loin des robots, d'une espèce propre au lieu et pas déjà en nombre.
	for (int tries = 0; tries < 10; ++tries) {
		const FVector3 at = dice.Pick(level.enemySpawns);
		if (PathToPlayers(at, kSafeSpawn) < kSafeSpawn)
			continue;
		float weights[size_t(Species::Count)] = {}, total = 0.f;
		for (size_t s = 0; s < size_t(Species::Count); ++s) {
			weights[s] = SpeciesWeight(level.map, Species(s));
			Each<MonsterC>(monsters, [&](uint16_t, TransformC &, physics::Body &, MonsterC &m) { weights[s] *= m.brain.Kind() == Species(s) ? 0.3f : 1.f; });
			total += weights[s];
		}
		float pick = dice.Range(0.f, total);
		size_t s = 0;
		while (s + 1 < size_t(Species::Count) && (pick -= weights[s]) > 0.f)
			++s;
		const uint16_t id = SpawnMonster(Species(s), at);
		SimEvent &ev = Emit(SimEvent::Type::Arrival, at, 60.f);
		ev.subject = id;
		ev.kind = uint8_t(s);
		if (Species(s) == Species::Crawler && int(monsters.size()) < director.MonsterCap(in.players)) // ils vont par deux
			(void)SpawnMonster(Species::Crawler, level.nav.Nearest(at + FVector3{1.f, 0.f, 0.5f}, 2.f));
		return;
	}
}

} // namespace mute
