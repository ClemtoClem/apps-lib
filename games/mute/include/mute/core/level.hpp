#pragma once
/**
 * @file level.hpp
 * @brief Niveau de MUTE : pièces, murs, mobilier, portes, gravats, lampes, objets à récupérer,
 *        cachettes et navigation à étages.
 *
 * Deux origines : le dépôt SITE-07 dessiné dans Sandbox (`assets/world/facility.json`) et les
 * bâtiments assemblés par `building.hpp` d'après une graine. Hôte et clients reconstruisent le
 * même niveau à partir de (`MapId`, graine) : le réseau ne transporte jamais la géométrie.
 */
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <audio/acoustic.hpp>
#include <math/math.hpp>

#include "mute/core/items.hpp"
#include "mute/core/nav.hpp"
#include "mute/core/props.hpp"
#include "mute/core/systems.hpp"
#include "mute/core/types.hpp"

namespace mute {

/// Matière d'une paroi : choisit la texture (rendu) et, au sol, le son des pas.
enum class Surface : uint8_t {
	Concrete, DarkConcrete, Tiles, WhiteTiles, Linoleum, Carpet, Parquet, Marble, MetalPlate,
	Plaster, PaintedWall, Wallpaper, Brick, MetalPanel, CeilingPanel, Steel, Hazard, Wood, Glass,
	Asphalt, Cobble, Grass, StoneBlock, Slate, Count,
};
/// Sol sous les pieds : le bruit des pas en dépend.
enum class FloorKind : uint8_t { Hard, Tile, Carpet, Wood, Metal, Water, Count };
/// Ce que l'abandon a fait à une pièce.
enum class Wear : uint8_t { None, Rust, Overgrown, Flooded, Burnt, Count };

enum class RoomKind : uint8_t {
	Bay, Corridor, Stairs, Atrium, Office, OpenSpace, Meeting, Archive, Server, Reception, Living, Bedroom, Kitchen, Bathroom,
	Shop, Clothing, Grocery, Storage, Cafe, Gallery, Exhibit, Turbine, Control, Electrical, Workshop, Lab, Cryo, Filter, Pumps, Chemical,
	Lift, ///< gaine du monte-charge
	TallGrass, Parking, Road, Moat, Barn, Lecture, Library, Dorm, ///< nouveaux lieux et extérieurs
	Crypt, Chapel, Cell, Ward, Morgue, ///< crypte et asile
	Count,
};
/// Un extérieur : sans plafond ni cloisons de salle.
[[nodiscard]] constexpr bool IsOutdoorRoom(RoomKind kind) noexcept {
	return kind == RoomKind::TallGrass || kind == RoomKind::Parking || kind == RoomKind::Road || kind == RoomKind::Moat;
}
/// Identifiant stable (« open_space »), clé i18n `mute.room.<id>`.
[[nodiscard]] const char *RoomName(RoomKind kind) noexcept;

/// Écart de niveau (dB) apporté par le sol à un bruit de pas, et son des pas associé.
[[nodiscard]] float FloorNoiseDb(FloorKind floor) noexcept;
[[nodiscard]] FloorKind FloorOf(Surface surface) noexcept;
/// Matière acoustique d'un sol : contre quoi un objet posé ou glissé entre en contact.
[[nodiscard]] SurfaceMaterial ContactMaterialOf(FloorKind floor) noexcept;

struct Room {
	RoomKind kind = RoomKind::Corridor;
	int storey = 0;
	math::FAABB box{};	 ///< du sol au plafond, entre les murs
	Surface floor = Surface::Concrete, wall = Surface::Plaster, ceiling = Surface::CeilingPanel;
	FloorKind steps = FloorKind::Hard;
	Wear wear = Wear::None;
	bool treasure = false;	///< fermée par des gravats, mieux dotée
	bool outdoor = false;	///< extérieur (parc, parking, route, douves) : pas de plafond
	uint16_t annex = 0;		///< hors d'atteinte tant qu'une installation est en panne : ce qui la ferme, 0 sinon
	float light = 0.1f;		///< éclairement moyen 0..1 (vision des créatures)
	[[nodiscard]] bool Contains(const math::FVector3 &p) const noexcept {
		return p.x >= box.min.x && p.x <= box.max.x && p.z >= box.min.z && p.z <= box.max.z && p.y >= box.min.y - 0.3f && p.y <= box.max.y + 0.3f;
	}
	[[nodiscard]] float Area() const noexcept { return (box.max.x - box.min.x) * (box.max.z - box.min.z); }
};

struct LevelBox {
	std::string name; ///< décor dessiné dans Sandbox ; vide pour un bâtiment assemblé
	math::FVector3 center{};
	math::FVector3 half{};
	Surface surface = Surface::Concrete;
	uint32_t color = 0; ///< teinte 0xRRGGBB ; 0 : celle de la matière
	int16_t room = -1;
	bool solid = true;
	bool visible = true;
	bool cylinder = false;
	bool emissive = false;
};

/// Porte battante : `center` au sol, au milieu du passage ; `alongX` : le mur suit l'axe X.
struct Door {
	uint16_t id = 0;
	math::FVector3 center{};
	float width = 1.1f, height = 2.1f;
	bool alongX = true;
	int8_t swing = 1; ///< côté vers lequel elle s'ouvre
	int8_t hinge = 1; ///< gond à droite (+1) ou à gauche (−1) sur l'axe du mur
	Surface surface = Surface::Wood;
	uint16_t lock = 0; ///< installation qui la tient verrouillée, 0 : aucune
};

/// Passage bouché : à dégager bloc par bloc (bruyant).
struct Rubble {
	uint16_t id = 0;
	math::FVector3 center{};
	float width = 1.1f, height = 2.1f;
	bool alongX = true;
};

struct LootSpawn {
	uint16_t id = 0; ///< identifiant réseau (1..)
	ItemKind kind = ItemKind::Vase;
	math::FVector3 center{};
	math::FVector3 half{};
	float yaw = 0.f;
	int room = -1;
	int16_t container = -1;	 ///< meuble (rang dans `props`) où l'objet est caché, −1 : posé librement
	uint8_t compartment = 0; ///< rang dans `CompartmentsOf`
	bool plugged = false;	 ///< appareil branché sur son emplacement (télévision)
	int16_t socketProp = -1; ///< meuble dont un emplacement porte l'objet (TV, téléphone)
};

struct LightSpawn {
	math::FVector3 position{};
	math::FVector3 color{0.85f, 0.9f, 1.f};
	float intensity = 10.f;
	float range = 11.f;
	float flicker = 0.f; ///< 0 : stable ; 1 : mourante
	int room = -1;		 ///< pièce éclairée (−1 : sans limite)
	bool on = true;
	bool sign = false;	 ///< panneau de sortie : lueur, pas de plafonnier
};

struct MachineSpawn {
	math::FVector3 position{};
	float levelDb = 60.f;
	audio::NoiseSourceKind kind = audio::NoiseSourceKind::Machine;
	float lowPassHz = 2500.f;
	bool alarm = false;
};

/// Bouton d'alarme incendie posé dans une pièce : le presser déclenche l'alarme et les sprinklers.
struct TrapButtonSpawn {
	math::FVector3 position{};
	math::FVector3 half{0.14f, 0.14f, 0.08f};
	int room = -1;
};

/// Point d'extraction secondaire des grandes cartes : zone de dépôt, pupitre et refuge éventuel.
struct ExtractionPoint {
	math::FVector3 center{};
	math::FVector3 half{1.5f, 0.5f, 1.5f};
	math::FVector3 console{};
	bool safe = false; ///< zone sûre : les créatures n'y entrent pas
};

/// Cabine téléphonique extérieure ou intérieure.
struct PhoneBoothSpawn {
	uint16_t prop = 0;
	int room = -1;
};

struct LevelData {
	MapId map = MapId::Facility;
	MapSize mapSize = MapSize::Small;
	uint64_t seed = 0;
	bool night = false; ///< la mission se déroule de nuit (extérieurs des nouveaux lieux)
	std::vector<Room> rooms;
	std::vector<LevelBox> statics;
	std::vector<PropSpawn> props;
	std::vector<Door> doors;
	std::vector<Rubble> rubble;
	std::vector<LootSpawn> loots;
	std::vector<math::FVector3> playerSpawns;
	std::vector<math::FVector3> enemySpawns;
	std::vector<math::FVector3> outdoorEnemySpawns; ///< points de spawning extérieurs (serpent géant)
	std::vector<math::FAABB> hideSpots; ///< volumes où un robot replié échappe aux regards
	std::vector<int> spotOf;			///< par meuble : rang de sa cachette, −1 s'il n'en offre pas
	std::vector<LightSpawn> lights;
	std::vector<MachineSpawn> machines;
	std::vector<RepairSystem> systems;
	std::optional<Elevator> elevator;
	std::optional<Flood> flood;
	std::optional<TrapButtonSpawn> trapButton; ///< bouton piège déclenchant l'alarme incendie
	std::vector<PhoneBoothSpawn> phoneBooths;  ///< cabines des grandes cartes
	std::vector<ExtractionPoint> extraExtractions; ///< points d'extraction secondaires (grandes cartes)
	math::FVector3 extractionCenter{};
	math::FVector3 extractionHalf{2.1f, 0.5f, 1.5f};
	math::FVector3 cartPosition{};
	math::FVector3 console{}; ///< pied du pupitre de la plateforme, au bord de la zone
	NavGrid nav;

	[[nodiscard]] bool InExtraction(const math::FVector3 &feet, float margin = 0.f) const noexcept;
	/// Point d'extraction `index` (0 : camion ; 1 … : `extraExtractions`).
	[[nodiscard]] bool InExtractionAt(const math::FVector3 &feet, size_t index, float margin = 0.f) const noexcept;
	[[nodiscard]] bool InAnyExtraction(const math::FVector3 &feet, float margin = 0.f) const noexcept;
	[[nodiscard]] size_t ExtractionPointCount() const noexcept { return 1 + extraExtractions.size(); }
	[[nodiscard]] math::FVector3 ExtractionCenter(size_t index) const noexcept;
	[[nodiscard]] math::FVector3 ExtractionHalf(size_t index) const noexcept;
	[[nodiscard]] math::FVector3 ExtractionConsole(size_t index) const noexcept;
	/// Pièce contenant `p`, −1 hors du bâtiment.
	[[nodiscard]] int RoomAt(const math::FVector3 &p) const noexcept;
	[[nodiscard]] FloorKind FloorAt(const math::FVector3 &p) const noexcept;
	/// `p` (pieds d'un robot replié) est-il dans une cachette ?
	[[nodiscard]] bool Hidden(const math::FVector3 &p) const noexcept;
	/// Valeur totale des objets intacts en vue ; ceux que cachent les meubles, ou que ferme une panne, sont un supplément.
	[[nodiscard]] uint32_t LootValue() const noexcept;
	[[nodiscard]] math::FAABB Bounds() const noexcept;
	/// Le niveau possède-t-il au moins une pièce extérieure ?
	[[nodiscard]] bool HasOutdoor() const noexcept;
};

/// Niveau minuscule (deux pièces) : tests, et repli si le fichier Sandbox est illisible.
[[nodiscard]] LevelData BuiltinFacilityLevel();
/// Charge le dépôt produit par Sandbox. En cas d'échec : niveau de repli et message dans `error`.
[[nodiscard]] LevelData LoadFacilityLevel(const std::string &path, std::string *error = nullptr);
/// Niveau d'une mission : le dépôt, ou un bâtiment assemblé d'après la graine et la taille.
[[nodiscard]] LevelData MakeLevel(MapId map, uint64_t seed, MapSize size = MapSize::Small, int campaignLevel = 0, int rounds = 0);

/// Dresse le pupitre au bord de la plateforme, là où il ne gêne rien ; à appeler avant `BlockNavigation`.
void PlaceConsole(LevelData &level);
/// Ajoute les cachettes et les machines du mobilier (`props`).
void IndexProps(LevelData &level);
/// Marque dans `nav` ce que boîtes et meubles rendent infranchissable, puis portes et gravats.
void BlockNavigation(LevelData &level);
/// Retire le meuble `prop` de la navigation et des cachettes, le temps de le déplacer.
void LiftProp(LevelData &level, size_t prop);
/// L'y remet, là où il se trouve maintenant.
void SettleProp(LevelData &level, size_t prop);
/// Le vantail de la porte rencontre-t-il cette boîte en s'ouvrant ?
[[nodiscard]] bool SweepsOver(const Door &door, const math::FAABB &box) noexcept;

} // namespace mute
