#pragma once
/**
 * @file props.hpp
 * @brief Catalogue du mobilier et du décor : encombrement, cachettes (dessous d'un bureau),
 *        surfaces où poser un objet, bruit des machines. Chaque entrée porte l'identifiant du
 *        modèle 3D créé dans Sandbox (`assets/models/props.gltf`, groupe `Prop_<id>`).
 */
#include <cstdint>
#include <vector>

#include <math/math.hpp>

namespace mute {

enum class PropKind : uint8_t {
	Desk, OfficeChair, MeetingTable, DiningTable, Chair, Bed, Sofa, Wardrobe, Fridge, KitchenCounter,
	Bookshelf, FilingCabinet, Locker, ShopShelf, ShopCounter, Mannequin, ClothesRack, Bench, Planter, VendingMachine,
	TrashBin, Crate, Pallet, Barrel, Turbine, Generator, ControlPanel, ElectricCabinet, Tank, Pump,
	LabBench, ServerRack, CryoPod, Pedestal, Showcase, StoneStatue, WallPainting, Workbench, Basin, PipeRack,
	Toilet, Sink, Television, Debris, CeilingLamp, ExitSign, HangingCables, Vines, BoardedWindow, Truck,
	Cart, ShoppingCart, Column, WallPipe, Kiosk, Count,
};

struct PropDefinition {
	PropKind kind = PropKind::Crate;
	const char *id = "crate";
	math::FVector3 size{1.f, 1.f, 1.f}; ///< largeur (x), hauteur, profondeur (z) ; l'avant regarde +z
	float underside = 0.f;	///< > 0 : on peut se glisser dessous, hauteur libre (m)
	float surface = 0.f;	///< > 0 : hauteur d'un plateau où poser un objet
	float noiseDb = 0.f;	///< > 0 : machine bruyante quand elle tourne
	bool solid = true;		///< faux : décor sans collision (câbles, lampes, lierre)
};

[[nodiscard]] const PropDefinition &PropDef(PropKind kind) noexcept;

/// Un meuble posé : `position` au sol, au centre ; `quarter` quarts de tour (0 : l'avant vers +z).
struct PropSpawn {
	PropKind kind = PropKind::Crate;
	math::FVector3 position{};
	uint8_t quarter = 0;
	float lean = 0.f;  ///< désordre : rotation visuelle supplémentaire (rad), sans effet sur la collision
	float scale = 1.f; ///< échelle visuelle (débris, lierre)
	int room = -1;
	bool running = false; ///< machine en marche

	[[nodiscard]] float Yaw() const noexcept { return float(quarter) * 1.57079632679f + lean; }
	/// Demi-dimensions au sol, quart de tour compris.
	[[nodiscard]] math::FVector3 Half() const noexcept;
};

/// Boîtes de collision d'un meuble (plateau et pieds pour une table), dans le repère du monde.
[[nodiscard]] std::vector<math::FAABB> PropBoxes(const PropSpawn &prop);

} // namespace mute
