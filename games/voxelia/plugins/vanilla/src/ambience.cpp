// Ambiances sonores et musique (sounds/assets.json) : toutes les quelques secondes, un son choisi selon le lieu
// du joueur (grotte, biome, nuit, météo) ; de temps en temps, un morceau de musique.
//
// Canaux « ambience » et « music » : la suivante remplace la précédente en fondu. Les dimensions des autres
// plugins ont leurs propres ambiances : les nôtres s'y éteignent.
#include <utility>

#include "vanilla.hpp"

namespace vanilla {

namespace {

struct Clock {
	double ambience = 5, music = 30;
	bool silenced = false; ///< hors de nos dimensions, ou fonctionnalité désactivée
};
struct Clocks {
	std::map<std::string, Clock> players; ///< chacun entend les sons du lieu où il se trouve
};

const game::AmbientOptions kMusic{.channel = "music", .fadeIn = 4, .fadeOut = 3, .music = true};
const game::AmbientOptions kAmbience{.channel = "ambience", .fadeIn = 2, .fadeOut = 3};

bool Underground(Vec3 p) {
	const auto surface = world::Surface(p.X(), p.Z());
	return surface && p.y < *surface - 6;
}

std::string_view AmbienceFor(Vec3 p) {
	if (Underground(p))
		return Random() < 0.3 ? "amb_wind_cave" : "amb_cave";
	const std::string weather = world::Weather();
	if (weather == "rain")
		return "amb_rain";
	if (weather == "snow")
		return Random() < 0.3 ? "amb_ice_cracking" : "amb_snow_storm";
	if (world::Season() == "winter" && world::SnowDepth() > 2 && Random() < 0.25)
		return "amb_ice_cracking";
	const std::string biome = world::Biome(p.X(), p.Z());
	if (biome == "vanilla:swamp")
		return "amb_swamp";
	if (game::Night())
		return Random() < 0.2 ? "amb_owl" : "amb_crickets";
	return biome == "vanilla:desert" ? "amb_hot_stone" : "";
}

} // namespace

void RegisterAmbience() {
	voxel::System("ambience", [](double dt) {
		const auto players = entity::Players();
		if (players.empty())
			return;
		Clock &c = State<Clocks>().players[entity::PlayerName(players[0])];
		c.ambience -= dt;
		c.music -= dt;
		if (!features::Enabled("vanilla:ambience") || !world::Dimension().starts_with("vanilla:")) {
			if (!std::exchange(c.silenced, true)) {
				game::StopAmbient(kMusic.channel, kMusic.fadeOut);
				game::StopAmbient(kAmbience.channel, kAmbience.fadeOut);
			}
			return;
		}
		c.silenced = false;
		const Vec3 p = entity::Pos(players[0]);
		if (c.ambience <= 0) {
			c.ambience = Between(content::Config("ambience.interval"));
			if (const auto sound = AmbienceFor(p); !sound.empty())
				game::Ambient(sound, features::Num("vanilla:ambience", "volume", 1), kAmbience);
		}
		if (c.music <= 0 && features::Enabled("vanilla:music")) {
			c.music = Between(content::Config("ambience.musicInterval"));
			game::Ambient(Underground(p) ? "music_cave" : "music_day", 1, kMusic);
		}
	}, {.perPlayer = true});
}

} // namespace vanilla
