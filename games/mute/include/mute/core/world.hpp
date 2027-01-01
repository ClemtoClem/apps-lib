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
 * Meubles : ceux qui ont une masse se traînent (`net::kInputGrab`, puis `kInputDrop` pour les
 * tourner). Un meuble contre une porte l'empêche de s'ouvrir, aux robots comme aux créatures ; en
 * travers d'un couloir, il le barre. Derrière une porte de meuble assez grande, un robot se cache.
 *
 * Charges : un objet plus lourd que `Rule::Carry` ne se soulève qu'à plusieurs, chacun le prenant de
 * son côté. Le chariot reçoit objets et secousses jusqu'à `Rule::CartLoad` et ne se vide pas seul.
 * Il roule sans bruit, et deux robots y tiennent, debout ou hors service : leur poids compte.
 * Un robot hors service se transporte (appui bref) ; ramené au camion, il est remis à neuf.
 *
 * Vente : seul ce qui se trouve sur la plateforme du camion, au sol ou dans le chariot qu'on y a
 * garé, est récupéré, et seulement quand on presse le bouton de son pupitre.
 *
 * Outils : quatre par robot, répartis entre l'outil en main et les emplacements 1 à 4 ; les touches
 * 1 à 4 échangent l'outil en main avec l'emplacement choisi. Bousculé, il risque d'en faire tomber
 * un. Une boîte à outils en contient jusqu'à `kToolboxSlots`, et pèse d'autant plus lourd. Réparer
 * une installation (`LevelData::systems`) demande deux outils : l'un en main, l'autre rangé ou sur
 * un coéquipier tout proche.
 */
#include <array>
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
	uint8_t slot = 0;	///< emplacement 1 à 4 à sélectionner, 0 … `kToolSlots` − 1
	[[nodiscard]] bool Has(uint16_t f) const noexcept { return (flags & f) != 0; }
};

/// Fait ponctuel : son, sous-titre, effet visuel. Transmis aux clients par les instantanés.
struct SimEvent {
	enum class Type : uint8_t {
		Impact, Crack, Break, Footstep, Land, Grab, Drop, Extract, QuotaReached, DoorOpen, DoorClose, DoorSlam, RubbleHit, RubbleCleared,
		Growl, Scream, Alert, Swing, Hit, Downed, Revived, Lamp, Arrival,
		CartFull, ///< il refuse un objet ou un robot ; `detail` : 1 trop lourd, 0 plus de place
		MissionEnd,
		Place,		   ///< un objet se pose sur une surface ; `detail` : matière de l'objet, `surface` : matière de la surface
		Slide,		   ///< un objet glisse sur une surface ; mêmes champs
		ContainerOpen,	///< une porte ou un tiroir de meuble s'ouvre ; `subject` : son rang, `kind` : le meuble, `value` : 1 doucement, 2 à la volée
		ContainerClose, ///< il vient de se refermer ; mêmes champs
		PropSlide,		///< un meuble racle le sol ; `kind` : le meuble, `detail` : sa matière, `surface` : celle du sol
		PropKnock,		///< il cogne ou retombe, ou une créature le frappe (`player` 0) ; mêmes champs
		PropRefused,	///< il ne bouge pas ; `detail` : 0 quelqu'un est dessous, 1 pas la place de tourner
		DoorStuck,		///< une porte bloquée par un meuble (`kind`) ; `subject` : la porte, `detail` : sa matière
		DoorLocked,		///< porte de sécurité fermée ; `subject` : la porte, `detail` : 1 quand elle vient de se déverrouiller
		ToolLost,		///< bousculé, un robot laisse échapper un outil ; `subject` : l'outil, `kind` : son `ItemKind`
		ToolGiven,		///< `player` donne à `subject` ; `kind` : l'outil
		ToolPacked,		///< `value` 1 : rangé dans une boîte, 0 : pris dedans ; `kind` : l'outil, `subject` : la boîte
		ToolRefused,	///< `detail` : `ToolRefusal`
		ToolWorn,		///< usé jusqu'au bout ; `kind` : l'outil
		RepairTick,		///< on travaille sur une installation ; `subject` : son rang, `kind` : `SystemKind`, `value` : avancement
		RepairRefused,	///< `detail` : 0 il manque un outil (`surface` : `ItemKind`), 1 elle n'est pas alimentée ; `subject` : son rang
		Repaired,		///< `subject` : son rang, `kind` : `SystemKind`, `detail` : `SystemEffect`
		LiftMove,		///< le monte-charge part ou arrive ; `detail` : 1 il part
		LiftDead,		///< boîtier d'appel sans courant
		WaterDrained,	///< le sous-sol est vidé
		PlatformStart,	///< la plateforme du camion se met en route ; `subject` : objets, `value` : leur valeur
		PlatformEmpty,	///< bouton pressé, mais rien à vendre dessus
		ToolStored,		///< outil reposé dans une armoire ; `subject` : outil, `kind` : son type, `detail` : emplacement
		RotationStep,	///< un objet tourne d'un quart de tour ; `subject` : objet, `kind` : son type, `value` : bruit
		RotationRefused,///< rotation interdite (contenu fragile) ; `subject` : objet, `detail` : axe
		BookTorn,		///< un livre abîmé est déchiré en papier ; `subject` : livre, `value` : feuilles produites
		BookRuined,		///< un livre neuf a subi un choc violent ; `subject` : livre
		PhoneTone,		///< combiné décroché : tonalité ; `subject` : téléphone
		PhoneHangup,	///< combiné raccroché ; `subject` : téléphone
		TelevisionPower,///< télévision branchée ou éteinte ; `detail` : 1 allumée
		ChestOpen,		///< caisse à outils ouverte ; `subject` : caisse
		ChestClose,		///< caisse refermée
		WheelchairLoad,	///< objet posé sur la chaise roulante ; `subject` : objet
		WheelchairRefused, ///< `detail` : 0 forme incompatible, 1 trop lourd
		WheelchairTipped, ///< la chaise a basculé dans une pente ou un escalier
		FireAlarm,		///< bouton piège pressé : alarme incendie et sprinklers
		FireAlarmEnd,	///< l'alarme s'éteint après ses trois minutes
		PhoneCall,		///< un appel part d'une cabine ; `subject` : cabine, `value` : cabine appelée
		PhoneRing,		///< une cabine sonne ; `subject` : cabine
		PhoneAnswer,	///< le correspondant décroche ; `subject` : cabine
		PhoneBusy,		///< pas de cabine libre à appeler
		FleshBurst,		///< une tête de la masse de chair éclate
		RoundComplete,	///< manche réussie : compte à rebours réinitialisé
		RadarFound,		///< détecteur d'objets obtenu après 40 % d'exploration
		ExtractionPoint,	///< extraction sur un point secondaire ; `subject` : objets, `kind` : rang, `value` : valeur
		Count,
	};
	Type type = Type::Impact;
	uint16_t player = 0;
	uint16_t subject = 0; ///< objet, créature, porte, gravats ou meuble selon `type`
	uint8_t kind = 0;	  ///< `ItemKind`, `Species` ou `PropKind`
	uint8_t detail = 0;	  ///< `SurfaceMaterial`, `FloorKind`, allumé, réussite…
	uint8_t surface = 0;  ///< `SurfaceMaterial` de la surface touchée (contacts)
	FVector3 position{};
	float intensity = 0.f; ///< dB à 1 m pour un son
	float value = 0.f;
	uint32_t serial = 0;

	[[nodiscard]] ItemKind Item() const noexcept { return ItemKind(kind); }
	[[nodiscard]] Species Monster() const noexcept { return Species(kind); }
	[[nodiscard]] SurfaceMaterial Material() const noexcept { return SurfaceMaterial(detail); }
	[[nodiscard]] SurfaceMaterial ContactSurface() const noexcept { return SurfaceMaterial(surface); }
	[[nodiscard]] FloorKind Floor() const noexcept { return FloorKind(detail); }
};

/// Pourquoi un outil ne change pas de main (`SimEvent::Type::ToolRefused`).
enum class ToolRefusal : uint8_t { PocketsFull, BoxFull, BoxEmpty, PartnerFull, NothingHeld };

/// Un outil porté par un robot, ou contenu dans une boîte.
struct ToolView {
	uint16_t id = 0; ///< 0 : emplacement vide
	ItemKind kind = ItemKind::Wrench;
	float integrity = 0.f;
	int uses = 0; ///< réparations qu'il peut encore faire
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
	int hauling = -1;		  ///< rang du meuble qu'il traîne
	int nook = -1;			  ///< rang du compartiment où il se cache
	FVector3 lookout{};		  ///< d'où il voit : ses yeux, ou les fentes de sa cachette
	uint32_t carriedValue = 0, collectedValue = 0;
	float voiceDb = -120.f;
	std::array<ToolView, kToolSlots> tools{}; ///< outils rangés dans les emplacements 1 à 4
	ToolView hand{}; ///< outil en main
	uint8_t slot = 0; ///< dernier emplacement sélectionné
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
	int container = -1; ///< compartiment où il est caché (`Container`), −1 sinon
	int tools = 0;		///< boîte : outils qu'elle contient
	math::FQuaternion rotation{}; ///< orientation complète (lacet, tangage, roulis)
	bool plugged = false;		  ///< télévision branchée
	bool powered = false;		  ///< appareil allumé
	bool handsetOff = false;	  ///< combiné filaire décroché
	int socket = -1;			  ///< meuble porteur d'un emplacement (TV, téléphone)
	float chestOpen = 0.f;		  ///< caisse à outils : couvercle ouvert (0 … 1)
};

struct CartSlotView {
	uint16_t item = 0;
	FVector3 local{};
	math::FQuaternion rotation{};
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
	std::array<CartSlotView, kCartSlots> slots{}; ///< places physiques indépendantes, orientation locale comprise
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
	uint8_t heads = 0; ///< masse de chair : têtes encore attachées (0..6)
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

/// Compartiment d'un meuble : une porte (ou deux battants) ou un tiroir.
struct ContainerView {
	uint16_t index = 0;		  ///< rang parmi les compartiments du niveau
	uint16_t prop = 0;		  ///< rang du meuble dans `Level().props`
	uint8_t compartment = 0;  ///< rang dans `CompartmentsOf(kind)`
	PropKind kind = PropKind::Crate;
	FVector3 center{}, front{}; ///< centre de la façade, direction de l'avant
	float open = 0.f;		  ///< 0 fermé … 1 ouvert
	bool opening = false;
	SurfaceMaterial material = SurfaceMaterial::Wood;
	uint16_t item = 0;		  ///< objet à l'intérieur, 0 : vide
};

/// Meuble sorti de sa place d'origine.
struct PropView {
	uint16_t prop = 0;	 ///< rang dans `Level().props`
	FVector3 position{}; ///< au sol, lissée
	float yaw = 0.f;
	uint16_t holder = 0;
	bool loose = false;	 ///< en mouvement
};

/// Installation du bâtiment, en panne ou réparée.
struct SystemView {
	uint16_t index = 0;	   ///< rang dans `LevelData::systems`
	const RepairSystem *system = nullptr;
	bool repaired = false;
	bool powered = true;   ///< faux : il faut d'abord réparer celle qui l'alimente
	float progress = 0.f;  ///< 0 … 1
	bool busy = false;	   ///< quelqu'un y travaille
};

struct LiftView {
	const Elevator *shaft = nullptr;
	FVector3 platform{};			 ///< milieu du plateau, au ras du sol, lissé
	std::array<float, 2> gates{};	 ///< ouverture des grilles, en haut puis en bas
	bool powered = false, moving = false;
	bool down = false;				 ///< arrêté en bas, ou en route vers le bas
};

/// État d'une cabine téléphonique.
enum class PhoneState : uint8_t { Idle, Calling, Ringing, Connected };

struct PhoneBoothView {
	uint16_t prop = 0;
	int room = -1;
	FVector3 position{};
	PhoneState state = PhoneState::Idle;
	uint16_t peer = 0xffff;
	float timer = 0.f;
	bool occupied = false; ///< un robot est dans la cabine
	bool doorOpen = false;
};

/// Alarme incendie déclenchée par le bouton piège de l'université.
struct FireAlarmView {
	bool active = false;
	bool sprinklers = false;
	FVector3 position{};
	float duration = 180.f; ///< trois minutes
	float elapsed = 0.f;
	float remaining = 0.f;
	float volume = 0.f;	  ///< 0 … 1 : volume du bruiteur, qui s'atténue
	float distortion = 0.f; ///< 0 … 1 : déformation croissante du son (buzzer 555)
};

/// Plateforme de récupération du camion.
struct PlatformView {
	FVector3 center{}, half{};
	FVector3 console{};	   ///< pied du pupitre
	float clock = -1.f;	   ///< temps depuis le bouton (s), négatif au repos
	bool running = false;
	int count = 0;		   ///< objets vendables posés dessus, chariot compris
	uint32_t value = 0;
};

/// Chaise roulante et son chargement (un seul objet à la fois, forme compatible).
struct WheelchairView {
	uint16_t prop = 0;
	uint16_t cargo = 0;
	float loadKg = 0.f;
	float tilt = 0.f; ///< inclinaison mesurée (rad)
	bool tipped = false;
	bool pushed = false;
};

/// Ce que vise un robot, et ce que ferait la commande d'interaction.
struct Aim {
	enum class Kind : uint8_t { None, Item, Door, Rubble, Teammate, Cart, Container, Nook, Prop, System, Lift, Button, Partner, FireAlarm };
	Kind kind = Kind::None;
	uint16_t id = 0; ///< pour le chariot : `kCartHandle` ou `kCartBed` ; pour un meuble : le rang du compartiment ; pour une installation : le sien ; pour le monte-charge : le boîtier
	float distance = 0.f;
	int prop = -1;	 ///< meuble déplaçable à portée de main, quoi que vise l'autre commande
	bool interior = false; ///< compartiment : le pointeur vise l'intérieur (et non la porte/le tiroir)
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
	bool radar = false; ///< détecteur d'objets obtenu
	float radarDistance = 0.f, radarAngle = 0.f; ///< vers l'objet le plus proche
	Aim aim;
	ItemKind aimKind = ItemKind::Vase;
	float aimIntegrity = 100.f;
	uint32_t aimValue = 0;
	float aimKg = 0.f;
	int aimNeeds = 1;			///< robots nécessaires pour soulever l'objet visé
	bool aimDoorOpen = false;
	PropKind aimProp = PropKind::Crate; ///< meuble visé
	bool aimDrawer = false;		///< c'est un tiroir
	bool aimMoving = false;		///< il s'ouvre ou se referme
	bool aimStow = false;		///< l'objet tenu peut y être rangé
	int doorBlocker = -1;		///< `PropKind` du meuble qui bloque la porte visée, −1 : elle est libre
	bool aimMovable = false;	///< un meuble à portée peut être déplacé…
	PropKind movable = PropKind::Crate; ///< …celui-ci
	bool hauling = false;		///< il traîne un meuble…
	PropKind hauled = PropKind::Crate;	///< …celui-ci
	float hauledKg = 0.f;
	bool inside = false;		///< caché dans un meuble…
	PropKind shelter = PropKind::Wardrobe; ///< …celui-ci
	float shelterYaw = 0.f;		///< direction de sa façade (rad)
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
	std::array<ToolView, kToolSlots> tools{}; ///< outils rangés dans les emplacements 1 à 4
	ToolView hand{}; ///< outil en main
	uint8_t slot = 0;			///< dernier emplacement sélectionné
	int boxTools = -1;			///< outils dans la boîte tenue ou visée, −1 : aucune boîte
	bool chestOpen = false;		///< la caisse à outils portative est ouverte (menu)
	uint16_t chestBox = 0;		///< caisse ouverte
	std::array<ToolView, kToolChestSlots> chestTools{}; ///< contenu de la caisse ouverte
	int chestCount = 0;
	bool aimCabinet = false;	///< l'armoire à outils visée expose ses emplacements
	bool aimInterior = false; ///< le pointeur vise l'intérieur d'un compartiment (pas sa porte)
	int aimCompartment = -1; ///< rang du compartiment visé dans le meuble
	std::array<ToolView, 4> cabinetTools{}; ///< outils rangés dans l'armoire visée
	int cabinetUsed = 0;		///< emplacements occupés
	bool aimWheelchair = false;
	bool wheelchairAccepts = false; ///< l'objet tenu peut être posé sur la chaise visée
	float wheelchairLoadKg = 0.f;
	uint16_t wheelchairCargo = 0;
	bool aimTelevisionPlugged = false;
	bool aimPhoneOffHook = false;
	float tearProgress = 0.f;	///< progression pour déchirer un livre abîmé
	bool rotationRefused = false;
	SystemKind aimSystem = SystemKind::Hydraulic; ///< installation visée
	SystemEffect aimEffect = SystemEffect::DrainWater;
	std::array<ItemKind, 2> aimTools{ItemKind::Wrench, ItemKind::Wrench}; ///< outils qu'elle demande
	/// Où est chacun : introuvable, dans une poche, sur un coéquipier proche, en main.
	enum class Reach : uint8_t { Missing, Pocket, Partner, Hand };
	std::array<Reach, 2> aimReady{};
	bool aimPowered = true;		///< faux : l'installation visée attend du courant
	bool aimLocked = false;		///< porte visée : verrouillée ; boîtier du monte-charge : hors tension
	RoomKind whereRoom = RoomKind::Corridor; ///< où se trouve l'installation dont dépend ce qui est visé…
	int whereStoreys = 0;		///< …et à combien d'étages au-dessus
	bool liftMoving = false;
	int pendingCount = 0;		///< objets sur la plateforme, prêts à être récupérés
	uint32_t pendingValue = 0;
	bool platformBusy = false;
	bool fireAlarm = false;
	bool sprinklers = false;
	float fireAlarmRemaining = 0.f;
	float fireAlarmVolume = 0.f;
	float fireAlarmDistortion = 0.f;
	bool inPhoneBooth = false;
	PhoneState phoneState = PhoneState::Idle;
	uint16_t phoneBooth = 0;
	uint16_t phonePeer = 0xffff;
	bool phoneConnected = false;
	RoomKind room = RoomKind::Bay;
	int standing = 0;			///< robots debout
};

/// Paramètres d'une mission ; tout le reste s'en déduit, sur l'hôte comme sur les clients.
struct MissionSetup {
	MapId map = MapId::Facility;
	MapSize mapSize = MapSize::Small;
	Difficulty difficulty = Difficulty::Standard;
	uint32_t seed = 1337;
	uint32_t quota = 0;			///< 0 : calculé d'après le lieu, la difficulté et l'effectif
	float timeLimit = 0.f;		///< 0 : celle de la difficulté et de la taille
	uint8_t rounds = 0;			///< 0 : automatique (5 petite, 8 moyenne, 12 grande) ; sinon borné à 5 … 20
	uint8_t campaignLevel = 0;	///< paliers de campagne déjà accomplis : étend cartes, quotas et menaces
	CustomMode custom{};		///< règles et nom, pour `Difficulty::Custom` seulement
	[[nodiscard]] const Rules &ActiveRules() const noexcept { return difficulty == Difficulty::Custom ? custom.rules : RulesOf(difficulty); }
};

/// Nombre de manches effectif (5 … 20) ; 0 en configuration choisit selon la taille de carte.
[[nodiscard]] int MissionRounds(const MissionSetup &setup) noexcept;
/// Règles effectives d'une mission, progression de campagne comprise.
[[nodiscard]] Rules MissionRules(const MissionSetup &setup) noexcept;
/// Phase lunaire (0 … 7) d'un palier de campagne.
[[nodiscard]] uint8_t LunarPhaseFor(uint8_t campaignLevel) noexcept;
/// Identifiant stable de la phase lunaire (`new_moon`, `full_moon`, …).
[[nodiscard]] const char *LunarPhaseName(uint8_t phase) noexcept;
/// Multiplicateur de quota économique selon la progression (1 au palier 0).
[[nodiscard]] float CampaignEconomicFactor(uint8_t campaignLevel) noexcept;

/// Durée d'une mission en secondes : 20/40/80 min selon la taille en mode normal, plus
/// 5/10/20 min en solo en mode normal ; les autres difficultés suivent leurs règles.
[[nodiscard]] float MissionDurationSeconds(const MissionSetup &setup, int players = 1) noexcept;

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
	/// Reprise d'une sauvegarde : applique l'instantané et rétablit une simulation autoritaire.
	void RestoreSnapshot(const net::GameSnapshot &snapshot, uint16_t localPlayer);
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
	/// Compartiments ouvrables du niveau, dans l'ordre de `Level().props`.
	[[nodiscard]] std::vector<ContainerView> Containers() const;
	[[nodiscard]] std::optional<ContainerView> Container(uint16_t index) const;
	/// Ouverture du compartiment d'un meuble (0 … 1), 0 s'il n'existe pas.
	[[nodiscard]] float ContainerOpen(size_t prop, size_t compartment) const noexcept;
	/// Meubles qui ne sont plus à leur place d'origine.
	[[nodiscard]] std::vector<PropView> MovedProps() const;
	[[nodiscard]] bool PropMoved(size_t prop) const noexcept;
	/// Rang du meuble qui bloque la porte `index` de `Level().doors`, −1 si elle est libre.
	[[nodiscard]] int DoorObstacle(size_t index) const;
	[[nodiscard]] std::vector<SystemView> Systems() const;
	/// Monte-charge du lieu, s'il en a un.
	[[nodiscard]] std::optional<LiftView> Lift() const;
	/// Altitude de l'eau du sous-sol noyé ; rien s'il n'y en a pas, ou plus.
	[[nodiscard]] std::optional<float> WaterLevel() const;
	[[nodiscard]] PlatformView Platform() const;
	/// Point d'extraction (0 : camion ; 1 … : points secondaires des grandes cartes).
	[[nodiscard]] PlatformView ExtractionPoint(size_t index) const;
	[[nodiscard]] size_t ExtractionPointCount() const noexcept;
	/// Outils d'une boîte.
	[[nodiscard]] std::vector<ToolView> ToolsIn(uint16_t boxId) const;
	/// Outils rangés dans les emplacements d'une armoire à outils.
	[[nodiscard]] std::array<ToolView, 4> CabinetTools(uint16_t prop) const;
	/// Menu de la caisse à outils portative : ouvrir, prendre, reposer, fermer.
	bool OpenChest(uint16_t playerId, uint16_t boxId);
	void CloseChest(uint16_t playerId);
	bool ChestTake(uint16_t playerId, uint16_t boxId, uint16_t toolId);
	bool ChestDeposit(uint16_t playerId, uint16_t boxId);
	/// Repose l'outil en main dans l'armoire : compartiment ciblé, ou premier emplacement libre.
	bool StoreToolInCabinet(uint16_t playerId, uint16_t prop, int compartment = -1);
	/// Tourne l'objet tenu ou visé (axe 0 X, 1 Y, 2 Z) ; degrés signés.
	bool RotateObject(uint16_t playerId, int axis, float degrees);
	/// Déchire un livre abîmé en papier.
	bool TearBook(uint16_t playerId, uint16_t itemId);
	/// Débranche / rallume une télévision ou une box.
	bool SetItemPlugged(uint16_t itemId, bool plugged);
	bool TogglePhoneHandset(uint16_t playerId, uint16_t itemId);
	/// Pose un objet tenu sur la chaise roulante, ou l'en retire.
	bool PlaceInWheelchair(uint16_t playerId, uint16_t prop);
	bool RemoveFromWheelchair(uint16_t playerId, uint16_t prop);
	/// Scénario : pose un objet du niveau sur la chaise, sans joueur.
	bool LoadWheelchair(uint16_t prop, uint16_t itemId);
	[[nodiscard]] std::optional<WheelchairView> Wheelchair(uint16_t prop) const;
	/// Cabines téléphoniques des grandes cartes : état, appel, réponse, raccrochage.
	[[nodiscard]] std::vector<PhoneBoothView> PhoneBooths() const;
	[[nodiscard]] std::optional<PhoneBoothView> PhoneBooth(uint16_t prop) const;
	/// Depuis l'intérieur d'une cabine : appeler la suivante (ou `targetProp`), répondre, raccrocher.
	bool UsePhoneBooth(uint16_t playerId, uint16_t targetProp = 0xffff);
	bool CallPhoneBooth(uint16_t playerId, uint16_t boothProp, uint16_t targetProp = 0xffff);
	bool HangupPhoneBooth(uint16_t playerId);
	[[nodiscard]] bool OnPhone(uint16_t playerId) const noexcept;
	/// Robot à l'autre bout du combiné, 0 si la ligne n'est pas ouverte.
	[[nodiscard]] uint16_t PhonePartner(uint16_t playerId) const noexcept;
	/// Alarme incendie : bouton piège de l'université (trois minutes, sprinklers, son déformé).
	bool TriggerFireAlarm(uint16_t playerId = 0);
	[[nodiscard]] FireAlarmView FireAlarm() const;
	[[nodiscard]] HudState Hud(uint16_t playerId) const;
	[[nodiscard]] bool MissionActive() const noexcept;
	[[nodiscard]] bool MissionEnded() const noexcept;
	[[nodiscard]] std::vector<SimEvent> TakeEvents();

	// ── Scénarios (tests, captures) ────────────────────────────────────────
	uint16_t SpawnMonster(Species species, const FVector3 &feet);
	void Teleport(uint16_t playerId, const FVector3 &feet);
	void MoveCart(const FVector3 &feet, float yaw);
	/// Déplace un objet au centre donné, sans bruit (tests, captures).
	bool MoveItem(uint16_t itemId, const FVector3 &center);
	/// Met un objet dans le chariot, sans passer par un robot ; faux s'il est refusé.
	bool LoadCart(uint16_t itemId);
	/// Force l'état d'un compartiment (tests, captures), sans bruit ni animation.
	bool SetContainerOpen(uint16_t index, bool open);
	/// Pose un meuble déplaçable ailleurs, sans bruit.
	bool PutProp(size_t prop, const FVector3 &position, uint8_t quarter);
	/// Met un outil neuf dans une poche libre ; 0 si elles sont pleines, son identifiant sinon.
	uint16_t GiveTool(uint16_t playerId, ItemKind kind, float integrity = 100.f);
	/// Range un outil neuf dans une boîte ; faux si elle est pleine.
	bool PackTool(uint16_t boxId, ItemKind kind);
	/// Répare l'installation, sans outil.
	bool FinishRepair(size_t system);
	/// Presse le bouton de la plateforme.
	bool StartPlatform(uint16_t playerId = 0, size_t point = 0);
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
