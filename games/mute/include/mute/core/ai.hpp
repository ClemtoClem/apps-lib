#pragma once
/**
 * @file ai.hpp
 * @brief Cerveau d'une créature : ronde → enquête → fouille → poursuite → attaque, plus le cri
 *        et la fuite. Logique pure, sans lien avec la physique : le monde fournit ce qu'elle
 *        perçoit (`Senses`), le cerveau rend ce qu'elle veut (`Intent`).
 *
 * L'attention (`Awareness`) monte tant qu'un robot est visible : être aperçu un instant n'est pas
 * être repéré, ce qui laisse le temps de se cacher. De même, un bruit à peine audible ou une lampe
 * lointaine doit se répéter pour la détourner de sa ronde.
 */
#include <cstdint>

#include "mute/core/monsters.hpp"

namespace mute {

/// L'ordre est transmis sur le réseau.
enum class AIState : uint8_t { Patrol, Investigate, Search, Chase, Attack, Scream, Retreat, Count };

[[nodiscard]] const char *AIStateName(AIState state) noexcept;

struct Senses {
	math::FVector3 self{};	 ///< ses pieds
	bool arrived = false;	 ///< elle a atteint la destination de son intention (ou n'y arrive pas)
	// Ouïe : le bruit le plus fort qu'elle distingue (déjà comparé au masque des machines).
	bool heard = false;
	float heardDb = -120.f;
	math::FVector3 heardAt{};
	uint16_t heardPlayer = 0; ///< 0 : bruit sans auteur (créature, objet qui tombe seul)
	// Vue : le robot le plus exposé.
	uint16_t seenPlayer = 0;
	math::FVector3 seenAt{};
	float seenDistance = 1e9f;
	float visibility = 0.f;	  ///< 0..1 : vitesse à laquelle l'attention monte
	// Lumière.
	bool lamp = false;		  ///< une lampe l'attire
	math::FVector3 lampAt{};
	uint16_t lampPlayer = 0;
	float glare = 0.f;		  ///< 0..1 : elle est elle-même éclairée
	math::FVector3 glareFrom{};
	// Proie poursuivie.
	bool targetAlive = false;
	math::FVector3 targetAt{};
	float targetDistance = 1e9f; ///< à portée directe, sinon 1e9
	bool mayChase = true;		 ///< faux : assez de créatures poursuivent déjà
};

struct Intent {
	math::FVector3 goal{};
	float speed = 0.f;
	bool move = false;
	bool wantsGoal = false;	 ///< ronde ou fouille terminée : le monde choisit un nouveau point
	bool strike = false;	 ///< le coup part maintenant
	bool screamed = false;	 ///< le cri commence maintenant
	bool spotted = false;	 ///< vient de repérer une proie
	bool face = false;
	math::FVector3 toward{};
};

class MonsterBrain {
public:
	explicit MonsterBrain(Species species = Species::Listener) : m_species(species) {}

	/// Avance de `dt` ; `def` : la fiche de son espèce, réglée par la difficulté.
	Intent Update(float dt, const Senses &senses, const SpeciesDefinition &def);
	Intent Update(float dt, const Senses &senses) { return Update(dt, senses, SpeciesDef(m_species)); }

	void SetGoal(const math::FVector3 &goal) noexcept { m_goal = goal; }
	/// Envoie la créature vers un endroit (directeur), sauf si elle est occupée.
	void Lure(const math::FVector3 &goal) noexcept;
	/// Lui fait quitter les lieux sans hâte : une ronde vers `goal`, curiosité et soupçons oubliés.
	void MoveOn(const math::FVector3 &goal) noexcept;
	/// La fait partir : proie à terre, moment de répit.
	void Withdraw(const math::FVector3 &away, float seconds) noexcept;
	/// État reçu du réseau.
	void Mirror(AIState state, uint16_t target, float awareness, const math::FVector3 &goal) noexcept;

	[[nodiscard]] Species Kind() const noexcept { return m_species; }
	[[nodiscard]] AIState State() const noexcept { return m_state; }
	[[nodiscard]] uint16_t Target() const noexcept { return m_target; }
	[[nodiscard]] float Awareness() const noexcept { return m_awareness; }
	[[nodiscard]] const math::FVector3 &Goal() const noexcept { return m_goal; }
	[[nodiscard]] float StateTime() const noexcept { return m_time; }
	/// Temps depuis la dernière perception de la proie (s).
	[[nodiscard]] float Blind() const noexcept { return m_blind; }
	[[nodiscard]] bool Hunting() const noexcept { return m_state == AIState::Chase || m_state == AIState::Attack; }

private:
	void Enter(AIState next) noexcept;

	Species m_species;
	AIState m_state = AIState::Patrol;
	uint16_t m_target = 0;
	math::FVector3 m_goal{};
	float m_awareness = 0.f, m_time = 0.f, m_blind = 0.f, m_recovery = 0.f, m_screamRest = 0.f, m_retreat = 0.f, m_pause = 0.f;
	float m_interest = 0.f; ///< curiosité pour les bruits et les lampes, 0 … 2
	int m_searches = 0;
	bool m_struck = false;
};

} // namespace mute
