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
	return all;
}

// Poids par lieu, dans l'ordre de Species.
constexpr float kWeights[size_t(MapId::Count)][size_t(Species::Count)] = {
	{3.f, 1.f, 1.f, 1.5f, 0.5f, 1.f},	// Facility
	{1.f, 2.f, 2.f, 1.f, 1.5f, 1.f},	// Mall
	{1.5f, 1.f, 1.f, 2.f, 1.f, 2.f},	// Apartments
	{1.5f, 1.5f, 2.f, 1.f, 1.f, 1.f},	// Offices
	{1.f, 1.f, 2.f, 0.5f, 1.f, 2.5f},	// Museum
	{2.5f, 1.5f, 1.f, 1.f, 2.f, 0.5f},	// PowerPlant
	{1.5f, 1.f, 1.f, 2.f, 1.5f, 1.5f},	// Research
	{2.f, 0.5f, 0.5f, 3.f, 1.5f, 1.f},	// WaterWorks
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
