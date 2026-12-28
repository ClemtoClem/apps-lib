// Dimension vivante : un écosystème qui envahit les constructions délaissées. La forêt devient hostile à qui la
// détruit (donnée « hostility » de la dimension), confiante avec qui la soigne.
#include "dimensions.hpp"

namespace vanilla {

namespace {

constexpr double kTrust = -15; // en dessous : la forêt vous fait confiance

struct Ecosystem {
	double timer = 0;
};

double Hostility() { return world::Data("hostility").AsNumber(); }

void AddHostility(double amount) {
	const double before = Hostility(), after = std::clamp(before + amount, -60.0, 120.0);
	world::SetData("hostility", after);
	auto rose = [&](double level) { return before < level && after >= level; };
	if (rose(20))
		game::Say(i18n::Msg("plugin.vanilla.msg.forest.watching"));
	if (rose(40))
		game::Say(i18n::Msg("plugin.vanilla.msg.forest.hostile"));
	if (rose(80))
		game::Say(i18n::Msg("plugin.vanilla.msg.forest.rises"));
	if (before > kTrust && after <= kTrust)
		game::Say(i18n::Msg("plugin.vanilla.msg.forest.trust"));
	if (before <= kTrust && after > kTrust)
		game::Say(i18n::Msg("plugin.vanilla.msg.forest.doubt"));
}

/// Ce que devient un bloc de construction gagné par la forêt (vide : elle n'y touche pas).
std::string_view Overgrown(std::string_view block) {
	static constexpr std::pair<std::string_view, std::string_view> kInvaded[] = {
		{"vanilla:oak_planks", "vanilla:mossy_cobblestone"},		{"vanilla:cobble", "vanilla:mossy_cobblestone"}, {"vanilla:stone_bricks", "vanilla:mossy_stone_bricks"},
		{"vanilla:bricks", "vanilla:mossy_cobblestone"},			{"vanilla:primordial_planks", "vanilla:living_moss"}, {"vanilla:glass", "vanilla:creeping_vine"}};
	for (const auto &[from, to] : kInvaded)
		if (from == block)
			return to;
	return {};
}

bool TouchesLife(Cell c) {
	return std::ranges::any_of(kNeighbours, [&](Cell d) { return d.y <= 0 && content::BlockHasTag(world::Get(c + d), "living"); });
}

/// La forêt gagne du terrain sur un bloc.
void Grow(Cell c, double hostility) {
	const Cell above = c + Cell{0, 1, 0};
	const std::string block = world::Get(c);
	if (const auto invaded = Overgrown(block); !invaded.empty()) {
		if (!TouchesLife(c))
			return;
		world::Set(c, invaded);
		if (world::Get(above) == "vanilla:air" && Random() < 0.5)
			world::Set(above, "vanilla:creeping_vine");
	} else if (block == "vanilla:living_moss" && world::Get(above) == "vanilla:air" && Random() < 0.25) {
		world::Set(above, hostility > 50 && Random() < 0.5 ? "vanilla:thorn_bush" : "vanilla:glow_fern");
	}
}

void Spores(Entity e) {
	struct Spore {
		std::string_view effect;
		int level;
		std::string_view message;
	};
	static constexpr Spore kSpores[] = {{"slowness", 2, "slowness"}, {"jump_boost", 3, "jump"}, {"speed", 2, "speed"},
										{"poison", 1, "poison"}, {"night_vision", 1, "night_vision"}, {"mining_fatigue", 2, "fatigue"}};
	const Value last = entity::Prop(e, "spore_cd");
	const double now = world::TimeHere();
	if (last && now >= last.AsNumber() && now - last.AsNumber() < 4)
		return;
	entity::SetProp(e, "spore_cd", now);
	const Spore &s = RandomOf(kSpores);
	entity::Effect(e, s.effect, 10, s.level);
	game::Say(e, i18n::Msg("plugin.vanilla.msg.spores." + std::string(s.message)));
}

/// Cœur-Racine : enracine sa cible, fait surgir des épines et des rôdeurs.
bool RootHeart(Entity e, const Value &, double dt) {
	if (!PowerReady(e, "roots", 6, dt))
		return false;
	const Entity target = entity::NearestPlayer(e, 32);
	if (!target)
		return false;
	const Vec3 p = entity::Pos(target);
	entity::Effect(target, "slowness", 4, 3);
	for (int i = 0; i < 8; ++i) {
		const double a = i * 0.785;
		if (const Cell c{Floor(p.x + std::cos(a) * 3), p.Y(), Floor(p.z + std::sin(a) * 3)}; world::Get(c) == "vanilla:air")
			world::Set(c, "vanilla:thorn_bush");
	}
	if (Random() < 0.4)
		world::Spawn("vanilla:thorn_stalker", p + Vec3{3, 1, 3});
	game::Say(target, i18n::Msg("plugin.vanilla.msg.boss.roots"));
	return false;
}

} // namespace

void RegisterLiving() {
	voxel::On("block_broken", [](const Event &ev) {
		if (!InDimension("living"))
			return;
		const std::string block = ev.Str("block");
		if (content::BlockHasTag(block, "living"))
			AddHostility(content::BlockHasTag(block, "logs") ? 1 : block == "vanilla:primordial_sap_block" ? 3 : 0.4);
		if (block == "vanilla:root_heart") {
			game::Say(i18n::Msg("plugin.vanilla.msg.forest.heart_broken"));
			world::Spawn("vanilla:root_heart_boss", {ev.At().x + 0.5, ev.At().y + 1.0, ev.At().z + 0.5});
			AddHostility(20);
		}
	});
	voxel::On("block_placed", [](const Event &ev) {
		const std::string block = ev.Str("block");
		if (InDimension("living") && (block.ends_with("sapling") || block == "vanilla:glow_fern" || block == "vanilla:lumen_flower"))
			AddHostility(-2);
	});
	voxel::On("entity_touch_block", [](const Event &ev) {
		if (ev.Str("block") == "vanilla:spore_cap")
			Spores(ev.Ent("e"));
	});

	// Bâton de croissance : un arbre là où l'on vise.
	voxel::Function("use_growth_staff", [](const Event &ev) {
		static constexpr std::string_view kTrees[] = {"jungle_tree", "mahogany_tree", "oak_tree"};
		const auto hit = Aim(ev.Ent("player"), 8);
		if (!hit)
			return;
		world::Structure(RandomOf(kTrees), hit->block.x, hit->block.y + 1, hit->block.z);
		game::Sound("teleport", hit->block.Center());
		if (InDimension("living"))
			AddHostility(-3);
	});

	voxel::System("living_ecosystem", [](double dt) {
		if (!InDimension("living"))
			return;
		double &timer = State<Ecosystem>().timer;
		timer -= dt;
		if (timer > 0)
			return;
		timer = 2;
		const double hostility = Hostility();
		for (const Entity p : entity::Players()) {
			const Vec3 at = entity::Pos(p);
			// Constructions délaissées : à l'écart du joueur (10 à 24 blocs).
			for (int i = 14 + std::max(0, Floor(hostility / 4)); i > 0; --i) {
				const double a = Random() * 6.283, d = 10 + Random() * 14;
				Grow({Floor(at.x + std::cos(a) * d), at.Y() + RandomInt(9) - 4, Floor(at.z + std::sin(a) * d)}, hostility);
			}
			// Confiance : la mousse soigne.
			if (hostility <= kTrust)
				if (const std::string under = world::Get(at.X(), at.Y() - 1, at.Z()); under == "vanilla:living_moss" || under == "vanilla:living_mycelium")
					entity::Effect(p, "regeneration", 3);
		}
		if (hostility > 0) // avec le temps, la forêt oublie un peu
			world::SetData("hostility", std::max(0.0, hostility - 0.05));
	});

	// Faune : neutre tant que la forêt l'est, agressive au-delà d'un seuil.
	voxel::Behavior("living_temper", [](Entity e, const Value &params, double dt) {
		if (Untouchable() || Hostility() < params.Num("threshold"))
			return false;
		const Entity target = entity::NearestPlayer(e, params.Num("range"));
		if (!target)
			return false;
		GoToward(e, entity::Pos(target), params.Num("speed", 2));
		Melee(e, target, params, dt);
		return true;
	});
	voxel::Behavior("root_heart_powers", RootHeart);
	OnBossDeath("vanilla:root_heart_boss", i18n::Msg("plugin.vanilla.msg.boss.root_dead"), [] { world::SetData("hostility", -30); });
}

} // namespace vanilla
