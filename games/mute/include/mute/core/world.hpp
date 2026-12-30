#pragma once
/**
 * @file world.hpp
 * @brief Simulation autoritaire de MUTE (solo, hôte, serveur dédié) : joueurs, objets fragiles,
 *        portes, gravats, créatures, extraction, bilan et instantanés réseau.
 *
 * Le client utilise la même classe en mode `Client` : il applique les instantanés de l'hôte et ne
 * simule que son propre robot (prédiction), pour que ses déplacements répondent sans délai.
 *
 * Interaction : une seule commande tenue (`net::kInputInteract`). Le monde regarde ce que vise le
 * robot (`Aim`) et choisit : prendre, poser, ouvrir une porte ; maintenue, dégager des gravats ou
 * relever un coéquipier.
 *
 * Charges : un objet plus lourd que `Rule::Carry` ne se soulève qu'à plusieurs, chacun le prenant de
 * son côté. Le chariot reçoit objets et secousses jusqu'à `Rule::CartLoad` et se vide seul au camion.
 * Il roule sans bruit, et deux robots y tiennent, debout ou hors service : leur poids compte.
 * Un robot hors service se transporte (appui bref) ; ramené au camion, il est remis à neuf.
 */
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <audio/acoustic.hpp>
#include <net/snapshot.hpp>
#include <physics/world.hpp>

#include "mute/core/ai.hpp"
#include "mute/core/director.hpp"
#include "mute/core/items.hpp"
#include "mute/core/level.hpp"
#include "mute/core/types.hpp"

namespace mute {

struct PlayerSimInput {
	uint32_t sequence = 0;
	float moveRight = 0.f;
	float moveForward = 0.f;
	float yaw = 0.f;
	float pitch = 0.f;
	uint16_t flags = 0; ///< `net::InputFlags`
	[[nodiscard]] bool Has(uint16_t f) const noexcept { return (flags & f) != 0; }
};

/// Fait ponctuel : son, sous-titre, effet visuel. Transmis aux clients par les instantanés.
struct SimEvent {
	enum class Type : uint8_t {
		Impact, Crack, Break, Footstep, Land, Grab, Drop, Extract, QuotaReached, DoorOpen, DoorClose, DoorSlam, RubbleHit, RubbleCleared,
		Growl, Scream, Alert, Swing, Hit, Downed, Revived, Lamp, Arrival,
		CartFull, ///< il refuse un objet ou un robot ; `detail` : 1 trop lourd, 0 plus de place
		MissionEnd,
	};
	Type type = Type::Impact;
	uint16_t player = 0;
	uint16_t subject = 0; ///< objet, créature, porte ou gravats selon `type`
	uint8_t kind = 0;	  ///< `ItemKind` ou `Species`
	uint8_t detail = 0;	  ///< `SurfaceMaterial`, `FloorKind`, allumé, réussite…
	FVector3 position{};
	float intensity = 0.f; ///< dB à 1 m pour un son
	float value = 0.f;
	uint32_t serial = 0;

	[[nodiscard]] ItemKind Item() const noexcept { return ItemKind(kind); }
	[[nodiscard]] Species Monster() const noexcept { return Species(kind); }
	[[nodiscard]] SurfaceMaterial Material() const noexcept { return SurfaceMaterial(detail); }
	[[nodiscard]] FloorKind Floor() const noexcept { return FloorKind(detail); }
};

struct PlayerView {
	uint16_t id = 0;
	std::string name;
	FVector3 feet{}, visualFeet{}, velocity{};
	float yaw = 0.f, pitch = 0.f;
	float eyeHeight = kEyeHeight;
	float health = 100.f, stamina = 100.f;
	bool downed = false, sprinting = false, speaking = false, radio = false, crouching = false, lamp = false, hidden = false;
	uint16_t heldItem = 0;
	uint16_t carriedMate = 0; ///< robot hors service qu'il transporte
	uint16_t carriedBy = 0;	  ///< hors service : celui qui le transporte
	bool pushing = false;	  ///< tient le chariot
	uint8_t seat = 0;		  ///< place dans le chariot (1 ou 2), 0 : à pied
	uint32_t carriedValue = 0, collectedValue = 0;
	float voiceDb = -120.f;
};

struct ItemView {
	uint16_t id = 0;
	ItemKind kind = ItemKind::Vase;
	FVector3 center{}, visualCenter{}, velocity{}, half{0.25f, 0.25f, 0.25f};
	float yaw = 0.f;
	float integrity = 100.f;
	uint32_t value = 0;
	uint8_t state = net::kItemWorld;
	uint16_t heldBy = 0;
};

/// Chariot de l'escouade.
struct CartView {
	FVector3 feet{}, visualFeet{};
	float yaw = 0.f, speed = 0.f;
	uint16_t pusher = 0;
	int count = 0;		///< objets à bord
	int riders = 0;		///< robots à bord
	uint32_t value = 0;
	float weight = 0.f, limit = 150.f; ///< kg
	bool full = false;	///< limite de poids atteinte, ou dernier objet refusé car trop lourd
};

struct MonsterView {
	uint16_t id = 0;
	Species species = Species::Listener;
	FVector3 feet{}, visualFeet{};
	float yaw = 0.f;
	float speed = 0.f;
	AIState state = AIState::Patrol;
	float stateTime = 0.f;
	uint16_t target = 0;
	float awareness = 0.f;
};

struct DoorView {
	uint16_t id = 0;
	float open = 0.f; ///< 0 fermée … 1 ouverte
	math::FMatrix4 transform; ///< du repère du vantail (gond au sol, vantail vers +x) au monde
	const Door *door = nullptr;
};

struct RubbleView {
	uint16_t id = 0;
	float cleared = 0.f; ///< 0 intact … 1 dégagé
	const Rubble *rubble = nullptr;
};

/// Ce que vise un robot, et ce que ferait la commande d'interaction.
struct Aim {
	enum class Kind : uint8_t { None, Item, Door, Rubble, Teammate, Cart };
	Kind kind = Kind::None;
	uint16_t id = 0; ///< pour le chariot : `kCartHandle` ou `kCartBed`
	float distance = 0.f;
};
inline constexpr uint16_t kCartHandle = 0, kCartBed = 1;

struct HudState {
	bool valid = false;
	uint16_t playerId = 0;
	GameMode mode = GameMode::Solo;
	net::MissionState mission;
	float ownNoiseDb = 0.f;		///< dernier bruit émis par le robot, qui retombe (dB à 1 m)
	float ambientDb = 0.f;		///< niveau à son oreille
	bool noiseWarning = false;
	bool threat = false;		///< un son de créature est audible
	float threatAngle = 0.f;	///< sa direction par rapport au regard (rad, + à droite)
	float threatDb = 0.f;
	float extractionDistance = 0.f, extractionAngle = 0.f;
	int extractionStoreys = 0;	///< étages à descendre (> 0) ou à monter
	bool inExtraction = false;
	Aim aim;
	ItemKind aimKind = ItemKind::Vase;
	float aimIntegrity = 100.f;
	uint32_t aimValue = 0;
	float aimKg = 0.f;
	int aimNeeds = 1;			///< robots nécessaires pour soulever l'objet visé
	bool aimDoorOpen = false;
	uint16_t heldItem = 0;
	ItemKind heldKind = ItemKind::Vase;
	float heldIntegrity = 100.f;
	uint32_t heldValue = 0;
	float heldKg = 0.f;
	int heldNeeds = 1, heldHands = 1; ///< robots nécessaires, robots qui tiennent l'objet
	uint16_t carriedMate = 0;
	bool pushing = false, riding = false;
	bool carried = false;		///< hors service, dans les bras d'un autre ou dans le chariot
	CartView cart;
	float repair = 0.f;			///< remise en service au camion, 0..1 : la sienne, ou celle du robot transporté
	float action = 0.f;			///< progression de l'action maintenue (gravats, relever), 0 : aucune
	float health = 100.f, stamina = 100.f;
	bool downed = false, crouching = false, hidden = false, lamp = false;
	int spares = 0;				///< redémarrages de secours restants (en solo)
	float reboot = 0.f;			///< compte à rebours du redémarrage (s)
	RoomKind room = RoomKind::Bay;
	int standing = 0;			///< robots debout
};

/// Paramètres d'une mission ; tout le reste s'en déduit, sur l'hôte comme sur les clients.
struct MissionSetup {
	MapId map = MapId::Facility;
	Difficulty difficulty = Difficulty::Standard;
	uint32_t seed = 1337;
	uint32_t quota = 0;			///< 0 : calculé d'après le lieu, la difficulté et l'effectif
	float timeLimit = 0.f;		///< 0 : celle de la difficulté
	CustomMode custom{};		///< règles et nom, pour `Difficulty::Custom` seulement
	[[nodiscard]] const Rules &ActiveRules() const noexcept { return difficulty == Difficulty::Custom ? custom.rules : RulesOf(difficulty); }
};

class MissionSimulation {
public:
	MissionSimulation();
	~MissionSimulation();
	MissionSimulation(const MissionSimulation &) = delete;
	MissionSimulation &operator=(const MissionSimulation &) = delete;

	/// Construit le lieu de `setup` et vide la partie.
	void Reset(const MissionSetup &setup, GameMode mode);
	/// Même chose avec un niveau déjà construit (tests).
	void Reset(LevelData level, const MissionSetup &setup, GameMode mode);
	/// Embarque l'escouade : au bout de `kTransitSeconds`, la mission commence d'elle-même.
	void BeginTransit();
	/// Déploie l'escouade, depuis le salon ou en cours de trajet.
	void BeginMission();
	[[nodiscard]] bool Travelling() const noexcept;
	[[nodiscard]] GameMode Mode() const noexcept;
	/// Sans directeur, aucune créature n'entre seule (tests).
	void SetDirector(bool enabled) noexcept;

	// ── Joueurs ────────────────────────────────────────────────────────────
	bool AddPlayer(uint16_t id, const std::string &name);
	void RemovePlayer(uint16_t id);
	void SetPlayerInput(uint16_t id, const PlayerSimInput &input);
	void ApplyNetInput(uint16_t playerId, const net::PlayerInput &input);
	/// Niveau du micro (dBFS) : une voix forte porte plus loin.
	void SetPlayerVoice(uint16_t id, float voiceDb, bool active);
	[[nodiscard]] bool HasPlayer(uint16_t id) const;
	[[nodiscard]] std::vector<PlayerView> Players() const;
	[[nodiscard]] std::optional<PlayerView> Player(uint16_t id) const;
	[[nodiscard]] Aim AimOf(uint16_t playerId) const;
	bool Grab(uint16_t playerId, uint16_t itemId);
	/// Pose l'objet devant soi, ou le lance.
	bool Drop(uint16_t playerId, bool throwIt);
	/// Lâche tout : objet, coéquipier, chariot.
	void Release(uint16_t playerId);

	// ── Boucle ─────────────────────────────────────────────────────────────
	void Step(float dt);

	// ── Réseau ─────────────────────────────────────────────────────────────
	[[nodiscard]] net::GameSnapshot MakeSnapshot(uint32_t sequence, uint64_t timeMs) const;
	/// Client : `localPlayer` est prédit localement, seulement corrigé par l'hôte.
	void ApplySnapshot(const net::GameSnapshot &snapshot, uint16_t localPlayer);
	void ApplyMission(const net::MissionState &mission);
	/// Client : retient où se trouvait son robot en envoyant l'entrée `sequence`.
	void RememberInput(uint16_t localPlayer, uint32_t sequence);

	// ── Vues ───────────────────────────────────────────────────────────────
	[[nodiscard]] const net::MissionState &Mission() const noexcept;
	[[nodiscard]] MissionSetup Setup() const;
	/// Règles de la mission en cours.
	[[nodiscard]] const Rules &ActiveRules() const noexcept;
	[[nodiscard]] net::MissionResult Result() const;
	[[nodiscard]] const LevelData &Level() const noexcept;
	/// Change quand le niveau est reconstruit (l'affichage refait alors ses maillages).
	[[nodiscard]] uint32_t LevelRevision() const noexcept;
	[[nodiscard]] const physics::World &Physics() const noexcept;
	[[nodiscard]] const audio::AcousticField &Field() const noexcept;
	[[nodiscard]] float NoiseAt(const FVector3 &point) const;
	[[nodiscard]] std::vector<ItemView> Items() const;
	[[nodiscard]] std::optional<ItemView> Item(uint16_t id) const;
	[[nodiscard]] std::vector<MonsterView> Monsters() const;
	[[nodiscard]] CartView Cart() const;
	[[nodiscard]] std::vector<DoorView> Doors() const;
	[[nodiscard]] std::vector<RubbleView> RubbleHeaps() const;
	[[nodiscard]] HudState Hud(uint16_t playerId) const;
	[[nodiscard]] bool MissionActive() const noexcept;
	[[nodiscard]] bool MissionEnded() const noexcept;
	[[nodiscard]] std::vector<SimEvent> TakeEvents();

	// ── Scénarios (tests, captures) ────────────────────────────────────────
	uint16_t SpawnMonster(Species species, const FVector3 &feet);
	void Teleport(uint16_t playerId, const FVector3 &feet);
	void MoveCart(const FVector3 &feet, float yaw);
	/// Met un objet dans le chariot, sans passer par un robot ; faux s'il est refusé.
	bool LoadCart(uint16_t itemId);
	/// Coup porté à un robot, comme par une créature.
	void Strike(uint16_t playerId, float damage);
	/// Distance libre dans une direction unitaire, `most` au plus : jusqu'au premier mur ou meuble,
	/// et, vue par le joueur `viewer`, jusqu'au premier corps autre que le sien et que l'objet qu'il porte.
	[[nodiscard]] float OpenDistance(const FVector3 &from, const FVector3 &direction, float most, uint16_t viewer = 0) const;
	void EmitNoise(audio::NoiseSourceKind kind, const FVector3 &position, float levelDb, float seconds, uint16_t player = 0);

private:
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

} // namespace mute
