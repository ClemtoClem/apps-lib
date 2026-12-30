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
	{K::Desk, "desk", {1.5f, 0.78f, 0.75f}, kDeskUnder, 0.78f, 0.f, true},
	{K::OfficeChair, "office_chair", {0.6f, 1.05f, 0.6f}, 0.f, 0.f, 0.f, true},
	{K::MeetingTable, "meeting_table", {2.6f, 0.78f, 1.2f}, kDeskUnder, 0.78f, 0.f, true},
	{K::DiningTable, "dining_table", {1.6f, 0.78f, 0.95f}, kDeskUnder, 0.78f, 0.f, true},
	{K::Chair, "chair", {0.46f, 0.92f, 0.5f}, 0.f, 0.f, 0.f, true},
	{K::Bed, "bed", {1.5f, 0.95f, 2.05f}, 0.f, 0.52f, 0.f, true},
	{K::Sofa, "sofa", {2.0f, 0.82f, 0.9f}, 0.f, 0.f, 0.f, true},
	{K::Wardrobe, "wardrobe", {1.2f, 2.05f, 0.6f}, 0.f, 0.f, 0.f, true},
	{K::Fridge, "fridge", {0.7f, 1.8f, 0.7f}, 0.f, 0.f, 0.f, true},
	{K::KitchenCounter, "kitchen_counter", {1.8f, 0.92f, 0.62f}, 0.f, 0.92f, 0.f, true},
	{K::Bookshelf, "bookshelf", {1.0f, 2.0f, 0.36f}, 0.f, 0.f, 0.f, true},
	{K::FilingCabinet, "filing_cabinet", {0.5f, 1.3f, 0.6f}, 0.f, 1.3f, 0.f, true},
	{K::Locker, "locker", {0.95f, 1.9f, 0.5f}, 0.f, 0.f, 0.f, true},
	{K::ShopShelf, "shop_shelf", {2.0f, 1.5f, 0.6f}, 0.f, 0.55f, 0.f, true},
	{K::ShopCounter, "shop_counter", {2.0f, 1.0f, 0.75f}, kDeskUnder, 1.0f, 0.f, true},
	{K::Mannequin, "mannequin", {0.5f, 1.82f, 0.4f}, 0.f, 0.f, 0.f, true},
	{K::ClothesRack, "clothes_rack", {1.5f, 1.5f, 0.55f}, 0.f, 0.f, 0.f, true},
	{K::Bench, "bench", {1.8f, 0.46f, 0.5f}, 0.f, 0.46f, 0.f, true},
	{K::Planter, "planter", {1.1f, 1.7f, 1.1f}, 0.f, 0.f, 0.f, true},
	{K::VendingMachine, "vending_machine", {0.95f, 1.85f, 0.8f}, 0.f, 0.f, 46.f, true},
	{K::TrashBin, "trash_bin", {0.45f, 0.8f, 0.45f}, 0.f, 0.f, 0.f, true},
	{K::Crate, "crate", {1.0f, 0.95f, 1.0f}, 0.f, 0.95f, 0.f, true},
	{K::Pallet, "pallet", {1.2f, 0.16f, 1.0f}, 0.f, 0.16f, 0.f, true},
	{K::Barrel, "barrel", {0.6f, 0.9f, 0.6f}, 0.f, 0.9f, 0.f, true},
	{K::Turbine, "turbine", {2.6f, 2.3f, 6.0f}, 0.f, 0.f, 60.f, true},
	{K::Generator, "generator", {2.0f, 1.6f, 1.2f}, 0.f, 0.f, 58.f, true},
	{K::ControlPanel, "control_panel", {1.9f, 1.15f, 0.8f}, kDeskUnder, 0.f, 0.f, true},
	{K::ElectricCabinet, "electric_cabinet", {1.0f, 2.05f, 0.5f}, 0.f, 0.f, 44.f, true},
	{K::Tank, "tank", {2.0f, 2.7f, 2.0f}, 0.f, 0.f, 0.f, true},
	{K::Pump, "pump", {1.2f, 1.1f, 0.9f}, 0.f, 0.f, 56.f, true},
	{K::LabBench, "lab_bench", {2.0f, 0.92f, 0.8f}, kDeskUnder, 0.92f, 0.f, true},
	{K::ServerRack, "server_rack", {0.6f, 2.0f, 1.0f}, 0.f, 0.f, 48.f, true},
	{K::CryoPod, "cryo_pod", {1.0f, 2.2f, 1.0f}, 0.f, 0.f, 0.f, true},
	{K::Pedestal, "pedestal", {0.6f, 1.0f, 0.6f}, 0.f, 1.0f, 0.f, true},
	{K::Showcase, "showcase", {1.3f, 0.95f, 0.75f}, 0.f, 0.95f, 0.f, true},
	{K::StoneStatue, "stone_statue", {1.0f, 2.5f, 1.0f}, 0.f, 0.f, 0.f, true},
	{K::WallPainting, "wall_painting", {1.4f, 1.0f, 0.08f}, 0.f, 0.f, 0.f, false},
	{K::Workbench, "workbench", {2.0f, 0.88f, 0.8f}, kDeskUnder, 0.88f, 0.f, true},
	{K::Basin, "basin", {4.0f, 0.9f, 6.0f}, 0.f, 0.f, 0.f, true},
	{K::PipeRack, "pipe_rack", {2.4f, 1.9f, 0.6f}, 0.f, 0.f, 0.f, true},
	{K::Toilet, "toilet", {0.45f, 0.8f, 0.7f}, 0.f, 0.f, 0.f, true},
	{K::Sink, "sink", {0.65f, 0.9f, 0.5f}, 0.f, 0.f, 0.f, true},
	{K::Television, "television", {1.2f, 1.15f, 0.4f}, 0.f, 0.f, 0.f, true},
	{K::Debris, "debris", {1.3f, 0.35f, 1.1f}, 0.f, 0.f, 0.f, false},
	{K::CeilingLamp, "ceiling_lamp", {1.25f, 0.1f, 0.3f}, 0.f, 0.f, 0.f, false},
	{K::ExitSign, "exit_sign", {0.5f, 0.22f, 0.08f}, 0.f, 0.f, 0.f, false},
	{K::HangingCables, "hanging_cables", {1.0f, 1.0f, 0.3f}, 0.f, 0.f, 0.f, false},
	{K::Vines, "vines", {1.6f, 2.4f, 0.16f}, 0.f, 0.f, 0.f, false},
	{K::BoardedWindow, "boarded_window", {1.6f, 1.3f, 0.12f}, 0.f, 0.f, 0.f, false},
	{K::Truck, "truck", {2.3f, 2.6f, 4.6f}, 0.f, 0.f, 0.f, true},
	{K::Cart, "cart", {1.1f, 0.9f, 1.7f}, 0.f, 0.f, 0.f, false},
	{K::ShoppingCart, "shopping_cart", {0.6f, 1.0f, 0.95f}, 0.f, 0.f, 0.f, true},
	{K::Column, "column", {0.6f, 3.0f, 0.6f}, 0.f, 0.f, 0.f, true},
	{K::WallPipe, "wall_pipe", {2.0f, 0.5f, 0.3f}, 0.f, 0.f, 0.f, false},
	{K::Kiosk, "kiosk", {2.2f, 2.3f, 2.2f}, 0.f, 0.f, 0.f, true},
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
		// Étagère ou lit : un plateau, et un dossier au dos (l'avant regarde +z avant rotation).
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
	std::vector<math::FAABB> out{box(-h.x, def.underside, -h.z, h.x, top, h.z)};
	const float side = 0.05f;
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
