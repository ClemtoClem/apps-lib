// Définitions de mute/core/items.cpp
#include "mute/core/items.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace mute {

namespace {

constexpr std::array<ItemDefinition, size_t(ItemKind::Count)> kItems = {{
	{ItemKind::Vase, "vase", "mute.item.vase", 450, 3.0f, 0.95f, SurfaceMaterial::Ceramic, {0.2f, 0.4f, 0.2f}, 0xe9e1d0},
	{ItemKind::Statue, "statue", "mute.item.statue", 900, 12.0f, 0.55f, SurfaceMaterial::Metal, {0.24f, 0.5f, 0.24f}, 0xd4a72c},
	{ItemKind::Clock, "clock", "mute.item.clock", 620, 5.5f, 0.78f, SurfaceMaterial::Wood, {0.26f, 0.38f, 0.17f}, 0x9c7447},
	{ItemKind::Radio, "radio", "mute.item.radio", 380, 2.2f, 0.72f, SurfaceMaterial::Electronics, {0.3f, 0.2f, 0.15f}, 0x6b4b2e},
	{ItemKind::Monitor, "monitor", "mute.item.monitor", 520, 5.0f, 0.68f, SurfaceMaterial::Electronics, {0.32f, 0.28f, 0.2f}, 0x28323f},
	{ItemKind::Safe, "safe", "mute.item.safe", 1800, 70.0f, 0.12f, SurfaceMaterial::Metal, {0.4f, 0.45f, 0.38f}, 0x36404b},
	{ItemKind::SmallSafe, "small_safe", "mute.item.small_safe", 780, 16.0f, 0.22f, SurfaceMaterial::Metal, {0.26f, 0.22f, 0.24f}, 0x425060},
	{ItemKind::Crystal, "crystal", "mute.item.crystal", 1200, 2.5f, 1.0f, SurfaceMaterial::Glass, {0.2f, 0.36f, 0.2f}, 0x6fdcff},
	{ItemKind::Painting, "painting", "mute.item.painting", 820, 4.0f, 0.88f, SurfaceMaterial::Wood, {0.45f, 0.35f, 0.05f}, 0xb05d42},
	{ItemKind::ServerDrive, "server_drive", "mute.item.server_drive", 720, 6.5f, 0.52f, SurfaceMaterial::Electronics, {0.24f, 0.14f, 0.3f}, 0x1f2a36},
	{ItemKind::ArchiveTape, "archive_tape", "mute.item.archive_tape", 320, 1.5f, 0.4f, SurfaceMaterial::Electronics, {0.18f, 0.18f, 0.08f}, 0x2c3440},
	{ItemKind::Jewels, "jewels", "mute.item.jewels", 1050, 0.9f, 0.6f, SurfaceMaterial::Glass, {0.16f, 0.12f, 0.12f}, 0xc9a24a},
	{ItemKind::Microscope, "microscope", "mute.item.microscope", 860, 5.0f, 0.82f, SurfaceMaterial::Metal, {0.15f, 0.24f, 0.2f}, 0xc8ced6},
	{ItemKind::GoldBar, "gold_bar", "mute.item.gold_bar", 1500, 24.0f, 0.05f, SurfaceMaterial::Metal, {0.2f, 0.09f, 0.1f}, 0xe0b040},
	{ItemKind::Specimen, "specimen", "mute.item.specimen", 1350, 3.2f, 1.0f, SurfaceMaterial::Glass, {0.16f, 0.3f, 0.16f}, 0x86e0a0},
	{ItemKind::Toolbox, "toolbox", "mute.item.toolbox", 340, 9.0f, 0.1f, SurfaceMaterial::Metal, {0.3f, 0.16f, 0.15f}, 0xb03a2a},
	{ItemKind::RubberDuck, "rubber_duck", "mute.item.rubber_duck", 120, 0.25f, 0.0f, SurfaceMaterial::Plastic, {0.14f, 0.13f, 0.18f}, 0xf2c230},
	{ItemKind::Cassette, "cassette", "mute.item.cassette", 80, 0.12f, 0.3f, SurfaceMaterial::Plastic, {0.10f, 0.018f, 0.065f}, 0x2a2f36},
	{ItemKind::DVDBundle, "dvd_bundle", "mute.item.dvd_bundle", 75, 0.16f, 0.3f, SurfaceMaterial::Plastic, {0.14f, 0.022f, 0.10f}, 0x334455},
	{ItemKind::StorageDisk, "storage_disk", "mute.item.storage_disk", 430, 0.55f, 0.65f, SurfaceMaterial::Electronics, {0.11f, 0.045f, 0.16f}, 0x4a5560},
	{ItemKind::TVBox, "tv_box", "mute.item.tv_box", 360, 1.3f, 0.45f, SurfaceMaterial::Electronics, {0.16f, 0.055f, 0.12f}, 0x1f2328},
	{ItemKind::DVDPlayer, "dvd_player", "mute.item.dvd_player", 470, 2.4f, 0.55f, SurfaceMaterial::Electronics, {0.26f, 0.055f, 0.22f}, 0x202428},
	{ItemKind::BookPristine, "book_pristine", "mute.item.book_pristine", 280, 0.65f, 0.9f, SurfaceMaterial::Paper, {0.13f, 0.025f, 0.18f}, 0x7a3f2a},
	{ItemKind::BookDamaged, "book_damaged", "mute.item.book_damaged", 0, 0.65f, 0.4f, SurfaceMaterial::Paper, {0.13f, 0.025f, 0.18f}, 0x4d3a2f},
	{ItemKind::CordedPhone, "corded_phone", "mute.item.corded_phone", 140, 1.4f, 0.55f, SurfaceMaterial::Plastic, {0.12f, 0.05f, 0.11f}, 0x2e2e2e},
	{ItemKind::Television, "television", "mute.item.television", 720, 8.0f, 0.8f, SurfaceMaterial::Electronics, {0.55f, 0.35f, 0.12f}, 0x161a1e},
	{ItemKind::ToolChest, "tool_chest", "mute.item.tool_chest", 220, 4.5f, 0.15f, SurfaceMaterial::Metal, {0.34f, 0.18f, 0.20f}, 0xb03a2a},
	{ItemKind::Paper, "paper", "mute.item.paper", 8, 0.02f, 0.05f, SurfaceMaterial::Paper, {0.11f, 0.02f, 0.15f}, 0xe8e0cc},
	{ItemKind::Wrench, "wrench", "mute.item.wrench", 0, 1.1f, 0.f, SurfaceMaterial::Metal, {0.17f, 0.025f, 0.05f}, 0x8d9399},
	{ItemKind::Screwdriver, "screwdriver", "mute.item.screwdriver", 0, 0.25f, 0.f, SurfaceMaterial::Metal, {0.14f, 0.025f, 0.025f}, 0xc8402c},
	{ItemKind::Fuse, "fuse", "mute.item.fuse", 0, 0.15f, 0.f, SurfaceMaterial::Ceramic, {0.07f, 0.03f, 0.03f}, 0xe6ddc4},
	{ItemKind::Wire, "wire", "mute.item.wire", 0, 0.5f, 0.f, SurfaceMaterial::Plastic, {0.11f, 0.035f, 0.11f}, 0xc75a28},
	{ItemKind::ValveKey, "valve_key", "mute.item.valve_key", 0, 1.8f, 0.f, SurfaceMaterial::Metal, {0.19f, 0.03f, 0.1f}, 0xb5332a},
	{ItemKind::Multimeter, "multimeter", "mute.item.multimeter", 0, 0.4f, 0.f, SurfaceMaterial::Plastic, {0.06f, 0.03f, 0.1f}, 0xe0b32c},
	{ItemKind::Plunger, "plunger", "mute.item.plunger", 0, 0.45f, 0.f, SurfaceMaterial::Wood, {0.2f, 0.065f, 0.065f}, 0xa8342a},
}};

} // namespace

const ItemDefinition &ItemDef(ItemKind kind) {
	const size_t i = std::min(size_t(kind), kItems.size() - 1);
	return kItems[i];
}

int ToolUses(ItemKind kind) noexcept {
	switch (kind) {
	case ItemKind::Wrench:
	case ItemKind::Screwdriver: return 5;
	case ItemKind::ValveKey:
	case ItemKind::Multimeter: return 4;
	case ItemKind::Plunger: return 3;
	case ItemKind::Wire: return 2;
	case ItemKind::Fuse: return 1;
	default: return 0;
	}
}

ItemKind ItemKindFromName(std::string_view name) {
	auto has = [name](std::string_view part) { return name.find(part) != std::string_view::npos; };
	if (has("Vase"))
		return ItemKind::Vase;
	if (has("Statue"))
		return ItemKind::Statue;
	if (has("Clock"))
		return ItemKind::Clock;
	if (has("Radio"))
		return ItemKind::Radio;
	if (has("Monitor"))
		return ItemKind::Monitor;
	if (has("SmallSafe"))
		return ItemKind::SmallSafe;
	if (has("Safe"))
		return ItemKind::Safe;
	if (has("Crystal"))
		return ItemKind::Crystal;
	if (has("Painting"))
		return ItemKind::Painting;
	if (has("ServerDrive"))
		return ItemKind::ServerDrive;
	if (has("ArchiveTape"))
		return ItemKind::ArchiveTape;
	if (has("Jewels"))
		return ItemKind::Jewels;
	if (has("Microscope"))
		return ItemKind::Microscope;
	if (has("GoldBar"))
		return ItemKind::GoldBar;
	if (has("Specimen"))
		return ItemKind::Specimen;
	if (has("RubberDuck") || has("Duck"))
		return ItemKind::RubberDuck;
	if (has("ToolChest"))
		return ItemKind::ToolChest;
	if (has("Toolbox"))
		return ItemKind::Toolbox;
	if (has("Cassette"))
		return ItemKind::Cassette;
	if (has("DVDBundle") || has("DVDCase"))
		return ItemKind::DVDBundle;
	if (has("StorageDisk"))
		return ItemKind::StorageDisk;
	if (has("TVBox") || has("TvBox"))
		return ItemKind::TVBox;
	if (has("DVDPlayer"))
		return ItemKind::DVDPlayer;
	if (has("BookPristine"))
		return ItemKind::BookPristine;
	if (has("BookDamaged"))
		return ItemKind::BookDamaged;
	if (has("CordedPhone") || has("Phone"))
		return ItemKind::CordedPhone;
	if (has("Television"))
		return ItemKind::Television;
	if (has("Paper"))
		return ItemKind::Paper;
	return ItemKind::Vase;
}

const char *SurfaceMaterialId(SurfaceMaterial material) {
	switch (material) {
	case SurfaceMaterial::Glass: return "glass";
	case SurfaceMaterial::Ceramic: return "ceramic";
	case SurfaceMaterial::Metal: return "metal";
	case SurfaceMaterial::Electronics: return "electronics";
	case SurfaceMaterial::Wood: return "wood";
	case SurfaceMaterial::Plastic: return "plastic";
	case SurfaceMaterial::Fabric: return "fabric";
	case SurfaceMaterial::Concrete: return "concrete";
	case SurfaceMaterial::Paper: return "paper";
	default: return "ceramic";
	}
}

SurfaceMaterial SurfaceMaterialFromId(std::string_view id) {
	for (size_t i = 0; i < size_t(SurfaceMaterial::Count); ++i)
		if (id == SurfaceMaterialId(SurfaceMaterial(i)))
			return SurfaceMaterial(i);
	return SurfaceMaterial::Ceramic;
}

float SurfaceBaseDb(SurfaceMaterial material) {
	switch (material) {
	case SurfaceMaterial::Glass: return 82.f;
	case SurfaceMaterial::Ceramic: return 78.f;
	case SurfaceMaterial::Metal: return 86.f;
	case SurfaceMaterial::Electronics: return 72.f;
	case SurfaceMaterial::Wood: return 74.f;
	case SurfaceMaterial::Plastic: return 68.f;
	case SurfaceMaterial::Fabric: return 56.f;
	case SurfaceMaterial::Concrete: return 80.f;
	case SurfaceMaterial::Paper: return 58.f;
	default: return 75.f;
	}
}

float SurfaceLowPassHz(SurfaceMaterial material) {
	switch (material) {
	case SurfaceMaterial::Glass: return 15000.f;
	case SurfaceMaterial::Ceramic: return 9000.f;
	case SurfaceMaterial::Metal: return 12000.f;
	case SurfaceMaterial::Electronics: return 6500.f;
	case SurfaceMaterial::Wood: return 4500.f;
	case SurfaceMaterial::Plastic: return 3800.f;
	case SurfaceMaterial::Fabric: return 1800.f;
	case SurfaceMaterial::Concrete: return 5200.f;
	case SurfaceMaterial::Paper: return 3600.f;
	default: return 8000.f;
	}
}

float ImpactSafeSpeed(SurfaceMaterial material) {
	switch (material) {
	case SurfaceMaterial::Glass: return 1.1f;
	case SurfaceMaterial::Ceramic: return 1.8f;
	case SurfaceMaterial::Metal: return 3.0f;
	case SurfaceMaterial::Electronics: return 2.0f;
	case SurfaceMaterial::Wood: return 2.2f;
	case SurfaceMaterial::Plastic: return 4.8f;
	case SurfaceMaterial::Fabric: return 4.0f;
	case SurfaceMaterial::Concrete: return 2.4f;
	case SurfaceMaterial::Paper: return 5.0f;
	default: return 2.f;
	}
}

float ImpactDamage(float speed, float fragility, SurfaceMaterial material) {
	const float over = speed - ImpactSafeSpeed(material);
	if (over <= 0.f)
		return 0.f;
	// Au-delà du seuil, les dégâts croissent quadratiquement avec la vitesse.
	return (over * over * 3.2f + over * 4.5f) * std::clamp(fragility, 0.f, 1.5f);
}

float ContactDamage(float speed, float fragility, SurfaceMaterial object, SurfaceMaterial surface) {
	if (std::clamp(fragility, 0.f, 1.5f) <= 0.f)
		return 0.f;
	float factor = 1.f;
	switch (surface) {
	case SurfaceMaterial::Metal: factor = 1.18f; break;
	case SurfaceMaterial::Glass: factor = 1.22f; break;
	case SurfaceMaterial::Ceramic: factor = 1.05f; break;
	case SurfaceMaterial::Concrete: factor = 1.12f; break;
	case SurfaceMaterial::Wood: factor = 0.86f; break;
	case SurfaceMaterial::Plastic: factor = 0.78f; break;
	case SurfaceMaterial::Electronics: factor = 0.9f; break;
	case SurfaceMaterial::Fabric: factor = 0.5f; break;
	case SurfaceMaterial::Paper: factor = 0.55f; break;
	default: break;
	}
	return ImpactDamage(speed, fragility, object) * factor;
}

uint32_t CurrentValue(const ItemDefinition &def, float integrity) {
	if (integrity <= 0.f)
		return 0;
	const float ratio = 0.25f + 0.75f * std::clamp(integrity / 100.f, 0.f, 1.f);
	return uint32_t(std::lround(float(def.baseValue) * ratio));
}

float ImpactNoiseDb(float speed, float massKg, SurfaceMaterial material) {
	const float s = std::max(0.05f, speed);
	const float massBonus = std::clamp(std::log2(std::max(0.5f, massKg)) * 2.5f, -2.f, 9.f);
	const float speedDb = 14.f * std::log2(s); // +14 dB par doublement de vitesse
	return std::clamp(SurfaceBaseDb(material) + speedDb + massBonus, 25.f, 104.f);
}

float ContactNoiseDb(float speed, float massKg, SurfaceMaterial object, SurfaceMaterial surface, bool sliding) {
	float offset = 0.f;
	switch (surface) {
	case SurfaceMaterial::Glass: offset = 3.f; break;
	case SurfaceMaterial::Ceramic: offset = 2.f; break;
	case SurfaceMaterial::Metal: offset = 5.f; break;
	case SurfaceMaterial::Electronics: offset = 0.f; break;
	case SurfaceMaterial::Wood: offset = -2.f; break;
	case SurfaceMaterial::Plastic: offset = -2.f; break;
	case SurfaceMaterial::Fabric: offset = -11.f; break;
	case SurfaceMaterial::Concrete: offset = 3.f; break;
	case SurfaceMaterial::Paper: offset = -6.f; break;
	default: break;
	}
	// Deux métaux qui se rencontrent sonnent : le métal glissé sur le métal est le cas le plus bruyant.
	if (object == SurfaceMaterial::Metal && surface == SurfaceMaterial::Metal)
		offset += 9.f;
	else if ((object == SurfaceMaterial::Glass && surface == SurfaceMaterial::Metal) || (object == SurfaceMaterial::Ceramic && surface == SurfaceMaterial::Metal))
		offset += 3.f;
	if (sliding)
		offset -= 1.f;
	const float s = std::max(0.05f, speed);
	const float massBonus = std::clamp(std::log2(std::max(0.5f, massKg)) * 2.5f, -2.f, 9.f);
	const float core = std::clamp(SurfaceBaseDb(object) + 14.f * std::log2(s) + massBonus, 25.f, 104.f);
	return std::clamp(core + offset, 20.f, 116.f);
}

float ContactLowPassHz(SurfaceMaterial object, SurfaceMaterial surface) noexcept {
	float hz = std::min(SurfaceLowPassHz(object), SurfaceLowPassHz(surface));
	switch (surface) {
	case SurfaceMaterial::Fabric: hz = std::min(hz, 1800.f); break;
	case SurfaceMaterial::Wood: hz = std::min(hz, 5200.f); break;
	case SurfaceMaterial::Plastic: hz = std::min(hz, 6000.f); break;
	case SurfaceMaterial::Concrete: hz = std::min(hz, 7000.f); break;
	case SurfaceMaterial::Metal: hz = std::min(hz, 12000.f); break;
	case SurfaceMaterial::Paper: hz = std::min(hz, 3800.f); break;
	default: break;
	}
	return hz;
}

const char *IntegrityLabel(float integrity) {
	if (integrity <= 0.f)
		return "mute.integrity.broken";
	if (integrity < 25.f)
		return "mute.integrity.critical";
	if (integrity < 60.f)
		return "mute.integrity.cracked";
	return "mute.integrity.intact";
}

} // namespace mute
