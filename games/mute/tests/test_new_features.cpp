// Nouveaux systèmes : butin contextuel, outils/caisses, livres, TV/téléphone, chaise roulante,
// chariot à slots indépendants, rotation manuelle et synchronisation réseau.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include <net/snapshot.hpp>

#include "mute/core/loot.hpp"
#include "support.hpp"

using namespace mute;
using namespace mute::test;
using T = SimEvent::Type;

namespace {

struct Scene {
	LevelData level;
	int north = 0;
	int south = 0;
	uint16_t nextId = 1;
};

Scene EmptyScene() {
	Scene s;
	s.level = BuiltinFacilityLevel();
	s.level.loots.clear();
	s.level.props.clear();
	s.level.props.shrink_to_fit();
	s.north = s.level.RoomAt({0.f, 0.1f, -2.f});
	s.south = s.level.RoomAt({0.f, 0.1f, 2.f});
	return s;
}

int AddProp(Scene &s, PropKind kind, const FVector3 &at, uint8_t quarter = 0) {
	PropSpawn p;
	p.kind = kind;
	p.position = at;
	p.quarter = quarter;
	p.room = s.level.RoomAt(at + FVector3{0.f, 0.1f, 0.f});
	s.level.props.push_back(p);
	return int(s.level.props.size() - 1);
}

uint16_t AddLoot(Scene &s, ItemKind kind, const FVector3 &feet, float yaw = 0.f, bool plugged = false, int socket = -1) {
	LootSpawn l;
	l.id = s.nextId++;
	l.kind = kind;
	l.half = ItemDef(kind).half;
	l.center = feet + FVector3{0.f, l.half.y + 0.012f, 0.f};
	l.yaw = yaw;
	l.room = s.level.RoomAt(feet + FVector3{0.f, 0.1f, 0.f});
	l.plugged = plugged;
	l.socketProp = int16_t(socket);
	s.level.loots.push_back(l);
	return l.id;
}

void StartScene(MissionSimulation &sim, LevelData level, int players = 1, float settle = 0.6f) {
	MissionSetup setup;
	setup.difficulty = Difficulty::Standard;
	setup.quota = 1000000;
	sim.Reset(std::move(level), setup, GameMode::Solo);
	sim.SetDirector(false);
	for (int i = 1; i <= players; ++i)
		(void)sim.AddPlayer(uint16_t(i), "robot-" + std::to_string(i));
	sim.BeginMission();
	Run(sim, settle);
	(void)sim.TakeEvents();
}

void StandNear(MissionSimulation &sim, uint16_t player, const FVector3 &at) {
	sim.Teleport(player, {at.x, 0.f, at.z + 0.75f});
	Run(sim, 0.1f);
}

void LookAt(MissionSimulation &sim, uint16_t player, const FVector3 &at, uint16_t flags = 0, uint8_t slot = 0) {
	PlayerSimInput in = Look(Eye(sim, player), at, 0.f, flags);
	in.slot = slot;
	sim.SetPlayerInput(player, in);
}

bool SameQ(const FQuaternion &a, const FQuaternion &b, float tolerance = 0.01f) { return std::abs(a.Dot(b)) > 1.f - tolerance; }

const SimEvent *FindEvent(const std::vector<SimEvent> &events, T type) {
	const auto it = std::ranges::find_if(events.begin(), events.end(), [&](const SimEvent &e) { return e.type == type; });
	return it == events.end() ? nullptr : &*it;
}

int CountEvents(const std::vector<SimEvent> &events, T type) {
	return int(std::count_if(events.begin(), events.end(), [&](const SimEvent &e) { return e.type == type; }));
}

} // namespace

// ── Butin contextuel ─────────────────────────────────────────────────────────

TEST(Loot, ContextualTablesCoverAllMapsAndZones) {
	CHECK(LootContextOf(PropKind::Desk) == LootContext::DeskDrawer);
	CHECK(LootContextOf(PropKind::ToolCabinet) == LootContext::OfficeCabinet);
	CHECK(LootContextOf(PropKind::Bookshelf) == LootContext::Bookshelf);
	CHECK(LootContextOf(PropKind::ShopShelf) == LootContext::Bookshelf);
	CHECK(LootContextOf(PropKind::TVStand) == LootContext::TVStand);
	CHECK(LootContextOf(PropKind::ConferenceTable) == LootContext::MeetingTable);
	CHECK(LootContextOf(PropKind::Nightstand) == LootContext::Nightstand);
	for (int m = 0; m < int(MapId::Count); ++m) {
		const MapId map = MapId(m);
		const LootTable &table = LootTableOf(map);
		CHECK(table.pristineBookChance > 0.05f && table.pristineBookChance < 0.95f);
		Dice dice(9001u + uint64_t(m) * 77u);
		for (size_t c = 0; c < size_t(LootContext::Count); ++c) {
			const LootContext context = LootContext(c);
			const std::vector<LootEntry> entries = LootEntries(map, context);
			CHECK(!entries.empty());
			for (const LootEntry &e : entries)
				CHECK(LootContextAccepts(context, e.kind));
			std::map<ItemKind, int> counts;
			for (int n = 0; n < 1000; ++n) {
				const ItemKind kind = SampleLoot(map, context, dice, RoomKind::Count);
				CHECK(LootContextAccepts(context, kind));
				++counts[kind];
			}
			int total = 0;
			for (const auto &[kind, count] : counts)
				total += count;
			CHECK_EQ(total, 1000);
			if (context == LootContext::Bookshelf) {
				int books = 0, pristine = 0;
				for (const auto &[kind, count] : counts)
					if (IsBook(kind)) {
						books += count;
						if (kind == ItemKind::BookPristine)
							pristine += count;
					}
				CHECK_GT(books, 500);
				const float share = books > 0 ? float(pristine) / float(books) : 0.f;
				CHECK(share > 0.21f && share < 0.40f);
			}
		}
	}
	// Les zones modifient les poids : au labo, le disque de stockage pèse plus lourd qu'ailleurs.
	const auto weight = [](std::vector<LootEntry> entries, ItemKind kind) {
		for (const LootEntry &e : entries)
			if (e.kind == kind)
				return e.weight;
		return 0.f;
	};
	const float normal = weight(LootEntries(MapId::Research, LootContext::OfficeCabinet, RoomKind::Count), ItemKind::StorageDisk);
	const float lab = weight(LootEntries(MapId::Research, LootContext::OfficeCabinet, RoomKind::Lab), ItemKind::StorageDisk);
	CHECK_GT(lab, normal * 1.5f);
	CHECK(LootContextAccepts(LootContext::DeskDrawer, ItemKind::Cassette));
	CHECK(LootContextAccepts(LootContext::TVStand, ItemKind::DVDPlayer));
	CHECK(LootContextAccepts(LootContext::MeetingTable, ItemKind::CordedPhone));
	CHECK(!LootContextAccepts(LootContext::TVStand, ItemKind::Wrench));
}

// ── Outils : armoire à emplacements et caisse portative ─────────────────────

TEST(Tools, CabinetStoresSelectedToolAndChestMenuWorks) {
	Scene scene = EmptyScene();
	const int cabinet = AddProp(scene, PropKind::ToolCabinet, {3.8f, 0.f, -3.3f}, 0);
	const FVector3 cabinetFront = scene.level.props[size_t(cabinet)].Point({0.f, 0.f, 0.6f});
	scene.level.loots.push_back({scene.nextId++, ItemKind::ToolChest, {1.f, ItemDef(ItemKind::ToolChest).half.y + 0.012f, -1.5f}, ItemDef(ItemKind::ToolChest).half, 0.f, scene.north});
	const uint16_t chestId = scene.nextId - 1;
	MissionSimulation sim;
	StartScene(sim, scene.level);
	CHECK_EQ(BoxSlots(ItemKind::ToolChest), size_t(kToolChestSlots));
	CHECK_EQ(BoxSlots(ItemKind::Toolbox), size_t(kToolboxSlots));
	CHECK(IsToolBox(ItemKind::ToolChest));
	ASSERT_TRUE(sim.Item(chestId).has_value());
	CHECK_EQ(int(sim.Item(chestId)->kind), int(ItemKind::ToolChest));
	// La caisse se garnit au déploiement et réfuse au-delà de six outils.
	while (sim.PackTool(chestId, ItemKind::Screwdriver))
		;
	CHECK_EQ(int(sim.ToolsIn(chestId).size()), int(kToolChestSlots));
	CHECK(!sim.PackTool(chestId, ItemKind::Wrench));
	// Menu : ouvrir, prendre un outil, le reposer, fermer.
	sim.Teleport(1, {1.f, 0.f, -0.8f});
	Run(sim, 0.1f);
	CHECK(sim.OpenChest(1, chestId));
	const std::vector<ToolView> before = sim.ToolsIn(chestId);
	ASSERT_TRUE(!before.empty());
	CHECK(sim.ChestTake(1, chestId, before.front().id));
	CHECK_EQ(int(sim.ToolsIn(chestId).size()), int(kToolChestSlots - 1));
	CHECK_EQ(int(sim.Player(1)->tools[0].id), int(before.front().id));
	CHECK(sim.ChestDeposit(1, chestId));
	CHECK_EQ(int(sim.ToolsIn(chestId).size()), int(kToolChestSlots));
	sim.CloseChest(1);
	const auto chestEvents = sim.TakeEvents();
	CHECK(CountEvents(chestEvents, T::ChestOpen) >= 1);
	CHECK(CountEvents(chestEvents, T::ChestClose) >= 1);
	CHECK(CountEvents(chestEvents, T::ToolPacked) >= 2);

	// Armoire : l'outil sélectionné va dans le premier emplacement libre, avec bruit métallique.
	const uint16_t wrench = sim.GiveTool(1, ItemKind::Wrench);
	ASSERT_TRUE(wrench != 0);
	(void)sim.TakeEvents();
	CHECK(sim.StoreToolInCabinet(1, uint16_t(cabinet)));
	const auto stored = sim.TakeEvents();
	const SimEvent *ev = FindEvent(stored, T::ToolStored);
	ASSERT_TRUE(ev != nullptr);
	CHECK_EQ(int(ev->subject), int(wrench));
	CHECK_EQ(int(ev->kind), int(ItemKind::Wrench));
	CHECK_GT(ev->intensity, 20.f);
	CHECK_LT(ev->intensity, 56.f);
	const std::array<ToolView, 4> cabinetTools = sim.CabinetTools(uint16_t(cabinet));
	CHECK_EQ(int(cabinetTools[0].id), int(wrench));
	CHECK_EQ(int(sim.Player(1)->tools[0].id), 0);
	// Viser l'armoire expose ses emplacements dans le HUD.
	sim.Teleport(1, cabinetFront);
	Run(sim, 0.15f);
	LookAt(sim, 1, sim.Container(0)->center);
	Run(sim, 0.15f);
	const HudState hud = sim.Hud(1);
	CHECK_EQ(int(hud.aim.kind), int(Aim::Kind::Container));
	CHECK(hud.aimCabinet);
	CHECK_EQ(hud.cabinetUsed, 1);
	// Maintenir E en visant l'armoire avec un outil sélectionné le repose dans l'emplacement suivant.
	const uint16_t screwdriver = sim.GiveTool(1, ItemKind::Screwdriver);
	ASSERT_TRUE(screwdriver != 0);
	LookAt(sim, 1, sim.Container(0)->center, net::kInputInteract, 0);
	sim.Step(kSimDt);
	sim.Step(kSimDt);
	LookAt(sim, 1, sim.Container(0)->center, 0, 0);
	sim.Step(kSimDt);
	CHECK_EQ(int(sim.CabinetTools(uint16_t(cabinet))[1].id), int(screwdriver));
	CHECK_EQ(int(sim.Player(1)->tools[0].id), 0);
}

// ── Rotation manuelle, livres, TV et téléphone ──────────────────────────────

TEST(Items, RotationRefusesFragileAxesAndNoisesByMaterial) {
	Scene scene = EmptyScene();
	const uint16_t bookId = AddLoot(scene, ItemKind::BookPristine, {0.f, 0.f, -1.3f});
	const uint16_t chestId = AddLoot(scene, ItemKind::ToolChest, {-1.4f, 0.f, -1.3f});
	const uint16_t metalId = AddLoot(scene, ItemKind::GoldBar, {1.4f, 0.f, -1.3f});
	const uint16_t paperId = AddLoot(scene, ItemKind::Paper, {2.2f, 0.f, -1.3f});
	MissionSimulation sim;
	StartScene(sim, scene.level);
	(void)sim.TakeEvents();
	StandNear(sim, 1, sim.Item(bookId)->center);
	ASSERT_TRUE(sim.Grab(1, bookId));
	CHECK_EQ(sim.Player(1)->heldItem, bookId);
	CHECK(!sim.RotateObject(1, 0, 90.f)); // X interdit pour un livre neuf
	auto events = sim.TakeEvents();
	CHECK(CountEvents(events, T::RotationRefused) == 1);
	CHECK(sim.Hud(1).rotationRefused);
	const FQuaternion before = sim.Item(bookId)->rotation;
	CHECK(sim.RotateObject(1, 1, 90.f));
	CHECK(!SameQ(sim.Item(bookId)->rotation, before));
	events = sim.TakeEvents();
	const SimEvent *step = FindEvent(events, T::RotationStep);
	ASSERT_TRUE(step != nullptr);
	const float bookDb = step->intensity;
	CHECK(bookDb > 15.f);
	CHECK_LT(bookDb, 70.f);
	(void)sim.Drop(1, false);

	// Même interdit pour la caisse à outils, et son cliquetis est plus fort que le papier.
	StandNear(sim, 1, sim.Item(chestId)->center);
	ASSERT_TRUE(sim.Grab(1, chestId));
	CHECK(!sim.RotateObject(1, 2, 90.f));
	CHECK(sim.RotateObject(1, 1, 90.f));
	events = sim.TakeEvents();
	step = FindEvent(events, T::RotationStep);
	ASSERT_TRUE(step != nullptr);
	const float chestDb = step->intensity;
	CHECK_GT(chestDb, bookDb);
	(void)sim.Drop(1, false);

	StandNear(sim, 1, sim.Item(metalId)->center);
	ASSERT_TRUE(sim.Grab(1, metalId));
	CHECK(sim.RotateObject(1, 1, 90.f));
	step = FindEvent(sim.TakeEvents(), T::RotationStep);
	ASSERT_TRUE(step != nullptr);
	const float metalDb = step->intensity;
	(void)sim.Drop(1, false);

	StandNear(sim, 1, sim.Item(paperId)->center);
	ASSERT_TRUE(sim.Grab(1, paperId));
	CHECK(sim.RotateObject(1, 1, 90.f));
	step = FindEvent(sim.TakeEvents(), T::RotationStep);
	ASSERT_TRUE(step != nullptr);
	CHECK_GT(metalDb, step->intensity);
	(void)sim.Drop(1, false);

	// Maintien de la commande : rotation continue par quarts de tour sonores.
	StandNear(sim, 1, sim.Item(chestId)->center);
	ASSERT_TRUE(sim.Grab(1, chestId));
	const FQuaternion heldBefore = sim.Item(chestId)->rotation;
	LookAt(sim, 1, sim.Item(chestId)->center, net::kInputRotateY);
	Run(sim, 1.7f);
	LookAt(sim, 1, sim.Item(chestId)->center, 0);
	Run(sim, 0.05f);
	CHECK(!SameQ(sim.Item(chestId)->rotation, heldBefore));
	CHECK(CountEvents(sim.TakeEvents(), T::RotationStep) >= 2);
}

TEST(Books, PristineBookGetsRuinedByViolentImpactAndTearsIntoPaper) {
	Scene scene = EmptyScene();
	const uint16_t bookId = AddLoot(scene, ItemKind::BookPristine, {0.f, 0.f, 2.4f});
	MissionSimulation sim;
	StartScene(sim, scene.level);
	ASSERT_TRUE(sim.Item(bookId).has_value());
	CHECK_EQ(sim.Item(bookId)->value, 280u);
	sim.Teleport(1, {0.f, 0.f, 1.4f});
	Run(sim, 0.1f);
	LookAt(sim, 1, sim.Item(bookId)->center);
	Run(sim, 0.1f);
	ASSERT_TRUE(sim.Grab(1, bookId));
	// Relâché doucement, le livre reste intact.
	CHECK(sim.Drop(1, false));
	Run(sim, 1.5f);
	CHECK_EQ(int(sim.Item(bookId)->kind), int(ItemKind::BookPristine));
	CHECK_EQ(sim.Item(bookId)->value, 280u);
	// Jeté avec force, il s'abîme et perd sa valeur.
	StandNear(sim, 1, sim.Item(bookId)->center);
	ASSERT_TRUE(sim.Grab(1, bookId));
	PlayerSimInput in = Look(Eye(sim, 1), sim.Item(bookId)->center);
	in.yaw += 0.6f;
	sim.SetPlayerInput(1, in);
	Run(sim, 0.05f);
	CHECK(sim.Drop(1, true));
	Run(sim, 2.5f);
	CHECK_EQ(int(sim.Item(bookId)->kind), int(ItemKind::BookDamaged));
	CHECK_EQ(sim.Item(bookId)->value, 0u);
	const auto ruined = sim.TakeEvents();
	CHECK(CountEvents(ruined, T::BookRuined) >= 1);
	(void)ruined;
	// Le livre abîmé se déchire en une feuille de papier, discrètement.
	(void)sim.TakeEvents();
	CHECK(sim.TearBook(1, bookId));
	CHECK_EQ(int(sim.Item(bookId)->state), int(net::kItemBroken));
	int papers = 0;
	for (const ItemView &i : sim.Items())
		if (i.kind == ItemKind::Paper && i.state == net::kItemWorld)
			++papers;
	CHECK_GE(papers, 1);
	const auto torn = sim.TakeEvents();
	const SimEvent *ev = FindEvent(torn, T::BookTorn);
	ASSERT_TRUE(ev != nullptr);
	CHECK_LT(ev->intensity, 35.f);
	CHECK_EQ(int(ev->detail), int(SurfaceMaterial::Paper));
}

TEST(Devices, TelevisionIsPhysicalAndPhoneHandsetToggles) {
	Scene scene = EmptyScene();
	const int stand = AddProp(scene, PropKind::TVStand, {0.f, 0.f, -3.2f}, 0);
	const PropSpawn &sp = scene.level.props[size_t(stand)];
	const PropSocket *top = FindSocket(PropKind::TVStand, "sock_tv_top");
	ASSERT_TRUE(top != nullptr);
	CHECK(FindSocket(PropKind::TVStand, "sock_shelf_0") != nullptr);
	CHECK(FindSocket(PropKind::TVStand, "sock_shelf_2") != nullptr);
	CHECK(FindSocket(PropKind::TVStand, "sock_cable") != nullptr);
	const FVector3 tvPos = sp.Point(top->local);
	LootSpawn tv;
	tv.id = scene.nextId++;
	tv.kind = ItemKind::Television;
	tv.half = ItemDef(tv.kind).half;
	tv.center = tvPos + FVector3{0.f, tv.half.y + 0.012f, 0.f};
	tv.room = scene.north;
	tv.plugged = true;
	tv.socketProp = int16_t(stand);
	scene.level.loots.push_back(tv);
	const uint16_t phoneId = AddLoot(scene, ItemKind::CordedPhone, {-1.2f, 0.f, -1.5f});
	MissionSimulation sim;
	StartScene(sim, scene.level);
	const ItemView tvView = *sim.Item(tv.id);
	CHECK_EQ(int(tvView.kind), int(ItemKind::Television));
	CHECK_EQ(int(std::lround(ItemDef(tvView.kind).massKg)), 8);
	CHECK(tvView.plugged && tvView.powered);
	CHECK_EQ(tvView.socket, stand);
	(void)sim.TakeEvents();
	CHECK(sim.SetItemPlugged(tv.id, false));
	CHECK(!sim.Item(tv.id)->plugged);
	CHECK(!sim.Item(tv.id)->powered);
	(void)sim.TakeEvents();
	CHECK(sim.SetItemPlugged(tv.id, true));
	CHECK(sim.Item(tv.id)->plugged);
	auto evs = sim.TakeEvents();
	CHECK(CountEvents(evs, T::TelevisionPower) == 1);
	// La télévision se saisit comme un objet indépendant ; la prise se détache.
	sim.Teleport(1, {tvPos.x, 0.f, tvPos.z + 1.1f});
	Run(sim, 0.1f);
	ASSERT_TRUE(sim.Grab(1, tv.id));
	CHECK_EQ(int(sim.Item(tv.id)->state), int(net::kItemHeld));
	CHECK_EQ(sim.Item(tv.id)->socket, -1);
	CHECK(!sim.Item(tv.id)->plugged);
	CHECK(sim.Drop(1, false));
	Run(sim, 1.f);
	CHECK_EQ(int(sim.Item(tv.id)->state), int(net::kItemWorld));
	CHECK_EQ(sim.Items().size() >= 2, true);

	// Combiné filaire : décrocher, raccrocher, puis emporter.
	StandNear(sim, 1, sim.Item(phoneId)->center);
	(void)sim.TakeEvents();
	CHECK(sim.TogglePhoneHandset(1, phoneId));
	CHECK(sim.Item(phoneId)->handsetOff);
	evs = sim.TakeEvents();
	const SimEvent *tone = FindEvent(evs, T::PhoneTone);
	ASSERT_TRUE(tone != nullptr);
	CHECK_GT(tone->intensity, 25.f);
	CHECK(sim.TogglePhoneHandset(1, phoneId));
	CHECK(!sim.Item(phoneId)->handsetOff);
	evs = sim.TakeEvents();
	const SimEvent *hang = FindEvent(evs, T::PhoneHangup);
	ASSERT_TRUE(hang != nullptr);
	ASSERT_TRUE(sim.Grab(1, phoneId));
	CHECK_EQ(int(sim.Item(phoneId)->state), int(net::kItemHeld));
}

// ── Chaise roulante ──────────────────────────────────────────────────────────

TEST(Wheelchair, ChecksShapeWeightAndTipsInStairsEjectingCargo) {
	CHECK(WheelchairFits({0.2f, 0.09f, 0.1f}, 24.f));
	CHECK(!WheelchairFits({0.4f, 0.1f, 0.2f}, 10.f)); // trop large
	CHECK(!WheelchairFits({0.2f, 0.4f, 0.2f}, 10.f)); // trop haut
	CHECK(!WheelchairFits({0.2f, 0.1f, 0.1f}, 91.f)); // > 90 kg
	Scene scene = EmptyScene();
	const int chair = AddProp(scene, PropKind::Wheelchair, {2.2f, 0.f, -1.5f}, 0);
	const uint16_t gold = AddLoot(scene, ItemKind::GoldBar, {0.7f, 0.f, -1.5f});
	const uint16_t vase = AddLoot(scene, ItemKind::Vase, {0.7f, 0.f, -0.5f});
	MissionSimulation sim;
	StartScene(sim, scene.level);
	ASSERT_TRUE(sim.Wheelchair(uint16_t(chair)).has_value());
	CHECK_EQ(int(sim.Wheelchair(uint16_t(chair))->cargo), 0);
	// Forme incompatible : refus explicite.
	StandNear(sim, 1, sim.Item(vase)->center);
	ASSERT_TRUE(sim.Grab(1, vase));
	CHECK(!sim.PlaceInWheelchair(1, uint16_t(chair)));
	auto refused = sim.TakeEvents();
	const SimEvent *why = FindEvent(refused, T::WheelchairRefused);
	ASSERT_TRUE(why != nullptr);
	CHECK_EQ(int(why->detail), 0); // forme
	(void)sim.Drop(1, false);
	// Pose et reprise d'un objet compatible.
	StandNear(sim, 1, sim.Item(gold)->center);
	ASSERT_TRUE(sim.Grab(1, gold));
	CHECK(sim.PlaceInWheelchair(1, uint16_t(chair)));
	const auto loaded = sim.Wheelchair(uint16_t(chair));
	ASSERT_TRUE(loaded.has_value());
	CHECK_EQ(int(loaded->cargo), int(gold));
	CHECK_NEAR(loaded->loadKg, ItemDef(ItemKind::GoldBar).massKg, 0.1f);
	CHECK_EQ(int(sim.Item(gold)->state), int(net::kItemMounted));
	sim.Teleport(1, {2.2f, 0.f, -1.5f + 0.9f});
	Run(sim, 0.1f);
	CHECK(sim.RemoveFromWheelchair(1, uint16_t(chair)));
	CHECK_EQ(sim.Player(1)->heldItem, gold);
	CHECK_EQ(int(sim.Wheelchair(uint16_t(chair))->cargo), 0);
	CHECK(sim.PlaceInWheelchair(1, uint16_t(chair)));
	CHECK_EQ(int(sim.Wheelchair(uint16_t(chair))->cargo), int(gold));
}

TEST(Wheelchair, TipsDownStairsAndEjectsItsLoadLoudly) {
	// Un lieu réel avec escaliers et une chaise roulante d'accents.
	LevelData level;
	bool foundMap = false;
	for (uint64_t seed = 1; seed < 60 && !foundMap; ++seed) {
		level = MakeLevel(MapId::Offices, seed);
		if (std::ranges::any_of(level.rooms, [](const Room &r) { return r.kind == RoomKind::Stairs; }) &&
			std::ranges::any_of(level.props, [](const PropSpawn &p) { return p.kind == PropKind::Wheelchair; }))
			foundMap = true;
	}
	ASSERT_TRUE(foundMap);
	int prop = -1;
	for (size_t i = 0; i < level.props.size(); ++i)
		if (level.props[i].kind == PropKind::Wheelchair)
			prop = int(i);
	const int stairs = [&] {
		for (size_t i = 0; i < level.rooms.size(); ++i)
			if (level.rooms[i].kind == RoomKind::Stairs)
				return int(i);
		return -1;
	}();
	ASSERT_TRUE(prop >= 0 && stairs >= 0);
	const Room &sr = level.rooms[size_t(stairs)];
	const FVector3 stairPos{(sr.box.min.x + sr.box.max.x) * 0.5f, sr.box.min.y, (sr.box.min.z + sr.box.max.z) * 0.5f};
	LootSpawn cargo;
	cargo.id = 900;
	cargo.kind = ItemKind::GoldBar;
	cargo.half = ItemDef(cargo.kind).half;
	cargo.center = {stairPos.x + 0.6f, stairPos.y + cargo.half.y + 0.02f, stairPos.z};
	cargo.room = stairs;
	level.loots.push_back(cargo);
	MissionSimulation sim;
	StartScene(sim, std::move(level), 1, 0.2f);
	ASSERT_TRUE(sim.LoadWheelchair(uint16_t(prop), 900));
	CHECK_EQ(int(sim.Wheelchair(uint16_t(prop))->cargo), 900);
	CHECK(sim.PutProp(size_t(prop), stairPos, 0));
	// Le robot pousse la chaise : dans la cage d'escalier, l'inclinaison dépasse 30°.
	sim.Teleport(1, stairPos + FVector3{0.f, 0.f, 0.65f});
	Run(sim, 0.1f);
	LookAt(sim, 1, stairPos + FVector3{0.f, 0.5f, 0.f}, net::kInputGrab);
	(void)sim.TakeEvents();
	Run(sim, 0.9f);
	LookAt(sim, 1, stairPos + FVector3{0.f, 0.5f, 0.f}, 0);
	Run(sim, 0.5f);
	const auto view = sim.Wheelchair(uint16_t(prop));
	ASSERT_TRUE(view.has_value());
	CHECK(view->tipped);
	CHECK_EQ(int(view->cargo), 0);
	const auto events = sim.TakeEvents();
	const SimEvent *tip = FindEvent(events, T::WheelchairTipped);
	ASSERT_TRUE(tip != nullptr);
	CHECK_GT(tip->intensity, 70.f);
	CHECK_EQ(int(sim.Item(900)->state), int(net::kItemWorld));
}

// ── Chariot à slots indépendants ─────────────────────────────────────────────

TEST(Cart, ThreeIndependentSlotsKeepOrientationAndCanBeRemovedAndStowedAgain) {
	Scene scene = EmptyScene();
	const std::array kinds = {ItemKind::Clock, ItemKind::Radio, ItemKind::RubberDuck};
	std::array<uint16_t, 3> ids{};
	for (size_t i = 0; i < kinds.size(); ++i)
		ids[i] = AddLoot(scene, kinds[i], {-1.6f + 1.4f * float(i), 0.f, -1.5f});
	MissionSimulation sim;
	StartScene(sim, scene.level);
	const std::array angles = {90.f, 180.f, -90.f};
	for (size_t i = 0; i < ids.size(); ++i) {
		const uint16_t id = ids[i];
		StandNear(sim, 1, sim.Item(id)->center);
		ASSERT_TRUE(sim.Grab(1, id));
		CHECK(sim.RotateObject(1, 1, angles[i]));
		CHECK(sim.LoadCart(id));
		CHECK_EQ(int(sim.Item(id)->state), int(net::kItemStored));
	}
	CHECK_EQ(sim.Items().size(), size_t(3));
	CHECK_EQ(sim.Cart().count, 3);
	const CartView first = sim.Cart();
	std::map<uint16_t, FQuaternion> localRot;
	for (const CartSlotView &slot : first.slots) {
		if (slot.item == 0)
			continue;
		CHECK(localRot.emplace(slot.item, slot.rotation).second);
		CHECK(std::ranges::find(ids, slot.item) != ids.end());
	}
	CHECK_EQ(localRot.size(), size_t(3));
	for (const uint16_t id : ids) {
		const FQuaternion expected = (FQuaternion::AxisAngle({0.f, 1.f, 0.f}, -first.yaw) * sim.Item(id)->rotation).Normalized();
		CHECK(SameQ(localRot[id], expected));
	}
	// Les trois entités existent toujours séparément.
	for (const ItemView &item : sim.Items())
		CHECK(std::ranges::find(ids, item.id) != ids.end());
	// Faire pivoter le chariot ne change pas l'orientation locale des slots.
	sim.MoveCart(sim.Cart().feet, kPi * 0.5f);
	Run(sim, 0.05f);
	const CartView turned = sim.Cart();
	std::map<uint16_t, FQuaternion> localAfter;
	for (const CartSlotView &slot : turned.slots)
		if (slot.item != 0)
			localAfter[slot.item] = slot.rotation;
	CHECK_EQ(localAfter.size(), size_t(3));
	for (const uint16_t id : ids)
		CHECK(SameQ(localRot[id], localAfter[id]));
	// Retrait d'un objet : il redevient une entité libre ; on le repose.
	const uint16_t removed = ids[1];
	sim.Teleport(1, {sim.Cart().feet.x, 0.f, sim.Cart().feet.z - 1.1f});
	Run(sim, 0.1f);
	ASSERT_TRUE(sim.Grab(1, removed));
	CHECK_EQ(int(sim.Item(removed)->state), int(net::kItemHeld));
	CHECK_EQ(sim.Cart().count, 2);
	sim.Teleport(1, {0.f, 0.f, -1.5f});
	CHECK(sim.Drop(1, false));
	Run(sim, 0.6f);
	CHECK_EQ(int(sim.Item(removed)->state), int(net::kItemWorld));
	CHECK(sim.LoadCart(removed));
	CHECK_EQ(sim.Cart().count, 3);
	CHECK_EQ(int(sim.Item(removed)->state), int(net::kItemStored));
}

// ── Réseau : outils rangés, rotation, chute et convergence ──────────────────

TEST(Network, CabinetChestRotationCartAndFlagsConvergeOnClient) {
	MissionSetup setup;
	setup.map = MapId::Offices;
	setup.difficulty = Difficulty::Standard;
	setup.quota = 1000000;
	bool found = false;
	for (uint32_t seed = 1; seed <= 80 && !found; ++seed) {
		setup.seed = seed;
		const LevelData level = MakeLevel(setup.map, seed);
		bool cabinet = false, stand = false, chair = false;
		for (const PropSpawn &p : level.props) {
			cabinet = cabinet || p.kind == PropKind::ToolCabinet;
			stand = stand || p.kind == PropKind::TVStand;
			chair = chair || p.kind == PropKind::Wheelchair;
		}
		int freeItems = 0;
		for (const LootSpawn &l : level.loots)
			if (l.container < 0 && l.kind != ItemKind::Television && l.kind != ItemKind::ToolChest && std::max(l.half.x, l.half.z) <= 0.3f && !IsTool(l.kind))
				++freeItems;
		found = cabinet && stand && chair && freeItems >= 4;
	}
	ASSERT_TRUE(found);

	MissionSimulation host, client;
	host.Reset(setup, GameMode::Solo);
	host.SetDirector(false);
	(void)host.AddPlayer(1, "robot");
	host.BeginMission();
	Run(host, 0.6f);
	(void)host.TakeEvents();
	client.Reset(host.Setup(), GameMode::Client);

	// 1) Outil reposé dans l'armoire.
	int cabinetProp = -1;
	for (size_t i = 0; i < host.Level().props.size(); ++i)
		if (host.Level().props[i].kind == PropKind::ToolCabinet)
			cabinetProp = int(i);
	ASSERT_TRUE(cabinetProp >= 0);
	const uint16_t storedTool = host.GiveTool(1, ItemKind::Wrench);
	ASSERT_TRUE(storedTool != 0);
	const bool cabinetOk = host.StoreToolInCabinet(1, uint16_t(cabinetProp));
	CHECK(cabinetOk);
	// 2) Caisse à outils : prendre un outil.
	uint16_t chestId = 0;
	for (const ItemView &i : host.Items())
		if (i.kind == ItemKind::ToolChest) {
			chestId = i.id;
			break;
		}
	ASSERT_TRUE(chestId != 0);
	const std::vector<ToolView> chestBefore = host.ToolsIn(chestId);
	ASSERT_TRUE(!chestBefore.empty());
	CHECK(host.OpenChest(1, chestId));
	CHECK(host.ChestTake(1, chestId, chestBefore.front().id));
	const uint16_t takenTool = chestBefore.front().id;
	host.CloseChest(1);
	// 3) Rotation d'un objet du niveau, puis chute d'un outil.
	uint16_t rotated = 0;
	for (const ItemView &i : host.Items()) {
		if (i.id == takenTool || i.id == storedTool || i.id == chestId || i.kind == ItemKind::ToolChest || i.kind == ItemKind::Toolbox)
			continue;
		if (i.state != net::kItemWorld || IsTool(i.kind))
			continue;
		const float reach = i.half.Length();
		if (reach > 0.4f)
			continue;
		host.Teleport(1, {i.center.x, 0.f, i.center.z + 0.8f});
		Run(host, 0.1f);
		if (host.Grab(1, i.id)) {
			if (host.RotateObject(1, 1, 90.f)) {
				rotated = i.id;
				(void)host.Drop(1, false);
				break;
			}
			(void)host.Drop(1, false);
		}
	}
	ASSERT_TRUE(rotated != 0);
	const uint16_t droppedTool = host.GiveTool(1, ItemKind::Screwdriver);
	ASSERT_TRUE(droppedTool != 0);
	{
		PlayerSimInput in;
		in.flags = net::kInputLetGo;
		host.SetPlayerInput(1, in);
		host.Step(kSimDt);
		in.flags = 0;
		host.SetPlayerInput(1, in);
		Run(host, 1.2f);
	}
	// 4) Télévision débranchée : ses drapeaux voyagent dans l'instantané.
	uint16_t tvId = 0;
	for (const ItemView &i : host.Items())
		if (i.kind == ItemKind::Television) {
			tvId = i.id;
			break;
		}
	ASSERT_TRUE(tvId != 0);
	CHECK(host.Item(tvId)->plugged);
	CHECK(host.SetItemPlugged(tvId, false));
	// 5) Trois objets indépendants dans les slots du chariot.
	std::vector<uint16_t> cartIds;
	for (const ItemView &i : host.Items()) {
		if (i.state != net::kItemWorld || IsTool(i.kind) || i.kind == ItemKind::ToolChest || i.kind == ItemKind::Television || i.kind == ItemKind::Paper)
			continue;
		if (std::max(i.half.x, i.half.z) > 0.3f || cartIds.size() >= 3)
			continue;
		if (host.LoadCart(i.id))
			cartIds.push_back(i.id);
	}
	CHECK_EQ(cartIds.size(), size_t(3));
	// 6) Chaise roulante : un petit objet posé dessus.
	int chairProp = -1;
	for (size_t i = 0; i < host.Level().props.size(); ++i)
		if (host.Level().props[i].kind == PropKind::Wheelchair)
			chairProp = int(i);
	ASSERT_TRUE(chairProp >= 0);
	uint16_t chairCargo = 0;
	for (const ItemView &i : host.Items()) {
		if (i.state != net::kItemWorld || i.id == rotated || IsTool(i.kind) || i.kind == ItemKind::Television)
			continue;
		if (host.LoadWheelchair(uint16_t(chairProp), i.id)) {
			chairCargo = i.id;
			break;
		}
	}
	ASSERT_TRUE(chairCargo != 0);

	uint32_t sequence = 0;
	const auto sync = [&] {
		++sequence;
		const auto bytes = net::EncodeSnapshot(host.MakeSnapshot(sequence, uint64_t(sequence) * 50));
		const auto snapshot = net::DecodeSnapshot(bytes);
		ASSERT_TRUE(snapshot.IsSome());
		client.ApplySnapshot(snapshot.Value(), 1);
		client.Step(0.05f);
		Run(host, 0.05f);
	};
	sync();
	sync();

	CHECK_EQ(client.Items().size(), host.Items().size());
	for (const ItemView &h : host.Items()) {
		const auto c = client.Item(h.id);
		ASSERT_TRUE(c.has_value());
		CHECK_EQ(int(c->kind), int(h.kind));
		CHECK_EQ(int(c->state), int(h.state));
		CHECK_EQ(c->value, h.value);
		CHECK_EQ(c->tools, h.tools);
		CHECK_EQ(c->plugged, h.plugged);
		CHECK_EQ(c->powered, h.powered);
		CHECK_EQ(c->handsetOff, h.handsetOff);
		CHECK_EQ(c->socket, h.socket);
		CHECK(SameQ(c->rotation, h.rotation, 0.02f));
		if (IsBook(h.kind))
			CHECK_EQ(c->integrity, h.integrity);
	}
	// Contenu de l'armoire et de la caisse.
	const std::array<ToolView, 4> hostCab = host.CabinetTools(uint16_t(cabinetProp));
	const std::array<ToolView, 4> clientCab = client.CabinetTools(uint16_t(cabinetProp));
	for (size_t i = 0; i < 4; ++i)
		CHECK_EQ(int(clientCab[i].id), int(hostCab[i].id));
	CHECK_EQ(int(client.ToolsIn(chestId).size()), int(host.ToolsIn(chestId).size()));
	CHECK_EQ(int(client.Player(1)->tools[0].id), int(host.Player(1)->tools[0].id));
	// Rotation et outil tombé au sol.
	CHECK(SameQ(client.Item(rotated)->rotation, host.Item(rotated)->rotation, 0.02f));
	CHECK_EQ(int(client.Item(droppedTool)->state), int(host.Item(droppedTool)->state));
	CHECK_EQ(int(client.Item(takenTool)->state), int(host.Item(takenTool)->state));
	// Slots du chariot : mêmes entités et mêmes orientations locales, sans fusion.
	CHECK_EQ(client.Cart().count, host.Cart().count);
	CHECK_EQ(client.Cart().count, 3);
	std::map<uint16_t, FQuaternion> hostSlots, clientSlots;
	for (const CartSlotView &s : host.Cart().slots)
		if (s.item != 0)
			hostSlots[s.item] = s.rotation;
	for (const CartSlotView &s : client.Cart().slots)
		if (s.item != 0)
			clientSlots[s.item] = s.rotation;
	CHECK_EQ(clientSlots.size(), size_t(3));
	CHECK_EQ(hostSlots.size(), clientSlots.size());
	for (const auto &[id, q] : hostSlots) {
		CHECK(clientSlots.contains(id));
		CHECK(SameQ(clientSlots[id], q, 0.02f));
	}
	// Chaise roulante : chargement et état critique.
	const auto hw = host.Wheelchair(uint16_t(chairProp));
	const auto cw = client.Wheelchair(uint16_t(chairProp));
	ASSERT_TRUE(hw && cw);
	CHECK_EQ(int(cw->cargo), int(hw->cargo));
	CHECK_EQ(int(cw->cargo), int(chairCargo));
	// Les livres gardent leur type et leur valeur à travers l'instantané.
	for (const ItemView &h : host.Items())
		if (IsBook(h.kind))
			CHECK_EQ(int(client.Item(h.id)->kind), int(ItemKind(h.kind)));
}

