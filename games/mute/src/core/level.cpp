// Définitions de mute/core/level.hpp
#include "mute/core/level.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <string_view>

#include <dataio/json.hpp>

#include "mute/core/building.hpp"

namespace mute {

namespace {

constexpr std::array<const char *, size_t(RoomKind::Count)> kRoomNames = {
	"bay", "corridor", "stairs", "atrium", "office", "open_space", "meeting", "archive", "server", "reception", "living", "bedroom", "kitchen", "bathroom",
	"shop", "clothing", "grocery", "storage", "cafe", "gallery", "exhibit", "turbine", "control", "electrical", "workshop", "lab", "cryo", "filter", "pumps", "chemical", "lift",
	"tall_grass", "parking", "road", "moat", "barn", "lecture", "library", "dorm",
	"crypt", "chapel", "cell", "ward", "morgue",
};

constexpr float kClearance = 0.28f; ///< marge entre un mur et l'axe d'une créature

bool Starts(std::string_view s, std::string_view prefix) { return s.starts_with(prefix); }
bool Contains(std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; }

bool Overlap(const math::FAABB &a, const math::FAABB &b) {
	return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z && b.min.z < a.max.z;
}

/// Ouvre les cellules d'un niveau de plain-pied : l'intérieur des pièces, et le seuil des passages.
void OpenFlatNavigation(LevelData &level) {
	const math::FAABB b = level.Bounds();
	const auto down = [](float v) { return std::floor(v * 2.f) * 0.5f; };
	level.nav.Resize(down(b.min.x), down(b.min.z), b.max.x + 0.5f, b.max.z + 0.5f, 1);
	for (int z = 0; z < level.nav.Depth(); ++z)
		for (int x = 0; x < level.nav.Width(); ++x)
			level.nav.At({0, x, z})->walkable = level.RoomAt(level.nav.Center({0, x, z})) >= 0;
}

LevelBox Box(const math::FVector3 &min, const math::FVector3 &max, Surface surface, int room) {
	LevelBox b;
	b.center = (min + max) * 0.5f;
	b.half = (max - min) * 0.5f;
	b.surface = surface;
	b.room = int16_t(room);
	return b;
}

int AddRoom(LevelData &level, RoomKind kind, const math::FAABB &box, Surface floor, Surface wall, float light) {
	Room r;
	r.kind = kind;
	r.box = box;
	r.floor = floor;
	r.wall = wall;
	r.ceiling = Surface::Concrete;
	r.steps = FloorOf(floor);
	r.light = light;
	level.rooms.push_back(r);
	return int(level.rooms.size()) - 1;
}

math::FVector3 ReadVec3(const dataio::NodePtr &node, const math::FVector3 &fallback = {}) {
	if (!node || !node->IsArray() || node->GetSize() < 3)
		return fallback;
	return {node->At(0)->AsFloat(), node->At(1)->AsFloat(), node->At(2)->AsFloat()};
}

/// Regroupe les parties d'un même objet composite (« Loot_Radio_Speaker » → « Loot_Radio »).
std::string LootKey(std::string_view name) {
	for (const std::string_view key : {"Loot_Vase_A", "Loot_Vase_B", "Loot_Statue", "Loot_Clock", "Loot_Radio", "Loot_Monitor", "Loot_ServerDrive", "Loot_SmallSafe", "Loot_Safe",
									   "Loot_Crystal", "Loot_Painting", "Loot_ArchiveTape", "Loot_Jewels", "Loot_Microscope", "Loot_GoldBar", "Loot_Specimen", "Loot_Toolbox", "Loot_RubberDuck"})
		if (Starts(name, key))
			return std::string(key);
	return std::string(name);
}

/// Meuble avec portes posé comme un bloc du dépôt Sandbox : on le remplace par un meuble animable.
bool OpenableFromStaticName(std::string_view name, PropKind &kind) {
	static constexpr std::pair<std::string_view, PropKind> kNames[] = {
		{"Locker", PropKind::Locker}, {"Wardrobe", PropKind::Wardrobe}, {"FilingCabinet", PropKind::FilingCabinet}, {"ElectricCabinet", PropKind::ElectricCabinet},
		{"Fridge", PropKind::Fridge}, {"KitchenCounter", PropKind::KitchenCounter}, {"Dresser", PropKind::Dresser}, {"Showcase", PropKind::Showcase},
		{"ServerRack", PropKind::ServerRack}, {"VendingMachine", PropKind::VendingMachine},
	};
	const auto it = std::ranges::find_if(kNames, [&](const auto &n) { return name == n.first || (name.starts_with(n.first) && name[n.first.size()] == '_'); });
	if (it == std::end(kNames))
		return false;
	kind = it->second;
	return true;
}

Surface SurfaceFromMaterial(std::string_view material) {
	if (material == "ConcreteFloor")
		return Surface::Concrete;
	if (material == "WallPanel")
		return Surface::MetalPanel;
	if (material == "WallDark")
		return Surface::DarkConcrete;
	if (material == "HazardYellow")
		return Surface::Hazard;
	if (material == "WoodCrate")
		return Surface::Wood;
	return Surface::Steel;
}

/// Pose un objet : sur ce qui le porte, en montant tant qu'il traverse un meuble.
void Settle(const LevelData &level, LootSpawn &loot) {
	for (int tries = 0; tries < 6; ++tries) {
		bool hit = false;
		for (const LevelBox &b : level.statics)
			if (b.solid && Overlap({loot.center - loot.half, loot.center + loot.half}, {b.center - b.half, b.center + b.half})) {
				loot.center.y = b.center.y + b.half.y + loot.half.y + 0.012f;
				hit = true;
			}
		for (const PropSpawn &p : level.props)
			for (const math::FAABB &b : PropBoxes(p))
				if (Overlap({loot.center - loot.half, loot.center + loot.half}, b)) {
					loot.center.y = b.max.y + loot.half.y + 0.012f;
					hit = true;
				}
		if (!hit)
			return;
	}
}

} // namespace

const char *RoomName(RoomKind kind) noexcept { return kRoomNames[std::min(size_t(kind), kRoomNames.size() - 1)]; }

float FloorNoiseDb(FloorKind floor) noexcept {
	switch (floor) {
	case FloorKind::Tile: return 2.f;
	case FloorKind::Carpet: return -8.f;
	case FloorKind::Wood: return 1.f;
	case FloorKind::Metal: return 6.f;
	case FloorKind::Water: return 4.f;
	default: return 0.f;
	}
}

SurfaceMaterial ContactMaterialOf(FloorKind floor) noexcept {
	switch (floor) {
	case FloorKind::Tile: return SurfaceMaterial::Ceramic;
	case FloorKind::Carpet: return SurfaceMaterial::Fabric;
	case FloorKind::Wood: return SurfaceMaterial::Wood;
	case FloorKind::Metal: return SurfaceMaterial::Metal;
	case FloorKind::Water: return SurfaceMaterial::Ceramic;
	default: return SurfaceMaterial::Concrete;
	}
}

FloorKind FloorOf(Surface surface) noexcept {
	switch (surface) {
	case Surface::Tiles:
	case Surface::WhiteTiles:
	case Surface::Marble:
	case Surface::Linoleum: return FloorKind::Tile;
	case Surface::Carpet: return FloorKind::Carpet;
	case Surface::Parquet:
	case Surface::Wood: return FloorKind::Wood;
	case Surface::MetalPlate:
	case Surface::MetalPanel:
	case Surface::Steel: return FloorKind::Metal;
	case Surface::Grass: return FloorKind::Carpet;
	default: return FloorKind::Hard;
	}
}

bool LevelData::HasOutdoor() const noexcept {
	return std::ranges::any_of(rooms, [](const Room &r) { return r.outdoor; });
}

bool LevelData::InExtractionAt(const math::FVector3 &feet, size_t index, float margin) const noexcept {
	const math::FVector3 c = ExtractionCenter(index), h = ExtractionHalf(index);
	if (feet.y <= -1.f || feet.y >= 2.f + std::max(c.y, 0.f))
		return false;
	return std::abs(feet.x - c.x) <= h.x + margin && std::abs(feet.z - c.z) <= h.z + margin;
}

bool LevelData::InExtraction(const math::FVector3 &feet, float margin) const noexcept {
	if (InExtractionAt(feet, 0, margin))
		return true;
	for (size_t i = 0; i < extraExtractions.size(); ++i)
		if (extraExtractions[i].safe && InExtractionAt(feet, i + 1, margin))
			return true;
	return false;
}

bool LevelData::InAnyExtraction(const math::FVector3 &feet, float margin) const noexcept {
	for (size_t i = 0; i < ExtractionPointCount(); ++i)
		if (InExtractionAt(feet, i, margin))
			return true;
	return false;
}

math::FVector3 LevelData::ExtractionCenter(size_t index) const noexcept {
	if (index == 0 || index > extraExtractions.size())
		return extractionCenter;
	return extraExtractions[index - 1].center;
}

math::FVector3 LevelData::ExtractionHalf(size_t index) const noexcept {
	if (index == 0 || index > extraExtractions.size())
		return extractionHalf;
	return extraExtractions[index - 1].half;
}

math::FVector3 LevelData::ExtractionConsole(size_t index) const noexcept {
	if (index == 0 || index > extraExtractions.size())
		return console;
	return extraExtractions[index - 1].console;
}

int LevelData::RoomAt(const math::FVector3 &p) const noexcept {
	for (size_t i = 0; i < rooms.size(); ++i)
		if (rooms[i].Contains(p))
			return int(i);
	return -1;
}

FloorKind LevelData::FloorAt(const math::FVector3 &p) const noexcept {
	const int room = RoomAt(p);
	return room < 0 ? FloorKind::Hard : rooms[size_t(room)].steps;
}

bool LevelData::Hidden(const math::FVector3 &p) const noexcept {
	return std::any_of(hideSpots.begin(), hideSpots.end(), [&](const math::FAABB &b) {
		return p.x > b.min.x && p.x < b.max.x && p.z > b.min.z && p.z < b.max.z && p.y > b.min.y - 0.3f && p.y < b.max.y;
	});
}

uint32_t LevelData::LootValue() const noexcept {
	uint32_t total = 0;
	for (const LootSpawn &l : loots)
		total += l.container < 0 && (l.room < 0 || rooms[size_t(l.room)].annex == 0) ? ItemDef(l.kind).baseValue : 0u;
	return total;
}

math::FAABB LevelData::Bounds() const noexcept {
	if (rooms.empty())
		return {{-1.f, 0.f, -1.f}, {1.f, 3.f, 1.f}};
	math::FAABB b = rooms.front().box;
	for (const Room &r : rooms) {
		b.min = math::Min(b.min, r.box.min);
		b.max = math::Max(b.max, r.box.max);
	}
	return b;
}

namespace {

/// Volume libre sous un plateau.
math::FAABB Underside(const PropSpawn &p) {
	const math::FVector3 h = p.Half();
	return {p.position - math::FVector3{h.x, 0.f, h.z}, p.position + math::FVector3{h.x, PropDef(p.kind).underside, h.z}};
}

/// Appelle `fn` pour chaque cellule franchissable dont le centre est à moins de `margin` de la boîte.
template <typename Fn> void EachCell(NavGrid &nav, const math::FAABB &b, float margin, Fn &&fn) {
	const auto cell = [](float v, float min) { return int(std::floor((v - min) / NavGrid::kCell)); };
	for (int s = 0; s < nav.Storeys(); ++s)
		for (int z = std::max(0, cell(b.min.z - margin, nav.MinZ())); z <= std::min(nav.Depth() - 1, cell(b.max.z + margin, nav.MinZ())); ++z)
			for (int x = std::max(0, cell(b.min.x - margin, nav.MinX())); x <= std::min(nav.Width() - 1, cell(b.max.x + margin, nav.MinX())); ++x) {
				NavGrid::Cell &c = *nav.At({s, x, z});
				const math::FVector3 at = nav.Center({s, x, z});
				if (c.walkable && at.x > b.min.x - margin && at.x < b.max.x + margin && at.z > b.min.z - margin && at.z < b.max.z + margin)
					fn(c);
			}
}

/// Cellules que la boîte rend infranchissables.
template <typename Fn> void EachBlocked(LevelData &level, const math::FAABB &b, Fn &&fn) {
	EachCell(level.nav, b, kClearance, [&](NavGrid::Cell &c) {
		if (b.max.y <= c.height + 0.3f || b.min.y >= c.height + 1.75f)
			return;
		// Sur une volée de marches, la marche suivante dépasse toujours un peu : on ne la compte pas.
		const int room = level.RoomAt({(b.min.x + b.max.x) * 0.5f, c.height, (b.min.z + b.max.z) * 0.5f});
		if (room < 0 || level.rooms[size_t(room)].kind != RoomKind::Stairs || b.max.y > c.height + 0.85f)
			fn(c);
	});
}

void Crowd(LevelData &level, const PropSpawn &p, int by) {
	for (const math::FAABB &b : PropBoxes(p))
		EachBlocked(level, b, [by](NavGrid::Cell &c) { c.crowd = uint8_t(std::clamp(int(c.crowd) + by, 0, 255)); });
}

} // namespace

void LiftProp(LevelData &level, size_t prop) {
	Crowd(level, level.props[prop], -1);
	if (prop < level.spotOf.size() && level.spotOf[prop] >= 0)
		level.hideSpots[size_t(level.spotOf[prop])] = {};
}

void SettleProp(LevelData &level, size_t prop) {
	Crowd(level, level.props[prop], 1);
	level.nav.Unseal();
	if (prop < level.spotOf.size() && level.spotOf[prop] >= 0)
		level.hideSpots[size_t(level.spotOf[prop])] = Underside(level.props[prop]);
}

bool SweepsOver(const Door &d, const math::FAABB &box) noexcept {
	if (box.max.y < d.center.y + 0.08f || box.min.y > d.center.y + d.height)
		return false;
	// Repère du gond : `along` vers l'autre montant, `out` du côté où il s'ouvre.
	const float side = d.hinge > 0 ? 1.f : -1.f, swing = d.swing > 0 ? 1.f : -1.f;
	const auto span = [](float a, float b) { return std::pair{std::min(a, b), std::max(a, b)}; };
	const float pivot = (d.alongX ? d.center.x : d.center.z) + side * d.width * 0.5f, line = d.alongX ? d.center.z : d.center.x;
	const auto [a0, a1] = span((pivot - (d.alongX ? box.min.x : box.min.z)) * side, (pivot - (d.alongX ? box.max.x : box.max.z)) * side);
	const auto [o0, o1] = span(((d.alongX ? box.min.z : box.min.x) - line) * swing, ((d.alongX ? box.max.z : box.max.x) - line) * swing);
	constexpr float kSlack = 0.04f;
	if (a1 < kSlack || a0 > d.width - kSlack || o1 < -kSlack || o0 > d.width - kSlack)
		return false;
	return std::hypot(std::max(0.f, a0), std::max(0.f, o0)) < d.width - kSlack;
}

void IndexProps(LevelData &level) {
	level.spotOf.assign(level.props.size(), -1);
	for (size_t i = 0; i < level.props.size(); ++i)
		if (const int system = level.props[i].system; system >= 0)
			level.systems[size_t(system)].prop = int(i);
	for (size_t i = 0; i < level.props.size(); ++i) {
		const PropSpawn &p = level.props[i];
		const PropDefinition &def = PropDef(p.kind);
		const math::FVector3 h = p.Half();
		if (def.underside > 0.f) {
			level.spotOf[i] = int(level.hideSpots.size());
			level.hideSpots.push_back(Underside(p));
		}
		if (def.noiseDb > 0.f && p.running) {
			MachineSpawn m;
			m.position = p.position + math::FVector3{0.f, h.y, 0.f};
			m.levelDb = def.noiseDb;
			m.lowPassHz = def.noiseDb > 55.f ? 1400.f : 2600.f;
			level.machines.push_back(m);
		}
	}
}

void BlockNavigation(LevelData &level) {
	const auto block = [&](const math::FAABB &b) { EachBlocked(level, b, [](NavGrid::Cell &c) { c.walkable = false; }); };
	for (const LevelBox &b : level.statics)
		if (b.solid)
			block({b.center - b.half, b.center + b.half});
	for (const PropSpawn &p : level.props)
		if (!Movable(p.kind))
			for (const math::FAABB &b : PropBoxes(p))
				block(b);
	for (const Door &d : level.doors) { // le vantail ouvert, rabattu dans la pièce
		const float jamb = float(d.hinge) * d.width * 0.5f, leaf = float(d.swing) * d.width;
		const math::FVector3 from = d.center + (d.alongX ? math::FVector3{jamb, 0.f, 0.f} : math::FVector3{0.f, 0.f, jamb});
		const math::FVector3 to = from + (d.alongX ? math::FVector3{0.f, d.height, leaf} : math::FVector3{leaf, d.height, 0.f});
		block({math::Min(from, to), math::Max(from, to)});
	}
	const auto mark = [&](const math::FVector3 &c, bool alongX, float width, auto &&fn) {
		const math::FVector3 h = alongX ? math::FVector3{width * 0.5f, 0.f, 0.3f} : math::FVector3{0.3f, 0.f, width * 0.5f};
		EachCell(level.nav, {c - h, c + h}, 0.f, [&](NavGrid::Cell &cell) {
			if (std::abs(cell.height - c.y) < 0.5f)
				fn(cell);
		});
	};
	for (const Door &d : level.doors)
		mark(d.center, d.alongX, d.width, [&](NavGrid::Cell &c) {
			c.door = d.id;
			c.rubble = d.lock; // verrouillée, elle se franchit comme des gravats : après un travail
		});
	for (const Rubble &r : level.rubble)
		mark(r.center, r.alongX, r.width, [&](NavGrid::Cell &c) { c.rubble = r.id; });
	if (const auto &lift = level.elevator)
		EachCell(level.nav, {lift->center - math::FVector3{lift->half.x, 0.f, lift->half.z}, lift->center + math::FVector3{lift->half.x, 0.f, lift->half.z}}, 0.f, [&](NavGrid::Cell &c) {
			if (c.height < lift->center.y + 0.5f) {
				c.rubble = lift->id;
				c.shaft = true;
			}
		});
	if (const auto &flood = level.flood)
		EachCell(level.nav, {flood->stop - flood->stopHalf, flood->stop + flood->stopHalf}, 0.3f, [&](NavGrid::Cell &c) {
			if (c.height < flood->surface)
				c.rubble = flood->id;
		});
	for (const PropSpawn &p : level.props) // les meubles déplaçables ne ferment leurs cellules que tant qu'ils sont là
		if (Movable(p.kind))
			Crowd(level, p, 1);
}

void PlaceConsole(LevelData &level) {
	constexpr float kOut = 0.3f, kClear = 0.4f;
	const math::FVector3 c = level.extractionCenter, h = level.extractionHalf, half{0.18f, 0.52f, 0.18f};
	const auto free = [&](const math::FVector3 &at) {
		const math::FAABB around{at + math::FVector3{-half.x - kClear, 0.1f, -half.z - kClear}, at + math::FVector3{half.x + kClear, 1.6f, half.z + kClear}};
		if (level.RoomAt(at + math::FVector3{0.f, 0.1f, 0.f}) != level.RoomAt(c + math::FVector3{0.f, 0.1f, 0.f}))
			return false;
		for (const LevelBox &b : level.statics)
			if (b.solid && around.Intersects({b.center - b.half, b.center + b.half}))
				return false;
		for (const PropSpawn &p : level.props)
			for (const math::FAABB &b : PropBoxes(p))
				if (b.Intersects(around))
					return false;
		for (const Door &d : level.doors)
			if (SweepsOver(d, around))
				return false;
		return std::ranges::none_of(level.playerSpawns, [&](const math::FVector3 &s) { return std::hypot(s.x - at.x, s.z - at.z) < 0.75f; });
	};
	level.console = c + math::FVector3{-h.x - kOut, 0.f, -h.z - kOut};
	bool found = false;
	for (const float side : {-1.f, 1.f}) // les coins d'abord, puis le long des bords
		for (const float along : {-1.f, 1.f, -0.6f, 0.6f, 0.f})
			for (const bool x : {true, false}) {
				const math::FVector3 at = c + (x ? math::FVector3{side * (h.x + kOut), 0.f, along * h.z} : math::FVector3{along * h.x, 0.f, side * (h.z + kOut)});
				if (!found && free(at)) {
					level.console = at;
					found = true;
				}
			}
	LevelBox post;
	post.center = level.console + math::FVector3{0.f, half.y, 0.f};
	post.half = half;
	post.surface = Surface::Steel;
	post.room = int16_t(level.RoomAt(level.console + math::FVector3{0.f, 0.1f, 0.f}));
	post.visible = false; // son modèle est dessiné à part
	level.statics.push_back(post);
}

LevelData BuiltinFacilityLevel() {
	LevelData l;
	const float h = 3.2f;
	const int south = AddRoom(l, RoomKind::Bay, {{-5.f, 0.f, 0.f}, {5.f, h, 4.f}}, Surface::Concrete, Surface::MetalPanel, 0.4f);
	const int north = AddRoom(l, RoomKind::Storage, {{-5.f, 0.f, -4.f}, {5.f, h, 0.f}}, Surface::Concrete, Surface::DarkConcrete, 0.4f);
	const auto add = [&](const math::FVector3 &min, const math::FVector3 &max, Surface s, int room) { l.statics.push_back(Box(min, max, s, room)); };
	add({-5.f, -0.2f, -4.f}, {5.f, 0.f, 4.f}, Surface::Concrete, south);
	add({-5.f, h, -4.f}, {5.f, h + 0.1f, 4.f}, Surface::Concrete, south);
	add({-5.2f, 0.f, -4.15f}, {5.2f, h, -3.9f}, Surface::DarkConcrete, north);
	add({-5.2f, 0.f, 3.9f}, {5.2f, h, 4.15f}, Surface::MetalPanel, south);
	add({-5.15f, 0.f, -4.f}, {-4.9f, h, 4.f}, Surface::MetalPanel, south);
	add({4.9f, 0.f, -4.f}, {5.15f, h, 4.f}, Surface::MetalPanel, south);
	add({-5.f, 0.f, -0.1f}, {-1.f, h, 0.1f}, Surface::MetalPanel, south);
	add({1.f, 0.f, -0.1f}, {5.f, h, 0.1f}, Surface::MetalPanel, south);
	l.props.push_back({PropKind::Crate, {-3.6f, 0.f, -2.6f}, 0, 0.f, 1.f, north, false});
	l.props.push_back({PropKind::Desk, {-3.2f, 0.f, 1.2f}, 0, 0.f, 1.f, south, false});
	l.extractionCenter = l.cartPosition = {0.f, 0.f, 2.6f};
	l.extractionHalf = {1.5f, 0.5f, 1.f};
	for (int i = 0; i < int(kMaxSquad); ++i)
		l.playerSpawns.push_back({-1.8f + 1.2f * float(i % 4), 0.f, i < 4 ? 3.3f : 2.4f});
	l.enemySpawns = {{0.f, 0.f, -3.f}};
	uint16_t id = 1;
	for (const auto &[kind, x] : {std::pair{ItemKind::Vase, -2.f}, std::pair{ItemKind::Crystal, 3.f}}) {
		const math::FVector3 half = ItemDef(kind).half;
		l.loots.push_back({id++, kind, {x, half.y + 0.012f, -2.f}, half, 0.f, north});
	}
	l.lights.push_back({{0.f, 2.9f, 2.f}, {0.85f, 0.9f, 1.f}, 10.f, 11.f, 0.f, south, true, false});
	l.lights.push_back({{0.f, 2.9f, -2.f}, {0.85f, 0.9f, 1.f}, 6.f, 11.f, 0.6f, north, true, false});
	l.machines.push_back({{4.f, 0.6f, -3.f}, 62.f, audio::NoiseSourceKind::Alarm, 3000.f, true});
	PlaceConsole(l);
	IndexProps(l);
	OpenFlatNavigation(l);
	BlockNavigation(l);
	(void)l.nav.KeepReachable(l.extractionCenter);
	return l;
}

LevelData LoadFacilityLevel(const std::string &path, std::string *error) {
	const auto fail = [&](std::string why) {
		if (error)
			*error = std::move(why);
		return BuiltinFacilityLevel();
	};
	const auto parsed = dataio::LoadJsonFile(path);
	if (!parsed)
		return fail("impossible de lire " + path);
	const dataio::NodePtr &root = parsed.Value();
	const dataio::NodePtr entities = root && root->IsObject() ? root->Get("entities") : nullptr;
	if (!entities || !entities->IsArray())
		return fail("aucune entité dans " + path);

	LevelData level;
	const float h = 3.2f;
	const int bay = AddRoom(level, RoomKind::Bay, {{-6.f, 0.f, 4.f}, {6.f, h, 10.f}}, Surface::Concrete, Surface::MetalPanel, 0.6f);
	const int corridor = AddRoom(level, RoomKind::Corridor, {{-1.5f, 0.f, -5.f}, {1.5f, h, 4.f}}, Surface::Concrete, Surface::MetalPanel, 0.35f);
	const int storage = AddRoom(level, RoomKind::Storage, {{-11.f, 0.f, -5.f}, {-1.5f, h, 4.f}}, Surface::Concrete, Surface::DarkConcrete, 0.25f);
	const int workshop = AddRoom(level, RoomKind::Workshop, {{1.5f, 0.f, -5.f}, {11.f, h, 4.f}}, Surface::Concrete, Surface::DarkConcrete, 0.25f);
	const int archive = AddRoom(level, RoomKind::Archive, {{-6.f, 0.f, -11.f}, {6.f, h, -5.f}}, Surface::Concrete, Surface::DarkConcrete, 0.2f);
	level.rooms[size_t(storage)].wear = Wear::Rust;
	level.rooms[size_t(archive)].wear = Wear::Flooded;
	level.rooms[size_t(archive)].steps = FloorKind::Water;

	struct LootParts {
		std::string name;
		math::FVector3 min{1e9f, 1e9f, 1e9f}, max{-1e9f, -1e9f, -1e9f};
	};
	std::map<std::string, LootParts> loots;
	std::vector<size_t> openable;
	for (size_t i = 0; i < entities->GetSize(); ++i) {
		const dataio::NodePtr e = entities->At(i);
		if (!e || !e->IsObject())
			continue;
		const std::string name(e->Get("name") ? e->Get("name")->AsString() : StringView());
		const math::FVector3 pos = ReadVec3(e->Get("position")), size = ReadVec3(e->Get("size"), {0.2f, 0.2f, 0.2f});
		math::FVector3 lo = pos - math::FVector3{size.x * 0.5f, 0.f, size.z * 0.5f}, hi = pos + math::FVector3{size.x * 0.5f, size.y, size.z * 0.5f};
		if (const dataio::NodePtr bounds = e->Get("bounds"); bounds && bounds->IsObject()) {
			lo = ReadVec3(bounds->Get("min"), lo);
			hi = ReadVec3(bounds->Get("max"), hi);
		}
		const uint32_t color = ParseHexColor(std::string(e->Get("color") ? e->Get("color")->AsString() : StringView("#8a8f98")));
		const std::string material(e->Get("material") ? e->Get("material")->AsString() : StringView());
		if (Starts(name, "Loot_")) {
			LootParts &acc = loots[LootKey(name)];
			if (acc.name.empty())
				acc.name = name;
			acc.min = math::Min(acc.min, lo);
			acc.max = math::Max(acc.max, hi);
			continue;
		}
		const math::FVector3 middle = (lo + hi) * 0.5f;
		if (Starts(name, "PlayerSpawn")) {
			level.playerSpawns.push_back({middle.x, 0.f, middle.z});
			continue;
		}
		if (Starts(name, "EnemySpawn")) {
			level.enemySpawns.push_back({middle.x, 0.f, middle.z});
			continue;
		}
		if (Starts(name, "ExtractionZone")) {
			level.extractionCenter = level.cartPosition = {middle.x, 0.f, middle.z};
			level.extractionHalf = {(hi.x - lo.x) * 0.5f, 0.5f, (hi.z - lo.z) * 0.5f};
			continue;
		}
		if (Starts(name, "Extraction") || name.empty() || hi.y > h + 0.5f)
			continue; // le chariot est un meuble du jeu ; un élément plus haut que le toit est mal posé
		// Un meuble à portes dessiné comme un bloc dans Sandbox devient un meuble ouvrable du jeu.
		if (PropKind kind; OpenableFromStaticName(name, kind)) {
			if (name.find("_Led") != std::string::npos)
				continue; // ses voyants sont dans le modèle
			PropSpawn p;
			p.kind = kind;
			p.position = {middle.x, lo.y, middle.z};
			p.quarter = 0;
			p.room = level.RoomAt({middle.x, lo.y + 0.1f, middle.z});
			level.props.push_back(p);
			openable.push_back(level.props.size() - 1);
			continue;
		}
		if (Starts(name, "Crate_")) { // une caisse au sol, un carton sur une caisse : l'escouade les déplace
			PropSpawn p;
			p.kind = lo.y < 0.3f ? PropKind::Crate : PropKind::CardboardBox;
			p.position = {middle.x, lo.y < 0.3f ? 0.f : PropDef(PropKind::Crate).size.y + 0.004f, middle.z};
			p.quarter = uint8_t(level.props.size() % 4);
			p.room = level.RoomAt({middle.x, 0.1f, middle.z});
			if (p.kind == PropKind::CardboardBox) // au milieu de la caisse la plus proche
				for (float best = 1.5f; const PropSpawn &under : level.props)
					if (const float d = std::hypot(under.position.x - middle.x, under.position.z - middle.z); under.kind == PropKind::Crate && d < best) {
						best = d;
						p.position = {under.position.x, p.position.y, under.position.z};
					}
			level.props.push_back(p);
			continue;
		}
		LevelBox box = Box(lo, hi, SurfaceFromMaterial(material), level.RoomAt({middle.x, 0.f, middle.z}));
		box.name = name;
		if (Starts(name, "Light_")) {
			LightSpawn l;
			l.position = {middle.x, lo.y - 0.05f, middle.z};
			l.color = {0.82f, 0.9f, 1.f};
			l.room = box.room;
			l.intensity = box.room == bay ? 12.f : 7.f;
			l.flicker = box.room == bay ? 0.f : level.lights.size() % 3 == 0 ? 0.8f : 0.f;
			l.on = box.room == bay || level.lights.size() % 2 == 0;
			level.lights.push_back(l);
			PropSpawn lamp;
			lamp.kind = PropKind::CeilingLamp;
			lamp.position = {middle.x, h - 0.1f, middle.z};
			lamp.room = box.room;
			lamp.running = l.on;
			level.props.push_back(lamp);
			continue;
		}
		if (name == "Machine_Alarm" || name == "Machine_VentCorridor" || name == "Machine_Welder" || name == "Machine_Lathe") {
			MachineSpawn m;
			m.position = middle;
			m.alarm = name == "Machine_Alarm";
			m.levelDb = m.alarm || name == "Machine_VentCorridor" ? 62.f : name == "Machine_Welder" ? 56.f : 54.f;
			m.kind = m.alarm ? audio::NoiseSourceKind::Alarm : audio::NoiseSourceKind::Machine;
			m.lowPassHz = 2800.f;
			level.machines.push_back(m);
		}
		if (Starts(name, "Bench_Workshop")) { // un établi : on se glisse dessous
			level.hideSpots.push_back({{lo.x, 0.f, lo.z}, {hi.x, 0.72f, hi.z}});
			box = Box({lo.x, 0.72f, lo.z}, hi, Surface::Wood, box.room);
			box.name = name;
		}
		box.emissive = Contains(name, "Led") || Contains(name, "Screen") || Contains(name, "Status") || Contains(name, "Siren") || Contains(name, "_Panel");
		box.solid = !box.emissive;
		box.cylinder = Starts(name, "Pillar_") || Contains(name, "Siren");
		if (box.emissive || box.surface == Surface::Steel)
			box.color = color;
		level.statics.push_back(std::move(box));
	}
	if (loots.empty() || level.statics.size() < 3)
		return fail("niveau incomplet : " + path);

	// Sandbox n'a dessiné que les murs : plafonds, puis cloisons étroites pour deux portes.
	for (const int room : {bay, corridor, storage, workshop, archive}) {
		const math::FAABB &b = level.rooms[size_t(room)].box;
		level.statics.push_back(Box({b.min.x, h, b.min.z}, {b.max.x, h + 0.1f, b.max.z}, Surface::Concrete, room));
	}
	const auto doorway = [&](uint16_t id, bool alongX, float line, float from, float to, float at, int room) {
		const auto panel = [&](float a, float b, float bottom, float top) {
			level.statics.push_back(alongX ? Box({a, bottom, line - 0.1f}, {b, top, line + 0.1f}, Surface::MetalPanel, room)
										   : Box({line - 0.1f, bottom, a}, {line + 0.1f, top, b}, Surface::MetalPanel, room));
		};
		panel(from, at - 0.55f, 0.f, h);
		panel(at + 0.55f, to, 0.f, h);
		panel(at - 0.55f, at + 0.55f, 2.1f, h);
		Door d;
		d.id = id;
		d.center = alongX ? math::FVector3{at, 0.f, line} : math::FVector3{line, 0.f, at};
		d.alongX = alongX;
		d.swing = -1;
		d.surface = Surface::Steel;
		level.doors.push_back(d);
	};
	doorway(1, false, -1.5f, -1.1f, 2.1f, 0.75f, corridor);
	doorway(2, true, -5.f, -1.6f, 1.6f, 0.25f, corridor);

	uint16_t nextId = 1;
	for (const auto &[key, acc] : loots) {
		LootSpawn l;
		l.id = nextId++;
		l.kind = ItemKindFromName(acc.name);
		l.half = ItemDef(l.kind).half;
		const math::FVector3 extent = acc.max - acc.min;
		if (extent.z > extent.x && l.half.x > l.half.z) {
			std::swap(l.half.x, l.half.z);
			l.yaw = kPi * 0.5f;
		}
		l.center = {(acc.min.x + acc.max.x) * 0.5f, std::max(0.f, acc.min.y) + l.half.y + 0.012f, (acc.min.z + acc.max.z) * 0.5f};
		Settle(level, l);
		l.room = level.RoomAt(l.center);
		level.loots.push_back(l);
	}
	// Un objet caché dans un meuble à portes sur deux, à commencer par le premier.
	for (size_t i = 0; i < openable.size(); i += 2) {
		const PropSpawn &p = level.props[openable[i]];
		if (p.room < 0)
			continue;
		LootSpawn l;
		l.id = nextId++;
		l.container = int16_t(openable[i]);
		for (const ItemKind kind : {ItemKind::ServerDrive, ItemKind::Clock, ItemKind::Jewels, ItemKind::RubberDuck}) {
			l.kind = kind;
			l.half = ItemDef(kind).half;
			if (FitsIn(CompartmentsOf(p.kind).front(), l.half))
				break;
		}
		l.center = p.Point(CompartmentsOf(p.kind).front().inside);
		l.room = p.room;
		level.loots.push_back(l);
	}
	if (level.playerSpawns.empty())
		level.playerSpawns.push_back({2.8f, 0.f, 8.6f});
	for (size_t i = 0; level.playerSpawns.size() < kMaxSquad; ++i)
		level.playerSpawns.push_back(level.playerSpawns[i] + math::FVector3{0.f, 0.f, -1.3f});
	if (level.enemySpawns.empty())
		level.enemySpawns.push_back({0.f, 0.f, -9.f});
	PlaceConsole(level);
	IndexProps(level);
	OpenFlatNavigation(level);
	BlockNavigation(level);
	(void)level.nav.KeepReachable(level.extractionCenter);
	for (math::FVector3 &p : level.enemySpawns)
		p = level.nav.Nearest(p);
	return level;
}

LevelData MakeLevel(MapId map, uint64_t seed, MapSize size, int campaignLevel, int rounds) {
	if (map != MapId::Facility)
		return AssembleBuilding(map, seed, size, campaignLevel, rounds);
	LevelData level = LoadFacilityLevel(ResolveAsset("world/facility.json").string());
	level.seed = seed;
	level.mapSize = size;
	level.night = true;
	DecorateUnique(level, map, seed); // le dépôt dessiné reçoit aussi ses décors signature
	IndexProps(level);
	if (campaignLevel > 0) {
		// Le dépôt dessiné garde son plan, mais la progression étend son nombre d'objets.
		level.extraExtractions.clear();
	}
	return level;
}

} // namespace mute
