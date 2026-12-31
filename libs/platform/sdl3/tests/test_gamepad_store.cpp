#include "test.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <core/paths.hpp>
#include <sdl3/input/gamepad_store.hpp>

using namespace sdl3;

namespace {

Guid MakeGuid(uint8_t marker) {
	Guid g;
	g.data[0] = marker;
	g.data[1] = 0xde;
	g.data[2] = 0xad;
	g.data[15] = marker ^ 0x55;
	return g;
}

} // namespace

TEST(GamepadStore, RemembersByGuidAndSharesProfilesAcrossApps) {
	const std::filesystem::path root = std::filesystem::temp_directory_path() / "apps-lib-gamepad-store-test";
	std::error_code ec;
	std::filesystem::remove_all(root, ec);
	const std::filesystem::path file = root / "gamepads.json";

	const Guid padA = MakeGuid(1);
	const Guid padB = MakeGuid(2);
	GamepadStore store(file);
	CHECK(store.Remember(padA, "Manette A", int(GamepadType::XBOXONE), "03000000-mapping-a"));
	CHECK(store.Remember(padB, "Manette B", int(GamepadType::PS5), "03000000-mapping-b"));
	CHECK(store.Contains(padA));
	CHECK(store.Contains(padB));
	CHECK(!store.Contains(MakeGuid(9)));
	REQUIRE(store.References().size() == size_t(2));
	CHECK(store.References()[0] == padA);
	CHECK(store.References()[1] == padB);
	CHECK(std::filesystem::is_regular_file(file));

	// Profils par application, partagés entre deux instances (donc entre applications).
	CHECK(store.SetProfile(padA, "mute", R"({"deadzone":0.2,"bindings":{"interact":[0,-1,-1]}})"));
	CHECK(store.SetProfile(padA, "autre", R"({"sensibilite":3})"));
	CHECK(!store.SetProfile(padA, "mute", "{pas du json"));

	GamepadStore reader(file);
	const std::string profile = reader.Profile(padA, "mute");
	CHECK(profile.find("deadzone") != std::string::npos);
	CHECK(profile.find("interact") != std::string::npos);
	CHECK(reader.Profile(padA, "autre").find("sensibilite") != std::string::npos);
	CHECK(reader.Profile(padB, "mute").empty());
	CHECK(reader.Record(padA).find("Manette A") != std::string::npos);
	CHECK(reader.Record(padA).find("mapping-a") != std::string::npos);
	CHECK(reader.Mapping(padA) == "03000000-mapping-a");
	CHECK(reader.Mapping(padB) == "03000000-mapping-b");

	// Une modification dans une instance ne perd pas les données des autres.
	CHECK(reader.SetProfile(padB, "mute", R"({"look_speed":4.5})"));
	const GamepadStore reader2(file);
	CHECK(reader2.Profile(padA, "mute").find("deadzone") != std::string::npos);
	CHECK(reader2.Profile(padA, "autre").find("sensibilite") != std::string::npos);
	CHECK(reader2.Profile(padB, "mute").find("look_speed") != std::string::npos);

	// Effacer un profil ne touche pas aux autres applications ni aux autres manettes.
	GamepadStore writer(file);
	CHECK(writer.SetProfile(padA, "autre", ""));
	CHECK(reader2.Profile(padA, "autre").empty());
	CHECK(reader2.Profile(padA, "mute").find("deadzone") != std::string::npos);
	CHECK(reader2.Contains(padB));

	std::filesystem::remove_all(root, ec);
}

#if !defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_APPLE)
TEST(GamepadStore, DefaultFileLivesInSharedAppsLibDataDir) {
	const char *oldXdg = std::getenv("XDG_DATA_HOME");
	const std::string old = oldXdg ? oldXdg : "";
	const std::filesystem::path root = std::filesystem::temp_directory_path() / "apps-lib-gamepad-store-xdg";
	std::error_code ec;
	std::filesystem::remove_all(root, ec);
	std::filesystem::create_directories(root);
	::setenv("XDG_DATA_HOME", root.c_str(), 1);
	const std::filesystem::path file = GamepadStore::DefaultFile();
	CHECK_EQ(file, root / "apps-lib" / "gamepads.json");
	GamepadStore store;
	CHECK(store.Remember(MakeGuid(7), "Manette XDG", int(GamepadType::STANDARD), ""));
	CHECK(std::filesystem::is_regular_file(root / "apps-lib" / "gamepads.json"));
	if (oldXdg)
		::setenv("XDG_DATA_HOME", old.c_str(), 1);
	else
		::unsetenv("XDG_DATA_HOME");
	std::filesystem::remove_all(root, ec);
}
#endif
