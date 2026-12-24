// Data pack : sections connues, sections inconnues conservées, défauts embarqués.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>

#include <gamekit/data_pack.hpp>

using namespace gamekit;

namespace {

struct TempDir {
	std::filesystem::path path;
	explicit TempDir(const char *name) {
		path = std::filesystem::temp_directory_path() / name;
		std::error_code error;
		std::filesystem::remove_all(path, error);
		std::filesystem::create_directories(path, error);
	}
	~TempDir() {
		std::error_code error;
		std::filesystem::remove_all(path, error);
	}
};

const char *kPack = R"({
	"meta": { "game": "demo-test", "version": 1, "source": "test" },
	"currencies": [
		{ "id": "blood", "name": "Sang", "icon": "blood" },
		{ "id": "gold", "name": "Or", "icon": "gold" }
	],
	"stages": [
		{ "id": "stage1", "name": "Cimetière", "waves": 3, "enemies": ["skeleton"], "boss": "warden" }
	],
	"enemies": [
		{ "id": "skeleton", "hp": 100, "reward": { "blood": 3 } }
	],
	"upgrades": [],
	"shop": [],
	"ads": [
		{ "place": "ad_rewarded_GOLD", "mode": "timer", "duration": 30,
		  "grants": [{ "currency": "gold", "amount": 18 }] }
	],
	"section_locale": { "garde": true }
})";

} // namespace

TEST(DataPack_LoadMinimalAndDefaults) {
	auto parsed = DataPack::Parse(kPack);
	REQUIRE(parsed.IsOk());
	const DataPack &pack = parsed.Value();

	CHECK_EQ(std::string((*pack.Meta())["game"]->AsString()), std::string("demo-test"));
	CHECK_EQ(pack.List("currencies").size(), 2u);
	CHECK_EQ(pack.List("stages").size(), 1u);
	CHECK_EQ(pack.List("enemies").size(), 1u);
	CHECK_EQ(pack.List("upgrades").size(), 0u);
	CHECK_EQ(pack.List("shop").size(), 0u);
	CHECK_EQ(pack.List("ads").size(), 1u);

	// Recherche par identifiant.
	const dataio::NodePtr skeleton = pack.Find("enemies", "skeleton");
	REQUIRE_FALSE(skeleton->IsNone());
	CHECK_EQ(skeleton->Get("hp")->AsInt(), int64_t(100));
	CHECK(pack.Find("enemies", "absent")->IsNone());
	CHECK_EQ(pack.List("absente").size(), 0u);

	// Les sections inconnues sont conservées.
	CHECK(pack.Has("section_locale"));
	CHECK(pack.Root()->Get("section_locale")->Get("garde")->AsBool());

	// Fichier : même contenu que l'analyse directe.
	TempDir dir("apps-lib-gamekit-data");
	const std::filesystem::path path = dir.path / "data.json";
	{
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		out << kPack;
	}
	auto loaded = DataPack::Load(path);
	REQUIRE(loaded.IsOk());
	CHECK(loaded.Value().Root()->Equals(pack.Root()));

	CHECK(DataPack::Parse("[]").IsError());
	CHECK(DataPack::Load(dir.path / "absent.json").IsError());

	// Pack de démonstration : méta explicite, sections présentes et vides.
	const DataPack defaults = DataPack::Defaults();
	CHECK_EQ(std::string((*defaults.Meta())["source"]->AsString()), std::string("default"));
	for (const char *section : {"currencies", "stages", "enemies", "upgrades", "shop", "ads"})
		CHECK(defaults.List(section).empty());
}
