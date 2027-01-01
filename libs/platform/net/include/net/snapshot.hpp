#pragma once
/**
 * @file snapshot.hpp
 * @brief État de partie sérialisable échangé par `net::session` : entrées joueurs (TCP),
 *        joueurs / objets physiques extractibles / ennemis / mission (snapshots UDP et TCP),
 *        résultat de mission.
 *
 * Encodage binaire compact petit-boutiste (flottants IEEE-754 32 bits, longueurs préfixées,
 * aucune allocation proportionnelle à une valeur non bornée : chaque décodeur valide les
 * bornes et rend `NONE` sur charge utile tronquée ou incohérente).
 */
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <core/core.hpp>
#include <math/math.hpp>

namespace net {

inline constexpr uint16_t kProtocolVersion = 11;
inline constexpr size_t kMaxPlayersInSnapshot = 16;
inline constexpr size_t kMaxItemsInSnapshot = 512;
inline constexpr size_t kMaxEnemiesInSnapshot = 64;
inline constexpr size_t kMaxObjectsInSnapshot = 512;
inline constexpr size_t kMaxFixturesInSnapshot = 256;
inline constexpr size_t kMaxEventsInSnapshot = 96;
inline constexpr size_t kMaxNameLength = 32;
inline constexpr size_t kPockets = 4; ///< petits objets qu'un joueur porte sur lui

enum InputFlags : uint16_t {
	kInputSprint = 1u << 0,
	kInputCrouch = 1u << 1,
	kInputGrab = 1u << 2,
	kInputDrop = 1u << 3,
	kInputInteract = 1u << 4,
	kInputUse = 1u << 5,
	kInputVoiceActive = 1u << 6,
	kInputRadio = 1u << 7,
	kInputJump = 1u << 8,
	kInputLamp = 1u << 9, ///< lampe allumée (état, pas un appui)
	kInputLetGo = 1u << 10, ///< se défait de ce qu'il a en poche, à l'emplacement actif
	kInputRotateY = 1u << 11, ///< T : quart de tour autour de Y (ou maintenu : rotation continue)
	kInputRotateX = 1u << 12, ///< Maj+T : quart de tour autour de X
	kInputRotateZ = 1u << 13, ///< Ctrl+T : quart de tour autour de Z
	kInputSlotSelect = 1u << 14, ///< touche 1 à 4 : échange l'outil en main avec `slot`
};

enum PlayerFlags : uint8_t {
	kPlayerReady = 1u << 0,
	kPlayerAlive = 1u << 1,
	kPlayerDowned = 1u << 2,
	kPlayerSpeaking = 1u << 3,
	kPlayerRadio = 1u << 4,
	kPlayerSprinting = 1u << 5,
	kPlayerCrouching = 1u << 6,
	kPlayerLamp = 1u << 7,
};

enum ItemStates : uint8_t { kItemWorld = 0, kItemHeld = 1, kItemExtracted = 2, kItemBroken = 3, kItemStored = 4 /* rangé dans le chariot */, kItemHidden = 5 /* dissimulé dans un meuble */, kItemPocket = 6 /* sur un joueur */, kItemPacked = 7 /* dans un autre objet (`heldBy`) */, kItemMounted = 8 /* posé sur une chaise roulante (`heldBy`) */ };
enum ItemFlags : uint8_t { kItemPlugged = 1u << 0, kItemPowered = 1u << 1, kItemHandsetOff = 1u << 2 };
enum MissionPhases : uint8_t { kPhaseLobby = 0, kPhaseDeployed = 1, kPhaseExtraction = 2, kPhaseSuccess = 3, kPhaseFailed = 4, kPhaseTransit = 5 /* en route vers le lieu */ };

struct PlayerInput {
	uint16_t playerId = 0;
	uint32_t sequence = 0;
	/// Déplacement local : x = droite, z = avant (−1 … 1).
	float moveRight = 0.f;
	float moveForward = 0.f;
	/// Orientation de la caméra (radians) : lacet autour de Y, tangage borné.
	float yaw = 0.f;
	float pitch = 0.f;
	uint16_t flags = 0;
	uint8_t slot = 0; ///< emplacement 1 à 4 sélectionné (avec `kInputSlotSelect`)

	[[nodiscard]] bool Has(uint16_t flag) const noexcept { return (flags & flag) != 0; }
};

struct PlayerState {
	uint16_t id = 0;
	std::string name;
	uint32_t lastInputSequence = 0;
	math::FVector3 position{};
	float yaw = 0.f;
	float pitch = 0.f;
	float health = 100.f;
	float stamina = 100.f;
	uint16_t heldItem = 0;
	std::array<uint16_t, kPockets> pockets{}; ///< emplacements 1 à 4, 0 : vide
	uint16_t hand = 0;						   ///< outil en main, 0 : main vide
	uint8_t slot = 0;						   ///< dernier emplacement sélectionné
	uint32_t carriedValue = 0;
	uint32_t collectedValue = 0;
	uint8_t flags = kPlayerAlive;
	float voiceDb = -120.f;
};

struct ItemState {
	uint16_t id = 0;
	uint8_t kind = 0; ///< type de trésor (vase, statue, montre, appareil…)
	math::FVector3 position{};
	math::FVector3 velocity{};
	float yaw = 0.f;
	uint16_t integrity = 1000; ///< 0 … 1000 (millièmes)
	uint32_t value = 0;
	uint8_t state = kItemWorld;
	uint16_t heldBy = 0;
	uint16_t weightGrams = 1000;
	math::FQuaternion rotation{}; ///< orientation complète
	uint8_t flags = 0;			  ///< `ItemFlags`
	int16_t socketProp = -1;	  ///< meuble dont un emplacement porte l'objet, −1 sinon
	uint8_t chestOpen = 0;		  ///< caisse à outils : ouverture du couvercle (0 … 255)
};

struct EnemyState {
	uint16_t id = 0;
	uint8_t kind = 0;  ///< espèce, définie par le jeu
	math::FVector3 position{};
	math::FVector3 investigateTarget{};
	float yaw = 0.f;
	uint8_t state = 0; ///< état de son comportement, défini par le jeu
	uint8_t targetPlayer = 0;
	float health = 100.f;
	float alert = 0.f; ///< 0 … 1
	float lastHeardDb = -120.f;
};

/// Élément du décor dont l'état change (porte, passage bouché, machine…) ; sens défini par le jeu.
struct ObjectState {
	uint16_t id = 0;
	uint8_t state = 0;
	uint8_t progress = 0; ///< 0 … 255
};

/// Élément du décor déplacé pendant la partie : seuls ceux qui ont quitté leur place voyagent.
struct FixtureState {
	uint16_t id = 0;
	math::FVector3 position{};
	uint8_t turn = 0;	 ///< orientation, définie par le jeu
	uint8_t state = 0;	 ///< défini par le jeu
	uint16_t holder = 0; ///< joueur qui le déplace, 0 : personne
};

/// Fait ponctuel (choc, cri, pas). Il est répété dans plusieurs snapshots de suite, car UDP peut en
/// perdre ; `serial` croissant permet au client de ne le jouer qu'une fois.
struct WorldEvent {
	uint32_t serial = 0;
	uint8_t type = 0;
	uint8_t kind = 0;
	uint8_t detail = 0;
	uint8_t surface = 0; ///< matière de la surface touchée, pour les sons de contact
	uint16_t player = 0;
	uint16_t subject = 0; ///< objet, créature ou élément du décor concerné
	math::FVector3 position{};
	float intensity = 0.f;
	float value = 0.f;
};

struct MissionState {
	uint8_t phase = kPhaseLobby;
	uint8_t map = 0;		///< lieu, défini par le jeu
	uint8_t mapSize = 0;	///< taille choisie (petite, moyenne, grande)
	uint8_t difficulty = 0;
	uint32_t seed = 0;
	uint32_t quota = 0;
	uint32_t collected = 0;
	uint32_t extractedItems = 0;
	uint32_t brokenItems = 0;
	uint32_t brokenValue = 0;
	uint32_t noiseEvents = 0;
	float elapsedSeconds = 0.f;
	float timeLimitSeconds = 600.f;
	float extractionDistance = 0.f;
	uint32_t cartValue = 0;
	float evacuation = 0.f; ///< progression du trajet aller, puis du départ, 0 … 1
	float tension = 0.f;	///< pression ressentie, 0 … 1 (musique)
	// ── Campagne, manches, exploration et radar ──────────────────────────────
	uint8_t rounds = 1;        ///< nombre de manches de la mission (5 à 20 en campagne)
	uint8_t round = 1;         ///< manche en cours (1 … rounds)
	uint8_t campaignLevel = 0; ///< paliers de campagne accomplis (0 = première mission)
	uint8_t lunarPhase = 0;    ///< cycle lunaire 0 … 7
	uint8_t radar = 0;         ///< 1 : détecteur d'objets obtenu
	uint8_t explored = 0;      ///< pourcentage de la carte explorée (0 … 100)
	uint32_t totalObjects = 0; ///< objets de valeur générés sur la carte
	uint32_t requiredObjects = 0; ///< objectif global : 80 % des objets
	uint32_t roundTarget = 0;  ///< total cumulé d'objets à extraire pour la manche en cours
	uint32_t roundValueTarget = 0; ///< total cumulé de valeur économique exigé pour la manche
	std::vector<uint8_t> custom; ///< paramètres propres au jeu, opaques ici ; 255 octets au plus
};

struct GameSnapshot {
	uint32_t sequence = 0;
	uint64_t timeMs = 0;
	MissionState mission;
	std::vector<PlayerState> players;
	std::vector<ItemState> items;
	std::vector<EnemyState> enemies;
	std::vector<ObjectState> objects;
	std::vector<FixtureState> fixtures;
	std::vector<WorldEvent> events;
};

/// Bilan d'un joueur.
struct PlayerTally {
	uint16_t id = 0;
	std::string name;
	uint32_t collectedValue = 0;
	uint32_t brokenValue = 0;
	uint16_t items = 0;
	uint16_t noises = 0;	///< bruits forts provoqués
	uint16_t downs = 0;
	uint16_t revives = 0;
	float distance = 0.f;	///< parcourue (m)
	bool alive = true;
};

struct MissionResult {
	uint8_t success = 0;
	uint32_t quota = 0;
	uint32_t collected = 0;
	uint32_t extractedItems = 0;
	uint32_t brokenItems = 0;
	uint32_t noiseEvents = 0;
	float elapsedSeconds = 0.f;
	std::vector<PlayerTally> players;
};

[[nodiscard]] std::vector<uint8_t> EncodePlayerInput(const PlayerInput &input);
[[nodiscard]] Option<PlayerInput> DecodePlayerInput(std::span<const uint8_t> bytes);

[[nodiscard]] std::vector<uint8_t> EncodeMissionState(const MissionState &mission);
[[nodiscard]] Option<MissionState> DecodeMissionState(std::span<const uint8_t> bytes);

[[nodiscard]] std::vector<uint8_t> EncodeSnapshot(const GameSnapshot &snapshot);
[[nodiscard]] Option<GameSnapshot> DecodeSnapshot(std::span<const uint8_t> bytes);

[[nodiscard]] std::vector<uint8_t> EncodeMissionResult(const MissionResult &result);
[[nodiscard]] Option<MissionResult> DecodeMissionResult(std::span<const uint8_t> bytes);

} // namespace net
