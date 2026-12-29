// Réglages bornés du jeu, d'un monde et d'un serveur : valeurs de départ, lecture des fichiers, /property.
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

#include <cpp-maker/test.hpp>
#include <voxel/terrain.hpp>

#include "voxelia/core/parameters.hpp"
#include "voxelia/core/settings.hpp"
#include "voxelia/net/protocol.hpp"
#include "voxelia/net/server_files.hpp"

using namespace voxelia;
namespace P = voxelia::parameters;

namespace {
/// Dossier vide, retiré à la fin.
struct TempFolder {
	fs::path path;
	explicit TempFolder(const char *name) : path(fs::temp_directory_path() / (std::string("voxelia_parameters_") + name)) {
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempFolder() {
		std::error_code ec;
		fs::remove_all(path, ec);
	}
	void Write(const char *file, const char *text) const { std::ofstream(path / file) << text; }
};
} // namespace

TEST(Parameters_SettingsAreClampedWhenRead) {
	const TempFolder dir("settings");
	dir.Write("settings.json", R"({"viewDistance": 9999999999, "verticalDistance": -4, "fov": 500, "fogStart": -1, "sensitivityMilli": 0,
		"masterVolume": 7, "uiScale": 0.01, "uploadBudgetMB": 0, "maxPendingLoads": 12, "brightness": 1.234, "vsync": false})");
	const Settings s = Settings::Load(dir.path / "settings.json");
	CHECK_EQ(s.viewDistance, P::graphics::kViewDistance.max);
	CHECK_EQ(s.verticalDistance, P::graphics::kVerticalDistance.min);
	CHECK_NEAR(s.fov, P::graphics::kFov.max, 1e-4f);
	CHECK_NEAR(s.fogStart, P::graphics::kFogStart.min, 1e-4f);
	CHECK_NEAR(s.sensitivity, P::controls::kSensitivity.min, 1e-4f);
	CHECK_NEAR(s.masterVolume, 1.f, 1e-4f);
	CHECK_NEAR(s.uiScale, P::graphics::kUiScale.min, 1e-4f);
	CHECK_EQ(s.uploadBudgetMB, P::performance::kUploadBudget.min);
	// Dans les bornes : gardé tel quel, même entre deux pas. Absent : valeur par défaut.
	CHECK_EQ(s.maxPendingLoads, 12);
	CHECK_NEAR(s.brightness, 1.234f, 1e-4f);
	CHECK(!s.vsync);
	CHECK_EQ(s.maxEntities, P::graphics::kMaxEntities.value);
}

TEST(Parameters_SettingsRoundTrip) {
	const TempFolder dir("roundtrip");
	Settings s;
	s.viewDistance = P::graphics::kViewDistance.max;
	s.musicVolume = 0.f;
	s.flySpeed = P::controls::kFlySpeed.min;
	REQUIRE(s.Save(dir.path / "settings.json"));
	const Settings r = Settings::Load(dir.path / "settings.json");
	CHECK_EQ(r.viewDistance, s.viewDistance);
	CHECK_NEAR(r.musicVolume, 0.f, 0.f);
	CHECK_NEAR(r.flySpeed, s.flySpeed, 1e-4f);
	CHECK_NEAR(r.fov, P::graphics::kFov.value, 1e-4f);
	// Ancien format : radians par pixel.
	dir.Write("settings.json", R"({"sensitivity": 0.004})");
	CHECK_NEAR(Settings::Load(dir.path / "settings.json").sensitivity, 4.f, 1e-3f);
}

TEST(Parameters_WorldIsClampedWhenRead) {
	CHECK_EQ(P::world::kGenerator.max, int(voxel::GeneratorType::Empty));
	const TempFolder dir("world");
	dir.Write("world.json", R"({"gameMode": 8, "difficulty": -3, "generator": 77, "relief": 40, "dayLengthMinutes": 0, "startTime": 2})");
	const auto w = WorldSettings::Load(dir.path);
	REQUIRE(w.has_value());
	CHECK_EQ(w->gameMode, 1);
	CHECK_EQ(w->difficulty, 0);
	CHECK_EQ(w->generator, P::world::kGenerator.max);
	CHECK_NEAR(w->relief, P::world::kRelief.max, 1e-4f);
	CHECK_EQ(w->dayLengthMinutes, 1);
	CHECK_NEAR(w->startTime, 1.f, 1e-4f);
}

TEST(Parameters_ServerFollowsItsBounds) {
	CHECK_EQ(int(net::kDefaultPort), P::server::kPort.value);
	struct Case {
		const char *key;
		const math::I32Parameter &p;
	};
	const Case cases[] = {{"port", P::server::kPort}, {"maxPlayers", P::server::kMaxPlayers}, {"viewDistance", P::server::kViewDistance}, {"difficulty", P::world::kDifficulty},
						  {"autoSaveMinutes", P::server::kAutoSaveMinutes}, {"backupHours", P::server::kBackupHours}, {"keepBackups", P::server::kKeepBackups},
						  {"idleStopMinutes", P::server::kIdleStopMinutes}};
	net::ServerConfig c;
	for (const Case &k : cases) {
		CHECK(c.Get(k.key) == std::to_string(k.p.value));
		CHECK(c.Set(k.key, "99999999999"));
		CHECK(c.Get(k.key) == std::to_string(k.p.max));
		CHECK(c.Set(k.key, "-5"));
		CHECK(c.Get(k.key) == std::to_string(k.p.min));
		CHECK(!c.Set(k.key, ""));
		CHECK(!c.Set(k.key, "3x"));
		CHECK(c.Get(k.key) == std::to_string(k.p.min)); // refusé : inchangé
	}
	const TempFolder dir("server");
	dir.Write("server.json", R"({"port": 0, "maxPlayers": 5000, "viewDistance": 1, "keepBackups": 0, "autoSaveMinutes": 7, "pvp": false, "autoStart": true})");
	const auto r = net::ServerConfig::Load(dir.path);
	REQUIRE(r.has_value());
	CHECK_EQ(int(r->port), P::server::kPort.min);
	CHECK_EQ(r->maxPlayers, P::server::kMaxPlayers.max);
	CHECK_EQ(r->viewDistance, P::server::kViewDistance.min);
	CHECK_EQ(r->keepBackups, P::server::kKeepBackups.min);
	CHECK_EQ(r->autoSaveMinutes, 7);
	CHECK_EQ(r->idleStopMinutes, P::server::kIdleStopMinutes.value);
	CHECK(!r->pvp);
	CHECK(r->autoStart);
	CHECK(!net::ServerConfig{}.Set("autoStart", "true")); // réservé à la fenêtre de gestion
}
