// Ce qui vient des joueurs et du monde : pose et orientation, clics, dalles, blocs changés autour d'un circuit.
#include "circuits.hpp"

namespace circuits {

namespace {

struct Aim {
	std::map<Cell, int> broken; ///< orientation d'un bloc sur le point d'être cassé
};

/// Orientation dont le « haut » est `up`.
int OrientOf(Cell up) {
	for (size_t i = 0; i < kFaces.size(); ++i)
		if (kFaces[i] == up)
			return int(i) * 4;
	return 0;
}

/// Un piston regarde le joueur qui le pose ; ce qui s'attache prend la face visée, ou le premier support venu.
void Orient(Cell c, const Part &p, Entity who) {
	const BlockId id = At(c);
	if (p.role == Role::Piston) {
		const Vec3 f = entity::Forward(who);
		Cell face{0, f.y > 0 ? -1 : 1, 0};
		if (std::abs(f.y) < 0.7)
			face = std::abs(f.x) > std::abs(f.z) ? Cell{f.x > 0 ? -1 : 1, 0, 0} : Cell{0, 0, f.z > 0 ? -1 : 1};
		(void)world::Set(c.x, c.y, c.z, id, OrientOf(face));
		return;
	}
	if (!p.attached || p.floor)
		return;
	std::vector<Cell> faces;
	if (const auto hit = entity::Target(who); hit && std::ranges::contains(kFaces, c - hit->block))
		faces.push_back(c - hit->block);
	faces.insert(faces.end(), kFaces.begin(), kFaces.end());
	for (const Cell up : faces)
		if (Solid(c - up)) {
			(void)world::Set(c.x, c.y, c.z, id, OrientOf(up));
			return;
		}
}

void Placed(const Event &ev) {
	const Cell c = ev.At();
	const Part p = PartAt(c);
	if (p.role != Role::None)
		Orient(c, p, ev.Ent("actor"));
	Touch(c);
}

/// Clic droit : levier, bouton, retard d'un répéteur.
bool Use(const Event &ev) {
	const Cell c = ev.At();
	const Part p = PartAt(c);
	if (p.next != kAir) {
		(void)world::Set(c.x, c.y, c.z, p.next, world::Param(c));
		game::Sound("circuits:click_on", c.Center(), 0.4);
		game::Say(ev.Ent("player"), i18n::Msg("plugin.circuits.msg.delay", PartAt(c).delay));
		Touch(c);
		return false;
	}
	if (p.trigger != Trigger::Use || (p.on && p.seconds > 0))
		return false;
	Switch(c, !p.on);
	game::Sound(p.seconds > 0 ? "circuits:click_on" : "circuits:lever", c.Center(), 0.6);
	if (p.seconds > 0)
		Watch(c);
	return false;
}

/// Redstone en main, clic sur le dessus d'un bloc plein : un fil.
bool Lay(const Event &ev) {
	if (ev.Str("item") != "vanilla:redstone")
		return true;
	const Entity who = ev.Ent("player");
	const auto hit = entity::Target(who);
	if (!hit || PartOf(world::Find(hit->name).value_or(kAir)).trigger == Trigger::Use)
		return true;
	const Cell c = hit->before;
	if (At(c) != kAir || !Solid(c - Cell{0, 1, 0}))
		return true;
	if (!voxel::Emit("block_place", {{"x", c.x}, {"y", c.y}, {"z", c.z}, {"block", "circuits:wire"}, {"player", who}, {"actor", who}}))
		return false; // lieu protégé
	if (!game::Creative() && entity::Take(who, "vanilla:redstone") < 1)
		return true;
	(void)world::Set(c, "circuits:wire");
	game::Sound("vanilla:sand_place", c.Center(), 0.5);
	Touch(c);
	return false;
}

void Press(Cell c) {
	const Part &p = PartAt(c);
	if (p.trigger != Trigger::Step || p.on || !features::Enabled("circuits:sensors"))
		return;
	Switch(c, true);
	game::Sound("circuits:click_on", c.Center(), 0.4);
	Watch(c);
}

} // namespace

void PlayNote(Cell c) {
	const std::string below = world::Get(c - Cell{0, 1, 0});
	const Value instruments = content::Config("circuits.instruments");
	std::string sound = "circuits:note_" + std::to_string(world::Param(c) % 12);
	for (const auto &[key, value] : instruments.Entries())
		if (key == below || (std::string_view(key).starts_with('#') && content::BlockHasTag(below, std::string_view(key).substr(1))))
			sound = value.ToString();
	game::Sound(sound, c.Center());
	world::Particles(c + Cell{0, 1, 0}, "vanilla:note_block", {.count = 5, .speed = 1, .size = 0.07, .life = 0.6});
}

void RegisterInputs() {
	voxel::On("block_placed", Placed);
	voxel::On("block_toggled", [](const Event &ev) { Touch(ev.At()); });
	voxel::On("block_break", [](const Event &ev) { State<Aim>().broken[ev.At()] = world::Param(ev.At()); });
	voxel::On("block_broken", [](const Event &ev) {
		const Cell c = ev.At();
		auto &broken = State<Aim>().broken;
		if (const auto it = broken.find(c); it != broken.end())
			PistonBroken(c, ev.Str("block"), it->second);
		broken.clear();
		Touch(c);
	});
	voxel::On("explosion", [](const Event &ev) {
		const Cell c{Floor(ev.Num("x")), Floor(ev.Num("y")), Floor(ev.Num("z"))};
		(void)voxel::After(0.1, [c, r = std::min(8, int(ev.Num("radius", 4)) + 2)] {
			for (int x = -r; x <= r; ++x)
				for (int y = -r; y <= r; ++y)
					for (int z = -r; z <= r; ++z)
						if (const Cell n = c + Cell{x, y, z}; PartAt(n).role != Role::None)
							Touch(n);
		});
	});
	voxel::On("item_use", Lay);
	voxel::Function("circuits:use", Use);
	voxel::Interact("vanilla:note_block", [](const Event &ev) { // une note de plus à chaque clic
		if (ev.Str("button") != "right")
			return true;
		const Cell c = ev.At();
		(void)world::Set(c.x, c.y, c.z, At(c), (world::Param(c) + 1) % 12);
		PlayNote(c);
		return false;
	});
	voxel::On("entity_touch_block", [](const Event &ev) { Press(ev.At()); });
	// Le contact n'est signalé que pour le joueur : créatures et objets lâchés sont relevés autour de lui.
	voxel::System("circuits_plates", [wait = 0.0](double dt) mutable {
		if ((wait += dt) < 0.15)
			return;
		wait = 0;
		for (const Entity player : entity::Players())
			for (const Entity e : world::Near(entity::Pos(player), 40)) {
				const auto at = entity::FindPos(e);
				const auto body = entity::GetBody(e);
				if (!at || !body)
					continue;
				const Cell c{Floor(at->x), Floor(at->y - body->half.y + 0.1), Floor(at->z)};
				if (const Part &p = PartAt(c); p.trigger == Trigger::Step && !p.on && Presses(e, c, p))
					Press(c);
			}
	});
}

} // namespace circuits
