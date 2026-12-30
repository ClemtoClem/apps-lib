#pragma once
/**
 * @file world_audio.hpp
 * @brief Fait entendre la simulation : traduit ses événements en sons placés, tient les sons
 *        continus (machines, gouttes, néons, souffle des créatures) et mesure le danger qui règle
 *        la musique.
 *
 * Rien n'est inventé pour l'ambiance qui puisse tromper : les bruits lointains du bâtiment ne
 * ressemblent à aucune créature.
 */
#include <cstdint>
#include <vector>

#include "mute/audio/sound_engine.hpp"
#include "mute/core/world.hpp"

namespace mute {

class WorldAudio {
public:
	explicit WorldAudio(SoundEngine &engine) : m_engine(engine) {}

	/// Nouveau niveau : oublie les sons continus du précédent.
	void Reset();
	/// Joue le son d'un événement, tel que l'entend `self`.
	void Hear(const SimEvent &event, const MissionSimulation &sim, uint16_t self);
	/// Auditeur, pièce, sons continus et danger. À appeler à chaque image.
	void Update(const MissionSimulation &sim, uint16_t self, const audio::ListenerPose &ears, float dt);
	/// Trajet : moteur, cahots et caisse étroite. `progress` : 0 départ … 1 arrivée.
	void Ride(float progress, const audio::ListenerPose &ears, float dt);
	/// Place la voix d'un coéquipier sur sa tête.
	void PlaceVoices(const MissionSimulation &sim, uint16_t self);

	[[nodiscard]] float Tension() const noexcept { return m_tension; }
	[[nodiscard]] bool Chased() const noexcept { return m_chase > 0.f; }

private:
	[[nodiscard]] float Occlusion(const MissionSimulation &sim, const FVector3 &from) const;
	void RefreshLoops(const MissionSimulation &sim, uint16_t self);
	void MeasureThreat(const MissionSimulation &sim, uint16_t self, float dt);

	SoundEngine &m_engine;
	audio::ListenerPose m_ears;
	std::vector<LoopSource> m_loops;
	Dice m_dice{99};
	float m_loopTimer = 0.f, m_farTimer = 15.f;
	float m_tension = 0.f, m_chase = 0.f;
};

} // namespace mute
