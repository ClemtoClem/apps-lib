// Adversaires de l'ordinateur : fuir ce qui va exploser, ramasser, ouvrir les murs, coincer les autres.
#include "bomber.hpp"

namespace bomber {

namespace {

/// Secondes avant que chaque case menacée ne brûle (réactions en chaîne comprises).
using Threat = std::map<Spot, double>;

struct Fuse {
	Spot at;
	double left;
	std::vector<Spot> cover;
};

Threat Threats(const std::optional<Fuse> &extra = {}) {
	Threat out;
	std::vector<Fuse> fuses;
	for (const Bomb &b : Now().bombs)
		if (b.move != Bomb::Move::Fall)
			fuses.push_back({b.at, b.left + (b.move == Bomb::Move::Fly ? b.span - b.time : 0), Cover(b.at, b.fire, b.multi)});
	if (extra)
		fuses.push_back(*extra);
	for (size_t pass = 0; pass < 3; ++pass)
		for (const Fuse &a : fuses)
			for (Fuse &b : fuses)
				if (b.left > a.left && std::ranges::contains(a.cover, b.at))
					b.left = a.left;
	const auto mark = [&](Spot s, double t) {
		const auto [it, fresh] = out.try_emplace(s, t);
		if (!fresh)
			it->second = std::min(it->second, t);
	};
	for (const Fuse &f : fuses)
		for (const Spot s : f.cover)
			mark(s, f.left);
	for (const auto &[s, flame] : Now().flames)
		mark(s, 0);
	return out;
}

struct Visit {
	Spot at;
	int from = -1, steps = 0;
};

bool Walkable(Spot s, bool careful) {
	const Tile t = TileAt(s);
	if (GroundAt(s) == Ground::None || (t != Tile::Empty && t != Tile::Prize && t != Tile::Flame) || BombAt(s))
		return false;
	const auto prize = careful ? PrizeAt(s) : std::nullopt;
	return !prize || !Bad(*prize);
}

/// Parcours en largeur : les cases que l'on peut traverser sans brûler, de la plus proche à la plus lointaine.
std::vector<Visit> Explore(Spot from, double speed, const Threat &threat, bool careful, size_t most = 220) {
	std::vector<Visit> out{{from}};
	std::map<Spot, bool> seen{{from, true}};
	for (size_t i = 0; i < out.size() && out.size() < most; ++i)
		for (size_t w = 0; w < 4; ++w) {
			const Spot s = out[i].at + kWays[w];
			if (seen.contains(s) || !Walkable(s, careful))
				continue;
			if (const auto it = threat.find(s); it != threat.end()) {
				const double enter = out[i].steps / speed, leave = (out[i].steps + 1.6) / speed;
				if (leave > it->second - 0.1 && enter < it->second + kBlast + 0.15)
					continue;
			}
			seen[s] = true;
			out.push_back({s, int(i), out[i].steps + 1});
		}
	return out;
}

Spot FirstStep(const std::vector<Visit> &seen, size_t goal) {
	size_t i = goal;
	while (seen[i].from > 0)
		i = size_t(seen[i].from);
	return seen[i].at;
}

double SpeedOf(const Fighter &f) { return f.Suffers(Power::Slow) ? 1.6 : f.Suffers(Power::Superfast) ? 7 : std::min(6.0, 3.1 + 0.45 * f.Has(Power::Speed)); }

/// Intérêt de poser une bombe ici : blocs fragiles, adversaires à portée.
double Worth(const Fighter &f, Spot at) {
	int hits = 0;
	const std::vector<Spot> cover = Cover(at, f.Has(Power::Fire), f.Has(Power::Multi) > 0, &hits);
	double worth = std::min(hits, 5);
	for (const Fighter &o : Now().fighters)
		if (o.alive && &o != &f && std::ranges::contains(cover, SpotOf(entity::Pos(o.entity))))
			worth += 4;
	return worth;
}

void Think(Fighter &f, Spot here) {
	const int skill = Skill();
	const double speed = SpeedOf(f);
	f.step.reset();
	const bool blind = Random() < (skill == 1 ? 0.18 : skill == 2 ? 0.03 : 0);
	const Threat threat = blind ? Threat{} : Threats();
	const std::vector<Visit> seen = Explore(here, speed, threat, skill > 1);
	if (threat.contains(here)) { // d'abord sortir du souffle
		for (size_t i = 1; i < seen.size(); ++i)
			if (!threat.contains(seen[i].at)) {
				f.step = FirstStep(seen, i);
				return;
			}
		return;
	}
	const bool armed = f.Has(Power::Bomb) > 0 && !f.Suffers(Power::NoBomb);
	if (armed && Worth(f, here) > 0.5) {
		const Threat then = Threats(Fuse{here, kFuse, Cover(here, f.Has(Power::Fire), f.Has(Power::Multi) > 0)});
		const std::vector<Visit> escape = Explore(here, speed * (skill == 1 ? 1.1 : 0.8), then, true, 60);
		if (std::ranges::any_of(escape, [&](const Visit &v) { return !then.contains(v.at); }))
			return DropFrom(f);
	}
	// Meilleur but parmi les cases atteignables.
	size_t goal = 0;
	double best = -1e9;
	for (size_t i = 0; i < seen.size(); ++i) {
		const Visit &v = seen[i];
		if (threat.contains(v.at))
			continue;
		double score = Random() * (skill == 3 ? 0.4 : 1.5) - v.steps;
		if (const auto prize = PrizeAt(v.at))
			score += Bad(*prize) ? -6 : 14;
		if (armed && v.steps > 0)
			score += 3 * Worth(f, v.at);
		for (const Fighter &o : Now().fighters) // sinon, se rapprocher des autres
			if (o.alive && &o != &f) {
				const Spot p = SpotOf(entity::Pos(o.entity));
				score += 3.0 / (1 + std::abs(p.x - v.at.x) + std::abs(p.z - v.at.z));
			}
		if (score > best)
			best = score, goal = i;
	}
	if (goal > 0)
		f.step = FirstStep(seen, goal);
}

/// Va au milieu de la case visée, en se recentrant pour ne pas accrocher les coins.
void Walk(Fighter &f, Vec3 at) {
	const Spot goal = f.step.value_or(SpotOf(at));
	const Vec3 d = goal.Middle() - at;
	const double ax = std::abs(d.x), az = std::abs(d.z);
	if (std::max(ax, az) < 0.09) {
		f.pushing = 0;
		return entity::Stop(f.entity);
	}
	double dx = d.x, dz = d.z;
	if (ax > az && az > 0.12)
		dx = az > 0.24 ? 0 : dx * 0.6;
	else if (az >= ax && ax > 0.12)
		dz = ax > 0.24 ? 0 : dz * 0.6;
	const double length = std::max(1e-6, std::hypot(dx, dz));
	f.aim = {dx / length, 0, dz / length};
	f.pushing = 1;
	entity::Move(f.entity, dx, dz, SpeedOf(f));
	entity::LookToward(f.entity, dx, dz);
}

} // namespace

void UpdateRivals(double dt) {
	const double pause = Skill() == 1 ? 0.32 : Skill() == 2 ? 0.16 : 0.08;
	for (size_t i = 0; i < Now().fighters.size(); ++i) {
		Fighter &f = Now().fighters[i];
		if (!f.rival || !f.alive)
			continue;
		const auto at = entity::FindPos(f.entity);
		if (!at)
			continue;
		const Spot here = SpotOf(*at);
		f.think -= dt;
		// Une flamme ou une bombe sur la route : on ne finit pas le pas prévu.
		if (f.step && (TileAt(*f.step) == Tile::Flame || !Walkable(*f.step, false)) && *f.step != here)
			f.step.reset(), f.think = std::min(f.think, 0.05);
		const Vec3 middle = here.Middle();
		const bool centred = std::max(std::abs(at->x - middle.x), std::abs(at->z - middle.z)) < 0.2;
		if (centred && f.step == here && Skill() > 1)
			f.think = 0; // arrivé : on enchaîne sans marquer d'arrêt
		if (f.think <= 0 && (centred || !f.step)) {
			f.think = pause * (0.7 + 0.6 * Random());
			Think(f, here);
		}
		Walk(f, *at);
	}
}

} // namespace bomber
