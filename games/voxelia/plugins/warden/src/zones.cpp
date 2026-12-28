// Zones protégées : deux coins visés, un nom, des joueurs autorisés. Dehors, rien ne change.
#include "warden_plugin.hpp"

namespace guard {

namespace {

constexpr std::string_view kData = "warden:zones";

struct Zone {
	std::string name;
	Cell min, max;
	std::vector<std::string> allowed = {};

	[[nodiscard]] bool Contains(Cell c, int margin = 0) const {
		return c.x >= min.x - margin && c.x <= max.x + margin && c.y >= min.y - margin && c.y <= max.y + margin && c.z >= min.z - margin && c.z <= max.z + margin;
	}
};
struct Corners {
	std::optional<Cell> a, b;
};
struct Zones {
	bool loaded = false;
	std::vector<Zone> all = {};
	std::map<std::string, Corners> corners = {}; ///< par modérateur
};

std::vector<Zone> &All() {
	Zones &s = State<Zones>();
	if (!std::exchange(s.loaded, true)) {
		const Value saved = world::Data(kData);
		for (const Value &z : saved.Items())
			s.all.push_back({z.Str("name"), Cell::From(z["min"]), Cell::From(z["max"]), Strings(z["allowed"])});
	}
	return s.all;
}

void Save() {
	List list;
	for (const Zone &z : All())
		list.emplace_back(Map{{"name", z.name}, {"min", z.min}, {"max", z.max}, {"allowed", ToList(z.allowed)}});
	world::SetData(kData, std::move(list));
}

/// Première zone qui interdit ce bloc à ce joueur.
const Zone *Forbids(Entity p, Cell at) {
	const auto zone = std::ranges::find_if(All(), [&](const Zone &z) { return z.Contains(at); });
	if (zone == All().end() || Trusted(p) || std::ranges::contains(zone->allowed, entity::PlayerName(p)))
		return nullptr;
	return &*zone;
}

bool Check(const Event &ev) {
	const Entity p = ev.Ent("actor");
	if (!p || entity::PlayerName(p).empty())
		return true;
	const Zone *zone = Forbids(p, ev.At());
	if (zone)
		game::Say(p, i18n::Msg("plugin.warden.msg.zone.protected", zone->name));
	return !zone;
}

std::string Create(Entity p, const std::string &name) {
	const Corners &c = State<Zones>().corners[entity::PlayerName(p)];
	if (!c.a || !c.b)
		return i18n::Msg("plugin.warden.msg.zone.corners");
	if (std::ranges::contains(All(), name, &Zone::name))
		return i18n::Msg("plugin.warden.msg.zone.exists", name);
	const auto [x0, x1] = std::minmax({c.a->x, c.b->x});
	const auto [y0, y1] = std::minmax({c.a->y, c.b->y});
	const auto [z0, z1] = std::minmax({c.a->z, c.b->z});
	All().push_back({.name = name, .min = {x0, y0, z0}, .max = {x1, y1, z1}});
	Save();
	return i18n::Msg("plugin.warden.msg.zone.created", name, x1 - x0 + 1, y1 - y0 + 1, z1 - z0 + 1);
}

std::string Command(Entity p, const Args &args) {
	const std::string action = args.empty() ? "list" : args[0], name = args.size() > 1 ? args[1] : "", who = args.size() > 2 ? args[2] : "";
	if (action == "list") {
		if (All().empty())
			return i18n::Msg("plugin.warden.msg.zone.none");
		std::string out = i18n::Msg("plugin.warden.msg.zone.list");
		for (const Zone &z : All())
			out += std::format("\n{} : {} {} {} → {} {} {}  {}", z.name, z.min.x, z.min.y, z.min.z, z.max.x, z.max.y, z.max.z, Join(z.allowed, ", "));
		return out;
	}
	if (action == "a" || action == "b") {
		const auto hit = entity::Target(p);
		const Vec3 feet = entity::Pos(p);
		const Cell c = hit ? hit->block : Cell{Floor(feet.x), Floor(feet.y - 0.9), Floor(feet.z)};
		Corners &mine = State<Zones>().corners[entity::PlayerName(p)];
		(action == "a" ? mine.a : mine.b) = c;
		return i18n::Msg("plugin.warden.msg.zone.corner", action, c.x, c.y, c.z);
	}
	if (name.empty())
		return i18n::Msg("plugin.warden.command.zone.usage");
	if (action == "create")
		return Create(p, name);
	const auto zone = std::ranges::find(All(), name, &Zone::name);
	if (zone == All().end())
		return i18n::Msg("plugin.warden.msg.zone.unknown", name);
	if (action == "delete") {
		All().erase(zone);
		Save();
		return i18n::Msg("plugin.warden.msg.zone.deleted", name);
	}
	if (who.empty() || (action != "allow" && action != "deny"))
		return i18n::Msg("plugin.warden.command.zone.usage");
	std::erase(zone->allowed, who);
	if (action == "allow")
		zone->allowed.push_back(who);
	Save();
	return i18n::Msg(action == "allow" ? "plugin.warden.msg.zone.allowed" : "plugin.warden.msg.zone.denied", who, name);
}

} // namespace

void RegisterZones() {
	voxel::On("block_place", Check);
	voxel::On("block_break", Check);
	voxel::On("block_use", Check);
	voxel::On("explosion", [](const Event &ev) { // une explosion qui mordrait sur une zone n'a pas lieu
		const Cell at{Floor(ev.Num("x")), Floor(ev.Num("y")), Floor(ev.Num("z"))};
		return std::ranges::none_of(All(), [&](const Zone &z) { return z.Contains(at, int(std::ceil(ev.Num("radius")))); });
	});
	voxel::Command("zone", i18n::Msg("plugin.warden.command.zone.usage"), i18n::Msg("plugin.warden.command.zone.description"), {.roles = "admin"}, Command);
}

} // namespace guard
