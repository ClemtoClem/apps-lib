// Studio : natures de bloc, grille des structures.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <string>

#include <i18n/i18n.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/studio/content_model.hpp"
#include "voxelia/studio/schema.hpp"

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
	const auto def = dataio::ParseJson(StringView(R"({"id": "x", "graphics": {"texture": "vanilla:stone", "material": "OPAQUE"}, "gameplay": {"hardness": 1.5}})")).Value();
	SetValueAt(def, "physics/surface/slipperiness", Node::MakeFloat(0.25));
	CHECK(ValueAt(def, "physics/surface/slipperiness")->AsFloat() == 0.25f);
	CHECK(ValueAt(def, "physics/surface/absent") == nullptr);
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
	const auto copy = def->Clone();
	SetValueAt(copy, "graphics/light", Node::MakeInt(3));
	CHECK_EQ(ValueAt(def, "graphics/light")->AsInt(), int64_t{14});

	// Épaisseur des blocs plats et réaction aux saisons : éditables et relues par le moteur.
	CHECK_EQ(Load(def).thickness, uint8_t{16});
	CHECK(Load(def).season == voxel::BlockDef::SeasonLook::None);
	SetValueAt(def, "graphics/thickness", Node::MakeInt(3));
	SetValueAt(def, "graphics/season", Node::MakeString("blossom"));
	CHECK_EQ(Load(def).thickness, uint8_t{3});
	CHECK(Load(def).season == voxel::BlockDef::SeasonLook::Blossom);
	CHECK(!Load(def).IsOpaque()); // un bloc plat ne masque pas les faces voisines
	SetValueAt(def, "graphics/season", Node::MakeString("snow"));
	CHECK(Load(def).season == voxel::BlockDef::SeasonLook::Snow);
}

// Toutes les structures livrées survivent à une ouverture suivie d'un enregistrement.
TEST(ContentModel_ShippedStructuresRoundTrip) {
	size_t checked = 0;
	for (const auto &file : std::filesystem::recursive_directory_iterator("games/voxelia/plugins/vanilla/world/structures")) {
		if (file.path().extension() != ".json")
			continue;
		const auto doc = dataio::LoadJsonFile(file.path().string());
		REQUIRE(doc.IsOk());
		for (const auto &def : doc.Value()->AsArray()) {
			auto grid = StructureGrid::FromJson(def);
			REQUIRE(grid.has_value());
			const auto again = def->Clone();
			grid->ToJson(again);
			const auto back = StructureGrid::FromJson(again);
			REQUIRE(back.has_value());
			CHECK(back->cells == grid->cells && back->anchor == grid->anchor);
			++checked;
		}
	}
	CHECK(checked > 30);
	StructureGrid g;
	g.cells.assign(1, ' ');
	g.Resize(3, 2, 3);
	const char stone = g.LetterOf("vanilla:stone");
	CHECK_EQ(stone, 'S');
	CHECK_EQ(g.LetterOf("vanilla:sand"), 's');
	CHECK_EQ(g.LetterOf("vanilla:stone"), 'S');
	g.Set(2, 1, 2, stone);
	g.Resize(4, 5, 4);
	CHECK_EQ(g.At(2, 1, 2), stone);
	g.Resize(2, 1, 2);
	CHECK_EQ(g.cells.size(), size_t{4});
}
