// MUTE : application graphique, serveur dédié ou simulation sans fenêtre.
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include <app/app.hpp>

#include "mute/app/dedicated.hpp"
#include "mute/app/mute_app.hpp"
#include "mute/core/modes.hpp"
#include "mute/core/types.hpp"

namespace {

constexpr const char *kUsage = R"(MUTE, extraction coopérative silencieuse

  mute                         menu principal
  mute --solo                  mission seul
  mute --host                  héberge une partie et y joue
  mute --connect ADRESSE[:PORT]
  mute --dedicated             serveur sans fenêtre (tous les joueurs prêts : départ)
  mute --simulate N            N missions jouées par des robots, pour étalonner la difficulté

  --map facility|mall|apartments|offices|museum|power_plant|research|water_works|haunted_house|castle|farm|university
  --map-size small|medium|large
  --difficulty calm|standard|hard|nightmare, ou le nom d'un mode personnalisé enregistré
  --seed N  --quota N  --time-limit SECONDES
  --rounds N (5 à 20, 0 = automatique)  --campaign-level N  --load FICHIER
  serveur : --save FICHIER (sauvegarde automatique de la session)
  --name PSEUDO  --lang fr|en
  --remote[=DOSSIER]           pilotage par requêtes JSON (voir apps/pilot)
  serveur : --port N  --udp-port N  --max-players N  --voice-range M  --rotate
  simulation : --players N  --all-maps
)";

struct Args {
	int count;
	char **values;
	int at = 1;

	/// Lit « --nom valeur » ou « --nom=valeur ».
	bool Value(std::string_view name, std::string &out) {
		const std::string_view arg(values[at]);
		if (arg == name) {
			if (at + 1 < count)
				out = values[++at];
			return true;
		}
		if (arg.size() > name.size() && arg.starts_with(name) && arg[name.size()] == '=') {
			out = std::string(arg.substr(name.size() + 1));
			return true;
		}
		return false;
	}
	template <typename T> bool Number(std::string_view name, T &out, T lo, T hi) {
		std::string text;
		if (!Value(name, text))
			return false;
		double v = 0;
		if (const auto r = std::from_chars(text.data(), text.data() + text.size(), v); r.ec == std::errc() && r.ptr == text.data() + text.size())
			out = T(std::clamp(v, double(lo), double(hi)));
		else
			std::fprintf(stderr, "mute : %s attend un nombre, « %s » ignoré\n", std::string(name).c_str(), text.c_str());
		return true;
	}
};

} // namespace

int main(int argc, char **argv) {
	mute::LaunchOptions launch;
	mute::DedicatedOptions server;
	mute::MissionSetup mission;
	using Start = mute::LaunchOptions::Start;
	bool dedicated = false, allMaps = false, chosen = false;
	int simulate = 0, players = 2;
	Args args{argc, argv};
	std::string value;
	for (; args.at < argc; ++args.at) {
		const std::string_view arg(argv[args.at]);
		if (arg == "--help" || arg == "-h") {
			std::fputs(kUsage, stdout);
			return 0;
		}
		if (arg == "--dedicated") {
			dedicated = true;
		} else if (arg == "--solo") {
			launch.start = Start::Solo;
		} else if (arg == "--host") {
			launch.start = Start::Host;
		} else if (arg == "--remote" || arg.starts_with("--remote=")) {
			launch.remote = true;
			launch.remoteFolder = arg.size() > 9 ? std::string(arg.substr(9)) : std::string();
		} else if (arg == "--rotate") {
			server.rotate = true;
		} else if (arg == "--all-maps") {
			allMaps = true;
		} else if (args.Value("--connect", value)) {
			launch.start = Start::Connect;
			const size_t colon = value.rfind(':');
			launch.connectAddress = value.substr(0, colon);
			if (colon != std::string::npos)
				launch.connectPort = uint16_t(std::strtoul(value.c_str() + colon + 1, nullptr, 10));
		} else if (args.Value("--name", value)) {
			server.name = launch.nickname = value;
		} else if (args.Value("--lang", value)) {
			launch.language = value;
		} else if (args.Value("--map", value)) {
			mission.map = mute::MapFromName(value, mute::MapId::Mall);
			chosen = true;
		} else if (args.Value("--map-size", value) || args.Value("--size", value)) {
			mission.mapSize = mute::MapSizeFromName(value, mute::MapSize::Small);
			chosen = true;
		} else if (args.Value("--difficulty", value)) {
			mission.difficulty = mute::DifficultyFromName(value, mute::Difficulty::Count);
			if (mission.difficulty >= mute::Difficulty::Custom) {
				mute::ModeLibrary library(mute::ModeLibrary::DefaultFile());
				library.Load();
				const int saved = library.Find(value);
				if (saved < 0) {
					std::fprintf(stderr, "mute : aucun mode de difficulté « %s »\n", value.c_str());
					return 2;
				}
				mission.difficulty = mute::Difficulty::Custom;
				mission.custom = library.All()[size_t(saved)];
			}
			chosen = true;
		} else if (args.Value("--load", value)) {
			launch.loadPath = value;
		} else if (args.Value("--save", value)) {
			server.savePath = value;
		} else if (args.Number<uint32_t>("--seed", mission.seed, 0, 4294967295u)) {
			chosen = true;
		} else if (args.Number<uint8_t>("--rounds", mission.rounds, 0, 20) || args.Number<uint8_t>("--campaign-level", mission.campaignLevel, 0, 255)) {
			chosen = true;
		} else if (args.Number<uint32_t>("--quota", mission.quota, 0, 1000000) || args.Number("--time-limit", mission.timeLimit, 0.f, 36000.f) ||
				   args.Number<uint16_t>("--port", server.tcpPort, 0, 65535) || args.Number<uint16_t>("--udp-port", server.udpPort, 0, 65535) ||
				   args.Number<uint16_t>("--max-players", server.maxPlayers, 1, mute::kMaxSquad) || args.Number("--voice-range", server.voiceRange, 1.f, 100.f) ||
				   args.Number("--simulate", simulate, 1, 200) || args.Number("--players", players, 1, int(mute::kMaxSquad))) {
			continue;
		}
	}
	if (simulate > 0)
		return mute::RunSimulations(mission, simulate, players, allMaps);
	server.mission = mission;
	server.loadPath = launch.loadPath;
	if (dedicated)
		return mute::RunDedicatedServer(server);
	if (!launch.loadPath.empty() && launch.start == Start::Menu)
		launch.start = Start::Solo;

	launch.mission = mission;
	launch.missionChosen = chosen;
	app::AppConfig config;
	config.title = "MUTE";
	config.width = 1280;
	config.height = 720;
	config.minWidth = 960;
	config.minHeight = 600;
	config.resizable = true;
	config.gpu = true;
	config.audio = true;
	config.vsync = true;
	config.clock.stepSeconds = double(mute::kSimDt);
	(void)config.ParseArgs(argc, argv);
	mute::MuteApp app(std::move(launch));
	return app.Run(config);
}
