#pragma once
/// @file support.hpp
/// @brief Outils communs des tests de MUTE.
#include <algorithm>
#include <cmath>
#include <vector>

#include "mute/core/world.hpp"

namespace mute::test {

inline PlayerSimInput Look(const FVector3 &from, const FVector3 &to, float forward = 0.f, uint16_t flags = 0) {
	const FVector3 d = to - from;
	PlayerSimInput in;
	in.yaw = std::atan2(-d.x, -d.z);
	in.pitch = std::atan2(d.y, std::hypot(d.x, d.z));
	in.moveForward = forward;
	in.flags = flags;
	return in;
}

inline void Run(MissionSimulation &sim, float seconds) {
	for (int i = 0; i < int(seconds * kSimHz); ++i)
		sim.Step(kSimDt);
}

/// Avance jusqu'à ce que `done` soit vrai, `seconds` au plus.
template <typename Pred> bool Until(MissionSimulation &sim, float seconds, Pred done) {
	for (int i = 0; i < int(seconds * kSimHz); ++i) {
		if (done())
			return true;
		sim.Step(kSimDt);
	}
	return done();
}

inline FVector3 Eye(const MissionSimulation &sim, uint16_t id) {
	const PlayerView p = *sim.Player(id);
	return p.feet + FVector3{0.f, p.eyeHeight, 0.f};
}

inline int Count(const std::vector<SimEvent> &events, SimEvent::Type type) {
	return int(std::count_if(events.begin(), events.end(), [&](const SimEvent &e) { return e.type == type; }));
}

/// Sélectionne un emplacement 1 à 4 (touche 1-4) : échange l'outil en main avec ce slot.
inline void SelectSlot(MissionSimulation &sim, uint16_t id, uint8_t slot) {
	PlayerSimInput in;
	if (const auto p = sim.Player(id)) {
		in.yaw = p->yaw;
		in.pitch = p->pitch;
	}
	in.slot = slot;
	in.flags = net::kInputSlotSelect;
	sim.SetPlayerInput(id, in);
	sim.Step(kSimDt);
	in.flags = 0;
	sim.SetPlayerInput(id, in);
	sim.Step(kSimDt);
}

/// Un appui bref, en regardant `to`.
inline void Press(MissionSimulation &sim, uint16_t id, const FVector3 &to, uint16_t flags = net::kInputInteract, uint8_t slot = 0) {
	PlayerSimInput in = Look(Eye(sim, id), to);
	in.slot = slot;
	sim.SetPlayerInput(id, in);
	sim.Step(kSimDt);
	in.flags = flags;
	sim.SetPlayerInput(id, in);
	sim.Step(kSimDt);
	sim.Step(kSimDt);
	in.flags = 0;
	sim.SetPlayerInput(id, in);
	sim.Step(kSimDt);
}

/// Mission dans le petit niveau de deux pièces (10 m sur 8, passage au centre), sans créature.
inline void StartSmall(MissionSimulation &sim, Difficulty difficulty = Difficulty::Standard, int players = 1, uint32_t quota = 0) {
	MissionSetup setup;
	setup.difficulty = difficulty;
	setup.quota = quota;
	sim.Reset(BuiltinFacilityLevel(), setup, GameMode::Solo);
	sim.SetDirector(false);
	for (int i = 1; i <= players; ++i)
		(void)sim.AddPlayer(uint16_t(i), "robot-" + std::to_string(i));
	sim.BeginMission();
	Run(sim, 0.6f); // les objets se posent
	(void)sim.TakeEvents();
}

} // namespace mute::test
