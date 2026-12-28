#include "elevator.hpp"

namespace elevators {

namespace {

constexpr std::array<SideInfo, 4> kInfo{{
	{"n", "plugin.elevators.msg.face.north", 0, -1, 1, 0, 1, 0, 0, 2},
	{"s", "plugin.elevators.msg.face.south", 0, 1, -1, 0, 1, 0, 0, 0},
	{"e", "plugin.elevators.msg.face.east", 1, 0, 0, 1, 0, 1, 1, 3},
	{"w", "plugin.elevators.msg.face.west", -1, 0, 0, -1, 0, 1, 1, 1},
}};

/// États d'un bloc, en suffixe de son nom (« modern_display » : « 0 », « modern_display_m3 » : « −3 »).
constexpr std::string_view kStates[] = {"closed", "half", "open", "idle", "lit", "none", "up", "down", "dash", "unknown", "error", "ok", "fault"};

struct BlockCache {
	std::map<BlockId, Traits> traits;
	std::map<std::string, std::string, std::less<>> bases;
};

bool IsNumber(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); }

std::string FindBase(const std::string &block) {
	const size_t cut = block.rfind('_');
	if (cut == std::string::npos)
		return block;
	const std::string base = block.substr(0, cut), last = block.substr(cut + 1);
	const bool number = base.ends_with("_display") && (IsNumber(last) || (last.starts_with('m') && IsNumber(last.substr(1))));
	return (number || std::ranges::contains(kStates, last)) && content::Get("block", base) ? base : block;
}

/// Bloc dans son état par défaut.
const std::string &BaseOf(const std::string &block) {
	auto &bases = State<BlockCache>().bases;
	auto it = bases.find(block);
	if (it == bases.end())
		it = bases.emplace(block, FindBase(block)).first;
	return it->second;
}

/// Décalage d'une partie, tournée comme son bloc.
Cell Turn(const Value &o, int param) {
	const int x = o[0].AsInt(), y = o[1].AsInt(), z = o[2].AsInt();
	switch (param % 4) {
	case 1: return {-z, y, x};
	case 2: return {-x, y, -z};
	case 3: return {z, y, -x};
	default: return {x, y, z};
	}
}

} // namespace

const SideInfo &Info(Side side) { return kInfo[static_cast<size_t>(side)]; }

Side SideFrom(std::string_view id) {
	for (const Side s : kSides)
		if (Info(s).id == id)
			return s;
	return Side::South;
}

Side SideToward(double dx, double dz) {
	if (std::abs(dx) > std::abs(dz))
		return dx > 0 ? Side::East : Side::West;
	return dz > 0 ? Side::South : Side::North;
}

std::string SideName(Side side) { return i18n::Msg(Info(side).message); }

Cell FaceCell(Cell center, Side side, int r, int y, int u) {
	const SideInfo &s = Info(side);
	return {center.x + s.dx * r + s.ax * u, y, center.z + s.dz * r + s.az * u};
}

std::string Key(Cell c) { return std::format("{},{},{}", c.x, c.y, c.z); }

Cell FromKey(std::string_view key) {
	const Args p = Split(key, ',');
	auto at = [&](size_t i) { return i < p.size() ? Floor(ToNumber(p[i]).value_or(0)) : 0; };
	return {at(0), at(1), at(2)};
}

void FillBox(Cell a, Cell b, std::string_view block) {
	world::Fill({std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}, {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}, block);
}

int AirCount(Cell a, Cell b) {
	int n = 0;
	for (int y = std::min(a.y, b.y); y <= std::max(a.y, b.y); ++y)
		for (int z = std::min(a.z, b.z); z <= std::max(a.z, b.z); ++z)
			for (int x = std::min(a.x, b.x); x <= std::max(a.x, b.x); ++x)
				n += world::At(x, y, z) == kAir;
	return n;
}

std::string StyleOf(std::string_view block) {
	constexpr std::string_view kPrefix = "elevators:";
	if (block.starts_with(kPrefix)) {
		block.remove_prefix(kPrefix.size());
		for (const std::string_view s : kStyles)
			if (block.starts_with(s) && block.size() > s.size() && block[s.size()] == '_')
				return std::string(s);
	}
	return {};
}

const Traits &TraitsOf(BlockId id) {
	auto &cache = State<BlockCache>().traits;
	if (const auto it = cache.find(id); it != cache.end())
		return it->second;
	Traits t;
	t.name = world::Name(id);
	t.style = StyleOf(t.name);
	if (!t.style.empty())
		t.part = t.name.substr(t.name.find(':') + t.style.size() + 2);
	t.cabinFloor = content::BlockHasTag(t.name, "cabin_floor");
	t.cabinCeiling = content::BlockHasTag(t.name, "cabin_ceiling");
	return cache.emplace(id, std::move(t)).first->second;
}

const Traits &TraitsAt(Cell c) { return TraitsOf(world::At(c.x, c.y, c.z)); }

// ── Portes ──────────────────────────────────────────────────────────────────

std::string Door::Label() const {
	return width == 2 ? i18n::Msg("plugin.elevators.msg.door.label_double", SideName(side), u) : i18n::Msg("plugin.elevators.msg.door.label_single", SideName(side), u);
}

std::string DoorNames(const std::vector<Door> &doors) {
	std::vector<std::string> names;
	for (const Door &d : doors)
		names.push_back(d.Label());
	return Join(names, ", ");
}

std::optional<FoundDoor> DoorAt(Cell c, Side side, std::string_view part) {
	const Traits &t = TraitsAt(c);
	if (!t.Is(part) || t.Has("_top"))
		return std::nullopt;
	FoundDoor found;
	found.door.side = side;
	found.door.base = t.name;
	for (const std::string_view suffix : {"_half", "_open"})
		if (t.name.ends_with(suffix))
			found.door.base = t.name.substr(0, t.name.size() - suffix.size());
	if (!t.Has("_wide"))
		return found;
	if (t.Has("_right")) // seconde moitié : vue depuis la première
		return std::nullopt;
	// La seconde moitié est vers +x, tournée comme le bloc.
	static constexpr std::array<std::pair<int, int>, 4> kSecond{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
	const auto [dx, dz] = kSecond[static_cast<size_t>(world::Param(c) % 4)];
	const int along = dx * Info(side).ax + dz * Info(side).az;
	found.door.width = 2;
	found.door.u = along < 0 ? -1 : 0;
	if (along == 0)
		found.error = i18n::Msg("plugin.elevators.msg.door.wide_across");
	return found;
}

void PlaceDoor(Cell c, Side side, const std::string &base) {
	const SideInfo &s = Info(side);
	const Cell up{0, 1, 0}, next{s.ax, 0, s.az};
	world::Set(c, base, s.param);
	world::Set(c + up, base + "_top", s.param);
	if (base.contains("_wide")) {
		world::Set(c + next, base + "_right", s.param);
		world::Set(c + next + up, base + "_right_top", s.param);
	}
}

// ── États des blocs ─────────────────────────────────────────────────────────

void SetBlockState(Cell c, std::string_view state) {
	const std::string block = world::Get(c), &base = BaseOf(block);
	std::string next = base + "_" + std::string(state);
	Value def = content::Get("block", next);
	if (!def) { // l'état par défaut porte le nom du bloc
		next = base;
		def = content::Get("block", base);
	}
	if (!def || next == block)
		return;
	const int param = world::Param(c);
	world::Set(c, next, param);
	for (const Value &part : def["parts"].Items())
		world::Set(c + Turn(part["offset"], param), Qualify(part.Str("block"), "elevators"), param);
}

void SetStateIf(Cell c, std::string_view part, std::string_view state) {
	if (TraitsAt(c).Is(part))
		SetBlockState(c, state);
}

} // namespace elevators
