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
}};

} // namespace

const ItemDefinition &ItemDef(ItemKind kind) {
	const size_t i = std::min(size_t(kind), kItems.size() - 1);
	return kItems[i];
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
	if (has("Toolbox"))
		return ItemKind::Toolbox;
	return ItemKind::Vase;
}

const char *SurfaceMaterialId(SurfaceMaterial material) {
	switch (material) {
	case SurfaceMaterial::Glass: return "glass";
	case SurfaceMaterial::Ceramic: return "ceramic";
	case SurfaceMaterial::Metal: return "metal";
	case SurfaceMaterial::Electronics: return "electronics";
	case SurfaceMaterial::Wood: return "wood";
	}
	return "ceramic";
}

float SurfaceBaseDb(SurfaceMaterial material) {
	switch (material) {
	case SurfaceMaterial::Glass: return 82.f;
	case SurfaceMaterial::Ceramic: return 78.f;
	case SurfaceMaterial::Metal: return 86.f;
	case SurfaceMaterial::Electronics: return 72.f;
	case SurfaceMaterial::Wood: return 74.f;
	}
	return 75.f;
}

float SurfaceLowPassHz(SurfaceMaterial material) {
	switch (material) {
	case SurfaceMaterial::Glass: return 15000.f;
	case SurfaceMaterial::Ceramic: return 9000.f;
	case SurfaceMaterial::Metal: return 12000.f;
	case SurfaceMaterial::Electronics: return 6500.f;
	case SurfaceMaterial::Wood: return 4500.f;
	}
	return 8000.f;
}

float ImpactSafeSpeed(SurfaceMaterial material) {
	switch (material) {
	case SurfaceMaterial::Glass: return 1.1f;
	case SurfaceMaterial::Ceramic: return 1.8f;
	case SurfaceMaterial::Metal: return 3.0f;
	case SurfaceMaterial::Electronics: return 2.0f;
	case SurfaceMaterial::Wood: return 2.2f;
	}
	return 2.f;
}

float ImpactDamage(float speed, float fragility, SurfaceMaterial material) {
	const float over = speed - ImpactSafeSpeed(material);
	if (over <= 0.f)
		return 0.f;
	// Au-delà du seuil, les dégâts croissent quadratiquement avec la vitesse.
	return (over * over * 3.2f + over * 4.5f) * std::clamp(fragility, 0.f, 1.5f);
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
