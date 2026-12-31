// Définitions de mute/core/props.hpp
#include "mute/core/props.hpp"

#include <algorithm>
#include <array>

namespace mute {

namespace {

using K = PropKind;

constexpr float kDeskUnder = 0.72f; ///< dessous de plateau : un robot replié (0,68 m) y tient

// L'ordre suit PropKind (vérifié à la compilation).
constexpr std::array<PropDefinition, size_t(K::Count)> kProps = {{
	{K::Desk, "desk", {1.5f, 0.78f, 0.75f}, kDeskUnder, 0.78f, 0.f, true, 35.f},
	{K::OfficeChair, "office_chair", {0.6f, 1.05f, 0.6f}, 0.f, 0.f, 0.f, true, 9.f, true},
	{K::MeetingTable, "meeting_table", {2.6f, 0.78f, 1.2f}, kDeskUnder, 0.78f, 0.f, true, 55.f},
	{K::DiningTable, "dining_table", {1.6f, 0.78f, 0.95f}, kDeskUnder, 0.78f, 0.f, true, 30.f},
	{K::Chair, "chair", {0.46f, 0.92f, 0.5f}, 0.f, 0.f, 0.f, true, 5.f},
	{K::Bed, "bed", {1.5f, 0.95f, 2.05f}, 0.f, 0.52f, 0.f, true, 50.f},
	{K::Sofa, "sofa", {2.0f, 0.82f, 0.9f}, 0.f, 0.f, 0.f, true, 45.f},
	{K::Wardrobe, "wardrobe", {1.2f, 2.05f, 0.6f}, 0.f, 0.f, 0.f, true, 60.f},
	{K::Fridge, "fridge", {0.7f, 1.8f, 0.7f}, 0.f, 0.f, 0.f, true, 55.f},
	{K::KitchenCounter, "kitchen_counter", {1.8f, 0.92f, 0.62f}, 0.f, 0.92f, 0.f, true},
	{K::Bookshelf, "bookshelf", {1.0f, 2.0f, 0.36f}, 0.f, 0.f, 0.f, true, 40.f},
	{K::FilingCabinet, "filing_cabinet", {0.5f, 1.3f, 0.6f}, 0.f, 1.3f, 0.f, true, 40.f},
	{K::Locker, "locker", {0.95f, 1.9f, 0.5f}, 0.f, 0.f, 0.f, true, 45.f},
	{K::ShopShelf, "shop_shelf", {2.0f, 1.5f, 0.6f}, kDeskUnder, 0.78f, 0.f, true, 45.f},
	{K::ShopCounter, "shop_counter", {2.0f, 1.0f, 0.75f}, kDeskUnder, 1.0f, 0.f, true},
	{K::Mannequin, "mannequin", {0.5f, 1.82f, 0.4f}, 0.f, 0.f, 0.f, true, 8.f},
	{K::ClothesRack, "clothes_rack", {1.5f, 1.5f, 0.55f}, 0.f, 0.f, 0.f, true, 14.f, true},
	{K::Bench, "bench", {1.8f, 0.46f, 0.5f}, 0.f, 0.46f, 0.f, true, 20.f},
	{K::Planter, "planter", {1.1f, 1.7f, 1.1f}, 0.f, 0.f, 0.f, true, 60.f},
	{K::VendingMachine, "vending_machine", {0.95f, 1.85f, 0.8f}, 0.f, 0.f, 46.f, true},
	{K::TrashBin, "trash_bin", {0.45f, 0.8f, 0.45f}, 0.f, 0.f, 0.f, true, 6.f},
	{K::Crate, "crate", {1.0f, 0.95f, 1.0f}, 0.f, 0.95f, 0.f, true, 25.f},
	{K::Pallet, "pallet", {1.2f, 0.16f, 1.0f}, 0.f, 0.16f, 0.f, true, 15.f},
	{K::Barrel, "barrel", {0.6f, 0.9f, 0.6f}, 0.f, 0.9f, 0.f, true, 30.f},
	{K::Turbine, "turbine", {2.6f, 2.3f, 6.0f}, 0.f, 0.f, 60.f, true},
	{K::Generator, "generator", {2.0f, 1.6f, 1.2f}, 0.f, 0.f, 58.f, true},
	{K::ControlPanel, "control_panel", {1.9f, 1.15f, 0.8f}, kDeskUnder, 0.f, 0.f, true},
	{K::ElectricCabinet, "electric_cabinet", {1.0f, 2.05f, 0.5f}, 0.f, 0.f, 44.f, true},
	{K::Tank, "tank", {2.0f, 2.7f, 2.0f}, 0.f, 0.f, 0.f, true},
	{K::Pump, "pump", {1.2f, 1.1f, 0.9f}, 0.f, 0.f, 56.f, true},
	{K::LabBench, "lab_bench", {2.0f, 0.92f, 0.8f}, kDeskUnder, 0.92f, 0.f, true},
	{K::ServerRack, "server_rack", {0.6f, 2.0f, 1.0f}, 0.f, 0.f, 48.f, true},
	{K::CryoPod, "cryo_pod", {1.0f, 2.2f, 1.0f}, 0.f, 0.f, 0.f, true},
	{K::Pedestal, "pedestal", {0.6f, 1.0f, 0.6f}, 0.f, 1.0f, 0.f, true, 40.f},
	{K::Showcase, "showcase", {1.3f, 0.95f, 0.75f}, 0.f, 0.95f, 0.f, true, 45.f},
	{K::StoneStatue, "stone_statue", {1.0f, 2.5f, 1.0f}, 0.f, 0.f, 0.f, true},
	{K::WallPainting, "wall_painting", {1.4f, 1.0f, 0.08f}, 0.f, 0.f, 0.f, false},
	{K::Workbench, "workbench", {2.0f, 0.88f, 0.8f}, kDeskUnder, 0.88f, 0.f, true, 50.f},
	{K::Basin, "basin", {4.0f, 0.9f, 6.0f}, 0.f, 0.f, 0.f, true},
	{K::PipeRack, "pipe_rack", {2.4f, 1.9f, 0.6f}, 0.f, 0.f, 0.f, true},
	{K::Toilet, "toilet", {0.45f, 0.8f, 0.7f}, 0.f, 0.f, 0.f, true},
	{K::Sink, "sink", {0.65f, 0.9f, 0.5f}, 0.f, 0.f, 0.f, true},
	{K::Television, "television", {1.2f, 1.15f, 0.4f}, 0.f, 0.f, 0.f, true, 25.f},
	{K::Debris, "debris", {1.3f, 0.35f, 1.1f}, 0.f, 0.f, 0.f, false, 35.f},
	{K::CeilingLamp, "ceiling_lamp", {1.25f, 0.1f, 0.3f}, 0.f, 0.f, 0.f, false},
	{K::ExitSign, "exit_sign", {0.5f, 0.22f, 0.08f}, 0.f, 0.f, 0.f, false},
	{K::HangingCables, "hanging_cables", {1.0f, 1.0f, 0.3f}, 0.f, 0.f, 0.f, false},
	{K::Vines, "vines", {1.6f, 2.4f, 0.16f}, 0.f, 0.f, 0.f, false},
	{K::BoardedWindow, "boarded_window", {1.6f, 1.3f, 0.12f}, 0.f, 0.f, 0.f, false},
	{K::Truck, "truck", {2.3f, 2.6f, 4.6f}, 0.f, 0.f, 0.f, true},
	{K::Cart, "cart", {1.1f, 0.9f, 1.7f}, 0.f, 0.f, 0.f, false},
	{K::ShoppingCart, "shopping_cart", {0.6f, 1.0f, 0.95f}, 0.f, 0.f, 0.f, true, 12.f, true},
	{K::Column, "column", {0.6f, 3.0f, 0.6f}, 0.f, 0.f, 0.f, true},
	{K::WallPipe, "wall_pipe", {2.0f, 0.5f, 0.3f}, 0.f, 0.f, 0.f, false},
	{K::Kiosk, "kiosk", {2.2f, 2.3f, 2.2f}, 0.f, 0.f, 0.f, true},
	{K::Dresser, "dresser", {1.1f, 0.95f, 0.55f}, 0.f, 0.95f, 0.f, true, 40.f},
	{K::CardboardBox, "cardboard_box", {0.56f, 0.42f, 0.44f}, 0.f, 0.42f, 0.f, true, 4.f},
	{K::ToolLocker, "tool_locker", {0.95f, 1.8f, 0.45f}, 0.f, 0.f, 0.f, true},
}};

constexpr bool Ordered() {
	for (size_t i = 0; i < kProps.size(); ++i)
		if (kProps[i].kind != K(i))
			return false;
	return true;
}
static_assert(Ordered(), "kProps doit suivre l'ordre de PropKind");

} // namespace

const PropDefinition &PropDef(PropKind kind) noexcept { return kProps[std::min(size_t(kind), kProps.size() - 1)]; }

SurfaceMaterial PropMaterial(PropKind kind) noexcept {
	switch (kind) {
	case K::Bed:
	case K::Sofa:
	case K::ClothesRack:
	case K::OfficeChair: return SurfaceMaterial::Fabric;
	case K::Toilet:
	case K::Sink:
	case K::LabBench: return SurfaceMaterial::Ceramic;
	case K::Mannequin: return SurfaceMaterial::Plastic;
	case K::Showcase: return SurfaceMaterial::Glass;
	case K::Wardrobe:
	case K::KitchenCounter:
	case K::Dresser:
	case K::Desk:
	case K::MeetingTable:
	case K::DiningTable:
	case K::Chair:
	case K::Bookshelf:
	case K::ShopCounter:
	case K::Bench:
	case K::Crate:
	case K::Pallet:
	case K::CardboardBox:
	case K::Workbench:
	case K::Television:
	case K::Kiosk: return SurfaceMaterial::Wood;
	case K::Planter:
	case K::Pedestal:
	case K::StoneStatue:
	case K::Basin:
	case K::Column:
	case K::Debris: return SurfaceMaterial::Concrete;
	default: return SurfaceMaterial::Metal; // machines, casiers, rayonnages
	}
}

std::span<const Compartment> CompartmentsOf(PropKind kind) noexcept {
	using enum LeafMotion;
	constexpr SurfaceMaterial kMetal = SurfaceMaterial::Metal, kWood = SurfaceMaterial::Wood;
	// Les cotes suivent les modèles de tools/make_props.py : façade, volume utile, parois.
	static constexpr Compartment kWardrobe[] = {
		{HingeLeft, {-0.29f, 1.05f, 0.27f}, 0.29f, 0.93f, {-0.29f, 1.14f, -0.02f}, {0.265f, 0.44f, 0.24f}, kWood},
		{HingeRight, {0.29f, 1.05f, 0.27f}, 0.29f, 0.93f, {0.29f, 1.14f, -0.02f}, {0.265f, 0.44f, 0.24f}, kWood},
	};
	static constexpr Compartment kFridge[] = {
		{HingeLeft, {0.f, 0.56f, 0.31f}, 0.33f, 0.51f, {0.f, 0.68f, -0.03f}, {0.29f, 0.37f, 0.25f}, kMetal},
		{HingeLeft, {0.f, 1.42f, 0.31f}, 0.33f, 0.33f, {0.f, 1.42f, -0.03f}, {0.29f, 0.29f, 0.25f}, kMetal},
	};
	static constexpr Compartment kKitchen[] = {
		{HingeLeft, {-0.59f, 0.48f, 0.262f}, 0.285f, 0.38f, {-0.59f, 0.49f, -0.02f}, {0.27f, 0.35f, 0.24f}, kWood},
		{HingeLeft, {0.f, 0.48f, 0.262f}, 0.285f, 0.38f, {0.f, 0.49f, -0.02f}, {0.27f, 0.35f, 0.24f}, kWood},
		{HingeRight, {0.59f, 0.48f, 0.262f}, 0.285f, 0.38f, {0.59f, 0.49f, -0.02f}, {0.27f, 0.35f, 0.24f}, kWood},
	};
	static constexpr Compartment kFiling[] = {
		{Drawer, {0.f, 0.18f, 0.27f}, 0.225f, 0.148f, {0.f, 0.185f, -0.01f}, {0.2f, 0.13f, 0.25f}, kMetal, 0.44f},
		{Drawer, {0.f, 0.49f, 0.27f}, 0.225f, 0.148f, {0.f, 0.495f, -0.01f}, {0.2f, 0.13f, 0.25f}, kMetal, 0.44f},
		{Drawer, {0.f, 0.8f, 0.27f}, 0.225f, 0.148f, {0.f, 0.805f, -0.01f}, {0.2f, 0.13f, 0.25f}, kMetal, 0.44f},
		{Drawer, {0.f, 1.11f, 0.27f}, 0.225f, 0.148f, {0.f, 1.115f, -0.01f}, {0.2f, 0.13f, 0.25f}, kMetal, 0.44f},
	};
	static constexpr Compartment kLocker[] = {
		{HingeLeft, {-0.235f, 0.98f, 0.21f}, 0.225f, 0.9f, {-0.235f, 1.18f, -0.01f}, {0.21f, 0.42f, 0.2f}, kMetal},
		{HingeRight, {0.235f, 0.98f, 0.21f}, 0.225f, 0.9f, {0.235f, 1.18f, -0.01f}, {0.21f, 0.42f, 0.2f}, kMetal},
	};
	static constexpr Compartment kTools[] = {
		{HingeLeft, {-0.235f, 1.32f, 0.2f}, 0.225f, 0.42f, {-0.235f, 1.32f, -0.01f}, {0.205f, 0.38f, 0.18f}, kMetal},
		{HingeRight, {0.235f, 1.32f, 0.2f}, 0.225f, 0.42f, {0.235f, 1.32f, -0.01f}, {0.205f, 0.38f, 0.18f}, kMetal},
		{HingeLeft, {-0.235f, 0.47f, 0.2f}, 0.225f, 0.42f, {-0.235f, 0.47f, -0.01f}, {0.205f, 0.38f, 0.18f}, kMetal},
		{HingeRight, {0.235f, 0.47f, 0.2f}, 0.225f, 0.42f, {0.235f, 0.47f, -0.01f}, {0.205f, 0.38f, 0.18f}, kMetal},
	};
	static constexpr Compartment kElectric[] = {
		{HingeLeft, {-0.2425f, 1.05f, 0.21f}, 0.2425f, 0.93f, {-0.24f, 0.95f, 0.03f}, {0.215f, 0.36f, 0.15f}, kMetal},
		{HingeRight, {0.2425f, 1.05f, 0.21f}, 0.2425f, 0.93f, {0.24f, 0.95f, 0.03f}, {0.215f, 0.36f, 0.15f}, kMetal},
	};
	static constexpr Compartment kShowcase[] = {
		{HingeLeft, {-0.31f, 0.755f, 0.355f}, 0.31f, 0.165f, {-0.31f, 0.755f, 0.f}, {0.29f, 0.165f, 0.31f}, SurfaceMaterial::Glass, 0.f, true},
		{HingeRight, {0.31f, 0.755f, 0.355f}, 0.31f, 0.165f, {0.31f, 0.755f, 0.f}, {0.29f, 0.165f, 0.31f}, SurfaceMaterial::Glass, 0.f, true},
	};
	static constexpr Compartment kDresser[] = {
		{Drawer, {0.f, 0.215f, 0.262f}, 0.49f, 0.13f, {0.f, 0.22f, -0.01f}, {0.45f, 0.12f, 0.23f}, kWood, 0.4f},
		{Drawer, {0.f, 0.485f, 0.262f}, 0.49f, 0.13f, {0.f, 0.49f, -0.01f}, {0.45f, 0.12f, 0.23f}, kWood, 0.4f},
		{Drawer, {0.f, 0.755f, 0.262f}, 0.49f, 0.13f, {0.f, 0.76f, -0.01f}, {0.45f, 0.12f, 0.23f}, kWood, 0.4f},
	};
	static constexpr Compartment kTelevision[] = {
		{HingeLeft, {-0.29f, 0.24f, 0.18f}, 0.29f, 0.18f, {-0.288f, 0.235f, -0.01f}, {0.26f, 0.17f, 0.15f}, kWood},
		{HingeRight, {0.29f, 0.24f, 0.18f}, 0.29f, 0.18f, {0.288f, 0.235f, -0.01f}, {0.26f, 0.17f, 0.15f}, kWood},
	};
	static constexpr Compartment kVending[] = {{HingeLeft, {0.f, 0.96f, 0.345f}, 0.465f, 0.87f, {0.f, 0.44f, 0.02f}, {0.4f, 0.28f, 0.26f}, kMetal}};
	static constexpr Compartment kRack[] = {{HingeLeft, {0.f, 1.f, 0.47f}, 0.28f, 0.95f, {0.f, 0.41f, 0.08f}, {0.25f, 0.3f, 0.33f}, kMetal}};
	static constexpr Compartment kDesk[] = {{Drawer, {0.47f, 0.595f, 0.31f}, 0.23f, 0.14f, {0.47f, 0.6f, 0.f}, {0.205f, 0.125f, 0.28f}, kMetal, 0.44f}};
	static constexpr Compartment kLabBench[] = {{Drawer, {0.68f, 0.735f, 0.35f}, 0.25f, 0.14f, {0.68f, 0.74f, 0.03f}, {0.225f, 0.125f, 0.29f}, kWood, 0.44f}};
	static constexpr Compartment kWorkbench[] = {{Drawer, {-0.5f, 0.665f, 0.35f}, 0.32f, 0.14f, {-0.5f, 0.67f, 0.03f}, {0.295f, 0.125f, 0.29f}, kMetal, 0.44f}};
	switch (kind) {
	case K::Wardrobe: return kWardrobe;
	case K::Fridge: return kFridge;
	case K::KitchenCounter: return kKitchen;
	case K::FilingCabinet: return kFiling;
	case K::Locker: return kLocker;
	case K::ToolLocker: return kTools;
	case K::ElectricCabinet: return kElectric;
	case K::Showcase: return kShowcase;
	case K::Dresser: return kDresser;
	case K::Television: return kTelevision;
	case K::VendingMachine: return kVending;
	case K::ServerRack: return kRack;
	case K::Desk: return kDesk;
	case K::LabBench: return kLabBench;
	case K::Workbench: return kWorkbench;
	default: return {};
	}
}

bool FitsIn(const Compartment &c, const math::FVector3 &half, bool *turned) noexcept {
	constexpr float kPlay = 0.011f;
	const auto tight = [&](float x, float z) { return x <= c.room.x + kPlay && z <= c.room.z + kPlay && half.y <= c.room.y + kPlay; };
	const bool straight = tight(half.x, half.z);
	if (turned)
		*turned = !straight;
	return straight || tight(half.z, half.x);
}

bool Hideable(const Compartment &c) noexcept {
	return c.motion != LeafMotion::Drawer && !c.clear && c.room.x >= 0.2f && c.room.y >= 0.34f && c.room.z >= 0.19f && c.material != SurfaceMaterial::Glass;
}

math::FVector3 PropSpawn::Point(const math::FVector3 &local) const noexcept {
	const float yaw = Yaw();
	return position + RightXZ(yaw) * local.x - ForwardXZ(yaw) * local.z + math::FVector3{0.f, local.y, 0.f};
}

math::FVector3 PropSpawn::Half() const noexcept {
	const math::FVector3 h = PropDef(kind).size * 0.5f;
	return quarter % 2 == 0 ? h : math::FVector3{h.z, h.y, h.x};
}

std::vector<math::FAABB> PropBoxes(const PropSpawn &prop) {
	const PropDefinition &def = PropDef(prop.kind);
	if (!def.solid)
		return {};
	const math::FVector3 h = prop.Half(), &p = prop.position;
	const auto box = [&](float x0, float y0, float z0, float x1, float y1, float z1) {
		return math::FAABB{{p.x + x0, p.y + y0, p.z + z0}, {p.x + x1, p.y + y1, p.z + z1}};
	};
	const float top = def.size.y;
	if (def.underside <= 0.f) {
		if (def.surface <= 0.f || def.surface >= top - 0.05f)
			return {box(-h.x, 0.f, -h.z, h.x, top, h.z)};
		// Lit : un plateau, et un dossier au dos (l'avant regarde +z avant rotation).
		const float back = 0.08f;
		std::vector<math::FAABB> out{box(-h.x, 0.f, -h.z, h.x, def.surface, h.z)};
		switch (prop.quarter % 4) {
		case 0: out.push_back(box(-h.x, def.surface, -h.z, h.x, top, -h.z + back)); break;
		case 1: out.push_back(box(-h.x, def.surface, -h.z, -h.x + back, top, h.z)); break;
		case 2: out.push_back(box(-h.x, def.surface, h.z - back, h.x, top, h.z)); break;
		default: out.push_back(box(h.x - back, def.surface, -h.z, h.x, top, h.z)); break;
		}
		return out;
	}
	// Plateau, puis un flanc étroit à chaque bout de la longueur : le dessous reste libre.
	const float board = def.surface > 0.f ? def.surface : top, side = 0.05f;
	std::vector<math::FAABB> out{box(-h.x, def.underside, -h.z, h.x, board, h.z)};
	if (board < top - 0.05f) { // rayonnage : un fond mince sur toute la hauteur, au dos
		constexpr float kBack = 0.03f;
		switch (prop.quarter % 4) {
		case 0: out.push_back(box(-h.x, 0.f, -h.z, h.x, top, -h.z + kBack)); break;
		case 1: out.push_back(box(-h.x, 0.f, -h.z, -h.x + kBack, top, h.z)); break;
		case 2: out.push_back(box(-h.x, 0.f, h.z - kBack, h.x, top, h.z)); break;
		default: out.push_back(box(h.x - kBack, 0.f, -h.z, h.x, top, h.z)); break;
		}
	}
	if (h.x >= h.z) {
		out.push_back(box(-h.x, 0.f, -h.z, -h.x + side, def.underside, h.z));
		out.push_back(box(h.x - side, 0.f, -h.z, h.x, def.underside, h.z));
	} else {
		out.push_back(box(-h.x, 0.f, -h.z, h.x, def.underside, -h.z + side));
		out.push_back(box(-h.x, 0.f, h.z - side, h.x, def.underside, h.z));
	}
	return out;
}

} // namespace mute
