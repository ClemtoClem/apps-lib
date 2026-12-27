// Gestion des mondes : renommer, dupliquer, corbeille, tri, recherche.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <format>
#include <fstream>

#include <unistd.h>

#include <i18n/i18n.hpp>

#include "voxelia/core/worlds.hpp"

namespace {
namespace fs = std::filesystem;
struct Dir {
	fs::path root = fs::temp_directory_path() / std::format("voxelia-worlds-{}", ::getpid());
	fs::path worlds = root / "worlds";
	Dir() {
		(void)i18n::LoadLanguage("fr", "games/voxelia/i18n"); // textes comparés en français
		fs::remove_all(root);
		Make("alpha", "Alpha", "02/12/2026 10:00", "01/01/2026 10:00");
		Make("beta", "Béta", "24/11/2026 23:00", "05/03/2026 10:00");
	}
	~Dir() { fs::remove_all(root); }
	void Make(const std::string &folder, const std::string &name, const std::string &played, const std::string &created) const {
		voxelia::WorldSettings w;
		w.name = name;
		w.lastPlayed = played;
		w.created = created;
		w.seed = 1234;
		(void)w.Save(worlds / folder);
		fs::create_directories(worlds / folder / "regions");
		std::ofstream(worlds / folder / "regions" / "r.bin") << std::string(4096, 'x');
	}
};
} // namespace

TEST(Worlds_ListSortAndSearch) {
	Dir d;
	auto list = voxelia::ListWorlds(d.worlds);
	REQUIRE(list.size() == 2u);
	CHECK(list[0].folder == "alpha"); // joué en décembre : avant novembre, malgré « 02 » < « 24 »
	CHECK(list[0].bytes >= 4096u);
	CHECK(voxelia::ListWorlds(d.worlds, voxelia::WorldSort::Created)[0].folder == "beta");
	CHECK(voxelia::ListWorlds(d.worlds, voxelia::WorldSort::Name)[0].folder == "alpha");
	CHECK(voxelia::WorldMatches(list[0].settings, "ALPH"));
	CHECK(voxelia::WorldMatches(list[0].settings, "1234"));
	CHECK(!voxelia::WorldMatches(list[0].settings, "zzz"));
	CHECK(voxelia::SizeText(3'250'000) == "3,1 Mo");
}

TEST(Worlds_RenameDuplicateTrash) {
	Dir d;
	CHECK(voxelia::RenameWorld(d.worlds, "alpha", "  Nouveau nom ").IsOk());
	CHECK(voxelia::WorldSettings::Load(d.worlds / "alpha")->name == "Nouveau nom");
	CHECK(!voxelia::RenameWorld(d.worlds, "alpha", "   ").IsOk());
	CHECK(!voxelia::RenameWorld(d.worlds, "../trash", "x").IsOk());

	auto copy = voxelia::DuplicateWorld(d.worlds, "alpha");
	REQUIRE(copy.IsOk());
	CHECK(copy.Value() != "alpha");
	CHECK(voxelia::WorldSettings::Load(d.worlds / copy.Value())->name == "Nouveau nom (copie)");
	CHECK(fs::exists(d.worlds / copy.Value() / "regions" / "r.bin"));
	CHECK(voxelia::DuplicateWorld(d.worlds, "alpha").Value() != copy.Value()); // deux copies : deux dossiers

	auto trashed = voxelia::TrashWorld(d.worlds, "beta");
	REQUIRE(trashed.IsOk());
	CHECK(!fs::exists(d.worlds / "beta"));
	CHECK(fs::exists(trashed.Value() / "world.json")); // rien n'est perdu
	CHECK(voxelia::RestoreWorld(trashed.Value(), d.worlds, "beta").IsOk());
	CHECK(fs::exists(d.worlds / "beta" / "world.json"));
	CHECK(!voxelia::TrashWorld(d.worlds, "absent").IsOk());
	CHECK(!voxelia::TrashWorld(d.worlds, "..").IsOk());
}
