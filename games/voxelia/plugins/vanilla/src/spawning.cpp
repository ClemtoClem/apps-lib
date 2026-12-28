// Apparition naturelle (fonctionnalité vanilla:natural_spawning, réglable par monde). Un essai toutes les
// « interval » secondes et par joueur, UNE créature au plus par essai :
//   1. monstre ou animal ? (un monstre ne vient que dans le noir : nuit en surface, ou grotte) ;
//   2. les espèces possibles ici (dimension, biome, sol, nuit…) sont tirées au sort selon leur « chance » ;
//   3. elle apparaît loin du joueur, jamais près de son point d'apparition ni d'une lumière.
// Les monstres éloignés, ou surpris par le jour, disparaissent.
#include "vanilla.hpp"

#include <set>

namespace vanilla {

namespace {

struct Spawning {
	double timer = 4;
	double calm = 0;  ///< répit après l'arrivée ou une réapparition
	double sweep = 0; ///< secondes pendant lesquelles les monstres proches sont retirés
};

double Rule(std::string_view key, double def) { return features::Num("vanilla:natural_spawning", key, def); }
double Squared(double v) { return v * v; }

struct Species {
	std::string id;
	Value rule; ///< « spawn » de sa définition
	double weight = 0;
	bool flies = false;
};

/// Ce qui est vrai pour tous les joueurs pendant un essai.
struct Conditions {
	std::string dimension, season;
	bool ordinary = false, night = false, peaceful = false;
	double factor = 1, hostility = 0;
};

/// Monstres trop loin, ou dehors en plein jour : retirés.
void DespawnFar(Vec3 p, std::vector<Entity> &hostiles, const Conditions &now) {
	const double far = Rule("despawnDistance", 60);
	std::erase_if(hostiles, [&](Entity c) {
		if (entity::HasTag(c, "boss"))
			return false;
		const Vec3 q = entity::Pos(c);
		const double d2 = DistanceSq(p, q);
		bool gone = d2 > far * far;
		if (!gone && now.ordinary && !now.night && d2 > 20 * 20 && Random() < 0.15) {
			const auto top = world::Surface(q.X(), q.Z());
			gone = top && q.y >= *top - 1;
		}
		if (gone)
			entity::Remove(c);
		return gone;
	});
}

/// Plus de monstres que permis (vieux monde, réglage changé) : les plus lointains partent.
void TrimHostiles(Vec3 p, std::vector<Entity> &hostiles, double allowed, bool peaceful) {
	std::erase_if(hostiles, [&, count = static_cast<double>(hostiles.size())](Entity c) mutable {
		if (count <= allowed || entity::HasTag(c, "boss") || (!peaceful && DistanceSq(p, entity::Pos(c)) <= 12 * 12))
			return false;
		entity::Remove(c);
		--count;
		return true;
	});
}

std::vector<Species> Candidates(bool hostile, const Conditions &now) {
	std::vector<Species> out;
	const std::vector<std::string> ids = content::Ids("entity");
	// Une espèce d'un autre plugin peut tenir la place d'une espèce d'ici (« replaces »).
	std::set<std::string> replaced;
	for (const std::string &id : ids)
		if (const Value def = content::Get("entity", id); def["spawn"]["replaces"])
			replaced.emplace(def["spawn"]["replaces"].AsString());
	for (const std::string &id : ids) {
		const Value def = content::Get("entity", id);
		const Value &rule = def["spawn"], &hostility = rule["hostility"];
		if (!rule || replaced.contains(id) || def["tags"].Contains("hostile") != hostile)
			continue;
		if (rule["dimensions"] ? !rule["dimensions"].Contains(now.dimension) : !now.ordinary)
			continue;
		if (hostility && (now.hostility < hostility[0].AsNumber() || now.hostility > hostility[1].AsNumber()))
			continue;
		if (rule["seasons"] && !rule["seasons"].Contains(now.season))
			continue;
		if (rule["night"] && rule.Flag("night") != now.night)
			continue;
		out.push_back({id, rule, rule.Num("chance"), def["physics"].Flag("flies")});
	}
	return out;
}

const Species &Draw(const std::vector<Species> &species) {
	double total = 0;
	for (const Species &s : species)
		total += s.weight;
	double pick = Random() * total;
	for (const Species &s : species)
		if ((pick -= s.weight) <= 0)
			return s;
	return species.back();
}

/// Sol libre où faire apparaître `s` autour de `p`.
std::optional<Cell> FindPlace(Vec3 p, const Species &s, bool hostile, const Conditions &now) {
	const double near = Rule("minDistance", 26), angle = Random() * 6.283;
	const double distance = near + Random() * std::max(2.0, Rule("maxDistance", 46) - near);
	const int x = Floor(p.x + std::cos(angle) * distance), z = Floor(p.z + std::sin(angle) * distance);
	const auto top = world::Surface(x, z);
	auto y = top;
	if (!now.ordinary || s.rule.Flag("underground") || (hostile && !now.night)) {
		// Îles, grottes, salles : le sol réel près de la hauteur du joueur.
		y = GroundBetween(x, z, p.Y() + 8, p.Y() - 12);
		if (!y && s.rule.Flag("flying") && !now.ordinary)
			y = p.Y() + 2;
		if (now.ordinary && (!y || !top || *y > *top - 5)) // il faut être sous terre
			return std::nullopt;
	}
	if (!y || !world::Loaded(x, *y, z))
		return std::nullopt;
	const Cell at{x, *y, z}, above{x, *y + 1, z};
	if (s.rule["biomes"] && !s.rule["biomes"].Contains(world::Biome(x, z)))
		return std::nullopt;
	if (s.rule["onBlocks"] && !s.rule["onBlocks"].Contains(world::Get(at)))
		return std::nullopt;
	const std::string over = world::Get(above);
	if (s.rule.Flag("water")) { // poissons : une eau assez profonde pour nager
		if (!world::Info(above.x, above.y, above.z).liquid || !world::Info(above.x, above.y + 1, above.z).liquid)
			return std::nullopt;
		return world::Near(at.Center(), 24, s.id).size() < static_cast<size_t>(std::max(0, s.rule.Int("max", 1))) ? std::optional(at) : std::nullopt;
	}
	if (over != "vanilla:air" && over != "vanilla:tall_grass" && over != "vanilla:medium_grass" && over != "vanilla:fallen_leaves" && !over.starts_with("vanilla:snow"))
		return std::nullopt;
	if (hostile && (world::Light(above) > Rule("maxLight", 6) || DistanceSq(at.Center(), player::Spawn()) < Squared(Rule("safeRadius", 20))))
		return std::nullopt;
	if (world::Near(at.Center(), 24, s.id).size() >= static_cast<size_t>(std::max(0, s.rule.Int("max", 1))))
		return std::nullopt;
	return at;
}

void SpawnAround(Entity player, const Conditions &now) {
	const Vec3 p = entity::Pos(player);
	std::vector<Entity> passives = world::Near(p, 72, "creature"), hostiles;
	std::erase_if(passives, [&](Entity c) {
		const bool hostile = entity::HasTag(c, "hostile");
		if (hostile)
			hostiles.push_back(c);
		return hostile;
	});
	const double maxHostile = Rule("maxHostile", 5) * now.factor;
	DespawnFar(p, hostiles, now);
	TrimHostiles(p, hostiles, now.peaceful ? 0 : maxHostile, now.peaceful);

	const bool hostile = Random() < Rule("hostileShare", 0.45);
	if (hostile ? now.peaceful || State<Spawning>().calm > 0 || static_cast<double>(hostiles.size()) >= maxHostile || Random() > Rule("hostileRate", 0.7) * now.factor
				: static_cast<double>(passives.size()) >= Rule("maxPassive", 12) || Random() > Rule("passiveRate", 0.5))
		return;
	const auto species = Candidates(hostile, now);
	if (species.empty())
		return;
	// Plusieurs chances de trouver une place ; une autre espèce à chaque fois.
	for (int attempt = 0; attempt < 12; ++attempt) {
		const Species &s = Draw(species);
		if (const auto at = FindPlace(p, s, hostile, now)) {
			world::Spawn(s.id, {at->x + 0.5, at->y + (s.flies ? 5.0 : 1.0), at->z + 0.5});
			return;
		}
	}
}

void BeginCalm() {
	State<Spawning>().calm = Rule("grace", 90);
	State<Spawning>().sweep = 4;
}

void Tick(double dt) {
	Spawning &s = State<Spawning>();
	const bool enabled = features::Enabled("vanilla:natural_spawning");
	s.calm = std::max(0.0, s.calm - dt);
	if (s.sweep > 0 && enabled) { // arrivée ou réapparition : personne ne vous attend au coin
		s.sweep -= dt;
		for (const Entity player : entity::Players())
			for (const Entity c : world::Near(entity::Pos(player), Rule("minDistance", 26), "#hostile"))
				if (!entity::HasTag(c, "boss"))
					entity::Remove(c);
	}
	s.timer -= dt;
	if (s.timer > 0)
		return;
	s.timer = Rule("interval", 5);
	if (!enabled || !game::Rule("mobSpawning").Truthy())
		return;
	const std::string difficulty = game::Difficulty();
	Conditions now;
	now.dimension = world::Dimension();
	now.season = world::Season();
	now.ordinary = now.dimension == world::DefaultDimension();
	now.night = game::Night();
	now.peaceful = difficulty == "peaceful" || features::Flag("vanilla:natural_spawning", "peaceful", false);
	now.factor = difficulty == "hard" ? 1.6 : 1;
	now.hostility = world::Data("hostility").AsNumber();
	for (const Entity player : entity::Players())
		SpawnAround(player, now);
}

} // namespace

void RegisterSpawning() {
	voxel::On("player_join", [](const Event &) { BeginCalm(); });
	voxel::On("player_respawn", [](const Event &) { BeginCalm(); });
	voxel::System("natural_spawning", Tick);
}

} // namespace vanilla
