#pragma once
/**
 * @file elevator.hpp
 * @brief Plugin « elevators » : ascenseurs réalistes (README.md).
 *
 *   geometry      parois, portes, états des blocs
 *   construction  vérification d'une gaine, cabines, paliers, kits, ascenseur d'exemple
 *   records       ascenseurs de la dimension courante, sauvegarde
 *   movement      portes, afficheurs, sons, machine à états, trajets
 *   destinations  trajets vers une autre dimension (transfert invisible), gaines générées, kiosque
 *   controls      boutons, panneau de cabine, configuration, commande /elevator
 *   switchboard   tableau électrique : diagnostic, numérotation, essais
 *
 * Le MOTEUR est posé au-dessus du centre d'une gaine carrée de côté impair S (5, 7 ou 9). La cabine en remplit
 * l'intérieur (S − 2) : plancher (« cabin_floor »), parois libres, plafond (« cabin_ceiling »). Vu du centre, les
 * parois de cabine sont à ± half = (S − 3) / 2, les portes palières à ± (half + 1). Une porte peut être sur
 * n'importe quelle face, à n'importe quelle place `u` ; chaque porte palière a sa porte de cabine en face.
 */
#include <map>

#include <voxelia/plugins/sdk.hpp>

namespace elevators {

using namespace voxelia::sdk;

inline constexpr int kShaftMin = 5, kShaftMax = 9, kCabinMin = 4, kCabinMax = 8;
inline constexpr std::string_view kMotor = "elevators:motor", kAirName = "vanilla:air";
inline constexpr std::array<std::string_view, 4> kStyles{"modern", "industrial", "backrooms", "glass"};

// ── Réglages ────────────────────────────────────────────────────────────────

struct Settings {
	double speed = 3, accel = 1.6, doorTime = 4, doorSpeed = 0.45;
	int maxHeight = 30, shaftMin = kShaftMin, shaftMax = kShaftMax, floorGap = 4, cabinHeight = 4;
	bool ownerOnly = false;
};
/// Réglages du monde, relus une fois par seconde.
[[nodiscard]] const Settings &Config();
void ReloadSettings();
/// Côté de gaine impair, ramené dans [kShaftMin, kShaftMax].
[[nodiscard]] int OddSize(double v, int fallback);

// ── Géométrie ───────────────────────────────────────────────────────────────

enum class Side : uint8_t { North, South, East, West };
inline constexpr std::array kSides{Side::North, Side::South, Side::East, Side::West};

/// (dx, dz) : vers l'extérieur ; (ux, uz) : la droite vue de l'extérieur ; (ax, az) : le long de la paroi.
struct SideInfo {
	std::string_view id, message;
	int dx, dz, ux, uz, ax, az, param, facing;
};
[[nodiscard]] const SideInfo &Info(Side side);
[[nodiscard]] Side SideFrom(std::string_view id);
[[nodiscard]] Side SideToward(double dx, double dz);
[[nodiscard]] std::string SideName(Side side);

/// Cellule de la face `side`, à `r` de la colonne `center`, à la place `u`, altitude `y`.
[[nodiscard]] Cell FaceCell(Cell center, Side side, int r, int y, int u);
[[nodiscard]] std::string Key(Cell c);
[[nodiscard]] Cell FromKey(std::string_view key);
/// Remplit la boîte dont `a` et `b` sont deux coins opposés.
void FillBox(Cell a, Cell b, std::string_view block);
[[nodiscard]] int AirCount(Cell a, Cell b);

/// Ce que le plugin doit savoir d'un bloc (« elevators:modern_cabin_door_open » : style « modern », partie « cabin_door_open »).
struct Traits {
	std::string name, style, part;
	bool cabinFloor = false, cabinCeiling = false;
	[[nodiscard]] bool Is(std::string_view what) const { return part == what || (part.starts_with(what) && part.size() > what.size() && part[what.size()] == '_'); }
	[[nodiscard]] bool Has(std::string_view text) const { return name.contains(text); }
};
[[nodiscard]] const Traits &TraitsOf(BlockId id);
[[nodiscard]] const Traits &TraitsAt(Cell c);
[[nodiscard]] std::string StyleOf(std::string_view block);

/// Porte : première cellule à la place `u` de sa paroi, 1 ou 2 blocs de large ; `at` : porte palière seulement.
struct Door {
	Side side = Side::South;
	int u = 0, width = 1;
	std::string base;
	Cell at{};
	[[nodiscard]] bool Covers(Side s, int place) const { return s == side && place >= u && place < u + width; }
	[[nodiscard]] bool Faces(const Door &o) const { return side == o.side && u == o.u && width == o.width; }
	[[nodiscard]] std::string Label() const;
};
/// Porte dont la première cellule (en bas) est en `c` ; `part` : « cabin_door » ou « landing_door ».
/// `u` y est relatif à `c` ; `error` : porte mal tournée.
struct FoundDoor {
	Door door;
	std::string error;
};
[[nodiscard]] std::optional<FoundDoor> DoorAt(Cell c, Side side, std::string_view part);
void PlaceDoor(Cell c, Side side, const std::string &base);
[[nodiscard]] std::string DoorNames(const std::vector<Door> &doors);

/// Met un bloc dans un état (« open », « 3 », « lit »…) ; ses autres parties suivent.
void SetBlockState(Cell c, std::string_view state);
/// Même chose si le bloc est encore du genre attendu.
void SetStateIf(Cell c, std::string_view part, std::string_view state);

// ── Ascenseur ───────────────────────────────────────────────────────────────

enum class Phase : uint8_t { Idle, DoorsOpening, DoorsOpen, DoorsClosing, WaitingDeparture, MovingUp, MovingDown, Transfer, Decelerating, Stopping, Arrived, Maintenance, Failed };
[[nodiscard]] std::string_view PhaseId(Phase p);
[[nodiscard]] Phase PhaseFrom(std::string_view id);
[[nodiscard]] std::string PhaseName(Phase p);

struct Fixture {
	Cell at;
	std::string style;
};
/// Contenu de la cabine ; positions relatives à son coin minimal.
struct Cabin {
	std::vector<Door> doors;
	std::vector<Fixture> displays;
	std::vector<Cell> panels;
};
/// Arrêt ; `y` : plancher de la cabine.
struct Stop {
	int y = 0;
	std::string name, label;
	std::vector<Door> doors;
	std::vector<Cell> calls, displays, arrows;
};
/// Retour là d'où vient la cabine (ascenseur d'arrivée d'un transfert).
struct Back {
	std::string dimension, label;
	Cell motor;
	int floor = 0;
	bool wentUp = false;
};

struct Elevator {
	std::string id; ///< position du moteur « x,y,z »
	Cell motor;
	int half = 2, h = kCabinMin, reach = 30;
	std::string style = "modern", owner;
	Side side = Side::South;
	Cabin cabin;
	std::vector<Stop> floors; ///< du plus bas au plus haut
	int floor = 0, lastDir = 0;
	Phase phase = Phase::Idle;
	double phaseTime = 0;
	std::vector<int> queue;				///< arrêts demandés
	std::vector<std::string> external;	///< destinations ajoutées à la main
	std::optional<double> doorTime, speed;
	std::optional<int> target;
	std::optional<Back> back;
	std::string departure; ///< destination extérieure demandée
	bool hold = false;
	bool cabinDirty = false;	 ///< afficheur ou panneau posé, ou cassé : cabine à relire
	bool pendingRestore = false; ///< chargé, pas encore remis en état (sa gaine n'est pas chargée)

	[[nodiscard]] int Width() const { return 2 * half + 1; }
	[[nodiscard]] int Wall() const { return half + 1; }
	[[nodiscard]] int FloorCount() const { return static_cast<int>(floors.size()); }
	[[nodiscard]] const Stop &At(int i) const { return floors[static_cast<size_t>(i)]; }
	[[nodiscard]] const Stop &Here() const { return At(floor); }
	[[nodiscard]] Cell CabinMin(int i) const { return {motor.x - half, At(i).y, motor.z - half}; }
	[[nodiscard]] Cell CabinMax(int i) const { return CabinMin(i) + Cell{Width() - 1, h - 1, Width() - 1}; }
	[[nodiscard]] Cell CabinDoor(int i, const Door &d) const { return FaceCell(motor, d.side, half, At(i).y + 1, d.u); }
	[[nodiscard]] const Door *FacingDoor(const Door &landing) const;
	[[nodiscard]] Cell LandingDoor(int i) const;
	[[nodiscard]] Cell Panel() const;
	[[nodiscard]] std::string Label(int i) const;
	[[nodiscard]] std::string FloorName(int i) const;
	[[nodiscard]] std::string Clip() const { return "elevators:cabin:" + id; }
	[[nodiscard]] std::string File() const;
	[[nodiscard]] bool OutOfService() const { return phase == Phase::Maintenance || phase == Phase::Failed; }
};

[[nodiscard]] Value ToValue(const Elevator &e);
[[nodiscard]] Elevator FromValue(const Value &v);

// ── Ascenseurs de la dimension ──────────────────────────────────────────────

using Records = std::map<std::string, Elevator, std::less<>>;
[[nodiscard]] Records &All();
[[nodiscard]] Elevator *Find(std::string_view id);
/// Celui dont la gaine contient la cellule (bouton, porte, cabine).
[[nodiscard]] Elevator *FindAt(Cell c);
void Save();
/// Charge ceux de la dimension courante, si elle a changé.
void LoadDimension();
void ForgetDimension();
[[nodiscard]] bool DimensionLoaded();

// ── Construction ────────────────────────────────────────────────────────────

struct Scan {
	std::optional<Elevator> record;
	std::vector<std::string> problems, warnings, info; ///< seuls les problèmes empêchent la mise en service
};
[[nodiscard]] Scan ScanShaft(Cell motor);
/// Met en service (ou à jour) l'ascenseur d'un moteur, en gardant sa configuration ; nul s'il n'est pas en ordre.
Elevator *Register(Cell motor, bool quiet);
void BuildCabin(Cell min, const std::string &style, int half, int h, const std::vector<Door> &doors);
/// Palier dans le mur : porte (première cellule en `c`), afficheur, sens, appel, encadrement. `floor` les reçoit.
void PlaceLanding(Stop &floor, Cell c, Side side, int u, const std::string &style, int width, bool glass);
[[nodiscard]] std::vector<Door> LandingDoorsAt(Cell center, int y, int half);
/// Vide carré autour d'une cellule.
struct Shaft {
	Cell center;
	int half = 0;
	std::string error;
};
[[nodiscard]] Shaft ShaftAround(Cell c);
void PlaceCabinKit(Entity actor, Cell c, const std::string &item);
void PlaceLandingKit(Entity actor, Cell c, const std::string &item);
Elevator *BuildDemo(Entity player, const std::string &style, int floors, int size, std::string_view mode, int h);

// ── Marche ──────────────────────────────────────────────────────────────────

/// Profil trapézoïdal : accélération, croisière, décélération.
struct Profile {
	double distance = 0, accel = 1, cruise = 0, ta = 0, tc = 0;
	Profile() = default;
	Profile(double distance, double speed, double accel);
	struct Sample {
		double s = 0, v = 0;
	};
	[[nodiscard]] double Duration() const { return 2 * ta + tc; }
	[[nodiscard]] Sample At(double t) const;
};

struct Destination {
	std::string id, label, dimension, style, fromShaft;
	bool surface = false, up = false;
	std::optional<Cell> motor;
	int floor = 0;
	std::vector<std::string> from;
};

struct Trip {
	Profile profile;
	double t = 0, startY = 0, creak = 2;
	int dir = 1, target = 0, shown = 0;
	Entity cab;
	std::optional<Destination> destination; ///< trajet vers une autre dimension
	double leaveAfter = 0;					///< distance parcourue dans la gaine de départ
};
[[nodiscard]] std::map<std::string, Trip, std::less<>> &Trips();

bool SetPhase(Elevator &e, Phase next);
bool Request(Elevator &e, int floor);
/// Raccourcit l'attente : les portes se ferment au pas suivant.
void CloseNow(Elevator &e);
void HoldDoors(Elevator &e);
void SetDoors(const Elevator &e, std::string_view state);
void RefreshDisplays(Elevator &e);
void ShowLandings(const Elevator &e, int at, int dir);
[[nodiscard]] double DoorTime(const Elevator &e);
[[nodiscard]] std::vector<Entity> Riders(const Elevator &e, Vec3 cabin);
void StartTrip(Elevator &e, Trip trip);
void LandCabin(Elevator &e, const Trip &trip, int floor);
/// Remet en état après un chargement ; une cabine en route est reposée à l'arrêt visé.
void Restore(Elevator &e);
void Tick(Elevator &e, double dt);

void Sound(std::string_view name, Cell c);
[[nodiscard]] std::string MotorChannel(const Elevator &e);
void StartMotor(const Elevator &e);
void StopMotor(const Elevator &e);
void Say(const std::string &text);

// ── Destinations, tableau ───────────────────────────────────────────────────

/// Profondeur explorée sous un moteur : réglage « max_height », ou toute la gaine si elle est générée.
[[nodiscard]] int ReachOf(const std::string &id);
[[nodiscard]] std::vector<Destination> Destinations();
/// Destinations proposées par un ascenseur, retour compris.
[[nodiscard]] std::vector<Destination> DestinationsOf(const Elevator &e);
[[nodiscard]] std::string DestinationName(const Destination &d);
void RequestDestination(Elevator &e, std::string_view id);
void StartExternal(Elevator &e);
/// À la distance prévue, passe dans l'autre dimension.
void UpdateExternal(Elevator &e, Trip &trip);
void PrepareGenerated(double dt);

[[nodiscard]] List ConfigFields(const Elevator &e);
[[nodiscard]] std::string ApplyConfig(Elevator &e, Entity player, const Value &values);
void PlaceSwitchboard(const Elevator &e);

void RegisterDestinations();
void RegisterControls();
void RegisterSwitchboard();

} // namespace elevators
