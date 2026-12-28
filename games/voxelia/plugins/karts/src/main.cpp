// Voitures : des karts à conduire. Le jeu tient le pilote sur son siège (`entity::Mount`) et calcule la
// physique d'après la section « vehicle » de l'entité ; ce fichier transmet les commandes et fixe les règles.
//
// Le moteur se démarre au volant : commande « wheel » de l'entité, visée puis cliquée par le pilote.
//
// Avec le plugin « course » : un kart attend chaque coureur sur la grille, reste bloqué jusqu'au départ
// (service « race:locked ») et repart avec lui à l'arrivée.
#include <map>
#include <string>

#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

constexpr std::string_view kColours[] = {"red", "blue", "yellow", "green"};
constexpr std::string_view kGauge = "speed";
constexpr double kHalfHeight = 0.5;
constexpr Vec3 kSeat{0, 0.25, 0.25}; ///< milieu du corps assis : hanches dans le baquet (HIP, tools/gen_karts.py)

struct Kart {
	double boost = 0;	///< secondes d'accélérateur restantes
	double nag = 0;		///< secondes avant de redire comment démarrer
	bool engine = false; ///< moteur en marche
	double impact = 0;	///< secondes avant le prochain bruit de choc
};
struct Garage {
	std::map<uint64_t, Kart> karts;
	std::map<std::string, double> grip; ///< adhérence par bloc
	size_t next = 0;					///< couleur du prochain kart de course
};

bool IsKart(Entity e) { return entity::Kind(e).starts_with("karts:kart_"); }

/// Adhérence d'un sol : `physics.surface.grip` du bloc, sinon d'après sa matière (1 sur une route).
double GripOf(const std::string &block) {
	auto &grip = State<Garage>().grip;
	if (const auto it = grip.find(block); it != grip.end())
		return it->second;
	const Value def = content::Get("block", block);
	const Value own = def["physics"]["surface"]["grip"];
	if (!own.IsNil())
		return grip[block] = own.AsNumber();
	const std::string material = def.Str("sounds");
	double g = 1;
	for (const std::string_view soft : {"vanilla:grass", "vanilla:dirt", "vanilla:gravel", "vanilla:leaves"})
		if (material == soft)
			g = 0.55;
	for (const std::string_view loose : {"vanilla:sand", "vanilla:snow"})
		if (material == loose)
			g = 0.4;
	return grip[block] = g;
}

/// Pilote installé : l'aide lui dit quoi faire de ses mains.
bool Board(Entity p, Entity kart) {
	if (!entity::Mount(p, kart, kSeat))
		return false;
	State<Garage>().karts[kart.bits].engine = false;
	game::Say(p, i18n::Msg("plugin.karts.msg.start"));
	game::Say(p, i18n::Msg("plugin.karts.msg.keys"));
	return true;
}

void ToggleEngine(Entity kart, Entity p) {
	Kart &k = State<Garage>().karts[kart.bits];
	const Vec3 at = entity::Pos(kart);
	k.engine = !k.engine;
	game::Sound(k.engine ? "hydraulic_up" : "hydraulic_down", at, 0.7);
	if (k.engine)
		world::Particles({at.X(), at.Y(), at.Z()}, "vanilla:gray_concrete", {.count = 10, .speed = 1, .size = 0.08, .life = 0.7});
	game::Title(p, i18n::Msg(k.engine ? "plugin.karts.msg.engine_on" : "plugin.karts.msg.engine_off"), {}, 1.2);
}

void ShowSpeed(Entity p, const Kart &k, double speed, double top, double boost) {
	game::Gauge(p, kGauge, std::round(std::abs(speed) * 3.6),
				{.max = std::ceil(top * boost * 3.6 / 10) * 10, .unit = i18n::Msg("plugin.karts.gauge.unit"),
				 .label = i18n::Msg(!k.engine ? "plugin.karts.gauge.off" : k.boost > 0 ? "plugin.karts.gauge.boost" : speed < -0.5 ? "plugin.karts.gauge.reverse" : "plugin.karts.gauge.on")});
}

bool Drive(Entity e, const Value &params, double dt) {
	Kart &k = State<Garage>().karts[e.bits];
	const auto riders = entity::Riders(e);
	const Vec3 at = entity::Pos(e);
	const entity::Driving now = entity::DrivingOf(e);
	const double boost = params.Num("boost", 1.6), pace = std::abs(now.speed);

	k.impact -= dt;
	if (now.impact > 4 && k.impact <= 0) { // un mur
		game::Sound("metal_clang", at, std::min(1.0, now.impact / 16));
		k.impact = 0.6;
		k.boost = 0;
	}

	const bool locked = !riders.empty() && voxel::CallService("race:locked", riders.front()).Truthy();
	player::Input input = riders.empty() || locked ? player::Input{} : player::GetInput(riders.front());
	if (!riders.empty())
		ShowSpeed(riders.front(), k, now.speed, now.topSpeed, boost);
	k.nag -= dt;
	if (!k.engine && input.forward != 0) {
		if (k.nag <= 0) {
			k.nag = 4;
			game::Say(riders.front(), i18n::Msg("plugin.karts.msg.start"));
		}
		input.forward = 0;
	}

	const auto ground = world::Info(at.X(), Floor(at.y - kHalfHeight - 0.1), at.Z());
	if (ground.tags.Contains("race_boost") && k.engine) {
		if (k.boost <= 0)
			game::Sound("swing", at);
		k.boost = 1.2;
	}
	k.boost -= dt;
	const bool pushed = k.boost > 0 && !locked;
	const double grip = GripOf(ground.name);
	(void)entity::Drive(e, {.throttle = pushed ? 1 : input.forward,
							.steer = input.right,
							.brake = riders.empty() || locked,
							.handbrake = input.jump,
							.power = pushed ? boost : grip, // un sol meuble ralentit
							.grip = 0.5 + 0.5 * grip});
	if (input.jump && pace > 7 && std::abs(input.right) > 0 && now.contacts > 0 && Random() < 0.4)
		world::Particles({at.X(), Floor(at.y - kHalfHeight), at.Z()}, ground.name == "vanilla:air" ? "vanilla:gray_concrete" : ground.name, {.count = 3, .speed = 1, .size = 0.07, .life = 0.5});
	return true;
}

Entity Park(std::string_view colour, Vec3 ground, double yaw) {
	const Entity kart = world::Spawn(std::format("karts:kart_{}", colour), ground + Vec3{0, kHalfHeight + 0.05, 0});
	if (kart)
		entity::SetYaw(kart, yaw);
	return kart;
}

void PickUp(Entity kart, Entity p) {
	for (const Entity rider : entity::Riders(kart))
		entity::Dismount(rider);
	if (!game::Creative())
		(void)entity::Give(p, entity::Kind(kart));
	game::Sound("pickup", entity::Pos(kart));
	State<Garage>().karts.erase(kart.bits);
	entity::Remove(kart);
}

/// Pose le kart de la case devant le joueur, tourné comme lui.
bool Place(const Event &ev) {
	const Entity p = ev.Ent("player");
	const auto hit = entity::Target(p);
	if (!hit)
		return true;
	const std::string item = ev.Str("item");
	const Vec3 f = entity::Forward(p);
	const Cell c = hit->before;
	if (!Park(item.substr(item.rfind('_') + 1), {c.x + 0.5, double(c.y), c.z + 0.5}, std::atan2(f.x, -f.z)))
		return true;
	if (!game::Creative())
		(void)entity::Take(p, item);
	game::Sound("metal_place", c.Center());
	return false;
}

/// Kart prêté à un coureur : il disparaît quand la course est finie pour lui.
void Lend(const Event &ev) {
	const Entity p = ev.Ent("player");
	Garage &garage = State<Garage>();
	const Entity kart = Park(kColours[garage.next++ % std::size(kColours)], {ev.Num("x"), ev.Num("y"), ev.Num("z")}, ev.Num("yaw"));
	if (!kart)
		return;
	entity::SetProp(kart, "race", true);
	(void)Board(p, kart);
}

void TakeBack(const Event &ev) {
	const Entity kart = entity::Vehicle(ev.Ent("player"));
	if (!kart || !entity::Prop(kart, "race"))
		return;
	(void)voxel::After(2, [kart, p = ev.Ent("player")] { // le temps de rouler après la ligne
		if (!entity::Exists(kart))
			return;
		if (entity::Vehicle(p) == kart)
			entity::Dismount(p);
		State<Garage>().karts.erase(kart.bits);
		entity::Remove(kart);
	});
}

void Init() {
	voxel::Behavior("karts:drive", Drive);
	voxel::Function("karts:place", Place);
	for (const std::string_view colour : kColours)
		voxel::Interact(std::format("karts:kart_{}", colour), [](const Event &ev) {
			const Entity kart = ev.Ent("entity"), p = ev.Ent("player");
			if (ev.Str("control") == "wheel") {
				ToggleEngine(kart, p);
			} else if (ev.Str("button") == "left") {
				if (!entity::Prop(kart, "race"))
					PickUp(kart, p);
				else if (entity::Riders(kart).empty()) // prêté puis abandonné : il disparaît
					entity::Remove(kart);
			} else if (!entity::Riders(kart).empty()) {
				game::Say(p, i18n::Msg("plugin.karts.msg.taken"));
			} else {
				(void)Board(p, kart);
			}
			return false;
		});
	voxel::On("race_ready", Lend);
	voxel::On("race_left", TakeBack);
	voxel::On("player_dismounted", [](const Event &ev) {
		const Entity kart = ev.Ent("vehicle");
		if (!IsKart(kart))
			return;
		if (entity::Prop(kart, "race") && voxel::CallService("race:locked", ev.Ent("player")).Truthy()) {
			(void)entity::Mount(ev.Ent("player"), kart, kSeat); // sur la grille, on reste au volant
			return;
		}
		State<Garage>().karts[kart.bits].engine = false;
		game::ClearGauge(ev.Ent("player"), kGauge);
	});
}

} // namespace

VOXELIA_PLUGIN(Init)
