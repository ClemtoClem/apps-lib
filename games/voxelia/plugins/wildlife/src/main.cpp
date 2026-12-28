// Faune sauvage : comportements et commande /wildlife.
//   « wildlife:skittish »  l'animal farouche fuit le joueur qui approche debout ; accroupi, on peut s'approcher.
//   « wildlife:lure »      l'animal suit le joueur qui tient l'objet demandé.
#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

constexpr std::string_view kSpecies[] = {"deer", "boar", "owl"};
constexpr std::string_view kSpawnable[] = {"deer", "boar", "owl", "ranger"};

/// Paramètre du comportement, sinon réglage du plugin.
double ParamOr(const Value &params, std::string_view key, std::string_view setting, double def) { return params[key] ? params.Num(key) : voxel::Setting(setting).AsNumber(def); }

/// Marche dans la direction horizontale `d`, tête en avant.
void Head(Entity e, Vec3 d, double speed) {
	const double n = std::max(0.01, std::hypot(d.x, d.z));
	entity::Move(e, d.x / n, d.z / n, speed);
	entity::LookToward(e, d.x, d.z);
}

bool Skittish(Entity e, const Value &params, double) {
	const double range = ParamOr(params, "range", "flee_distance", 7), sneakRange = params.Num("sneakRange", 2.2);
	const Vec3 p = entity::Pos(e);
	for (const Entity player : entity::Players()) {
		const Vec3 away = p - entity::Pos(player);
		if (std::hypot(away.x, away.z) >= (entity::Sneaking(player) ? sneakRange : range))
			continue;
		Head(e, away, ParamOr(params, "speed", "flee_speed", 4));
		entity::SetProp(e, "wildlife_scared", true);
		return true;
	}
	entity::SetProp(e, "wildlife_scared", {});
	return false;
}

bool Lure(Entity e, const Value &params, double) {
	if (!params["item"] || entity::Prop(e, "wildlife_scared").Truthy())
		return false;
	const double range = ParamOr(params, "range", "lure_range", 9);
	const Vec3 p = entity::Pos(e);
	for (const Entity player : entity::Players()) {
		const Vec3 to = entity::Pos(player) - p;
		const double distance = std::hypot(to.x, to.z);
		if (distance > range || distance < 1.6 || entity::Held(player) != params.Str("item"))
			continue;
		Head(e, to, params.Num("speed", 1.8));
		return true;
	}
	return false;
}

std::string IdOf(std::string_view kind) { return "wildlife:" + std::string(kind); }

/// Nom d'une espèce, traduit par celui qui le lit.
std::string NameOf(std::string_view kind) {
	const std::string key = std::format("entity.wildlife.{}.name", kind);
	return i18n::Has(key) ? i18n::Msg(key) : content::Get("entity", IdOf(kind)).Str("displayName", kind);
}

std::string WeatherName() { return i18n::Msg("game.weather." + world::Weather()); }

std::string Info(Entity sender) {
	std::string out = i18n::Msg("plugin.wildlife.msg.info.title");
	for (const std::string_view kind : kSpecies)
		out += "\n  " + i18n::Msg("plugin.wildlife.msg.info.species", NameOf(kind), kind, world::Near(entity::Pos(sender), 128, IdOf(kind)).size());
	return out + "\n  " + i18n::Msg("plugin.wildlife.msg.info.weather", WeatherName());
}

/// Fait apparaître `count` individus devant le joueur, en ligne.
void SpawnGroup(Entity sender, std::string_view kind, int count) {
	const Vec3 at = entity::Pos(sender), look = entity::Forward(sender);
	const double n = std::hypot(look.x, look.z), fx = n < 0.01 ? 1 : look.x / n, fz = n < 0.01 ? 0 : look.z / n;
	const bool flies = content::Get("entity", IdOf(kind))["physics"].Flag("flies");
	for (int i = 0; i < count; ++i) {
		const double side = (i - (count - 1) / 2.0) * 2.2, ahead = 5 + (i % 2) * 2;
		const int x = Floor(at.x + fx * ahead - fz * side), z = Floor(at.z + fz * ahead + fx * side);
		const auto top = world::Surface(x, z);
		world::Spawn(IdOf(kind), {x + 0.5, (top ? *top + 1.0 : at.y + 1) + (flies ? 3 : 0), z + 0.5});
	}
}

std::string Command(Entity sender, const Args &args) {
	const std::string what = args.empty() ? "info" : args[0];
	if (what == "info" || what == "list" || what == "liste")
		return Info(sender);
	if (what == "spawn" || what == "peupler") {
		const std::string kind = args.size() > 1 ? args[1] : "deer";
		if (!std::ranges::contains(kSpawnable, kind)) {
			const std::vector<std::string> names(std::begin(kSpawnable), std::end(kSpawnable));
			return i18n::Msg("plugin.wildlife.msg.unknown_species", Join(names, ", "));
		}
		const int count = args.size() > 2 ? static_cast<int>(std::clamp(ToNumber(args[2]).value_or(1), 1.0, 8.0)) : 1;
		SpawnGroup(sender, kind, count);
		return i18n::Msg("plugin.wildlife.msg.spawned", count, NameOf(kind));
	}
	if (what == "meteo" || what == "weather")
		return i18n::Msg("plugin.wildlife.msg.weather", WeatherName(), Floor(world::WeatherIntensity() * 100));
	return i18n::Msg("plugin.wildlife.msg.usage");
}

void Init() {
	voxel::Behavior("wildlife:skittish", Skittish);
	voxel::Behavior("wildlife:lure", Lure);
	voxel::Command("wildlife", i18n::Msg("plugin.wildlife.command.wildlife.usage"), i18n::Msg("plugin.wildlife.command.wildlife.description"), {.roles = "creative"}, Command);
}

} // namespace

VOXELIA_PLUGIN(Init)
