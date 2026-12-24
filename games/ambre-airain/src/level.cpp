// Niveaux d'Ambre & Airain : trois tableaux construits à la main.
//
//   1. Port des Salines  : pontons, maisons sur pilotis, mer entre les quais.
//   2. Bois des Cèdres   : forêt brumeuse, ruines moussues, premiers gardiens.
//   3. Fonderie d'Airain : passerelles de métal au-dessus du bronze en fusion,
//                          arène du Colosse devant le dernier phare.
#include <algorithm>

#include "ambre/common.hpp"
#include "ambre/level.hpp"

namespace ambre {
namespace {

using math::FVector3;

struct Builder {
	Level level;

	/// Sol principal : surface de 0,44 m posée sur un remblai.
	void Ground(float x0, float x1, Surface top = Surface::Grass, Surface fill = Surface::Dirt, float height = 0.f) {
		const float width = x1 - x0;
		level.solids.push_back({{(x0 + x1) * 0.5f, height - 0.22f, 0.f}, {width, 0.44f, 14.f}, top});
		level.solids.push_back({{(x0 + x1) * 0.5f, height - 2.22f, 0.f}, {width, 3.60f, 14.f}, fill});
	}

	/// Plateforme suspendue, ancrée par deux piliers derrière le plan de jeu.
	void Platform(float x, float top, float width, Surface surface = Surface::Stone, Surface pillar = Surface::StoneDark) {
		level.solids.push_back({{x, top - 0.25f, 0.f}, {width, 0.5f, 4.f}, surface});
		constexpr float bottom = -2.2f;
		const float height = top - bottom;
		for (const float offset : {-0.30f, 0.30f})
			level.solids.push_back({{x + width * offset, (top + bottom) * 0.5f, 1.7f}, {0.55f, height, 1.2f}, pillar});
	}

	/// Marche pleine posée au sol.
	void Step(float x, float top, float width = 2.f, Surface surface = Surface::StoneDark) {
		level.solids.push_back({{x, top * 0.5f, 0.f}, {width, top, 4.f}, surface});
	}

	void Item(const char *model, float x, float z, float yaw = 0.f, float scale = 1.f, float y = 0.f) {
		level.decorations.push_back({model, {x, y, z}, yaw, scale});
	}

	void Far(const char *model, float x, float z, float yaw = 0.f, float scale = 1.f, float y = 0.f) {
		level.backdrop.push_back({model, {x, y, z}, yaw, scale});
	}

	void Enemy(EnemyKind kind, float x, float minX, float maxX, float speed) { level.enemies.push_back({kind, x, minX, maxX, speed}); }
	void Soldier(float x, float minX, float maxX, float speed = 1.2f) { Enemy(EnemyKind::Soldier, x, minX, maxX, speed); }
	void Guard(float x, float minX, float maxX, float speed = 0.9f) { Enemy(EnemyKind::Guard, x, minX, maxX, speed); }

	void Amber(float x, float baseY, float z = 0.f) { level.pickups.push_back({{x, baseY, z}, PickupType::Amber}); }
	void Ember(float x, float baseY, float z = 0.f) { level.pickups.push_back({{x, baseY, z}, PickupType::Ember}); }
	void Bread(float x, float baseY, float z = 0.f) { level.pickups.push_back({{x, baseY, z}, PickupType::Bread}); }

	void Crate(float x, float baseY = 0.f, PickupType drop = PickupType::Amber) { level.crates.push_back({x, baseY, false, drop}); }
	void HeavyCrate(float x, float baseY = 0.f, PickupType drop = PickupType::Amber) { level.crates.push_back({x, baseY, true, drop}); }

	void Lantern(float x, float z = -1.8f) {
		level.lanterns.push_back({x, 0.f, z});
		level.decorations.push_back({"lanterne", {x, 0.f, z}, 0.f, 1.f});
	}

	void Reset(int index, float minX, float maxX, float goalX) {
		level = {};
		level.index = index;
		level.name = std::string(LevelName(index));
		level.minX = minX;
		level.maxX = maxX;
		level.start = {-2.f, 0.f, 0.f};
		level.goal = {goalX, 0.f, 0.f};
	}
};

// ── Niveau 1 : Port des Salines ─────────────────────────────────────────────
Level Harbour() {
	Builder b;
	b.Reset(0, -10.f, 122.f, 111.f);
	Level &l = b.level;
	l.required = 8;
	l.checkpoints = {0.f, 31.f, 57.f, 84.f};

	b.Ground(-8.f, 26.f, Surface::Sand, Surface::Dirt);
	b.Ground(30.f, 52.f, Surface::Plank, Surface::StoneDark);
	b.Ground(56.f, 79.f, Surface::Sand, Surface::Dirt);
	b.Ground(83.f, 120.f, Surface::Plank, Surface::StoneDark);
	l.liquidSpans = {{26.f, 30.f}, {52.f, 56.f}, {79.f, 83.f}};
	b.Platform(15.f, 1.7f, 5.f, Surface::Plank, Surface::Plank);
	b.Step(36.5f, 0.9f, 2.f, Surface::Plank);
	b.Platform(41.f, 2.3f, 5.f, Surface::Plank, Surface::Plank);
	b.Platform(65.f, 1.6f, 6.f, Surface::Stone);
	b.Step(86.f, 0.85f, 2.f, Surface::Plank);
	b.Step(88.5f, 1.65f, 2.f, Surface::Plank);
	b.Platform(93.f, 2.5f, 7.f, Surface::Plank, Surface::Plank);

	// Village de pêcheurs : maisons sur pilotis, barques, jarres, filets.
	b.Item("maison", -2.f, -5.4f, -0.15f, 1.f);
	b.Item("maison", 11.f, -6.4f, 0.25f, 0.9f);
	b.Item("maison", 62.f, -6.8f, 0.10f, 1.05f);
	b.Item("maison", 101.f, -6.2f, -0.2f, 0.95f);
	b.Item("olivier", 5.f, -3.6f, 0.4f, 1.f);
	b.Item("olivier", 34.f, -4.4f, 1.6f, 1.05f);
	b.Item("olivier", 70.f, -4.6f, 2.4f, 0.95f);
	b.Item("olivier", 107.f, -3.9f, 0.9f, 1.1f);
	b.Item("buisson", 2.f, -2.3f, 0.2f, 1.f);
	b.Item("buisson", 21.f, -2.4f, 1.f, 0.9f);
	b.Item("buisson", 58.f, -2.3f, 0.7f, 1.f);
	b.Item("buisson", 76.f, -2.1f, 1.8f, 0.85f);
	b.Item("jarre", 7.5f, -1.7f, 0.2f, 1.f);
	b.Item("jarre", 8.3f, -2.2f, 1.2f, 0.8f);
	b.Item("jarre", 46.f, -1.9f, 0.5f, 0.9f);
	b.Item("jarre", 97.f, -1.8f, 2.f, 1.f);
	b.Item("filet", 33.f, -2.6f, 0.f, 1.f);
	b.Item("filet", 90.f, -2.8f, 0.3f, 1.f);
	b.Item("rocher", 18.f, -3.2f, 0.8f, 0.8f);
	b.Item("rocher", 49.f, -3.5f, 1.4f, 1.f);
	b.Item("chevre", 23.f, -2.9f, 0.6f, 1.f);
	b.Item("chevre", 72.f, -3.3f, 2.5f, 0.9f);
	b.Item("barque", 28.f, -3.f, 0.25f, 1.f, -1.25f);
	b.Item("barque", 81.f, -4.f, -0.4f, 1.1f, -1.25f);

	b.Lantern(-1.f);
	b.Lantern(24.f);
	b.Lantern(50.f);
	b.Lantern(78.f);
	b.Lantern(104.f);

	b.Soldier(11.f, 8.f, 13.f, 1.1f);
	b.Soldier(34.f, 31.f, 37.f, 1.25f);
	b.Soldier(47.f, 44.f, 51.f, 1.2f);
	b.Soldier(72.f, 68.f, 77.f, 1.0f);
	b.Soldier(99.f, 95.f, 104.f, 1.3f);
	b.Soldier(106.f, 103.f, 109.f, 1.15f);

	for (float x : {6.f, 20.f, 33.f, 58.f, 74.f, 100.f})
		b.Amber(x, 0.15f);
	b.Amber(15.f, 1.85f);
	b.Amber(41.f, 2.45f);
	b.Amber(65.f, 1.75f);
	b.Amber(93.f, 2.65f);
	b.Crate(9.f);
	b.Crate(44.f, 0.f, PickupType::Bread);
	b.Crate(61.f);
	b.HeavyCrate(68.f, 0.f, PickupType::Ember);
	b.Crate(97.f);
	b.Ember(24.f, 0.1f);
	b.Bread(85.f, 0.1f);

	for (int i = 0; i < 8; ++i) {
		const float x = -6.f + float(i) * 18.f;
		b.Far("rocher", x, -16.f - float(i % 3) * 2.f, float(i), 4.5f + float(i % 2));
		b.Far("olivier", x + 7.f, -19.f, float(i) * 1.7f, 2.2f);
		b.Far("maison", x + 12.f, -23.f, float(i) * 0.6f, 1.6f);
	}

	// Lumière méditerranéenne de fin de matinée.
	l.liquid = Liquid::Water;
	l.backdropSurface = Surface::Sand;
	l.sunDirection = {-0.30f, -1.f, -0.22f};
	l.sunColor = {1.f, 0.95f, 0.84f};
	l.sunIntensity = 2.55f;
	l.skyZenith = {0.08f, 0.30f, 0.66f};
	l.skyHorizon = {0.55f, 0.76f, 0.92f};
	l.groundColor = {0.30f, 0.26f, 0.18f};
	l.fogColor = {0.58f, 0.76f, 0.92f};
	l.fogDensity = 0.004f;
	l.ambient = 0.52f;
	l.exposure = 1.0f;
	return l;
}

// ── Niveau 2 : Bois des Cèdres ──────────────────────────────────────────────
Level CedarWoods() {
	Builder b;
	b.Reset(1, -10.f, 128.f, 117.f);
	Level &l = b.level;
	l.required = 10;
	l.checkpoints = {0.f, 29.f, 42.f, 64.f, 78.f, 96.5f};

	b.Ground(-8.f, 16.f, Surface::Grass);
	b.Ground(20.f, 34.f, Surface::Moss, Surface::Dirt);
	b.Ground(38.f, 52.f, Surface::Grass);
	b.Ground(56.f, 72.f, Surface::Moss, Surface::Dirt);
	b.Ground(76.f, 92.f, Surface::Grass);
	b.Ground(96.f, 126.f, Surface::Moss, Surface::Dirt);
	l.liquidSpans = {{16.f, 20.f}, {34.f, 38.f}, {52.f, 56.f}, {72.f, 76.f}, {92.f, 96.f}};
	b.Platform(10.f, 1.35f, 5.f, Surface::Moss);
	b.Platform(24.f, 1.7f, 5.f, Surface::Moss);
	b.Platform(38.f, 1.45f, 4.f, Surface::Stone);
	b.Step(42.f, 1.0f);
	b.Step(44.f, 2.0f);
	b.Platform(46.f, 3.0f, 5.f, Surface::Moss);
	b.Step(56.8f, 0.9f);
	b.Platform(60.f, 2.2f, 6.f, Surface::Stone);
	b.Step(66.f, 1.0f);
	b.Step(69.f, 2.1f);
	b.Platform(72.f, 3.2f, 5.f, Surface::Moss);
	b.Step(80.5f, 0.9f);
	b.Platform(84.f, 2.2f, 6.f, Surface::Stone);
	b.Platform(100.f, 1.5f, 6.f, Surface::Moss);
	b.Step(104.f, 1.0f);
	b.Step(106.f, 2.0f);
	b.Platform(108.f, 2.8f, 5.f, Surface::Stone);

	for (int i = 0; i < 15; ++i) {
		const float x = -4.f + float(i) * 9.f;
		const float z = -3.4f - float((i * 7) % 5);
		const char *kind = (i % 3 == 2) ? "rocher" : "cedre";
		b.Item(kind, x, z, float(i) * 0.9f, 0.9f + float(i % 4) * 0.12f);
	}
	b.Item("buisson", 24.f, -2.1f, 0.4f, 1.2f);
	b.Item("buisson", 57.f, -2.2f, 1.6f, 1.f);
	b.Item("buisson", 88.f, -2.0f, 2.1f, 1.1f);
	b.Item("ruine", 30.f, -3.6f, 0.2f, 1.f);
	b.Item("ruine", 90.f, -4.2f, 2.9f, 1.15f);
	b.Item("champignon", 13.f, -1.9f, 0.4f, 1.f);
	b.Item("champignon", 49.f, -2.0f, 1.3f, 0.8f);
	b.Item("champignon", 103.f, -1.8f, 2.4f, 1.1f);
	b.Item("chevre", 64.f, -3.0f, 1.1f, 1.f);

	b.Lantern(-1.f);
	b.Lantern(36.f);
	b.Lantern(74.f);
	b.Lantern(111.f);

	b.Soldier(13.5f, 12.f, 15.5f, 1.2f);
	b.Soldier(30.f, 27.f, 33.f, 1.4f);
	b.Guard(49.f, 47.5f, 51.5f);
	b.Soldier(67.f, 64.f, 71.f, 1.3f);
	b.Guard(88.f, 86.f, 91.f);
	b.Soldier(113.f, 111.f, 115.f, 1.5f);
	b.Guard(120.f, 118.f, 124.f);

	for (float x : {6.f, 12.f, 52.f, 80.f, 113.f})
		b.Amber(x, 0.15f);
	b.Amber(10.f, 1.5f);
	b.Amber(24.f, 1.85f);
	b.Amber(46.f, 3.15f);
	b.Amber(60.f, 2.35f);
	b.Amber(72.f, 3.35f);
	b.Amber(84.f, 2.35f);
	b.Amber(108.f, 2.95f);
	b.Crate(4.f);
	b.HeavyCrate(28.f, 0.f, PickupType::Ember);
	b.Crate(58.5f, 0.f, PickupType::Bread);
	b.Crate(82.f);
	b.HeavyCrate(98.f);
	b.Ember(31.f, 0.1f);
	b.Bread(102.f, 0.1f);

	for (int i = 0; i < 10; ++i) {
		const float x = -8.f + float(i) * 15.f;
		b.Far("cedre", x, -16.f - float(i % 4) * 2.f, float(i) * 1.3f, 2.8f);
		b.Far("cedre", x + 6.f, -21.f, float(i) * 2.1f, 3.3f);
		b.Far("rocher", x + 11.f, -26.f, float(i), 5.f);
	}

	// Sous-bois : lumière filtrée, brume bleu-vert.
	l.liquid = Liquid::Water;
	l.backdropSurface = Surface::Moss;
	l.sunDirection = {-0.22f, -1.f, -0.38f};
	l.sunColor = {0.92f, 0.98f, 0.84f};
	l.sunIntensity = 2.2f;
	l.skyZenith = {0.05f, 0.15f, 0.16f};
	l.skyHorizon = {0.27f, 0.45f, 0.40f};
	l.groundColor = {0.08f, 0.14f, 0.08f};
	l.fogColor = {0.28f, 0.45f, 0.40f};
	l.fogDensity = 0.014f;
	l.ambient = 0.42f;
	l.exposure = 1.0f;
	l.lanternColor = 0xFFC46E;
	return l;
}

// ── Niveau 3 : Fonderie d'Airain ────────────────────────────────────────────
Level Foundry() {
	Builder b;
	b.Reset(2, -10.f, 142.f, 134.f);
	Level &l = b.level;
	l.required = 10;
	l.boss = true;
	l.checkpoints = {0.f, 33.f, 53.f, 81.f, 106.f};

	b.Ground(-8.f, 24.f, Surface::Stone, Surface::StoneDark);
	b.Ground(28.f, 48.f, Surface::Metal, Surface::StoneDark);
	b.Ground(52.f, 76.f, Surface::Stone, Surface::StoneDark);
	b.Ground(80.f, 100.f, Surface::Metal, Surface::StoneDark);
	b.Ground(104.f, 140.f, Surface::Metal, Surface::StoneDark); // arène du Colosse
	l.liquidSpans = {{24.f, 28.f}, {48.f, 52.f}, {76.f, 80.f}, {100.f, 104.f}};
	b.Step(12.5f, 0.9f);
	b.Platform(16.f, 2.0f, 6.f, Surface::Metal);
	b.Step(34.f, 1.0f, 3.f, Surface::Metal);
	b.Platform(38.f, 2.4f, 6.f, Surface::Metal);
	b.Step(57.f, 1.0f);
	b.Step(59.f, 2.0f);
	b.Platform(62.f, 2.8f, 7.f, Surface::Metal);
	b.Step(83.5f, 0.9f, 2.f, Surface::Metal);
	b.Platform(88.f, 2.0f, 6.f, Surface::Metal);
	// Arène dégagée : le Colosse (3,6 m) doit pouvoir circuler ; l'ambre flotte à hauteur de saut.

	b.Item("cheminee", 6.f, -6.f, 0.f, 1.f);
	b.Item("cheminee", 44.f, -7.f, 0.5f, 1.15f);
	b.Item("cheminee", 70.f, -6.5f, 1.2f, 0.95f);
	b.Item("cheminee", 118.f, -8.f, 0.3f, 1.3f);
	b.Item("enclume", 9.f, -2.1f, 0.3f, 1.f);
	b.Item("enclume", 66.f, -2.f, 1.4f, 1.f);
	b.Item("enclume", 94.f, -2.2f, 2.2f, 1.f);
	b.Item("engrenage", 20.f, -3.4f, 0.f, 1.2f);
	b.Item("engrenage", 55.f, -3.2f, 0.4f, 0.9f);
	b.Item("engrenage", 85.f, -3.6f, 1.f, 1.4f);
	b.Item("engrenage", 131.f, -4.f, 0.7f, 1.6f);
	b.Item("rocher", 31.f, -3.f, 1.5f, 0.9f);
	b.Item("rocher", 97.f, -3.4f, 2.2f, 0.7f);
	b.Item("jarre", 2.f, -1.9f, 0.4f, 1.f);

	b.Lantern(-1.f, -2.f);
	b.Lantern(30.f, -2.f);
	b.Lantern(55.f, -2.f);
	b.Lantern(82.f, -2.f);
	b.Lantern(106.f, -2.f);
	b.Lantern(122.f, -2.f);
	b.Lantern(137.f, -2.f);

	b.Soldier(9.5f, 7.f, 11.5f, 1.25f);
	b.Guard(18.f, 15.f, 22.f);
	b.Soldier(36.f, 36.f, 46.f, 1.3f);
	b.Guard(44.f, 41.f, 47.f);
	b.Soldier(64.f, 63.f, 66.f, 1.4f);
	b.Soldier(70.f, 68.f, 75.f, 1.3f);
	b.Guard(86.f, 84.5f, 92.f);
	b.Soldier(96.f, 93.f, 99.f, 1.45f);
	b.Enemy(EnemyKind::Colossus, 120.f, 108.f, 131.f, 1.0f);

	for (float x : {5.f, 21.f, 31.f, 54.f, 74.f, 92.f})
		b.Amber(x, 0.15f);
	b.Amber(16.f, 2.15f);
	b.Amber(38.f, 2.55f);
	b.Amber(62.f, 2.95f);
	b.Amber(88.f, 2.15f);
	b.Amber(112.f, 1.6f);
	b.Amber(127.f, 1.6f);
	b.Crate(3.f);
	b.HeavyCrate(30.f, 0.f, PickupType::Bread);
	b.Crate(64.5f, 2.8f);
	b.HeavyCrate(82.f, 0.f);
	b.Crate(98.f, 0.f, PickupType::Ember);
	b.Ember(57.f, 2.1f);
	b.Ember(108.f, 0.1f);
	b.Bread(46.f, 0.1f);
	b.Bread(119.f, 0.1f);

	for (int i = 0; i < 11; ++i) {
		const float x = -8.f + float(i) * 14.f;
		b.Far("cheminee", x, -18.f - float(i % 3) * 3.f, float(i) * 0.9f, 2.2f);
		b.Far("rocher", x + 6.f, -24.f, float(i), 4.5f);
		b.Far("engrenage", x + 10.f, -20.f, float(i) * 0.7f, 3.f);
	}

	// Crépuscule enfumé, lueur du métal en fusion.
	l.liquid = Liquid::Lava;
	l.liquidY = -1.3f;
	l.backdropSurface = Surface::StoneDark;
	l.sunDirection = {-0.55f, -0.55f, -0.32f};
	l.sunColor = {1.0f, 0.60f, 0.36f};
	l.sunIntensity = 2.4f;
	l.skyZenith = {0.07f, 0.06f, 0.12f};
	l.skyHorizon = {0.62f, 0.26f, 0.14f};
	l.groundColor = {0.10f, 0.07f, 0.05f};
	l.fogColor = {0.46f, 0.22f, 0.14f};
	l.fogDensity = 0.012f;
	l.ambient = 0.40f;
	l.exposure = 1.05f;
	l.lanternColor = 0xFF8A3A;
	return l;
}

// ── Géométrie ───────────────────────────────────────────────────────────────

void AppendBox(sdl3::MeshData &mesh, const Solid &s) {
	const FVector3 c = s.center, h = s.size * 0.5f;
	const float x0 = c.x - h.x, x1 = c.x + h.x;
	const float y0 = c.y - h.y, y1 = c.y + h.y;
	const float z0 = c.z - h.z, z1 = c.z + h.z;
	auto quad = [&](FVector3 a, FVector3 b, FVector3 d, FVector3 e, FVector3 n, int axis) {
		const auto uvFor = [&](const FVector3 &p) {
			if (axis == 0)
				return FVector2{p.z * 0.5f, p.y * 0.5f};
			if (axis == 1)
				return FVector2{p.x * 0.5f, p.z * 0.5f};
			return FVector2{p.x * 0.5f, p.y * 0.5f};
		};
		for (const FVector3 &p : {a, b, d, e})
			mesh.vertices.push_back({p, n, uvFor(p)});
		const uint32_t i = uint32_t(mesh.vertices.size()) - 4;
		mesh.indices.insert(mesh.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
	};
	quad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, {1, 0, 0}, 0);
	quad({x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {x0, y0, z0}, {-1, 0, 0}, 0);
	quad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {0, 1, 0}, 1);
	quad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, {0, -1, 0}, 1);
	quad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, {0, 0, 1}, 2);
	quad({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {0, 0, -1}, 2);
}

void AppendBoxTriangles(std::vector<FVector3> &out, const FVector3 &c, const FVector3 &h) {
	const float x0 = c.x - h.x, x1 = c.x + h.x;
	const float y0 = c.y - h.y, y1 = c.y + h.y;
	const float z0 = c.z - h.z, z1 = c.z + h.z;
	const auto quad = [&](FVector3 a, FVector3 b, FVector3 d, FVector3 e) {
		out.insert(out.end(), {a, b, d, a, d, e});
	};
	quad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}); // +X
	quad({x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {x0, y0, z0}); // −X
	quad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}); // +Y
	quad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}); // −Y
	quad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}); // +Z
	quad({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}); // −Z
}

} // namespace

Level MakeLevel(int index) {
	switch (std::clamp(index, 0, kLevelCount - 1)) {
	case 0: return Harbour();
	case 1: return CedarWoods();
	default: return Foundry();
	}
}

std::vector<TerrainLayer> BuildTerrainLayers(const Level &level) {
	std::vector<TerrainLayer> layers;
	for (int k = 0; k < int(Surface::Count); ++k) {
		TerrainLayer layer;
		layer.surface = Surface(k);
		for (const Solid &s : level.solids)
			if (int(s.surface) == k)
				AppendBox(layer.mesh, s);
		if (!layer.mesh.vertices.empty())
			layers.push_back(std::move(layer));
	}
	return layers;
}

std::vector<math::FVector3> BuildCollisionTriangles(const Level &level) {
	std::vector<math::FVector3> triangles;
	triangles.reserve(level.solids.size() * 36);
	for (const Solid &s : level.solids)
		AppendBoxTriangles(triangles, s.center, s.size * 0.5f);
	return triangles;
}

std::vector<math::FVector3> BoxTriangles(const math::FVector3 &half) {
	std::vector<math::FVector3> triangles;
	triangles.reserve(36);
	AppendBoxTriangles(triangles, {}, half);
	return triangles;
}

math::FAABB LevelBounds(const Level &level) {
	return {{level.minX, -4.f, -8.f}, {level.maxX, 12.f, 8.f}};
}

} // namespace ambre
