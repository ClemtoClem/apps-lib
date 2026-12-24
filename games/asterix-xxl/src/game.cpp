// Simulation du remake : physique, joueur, ennemis, collectibles et objectif.
#include "asterix/game.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace asterix {
namespace {

constexpr float kGravity = 26.f;
constexpr float kAsterixSpeed = 6.6f;
constexpr float kObelixSpeed = 5.4f;
constexpr float kAsterixJump = 10.8f;
constexpr float kObelixJump = 9.6f;
constexpr float kMaxFall = 30.f;

float MoveTowards(float value, float target, float step) {
	if (value < target)
		return std::min(target, value + step);
	return std::max(target, value - step);
}

} // namespace

bool Game::Start(int levelIndex, int score, int hearts) {
	m_level = MakeLevel(levelIndex);
	m_state = GameState::Playing;
	m_score = std::max(0, score);
	m_helmets = 0;
	m_elapsed = 0.f;
	m_hint.clear();
	m_hintTimer = 0.f;
	m_hintCooldown = 0.f;
	m_popups.clear();
	m_respawnX = m_level.start.x;

	m_player = {};
	m_player.hearts = std::clamp(hearts, 1, kMaxHearts);
	m_player.position = {m_level.start.x, kPlayerHalfHeight + 0.05f, m_level.start.z};

	m_enemies.clear();
	m_enemies.reserve(m_level.enemies.size());
	for (const EnemySpawn &spawn : m_level.enemies) {
		EnemyState e;
		e.position = {spawn.position.x, 0.f, 0.f};
		e.minX = spawn.minX;
		e.maxX = spawn.maxX;
		e.speed = spawn.speed;
		e.direction = (m_enemies.size() % 2 == 0) ? 1.f : -1.f;
		e.anim = float(m_enemies.size()) * 0.9f;
		m_enemies.push_back(e);
	}

	m_pickups.clear();
	m_pickups.reserve(m_level.pickups.size());
	for (size_t i = 0; i < m_level.pickups.size(); ++i) {
		PickupState p;
		p.position = m_level.pickups[i].position;
		p.type = m_level.pickups[i].type;
		p.phase = float(i) * 1.37f;
		m_pickups.push_back(p);
	}

	BuildWorld();
	SnapEnemies();
	AddHint("hud.objective");
	return m_body >= 0;
}

void Game::BuildWorld() {
	m_world = physics::World(2.f);
	const std::vector<math::FVector3> triangles = BuildCollisionTriangles(m_level);
	m_world.AddTriangles(triangles, 1);

	physics::Body body;
	body.center = {m_respawnX, kPlayerHalfHeight + 0.05f, 0.f};
	body.half = {0.34f, kPlayerHalfHeight, 0.34f};
	body.mass = 80.f;
	body.bounce = 0.f;
	body.friction = 0.f;
	body.stepHeight = 0.45f;
	body.gravityScale = 1.f;
	body.user = 1;
	m_body = m_world.AddBody(body);
	m_player.position = body.center;
}

void Game::SnapEnemies() {
	for (EnemyState &e : m_enemies) {
		e.position.x = std::clamp(e.position.x, e.minX, e.maxX);
		const float ground = GroundAt(e.position.x, 0.f, e.position.y + 0.45f);
		if (ground > -500.f)
			e.position.y = ground;
	}
}

	float Game::GroundAt(float x, float z, float fromY) const {
	physics::RayFilter filter;
	filter.bodies = false;
	filter.dynamicBodies = false;
	const auto hit = m_world.Raycast({{x, fromY, z}, {0.f, -1.f, 0.f}}, 40.f, filter);
	if (!hit)
		return -1000.f;
	return hit->point.y;
}

bool Game::Overlaps(const EnemyState &enemy) const noexcept {
	const float dx = std::abs(m_player.position.x - enemy.position.x);
	const float dy = std::abs(m_player.position.y - (enemy.position.y + 0.82f));
	const float dz = std::abs(m_player.position.z - enemy.position.z);
	return dx < 0.78f && dy < 1.55f && dz < 0.8f;
}

void Game::Teleport(float x) {
	if (m_body < 0)
		return;
	physics::Body &body = m_world.GetBody(m_body);
	const float ground = GroundAt(x, 0.f, 3.4f);
	const float feet = ground > -500.f ? ground : 0.f;
	body.center = {x, feet + kPlayerHalfHeight + 0.05f, 0.f};
	body.velocity = {};
	m_player.position = body.center;
	m_player.velocity = {};
}

void Game::Update(const Input &input, float dt) {
	if (m_state != GameState::Playing)
		return;
	dt = std::clamp(dt, 0.f, 0.05f);
	m_elapsed += dt;
	m_hintTimer = std::max(0.f, m_hintTimer - dt);
	m_hintCooldown = std::max(0.f, m_hintCooldown - dt);
	m_jumpCooldown = std::max(0.f, m_jumpCooldown - dt);

	PlayerState &p = m_player;
	p.powered = std::max(0.f, p.powered - dt);
	p.invulnerable = std::max(0.f, p.invulnerable - dt);
	p.attacking = std::max(0.f, p.attacking - dt);
	p.attackCooldown = std::max(0.f, p.attackCooldown - dt);

	if (input.switchCharacter) {
		p.obelix = !p.obelix;
		p.invulnerable = std::max(p.invulnerable, 0.35f);
	}

	physics::Body &body = m_world.GetBody(m_body);
	const float speed = (p.obelix ? kObelixSpeed : kAsterixSpeed) * (p.powered > 0.f ? 1.22f : 1.f);
	float wish = 0.f;
	if (input.left)
		wish -= 1.f;
	if (input.right)
		wish += 1.f;
	if (wish != 0.f)
		p.facing = wish > 0.f ? 1.f : -1.f;
	const float target = wish * speed;
	const float acceleration = body.grounded ? 65.f : 32.f;
	body.velocity.x = MoveTowards(body.velocity.x, target, acceleration * dt);
	p.moving = std::abs(body.velocity.x) > 0.35f;
	p.anim += dt * (p.moving ? (p.obelix ? 7.0f : 9.5f) : 2.2f);

	if (input.jumpPressed && body.grounded && m_jumpCooldown <= 0.f) {
		body.velocity.y = p.obelix ? kObelixJump : kAsterixJump;
		body.grounded = false;
		m_jumpCooldown = 0.12f;
	}
	// Saut variable : relâcher la touche coupe la montée.
	if (!input.jumpHeld && body.velocity.y > 0.f)
		body.velocity.y = std::max(0.f, body.velocity.y - 24.f * dt);

	if (input.attackPressed && p.attackCooldown <= 0.f)
		Attack();

	m_world.Step(dt, {0.f, -kGravity, 0.f});

	const physics::Body &after = m_world.GetBody(m_body);
	p.position = after.center;
	p.velocity = after.velocity;
	p.grounded = after.grounded;
	if (p.velocity.y < -kMaxFall)
		p.velocity.y = -kMaxFall;

	// Chute dans l'eau / hors du monde.
	if (p.position.y < m_level.waterY + 1.15f) {
		if (p.invulnerable <= 0.f) {
			--p.hearts;
			p.invulnerable = 1.6f;
			if (p.hearts <= 0) {
				m_state = GameState::GameOver;
				AddHint("gameover.title");
				return;
			}
		}
		Respawn();
	}

	// Points de contrôle.
	for (const float checkpoint : m_level.checkpoints) {
		if (p.position.x > checkpoint + 0.4f && checkpoint > m_respawnX + 0.1f) {
			m_respawnX = checkpoint;
			AddHint("hud.checkpoint");
		}
	}

	// Collectibles.
	UpdatePickups(dt);

	// Ennemis (après la physique : la position du joueur est à jour).
	UpdateEnemies(dt);
	if (m_state != GameState::Playing)
		return;

	// Popups de score.
	for (ScorePopup &popup : m_popups) {
		popup.life -= dt;
		popup.position.y += dt * 0.9f;
	}
	std::erase_if(m_popups, [](const ScorePopup &popup) { return popup.life <= 0.f; });

	// Objectif : étendard romain.
	const float dx = std::abs(p.position.x - m_level.goal.x);
	if (dx < kGoalRadius && std::abs(p.position.y - m_level.goal.y) < 3.f) {
		m_score += 500;
		m_state = GameState::LevelComplete;
		AddHint("levelcomplete.title");
	}
}

void Game::Attack() {
	PlayerState &p = m_player;
	p.attacking = 0.24f;
	p.attackCooldown = 0.42f;
	const float reach = p.obelix ? 2.15f : 1.65f;
	for (size_t i = 0; i < m_enemies.size(); ++i) {
		EnemyState &e = m_enemies[i];
		if (!e.alive)
			continue;
		const float dx = (e.position.x - p.position.x) * p.facing;
		const float dy = std::abs((e.position.y + 0.85f) - p.position.y);
		if (dx > -0.25f && dx < reach && dy < 1.55f)
			KillEnemy(i);
	}
}

void Game::KillEnemy(size_t index) {
	EnemyState &e = m_enemies[index];
	if (!e.alive)
		return;
	e.alive = false;
	m_score += 150;
	AddPopup(e.position + math::FVector3{0.f, 1.4f, 0.f}, "+150");
}

void Game::HurtEnemy(bool respawn) {
	if (m_player.invulnerable > 0.f || m_state != GameState::Playing)
		return;
	--m_player.hearts;
	if (m_player.hearts <= 0) {
		m_state = GameState::GameOver;
		AddHint("gameover.title");
		return;
	}
	if (respawn) {
		Respawn();
		return;
	}
	physics::Body &body = m_world.GetBody(m_body);
	m_player.invulnerable = 1.5f;
	body.velocity = {-m_player.facing * 6.5f, 6.0f, 0.f};
	AddPopup(m_player.position + math::FVector3{0.f, 1.2f, 0.f}, "-1");
}

void Game::Respawn() {
	physics::Body &body = m_world.GetBody(m_body);
	const float ground = GroundAt(m_respawnX, 0.f, 1.25f);
	const float feet = ground > -500.f ? ground : 0.f;
	body.center = {m_respawnX, feet + kPlayerHalfHeight + 0.08f, 0.f};
	body.velocity = {};
	m_player.position = body.center;
	m_player.velocity = {};
	m_player.invulnerable = std::max(m_player.invulnerable, 1.2f);
}

void Game::UpdatePickups(float dt) {
	const float px = m_player.position.x, py = m_player.position.y;
	for (PickupState &p : m_pickups) {
		if (p.taken)
			continue;
		p.phase += dt * 2.4f;
		const float centerY = p.position.y + (p.type == PickupType::Helmet ? 0.34f : 0.30f);
		if (std::abs(px - p.position.x) > 0.95f || std::abs(py - centerY) > 1.15f)
			continue;
		p.taken = true;
		switch (p.type) {
		case PickupType::Helmet:
			++m_helmets;
			m_score += 100;
			AddPopup(p.position + math::FVector3{0.f, 1.1f, 0.f}, "+100");
			break;
		case PickupType::Potion:
			m_player.powered = 12.f;
			m_score += 50;
			AddHint("hud.powerup");
			AddPopup(p.position + math::FVector3{0.f, 0.9f, 0.f}, "+50");
			break;
		case PickupType::Ham:
			m_player.hearts = std::min(kMaxHearts, m_player.hearts + 1);
			m_score += 50;
			AddPopup(p.position + math::FVector3{0.f, 0.9f, 0.f}, "+50");
			break;
		}
	}
}

void Game::UpdateEnemies(float dt) {
	for (EnemyState &e : m_enemies) {
		if (!e.alive)
			continue;
		e.anim += dt * 6.f;
		float next = e.position.x + e.direction * e.speed * dt;
		float ground = GroundAt(next, 0.f, e.position.y + 0.45f);
		if (next < e.minX || next > e.maxX || ground < -500.f) {
			e.direction = -e.direction;
			next = e.position.x + e.direction * e.speed * dt;
			ground = GroundAt(next, 0.f, e.position.y + 0.45f);
			if (next < e.minX || next > e.maxX || ground < -500.f)
				continue;
		}
		e.position.x = next;
		e.position.y = ground;

		if (m_state != GameState::Playing || !Overlaps(e))
			continue;
		const bool stomp = m_player.velocity.y < -1.5f && (m_player.position.y - kPlayerHalfHeight) > e.position.y + 1.25f;
		if (m_player.powered > 0.f || m_player.attacking > 0.f || stomp) {
			KillEnemy(size_t(&e - m_enemies.data()));
			if (stomp) {
				physics::Body &body = m_world.GetBody(m_body);
				body.velocity.y = 7.5f;
			}
		} else {
			HurtEnemy(false);
			break;
		}
	}
}

void Game::AddHint(std::string_view key, int value) {
	if (key == "hud.goalLocked")
		m_hint = i18n::Fmt(key, value);
	else
		m_hint = std::string(i18n::Tr(key));
	m_hintTimer = 3.2f;
}

void Game::AddHintText(std::string text) {
	m_hint = std::move(text);
	m_hintTimer = 3.2f;
}

void Game::AddPopup(const math::FVector3 &position, std::string text) {
	m_popups.push_back({position, std::move(text), 1.4f, 1.4f});
}

} // namespace asterix
