#pragma once
// Détails internes de MissionSimulation, partagés par world*.cpp.
#include <deque>
#include <map>

#include <ecs/ecs.hpp>

#include "mute/core/world.hpp"

namespace mute {

/// Propriétaires physiques : décor, puis une plage par famille.
inline constexpr physics::UserId kWallUser = 1, kFloorUser = 2, kPropUser = 3;
inline constexpr physics::UserId kPlayerUser = 10000, kMonsterUser = 20000, kDoorUser = 30000, kRubbleUser = 40000, kItemUser = 50000, kCartUser = 60000;
/// Sur le réseau, ce que tient un robot : un objet (son identifiant), le chariot, ou un coéquipier.
inline constexpr uint16_t kHeldCart = 0x7fff, kHeldSeat = 0x7ffc, kHeldMate = 0x8000;
inline constexpr float kRepairSeconds = 4.f; ///< remise en service au camion
inline constexpr uint16_t kCartItem = 0xffff; ///< identifiant du chariot dans la liste d'objets d'un instantané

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
	uint8_t seat = 0;			 ///< place occupée dans le chariot (1 ou 2)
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
	std::vector<uint16_t> carriers; ///< robots qui le tiennent ; soulevé (`kItemHeld`) quand ils sont assez
	FVector3 slot{};				///< place dans le chariot, dans son repère
	bool turned = false;
	float cooldown = 0.f, settle = 0.f;
	float gentle = 0.f; ///< pose en cours : la descente est accompagnée (s)
	float strain = 0.f; ///< temps passé loin de la main qui le porte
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
};

struct CartState {
	physics::BodyId body = -1;
	FVector3 position{}, visual{}; ///< au sol
	float yaw = 0.f, speed = 0.f;
	uint16_t pusher = 0;
	std::vector<uint16_t> load; ///< dans l'ordre de rangement (hôte)
	int count = 0, riders = 0;
	float weight = 0.f;
	uint32_t value = 0;
	bool refused = false; ///< dernier objet refusé, car trop lourd
	bool crammed = false; ///< …ou faute de place
	float strain = 0.f, rest = 0.f, unload = 0.f;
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
	/// Remplace les objets que l'escouade, même au complet, ne pourrait pas soulever.
	void FitLoot();
	void SetKind(uint16_t itemId, ItemKind kind);
	[[nodiscard]] static bool Busy(const PlayerC &p) noexcept { return p.heldItem != 0 || p.mate != 0 || p.pushing || p.seat != 0; }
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
	void Extract(uint16_t itemId);
	void Break(uint16_t itemId);
	/// Robots nécessaires pour soulever un objet.
	[[nodiscard]] int Needed(ItemKind kind) const noexcept;
	[[nodiscard]] int CarriersOf(uint16_t itemId) const;
	/// Le détache de tous ceux qui le tiennent.
	void ReleaseItem(uint16_t itemId);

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
	bool ArrangeCart(const std::vector<uint16_t> &load, int riders);
	void WeighCart();
	bool Store(uint16_t itemId, uint16_t playerId);
	void Unload(uint16_t itemId);
	bool Push(uint16_t playerId);
	void LetGoCart();
	void UpdateCart(float dt);
	void SettleCart(float dt);
	[[nodiscard]] bool CartFull() const noexcept { return cart.refused || cart.weight >= rules[Rule::CartLoad] - 0.01f; }

	// ── world_props.cpp ────────────────────────────────────────────────────
	void BuildObstacles();
	[[nodiscard]] math::FMatrix4 DoorTransform(size_t index) const;
	/// Ouvre ou ferme ; `quiet` : lentement ; `slam` : d'un coup d'épaule.
	void UseDoor(size_t index, bool open, bool quiet, bool slam, uint16_t player);
	void UpdateDoors(float dt);
	void Dig(size_t index, float dt, uint16_t player);
	void PlaceDoor(size_t index);

	// ── world_monsters.cpp ─────────────────────────────────────────────────
	uint16_t SpawnMonster(Species species, const FVector3 &feet, uint16_t forced = 0);
	void UpdateMonsters(float dt);
	void Sense(MonsterC &m, const FVector3 &feet);
	void Walk(MonsterC &m, TransformC &t, physics::Body &body, const Intent &intent, float dt);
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
