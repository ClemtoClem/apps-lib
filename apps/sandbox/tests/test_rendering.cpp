// Matériaux, réglages de rendu, lancer de rayons et export glTF : sans fenêtre ni carte graphique.
#include <cpp-maker/test.hpp>

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <thread>

#include <unistd.h>

#include <dataio/documents/gltf.hpp>

#include "sandbox/app/sandbox_app.hpp"
#include "sandbox/modeling/primitives.hpp"
#include "sandbox/render/image_render.hpp"
#include "sandbox/render/material_preview.hpp"
#include "sandbox/render/scene_view.hpp"

using namespace sandbox;

namespace {

/// Dossier temporaire du test, retiré à la fin.
struct Folder {
	std::filesystem::path path = std::filesystem::temp_directory_path() / std::format("sandbox-rendering-{}", ::getpid());
	Folder() { std::filesystem::create_directories(path); }
	~Folder() {
		std::error_code ec;
		std::filesystem::remove_all(path, ec);
	}
};

modeling::Material Bricks() {
	modeling::Material m;
	m.name = "Briques";
	m.kind = modeling::MaterialKind::Pbr;
	m.color = {0.6f, 0.2f, 0.15f, 1.f};
	m.accent = {0.9f, 0.9f, 0.85f, 1.f};
	m.pattern = generator::PatternKind::Brick;
	m.metallic = 0.25f;
	m.roughness = 0.5f;
	m.bump = 0.004f;
	m.textureScale = 2.f;
	return m;
}

/// Cube d'un mètre posé sur un sol, le tout du premier matériau.
Document Cube(const modeling::Material &material) {
	Document doc;
	doc.Materials() = {material};
	for (const auto &[w, h] : {std::pair{1.f, 1.f}, std::pair{8.f, 0.1f}}) {
		modeling::Model m;
		const auto f = m.AddRectangle({-w / 2, 0.f, -w / 2}, {w, 0.f, 0.f}, {0.f, 0.f, w});
		(void)modeling::PushPull(m, *f, (m.Faces()[*f].normal.y > 0.f ? 1.f : -1.f) * h);
		m.Materials() = doc.Materials();
		for (modeling::Face &face : m.Faces())
			face.material = 0;
		(void)doc.AddEntity(h > 0.5f ? "Cube" : "Sol", std::move(m), math::FMatrix4::Translation({0.f, h > 0.5f ? 0.f : -h, 0.f}));
	}
	return doc;
}

sdl3::Camera3D Front() {
	sdl3::Camera3D camera;
	camera.position = {1.5f, 1.8f, 3.f};
	camera.target = {0.f, 0.4f, 0.f};
	return camera;
}

Picture Trace(const Document &doc, const RenderSettings &settings) {
	ImageTracer tracer;
	tracer.Start(doc, {}, Front(), settings, 2);
	for (int i = 0; tracer.Running() && i < 6000; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	CHECK(!tracer.Running());
	CHECK_EQ(tracer.Samples(), settings.samples);
	Picture picture;
	uint64_t version = 0;
	CHECK(tracer.Latest(picture, version));
	CHECK(!tracer.Latest(picture, version)); // la même image n'est pas rendue deux fois
	return picture;
}

} // namespace

TEST(Rendering, MaterialsAndSettingsSurviveTheFile) {
	Document doc = Cube(Bricks());
	modeling::Material photo;
	photo.name = "Photo";
	photo.image = "textures/mur.png";
	photo.bump = 0.01f;
	doc.Materials().push_back(photo);
	doc.Render() = {.width = 800, .height = 600, .engine = RenderEngine::PathTrace, .supersampling = 3, .samples = 128, .bounces = 4, .shadows = false, .edges = true, .transparent = true, .aperture = 0.05f};
	const auto read = Document::FromJson(std::string_view(doc.ToJson()));
	REQUIRE(read.IsOk());
	REQUIRE(read.Value().Materials().size() == 2);
	CHECK(read.Value().Materials()[0] == Bricks());
	CHECK(read.Value().Materials()[1] == photo);
	CHECK(read.Value().Render() == doc.Render());
	const RenderSettings bounded = RenderSettings{.width = 1, .height = 99999, .supersampling = 9, .samples = 0}.Clamped();
	CHECK_EQ(bounded.width, 16);
	CHECK_EQ(bounded.height, 8192);
	CHECK_EQ(bounded.supersampling, 4);
	CHECK_EQ(bounded.samples, 1);
	std::set<std::string_view> names;
	for (const auto &[name, material] : MaterialPresets())
		CHECK(names.insert(name).second);
	CHECK(names.size() >= 8);
}

TEST(Rendering, MaterialImages) {
	const Folder folder;
	CHECK(BuildMaterialImage({}, folder.path).Empty()); // uni : pas de texture
	const MaterialImage bricks = BuildMaterialImage(Bricks(), folder.path, 64);
	REQUIRE(bricks.width == 64 && bricks.rgba.size() == 64u * 64u * 4u);
	std::set<uint8_t> heights;
	for (size_t i = 3; i < bricks.rgba.size(); i += 4)
		heights.insert(bricks.rgba[i]);
	CHECK(heights.size() > 1); // relief : la hauteur est dans l'alpha
	CHECK(TintedByImage(Bricks()));
	modeling::Material photo;
	photo.image = "absente.png";
	const MaterialImage missing = BuildMaterialImage(photo, folder.path);
	CHECK(missing.Empty());
	CHECK(!missing.error.IsEmpty());
	Picture red{4, 4, std::vector<uint8_t>(64, 255)};
	for (size_t i = 0; i < 16; ++i)
		red.rgba[i * 4 + 1] = red.rgba[i * 4 + 2] = 0;
	REQUIRE(!SavePicture(red, folder.path / "rouge.png"));
	photo.image = "rouge.png"; // relative au dossier du document
	const MaterialImage read = BuildMaterialImage(photo, folder.path);
	REQUIRE(read.width == 4 && read.height == 4);
	CHECK(read.rgba[0] == 255 && read.rgba[1] == 0);
	CHECK(!TintedByImage(photo));
}

TEST(Rendering, PreviewIsALitSphereOnNothing) {
	const Picture sphere = MaterialPreview(Bricks(), {}, 48);
	REQUIRE(sphere.width == 48 && sphere.rgba.size() == 48u * 48u * 4u);
	const auto alpha = [&](int x, int y) { return sphere.rgba[size_t(y * 48 + x) * 4 + 3]; };
	CHECK_EQ(int(alpha(0, 0)), 0);
	CHECK_EQ(int(alpha(24, 24)), 255);
}

TEST(Rendering, DownsampleAveragesLightNotScreenValues) {
	Picture checker{4, 2, {}};
	for (int y = 0; y < 2; ++y)
		for (int x = 0; x < 4; ++x) {
			const uint8_t v = x < 2 ? ((x + y) % 2 ? 255 : 0) : 200; // moitié noir et blanc, moitié unie
			checker.rgba.insert(checker.rgba.end(), {v, v, v, 255});
		}
	const Picture half = Downsample(checker, 2);
	REQUIRE(half.width == 2 && half.height == 1);
	CHECK_NEAR(float(half.rgba[0]), 187.f, 2.f); // 50 % de lumière, et non 128
	CHECK_NEAR(float(half.rgba[4]), 200.f, 1.f);
	CHECK(Downsample(checker, 1).rgba == checker.rgba);
}

TEST(Rendering, TracedImageShowsTheScene) {
	const Document doc = Cube(Bricks());
	RenderSettings settings{.width = 64, .height = 48, .engine = RenderEngine::PathTrace, .samples = 4, .bounces = 2};
	const Picture image = Trace(doc, settings);
	REQUIRE(image.width == 64 && image.height == 48);
	std::set<uint32_t> colors;
	for (size_t i = 0; i < image.rgba.size(); i += 4) {
		colors.insert(uint32_t(image.rgba[i]) << 16 | uint32_t(image.rgba[i + 1]) << 8 | image.rgba[i + 2]);
		CHECK_EQ(int(image.rgba[i + 3]), 255);
	}
	CHECK(colors.size() > 100);
	settings.transparent = true;
	const Picture cut = Trace(doc, settings);
	CHECK_EQ(int(cut.rgba[3]), 0);								  // ciel découpé
	CHECK_EQ(int(cut.rgba[size_t(30 * 64 + 32) * 4 + 3]), 255); // le cube, au milieu
	// Arrêté : l'image déjà calculée reste.
	ImageTracer tracer;
	settings.samples = 60000;
	tracer.Start(doc, {}, Front(), settings, 1);
	while (tracer.Samples() < 1)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	tracer.Stop();
	CHECK(!tracer.Running());
	Picture partial;
	uint64_t version = 0;
	CHECK(tracer.Latest(partial, version));
	CHECK(!partial.Empty());
}

TEST(Rendering, GltfKeepsGroupsAndMaterials) {
	const Folder folder;
	Document doc = Cube(Bricks());
	(void)doc.AddEntity("Caché", modeling::Model(doc.Entities()[0].model), math::FMatrix4::Identity());
	doc.Entities().back().visible = false;
	const std::filesystem::path file = folder.path / "scene.gltf";
	const Option<String> error = ExportGltf(doc, file, folder.path);
	if (error)
		std::printf("  %s\n", error->CStr());
	REQUIRE(!error);
	const auto read = dataio::gltf::LoadFile(String(file.string()), true);
	REQUIRE(read.IsOk());
	const auto &scene = read.Value();
	std::set<std::string> names;
	for (const auto &node : scene.nodes)
		names.insert(std::string(node.name));
	CHECK(names.contains("Cube") && names.contains("Sol"));
	CHECK(!names.contains("Caché"));
	REQUIRE(!scene.materials.empty());
	CHECK_NEAR(scene.materials[0].metallic, 0.25f, 1e-4f);
	CHECK_NEAR(scene.materials[0].roughness, 0.5f, 1e-4f);
	REQUIRE(!scene.images.empty());
	CHECK(std::filesystem::exists(folder.path / std::string(scene.images[0].uri)));
}

TEST(Rendering, OldShortcutNamesStillWork) {
	CHECK_EQ(CurrentActionId("fichier.ouvrir"), std::string_view("file.open"));
	CHECK_EQ(CurrentActionId("file.open"), std::string_view("file.open"));
	CHECK_EQ(CurrentActionId("inconnue"), std::string_view("inconnue"));
}
