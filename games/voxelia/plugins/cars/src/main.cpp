// Automobiles : voitures et deux-roues à conduire, seul ou avec des passagers.
//
// Les modèles, les roues et les réglages de physique sont dans `entities/*.json` ; ce fichier tient les
// places, le moteur, le klaxon, la peinture et, si on le demande, le carburant.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

constexpr std::string_view kGauge = "speed";
constexpr std::string_view kPrefix = "cars:";
constexpr double kBurn = 1.0 / 600; ///< part du réservoir brûlée par seconde à pleins gaz
constexpr double kCoal = 0.25;		///< part du réservoir remplie par un charbon

struct Car {
	bool engine = false;
	double noise = 0;  ///< secondes avant de rejouer le bruit du moteur
	double horn = 0;   ///< secondes avant de pouvoir klaxonner
	double nag = 0;	   ///< secondes avant de redire comment démarrer
	double impact = 0; ///< secondes avant le prochain bruit de choc
	double skid = 0;
	bool warped = false; ///< déjà parti dans le temps depuis la dernière accélération
};
/// Ce que ce fichier lit dans la définition d'une voiture.
struct Shape {
	std::vector<Vec3> seats;
	double half = 0; ///< demi-hauteur de sa boîte
};
struct Garage {
	std::map<uint64_t, Car> cars;
	std::map<std::string, bool> soft; ///< sols meubles, par bloc
	std::map<std::string, Shape> shapes;
};

const Shape &ShapeOf(const std::string &kind) {
	auto &known = State<Garage>().shapes;
	if (const auto it = known.find(kind); it != known.end())
		return it->second;
	Shape shape;
	const Value def = content::Get("entity", kind);
	const Value list = def["car"]["seats"];
	for (size_t i = 0; i < list.Size(); ++i)
		shape.seats.push_back(Vec3::From(list[i]));
	shape.half = def["collision"]["size"].Num("y") * 0.5;
	return known[kind] = std::move(shape);
}

bool IsCar(Entity e) {
	const std::string kind = entity::Kind(e);
	return kind.starts_with(kPrefix) && !ShapeOf(kind).seats.empty();
}

/// Rang du siège de chacun : le conducteur est celui du siège 0.
int SeatOf(Entity rider) { return int(entity::Prop(rider, "car_seat").AsNumber(-1)); }

Entity DriverOf(const std::vector<Entity> &riders) {
	for (const Entity r : riders)
		if (SeatOf(r) == 0)
			return r;
	return {};
}

bool Board(Entity p, Entity car) {
	const auto &seats = ShapeOf(entity::Kind(car)).seats;
	const auto riders = entity::Riders(car);
	for (size_t i = 0; i < seats.size(); ++i) {
		if (std::ranges::any_of(riders, [&](Entity r) { return SeatOf(r) == int(i); }))
			continue;
		if (!entity::Mount(p, car, seats[i]))
			return false;
		entity::SetProp(p, "car_seat", double(i));
		if (i == 0) {
			game::Say(p, i18n::Msg("plugin.cars.msg.start"));
			game::Say(p, i18n::Msg("plugin.cars.msg.keys"));
		} else {
			game::Say(p, i18n::Msg("plugin.cars.msg.passenger"));
		}
		return true;
	}
	game::Say(p, i18n::Msg("plugin.cars.msg.full"));
	return false;
}

bool NeedsFuel() { return voxel::Setting("fuel").Truthy() && !game::Creative(); }
double FuelOf(Entity car) { return entity::Prop(car, "fuel").AsNumber(1); }

void ToggleEngine(Entity car, Entity p) {
	Car &c = State<Garage>().cars[car.bits];
	if (!c.engine && NeedsFuel() && FuelOf(car) <= 0) {
		game::Say(p, i18n::Msg("plugin.cars.msg.empty"));
		return;
	}
	c.engine = !c.engine;
	c.noise = 0;
	const Vec3 at = entity::Pos(car);
	if (c.engine)
		world::Particles({at.X(), at.Y(), at.Z()}, "vanilla:gray_concrete", {.count = 8, .speed = 1, .size = 0.08, .life = 0.7});
	game::Title(p, i18n::Msg(c.engine ? "plugin.cars.msg.engine_on" : "plugin.cars.msg.engine_off"), {}, 1.2);
}

/// Terre, herbe, sable et neige ralentissent les pneus de route (`offroad` du véhicule).
bool SoftGround(const std::string &block) {
	auto &soft = State<Garage>().soft;
	if (const auto it = soft.find(block); it != soft.end())
		return it->second;
	const std::string material = content::Get("block", block).Str("sounds");
	bool yes = false;
	for (const std::string_view s : {"vanilla:grass", "vanilla:dirt", "vanilla:gravel", "vanilla:leaves", "vanilla:sand", "vanilla:snow"})
		yes = yes || material == s;
	return soft[block] = yes;
}

/// Vitesse de saut dans le temps atteinte : le jour devient la nuit, et inversement.
void Warp(Entity car, const std::vector<Entity> &riders) {
	const Vec3 at = entity::Pos(car);
	const double before = game::Time();
	game::SetTime(before + (before < 0.5 ? 0.5 : -0.5));
	world::Particles({at.X(), at.Y(), at.Z()}, "vanilla:diamond_block", {.count = 60, .speed = 6, .size = 0.12, .life = 1.2});
	game::Sound("cars:collision", at, 0.5);
	for (const Entity r : riders)
		game::Title(r, i18n::Msg("plugin.cars.msg.warp"), {}, 3);
}

bool Drive(Entity e, const Value &params, double dt) {
	Car &c = State<Garage>().cars[e.bits];
	const auto riders = entity::Riders(e);
	const Entity driver = DriverOf(riders);
	const Vec3 at = entity::Pos(e);
	const entity::Driving now = entity::DrivingOf(e);
	const double pace = std::abs(now.speed);
	for (double *timer : {&c.noise, &c.horn, &c.nag, &c.impact, &c.skid})
		*timer -= dt;

	player::Input input = driver ? player::GetInput(driver) : player::Input{};
	if (!driver)
		c.engine = false;
	if (now.impact > 4 && c.impact <= 0) {
		game::Sound("cars:collision", at, std::min(1.0, now.impact / 14));
		c.impact = 0.8;
	}
	if (driver && input.sprint && c.horn <= 0) {
		game::Sound(params.Str("horn"), at, 0.9);
		c.horn = 1.2;
	}
	if (!c.engine && input.forward != 0) {
		if (c.nag <= 0) {
			game::Say(driver, i18n::Msg("plugin.cars.msg.start"));
			c.nag = 4;
		}
		input.forward = 0;
	}
	if (c.engine && NeedsFuel()) {
		const double left = FuelOf(e) - dt * kBurn * (0.1 + 0.9 * std::abs(input.forward));
		entity::SetProp(e, "fuel", std::max(left, 0.0));
		if (left <= 0) {
			c.engine = false;
			game::Say(driver, i18n::Msg("plugin.cars.msg.empty"));
		}
	}
	if (c.engine && c.noise <= 0) {
		game::Sound(params.Str("engine"), at, 0.25 + 0.35 * std::min(1.0, pace / std::max(now.topSpeed, 1.0)));
		c.noise = std::max(params.Num("loop", 1), 0.2);
	}
	if (input.jump && pace > 6 && c.skid <= 0 && now.contacts > 0) {
		game::Sound("cars:drifting", at, 0.5);
		c.skid = 1.5;
	}
	if (driver)
		game::Gauge(driver, kGauge, std::round(pace * 3.6),
					{.max = std::ceil(now.topSpeed * 3.6 / 20) * 20, .unit = i18n::Msg("plugin.cars.gauge.unit"),
					 .label = i18n::Msg(!c.engine ? "plugin.cars.gauge.off" : now.speed < -0.5 ? "plugin.cars.gauge.reverse" : "plugin.cars.gauge.on")});

	if (const double warp = params.Num("warp"); warp > 0) {
		if (now.speed >= warp && !c.warped)
			Warp(e, riders);
		c.warped = now.speed >= warp || (c.warped && now.speed > warp * 0.6);
	}

	const auto ground = world::Info(at.X(), Floor(at.y - ShapeOf(entity::Kind(e)).half - 0.1), at.Z());
	const double grip = SoftGround(ground.name) ? params.Num("offroad", 0.5) : 1;
	(void)entity::Drive(e, {.throttle = input.forward, .steer = input.right, .brake = !driver, .handbrake = input.jump, .power = grip, .grip = 0.5 + 0.5 * grip});
	return true;
}

/// Repeint la carrosserie : une peinture par image de l'entité, nommée par sa couleur.
bool Paint(Entity car, const std::string &dye) {
	constexpr std::string_view kDye = "_dye";
	if (!dye.ends_with(kDye))
		return false;
	const std::string colour = dye.substr(dye.find(':') + 1, dye.size() - dye.find(':') - 1 - kDye.size());
	const Value skins = content::Get("entity", entity::Kind(car))["assets"]["skins"];
	for (size_t i = 0; i < skins.Size(); ++i) {
		const std::string id = skins[i].ToString();
		if (id.ends_with("/" + colour) && id != entity::Skin(car))
			return entity::SetSkin(car, id);
	}
	return false;
}

void PickUp(Entity car, Entity p) {
	for (const Entity rider : entity::Riders(car))
		entity::Dismount(rider);
	if (!game::Creative())
		(void)entity::Give(p, entity::Kind(car));
	game::Sound("pickup", entity::Pos(car));
	State<Garage>().cars.erase(car.bits);
	entity::Remove(car);
}

bool Touch(const Event &ev) {
	const Entity car = ev.Ent("entity"), p = ev.Ent("player");
	const std::string held = ev.Str("item");
	const bool aboard = entity::Vehicle(p) == car;
	if (ev.Str("control") == "wheel" && aboard) {
		if (SeatOf(p) == 0)
			ToggleEngine(car, p);
	} else if (ev.Str("button") == "left") {
		if (entity::Riders(car).empty())
			PickUp(car, p);
	} else if (aboard) {
		return false;
	} else if (Paint(car, held)) {
		game::Sound("splash", entity::Pos(car));
		if (!game::Creative())
			(void)entity::Take(p, held);
	} else if (held == "vanilla:coal" && voxel::Setting("fuel").Truthy() && FuelOf(car) < 1) {
		entity::SetProp(car, "fuel", std::min(1.0, FuelOf(car) + kCoal));
		if (!game::Creative())
			(void)entity::Take(p, held);
		game::Say(p, i18n::Msg("plugin.cars.msg.fuel", int(std::round(FuelOf(car) * 100))));
	} else {
		(void)Board(p, car);
	}
	return false;
}

Entity Park(const std::string &kind, Vec3 ground, double yaw) {
	const Entity car = world::Spawn(kind, ground + Vec3{0, 0.05, 0});
	if (car)
		entity::SetYaw(car, yaw);
	return car;
}

bool Place(const Event &ev) {
	const Entity p = ev.Ent("player");
	const auto hit = entity::Target(p);
	if (!hit)
		return true;
	const std::string item = ev.Str("item");
	const Vec3 f = entity::Forward(p);
	const Cell c = hit->before;
	if (!Park(item, {c.x + 0.5, double(c.y), c.z + 0.5}, std::atan2(f.x, -f.z)))
		return true;
	if (!game::Creative())
		(void)entity::Take(p, item);
	return false;
}

std::string Command(Entity sender, const Args &args) {
	std::vector<std::string> models;
	for (const std::string &id : content::Ids("entity"))
		if (id.starts_with(kPrefix) && !ShapeOf(id).seats.empty())
			models.push_back(id.substr(kPrefix.size()));
	if (args.empty() || std::ranges::find(models, args[0]) == models.end()) {
		std::string all;
		for (const std::string &m : models)
			all += (all.empty() ? "" : ", ") + m;
		return i18n::Msg("plugin.cars.msg.models", all);
	}
	const std::string kind = std::string(kPrefix) + args[0], colour = args.size() > 1 ? args[1] : "";
	const bool drive = args.back() == "drive";
	const Vec3 f = entity::Forward(sender);
	const auto place = [=](auto &&again) -> void { // le terrain peut encore se charger
		if (!entity::Exists(sender))
			return;
		const Vec3 at = entity::Pos(sender) + Vec3{f.x * 5, 0, f.z * 5};
		if (!world::Loaded(at.X(), at.Y(), at.Z())) {
			(void)voxel::After(0.5, [=] { again(again); });
			return;
		}
		const auto top = world::Surface(at.X(), at.Z());
		const Entity car = Park(kind, {at.x, top ? *top + 1.0 : at.y, at.z}, std::atan2(f.x, -f.z) - (drive ? 0 : 1.2));
		if (!car)
			return;
		(void)Paint(car, colour + "_dye");
		if (drive && Board(sender, car))
			ToggleEngine(car, sender);
	};
	place(place);
	return {};
}

void Init() {
	voxel::Behavior("cars:drive", Drive);
	voxel::Function("cars:place", Place);
	for (const std::string &id : content::Ids("entity"))
		if (id.starts_with(kPrefix) && !ShapeOf(id).seats.empty())
			voxel::Interact(id, Touch);
	voxel::On("player_dismounted", [](const Event &ev) {
		const Entity car = ev.Ent("vehicle"), p = ev.Ent("player");
		if (!IsCar(car))
			return;
		entity::SetProp(p, "car_seat", Value());
		game::ClearGauge(p, kGauge);
	});
	voxel::Command("car", i18n::Msg("plugin.cars.command.car.usage"), i18n::Msg("plugin.cars.command.car.description"), {.roles = "creative"}, Command);
}

} // namespace

VOXELIA_PLUGIN(Init)
