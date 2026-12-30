#pragma once
/**
 * @file director.hpp
 * @brief Rythme d'une mission. Le directeur mesure la pression subie par l'escouade et alterne
 *        montée, paroxysme et répit : il fait entrer les créatures, en envoie rôder près des robots
 *        quand il ne se passe rien, et les écarte après un moment intense. Il ne triche ni sur
 *        leurs sens ni sur leurs coups.
 */
#include <cstdint>

#include "mute/core/rules.hpp"

namespace mute {

/// Quota d'une mission, arrondi à la cinquantaine : la valeur du lieu, la difficulté, l'effectif.
[[nodiscard]] uint32_t QuotaFor(uint32_t lootValue, const Rules &rules, int players) noexcept;

class Director {
public:
	enum class Phase : uint8_t { Build, Peak, Relax };
	struct Input {
		float pressure = 0.f; ///< 0..1 : proximité et chasse, à cet instant
		int monsters = 0;
		int players = 1;
		float elapsed = 0.f;
		bool evacuating = false;
	};
	struct Orders {
		bool spawn = false;	 ///< une créature entre, loin des robots
		bool visit = false;	 ///< trop calme : la plus proche vient rôder
		bool leave = false;	 ///< début d'un répit : celles qui ne chassent plus s'éloignent
	};

	/// `rooms` : un petit lieu ne supporte pas autant de créatures.
	void Reset(const Rules &rules, int rooms = 40) noexcept;
	Orders Update(float dt, const Input &in) noexcept;
	[[nodiscard]] float Tension() const noexcept { return m_tension; }
	[[nodiscard]] Phase Current() const noexcept { return m_phase; }
	[[nodiscard]] int MonsterCap(int players) const noexcept;
	[[nodiscard]] int StartCount(int players) const noexcept;

private:
	Rules m_rules;
	Phase m_phase = Phase::Build;
	int m_rooms = 40;
	float m_tension = 0.f, m_phaseTime = 0.f, m_sinceSpawn = 0.f, m_quiet = 0.f;
	float m_siege = 0.f; ///< durée d'une présence proche sans chasse (s)
};

} // namespace mute
