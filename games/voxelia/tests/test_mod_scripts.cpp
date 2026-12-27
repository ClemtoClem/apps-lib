// Scripts des mods : modules `import "mod:nom"` (dossier lib/), dépendances, bibliothèque
// standard confinée, et la bibliothèque `core:tags` du mod core.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>

#include <unistd.h>

#include <i18n/i18n.hpp>
#include <stdlib/stdlib.hpp>

#include "voxelia/core/settings.hpp"
#include "voxelia/scripting/script_host.hpp"

namespace {

namespace fs = std::filesystem;

struct TempMods {
	fs::path root;
	voxel::ModManager mods;
	TempMods() : root(fs::temp_directory_path() / std::format("voxelia-modscripts-{}", ::getpid())) {
		fs::remove_all(root);
		Write("base/mod.json", R"({"id": "base"})");
		Write("base/lib/maths.script", "fn double(x) { return x * 2 }\n");
		Write("base/lib/geo/init.script", "let ORIGINE = [0, 0, 0]\n");
		Write("extra/mod.json", R"({"id": "extra", "dependencies": ["base"]})");
		Write("extra/lib/outils.script", "const m = import \"base:maths\"\nfn quadruple(x) { return m.double(m.double(x)) }\n");
		Write("libre/mod.json", R"({"id": "libre"})");
		Write("eteint/mod.json", R"({"id": "eteint"})");
		Write("eteint/lib/x.script", "let X = 1\n");
		(void)mods.Discover(root, {"eteint"});
	}
	~TempMods() { fs::remove_all(root); }
	void Write(const fs::path &rel, std::string_view text) const {
		fs::create_directories((root / rel).parent_path());
		std::ofstream(root / rel) << text;
	}
};

} // namespace

TEST(ModScripts_ResolveAndDependencies) {
	TempMods t;
	CHECK(voxelia::LoadModModule(t.mods, "", "base:maths").IsOk());
	CHECK(voxelia::LoadModModule(t.mods, "base", "maths").IsOk()); // sans préfixe : le mod courant
	CHECK(voxelia::LoadModModule(t.mods, "", "base:geo").IsOk());  // dossier : init.script
	CHECK(!voxelia::LoadModModule(t.mods, "", "maths").IsOk());	   // console : préfixe obligatoire
	CHECK(voxelia::LoadModModule(t.mods, "extra", "base:maths").IsOk()); // dépendance déclarée
	auto undeclared = voxelia::LoadModModule(t.mods, "libre", "base:maths");
	CHECK(!undeclared.IsOk());
	(void)i18n::LoadLanguage("fr", "games/voxelia/i18n");
	CHECK(i18n::Localize(undeclared.Error()).find("dépendances") != std::string::npos);
	CHECK(!voxelia::LoadModModule(t.mods, "", "eteint:x").IsOk()); // mod désactivé
	CHECK(!voxelia::LoadModModule(t.mods, "", "inconnu:x").IsOk());
	CHECK(!voxelia::LoadModModule(t.mods, "", "base:../../etc/passwd").IsOk());
	CHECK(!voxelia::LoadModModule(t.mods, "", "base:absent").IsOk());
}

TEST(ModScripts_ImportInInterpreter) {
	TempMods t;
	script::Interpreter vm;
	stdlib::Options options;
	options.profile = stdlib::Profile::Sandboxed;
	auto session = stdlib::Install(vm, options);
	std::string current = "extra";
	vm.SetModuleLoader([&](std::string_view name) { return voxelia::LoadModModule(t.mods, current, name); });
	auto r = vm.Run("const o = import \"outils\" ; o.quadruple(5)");
	REQUIRE(r.IsOk());
	CHECK_EQ(r.Value().AsInt(), 20);
	// Bibliothèque standard confinée : calcul oui, système non.
	CHECK_EQ(vm.Run("const json = import \"json\" ; json.parse(\"[1, 2]\")[1]").Value().AsInt(), 2);
	CHECK(!vm.Run("const fs = import \"fs\" ; 1").IsOk());
	CHECK(!vm.Run("const p = import \"process\" ; 1").IsOk());
}

TEST(ModScripts_CoreTagsLibrary) {
	// La vraie bibliothèque du mod core (mods/core/lib/tags.script), avec un `entity` simulé.
	voxel::ModManager mods;
	(void)mods.Discover(fs::path(__FILE__).parent_path().parent_path() / "mods", {});
	REQUIRE(mods.Find("core") != nullptr);
	script::Interpreter vm;
	vm.SetModuleLoader([&](std::string_view name) { return voxelia::LoadModModule(mods, "core", name); });
	vm.RegisterModule("entity", {{"tags", [](script::Interpreter &, std::span<const script::Value> a) -> Result<script::Value, std::string> {
								   script::List l;
								   if (a[0].AsInt() == 7)
									   l.emplace_back("hostile");
								   return Ok(script::Value(std::move(l)));
							   }}});
	REQUIRE(vm.Run("const taglib = import \"core:tags\" ; 1").IsOk());
	// Régression : `has_tag` défini par deux scripts du core se remplaçait (les créatures ne
	// voyaient jamais d'ennemi). Le module a sa portée : aucune globale n'est écrasée.
	CHECK(vm.Run("taglib.entity_has(7, \"hostile\")").Value().Truthy());
	CHECK(!vm.Run("taglib.entity_has(8, \"hostile\")").Value().Truthy());
	CHECK(vm.Run("taglib.list_has([\"ore\", \"stone\"], \"ore\")").Value().Truthy());
	CHECK(!vm.Run("taglib.list_has(nil, \"ore\")").Value().Truthy());
	CHECK(vm.GetGlobal("list_has").IsNil());
}

TEST(ModScripts_WorldUsesModGenerator) {
	voxel::ModManager mods;
	(void)mods.Discover(fs::path(__FILE__).parent_path().parent_path() / "mods", {});
	const voxel::ModGenerator *islands = voxelia::FindModGenerator(mods, "core:islands");
	REQUIRE(islands != nullptr); // déclaré dans mods/core/mod.json
	voxelia::WorldSettings w;
	voxelia::UseModGenerator(w, *islands);
	CHECK(w.generator == int(voxel::GeneratorType::Empty));
	const voxel::TerrainSettings t = w.Terrain();
	CHECK(t.type == voxel::GeneratorType::Empty);
	CHECK_EQ(t.script, std::string("core:islands"));
	// Enregistré avec le monde, relu à l'ouverture.
	const fs::path dir = fs::temp_directory_path() / std::format("voxelia-world-{}", ::getpid());
	REQUIRE(w.Save(dir));
	auto loaded = voxelia::WorldSettings::Load(dir);
	REQUIRE(loaded.has_value());
	CHECK_EQ(loaded->scriptGenerator, std::string("core:islands"));
	fs::remove_all(dir);
	CHECK(voxelia::FindModGenerator(mods, "core:absent") == nullptr);
}
