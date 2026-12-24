// Simulation d'Ambre & Airain : héros, automates, caisses, collectibles et phare.
#include "ambre/game.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace ambre {
namespace {

constexpr float kGravity = 26.f;
constexpr float kMaxFall = 30.f;
constexpr physics::UserId kPlayerUser = 1;
constexpr physics::UserId kCrateUserBase = 100;
constexpr float kCrateHalf = kCrateSize * 0.5f;

constexpr HeroStats kLio{6.8f, 10.6f, 1.55f, 1, 9.f, true, false, 0.30f};
constexpr HeroStats kBorka{5.3f, 9.4f, 2.05f, 2, 12.5f, false, true, 0.40f};

float MoveTowards(float value, float target, float step) {
	if (value < target)
		return std::min(target, value + step);
	return std::max(target, value - step);
}

struct KindTuning {
	int health;
	float height;
	float halfWidth;
	float windup;
	float strike;
	float recover;
	float range;
	float aggro;
	int score;
};

constexpr KindTuning kTuning[] = {
	{2, 1.70f, 0.36f, 0.45f, 0.20f, 0.70f, 1.25f, 6.0f, 150},	// Soldier
	{4, 1.85f, 0.46f, 0.62f, 0.24f, 0.90f, 1.55f, 6.0f, 300},	// Guard
	{16, 3.60f, 1.10f, 0.95f, 0.30f, 1.40f, 3.20f, 11.0f, 2000}, // Colossus
};

const KindTuning &Tune(EnemyKind kind) noexcept { return kTuning[std::min<size_t>(size_t(kind), 2)]; }

} // namespace

const HeroStats &StatsOf(Hero hero) noexcept { return hero == Hero::Lio ? kLio : kBorka; }

// ── Démarrage ───────────────────────────────────────────────────────────────

bool Game::Start(int levelIndex, int score, int hearts) {
	m_level = MakeLevel(levelIndex);
	m_state = GameState::Playing;
	m_score = std::max(0, score);
	m_amber = 0;
	m_required = m_level.required;
	m_bestCombo = 0;
	m_chain = 0;
	m_chainTimer = 0.f;
	m_elapsed = 0.f;
	m_shake = 0.f;
	m_hint.clear();
	m_hintTimer = 0.f;
	m_hintCooldown = 0.f;
	m_bossEngaged = false;
	m_popups.clear();
	m_bursts.clear();
	m_respawnX = m_level.start.x;

	const Hero hero = m_player.hero;
	m_player = {};
	m_player.hero = hero;
	m_player.hearts = std::clamp(hearts, 1, kMaxHearts);

	m_enemies.clear();
	m_enemies.reserve(m_level.enemies.size());
	for (const EnemySpawn &spawn : m_level.enemies) {
		EnemyState e;
		e.kind = spawn.kind;
		e.position = {spawn.x, 0.f, 0.f};
		e.minX = spawn.minX;
		e.maxX = spawn.maxX;
		e.speed = spawn.speed;
		e.health = e.maxHealth = Tune(spawn.kind).health;
		e.direction = (m_enemies.size() % 2 == 0) ? 1.f : -1.f;
		e.anim = float(m_enemies.size()) * 0.9f;
		m_enemies.push_back(e);
	}

	m_pickups.clear();
	m_pickups.reserve(m_level.pickups.size() + m_level.crates.size());
	for (size_t i = 0; i < m_level.pickups.size(); ++i) {
		PickupState p;
		p.position = m_level.pickups[i].position;
		p.type = m_level.pickups[i].type;
		p.phase = float(i) * 1.37f;
		m_pickups.push_back(p);
	}

	m_crates.clear();
	for (const CrateSpawn &spawn : m_level.crates) {
		CrateState c;
		c.center = {spawn.x, spawn.baseY + kCrateHalf, 0.f};
		c.heavy = spawn.heavy;
		c.drop = spawn.drop;
		m_crates.push_back(c);
	}

	BuildWorld();
	SnapEnemies();
	AddHint("hud.objective", m_required);
	return m_body >= 0;
}

void Game::BuildWorld() {
	m_world = physics::World(2.f);
	const std::vector<math::FVector3> triangles = BuildCollisionTriangles(m_level);
	m_world.AddTriangles(triangles, physics::kWorld);

	const std::vector<math::FVector3> crate = BoxTriangles({kCrateHalf, kCrateHalf, 0.62f});
	for (size_t i = 0; i < m_crates.size(); ++i)
		m_crates[i].collider = m_world.AddMesh(crate, math::FMatrix4::Translation(m_crates[i].center), kCrateUserBase + i);

	const HeroStats &stats = StatsOf(m_player.hero);
	physics::Body body;
	body.center = {m_respawnX, kPlayerHalfHeight + 0.05f, 0.f};
	body.half = {stats.halfWidth, kPlayerHalfHeight, stats.halfWidth};
	body.mass = 80.f;
	body.bounce = 0.f;
	body.friction = 0.f;
	body.stepHeight = 0.45f;
	body.user = kPlayerUser;
	m_body = m_world.AddBody(body);
	m_player.position = body.center;
}

void Game::SnapEnemies() {
	for (EnemyState &e : m_enemies) {
		e.position.x = std::clamp(e.position.x, e.minX, e.maxX);
		const float ground = GroundAt(e.position.x, 4.f);
		if (ground > -500.f)
			e.position.y = ground;
	}
}

float Game::GroundAt(float x, float fromY) const {
	physics::RayFilter filter;
	filter.bodies = false;
	filter.dynamicBodies = false;
	const auto hit = m_world.Raycast({{x, fromY, 0.f}, {0.f, -1.f, 0.f}}, 40.f, filter);
	return hit ? hit->point.y : -1000.f;
}

bool Game::CrateBlocks(float x, float feetY, float halfWidth) const {
	for (const CrateState &c : m_crates) {
		if (c.broken)
			continue;
		if (std::abs(c.center.x - x) < kCrateHalf + halfWidth && feetY < c.center.y + kCrateHalf - 0.1f && feetY > c.center.y - kCrateHalf - 1.f)
			return true;
	}
	return false;
}

float Game::StrikeRange(const EnemyState &enemy) const noexcept { return Tune(enemy.kind).range; }
float Game::BodyHeight(const EnemyState &enemy) const noexcept { return Tune(enemy.kind).height; }

bool Game::BossAlive() const noexcept {
	const EnemyState *boss = Boss();
	return boss && boss->Alive();
}

const EnemyState *Game::Boss() const noexcept {
	for (const EnemyState &e : m_enemies)
		if (e.kind == EnemyKind::Colossus)
			return &e;
	return nullptr;
}

void Game::Teleport(float x) {
	if (m_body < 0)
		return;
	physics::Body &body = m_world.GetBody(m_body);
	const float ground = GroundAt(x, 3.4f);
	const float feet = ground > -500.f ? ground : 0.f;
	body.center = {x, feet + kPlayerHalfHeight + 0.05f, 0.f};
	body.velocity = {};
	m_player.position = body.center;
	m_player.velocity = {};
}

// ── Boucle ──────────────────────────────────────────────────────────────────

void Game::Update(const Input &input, float dt) {
	if (m_state != GameState::Playing)
		return;
	dt = std::clamp(dt, 0.f, 0.05f);
	m_elapsed += dt;
	m_hintTimer = std::max(0.f, m_hintTimer - dt);
	m_hintCooldown = std::max(0.f, m_hintCooldown - dt);
	m_jumpCooldown = std::max(0.f, m_jumpCooldown - dt);
	m_shake = std::max(0.f, m_shake - dt * 2.5f);
	m_chainTimer = std::max(0.f, m_chainTimer - dt);
	if (m_chainTimer <= 0.f)
		m_chain = 0;

	UpdatePlayer(input, dt);
	if (m_state != GameState::Playing)
		return;

	UpdatePickups(dt);
	UpdateEnemies(dt);
	if (m_state != GameState::Playing)
		return;

	for (CrateState &c : m_crates)
		c.shake = std::max(0.f, c.shake - dt);
	for (ScorePopup &popup : m_popups) {
		popup.life -= dt;
		popup.position.y += dt * 0.9f;
	}
	std::erase_if(m_popups, [](const ScorePopup &popup) { return popup.life <= 0.f; });
	for (Burst &burst : m_bursts)
		burst.life -= dt;
	std::erase_if(m_bursts, [](const Burst &burst) { return burst.life <= 0.f; });

	// Arène du Colosse.
	if (const EnemyState *boss = Boss(); boss && boss->Alive() && !m_bossEngaged && m_player.position.x > boss->minX - 2.f) {
		m_bossEngaged = true;
		AddHint("hud.bossLocked");
	}

	// Phare : objectif du niveau.
	const PlayerState &p = m_player;
	if (std::abs(p.position.x - m_level.goal.x) < kGoalRadius && std::abs(p.position.y - m_level.goal.y) < 3.f) {
		if (GoalReady()) {
			m_score += 500 + p.hearts * 100;
			m_state = GameState::LevelComplete;
			AddHint("levelcomplete.title");
		} else if (m_hintCooldown <= 0.f) {
			if (BossAlive())
				AddHint("hud.bossLocked");
			else
				AddHint("hud.goalLocked", m_required - m_amber);
			m_hintCooldown = 3.f;
		}
	}
}

void Game::UpdatePlayer(const Input &input, float dt) {
	PlayerState &p = m_player;
	p.powered = std::max(0.f, p.powered - dt);
	p.invulnerable = std::max(0.f, p.invulnerable - dt);
	p.attacking = std::max(0.f, p.attacking - dt);
	p.attackCooldown = std::max(0.f, p.attackCooldown - dt);
	p.comboWindow = std::max(0.f, p.comboWindow - dt);
	p.switchFlash = std::max(0.f, p.switchFlash - dt);

	physics::Body &body = m_world.GetBody(m_body);
	if (input.switchCharacter) {
		const Hero next = p.hero == Hero::Lio ? Hero::Borka : Hero::Lio;
		const HeroStats &nextStats = StatsOf(next);
		// Borka est plus large : on vérifie qu'il tient à cet endroit.
		physics::Body probe = body;
		probe.half = {nextStats.halfWidth, kPlayerHalfHeight, nextStats.halfWidth};
		probe.center.y += 0.02f;
		if (!m_world.Blocked(probe, m_body)) {
			p.hero = next;
			body.half = probe.half;
			p.switchFlash = 0.35f;
			p.combo = 0;
			p.comboWindow = 0.f;
			AddBurst(p.position, BurstKind::Spark, 1.2f);
		}
	}

	const HeroStats &stats = StatsOf(p.hero);
	const float speed = stats.speed * (p.powered > 0.f ? 1.2f : 1.f);
	float wish = 0.f;
	if (input.left)
		wish -= 1.f;
	if (input.right)
		wish += 1.f;
	if (wish != 0.f && p.attacking <= 0.f)
		p.facing = wish > 0.f ? 1.f : -1.f;
	// Pendant un coup, le héros ralentit (poids de l'attaque).
	const float target = wish * speed * (p.attacking > 0.f ? 0.35f : 1.f);
	const float acceleration = body.grounded ? 65.f : 32.f;
	body.velocity.x = MoveTowards(body.velocity.x, target, acceleration * dt);
	p.moving = std::abs(body.velocity.x) > 0.35f;
	p.anim += dt * (p.moving ? (p.hero == Hero::Borka ? 7.0f : 10.f) : 2.2f);

	if (body.grounded)
		p.airJumpUsed = false;
	if (input.jumpPressed && m_jumpCooldown <= 0.f) {
		if (body.grounded) {
			body.velocity.y = stats.jump;
			body.grounded = false;
			m_jumpCooldown = 0.12f;
		} else if (stats.doubleJump && !p.airJumpUsed) {
			body.velocity.y = stats.jump * 0.88f;
			p.airJumpUsed = true;
			m_jumpCooldown = 0.12f;
			AddBurst(p.position - math::FVector3{0.f, kPlayerHalfHeight * 0.8f, 0.f}, BurstKind::Spark, 0.7f);
		}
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

	// Chute dans la mer ou dans le métal en fusion.
	if (p.position.y < m_level.liquidY + 1.15f) {
		AddBurst({p.position.x, m_level.liquidY + 0.1f, 0.f}, m_level.liquid == Liquid::Lava ? BurstKind::Ember : BurstKind::Splinter, 1.4f);
		--p.hearts;
		m_chain = 0;
		if (p.hearts <= 0) {
			m_state = GameState::GameOver;
			AddHint("gameover.title");
			return;
		}
		Respawn();
	}

	for (const float checkpoint : m_level.checkpoints) {
		if (p.position.x > checkpoint + 0.4f && checkpoint > m_respawnX + 0.1f) {
			m_respawnX = checkpoint;
			AddHint("hud.checkpoint");
		}
	}
}

// ── Combat ──────────────────────────────────────────────────────────────────

void Game::Attack() {
	PlayerState &p = m_player;
	const HeroStats &stats = StatsOf(p.hero);
	p.combo = p.comboWindow > 0.f ? (p.combo + 1) % 3 : 0;
	const bool finisher = p.combo == 2;
	p.attacking = finisher ? 0.30f : 0.22f;
	p.attackCooldown = finisher ? 0.48f : 0.17f;
	p.comboWindow = finisher ? 0.f : 0.55f;
	const float reach = stats.reach * (finisher ? 1.2f : 1.f);
	const int damage = stats.damage + (finisher ? 1 : 0) + (p.powered > 0.f ? 1 : 0);

	bool connected = false;
	for (EnemyState &e : m_enemies) {
		if (!e.Alive())
			continue;
		const KindTuning &tune = Tune(e.kind);
		const float dx = (e.position.x - p.position.x) * p.facing;
		const float feet = p.position.y - kPlayerHalfHeight;
		if (dx > -0.3f && dx < reach + tune.halfWidth && feet > e.position.y - 1.2f && feet < e.position.y + tune.height) {
			HitEnemy(e, damage, finisher);
			connected = true;
		}
	}
	for (CrateState &c : m_crates) {
		if (c.broken)
			continue;
		const float dx = (c.center.x - p.position.x) * p.facing;
		if (dx < -0.3f || dx > reach + kCrateHalf || std::abs(c.center.y - p.position.y) > 1.3f)
			continue;
		connected = true;
		if (c.heavy && !stats.breaksHeavy && p.powered <= 0.f) {
			c.shake = 0.3f;
			AddBurst(c.center, BurstKind::Spark, 0.6f);
			if (m_hintCooldown <= 0.f) {
				AddHint("hud.tooHeavy");
				m_hintCooldown = 2.5f;
			}
			continue;
		}
		BreakCrate(c);
	}
	if (connected && finisher)
		m_shake = std::max(m_shake, 0.45f);
}

void Game::HitEnemy(EnemyState &e, int damage, bool finisher) {
	const KindTuning &tune = Tune(e.kind);
	const float dir = e.position.x >= m_player.position.x ? 1.f : -1.f;
	e.health -= damage;
	e.flash = 0.16f;
	++m_chain;
	m_chainTimer = 2.2f;
	m_bestCombo = std::max(m_bestCombo, m_chain);
	const int points = 10 * damage * (1 + m_chain / 4);
	m_score += points;
	const math::FVector3 chest = e.position + math::FVector3{0.f, tune.height * 0.6f, 0.f};
	AddBurst(chest, BurstKind::Hit, e.kind == EnemyKind::Colossus ? 1.6f : 1.f);
	if (m_chain >= 3)
		AddPopup(chest + math::FVector3{0.f, 0.7f, 0.f}, i18n::Fmt("hud.combo", m_chain));

	if (e.health <= 0) {
		const HeroStats &stats = StatsOf(m_player.hero);
		const float launch = stats.launch * (finisher ? 1.25f : 1.f) * (m_player.powered > 0.f ? 1.2f : 1.f);
		e.mode = EnemyMode::Launched;
		e.timer = 0.f;
		if (e.kind == EnemyKind::Colossus) {
			e.velocity = {dir * 2.f, 5.f, -1.5f};
			m_shake = 1.f;
			AddHint("hud.bossDown");
		} else {
			e.velocity = {dir * launch, 6.5f + (finisher ? 2.f : 0.f), -1.2f};
		}
		m_score += tune.score;
		AddPopup(chest + math::FVector3{0.f, 0.4f, 0.f}, std::format("+{}", tune.score));
		AddBurst(chest, BurstKind::Spark, e.kind == EnemyKind::Colossus ? 3.f : 1.4f);
		return;
	}
	// Recul : les automates ordinaires vacillent, le Colosse ne cède qu'au coup final.
	if (e.kind != EnemyKind::Colossus || finisher) {
		e.mode = EnemyMode::Stunned;
		e.timer = e.kind == EnemyKind::Colossus ? 0.35f : 0.45f;
		const float push = e.kind == EnemyKind::Colossus ? 0.25f : (finisher ? 1.1f : 0.5f);
		const float next = std::clamp(e.position.x + dir * push, e.minX, e.maxX);
		const float ground = GroundAt(next, e.position.y + 0.45f);
		if (ground > -500.f && std::abs(ground - e.position.y) < 0.5f && !CrateBlocks(next, e.position.y, tune.halfWidth))
			e.position.x = next;
	}
}

void Game::BreakCrate(CrateState &crate) {
	crate.broken = true;
	if (crate.collider >= 0)
		m_world.SetMeshEnabled(crate.collider, false);
	m_score += crate.heavy ? 60 : 25;
	AddBurst(crate.center, BurstKind::Splinter, crate.heavy ? 1.5f : 1.f);
	m_shake = std::max(m_shake, crate.heavy ? 0.5f : 0.25f);
	PickupState drop;
	drop.type = crate.drop;
	drop.position = {crate.center.x, crate.center.y - kCrateHalf + 0.1f, 0.f};
	drop.phase = crate.center.x;
	drop.pop = 0.6f;
	m_pickups.push_back(drop);
}

void Game::HurtPlayer(const math::FVector3 &from) {
	PlayerState &p = m_player;
	if (p.invulnerable > 0.f || m_state != GameState::Playing)
		return;
	--p.hearts;
	m_chain = 0;
	m_shake = std::max(m_shake, 0.6f);
	AddPopup(p.position + math::FVector3{0.f, 1.2f, 0.f}, "-1");
	AddBurst(p.position, BurstKind::Hit, 1.2f);
	if (p.hearts <= 0) {
		m_state = GameState::GameOver;
		AddHint("gameover.title");
		return;
	}
	p.invulnerable = 1.5f;
	physics::Body &body = m_world.GetBody(m_body);
	const float away = p.position.x >= from.x ? 1.f : -1.f;
	body.velocity = {away * 6.5f, 6.0f, 0.f};
}

void Game::Respawn() {
	physics::Body &body = m_world.GetBody(m_body);
	const float ground = GroundAt(m_respawnX, 1.25f);
	const float feet = ground > -500.f ? ground : 0.f;
	body.center = {m_respawnX, feet + kPlayerHalfHeight + 0.08f, 0.f};
	body.velocity = {};
	m_player.position = body.center;
	m_player.velocity = {};
	m_player.invulnerable = std::max(m_player.invulnerable, 1.4f);
}

// ── Collectibles ────────────────────────────────────────────────────────────

void Game::UpdatePickups(float dt) {
	const float px = m_player.position.x, py = m_player.position.y;
	for (PickupState &p : m_pickups) {
		if (p.taken)
			continue;
		p.phase += dt * 2.4f;
		p.pop = std::max(0.f, p.pop - dt);
		if (p.pop > 0.35f)
			continue; // laisse le temps de voir l'objet jaillir
		const float centerY = p.position.y + 0.35f;
		if (std::abs(px - p.position.x) > 0.95f || std::abs(py - centerY) > 1.15f)
			continue;
		p.taken = true;
		const math::FVector3 above = p.position + math::FVector3{0.f, 1.0f, 0.f};
		switch (p.type) {
		case PickupType::Amber:
			++m_amber;
			m_score += 100;
			AddPopup(above, "+100");
			AddBurst(p.position + math::FVector3{0.f, 0.4f, 0.f}, BurstKind::Amber);
			if (m_amber == m_required && BossAlive())
				AddHint("hud.bossLocked");
			break;
		case PickupType::Ember:
			m_player.powered = kPowerDuration;
			m_score += 50;
			AddHint("hud.powerup");
			AddPopup(above, "+50");
			AddBurst(p.position + math::FVector3{0.f, 0.4f, 0.f}, BurstKind::Ember, 1.3f);
			break;
		case PickupType::Bread:
			m_player.hearts = std::min(kMaxHearts, m_player.hearts + 1);
			m_score += 50;
			AddPopup(above, "+50");
			break;
		}
	}
}

// ── Automates ───────────────────────────────────────────────────────────────

void Game::UpdateEnemies(float dt) {
	for (EnemyState &e : m_enemies) {
		UpdateEnemy(e, dt);
		if (m_state != GameState::Playing)
			return;
	}
	// Projection en quilles : un automate projeté renverse ceux qu'il percute.
	for (EnemyState &flying : m_enemies) {
		if (flying.mode != EnemyMode::Launched || flying.timer > 0.9f || flying.kind == EnemyKind::Colossus)
			continue;
		for (EnemyState &other : m_enemies) {
			if (&other == &flying || !other.Alive() || other.kind == EnemyKind::Colossus || other.mode == EnemyMode::Stunned)
				continue;
			if (std::abs(other.position.x - flying.position.x) < 0.9f && std::abs(other.position.y + 0.8f - flying.position.y) < 1.4f)
				HitEnemy(other, 1, false);
		}
	}
}

void Game::UpdateEnemy(EnemyState &e, float dt) {
	if (e.mode == EnemyMode::Dead)
		return;
	const KindTuning &tune = Tune(e.kind);
	e.flash = std::max(0.f, e.flash - dt);
	e.anim += dt * (e.mode == EnemyMode::Chase ? 9.f : 6.f);

	if (e.mode == EnemyMode::Launched) {
		e.timer += dt;
		e.velocity.y -= kGravity * 0.8f * dt;
		e.position += e.velocity * dt;
		e.spin += dt * (e.kind == EnemyKind::Colossus ? 1.2f : 13.f);
		if (e.timer > (e.kind == EnemyKind::Colossus ? 2.2f : 1.4f)) {
			e.mode = EnemyMode::Dead;
			AddBurst(e.position + math::FVector3{0.f, 0.6f, 0.f}, BurstKind::Spark, e.kind == EnemyKind::Colossus ? 3.f : 1.2f);
		}
		return;
	}

	PlayerState &p = m_player;
	const float feet = p.position.y - kPlayerHalfHeight;
	const float dx = p.position.x - e.position.x;
	const float adx = std::abs(dx);
	const bool sameLevel = feet > e.position.y - 1.2f && feet < e.position.y + tune.height + 0.4f;
	const bool inZone = p.position.x > e.minX - 1.5f && p.position.x < e.maxX + 1.5f;
	const bool bossAsleep = e.kind == EnemyKind::Colossus && !m_bossEngaged;

	auto walk = [&](float direction, float speed) {
		const float next = e.position.x + direction * speed * dt;
		const float ground = GroundAt(next, e.position.y + 0.45f);
		if (next < e.minX || next > e.maxX || ground < -500.f || std::abs(ground - e.position.y) > 0.5f ||
			CrateBlocks(next, e.position.y, tune.halfWidth))
			return false;
		e.position.x = next;
		e.position.y = ground;
		return true;
	};

	e.timer = std::max(0.f, e.timer - dt);
	switch (e.mode) {
	case EnemyMode::Patrol:
		if (!walk(e.direction, e.speed))
			e.direction = -e.direction;
		if (!bossAsleep && inZone && sameLevel && adx < tune.aggro)
			e.mode = EnemyMode::Chase;
		break;
	case EnemyMode::Chase:
		e.direction = dx >= 0.f ? 1.f : -1.f;
		if (!inZone || adx > tune.aggro + 2.f || !sameLevel) {
			e.mode = EnemyMode::Patrol;
			break;
		}
		if (adx < tune.range * 0.85f) {
			e.mode = EnemyMode::Windup;
			e.timer = tune.windup;
			e.struck = false;
		} else {
			walk(e.direction, e.speed * 1.6f);
		}
		break;
	case EnemyMode::Windup:
		if (e.timer <= 0.f) {
			e.mode = EnemyMode::Strike;
			e.timer = tune.strike;
		}
		break;
	case EnemyMode::Strike:
		if (!e.struck) {
			e.struck = true;
			if (e.kind == EnemyKind::Colossus) {
				// Onde de choc au sol : il faut être en l'air pour l'éviter.
				AddBurst(e.position + math::FVector3{e.direction * 1.6f, 0.1f, 0.f}, BurstKind::Slam, 2.5f);
				m_shake = 1.f;
				if (p.grounded && adx < 4.4f && std::abs(feet - e.position.y) < 0.8f)
					HurtPlayer(e.position);
			} else if (p.powered <= 0.f) {
				const float front = dx * e.direction;
				if (front > -0.3f && front < tune.range + 0.2f && sameLevel)
					HurtPlayer(e.position);
			}
		}
		if (e.timer <= 0.f) {
			e.mode = EnemyMode::Recover;
			e.timer = tune.recover;
		}
		break;
	case EnemyMode::Recover:
	case EnemyMode::Stunned:
		if (e.timer <= 0.f)
			e.mode = bossAsleep ? EnemyMode::Patrol : EnemyMode::Chase;
		break;
	default: break;
	}
	if (m_state != GameState::Playing)
		return;

	// Contacts directs : saut sur la tête, ou bousculade du Colosse.
	const float bodyDx = std::abs(p.position.x - e.position.x);
	if (bodyDx < tune.halfWidth + 0.35f && feet > e.position.y + tune.height - 0.45f && feet < e.position.y + tune.height + 0.3f && p.velocity.y < -1.f) {
		HitEnemy(e, e.kind == EnemyKind::Colossus ? 1 : StatsOf(p.hero).damage, false);
		physics::Body &body = m_world.GetBody(m_body);
		body.velocity.y = 8.f;
		p.airJumpUsed = false;
		return;
	}
	if (e.kind == EnemyKind::Colossus && e.Alive() && bodyDx < tune.halfWidth + 0.3f && sameLevel && feet < e.position.y + tune.height - 0.5f)
		HurtPlayer(e.position);
}

// ── Messages et effets ──────────────────────────────────────────────────────

void Game::AddHint(std::string_view key, int value) {
	if (key == "hud.objective" || key == "hud.goalLocked")
		m_hint = i18n::Fmt(key, value);
	else
		m_hint = std::string(i18n::Tr(key));
	m_hintTimer = 3.2f;
}

void Game::AddPopup(const math::FVector3 &position, std::string text) { m_popups.push_back({position, std::move(text), 1.4f, 1.4f}); }

void Game::AddBurst(const math::FVector3 &position, BurstKind kind, float size) {
	const float life = kind == BurstKind::Slam ? 0.7f : (kind == BurstKind::Splinter ? 0.65f : 0.45f);
	m_bursts.push_back({position, kind, life, life, size});
}

} // namespace ambre
