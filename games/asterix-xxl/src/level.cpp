// Niveaux du remake : trois bases de terrain (village, forêt, camp) adaptées
// aux 6 régions et 12 niveaux extraits de la ROM GBA.
#include <algorithm>
#include <array>
#include <span>

#include "asterix/common.hpp"
#include "asterix/level.hpp"

namespace asterix {
namespace {

using math::FVector3;

struct Builder {
	Level level;

	void Ground(float x0, float x1, float top = 0.f, ColorKey surface = ColorKey::Grass) {
		const float width = x1 - x0;
		level.solids.push_back({{(x0 + x1) * 0.5f, top - 0.22f, 0.f}, {width, 0.44f, 14.f}, surface});
		level.solids.push_back({{(x0 + x1) * 0.5f, top - 2.22f, 0.f}, {width, 3.60f, 14.f}, ColorKey::Dirt});
	}

	void Platform(float x, float top, float width, float depth = 4.f, ColorKey color = ColorKey::Stone) {
		level.solids.push_back({{x, top - 0.25f, 0.f}, {width, 0.5f, depth}, color});
		// Piliers d'ancrage (derrière le plan de jeu, hors du chemin du joueur).
		constexpr float bottom = -2.2f;
		const float height = top - bottom;
		for (const float offset : {-0.30f, 0.30f})
			level.solids.push_back({{x + width * offset, (top + bottom) * 0.5f, 1.7f}, {0.55f, height, 1.2f}, ColorKey::StoneDark});
	}

	void Step(float x, float top, float width = 2.f, ColorKey color = ColorKey::StoneDark) {
		level.solids.push_back({{x, top * 0.5f, 0.f}, {width, top, 4.f}, color});
	}

	void Wall(float x, float top, ColorKey color = ColorKey::StoneDark) {
		level.solids.push_back({{x, top * 0.5f, 0.f}, {1.1f, top, 4.f}, color});
	}

	void Item(const char *model, float x, float y, float z, float yaw = 0.f, float scale = 1.f) {
		level.decorations.push_back({model, {x, y, z}, yaw, scale});
	}

	void Far(const char *model, float x, float y, float z, float yaw = 0.f, float scale = 1.f) {
		level.backdrop.push_back({model, {x, y, z}, yaw, scale});
	}

	void Enemy(float x, float minX, float maxX, float speed) {
		level.enemies.push_back({{x, 0.f, 0.f}, minX, maxX, speed});
	}

	void Helmet(float x, float baseY, float z = 0.f) {
		level.pickups.push_back({{x, baseY, z}, PickupType::Helmet});
	}

	void Potion(float x, float baseY, float z = 0.f) {
		level.pickups.push_back({{x, baseY, z}, PickupType::Potion});
	}

	void Ham(float x, float baseY, float z = 0.f) {
		level.pickups.push_back({{x, baseY, z}, PickupType::Ham});
	}

	void Torch(float x, float z = -1.8f) { level.torches.push_back({x, 0.f, z}); }
};

// ── Niveau 1 : village gaulois ──────────────────────────────────────────────
Level BaseVillage() {
	Builder b;
	Level &l = b.level;
	l.index = 0;
	l.name = std::string(LevelName(0));
	l.minX = -10.f, l.maxX = 120.f;
	l.start = {-2.f, 0.f, 0.f};
	l.goal = {109.f, 0.f, 0.f};
	l.checkpoints = {0.f, 30.5f, 57.f, 83.f};
	l.solids.clear();
	l.decorations.clear();
	l.enemies.clear();
	l.pickups.clear();
	l.torches.clear();
	l.backdrop.clear();
	l.waterSpans.clear();

	b.Ground(-8.f, 26.f);
	b.Ground(30.f, 52.f);
	b.Ground(56.f, 78.f);
	b.Ground(82.f, 118.f);
	l.waterSpans = {{26.f, 30.f}, {52.f, 56.f}, {78.f, 82.f}};
	b.Platform(16.f, 1.7f, 5.f);
	b.Platform(40.f, 2.3f, 5.f);
	b.Step(36.5f, 0.9f, 2.f);
	b.Platform(64.f, 1.6f, 6.f);
	b.Platform(90.f, 2.5f, 7.f);
	b.Step(84.5f, 0.85f, 2.f);
	b.Step(87.f, 1.65f, 2.f);

	// Village : huttes, arbres, tonneaux, pierres dressées.
	b.Item("hutte", -3.f, 0.f, -5.2f, -0.20f, 1.f);
	b.Item("hutte", 9.f, 0.f, -6.2f, 0.30f, 0.92f);
	b.Item("hutte", 61.f, 0.f, -7.f, 0.10f, 1.f);
	b.Item("arbre", 5.f, 0.f, -3.6f, 0.4f, 0.95f);
	b.Item("arbre", 33.f, 0.f, -4.2f, 1.2f, 1.05f);
	b.Item("arbre", 55.f, 0.f, -5.0f, 2.1f, 1.1f);
	b.Item("arbre", 85.f, 0.f, -4.4f, 0.8f, 0.9f);
	b.Item("arbre", 104.f, 0.f, -6.0f, 2.6f, 1.0f);
	b.Item("pin", 24.f, 0.f, -6.2f, 0.3f, 0.9f);
	b.Item("pin", 70.f, 0.f, -7.0f, 1.7f, 1.0f);
	b.Item("buisson", 2.f, 0.f, -2.2f, 0.2f, 1.f);
	b.Item("buisson", 20.f, 0.f, -2.4f, 1.0f, 0.9f);
	b.Item("buisson", 37.f, 0.f, -2.1f, 2.2f, 1.1f);
	b.Item("buisson", 57.f, 0.f, -2.3f, 0.7f, 1.f);
	b.Item("buisson", 76.f, 0.f, -2.0f, 1.8f, 0.85f);
	b.Item("buisson", 99.f, 0.f, -2.4f, 2.8f, 1.f);
	b.Item("tonneau", 7.f, 0.f, -1.7f, 0.2f, 1.f);
	b.Item("tonneau", 44.f, 0.f, -1.9f, 1.2f, 0.9f);
	b.Item("tonneau", 72.f, 0.f, -1.6f, 0.5f, 1.f);
	b.Item("tonneau", 96.f, 0.f, -1.8f, 2.0f, 0.85f);
	b.Item("menhir", 22.f, 0.f, -2.6f, 0.5f, 0.9f);
	b.Item("menhir", 68.f, 0.f, -3.3f, 1.1f, 1.0f);
	b.Item("rocher", 12.f, 0.f, -3.0f, 0.8f, 0.8f);
	b.Item("rocher", 50.f, 0.f, -3.5f, 1.4f, 1.0f);
	b.Item("rocher", 92.f, 0.f, -3.2f, 2.4f, 0.7f);
	b.Item("sanglier", 46.f, 0.f, -2.5f, 0.3f, 0.8f);
	b.Item("sanglier", 80.f, 0.f, -3.5f, 2.2f, 0.7f);
	b.Item("idefix", -0.5f, 0.f, -1.2f, 0.f, 1.f);

	b.Torch(-1.f);
	b.Torch(24.f);
	b.Torch(50.f);
	b.Torch(80.f);
	b.Torch(103.f);

	b.Enemy(10.5f, 8.f, 12.8f, 1.1f);
	b.Enemy(34.f, 31.f, 36.5f, 1.25f);
	b.Enemy(72.f, 69.f, 76.f, 1.0f);
	b.Enemy(99.f, 95.f, 104.f, 1.35f);

	for (float x : {6.f, 20.f, 33.f, 47.f, 58.f, 72.f, 86.f, 100.f})
		b.Helmet(x, 0.12f);
	b.Helmet(16.f, 1.82f);
	b.Helmet(40.f, 2.42f);
	b.Helmet(64.f, 1.72f);
	b.Helmet(90.f, 2.62f);
	b.Potion(24.f, 0.08f);
	b.Potion(82.f, 0.08f);
	b.Ham(48.f, 0.08f);
	b.Ham(98.f, 0.08f);

	// Arrière-plan : collines et forêt lointaine, pour la profondeur.
	for (int i = 0; i < 8; ++i) {
		const float x = -6.f + float(i) * 18.f;
		b.Far("rocher", x, 0.f, -15.f - float(i % 3) * 2.f, float(i), 4.5f + float(i % 2));
		b.Far("arbre", x + 7.f, 0.f, -19.f, float(i) * 1.7f, 2.2f);
		b.Far("pin", x + 13.f, 0.f, -22.f, float(i), 2.6f);
	}

	// Ciel d'été, soleil chaud et brume légère.
	l.sunDirection = {-0.30f, -1.f, -0.22f};
	l.sunColor = {1.f, 0.94f, 0.82f};
	l.sunIntensity = 2.45f;
	l.skyZenith = {0.10f, 0.28f, 0.62f};
	l.skyHorizon = {0.48f, 0.68f, 0.88f};
	l.groundColor = {0.15f, 0.20f, 0.11f};
	l.fogColor = {0.50f, 0.70f, 0.90f};
	l.fogDensity = 0.004f;
	l.exposure = 1.0f;
	return l;
}

// ── Niveau 2 : forêt des Carnutes ───────────────────────────────────────────
Level BaseForest() {
	Builder b;
	Level &l = b.level;
	l.index = 1;
	l.name = "GAULE 2";
	l.minX = -10.f, l.maxX = 126.f;
	l.start = {-2.f, 0.f, 0.f};
	l.goal = {116.f, 0.f, 0.f};
	l.checkpoints = {0.f, 29.f, 42.f, 65.f, 78.f, 96.5f};
	l.solids.clear();
	l.decorations.clear();
	l.enemies.clear();
	l.pickups.clear();
	l.torches.clear();
	l.backdrop.clear();
	l.waterSpans.clear();

	b.Ground(-8.f, 16.f);
	b.Ground(20.f, 34.f);
	b.Ground(38.f, 52.f);
	b.Ground(56.f, 72.f);
	b.Ground(76.f, 92.f);
	b.Ground(96.f, 124.f);
	l.waterSpans = {{16.f, 20.f}, {34.f, 38.f}, {52.f, 56.f}, {72.f, 76.f}, {92.f, 96.f}};
	b.Platform(10.f, 1.35f, 5.f);
	b.Platform(24.f, 1.7f, 5.f);
	b.Platform(38.f, 1.45f, 4.f);
	b.Step(42.f, 1.0f);
	b.Step(44.f, 2.0f);
	b.Platform(46.f, 3.0f, 5.f);
	b.Step(56.8f, 0.9f);
	b.Platform(60.f, 2.2f, 6.f);
	b.Step(66.f, 1.0f);
	b.Step(69.f, 2.1f);
	b.Platform(72.f, 3.2f, 5.f);
	b.Step(80.5f, 0.9f);
	b.Platform(84.f, 2.2f, 6.f);
	b.Platform(100.f, 1.5f, 6.f);
	b.Step(104.f, 1.0f);
	b.Step(106.f, 2.0f);
	b.Platform(108.f, 2.8f, 5.f);

	for (int i = 0; i < 14; ++i) {
		const float x = -4.f + float(i) * 9.2f;
		const float z = -3.2f - float((i * 7) % 5);
		const char *kind = (i % 3 == 0) ? "pin" : (i % 3 == 1 ? "arbre" : "rocher");
		b.Item(kind, x, 0.f, z, float(i) * 0.9f, 0.9f + float(i % 4) * 0.12f);
	}
	b.Item("buisson", 24.f, 0.f, -2.1f, 0.4f, 1.2f);
	b.Item("buisson", 57.f, 0.f, -2.2f, 1.6f, 1.f);
	b.Item("buisson", 88.f, 0.f, -2.0f, 2.1f, 1.1f);
	b.Item("rocher", 34.f, 0.f, -2.5f, 0.7f, 0.9f);
	b.Item("rocher", 73.f, 0.f, -3.1f, 1.8f, 1.2f);
	b.Item("menhir", 30.f, 0.f, -3.4f, 1.2f, 0.85f);
	b.Item("menhir", 92.f, 0.f, -2.9f, 0.3f, 1.f);
	b.Item("sanglier", 50.f, 0.f, -2.6f, 1.2f, 0.9f);
	b.Item("sanglier", 82.f, 0.f, -3.7f, 2.4f, 0.8f);
	b.Item("tonneau", 13.f, 0.f, -1.9f, 0.4f, 0.9f);
	b.Item("tonneau", 64.f, 0.f, -1.7f, 1.1f, 1.f);

	b.Torch(-1.f);
	b.Torch(36.f);
	b.Torch(74.f);
	b.Torch(110.f);

	b.Enemy(14.f, 13.f, 15.5f, 1.2f);
	b.Enemy(30.f, 27.f, 33.f, 1.4f);
	b.Enemy(50.f, 49.f, 51.f, 1.1f);
	b.Enemy(67.f, 64.f, 71.f, 1.3f);
	b.Enemy(89.f, 88.f, 91.f, 1.2f);
	b.Enemy(112.f, 110.f, 114.f, 1.5f);

	for (float x : {6.f, 12.f, 38.f, 52.f, 80.f, 112.f})
		b.Helmet(x, 0.12f);
	b.Helmet(10.f, 1.47f);
	b.Helmet(24.f, 1.82f);
	b.Helmet(46.f, 3.12f);
	b.Helmet(60.f, 2.32f);
	b.Helmet(72.f, 3.32f);
	b.Helmet(84.f, 2.32f);
	b.Helmet(108.f, 2.92f);
	b.Potion(30.f, 0.08f);
	b.Potion(90.f, 0.08f);
	b.Ham(50.f, 0.08f);
	b.Ham(102.f, 0.08f);

	for (int i = 0; i < 10; ++i) {
		const float x = -8.f + float(i) * 15.f;
		b.Far("pin", x, 0.f, -16.f - float(i % 4) * 2.f, float(i) * 1.3f, 3.2f);
		b.Far("arbre", x + 6.f, 0.f, -21.f, float(i) * 2.1f, 2.7f);
		b.Far("rocher", x + 11.f, 0.f, -26.f, float(i), 5.f);
	}

	// Forêt profonde : lumière filtrée, brouillard vert.
	l.sunDirection = {-0.22f, -1.f, -0.38f};
	l.sunColor = {0.94f, 0.98f, 0.80f};
	l.sunIntensity = 2.25f;
	l.skyZenith = {0.05f, 0.16f, 0.13f};
	l.skyHorizon = {0.28f, 0.46f, 0.32f};
	l.groundColor = {0.08f, 0.14f, 0.07f};
	l.fogColor = {0.30f, 0.47f, 0.33f};
	l.fogDensity = 0.013f;
	l.exposure = 0.98f;
	return l;
}

// ── Niveau 3 : camp romain ──────────────────────────────────────────────────
Level BaseCamp() {
	Builder b;
	Level &l = b.level;
	l.index = 2;
	l.name = "ROME 1";
	l.minX = -10.f, l.maxX = 132.f;
	l.start = {-2.f, 0.f, 0.f};
	l.goal = {122.f, 0.f, 0.f};
	l.checkpoints = {0.f, 33.f, 53.f, 80.5f, 93.f};
	l.solids.clear();
	l.decorations.clear();
	l.enemies.clear();
	l.pickups.clear();
	l.torches.clear();
	l.backdrop.clear();
	l.waterSpans.clear();

	b.Ground(-8.f, 24.f, 0.f, ColorKey::Grass);
	b.Ground(28.f, 48.f, 0.f, ColorKey::Grass);
	b.Ground(52.f, 76.f, 0.f, ColorKey::Grass);
	b.Ground(80.f, 100.f, 0.f, ColorKey::Sand);
	b.Ground(104.f, 130.f, 0.f, ColorKey::Stone);
	l.waterSpans = {{24.f, 28.f}, {48.f, 52.f}, {76.f, 80.f}, {100.f, 104.f}};
	b.Platform(16.f, 2.0f, 6.f);
	b.Step(12.5f, 0.9f);
	b.Platform(38.f, 2.4f, 6.f);
	b.Step(34.f, 1.0f, 3.f);
	b.Step(57.f, 1.0f);
	b.Step(59.f, 2.0f);
	b.Platform(62.f, 2.8f, 7.f);
	b.Step(83.5f, 0.9f);
	b.Platform(88.f, 2.0f, 6.f);
	b.Step(106.f, 1.0f);
	b.Step(108.f, 2.0f);
	b.Platform(110.f, 2.6f, 6.f);
	b.Wall(30.f, 1.4f);
	b.Wall(55.f, 1.4f);
	b.Wall(82.f, 1.4f);
	b.Wall(103.f, 1.4f);

	b.Item("tente", 10.f, 0.f, -5.5f, 0.05f, 1.0f);
	b.Item("tente", 46.f, 0.f, -6.0f, 0.4f, 1.1f);
	b.Item("tente", 84.f, 0.f, -5.0f, -0.2f, 1.0f);
	b.Item("tente", 116.f, 0.f, -6.2f, 0.25f, 1.05f);
	b.Item("tonneau", 20.f, 0.f, -1.8f, 0.3f, 0.9f);
	b.Item("tonneau", 66.f, 0.f, -1.6f, 1.0f, 1.f);
	b.Item("tonneau", 96.f, 0.f, -1.9f, 2.1f, 0.85f);
	b.Item("rocher", 8.f, 0.f, -3.2f, 0.7f, 0.8f);
	b.Item("rocher", 72.f, 0.f, -3.0f, 1.5f, 0.9f);
	b.Item("rocher", 118.f, 0.f, -3.4f, 2.2f, 0.7f);
	b.Item("menhir", 26.f, 0.f, -2.5f, 0.4f, 0.8f);
	b.Item("menhir", 90.f, 0.f, -2.4f, 1.3f, 0.9f);

	b.Torch(-1.f, -2.f);
	b.Torch(30.f, -2.f);
	b.Torch(55.f, -2.f);
	b.Torch(82.f, -2.f);
	b.Torch(103.f, -2.f);
	b.Torch(124.f, -2.f);

	b.Enemy(10.f, 8.f, 11.4f, 1.2f);
	b.Enemy(36.f, 36.f, 46.f, 1.3f);
	b.Enemy(53.5f, 52.5f, 54.4f, 1.1f);
	b.Enemy(64.f, 63.f, 64.8f, 1.4f);
	b.Enemy(86.f, 84.5f, 92.f, 1.2f);
	b.Enemy(111.f, 109.f, 116.f, 1.5f);
	b.Enemy(120.f, 118.f, 128.f, 1.35f);

	for (float x : {5.f, 18.f, 36.f, 64.f, 78.f, 94.f, 112.f})
		b.Helmet(x, 0.12f);
	b.Helmet(16.f, 2.12f);
	b.Helmet(38.f, 2.52f);
	b.Helmet(62.f, 2.92f);
	b.Helmet(88.f, 2.12f);
	b.Helmet(110.f, 2.72f);
	b.Helmet(126.f, 0.12f);
	b.Helmet(102.f, 0.12f);
	b.Potion(20.f, 0.08f);
	b.Potion(76.f, 0.08f);
	b.Potion(114.f, 0.08f);
	b.Ham(48.f, 0.08f);
	b.Ham(92.f, 0.08f);
	b.Ham(128.f, 0.08f);

	for (int i = 0; i < 11; ++i) {
		const float x = -8.f + float(i) * 14.f;
		b.Far("tente", x, 0.f, -16.f - float(i % 3) * 3.f, float(i) * 0.9f, 2.4f);
		b.Far("rocher", x + 6.f, 0.f, -23.f, float(i), 4.0f);
		b.Far("pin", x + 11.f, 0.f, -28.f, float(i) * 1.7f, 2.8f);
	}

	// Ambiance de fin de journée sur le camp.
	l.sunDirection = {-0.55f, -0.55f, -0.32f};
	l.sunColor = {1.0f, 0.62f, 0.34f};
	l.sunIntensity = 2.7f;
	l.skyZenith = {0.10f, 0.17f, 0.40f};
	l.skyHorizon = {0.85f, 0.42f, 0.20f};
	l.groundColor = {0.16f, 0.12f, 0.07f};
	l.fogColor = {0.80f, 0.44f, 0.24f};
	l.fogDensity = 0.009f;
	l.exposure = 1.0f;
	return l;
}

// ── Adaptation régionale (12 niveaux, 6 régions) ───────────────────────────

std::string RegionDecor(int region, std::string_view model, bool far) {
	if (region == 2) { // Grèce
		if (model == "arbre")
			return far ? "temple" : "colonne";
		if (model == "pin")
			return far ? "colonne" : "colonne";
		if (model == "buisson")
			return "rocher";
		if (model == "hutte" || model == "tente")
			return "temple";
	} else if (region == 3) { // Helvétie
		if (model == "arbre")
			return "pin";
		if (model == "buisson")
			return "rocher";
		if (model == "hutte")
			return "tente";
	} else if (region == 4) { // Égypte
		if (model == "arbre")
			return far ? "pyramide" : "palmier";
		if (model == "pin")
			return far ? "obelisque" : "obelisque";
		if (model == "buisson")
			return "rocher";
		if (model == "hutte")
			return "tente";
	} else if (region == 5) { // Rome
		if (model == "arbre" || model == "pin")
			return far ? "statue" : "colonne";
		if (model == "buisson")
			return "statue";
		if (model == "hutte")
			return "tente";
	}
	return std::string(model);
}

void ApplyRegion(Level &level, int index) {
	level.index = index;
	level.region = std::clamp(index / 2, 0, 5);
	level.name = std::string(LevelName(index));

	// Recoloration du terrain selon la région.
	std::array<ColorKey, size_t(ColorKey::Count)> map{};
	for (size_t i = 0; i < map.size(); ++i)
		map[i] = ColorKey(i);
	switch (level.region) {
	case 2: // Grèce
		map[size_t(ColorKey::Grass)] = ColorKey::Sand;
		map[size_t(ColorKey::Dirt)] = ColorKey::Sandstone;
		map[size_t(ColorKey::Stone)] = ColorKey::Marble;
		map[size_t(ColorKey::StoneDark)] = ColorKey::Marble;
		map[size_t(ColorKey::Rock)] = ColorKey::Marble;
		map[size_t(ColorKey::Roof)] = ColorKey::Marble;
		break;
	case 3: // Helvétie
		map[size_t(ColorKey::Grass)] = ColorKey::Snow;
		map[size_t(ColorKey::Dirt)] = ColorKey::StoneDark;
		map[size_t(ColorKey::Sand)] = ColorKey::Snow;
		map[size_t(ColorKey::Roof)] = ColorKey::Snow;
		map[size_t(ColorKey::Rock)] = ColorKey::Stone;
		break;
	case 4: // Égypte
		map[size_t(ColorKey::Grass)] = ColorKey::Sand;
		map[size_t(ColorKey::Dirt)] = ColorKey::Sandstone;
		map[size_t(ColorKey::Stone)] = ColorKey::Sandstone;
		map[size_t(ColorKey::StoneDark)] = ColorKey::Sandstone;
		map[size_t(ColorKey::Rock)] = ColorKey::Sandstone;
		map[size_t(ColorKey::Roof)] = ColorKey::Sandstone;
		map[size_t(ColorKey::Snow)] = ColorKey::Sand;
		map[size_t(ColorKey::Marble)] = ColorKey::Sandstone;
		break;
	case 5: // Rome
		map[size_t(ColorKey::Grass)] = ColorKey::Marble;
		map[size_t(ColorKey::Dirt)] = ColorKey::StoneDark;
		map[size_t(ColorKey::Sand)] = ColorKey::Sandstone;
		map[size_t(ColorKey::Stone)] = ColorKey::Marble;
		map[size_t(ColorKey::StoneDark)] = ColorKey::Marble;
		map[size_t(ColorKey::Rock)] = ColorKey::Marble;
		break;
	default: break;
	}
	for (Solid &solid : level.solids)
		solid.color = map[size_t(solid.color)];

	// Décor : remplacement des modèles et ajout d'éléments régionaux.
	for (Decor &decor : level.decorations) {
		decor.model = RegionDecor(level.region, decor.model, false);
		if (decor.model == "temple")
			decor.scale = std::min(decor.scale, 0.75f);
	}
	for (Decor &decor : level.backdrop) {
		decor.model = RegionDecor(level.region, decor.model, true);
		// Les temples, colonnes et pyramides de décor lointain sont plafonnés
		// pour ne pas envahir l'écran (les modèles font 4 à 8 m).
		if (decor.model == "temple" || decor.model == "colonne" || decor.model == "statue")
			decor.scale = std::min(decor.scale, 1.25f);
		if (decor.model == "pyramide")
			decor.scale = std::min(decor.scale, 1.0f);
	}
	// Les monuments lointains restent des accents, pas un mur de temples/pyramides.
	int backdropTemples = 0, backdropPyramids = 0;
	for (Decor &decor : level.backdrop) {
		if (decor.model == "temple" && ++backdropTemples > 3)
			decor.model = "colonne";
		else if (decor.model == "pyramide" && ++backdropPyramids > 3)
			decor.model = "obelisque";
	}

	const float mid = (level.minX + level.maxX) * 0.5f;
	switch (level.region) {
	case 2: // Grèce : colonnade et statues
		for (float x = level.minX + 10.f; x < level.maxX - 6.f; x += 17.f) {
			level.decorations.push_back({"colonne", {x, 0.f, -3.4f}, 0.1f, 1.f});
			level.decorations.push_back({"statue", {x + 8.f, 0.f, -4.2f}, 0.7f, 0.9f});
		}
		level.decorations.push_back({"temple", {mid, 0.f, -7.5f}, 0.f, 1.2f});
		level.backdropColor = ColorKey::Sand;
		break;
	case 3: // Helvétie : sapins et pierres enneigées
		for (float x = level.minX + 6.f; x < level.maxX - 4.f; x += 13.f)
			level.decorations.push_back({"pin", {x, 0.f, -3.8f - float(int(x) % 3)}, 0.4f * float(int(x) % 5), 1.1f});
		level.backdropColor = ColorKey::Snow;
		break;
	case 4: // Égypte : palmiers, obélisques, pyramides
		for (float x = level.minX + 8.f; x < level.maxX - 6.f; x += 16.f)
			level.decorations.push_back({"palmier", {x, 0.f, -3.6f}, 0.3f * float(int(x) % 6), 1.f});
		for (float x = level.minX + 18.f; x < level.maxX - 10.f; x += 26.f)
			level.decorations.push_back({"obelisque", {x, 0.f, -4.8f}, 0.2f, 0.7f});
		level.backdrop.push_back({"pyramide", {level.minX + 25.f, 0.f, -23.f}, 0.f, 1.0f});
		level.backdrop.push_back({"pyramide", {level.maxX - 25.f, 0.f, -26.f}, 0.4f, 0.85f});
		level.backdropColor = ColorKey::Sand;
		break;
	case 5: // Rome : colonnes, statues, tentes
		for (float x = level.minX + 12.f; x < level.maxX - 6.f; x += 15.f)
			level.decorations.push_back({"colonne", {x, 0.f, -3.6f}, 0.05f, 1.f});
		for (float x = level.minX + 20.f; x < level.maxX - 8.f; x += 24.f)
			level.decorations.push_back({"statue", {x, 0.f, -5.f}, 0.5f, 1.1f});
		level.decorations.push_back({"cesar", {level.goal.x + 2.5f, 0.f, -2.2f}, -0.4f, 1.f});
		level.backdropColor = ColorKey::Sandstone;
		break;
	default:
		level.backdropColor = level.region == 3 ? ColorKey::Snow : ColorKey::Grass;
		break;
	}

	// Ambiance.
	switch (level.region) {
	case 1: // Normandie : ciel marin, brume
		level.sunDirection = {-0.40f, -1.f, -0.45f};
		level.sunColor = {0.92f, 0.96f, 1.f};
		level.sunIntensity = 2.15f;
		level.skyZenith = {0.10f, 0.22f, 0.42f};
		level.skyHorizon = {0.56f, 0.68f, 0.80f};
		level.groundColor = {0.10f, 0.15f, 0.11f};
		level.fogColor = {0.56f, 0.68f, 0.80f};
		level.fogDensity = 0.011f;
		level.exposure = 1.0f;
		break;
	case 2: // Grèce : soleil méditerranéen
		level.sunDirection = {-0.28f, -1.f, -0.16f};
		level.sunColor = {1.f, 0.95f, 0.82f};
		level.sunIntensity = 2.9f;
		level.skyZenith = {0.08f, 0.24f, 0.62f};
		level.skyHorizon = {0.46f, 0.68f, 0.92f};
		level.groundColor = {0.20f, 0.17f, 0.09f};
		level.fogColor = {0.54f, 0.74f, 0.94f};
		level.fogDensity = 0.003f;
		level.exposure = 1.05f;
		break;
	case 3: // Helvétie : froid, neige, brume bleue
		level.sunDirection = {-0.28f, -1.f, -0.20f};
		level.sunColor = {0.90f, 0.96f, 1.f};
		level.sunIntensity = 2.35f;
		level.skyZenith = {0.10f, 0.20f, 0.42f};
		level.skyHorizon = {0.72f, 0.82f, 0.92f};
		level.groundColor = {0.34f, 0.40f, 0.46f};
		level.fogColor = {0.74f, 0.84f, 0.94f};
		level.fogDensity = 0.013f;
		level.exposure = 1.0f;
		break;
	case 4: // Égypte : chaleur, sable, soleil bas
		level.sunDirection = {-0.20f, -1.f, -0.10f};
		level.sunColor = {1.f, 0.82f, 0.55f};
		level.sunIntensity = 3.0f;
		level.skyZenith = {0.12f, 0.28f, 0.62f};
		level.skyHorizon = {0.95f, 0.72f, 0.42f};
		level.groundColor = {0.34f, 0.25f, 0.12f};
		level.fogColor = {0.90f, 0.72f, 0.45f};
		level.fogDensity = 0.006f;
		level.exposure = 1.1f;
		break;
	case 5: // Rome : fin d'après-midi doré
		level.sunDirection = {-0.50f, -0.80f, -0.30f};
		level.sunColor = {1.f, 0.74f, 0.45f};
		level.sunIntensity = 2.7f;
		level.skyZenith = {0.12f, 0.20f, 0.45f};
		level.skyHorizon = {0.90f, 0.55f, 0.30f};
		level.groundColor = {0.24f, 0.17f, 0.09f};
		level.fogColor = {0.84f, 0.55f, 0.32f};
		level.fogDensity = 0.007f;
		level.exposure = 1.05f;
		break;
	default: // Gaule
		level.sunDirection = {-0.30f, -1.f, -0.22f};
		level.sunColor = {1.f, 0.94f, 0.82f};
		level.sunIntensity = 2.45f;
		level.skyZenith = {0.10f, 0.28f, 0.62f};
		level.skyHorizon = {0.48f, 0.68f, 0.88f};
		level.groundColor = {0.15f, 0.20f, 0.11f};
		level.fogColor = {0.50f, 0.70f, 0.90f};
		level.fogDensity = 0.004f;
		level.exposure = 1.0f;
		break;
	}
	level.shadowExtent = 22.f;
}

// ── Géométrie du terrain ────────────────────────────────────────────────────

void AppendBox(sdl3::MeshData &mesh, const Solid &s) {
	const FVector3 c = s.center, h = s.size * 0.5f;
	const float x0 = c.x - h.x, x1 = c.x + h.x;
	const float y0 = c.y - h.y, y1 = c.y + h.y;
	const float z0 = c.z - h.z, z1 = c.z + h.z;
	const auto add = [&](float x, float y, float z, FVector3 n, FVector2 uv) {
		mesh.vertices.push_back({FVector3{x, y, z}, n, uv});
	};
	auto quad = [&](FVector3 a, FVector3 b, FVector3 d, FVector3 e, FVector3 n, bool xFace, bool yFace) {
		const auto uvFor = [&](const FVector3 &p) {
			if (xFace)
				return FVector2{p.z * 0.5f, p.y * 0.5f};
			if (yFace)
				return FVector2{p.x * 0.5f, p.z * 0.5f};
			return FVector2{p.x * 0.5f, p.y * 0.5f};
		};
		add(a.x, a.y, a.z, n, uvFor(a));
		add(b.x, b.y, b.z, n, uvFor(b));
		add(d.x, d.y, d.z, n, uvFor(d));
		add(e.x, e.y, e.z, n, uvFor(e));
		const uint32_t i = uint32_t(mesh.vertices.size()) - 4;
		mesh.indices.insert(mesh.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
	};
	// +X / −X
	quad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, {1, 0, 0}, true, false);
	quad({x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {x0, y0, z0}, {-1, 0, 0}, true, false);
	// +Y / −Y
	quad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {0, 1, 0}, false, true);
	quad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, {0, -1, 0}, false, true);
	// +Z / −Z
	quad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, {0, 0, 1}, false, false);
	quad({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {0, 0, -1}, false, false);
}

} // namespace

Level MakeLevel(int index) {
	index = std::clamp(index, 0, kLevelCount - 1);
	Level level;
	switch (index) {
	case 0: level = BaseVillage(); break;
	case 1: level = BaseForest(); break;
	case 2: level = BaseVillage(); break;
	case 3: level = BaseForest(); break;
	case 4: level = BaseCamp(); break;
	case 5: level = BaseVillage(); break;
	case 6: level = BaseForest(); break;
	case 7: level = BaseVillage(); break;
	case 8: level = BaseCamp(); break;
	case 9: level = BaseForest(); break;
	case 10: level = BaseCamp(); break;
	default: level = BaseVillage(); break;
	}
	ApplyRegion(level, index);
	return level;
}

std::vector<TerrainLayer> BuildTerrainLayers(const Level &level) {
	std::vector<TerrainLayer> layers;
	layers.reserve(size_t(ColorKey::Count));
	for (int k = 0; k < int(ColorKey::Count); ++k) {
		TerrainLayer layer;
		layer.color = ColorKey(k);
		for (const Solid &s : level.solids)
			if (int(s.color) == k)
				AppendBox(layer.mesh, s);
		if (!layer.mesh.vertices.empty())
			layers.push_back(std::move(layer));
	}
	return layers;
}

std::vector<math::FVector3> BuildCollisionTriangles(const Level &level) {
	std::vector<math::FVector3> triangles;
	triangles.reserve(level.solids.size() * 36);
	for (const Solid &s : level.solids) {
		const FVector3 c = s.center, h = s.size * 0.5f;
		const float x0 = c.x - h.x, x1 = c.x + h.x;
		const float y0 = c.y - h.y, y1 = c.y + h.y;
		const float z0 = c.z - h.z, z1 = c.z + h.z;
		const FVector3 a{x1, y0, z0}, b{x1, y1, z0}, d{x1, y1, z1}, e{x1, y0, z1};
		const FVector3 f{x0, y0, z1}, g{x0, y1, z1}, i{x0, y1, z0}, j{x0, y0, z0};
		const FVector3 k{x0, y1, z0}, l{x0, y1, z1}, m{x1, y1, z1}, n{x1, y1, z0};
		const FVector3 o{x0, y0, z0}, p{x1, y0, z0}, q{x1, y0, z1}, r{x0, y0, z1};
		const FVector3 t0{x0, y0, z1}, u{x1, y0, z1}, v{x1, y1, z1}, w{x0, y1, z1};
		const FVector3 aa{x1, y0, z0}, ab{x0, y0, z0}, ac{x0, y1, z0}, ad{x1, y1, z0};
		const auto tri = [&](const FVector3 &p0, const FVector3 &p1, const FVector3 &p2) {
			triangles.push_back(p0);
			triangles.push_back(p1);
			triangles.push_back(p2);
		};
		tri(a, b, d); tri(a, d, e); // +X
		tri(f, g, i); tri(f, i, j); // −X
		tri(k, l, m); tri(k, m, n); // +Y
		tri(o, p, q); tri(o, q, r); // −Y
		tri(t0, u, v); tri(t0, v, w); // +Z
		tri(aa, ab, ac); tri(aa, ac, ad); // −Z
	}
	return triangles;
}

math::FAABB LevelBounds(const Level &level) {
	math::FAABB box{{level.minX, -4.f, -8.f}, {level.maxX, 12.f, 8.f}};
	return box;
}

} // namespace asterix
