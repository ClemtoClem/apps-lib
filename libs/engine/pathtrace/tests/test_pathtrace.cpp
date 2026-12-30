// Vérifie le traceur contre des références indépendantes : recherche exhaustive, bilans d'énergie
// (four blanc) et valeurs analytiques.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <limits>

#include <math/noise.hpp>
#include <pathtrace/pathtrace.hpp>

using namespace pathtrace;

namespace {

constexpr float kInf = std::numeric_limits<float>::infinity();

void Quad(Scene &scene, const FVector3 &a, const FVector3 &b, const FVector3 &c, const FVector3 &d, int material) {
	const FVector3 p[4] = {a, b, c, d};
	const FVector2 uv[4] = {{0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}};
	const uint32_t i[6] = {0, 1, 2, 0, 2, 3};
	scene.AddMesh({p, {}, uv, i, material});
}

void Ground(Scene &scene, int material, float half = 50.f) { Quad(scene, {-half, 0.f, half}, {half, 0.f, half}, {half, 0.f, -half}, {-half, 0.f, -half}, material); }

/// Sphère à normales lisses.
void Sphere(Scene &scene, const FVector3 &center, float radius, int material, int n = 48) {
	std::vector<FVector3> p, normals;
	std::vector<uint32_t> idx;
	for (int i = 0; i <= n; ++i)
		for (int j = 0; j <= 2 * n; ++j) {
			const float a = math::PI * float(i) / float(n), b = math::PI * float(j) / float(n);
			const FVector3 d{std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b)};
			p.push_back(center + d * radius);
			normals.push_back(d);
		}
	const uint32_t w = uint32_t(2 * n + 1);
	for (uint32_t i = 0; i < uint32_t(n); ++i)
		for (uint32_t j = 0; j + 1 < w; ++j)
			idx.insert(idx.end(), {i * w + j, i * w + j + 1, (i + 1) * w + j, i * w + j + 1, (i + 1) * w + j + 1, (i + 1) * w + j});
	scene.AddMesh({p, normals, {}, idx, material});
}

void Dark(Scene &scene) {
	scene.sky.zenith = scene.sky.horizon = scene.sky.ground = {};
	scene.sky.sunIntensity = 0.f;
}
void White(Scene &scene) {
	scene.sky.zenith = scene.sky.horizon = scene.sky.ground = {1.f, 1.f, 1.f};
	scene.sky.intensity = 1.f;
	scene.sky.sunIntensity = 0.f;
}

/// Moyenne de l'image.
FVector3 Mean(const Scene &scene, const Camera &camera, int samples, Settings settings = {}, uint32_t size = 8) {
	Film film(size, size);
	for (int i = 0; i < samples; ++i)
		(void)RenderPass(scene, camera, settings, film);
	FVector3 sum{};
	for (uint32_t v = 0; v < size; ++v)
		for (uint32_t u = 0; u < size; ++u)
			sum += film.Pixel(u, v);
	return sum / float(size * size);
}

Camera Above(float height = 2.f, float fov = 0.02f) {
	Camera c;
	c.position = {0.f, height, 0.f};
	c.target = {};
	c.up = {0.f, 0.f, -1.f};
	c.fovY = fov;
	return c;
}

/// Réflectance (BRDF × π) d'un matériau de rugosité 1 vu et éclairé selon la normale :
/// diffus (1 − 0,04)·albédo, reflet D·V·F·π = 0,04 / 4.
float NormalReflectance(float albedo) { return 0.96f * albedo + 0.01f; }

} // namespace

TEST(Pathtrace, BvhMatchesExhaustiveSearch) {
	math::Rng rng(7);
	const auto value = [&](float lo, float hi) { return lo + (hi - lo) * rng.NextFloat(); };
	Scene all;
	std::vector<Scene> single(400);
	for (Scene &s : single) {
		const FVector3 a{value(-5.f, 5.f), value(-5.f, 5.f), value(-5.f, 5.f)};
		const FVector3 p[3] = {a, a + FVector3{value(-1.f, 1.f), value(-1.f, 1.f), value(-1.f, 1.f)}, a + FVector3{value(-1.f, 1.f), value(-1.f, 1.f), value(-1.f, 1.f)}};
		const uint32_t i[3] = {0, 1, 2};
		all.AddMesh({p, {}, {}, i, 0});
		s.AddMesh({p, {}, {}, i, 0});
		s.Build();
	}
	all.Build();
	int hits = 0, wrong = 0;
	for (int k = 0; k < 3000; ++k) {
		const FVector3 origin{value(-8.f, 8.f), value(-8.f, 8.f), value(-8.f, 8.f)};
		const math::FRay ray{origin, FVector3{value(-1.f, 1.f), value(-1.f, 1.f), value(-1.f, 1.f)}.Normalized()};
		float nearest = kInf;
		for (const Scene &s : single)
			if (Hit h; s.Intersect(ray, 0.f, nearest, h))
				nearest = h.t;
		Hit h;
		const bool found = all.Intersect(ray, 0.f, kInf, h);
		hits += found;
		wrong += found != std::isfinite(nearest) || (found && h.t != nearest);
		wrong += (all.Transmittance(ray, 0.f, kInf).x == 0.f) != found; // rayon d'ombre : même verdict
	}
	CHECK(hits > 300);
	CHECK_EQ(wrong, 0);
}

TEST(Pathtrace, AxisAlignedRaysHitFlatGeometry) {
	Scene scene;
	Ground(scene, scene.AddMaterial({}), 4.f);
	scene.Build();
	Hit h;
	CHECK(scene.Intersect({{1.f, 3.f, 1.f}, {0.f, -1.f, 0.f}}, 0.f, kInf, h));
	CHECK_NEAR(h.t, 3.f, 1e-5f);
	CHECK(!scene.Intersect({{1.f, 3.f, 1.f}, {0.f, 1.f, 0.f}}, 0.f, kInf, h));
	CHECK(!scene.Intersect({{5.f, 3.f, 1.f}, {0.f, -1.f, 0.f}}, 0.f, kInf, h));
}

TEST(Pathtrace, FurnaceKeepsEnergy) {
	// Dans un ciel uniforme de valeur 1, un miroir blanc est invisible ; aucun matériau ne crée d'énergie.
	const auto sphere = [](const Material &m) {
		Scene scene;
		White(scene);
		Sphere(scene, {}, 1.f, scene.AddMaterial(m));
		scene.Build();
		Camera camera;
		camera.position = {0.f, 0.f, 5.f};
		camera.fovY = 0.2f; // l'image est entièrement couverte par la sphère
		return Mean(scene, camera, 64, {.maxBounces = 16, .clampIndirect = 0.f}).y;
	};
	const FVector3 white{1.f, 1.f, 1.f};
	CHECK_NEAR(sphere({.color = white, .metallic = 1.f, .roughness = 0.05f}), 1.f, 0.01f);
	for (const float roughness : {0.1f, 0.3f, 0.6f, 1.f})
		for (const float metallic : {0.f, 0.5f, 1.f}) {
			const float energy = sphere({.color = white, .metallic = metallic, .roughness = roughness});
			CHECK(energy < 1.015f);
			CHECK(energy > 0.3f); // pertes connues : rebonds internes entre microfacettes
		}
	// Rugosité 1, incidence normale : l'intégrale de GGX (Smith corrélé) vaut exactement 1 − ln 2.
	Scene scene;
	White(scene);
	Ground(scene, scene.AddMaterial({.color = white, .metallic = 1.f, .roughness = 1.f}));
	scene.Build();
	CHECK_NEAR(Mean(scene, Above(), 256, {.clampIndirect = 0.f}).y, 1.f - std::log(2.f), 0.01f);
	CHECK_NEAR(sphere({.color = {}, .metallic = 1.f, .roughness = 0.5f}), 0.f, 0.06f); // noir : Fresnel rasant seul
}

TEST(Pathtrace, SunMatchesTheAnalyticValue) {
	Scene scene;
	Dark(scene);
	scene.sky.sunDirection = {0.f, -1.f, 0.f};
	scene.sky.sunColor = {1.f, 0.5f, 0.25f};
	scene.sky.sunIntensity = 3.f;
	Ground(scene, scene.AddMaterial({.color = {0.5f, 0.5f, 0.5f}, .roughness = 1.f}));
	scene.Build();
	const FVector3 c = Mean(scene, Above(), 16);
	const float expected = 3.f * NormalReflectance(0.5f) / math::PI;
	CHECK_NEAR(c.x, expected, expected * 0.01f);
	CHECK_NEAR(c.y, expected * 0.5f, expected * 0.01f);
	CHECK_NEAR(c.z, expected * 0.25f, expected * 0.01f);
}

TEST(Pathtrace, EmissivePanelMatchesTheAnalyticValue) {
	// Panneau de 0,2 m² à 4 m au-dessus du sol : éclairement L·A/d². La caméra est entre les deux.
	const auto ground = [](int bounces) {
		Scene scene;
		Dark(scene);
		const int light = scene.AddMaterial({.color = {}, .emissive = {40.f, 40.f, 40.f}});
		const float s = std::sqrt(0.2f) * 0.5f;
		Quad(scene, {-s, 4.f, -s}, {s, 4.f, -s}, {s, 4.f, s}, {-s, 4.f, s}, light);
		Ground(scene, scene.AddMaterial({.color = {0.6f, 0.6f, 0.6f}, .roughness = 1.f}));
		scene.Build();
		return Mean(scene, Above(), 256, {.maxBounces = bounces, .clampIndirect = 0.f}).x;
	};
	const float expected = 40.f * 0.2f / 16.f * NormalReflectance(0.6f) / math::PI;
	// Pondérations comprises : sans rebond il manque la part laissée au tirage de la BRDF.
	CHECK_NEAR(ground(4), expected, expected * 0.03f);
	CHECK(ground(0) < ground(4) * 1.01f);
}

TEST(Pathtrace, LargeEmitterAgreesWithTheSky) {
	// Une enceinte émissive doit éclairer comme un ciel uniforme de même valeur (celle de sa paroi,
	// qui réfléchit aussi un peu de sa propre lumière).
	Scene inside, outside;
	Dark(inside);
	White(outside);
	Sphere(inside, {}, 30.f, inside.AddMaterial({.color = {}, .roughness = 1.f, .emissive = {1.f, 1.f, 1.f}}), 24);
	for (Scene *scene : {&inside, &outside}) {
		Sphere(*scene, {}, 1.f, scene->AddMaterial({.color = {0.7f, 0.7f, 0.7f}, .roughness = 0.4f}));
		scene->Build();
	}
	Camera camera;
	camera.position = {0.f, 0.f, 5.f};
	camera.fovY = 0.3f;
	const Settings settings{.clampIndirect = 0.f};
	const float sky = Mean(outside, camera, 256, settings).x, panel = Mean(inside, camera, 256, settings).x;
	camera.target = {0.f, 0.f, 30.f};
	const float wall = Mean(inside, camera, 256, settings).x;
	CHECK(sky > 0.5f);
	CHECK(wall > 1.f);
	CHECK(wall < 1.1f);
	CHECK_NEAR(panel, sky * wall, 0.012f);
}

TEST(Pathtrace, ShadowsGlassAndLamps) {
	const auto ground = [](float opacity, bool lamp, float radius) {
		Scene scene;
		Dark(scene);
		if (lamp) {
			scene.AddLamp({.position = {0.f, 3.f, 0.f}, .color = {20.f, 20.f, 20.f}, .range = 10.f, .radius = radius});
		} else {
			scene.sky.sunDirection = {0.f, -1.f, 0.f};
			scene.sky.sunIntensity = 2.f;
		}
		Ground(scene, scene.AddMaterial({.color = {0.5f, 0.5f, 0.5f}, .roughness = 1.f}));
		if (opacity > 0.f) // écran à 2,5 m, au-dessus de la caméra ; noir pour ne rien renvoyer
			Quad(scene, {-1.f, 2.5f, -1.f}, {1.f, 2.5f, -1.f}, {1.f, 2.5f, 1.f}, {-1.f, 2.5f, 1.f}, scene.AddMaterial({.color = {1.f, 0.5f, 0.f}, .opacity = opacity}));
		scene.Build();
		return Mean(scene, Above(), 32, {.maxBounces = 0});
	};
	const FVector3 lit = ground(0.f, false, 0.f);
	CHECK_NEAR(ground(1.f, false, 0.f).x, 0.f, 1e-6f); // opaque : ombre complète
	const FVector3 tinted = ground(0.25f, false, 0.f);
	CHECK_NEAR(tinted.x, lit.x * 0.75f, 0.005f); // verre : lumière teintée
	CHECK_NEAR(tinted.y, lit.x * 0.375f, 0.005f);
	CHECK_NEAR(tinted.z, 0.f, 1e-6f);
	const float fall = 1.f - std::pow(0.3f, 4.f), expected = 20.f * fall * fall / 10.f * NormalReflectance(0.5f) / math::PI;
	CHECK_NEAR(ground(0.f, true, 0.f).x, expected, expected * 0.01f);
	CHECK_NEAR(ground(1.f, true, 0.f).x, 0.f, 1e-6f);
	CHECK_NEAR(ground(1.f, true, 0.6f).x, expected, expected * 0.01f); // abat-jour ignoré
}

TEST(Pathtrace, GlassIsSeenThrough) {
	Scene scene;
	White(scene);
	Sphere(scene, {}, 1.f, scene.AddMaterial({.color = {1.f, 1.f, 1.f}, .roughness = 0.05f, .opacity = 0.f}));
	scene.Build();
	Camera camera;
	camera.position = {0.f, 0.f, 5.f};
	camera.fovY = 0.2f;
	CHECK_NEAR(Mean(scene, camera, 64, {.clampIndirect = 0.f}).x, 1.f, 0.01f); // verre clair dans un four blanc : invisible
	// Reflet de face d'un verre clair : 4 % par paroi.
	Film film(4, 4);
	for (int i = 0; i < 400; ++i)
		CHECK(RenderPass(scene, camera, {}, film));
	float coverage = 0.f;
	for (uint32_t i = 0; i < 16; ++i)
		coverage += film.Coverage(i % 4, i / 4) / 16.f;
	CHECK_NEAR(coverage, 0.08f, 0.02f);
}

TEST(Pathtrace, TextureAndBump) {
	std::vector<uint8_t> px;
	for (int j = 0; j < 32; ++j)
		for (int i = 0; i < 32; ++i) {
			const uint8_t v = uint8_t(64 + i * 4);
			px.insert(px.end(), {v, v, v, v});
		}
	const Texture t = Texture::FromRgba(px, 32, 32);
	CHECK_NEAR(t.Sample({0.5f / 32.f, 0.5f}).x, 64.f / 255.f, 1e-5f);
	CHECK_NEAR(t.Sample({1.f + 1.f / 32.f, -3.f}).x, 66.f / 255.f, 1e-5f); // répétée, bilinéaire
	CHECK(Texture::FromRgba(px, 33, 32).texels.empty());
	const auto shade = [&](float bump, float sunX) {
		Scene scene;
		Dark(scene);
		scene.sky.sunDirection = {sunX, -1.f, 0.f};
		scene.sky.sunIntensity = 2.f;
		Ground(scene, scene.AddMaterial({.color = {1.f, 1.f, 1.f}, .roughness = 1.f, .texture = scene.AddTexture(t), .bump = bump}), 1.f);
		scene.Build();
		return Mean(scene, Above(), 16, {.maxBounces = 0}).x;
	};
	CHECK_NEAR(shade(0.f, 1.f), shade(0.f, -1.f), 1e-3f);
	CHECK(shade(0.5f, 1.f) > shade(0.f, 1.f) * 1.05f); // la pente monte vers +x : face tournée vers −x, d'où vient la lumière
	CHECK(shade(0.5f, -1.f) < shade(0.f, 1.f) * 0.95f);
}

TEST(Pathtrace, DeterministicAndCancellable) {
	Scene scene;
	const int a = scene.AddMaterial({.color = {0.7f, 0.3f, 0.2f}});
	Ground(scene, a);
	Sphere(scene, {0.f, 1.f, 0.f}, 1.f, scene.AddMaterial({.metallic = 1.f, .roughness = 0.3f}), 12);
	Camera camera;
	Film first(40, 24);
	CHECK(!RenderPass(scene, camera, {}, first)); // `Build` oublié
	scene.Build();
	jobs::ThreadPool one(1), many(6);
	Film second(40, 24);
	for (int i = 0; i < 4; ++i) {
		CHECK(RenderPass(scene, camera, {}, first, one));
		CHECK(RenderPass(scene, camera, {}, second, many));
	}
	CHECK(first.Resolve() == second.Resolve());
	const std::atomic<bool> cancel{true};
	CHECK(!RenderPass(scene, camera, {}, first, many, &cancel));
	CHECK_EQ(first.Samples(), 4u);
	CHECK(first.Resolve() == second.Resolve()); // passe annulée : image intacte
	Film other(40, 24);
	for (int i = 0; i < 4; ++i)
		CHECK(RenderPass(scene, camera, {.seed = 2}, other));
	CHECK(other.Resolve() != second.Resolve());
}

TEST(Pathtrace, TransformsMirrorsAndBadInput) {
	Scene scene;
	const FVector3 p[3] = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}}, n[3] = {{0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}};
	const uint32_t bad[9] = {0, 1, 2, 0, 1, 9, 0, 0, 1}; // hors limites, puis dégénéré
	scene.AddMesh({p, n, {}, bad, 42}, math::FMatrix4::Translation({2.f, 0.f, 0.f}) * math::FMatrix4::Scale({-1.f, 1.f, 1.f}));
	scene.Build();
	CHECK_EQ(scene.TriangleCount(), size_t(1));
	CHECK_NEAR(scene.Bounds().min.x, 1.f, 1e-6f);
	Scene empty;
	empty.Build();
	Film film(4, 4);
	CHECK(RenderPass(empty, {}, {.showSky = false, .background = {0.25f, 0.5f, 1.f}}, film));
	CHECK_NEAR(film.Pixel(1, 1).y, 0.5f, 1e-6f);
	CHECK_EQ(film.Coverage(1, 1), 0.f);
	CHECK_EQ(film.Resolve(1.f, 1.f, true)[3], uint8_t(0));
}
