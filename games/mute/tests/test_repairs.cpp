// Outils, installations en panne, monte-charge, sous-sol noyé et porte de sécurité.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "support.hpp"

using namespace mute;
using namespace mute::test;
using T = SimEvent::Type;

namespace {

/// Place de celui qui répare, au sol.
FVector3 Post(const LevelData &level, const RepairSystem &s) {
	const PropSpawn &p = level.props[size_t(s.prop)];
	return p.Point({0.f, 0.f, PropDef(p.kind).size.z * 0.5f + 0.55f});
}

/// Mission dans un vrai lieu, sans créature.
void Start(MissionSimulation &sim, MapId map, uint64_t seed, int players = 1) {
	MissionSetup setup;
	setup.map = map;
	setup.seed = uint32_t(seed);
	setup.quota = 1000000;
	sim.Reset(setup, GameMode::Solo);
	sim.SetDirector(false);
	for (int i = 1; i <= players; ++i)
		(void)sim.AddPlayer(uint16_t(i), "robot-" + std::to_string(i));
	sim.BeginMission();
	Run(sim, 0.6f);
	(void)sim.TakeEvents();
}

/// Première graine où ce lieu a une panne de ce genre, et si `alone`, qui ne dépend d'aucune autre.
uint64_t SeedWith(MapId map, SystemEffect effect, bool dependent = false) {
	for (uint64_t seed = 1; seed < 200; ++seed)
		for (const RepairSystem &s : MakeLevel(map, seed).systems)
			if (s.effect == effect && (s.needs >= 0) == dependent)
				return seed;
	return 0;
}

int IndexOf(const LevelData &level, SystemEffect effect) {
	for (size_t i = 0; i < level.systems.size(); ++i)
		if (level.systems[i].effect == effect)
			return int(i);
	return -1;
}

/// Devant l'installation, le regard dessus.
FVector3 Face(MissionSimulation &sim, uint16_t id, int system) {
	const RepairSystem &s = sim.Level().systems[size_t(system)];
	const PropSpawn &p = sim.Level().props[size_t(s.prop)];
	sim.Teleport(id, Post(sim.Level(), s));
	Run(sim, 0.2f);
	return p.position + FVector3{0.f, std::min(1.f, PropDef(p.kind).size.y * 0.6f), 0.f};
}

/// Garde la commande enfoncée jusqu'à ce que la réparation soit faite.
bool Mend(MissionSimulation &sim, uint16_t id, int system, uint8_t slot, float seconds) {
	const FVector3 at = Face(sim, id, system);
	const PlayerView p = *sim.Player(id);
	const bool handOk = p.hand.id != 0 && std::ranges::contains(sim.Level().systems[size_t(system)].tools, p.hand.kind);
	PlayerSimInput in = Look(Eye(sim, id), at, 0.f, handOk ? uint16_t(net::kInputInteract) : uint16_t(net::kInputInteract | net::kInputSlotSelect));
	in.slot = slot;
	sim.SetPlayerInput(id, in);
	const bool done = Until(sim, seconds, [&] { return sim.Systems()[size_t(system)].repaired; });
	in.flags = 0;
	sim.SetPlayerInput(id, in);
	sim.Step(kSimDt);
	return done;
}

int Tools(const MissionSimulation &sim, uint16_t id) {
	const PlayerView p = *sim.Player(id);
	return int((p.hand.id != 0 ? 1 : 0) + std::ranges::count_if(p.tools, [](const ToolView &t) { return t.id != 0; }));
}

} // namespace

TEST(Repairs, EverySystemStandsWithinReach) {
	std::set<SystemEffect> effects;
	for (int m = 1; m < int(MapId::Count); ++m)
		for (uint64_t seed = 1; seed <= 12; ++seed) {
			const LevelData level = MakeLevel(MapId(m), seed * 53 + 2);
			CHECK(!level.systems.empty());
			std::set<uint16_t> ids;
			for (const Door &d : level.doors)
				CHECK(ids.insert(d.id).second);
			for (const Rubble &r : level.rubble)
				CHECK(ids.insert(r.id).second);
			for (const RepairSystem &s : level.systems) {
				CHECK(ids.insert(s.id).second);
				effects.insert(s.effect);
				ASSERT_TRUE(s.prop >= 0 && size_t(s.prop) < level.props.size());
				CHECK(level.props[size_t(s.prop)].kind == SystemDef(s.kind).prop);
				CHECK(IsTool(s.tools[0]) && IsTool(s.tools[1]) && s.tools[0] != s.tools[1]);
				// Sans rien dégager ni réparer d'autre, on arrive devant.
				const FVector3 post = Post(level, s), near = level.nav.Nearest(post, 1.f);
				CHECK(std::hypot(near.x - post.x, near.z - post.z) < 0.75f && std::abs(near.y - post.y) < 1.f);

				CHECK(level.nav.PathLength(level.extractionCenter, near) > 0.f);
				if (s.needs >= 0)
					CHECK(level.systems[size_t(s.needs)].kind == SystemKind::Electrical);
			}
			// Une annexe n'est accessible à personne avant la réparation, et son contenu n'entre pas dans l'objectif.
			std::set<uint16_t> closed;
			for (const Room &r : level.rooms)
				if (r.annex != 0 && r.kind != RoomKind::Stairs && r.kind != RoomKind::Lift) {
					closed.insert(r.annex);
					const FVector3 in = level.nav.Nearest({(r.box.min.x + r.box.max.x) * 0.5f, r.box.min.y, (r.box.min.z + r.box.max.z) * 0.5f}, 3.f);
					CHECK(level.nav.Walkable(in));
					CHECK(level.nav.PathLength(level.extractionCenter, in) < 0.f);
				}
			for (const uint16_t id : closed) {
				int prizes = 0;
				for (const LootSpawn &l : level.loots)
					prizes += l.room >= 0 && level.rooms[size_t(l.room)].annex == id;
				CHECK(prizes >= 1);
			}
			CHECK(!level.flood || closed.contains(level.flood->id));
			CHECK(!level.elevator || closed.contains(level.elevator->id));
			for (const Door &d : level.doors)
				CHECK(d.lock == 0 || closed.contains(d.lock));
		}
	CHECK_EQ(effects.size(), size_t(SystemEffect::Count));
}

// ── Outils ───────────────────────────────────────────────────────────────────

TEST(Tools, TruckLockersHoldEverythingTheRepairsNeed) {
	for (int m = 1; m < int(MapId::Count); ++m)
		for (uint64_t seed = 1; seed <= 3; ++seed) {
			MissionSimulation sim;
			Start(sim, MapId(m), seed * 17, 2);
			const LevelData &level = sim.Level();
			std::map<ItemKind, int> uses;
			int lockers = 0;
			for (const ItemView &i : sim.Items())
				if (IsTool(i.kind) && i.state != net::kItemPacked) {
					uses[i.kind] += ToolUses(i.kind);
					CHECK(level.RoomAt(i.center) == level.RoomAt(level.extractionCenter));
					lockers += i.state == net::kItemHidden;
				}
			for (const RepairSystem &s : level.systems)
				for (const ItemKind kind : s.tools)
					--uses[kind];
			for (const auto &[kind, left] : uses)
				CHECK(left >= 0);
			CHECK(lockers >= 4);
		}
}

TEST(Tools, FourPocketsDropAndPickUp) {
	MissionSimulation sim;
	StartSmall(sim);
	for (const ItemKind kind : {ItemKind::Wrench, ItemKind::Fuse, ItemKind::Wire, ItemKind::Plunger})
		CHECK(sim.GiveTool(1, kind) != 0);
	CHECK_EQ(int(sim.GiveTool(1, ItemKind::Multimeter)), 0); // quatre, pas un de plus
	CHECK_EQ(sim.Player(1)->hand.id, 0);
	sim.Teleport(1, {0.f, 0.f, 1.6f});
	Run(sim, 0.2f);
	// Touche 2 : le fusible passe en main, l'emplacement 2 se vide.
	const uint16_t fuseSlot = sim.Player(1)->tools[1].id;
	SelectSlot(sim, 1, 1);
	CHECK_EQ(sim.Player(1)->hand.id, fuseSlot);
	CHECK_EQ(sim.Player(1)->tools[1].id, 0);
	CHECK_EQ(sim.Player(1)->hand.kind, ItemKind::Fuse);
	Press(sim, 1, {0.f, 0.4f, 0.6f}, net::kInputLetGo);
	CHECK_EQ(Tools(sim, 1), 3);
	CHECK_EQ(int(sim.Player(1)->tools[1].id), 0);
	CHECK_EQ(int(sim.Player(1)->hand.id), 0);
	uint16_t fuse = 0;
	Run(sim, 1.f);
	for (const ItemView &i : sim.Items())
		if (i.kind == ItemKind::Fuse) {
			CHECK_EQ(int(i.state), int(net::kItemWorld));
			CHECK(i.center.y < 0.15f);
			fuse = i.id;
		}
	ASSERT_TRUE(fuse != 0);
	Press(sim, 1, sim.Item(fuse)->center);
	CHECK_EQ(Tools(sim, 1), 4);
	CHECK_EQ(sim.Player(1)->tools[1].id, fuse);
	// Les mains restent libres : il peut encore porter un objet.
	CHECK_EQ(sim.Player(1)->heldItem, uint16_t(0));
}

TEST(Tools, HandAndSlotsAreSeparateAndSwap) {
	MissionSimulation sim;
	StartSmall(sim);
	const uint16_t wrench = sim.GiveTool(1, ItemKind::Wrench);
	const uint16_t fuse = sim.GiveTool(1, ItemKind::Fuse);
	ASSERT_TRUE(wrench != 0 && fuse != 0);
	CHECK_EQ(int(sim.Player(1)->tools[0].id), int(wrench));
	CHECK_EQ(int(sim.Player(1)->tools[1].id), int(fuse));
	CHECK_EQ(int(sim.Player(1)->hand.id), 0); // les outils sont rangés, la main est vide
	// Touche 1 : l'outil du slot 1 passe en main, le slot 1 se vide.
	SelectSlot(sim, 1, 0);
	CHECK_EQ(int(sim.Player(1)->hand.id), int(wrench));
	CHECK_EQ(int(sim.Player(1)->tools[0].id), 0);
	CHECK_EQ(int(sim.Player(1)->tools[1].id), int(fuse));
	// Touche 2 : le fusible passe en main, le marteau prend sa place dans un slot disponible.
	SelectSlot(sim, 1, 1);
	CHECK_EQ(int(sim.Player(1)->hand.id), int(fuse));
	CHECK_EQ(int(sim.Player(1)->tools[1].id), int(wrench));
	// Touche 3 (slot vide) avec un outil en main : l'outil y est rangé, la main se vide.
	SelectSlot(sim, 1, 2);
	CHECK_EQ(int(sim.Player(1)->hand.id), 0);
	CHECK_EQ(int(sim.Player(1)->tools[2].id), int(fuse));
	CHECK_EQ(int(sim.Player(1)->tools[1].id), int(wrench));
	// Touche 4 (slot vide) main vide : rien ne bouge.
	SelectSlot(sim, 1, 3);
	CHECK_EQ(int(sim.Player(1)->hand.id), 0);
	CHECK_EQ(int(sim.Player(1)->tools[3].id), 0);
	// Touche 3 : le fusible revient en main ; touche 3 à nouveau le range.
	SelectSlot(sim, 1, 2);
	CHECK_EQ(int(sim.Player(1)->hand.id), int(fuse));
	CHECK_EQ(int(sim.Player(1)->tools[2].id), 0);
	SelectSlot(sim, 1, 2);
	CHECK_EQ(int(sim.Player(1)->hand.id), 0);
	CHECK_EQ(int(sim.Player(1)->tools[2].id), int(fuse));
	CHECK_EQ(Tools(sim, 1), 2);
}

TEST(Tools, HandedToATeammate) {
	MissionSimulation sim;
	StartSmall(sim, Difficulty::Standard, 2);
	sim.Teleport(1, {-0.8f, 0.f, 1.6f});
	sim.Teleport(2, {0.6f, 0.f, 1.6f});
	Run(sim, 0.2f);
	const uint16_t wrench = sim.GiveTool(1, ItemKind::Wrench);
	SelectSlot(sim, 1, 0);
	PlayerSimInput in = Look(Eye(sim, 1), sim.Player(2)->feet + FVector3{0.f, 1.f, 0.f}, 0.f, net::kInputInteract);
	sim.SetPlayerInput(1, in);
	sim.Step(kSimDt);
	CHECK(sim.Hud(1).aim.kind == Aim::Kind::Partner);
	Run(sim, 0.3f);
	CHECK_EQ(Tools(sim, 2), 0); // pas par mégarde
	Run(sim, 0.6f);
	CHECK_EQ(Tools(sim, 1), 0);
	CHECK_EQ(sim.Player(2)->tools[0].id, wrench);
	CHECK_EQ(Count(sim.TakeEvents(), T::ToolGiven), 1);
}

TEST(Tools, BlowsMakeThemFallAndRoll) {
	int lost = 0, noises = 0;
	for (uint32_t seed = 1; seed <= 20; ++seed) {
		MissionSetup setup;
		setup.seed = seed;
		MissionSimulation sim;
		sim.Reset(BuiltinFacilityLevel(), setup, GameMode::Solo);
		sim.SetDirector(false);
		(void)sim.AddPlayer(1, "robot");
		sim.BeginMission();
		sim.Teleport(1, {0.f, 0.f, 1.6f});
		Run(sim, 0.6f);
		for (const ItemKind kind : {ItemKind::Wrench, ItemKind::Screwdriver, ItemKind::ValveKey})
			(void)sim.GiveTool(1, kind);
		(void)sim.TakeEvents();
		sim.Strike(1, 25.f);
		const int left = Tools(sim, 1);
		CHECK(left >= 2); // un seul à la fois
		Run(sim, 2.f);
		const std::vector<SimEvent> events = sim.TakeEvents();
		CHECK_EQ(Count(events, T::ToolLost), 3 - left);
		lost += 3 - left;
		noises += left < 3 && Count(events, T::Impact) + Count(events, T::Place) > 0;
	}
	CHECK(lost >= 4 && lost <= 16); // un risque, pas une certitude
	CHECK_EQ(noises, lost);
	// Hors service, il laisse tout échapper.
	MissionSimulation sim;
	StartSmall(sim);
	(void)sim.GiveTool(1, ItemKind::Wrench);
	(void)sim.GiveTool(1, ItemKind::Fuse);
	sim.Strike(1, 500.f);
	CHECK_EQ(Tools(sim, 1), 0);
}

TEST(Tools, ToolboxHoldsTwentyAndGetsHeavier) {
	LevelData level = BuiltinFacilityLevel();
	LootSpawn box = level.loots.front();
	box.kind = ItemKind::Toolbox;
	box.half = ItemDef(box.kind).half;
	box.center.y = box.half.y + 0.012f;
	level.loots.front() = box;
	MissionSimulation sim;
	sim.Reset(level, {}, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	Run(sim, 0.6f);
	const size_t found = sim.ToolsIn(box.id).size();
	CHECK(found >= 1 && found <= 4); // on n'en trouve jamais de vide
	while (sim.ToolsIn(box.id).size() < kToolboxSlots)
		ASSERT_TRUE(sim.PackTool(box.id, ItemKind::Wrench));
	CHECK(!sim.PackTool(box.id, ItemKind::Wrench));
	sim.Teleport(1, box.center * FVector3{1.f, 0.f, 1.f} + FVector3{0.f, 0.f, 1.1f});
	Run(sim, 0.2f);
	sim.SetPlayerInput(1, Look(Eye(sim, 1), sim.Item(box.id)->center));
	sim.Step(kSimDt);
	const HudState full = sim.Hud(1);
	CHECK_EQ(full.boxTools, int(kToolboxSlots));
	CHECK(full.aimKg > ItemDef(ItemKind::Toolbox).massKg + 14.f);
	// Pleine, elle refuse ; main vide, on se sert.
	(void)sim.GiveTool(1, ItemKind::Fuse);
	SelectSlot(sim, 1, 0); // le fusible passe en main
	Press(sim, 1, sim.Item(box.id)->center, net::kInputGrab);
	CHECK_EQ(Count(sim.TakeEvents(), T::ToolRefused), 1);
	SelectSlot(sim, 1, 0); // main vide : le fusible est rangé dans l'emplacement 1
	Press(sim, 1, sim.Item(box.id)->center, net::kInputGrab);
	CHECK_EQ(sim.ToolsIn(box.id).size(), kToolboxSlots - 1);
	CHECK_EQ(Tools(sim, 1), 2);
	SelectSlot(sim, 1, 0); // reprend le fusible en main ; l'outil pris prend sa place
	Press(sim, 1, sim.Item(box.id)->center, net::kInputGrab); // et le fusible y entre
	CHECK_EQ(sim.ToolsIn(box.id).size(), kToolboxSlots);
	CHECK(sim.Hud(1).aimKg < full.aimKg);
	// Dans le chariot, c'est tout son poids qui compte.
	ASSERT_TRUE(sim.LoadCart(box.id));
	CHECK_NEAR(sim.Cart().weight, sim.Hud(1).aim.kind == Aim::Kind::Item ? sim.Hud(1).aimKg : sim.Cart().weight, 0.01f);
	CHECK(sim.Cart().weight > 23.f);
	// Vendue, elle rend ses outils.
	sim.MoveCart(sim.Level().extractionCenter, 0.f);
	Run(sim, 0.3f);
	CHECK_EQ(sim.Platform().count, 1);
	ASSERT_TRUE(sim.StartPlatform(1));
	ASSERT_TRUE(Until(sim, 4.f, [&] { return sim.Mission().extractedItems == 1; }));
	Run(sim, 2.f);
	int loose = 0;
	for (const ItemView &i : sim.Items())
		loose += IsTool(i.kind) && i.state == net::kItemWorld && i.center.y > -0.1f;
	CHECK_EQ(loose, int(kToolboxSlots));
	CHECK_EQ(sim.Mission().collected, ItemDef(ItemKind::Toolbox).baseValue);
}

// ── Plateforme ───────────────────────────────────────────────────────────────

TEST(Platform, SellsOnlyWhatLiesOnItWhenTheButtonIsPressed) {
	MissionSimulation sim;
	StartSmall(sim, Difficulty::Standard, 1, 100000);
	const FVector3 console = sim.Level().console, centre = sim.Level().extractionCenter;
	const FVector3 inward = centre - console;
	sim.Teleport(1, console + inward * (0.85f / std::hypot(inward.x, inward.z)));
	Run(sim, 0.2f);
	const FVector3 knob = console + FVector3{0.f, 0.95f, 0.f};
	Press(sim, 1, knob);
	CHECK_EQ(Count(sim.TakeEvents(), T::PlatformEmpty), 1); // rien dessus
	ASSERT_TRUE(sim.LoadCart(1));
	(void)sim.GiveTool(1, ItemKind::Wrench);
	const FVector3 away{0.f, 0.f, -2.f};
	sim.MoveCart(away, 0.f);
	CHECK_EQ(sim.Platform().count, 0); // le chariot est resté dehors
	CHECK(!sim.StartPlatform(1));
	sim.MoveCart(centre, 0.f);
	CHECK_EQ(sim.Platform().count, 1);
	Run(sim, 3.f);
	CHECK_EQ(sim.Mission().extractedItems, 0u); // sans bouton, rien ne part
	Press(sim, 1, knob);
	CHECK(sim.Platform().running);
	CHECK(sim.NoiseAt(centre + FVector3{0.f, 1.f, 0.f}) > 40.f);
	CHECK(Until(sim, 5.f, [&] { return sim.Mission().extractedItems == 1; }));
	CHECK(Until(sim, 4.f, [&] { return !sim.Platform().running; }));
	// L'autre objet, hors de la plateforme, est toujours là, comme l'outil du robot.
	CHECK_EQ(int(sim.Item(2)->state), int(net::kItemWorld));
	CHECK_EQ(Tools(sim, 1), 1);
	CHECK(sim.MissionActive());
}

// ── Réparations ──────────────────────────────────────────────────────────────

TEST(Repairs, SecurityDoorOpensOnceTheServerRuns) {
	const uint64_t seed = SeedWith(MapId::Research, SystemEffect::UnlockDoor);
	ASSERT_TRUE(seed != 0);
	MissionSimulation sim;
	Start(sim, MapId::Research, seed);
	const int rack = IndexOf(sim.Level(), SystemEffect::UnlockDoor);
	const auto door = std::ranges::find_if(sim.Level().doors, [](const Door &d) { return d.lock != 0; });
	ASSERT_TRUE(door != sim.Level().doors.end());
	const size_t index = size_t(door - sim.Level().doors.begin());
	const auto room = std::ranges::find_if(sim.Level().rooms, [&](const Room &r) { return r.annex == sim.Level().systems[size_t(rack)].id; });
	const FVector3 inside = sim.Level().nav.Nearest({room->box.Center().x, room->box.min.y, room->box.Center().z}, 3.f);
	CHECK(sim.Level().nav.PathLength(sim.Level().extractionCenter, inside) < 0.f);
	// Sans outil, rien ne se passe ; et il faut en tenir un.
	CHECK(!Mend(sim, 1, rack, 0, 4.f));
	CHECK_EQ(Count(sim.TakeEvents(), T::RepairRefused), 1);
	(void)sim.GiveTool(1, ItemKind::Multimeter);
	const uint16_t wire = sim.GiveTool(1, ItemKind::Wire);
	CHECK(!Mend(sim, 1, rack, 3, 1.f));
	(void)sim.TakeEvents();
	CHECK(Mend(sim, 1, rack, 0, 4.5f));
	const std::vector<SimEvent> events = sim.TakeEvents();
	CHECK_EQ(Count(events, T::Repaired), 1);
	CHECK(Count(events, T::RepairTick) >= 3);
	CHECK_NEAR(sim.Item(wire)->integrity, 50.f, 0.1f);
	CHECK_NEAR(sim.Player(1)->hand.integrity, 75.f, 0.1f);
	CHECK(sim.Level().nav.PathLength(sim.Level().extractionCenter, inside) > 0.f);
	// Et la porte obéit.
	const Door &d = sim.Level().doors[index];
	const FVector3 out = d.alongX ? FVector3{0.f, 0.f, 1.f} : FVector3{1.f, 0.f, 0.f};
	const FVector3 from = d.center + out * (sim.Level().RoomAt(d.center + out * 0.8f) == int(room - sim.Level().rooms.begin()) ? -0.9f : 0.9f);
	sim.Teleport(1, from);
	Run(sim, 0.2f);
	Press(sim, 1, d.center + FVector3{0.f, 1.1f, 0.f});
	Run(sim, 1.5f);
	CHECK(sim.Doors()[index].open > 0.9f);
}

TEST(Repairs, PumpNeedsPowerThenDrainsTheBasement) {
	const uint64_t seed = SeedWith(MapId::WaterWorks, SystemEffect::DrainWater, true);
	ASSERT_TRUE(seed != 0);
	MissionSimulation sim;
	Start(sim, MapId::WaterWorks, seed, 2);
	const int pump = IndexOf(sim.Level(), SystemEffect::DrainWater), power = sim.Level().systems[size_t(pump)].needs;
	const std::array<ItemKind, 2> need = sim.Level().systems[size_t(pump)].tools;
	(void)sim.GiveTool(1, need[0]);
	(void)sim.GiveTool(2, need[1]); // l'autre outil est sur un coéquipier
	CHECK(!Mend(sim, 1, pump, 0, 6.f));
	CHECK(!sim.Hud(1).aimPowered);
	ASSERT_TRUE(sim.FinishRepair(size_t(power)));
	CHECK(!Mend(sim, 1, pump, 0, 6.f)); // il est trop loin
	const FVector3 at = Face(sim, 1, pump);
	sim.Teleport(2, sim.Level().nav.Nearest(sim.Player(1)->feet + FVector3{1.f, 0.f, 0.f}, 2.f));
	Run(sim, 0.2f);
	(void)at;
	CHECK(sim.WaterLevel().has_value());
	const float before = *sim.WaterLevel();
	CHECK(Mend(sim, 1, pump, 0, 6.f));
	const auto basin = std::ranges::find_if(sim.Level().rooms, [&](const Room &r) { return r.annex == sim.Level().flood->id && r.kind != RoomKind::Stairs; });
	const FVector3 inside = sim.Level().nav.Nearest({basin->box.Center().x, basin->box.min.y, basin->box.Center().z}, 3.f);
	CHECK(sim.Level().nav.PathLength(sim.Level().extractionCenter, inside) < 0.f);
	Run(sim, 5.f);
	CHECK(*sim.WaterLevel() < before - 0.5f);
	CHECK(Until(sim, 14.f, [&] { return !sim.WaterLevel(); }));
	CHECK_EQ(Count(sim.TakeEvents(), T::WaterDrained), 1);
	CHECK(sim.Level().nav.PathLength(sim.Level().extractionCenter, inside) > 0.f);
}

TEST(Repairs, FloodStopsWalkersUntilDrained) {
	const uint64_t seed = SeedWith(MapId::Apartments, SystemEffect::DrainWater);
	ASSERT_TRUE(seed != 0);
	MissionSimulation sim;
	Start(sim, MapId::Apartments, seed);
	const Flood flood = *sim.Level().flood;
	const auto descend = [&] {
		const FVector3 top = sim.Level().nav.Nearest({flood.stop.x - flood.stopHalf.z - 1.2f, 0.f, flood.stop.z}, 2.f);
		sim.Teleport(1, {flood.stop.x - 0.9f, flood.surface + 0.6f, flood.stop.z});
		(void)top;
		Run(sim, 0.3f);
		sim.SetPlayerInput(1, Look(Eye(sim, 1), Eye(sim, 1) + FVector3{1.f, 0.f, 0.f}, 1.f));
		Run(sim, 4.f);
		sim.SetPlayerInput(1, {});
		return sim.Player(1)->feet.y;
	};
	CHECK(descend() > flood.surface - Flood::kWade - 0.4f);
	for (size_t i = 0; i < sim.Level().systems.size(); ++i)
		(void)sim.FinishRepair(i);
	Run(sim, Flood::kSeconds + 0.5f);
	CHECK(descend() < flood.floor + 0.3f);
}

TEST(Repairs, FreightLiftCarriesRobotAndCart) {
	const uint64_t seed = SeedWith(MapId::PowerPlant, SystemEffect::OpenElevator);
	ASSERT_TRUE(seed != 0);
	MissionSimulation sim;
	Start(sim, MapId::PowerPlant, seed);
	const Elevator lift = *sim.Level().elevator;
	const FVector3 outside = lift.gate + FVector3{0.3f, 0.f, -1.1f};
	sim.Teleport(1, outside);
	Run(sim, 0.2f);
	Press(sim, 1, lift.Panel(1, 0.f)); // hors tension
	CHECK_EQ(Count(sim.TakeEvents(), T::LiftDead), 1);
	CHECK(sim.Hud(1).aimLocked);
	// La grille est fermée.
	sim.SetPlayerInput(1, Look(Eye(sim, 1), lift.center + FVector3{0.f, 1.2f, 0.f}, 1.f));
	Run(sim, 1.5f);
	CHECK(sim.Player(1)->feet.z < lift.gate.z);
	ASSERT_TRUE(sim.FinishRepair(size_t(lift.system)));
	Run(sim, 1.2f);
	CHECK(sim.Lift()->gates[0] > 0.95f);
	uint16_t cargo = 0;
	for (const ItemView &i : sim.Items())
		if (cargo == 0 && i.state == net::kItemWorld && ItemDef(i.kind).massKg < 20.f && i.value > 0)
			cargo = i.id;
	ASSERT_TRUE(sim.LoadCart(cargo));
	sim.MoveCart(lift.center + FVector3{-0.6f, 0.f, 0.f}, 0.f);
	sim.Teleport(1, lift.center + FVector3{lift.half.x - 0.75f, 0.f, 0.f});
	Run(sim, 0.3f);
	Press(sim, 1, lift.Panel(0, 0.f));
	CHECK(sim.Lift()->moving && sim.Lift()->down);
	ASSERT_TRUE(Until(sim, 14.f, [&] { return !sim.Lift()->moving; }));
	CHECK_NEAR(sim.Lift()->platform.y, -lift.drop, 0.02f);
	CHECK_NEAR(sim.Player(1)->feet.y, -lift.drop, 0.06f);
	CHECK_NEAR(sim.Cart().feet.y, -lift.drop, 0.06f);
	CHECK(sim.Player(1)->health > 99.f);
	CHECK(sim.Item(cargo)->integrity > 99.f);
	CHECK(sim.Lift()->gates[1] > 0.95f && sim.Lift()->gates[0] < 0.05f);
	// En bas, on sort dans le sous-sol, et on rappelle la cabine pour remonter.
	sim.SetPlayerInput(1, Look(Eye(sim, 1), lift.gate - FVector3{0.f, lift.drop - 1.4f, 1.5f}, 1.f));
	Run(sim, 1.6f);
	CHECK(sim.Player(1)->feet.z < lift.gate.z);
	sim.Teleport(1, lift.center + FVector3{lift.half.x - 0.75f, -lift.drop, 0.f});
	Run(sim, 0.2f);
	Press(sim, 1, lift.Panel(0, -lift.drop));
	ASSERT_TRUE(Until(sim, 14.f, [&] { return !sim.Lift()->moving; }));
	CHECK_NEAR(sim.Player(1)->feet.y, 0.f, 0.06f);
	CHECK_NEAR(sim.Cart().feet.y, 0.f, 0.06f);
}

TEST(Repairs, WornFuseStaysInTheCabinet) {
	const uint64_t seed = SeedWith(MapId::PowerPlant, SystemEffect::OpenElevator);
	MissionSimulation sim;
	Start(sim, MapId::PowerPlant, seed);
	const int cabinet = IndexOf(sim.Level(), SystemEffect::OpenElevator);
	(void)sim.GiveTool(1, ItemKind::Screwdriver);
	const uint16_t fuse = sim.GiveTool(1, ItemKind::Fuse);
	(void)sim.GiveTool(1, ItemKind::Wrench, 0.f);
	// Il s'arrête en route : l'avancement reste acquis.
	CHECK(!Mend(sim, 1, cabinet, 1, 2.f));
	const float half = sim.Systems()[size_t(cabinet)].progress;
	CHECK(half > 0.3f && half < 0.7f);
	Run(sim, 1.f);
	CHECK_NEAR(sim.Systems()[size_t(cabinet)].progress, half, 0.01f);
	CHECK(Mend(sim, 1, cabinet, 1, 3.f));
	CHECK_EQ(int(sim.Player(1)->tools[1].id), 0);
	CHECK_EQ(int(sim.Item(fuse)->state), int(net::kItemBroken));
	CHECK_EQ(Count(sim.TakeEvents(), T::ToolWorn), 1);
	CHECK_EQ(sim.Player(1)->tools[2].uses, 0);
	CHECK_EQ(sim.Mission().brokenItems, 0u); // un fusible usé n'est pas de la casse
}

TEST(Repairs, ClientsFollowToolsLiftAndWater) {
	const uint64_t seed = SeedWith(MapId::WaterWorks, SystemEffect::DrainWater);
	MissionSimulation host, client;
	Start(host, MapId::WaterWorks, seed, 2);
	const uint16_t wrench = host.GiveTool(2, ItemKind::Wrench);
	uint32_t sequence = 0;
	const auto sync = [&] {
		++sequence;
		const auto snapshot = net::DecodeSnapshot(net::EncodeSnapshot(host.MakeSnapshot(sequence, uint64_t(sequence) * 50)));
		ASSERT_TRUE(snapshot.IsSome());
		client.ApplySnapshot(snapshot.Value(), 2);
		client.Step(0.05f);
		Run(host, 0.05f);
	};
	client.Reset(host.Setup(), GameMode::Client);
	sync();
	CHECK_EQ(client.Items().size(), host.Items().size());
	CHECK_EQ(client.Player(2)->tools[0].id, wrench);
	CHECK_EQ(client.Player(2)->hand.id, host.Player(2)->hand.id);
	for (const ItemView &i : host.Items()) {
		const ItemView c = *client.Item(i.id);
		CHECK_EQ(int(c.state), int(i.state));
		CHECK_EQ(int(c.kind), int(i.kind));
		CHECK_EQ(c.tools, i.tools);
	}
	for (size_t i = 0; i < host.Level().systems.size(); ++i)
		(void)host.FinishRepair(i);
	for (int i = 0; i < 100; ++i)
		sync();
	for (const SystemView &s : client.Systems())
		CHECK(s.repaired);
	ASSERT_TRUE(client.WaterLevel() && host.WaterLevel());
	CHECK_NEAR(*client.WaterLevel(), *host.WaterLevel(), 0.15f);
	for (int i = 0; i < 220; ++i)
		sync();
	CHECK(!client.WaterLevel() && !host.WaterLevel());
	(void)host.StartPlatform(1);
	if (host.Lift())
		CHECK_NEAR(client.Lift()->gates[0], host.Lift()->gates[0], 0.1f);
}
