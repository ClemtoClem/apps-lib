// Plugin « vanilla » : les règles du jeu de base. Le moteur ne fournit que des mécanismes ; tout ce qui est règle
// est ici, et presque tout se désactive ou se règle par monde (features/gameplay.json).
#include "vanilla.hpp"

using namespace voxelia::sdk;

static void Init() {
	voxel::On("player_join", [](const Event &) { game::Say(i18n::Msg("plugin.vanilla.msg.welcome")); });

	vanilla::RegisterCommands();
	vanilla::RegisterTnt();
	vanilla::RegisterAmbience();
	vanilla::RegisterBiomes();
	vanilla::RegisterBlocks();
	vanilla::RegisterClimbing();
	vanilla::RegisterContainers();
	vanilla::RegisterCreatures();
	vanilla::RegisterSpawning();
	vanilla::RegisterDimensions();
	vanilla::RegisterInverted();
	vanilla::RegisterLiving();
	vanilla::RegisterFragmented();
	vanilla::RegisterCore();
	vanilla::RegisterVoid();
	vanilla::RegisterDoors();
	vanilla::RegisterFire();
	vanilla::RegisterFurnace();
	vanilla::RegisterInteractions();
	vanilla::RegisterIslands();
	vanilla::RegisterItems();
	vanilla::RegisterNpcs();
	vanilla::RegisterSkins();
	vanilla::RegisterPortals();
	vanilla::RegisterSurvival();
	vanilla::RegisterWorldgen();
}

VOXELIA_PLUGIN(Init)
