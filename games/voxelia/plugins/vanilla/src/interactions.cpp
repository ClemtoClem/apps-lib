// Interactions au clic : boutons, lampes, animaux à caresser.
//
// Deux façons d'associer du code à un objet : `voxel::Function` citée par la définition du bloc
// (« interact »: {"call": "press_button"}), ou `voxel::Interact(cible, fn)`. `return false` annule l'action par
// défaut (casser, poser, frapper, basculer).
#include <utility>

#include "vanilla.hpp"

namespace vanilla {

namespace {

struct Pressed {
	Cell at;
	double left = 1;
};
struct Buttons {
	std::vector<Pressed> pressed;
};

int ToggleLampsAround(Cell at, int r) {
	const BlockId on = world::Id("vanilla:lamp"), off = world::Id("vanilla:lamp_off");
	int n = 0;
	for (int x = at.x - r; x <= at.x + r; ++x)
		for (int y = at.y - 2; y <= at.y + 2; ++y)
			for (int z = at.z - r; z <= at.z + r; ++z)
				if (const BlockId b = world::At(x, y, z); b == on || b == off) {
					world::Set(x, y, z, b == on ? off : on);
					++n;
				}
	return n;
}

} // namespace

void RegisterInteractions() {
	// Bouton : s'enfonce une seconde et bascule les lampes à moins de 6 blocs.
	voxel::Function("press_button", [](const Event &ev) {
		const Cell at = ev.At();
		world::Set(at, "vanilla:button_pressed", world::Param(at));
		State<Buttons>().pressed.push_back({at});
		game::Sound("ui_click", at.Center());
		game::Say(i18n::Msg("plugin.vanilla.msg.button.lamps", ToggleLampsAround(at, 6)));
	});
	voxel::System("buttons", [](double dt) {
		for (Pressed b : std::exchange(State<Buttons>().pressed, {})) {
			b.left -= dt;
			if (b.left > 0)
				State<Buttons>().pressed.push_back(b);
			else if (world::Get(b.at) == "vanilla:button_pressed")
				world::Set(b.at, "vanilla:button", world::Param(b.at));
		}
	});

	// Animaux : clic droit pour les caresser (ils sautent de joie) ; le clic gauche garde le coup.
	for (const char *kind : {"vanilla:pig", "vanilla:cow", "vanilla:sheep", "vanilla:chicken", "vanilla:cat", "vanilla:dog", "vanilla:fox", "vanilla:llama", "vanilla:rabbit_mob"})
		voxel::Interact(kind, [](const Event &ev) {
			if (ev.Str("button") != "right")
				return true;
			entity::Impulse(ev.Ent("entity"), {0, 6, 0});
			game::Say(i18n::Msg("plugin.vanilla.msg.pet", NameMessage("entity", ev.Str("kind"))));
			return false;
		});

	// Clic gauche sur une lampe : l'éteint ; accroupi, la casse.
	voxel::Interact("vanilla:lamp", [](const Event &ev) {
		if (ev.Str("button") != "left" || ev.Flag("sneaking"))
			return true;
		world::Set(ev.At(), "vanilla:lamp_off");
		game::Sound("ui_click", ev.At().Center());
		return false;
	});
}

} // namespace vanilla
