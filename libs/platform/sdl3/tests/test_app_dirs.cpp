#include "test.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#include <sdl3/sdl3.hpp>

using namespace sdl3;

#if !defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_APPLE)
TEST(AppConfigDir_UsesXdgConfigHomeAndAdoptsLegacyFile) {
	const std::filesystem::path root = std::filesystem::temp_directory_path() / "apps-lib-test-app-dirs";
	std::filesystem::remove_all(root);
	const std::filesystem::path config = root / "config", data = root / "data";
	std::filesystem::create_directories(config);
	std::filesystem::create_directories(data);
	// Environnement redirigé : aucun fichier n'est écrit dans le dossier personnel.
	setenv("XDG_CONFIG_HOME", config.c_str(), 1);
	setenv("XDG_DATA_HOME", data.c_str(), 1);

	const String dir = filesystem::AppConfigDir("demo-app");
	CHECK_EQ(std::string(dir.c_str()), (config / "apps-lib" / "demo-app").string() + "/");
	CHECK(std::filesystem::is_directory(config / "apps-lib" / "demo-app"));

	// Ancien emplacement (dossier de données) : le fichier est déplacé vers la configuration.
	const std::filesystem::path legacyDir(filesystem::AppDataDir("demo-app").c_str());
	CHECK(legacyDir.string().starts_with(data.string()));
	{
		std::ofstream(legacyDir / "settings.ini") << "language=fr\n";
	}
	const std::filesystem::path file(filesystem::AppConfigFile("demo-app", "settings.ini").c_str());
	CHECK_EQ(file.string(), (config / "apps-lib" / "demo-app" / "settings.ini").string());
	CHECK(std::filesystem::is_regular_file(file));
	CHECK(!std::filesystem::exists(legacyDir / "settings.ini"));
	std::string line;
	std::getline(std::ifstream(file), line);
	CHECK_EQ(line, std::string("language=fr"));
	// Fichier déjà présent : l'ancien n'écrase rien.
	{
		std::ofstream(legacyDir / "settings.ini") << "language=en\n";
	}
	(void)filesystem::AppConfigFile("demo-app", "settings.ini");
	std::getline(std::ifstream(file), line);
	CHECK_EQ(line, std::string("language=fr"));

	unsetenv("XDG_CONFIG_HOME");
	unsetenv("XDG_DATA_HOME");
	std::filesystem::remove_all(root);
}
#endif
