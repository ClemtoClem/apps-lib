#pragma once
/**
 * @file game.hpp
 * @brief Simulation du remake : joueur (Astérix ou Obélix), physique du décor,
 *        ennemis romains, collectibles (casques romains, potions, jambons), objectif.
 *
 * Sans GPU : testable seule. Le rendu lit l'état public et dessine les modèles.
 */
#include <algorithm>
#include <string>
#include <vector>

#include <physics/world.hpp>

#include "asterix/common.hpp"
#include "asterix/level.hpp"

namespace asterix {

struct Input {
	bool left = false;
	bool right = false;
	bool jumpHeld = false;
	bool jumpPressed = false;
	bool attackPressed = false;
	bool switchCharacter = false;
};

enum class GameState : uint8_t { Playing, LevelComplete, GameOver };

struct PlayerState {
	math::FVector3 position{0.f, 0.85f, 0.f};
	math::FVector3 velocity{};
	float facing = 1.f; ///< +1 : à droite, −1 : à gauche
	bool grounded = false;
	bool obelix = false;
	bool moving = false;
	int hearts = kMaxHearts;
	float invulnerable = 0.f;
	float powered = 0.f; ///< secondes de potion restantes
	float attacking = 0.f;
	float attackCooldown = 0.f;
	float anim = 0.f;
};

struct EnemyState {
	math::FVector3 position{};
	float minX = 0.f, maxX = 0.f;
	float direction = 1.f;
	float speed = 1.2f;
	float anim = 0.f;
	bool alive = true;
};

struct PickupState {
	math::FVector3 position{}; ///< base du modèle (pieds)
	PickupType type = PickupType::Helmet;
	bool taken = false;
	float phase = 0.f;
};

struct ScorePopup {
	math::FVector3 position{};
	std::string text;
	float life = 1.4f;
	float total = 1.4f;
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
	[[nodiscard]] float PowerRatio() const noexcept { return std::min(1.f, m_player.powered / 12.f); }

	PlayerState m_player;
	std::vector<EnemyState> m_enemies;
	std::vector<PickupState> m_pickups;
	std::vector<ScorePopup> m_popups;

	int m_score = 0;
	int m_helmets = 0;
	float m_elapsed = 0.f;
	std::string m_hint;
	float m_hintTimer = 0.f;

private:
	void BuildWorld();
	void SnapEnemies();
	void UpdateEnemies(float dt);
	void UpdatePickups(float dt);
	void Attack();
	void KillEnemy(size_t index);
	void HurtEnemy(bool respawn);
	void Respawn();
	void AddHint(std::string_view key, int value = 0);
	void AddHintText(std::string text);
	void AddPopup(const math::FVector3 &position, std::string text);
	[[nodiscard]] float GroundAt(float x, float z, float fromY) const;
	[[nodiscard]] bool Overlaps(const EnemyState &enemy) const noexcept;

	physics::World m_world;
	physics::BodyId m_body = -1;
	float m_respawnX = 0.f;
	float m_jumpCooldown = 0.f;
	float m_hintCooldown = 0.f;
	GameState m_state = GameState::Playing;
	Level m_level;
};

} // namespace asterix
