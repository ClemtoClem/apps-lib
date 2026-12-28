// Schémas des données des plugins et écriture des définitions.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

#include <i18n/i18n.hpp>

#include "voxelia/studio/definitions.hpp"

using namespace voxelia::studio;
using dataio::Node;
namespace fs = std::filesystem;

namespace {
const fs::path kGame = "games/voxelia";

PluginFolders Folders(const fs::path &root = kGame / "plugins") {
	PluginFolders out;
	for (const auto &e : fs::directory_iterator(root))
		if (fs::exists(e.path() / "plugin.json"))
			out.emplace_back(e.path().filename().string(), e.path());
	return out;
}
SchemaRegistry Schemas() {
	SchemaRegistry s;
	s.Load(kGame / "schemas");
	for (const auto &[_, dir] : Folders())
		s.Load(dir / "schemas");
	s.Finish();
	return s;
}
std::string Text(const fs::path &file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
dataio::NodePtr Json(std::string_view text) { return dataio::ParseJson(StringView(text)).Value(); }
} // namespace

TEST(Schema_CoversEveryShippedDefinition) {
	const SchemaRegistry schemas = Schemas();
	CHECK(schemas.Errors().empty());
	std::map<std::string, size_t> counts;
	std::map<fs::path, dataio::NodePtr> files;
	size_t issues = 0;
	for (Definition &d : ScanDefinitions(schemas, Folders())) {
		++counts[d.kind];
		dataio::NodePtr &root = files[d.file];
		if (!root)
			root = dataio::LoadJsonFile(d.file.string()).Value();
		const dataio::NodePtr def = d.index == Definition::kWholeFile ? root : root->items[d.index];
		for (const SchemaIssue &issue : Validate(*schemas.Find(d.kind), def))
			if (++issues <= 60)
				printf("%s : %s : %s\n", d.Key().c_str(), issue.path.c_str(), i18n::Localize(issue.message).c_str());
	}
	CHECK_EQ(issues, size_t{0});
	CHECK_EQ(counts["block"], size_t{2131});
	CHECK_EQ(counts["item"], size_t{375});
	CHECK_EQ(counts["recipe"], size_t{897});
	CHECK_EQ(counts["entity"], size_t{112});
	CHECK_EQ(counts["feature"], size_t{41});
	CHECK_EQ(counts["structure"], size_t{81});
	CHECK_EQ(counts["plugin"], size_t{21});
	for (const KindSchema &k : schemas.Kinds())
		CHECK(counts[k.id] > 0);
}

TEST(Schema_FieldNotation) {
	const FieldSchema light = ParseField("light", Node::MakeString("int 0 15 =3"));
	CHECK(light.type == ValueType::Int && light.max == 15 && light.fallback == "3");
	CHECK_EQ(DefaultValue(light)->AsInt(), int64_t{3});
	const FieldSchema drops = ParseField("drops", Json(R"({"oneOf": ["ref item,block", {"item": "ref item", "count": "int 1 64 =1"}]})"));
	CHECK(VariantFor(drops, Json(R"("vanilla:stone")")).type == ValueType::Reference);
	CHECK(VariantFor(drops, Json(R"({"item": "vanilla:stone"})")).type == ValueType::Object);
	CHECK(!Accepts(drops, Json("3")));
	CHECK(ParseField("k", Json(R"({"*": "text"})")).type == ValueType::Map);
}

TEST(Schema_PathsEditNestedValues) {
	const auto def = Json(R"({"id":"x","graphics":{"light":3},"list":[{"a":1},{"a":2}]})");
	SetValueAt(def, "list/1/a", Node::MakeInt(5));
	SetValueAt(def, "physics/surface/speed", Node::MakeFloat(2));
	CHECK_EQ(ValueAt(def, "list/1/a")->AsInt(), int64_t{5});
	RemoveAt(def, "graphics/light"); // l'objet vide part aussi
	CHECK(!ValueAt(def, "graphics"));
	DuplicateAt(def, "list/0");
	MoveAt(def, "list/2", -2 + 1);
	CHECK_EQ(std::string(dataio::WriteJson(def->Get("list"), -1)), std::string(R"([{"a":1},{"a":5},{"a":1}])"));
	CHECK(RenameAt(def, "list", "items"));
	CHECK(!RenameAt(def, "items", "id"));
	CHECK_EQ(std::string(def->Keys()[1]), std::string("items")); // garde sa place
}

TEST(Definitions_EditKeepsTheRestOfTheFile) {
	const fs::path dir = fs::temp_directory_path() / "voxelia-definitions-test";
	fs::remove_all(dir);
	fs::create_directories(dir / "blocks");
	const std::string original = "// Blocs\n[\n\t{\"id\": \"a\", \"displayName\": \"A\"}, // premier\n\t{\"id\": \"b\", \"gameplay\": {\"hardness\": 1.5}}\n]\n";
	std::ofstream(dir / "blocks" / "x.json") << original;
	const SchemaRegistry schemas = Schemas();
	const KindSchema &kind = *schemas.Find("block");
	auto all = ScanDefinitions(schemas, {{"demo", dir}});
	REQUIRE(all.size() == 2u);
	auto value = ReadDefinition(all[1]);
	REQUIRE(value.IsOk());
	CHECK(!WriteDefinition(all[1], value.Value()));
	CHECK_EQ(Text(dir / "blocks" / "x.json"), original); // rien à changer : fichier identique
	SetValueAt(value.Value(), "gameplay/hardness", Node::MakeFloat(3));
	CHECK(!WriteDefinition(all[1], value.Value()));
	std::string expected = original;
	expected.replace(expected.find("1.5"), 3, "3.0");
	CHECK_EQ(Text(dir / "blocks" / "x.json"), expected);

	auto made = CreateDefinition(kind, "demo", dir, "c", NewDefinition(kind, "c"));
	REQUIRE(made.IsOk());
	CHECK(!CreateDefinition(kind, "demo", dir, "c", NewDefinition(kind, "c")).IsOk());
	CHECK_EQ(ScanDefinitions(schemas, {{"demo", dir}}).size(), size_t{3});
	CHECK(!RemoveDefinition(made.Value()));
	CHECK(!fs::exists(made.Value().file)); // dernière définition du fichier
	CHECK(!RemoveDefinition(all[0]));
	CHECK_EQ(ScanDefinitions(schemas, {{"demo", dir}}).size(), size_t{1});
	const KindSchema &entity = *schemas.Find("entity");
	auto creature = CreateDefinition(entity, "demo", dir, "bird", NewDefinition(entity, "bird"));
	REQUIRE(creature.IsOk());
	CHECK(fs::exists(dir / "entities" / "bird.json"));
	fs::remove_all(dir);
}

// Un texte visible reçoit une clé tirée de sa place.
TEST(Schema_TextKeysFollowThePath) {
	const auto json = [](const char *text) { return dataio::ParseJson(text).Value(); };
	CHECK(TextKey("block", "demo", json(R"({"id": "glass"})"), "displayName") == "block.demo.glass.name");
	CHECK(TextKey("entity", "demo", json(R"({"id": "vanilla:cow"})"), "description") == "entity.vanilla.cow.description");
	const dataio::NodePtr plugin = json(R"({"id": "demo", "settings": [{"id": "speed"}], "generators": [{"id": "moon"}]})");
	CHECK(TextKey("plugin", "demo", plugin, "name") == "plugin.demo.name");
	CHECK(TextKey("plugin", "demo", plugin, "settings/0/label") == "plugin.demo.setting.speed.label");
	CHECK(TextKey("plugin", "demo", plugin, "generators/0/name") == "generator.demo.moon.name");
	CHECK(TextKey("feature", "demo", json(R"({"id": "wind"})"), "params/force/label") == "feature.demo.wind.param.force.label");
	CHECK(TextKey("config", "demo", json(R"({"values": {"tiers": [{}, {}]}})"), "values/tiers/1/title") == "config.demo.tiers.1.title");
}
