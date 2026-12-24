#pragma once
/**
 * @file game.hpp
 * @brief Simulation d'Ambre & Airain : duo de héros (Lio / Borka), combo en trois
 *        coups, automates d'airain (patrouille, poursuite, préparation, frappe,
 *        projection), caisses destructibles, collectibles, Colosse et phare.
 *
 * Sans GPU : testable seule. Le rendu lit l'état public et dessine les modèles.
 */
#include <algorithm>
#include <string>
#include <vector>

#include <physics/world.hpp>

#include "ambre/common.hpp"
#include "ambre/level.hpp"

namespace ambre {

struct Input {
	bool left = false;
	bool right = false;
	bool jumpHeld = false;
	bool jumpPressed = false;
	bool attackPressed = false;
	bool switchCharacter = false;
};

enum class GameState : uint8_t { Playing, LevelComplete, GameOver };

/// Caractéristiques d'un héros.
struct HeroStats {
	float speed;
	float jump;
	float reach;	   ///< portée d'un coup (m)
	int damage;		   ///< dégâts d'un coup simple
	float launch;	   ///< vitesse de projection d'un automate vaincu
	bool doubleJump;   ///< saut supplémentaire en l'air
	bool breaksHeavy;  ///< brise les caisses renforcées
	float halfWidth;   ///< demi-largeur du corps physique
};

[[nodiscard]] const HeroStats &StatsOf(Hero hero) noexcept;

struct PlayerState {
	math::FVector3 position{0.f, kPlayerHalfHeight, 0.f};
	math::FVector3 velocity{};
	float facing = 1.f; ///< +1 : à droite, −1 : à gauche
	bool grounded = false;
	bool moving = false;
	Hero hero = Hero::Lio;
	int hearts = kMaxHearts;
	float invulnerable = 0.f;
	float powered = 0.f;   ///< secondes de braise restantes
	float attacking = 0.f; ///< temps restant de l'animation du coup en cours
	float attackCooldown = 0.f;
	int combo = 0;			///< rang du coup courant (0, 1, 2 : coup final)
	float comboWindow = 0.f; ///< délai pour enchaîner le coup suivant
	bool airJumpUsed = false;
	float anim = 0.f;
	float switchFlash = 0.f;
};

enum class EnemyMode : uint8_t { Patrol, Chase, Windup, Strike, Recover, Stunned, Launched, Dead };

struct EnemyState {
	EnemyKind kind = EnemyKind::Soldier;
	EnemyMode mode = EnemyMode::Patrol;
	math::FVector3 position{}; ///< pieds
	math::FVector3 velocity{}; ///< projection (mode Launched)
	float minX = 0.f, maxX = 0.f;
	float direction = 1.f;
	float speed = 1.2f;
	float anim = 0.f;
	float timer = 0.f;
	float spin = 0.f;  ///< rotation accumulée pendant la projection
	float flash = 0.f; ///< éclat blanc après un coup reçu
	int health = 2;
	int maxHealth = 2;
	bool struck = false; ///< la frappe en cours a déjà touché

	[[nodiscard]] bool Alive() const noexcept { return mode != EnemyMode::Launched && mode != EnemyMode::Dead; }
	[[nodiscard]] bool Visible() const noexcept { return mode != EnemyMode::Dead; }
};

struct PickupState {
	math::FVector3 position{}; ///< base du modèle
	PickupType type = PickupType::Amber;
	bool taken = false;
	float phase = 0.f;
	float pop = 0.f; ///< > 0 : vient de jaillir d'une caisse (saut visuel)
};

struct CrateState {
	math::FVector3 center{};
	bool heavy = false;
	bool broken = false;
	PickupType drop = PickupType::Amber;
	physics::ColliderId collider = -1;
	float shake = 0.f; ///< coup reçu sans casser
};

struct ScorePopup {
	math::FVector3 position{};
	std::string text;
	float life = 1.4f;
	float total = 1.4f;
};

enum class BurstKind : uint8_t { Hit, Spark, Splinter, Amber, Slam, Ember };

/// Gerbe de particules à dessiner (le rendu interpole selon `life / total`).
struct Burst {
	math::FVector3 position{};
	BurstKind kind = BurstKind::Hit;
	float life = 0.5f;
	float total = 0.5f;
	float size = 1.f;
};

class Game {
public:
	/// Démarre un niveau (0..2) avec le score et les cœurs donnés.
	bool Start(int levelIndex, int score = 0, int hearts = kMaxHearts);

	/// Replace le joueur à l'abscisse `x` (outil de débogage / captures).
	void Teleport(float x);

	/// Avance la simulation d'un pas fixe.
	void Update(const Input &input, float dt);

	[[nodiscard]] const Level &GetLevel() const noexcept { return m_level; }
	[[nodiscard]] int LevelIndex() const noexcept { return m_level.index; }
	[[nodiscard]] GameState State() const noexcept { return m_state; }
	[[nodiscard]] bool Powered() const noexcept { return m_player.powered > 0.f; }
	[[nodiscard]] float PowerRatio() const noexcept { return std::min(1.f, m_player.powered / kPowerDuration); }
	/// Le phare peut être rallumé : assez d'ambre et Colosse vaincu (le cas échéant).
	[[nodiscard]] bool GoalReady() const noexcept { return m_amber >= m_required && !BossAlive(); }
	[[nodiscard]] bool BossAlive() const noexcept;
	/// Colosse du niveau (nullptr si aucun).
	[[nodiscard]] const EnemyState *Boss() const noexcept;
	/// Le joueur est entré dans l'arène du Colosse.
	[[nodiscard]] bool BossEngaged() const noexcept { return m_bossEngaged; }

	PlayerState m_player;
	std::vector<EnemyState> m_enemies;
	std::vector<PickupState> m_pickups;
	std::vector<CrateState> m_crates;
	std::vector<ScorePopup> m_popups;
	std::vector<Burst> m_bursts;

	int m_score = 0;
	int m_amber = 0;
	int m_required = 8;
	int m_bestCombo = 0;
	int m_chain = 0;		 ///< coups portés sans être touché
	float m_chainTimer = 0.f; ///< la chaîne retombe à 0 après un délai sans coup
	float m_elapsed = 0.f;
	float m_shake = 0.f; ///< secousse de caméra demandée (0..1)
	std::string m_hint;
	float m_hintTimer = 0.f;

private:
	void BuildWorld();
	void SnapEnemies();
	void UpdatePlayer(const Input &input, float dt);
	void UpdateEnemies(float dt);
	void UpdateEnemy(EnemyState &enemy, float dt);
	void UpdatePickups(float dt);
	void Attack();
	void HitEnemy(EnemyState &enemy, int damage, bool finisher);
	void BreakCrate(CrateState &crate);
	void HurtPlayer(const math::FVector3 &from);
	void Respawn();
	void AddHint(std::string_view key, int value = 0);
	void AddPopup(const math::FVector3 &position, std::string text);
	void AddBurst(const math::FVector3 &position, BurstKind kind, float size = 1.f);
	[[nodiscard]] float GroundAt(float x, float fromY) const;
	[[nodiscard]] bool CrateBlocks(float x, float feetY, float halfWidth) const;
	[[nodiscard]] float StrikeRange(const EnemyState &enemy) const noexcept;
	[[nodiscard]] float BodyHeight(const EnemyState &enemy) const noexcept;

	physics::World m_world;
	physics::BodyId m_body = -1;
	float m_respawnX = 0.f;
	float m_jumpCooldown = 0.f;
	float m_hintCooldown = 0.f;
	bool m_bossEngaged = false;
	GameState m_state = GameState::Playing;
	Level m_level;
};

} // namespace ambre
