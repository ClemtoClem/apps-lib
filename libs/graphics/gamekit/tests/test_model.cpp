// Modèles OBJ/MTL, progression d'un jeu à niveaux, textures répétables.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include <gamekit/model.hpp>
#include <gamekit/progress.hpp>
#include <gamekit/tile.hpp>

using namespace gamekit;

TEST(Model_MtlReadsAllProperties) {
	const MaterialTable table = ParseMtl("newmtl bronze\nKd 0.7 0.5 0.2\nKs 0.85\nNs 340\nd 0.9\nKe 1 0.5 0\n");
	const auto it = table.find("bronze");
	REQUIRE(it != table.end());
	CHECK_NEAR(it->second.color.x, 0.7f, 1e-5f);
	CHECK_NEAR(it->second.metallic, 0.85f, 1e-5f);
	CHECK_NEAR(it->second.roughness, 0.34f, 1e-5f);
	CHECK_NEAR(it->second.opacity, 0.9f, 1e-5f);
	CHECK_NEAR(it->second.emissive.y, 0.5f, 1e-5f);
}

TEST(Model_ObjReadsQuadsAndMaterials) {
	const MaterialTable materials = ParseMtl("newmtl wood\nKd 0.5 0.3 0.2\n");
	Model model;
	REQUIRE(ParseObj("v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvn 0 0 1\nusemtl wood\nf 1//1 2//1 3//1 4//1\n", materials, model));
	REQUIRE(model.parts.size() == 1);
	CHECK_EQ(model.TriangleCount(), size_t{2});
	CHECK_EQ(model.parts[0].mesh.vertices.size(), size_t{6});
	CHECK_NEAR(model.bounds.min.x, 0.f, 1e-5f);
	CHECK_NEAR(model.bounds.max.y, 1.f, 1e-5f);
	Model empty;
	CHECK(!ParseObj("", materials, empty));
}

TEST(Progress_RoundTripAndBounds) {
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "gamekit_progress_test" / "save.txt";
	std::filesystem::remove_all(path.parent_path());
	CHECK(!Progress::Load(path, 3).exists);
	Progress p;
	p.started = true, p.level = 2, p.score = 120, p.language = "en", p.quality = 1;
	REQUIRE(p.Save(path));
	CHECK(p.exists);
	const Progress r = Progress::Load(path, 3);
	CHECK(r.exists && r.started);
	CHECK_EQ(r.level, 2);
	CHECK_EQ(r.score, 120);
	CHECK_EQ(r.quality, 1);
	CHECK(r.language == "en"); // un code n'est pas l'ancien rang 0 (« fr »)
	std::ofstream(path) << "level=40\nscore=-3\nlanguage=1\nquality=9\nillisible\n";
	const Progress old = Progress::Load(path, 3);
	CHECK_EQ(old.level, 2);
	CHECK_EQ(old.score, 0);
	CHECK_EQ(old.quality, 2);
	CHECK(old.language == "en"); // ancien format : rang
	std::filesystem::remove_all(path.parent_path());
}

TEST(Progress_LanguageChoiceAndHelpers) {
	CHECK_EQ(LanguageChoice::Parse("3").index, 3);
	CHECK(LanguageChoice::Parse("de").code == "de");
	CHECK_EQ(LanguageChoice::Parse("de").index, -1);
	CHECK_EQ(IntOr("12px", 0), 12);
	CHECK_EQ(IntOr("px", 7), 7);
	CHECK(FormatTime(125.4f) == "02:05");
	CHECK(FormatTime(-1.f) == "00:00");
}

TEST(Tile_NoiseRepeatsWithItsPeriod) {
	for (int i = 0; i < 40; ++i) {
		const float x = float(i) * 0.37f, y = float(i) * 0.21f;
		CHECK_NEAR(CellNoise(x, y, 5, 8), CellNoise(x + 8.f, y + 16.f, 5, 8), 1e-4f);
	}
	const std::vector<uint8_t> pixels = PaintTile(4, 0xFF8000, [](int x, int) { return x == 0 ? 0.f : 1.f; });
	REQUIRE(pixels.size() == 64);
	CHECK_EQ(int(pixels[0]), 0);
	CHECK_EQ(int(pixels[4]), 255);
	CHECK_EQ(int(pixels[6]), 0);
	CHECK_EQ(int(pixels[7]), 255);
}
