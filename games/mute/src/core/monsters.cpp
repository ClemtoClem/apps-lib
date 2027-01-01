// Définitions de mute/core/monsters.hpp
#include "mute/core/monsters.hpp"

#include <algorithm>
#include <array>

namespace mute {

namespace {

std::array<SpeciesDefinition, size_t(Species::Count)> MakeCatalog() {
	std::array<SpeciesDefinition, size_t(Species::Count)> all{};
	{
		SpeciesDefinition &s = all[size_t(Species::Listener)];
		s.kind = Species::Listener;
		s.id = "listener";
		s.half = {0.38f, 0.95f, 0.38f};
		s.patrolSpeed = 1.15f;
		s.searchSpeed = 2.3f;
		s.chaseSpeed = 4.5f;
		s.hearingDb = 33.f;
		s.chargeDb = 47.f;
		s.sight = 0.f;
		s.reach = 1.75f;
		s.damage = 38.f;
		s.windup = 0.55f;
		s.recovery = 2.f;
		s.memory = 4.f;
		s.growlDb = 56.f;
		s.growlEvery = 8.f;
		s.stepDb = 50.f;
		s.stride = 1.15f;
		s.threat = 1.1f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Moth)];
		s.kind = Species::Moth;
		s.alert = 0.9f;
		s.id = "moth";
		s.half = {0.4f, 0.8f, 0.4f};
		s.patrolSpeed = 1.4f;
		s.searchSpeed = 2.4f;
		s.chaseSpeed = 4.f;
		s.hearingDb = 58.f;
		s.sight = 7.f;
		s.sightCos = -0.2f;
		s.darkSight = 0.12f;
		s.lightRange = 20.f;
		s.damage = 22.f;
		s.windup = 0.45f;
		s.recovery = 1.6f;
		s.memory = 3.5f;
		s.growlDb = 50.f;
		s.growlEvery = 6.f;
		s.stepDb = 44.f;
		s.stride = 0.9f;
		s.flies = true;
		s.threat = 0.9f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Watcher)];
		s.kind = Species::Watcher;
		s.alert = 1.1f;
		s.id = "watcher";
		s.half = {0.4f, 1.f, 0.4f};
		s.patrolSpeed = 1.3f;
		s.searchSpeed = 1.9f;
		s.chaseSpeed = 3.9f;
		s.hearingDb = 46.f;
		s.sight = 16.f;
		s.sightCos = 0.45f;
		s.darkSight = 0.3f;
		s.reach = 1.8f;
		s.damage = 45.f;
		s.windup = 0.7f;
		s.recovery = 2.2f;
		s.memory = 7.f;
		s.growlDb = 54.f;
		s.growlEvery = 11.f;
		s.stepDb = 58.f; // pas lourds : on l'entend venir
		s.stride = 1.3f;
		s.threat = 1.2f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Crawler)];
		s.kind = Species::Crawler;
		s.alert = 1.4f;
		s.id = "crawler";
		s.half = {0.36f, 0.32f, 0.36f};
		s.patrolSpeed = 1.8f;
		s.searchSpeed = 3.f;
		s.chaseSpeed = 5.f;
		s.hearingDb = 42.f;
		s.sight = 9.f;
		s.sightCos = 0.f;
		s.darkSight = 0.5f;
		s.reach = 1.3f;
		s.damage = 12.f;
		s.windup = 0.3f;
		s.recovery = 0.8f;
		s.memory = 4.f;
		s.fleeAfterHit = 5.f;
		s.growlDb = 46.f;
		s.growlEvery = 5.f;
		s.stepDb = 45.f;
		s.stride = 0.55f;
		s.threat = 0.6f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Howler)];
		s.kind = Species::Howler;
		s.alert = 1.2f;
		s.id = "howler";
		s.half = {0.34f, 1.05f, 0.34f};
		s.patrolSpeed = 1.f;
		s.searchSpeed = 1.8f;
		s.chaseSpeed = 3.6f;
		s.hearingDb = 48.f;
		s.sight = 13.f;
		s.sightCos = 0.2f;
		s.darkSight = 0.4f;
		s.reach = 1.8f;
		s.damage = 28.f;
		s.windup = 0.6f;
		s.recovery = 1.8f;
		s.memory = 5.f;
		s.screamDb = 97.f;
		s.growlDb = 58.f;
		s.growlEvery = 13.f;
		s.stepDb = 46.f;
		s.stride = 1.2f;
		s.threat = 1.1f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Shade)];
		s.kind = Species::Shade;
		s.id = "shade";
		s.half = {0.32f, 0.95f, 0.32f};
		s.patrolSpeed = 1.5f;
		s.searchSpeed = 2.2f;
		s.chaseSpeed = 4.4f;
		s.hearingDb = 50.f;
		s.sight = 11.f;
		s.sightCos = -0.5f;
		s.darkSight = 1.f;
		s.fearsLight = true;
		s.lightRange = 9.f;
		s.alert = 0.8f;
		s.damage = 32.f;
		s.windup = 0.5f;
		s.recovery = 1.6f;
		s.memory = 6.f;
		s.growlDb = 47.f;
		s.growlEvery = 10.f;
		s.stepDb = 36.f; // presque silencieuse : c'est son souffle qui la trahit
		s.stride = 1.1f;
		s.threat = 1.3f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Serpent)];
		s.kind = Species::Serpent;
		s.id = "serpent";
		s.half = {0.78f, 0.55f, 0.78f};
		s.patrolSpeed = 1.6f;
		s.searchSpeed = 2.8f;
		s.chaseSpeed = 5.4f;
		s.hearingDb = 56.f;
		s.chargeDb = 78.f;
		s.sight = 10.f;
		s.sightCos = 0.15f;
		s.darkSight = 0.25f;
		s.alert = 0.9f;
		s.reach = 3.6f;
		s.damage = 62.f;
		s.windup = 0.55f;
		s.recovery = 1.5f;
		s.memory = 8.f;
		s.growlDb = 62.f;
		s.growlEvery = 9.f;
		s.stepDb = 60.f;
		s.stride = 2.f;
		s.threat = 2.1f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Skeleton)];
		s.kind = Species::Skeleton;
		s.id = "skeleton";
		s.half = {0.28f, 0.92f, 0.28f};
		s.patrolSpeed = 1.4f; s.searchSpeed = 2.7f; s.chaseSpeed = 4.7f;
		s.hearingDb = 44.f; s.sight = 13.f; s.sightCos = 0.35f; s.darkSight = 0.45f;
		s.alert = 1.25f; s.reach = 1.6f; s.damage = 26.f; s.windup = 0.35f; s.recovery = 1.05f; s.memory = 7.f;
		s.growlDb = 54.f; s.growlEvery = 7.f; s.stepDb = 52.f; s.stride = 1.f; s.threat = 1.1f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Doll)];
		s.kind = Species::Doll;
		s.id = "doll";
		s.half = {0.24f, 0.65f, 0.24f};
		s.patrolSpeed = 1.f; s.searchSpeed = 2.f; s.chaseSpeed = 4.9f;
		s.hearingDb = 50.f; s.sight = 8.5f; s.sightCos = 0.3f; s.darkSight = 0.75f;
		s.alert = 1.6f; s.reach = 1.4f; s.damage = 20.f; s.windup = 0.3f; s.recovery = 0.85f; s.memory = 8.f;
		s.growlDb = 46.f; s.growlEvery = 6.f; s.stepDb = 32.f; s.stride = 0.65f; s.threat = 0.9f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Reaper)];
		s.kind = Species::Reaper;
		s.id = "reaper";
		s.half = {0.36f, 1.15f, 0.36f};
		s.patrolSpeed = 0.9f; s.searchSpeed = 1.7f; s.chaseSpeed = 4.2f;
		s.hearingDb = 40.f; s.sight = 15.f; s.sightCos = 0.25f; s.darkSight = 0.8f;
		s.alert = 0.7f; s.reach = 2.4f; s.damage = 55.f; s.windup = 0.75f; s.recovery = 1.7f; s.memory = 15.f;
		s.growlDb = 46.f; s.growlEvery = 12.f; s.stepDb = 44.f; s.stride = 1.5f; s.threat = 2.2f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::FleshMass)];
		s.kind = Species::FleshMass;
		s.id = "flesh_mass";
		s.half = {0.55f, 1.f, 0.55f};
		s.patrolSpeed = 0.8f; s.searchSpeed = 1.4f; s.chaseSpeed = 2.7f;
		s.hearingDb = 48.f; s.sight = 11.f; s.sightCos = -0.1f; s.darkSight = 0.4f;
		s.alert = 0.9f; s.reach = 2.f; s.damage = 34.f; s.windup = 0.6f; s.recovery = 1.6f; s.memory = 9.f;
		s.growlDb = 60.f; s.growlEvery = 6.f; s.stepDb = 62.f; s.stride = 1.4f; s.threat = 2.f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Banshee)];
		s.kind = Species::Banshee;
		s.id = "banshee";
		s.half = {0.32f, 0.95f, 0.32f};
		s.patrolSpeed = 1.5f; s.searchSpeed = 2.6f; s.chaseSpeed = 4.4f;
		s.hearingDb = 42.f; s.sight = 12.f; s.sightCos = 0.1f; s.darkSight = 0.6f;
		s.alert = 1.f; s.reach = 1.7f; s.damage = 24.f; s.windup = 0.45f; s.recovery = 1.4f; s.memory = 6.f;
		s.screamDb = 88.f; s.growlDb = 55.f; s.growlEvery = 7.f; s.stepDb = 30.f; s.stride = 1.1f; s.flies = true; s.threat = 1.3f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Gargoyle)];
		s.kind = Species::Gargoyle;
		s.id = "gargoyle";
		s.half = {0.42f, 0.85f, 0.42f};
		s.patrolSpeed = 0.7f; s.searchSpeed = 1.8f; s.chaseSpeed = 5.f;
		s.hearingDb = 34.f; s.sight = 12.f; s.sightCos = 0.2f; s.darkSight = 0.7f;
		s.alert = 0.6f; s.reach = 1.7f; s.damage = 40.f; s.windup = 0.5f; s.recovery = 1.6f; s.memory = 7.f;
		s.growlDb = 48.f; s.growlEvery = 12.f; s.stepDb = 56.f; s.stride = 1.2f; s.threat = 1.4f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Ghoul)];
		s.kind = Species::Ghoul;
		s.id = "ghoul";
		s.half = {0.3f, 0.85f, 0.3f};
		s.patrolSpeed = 1.6f; s.searchSpeed = 3.f; s.chaseSpeed = 5.2f;
		s.hearingDb = 36.f; s.sight = 10.f; s.sightCos = 0.35f; s.darkSight = 0.55f;
		s.alert = 1.5f; s.reach = 1.5f; s.damage = 22.f; s.windup = 0.3f; s.recovery = 0.8f; s.memory = 5.f;
		s.growlDb = 50.f; s.growlEvery = 5.f; s.stepDb = 42.f; s.stride = 0.9f; s.threat = 1.f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Spectre)];
		s.kind = Species::Spectre;
		s.id = "spectre";
		s.half = {0.3f, 0.95f, 0.3f};
		s.patrolSpeed = 1.3f; s.searchSpeed = 2.2f; s.chaseSpeed = 3.8f;
		s.hearingDb = 52.f; s.sight = 8.f; s.sightCos = -0.2f; s.darkSight = 1.f;
		s.alert = 1.f; s.reach = 1.7f; s.damage = 30.f; s.windup = 0.5f; s.recovery = 1.5f; s.memory = 10.f;
		s.growlDb = 44.f; s.growlEvery = 9.f; s.stepDb = 26.f; s.stride = 1.3f; s.flies = true; s.threat = 1.4f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::AnimatedArmor)];
		s.kind = Species::AnimatedArmor;
		s.id = "animated_armor";
		s.half = {0.34f, 1.05f, 0.34f};
		s.patrolSpeed = 1.1f; s.searchSpeed = 2.f; s.chaseSpeed = 4.f;
		s.hearingDb = 58.f; s.chargeDb = 92.f; s.sight = 14.f; s.sightCos = 0.2f; s.darkSight = 0.25f;
		s.alert = 1.f; s.reach = 1.8f; s.damage = 48.f; s.windup = 0.65f; s.recovery = 1.9f; s.memory = 8.f;
		s.growlDb = 58.f; s.growlEvery = 9.f; s.stepDb = 66.f; s.stride = 1.3f; s.threat = 1.6f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::Zombie)];
		s.kind = Species::Zombie;
		s.id = "zombie";
		s.half = {0.33f, 0.95f, 0.33f};
		s.patrolSpeed = 0.8f; s.searchSpeed = 1.5f; s.chaseSpeed = 3.3f;
		s.hearingDb = 40.f; s.sight = 10.f; s.sightCos = 0.25f; s.darkSight = 0.3f;
		s.alert = 0.8f; s.reach = 1.6f; s.damage = 30.f; s.windup = 0.6f; s.recovery = 1.6f; s.memory = 8.f;
		s.growlDb = 53.f; s.growlEvery = 6.f; s.stepDb = 50.f; s.stride = 0.9f; s.threat = 1.2f;
	}
	{
		SpeciesDefinition &s = all[size_t(Species::FleshHead)];
		s.kind = Species::FleshHead;
		s.id = "flesh_head";
		s.half = {0.22f, 0.22f, 0.22f};
		s.patrolSpeed = 1.8f; s.searchSpeed = 3.f; s.chaseSpeed = 4.9f;
		s.hearingDb = 70.f; s.chargeDb = 140.f; s.sight = 0.f; s.darkSight = 0.f;
		s.lightRange = 0.f; s.alert = 2.f; s.reach = 0.5f; s.damage = 14.f; s.windup = 0.1f; s.recovery = 0.f; s.memory = 999.f;
		s.growlDb = 46.f; s.growlEvery = 4.f; s.stepDb = 38.f; s.stride = 0.6f; s.threat = 0.4f;
	}
	return all;
}

// Poids par lieu, dans l'ordre de Species.
constexpr float kWeights[size_t(MapId::Count)][size_t(Species::Count)] = {
	// Listener, Moth, Watcher, Crawler, Howler, Shade, Serpent | Skeleton, Doll, Reaper, FleshMass, Banshee, Gargoyle, Ghoul, Spectre, Armor, Zombie, FleshHead
	{3.f, 1.f, 1.f, 1.5f, 0.5f, 1.f, 0.f, 0.6f, 0.f, 0.f, 0.2f, 0.f, 0.f, 0.4f, 0.f, 0.2f, 0.6f, 0.f}, // Facility
	{1.f, 2.f, 2.f, 1.f, 1.5f, 1.f, 0.f, 0.3f, 1.2f, 0.f, 0.3f, 0.2f, 0.f, 0.4f, 0.4f, 0.2f, 0.5f, 0.f}, // Mall
	{1.5f, 1.f, 1.f, 2.f, 1.f, 2.f, 0.f, 0.4f, 1.5f, 0.f, 0.5f, 0.8f, 0.f, 0.6f, 0.8f, 0.f, 1.f, 0.f}, // Apartments
	{1.5f, 1.5f, 2.f, 1.f, 1.f, 1.f, 0.f, 0.3f, 0.8f, 0.f, 0.3f, 0.3f, 0.f, 0.3f, 0.6f, 0.2f, 0.5f, 0.f}, // Offices
	{1.f, 1.f, 2.f, 0.5f, 1.f, 2.5f, 0.f, 0.8f, 0.5f, 0.5f, 0.3f, 0.5f, 1.f, 0.3f, 0.8f, 1.2f, 0.3f, 0.f}, // Museum
	{2.5f, 1.5f, 1.f, 1.f, 2.f, 0.5f, 0.f, 0.5f, 0.f, 0.f, 0.5f, 0.2f, 0.2f, 0.8f, 0.2f, 0.6f, 0.8f, 0.f}, // PowerPlant
	{1.5f, 1.f, 1.f, 2.f, 1.5f, 1.5f, 0.f, 0.3f, 0.4f, 0.f, 1.5f, 0.5f, 0.f, 0.6f, 0.6f, 0.2f, 0.8f, 0.f}, // Research
	{2.f, 0.5f, 0.5f, 3.f, 1.5f, 1.f, 0.f, 0.3f, 0.f, 0.2f, 0.8f, 0.4f, 0.f, 1.2f, 0.8f, 0.2f, 1.f, 0.f}, // WaterWorks
	{2.f, 1.f, 2.f, 1.f, 1.5f, 2.5f, 0.2f, 1.5f, 2.f, 1.f, 0.8f, 2.f, 0.4f, 1.f, 1.5f, 0.4f, 0.5f, 0.f}, // HauntedHouse
	{1.5f, 1.f, 2.f, 1.f, 1.5f, 2.f, 1.8f, 1.8f, 0.5f, 1.6f, 0.5f, 1.f, 1.6f, 0.8f, 0.8f, 2.f, 0.3f, 0.f}, // Castle
	{1.5f, 1.f, 1.f, 2.f, 2.5f, 1.f, 2.5f, 0.6f, 0.8f, 0.8f, 1.2f, 0.6f, 0.2f, 1.8f, 0.2f, 0.2f, 1.8f, 0.f}, // Farm
	{1.f, 1.5f, 2.f, 1.5f, 1.f, 1.5f, 2.2f, 0.5f, 1.2f, 0.2f, 0.8f, 0.8f, 0.5f, 0.7f, 0.5f, 0.5f, 0.8f, 0.f}, // University
	{1.f, 0.4f, 1.5f, 1.f, 1.f, 2.f, 0.6f, 2.5f, 0.3f, 1.8f, 1.2f, 1.f, 0.8f, 1.5f, 1.8f, 0.8f, 0.8f, 0.f}, // Crypt
	{1.5f, 0.8f, 2.f, 1.5f, 1.5f, 1.5f, 0.f, 0.5f, 2.4f, 0.7f, 1.6f, 1.5f, 0.3f, 1.f, 1.f, 0.3f, 1.2f, 0.f}, // Asylum
};
} // namespace

const SpeciesDefinition &SpeciesDef(Species species) noexcept {
	static const std::array<SpeciesDefinition, size_t(Species::Count)> kCatalog = MakeCatalog();
	return kCatalog[std::min(size_t(species), kCatalog.size() - 1)];
}

float SpeciesWeight(MapId map, Species species) noexcept {
	return map < MapId::Count && species < Species::Count ? kWeights[size_t(map)][size_t(species)] : 0.f;
}

} // namespace mute
