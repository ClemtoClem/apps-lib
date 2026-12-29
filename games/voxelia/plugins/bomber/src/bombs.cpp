// Bombes : pose, roulement, lancer, mortiers, souffle. Une bombe au repos est aussi une barrière invisible : le
// moteur arrête alors joueurs et adversaires comme devant n'importe quel bloc.
#include "bomber.hpp"

namespace bomber {

namespace {

constexpr double kRest = kStand + 0.42, kRoll = 5.5;

void Ghost(Entity e) { (void)Invoke<"entity.set_body">(e, Map{{"collide", false}}); }

void Unblock(Bomb &b) {
	if (std::exchange(b.barrier, false) && TileAt(b.at) == Tile::Barrier)
		SetTile(b.at, "vanilla:air");
}

/// Case où une bombe peut entrer en roulant.
bool Open(Spot s) {
	const Tile t = TileAt(s);
	if ((t != Tile::Empty && t != Tile::Prize && t != Tile::Flame) || BombAt(s))
		return false;
	return std::ranges::none_of(Now().fighters, [&](const Fighter &f) { return f.alive && SpotOf(entity::Pos(f.entity)) == s; });
}

void Stop(Bomb &b) {
	b.move = Bomb::Move::Rest;
	entity::SetVelocity(b.entity, {});
	entity::SetPos(b.entity, b.at.Middle(kRest));
	entity::Animate(b.entity, "idle", true);
}

void Fly(Bomb &b, Spot to, double seconds) {
	Unblock(b);
	b.from = b.at;
	b.at = to;
	b.move = Bomb::Move::Fly;
	b.time = 0;
	b.span = seconds;
	entity::Animate(b.entity, "throw");
}

/// Une bombe vient d'arriver au milieu d'une case : vide, mortier, flèche ou simple sol.
void Arrive(Bomb &b) {
	if (TileAt(b.at) == Tile::Prize)
		SetTile(b.at, "vanilla:air");
	switch (GroundAt(b.at)) {
	case Ground::None:
		b.move = Bomb::Move::Fall;
		b.time = 0;
		entity::SetPos(b.entity, b.at.Middle(kRest));
		entity::SetVelocity(b.entity, {0, -9, 0});
		return entity::Animate(b.entity, "fall");
	case Ground::Mortar: {
		std::vector<Spot> free;
		for (const Spot s : Floors())
			if (GroundAt(s) != Ground::Mortar && Open(s))
				free.push_back(s);
		if (!free.empty()) {
			game::Sound("bomber:place", b.at.Middle());
			return Fly(b, RandomOf(free), 1.4);
		}
		break;
	}
	case Ground::Arrow:
		if (const int way = ArrowAt(b.at); Open(b.at + kWays[size_t(way)])) {
			Unblock(b);
			b.way = way;
			b.move = Bomb::Move::Roll;
			return entity::Animate(b.entity, "walk", true);
		}
		break;
	case Ground::Plain: break;
	}
	if (b.move != Bomb::Move::Roll || !Open(b.at + kWays[size_t(b.way)]))
		Stop(b);
}

void Roll(Bomb &b, double dt) {
	const Spot way = kWays[size_t(b.way)];
	const Vec3 p = entity::Pos(b.entity), middle = b.at.Middle(kRest);
	const double along = (p.x - middle.x) * way.x + (p.z - middle.z) * way.z;
	if (along >= 1 - kRoll * dt * 0.5) { // milieu de la case suivante
		b.at = b.at + way;
		entity::SetPos(b.entity, b.at.Middle(kRest));
		Arrive(b);
		if (b.move != Bomb::Move::Roll)
			return;
	} else if (along < 0.1 && !Open(b.at + way)) { // quelqu'un s'est mis en travers
		return Stop(b);
	}
	const Spot now = kWays[size_t(b.way)];
	entity::SetVelocity(b.entity, {now.x * kRoll, 0, now.z * kRoll});
}

void Flight(Bomb &b, double dt) {
	b.time += dt;
	if (b.time >= b.span) {
		if (!Open(b.at) && TileAt(b.at) != Tile::Empty && TileAt(b.at) != Tile::Prize) { // la place s'est fermée en vol
			b.left = 0;
			return Stop(b);
		}
		b.move = Bomb::Move::Rest;
		entity::SetVelocity(b.entity, {});
		entity::SetPos(b.entity, b.at.Middle(kRest));
		entity::Animate(b.entity, "idle", true);
		game::Sound("bomber:place", b.at.Middle(), 0.6);
		return Arrive(b);
	}
	// Position voulue au prochain pas : la vitesse y mène, l'affichage reste fluide.
	const double k = std::min(1.0, (b.time + dt) / b.span), height = 1.2 + b.span * 2.2;
	const Vec3 a = b.from.Middle(kRest), c = b.at.Middle(kRest);
	const Vec3 next = a + (c - a) * k + Vec3{0, 4 * height * k * (1 - k), 0};
	entity::SetVelocity(b.entity, (next - entity::Pos(b.entity)) * (1 / std::max(dt, 0.01)));
}

void GiveBack(const Bomb &b) {
	if (Fighter *f = Find(b.owner); f && f->alive)
		++f->has[size_t(Power::Bomb)];
}

Power Draw() {
	const Value weights = content::Config("bomber.powers");
	int total = 0;
	for (const std::string_view id : kPowerIds)
		total += std::max(0, weights.Int(id));
	int ticket = RandomInt(std::max(1, total));
	for (size_t p = 0; p < kPowers; ++p)
		if ((ticket -= std::max(0, weights.Int(kPowerIds[p]))) < 0)
			return Power(p);
	return Power::Bomb;
}

/// Enflamme une case ; vrai si le souffle s'y arrête.
bool Burn(Spot s, Entity owner) {
	const Tile t = TileAt(s);
	if (t == Tile::Solid)
		return true;
	Flame &flame = Now().flames[s];
	flame.owner = owner;
	flame.left = kBlast;
	const bool block = t == Tile::Breakable || t == Tile::Crate;
	if (block) {
		world::Particles(s.Up(), t == Tile::Crate ? "bomber:crate" : "bomber:brick", {.count = 14});
		if (t == Tile::Crate || Random() < 0.6)
			flame.prize = Draw();
	}
	for (Bomb &b : Now().bombs)
		if (b.at == s && b.move != Bomb::Move::Fly)
			b.left = std::min(b.left, 0.05), b.barrier = false;
	SetTile(s, "bomber:blast");
	return block;
}

void Explode(Bomb b) {
	Unblock(b);
	GiveBack(b);
	const Spot at = b.move == Bomb::Move::Rest ? b.at : SpotOf(entity::FindPos(b.entity).value_or(b.at.Middle()));
	entity::Remove(b.entity);
	game::Sound("bomber:explode", at.Middle(), 0.8);
	world::Particles(at.Up(), "bomber:blast", {.count = 30, .speed = 4, .size = 0.16, .life = 0.7});
	(void)Burn(at, b.owner);
	for (size_t w = 0; w < (b.multi ? 8u : 4u); ++w)
		for (int i = 1; i <= b.fire; ++i)
			if (Burn(at + kWays[w] * i, b.owner))
				break;
}

} // namespace

Bomb *BombAt(Spot s) {
	auto &all = Now().bombs;
	const auto it = std::ranges::find_if(all, [&](const Bomb &b) { return b.at == s && b.move != Bomb::Move::Fall; });
	return it != all.end() ? &*it : nullptr;
}

std::vector<Spot> Cover(Spot at, int fire, bool multi, int *hits) {
	std::vector<Spot> out{at};
	for (size_t w = 0; w < (multi ? 8u : 4u); ++w)
		for (int i = 1; i <= fire; ++i) {
			const Spot s = at + kWays[w] * i;
			const Tile t = TileAt(s);
			if (t == Tile::Solid)
				break;
			if (t == Tile::Breakable || t == Tile::Crate) {
				if (hits)
					*hits += t == Tile::Crate ? 3 : 1;
				break;
			}
			out.push_back(s);
		}
	return out;
}

bool Drop(Entity owner, Spot s, int fire, bool multi) {
	const Tile t = TileAt(s);
	if (BombAt(s) || (t != Tile::Empty && t != Tile::Prize))
		return false;
	const Entity e = world::Spawn("bomber:bomb", s.Middle(kRest));
	if (!e)
		return false;
	Ghost(e);
	entity::SetGravity(e, 0);
	Now().bombs.push_back({.entity = e, .owner = owner, .at = s, .fire = fire, .multi = multi, .from = s});
	entity::Animate(e, "idle", true);
	game::Sound("bomber:place", s.Middle(), 0.7);
	return true;
}

void DropFrom(Fighter &f) {
	if (Now().phase != Phase::Running || !f.alive || f.Suffers(Power::NoBomb) || f.Has(Power::Bomb) < 1 || Feet(f.entity) < kStand - 0.3)
		return;
	const bool multi = f.Has(Power::Multi) > 0;
	const Spot s = SpotOf(entity::Pos(f.entity));
	if (GroundAt(s) == Ground::None || !Drop(f.entity, s, f.Has(Power::Fire), multi))
		return;
	--f.has[size_t(Power::Bomb)];
	if (multi)
		--f.has[size_t(Power::Multi)];
}

void Kick(Bomb &b, int way) {
	if (b.move != Bomb::Move::Rest || !Open(b.at + kWays[size_t(way)]))
		return;
	Unblock(b);
	b.way = way;
	b.move = Bomb::Move::Roll;
	entity::Animate(b.entity, "walk", true);
	game::Sound("bomber:place", b.at.Middle(), 0.5);
}

void Throw(Bomb &b, int way) {
	if (b.move != Bomb::Move::Rest)
		return;
	for (const int far : {3, 4, 5, 2, 1})
		if (const Spot to = b.at + kWays[size_t(way)] * far; GroundAt(to) != Ground::None && Open(to)) {
			game::Sound("bomber:place", b.at.Middle(), 0.6);
			return Fly(b, to, 0.25 + 0.12 * far);
		}
}

void UpdateBombs(double dt) {
	Match &m = Now();
	// Les flammes s'éteignent ; un bonus peut apparaître.
	for (auto it = m.flames.begin(); it != m.flames.end();) {
		if ((it->second.left -= dt) > 0) {
			++it;
			continue;
		}
		if (TileAt(it->first) == Tile::Flame)
			SetTile(it->first, it->second.prize ? PowerBlock(*it->second.prize) : "vanilla:air");
		it = m.flames.erase(it);
	}
	for (Bomb &b : m.bombs) {
		switch (b.move) {
		case Bomb::Move::Rest: {
			b.left -= dt;
			if (GroundAt(b.at) != Ground::Plain)
				Arrive(b);
			// Barrière dès que plus personne ne se tient dans la case.
			if (b.move == Bomb::Move::Rest && !b.barrier && TileAt(b.at) == Tile::Empty) {
				const Vec3 c = b.at.Middle();
				if (std::ranges::none_of(m.fighters, [&](const Fighter &f) {
						const Vec3 p = entity::Pos(f.entity);
						return f.alive && std::max(std::abs(p.x - c.x), std::abs(p.z - c.z)) < 0.82;
					})) {
					SetTile(b.at, "bomber:barrier");
					b.barrier = true;
				}
			}
			break;
		}
		case Bomb::Move::Roll:
			b.left -= dt;
			Roll(b, dt);
			break;
		case Bomb::Move::Fly: Flight(b, dt); break;
		case Bomb::Move::Fall: b.time += dt; break;
		}
	}
	// Tombées dans le vide : rendues à leur propriétaire.
	std::erase_if(m.bombs, [](const Bomb &b) {
		if (b.move != Bomb::Move::Fall || b.time < 1.5)
			return false;
		GiveBack(b);
		entity::Remove(b.entity);
		return true;
	});
	for (;;) {
		const auto it = std::ranges::find_if(m.bombs, [](const Bomb &b) { return b.left <= 0 && (b.move == Bomb::Move::Rest || b.move == Bomb::Move::Roll); });
		if (it == m.bombs.end())
			break;
		const Bomb b = *it;
		m.bombs.erase(it);
		Explode(b);
	}
}

void ClearBombs() {
	Match &m = Now();
	for (Bomb &b : m.bombs) {
		Unblock(b);
		entity::Remove(b.entity);
	}
	m.bombs.clear();
	for (const auto &[s, flame] : m.flames)
		if (TileAt(s) == Tile::Flame)
			SetTile(s, "vanilla:air");
	m.flames.clear();
}

} // namespace bomber
