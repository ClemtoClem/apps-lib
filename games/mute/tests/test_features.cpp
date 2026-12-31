// Meubles à portes, matières et physique du chariot.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>

#include <dataio/json.hpp>
#include <net/snapshot.hpp>

#include "mute/audio/sound_bank.hpp"
#include "support.hpp"

using namespace mute;
using namespace mute::test;
using T = SimEvent::Type;

namespace {

LevelBox StaticBox(const FVector3 &center, const FVector3 &half, Surface surface, int room) {
	LevelBox b;
	b.name = "test";
	b.center = center;
	b.half = half;
	b.surface = surface;
	b.room = int16_t(room);
	return b;
}

LevelData FlatLevel(FloorKind floor, Surface surface) {
	LevelData level;
	Room room;
	room.kind = RoomKind::Storage;
	room.box = {{-8.f, 0.f, -8.f}, {8.f, 3.2f, 8.f}};
	room.floor = surface;
	room.steps = floor;
	level.rooms.push_back(room);
	level.statics.push_back(StaticBox({0.f, -0.1f, 0.f}, {8.f, 0.1f, 8.f}, surface, 0));
	level.extractionCenter = level.cartPosition = {7.f, 0.f, 7.f};
	level.extractionHalf = {0.2f, 0.5f, 0.2f};
	level.playerSpawns.push_back({0.f, 0.f, 0.f});
	level.enemySpawns.push_back({-7.f, 0.f, -7.f});
	return level;
}

LevelData LockerLevel(PropKind prop, ItemKind kind, ItemKind second = ItemKind::Count, int secondContainer = 1) {
	LevelData level = FlatLevel(FloorKind::Hard, Surface::Concrete);
	PropSpawn a;
	a.kind = prop;
	a.position = {0.f, 0.f, -2.f};
	a.room = 0;
	level.props.push_back(a);
	LootSpawn loot;
	loot.id = 1;
	loot.kind = kind;
	loot.half = ItemDef(kind).half;
	loot.center = {0.f, 1.f, -2.f};
	loot.room = 0;
	loot.container = 0;
	level.loots.push_back(loot);
	if (second != ItemKind::Count) {
		PropSpawn b = a;
		b.position = {3.f, 0.f, -2.f};
		level.props.push_back(b);
		LootSpawn s;
		s.id = 2;
		s.kind = second;
		s.half = ItemDef(second).half;
		s.center = {3.f, 1.f, -2.f};
		s.room = 0;
		s.container = int16_t(secondContainer);
		level.loots.push_back(s);
	}
	level.cartPosition = {-6.f, 0.f, 6.f};
	return level;
}

void Start(MissionSimulation &sim, LevelData level) {
	sim.Reset(std::move(level), {}, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	Run(sim, 0.6f);
	(void)sim.TakeEvents();
}

void Stare(MissionSimulation &sim, const FVector3 &at, uint16_t flags = 0) {
	sim.SetPlayerInput(1, Look(Eye(sim, 1), at, 0.f, flags));
	Run(sim, 0.1f);
}

void Press(MissionSimulation &sim, const FVector3 &at, uint16_t held = 0) {
	Stare(sim, at, held);
	sim.SetPlayerInput(1, Look(Eye(sim, 1), at, 0.f, uint16_t(held | net::kInputInteract)));
	Run(sim, 0.1f);
	sim.SetPlayerInput(1, Look(Eye(sim, 1), at, 0.f, held));
	Run(sim, 0.1f);
}

/// Ouvre le compartiment devant lequel se tient le robot.
void OpenUp(MissionSimulation &sim, uint16_t index, uint16_t held = 0) {
	Press(sim, sim.Container(index)->center, held);
	CHECK(Until(sim, 2.5f, [&] { return sim.Container(index)->open >= 1.f; }));
}

const SimEvent *Find(const std::vector<SimEvent> &events, T type) {
	const auto it = std::find_if(events.begin(), events.end(), [&](const SimEvent &e) { return e.type == type; });
	return it == events.end() ? nullptr : &*it;
}

} // namespace

TEST(Materials, EveryMaterialHasItsOwnContactSound) {
	CHECK(ContactNoiseDb(2.f, 5.f, SurfaceMaterial::Metal, SurfaceMaterial::Metal, true) > ContactNoiseDb(2.f, 5.f, SurfaceMaterial::Metal, SurfaceMaterial::Wood, true) + 6.f);
	CHECK(ContactNoiseDb(2.f, 5.f, SurfaceMaterial::Metal, SurfaceMaterial::Metal, true) > ContactNoiseDb(2.f, 5.f, SurfaceMaterial::Metal, SurfaceMaterial::Fabric, true) + 12.f);
	CHECK(ContactNoiseDb(2.f, 5.f, SurfaceMaterial::Metal, SurfaceMaterial::Metal) > ContactNoiseDb(2.f, 5.f, SurfaceMaterial::Wood, SurfaceMaterial::Metal));
	CHECK(ContactDamage(5.f, 0.f, SurfaceMaterial::Plastic, SurfaceMaterial::Concrete) == 0.f);
	CHECK(ContactDamage(5.f, 1.f, SurfaceMaterial::Ceramic, SurfaceMaterial::Concrete) > ContactDamage(5.f, 1.f, SurfaceMaterial::Ceramic, SurfaceMaterial::Fabric));
	const SoundBank bank;
	for (size_t i = 0; i < size_t(SurfaceMaterial::Count); ++i) {
		const SurfaceMaterial m = SurfaceMaterial(i);
		CHECK(SlideSound(m) != ImpactSound(m));
		CHECK(BreakSound(m) != ImpactSound(m));
		CHECK(bank.Take(SlideSound(m)).size() > 1000);
	}
	CHECK(ContactSound(SurfaceMaterial::Metal, SurfaceMaterial::Metal, true).gain > ContactSound(SurfaceMaterial::Metal, SurfaceMaterial::Wood, true).gain);
	CHECK(ContactSound(SurfaceMaterial::Metal, SurfaceMaterial::Fabric, false).lowPassHz < ContactSound(SurfaceMaterial::Metal, SurfaceMaterial::Metal, false).lowPassHz);
}

TEST(Materials, FallingContactsUseObjectAndSurface) {
	const auto thrown = [](SurfaceMaterial surface, FloorKind floor, Surface wall) -> float {
		MissionSimulation sim;
		LevelData l = FlatLevel(floor, wall);
		const FVector3 half = ItemDef(ItemKind::Toolbox).half;
		l.loots.push_back({1, ItemKind::Toolbox, {0.f, half.y + 0.02f, -1.f}, half, 0.f, 0, -1});
		Start(sim, std::move(l));
		sim.Teleport(1, {0.f, 0.f, -1.f + 1.f});
		(void)sim.Grab(1, 1);
		CHECK_EQ(sim.Player(1)->heldItem, uint16_t(1));
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 0.6f, -5.f}));
		Run(sim, 0.2f);
		(void)sim.Drop(1, true);
		Run(sim, 1.2f);
		float loud = 0.f;
		for (const SimEvent &e : sim.TakeEvents()) {
			if (e.type != T::Impact)
				continue;
			CHECK(e.Material() == SurfaceMaterial::Metal);
			CHECK(e.ContactSurface() == surface);
			loud = std::max(loud, e.intensity);
		}
		return loud;
	};
	const float metal = thrown(SurfaceMaterial::Metal, FloorKind::Metal, Surface::MetalPlate);
	const float wood = thrown(SurfaceMaterial::Wood, FloorKind::Wood, Surface::Parquet);
	CHECK(metal > wood + 4.f);
}

TEST(Materials, PlasticDuckSurvivesWhatBreaksPorcelainVase) {
	CHECK(ItemDef(ItemKind::RubberDuck).material == SurfaceMaterial::Plastic);
	CHECK_EQ(ItemDef(ItemKind::RubberDuck).fragility, 0.f);
	CHECK(ContactDamage(8.f, ItemDef(ItemKind::RubberDuck).fragility, ItemDef(ItemKind::RubberDuck).material, SurfaceMaterial::Concrete) == 0.f);
	CHECK(ContactDamage(8.f, ItemDef(ItemKind::Vase).fragility, ItemDef(ItemKind::Vase).material, SurfaceMaterial::Concrete) > 80.f);

	const auto fallen = [](ItemKind kind) {
		MissionSimulation sim;
		LevelData level = FlatLevel(FloorKind::Hard, Surface::Concrete);
		const FVector3 half = ItemDef(kind).half;
		level.loots.push_back({1, kind, {0.f, 2.8f, -2.f}, half, 0.f, 0, -1});
		Start(sim, std::move(level));
		Run(sim, 1.2f);
		return std::pair{sim.Item(1)->state, sim.Item(1)->integrity};
	};
	const auto [duckState, duckIntegrity] = fallen(ItemKind::RubberDuck);
	CHECK_EQ(int(duckState), int(net::kItemWorld));
	CHECK_EQ(duckIntegrity, 100.f);
	const auto [vaseState, vaseIntegrity] = fallen(ItemKind::Vase);
	CHECK_EQ(int(vaseState), int(net::kItemBroken));
	CHECK_EQ(vaseIntegrity, 0.f);
}

TEST(Materials, MetalSlidesLoudlyOnMetal) {
	const auto slid = [](FloorKind floor, Surface surface) {
		MissionSimulation sim;
		LevelData level = FlatLevel(floor, surface);
		const FVector3 half = ItemDef(ItemKind::Toolbox).half;
		level.loots.push_back({1, ItemKind::Toolbox, {0.f, half.y + 0.02f, 0.f}, half, 0.f, 0, -1});
		Start(sim, std::move(level));
		sim.Teleport(1, {0.f, 0.f, 1.2f});
		CHECK(sim.Grab(1, 1));
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 0.25f, -5.f}));
		Run(sim, 0.1f);
		(void)sim.Drop(1, true);
		Run(sim, 2.2f);
		float loud = 0.f;
		bool any = false;
		for (const SimEvent &e : sim.TakeEvents())
			if (e.type == T::Slide && e.subject == 1) {
				any = true;
				CHECK(e.Material() == SurfaceMaterial::Metal);
				CHECK(e.ContactSurface() == ContactMaterialOf(floor));
				loud = std::max(loud, e.intensity);
			}
		return std::pair{any, loud};
	};
	const auto [metalAny, metalLoud] = slid(FloorKind::Metal, Surface::MetalPlate);
	const auto [woodAny, woodLoud] = slid(FloorKind::Wood, Surface::Parquet);
	CHECK(metalAny);
	CHECK(woodAny);
	CHECK(metalLoud > woodLoud + 4.f);
}

TEST(Containers, EveryCompartmentLiesWithinItsFurniture) {
	int kinds = 0;
	for (size_t i = 0; i < size_t(PropKind::Count); ++i) {
		const PropKind kind = PropKind(i);
		const FVector3 size = PropDef(kind).size;
		kinds += HasOpenable(kind);
		for (const Compartment &c : CompartmentsOf(kind)) {
			for (const float side : {-1.f, 1.f}) {
				CHECK_LE(std::abs(c.inside.x + side * c.room.x), size.x * 0.5f);
				CHECK_LE(std::abs(c.inside.z + side * c.room.z), size.z * 0.5f);
			}
			CHECK_GE(c.inside.y - c.room.y, 0.f);
			CHECK_LE(c.inside.y + c.room.y, size.y);
			CHECK_LE(c.front.z, size.z * 0.5f + 0.02f);
			CHECK_EQ(c.travel > 0.f, c.motion == LeafMotion::Drawer);
			CHECK(FitsIn(c, ItemDef(ItemKind::Jewels).half)); // il y a toujours de quoi y cacher quelque chose
		}
	}
	CHECK_GE(kinds, 14);
}

TEST(Containers, DepotAndBuildingsHideObjectsInFurniture) {
	const auto hidden = [](const LevelData &level) {
		int count = 0;
		for (const LootSpawn &l : level.loots) {
			if (l.container < 0)
				continue;
			++count;
			ASSERT_TRUE(size_t(l.container) < level.props.size());
			const auto shapes = CompartmentsOf(level.props[size_t(l.container)].kind);
			ASSERT_TRUE(l.compartment < shapes.size());
			CHECK(FitsIn(shapes[l.compartment], ItemDef(l.kind).half));
			for (const LootSpawn &o : level.loots) // un seul objet par compartiment
				CHECK(o.id == l.id || o.container != l.container || o.compartment != l.compartment);
		}
		CHECK_GE(count, 2);
	};
	hidden(MakeLevel(MapId::Facility, 3));
	for (const MapId map : {MapId::Apartments, MapId::Offices, MapId::Mall, MapId::Museum, MapId::PowerPlant})
		for (uint64_t seed = 1; seed <= 2; ++seed)
			hidden(MakeLevel(map, seed * 13));
}

TEST(Containers, ALockerOpensAndTheHiddenItemComesOutInFront) {
	for (const int quarter : {0, 1, 2, 3}) {
		MissionSimulation sim;
		LevelData level = LockerLevel(PropKind::Locker, ItemKind::Vase);
		level.props[0].position = {};
		level.props[0].quarter = uint8_t(quarter);
		Start(sim, std::move(level));
		const FVector3 front = sim.Container(0)->front;
		sim.Teleport(1, sim.Container(0)->center * FVector3{1.f, 0.f, 1.f} + front * 1.1f);
		Stare(sim, sim.Container(0)->center);
		ASSERT_EQ(int(sim.AimOf(1).kind), int(Aim::Kind::Container));
		ASSERT_EQ(int(sim.AimOf(1).id), 0);
		CHECK_EQ(sim.Container(0)->item, uint16_t(1));
		CHECK_EQ(sim.Container(1)->item, uint16_t(0));
		(void)sim.TakeEvents();
		OpenUp(sim, 0);
		CHECK_EQ(sim.Container(1)->open, 0.f); // l'autre porte n'a pas bougé
		CHECK_EQ(Count(sim.TakeEvents(), T::ContainerOpen), 1);
		// Dans l'ouverture, c'est l'objet qu'on vise ; accroupi, il sort sans bruit ni dégât.
		sim.SetPlayerInput(1, Look(Eye(sim, 1), sim.Item(1)->center, 0.f, net::kInputCrouch));
		Run(sim, 0.4f);
		Stare(sim, sim.Item(1)->center, net::kInputCrouch);
		ASSERT_EQ(int(sim.AimOf(1).kind), int(Aim::Kind::Item));
		(void)sim.TakeEvents();
		Press(sim, sim.Item(1)->center, net::kInputCrouch);
		ASSERT_EQ(sim.Player(1)->heldItem, uint16_t(1));
		CHECK_GT(sim.Item(1)->center.Dot(front), 0.2f); // devant le meuble, pas dans le mur
		CHECK_EQ(sim.Item(1)->integrity, 100.f);
		for (const SimEvent &e : sim.TakeEvents())
			CHECK_LT(e.intensity, 45.f);
		CHECK_EQ(sim.Container(0)->item, uint16_t(0));
	}
}

TEST(Containers, EveryDoorAndDrawerOpensAlone) {
	for (size_t k = 0; k < size_t(PropKind::Count); ++k) {
		const PropKind kind = PropKind(k);
		const auto shapes = CompartmentsOf(kind);
		for (size_t target = 0; target < shapes.size(); ++target) {
			MissionSimulation sim;
			LevelData level = LockerLevel(kind, ItemKind::Jewels);
			level.loots.clear();
			Start(sim, std::move(level));
			ASSERT_EQ(sim.Containers().size(), shapes.size());
			const FVector3 at = sim.Container(uint16_t(target))->center;
			sim.Teleport(1, {at.x, 0.f, -2.f + PropDef(kind).size.z * 0.5f + 0.9f});
			OpenUp(sim, uint16_t(target));
			for (const ContainerView &c : sim.Containers())
				CHECK_EQ(c.open, c.compartment == target ? 1.f : 0.f);
		}
	}
}

TEST(Containers, MetalLockerPunishesCarelessExtraction) {
	const auto pulled = [](PropKind prop, ItemKind kind, uint16_t flags) {
		MissionSimulation sim;
		Start(sim, LockerLevel(prop, kind));
		sim.Teleport(1, sim.Container(0)->center * FVector3{1.f, 0.f, 1.f} + FVector3{0.f, 0.f, 1.f});
		OpenUp(sim, 0);
		(void)sim.TakeEvents();
		Press(sim, sim.Item(1)->center, flags);
		CHECK_EQ(sim.Player(1)->heldItem, uint16_t(1));
		const auto events = sim.TakeEvents();
		const SimEvent *slide = Find(events, T::Slide);
		return std::pair{sim.Item(1)->integrity, slide ? slide->intensity : 0.f};
	};
	const auto [vase, vaseDb] = pulled(PropKind::Locker, ItemKind::Vase, 0);
	CHECK_LT(vase, 95.f); // la porcelaine racle la tôle
	CHECK_GT(vaseDb, kAlarmThresholdDb);
	const auto [duck, duckDb] = pulled(PropKind::Locker, ItemKind::RubberDuck, 0);
	CHECK_EQ(duck, 100.f);
	const auto [box, boxDb] = pulled(PropKind::ElectricCabinet, ItemKind::GoldBar, 0);
	CHECK_GT(boxDb, duckDb + 8.f); // métal contre métal
	const auto [wood, woodDb] = pulled(PropKind::Wardrobe, ItemKind::Vase, 0);
	CHECK_EQ(wood, 100.f);
	CHECK_LT(woodDb, kAlarmThresholdDb);
	const auto [soft, softDb] = pulled(PropKind::Locker, ItemKind::Vase, net::kInputCrouch);
	CHECK_EQ(soft, 100.f);
	CHECK_EQ(softDb, 0.f);
}

TEST(Containers, DrawersOpenOneByOneAndCarryTheirContent) {
	MissionSimulation sim;
	Start(sim, LockerLevel(PropKind::FilingCabinet, ItemKind::GoldBar));
	ASSERT_EQ(sim.Containers().size(), size_t(4));
	sim.Teleport(1, {0.f, 0.f, -0.5f});
	const float inside = sim.Item(1)->center.z;
	OpenUp(sim, 0);
	for (const uint16_t other : {uint16_t(1), uint16_t(2), uint16_t(3)})
		CHECK_EQ(sim.Container(other)->open, 0.f);
	CHECK_NEAR(sim.Item(1)->center.z, inside + 0.44f, 0.01f);
	// On le referme par sa façade, l'objet dedans.
	(void)sim.TakeEvents();
	Press(sim, sim.Container(0)->center + FVector3{0.f, -0.02f, 0.46f});
	CHECK(Until(sim, 2.f, [&] { return sim.Container(0)->open <= 0.f; }));
	CHECK_EQ(Count(sim.TakeEvents(), T::ContainerClose), 1); // entendu quand il bute
	CHECK_NEAR(sim.Item(1)->center.z, inside, 0.01f);
}

TEST(Containers, ItemsArePutAwayAndFoundAgain) {
	MissionSimulation sim;
	Start(sim, LockerLevel(PropKind::Locker, ItemKind::Vase));
	sim.Teleport(1, sim.Container(0)->center * FVector3{1.f, 0.f, 1.f} + FVector3{0.f, 0.f, 1.1f});
	OpenUp(sim, 0);
	Press(sim, sim.Item(1)->center);
	ASSERT_EQ(sim.Player(1)->heldItem, uint16_t(1));
	Stare(sim, sim.Container(0)->center);
	ASSERT_EQ(int(sim.AimOf(1).kind), int(Aim::Kind::Container));
	CHECK(sim.Hud(1).aimStow);
	Press(sim, sim.Container(0)->center);
	CHECK_EQ(sim.Player(1)->heldItem, uint16_t(0));
	CHECK_EQ(int(sim.Item(1)->state), int(net::kItemHidden));
	CHECK_EQ(sim.Container(0)->item, uint16_t(1));
	const auto events = sim.TakeEvents();
	const SimEvent *placed = Find(events, T::Place);
	ASSERT_TRUE(placed != nullptr);
	CHECK(placed->ContactSurface() == SurfaceMaterial::Metal);
}

TEST(Containers, SlammingADrawerKnocksItsContent) {
	const auto shut = [](uint16_t flags) {
		MissionSimulation sim;
		Start(sim, LockerLevel(PropKind::FilingCabinet, ItemKind::Jewels));
		sim.Teleport(1, {0.f, 0.f, -0.5f});
		CHECK(sim.SetContainerOpen(0, true));
		Run(sim, 0.1f);
		(void)sim.TakeEvents();
		Press(sim, sim.Container(0)->center + FVector3{0.f, -0.02f, 0.46f}, flags);
		CHECK(Until(sim, 2.5f, [&] { return sim.Container(0)->open <= 0.f; }));
		const auto events = sim.TakeEvents();
		const SimEvent *close = Find(events, T::ContainerClose);
		return std::pair{sim.Item(1)->integrity, close ? close->intensity : 0.f};
	};
	const auto [slammed, loud] = shut(net::kInputSprint);
	const auto [eased, quiet] = shut(net::kInputCrouch);
	CHECK_LT(slammed, 100.f);
	CHECK_EQ(eased, 100.f);
	CHECK_GT(loud, kAlarmThresholdDb);
	CHECK_LT(quiet, 45.f);
}

TEST(Containers, ClientsSeeOpeningsAndHiddenItems) {
	MissionSetup setup;
	setup.map = MapId::Apartments;
	setup.seed = 4;
	MissionSimulation host, client;
	host.Reset(setup, GameMode::Host);
	client.Reset(setup, GameMode::Client);
	host.SetDirector(false);
	(void)host.AddPlayer(1, "host");
	(void)host.AddPlayer(2, "client");
	host.BeginMission();
	uint16_t index = 0, item = 0;
	for (const ContainerView &c : host.Containers())
		if (c.item != 0) {
			index = c.index;
			item = c.item;
		}
	ASSERT_TRUE(item != 0);
	uint32_t sequence = 0;
	const auto sync = [&] {
		for (int i = 0; i < 10; ++i) {
			++sequence;
			client.ApplySnapshot(host.MakeSnapshot(sequence, sequence * 50), 2);
			Run(host, 0.05f);
			Run(client, 0.05f);
		}
	};
	CHECK(host.SetContainerOpen(index, true));
	sync();
	CHECK_EQ(client.Containers().size(), host.Containers().size());
	CHECK_GT(client.Container(index)->open, 0.95f);
	CHECK_EQ(client.Container(index)->item, item);
	CHECK(host.SetContainerOpen(index, false));
	sync();
	CHECK_LT(client.Container(index)->open, 0.05f);
}

TEST(Cart, HeavierLoadsAccelerateLessAndCoastLonger) {
	const auto run = [](bool heavy) -> std::pair<float, float> {
		MissionSimulation sim;
		LevelData level = FlatLevel(FloorKind::Metal, Surface::MetalPlate);
		const FVector3 barHalf = ItemDef(ItemKind::GoldBar).half;
		for (int i = 0; i < 5; ++i) {
			const uint16_t id = uint16_t(i + 1);
			level.loots.push_back({id, ItemKind::GoldBar, {-4.f + float(i) * 1.5f, barHalf.y + 0.02f, 5.f}, barHalf, 0.f, 0, -1});
		}
		Start(sim, std::move(level));
		sim.MoveCart({0.f, 0.f, 2.f}, 0.f);
		if (heavy)
			for (uint16_t id = 1; id <= 5; ++id)
				(void)sim.LoadCart(id);
		sim.Teleport(1, {0.f, 0.f, 3.2f});
		Stare(sim, sim.Cart().feet + FVector3{0.f, 0.95f, 0.78f});
		Press(sim, sim.Cart().feet + FVector3{0.f, 0.95f, 0.78f});
		CHECK(sim.Player(1)->pushing);
		const FVector3 start = sim.Cart().feet;
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, -8.f}, 1.f));
		Run(sim, 0.6f);
		const float moved = start.Distance(sim.Cart().feet);
		Run(sim, 1.4f);
		// On retient le chariot sans le lâcher : chargé, il emmène le robot plus loin.
		const FVector3 stop = sim.Cart().feet;
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, -8.f}));
		Run(sim, 2.f);
		CHECK_LT(sim.Cart().speed, 0.1f);
		return std::pair{moved, stop.Distance(sim.Cart().feet)};
	};
	const auto [lightMoved, lightStop] = run(false);
	const auto [heavyMoved, heavyStop] = run(true);
	CHECK_LT(heavyMoved, lightMoved * 0.6f);
	CHECK_GT(heavyStop, lightStop * 1.2f); // bien qu'il roule moins vite
}

TEST(Cart, SwingsAroundTheRobotThatTurnsBack) {
	const auto swing = [](int bars) {
		MissionSimulation sim;
		LevelData level = FlatLevel(FloorKind::Hard, Surface::Concrete);
		const FVector3 half = ItemDef(ItemKind::GoldBar).half;
		for (int i = 0; i < 5; ++i)
			level.loots.push_back({uint16_t(i + 1), ItemKind::GoldBar, {-6.f + 0.9f * float(i), half.y + 0.02f, 7.f}, half, 0.f, 0, -1});
		Start(sim, std::move(level));
		sim.MoveCart({0.f, 0.f, 0.f}, 0.f);
		for (int i = 0; i < bars; ++i)
			CHECK(sim.LoadCart(uint16_t(i + 1)));
		sim.Teleport(1, {0.f, 0.f, 1.2f});
		Press(sim, sim.Cart().feet + FVector3{0.f, 0.95f, 0.78f});
		CHECK(sim.Player(1)->pushing);
		PlayerSimInput in;
		in.yaw = 3.1f; // d'un coup, en marchant
		in.moveForward = 1.f;
		sim.SetPlayerInput(1, in);
		float seconds = 0.f;
		CHECK(Until(sim, 5.f, [&] {
			seconds += kSimDt;
			CHECK_GT(sim.Player(1)->feet.Distance(sim.Cart().feet), 0.5f); // il ne traverse pas le robot
			return std::abs(sim.Cart().yaw - 3.1f) < 0.1f;
		}));
		Run(sim, 0.5f);
		CHECK(sim.Player(1)->pushing);
		CHECK_GT(sim.Cart().feet.z, sim.Player(1)->feet.z + 0.7f);
		return seconds;
	};
	CHECK_GT(swing(5), swing(0) * 1.3f); // chargé, il tourne moins vite
}

/// Pousse sept objets variés pendant deux secondes, puis tourne d'un quart de tour.
static std::vector<SimEvent> Haul(MissionSimulation &sim, uint16_t flags) {
	LevelData level = FlatLevel(FloorKind::Hard, Surface::Concrete);
	const std::array kinds = {ItemKind::Vase, ItemKind::Radio, ItemKind::Jewels, ItemKind::Toolbox, ItemKind::Clock, ItemKind::Monitor, ItemKind::RubberDuck};
	for (size_t i = 0; i < kinds.size(); ++i) {
		const FVector3 half = ItemDef(kinds[i]).half;
		level.loots.push_back({uint16_t(i + 1), kinds[i], {-6.f + 0.9f * float(i), half.y + 0.02f, 6.f}, half, 0.f, 0, -1});
	}
	Start(sim, std::move(level));
	sim.MoveCart({0.f, 0.f, 4.f}, 0.f);
	for (size_t i = 0; i < kinds.size(); ++i)
		CHECK(sim.LoadCart(uint16_t(i + 1)));
	sim.Teleport(1, {0.f, 0.f, 5.2f});
	Press(sim, sim.Cart().feet + FVector3{0.f, 0.95f, 0.78f});
	CHECK(sim.Player(1)->pushing);
	(void)sim.TakeEvents();
	PlayerSimInput in;
	in.flags = flags;
	in.moveForward = 1.f;
	sim.SetPlayerInput(1, in);
	Run(sim, 2.f);
	in.yaw = -1.57f;
	sim.SetPlayerInput(1, in);
	Run(sim, 1.2f);
	in.moveForward = 0.f;
	sim.SetPlayerInput(1, in);
	Run(sim, 1.5f);
	return sim.TakeEvents();
}

TEST(Cart, CarefulDrivingKeepsTheLoadHastyDrivingDoesNot) {
	MissionSimulation careful, hasty;
	const auto calm = Haul(careful, net::kInputCrouch), rough = Haul(hasty, net::kInputSprint);
	const auto noises = [](const std::vector<SimEvent> &events) { return Count(events, T::Impact) + Count(events, T::Slide); };
	CHECK_EQ(careful.Cart().count, 7);
	for (const ItemView &i : careful.Items())
		CHECK(IsTool(i.kind) || i.integrity > 97.f); // une boîte contient des outils déjà usés
	CHECK_GT(noises(rough), noises(calm));
	CHECK_GE(Count(rough, T::Impact), 5);
	CHECK(hasty.Cart().count < 7);
	CHECK_EQ(hasty.Item(7)->integrity, 100.f); // le canard ne craint rien
}

TEST(Cart, ViolentShockThrowsUnstableCargoAndMakesNoise) {
	MissionSimulation sim;
	LevelData level = FlatLevel(FloorKind::Hard, Surface::Concrete);
	// Un mur droit devant le chariot.
	level.statics.push_back(StaticBox({0.f, 1.5f, -5.f}, {4.f, 1.5f, 0.12f}, Surface::Concrete, 0));
	const FVector3 half = ItemDef(ItemKind::Vase).half;
	level.loots.push_back({1, ItemKind::Vase, {4.f, half.y + 0.02f, 5.f}, half, 0.f, 0, -1});
	level.loots.push_back({2, ItemKind::Vase, {5.f, half.y + 0.02f, 5.f}, half, 0.f, 0, -1});
	Start(sim, std::move(level));
	sim.MoveCart({0.f, 0.f, 3.f}, 0.f);
	ASSERT_TRUE(sim.LoadCart(1));
	ASSERT_TRUE(sim.LoadCart(2));
	sim.Teleport(1, {0.f, 0.f, 4.25f});
	Stare(sim, sim.Cart().feet + FVector3{0.f, 0.95f, 0.78f});
	Press(sim, sim.Cart().feet + FVector3{0.f, 0.95f, 0.78f});
	ASSERT_TRUE(sim.Player(1)->pushing);
	(void)sim.TakeEvents();
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, -8.f}, 1.f, net::kInputSprint));
	const bool fell = Until(sim, 5.f, [&] {
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, -8.f}, 1.f, net::kInputSprint));
		return sim.Cart().count < 2 || sim.Item(1)->integrity < 100.f || sim.Item(2)->integrity < 100.f;
	});
	CHECK(fell);
	const auto events = sim.TakeEvents();
	bool heard = false;
	for (const SimEvent &e : events)
		if ((e.type == T::Impact || e.type == T::Slide) && e.intensity > 40.f && (e.subject == 1 || e.subject == 2 || e.kind == uint8_t(ItemKind::Toolbox)))
			heard = true;
	CHECK(heard);
}

TEST(Cart, PlacedObjectsSoundDifferentOnMetalAndWood) {
	MissionSimulation sim;
	LevelData level = FlatLevel(FloorKind::Wood, Surface::Parquet);
	const FVector3 half = ItemDef(ItemKind::Toolbox).half;
	level.loots.push_back({1, ItemKind::Toolbox, {0.f, half.y + 0.02f, -1.f}, half, 0.f, 0, -1});
	Start(sim, std::move(level));
	sim.Teleport(1, {0.f, 0.f, 0.f});
	Stare(sim, sim.Item(1)->center);
	ASSERT_TRUE(sim.Grab(1, 1));
	sim.Teleport(1, {0.f, 0.f, 4.f});
	Stare(sim, {0.f, 0.f, 0.f});
	(void)sim.Drop(1, false);
	Run(sim, 1.2f);
	bool placed = false;
	for (const SimEvent &e : sim.TakeEvents()) {
		if (e.type != T::Place && e.type != T::Impact)
			continue;
		if (e.subject != 1)
			continue;
		placed = true;
		CHECK(e.Material() == SurfaceMaterial::Metal);
		CHECK(e.ContactSurface() == SurfaceMaterial::Wood);
	}
	CHECK(placed);
	(void)sim;
}

TEST(Containers, ModelsFollowTheCatalogue) {
	const std::filesystem::path path = ResolveAsset("models/props.json");
	std::error_code ec;
	if (!std::filesystem::exists(path, ec))
		SKIP("modèles Sandbox absents");
	const auto parsed = dataio::LoadJsonFile(path.string());
	ASSERT_TRUE(parsed && parsed.Value()->IsObject());
	for (size_t i = 0; i < size_t(PropKind::Count); ++i) {
		const auto shapes = CompartmentsOf(PropKind(i));
		if (shapes.empty())
			continue;
		const auto entry = parsed.Value()->Get((std::string("Prop_") + PropDef(PropKind(i)).id).c_str());
		ASSERT_TRUE(entry && entry->IsObject());
		const auto pivots = entry->Get("pivots");
		ASSERT_TRUE(pivots && pivots->IsObject());
		size_t leaves = 0;
		for (size_t k = 0; k < shapes.size(); ++k) {
			const Compartment &c = shapes[k];
			const auto hinge = [&](const char *part, float x) {
				const auto pivot = pivots->Get((part + std::to_string(k)).c_str());
				ASSERT_TRUE(pivot && pivot->IsArray());
				CHECK_NEAR(pivot->At(0)->AsFloat(), x, 0.03f);
				CHECK_NEAR(pivot->At(1)->AsFloat(), c.front.y, 0.03f);
				CHECK_NEAR(pivot->At(2)->AsFloat(), c.front.z, 0.03f);
				++leaves;
			};
			if (c.motion == LeafMotion::Drawer)
				hinge("drawer_", c.front.x);
			if (c.motion == LeafMotion::HingeLeft)
				hinge("door_l_", c.front.x - c.halfWidth);
			if (c.motion == LeafMotion::HingeRight)
				hinge("door_r_", c.front.x + c.halfWidth);
		}
		CHECK_EQ(leaves, pivots->GetSize()); // aucune porte dessinée qui ne s'ouvre pas
	}
}
