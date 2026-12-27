// Éditeur de contenu du Studio : champs, natures de bloc, structures, textes traduits.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <i18n/i18n.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/studio/content_model.hpp"

using namespace voxelia::studio;
using dataio::Node;

namespace {
/// Le bloc tel que le moteur le comprend.
voxel::BlockDef Load(const dataio::NodePtr &def) {
	voxel::BlockRegistry blocks;
	const dataio::NodePtr list = Node::MakeArray();
	list->Push(def);
	(void)blocks.LoadDefinitions(list, "test", {});
	return blocks.Get(blocks.Find("test:x"));
}
} // namespace

TEST(ContentModel_FieldsAndNaturesReachTheEngine) {
	const auto def = NewDefinition(ContentKind::Block, "x");
	SetField(def, "physics.surface.slipperiness", Node::MakeFloat(0.25));
	CHECK(GetField(def, "physics.surface.slipperiness")->AsFloat() == 0.25f);
	CHECK(GetField(def, "physics.surface.absent") == nullptr);
	CHECK(Load(def).solid);
	ApplyNature(def, BlockNature::Liquid);
	CHECK(Load(def).IsLiquid() && !Load(def).solid);
	ApplyNature(def, BlockNature::Falling);
	CHECK(Load(def).falling && Load(def).solid && !Load(def).IsLiquid());
	ApplyNature(def, BlockNature::Light);
	CHECK(Load(def).light == 14 && !Load(def).falling);
	ApplyNature(def, BlockNature::Slippery);
	CHECK(Load(def).surfaceSlipperiness > 0.8f);
	ApplyNature(def, BlockNature::Decor);
	CHECK(!Load(def).solid);
	const auto copy = CloneNode(def);
	SetField(copy, "graphics.light", Node::MakeInt(3));
	CHECK_EQ(GetField(def, "graphics.light")->AsInt(), int64_t{14});
}

// Toutes les structures livrées survivent à une ouverture suivie d'un enregistrement.
TEST(ContentModel_ShippedStructuresRoundTrip) {
	auto doc = dataio::LoadJsonFile("games/voxelia/mods/core/world/structures.json");
	REQUIRE(doc.IsOk());
	size_t checked = 0;
	for (const auto &def : doc.Value()->AsArray()) {
		auto grid = StructureGrid::FromJson(def);
		REQUIRE(grid.has_value());
		const auto again = CloneNode(def);
		grid->ToJson(again);
		const auto back = StructureGrid::FromJson(again);
		REQUIRE(back.has_value());
		CHECK(back->cells == grid->cells && back->anchor == grid->anchor);
		++checked;
	}
	CHECK(checked > 30);
	StructureGrid g;
	g.cells.assign(1, ' ');
	g.Resize(3, 2, 3);
	const char stone = g.LetterOf("core:stone");
	CHECK_EQ(stone, 'S');
	CHECK_EQ(g.LetterOf("core:sand"), 's');
	CHECK_EQ(g.LetterOf("core:stone"), 'S');
	g.Set(2, 1, 2, stone);
	g.Resize(4, 5, 4);
	CHECK_EQ(g.At(2, 1, 2), stone);
	g.Resize(2, 1, 2);
	CHECK_EQ(g.cells.size(), size_t{4});
}

TEST(ContentModel_CatalogTextIsReplacedInPlace) {
	const std::string json = "{\n\t\"strings\": {\n\t\t\"a.name\": \"Un \\\"mot\\\"\",\n\t\t\"b.name\": \"B\"\n\t}\n}\n";
	const auto out = ReplaceCatalogText(json, "a.name", "Été \"x\"");
	REQUIRE(out.has_value());
	CHECK_EQ(*out, std::string("{\n\t\"strings\": {\n\t\t\"a.name\": \"Été \\\"x\\\"\",\n\t\t\"b.name\": \"B\"\n\t}\n}\n"));
	CHECK(!ReplaceCatalogText(json, "c.name", "x").has_value());
}

TEST(ContentModel_NewBiomeGetsAFirstRule) {
	std::ifstream in("games/voxelia/mods/core/world/biome_rules.json");
	const std::string shipped((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	const auto before = dataio::ParseJson(shipped);
	REQUIRE(before.IsOk());
	const auto text = InsertBiomeRule(shipped, "core:essai");
	REQUIRE(text.has_value());
	const auto after = dataio::ParseJson(*text);
	REQUIRE(after.IsOk());
	CHECK_EQ(after.Value()->Size(), before.Value()->Size() + 1);
	CHECK_EQ((*after.Value()->AsArray()[0])["biome"]->AsString(), std::string_view("core:essai"));
	CHECK(dataio::ParseJson(*InsertBiomeRule("", "a:b")).IsOk());
	CHECK(!InsertBiomeRule("{}", "a:b").has_value());
}
