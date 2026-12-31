#pragma once
/**
 * @file bot.hpp
 * @brief Joueur automatique : va chercher des objets, les rapporte, fuit et se cache. Il passe par
 *        les mêmes commandes qu'un humain (`PlayerSimInput`) et ne sait des créatures que ce qu'il
 *        voit ou entend. Il sert à étalonner la difficulté (`mute --simulate`) et aux tests.
 */
#include <optional>
#include <string>

#include "mute/core/world.hpp"

namespace mute {

class Bot {
public:
	explicit Bot(uint16_t player, uint64_t seed) : m_player(player), m_dice(seed) {}
	/// Commandes de ce pas de simulation.
	[[nodiscard]] PlayerSimInput Think(const MissionSimulation &sim, float dt);
	/// Intention en cours, pour le journal.
	[[nodiscard]] std::string Describe() const;

private:
	enum class Plan : uint8_t { Loot, Return, Flee, Hide, Revive, Sell };
	void Choose(const MissionSimulation &sim, const PlayerView &me);
	void Notice(const MissionSimulation &sim, const PlayerView &me, float dt);
	/// Avance vers `goal` ; vrai une fois arrivé.
	bool Go(const MissionSimulation &sim, const PlayerView &me, const FVector3 &goal, float close, PlayerSimInput &out);

	uint16_t m_player;
	Dice m_dice;
	Plan m_plan = Plan::Loot;
	uint16_t m_item = 0, m_mate = 0;
	float m_choose = 0.f, m_repath = 0.f, m_alarm = 0.f, m_hide = 0.f, m_press = 0.f, m_yaw = 0.f, m_pitch = 0.f, m_stuck = 0.f, m_dodge = 0.f, m_fright = 0.f;
	std::optional<MonsterView> m_threat;
	FVector3 m_goal{}, m_pathGoal{};
	std::vector<FVector3> m_path;
	size_t m_step = 0;
	std::vector<uint16_t> m_ignored; ///< objets jugés hors d'atteinte
};

struct SimulationReport {
	bool success = false;
	float seconds = 0.f;
	uint32_t quota = 0, collected = 0, broken = 0;
	int downs = 0, hunts = 0, screams = 0, monsters = 0;
	float tension = 0.f;	 ///< moyenne
	float longestCalm = 0.f; ///< plus longue durée sans pression (s)
};

/// Joue une mission entière avec `players` robots automatiques.
[[nodiscard]] SimulationReport SimulateMission(const MissionSetup &setup, int players);

} // namespace mute
