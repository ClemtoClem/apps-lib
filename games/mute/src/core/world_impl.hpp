#pragma once
// Détails internes de MissionSimulation, partagés par world*.cpp.
#include <array>
#include <deque>
#include <map>

#include <ecs/ecs.hpp>

#include "mute/core/world.hpp"

namespace mute {

/// Propriétaires physiques : décor, puis une plage par famille.
inline constexpr physics::UserId kWallUser = 1, kFloorUser = 2, kPropUser = 3;
inline constexpr physics::UserId kPlayerUser = 10000, kMonsterUser = 20000, kDoorUser = 30000, kRubbleUser = 40000, kItemUser = 50000, kCartUser = 60000, kLiftUser = 70000;
inline constexpr physics::UserId kMovableUser = 100000; ///< + rang du meuble : chaque meuble déplaçable a le sien
/// Sur le réseau, ce que tient un robot : un objet (son identifiant), le chariot, ou un coéquipier ;
/// ou le meuble qu'il traîne (`kHeldProp` | rang), ou celui où il se cache (`kHeldNook` | rang × 4 + compartiment).
inline constexpr uint16_t kHeldProp = 0x2000, kHeldNook = 0x4000;
inline constexpr uint16_t kHeldCart = 0x7fff, kHeldSeat = 0x7ffc, kHeldMate = 0x8000;
inline constexpr float kCartKg = 60.f, kCartEffort = 420.f; ///< chariot à vide (kg), effort de qui le pousse (N)
inline constexpr float kPushAhead = 1.16f; ///< du robot au centre du chariot qu'il pousse
inline constexpr float kRepairSeconds = 4.f; ///< remise en service au camion
inline constexpr uint16_t kCartItem = 0xffff; ///< identifiant du chariot dans la liste d'objets d'un instantané
inline constexpr uint16_t kContainerObjectBase = 0x8000; ///< bit des meubles dans les objets d'un instantané
inline constexpr uint16_t kLiftObject = 0x7ff0, kGateObject = 0x7ff1, kWaterObject = 0x7ff2, kPlatformObject = 0x7ff3; ///< …et le reste des machines
inline constexpr uint16_t kFireAlarmObject = 0x7ff4;
inline constexpr uint16_t kWheelchairObjectBase = 0x4000; ///< bit des chaises roulantes dans les objets d'un instantané
inline constexpr uint16_t kPhoneObjectBase = 0x5000; ///< bit des cabines téléphoniques dans les objets d'un instantané
inline constexpr uint16_t kFirstTool = 4000; ///< les outils sont numérotés après les objets du niveau
inline constexpr float kPlatformRun = 1.1f;	 ///< la plateforme se met en route, puis enlève un objet après l'autre (s)

/// Distance d'entrée d'un rayon dans une boîte, négative s'il la manque.
[[nodiscard]] float RayBox(const FVector3 &from, const FVector3 &dir, const FVector3 &min, const FVector3 &max) noexcept;

/// Les douze triangles d'une boîte.
[[nodiscard]] std::array<FVector3, 36> BoxTriangles(const FVector3 &lo, const FVector3 &hi);

struct TransformC {
	FVector3 position{}; ///< pieds d'un être, centre d'un objet
	FVector3 visual{};	 ///< position affichée, lissée chez le client
	float yaw = 0.f, pitch = 0.f;
};

struct BodyC {
	physics::BodyId id = -1;
};

struct PlayerC {
	uint16_t id = 0;
	std::string name;
	PlayerSimInput input;
	uint16_t before = 0; ///< commandes du pas précédent (fronts)
	float health = 100.f, stamina = 100.f;
	bool exhausted = false, sprinting = false, crouching = false, grounded = true;
	uint16_t heldItem = 0;
	uint16_t mate = 0, carriedBy = 0; ///< robot transporté ; celui qui le transporte
	bool pushing = false;		 ///< tient le chariot
	FVector3 pace{};			 ///< allure voulue, retardée par la charge du chariot
	uint8_t seat = 0;			 ///< place occupée dans le chariot (1 ou 2)
	int hauling = -1;			 ///< meuble qu'il traîne
	int nook = -1;				 ///< compartiment où il se cache (rang dans `containers`)
	float still = 0.f;			 ///< temps sans bruit, sans mouvement et sans lumière (s)
	float repair = 0.f;			 ///< remise en service au camion, 0..1
	uint8_t flags = net::kPlayerAlive;
	float voiceDb = -120.f;
	bool voice = false;
	float stride = 0.f;
	float ownNoise = 0.f;
	float fallSpeed = 0.f;
	float action = 0.f;			 ///< relever un coéquipier
	bool spent = false;			 ///< l'appui en cours a déjà servi
	int spares = 0;				 ///< redémarrages de secours restants (seul)
	float reboot = 0.f;			 ///< temps avant le redémarrage de secours (s)
	std::array<uint16_t, kToolSlots> tools{}; ///< outils rangés dans les emplacements 1 à 4
	uint16_t hand = 0; ///< outil en main, 0 : main vide
	uint8_t slot = 0;			 ///< dernier emplacement sélectionné
	FVector3 momentum{};		 ///< vitesse avant les chocs du pas
	float bumped = 0.f;			 ///< temps avant de pouvoir être bousculé à nouveau (s)
	uint8_t rotateAxis = 0;		 ///< 0 aucun, 1 X, 2 Y, 3 Z
	float rotateTime = 0.f, rotateSector = 0.f; ///< rotation continue et dernier quart de tour sonore
	uint16_t openChest = 0;		 ///< caisse à outils dont le menu est ouvert
	uint16_t tearItem = 0;		 ///< livre abîmé en cours de déchirure
	float tearTime = 0.f;
	uint16_t holdItem = 0;		 ///< combiné ou caisse maintenu pour être emporté
	float holdTime = 0.f;
	bool turnedThisStep = false; ///< une rotation a déjà consommé la commande T ce pas
	bool rotationRefused = false; ///< la dernière rotation a été refusée (contenu fragile)
	net::PlayerTally tally;
};

struct ItemC {
	uint16_t id = 0;
	ItemKind kind = ItemKind::Vase;
	FVector3 half{};
	float yaw = 0.f;
	float integrity = 100.f;
	uint8_t state = net::kItemWorld;
	uint16_t heldBy = 0, lastHolder = 0;
	std::vector<uint16_t> tools;	///< boîte à outils : ce qu'elle contient
	std::vector<uint16_t> carriers; ///< robots qui le tiennent ; soulevé (`kItemHeld`) quand ils sont assez
	FVector3 slot{};				///< place dans le chariot, dans son repère
	FVector3 cargoVel{};			///< vitesse relative au plancher du chariot (repère du chariot)
	bool turned = false;
	float cooldown = 0.f;
	float gentle = 0.f; ///< pose en cours : la descente est accompagnée (s)
	float strain = 0.f; ///< temps passé loin de la main qui le porte
	float slideClock = 0.f; ///< cadence des bruits de glissement
	FVector3 struck{};		///< où il a cogné la dernière fois
	int container = -1;			///< compartiment où l'objet est caché
	int riding = -1;			///< meuble en mouvement sur lequel il est posé
	float emerging = 0.f;		///< il sort d'un meuble : l'image l'accompagne (s)
	bool soft = false;			///< posé par un robot accroupi
	bool wasAirborne = true;	///< l'objet doit encore se poser et faire entendre son contact
	bool dormant = false;		///< au repos loin des robots : son corps physique est en veille
	float restTime = 0.f;		///< temps passé posé et immobile avant la veille
	math::FQuaternion rotation{}; ///< orientation complète dans le monde
	math::FQuaternion localRotation{}; ///< orientation relative au chariot quand il est rangé
	bool oriented = false;		///< orienté à la main : ne plus aligner sur le regard du porteur
	bool plugged = false, powered = false; ///< appareil électrique branché/allumé
	bool handsetOff = false;	///< combiné filaire décroché
	int16_t socketProp = -1;	///< meuble dont l'emplacement porte l'objet
	int wheelchair = -1;		///< chaise roulante qui porte l'objet
	uint16_t media = 0;			///< cassette ou DVD inséré dans un lecteur
	float chestOpen = 0.f; ///< caisse à outils : couverture animée 0..1
};

struct MonsterC {
	uint16_t id = 0;
	MonsterBrain brain;
	Senses senses;
	std::vector<FVector3> path;
	size_t step = 0;
	FVector3 pathGoal{};
	float repath = 0.f, think = 0.f, mask = 0.f, sinceMask = 1e9f, stride = 0.f, growl = 4.f, stuck = 0.f, yaw = 0.f, speed = 0.f;
	bool arrived = false;
	FVector3 dodge{};		   ///< pas de côté pour contourner un angle
	float dodging = 0.f;
	std::vector<float> visits; ///< heure du dernier passage dans chaque pièce
	float rest = 0.f;		   ///< écoute sur place avant de repartir (s)
	float quiet = 0.f, patience = 10.f; ///< temps passé près de robots qui ne donnent plus signe de vie, et sa limite (s)
	float away = 0.f;		   ///< temps pendant lequel elle garde ses distances (s)
	bool barred = false;	   ///< son chemin s'arrête devant une porte bloquée ou un meuble
	NavGrid::Barrier barrier;
	float bang = 0.f;		   ///< temps avant le coup suivant contre l'obstacle (s)
	int bangs = 0;
	uint16_t probe = 0;		   ///< robot dont elle va fouiller la cachette
	uint8_t heads = 0;		   ///< masse de chair : têtes encore attachées
	float headTimer = 0.f;	   ///< temps avant de détacher une nouvelle tête
	float fuse = 0.f;		   ///< tête détachée : compte à rebours avant explosion
};

struct CartState {
	physics::BodyId body = -1;
	FVector3 position{}, visual{}; ///< au sol
	float yaw = 0.f, speed = 0.f;
	FVector3 prevVelocity{}; ///< pour l'inertie du chargement
	float prevYaw = 0.f, prevOmega = 0.f;
	uint16_t pusher = 0;
	std::vector<uint16_t> load; ///< dans l'ordre de rangement (hôte)
	int count = 0, riders = 0;
	float weight = 0.f;
	uint32_t value = 0;
	bool refused = false; ///< dernier objet refusé, car trop lourd
	bool crammed = false; ///< …ou faute de place
	float strain = 0.f, rest = 0.f;
};

/// Un compartiment ouvrable : le `compartment`-ième du meuble `level.props[prop]`.
struct WheelchairState {
	uint16_t cargo = 0; ///< objet posé sur l'assise, 0 : vide
	float tilt = 0.f;	///< inclinaison mesurée (rad)
	bool pushed = false;
	bool tipped = false;
	float sound = 0.f, tip = 0.f;
};

struct ContainerState {
	uint16_t prop = 0;
	uint8_t compartment = 0;
	bool opening = false;
	float open = 0.f, rate = 1.7f;
	float goal = 0.f; ///< client : ouverture donnée par l'hôte
	uint16_t user = 0; ///< dernier robot à l'avoir manœuvré
};

struct SystemState {
	float progress = 0.f;
	bool repaired = false;
	float work = 0.f;  ///< quelqu'un y travaille encore (s)
	float tick = 0.f;  ///< temps avant le prochain bruit (s)
};

/// Alarme incendie : bruiteur 555 et sprinklers pendant trois minutes.
struct FireAlarmState {
	bool active = false;
	bool sprinklers = false;
	float elapsed = 0.f;
	float duration = 180.f;
	float tick = 0.f;
	float sprinklerTick = 0.f;
	FVector3 position{};
};

/// Cabine téléphonique en cours d'appel.
struct PhoneBoothState {
	uint16_t prop = 0;
	int room = -1;
	PhoneState state = PhoneState::Idle;
	uint16_t peer = 0xffff;
	float timer = 0.f;
	float ringTimer = 0.f;
};

struct LiftState {
	enum class Phase : uint8_t { Idle, Closing, Moving, Opening };
	Phase phase = Phase::Idle;
	int at = 0;		   ///< niveau desservi ou visé : 0 en haut, 1 en bas
	float height = 0.f, visual = 0.f; ///< par rapport au niveau haut (≤ 0)
	std::array<float, 2> gates{};	  ///< 0 fermée … 1 ouverte
	physics::ColliderId floor = -1;
	std::array<physics::ColliderId, 2> gateMesh{-1, -1};
	[[nodiscard]] bool Moving() const noexcept { return phase == Phase::Moving; }
};

struct WaterState {
	float drained = 0.f; ///< 0 … 1
	physics::ColliderId barrier = -1;
};

struct PlatformState {
	float clock = -1.f; ///< temps depuis le bouton (s), négatif au repos
	float next = 0.f;	///< avant l'objet suivant (s)
	float ending = 0.f; ///< retour au repos (s)
	uint16_t by = 0;
};

/// Un meuble qui n'est plus à sa place d'origine : traîné, en train de se poser, ou reposé ailleurs.
struct MovedProp {
	physics::BodyId body = -1;		  ///< corps mobile, tant qu'il n'est pas immobile
	physics::ColliderId mesh = -1;	  ///< forme exacte, une fois reposé
	bool loose = false;				  ///< en mouvement
	uint16_t holder = 0, lastHolder = 0;
	float bearing = 0.f, offset = 0.f; ///< direction du robot au meuble, et son écart au regard à la prise (rad)
	float slack = 0.f;				  ///< jeu restant entre les mains et le meuble (m)
	float strain = 0.f, rest = 0.f, scrape = 0.f, knock = 0.f;
	FVector3 home{};				  ///< dernière position sûre
	FVector3 visual{};
	float visualYaw = 0.f;
	std::vector<std::pair<uint16_t, FVector3>> cargo; ///< objets posés dessus, et leur place par rapport à lui
};

struct DoorState {
	float open = 0.f, rate = 1.4f;
	bool opening = false;
	physics::ColliderId mesh = -1;
};

struct RubbleState {
	float cleared = 0.f, sinceHit = 0.f;
	physics::ColliderId mesh = -1;
};

/// Bruit bref en cours : le champ acoustique l'atténue, les créatures le comparent à leur seuil.
struct Noise {
	uint32_t source = 0;
	float left = 0.f;
	uint16_t player = 0;
};

struct MissionSimulation::Impl {
	LevelData level;
	uint32_t revision = 0;
	MissionSetup setup;
	Rules rules;									 ///< celles de `setup`
	std::array<SpeciesDefinition, kSpecies> tuned;	 ///< fiches réglées par `rules`
	physics::World physics;
	audio::AcousticField field;
	ecs::World ecs;
	GameMode mode = GameMode::Solo;
	net::MissionState mission;
	net::MissionResult result;
	std::vector<SimEvent> events;
	std::deque<std::pair<float, SimEvent>> recent; ///< à répéter aux clients
	std::map<uint16_t, ecs::Entity> players, items, monsters;
	std::map<uint16_t, net::PlayerTally> departed;
	std::vector<DoorState> doors;
	std::vector<RubbleState> rubble;
	std::vector<SystemState> systems; ///< dans l'ordre de `level.systems`
	LiftState lift;
	WaterState water;
	PlatformState platform;
	std::vector<PlatformState> extraPlatforms; ///< points d'extraction secondaires
	bool campaignObjective = false; ///< objectif 80 % sur plusieurs manches (sinon quota historique)
	bool radarPending = false;      ///< 40 % explorés : radar à délivrer à la prochaine manche réussie
	float roundDuration = 0.f, exploreTimer = 0.f;
	std::vector<uint8_t> exploredCells; ///< cellules de navigation déjà parcourues
	int exploredWalkable = 0, exploredSeen = 0;
	bool stocked = false; ///< les outils sont en place
	uint16_t nextTool = kFirstTool;
	std::vector<ContainerState> containers; ///< compartiments ouvrables, dans l'ordre de `level.props`
	std::vector<int> firstContainer;		///< par meuble : rang de son premier compartiment, −1 s'il n'en a pas
	std::map<uint16_t, MovedProp> moved;	///< par rang de meuble
	std::map<uint16_t, WheelchairState> wheelchairs; ///< par rang de meuble
	std::vector<PhoneBoothState> phones; ///< cabines téléphoniques, dans l'ordre de `level.phoneBooths`
	FireAlarmState fireAlarm;
	CartState cart;
	std::vector<Noise> noises;
	std::deque<std::pair<uint32_t, FVector3>> inputTrail; ///< client : positions prédites
	Director director;
	bool directed = true;
	Dice dice{1};
	uint32_t nextNoise = 100000, eventSerial = 0, lastSerial = 0;
	uint16_t nextMonster = 1, localPlayer = 0;
	float accumulator = 0.f, clock = 0.f;

	// ── Accès ──────────────────────────────────────────────────────────────
	template <typename T> [[nodiscard]] T *Of(const std::map<uint16_t, ecs::Entity> &from, uint16_t id) {
		const auto it = from.find(id);
		return it == from.end() ? nullptr : ecs.Get<T>(it->second);
	}
	template <typename T> [[nodiscard]] const T *Of(const std::map<uint16_t, ecs::Entity> &from, uint16_t id) const {
		const auto it = from.find(id);
		return it == from.end() ? nullptr : ecs.Get<T>(it->second);
	}
	[[nodiscard]] physics::Body *BodyOf(const std::map<uint16_t, ecs::Entity> &from, uint16_t id) {
		const BodyC *b = Of<BodyC>(from, id);
		return b ? &physics.GetBody(b->id) : nullptr;
	}
	/// Appelle fn(id, Transform, Body, composant) pour chacun, dans l'ordre des identifiants.
	template <typename C, typename Fn> void Each(const std::map<uint16_t, ecs::Entity> &from, Fn &&fn) {
		for (const auto &[id, e] : from)
			fn(id, *ecs.Get<TransformC>(e), physics.GetBody(ecs.Get<BodyC>(e)->id), *ecs.Get<C>(e));
	}
	template <typename C, typename Fn> void Each(const std::map<uint16_t, ecs::Entity> &from, Fn &&fn) const {
		for (const auto &[id, e] : from)
			fn(id, *ecs.Get<TransformC>(e), physics.GetBody(ecs.Get<BodyC>(e)->id), *ecs.Get<C>(e));
	}
	[[nodiscard]] const SpeciesDefinition &Def(Species s) const noexcept { return tuned[std::min(size_t(s), kSpecies - 1)]; }
	/// Chemin le plus court jusqu'à un robot, `most` au plus.
	[[nodiscard]] float PathToPlayers(const FVector3 &from, float most) const;
	[[nodiscard]] bool CloseToPlayers(const FVector3 &point, float distance) const;
	[[nodiscard]] static float EyeHeight(const PlayerC &p) noexcept { return p.health <= 0.f ? kDownedEyeHeight : p.crouching ? kCrouchEyeHeight : kEyeHeight; }
	void FixQuota();
	void RefreshRoundTargets();
	void CompleteRound();
	void UpdateExploration(float dt);
	void InitExploration();
	/// Remplace les objets que l'escouade, même au complet, ne pourrait pas soulever.
	void FitLoot();
	void SetKind(uint16_t itemId, ItemKind kind);
	[[nodiscard]] static bool Busy(const PlayerC &p) noexcept { return p.heldItem != 0 || p.mate != 0 || p.pushing || p.seat != 0 || p.hauling >= 0 || p.nook >= 0; }
	void Deploy();
	[[nodiscard]] bool Active() const noexcept { return mission.phase == net::kPhaseDeployed || mission.phase == net::kPhaseExtraction; }
	[[nodiscard]] bool Client() const noexcept { return mode == GameMode::Client; }

	// ── world.cpp ──────────────────────────────────────────────────────────
	void Build(LevelData built);
	void StepFixed(float dt);
	void UpdateMission(float dt);
	void Finish(bool success);
	void Smooth(float dt);
	SimEvent &Emit(SimEvent::Type type, const FVector3 &at, float intensity = 0.f);
	/// Bruit d'une durée `seconds`, entendu par les créatures.
	void MakeNoise(audio::NoiseSourceKind kind, const FVector3 &at, float db, float seconds, float lowPass, uint16_t player);
	void UpdateSources(float dt);
	/// Évènement d'un objet au contact d'une surface.
	SimEvent &Contact(SimEvent::Type type, uint16_t itemId, const FVector3 &at, float db, SurfaceMaterial surface);
	/// Suites d'un choc : fêlure annoncée, ou bris ; vrai si l'objet a cassé.
	bool Suffer(uint16_t itemId, float before, float db);

	// ── world_players.cpp ──────────────────────────────────────────────────
	void SpawnPlayer(uint16_t id, const std::string &name);
	void SetPosture(PlayerC &p, physics::Body &body, bool crouch);
	void MovePlayer(uint16_t id, TransformC &t, physics::Body &body, PlayerC &p, float dt);
	void SyncPlayers();
	void Interact(float dt);
	[[nodiscard]] Aim AimFrom(uint16_t playerId) const;
	void Reboot(float dt);
	bool Hurt(uint16_t playerId, float damage, const FVector3 &from);
	/// Prend dans ses bras un robot hors service.
	bool Lift(uint16_t playerId, uint16_t mateId);
	void PutDown(uint16_t playerId);
	void CarryMates();
	void Release(uint16_t playerId);
	/// Le camion remet en service les robots qu'on y ramène.
	void Repair(float dt);

	// ── world_items.cpp ────────────────────────────────────────────────────
	void SpawnItem(const LootSpawn &spawn);
	bool Grab(uint16_t playerId, uint16_t itemId);
	bool Drop(uint16_t playerId, bool throwIt, bool forced = false);
	void CarryItems(float dt);
	void UpdateItems(float dt);
	/// Endort les objets posés loin des robots et réveille ceux qu'on approche.
	void UpdateItemSleep(float dt);
	void Extract(uint16_t itemId);
	void Break(uint16_t itemId);
	/// Robots nécessaires pour soulever un objet.
	[[nodiscard]] int Needed(ItemKind kind) const noexcept;
	[[nodiscard]] int CarriersOf(uint16_t itemId) const;
	/// Le détache de tous ceux qui le tiennent.
	void ReleaseItem(uint16_t itemId);

	// ── world_tools.cpp ────────────────────────────────────────────────────
	/// Masse d'un objet, contenu compris.
	[[nodiscard]] float MassOf(const ItemC &ic) const;
	[[nodiscard]] ToolView ToolInfo(uint16_t itemId) const;
	/// Poche libre, de préférence celle en main ; −1 si elles sont pleines.
	[[nodiscard]] static int FreePocket(const PlayerC &p) noexcept;
	[[nodiscard]] static int ToolCount(const PlayerC &p) noexcept;
	/// Échange l'outil en main avec l'emplacement `slot` (prendre, ranger ou permuter).
	static void SelectToolSlot(PlayerC &p, size_t slot) noexcept;
	/// Crée un outil, dans aucune poche ni aucun meuble.
	uint16_t MakeTool(ItemKind kind, const FVector3 &at, float integrity = 100.f);
	bool Pocket(uint16_t playerId, uint16_t itemId);
	/// Sort un outil d'une poche ; il redevient un corps libre devant le robot. 0 si elle est vide.
	uint16_t EmptyPocket(uint16_t playerId, size_t slot, const FVector3 &velocity, bool rolls);
	uint16_t EmptyHand(uint16_t playerId, const FVector3 &velocity, bool rolls);
	bool DropTool(uint16_t playerId);
	bool Give(uint16_t fromId, uint16_t toId);
	/// Bousculade d'impulsion `push` (N·s) : il risque de laisser échapper un outil.
	void Jolt(uint16_t playerId, float push, const FVector3 &way);
	/// Il laisse tomber tous ses outils.
	void Scatter(uint16_t playerId);
	/// Robots qui se rentrent dedans.
	void Collide(float dt);
	/// Boîte que le robot tient ou vise, 0 : aucune.
	[[nodiscard]] uint16_t BoxAtHand(uint16_t playerId, const Aim &aim) const;
	/// Range l'outil en main dans la boîte, ou, main vide, en sort le plus utile.
	bool UseToolbox(uint16_t playerId, uint16_t boxId);
	void Pack(uint16_t boxId, uint16_t toolId);
	void Unpack(uint16_t boxId, uint16_t toolId);
	/// Vide une boîte sur le sol, autour de `at`.
	void Spill(uint16_t boxId, const FVector3 &at);
	/// Outils des casiers du camion et des boîtes du lieu.
	void StockTools();
	/// Ce qui est en poche ou en boîte suit son porteur.
	void CarryTools();
	bool RefuseTool(uint16_t playerId, ToolRefusal why, ItemKind kind = ItemKind::Count);
	/// Ouvre un contenu (caisse/item, armoire) et range/prend un outil.
	bool OpenChest(uint16_t playerId, uint16_t boxId);
	void CloseChest(uint16_t playerId);
	bool ChestTake(uint16_t playerId, uint16_t boxId, uint16_t toolId);
	bool ChestDeposit(uint16_t playerId, uint16_t boxId);
	bool StoreToolInCabinet(uint16_t playerId, uint16_t prop, int compartment = -1);

	// ── world_extra.cpp ────────────────────────────────────────────────────
	bool RotateObject(uint16_t playerId, int axis, float degrees);
	void UpdateRotation(uint16_t playerId, float dt);
	void Rattle(uint16_t itemId, float db, const FVector3 &at, uint16_t player = 0);
	bool TearBook(uint16_t playerId, uint16_t itemId);
	void SpoilBook(uint16_t itemId, const FVector3 &at, float db);
	bool ToggleHandset(uint16_t playerId, uint16_t itemId);
	void PhoneSound(uint16_t itemId, bool offHook, uint16_t player = 0);
	bool SetPlugged(uint16_t itemId, bool plugged, uint16_t player = 0);
	/// Télévision et appareils électriques allumés.
	void UpdateDevices(float dt);
	// Chaise roulante
	bool WheelchairFits(uint16_t itemId) const noexcept;
	bool PlaceOnWheelchair(uint16_t playerId, uint16_t prop);
	bool TakeOffWheelchair(uint16_t playerId, uint16_t prop);
	bool LoadWheelchair(uint16_t prop, uint16_t itemId);
	void UpdateWheelchairs(float dt);
	void TipWheelchair(size_t prop, const FVector3 &velocity);
	[[nodiscard]] FVector3 WheelchairSeatPoint(size_t prop, const ItemC &ic) const noexcept;

	// ── world_extra.cpp (alarme et cabines) ───────────────────────────────
	[[nodiscard]] int PhoneIndex(uint16_t prop) const noexcept;
	[[nodiscard]] bool PhoneConnected(uint16_t playerId) const noexcept;
	void InitSpecial();
	void UpdateSpecial(float dt);
	bool TogglePhone(uint16_t playerId, uint16_t targetProp);
	bool DialPhone(PhoneBoothState &from, PhoneBoothState &to);
	void HangupPhone(PhoneBoothState &booth, uint16_t player = 0, bool quiet = false);
	void TriggerFireAlarm(uint16_t playerId);
	[[nodiscard]] FireAlarmView FireAlarmViewOf() const noexcept;

	// ── world_systems.cpp ──────────────────────────────────────────────────
	void BuildSystems();
	/// Où sont les deux outils qu'elle demande, pour ce robot.
	[[nodiscard]] std::array<HudState::Reach, 2> ToolsFor(uint16_t playerId, const RepairSystem &system) const;
	[[nodiscard]] bool Powered(size_t system) const noexcept { return level.systems[system].needs < 0 || systems[size_t(level.systems[system].needs)].repaired; }
	void Mend(uint16_t playerId, size_t system, float dt, bool pressed);
	void WearTools(uint16_t playerId, const RepairSystem &system);
	/// Effet d'une réparation, chez l'hôte ou chez un client (`playerId` 0 : sans bruit).
	void Restore(size_t system, uint16_t playerId);
	void UpdateSystems(float dt);
	void UpdateWater(float dt);
	[[nodiscard]] FVector3 LiftFloor() const noexcept;
	void PlaceLift();
	/// Boîtier d'appel `panel` : 0 dans la cabine, 1 en haut, 2 en bas.
	void CallLift(uint16_t playerId, int panel);
	void UpdateLift(float dt);
	/// `foot` repose-t-il sur le plateau ?
	[[nodiscard]] bool OnLift(const FVector3 &foot) const noexcept;
	void AimAtMachines(uint16_t playerId, const FVector3 &eye, const FVector3 &dir, bool handsFree, Aim &best) const;
	/// Rang de l'installation `id`, −1 si elle n'existe pas.
	[[nodiscard]] int SystemAt(uint16_t id) const noexcept;
	[[nodiscard]] bool Locked(const Door &door) const noexcept;

	// ── world_platform.cpp ─────────────────────────────────────────────────
	/// Objets que la plateforme prendrait maintenant.
	[[nodiscard]] std::vector<uint16_t> OnPlatform(size_t point = 0) const;
	bool RunPlatform(uint16_t playerId, size_t point = 0);
	void UpdatePlatform(float dt);
	void UpdateOnePlatform(PlatformState &state, size_t point, float dt);

	// ── world_cart.cpp ─────────────────────────────────────────────────────
	void PlaceCart();
	[[nodiscard]] FVector3 CartPoint(const FVector3 &local) const noexcept;
	/// Oriente le corps du chariot dans l'axe du couloir, ou le réduit à un carré pour tourner.
	void FitCart();
	[[nodiscard]] FVector3 SeatPoint(uint8_t seat, const FVector3 &base) const noexcept;
	/// Installe un robot, debout ou hors service, dans le chariot.
	bool Board(uint16_t riderId, uint16_t by);
	void LeaveCart(uint16_t playerId);
	void CarryRiders();
	/// Pose un corps à la première place libre autour de `from`.
	void PlaceNear(uint16_t playerId, const FVector3 &from, float yaw, float reach);
	bool Refuse(uint16_t playerId, uint16_t subject, uint8_t kind, bool heavy);
	struct CargoSupport {
		float top = 0.f;							  ///< hauteur dans le repère du chariot
		SurfaceMaterial material = SurfaceMaterial::Metal;
		bool stacked = false;						  ///< posé sur un autre objet
		FVector3 lean{};							  ///< côtés du vide quand il est en porte-à-faux
	};
	[[nodiscard]] static FVector3 CargoHalf(const ItemC &ic) noexcept;
	[[nodiscard]] CargoSupport SupportOf(const std::vector<uint16_t> &load, uint16_t itemId, const FVector3 &at, const FVector3 &half, float foot) const;
	bool FitAboard(const std::vector<uint16_t> &load, uint16_t itemId, int riders);
	bool ArrangeCart(const std::vector<uint16_t> &load, int riders);
	void WeighCart();
	bool Store(uint16_t itemId, uint16_t playerId);
	void Unload(uint16_t itemId, bool rearrange = false);
	bool Push(uint16_t playerId);
	void LetGoCart();
	void UpdateCart(float dt);
	void UpdateCargo(float dt, physics::Body &body);
	bool Knock(uint16_t itemId, float speed, SurfaceMaterial surface);
	void SettleCart(float dt);
	[[nodiscard]] bool CartFull() const noexcept { return cart.refused || cart.weight >= rules[Rule::CartLoad] - 0.01f; }

	// ── world_props.cpp ────────────────────────────────────────────────────
	void BuildObstacles();
	[[nodiscard]] math::FMatrix4 DoorTransform(size_t index) const;
	/// Ouvre ou ferme ; `quiet` : lentement ; `slam` : d'un coup d'épaule.
	void UseDoor(size_t index, bool open, bool quiet, bool slam, uint16_t player);
	void UpdateDoors(float dt);
	/// Matière de ce que touche le corps : chariot, porte, meuble, mur, sinon le sol sous lui.
	[[nodiscard]] SurfaceMaterial SurfaceAt(const physics::Body &body) const noexcept;
	void Dig(size_t index, float dt, uint16_t player);
	void PlaceDoor(size_t index);
	/// Meuble déplaçable qui empêche le vantail de tourner, −1 si rien ne le gêne.
	[[nodiscard]] int Obstacle(size_t door) const;
	/// Dit à la navigation quelles portes closes sont bloquées.
	void RefreshBars();

	// ── world_containers.cpp ───────────────────────────────────────────────
	void BuildContainers();
	/// Rang du compartiment d'un meuble du niveau, −1 s'il n'existe pas.
	[[nodiscard]] int ContainerAt(int prop, int compartment) const noexcept;
	[[nodiscard]] const PropSpawn &Furniture(size_t index) const noexcept;
	[[nodiscard]] const Compartment &Shape(size_t index) const noexcept;
	/// Objet caché dans ce compartiment, 0 s'il est vide.
	[[nodiscard]] uint16_t Occupant(size_t index) const noexcept;
	[[nodiscard]] bool CanStow(size_t index, uint16_t itemId) const noexcept;
	void PutInside(size_t index, uint16_t itemId);
	void FollowContainer(ItemC &ic, physics::Body &body) const noexcept;
	bool Stow(uint16_t playerId, size_t index);
	bool TakeOut(uint16_t playerId, uint16_t itemId);
	/// Ouvre ou ferme ; `quiet` : lentement ; `slam` : à la volée.
	void UseContainer(size_t index, bool open, bool quiet, bool slam, uint16_t player);
	void RingContainer(size_t index, float db);
	void UpdateContainers(float dt);
	void AimAtContainers(const FVector3 &eye, const FVector3 &dir, const std::optional<physics::Hit> &wall, bool handsFree, Aim &best) const;

	// ── world_furniture.cpp ────────────────────────────────────────────────
	/// Masse à traîner : le meuble, ce qu'il contient et ce qui est posé dessus.
	[[nodiscard]] float HaulKg(size_t prop) const;
	/// Distance entre un robot et le centre du meuble, dans la direction `yaw`, quand ils se touchent.
	[[nodiscard]] float HaulReach(size_t prop, float yaw) const noexcept;
	/// Part de son allure que garde un robot qui traîne ce meuble en allant vers `wish`.
	[[nodiscard]] float HaulPace(const PlayerC &p, const FVector3 &feet, const FVector3 &wish) const;
	/// Le meuble est-il à portée de bras d'un robot debout en `feet` ?
	[[nodiscard]] bool InArms(const FVector3 &feet, size_t prop) const noexcept;
	bool Haul(uint16_t playerId, size_t prop);
	void LetGoProp(uint16_t playerId);
	/// Le fait pivoter d'un quart de tour, s'il en a la place.
	bool TurnProp(uint16_t playerId);
	/// Le détache du décor (et ce qui est posé dessus).
	MovedProp &Loosen(size_t prop);
	/// L'y remet, là où il est.
	void Fix(size_t prop);
	/// Client : place un meuble comme l'a dit l'hôte.
	void MirrorProp(size_t prop, const FVector3 &position, uint8_t quarter, bool loose, uint16_t holder);
	void DropCargo(MovedProp &m, bool scattered);
	void UpdateHauling(float dt);
	void SettleFurniture(float dt);
	SimEvent &TellProp(SimEvent::Type type, size_t prop, float db, float seconds, uint16_t player);
	/// Roulement, bruit et inclinaison d'une chaise roulante en mouvement.
	void UpdateWheelchairMotion(size_t prop, float dt);
	/// Robot caché dans ce compartiment, 0 : personne.
	[[nodiscard]] uint16_t Sitter(size_t index) const noexcept;
	bool Enter(uint16_t playerId, size_t index);
	void Emerge(uint16_t playerId);
	/// Là où l'on se tient devant sa cachette, au sol ; ailleurs, ses pieds.
	[[nodiscard]] FVector3 Doorstep(const PlayerC &p, const FVector3 &feet) const;
	/// D'où il regarde : ses yeux, ou les fentes de la porte.
	[[nodiscard]] FVector3 EyeOf(const PlayerC &p, const FVector3 &feet) const;
	[[nodiscard]] FVector3 NookPoint(size_t index) const;

	// ── world_monsters.cpp ─────────────────────────────────────────────────
	uint16_t SpawnMonster(Species species, const FVector3 &feet, uint16_t forced = 0);
	void RemoveMonster(uint16_t id);
	void UpdateMonsters(float dt);
	void Sense(MonsterC &m, const FVector3 &feet);
	void Walk(MonsterC &m, TransformC &t, physics::Body &body, const Intent &intent, float dt);
	void Batter(MonsterC &m, const FVector3 &feet, float dt);
	void Direct(float dt);
	/// Dans la zone sûre du camion (`Rule::Shelter`) : hors d'atteinte.
	[[nodiscard]] bool Sheltered(const FVector3 &feet, float margin = 0.f) const;
	[[nodiscard]] FVector3 PatrolPoint(const FVector3 &from, bool nearPlayers);
	/// Étape suivante d'une ronde : la pièce qu'elle a quittée depuis le plus longtemps, au plus court.
	[[nodiscard]] FVector3 NextRound(MonsterC &m, const FVector3 &from);
	/// Pièce éloignée des robots, par un chemin qui ne passe pas sur eux ; rien si elle n'y gagne pas.
	[[nodiscard]] std::optional<FVector3> FarPoint(const FVector3 &from);
	[[nodiscard]] float ToPlayers(const FVector3 &from) const;
	[[nodiscard]] bool ClearSight(const FVector3 &from, const FVector3 &to) const;
	/// Éclairement d'un robot, 0..1 : sa lampe, les plafonniers, sa posture.
	[[nodiscard]] float Exposure(const PlayerC &p, const FVector3 &feet) const;
	[[nodiscard]] bool Concealed(const PlayerC &p, const FVector3 &feet) const;
};

[[nodiscard]] inline float FlatDistance(const FVector3 &a, const FVector3 &b) noexcept { return std::hypot(a.x - b.x, a.z - b.z); }

} // namespace mute
