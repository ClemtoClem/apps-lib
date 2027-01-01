#pragma once
/**
 * @file props.hpp
 * @brief Catalogue du mobilier et du décor : encombrement, cachettes (dessous d'un bureau),
 *        surfaces où poser un objet, bruit des machines. Chaque entrée porte l'identifiant du
 *        modèle 3D créé dans Sandbox (`assets/models/props.gltf`, groupe `Prop_<id>`).
 *
 * Un meuble doté d'une masse (`massKg`) se déplace : un robot le tire ou le pousse pour dégager un
 * passage, ou pour condamner une porte. Les autres sont scellés, ou trop lourds.
 */
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <math/math.hpp>

#include "mute/core/items.hpp"
#include "mute/core/types.hpp"

namespace mute {

enum class PropKind : uint8_t {
	Desk, OfficeChair, MeetingTable, DiningTable, Chair, Bed, Sofa, Wardrobe, Fridge, KitchenCounter,
	Bookshelf, FilingCabinet, Locker, ShopShelf, ShopCounter, Mannequin, ClothesRack, Bench, Planter, VendingMachine,
	TrashBin, Crate, Pallet, Barrel, Turbine, Generator, ControlPanel, ElectricCabinet, Tank, Pump,
	LabBench, ServerRack, CryoPod, Pedestal, Showcase, StoneStatue, WallPainting, Workbench, Basin, PipeRack,
	Toilet, Sink, Television, Debris, CeilingLamp, ExitSign, HangingCables, Vines, BoardedWindow, Truck,
	Cart, ShoppingCart, Column, WallPipe, Kiosk, Dresser, CardboardBox, ToolLocker, ToolCabinet, TVStand, ConferenceTable, Wheelchair, Nightstand,
	StreetLamp, PhoneBooth,
	Chandelier, Rug, CandleSconce, Cobweb, Fireplace, ArmorStand, Piano, GlobeStand, HayBale, MilkCan, SchoolDesk, BulletinBoard, FireExtinguisher, Tapestry, Curtain,
	// Quarante meubles et éléments décoratifs uniques répartis sur les quatorze cartes.
	IndustrialFan, ToolBoard, WarningBeacon, CableReel, BarrelShelf, HookChain, GaugePanel, SteelDrum, MannequinBust, ClothesRackCurved,
	CashRegister, PaddedPanel, NeonSign, FloorLamp, WallClock, PottedFern, Radiator, VanityTable, MirrorOrnate, CoatRack,
	CarpetRunner, WaterCooler, FilingCart, Whiteboard, MedicineCabinet, VelvetRope, MarblePlinth, PortraitGrim, StoneAngel, RoyalBanner,
	CoatOfArms, Sarcophagus, IronChandelier, FireplaceTools, MilkChurnRack, PitchforkStand, FeedTrough, Scarecrow, Chalkboard, AnatomyPoster,
	Count,
};

struct PropDefinition {
	PropKind kind = PropKind::Crate;
	const char *id = "crate";
	math::FVector3 size{1.f, 1.f, 1.f}; ///< largeur (x), hauteur, profondeur (z) ; l'avant regarde +z
	float underside = 0.f;	///< > 0 : on peut se glisser dessous, hauteur libre (m)
	float surface = 0.f;	///< > 0 : hauteur d'un plateau où poser un objet
	float noiseDb = 0.f;	///< > 0 : machine bruyante quand elle tourne
	bool solid = true;		///< faux : décor sans collision (câbles, lampes, lierre)
	float massKg = 0.f;		///< > 0 : un robot peut le déplacer
	bool wheels = false;	///< sur roulettes : il glisse sans effort et presque sans bruit
};

[[nodiscard]] const PropDefinition &PropDef(PropKind kind) noexcept;
/// Un robot peut-il le traîner ?
[[nodiscard]] inline bool Movable(PropKind kind) noexcept { return PropDef(kind).massKg > 0.f; }
/// Matière dominante du meuble : choisit le son des objets qu'on y pose.
[[nodiscard]] SurfaceMaterial PropMaterial(PropKind kind) noexcept;

/// Façon dont s'ouvre un compartiment ; gauche et droite vues par qui fait face au meuble.
/// `Open` : étagère sans porte, toujours accessible.
enum class LeafMotion : uint8_t { HingeLeft, HingeRight, Drawer, Open };

/**
 * Compartiment d'un meuble, derrière sa porte ou dans son tiroir : chacun s'ouvre séparément.
 * Coordonnées dans le repère du meuble (sol au centre, l'avant vers +z). Le compartiment `k` anime
 * les parties `door_l_k`, `door_r_k` et `drawer_k` du modèle.
 */
struct Compartment {
	LeafMotion motion = LeafMotion::HingeLeft;
	math::FVector3 front{};			   ///< centre de la façade
	float halfWidth = 0.3f, halfHeight = 0.3f;
	math::FVector3 inside{}, room{};   ///< volume utile : centre et demi-dimensions
	SurfaceMaterial material = SurfaceMaterial::Wood; ///< parois : bruit et dégâts quand on en tire un objet
	float travel = 0.f;				   ///< course du tiroir (m)
	bool clear = false;				   ///< porte vitrée : le contenu se voit fermé
};

inline constexpr float kLeafAngle = 1.75f; ///< ouverture complète d'une porte de meuble (rad)

/// Compartiments d'un meuble ; vide s'il n'a ni porte ni tiroir.
[[nodiscard]] std::span<const Compartment> CompartmentsOf(PropKind kind) noexcept;
/// Meuble doté de portes ou de tiroirs que l'on peut ouvrir.
[[nodiscard]] inline bool HasOpenable(PropKind kind) noexcept { return !CompartmentsOf(kind).empty(); }
/// L'objet tient-il dans le compartiment ? `turned` : en travers seulement.
[[nodiscard]] bool FitsIn(const Compartment &compartment, const math::FVector3 &half, bool *turned = nullptr) noexcept;

/// Un robot replié tient-il derrière cette porte ?
[[nodiscard]] bool Hideable(const Compartment &compartment) noexcept;

/// Emplacement nommé d'un meuble (`sock_tool_slot_0..3`, `sock_tv_top`, `sock_shelf_0..2`, `sock_cable`, `sock_phone`).
struct PropSocket {
	const char *name = "";
	math::FVector3 local{}; ///< dans le repère du meuble, sol au centre, avant vers +z
	math::FVector3 half{};  ///< volume utile autour du point
};
/// Emplacements d'un meuble, dans l'ordre stable de ses sockets.
[[nodiscard]] std::span<const PropSocket> SocketsOf(PropKind kind) noexcept;
[[nodiscard]] const PropSocket *FindSocket(PropKind kind, std::string_view name) noexcept;
/// Matière principale d'un meuble : boule de neige pour les tables, métal pour les casiers, etc.
[[nodiscard]] bool IsToolCabinet(PropKind kind) noexcept;
[[nodiscard]] inline bool IsOpenShelf(const Compartment &compartment) noexcept { return compartment.motion == LeafMotion::Open; }
/// Limite de charge de la chaise roulante (kg) et hauteur d'assise.
inline constexpr float kWheelchairMaxKg = 90.f, kWheelchairSeat = 0.48f, kWheelchairMaxHeight = 0.50f;
inline constexpr math::FVector3 kWheelchairSeatHalf{0.24f, 0.035f, 0.26f};
/// L'objet (sa boîte englobante et sa masse) tient-il sur l'assise ?
[[nodiscard]] bool WheelchairFits(const math::FVector3 &half, float massKg) noexcept;

/// Un meuble posé : `position` au sol, au centre ; `quarter` quarts de tour (0 : l'avant vers +z).
struct PropSpawn {
	PropKind kind = PropKind::Crate;
	math::FVector3 position{};
	uint8_t quarter = 0;
	float lean = 0.f;  ///< désordre : rotation visuelle supplémentaire (rad), sans effet sur la collision
	float scale = 1.f; ///< échelle visuelle (débris, lierre)
	int room = -1;
	bool running = false; ///< machine en marche
	int system = -1;	  ///< installation en panne qu'il porte (rang dans `LevelData::systems`)

	[[nodiscard]] float Yaw() const noexcept { return float(quarter) * 1.57079632679f + lean; }
	/// Direction de l'avant du meuble.
	[[nodiscard]] math::FVector3 Front() const noexcept { return ForwardXZ(Yaw()) * -1.f; }
	/// Point du repère du meuble, dans le monde.
	[[nodiscard]] math::FVector3 Point(const math::FVector3 &local) const noexcept;
	/// Demi-dimensions au sol, quart de tour compris.
	[[nodiscard]] math::FVector3 Half() const noexcept;
};

/// Boîtes de collision d'un meuble (plateau et pieds pour une table), dans le repère du monde.
[[nodiscard]] std::vector<math::FAABB> PropBoxes(const PropSpawn &prop);

} // namespace mute
