// Définitions de mute/core/building.hpp
#include "mute/core/building.hpp"
#include "mute/core/loot.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <set>

namespace mute {

namespace {

using RK = RoomKind;
using PK = PropKind;
using S = Surface;

constexpr float kWall = 0.1f;		 ///< demi-épaisseur d'une cloison (une face par pièce)
constexpr float kSlab = 0.3f;		 ///< plafond + plancher
constexpr float kDoorWidth = 1.1f, kDoorHeight = 2.1f;
constexpr float kStairLength = 9.f, kStairDepth = 5.f, kLanding = 1.5f;
constexpr int kStairSteps = 18;
constexpr float kShaftWidth = 3.5f, kShaftDepth = 3.f, kLiftGate = 1.8f;
constexpr float kWaterLine = -0.9f; ///< eau du sous-sol, sous le rez-de-chaussée
constexpr float RoundHalf(float v) noexcept { return std::round(v * 2.f) * 0.5f; }

/// Rectangle au sol.
struct Rect {
	float x0 = 0.f, z0 = 0.f, x1 = 0.f, z1 = 0.f;
	[[nodiscard]] float Width() const noexcept { return x1 - x0; }
	[[nodiscard]] float Depth() const noexcept { return z1 - z0; }
	[[nodiscard]] bool Overlaps(const Rect &o) const noexcept { return x0 < o.x1 && o.x0 < x1 && z0 < o.z1 && o.z0 < z1; }
	[[nodiscard]] Rect Grown(float m) const noexcept { return {x0 - m, z0 - m, x1 + m, z1 + m}; }
	[[nodiscard]] bool Holds(float x, float z) const noexcept { return x > x0 && x < x1 && z > z0 && z < z1; }
};

/// `from` privé des trous : au plus quatre morceaux par trou.
std::vector<Rect> Cut(const Rect &from, const std::vector<Rect> &holes) {
	std::vector<Rect> parts{from};
	for (const Rect &h : holes) {
		std::vector<Rect> next;
		for (const Rect &p : parts) {
			if (!p.Overlaps(h)) {
				next.push_back(p);
				continue;
			}
			const float x0 = std::max(p.x0, h.x0), x1 = std::min(p.x1, h.x1), z0 = std::max(p.z0, h.z0), z1 = std::min(p.z1, h.z1);
			for (const Rect &r : {Rect{p.x0, p.z0, x0, p.z1}, Rect{x1, p.z0, p.x1, p.z1}, Rect{x0, p.z0, x1, z0}, Rect{x0, z1, x1, p.z1}})
				if (r.Width() > 0.01f && r.Depth() > 0.01f)
					next.push_back(r);
		}
		parts = std::move(next);
	}
	return parts;
}

struct Finish {
	S floor, wall, ceiling;
};

/// Recette d'un lieu.
struct Theme {
	MapId map;
	int storeys;
	float width;			///< longueur du hall (m)
	float wing;				///< profondeur d'une aile
	float height;			///< sous plafond
	float hall;				///< largeur du hall
	bool atrium;			///< hall ouvert sur les étages
	RK hallKind;
	Finish hallFinish;
	float roomMin, roomMax; ///< largeur d'une pièce
	float split;			///< probabilité d'une arrière-pièce
	float links;			///< probabilité d'une porte entre voisines
	float open;				///< probabilité d'une grande ouverture au lieu d'une porte
	std::vector<RK> ground, upper;
	std::vector<Wear> wear;
	float wearChance;
	float lightsOn;			///< part des plafonniers qui marchent encore
	math::FVector3 lamp;
	int loot;
	std::vector<ItemKind> treasure; ///< objets propres au lieu, tirés plus souvent
	float lift, flood, lock;		///< probabilité d'un monte-charge, d'un sous-sol noyé, d'une porte de sécurité
};

const Theme &ThemeOf(MapId map) {
	using I = ItemKind;
	static const std::vector<Theme> kThemes = {
		{MapId::Mall, 3, 42.f, 11.f, 3.7f, 11.f, true, RK::Atrium, {S::Tiles, S::Plaster, S::CeilingPanel}, 7.f, 11.f, 0.35f, 0.4f, 0.55f,
		 {RK::Shop, RK::Grocery, RK::Cafe, RK::Clothing, RK::Shop, RK::Storage}, {RK::Clothing, RK::Shop, RK::Shop, RK::Cafe, RK::Storage, RK::Office},
		 {Wear::Overgrown, Wear::Flooded, Wear::Overgrown}, 0.45f, 0.34f, {0.92f, 0.95f, 1.f}, 30, {I::Jewels, I::Monitor, I::Radio, I::Clock, I::SmallSafe}, 0.75f, 0.4f, 0.5f},
		{MapId::Apartments, 3, 34.f, 10.f, 2.8f, 2.5f, false, RK::Corridor, {S::Carpet, S::Wallpaper, S::Plaster}, 5.f, 7.f, 0.7f, 0.45f, 0.f,
		 {RK::Living, RK::Bedroom, RK::Kitchen, RK::Bathroom, RK::Storage}, {RK::Living, RK::Bedroom, RK::Kitchen, RK::Bedroom, RK::Bathroom, RK::Living},
		 {Wear::Burnt, Wear::Flooded, Wear::Overgrown}, 0.4f, 0.3f, {1.f, 0.82f, 0.58f}, 26, {I::Vase, I::Clock, I::Radio, I::Painting, I::Jewels}, 0.35f, 1.f, 0.4f},
		{MapId::Offices, 2, 40.f, 11.f, 3.0f, 3.f, false, RK::Corridor, {S::Carpet, S::PaintedWall, S::CeilingPanel}, 6.f, 13.f, 0.4f, 0.55f, 0.2f,
		 {RK::Reception, RK::OpenSpace, RK::Office, RK::Archive, RK::Meeting, RK::Cafe}, {RK::OpenSpace, RK::Office, RK::Meeting, RK::Office, RK::Server, RK::Archive},
		 {Wear::Flooded, Wear::Burnt, Wear::Overgrown}, 0.32f, 0.42f, {0.95f, 0.98f, 0.9f}, 25, {I::Monitor, I::ServerDrive, I::ArchiveTape, I::SmallSafe}, 0.5f, 0.35f, 1.f},
		{MapId::Museum, 2, 40.f, 13.f, 4.4f, 5.f, false, RK::Corridor, {S::Marble, S::PaintedWall, S::Plaster}, 9.f, 14.f, 0.3f, 0.6f, 0.65f,
		 {RK::Gallery, RK::Exhibit, RK::Gallery, RK::Reception, RK::Storage, RK::Exhibit}, {RK::Gallery, RK::Exhibit, RK::Gallery, RK::Archive, RK::Workshop},
		 {Wear::Overgrown, Wear::Flooded}, 0.3f, 0.3f, {1.f, 0.88f, 0.7f}, 24, {I::Painting, I::Statue, I::Vase, I::Jewels, I::Painting, I::Crystal, I::Fossil, I::AntiqueKey}, 0.4f, 0.4f, 1.f},
		{MapId::PowerPlant, 2, 40.f, 10.f, 4.6f, 12.f, true, RK::Turbine, {S::DarkConcrete, S::MetalPanel, S::Concrete}, 7.f, 11.f, 0.35f, 0.4f, 0.15f,
		 {RK::Electrical, RK::Workshop, RK::Pumps, RK::Storage, RK::Control}, {RK::Control, RK::Electrical, RK::Office, RK::Workshop, RK::Archive},
		 {Wear::Rust, Wear::Burnt, Wear::Rust}, 0.6f, 0.36f, {1.f, 0.78f, 0.5f}, 24, {I::ServerDrive, I::Toolbox, I::GoldBar, I::Safe}, 1.f, 0.45f, 0.4f},
		{MapId::Research, 2, 38.f, 11.f, 3.1f, 3.f, false, RK::Corridor, {S::WhiteTiles, S::PaintedWall, S::CeilingPanel}, 6.f, 10.f, 0.45f, 0.5f, 0.1f,
		 {RK::Lab, RK::Chemical, RK::Office, RK::Lab, RK::Storage, RK::Reception}, {RK::Lab, RK::Cryo, RK::Server, RK::Lab, RK::Office, RK::Control},
		 {Wear::Burnt, Wear::Flooded, Wear::Overgrown}, 0.35f, 0.44f, {0.86f, 0.95f, 1.f}, 25, {I::Specimen, I::Microscope, I::Crystal, I::ServerDrive, I::Specimen}, 0.45f, 0.35f, 1.f},
		{MapId::WaterWorks, 2, 40.f, 10.f, 4.2f, 11.f, true, RK::Filter, {S::Concrete, S::Tiles, S::Concrete}, 7.f, 11.f, 0.35f, 0.4f, 0.15f,
		 {RK::Pumps, RK::Chemical, RK::Workshop, RK::Pumps, RK::Storage}, {RK::Control, RK::Lab, RK::Pumps, RK::Office, RK::Electrical},
		 {Wear::Flooded, Wear::Rust, Wear::Overgrown, Wear::Flooded}, 0.65f, 0.34f, {0.8f, 1.f, 0.92f}, 24, {I::Toolbox, I::Microscope, I::Specimen, I::SmallSafe}, 0.45f, 1.f, 0.4f},
		{MapId::HauntedHouse, 2, 32.f, 9.f, 2.9f, 2.8f, false, RK::Corridor, {S::Parquet, S::Wallpaper, S::Plaster}, 5.f, 7.5f, 0.72f, 0.5f, 0.f,
		 {RK::Living, RK::Bedroom, RK::Kitchen, RK::Storage, RK::Bathroom, RK::Archive}, {RK::Living, RK::Bedroom, RK::Bedroom, RK::Bathroom, RK::Storage, RK::Living},
		 {Wear::Burnt, Wear::Overgrown, Wear::Flooded, Wear::Rust}, 0.5f, 0.18f, {1.f, 0.72f, 0.42f}, 26, {I::Painting, I::Vase, I::Clock, I::Jewels, I::BookPristine, I::Crystal, I::AntiqueKey, I::Lantern, I::WineBottle, I::Teapot}, 0.3f, 0.4f, 0.5f},
		{MapId::Castle, 3, 44.f, 12.f, 4.4f, 6.f, false, RK::Corridor, {S::Marble, S::StoneBlock, S::Slate}, 7.f, 11.f, 0.4f, 0.5f, 0.3f,
		 {RK::Gallery, RK::Exhibit, RK::Living, RK::Kitchen, RK::Storage, RK::Archive, RK::Workshop}, {RK::Gallery, RK::Exhibit, RK::Living, RK::Bedroom, RK::Storage, RK::Archive, RK::Office},
		 {Wear::Overgrown, Wear::Rust, Wear::Burnt}, 0.35f, 0.2f, {1.f, 0.76f, 0.46f}, 30, {I::GoldBar, I::Jewels, I::Statue, I::Painting, I::Crystal, I::SmallSafe, I::AntiqueKey, I::WineBottle, I::Teapot, I::Lantern}, 0.4f, 0.3f, 0.7f},
		{MapId::Farm, 2, 38.f, 11.f, 3.f, 3.2f, false, RK::Corridor, {S::Wood, S::Plaster, S::Concrete}, 6.f, 10.f, 0.55f, 0.45f, 0.15f,
		 {RK::Barn, RK::Living, RK::Kitchen, RK::Storage, RK::Workshop, RK::Grocery, RK::Bathroom}, {RK::Living, RK::Bedroom, RK::Storage, RK::Archive, RK::Barn},
		 {Wear::Overgrown, Wear::Rust, Wear::Flooded}, 0.5f, 0.22f, {1.f, 0.82f, 0.6f}, 28, {I::Toolbox, I::GoldBar, I::Jewels, I::Vase, I::Clock, I::Specimen, I::Lantern, I::WineBottle, I::Teapot}, 0.4f, 0.45f, 0.5f},
		{MapId::University, 2, 48.f, 12.f, 3.3f, 5.f, false, RK::Corridor, {S::Linoleum, S::PaintedWall, S::CeilingPanel}, 6.5f, 11.f, 0.45f, 0.55f, 0.25f,
		 {RK::Lecture, RK::Library, RK::Office, RK::Lab, RK::Meeting, RK::Cafe, RK::Reception, RK::Bathroom, RK::Storage}, {RK::Lecture, RK::Library, RK::Office, RK::Lab, RK::OpenSpace, RK::Archive, RK::Server, RK::Dorm},
		 {Wear::Burnt, Wear::Flooded, Wear::Overgrown, Wear::Rust}, 0.32f, 0.38f, {0.82f, 0.9f, 1.f}, 34, {I::Monitor, I::ServerDrive, I::BookPristine, I::Microscope, I::ArchiveTape, I::StorageDisk, I::Crystal, I::Trophy, I::Fossil, I::Teapot}, 0.55f, 0.35f, 1.f},
		{MapId::Crypt, 2, 42.f, 11.f, 3.8f, 4.2f, false, RK::Crypt, {S::Cobble, S::StoneBlock, S::Slate}, 6.5f, 10.5f, 0.4f, 0.55f, 0.3f,
		 {RK::Crypt, RK::Crypt, RK::Chapel, RK::Archive, RK::Storage, RK::Workshop, RK::Exhibit}, {RK::Crypt, RK::Chapel, RK::Archive, RK::Exhibit, RK::Storage, RK::Living},
		 {Wear::Overgrown, Wear::Rust, Wear::Flooded}, 0.42f, 0.14f, {1.f, 0.68f, 0.4f}, 28, {I::GoldBar, I::Jewels, I::AntiqueKey, I::Fossil, I::Statue, I::Teapot, I::Lantern, I::Crystal}, 0.35f, 0.35f, 0.6f},
		{MapId::Asylum, 2, 46.f, 12.f, 3.2f, 3.f, false, RK::Corridor, {S::Tiles, S::PaintedWall, S::CeilingPanel}, 6.f, 10.5f, 0.5f, 0.55f, 0.15f,
		 {RK::Cell, RK::Ward, RK::Morgue, RK::Bathroom, RK::Office, RK::Archive, RK::Lab, RK::Kitchen, RK::Storage}, {RK::Cell, RK::Ward, RK::Morgue, RK::Dorm, RK::Lab, RK::Office, RK::Archive, RK::Bathroom, RK::Storage},
		 {Wear::Flooded, Wear::Burnt, Wear::Overgrown, Wear::Rust}, 0.42f, 0.24f, {0.84f, 0.93f, 1.f}, 30, {I::Trophy, I::Fossil, I::Microscope, I::Specimen, I::AntiqueKey, I::Lantern, I::Teapot, I::Clock, I::Crystal}, 0.5f, 0.35f, 0.8f},
	};
	for (const Theme &t : kThemes)
		if (t.map == map)
			return t;
	return kThemes.front();
}

/// Matières d'une pièce ; celles du lieu quand la fonction ne les impose pas.
Finish FinishOf(RK kind, const Theme &theme) {
	const S wall = theme.hallFinish.wall, ceiling = theme.hallFinish.ceiling;
	if (theme.map == MapId::Castle) {
		switch (kind) {
		case RK::Gallery:
		case RK::Exhibit:
		case RK::Atrium:
		case RK::Corridor: return {S::Marble, S::StoneBlock, S::Slate};
		case RK::Living:
		case RK::Bedroom: return {S::Parquet, S::StoneBlock, S::Plaster};
		case RK::Archive: return {S::Wood, S::StoneBlock, S::Slate};
		case RK::Workshop:
		case RK::Storage: return {S::Concrete, S::StoneBlock, S::Concrete};
		case RK::Kitchen: return {S::Tiles, S::Tiles, S::Plaster};
		default: break;
		}
	} else if (theme.map == MapId::Farm && (kind == RK::Living || kind == RK::Bedroom || kind == RK::Archive)) {
		return {S::Wood, kind == RK::Archive ? S::Wood : S::Plaster, S::Plaster};
	} else if (theme.map == MapId::Crypt) {
		switch (kind) {
		case RK::Crypt:
		case RK::Archive: return {S::Cobble, S::StoneBlock, S::Slate};
		case RK::Chapel: return {S::Marble, S::StoneBlock, S::Slate};
		case RK::Living:
		case RK::Bedroom: return {S::Parquet, S::StoneBlock, S::Plaster};
		default: break;
		}
	} else if (theme.map == MapId::Asylum) {
		switch (kind) {
		case RK::Cell: return {S::Tiles, S::PaintedWall, S::Plaster};
		case RK::Ward: return {S::Linoleum, S::PaintedWall, S::CeilingPanel};
		case RK::Morgue: return {S::WhiteTiles, S::Tiles, S::Plaster};
		default: break;
		}
	}
	switch (kind) {
	case RK::Bay: return {S::DarkConcrete, S::MetalPanel, S::Concrete};
	case RK::Stairs: return {S::Concrete, S::Concrete, S::Concrete};
	case RK::Office:
	case RK::OpenSpace:
	case RK::Meeting: return {S::Carpet, S::PaintedWall, S::CeilingPanel};
	case RK::Archive: return {S::Linoleum, S::Plaster, S::CeilingPanel};
	case RK::Server: return {S::MetalPlate, S::MetalPanel, S::CeilingPanel};
	case RK::Reception: return {S::Marble, S::PaintedWall, S::CeilingPanel};
	case RK::Living: return {S::Parquet, S::Wallpaper, S::Plaster};
	case RK::Bedroom: return {S::Carpet, S::Wallpaper, S::Plaster};
	case RK::Kitchen: return {S::Linoleum, S::WhiteTiles, S::Plaster};
	case RK::Bathroom: return {S::Tiles, S::WhiteTiles, S::Plaster};
	case RK::Shop:
	case RK::Clothing: return {S::Parquet, S::PaintedWall, S::CeilingPanel};
	case RK::Grocery:
	case RK::Cafe: return {S::Linoleum, S::WhiteTiles, S::CeilingPanel};
	case RK::Storage: return {S::Concrete, S::Brick, S::Concrete};
	case RK::Gallery: return {S::Parquet, S::PaintedWall, S::Plaster};
	case RK::Exhibit: return {S::Marble, S::Plaster, S::Plaster};
	case RK::Electrical:
	case RK::Workshop:
	case RK::Control: return {S::DarkConcrete, S::MetalPanel, S::Concrete};
	case RK::Lab:
	case RK::Cryo:
	case RK::Chemical: return {S::WhiteTiles, S::WhiteTiles, S::CeilingPanel};
	case RK::Pumps: return {S::MetalPlate, S::Tiles, S::Concrete};
	case RK::TallGrass: return {S::Concrete, S::Brick, S::Concrete};
	case RK::Parking: return {S::DarkConcrete, S::Concrete, S::Concrete};
	case RK::Road: return {S::DarkConcrete, S::Concrete, S::Concrete};
	case RK::Moat: return {S::Concrete, S::Brick, S::Concrete};
	case RK::Barn: return {S::Wood, S::Wood, S::Concrete};
	case RK::Lecture: return {S::Parquet, S::PaintedWall, S::CeilingPanel};
	case RK::Library: return {S::Parquet, S::Wallpaper, S::Plaster};
	case RK::Dorm: return {S::Carpet, S::Wallpaper, S::Plaster};
	case RK::Crypt: return {S::Cobble, S::StoneBlock, S::Slate};
	case RK::Chapel: return {S::Marble, S::StoneBlock, S::Slate};
	case RK::Cell: return {S::Tiles, S::PaintedWall, S::Plaster};
	case RK::Ward: return {S::Linoleum, S::PaintedWall, S::CeilingPanel};
	case RK::Morgue: return {S::WhiteTiles, S::Tiles, S::Plaster};
	default: return {theme.hallFinish.floor, wall, ceiling};
	}
}

enum class Gap : uint8_t { Door, Arch, Rubble };

/// Ouverture entre deux pièces : sur la ligne `line` (z si `alongX`), de `from` à `to`.
struct Opening {
	int a = -1, b = -1;
	bool alongX = true;
	float line = 0.f, from = 0.f, to = 0.f;
	Gap kind = Gap::Door;
	bool locked = false; ///< porte de sécurité
	[[nodiscard]] float Middle() const noexcept { return (from + to) * 0.5f; }
	[[nodiscard]] float Height(float ceiling) const noexcept { return kind == Gap::Arch ? std::min(2.7f, ceiling - 0.2f) : kDoorHeight; }
};

struct Flight {
	Rect lane;
	int storey = 0;
	bool rising = true; ///< monte vers +x
};

enum class DecorPlacement : uint8_t { Wall, Floor, Ceiling, Solid };
struct UniqueDecorEntry {
	PropKind kind;
	DecorPlacement place;
};

const std::vector<UniqueDecorEntry> &UniqueDecorFor(MapId map) {
	using P = PropKind;
	using D = DecorPlacement;
	static const std::vector<UniqueDecorEntry> kFacility = {{P::IndustrialFan, D::Wall}, {P::ToolBoard, D::Wall}, {P::WarningBeacon, D::Wall}, {P::CableReel, D::Floor}, {P::BarrelShelf, D::Wall}, {P::HookChain, D::Ceiling}};
	static const std::vector<UniqueDecorEntry> kMall = {{P::MannequinBust, D::Floor}, {P::ClothesRackCurved, D::Floor}, {P::CashRegister, D::Floor}, {P::NeonSign, D::Wall}, {P::PottedFern, D::Floor}};
	static const std::vector<UniqueDecorEntry> kApartments = {{P::ClothesRackCurved, D::Floor}, {P::FloorLamp, D::Floor}, {P::WallClock, D::Wall}, {P::PottedFern, D::Floor}, {P::Radiator, D::Wall}, {P::VanityTable, D::Solid}, {P::MirrorOrnate, D::Wall}, {P::CoatRack, D::Solid}, {P::CarpetRunner, D::Floor}};
	static const std::vector<UniqueDecorEntry> kOffices = {{P::FloorLamp, D::Floor}, {P::WallClock, D::Wall}, {P::PottedFern, D::Floor}, {P::Radiator, D::Wall}, {P::WaterCooler, D::Solid}, {P::FilingCart, D::Solid}, {P::Whiteboard, D::Wall}};
	static const std::vector<UniqueDecorEntry> kMuseum = {{P::VelvetRope, D::Floor}, {P::MarblePlinth, D::Solid}, {P::PortraitGrim, D::Wall}, {P::StoneAngel, D::Floor}};
	static const std::vector<UniqueDecorEntry> kPowerPlant = {{P::IndustrialFan, D::Wall}, {P::ToolBoard, D::Wall}, {P::WarningBeacon, D::Wall}, {P::BarrelShelf, D::Wall}, {P::GaugePanel, D::Wall}, {P::SteelDrum, D::Floor}};
	static const std::vector<UniqueDecorEntry> kResearch = {{P::ToolBoard, D::Wall}, {P::GaugePanel, D::Wall}, {P::MedicineCabinet, D::Wall}, {P::Whiteboard, D::Wall}, {P::Chalkboard, D::Wall}};
	static const std::vector<UniqueDecorEntry> kWaterWorks = {{P::IndustrialFan, D::Wall}, {P::CableReel, D::Floor}, {P::HookChain, D::Ceiling}, {P::GaugePanel, D::Wall}, {P::SteelDrum, D::Floor}};
	static const std::vector<UniqueDecorEntry> kHaunted = {{P::FloorLamp, D::Floor}, {P::VanityTable, D::Solid}, {P::MirrorOrnate, D::Wall}, {P::CoatRack, D::Solid}, {P::PaddedPanel, D::Wall}, {P::PortraitGrim, D::Wall}, {P::StoneAngel, D::Floor}, {P::IronChandelier, D::Ceiling}, {P::FireplaceTools, D::Floor}};
	static const std::vector<UniqueDecorEntry> kCastle = {{P::MirrorOrnate, D::Wall}, {P::CarpetRunner, D::Floor}, {P::StoneAngel, D::Floor}, {P::RoyalBanner, D::Wall}, {P::CoatOfArms, D::Wall}, {P::Sarcophagus, D::Solid}, {P::IronChandelier, D::Ceiling}, {P::FireplaceTools, D::Floor}};
	static const std::vector<UniqueDecorEntry> kFarm = {{P::MilkChurnRack, D::Floor}, {P::PitchforkStand, D::Floor}, {P::FeedTrough, D::Solid}, {P::Scarecrow, D::Floor}};
	static const std::vector<UniqueDecorEntry> kUniversity = {{P::WallClock, D::Wall}, {P::CarpetRunner, D::Floor}, {P::FilingCart, D::Solid}, {P::Whiteboard, D::Wall}, {P::MarblePlinth, D::Solid}, {P::Chalkboard, D::Wall}, {P::AnatomyPoster, D::Wall}, {P::PottedFern, D::Floor}};
	static const std::vector<UniqueDecorEntry> kCrypt = {{P::HookChain, D::Ceiling}, {P::StoneAngel, D::Floor}, {P::Sarcophagus, D::Solid}, {P::IronChandelier, D::Ceiling}, {P::PortraitGrim, D::Wall}};
	static const std::vector<UniqueDecorEntry> kAsylum = {{P::PaddedPanel, D::Wall}, {P::MedicineCabinet, D::Wall}, {P::AnatomyPoster, D::Wall}, {P::WallClock, D::Wall}};
	switch (map) {
	case MapId::Mall: return kMall;
	case MapId::Apartments: return kApartments;
	case MapId::Offices: return kOffices;
	case MapId::Museum: return kMuseum;
	case MapId::PowerPlant: return kPowerPlant;
	case MapId::Research: return kResearch;
	case MapId::WaterWorks: return kWaterWorks;
	case MapId::HauntedHouse: return kHaunted;
	case MapId::Castle: return kCastle;
	case MapId::Farm: return kFarm;
	case MapId::University: return kUniversity;
	case MapId::Crypt: return kCrypt;
	case MapId::Asylum: return kAsylum;
	default: return kFacility;
	}
}

ItemKind NewCurioForMap(MapId map, Dice &dice) {
	using I = ItemKind;
	static const std::array<I, 20> kAll = {I::MarbleBust, I::VintageCamera, I::OilLamp, I::PocketWatch, I::SilverCandelabra, I::ShipModel, I::VinylRecord, I::GameCartridge, I::VHSTape, I::Typewriter,
										   I::SewingMachine, I::PorcelainDoll, I::AlchemistFlask, I::BrassCompass, I::WarMedal, I::CeramicMask, I::FilmReel, I::SilverCutlery, I::ChessSet, I::Spyglass};
	std::vector<I> pool;
	const auto add = [&](std::initializer_list<I> list) { pool.insert(pool.end(), list); };
	switch (map) {
	case MapId::Castle: add({I::SilverCandelabra, I::PocketWatch, I::WarMedal, I::CeramicMask, I::BrassCompass, I::PorcelainDoll, I::MarbleBust}); break;
	case MapId::HauntedHouse: add({I::PorcelainDoll, I::OilLamp, I::PocketWatch, I::VintageCamera, I::CeramicMask, I::MarbleBust}); break;
	case MapId::Farm: add({I::OilLamp, I::BrassCompass, I::WarMedal, I::PocketWatch, I::ShipModel, I::ChessSet}); break;
	case MapId::University: add({I::Typewriter, I::VintageCamera, I::VinylRecord, I::GameCartridge, I::Spyglass, I::BrassCompass, I::ChessSet, I::MarbleBust}); break;
	case MapId::Crypt: add({I::SilverCandelabra, I::CeramicMask, I::WarMedal, I::PocketWatch, I::AlchemistFlask, I::BrassCompass, I::MarbleBust}); break;
	case MapId::Asylum: add({I::PorcelainDoll, I::VintageCamera, I::AlchemistFlask, I::Typewriter, I::VHSTape, I::PocketWatch}); break;
	case MapId::Museum: add({I::MarbleBust, I::CeramicMask, I::SilverCandelabra, I::PocketWatch, I::BrassCompass, I::Spyglass}); break;
	case MapId::Mall: add({I::VinylRecord, I::VHSTape, I::GameCartridge, I::VintageCamera, I::SilverCutlery, I::PorcelainDoll}); break;
	case MapId::Apartments: add({I::VinylRecord, I::VHSTape, I::VintageCamera, I::SewingMachine, I::PocketWatch, I::SilverCutlery, I::PorcelainDoll}); break;
	case MapId::Offices: add({I::Typewriter, I::VintageCamera, I::PocketWatch, I::VHSTape, I::GameCartridge, I::SilverCutlery}); break;
	case MapId::PowerPlant: add({I::AlchemistFlask, I::BrassCompass, I::FilmReel, I::OilLamp}); break;
	case MapId::Research: add({I::AlchemistFlask, I::VintageCamera, I::FilmReel, I::BrassCompass, I::Spyglass}); break;
	case MapId::WaterWorks: add({I::BrassCompass, I::OilLamp, I::FilmReel, I::AlchemistFlask}); break;
	default: pool.assign(kAll.begin(), kAll.end()); break;
	}
	return pool.empty() ? kAll[size_t(dice.Int(0, int(kAll.size()) - 1))] : dice.Pick(pool);
}

class Builder {
public:
	Builder(MapId map, uint64_t seed, MapSize size, int campaignLevel = 0, int rounds = 0)
		: m_theme(ThemeOf(map)), m_size(size), m_campaignLevel(std::max(0, campaignLevel)), m_rounds(rounds), m_seed(seed),
		  m_dice(seed * 1000003ull + uint64_t(map) * 7919ull + 17ull), m_fate(seed * 7368787ull + uint64_t(map) * 15485863ull + 3ull) {
		m_level.map = map;
		m_level.mapSize = size;
		m_level.seed = seed;
		m_level.night = true;
		const float wide = size == MapSize::Medium ? 1.15f : size == MapSize::Large ? 1.3f : 1.f;
		const float deep = size == MapSize::Medium ? 1.08f : size == MapSize::Large ? 1.15f : 1.f;
		// La campagne étend les cartes horizontalement et verticalement à chaque palier.
		const float growth = std::min(float(m_campaignLevel), 8.f);
		m_theme.width = RoundHalf(m_theme.width * wide * (1.f + 0.055f * growth));
		m_theme.wing = RoundHalf(m_theme.wing * deep * (1.f + 0.04f * growth));
		m_theme.hall = std::max(m_theme.hall, RoundHalf(m_theme.hall * (size == MapSize::Medium ? 1.08f : size == MapSize::Large ? 1.15f : 1.f)));
		m_theme.loot = int(std::round(float(m_theme.loot) * (size == MapSize::Medium ? 1.5f : size == MapSize::Large ? 2.1f : 1.f) * (1.f + 0.04f * growth)));
		const int extra = size == MapSize::Medium ? 1 : size == MapSize::Large ? 2 : 0;
		const int spread = size == MapSize::Medium ? 1 : size == MapSize::Large ? 1 : 0;
		m_storeys = m_theme.storeys + extra + (spread > 0 ? int(seed % uint64_t(spread + 1)) : 0) + m_campaignLevel / 2;
		m_theme.storeys = m_storeys;
		m_pitch = m_theme.height + kSlab;
	}

	LevelData Build() {
		Plan();
		Connect();
		Block();
		Lock();
		Shell();
		Stairs();
		Equip();
		Furnish();
		Truck();
		DecorateUnique(m_level, m_level.map, m_seed);
		Navigate();
		if (m_level.map == MapId::University)
			PlaceTrapButton();
		ExtraExtractions();
		Lights();
		Decay();
		Loot();
		TopUpLoot();
		Spawns();
		Clutter();
		for (size_t i = 0; i < m_level.props.size(); ++i)
			if (m_level.props[i].kind == PK::PhoneBooth)
				m_level.phoneBooths.push_back({uint16_t(i), m_level.props[i].room});
		IndexProps(m_level);
		return std::move(m_level);
	}

private:
	[[nodiscard]] float Base(int storey) const noexcept { return float(storey) * m_pitch; }
	[[nodiscard]] Rect Floor(int room) const noexcept {
		const math::FAABB &b = m_level.rooms[size_t(room)].box;
		return {b.min.x, b.min.z, b.max.x, b.max.z};
	}

	int AddRoom(RK kind, int storey, const Rect &r) {
		Room room;
		room.kind = kind;
		room.storey = storey;
		room.box = {{r.x0, Base(storey), r.z0}, {r.x1, Base(storey) + m_theme.height, r.z1}};
		const Finish f = kind == m_theme.hallKind ? m_theme.hallFinish : FinishOf(kind, m_theme);
		room.floor = f.floor;
		room.wall = f.wall;
		room.ceiling = f.ceiling;
		room.outdoor = IsOutdoorRoom(kind);
		if (room.outdoor)
			room.light = 0.1f;
		if (!room.outdoor && kind != RK::Bay && kind != RK::Stairs && m_dice.Chance(m_theme.wearChance))
			room.wear = m_dice.Pick(m_theme.wear);
		if (storey > 0 && kind == m_theme.hallKind && m_theme.atrium && m_theme.map != MapId::Mall)
			room.floor = S::MetalPlate; // passerelles au-dessus des machines
		room.steps = room.wear == Wear::Flooded ? FloorKind::Water : FloorOf(room.floor);
		m_level.rooms.push_back(room);
		return int(m_level.rooms.size()) - 1;
	}

	RK PickKind(int storey) {
		const std::vector<RK> &pool = storey == 0 ? m_theme.ground : m_theme.upper;
		RK kind = m_dice.Pick(pool);
		for (int tries = 0; kind == m_lastKind && tries < 4; ++tries)
			kind = m_dice.Pick(pool);
		return m_lastKind = kind;
	}

	/// Pièces d'une aile entre `x0` et `x1`. `near` : ligne du hall, `far` : façade.
	void FillWing(int storey, float x0, float x1, float near, float far, std::vector<int> &front) {
		float x = x0;
		while (x1 - x > 0.5f) {
			const float left = x1 - x;
			float w = std::round(m_dice.Range(m_theme.roomMin, m_theme.roomMax));
			if (left - w < m_theme.roomMin) // le reste serait trop étroit
				w = left < m_theme.roomMax * 1.35f ? left : std::round(left * 0.5f);
			const float depth = std::abs(far - near), side = far > near ? 1.f : -1.f;
			const RK kind = PickKind(storey);
			if (depth >= 8.f && m_dice.Chance(m_theme.split)) {
				const float cut = near + side * std::round(depth * m_dice.Range(0.5f, 0.62f));
				front.push_back(AddRoom(kind, storey, {x, std::min(near, cut), x + w, std::max(near, cut)}));
				AddRoom(PickKind(storey), storey, {x, std::min(cut, far), x + w, std::max(cut, far)});
			} else {
				front.push_back(AddRoom(kind, storey, {x, std::min(near, far), x + w, std::max(near, far)}));
			}
			x += w;
		}
	}

	void Plan() {
		const Theme &t = m_theme;
		const float c0 = 0.f, c1 = t.hall, w = t.width;
		// Quai de chargement, à l'ouest du rez-de-chaussée.
		const float bay = 9.f, middle = std::round((c0 + c1) * 0.5f);
		m_bay = AddRoom(RK::Bay, 0, {-bay, middle - 5.f, 0.f, middle + 5.f});
		const bool lift = m_fate.Chance(t.lift), flood = m_fate.Chance(t.flood);
		m_stairs = {Rect{3.f, c1, 3.f + kStairLength, c1 + kStairDepth}, Rect{w - 4.f - kStairLength, c0 - kStairDepth, w - 4.f, c0}};
		for (int s = 0; s < m_storeys; ++s) {
			const int hall = AddRoom(t.hallKind, s, {0.f, c0, w, c1});
			m_halls.push_back(hall);
			std::vector<int> front;
			for (size_t k = 0; k < m_stairs.size(); ++k) {
				const Rect &st = m_stairs[k];
				const bool south = k == 0;
				const float near = south ? c1 : c0, far = south ? c1 + t.wing : c0 - t.wing;
				m_stairRooms.push_back(AddRoom(RK::Stairs, s, st));
				FillWing(s, 0.f, st.x0, near, far, front);
				if (s == 0 && south && lift) { // le monte-charge s'ouvre sur le hall ; un débarras occupe le fond
					const float edge = st.x1 + kShaftWidth;
					m_shaft = AddRoom(RK::Lift, 0, {st.x1, near, edge, near + kShaftDepth});
					(void)AddRoom(RK::Storage, 0, {st.x1, near + kShaftDepth, edge, far});
					FillWing(s, edge, w, near, far, front);
				} else {
					FillWing(s, st.x1, w, near, far, front);
				}
				// Réduit derrière la cage.
				AddRoom(s == 0 ? RK::Storage : PickKind(s), s,
						south ? Rect{st.x0, st.z1, st.x1, far} : Rect{st.x0, far, st.x1, st.z0});
			}
			m_front.push_back(std::move(front));
			if (t.atrium && s > 0) // vides du hall, coupés par des passerelles
				for (float x = 3.f; x + 5.f < w; x += 12.f)
					m_voids.push_back({s, {x, c0 + 2.5f, std::min(x + 9.f, w - 3.f), c1 - 2.5f}});
		}
		if (lift) { // sous le hall, à l'ouest : on n'y descend que par le monte-charge
			const float x = m_stairs[0].x1;
			m_pit = AddRoom(RK::Lift, -1, {x, c1, x + kShaftWidth, c1 + kShaftDepth});
			m_vault = AddRoom(RK::Storage, -1, {9.5f, c1 - 8.f, 18.f, c1});
			(void)AddRoom(RK::Archive, -1, {x + kShaftWidth, c1, 25.f, c1 + 7.f});
			(void)AddRoom(m_fate.Pick(std::vector<RK>{RK::Workshop, RK::Electrical, RK::Storage}), -1, {2.f, c1 - 8.f, 9.5f, c1});
		}
		if (flood) { // à l'est, sous l'escalier du fond : noyé jusqu'aux premières marches
			m_sunk = AddRoom(RK::Stairs, -1, m_stairs[1]);
			m_basin = AddRoom(RK::Pumps, -1, {w - 8.f, 0.f, w, 7.f});
			const int store = AddRoom(RK::Storage, -1, {w - 4.f, -7.f, w, 0.f}), rear = AddRoom(RK::Archive, -1, {w - 8.f, 7.f, w, 12.f});
			for (const int room : {m_sunk, m_basin, store, rear}) {
				m_level.rooms[size_t(room)].wear = Wear::Flooded;
				m_level.rooms[size_t(room)].steps = FloorKind::Water;
			}
		}
		if (t.map == MapId::University)
			PlanCampus();
		else if (t.map == MapId::Castle)
			PlanMoat();
		else if (t.map == MapId::Farm)
			PlanField(15.f);
		else if (t.map == MapId::HauntedHouse)
			PlanField(11.f);
	}

	int AddOutdoorRoom(RK kind, int storey, const Rect &r) {
		Room room;
		room.kind = kind;
		room.storey = storey;
		room.box = {{r.x0, Base(storey), r.z0}, {r.x1, Base(storey) + m_theme.height, r.z1}};
		const Finish f = FinishOf(kind, m_theme);
		room.floor = f.floor;
		room.wall = f.wall;
		room.ceiling = f.ceiling;
		room.outdoor = true;
		room.steps = FloorOf(room.floor);
		room.light = 0.1f;
		if (kind == RK::TallGrass) {
			room.floor = S::Grass;
			room.wear = Wear::None;
			room.steps = FloorKind::Carpet;
		} else if (kind == RK::Moat) {
			room.floor = S::Cobble;
			room.wear = Wear::None;
			room.steps = FloorKind::Hard;
		} else if (kind == RK::Road || kind == RK::Parking) {
			room.floor = S::Asphalt;
			room.steps = FloorKind::Hard;
		}
		m_level.rooms.push_back(room);
		return int(m_level.rooms.size()) - 1;
	}

	/// Extérieur simple au nord du bâtiment (ferme, maison hantée).
	void PlanField(float depth) {
		const float s = m_size == MapSize::Medium ? 1.15f : m_size == MapSize::Large ? 1.35f : 1.f;
		const float W = m_theme.width, D = m_theme.wing;
		m_grass = AddOutdoorRoom(RK::TallGrass, 0, {-4.f, -D - RoundHalf(depth * s), W + 4.f, -D});
	}

	/// Université : campus extérieur avec herbe haute, parking, route et deux bâtiments annexes.
	void PlanCampus() {
		const float s = m_size == MapSize::Medium ? 1.18f : m_size == MapSize::Large ? 1.4f : 1.f;
		const float W = m_theme.width, D = m_theme.wing;
		const float yard = RoundHalf(16.f * s), strip = RoundHalf(8.f * s), parkW = RoundHalf(18.f * s), annexW = RoundHalf(16.f * s);
		m_grass = AddOutdoorRoom(RK::TallGrass, 0, {-3.f, -D - yard, W + 3.f, -D});
		m_parking = AddOutdoorRoom(RK::Parking, 0, {W + 3.f, -D - yard, W + 3.f + parkW, -D});
		m_road = AddOutdoorRoom(RK::Road, 0, {-3.f, -D - yard - strip, W + 3.f + parkW, -D - yard});
		// Bâtiment est (amphithéâtre et dortoir) : quatre salles.
		const float ax0 = W + 3.f + parkW, ax1 = ax0 + annexW, az0 = -D - yard, az1 = -D;
		const float axm = RoundHalf((ax0 + ax1) * 0.5f), azm = RoundHalf((az0 + az1) * 0.5f);
		m_annexBuildings.push_back({
			AddRoom(RK::Lecture, 0, {ax0, az0, axm, azm}),
			AddRoom(RK::Lecture, 0, {axm, az0, ax1, azm}),
			AddRoom(RK::Dorm, 0, {ax0, azm, axm, az1}),
			AddRoom(RK::Dorm, 0, {axm, azm, ax1, az1}),
		});
		// Bâtiment ouest (bibliothèque et laboratoires) : quatre salles.
		const float bx1 = -3.f, bx0 = bx1 - annexW, bz0 = -D - yard, bz1 = -D;
		const float bxm = RoundHalf((bx0 + bx1) * 0.5f), bzm = RoundHalf((bz0 + bz1) * 0.5f);
		m_annexBuildings.push_back({
			AddRoom(RK::Library, 0, {bx0, bz0, bxm, bzm}),
			AddRoom(RK::Library, 0, {bxm, bz0, bx1, bzm}),
			AddRoom(RK::Lab, 0, {bx0, bzm, bxm, bz1}),
			AddRoom(RK::Office, 0, {bxm, bzm, bx1, bz1}),
		});
	}

	/// Château : douves asséchées au sud, accessibles depuis le rez-de-chaussée.
	void PlanMoat() {
		const float s = m_size == MapSize::Medium ? 1.2f : m_size == MapSize::Large ? 1.45f : 1.f;
		const float W = m_theme.width, D = m_theme.wing;
		m_moat = AddOutdoorRoom(RK::Moat, 0, {-4.f, m_theme.hall + D, W + 4.f, m_theme.hall + D + RoundHalf(14.f * s)});
	}

	/// Relie les annexes et les extérieurs au bâtiment principal.
	void ConnectExtras() {
		const auto outdoorIds = [&] {
			std::vector<int> ids;
			for (const int id : {m_grass, m_parking, m_road, m_moat})
				if (id >= 0)
					ids.push_back(id);
			return ids;
		}();
		for (size_t i = 0; i < outdoorIds.size(); ++i)
			for (size_t j = i + 1; j < outdoorIds.size(); ++j)
				if (Shared(outdoorIds[i], outdoorIds[j]))
					(void)Pierce(outdoorIds[i], outdoorIds[j], Gap::Arch, 2.4f);
		for (const int out : outdoorIds) {
			for (int i = 0; i < int(m_level.rooms.size()); ++i) {
				const Room &r = m_level.rooms[size_t(i)];
				if (i == out || r.outdoor || r.storey != 0)
					continue;
				const float width = r.kind == RK::Stairs || r.kind == RK::Bay ? 1.8f : 3.f;
				if (Shared(i, out) && Pierce(i, out, Gap::Arch, width))
					break;
			}
		}
		for (std::vector<int> &chain : m_annexBuildings) {
			for (size_t i = 0; i < chain.size(); ++i)
				for (size_t j = i + 1; j < chain.size(); ++j)
					if (Shared(chain[i], chain[j]))
						(void)Pierce(chain[i], chain[j], Gap::Door, kDoorWidth);
			for (const int room : chain)
				for (const int out : outdoorIds)
					if (Shared(room, out) && Pierce(room, out, Gap::Door, kDoorWidth))
						break;
		}
	}

	/// Bord commun de deux pièces d'un même étage : (suit X, ligne, début, fin).
	[[nodiscard]] std::optional<Opening> Shared(int a, int b) const {
		if (m_level.rooms[size_t(a)].storey != m_level.rooms[size_t(b)].storey)
			return std::nullopt;
		const Rect p = Floor(a), q = Floor(b);
		Opening o;
		o.a = a;
		o.b = b;
		if (std::abs(p.z1 - q.z0) < 0.01f || std::abs(p.z0 - q.z1) < 0.01f) {
			o.alongX = true;
			o.line = std::abs(p.z1 - q.z0) < 0.01f ? p.z1 : p.z0;
			o.from = std::max(p.x0, q.x0);
			o.to = std::min(p.x1, q.x1);
		} else if (std::abs(p.x1 - q.x0) < 0.01f || std::abs(p.x0 - q.x1) < 0.01f) {
			o.alongX = false;
			o.line = std::abs(p.x1 - q.x0) < 0.01f ? p.x1 : p.x0;
			o.from = std::max(p.z0, q.z0);
			o.to = std::min(p.z1, q.z1);
		} else {
			return std::nullopt;
		}
		return o.to - o.from > 1.9f ? std::optional(o) : std::nullopt;
	}

	/// Perce une ouverture entre deux pièces voisines ; faux si le mur commun n'a pas la place.
	bool Pierce(int a, int b, Gap kind, float width = kDoorWidth, std::optional<float> at = std::nullopt) {
		std::optional<Opening> o = Shared(a, b);
		if (!o)
			return false;
		const float lo = o->from + 0.45f + width * 0.5f, hi = o->to - 0.45f - width * 0.5f;
		if (lo > hi)
			return false;
		const float line = o->line;
		const bool alongX = o->alongX;
		for (int tries = 0; tries < 8; ++tries) {
			float mid = at ? *at : m_dice.Range(lo, hi);
			mid = std::clamp(std::floor(mid * 2.f) * 0.5f + 0.25f, lo, hi); // au centre d'une cellule de navigation
			if (std::abs(mid * 2.f - 0.5f - std::round(mid * 2.f - 0.5f)) > 0.02f)
				mid = std::floor(mid * 2.f) * 0.5f + 0.25f;
			const float from = mid - width * 0.5f, to = mid + width * 0.5f;
			if (from < o->from + 0.2f || to > o->to - 0.2f)
				continue;
			const bool clash = std::any_of(m_openings.begin(), m_openings.end(), [&](const Opening &e) {
				return e.alongX == alongX && std::abs(e.line - line) < 0.01f && m_level.rooms[size_t(e.a)].storey == m_level.rooms[size_t(a)].storey &&
					   e.from < to + 0.4f && from < e.to + 0.4f;
			});
			if (clash)
				continue;
			o->from = from;
			o->to = to;
			o->kind = kind;
			m_openings.push_back(*o);
			return true;
		}
		return false;
	}

	[[nodiscard]] int Doors(int room) const {
		return int(std::count_if(m_openings.begin(), m_openings.end(), [&](const Opening &o) { return o.a == room || o.b == room; }));
	}

	void Connect() {
		const Theme &t = m_theme;
		(void)Pierce(m_bay, m_halls[0], Gap::Arch, std::min(3.1f, t.hall - 1.2f));
		if (m_shaft >= 0) {
			const float middle = m_stairs[0].x1 + kShaftWidth * 0.5f;
			(void)Pierce(m_shaft, m_halls[0], Gap::Arch, kLiftGate, middle);
			(void)Pierce(m_pit, m_vault, Gap::Arch, kLiftGate, middle);
		}
		if (m_sunk >= 0)
			(void)Pierce(m_sunk, m_basin, Gap::Door, kDoorWidth, m_stairs[1].x1 - 0.75f);
		for (int s = 0; s < m_storeys; ++s) {
			const int hall = m_halls[size_t(s)];
			// Cages d'escalier : la porte donne sur le palier d'où part (ou arrive) la volée.
			for (size_t k = 0; k < m_stairs.size(); ++k) {
				const Rect &st = m_stairs[k];
				const float x = s % 2 == 0 ? st.x0 + 0.75f : st.x1 - 0.75f;
				(void)Pierce(m_stairRooms[size_t(s) * m_stairs.size() + k], hall, Gap::Door, kDoorWidth, x);
			}
			for (const int room : m_front[size_t(s)]) {
				const Rect r = Floor(room);
				const bool open = r.Width() >= 6.f && m_dice.Chance(t.open);
				(void)Pierce(room, hall, open ? Gap::Arch : Gap::Door, open ? 3.1f : kDoorWidth);
				if (r.Width() >= 10.f)
					(void)Pierce(room, hall, Gap::Door);
			}
		}
		// Voisines : des boucles pour semer un poursuivant.
		const int n = int(m_level.rooms.size());
		for (int a = 0; a < n; ++a)
			for (int b = a + 1; b < n; ++b) {
				if (IsPassage(a) || IsPassage(b) || m_level.rooms[size_t(a)].outdoor || m_level.rooms[size_t(b)].outdoor || !Shared(a, b))
					continue;
				const bool behind = Shared(a, b)->alongX; // arrière-pièce : toujours une porte
				if (behind || m_dice.Chance(t.links))
					(void)Pierce(a, b, Gap::Door);
			}
		ConnectExtras();
		// Toute pièce doit rejoindre le hall.
		for (bool changed = true; changed;) {
			changed = false;
			const std::vector<bool> reached = Reached();
			const auto shaft = [&](int room) { return m_level.rooms[size_t(room)].kind == RK::Stairs || m_level.rooms[size_t(room)].kind == RK::Lift; };
			for (int a = 0; a < n && !changed; ++a)
				for (int b = 0; b < n && !changed; ++b)
					if (reached[size_t(a)] && !reached[size_t(b)] && !shaft(a) && !shaft(b))
						changed = Pierce(a, b, Gap::Door);
		}
	}

	[[nodiscard]] bool IsPassage(int room) const {
		const RK k = m_level.rooms[size_t(room)].kind;
		return k == RK::Stairs || k == RK::Bay || k == RK::Lift || std::find(m_halls.begin(), m_halls.end(), room) != m_halls.end();
	}

	/// Pièces reliées au quai par des ouvertures (les escaliers relient les étages) ; `skip` : ouverture ignorée.
	[[nodiscard]] std::vector<bool> Reached(int skip = -1, bool rubble = true) const {
		std::vector<bool> seen(m_level.rooms.size(), false);
		for (const int hall : m_halls)
			seen[size_t(hall)] = true;
		for (const int below : {m_pit, m_sunk})
			if (below >= 0)
				seen[size_t(below)] = true;
		for (bool changed = true; changed;) {
			changed = false;
			for (size_t i = 0; i < m_openings.size(); ++i) {
				const Opening &o = m_openings[i];
				if (int(i) == skip || (!rubble && (o.kind == Gap::Rubble || o.locked)))
					continue;
				if (seen[size_t(o.a)] != seen[size_t(o.b)])
					seen[size_t(o.a)] = seen[size_t(o.b)] = changed = true;
			}
		}
		return seen;
	}

	/// Bouche des passages par des gravats : quelques raccourcis, et une pièce au trésor par étage.
	void Block() {
		for (int s = 0; s < m_storeys; ++s) {
			std::vector<size_t> dead, loops;
			for (size_t i = 0; i < m_openings.size(); ++i) {
				const Opening &o = m_openings[i];
				if (o.kind != Gap::Door || m_level.rooms[size_t(o.a)].storey != s || m_level.rooms[size_t(o.a)].kind == RK::Stairs ||
					m_level.rooms[size_t(o.a)].outdoor || m_level.rooms[size_t(o.b)].outdoor)
					continue;
				const std::vector<bool> open = Reached(int(i), false);
				const auto lost = std::count(open.begin(), open.end(), false) - std::count(m_cut.begin(), m_cut.end(), true);
				if (lost == 0)
					loops.push_back(i);
				else if (lost == 1 && (Doors(o.a) == 1 || Doors(o.b) == 1))
					dead.push_back(i);
			}
			if (!dead.empty()) {
				Opening &o = m_openings[m_dice.Pick(dead)];
				o.kind = Gap::Rubble;
				const int room = Doors(o.a) == 1 ? o.a : o.b;
				m_level.rooms[size_t(room)].treasure = true;
				m_cut.push_back(true);
			}
			if (loops.size() > 3)
				m_openings[m_dice.Pick(loops)].kind = Gap::Rubble;
		}
	}

	/// Choisit une pièce que fermera une porte de sécurité : un seul accès, les autres sont murés.
	void Lock() {
		if (!m_fate.Chance(m_theme.lock) && !m_level.rooms.empty() && (m_shaft >= 0 || m_sunk >= 0)) // jamais un lieu sans rien à réparer
			return;
		std::vector<std::pair<float, int>> order;
		for (int i = 0; i < int(m_level.rooms.size()); ++i)
			if (const Room &r = m_level.rooms[size_t(i)]; !IsPassage(i) && !r.treasure && !r.outdoor && r.storey >= 0 && r.Area() >= 14.f)
				order.push_back({m_fate.Range(0.f, 6.f) - 3.f * float(r.storey) + 0.05f * r.Area() + 2.f * float(Doors(i)), i});
		std::ranges::sort(order);
		for (const auto &[score, room] : order) {
			const std::vector<Opening> before = m_openings;
			const auto touches = [&](const Opening &o) { return o.a == room || o.b == room; };
			const auto from = [&](const Opening &o) { return IsPassage(o.a == room ? o.b : o.a); };
			auto kept = std::ranges::find_if(m_openings, [&](const Opening &o) { return touches(o) && o.kind == Gap::Door && from(o); });
			if (kept == m_openings.end())
				kept = std::ranges::find_if(m_openings, [&](const Opening &o) { return touches(o) && o.kind == Gap::Door; });
			if (kept == m_openings.end())
				continue;
			kept->locked = true;
			std::erase_if(m_openings, [&](const Opening &o) { return touches(o) && !o.locked; });
			// Aucune autre pièce ne doit y perdre son accès, même derrière des gravats.
			const std::vector<bool> open = Reached(-1, false), dug = Reached();
			if (std::count(open.begin(), open.end(), false) == std::ptrdiff_t(m_cut.size()) + 1 && std::ranges::all_of(dug, std::identity{})) {
				m_safe = room;
				return;
			}
			m_openings = before;
		}
	}

	LevelBox &AddBox(const math::FVector3 &min, const math::FVector3 &max, S surface, int room) {
		LevelBox b;
		b.center = (min + max) * 0.5f;
		b.half = (max - min) * 0.5f;
		b.surface = surface;
		b.room = int16_t(room);
		m_level.statics.push_back(std::move(b));
		return m_level.statics.back();
	}

	[[nodiscard]] std::vector<Rect> HolesAt(int storey) const { // percés dans le plancher de cet étage
		std::vector<Rect> holes;
		for (const auto &[s, r] : m_voids)
			if (s == storey)
				holes.push_back(r);
		if (storey > 0)
			for (const Rect &st : m_stairs)
				holes.push_back(Lane(st, storey - 1));
		if (storey == 0 && m_shaft >= 0)
			holes.push_back(Floor(m_shaft));
		if (storey == 0 && m_sunk >= 0)
			holes.push_back(Lane(m_stairs[1], -1));
		return holes;
	}

	/// Couloir de la volée qui part de `storey` (deux volées tête-bêche).
	[[nodiscard]] static Rect Lane(const Rect &st, int storey) {
		const float mid = (st.z0 + st.z1) * 0.5f;
		return storey % 2 == 0 ? Rect{st.x0 + kLanding, st.z0, st.x1 - kLanding, mid} : Rect{st.x0 + kLanding, mid, st.x1 - kLanding, st.z1};
	}

	/// Murs, planchers et plafonds.
	void Shell() {
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room room = m_level.rooms[size_t(i)];
			const Rect r = Floor(i);
			const float y0 = room.box.min.y, y1 = y0 + m_pitch;
			if (room.outdoor) {
				(void)AddBox({r.x0, y0 - 0.2f, r.z0}, {r.x1, y0, r.z1}, room.floor, i);
				continue;
			}
			const std::vector<Rect> below = HolesAt(room.storey), above = HolesAt(room.storey + 1);
			for (const Rect &p : Cut(r, below))
				(void)AddBox({p.x0, y0 - 0.2f, p.z0}, {p.x1, y0, p.z1}, room.floor, i);
			if (room.kind != RK::Stairs || room.storey == m_storeys - 1)
				for (const Rect &p : Cut(r, above))
					(void)AddBox({p.x0, room.box.max.y, p.z0}, {p.x1, room.box.max.y + 0.1f, p.z1}, room.ceiling, i);
			Wall(i, true, r.z0, r.z0 + kWall, r.x0, r.x1, y0, y1);
			Wall(i, true, r.z1 - kWall, r.z1, r.x0, r.x1, y0, y1);
			Wall(i, false, r.x0, r.x0 + kWall, r.z0, r.z1, y0, y1);
			Wall(i, false, r.x1 - kWall, r.x1, r.z0, r.z1, y0, y1);
		}
		// Frontières des extérieurs : un muret ou une clôture là où aucune pièce ne borde.
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &room = m_level.rooms[size_t(i)];
			if (!room.outdoor)
				continue;
			const Rect r = Floor(i);
			const float y0 = room.box.min.y, t = 0.14f, h = 2.25f;
			const auto touches = [&](const Rect &side) {
				for (int j = 0; j < int(m_level.rooms.size()); ++j)
					if (j != i && m_level.rooms[size_t(j)].storey == room.storey && Floor(j).Overlaps(side))
						return true;
				return false;
			};
			const Rect north{r.x0, r.z0 - t, r.x1, r.z0}, south{r.x0, r.z1, r.x1, r.z1 + t};
			const Rect west{r.x0 - t, r.z0, r.x0, r.z1}, east{r.x1, r.z0, r.x1 + t, r.z1};
			if (!touches(north))
				(void)AddBox({north.x0, y0, north.z0}, {north.x1, y0 + h, north.z1}, S::Brick, i);
			if (!touches(south))
				(void)AddBox({south.x0, y0, south.z0}, {south.x1, y0 + h, south.z1}, S::Brick, i);
			if (!touches(west))
				(void)AddBox({west.x0, y0, west.z0}, {west.x1, y0 + h, west.z1}, S::Brick, i);
			if (!touches(east))
				(void)AddBox({east.x0, y0, east.z0}, {east.x1, y0 + h, east.z1}, S::Brick, i);
		}
		// Garde-corps des vides, et chant de la dalle qu'on voit d'en bas.
		for (const auto &[s, v] : m_voids) {
			const int hall = m_halls[size_t(s)];
			const float y = Base(s), t = 0.05f;
			for (const Rect &side : {Rect{v.x0 - t, v.z0 - t, v.x1 + t, v.z0}, Rect{v.x0 - t, v.z1, v.x1 + t, v.z1 + t}, Rect{v.x0 - t, v.z0, v.x0, v.z1}, Rect{v.x1, v.z0, v.x1 + t, v.z1}}) {
				(void)AddBox({side.x0, y - kSlab, side.z0}, {side.x1, y + 0.95f, side.z1}, m_theme.map == MapId::Mall ? S::Plaster : S::Hazard, hall);
				(void)AddBox({side.x0 - 0.03f, y + 0.95f, side.z0 - 0.03f}, {side.x1 + 0.03f, y + 1.02f, side.z1 + 0.03f}, S::Steel, hall);
			}
		}
		for (Opening &o : m_openings) {
			const float y = Base(m_level.rooms[size_t(o.a)].storey);
			const math::FVector3 center = o.alongX ? math::FVector3{o.Middle(), y, o.line} : math::FVector3{o.line, y, o.Middle()};
			const uint16_t id = uint16_t(m_level.doors.size() + m_level.rubble.size() + 1);
			if (o.kind == Gap::Door) {
				Door d;
				d.id = id;
				d.center = center;
				d.width = o.to - o.from;
				d.alongX = o.alongX;
				// S'ouvre dans la pièce (ou la cage), jamais dans le hall ; gond du côté du mur le plus proche.
				const auto hall = [&](int r) { return std::find(m_halls.begin(), m_halls.end(), r) != m_halls.end(); };
				const Rect f = Floor(hall(o.b) ? o.a : o.b);
				d.swing = (o.alongX ? (f.z0 + f.z1) * 0.5f > o.line : (f.x0 + f.x1) * 0.5f > o.line) ? 1 : -1;
				d.hinge = o.Middle() > (o.alongX ? f.x0 + f.x1 : f.z0 + f.z1) * 0.5f ? 1 : -1;
				const RK ka = m_level.rooms[size_t(o.a)].kind, kb = m_level.rooms[size_t(o.b)].kind;
				const bool metal = ka == RK::Stairs || kb == RK::Stairs || m_theme.hallFinish.wall == S::MetalPanel || ka == RK::Storage || kb == RK::Storage;
				d.surface = metal || o.locked ? S::Steel : S::Wood;
				d.lock = o.locked; // numéro définitif posé par `Equip`
				m_level.doors.push_back(d);
			} else if (o.kind == Gap::Rubble) {
				m_level.rubble.push_back({id, center, o.to - o.from, kDoorHeight, o.alongX});
			}
		}
	}

	/// Une face de cloison, percée des ouvertures de la pièce. `lo`..`hi` : son épaisseur.
	void Wall(int room, bool alongX, float lo, float hi, float from, float to, float y0, float y1) {
		const S surface = m_level.rooms[size_t(room)].wall;
		const auto add = [&](float a, float b, float bottom, float top) {
			if (b - a < 0.005f || top - bottom < 0.005f)
				return;
			if (alongX)
				(void)AddBox({a, bottom, lo}, {b, top, hi}, surface, room);
			else
				(void)AddBox({lo, bottom, a}, {hi, top, b}, surface, room);
		};
		std::vector<Opening> here;
		for (const Opening &o : m_openings)
			if ((o.a == room || o.b == room) && o.alongX == alongX && o.line > lo - 0.02f && o.line < hi + 0.02f)
				here.push_back(o);
		std::sort(here.begin(), here.end(), [](const Opening &a, const Opening &b) { return a.from < b.from; });
		float at = from;
		for (const Opening &o : here) {
			add(at, o.from, y0, y1);
			add(o.from, o.to, y0 + o.Height(m_theme.height), y1); // linteau
			at = o.to;
		}
		add(at, to, y0, y1);
	}

	void Stairs() {
		const float rise = m_pitch / float(kStairSteps);
		for (int s = m_sunk >= 0 ? -1 : 0; s + 1 < m_storeys; ++s)
			for (size_t k = s < 0 ? size_t(1) : size_t(0); k < m_stairs.size(); ++k) {
				const Rect lane = Lane(m_stairs[k], s);
				const int room = s < 0 ? m_sunk : m_stairRooms[size_t(std::max(s, 0)) * m_stairs.size() + k];
				const float run = lane.Width() / float(kStairSteps), y = Base(s);
				const bool up = s % 2 == 0;
				m_flights.push_back({lane, s, up});
				for (int i = 0; i < kStairSteps; ++i) {
					const float x = up ? lane.x0 + run * float(i) : lane.x1 - run * float(i + 1);
					const float top = y + rise * float(i + 1);
					(void)AddBox({x, std::max(y, top - rise - 0.14f), lane.z0 + kWall}, {x + run, top, lane.z1 - kWall}, S::Concrete, room);
				}
				const float mid = (m_stairs[k].z0 + m_stairs[k].z1) * 0.5f; // mur d'échiffre entre les volées
				(void)AddBox({lane.x0, y, mid - 0.06f}, {lane.x1, y + m_pitch, mid + 0.06f}, S::Concrete, room);
			}
	}

	// ── Installations en panne ─────────────────────────────────────────────

	/// Crée les installations du lieu et ce qu'elles commandent, puis leur trouve une place.
	void Equip() {
		uint16_t next = uint16_t(m_level.doors.size() + m_level.rubble.size() + 1);
		const auto add = [&](SystemKind kind, SystemEffect effect, ItemKind first, ItemKind second) {
			RepairSystem s;
			s.id = next++;
			s.kind = kind;
			s.effect = effect;
			s.tools = {first, second};
			m_level.systems.push_back(s);
			return int(m_level.systems.size()) - 1;
		};
		using I = ItemKind;
		int power = -1;
		if (m_shaft >= 0) {
			power = add(SystemKind::Electrical, SystemEffect::OpenElevator, I::Screwdriver, I::Fuse);
			const Rect f = Floor(m_shaft);
			Elevator e;
			e.id = m_level.systems.back().id;
			e.center = {(f.x0 + f.x1) * 0.5f, 0.f, (f.z0 + f.z1) * 0.5f};
			e.half = {f.Width() * 0.5f - kWall, 0.f, f.Depth() * 0.5f - kWall};
			e.drop = m_pitch;
			e.gate = {(f.x0 + f.x1) * 0.5f, 0.f, f.z0};
			for (const Opening &o : m_openings)
				if (o.a == m_shaft || o.b == m_shaft) {
					e.gate.x = o.Middle();
					e.gateHeight = o.Height(m_theme.height);
				}
			e.gateWidth = kLiftGate;
			e.system = power;
			m_level.elevator = e;
			for (int i = m_pit; i < m_vault + 3; ++i)
				m_level.rooms[size_t(i)].annex = e.id;
		}
		if (m_sunk >= 0) {
			if (power < 0 && m_fate.Chance(0.6f))
				power = add(SystemKind::Electrical, SystemEffect::RestorePower, I::Screwdriver, I::Fuse);
			const bool clogged = m_theme.map != MapId::WaterWorks && m_theme.map != MapId::PowerPlant && m_fate.Chance(0.5f);
			const int pump = add(SystemKind::Hydraulic, SystemEffect::DrainWater, clogged ? I::Plunger : I::ValveKey, I::Wrench);
			m_level.systems.back().needs = power;
			const Rect lane = Lane(m_stairs[1], -1);
			Flood w;
			w.id = m_level.systems.back().id;
			w.surface = kWaterLine;
			w.floor = -m_pitch;
			w.system = pump;
			// La volée descend vers +x : on perd pied là où la marche passe sous `kWade`.
			const float x = lane.x0 + (Flood::kWade - kWaterLine) / m_pitch * lane.Width();
			w.stopHalf = {0.06f, m_pitch * 0.5f + 0.9f, lane.Depth() * 0.5f};
			w.stop = {x, w.floor + w.stopHalf.y, (lane.z0 + lane.z1) * 0.5f};
			m_level.flood = w;
			for (int i = m_sunk; i < m_basin + 3; ++i)
				m_level.rooms[size_t(i)].annex = w.id;
		}
		if (m_safe >= 0) {
			(void)add(SystemKind::Electronic, SystemEffect::UnlockDoor, I::Multimeter, I::Wire);
			RepairSystem &s = m_level.systems.back();
			m_level.rooms[size_t(m_safe)].annex = s.id;
			for (Door &d : m_level.doors)
				if (d.lock != 0) {
					d.lock = s.id;
					s.door = d.id;
				}
		}
		for (size_t i = 0; i < m_level.systems.size(); ++i)
			Mount(int(i));
	}

	/// Adosse une installation dans une pièce qu'on atteint sans rien réparer ni dégager.
	void Mount(int index) {
		RepairSystem &s = m_level.systems[size_t(index)];
		static const std::array<std::vector<RK>, size_t(SystemKind::Count)> kHomes = {{
			{RK::Pumps, RK::Bathroom, RK::Kitchen, RK::Chemical, RK::Storage, RK::Cafe, RK::Workshop, RK::Grocery},
			{RK::Electrical, RK::Control, RK::Workshop, RK::Storage, RK::Pumps, RK::Server, RK::Kitchen},
			{RK::Server, RK::Control, RK::Office, RK::OpenSpace, RK::Lab, RK::Reception, RK::Archive, RK::Shop, RK::Living},
		}};
		const std::vector<RK> &homes = kHomes[size_t(s.kind)];
		const std::vector<bool> open = Reached(-1, false);
		std::vector<std::pair<float, int>> order;
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &r = m_level.rooms[size_t(i)];
			if (IsPassage(i) || r.outdoor || r.annex != 0 || r.treasure || !open[size_t(i)] || r.Area() < 9.f)
				continue;
			const auto rank = std::ranges::find(homes, r.kind) - homes.begin();
			const bool shared = std::ranges::any_of(m_level.systems, [&](const RepairSystem &o) { return o.room == i; });
			order.push_back({float(rank) + m_fate.Range(0.f, 3.5f) + (shared ? 40.f : 0.f), i});
		}
		std::ranges::sort(order);
		const PK kind = SystemDef(s.kind).prop;
		const math::FVector3 size = PropDef(kind).size;
		for (const auto &[score, room] : order) {
			KeepPassages(room);
			m_taken = m_reserved[room];
			const Rect f = Floor(room);
			for (int tries = 0; tries < 60; ++tries) {
				const int side = m_fate.Int(0, 3);
				const bool alongX = side < 2;
				const float in = size.z * 0.5f + kWall + 0.03f, reach = size.x * 0.5f + 0.3f;
				const float along = alongX ? m_fate.Range(f.x0 + reach, f.x1 - reach) : m_fate.Range(f.z0 + reach, f.z1 - reach);
				const float x = alongX ? along : side == 2 ? f.x0 + in : f.x1 - in, z = alongX ? (side == 0 ? f.z0 + in : f.z1 - in) : along;
				if (!Place(room, kind, x, z, side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3, 0.02f))
					continue;
				PropSpawn &p = m_level.props.back();
				p.running = false;
				p.system = index;
				s.room = room;
				// La place de celui qui répare reste libre.
				const math::FVector3 front = p.Point({0.f, 0.f, size.z * 0.5f + 0.55f});
				m_taken.push_back({front.x - 0.55f, front.z - 0.55f, front.x + 0.55f, front.z + 0.55f});
				m_reserved[room] = m_taken;
				return;
			}
		}
	}

	/// Devant chaque passage, une bande libre ; dans une pièce profonde, elle va jusqu'au milieu.
	void KeepPassages(int room) {
		m_keep.clear();
		for (const Opening &o : m_openings) {
			if (o.a != room && o.b != room)
				continue;
			const bool lift = m_level.rooms[size_t(o.a)].kind == RK::Lift || m_level.rooms[size_t(o.b)].kind == RK::Lift;
			const float reach = 1.5f, side = lift ? 0.75f : 0.25f;
			m_keep.push_back(o.alongX ? Rect{o.from - side, o.line - reach, o.to + side, o.line + reach} : Rect{o.line - reach, o.from - side, o.line + reach, o.to + side});
		}
		for (const auto &[s, v] : m_voids)
			if (s == m_level.rooms[size_t(room)].storey)
				m_keep.push_back(v.Grown(0.1f));
	}

	// ── Mobilier ───────────────────────────────────────────────────────────

	/// Pose un meuble s'il tient, sans toucher les autres (marge `gap`) ni gêner une porte.
	bool Place(int room, PK kind, float x, float z, int quarter, float gap, float lean = 0.f, float lift = 0.f) {
		PropSpawn p;
		p.kind = kind;
		p.quarter = uint8_t(quarter & 3);
		p.position = {x, m_level.rooms[size_t(room)].box.min.y + lift, z};
		p.lean = lean;
		p.room = room;
		p.running = PropDef(kind).noiseDb > 0.f && m_dice.Chance(0.3f);
		const math::FVector3 h = p.Half();
		const Rect r{x - h.x, z - h.z, x + h.x, z + h.z}, f = Floor(room);
		if (r.x0 < f.x0 + kWall || r.z0 < f.z0 + kWall || r.x1 > f.x1 - kWall || r.z1 > f.z1 - kWall)
			return false;
		// Des gravats au pied d'une porte l'empêcheraient de s'ouvrir.
		if (kind == PK::Debris && std::ranges::any_of(m_level.doors, [&](const Door &d) { return SweepsOver(d, {p.position - math::FVector3{h.x, 0.f, h.z}, p.position + math::FVector3{h.x, 2.f * h.y, h.z}}); }))
			return false;
		if (PropDef(kind).solid) {
			for (const Rect &k : m_keep)
				if (k.Overlaps(r))
					return false;
			for (const Rect &t : m_taken)
				if (t.Overlaps(r.Grown(gap)))
					return false;
			m_taken.push_back(r);
		}
		m_level.props.push_back(p);
		return true;
	}

	/// Garnit les murs, meuble après meuble, dos au mur ; `fill` : part des emplacements occupés.
	void Walls(int room, const std::vector<PK> &kinds, float fill, float step = 0.15f) {
		const Rect f = Floor(room);
		for (int side = 0; side < 4; ++side) {
			const bool alongX = side < 2;
			const float from = alongX ? f.x0 : f.z0, to = alongX ? f.x1 : f.z1;
			// Quarts de tour : l'avant (+z) regarde l'intérieur de la pièce.
			const int quarter = side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3;
			for (float at = from + 0.3f; at < to - 0.3f;) {
				const PK kind = m_dice.Pick(kinds);
				const math::FVector3 size = PropDef(kind).size;
				const float w = size.x, d = size.z * 0.5f + kWall + 0.03f;
				if (at + w > to - 0.2f)
					break;
				const float c = at + w * 0.5f;
				if (m_dice.Chance(fill) && (alongX ? Place(room, kind, c, side == 0 ? f.z0 + d : f.z1 - d, quarter, 0.02f)
												   : Place(room, kind, side == 2 ? f.x0 + d : f.x1 - d, c, quarter, 0.02f)))
					at += w + step;
				else
					at += 0.6f;
			}
		}
	}

	/// Rangées régulières au centre, séparées par des allées.
	void Rows(int room, PK kind, float aisleX, float aisleZ, float fill, std::optional<PK> companion = std::nullopt) {
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(kind).size;
		const float margin = 1.5f, stepX = size.x + aisleX, stepZ = size.z + aisleZ;
		const float w = f.Width() - 2.f * margin, d = f.Depth() - 2.f * margin;
		const int nx = int((w + aisleX) / stepX), nz = int((d + aisleZ) / stepZ);
		if (nx < 1 || nz < 1)
			return;
		const float x0 = (f.x0 + f.x1) * 0.5f - float(nx - 1) * stepX * 0.5f, z0 = (f.z0 + f.z1) * 0.5f - float(nz - 1) * stepZ * 0.5f;
		for (int iz = 0; iz < nz; ++iz)
			for (int ix = 0; ix < nx; ++ix) {
				if (!m_dice.Chance(fill))
					continue;
				const float x = x0 + float(ix) * stepX, z = z0 + float(iz) * stepZ;
				if (Place(room, kind, x, z, 0, 0.3f) && companion && m_dice.Chance(0.75f)) {
					const float back = size.z * 0.5f + PropDef(*companion).size.z * 0.5f + 0.06f;
					(void)Place(room, *companion, x + m_dice.Range(-0.2f, 0.2f), z - back, 0, 0.f, m_dice.Range(-0.5f, 0.5f));
				}
			}
	}

	void Center(int room, PK kind, int quarter = 0) {
		const Rect f = Floor(room);
		(void)Place(room, kind, (f.x0 + f.x1) * 0.5f, (f.z0 + f.z1) * 0.5f, quarter, 0.8f);
	}

	void Scatter(int room, const std::vector<PK> &kinds, int count, float gap = 0.7f) {
		const Rect f = Floor(room);
		for (int i = 0; i < count; ++i) {
			const PK kind = m_dice.Pick(kinds);
			for (int tries = 0; tries < 6; ++tries)
				if (Place(room, kind, m_dice.Range(f.x0 + 0.6f, f.x1 - 0.6f), m_dice.Range(f.z0 + 0.6f, f.z1 - 0.6f), m_dice.Int(0, 3), gap, m_dice.Range(-0.15f, 0.15f)))
					break;
		}
	}

	/// Ajoute un meuble des nouveaux systèmes contre un mur, sans consommer le hasard de la génération.
	bool Accent(int room, PK kind) {
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(kind).size;
		const float w = size.x, off = size.z * 0.5f + kWall + 0.05f;
		for (int side = 0; side < 4; ++side) {
			const bool alongX = side < 2;
			const float from = alongX ? f.x0 : f.z0, to = alongX ? f.x1 : f.z1;
			if (to - from < w + 0.8f)
				continue;
			const int quarter = side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3;
			const float spots[] = {from + w * 0.5f + 0.35f, to - w * 0.5f - 0.35f, (from + to) * 0.5f};
			for (const float s : spots) {
				const float x = alongX ? s : (side == 2 ? f.x0 + off : f.x1 - off);
				const float z = alongX ? (side == 0 ? f.z0 + off : f.z1 - off) : s;
				if (Place(room, kind, x, z, quarter, 0.28f))
					return true;
			}
		}
		return false;
	}

	/// Cherche finement le long des quatre murs une place pour un grand meuble (âtre, piano).
	bool AccentAlongWall(int room, PK kind) {
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(kind).size;
		const float w = size.x, off = size.z * 0.5f + kWall + 0.05f;
		for (int side = 0; side < 4; ++side) {
			const bool alongX = side < 2;
			const float from = alongX ? f.x0 : f.z0, to = alongX ? f.x1 : f.z1;
			if (to - from < w + 0.4f)
				continue;
			const int quarter = side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3;
			for (float s = from + w * 0.5f + 0.18f; s <= to - w * 0.5f - 0.18f; s += 0.18f) {
				const float x = alongX ? s : (side == 2 ? f.x0 + off : f.x1 - off);
				const float z = alongX ? (side == 0 ? f.z0 + off : f.z1 - off) : s;
				if (Place(room, kind, x, z, quarter, 0.06f))
					return true;
			}
		}
		return false;
	}

	/// Les nouveaux meubles sont ajoutés après le mobilier historique, aux mêmes dimensions fixes.
	void Accents(int room) {
		const Room &r = m_level.rooms[size_t(room)];
		switch (r.kind) {
		case RK::Meeting:
			(void)Accent(room, PK::TVStand);
			(void)Accent(room, PK::Nightstand);
			break;
		case RK::Living:
			(void)Accent(room, PK::TVStand);
			(void)Accent(room, PK::Nightstand);
			(void)Accent(room, PK::Wheelchair);
			break;
		case RK::Bedroom:
			(void)Accent(room, PK::Nightstand);
			break;
		case RK::Office:
		case RK::OpenSpace:
			(void)Accent(room, PK::ToolCabinet);
			(void)Accent(room, PK::Nightstand);
			(void)Accent(room, PK::Wheelchair);
			break;
		case RK::Control:
			(void)Accent(room, PK::TVStand);
			(void)Accent(room, PK::ToolCabinet);
			break;
		case RK::Workshop:
		case RK::Storage:
		case RK::Lab:
			(void)Accent(room, PK::ToolCabinet);
			break;
		case RK::Corridor:
		case RK::Atrium:
			if (r.storey == 0)
				(void)Accent(room, PK::Wheelchair);
			break;
		default: break;
		}
	}

	/// Table entourée de sièges.
	void Dinette(int room, PK table, PK seat, float x, float z) {
		if (!Place(room, table, x, z, 0, 0.7f))
			return;
		const math::FVector3 size = PropDef(table).size;
		const int perSide = std::max(1, int(size.x / 0.85f));
		for (int i = 0; i < perSide; ++i) {
			const float sx = x - size.x * 0.5f + size.x * (float(i) + 0.5f) / float(perSide), off = size.z * 0.5f + PropDef(seat).size.z * 0.5f + 0.05f;
			if (m_dice.Chance(0.8f))
				(void)Place(room, seat, sx, z - off, 0, 0.f, m_dice.Range(-0.35f, 0.35f));
			if (m_dice.Chance(0.8f))
				(void)Place(room, seat, sx, z + off, 2, 0.f, m_dice.Range(-0.35f, 0.35f));
		}
	}

	void NonSolidDecor(int room, PK kind, const math::FVector3 &position, uint8_t quarter = 0) {
		PropSpawn p;
		p.kind = kind;
		p.position = position;
		p.quarter = quarter;
		p.room = room;
		m_level.props.push_back(p);
	}

	const math::FVector3 *FloorOf3() const = delete;
	void WallDecor(int room, PK kind, int side, float along, float bottom) {
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(kind).size;
		const float off = size.z * 0.5f + kWall + 0.015f;
		const float half = size.x * 0.5f + 0.08f;
		const float lo = side < 2 ? f.x0 + half : f.z0 + half, hi = side < 2 ? f.x1 - half : f.z1 - half;
		if (lo > hi)
			return;
		along = std::clamp(along, lo, hi);
		const float y = m_level.rooms[size_t(room)].box.min.y + bottom;
		const math::FVector3 pos = side == 0 ? math::FVector3{along, y, f.z0 + off}
								: side == 1 ? math::FVector3{along, y, f.z1 - off}
								: side == 2 ? math::FVector3{f.x0 + off, y, along}
											: math::FVector3{f.x1 - off, y, along};
		NonSolidDecor(room, kind, pos, uint8_t(side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3));
	}

	void CeilingDecor(int room, PK kind) {
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(kind).size;
		NonSolidDecor(room, kind, {(f.x0 + f.x1) * 0.5f, m_level.rooms[size_t(room)].box.max.y - size.y - 0.02f, (f.z0 + f.z1) * 0.5f}, 0);
	}

	void FloorDecor(int room, PK kind, float ox = 0.f, float oz = 0.f) {
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(kind).size;
		if (f.Width() < std::min(size.x, size.z) + 0.5f || f.Depth() < std::min(size.x, size.z) + 0.5f)
			return;
		const bool turn = f.Depth() > f.Width() * 1.15f;
		const float hx = (turn ? size.z : size.x) * 0.5f + 0.3f, hz = (turn ? size.x : size.z) * 0.5f + 0.3f;
		const math::FVector3 pos{std::clamp((f.x0 + f.x1) * 0.5f + ox, f.x0 + hx, f.x1 - hx), m_level.rooms[size_t(room)].box.min.y + 0.014f,
								 std::clamp((f.z0 + f.z1) * 0.5f + oz, f.z0 + hz, f.z1 - hz)};
		NonSolidDecor(room, kind, pos, uint8_t(turn ? 1 : 0));
	}

	void CornerCobweb(int room) {
		const Room &r = m_level.rooms[size_t(room)];
		const Rect f = Floor(room);
		const math::FVector3 size = PropDef(PK::Cobweb).size;
		const float h = r.box.max.y - r.box.min.y;
		if (h < size.y + 0.2f || f.Width() < size.x + 0.5f || f.Depth() < size.x + 0.5f)
			return;
		const bool east = m_dice.Chance(0.5f), south = m_dice.Chance(0.5f);
		const float y = r.box.min.y + h - size.y - 0.14f;
		WallDecor(room, PK::Cobweb, south ? 1 : 0, east ? f.x1 - size.x * 0.5f - 0.12f : f.x0 + size.x * 0.5f + 0.12f, y - r.box.min.y);
	}

	/// Décors et mobilier supplémentaires des nouveaux lieux.
	void Decorate(int room) {
		const Room &r = m_level.rooms[size_t(room)];
		if (r.outdoor || r.kind == RK::Bay || r.kind == RK::Stairs || r.kind == RK::Lift)
			return;
		const bool castle = m_theme.map == MapId::Castle, haunted = m_theme.map == MapId::HauntedHouse;
		const bool farm = m_theme.map == MapId::Farm, uni = m_theme.map == MapId::University;
		const bool crypt = m_theme.map == MapId::Crypt, asylum = m_theme.map == MapId::Asylum;
		if (!castle && !haunted && !farm && !uni && !crypt && !asylum)
			return;
		const Rect f = Floor(room);
		const float cx = (f.x0 + f.x1) * 0.5f, cz = (f.z0 + f.z1) * 0.5f;
		const bool historic = castle || haunted || farm;
		const auto chandelier = [&] {
			if (r.Area() >= 20.f && m_dice.Chance(castle || haunted ? 0.72f : 0.35f))
				CeilingDecor(room, PK::Chandelier);
		};
		const auto cobweb = [&] {
			if (m_dice.Chance(0.55f))
				CornerCobweb(room);
		};
		const auto sconces = [&](const std::vector<int> &sides) {
			for (const int side : sides) {
				const float along = side < 2 ? (side == 0 ? f.x0 + 1.0f : f.x1 - 1.0f) : (side == 2 ? f.z0 + 1.0f : f.z1 - 1.0f);
				WallDecor(room, PK::CandleSconce, side, along, 1.45f);
			}
		};
		const auto rug = [&](float ox = 0.f, float oz = 0.f) {
			if (r.Area() >= 11.f)
				FloorDecor(room, PK::Rug, ox, oz);
		};
		switch (r.kind) {
		case RK::Living:
		case RK::Reception:
			if (historic || uni) {
				rug();
				if (r.Area() >= 12.f && (castle || haunted || farm))
					(void)AccentAlongWall(room, PK::Fireplace);
				if (castle || uni) {
					if (haunted && r.Area() >= 26.f)
						Accent(room, PK::Piano);
					if (castle)
						WallDecor(room, PK::Tapestry, 0, cx, 0.75f);
				}
				if (uni) {
					Accent(room, PK::GlobeStand);
					WallDecor(room, PK::BulletinBoard, 2, cz - 0.9f, 1.08f);
					WallDecor(room, PK::Curtain, 1, f.x0 + 1.6f, 0.08f);
				}
				if (historic) {
					sconces({0, 1});
					WallDecor(room, PK::Curtain, 1, f.x1 - 1.35f, 0.08f);
				}
				chandelier();
				cobweb();
			}
			break;
		case RK::Bedroom:
		case RK::Dorm:
			rug(0.f, 0.1f);
			if (uni) {
				Accent(room, PK::SchoolDesk);
				WallDecor(room, PK::Curtain, 1, f.x0 + 1.35f, 0.08f);
				if (m_dice.Chance(0.6f))
					WallDecor(room, PK::BulletinBoard, 1, f.x1 - 0.9f, 1.15f);
			} else {
				sconces({0});
				WallDecor(room, PK::Curtain, 1, f.x0 + 1.35f, 0.08f);
				if (castle)
					WallDecor(room, PK::Tapestry, 0, cx, 0.7f);
			}
			cobweb();
			break;
		case RK::Gallery:
		case RK::Exhibit:
			if (castle || haunted) {
				chandelier();
				if (castle) {
					Accent(room, PK::ArmorStand);
					WallDecor(room, PK::Tapestry, 0, cx - 1.8f, 0.7f);
					WallDecor(room, PK::Tapestry, 1, cx + 1.8f, 0.7f);
					sconces({2, 3});
				}
				rug();
				cobweb();
			}
			break;
		case RK::Corridor:
			if (uni) {
				WallDecor(room, PK::BulletinBoard, 0, cx, 1.15f);
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
			} else if (castle) {
				WallDecor(room, PK::Tapestry, 0, cx, 0.65f);
				sconces({2, 3});
				cobweb();
			} else if (haunted) {
				sconces({2});
				cobweb();
			} else if (farm) {
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
				cobweb();
			}
			break;
		case RK::Atrium:
		case RK::Meeting:
			if (castle || haunted || uni) {
				chandelier();
				if (castle) {
					WallDecor(room, PK::Tapestry, 0, cx - 1.5f, 0.7f);
					Accent(room, PK::ArmorStand);
				}
				if (uni) {
					WallDecor(room, PK::BulletinBoard, 0, cx, 1.15f);
					WallDecor(room, PK::Curtain, 1, f.x0 + 1.4f, 0.08f);
					if (r.Area() >= 28.f)
						Accent(room, PK::Piano);
				}
				rug();
				cobweb();
			}
			break;
		case RK::Kitchen:
			if (farm || castle || haunted) {
				if (r.Area() >= 11.f && (farm || m_dice.Chance(0.5f)))
					(void)AccentAlongWall(room, PK::Fireplace);
				sconces({0});
				if (farm) {
					Accent(room, PK::MilkCan);
					WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
				}
			}
			break;
		case RK::Barn:
			if (farm) {
				Scatter(room, {PK::HayBale}, std::max(2, int(r.Area() / 24.f)), 0.75f);
				for (int k = 0; k < 2; ++k)
					Accent(room, PK::MilkCan);
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.95f, 1.0f);
				cobweb();
			}
			break;
		case RK::Storage:
			if (farm) {
				Scatter(room, {PK::HayBale}, 2, 0.8f);
				Accent(room, PK::MilkCan);
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
			} else if (uni || castle) {
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
				if (castle)
					sconces({0});
				cobweb();
			}
			break;
		case RK::Workshop:
		case RK::Lab:
			if (uni || farm || castle) {
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
				WallDecor(room, PK::BulletinBoard, 0, cx, 1.15f);
				cobweb();
			}
			break;
		case RK::Library:
			if (uni) {
				chandelier();
				Accent(room, PK::GlobeStand);
				Accent(room, PK::SchoolDesk);
				WallDecor(room, PK::Tapestry, 0, f.x0 + 1.5f, 0.7f);
				WallDecor(room, PK::Curtain, 1, f.x0 + 1.4f, 0.08f);
				rug();
				cobweb();
			}
			break;
		case RK::Lecture:
			if (uni) {
				chandelier();
				WallDecor(room, PK::BulletinBoard, 0, cx, 1.15f);
				WallDecor(room, PK::Curtain, 1, f.x0 + 1.5f, 0.08f);
				WallDecor(room, PK::FireExtinguisher, 2, f.z1 - 0.9f, 1.0f);
				Accent(room, PK::SchoolDesk);
				if (r.Area() >= 26.f)
					rug();
				cobweb();
			}
			break;
		case RK::Office:
		case RK::OpenSpace:
			if (uni) {
				WallDecor(room, PK::BulletinBoard, 0, cx, 1.15f);
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
				if (m_dice.Chance(0.65f))
					Accent(room, PK::SchoolDesk);
				cobweb();
			}
			break;
		case RK::Cafe:
			if (uni) {
				chandelier();
				WallDecor(room, PK::BulletinBoard, 0, cx, 1.15f);
				WallDecor(room, PK::Curtain, 1, f.x0 + 1.4f, 0.08f);
				cobweb();
			}
			break;
		case RK::Archive:
			if (castle || haunted || farm || uni || crypt || asylum) {
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
				if (historic || crypt)
					sconces({0});
				cobweb();
			}
			break;
		case RK::Crypt:
			if (crypt || castle || haunted) {
				sconces({2, 3});
				if (m_dice.Chance(0.45f))
					Accent(room, PK::ArmorStand);
				if (r.Area() >= 22.f && m_dice.Chance(0.4f))
					CeilingDecor(room, PK::Chandelier);
				if (m_dice.Chance(0.4f))
					WallDecor(room, PK::Tapestry, 0, cx, 0.7f);
				cobweb();
			}
			break;
		case RK::Chapel:
			if (crypt || castle || haunted || uni) {
				chandelier();
				WallDecor(room, PK::Tapestry, 0, cx, 0.65f);
				sconces({2, 3});
				cobweb();
			}
			break;
		case RK::Cell:
			if (asylum || haunted) {
				if (m_dice.Chance(0.5f))
					WallDecor(room, PK::Cobweb, 0, f.x0 + 1.f, 1.2f);
			}
			break;
		case RK::Ward:
			if (asylum || uni) {
				WallDecor(room, PK::Curtain, 1, f.x0 + 1.4f, 0.08f);
				if (m_dice.Chance(0.6f))
					WallDecor(room, PK::BulletinBoard, 0, cx, 1.15f);
				cobweb();
			}
			break;
		case RK::Morgue:
			if (asylum || uni || farm) {
				WallDecor(room, PK::FireExtinguisher, 1, f.x1 - 0.9f, 1.0f);
				cobweb();
			}
			break;
		default: break;
		}
	}

	void Furnish() {
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			KeepPassages(i);
			m_taken = m_reserved[i];
			FurnishRoom(i);
			m_reserved[i] = m_taken; // les places prises restent connues des accessoires suivants
		}
		if (m_size != MapSize::Small)
			PhoneBooths(); // les cartes moyennes et grandes relient leurs points d'extraction
		for (PropSpawn &p : m_level.props) // même encombrement : la table de réunion devient une table à combiné
			if (p.kind == PK::MeetingTable)
				p.kind = PK::ConferenceTable;
	}

	/// Quelques cabines téléphoniques sur les cartes moyennes et grandes, réparties dans les pièces et dehors.
	void PhoneBooths() {
		std::vector<std::pair<float, int>> order;
		Dice pick(m_seed * 0x9e3779b97f4a7c15ull + uint64_t(m_level.map) * 0xbf58476d1ce4e5b9ull + uint64_t(m_size) * 17ull + 0x5048ull);
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &r = m_level.rooms[size_t(i)];
			if (r.kind == RK::Bay || r.kind == RK::Stairs || r.kind == RK::Lift || r.storey != 0 || r.Area() < 8.f)
				continue;
			const float bonus = r.outdoor ? 0.35f : (r.kind == RK::Corridor || r.kind == RK::Atrium ? 0.2f : 0.f);
			order.push_back({pick.Range(0.f, 1.f) + bonus, i});
		}
		std::ranges::sort(order);
		const int wanted = std::min(5, std::max(2, int(m_level.rooms.size()) / 12));
		int placed = 0;
		for (const auto &[score, i] : order) {
			if (placed >= wanted)
				break;
			KeepPassages(i);
			m_taken = m_reserved[i];
			if (Accent(i, PK::PhoneBooth)) {
				m_reserved[i] = m_taken;
				++placed;
			}
		}
		// S'il en manque encore, on retente dans les plus grandes pièces.
		if (placed < 2) {
			std::ranges::sort(order, [&](const auto &a, const auto &b) { return m_level.rooms[size_t(a.second)].Area() > m_level.rooms[size_t(b.second)].Area(); });
			for (const auto &[score, i] : order) {
				if (placed >= 2)
					break;
				KeepPassages(i);
				m_taken = m_reserved[i];
				if (Accent(i, PK::PhoneBooth)) {
					m_reserved[i] = m_taken;
					++placed;
				}
			}
		}
	}

	/// Lampadaires le long des allées des pièces extérieures.
	void OutdoorLamps(int room, int count) {
		const Rect f = Floor(room);
		int placed = 0;
		for (int k = 0; k < count; ++k) {
			const float t = (float(k) + 0.5f) / float(count);
			const float x = f.x0 + f.Width() * t;
			const float z = k % 2 == 0 ? f.z0 + 0.5f : f.z1 - 0.5f;
			if (!Place(room, PK::StreetLamp, x, z, 0, 0.08f))
				(void)Place(room, PK::StreetLamp, x, (f.z0 + f.z1) * 0.5f, 0, 0.08f);
			else
				++placed;
		}
		(void)placed;
	}

	void FurnishRoom(int i) {
		const Room room = m_level.rooms[size_t(i)];
		const Rect f = Floor(i);
		const float cx = (f.x0 + f.x1) * 0.5f, cz = (f.z0 + f.z1) * 0.5f;
		switch (room.kind) {
		case RK::Bay:
			(void)Place(i, PK::Truck, f.x0 + 2.6f, cz, 1, 0.f);
			(void)Place(i, PK::Workbench, f.x0 + 5.8f, f.z0 + 0.55f, 0, 0.f);
			for (const float x : {7.38f, 8.36f})
				(void)Place(i, PK::ToolLocker, f.x0 + x, f.z0 + 0.36f, 0, 0.f);
			(void)Place(i, PK::Locker, f.x0 + 7.9f, f.z1 - 0.38f, 2, 0.f);
			(void)Place(i, PK::Crate, f.x0 + 6.6f, f.z1 - 0.7f, 0, 0.f);
			(void)Place(i, PK::Crate, f.x0 + 5.4f, f.z1 - 0.75f, 0, 0.f);
			break;
		case RK::Stairs:
		case RK::Lift: break;
		case RK::Corridor:
			Walls(i, {PK::Bench, PK::TrashBin, PK::Planter, PK::VendingMachine, PK::Locker, PK::Crate}, f.Depth() > 4.f ? 0.10f : f.Depth() > 2.6f ? 0.045f : 0.f);
			if (f.Depth() > 4.5f)
				Rows(i, m_theme.map == MapId::Museum ? PK::Pedestal : PK::Bench, 5.5f, 9.f, 0.8f);
			break;
		case RK::Atrium:
			if (room.storey == 0) {
				Rows(i, PK::Kiosk, 9.f, 9.f, 0.55f);
				Scatter(i, {PK::Bench, PK::Planter, PK::Planter, PK::ShoppingCart, PK::TrashBin, PK::VendingMachine}, 16, 1.0f);
			} else {
				Walls(i, {PK::Bench, PK::Planter, PK::TrashBin, PK::VendingMachine}, 0.08f);
			}
			break;
		case RK::Turbine:
			if (room.storey == 0) {
				for (float x = f.x0 + 6.f; x < f.x1 - 5.f; x += 9.5f)
					(void)Place(i, PK::Turbine, x, cz, 1, 1.2f);
				Scatter(i, {PK::Generator, PK::Barrel, PK::Crate, PK::PipeRack, PK::ElectricCabinet}, 9, 1.0f);
			} else {
				Walls(i, {PK::ElectricCabinet, PK::PipeRack, PK::Barrel}, 0.07f);
			}
			break;
		case RK::Filter:
			if (room.storey == 0) {
				for (float x = f.x0 + 5.5f; x < f.x1 - 5.f; x += 8.f)
					(void)Place(i, PK::Basin, x, cz, 1, 1.2f);
				Scatter(i, {PK::Pump, PK::Barrel, PK::PipeRack, PK::Crate}, 8, 1.0f);
			} else {
				Walls(i, {PK::PipeRack, PK::Pump, PK::Barrel}, 0.07f);
			}
			break;
		case RK::Office:
			Walls(i, {PK::FilingCabinet, PK::Bookshelf, PK::Bookshelf, PK::TrashBin}, 0.35f);
			Rows(i, PK::Desk, 1.6f, 1.9f, 0.85f, PK::OfficeChair);
			break;
		case RK::OpenSpace:
			Rows(i, PK::Desk, 0.9f, 1.7f, 0.85f, PK::OfficeChair);
			Walls(i, {PK::FilingCabinet, PK::Bookshelf, PK::Planter, PK::VendingMachine}, 0.18f);
			break;
		case RK::Meeting:
			Dinette(i, PK::MeetingTable, PK::OfficeChair, cx, cz);
			Walls(i, {PK::Bookshelf, PK::Television, PK::Planter}, 0.2f);
			break;
		case RK::Archive:
			Rows(i, PK::Bookshelf, 0.05f, 1.35f, 0.92f);
			Walls(i, {PK::FilingCabinet, PK::FilingCabinet, PK::Crate, PK::Desk}, 0.35f);
			break;
		case RK::Server:
			Rows(i, PK::ServerRack, 0.05f, 1.4f, 0.9f);
			Walls(i, {PK::ElectricCabinet, PK::Desk}, 0.25f);
			break;
		case RK::Reception:
			(void)Place(i, PK::ShopCounter, cx, cz, 0, 0.8f);
			(void)Place(i, PK::ShopCounter, cx + 2.05f, cz, 0, 0.f);
			Walls(i, {PK::Sofa, PK::Planter, PK::Bench, PK::VendingMachine}, 0.35f);
			break;
		case RK::Living:
			(void)Place(i, PK::Sofa, cx, cz - 0.6f, 0, 0.6f);
			(void)Place(i, PK::Television, cx, f.z1 - 0.4f, 2, 0.2f);
			Walls(i, {PK::Bookshelf, PK::Wardrobe, PK::Dresser, PK::Planter, PK::Desk, PK::Chair}, 0.38f);
			Dinette(i, PK::DiningTable, PK::Chair, f.x0 + 1.9f, f.z0 + 1.8f);
			break;
		case RK::Bedroom:
			(void)Place(i, PK::Bed, cx, f.z0 + 1.2f, 0, 0.5f);
			Walls(i, {PK::Wardrobe, PK::Dresser, PK::Desk, PK::Chair, PK::Bookshelf}, 0.4f);
			break;
		case RK::Kitchen:
			Walls(i, {PK::KitchenCounter, PK::KitchenCounter, PK::Fridge, PK::Sink}, 0.6f, 0.02f);
			Dinette(i, PK::DiningTable, PK::Chair, cx, cz);
			break;
		case RK::Bathroom: Walls(i, {PK::Toilet, PK::Sink, PK::Sink, PK::Locker}, 0.6f, 0.35f); break;
		case RK::Shop:
			Rows(i, PK::ShopShelf, 0.05f, 1.5f, 0.85f);
			Walls(i, {PK::ShopShelf, PK::ShopCounter, PK::Crate}, 0.4f);
			break;
		case RK::Grocery:
			Rows(i, PK::ShopShelf, 0.05f, 1.45f, 0.95f);
			Walls(i, {PK::Fridge, PK::Fridge, PK::ShopCounter, PK::ShoppingCart}, 0.5f);
			break;
		case RK::Clothing:
			Rows(i, PK::ClothesRack, 1.2f, 1.6f, 0.8f);
			Walls(i, {PK::Mannequin, PK::Mannequin, PK::ShopCounter, PK::ClothesRack}, 0.4f, 0.6f);
			break;
		case RK::Cafe:
			for (float x = f.x0 + 1.9f; x < f.x1 - 1.5f; x += 3.3f)
				for (float z = f.z0 + 1.9f; z < f.z1 - 1.5f; z += 3.1f)
					if (m_dice.Chance(0.85f))
						Dinette(i, PK::DiningTable, PK::Chair, x, z);
			Walls(i, {PK::KitchenCounter, PK::Fridge, PK::VendingMachine, PK::TrashBin}, 0.3f, 0.05f);
			break;
		case RK::Storage:
			Walls(i, {PK::Crate, PK::Crate, PK::Barrel, PK::Locker, PK::ShopShelf}, 0.55f);
			Scatter(i, {PK::Crate, PK::Pallet, PK::Barrel}, int(room.Area() / 14.f), 0.75f);
			break;
		case RK::Gallery:
			Rows(i, PK::Showcase, 2.4f, 2.6f, 0.75f);
			Hang(i, PK::WallPainting, 1.45f, 2.2f, 0.8f);
			Walls(i, {PK::Bench, PK::Pedestal}, 0.12f);
			break;
		case RK::Exhibit:
			Rows(i, PK::StoneStatue, 3.0f, 3.0f, 0.75f);
			Walls(i, {PK::Pedestal, PK::Pedestal, PK::Bench, PK::Showcase}, 0.25f, 0.8f);
			break;
		case RK::Control:
			Rows(i, PK::ControlPanel, 0.1f, 2.0f, 0.9f, PK::OfficeChair);
			Walls(i, {PK::ElectricCabinet, PK::Desk, PK::Television, PK::FilingCabinet}, 0.4f);
			break;
		case RK::Electrical:
			Walls(i, {PK::ElectricCabinet, PK::ElectricCabinet, PK::Generator, PK::Barrel}, 0.6f);
			Scatter(i, {PK::Generator, PK::Crate}, 2, 1.f);
			break;
		case RK::Workshop:
			Walls(i, {PK::Workbench, PK::Workbench, PK::Locker, PK::PipeRack, PK::Barrel}, 0.5f);
			Rows(i, PK::Workbench, 1.8f, 2.4f, 0.6f);
			break;
		case RK::Lab:
			if (m_theme.map == MapId::Asylum) {
				Rows(i, PK::LabBench, 2.2f, 2.6f, 0.6f, PK::OfficeChair);
				Walls(i, {PK::LabBench, PK::Locker, PK::Fridge, PK::Sink, PK::FilingCabinet}, 0.28f);
			} else {
				Rows(i, PK::LabBench, 1.0f, 1.8f, 0.85f, PK::OfficeChair);
				Walls(i, {PK::LabBench, PK::Locker, PK::Fridge, PK::Sink, PK::FilingCabinet}, 0.4f);
			}
			break;
		case RK::Cryo:
			Rows(i, PK::CryoPod, 1.3f, 1.9f, 0.85f);
			Walls(i, {PK::ControlPanel, PK::Tank, PK::ElectricCabinet}, 0.3f);
			break;
		case RK::Pumps:
			Rows(i, PK::Pump, 1.6f, 2.0f, 0.75f);
			Walls(i, {PK::PipeRack, PK::Tank, PK::Barrel, PK::ElectricCabinet}, 0.4f);
			break;
		case RK::Chemical:
			Walls(i, {PK::Barrel, PK::Barrel, PK::Locker, PK::Tank, PK::LabBench}, 0.5f);
			Rows(i, PK::LabBench, 1.4f, 2.0f, 0.6f);
			break;
		case RK::TallGrass:
			Scatter(i, {PK::Planter, PK::Planter, PK::Debris, PK::CardboardBox}, std::max(2, int(room.Area() / 70.f)), 1.1f);
			if (m_theme.map == MapId::University)
				OutdoorLamps(i, 4);
			break;
		case RK::Parking:
			Scatter(i, {PK::Crate, PK::Barrel, PK::CardboardBox, PK::ShoppingCart, PK::Debris}, std::max(2, int(room.Area() / 70.f)), 1.0f);
			if (m_theme.map == MapId::University)
				OutdoorLamps(i, 4);
			break;
		case RK::Road:
			Scatter(i, {PK::Barrel, PK::Debris, PK::CardboardBox, PK::Crate}, std::max(1, int(room.Area() / 100.f)), 1.2f);
			if (m_theme.map == MapId::University)
				OutdoorLamps(i, 3);
			break;
		case RK::Moat:
			Scatter(i, {PK::Debris, PK::Barrel, PK::Crate, PK::Pallet}, std::max(2, int(room.Area() / 80.f)), 1.1f);
			break;
		case RK::Barn:
			Walls(i, {PK::Crate, PK::Pallet, PK::Barrel, PK::ShopShelf, PK::Locker}, 0.42f);
			Scatter(i, {PK::Crate, PK::Pallet, PK::Barrel}, std::max(2, int(room.Area() / 28.f)), 0.8f);
			break;
		case RK::Lecture:
			Rows(i, PK::Desk, 1.5f, 1.9f, 0.75f, PK::OfficeChair);
			Walls(i, {PK::Bench, PK::Planter, PK::Bookshelf}, 0.2f);
			break;
		case RK::Library:
			Rows(i, PK::Bookshelf, 0.05f, 1.4f, 0.88f);
			Walls(i, {PK::Bookshelf, PK::Desk, PK::Chair, PK::Bench}, 0.3f);
			break;
		case RK::Dorm:
			Rows(i, PK::Bed, 1.4f, 2.2f, 0.62f);
			Walls(i, {PK::Wardrobe, PK::Desk, PK::Chair, PK::Nightstand, PK::Bookshelf}, 0.35f);
			break;
		case RK::Crypt:
			Rows(i, PK::StoneStatue, 3.2f, 3.2f, 0.4f);
			Walls(i, {PK::Pedestal, PK::Showcase, PK::Crate, PK::Barrel, PK::Locker}, 0.26f);
			Scatter(i, {PK::Crate, PK::Barrel}, std::max(1, int(room.Area() / 45.f)), 0.9f);
			break;
		case RK::Chapel:
			Rows(i, PK::Bench, 1.1f, 2.1f, 0.7f);
			Walls(i, {PK::Pedestal, PK::Column, PK::StoneStatue, PK::Showcase}, 0.16f, 0.7f);
			break;
		case RK::Cell:
			Walls(i, {PK::Bed, PK::Toilet, PK::Sink, PK::Locker}, 0.45f, 0.25f);
			break;
		case RK::Ward:
			Rows(i, PK::Bed, m_theme.map == MapId::Asylum ? 2.1f : 1.5f, 2.5f, 0.5f);
			Walls(i, {PK::Wardrobe, PK::Locker, PK::Nightstand, PK::FilingCabinet}, 0.28f);
			break;
		case RK::Morgue:
			Rows(i, PK::LabBench, m_theme.map == MapId::Asylum ? 2.2f : 1.3f, 2.6f, 0.6f);
			Walls(i, {PK::FilingCabinet, PK::Locker, PK::Fridge, PK::Sink, PK::Showcase}, 0.3f);
			break;
		case RK::Count: break;
		}
		Accents(i);
		Decorate(i);
	}

	/// Accroche des éléments sans collision sur les murs, à la hauteur `y`.
	void Hang(int room, PK kind, float y, float step, float fill) {
		const Rect f = Floor(room);
		const float w = PropDef(kind).size.x * 0.5f + 0.15f, d = kWall + PropDef(kind).size.z * 0.5f + 0.005f;
		for (int side = 0; side < 4; ++side) {
			const bool alongX = side < 2;
			const float from = alongX ? f.x0 : f.z0, to = alongX ? f.x1 : f.z1, line = side == 0 ? f.z0 : side == 1 ? f.z1 : side == 2 ? f.x0 : f.x1;
			for (float at = from + w; at < to - w; at += step) {
				const bool blocked = std::any_of(m_openings.begin(), m_openings.end(), [&](const Opening &o) {
					return (o.a == room || o.b == room) && o.alongX == alongX && std::abs(o.line - line) < 0.01f && o.from < at + w && at - w < o.to;
				});
				if (blocked || !m_dice.Chance(fill))
					continue;
				PropSpawn p;
				p.kind = kind;
				p.quarter = uint8_t(side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3);
				const float in = side == 0 || side == 2 ? line + d : line - d;
				p.position = alongX ? math::FVector3{at, m_level.rooms[size_t(room)].box.min.y + y, in} : math::FVector3{in, m_level.rooms[size_t(room)].box.min.y + y, at};
				p.room = room;
				if (!Covered(p, 0.f))
					m_level.props.push_back(p);
			}
		}
	}

	/// Un meuble creux, ou plus haut que `tall`, est adossé là où l'on accrocherait `p`, qui le traverserait.
	[[nodiscard]] bool Covered(const PropSpawn &p, float tall) const {
		const math::FVector3 h = p.Half();
		return std::ranges::any_of(m_level.props, [&](const PropSpawn &o) {
			const PropDefinition &def = PropDef(o.kind);
			return o.room == p.room && def.solid && def.size.y > tall && (tall > 0.f || HasOpenable(o.kind)) && p.position.y < o.position.y + def.size.y && std::abs(o.position.x - p.position.x) < o.Half().x + h.x &&
				   std::abs(o.position.z - p.position.z) < o.Half().z + h.z;
		});
	}

	// ── Navigation ─────────────────────────────────────────────────────────

	void OpenCells() {
		NavGrid &nav = m_level.nav;
		const int below = m_shaft >= 0 || m_sunk >= 0 ? 1 : 0; // le sous-sol est la première couche
		float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Rect r = Floor(i);
			minX = std::min(minX, r.x0);
			maxX = std::max(maxX, r.x1);
			minZ = std::min(minZ, r.z0);
			maxZ = std::max(maxZ, r.z1);
		}
		nav.Resize(minX - 0.5f, minZ - 0.5f, maxX + 0.5f, maxZ + 0.5f, m_storeys + below);
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &room = m_level.rooms[size_t(i)];
			const Rect r = Floor(i);
			const std::vector<Rect> holes = room.kind == RK::Lift ? std::vector<Rect>{} : HolesAt(room.storey);
			for (float z = r.z0 + 0.25f; z < r.z1; z += 0.5f)
				for (float x = r.x0 + 0.25f; x < r.x1; x += 0.5f) {
					const NavGrid::Ref ref{room.storey + below, int(std::floor((x - nav.MinX()) / NavGrid::kCell)), int(std::floor((z - nav.MinZ()) / NavGrid::kCell))};
					NavGrid::Cell *c = nav.At(ref);
					if (!c || std::any_of(holes.begin(), holes.end(), [&](const Rect &h) { return h.Holds(x, z); }))
						continue;
					c->height = room.box.min.y;
					c->walkable = true;
					for (const Flight &fl : m_flights)
						if (fl.storey == room.storey && fl.lane.Holds(x, z)) {
							const float along = fl.rising ? x - fl.lane.x0 : fl.lane.x1 - x;
							c->height += m_pitch * std::clamp(along / fl.lane.Width(), 0.f, 1.f);
						}
				}
		}
	}

	/// Construit la navigation ; une pièce dont le mobilier enferme un passage est dégagée.
	void Navigate() {
		std::set<uint16_t> flipped;
		for (;;) {
			OpenCells();
			BlockNavigation(m_level);
			(void)m_level.nav.KeepReachable(BaySpot());
			// Encombrée : une pièce qu'on atteint par un passage sans pouvoir rejoindre un autre des siens.
			std::vector<uint8_t> open(m_level.rooms.size(), 0), shut(m_level.rooms.size(), 0);
			for (const Opening &o : m_openings)
				for (const int room : {o.a, o.b}) {
					const Rect f = Floor(room);
					const float in = (o.alongX ? (f.z0 + f.z1) * 0.5f > o.line : (f.x0 + f.x1) * 0.5f > o.line) ? 0.75f : -0.75f;
					const float y = m_level.rooms[size_t(room)].box.min.y;
					const math::FVector3 p = o.alongX ? math::FVector3{o.Middle(), y, o.line + in} : math::FVector3{o.line + in, y, o.Middle()};
					const auto cell = m_level.nav.Locate(p);
					(cell && std::abs(m_level.nav.At(*cell)->height - y) < 0.5f ? open : shut)[size_t(room)] = 1;
				}
			const auto owned = [&](const PropSpawn &p) { return p.room >= 0 && p.system < 0 && open[size_t(p.room)] && shut[size_t(p.room)] && PropDef(p.kind).solid; };
			if (std::any_of(m_level.props.begin(), m_level.props.end(), owned)) {
				std::erase_if(m_level.props, owned);
				continue;
			}
			// Une installation qu'on ne peut plus approcher : la pièce est vidée autour d'elle.
			std::vector<int> crowded;
			for (const PropSpawn &p : m_level.props)
				if (p.system >= 0) {
					const math::FVector3 at = p.Point({0.f, 0.f, PropDef(p.kind).size.z * 0.5f + 0.55f}), near = m_level.nav.Nearest(at, 1.f);
					if (!m_level.nav.Walkable(near) || std::hypot(near.x - at.x, near.z - at.z) > 0.7f || std::abs(near.y - at.y) > 1.f)
						crowded.push_back(p.room);
				}
			if (std::erase_if(m_level.props, [&](const PropSpawn &p) { return p.system < 0 && PropDef(p.kind).solid && std::ranges::contains(crowded, p.room); }) > 0)
				continue;
			// Pièce murée par un vantail rabattu devant son entrée : on change ce vantail de côté,
			// et s'il gêne encore, c'est une porte arrachée.
			bool changed = false;
			for (const Opening &o : m_openings) {
				if (open[size_t(o.a)] && open[size_t(o.b)])
					continue;
				const float y = m_level.rooms[size_t(o.a)].box.min.y;
				const math::FVector3 at = o.alongX ? math::FVector3{o.Middle(), y, o.line} : math::FVector3{o.line, y, o.Middle()};
				for (size_t d = 0; d < m_level.doors.size();) {
					Door &door = m_level.doors[d];
					const bool near = std::abs(door.center.y - y) < 1.f && std::hypot(door.center.x - at.x, door.center.z - at.z) < 2.6f;
					if (near && flipped.insert(door.id).second) {
						door.hinge = decltype(door.hinge)(-door.hinge);
						changed = true;
					} else if (near && door.lock == 0) {
						m_level.doors.erase(m_level.doors.begin() + std::ptrdiff_t(d));
						changed = true;
						continue;
					}
					++d;
				}
			}
			if (!changed)
				return;
		}
	}

	[[nodiscard]] math::FVector3 BaySpot() const {
		const Rect f = Floor(m_bay);
		return {f.x1 - 2.6f, 0.f, (f.z0 + f.z1) * 0.5f};
	}

	// ── Lumière, dégradations, objets ──────────────────────────────────────

	/// Bouton piège dans une pièce de l'université : visible, sans collision, atteignable au viseur.
	void PlaceTrapButton() {
		std::vector<int> candidates;
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &r = m_level.rooms[size_t(i)];
			if (!r.outdoor && !IsPassage(i) && r.storey == 0 && r.annex == 0 && r.Area() >= 12.f)
				candidates.push_back(i);
		}
		if (candidates.empty())
			return;
		// Ordre stable mais varié selon la graine.
		Dice pick(m_seed * 0x5851f42d4c957f2dull + uint64_t(m_level.map) * 31ull + 0x74726170ull);
		for (size_t i = candidates.size(); i > 1; --i)
			std::swap(candidates[i - 1], candidates[size_t(pick.Int(0, int(i) - 1))]);
		for (const int room : candidates) {
			const Room &r = m_level.rooms[size_t(room)];
			const Rect f = Floor(room);
			const float y0 = r.box.min.y;
			struct Side {
				float x, z, lx, lz; // position murale et normale vers l'intérieur
			};
			const std::array<Side, 4> sides = {{
				{f.x0, (f.z0 + f.z1) * 0.5f, 1.f, 0.f},
				{f.x1, (f.z0 + f.z1) * 0.5f, -1.f, 0.f},
				{(f.x0 + f.x1) * 0.5f, f.z0, 0.f, 1.f},
				{(f.x0 + f.x1) * 0.5f, f.z1, 0.f, -1.f},
			}};
			int first = pick.Int(0, 3);
			for (int n = 0; n < 4; ++n) {
				const Side &sd = sides[size_t((first + n) % 4)];
				const float off = kWall + 0.08f;
				const math::FVector3 at{sd.x + sd.lx * off, y0 + 1.32f, sd.z + sd.lz * off};
				const math::FVector3 stand{sd.x + sd.lx * 0.65f, y0, sd.z + sd.lz * 0.65f};
				const math::FVector3 near = m_level.nav.Nearest(stand, 1.2f);
				if (!m_level.nav.Walkable(near) || std::hypot(near.x - stand.x, near.z - stand.z) > 0.7f || std::abs(near.y - y0) > 0.5f)
					continue;
				bool blocked = false;
				for (const PropSpawn &p : m_level.props) {
					if (p.room != room)
						continue;
					for (const math::FAABB &b : PropBoxes(p))
						if (b.Intersects({at - math::FVector3{0.35f, 0.35f, 0.35f}, at + math::FVector3{0.35f, 0.35f, 0.35f}}) ||
							b.Intersects({stand + math::FVector3{-0.28f, 0.f, -0.28f}, stand + math::FVector3{0.28f, 1.7f, 0.28f}}))
							blocked = true;
					if (blocked)
						break;
				}
				// Ne pas poser le bouton dans l'ouverture d'une porte.
				for (const Opening &o : m_openings)
					if ((o.a == room || o.b == room) && o.alongX == (std::abs(sd.lz) > 0.5f) && std::abs(o.line - (o.alongX ? sd.z : sd.x)) < 0.2f) {
						const float along = o.alongX ? at.x : at.z;
						if (along > o.from - 0.5f && along < o.to + 0.5f)
							blocked = true;
					}
				if (blocked)
					continue;
				TrapButtonSpawn tb;
				tb.position = at;
				tb.half = {0.18f, 0.18f, 0.18f};
				tb.room = room;
				m_level.trapButton = tb;
				LevelBox box;
				box.center = at;
				box.half = {std::abs(sd.lx) > 0.5f ? 0.07f : 0.15f, 0.15f, std::abs(sd.lz) > 0.5f ? 0.07f : 0.15f};
				box.surface = S::Steel;
				box.color = 0xff3828;
				box.room = int16_t(room);
				box.solid = false;
				box.visible = true;
				box.emissive = true;
				m_level.statics.push_back(box);
				return;
			}
		}
	}

	void Lights() {
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			Room &room = m_level.rooms[size_t(i)];
			if (room.outdoor) {
				room.light = 0.1f;
				continue;
			}
			const Rect f = Floor(i);
			const bool longX = f.Width() >= f.Depth(), bay = room.kind == RK::Bay;
			const float length = longX ? f.Width() : f.Depth(), across = longX ? f.Depth() : f.Width();
			const int count = std::max(1, int(std::round(length / 5.5f))), lines = across > 8.5f && room.kind != RK::Stairs ? 2 : 1;
			int lit = 0;
			for (int l = 0; l < lines; ++l)
				for (int k = 0; k < count; ++k) {
					const float a = (longX ? f.x0 : f.z0) + length * (float(k) + 0.5f) / float(count);
					const float b = (longX ? f.z0 : f.x0) + across * (lines == 1 ? 0.5f : l == 0 ? 0.16f : 0.84f);
					const float x = longX ? a : b, z = longX ? b : a;
					const std::vector<Rect> above = HolesAt(room.storey + 1);
					if (std::any_of(above.begin(), above.end(), [&](const Rect &h) { return h.Grown(0.7f).Holds(x, z); }))
						continue; // pas de plafond ici
					LightSpawn lamp;
					lamp.position = {x, room.box.max.y - 0.16f, z};
					lamp.color = m_theme.lamp;
					lamp.on = bay || m_dice.Chance(room.wear == Wear::Burnt ? m_theme.lightsOn * 0.4f : m_theme.lightsOn);
					lamp.flicker = bay ? 0.f : m_dice.Chance(0.35f) ? m_dice.Range(0.4f, 1.f) : 0.f;
					lamp.intensity = bay ? 13.f : m_dice.Range(5.f, 9.f);
					lamp.range = std::max(8.f, m_theme.height * 2.6f);
					lamp.room = i;
					PropSpawn p;
					p.kind = PK::CeilingLamp;
					p.position = {x, room.box.max.y - 0.1f, z};
					p.quarter = longX ? 0 : 1;
					p.room = i;
					p.running = lamp.on;
					p.lean = !bay && m_dice.Chance(0.12f) ? 0.35f : 0.f; // décrochée d'un côté
					m_level.props.push_back(p);
					m_level.lights.push_back(lamp);
					lit += lamp.on;
				}
			room.light = std::clamp(0.06f + 0.6f * float(lit) / float(std::max(1, count * lines)), 0.06f, 0.75f);
		}
		// Issues de secours : une lueur verte au-dessus de chaque cage d'escalier.
		for (const Opening &o : m_openings) {
			const bool stairs = m_level.rooms[size_t(o.a)].kind == RK::Stairs || m_level.rooms[size_t(o.b)].kind == RK::Stairs;
			if (!stairs || m_dice.Chance(0.15f))
				continue;
			const int hall = m_level.rooms[size_t(o.a)].kind == RK::Stairs ? o.b : o.a;
			const Rect f = Floor(hall);
			const float side = (f.z0 + f.z1) * 0.5f > o.line ? 1.f : -1.f, y = m_level.rooms[size_t(hall)].box.min.y + 2.32f;
			PropSpawn p;
			p.kind = PK::ExitSign;
			p.position = {o.Middle(), y, o.line + side * (kWall + 0.05f)};
			p.quarter = side > 0.f ? 0 : 2;
			p.room = hall;
			p.running = true;
			m_level.props.push_back(p);
			LightSpawn glow;
			glow.position = {o.Middle(), y - 0.1f, o.line + side * 0.5f};
			glow.color = {0.2f, 1.f, 0.45f};
			glow.intensity = 1.6f;
			glow.range = 4.5f;
			glow.room = hall;
			glow.sign = true;
			m_level.lights.push_back(glow);
		}
		// Lampadaires de l'université : une moitié éclaire faiblement, l'autre clignote.
		int idx = 0;
		for (const PropSpawn &p : m_level.props) {
			if (p.kind != PK::StreetLamp)
				continue;
			LightSpawn lamp;
			lamp.position = p.Point({0.56f, 4.11f, 0.f});
			lamp.color = {1.f, 0.74f, 0.45f};
			lamp.room = p.room;
			lamp.on = true;
			const bool bad = (idx % 2) == 1;
			lamp.flicker = bad ? 0.92f : 0.1f;
			lamp.intensity = bad ? 1.45f : 2.35f;
			lamp.range = bad ? 7.f : 8.5f;
			m_level.lights.push_back(lamp);
			if (p.room >= 0 && p.room < int(m_level.rooms.size()))
				m_level.rooms[size_t(p.room)].light = std::max(m_level.rooms[size_t(p.room)].light, bad ? 0.11f : 0.16f);
			++idx;
		}
		// Bougies, lustres et âtres : petites sources chaudes et vacillantes des nouveaux lieux.
		for (const PropSpawn &p : m_level.props) {
			LightSpawn lamp;
			lamp.room = p.room;
			lamp.on = true;
			if (p.kind == PK::Chandelier) {
				lamp.position = p.position + math::FVector3{0.f, 0.58f, 0.f};
				lamp.color = {1.f, 0.62f, 0.34f};
				lamp.intensity = 2.3f;
				lamp.range = 6.5f;
				lamp.flicker = 0.22f;
			} else if (p.kind == PK::CandleSconce) {
				lamp.position = p.Point({0.f, 0.52f, 0.18f});
				lamp.color = {1.f, 0.66f, 0.36f};
				lamp.intensity = 1.0f;
				lamp.range = 4.2f;
				lamp.flicker = 0.36f;
			} else if (p.kind == PK::Fireplace) {
				lamp.position = p.Point({0.f, 0.34f, 0.38f});
				lamp.color = {1.f, 0.46f, 0.2f};
				lamp.intensity = 1.9f;
				lamp.range = 5.0f;
				lamp.flicker = 0.85f;
			} else {
				continue;
			}
			m_level.lights.push_back(lamp);
			if (p.room >= 0 && p.room < int(m_level.rooms.size()))
				m_level.rooms[size_t(p.room)].light = std::max(m_level.rooms[size_t(p.room)].light, 0.13f);
		}
	}

	void Decay() {
		m_keep.clear();
		m_taken.clear();
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room room = m_level.rooms[size_t(i)];
			const bool industrial = m_theme.map == MapId::PowerPlant || m_theme.map == MapId::WaterWorks;
			if (room.kind == RK::Stairs || room.kind == RK::Lift || room.outdoor)
				continue;
			const int mess = int(room.Area() / 22.f);
			if (room.wear == Wear::Overgrown) {
				Hang(i, PK::Vines, 0.f, 1.9f, 0.5f);
				Scatter(i, {PK::Debris}, mess);
			} else if (room.wear == Wear::Burnt) {
				Scatter(i, {PK::Debris}, mess + 1);
				Dangle(i, 0.6f);
			} else if (room.wear == Wear::Flooded || room.wear == Wear::Rust) {
				Dangle(i, 0.3f);
				Scatter(i, {PK::Debris}, mess / 2);
			} else if (m_dice.Chance(0.4f)) {
				Scatter(i, {PK::Debris}, 1);
			}
			if (industrial)
				Hang(i, PK::WallPipe, room.box.max.y - room.box.min.y - 0.75f, 2.0f, 0.75f);
			// Façades : fenêtres condamnées.
			const Rect f = Floor(i);
			const bool facade = room.storey >= 0 && (f.z0 < -m_theme.wing + 0.1f || f.z1 > m_theme.hall + m_theme.wing - 0.1f);
			if (facade && !industrial && room.kind != RK::Storage && room.kind != RK::Server)
				for (float x = f.x0 + 1.4f; x < f.x1 - 1.3f; x += 3.f) {
					PropSpawn p;
					p.kind = PK::BoardedWindow;
					const bool south = f.z1 > m_theme.hall + m_theme.wing - 0.1f;
					p.position = {x, room.box.min.y + 1.0f, south ? f.z1 - kWall - 0.065f : f.z0 + kWall + 0.065f};
					p.quarter = south ? 2 : 0;
					p.room = i;
					// Un meuble haut adossé à la façade cache la fenêtre : ses planches n'y entrent pas.
					if (!Covered(p, 1.05f))
						m_level.props.push_back(p);
				}
		}
	}

	/// Câbles arrachés du plafond.
	void Dangle(int room, float chance) {
		const Room r = m_level.rooms[size_t(room)];
		for (int k = 0; k < std::max(1, int(r.Area() / 25.f)); ++k) {
			if (!m_dice.Chance(chance))
				continue;
			PropSpawn p;
			p.kind = PK::HangingCables;
			p.position = {m_dice.Range(r.box.min.x + 0.8f, r.box.max.x - 0.8f), r.box.max.y - 1.f, m_dice.Range(r.box.min.z + 0.8f, r.box.max.z - 0.8f)};
			p.lean = m_dice.Range(-3.f, 3.f);
			p.room = room;
			const std::vector<Rect> above = HolesAt(r.storey + 1);
			if (std::none_of(above.begin(), above.end(), [&](const Rect &h) { return h.Grown(0.5f).Holds(p.position.x, p.position.z); }))
				m_level.props.push_back(p);
		}
	}

	void Loot() {
		struct Spot {
			math::FVector3 at;
			int room;
			float yaw;
			bool shelf;
			float room_; ///< largeur utile du plateau
		};
		std::vector<Spot> spots;
		for (const PropSpawn &p : m_level.props) {
			if (p.kind == PK::TVStand || p.kind == PK::Nightstand || p.kind == PK::Wheelchair)
				continue; // les nouveaux meubles ont leur butin contextuel, sans déplacer le tirage historique
			const PropDefinition &def = PropDef(p.kind);
			if (def.surface > 0.f && def.surface < 1.35f && p.room != m_bay)
				spots.push_back({p.position + math::FVector3{0.f, def.surface, 0.f}, p.room, p.Yaw(), true, std::min(def.size.x, def.size.z)});
		}
		for (int i = 0; i < int(m_level.rooms.size()); ++i) { // quelques places au sol, dans les coins
			if (IsPassage(i))
				continue;
			const Rect f = Floor(i);
			for (int k = 0; k < 3; ++k)
				spots.push_back({{m_dice.Range(f.x0 + 0.8f, f.x1 - 0.8f), m_level.rooms[size_t(i)].box.min.y, m_dice.Range(f.z0 + 0.8f, f.z1 - 0.8f)}, i, m_dice.Range(0.f, 6.f), false, 2.f});
		}
		std::vector<int> perRoom(m_level.rooms.size(), 0);
		const auto place = [&](const Spot &s, ItemKind kind) {
			LootSpawn l;
			l.kind = kind;
			l.half = ItemDef(kind).half;
			if (int(std::lround(s.yaw / (kPi * 0.5f))) % 2 != 0)
				std::swap(l.half.x, l.half.z);
			l.center = s.at + math::FVector3{0.f, l.half.y + 0.012f, 0.f};
			l.yaw = s.yaw;
			l.room = s.room;
			if (2.f * std::min(l.half.x, l.half.z) > s.room_ + 0.02f)
				return false;
			const math::FAABB box{l.center - l.half, l.center + l.half};
			const auto hits = [&](const math::FAABB &o) {
				return box.min.x < o.max.x && o.min.x < box.max.x && box.min.y < o.max.y && o.min.y < box.max.y && box.min.z < o.max.z && o.min.z < box.max.z;
			};
			for (const LootSpawn &o : m_level.loots)
				if (hits({o.center - o.half, o.center + o.half}))
					return false;
			for (const PropSpawn &p : m_level.props)
				if (p.room == s.room)
					for (const math::FAABB &b : PropBoxes(p))
						if (hits(b))
							return false;
			// À portée de main depuis une cellule accessible du même étage.
			const math::FVector3 base{s.at.x, m_level.rooms[size_t(s.room)].box.min.y, s.at.z}, near = m_level.nav.Nearest(base, 2.f);
			if (!m_level.nav.Walkable(near) || std::hypot(near.x - base.x, near.z - base.z) > 1.4f || std::abs(near.y - base.y) > 0.5f)
				return false;
			l.id = uint16_t(m_level.loots.size() + 1);
			m_level.loots.push_back(l);
			++perRoom[size_t(s.room)];
			return true;
		};
		const auto pick = [&](bool rich) {
			if (rich)
				return m_dice.Pick(std::vector<ItemKind>{ItemKind::GoldBar, ItemKind::Crystal, ItemKind::Safe, ItemKind::Jewels, ItemKind::Statue});
			if (m_dice.Chance(0.28f))
				return NewCurioForMap(m_level.map, m_dice);
			return m_dice.Chance(0.6f) ? m_dice.Pick(m_theme.treasure) : ItemKind(m_dice.Int(0, int(ItemKind::RubberDuck)));
		};
		// Meubles TV et tables de réunion : la télévision est posée sur son emplacement, le combiné
		// filaire sur la table une fois sur deux. Le reste de leur butin vient des compartiments.
		Dice bonus(m_seed * 0x9e3779b97f4a7c15ull + uint64_t(m_level.map) * 0xbf58476d1ce4e5b9ull + 0x94d049bb133111ebull);
		const auto socket_point = [&](const PropSpawn &p, int prop, const PropSocket &s, ItemKind kind) {
			LootSpawn l;
			l.kind = kind;
			l.half = ItemDef(kind).half;
			l.center = p.Point(s.local) + math::FVector3{0.f, l.half.y + 0.012f, 0.f};
			l.yaw = p.Yaw();
			l.room = p.room;
			l.socketProp = int16_t(prop);
			l.id = uint16_t(m_level.loots.size() + 1);
			return l;
		};
		for (size_t pi = 0; pi < m_level.props.size(); ++pi) {
			const PropSpawn &p = m_level.props[pi];
			if (p.room < 0 || p.room == m_bay || IsPassage(p.room) || m_level.rooms[size_t(p.room)].annex != 0)
				continue;
			if (p.kind == PK::TVStand) {
				if (const PropSocket *top = FindSocket(p.kind, "sock_tv_top")) {
					LootSpawn l = socket_point(p, int(pi), *top, ItemKind::Television);
					l.plugged = true;
					m_level.loots.push_back(l);
				}
			} else if (p.kind == PK::ConferenceTable || p.kind == PK::MeetingTable) {
				if (const PropSocket *phone = FindSocket(p.kind, "sock_phone"); phone && bonus.Chance(0.4f))
					m_level.loots.push_back(socket_point(p, int(pi), *phone, ItemKind::CordedPhone));
				if (const PropSocket *notes = FindSocket(p.kind, "sock_notes"); notes && bonus.Chance(0.35f))
					m_level.loots.push_back(socket_point(p, int(pi), *notes, ItemKind::Paper));
			}
		}
		// Une caisse à outils portative près de l'établi du quai (elle se remplit au déploiement).
		for (const PropSpawn &p : m_level.props)
			if (p.kind == PK::Workbench && p.room == m_bay) {
				LootSpawn l;
				l.kind = ItemKind::ToolChest;
				l.half = ItemDef(l.kind).half;
				l.center = p.Point({-0.55f, PropDef(p.kind).surface + l.half.y + 0.012f, 0.12f});
				l.yaw = p.Yaw();
				l.room = p.room;
				l.id = uint16_t(m_level.loots.size() + 1);
				m_level.loots.push_back(l);
				break;
			}
		// Les compartiments accessibles reçoivent des objets tirés de la table de butin de leur meuble,
		// répartis entre les pièces pour rester lisibles et ne pas surcharger les niveaux.
		std::vector<int> stowed(m_level.rooms.size(), 0);
		size_t contextual = 0;
		const size_t contextualGoal = std::max<size_t>(6, size_t(m_theme.loot / 4));
		for (size_t pi = 0; pi < m_level.props.size() && contextual < contextualGoal; ++pi) {
			const PropSpawn &prop = m_level.props[pi];
			const auto shapes = CompartmentsOf(prop.kind);
			if (shapes.empty() || prop.room < 0 || prop.system >= 0 || IsPassage(prop.room) || prop.room == m_bay || m_level.rooms[size_t(prop.room)].annex != 0)
				continue;
			const LootContext context = LootContextOf(prop.kind);
			if (context == LootContext::General)
				continue;
			const math::FVector3 before = prop.Point({0.f, 0.f, PropDef(prop.kind).size.z * 0.5f + 0.45f}), near = m_level.nav.Nearest(before, 1.f);
			if (!m_level.nav.Walkable(near) || std::hypot(near.x - before.x, near.z - before.z) > 0.6f || std::abs(near.y - before.y) > 0.5f)
				continue; // on ne peut pas se tenir devant
			const float chance = prop.kind == PK::Bookshelf || prop.kind == PK::ShopShelf ? 0.6f : 0.72f;
			for (size_t k = 0; k < shapes.size() && contextual < contextualGoal; ++k) {
				if (stowed[size_t(prop.room)] >= 2 || !bonus.Chance(chance))
					continue;
				const Compartment &c = shapes[k];
				ItemKind chosen = ItemKind::Count;
				for (int tries = 0; tries < 24 && chosen == ItemKind::Count; ++tries) {
					const ItemKind candidate = SampleLoot(m_level.map, context, bonus, m_level.rooms[size_t(prop.room)].kind);
					// Les outils de réparation restent sur le quai : les autres meubles n'en cachent pas.
					if (IsTool(candidate) || candidate == ItemKind::Count || candidate == ItemKind::Television)
						continue;
					if (FitsIn(c, ItemDef(candidate).half))
						chosen = candidate;
				}
				if (chosen == ItemKind::Count)
					continue;
				LootSpawn l;
				l.kind = chosen;
				l.half = ItemDef(chosen).half;
				l.center = prop.Point(c.inside);
				l.room = prop.room;
				l.container = int16_t(pi);
				l.compartment = uint8_t(k);
				l.id = uint16_t(m_level.loots.size() + 1);
				m_level.loots.push_back(l);
				++stowed[size_t(prop.room)];
				++contextual;
			}
		}
		std::vector<int> order(spots.size());
		std::iota(order.begin(), order.end(), 0);
		for (size_t i = order.size(); i > 1; --i)
			std::swap(order[i - 1], order[size_t(m_dice.Int(0, int(i) - 1))]);
		// Derrière une panne : la récompense de qui l'a réparée. Elle ne compte pas dans l'objectif.
		std::map<uint16_t, int> prizes;
		for (const int k : order)
			if (const size_t room = size_t(spots[size_t(k)].room); m_level.rooms[room].annex != 0 && perRoom[room] < 2 && prizes[m_level.rooms[room].annex] < (int(room) == m_safe ? 2 : 4))
				prizes[m_level.rooms[room].annex] += place(spots[size_t(k)], pick(true));
		for (int i = 0; i < int(m_level.rooms.size()); ++i) // jamais une réparation pour rien
			if (const uint16_t annex = m_level.rooms[size_t(i)].annex; annex != 0 && !IsPassage(i))
				for (int tries = 0; prizes[annex] == 0 && tries < 80; ++tries) {
					const Rect f = Floor(i);
					const math::FVector3 at{m_fate.Range(f.x0 + 0.5f, f.x1 - 0.5f), m_level.rooms[size_t(i)].box.min.y, m_fate.Range(f.z0 + 0.5f, f.z1 - 0.5f)};
					prizes[annex] += place({at, i, 0.f, false, 2.f}, tries < 40 ? ItemKind::Safe : ItemKind::Jewels);
				}
		const int extra = int(contextual) + std::accumulate(prizes.begin(), prizes.end(), 0, [](int sum, const auto &p) { return sum + p.second; });
		// D'abord les pièces murées, puis le reste, au plus trois objets par pièce.
		for (const int k : order)
			if (m_level.rooms[size_t(spots[size_t(k)].room)].treasure && perRoom[size_t(spots[size_t(k)].room)] < 2)
				(void)place(spots[size_t(k)], pick(true));
		for (const int cap : {1, 2, 3})
			for (const int k : order) {
				if (int(m_level.loots.size()) >= m_theme.loot + extra)
					return;
				const Spot &s = spots[size_t(k)];
				if (m_level.rooms[size_t(s.room)].annex == 0 && perRoom[size_t(s.room)] < cap && (s.shelf || cap > 1))
					(void)place(s, pick(false));
			}
	}

	/// Grandes cartes : points d'extraction secondaires, dont certains sont des zones sûres.
	void ExtraExtractions() {
		int want = m_size == MapSize::Large ? 2 : m_size == MapSize::Medium ? 1 : 0;
		want += m_campaignLevel / 2;
		want = std::min(want, 4);
		if (want <= 0)
			return;
		Dice dice(m_seed * 0x9e3779b97f4a7c15ull + uint64_t(m_level.map) * 0x45d9f3bull + 0xE87Aull);
		std::vector<int> order;
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &r = m_level.rooms[size_t(i)];
			if (r.annex != 0 || r.treasure || r.outdoor || IsPassage(i) || r.Area() < 11.f || r.kind == RK::Server || r.kind == RK::Cryo)
				continue;
			order.push_back(i);
		}
		for (size_t i = order.size(); i > 1; --i)
			std::swap(order[i - 1], order[size_t(dice.Int(0, int(i - 1)))]);
		int added = 0;
		for (const int room : order) {
			if (added >= want)
				break;
			const Rect f = Floor(room);
			const float y = m_level.rooms[size_t(room)].box.min.y;
			const math::FVector3 c = m_level.nav.Nearest({(f.x0 + f.x1) * 0.5f, y, (f.z0 + f.z1) * 0.5f}, 2.f);
			if (!m_level.nav.Walkable(c) || std::abs(c.y - y) > 0.5f || math::FVector3{c.x - m_level.extractionCenter.x, 0.f, c.z - m_level.extractionCenter.z}.Length() < 9.f)
				continue;
			bool far = true;
			for (const ExtractionPoint &e : m_level.extraExtractions)
				far = far && math::FVector3{c.x - e.center.x, 0.f, c.z - e.center.z}.Length() > 9.f;
			if (!far)
				continue;
			ExtractionPoint pt;
			pt.center = c;
			pt.half = {1.5f, 0.5f, 1.5f};
			pt.safe = added % 2 == 0; // le premier point secondaire est un refuge, le suivant non
			pt.console = c;
			for (const math::FVector3 &off : {math::FVector3{1.05f, 0.f, 0.f}, math::FVector3{-1.05f, 0.f, 0.f}, math::FVector3{0.f, 0.f, 1.05f}, math::FVector3{0.f, 0.f, -1.05f}}) {
				const math::FVector3 probe = c + off;
				if (m_level.nav.Walkable(probe) && std::abs(m_level.nav.Nearest(probe, 0.4f).y - y) < 0.5f) {
					pt.console = probe;
					break;
				}
			}
			m_level.extraExtractions.push_back(pt);
			++added;
		}
	}

	int CollectibleCount() const noexcept {
		int n = 0;
		for (const LootSpawn &l : m_level.loots)
			n += ItemDef(l.kind).baseValue > 0 ? 1 : 0;
		return n;
	}

	/// Complète la carte pour atteindre la moyenne de 20 objets par manche (campagne).
	void TopUpLoot() {
		if (m_rounds <= 0)
			return;
		const int target = m_rounds * 20;
		int have = CollectibleCount();
		if (have >= target)
			return;
		Dice dice(uint64_t(m_seed) * uint64_t{0xd6e8feb86659fd93u} + uint64_t(m_level.map) * uint64_t{0x9e3779b9u} + uint64_t(m_rounds) * 97u + uint64_t{0x707570u});
		struct Spot {
			int room;
			math::FVector3 at;
			float yaw = 0.f;
			float width = 2.f;
			bool surface = false;
		};
		std::vector<Spot> surfaces, floors;
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &r = m_level.rooms[size_t(i)];
			if (IsPassage(i))
				continue; // le quai et les passages restent dégagés : on y circule et on y extrait
			const Rect f = Floor(i);
			const float cx = (f.x0 + f.x1) * 0.5f, cz = (f.z0 + f.z1) * 0.5f;
			// D'abord les surfaces des meubles : hors du passage des créatures, donc sans bruit parasite.
			for (const PropSpawn &p : m_level.props) {
				if (p.room != i || p.system >= 0)
					continue;
				const PropDefinition &def = PropDef(p.kind);
				if (def.surface > 0.f && def.surface < 1.35f)
					surfaces.push_back({i, p.position + math::FVector3{0.f, def.surface, 0.f}, p.Yaw(), std::min(def.size.x, def.size.z), true});
			}
			// Le sol, à l'écart du centre de la pièce et des portes que les rondes traversent.
			for (float x = f.x0 + 0.7f; x <= f.x1 - 0.7f; x += 1.1f)
				for (float z = f.z0 + 0.7f; z <= f.z1 - 0.7f; z += 1.1f) {
					if (std::hypot(x - cx, z - cz) < 1.15f)
						continue;
					floors.push_back({i, math::FVector3{x, r.box.min.y, z}});
				}
		}
		const auto shuffle = [&](std::vector<Spot> &list) {
			for (size_t i = list.size(); i > 1; --i)
				std::swap(list[i - 1], list[size_t(dice.Int(0, int(i - 1)))]);
		};
		// Les surfaces sont mélangées par pièce pour ne pas tout concentrer au même endroit.
		for (size_t si = floors.size(); si > 0; --si) {
			const Spot &s = floors[si - 1];
			bool nearDoor = false;
			for (const Door &d : m_level.doors)
				if (std::hypot(s.at.x - d.center.x, s.at.z - d.center.z) < 1.15f && std::abs(s.at.y - d.center.y) < 1.1f) {
					nearDoor = true;
					break;
				}
			if (nearDoor) {
				floors[si - 1] = floors.back();
				floors.pop_back();
			}
		}
		shuffle(surfaces);
		shuffle(floors);
		std::vector<ItemKind> extras;
		for (int k = 0; k < int(ItemKind::RubberDuck); ++k)
			if (ItemDef(ItemKind(k)).baseValue > 0)
				extras.push_back(ItemKind(k));
		std::vector<int> perRoom(m_level.rooms.size(), 0);
		std::vector<bool> usedFloor(floors.size(), false);
		const auto tryPlace = [&](const Spot &s, bool surface) -> bool {
			const ItemKind kind = dice.Chance(0.35f) ? NewCurioForMap(m_level.map, dice) : (dice.Chance(0.55f) && !m_theme.treasure.empty() ? dice.Pick(m_theme.treasure) : dice.Pick(extras));
			const ItemDefinition &def = ItemDef(kind);
			if (def.baseValue == 0)
				return false;
			LootSpawn l;
			l.kind = kind;
			l.half = def.half;
			if (surface) {
				if (2.f * std::min(l.half.x, l.half.z) > s.width + 0.02f)
					return false;
				l.yaw = s.yaw;
			} else {
				l.yaw = dice.Range(0.f, 6.f);
			}
			l.center = s.at + math::FVector3{0.f, l.half.y + 0.012f, 0.f};
			l.room = s.room;
			const math::FAABB box{l.center - l.half, l.center + l.half};
			const auto hits = [&](const math::FAABB &o) {
				return box.min.x < o.max.x + 0.05f && o.min.x < box.max.x + 0.05f && box.min.y < o.max.y && o.min.y < box.max.y && box.min.z < o.max.z + 0.05f && o.min.z < box.max.z + 0.05f;
			};
			for (const LootSpawn &o : m_level.loots)
				if (hits({o.center - o.half, o.center + o.half}))
					return false;
			for (const PropSpawn &p : m_level.props)
				if (p.room == s.room)
					for (const math::FAABB &b : PropBoxes(p))
						if (hits(b))
							return false;
			const math::FVector3 base{s.at.x, m_level.rooms[size_t(s.room)].box.min.y, s.at.z}, near = m_level.nav.Nearest(base, 1.5f);
			if (!m_level.nav.Walkable(near) || std::hypot(near.x - base.x, near.z - base.z) > 1.2f || std::abs(near.y - base.y) > 0.5f)
				return false;
			l.id = uint16_t(m_level.loots.size() + 1);
			m_level.loots.push_back(l);
			++have;
			++perRoom[size_t(s.room)];
			return true;
		};
		// Priorité aux meubles (deux par pièce au plus), puis au sol par vagues croissantes.
		for (const Spot &s : surfaces) {
			if (have >= target)
				break;
			if (perRoom[size_t(s.room)] < 2)
				(void)tryPlace(s, true);
		}
		for (const int cap : {2, 4, 8, 999}) {
			for (size_t si = 0; si < floors.size() && have < target; ++si) {
				if (usedFloor[si] || perRoom[size_t(floors[si].room)] >= cap)
					continue;
				usedFloor[si] = true;
				(void)tryPlace(floors[si], false);
			}
			if (have >= target)
				break;
		}
		if (have < target) // dernier recours : les surfaces restantes, même au-delà de deux par pièce
			for (const Spot &s : surfaces)
				if (have < target)
					(void)tryPlace(s, true);
	}

	/// Plateforme de récupération, derrière le camion, et son pupitre.
	void Truck() {
		const Rect f = Floor(m_bay);
		m_level.extractionCenter = m_level.cartPosition = {f.x1 - 3.f, 0.f, (f.z0 + f.z1) * 0.5f};
		m_level.extractionHalf = {1.7f, 0.5f, 2.2f};
		PlaceConsole(m_level);
	}

	void Spawns() {
		const Rect f = Floor(m_bay);
		const float cz = (f.z0 + f.z1) * 0.5f;
		for (int i = 0; i < int(kMaxSquad); ++i)
			m_level.playerSpawns.push_back({f.x1 - 0.9f - 1.0f * float(i % 4), 0.f, i < 4 ? cz - 2.9f : cz + 2.9f});
		// Créatures : loin du quai (chemin réel), une par pièce.
		std::vector<std::pair<float, math::FVector3>> far;
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			const Room &room = m_level.rooms[size_t(i)];
			if (room.kind == RK::Bay || room.kind == RK::Stairs || room.treasure || room.annex != 0)
				continue;
			const math::FVector3 at = m_level.nav.Nearest({(room.box.min.x + room.box.max.x) * 0.5f, room.box.min.y, (room.box.min.z + room.box.max.z) * 0.5f}, 6.f);
			if (!m_level.nav.Walkable(at))
				continue;
			const float d = m_level.nav.PathLength(BaySpot(), at);
			if (d > 16.f)
				far.push_back({d, at});
			if (room.outdoor && d > 10.f)
				m_level.outdoorEnemySpawns.push_back(at);
		}
		std::sort(far.begin(), far.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
		for (const auto &[d, at] : far)
			m_level.enemySpawns.push_back(at);
	}

	// ── Encombrement ───────────────────────────────────────────────────────

	/// Ajoute un meuble déplaçable dans un bâtiment déjà réglé, sans rien traverser ni couper aucune
	/// pièce. `barring` : porte qu'il condamne volontairement.
	bool Add(PK kind, const math::FVector3 &at, int quarter, float lean, int room, const Door *barring = nullptr) {
		PropSpawn p;
		p.kind = kind;
		p.position = at;
		p.quarter = uint8_t(quarter & 3);
		p.lean = lean;
		p.room = room;
		const math::FVector3 h = p.Half();
		const math::FAABB box{at + math::FVector3{-h.x, 0.005f, -h.z}, at + math::FVector3{h.x, 2.f * h.y, h.z}};
		const Rect r{box.min.x, box.min.z, box.max.x, box.max.z}, f = Floor(room);
		if (r.x0 < f.x0 + kWall || r.z0 < f.z0 + kWall || r.x1 > f.x1 - kWall || r.z1 > f.z1 - kWall)
			return false;
		const math::FAABB roomy{box.min - math::FVector3{0.03f, 0.f, 0.03f}, box.max + math::FVector3{0.03f, 0.f, 0.03f}};
		for (const PropSpawn &o : m_level.props)
			if (std::abs(o.position.x - at.x) < 5.f && std::abs(o.position.z - at.z) < 5.f)
				for (const math::FAABB &b : PropBoxes(o))
					if (b.Intersects(roomy))
						return false;
		for (const LootSpawn &l : m_level.loots) { // un objet, ou la porte du meuble qui le cache, reste accessible
			const math::FVector3 to = l.center - at;
			if (roomy.Intersects({l.center - l.half, l.center + l.half}) || (std::abs(to.y) < 2.f && std::hypot(to.x, to.z) < (l.container >= 0 ? 1.4f : 0.9f)))
				return false;
		}
		for (const Door &d : m_level.doors)
			if (&d != barring && SweepsOver(d, roomy))
				return false;
		for (const PropSpawn &o : m_level.props) // la place de celui qui répare
			if (o.system >= 0 && o.room == room && o.Point({0.f, 0.f, PropDef(o.kind).size.z * 0.5f + 0.5f}).Distance(at) < 1.1f)
				return false;
		for (const Opening &o : m_openings) {
			const math::FVector3 c = o.alongX ? math::FVector3{o.Middle(), 0.f, o.line} : math::FVector3{o.line, 0.f, o.Middle()};
			const bool own = barring && std::hypot(c.x - barring->center.x, c.z - barring->center.z) < 0.1f;
			if (!own && (o.a == room || o.b == room) && std::hypot(c.x - at.x, c.z - at.z) < (o.to - o.from) * 0.5f + 0.9f)
				return false;
		}
		for (const auto *spawns : {&m_level.playerSpawns, &m_level.enemySpawns})
			for (const math::FVector3 &s : *spawns)
				if (std::abs(s.y - at.y) < 1.f && std::hypot(s.x - at.x, s.z - at.z) < 1.3f)
					return false;
		// Rien d'autre que sa propre place ne doit devenir inaccessible.
		const auto cut = [&](bool digging) { return m_level.nav.CountOpen(digging) - m_level.nav.CountReachable(BaySpot(), digging); };
		const int apart = barring ? cut(false) : 0, buried = barring ? cut(true) : 0;
		constexpr float kAround = 3.f;
		const std::vector<int> zones = barring ? std::vector<int>{} : m_level.nav.Regions(at, kAround);
		m_level.props.push_back(p);
		SettleProp(m_level, m_level.props.size() - 1);
		if (barring)
			m_level.nav.SetBarred(barring->id, true);
		if (barring ? cut(false) <= apart && cut(true) <= buried : StillWhole(zones, m_level.nav.Regions(at, kAround)))
			return true;
		LiftProp(m_level, m_level.props.size() - 1);
		m_level.props.pop_back();
		m_level.nav.Unseal();
		if (barring)
			m_level.nav.SetBarred(barring->id, false);
		return false;
	}

	/// Chaque zone d'avant l'est-elle restée, à ses cellules occupées près ? Un carton se contourne de tout
	/// près : inutile de reparcourir le bâtiment.
	[[nodiscard]] static bool StillWhole(const std::vector<int> &before, const std::vector<int> &after) {
		if (before.empty() || before.size() != after.size())
			return false;
		std::vector<int> became(before.size() + 1, 0);
		for (size_t i = 0; i < before.size(); ++i) {
			if (before[i] == 0 || after[i] == 0)
				continue;
			int &zone = became[size_t(before[i])];
			if (zone != 0 && zone != after[i])
				return false;
			zone = after[i];
		}
		return true;
	}

	/// Cartons oubliés le long des murs ou empilés, et une ou deux portes que l'on a condamnées de
	/// l'intérieur : il faut faire le tour, et dégager le meuble. Dés à part : le reste n'en dépend pas.
	void Clutter() {
		Dice dice(m_level.seed * 2654435761ull + uint64_t(m_level.map) * 104729ull + 5ull);
		const math::FVector3 carton = PropDef(PK::CardboardBox).size;
		std::vector<size_t> doors(m_level.doors.size());
		std::iota(doors.begin(), doors.end(), size_t(0));
		for (size_t i = doors.size(); i > 1; --i)
			std::swap(doors[i - 1], doors[size_t(dice.Int(0, int(i) - 1))]);
		int barred = dice.Int(0, 2);
		for (const size_t k : doors) {
			if (barred == 0)
				break;
			const Door &d = m_level.doors[k];
			if (d.lock != 0)
				continue;
			const PK kind = dice.Pick(std::vector<PK>{PK::Chair, PK::Crate, PK::Barrel, PK::CardboardBox, PK::OfficeChair});
			const int quarter = d.alongX ? (d.swing > 0 ? 0 : 2) : (d.swing > 0 ? 1 : 3);
			PropSpawn probe;
			probe.kind = kind;
			probe.quarter = uint8_t(quarter);
			const float out = float(d.swing) * (kWall + 0.06f + (d.alongX ? probe.Half().z : probe.Half().x));
			const math::FVector3 at = d.center + (d.alongX ? math::FVector3{0.f, 0.f, out} : math::FVector3{out, 0.f, 0.f});
			const int room = m_level.RoomAt(at + math::FVector3{0.f, 0.1f, 0.f});
			if (room < 0 || IsPassage(room) || m_level.rooms[size_t(room)].treasure || Doors(room) < 2)
				continue;
			const bool stairs = std::ranges::any_of(m_openings, [&](const Opening &o) {
				return (m_level.rooms[size_t(o.a)].kind == RK::Stairs || m_level.rooms[size_t(o.b)].kind == RK::Stairs) && std::abs((o.alongX ? o.Middle() : o.line) - d.center.x) < 0.1f && std::abs((o.alongX ? o.line : o.Middle()) - d.center.z) < 0.1f;
			});
			if (!stairs && Add(kind, at, quarter, 0.f, room, &d))
				--barred;
		}
		for (int i = 0; i < int(m_level.rooms.size()); ++i) {
			int most = 0;
			switch (m_level.rooms[size_t(i)].kind) {
			case RK::Storage: most = 5; break;
			case RK::Archive:
			case RK::Grocery: most = 4; break;
			case RK::Shop:
			case RK::Clothing:
			case RK::Workshop:
			case RK::Office:
			case RK::OpenSpace: most = 2; break;
			case RK::Living:
			case RK::Bedroom:
			case RK::Control: most = 1; break;
			default: break;
			}
			const Rect f = Floor(i);
			const float y = m_level.rooms[size_t(i)].box.min.y;
			for (int n = dice.Int(most / 2, most), tries = 0; n > 0 && tries < 14; ++tries) {
				const int side = dice.Int(0, 3);
				const bool alongX = side < 2;
				const float in = kWall + 0.05f + carton.z * 0.5f, along = alongX ? dice.Range(f.x0 + 0.5f, f.x1 - 0.5f) : dice.Range(f.z0 + 0.5f, f.z1 - 0.5f);
				const math::FVector3 at = side == 0 ? math::FVector3{along, y, f.z0 + in} : side == 1 ? math::FVector3{along, y, f.z1 - in} : side == 2 ? math::FVector3{f.x0 + in, y, along} : math::FVector3{f.x1 - in, y, along};
				const int quarter = side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3;
				if (!Add(PK::CardboardBox, at, quarter, dice.Range(-0.08f, 0.08f), i))
					continue;
				--n;
				if (dice.Chance(0.4f))
					(void)Add(PK::CardboardBox, at + math::FVector3{0.f, carton.y, 0.f}, quarter, dice.Range(-0.14f, 0.14f), i);
			}
		}
		for (size_t k = 0, count = m_level.props.size(); k < count; ++k) {
			const PropSpawn p = m_level.props[k];
			if (p.kind == PK::Crate && p.room >= 0 && p.room != m_bay && dice.Chance(0.25f))
				(void)Add(PK::CardboardBox, p.position + math::FVector3{dice.Range(-0.15f, 0.15f), PropDef(p.kind).size.y, dice.Range(-0.15f, 0.15f)}, dice.Int(0, 3), dice.Range(-0.1f, 0.1f), p.room);
		}
	}

	Theme m_theme;
	MapSize m_size = MapSize::Small;
	int m_campaignLevel = 0;
	int m_rounds = 0;
	int m_storeys = 2;
	uint64_t m_seed = 0;
	Dice m_dice;
	Dice m_fate; ///< dés des installations en panne
	LevelData m_level;
	float m_pitch = 3.f;
	int m_bay = 0;
	int m_shaft = -1, m_pit = -1, m_vault = -1; ///< monte-charge : gaine en haut et en bas, pièce desservie
	int m_sunk = -1, m_basin = -1;				///< escalier noyé, première salle du bas
	int m_safe = -1;							///< pièce fermée par la porte de sécurité
	int m_grass = -1, m_parking = -1, m_road = -1, m_moat = -1; ///< pièces extérieures
	std::vector<std::vector<int>> m_annexBuildings; ///< bâtiments annexes de l'université
	std::map<int, std::vector<Rect>> m_reserved; ///< places prises avant le mobilier, par pièce
	RK m_lastKind = RK::Count;
	std::vector<int> m_halls, m_stairRooms;
	std::vector<std::vector<int>> m_front; ///< pièces donnant sur le hall, par étage
	std::vector<Rect> m_stairs;
	std::vector<std::pair<int, Rect>> m_voids;
	std::vector<Opening> m_openings;
	std::vector<bool> m_cut; ///< une entrée par pièce déjà murée
	std::vector<Flight> m_flights;
	std::vector<Rect> m_keep, m_taken; ///< pièce en cours : passages à laisser libres, places prises
};

} // namespace

void DecorateUnique(LevelData &level, MapId map, uint64_t seed) {
	const auto &list = UniqueDecorFor(map);
	if (list.empty())
		return;
	Dice dice(seed * 0x9e3779b97f4a7c15ull + uint64_t(map) * 0x517cc1b727220a95ull + 0xD3C0ull);
	// Pour les cartes dessinées (dépôt), on connaît déjà les pièces ; pour les bâtiments assemblés,
	// cette passe suit le mobilier et précède la navigation.
	for (size_t ri = 0; ri < level.rooms.size() && ri < 80; ++ri) {
		const Room &room = level.rooms[ri];
		if (RoomName(room.kind) == std::string_view("bay") || RoomName(room.kind) == std::string_view("stairs") || RoomName(room.kind) == std::string_view("lift"))
			continue;
		if (room.outdoor || room.storey < 0)
			continue;
		const math::FAABB box = room.box;
		const float y0 = box.min.y;
		const float cx = (box.min.x + box.max.x) * 0.5f, cz = (box.min.z + box.max.z) * 0.5f;
		const float wx = box.max.x - box.min.x, wz = box.max.z - box.min.z;
		int placed = 0;
		for (const UniqueDecorEntry &e : list) {
			if (placed >= 2)
				break;
			if (!dice.Chance(0.22f))
				continue;
			const PropDefinition &def = PropDef(e.kind);
			if (e.place == DecorPlacement::Solid) {
				// Grand meuble scellé : contre un mur, à l'écart des portes et des autres meubles.
				if (std::min(wx, wz) < 4.5f || room.Area() < 12.f)
					continue;
				bool done = false;
				for (int tries = 0; tries < 16 && !done; ++tries) {
					const int side = dice.Int(0, 3);
					const bool alongX = side < 2;
					const float w = alongX ? def.size.x : def.size.z, d = alongX ? def.size.z : def.size.x;
					const float span = alongX ? wx : wz;
					if (span < w + 0.8f)
						continue;
					const float along = alongX ? dice.Range(box.min.x + w * 0.5f + 0.35f, box.max.x - w * 0.5f - 0.35f) : dice.Range(box.min.z + w * 0.5f + 0.35f, box.max.z - w * 0.5f - 0.35f);
					const float off = d * 0.5f + 0.17f;
					const math::FVector3 at = side == 0 ? math::FVector3{along, y0, box.min.z + off} : side == 1 ? math::FVector3{along, y0, box.max.z - off}
											: side == 2 ? math::FVector3{box.min.x + off, y0, along} : math::FVector3{box.max.x - off, y0, along};
					const math::FAABB probe{at - math::FVector3{w * 0.5f, 0.1f, (alongX ? d : w) * 0.5f}, at + math::FVector3{w * 0.5f, def.size.y, (alongX ? d : w) * 0.5f}};
					bool blocked = false;
					for (const PropSpawn &p : level.props)
						for (const math::FAABB &b : PropBoxes(p))
							if (b.min.x - 0.22f < probe.max.x && probe.min.x < b.max.x + 0.22f && b.min.y - 0.22f < probe.max.y && probe.min.y < b.max.y + 0.22f &&
								b.min.z - 0.22f < probe.max.z && probe.min.z < b.max.z + 0.22f) {
								blocked = true;
								break;
							}
					for (const Door &dr : level.doors)
						if (dr.center.Distance(at) < 2.2f) {
							blocked = true;
							break;
						}
					for (const Rubble &rb : level.rubble)
						if (rb.center.Distance(at) < 2.0f) {
							blocked = true;
							break;
						}
					if (blocked)
						continue;
					PropSpawn p;
					p.kind = e.kind;
					p.position = at;
					p.quarter = uint8_t(side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3);
					p.room = int(ri);
					level.props.push_back(p);
					done = true;
				}
				if (done)
					++placed;
			} else if (e.place == DecorPlacement::Wall) {
				const float half = def.size.x * 0.5f + 0.08f;
				const int side = dice.Int(0, 3);
				const bool alongX = side < 2;
				const float span = alongX ? wx : wz;
				if (span < def.size.x + 0.4f)
					continue;
				const float along = alongX ? dice.Range(box.min.x + half + 0.15f, box.max.x - half - 0.15f) : dice.Range(box.min.z + half + 0.15f, box.max.z - half - 0.15f);
				const float off = def.size.z * 0.5f + 0.165f;
				const float bottom = def.size.y > 1.5f ? 0.35f : std::clamp(1.55f - def.size.y * 0.5f, 0.55f, 1.6f);
				PropSpawn p;
				p.kind = e.kind;
				p.position = side == 0 ? math::FVector3{along, y0 + bottom, box.min.z + off} : side == 1 ? math::FVector3{along, y0 + bottom, box.max.z - off}
							 : side == 2 ? math::FVector3{box.min.x + off, y0 + bottom, along} : math::FVector3{box.max.x - off, y0 + bottom, along};
				p.quarter = uint8_t(side == 0 ? 0 : side == 1 ? 2 : side == 2 ? 1 : 3);
				p.room = int(ri);
				level.props.push_back(p);
				++placed;
			} else if (e.place == DecorPlacement::Ceiling) {
				if (room.Area() < 10.f)
					continue;
				PropSpawn p;
				p.kind = e.kind;
				p.position = {cx, box.max.y - def.size.y - 0.02f, cz};
				p.room = int(ri);
				level.props.push_back(p);
				++placed;
			} else {
				const float rx = std::max(0.f, wx * 0.5f - def.size.x * 0.5f - 0.4f), rz = std::max(0.f, wz * 0.5f - def.size.z * 0.5f - 0.4f);
				PropSpawn p;
				p.kind = e.kind;
				p.position = {cx + dice.Range(-rx, rx), y0 + 0.014f, cz + dice.Range(-rz, rz)};
				p.quarter = uint8_t(dice.Int(0, 3));
				p.room = int(ri);
				level.props.push_back(p);
				++placed;
			}
		}
	}
}

LevelData AssembleBuilding(MapId map, uint64_t seed, MapSize size, int campaignLevel, int rounds) { return Builder(map, seed, size, campaignLevel, rounds).Build(); }

} // namespace mute
