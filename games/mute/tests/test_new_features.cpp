#include <string_view>
// Nouveaux systèmes : butin contextuel, outils/caisses, livres, TV/téléphone, chaise roulante,
// chariot à slots indépendants, rotation manuelle et synchronisation réseau.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include <net/snapshot.hpp>

#include "mute/core/loot.hpp"
#include "mute/core/save.hpp"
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
	scene.level.loots.push_back({scene.nextId++, ItemKind::ToolChest, {1.f, ItemDef(ItemKind::ToolChest).half.y + 0.012f, -1.5f}, ItemDef(ItemKind::ToolChest).half, 0.f, scene.north});
	const uint16_t chestId = scene.nextId - 1;
	MissionSimulation sim;
	StartScene(sim, scene.level);
	CHECK_EQ(BoxSlots(ItemKind::ToolChest), size_t(kToolChestSlots));
	CHECK_EQ(BoxSlots(ItemKind::Toolbox), size_t(kToolboxSlots));
	CHECK(IsToolBox(ItemKind::ToolChest));
	ASSERT_TRUE(sim.Item(chestId).has_value());
	CHECK_EQ(int(sim.Item(chestId)->kind), int(ItemKind::ToolChest));
	// La caisse se garnit au déploiement et refuse au-delà de six outils.
	while (sim.PackTool(chestId, ItemKind::Screwdriver))
		;
	CHECK_EQ(int(sim.ToolsIn(chestId).size()), int(kToolChestSlots));
	CHECK(!sim.PackTool(chestId, ItemKind::Wrench));
	// Menu : ouvrir, le couvercle s'anime, prendre un outil en main, le reposer, fermer.
	sim.Teleport(1, {1.f, 0.f, -0.8f});
	Run(sim, 0.1f);
	CHECK(sim.OpenChest(1, chestId));
	Run(sim, 0.35f);
	CHECK_GT(sim.Item(chestId)->chestOpen, 0.8f);
	const std::vector<ToolView> before = sim.ToolsIn(chestId);
	ASSERT_TRUE(!before.empty());
	CHECK(sim.ChestTake(1, chestId, before.front().id));
	CHECK_EQ(int(sim.ToolsIn(chestId).size()), int(kToolChestSlots - 1));
	CHECK_EQ(int(sim.Player(1)->hand.id), int(before.front().id));
	CHECK(sim.ChestDeposit(1, chestId));
	CHECK_EQ(int(sim.ToolsIn(chestId).size()), int(kToolChestSlots));
	CHECK_EQ(int(sim.Player(1)->hand.id), 0);
	sim.CloseChest(1);
	Run(sim, 0.35f);
	CHECK_LT(sim.Item(chestId)->chestOpen, 0.05f);
	const auto chestEvents = sim.TakeEvents();
	CHECK(CountEvents(chestEvents, T::ChestOpen) >= 1);
	CHECK(CountEvents(chestEvents, T::ChestClose) >= 1);
	CHECK(CountEvents(chestEvents, T::ToolPacked) >= 2);

	// Armoire : l'outil en main va dans le premier emplacement libre, avec bruit métallique.
	const uint16_t wrench = sim.GiveTool(1, ItemKind::Wrench);
	ASSERT_TRUE(wrench != 0);
	SelectSlot(sim, 1, 0);
	CHECK_EQ(int(sim.Player(1)->hand.id), int(wrench));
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
	CHECK_EQ(int(sim.Player(1)->hand.id), 0);

	// Le pointeur sur la porte ouvre/ferme ; sur l'intérieur du casier il dépose dans ce casier précis.
	const PropSpawn &cab = sim.Level().props[size_t(cabinet)];
	const auto shapes = CompartmentsOf(cab.kind);
	const FVector3 front = cab.Point({0.f, 0.f, 0.65f});
	sim.Teleport(1, front);
	Run(sim, 0.2f);
	const auto doorPoint = [&](size_t k) { return cab.Point({shapes[k].front.x, shapes[k].front.y, shapes[k].front.z}); };
	const auto insidePoint = [&](size_t k) { return cab.Point({shapes[k].inside.x, shapes[k].inside.y, shapes[k].inside.z}); };
	// Porte fermée du casier 3 : le pointeur dessus indique « porte », pas « intérieur ».
	LookAt(sim, 1, doorPoint(2));
	Run(sim, 0.1f);
	HudState hud = sim.Hud(1);
	CHECK_EQ(int(hud.aim.kind), int(Aim::Kind::Container));
	CHECK(hud.aimCabinet);
	CHECK(!hud.aimInterior);
	CHECK_EQ(hud.aimCompartment, 2);
	// Avec un outil en main, cliquer la porte l'ouvre sans rien déposer.
	const uint16_t screwdriver = sim.GiveTool(1, ItemKind::Screwdriver);
	ASSERT_TRUE(screwdriver != 0);
	SelectSlot(sim, 1, 0);
	CHECK_EQ(int(sim.Player(1)->hand.id), int(screwdriver));
	LookAt(sim, 1, doorPoint(2), net::kInputInteract);
	sim.Step(kSimDt);
	sim.Step(kSimDt);
	LookAt(sim, 1, doorPoint(2));
	sim.Step(kSimDt);
	CHECK(sim.Player(1)->hand.id == screwdriver);
	CHECK(sim.CabinetTools(uint16_t(cabinet))[2].id == 0);
	CHECK(Until(sim, 1.2f, [&] { return sim.ContainerOpen(size_t(cabinet), 2) > 0.9f; }));
	// Pointeur dans l'ouverture du casier 3 : dépôt ciblé dans ce casier.
	LookAt(sim, 1, insidePoint(2));
	Run(sim, 0.15f);
	hud = sim.Hud(1);
	CHECK_EQ(int(hud.aim.kind), int(Aim::Kind::Container));
	CHECK(hud.aimInterior);
	CHECK_EQ(hud.aimCompartment, 2);
	LookAt(sim, 1, insidePoint(2), net::kInputInteract);
	sim.Step(kSimDt);
	sim.Step(kSimDt);
	LookAt(sim, 1, insidePoint(2));
	sim.Step(kSimDt);
	CHECK_EQ(int(sim.CabinetTools(uint16_t(cabinet))[2].id), int(screwdriver));
	CHECK_EQ(int(sim.Player(1)->hand.id), 0);
	CHECK_EQ(int(sim.CabinetTools(uint16_t(cabinet))[1].id), 0);
	CHECK_EQ(int(sim.CabinetTools(uint16_t(cabinet))[3].id), 0);
	// Outil en main, pointeur sur le battant ouvert : É ferme la porte sans déposer l'outil.
	const uint16_t fuse = sim.GiveTool(1, ItemKind::Fuse);
	ASSERT_TRUE(fuse != 0);
	SelectSlot(sim, 1, 0);
	CHECK_EQ(int(sim.Player(1)->hand.id), int(fuse));
	const size_t k = 2;
	const float side = shapes[k].motion == LeafMotion::HingeLeft ? -1.f : 1.f;
	const float open = sim.ContainerOpen(size_t(cabinet), k);
	const float back = -side * kLeafAngle * open;
	const float px = shapes[k].front.x + side * shapes[k].halfWidth;
	const float pz = shapes[k].front.z;
	const FVector3 leaf = cab.Point({px + shapes[k].halfWidth * std::cos(back), shapes[k].front.y, pz + shapes[k].halfWidth * std::sin(back)});
	LookAt(sim, 1, leaf);
	Run(sim, 0.1f);
	hud = sim.Hud(1);
	CHECK_EQ(int(hud.aim.kind), int(Aim::Kind::Container));
	CHECK(!hud.aimInterior);
	LookAt(sim, 1, leaf, net::kInputInteract);
	sim.Step(kSimDt);
	sim.Step(kSimDt);
	LookAt(sim, 1, leaf);
	sim.Step(kSimDt);
	CHECK_EQ(int(sim.Player(1)->hand.id), int(fuse));
	CHECK_EQ(int(sim.CabinetTools(uint16_t(cabinet))[0].id), int(wrench));
	CHECK_EQ(int(sim.CabinetTools(uint16_t(cabinet))[2].id), int(screwdriver));
	CHECK_EQ(sim.CabinetTools(uint16_t(cabinet))[1].id, uint16_t(0));
	CHECK(!sim.Hud(1).aimInterior);
	CHECK(Until(sim, 1.2f, [&] { return sim.ContainerOpen(size_t(cabinet), 2) < 0.1f; }));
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
	SelectSlot(host, 1, 0);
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
	SelectSlot(host, 1, 0);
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
	CHECK_EQ(int(client.Player(1)->hand.id), int(host.Player(1)->hand.id));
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


// ── Nouveaux lieux, tailles, serpent, alarme incendie et cabines ─────────────

TEST(NewMaps, UniversityCastleFarmAndHauntedHaveTheirOutdoors)
{
	// Université : plusieurs bâtiments, zones extérieures, nuit et lampadaires faibles/clignotants.
	const LevelData uni = MakeLevel(MapId::University, 303);
	CHECK(uni.HasOutdoor());
	CHECK(uni.night);
	int grass = 0, parking = 0, road = 0, lecture = 0, library = 0, dorm = 0;
	for (const Room &r : uni.rooms) {
		CHECK(r.outdoor == IsOutdoorRoom(r.kind));
		if (r.kind == RoomKind::TallGrass && r.outdoor)
			++grass;
		if (r.kind == RoomKind::Parking && r.outdoor)
			++parking;
		if (r.kind == RoomKind::Road && r.outdoor)
			++road;
		if (r.kind == RoomKind::Lecture && !r.outdoor)
			++lecture;
		if (r.kind == RoomKind::Library && !r.outdoor)
			++library;
		if (r.kind == RoomKind::Dorm && !r.outdoor)
			++dorm;
	}
	CHECK(grass >= 1);
	CHECK(parking >= 1);
	CHECK(road >= 1);
	CHECK(lecture >= 1);
	CHECK(library >= 1);
	CHECK(dorm >= 1);
	CHECK(uni.trapButton.has_value());
	if (uni.trapButton) {
		CHECK(uni.trapButton->room >= 0);
		CHECK(!uni.rooms[size_t(uni.trapButton->room)].outdoor);
	}
	int lamps = 0, flickering = 0, dim = 0;
	std::vector<math::FVector3> lampPositions;
	for (const PropSpawn &p : uni.props)
		if (p.kind == PropKind::StreetLamp) {
			++lamps;
			lampPositions.push_back(p.position);
		}
	CHECK(lamps >= 4);
	for (const LightSpawn &l : uni.lights)
		if (l.room >= 0 && uni.rooms[size_t(l.room)].outdoor && !l.sign) {
			CHECK_LT(l.intensity, 4.f); // éclaire faiblement
			if (l.flicker > 0.5f)
				++flickering;
			else
				++dim;
		}
	CHECK(flickering >= 1);
	CHECK(dim >= 1);
	// Château : les douves asséchées sont accessibles depuis le bâtiment.
	const LevelData castle = MakeLevel(MapId::Castle, 303);
	CHECK(castle.HasOutdoor());
	int moats = 0;
	FVector3 moatPoint{};
	for (const Room &r : castle.rooms)
		if (r.kind == RoomKind::Moat && r.outdoor) {
			++moats;
			moatPoint = r.box.Center();
		}
	CHECK_EQ(moats, 1);
	const FVector3 moatFloor{moatPoint.x, 0.f, moatPoint.z};
	CHECK(castle.nav.PathLength(castle.extractionCenter, castle.nav.Nearest(moatFloor, 2.f)) > 8.f);
	// Ferme : champs d'herbe haute.
	const LevelData farm = MakeLevel(MapId::Farm, 303);
	CHECK(farm.HasOutdoor());
	CHECK(std::ranges::any_of(farm.rooms, [](const Room &r) { return r.kind == RoomKind::TallGrass && r.outdoor; }));
	// Maison hantée : lieu nocturne, avec son extérieur.
	const LevelData house = MakeLevel(MapId::HauntedHouse, 303);
	CHECK(house.night);
	CHECK(house.HasOutdoor());
}

TEST(NewMaps, SizesChooseDurationStoreysAndPhoneBooths)
{
	MissionSetup setup;
	setup.difficulty = Difficulty::Standard;
	setup.map = MapId::University;
	setup.mapSize = MapSize::Small;
	CHECK_NEAR(MissionDurationSeconds(setup, 1), 25.f * 60.f, 0.01f);
	CHECK_NEAR(MissionDurationSeconds(setup, 2), 20.f * 60.f, 0.01f);
	setup.mapSize = MapSize::Medium;
	CHECK_NEAR(MissionDurationSeconds(setup, 1), 50.f * 60.f, 0.01f);
	CHECK_NEAR(MissionDurationSeconds(setup, 2), 40.f * 60.f, 0.01f);
	setup.mapSize = MapSize::Large;
	CHECK_NEAR(MissionDurationSeconds(setup, 1), 100.f * 60.f, 0.01f);
	CHECK_NEAR(MissionDurationSeconds(setup, 2), 80.f * 60.f, 0.01f);
	// Les dimensions, le nombre d'étages et le butin augmentent avec la taille.
	const LevelData small = MakeLevel(MapId::University, 77, MapSize::Small);
	const LevelData medium = MakeLevel(MapId::University, 77, MapSize::Medium);
	const LevelData large = MakeLevel(MapId::University, 77, MapSize::Large);
	CHECK(small.phoneBooths.empty());
	CHECK(large.phoneBooths.size() >= 2);
	CHECK(large.Bounds().max.x - large.Bounds().min.x > small.Bounds().max.x - small.Bounds().min.x);
	CHECK(large.rooms.size() > small.rooms.size());
	CHECK(large.loots.size() > small.loots.size());
	const auto topStorey = [](const LevelData &l) {
		int top = 0;
		for (const Room &r : l.rooms)
			top = std::max(top, int(r.storey));
		return top;
	};
	CHECK(topStorey(medium) >= topStorey(small));
	CHECK(topStorey(large) > topStorey(small));
	// Le nombre d'étages varie selon la graine pour les tailles moyenne et grande.
	bool varied = false;
	for (uint64_t seed = 1; seed <= 8 && !varied; ++seed)
		for (uint64_t other = seed + 1; other <= 8 && !varied; ++other)
			varied = topStorey(MakeLevel(MapId::Castle, seed, MapSize::Large)) != topStorey(MakeLevel(MapId::Castle, other, MapSize::Large));
	CHECK(varied);
	// La durée active suit la mission (solo normal : +5/+10/+20 min).
	MissionSimulation sim;
	MissionSetup solo;
	solo.map = MapId::University;
	solo.mapSize = MapSize::Large;
	solo.difficulty = Difficulty::Standard;
	solo.seed = 77;
	sim.Reset(solo, GameMode::Solo);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	CHECK_NEAR(sim.Mission().timeLimitSeconds, 100.f * 60.f, 0.01f);
	CHECK(sim.Level().phoneBooths.size() >= 2);
	// Le client reconstruit le même lieu et reçoit la taille et la durée par l'état de mission.
	MissionSimulation client;
	client.Reset(MissionSetup{}, GameMode::Client);
	client.ApplyMission(sim.Mission());
	CHECK(client.Setup().map == MapId::University);
	CHECK(client.Setup().mapSize == MapSize::Large);
	CHECK_EQ(client.Level().rooms.size(), sim.Level().rooms.size());
	CHECK_EQ(client.Level().phoneBooths.size(), sim.Level().phoneBooths.size());
	CHECK_NEAR(client.Mission().timeLimitSeconds, sim.Mission().timeLimitSeconds, 0.01f);
	// Toutes les tailles restent jouables et déterministes.
	for (const MapSize size : {MapSize::Medium, MapSize::Large}) {
		const LevelData a = MakeLevel(MapId::University, 19, size);
		const LevelData b = MakeLevel(MapId::University, 19, size);
		CHECK_EQ(a.statics.size(), b.statics.size());
		CHECK_EQ(a.props.size(), b.props.size());
		for (const FVector3 &spawn : a.playerSpawns)
			CHECK(a.nav.Walkable(spawn));
		for (const FVector3 &spawn : a.enemySpawns)
			CHECK(a.nav.PathLength(spawn, a.extractionCenter) >= 0.f);
	}
}

TEST(NewMaps, GiantSerpentIsOutsideOnOutdoorMaps)
{
	CHECK(SpeciesDef(Species::Serpent).half.x > SpeciesDef(Species::Watcher).half.x * 1.4f);
	CHECK(SpeciesWeight(MapId::University, Species::Serpent) > 0.f);
	CHECK(SpeciesWeight(MapId::Castle, Species::Serpent) > 0.f);
	CHECK(SpeciesWeight(MapId::Farm, Species::Serpent) > 0.f);
	for (const MapId map : {MapId::University, MapId::Castle, MapId::Farm}) {
		MissionSimulation sim;
		MissionSetup setup;
		setup.map = map;
		setup.seed = 303;
		sim.Reset(setup, GameMode::Solo);
		sim.SetDirector(false);
		(void)sim.AddPlayer(1, "robot");
		sim.BeginMission();
		Run(sim, 0.5f);
		const std::vector<MonsterView> monsters = sim.Monsters();
		const auto serpent = std::ranges::find(monsters, Species::Serpent, &MonsterView::species);
		REQUIRE(serpent != monsters.end());
		const int room = sim.Level().RoomAt({serpent->feet.x, 0.1f, serpent->feet.z});
		REQUIRE(room >= 0);
		CHECK(sim.Level().rooms[size_t(room)].outdoor);
	}
}

TEST(Alarm, UniversityTrapButtonRingsThreeMinutesAndFadesWithDistortion)
{
	LevelData level = BuiltinFacilityLevel();
	TrapButtonSpawn tb;
	tb.position = {0.f, 1.35f, -3.84f};
	tb.half = {0.18f, 0.18f, 0.18f};
	tb.room = level.RoomAt({0.f, 0.1f, -2.f});
	level.trapButton = tb;
	MissionSimulation sim;
	MissionSetup setup;
	setup.difficulty = Difficulty::Standard;
	sim.Reset(std::move(level), setup, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	Run(sim, 0.5f);
	(void)sim.TakeEvents();
	sim.Teleport(1, {0.f, 0.f, -2.7f});
	Run(sim, 0.2f);
	sim.SetPlayerInput(1, Look(Eye(sim, 1), tb.position));
	Run(sim, 0.1f);
	CHECK_EQ(int(sim.AimOf(1).kind), int(Aim::Kind::FireAlarm));
	Press(sim, 1, tb.position, net::kInputInteract);
	FireAlarmView alarm = sim.FireAlarm();
	CHECK(alarm.active);
	CHECK(alarm.sprinklers);
	CHECK_NEAR(alarm.duration, 180.f, 0.01f);
	CHECK_GT(alarm.volume, 0.9f);
	CHECK_LT(alarm.distortion, 0.1f);
	CHECK(sim.Hud(1).fireAlarm);
	CHECK(sim.Hud(1).sprinklers);
	CHECK(CountEvents(sim.TakeEvents(), T::FireAlarm) >= 1);
	const float noiseNear = sim.NoiseAt(tb.position + FVector3{0.6f, 0.f, 0.6f});
	CHECK_GT(noiseNear, 45.f); // l'alarme s'entend et attire
	Run(sim, 40.f);
	const FireAlarmView mid = sim.FireAlarm();
	CHECK(mid.active);
	CHECK_LT(mid.remaining, 145.f);
	CHECK_LT(mid.volume, alarm.volume);
	CHECK_GT(mid.distortion, alarm.distortion);
	CHECK(sim.TriggerFireAlarm(1) == false || !sim.FireAlarm().active); // déjà déclenchée
	Run(sim, 145.f); // plus de trois minutes en tout
	const FireAlarmView done = sim.FireAlarm();
	CHECK(!done.active);
	CHECK(!done.sprinklers);
	CHECK_NEAR(done.remaining, 0.f, 0.01f);
	CHECK(CountEvents(sim.TakeEvents(), T::FireAlarmEnd) >= 1);
}

TEST(Phone, BoothsCallRingAttractAndClosedDoorProtects)
{
	LevelData level = BuiltinFacilityLevel();
	level.loots.clear();
	level.props.clear();
	level.hideSpots.clear();
	level.spotOf.clear();
	PropSpawn a;
	a.kind = PropKind::PhoneBooth;
	a.position = {-2.8f, 0.f, -2.6f};
	a.quarter = 0;
	a.room = level.RoomAt({-2.8f, 0.1f, -2.6f});
	PropSpawn b;
	b.kind = PropKind::PhoneBooth;
	b.position = {2.8f, 0.f, 2.6f};
	b.quarter = 2;
	b.room = level.RoomAt({2.8f, 0.1f, 2.6f});
	level.props.push_back(a);
	level.props.push_back(b);
	level.phoneBooths = {{0, a.room}, {1, b.room}};
	IndexProps(level);
	MissionSimulation sim;
	MissionSetup setup;
	setup.quota = 1000000;
	sim.Reset(std::move(level), setup, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "appelant");
	(void)sim.AddPlayer(2, "correspondant");
	sim.BeginMission();
	Run(sim, 0.5f);
	const std::vector<PhoneBoothView> initial = sim.PhoneBooths();
	REQUIRE(initial.size() == 2);
	CHECK(initial[0].state == PhoneState::Idle);
	CHECK(initial[1].state == PhoneState::Idle);
	const auto enter = [&](uint16_t player, uint16_t prop) {
		const std::vector<ContainerView> containers = sim.Containers();
		const auto it = std::ranges::find(containers, prop, &ContainerView::prop);
		REQUIRE(it != containers.end());
		CHECK(sim.SetContainerOpen(it->index, true));
		const ContainerView shape = *sim.Container(it->index);
		const FVector3 stand{shape.center.x + shape.front.x * 1.05f, 0.f, shape.center.z + shape.front.z * 1.05f};
		sim.Teleport(player, stand);
		Run(sim, 0.2f);
		sim.Teleport(player, stand);
		Press(sim, player, shape.center);
		Run(sim, 1.0f);
		REQUIRE(sim.Player(player)->nook >= 0);
		CHECK(sim.Player(player)->hidden);
	};
	enter(1, 0);
	enter(2, 1);
	CHECK(sim.ContainerOpen(0, 0) < 0.1f); // la porte se referme sur le robot
	CHECK(sim.ContainerOpen(1, 0) < 0.1f);
	// Le premier appelant joint la cabine suivante ; sa sonnerie attire une créature.
	CHECK(sim.UsePhoneBooth(1));
	CHECK(sim.PhoneBooth(0)->state == PhoneState::Calling);
	CHECK(sim.PhoneBooth(1)->state == PhoneState::Ringing);
	CHECK_EQ(int(sim.PhoneBooth(1)->peer), 0);
	const uint16_t listener = sim.SpawnMonster(Species::Listener, {0.f, 0.f, 1.6f});
	Run(sim, 3.f);
	CHECK_GT(sim.NoiseAt({2.8f, 1.5f, 2.6f}), 35.f);
	const std::vector<MonsterView> listening = sim.Monsters();
	if (const auto m = std::ranges::find(listening, listener, &MonsterView::id); m != listening.end())
		CHECK(m->state != AIState::Patrol);
	// Le correspondant décroche : les deux robots sont en ligne.
	CHECK(sim.UsePhoneBooth(2));
	CHECK(sim.PhoneBooth(0)->state == PhoneState::Connected);
	CHECK(sim.PhoneBooth(1)->state == PhoneState::Connected);
	CHECK(sim.OnPhone(1));
	CHECK(sim.OnPhone(2));
	CHECK(sim.Hud(1).phoneConnected);
	CHECK(sim.Hud(2).inPhoneBooth);
	// Porte close : une créature ne peut pas ouvrir la cabine ni blesser son occupant.
	(void)sim.SpawnMonster(Species::Watcher, {-0.2f, 0.f, -1.2f});
	Run(sim, 6.f);
	CHECK_EQ(sim.Player(1)->health, 100.f);
	CHECK_EQ(sim.Player(2)->health, 100.f);
	CHECK(sim.ContainerOpen(0, 0) < 0.1f);
	CHECK(sim.ContainerOpen(1, 0) < 0.1f);
	// Raccrocher libère les deux cabines.
	CHECK(sim.UsePhoneBooth(1));
	CHECK(sim.PhoneBooth(0)->state == PhoneState::Idle);
	CHECK(sim.PhoneBooth(1)->state == PhoneState::Idle);
	CHECK(!sim.OnPhone(1));
	CHECK(!sim.OnPhone(2));
}

TEST(NewMaps, AllSizesAndLargeMapsArePlayable)
{
	for (int m = 1; m < int(MapId::Count); ++m) {
		const MapId map = MapId(m);
		for (const MapSize size : {MapSize::Large}) {
			const LevelData level = MakeLevel(map, 17, size);
			CHECK(level.mapSize == size);
			CHECK(level.phoneBooths.size() >= 2);
			CHECK(level.enemySpawns.size() >= 4);
			CHECK(level.loots.size() >= 12 && level.loots.size() < 256);
			CHECK(!level.hideSpots.empty());
			CHECK(level.InExtraction(level.extractionCenter));
			for (const FVector3 &spawn : level.playerSpawns)
				CHECK(level.nav.Walkable(spawn));
			for (const FVector3 &spawn : level.enemySpawns)
				CHECK(level.nav.PathLength(spawn, level.extractionCenter) >= 0.f);
		}
	}
	for (const MapId map : {MapId::HauntedHouse, MapId::Castle, MapId::Farm, MapId::University})
		for (const MapSize size : {MapSize::Medium, MapSize::Large}) {
			const LevelData level = MakeLevel(map, 37 * 11, size);
			CHECK_EQ(level.playerSpawns.size(), size_t(kMaxSquad));
			CHECK(level.doors.size() + level.rubble.size() < 256);
			NavGrid nav = level.nav;
			for (const Rubble &r : level.rubble)
				nav.ClearRubble(r.id);
			for (const RepairSystem &s : level.systems)
				if (s.effect != SystemEffect::OpenElevator)
					nav.ClearRubble(s.id);
			for (const LootSpawn &loot : level.loots) {
				const float floor = loot.room >= 0 ? level.rooms[size_t(loot.room)].box.min.y : 0.f;
				const bool below = level.elevator && loot.room >= 0 && level.rooms[size_t(loot.room)].annex == level.elevator->id;
				const FVector3 from = below ? level.elevator->gate - FVector3{0.f, level.elevator->drop, 0.8f} : level.extractionCenter;
				CHECK(nav.PathLength(from, nav.Nearest({loot.center.x, floor, loot.center.z}, 2.f)) >= 0.f);
			}
			for (const Room &room : level.rooms) {
				bool any = false;
				for (float x = room.box.min.x + 0.25f; x < room.box.max.x && !any; x += 0.5f)
					for (float z = room.box.min.z + 0.25f; z < room.box.max.z && !any; z += 0.5f)
						any = nav.Walkable({x, room.box.min.y, z});
				CHECK(any || room.kind == RoomKind::Stairs || room.kind == RoomKind::Lift);
			}
		}
}

// ── Dix nouvelles créatures et deux nouveaux lieux ───────────────────────────

TEST(NewCreatures, TenNewSpeciesHaveTraitsAndMapPresence) {
	using S = Species;
	const S catalog[] = {S::Skeleton, S::Doll, S::Reaper, S::FleshMass, S::Banshee, S::Gargoyle, S::Ghoul, S::Spectre, S::AnimatedArmor, S::Zombie};
	std::set<std::string_view> ids;
	for (const S s : catalog) {
		const SpeciesDefinition &d = SpeciesDef(s);
		ids.insert(d.id);
		CHECK(d.half.x > 0.1f && d.half.y > 0.4f && d.chaseSpeed > d.patrolSpeed);
		CHECK(d.damage > 0.f);
		bool found = false;
		for (int m = 0; m < int(MapId::Count); ++m)
			found = found || SpeciesWeight(MapId(m), s) > 0.f;
		CHECK(found);
	}
	CHECK_EQ(ids.size(), size_t(10));
	for (int m = 0; m < int(MapId::Count); ++m)
		CHECK_EQ(SpeciesWeight(MapId(m), Species::FleshHead), 0.f);
	CHECK(SpeciesDef(S::Reaper).reach > SpeciesDef(S::Zombie).reach);
	CHECK(SpeciesDef(S::Gargoyle).chaseSpeed > SpeciesDef(S::Gargoyle).patrolSpeed * 2.f);
	CHECK(SpeciesDef(S::AnimatedArmor).stepDb > SpeciesDef(S::Doll).stepDb * 1.5f);
}

TEST(NewCreatures, FleshMassDetachesAHeadThatExplodes) {
	MissionSimulation sim;
	StartSmall(sim);
	sim.Teleport(1, {0.f, 0.f, -3.45f});
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, -2.15f}, 0.f, net::kInputLamp));
	const uint16_t mass = sim.SpawnMonster(Species::FleshMass, {0.f, 0.f, -2.15f});
	REQUIRE(!sim.Monsters().empty());
	CHECK_EQ(sim.Monsters().front().heads, uint8_t(6));
	bool detached = false, exploded = false;
	float minHealth = 100.f;
	for (int i = 0; i < 60 * 25 && !exploded; ++i) {
		sim.Step(kSimDt);
		for (const SimEvent &e : sim.TakeEvents())
			if (e.type == SimEvent::Type::FleshBurst)
				exploded = true;
		const std::vector<MonsterView> ms = sim.Monsters();
		const auto head = std::ranges::find(ms, Species::FleshHead, &MonsterView::species);
		if (head != ms.end())
			detached = true;
		const auto body = std::ranges::find(ms, mass, &MonsterView::id);
		if (body != ms.end() && body->heads < 6)
			detached = true;
		if (const auto p = sim.Player(1))
			minHealth = std::min(minHealth, p->health);
	}
	CHECK(detached);
	CHECK(exploded);
	CHECK_GT(sim.NoiseAt({0.f, 0.25f, -3.45f}), 28.f);
	CHECK_LT(minHealth, 100.f);
}

TEST(NewCreatures, EveryNewSpeciesSpawnsAndMoves) {
	for (const Species s : {Species::Skeleton, Species::Doll, Species::Reaper, Species::FleshMass, Species::Banshee, Species::Gargoyle, Species::Ghoul, Species::Spectre, Species::AnimatedArmor, Species::Zombie}) {
		MissionSimulation sim;
		StartSmall(sim);
		sim.Teleport(1, {0.f, 0.f, -3.3f});
		const uint16_t id = sim.SpawnMonster(s, {0.f, 0.f, -0.9f});
		CHECK(id != 0);
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, -0.9f}, 0.f, net::kInputLamp));
		Run(sim, 1.2f);
		const std::vector<MonsterView> monsters = sim.Monsters();
		const auto found = std::ranges::find(monsters, id, &MonsterView::id);
		REQUIRE(found != monsters.end());
		CHECK(found->species == s);
		CHECK(std::isfinite(found->feet.x));
	}
}

TEST(NewMaps, CryptAndAsylumHaveRoomsAndLoot) {
	for (const MapId map : {MapId::Crypt, MapId::Asylum})
		for (uint64_t seed : {uint64_t(3), uint64_t(41)}) {
			const LevelData level = MakeLevel(map, seed);
			CHECK(level.map == map);
			CHECK(level.rooms.size() > 15);
			CHECK(level.loots.size() >= 12 && level.loots.size() < 256);
			CHECK(level.enemySpawns.size() >= 4);
			CHECK(level.InExtraction(level.extractionCenter));
			const LootTable &table = LootTableOf(map);
			CHECK(table.pristineBookChance > 0.21f && table.pristineBookChance < 0.40f);
			bool special = false;
			for (const Room &room : level.rooms)
				if (map == MapId::Crypt)
					special = special || room.kind == RoomKind::Crypt || room.kind == RoomKind::Chapel;
				else
					special = special || room.kind == RoomKind::Cell || room.kind == RoomKind::Ward || room.kind == RoomKind::Morgue;
			CHECK(special);
		}
	CHECK(MapFromName("crypt") == MapId::Crypt);
	CHECK(MapFromName("asylum") == MapId::Asylum);
}

// ── Contenu : 20 objets, 40 décors, manches, campagne et sauvegarde ───────────

TEST(Content, TwentyCollectiblesAndFortyUniqueProps) {
	using I = ItemKind;
	const std::array<I, 20> items = {I::MarbleBust, I::VintageCamera, I::OilLamp, I::PocketWatch, I::SilverCandelabra, I::ShipModel, I::VinylRecord, I::GameCartridge, I::VHSTape, I::Typewriter,
		I::SewingMachine, I::PorcelainDoll, I::AlchemistFlask, I::BrassCompass, I::WarMedal, I::CeramicMask, I::FilmReel, I::SilverCutlery, I::ChessSet, I::Spyglass};
	std::set<std::string_view> ids;
	for (const I k : items) {
		const ItemDefinition &d = ItemDef(k);
		CHECK(d.baseValue > 0u);
		CHECK(d.massKg > 0.f);
		CHECK(d.half.x > 0.f && d.half.y > 0.f && d.half.z > 0.f);
		CHECK(ids.insert(d.id).second);
		CHECK(!IsTool(k));
		CHECK(!std::string_view(d.nameKey).empty());
	}
	CHECK_EQ(ids.size(), size_t(20));
	const int props = int(PropKind::Count) - int(PropKind::IndustrialFan);
	CHECK_EQ(props, 40);
	std::set<int> kinds;
	for (int k = int(PropKind::IndustrialFan); k < int(PropKind::Count); ++k) {
		const PropDefinition &d = PropDef(PropKind(k));
		CHECK(d.size.x > 0.f && d.size.y > 0.f && d.size.z > 0.f);
		CHECK(PropKind(k) != PropKind::Count);
		kinds.insert(k);
	}
	CHECK_EQ(kinds.size(), size_t(40));
	// Chaque carte reçoit au moins deux décors signature distincts et des objets inédits.
	for (int m = 0; m < int(MapId::Count); ++m) {
		const LevelData level = MakeLevel(MapId(m), 31);
		std::set<int> decor;
		for (const PropSpawn &p : level.props)
			if (int(p.kind) >= int(PropKind::IndustrialFan))
				decor.insert(int(p.kind));
		CHECK_GE(decor.size(), size_t(2));
		if (MapId(m) != MapId::Facility) {
			const LevelData filled = MakeLevel(MapId(m), 19, MapSize::Small, 0, 5);
			bool fresh = false;
			for (const LootSpawn &l : filled.loots)
				fresh = fresh || std::ranges::find(items, l.kind) != items.end();
			CHECK(fresh);
		}
	}
}

TEST(MissionRounds, ObjectivesScaleWithRoundsAndCampaign) {
	MissionSetup setup;
	setup.map = MapId::Offices;
	setup.mapSize = MapSize::Small;
	setup.rounds = 0;
	CHECK_EQ(MissionRounds(setup), 5);
	setup.mapSize = MapSize::Medium;
	CHECK_EQ(MissionRounds(setup), 8);
	setup.mapSize = MapSize::Large;
	CHECK_EQ(MissionRounds(setup), 12);
	setup.rounds = 3;
	CHECK_EQ(MissionRounds(setup), 5);
	setup.rounds = 25;
	CHECK_EQ(MissionRounds(setup), 20);
	setup.rounds = 7;
	CHECK_EQ(MissionRounds(setup), 7);

	setup.mapSize = MapSize::Small;
	setup.rounds = 5;
	setup.seed = 123;
	MissionSimulation sim;
	sim.Reset(setup, GameMode::Solo);
	const net::MissionState &m = sim.Mission();
	CHECK_EQ(m.rounds, uint8_t(5));
	CHECK_EQ(m.round, uint8_t(1));
	CHECK_GE(m.totalObjects, 80u);
	CHECK_LE(m.totalObjects, 120u);
	CHECK_EQ(m.requiredObjects, uint32_t((m.totalObjects * 4 + 4) / 5));
	CHECK_GT(m.roundTarget, 0u);
	CHECK_LE(m.roundTarget, m.requiredObjects);
	CHECK_GT(m.roundValueTarget, 0u);
	CHECK(m.quota > 0u);

	MissionSetup many = setup;
	many.rounds = 20;
	many.seed = 124;
	MissionSimulation big;
	big.Reset(many, GameMode::Solo);
	CHECK(big.Mission().totalObjects > m.totalObjects * 2);
	CHECK_EQ(big.Mission().rounds, uint8_t(20));

	// Progression : règles plus dures, carte plus vaste horizontalement et verticalement.
	MissionSetup lvl;
	lvl.map = MapId::Museum;
	lvl.mapSize = MapSize::Small;
	lvl.campaignLevel = 0;
	const Rules base = MissionRules(lvl);
	lvl.campaignLevel = 8;
	const Rules hard = MissionRules(lvl);
	CHECK(hard[Rule::Damage] > base[Rule::Damage]);
	CHECK(hard[Rule::Reaction] > base[Rule::Reaction]);
	CHECK(hard[Rule::Hunters] >= base[Rule::Hunters] + 1.f);
	CHECK(LunarPhaseFor(0) == 0);
	CHECK(LunarPhaseFor(8) == 4);
	CHECK(std::string_view(LunarPhaseName(4)) == "full_moon");
	CHECK(CampaignEconomicFactor(5) > CampaignEconomicFactor(0));
	const LevelData plain = MakeLevel(MapId::Museum, 9, MapSize::Small, 0, 5);
	const LevelData grown = MakeLevel(MapId::Museum, 9, MapSize::Small, 8, 5);
	int topPlain = 0, topGrown = 0;
	for (const Room &r : plain.rooms) topPlain = std::max(topPlain, r.storey);
	for (const Room &r : grown.rooms) topGrown = std::max(topGrown, r.storey);
	CHECK(grown.Bounds().max.x - grown.Bounds().min.x > plain.Bounds().max.x - plain.Bounds().min.x);
	CHECK(topGrown > topPlain);

	// Points d'extraction supplémentaires sur les grandes cartes, dont des zones sûres.
	const LevelData wide = MakeLevel(MapId::Castle, 5, MapSize::Large, 2, 12);
	CHECK_GE(wide.extraExtractions.size(), size_t(2));
	bool safe = false, unsafe = false;
	for (size_t i = 0; i < wide.extraExtractions.size(); ++i) {
		const ExtractionPoint &pt = wide.extraExtractions[i];
		CHECK(wide.InExtractionAt(pt.center, i + 1));
		CHECK(wide.InExtractionAt(pt.center, 0) == false);
		safe = safe || (pt.safe && wide.InExtraction(pt.center));
		unsafe = unsafe || !pt.safe;
	}
	CHECK(safe);
	CHECK(unsafe);
}

TEST(MissionRounds, RoundsResetTimerAndGrantRadar) {
	LevelData level = BuiltinFacilityLevel();
	// 24 petits objets de valeur posés sur la plateforme du camion.
	for (int i = 0; i < 24; ++i) {
		LootSpawn l;
		l.id = uint16_t(100 + i);
		l.kind = ItemKind::PocketWatch;
		l.half = ItemDef(l.kind).half;
		l.center = {-1.05f + 0.3f * float(i % 7), l.half.y + 0.03f, 1.95f + 0.42f * float(i / 7)};
		l.room = 0;
		level.loots.push_back(l);
	}
	MissionSetup setup;
	setup.quota = 0;
	setup.rounds = 5;
	MissionSimulation sim;
	sim.Reset(std::move(level), setup, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	Run(sim, 0.4f);
	const net::MissionState &m = sim.Mission();
	REQUIRE(m.totalObjects >= 20u);
	CHECK_EQ(m.rounds, uint8_t(5));
	const uint32_t firstTarget = m.roundTarget;
	CHECK_GT(firstTarget, 0u);
	const float firstLimit = m.timeLimitSeconds;
	CHECK_GT(firstLimit, 1000.f);
	ASSERT_TRUE(sim.StartPlatform(1));
	CHECK(Until(sim, 6.f, [&] { return sim.Mission().round >= 2; }));
	CHECK_EQ(sim.Mission().round, uint8_t(2));
	CHECK_GT(sim.Mission().roundTarget, firstTarget);
	CHECK_GT(sim.Mission().timeLimitSeconds, firstLimit); // le compte à rebours est réinitialisé
	CHECK_NEAR(sim.Mission().timeLimitSeconds - sim.Mission().elapsedSeconds, firstLimit, 8.f);
	// Exploration : on parcourt les deux pièces pour dépasser 40 %.
	sim.Teleport(1, {-3.f, 0.f, 3.f});
	Run(sim, 0.4f);
	sim.Teleport(1, {3.f, 0.f, -3.f});
	Run(sim, 0.4f);
	sim.Teleport(1, {-3.f, 0.f, -3.f});
	Run(sim, 0.4f);
	CHECK_GE(sim.Mission().explored, uint8_t(40));
	// La collecte réussie suivante délivre le détecteur d'objets.
	CHECK(Until(sim, 12.f, [&] { return sim.Mission().round >= 3 || sim.Mission().phase != net::kPhaseDeployed; }));
	CHECK_EQ(sim.Mission().radar, uint8_t(1));
	const std::vector<SimEvent> events = sim.TakeEvents();
	bool roundEvent = false, radarEvent = false;
	for (const SimEvent &e : events) {
		roundEvent = roundEvent || e.type == SimEvent::Type::RoundComplete;
		radarEvent = radarEvent || e.type == SimEvent::Type::RadarFound;
	}
	CHECK(roundEvent);
	CHECK(radarEvent);
}

TEST(SaveGame, SoloAndServerSavesRoundTrip) {
	MissionSetup setup;
	setup.map = MapId::Offices;
	setup.mapSize = MapSize::Small;
	setup.rounds = 5;
	setup.campaignLevel = 3;
	setup.seed = 4242;
	MissionSimulation sim;
	sim.Reset(setup, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	sim.Teleport(1, {-2.f, 0.f, 0.f});
	Run(sim, 0.5f);
	const MissionSetup savedSetup = sim.Setup();
	const FVector3 savedFeet = sim.Player(1)->feet;
	const net::MissionState before = sim.Mission();
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "mute_save_test.mute";
	REQUIRE(SaveMission(sim, path.string(), false));
	REQUIRE(SaveExists(path.string()));
	SavedGameData data;
	REQUIRE(ReadSave(path.string(), data));
	CHECK(!data.info.multiplayer);
	CHECK(data.info.setup.map == MapId::Offices);
	CHECK_EQ(data.info.setup.campaignLevel, uint8_t(3));
	CHECK_EQ(data.info.rounds, before.rounds);
	CHECK_EQ(data.info.round, before.round);
	CHECK_EQ(data.info.totalObjects, before.totalObjects);
	CHECK_EQ(data.info.requiredObjects, before.requiredObjects);

	MissionSimulation loaded;
	REQUIRE(LoadMission(loaded, path.string(), GameMode::Solo, 1));
	CHECK(loaded.Mission().phase == before.phase);
	CHECK_EQ(loaded.Mission().map, before.map);
	CHECK_EQ(loaded.Mission().seed, before.seed);
	CHECK_EQ(loaded.Mission().rounds, before.rounds);
	CHECK_EQ(loaded.Mission().round, before.round);
	CHECK_EQ(loaded.Mission().totalObjects, before.totalObjects);
	CHECK_EQ(loaded.Mission().requiredObjects, before.requiredObjects);
	CHECK_EQ(loaded.Mission().quota, before.quota);
	CHECK_EQ(loaded.Mission().campaignLevel, before.campaignLevel);
	CHECK_EQ(loaded.Mission().lunarPhase, before.lunarPhase);
	CHECK_NEAR(loaded.Mission().elapsedSeconds, before.elapsedSeconds, 1.f);
	REQUIRE(loaded.Player(1).has_value());
	CHECK(loaded.Player(1)->feet.Distance(savedFeet) < 0.3f);
	CHECK_EQ(loaded.Level().props.size(), sim.Level().props.size());

	// Session multijoueur : le drapeau serveur est conservé.
	REQUIRE(SaveMission(sim, path.string(), true));
	REQUIRE(ReadSave(path.string(), data));
	CHECK(data.info.multiplayer);
	// Fichier altéré : refusé sans plantage.
	{
		std::ofstream in(path, std::ios::binary | std::ios::trunc);
		in << "MUTESAVE\x02garbage";
	}
	CHECK(!ReadSave(path.string(), data));
	std::error_code ec;
	std::filesystem::remove(path, ec);
}

TEST(MissionRounds, EveryCampaignMapMeetsTwentyObjectsPerRound) {
	for (int m = 1; m < int(MapId::Count); ++m) {
		MissionSetup setup;
		setup.map = MapId(m);
		setup.mapSize = MapSize::Small;
		setup.rounds = 5;
		setup.seed = uint32_t(700 + m);
		MissionSimulation sim;
		sim.Reset(setup, GameMode::Solo);
		const net::MissionState &st = sim.Mission();
		CHECK_EQ(st.rounds, uint8_t(5));
		CHECK_EQ(st.round, uint8_t(1));
		CHECK_GE(st.totalObjects, uint32_t(st.rounds) * 20u); // cible : 20 objets par manche
		CHECK_EQ(st.requiredObjects, uint32_t((st.totalObjects * 4 + 4) / 5));
		CHECK_GT(st.roundTarget, 0u);
		CHECK_LE(st.roundTarget, st.requiredObjects);
		CHECK_GT(st.quota, 0u);
		CHECK_GE(sim.ExtractionPointCount(), size_t(1));
	}
}

