#include "elevator.hpp"

namespace elevators {

namespace {

constexpr std::array<std::string_view, 13> kPhases{"idle", "doors_opening", "doors_open", "doors_closing", "waiting_departure", "moving_up", "moving_down",
													"transfer", "decelerating", "stopping", "arrived", "maintenance", "failed"};

struct Store {
	Records records;
	std::optional<std::string> dimension;
};

List CellList(const std::vector<Cell> &cells) { return List(cells.begin(), cells.end()); }
std::vector<Cell> Cells(const Value &list) {
	std::vector<Cell> out;
	for (const Value &c : list.Items())
		out.push_back(Cell::From(c));
	return out;
}

Map DoorMap(const Door &d) { return {{"side", Info(d.side).id}, {"u", d.u}, {"width", d.width}, {"base", d.base}}; }
Door ReadDoor(const Value &v) { return {SideFrom(v.Str("side")), v.Int("u"), v.Int("width", 1), v.Str("base"), Cell::From(v)}; }

Value CabinValue(const Cabin &cabin) {
	List doors, displays;
	for (const Door &d : cabin.doors)
		doors.emplace_back(DoorMap(d));
	for (const Fixture &f : cabin.displays)
		displays.emplace_back(Map{{"x", f.at.x}, {"y", f.at.y}, {"z", f.at.z}, {"style", f.style}});
	return Map{{"doors", std::move(doors)}, {"displays", std::move(displays)}, {"panels", CellList(cabin.panels)}};
}
Cabin ReadCabin(const Value &v) {
	Cabin cabin;
	for (const Value &d : v["doors"].Items())
		cabin.doors.push_back(ReadDoor(d));
	for (const Value &d : v["displays"].Items())
		cabin.displays.push_back({Cell::From(d), d.Str("style")});
	cabin.panels = Cells(v["panels"]);
	return cabin;
}

Value FloorValue(const Stop &f) {
	List doors;
	for (const Door &d : f.doors) {
		Map m = DoorMap(d);
		m.insert({{"x", d.at.x}, {"y", d.at.y}, {"z", d.at.z}});
		doors.emplace_back(std::move(m));
	}
	return Map{{"y", f.y}, {"name", f.name}, {"label", f.label}, {"doors", std::move(doors)}, {"calls", CellList(f.calls)}, {"displays", CellList(f.displays)}, {"arrows", CellList(f.arrows)}};
}
Stop ReadFloor(const Value &v) {
	Stop f{.y = v.Int("y"), .name = v.Str("name"), .label = v.Str("label"), .doors = {}, .calls = Cells(v["calls"]), .displays = Cells(v["displays"]), .arrows = Cells(v["arrows"])};
	for (const Value &d : v["doors"].Items())
		f.doors.push_back(ReadDoor(d));
	return f;
}

/// Ascenseur des premières versions (cabine 5 × 4 × 5, une porte au milieu d'une paroi) : géométrie complétée.
void Upgrade(Elevator &e) {
	const SideInfo &s = Info(e.side);
	const Cell right{s.ux, 0, s.uz}, door{2 + s.dx * 2, 0, 2 + s.dz * 2};
	e.half = 2;
	e.h = 4;
	e.reach = Config().maxHeight;
	e.cabin = {.doors = {{e.side, 0, 1, std::format("elevators:{}_cabin_door", e.style), {}}}, .displays = {{door + Cell{0, 3, 0}, e.style}}, .panels = {door + right + Cell{0, 2, 0}}};
	for (Stop &f : e.floors) {
		const Cell at = FaceCell(e.motor, e.side, 3, f.y + 1, 0), above = at + Cell{0, 2, 0};
		f.doors = {{e.side, 0, 1, std::format("elevators:{}_landing_door", e.style), at}};
		f.displays = {above};
		f.arrows = {above - right};
		f.calls = {at + right + Cell{0, 1, 0}};
	}
}

} // namespace

std::string_view PhaseId(Phase p) { return kPhases[static_cast<size_t>(p)]; }
Phase PhaseFrom(std::string_view id) {
	const auto it = std::ranges::find(kPhases, id);
	return it == kPhases.end() ? Phase::Idle : static_cast<Phase>(it - kPhases.begin());
}
std::string PhaseName(Phase p) { return i18n::Msg(std::format("plugin.elevators.msg.state.{}", PhaseId(p))); }

// ── Ascenseur ───────────────────────────────────────────────────────────────

const Door *Elevator::FacingDoor(const Door &landing) const {
	const auto it = std::ranges::find_if(cabin.doors, [&](const Door &d) { return d.Faces(landing); });
	return it == cabin.doors.end() ? nullptr : &*it;
}
Cell Elevator::LandingDoor(int i) const { return At(i).doors.empty() ? Cell{motor.x, At(i).y + 1, motor.z} : At(i).doors.front().at; }
Cell Elevator::Panel() const { return CabinMin(floor) + (cabin.panels.empty() ? Cell{half, 2, half} : cabin.panels.front()); }
std::string Elevator::Label(int i) const {
	if (i < 0 || i >= FloorCount())
		return "--";
	return At(i).label.empty() ? std::to_string(i) : At(i).label;
}
std::string Elevator::FloorName(int i) const { return At(i).name.empty() ? i18n::Msg("plugin.elevators.msg.floor.name", Label(i)) : At(i).name; }
std::string Elevator::File() const {
	std::string file = "elevator_cabin_";
	for (const char c : id)
		file += c == ',' ? '_' : c == '-' ? 'm' : c;
	return file;
}

Value ToValue(const Elevator &e) {
	List floors, queue(e.queue.begin(), e.queue.end());
	for (const Stop &f : e.floors)
		floors.push_back(FloorValue(f));
	Map m{{"id", e.id}, {"motor", e.motor}, {"half", e.half}, {"h", e.h}, {"reach", e.reach}, {"style", e.style}, {"side", Info(e.side).id}, {"owner", e.owner},
		  {"cabin", CabinValue(e.cabin)}, {"floors", std::move(floors)}, {"floor", e.floor}, {"last_dir", e.lastDir}, {"state", PhaseId(e.phase)},
		  {"state_time", e.phaseTime}, {"queue", std::move(queue)}, {"external", ToList(e.external)}};
	if (e.doorTime)
		m.emplace("door_time", *e.doorTime);
	if (e.speed)
		m.emplace("speed", *e.speed);
	if (e.target)
		m.emplace("target", *e.target);
	if (e.back)
		m.emplace("back", Map{{"dimension", e.back->dimension}, {"label", e.back->label}, {"motor", List{e.back->motor.x, e.back->motor.y, e.back->motor.z}}, {"floor", e.back->floor},
							  {"direction", e.back->wentUp ? "up" : "down"}});
	return m;
}

Elevator FromValue(const Value &v) {
	Elevator e;
	e.id = v.Str("id");
	e.motor = Cell::From(v["motor"]);
	e.half = v.Int("half", 2);
	e.h = v.Int("h", kCabinMin);
	e.reach = v.Int("reach", Config().maxHeight);
	e.style = v.Str("style", "modern");
	e.side = SideFrom(v.Str("side", "s"));
	e.owner = v.Str("owner");
	if (e.owner == "joueur") // propriétaire inconnu des versions précédentes
		e.owner.clear();
	e.cabin = ReadCabin(v["cabin"]);
	for (const Value &f : v["floors"].Items())
		e.floors.push_back(ReadFloor(f));
	e.floor = std::clamp(v.Int("floor"), 0, std::max(0, e.FloorCount() - 1));
	e.lastDir = v.Int("last_dir");
	e.phase = PhaseFrom(v.Str("state"));
	e.phaseTime = v.Num("state_time");
	auto valid = [&](int i) { return i >= 0 && i < e.FloorCount(); };
	for (const Value &q : v["queue"].Items())
		if (valid(q.AsInt()))
			e.queue.push_back(q.AsInt());
	e.external = Strings(v["external"]);
	if (v["door_time"])
		e.doorTime = v.Num("door_time");
	if (v["speed"])
		e.speed = v.Num("speed");
	if (v["target"] && valid(v.Int("target")))
		e.target = v.Int("target");
	if (const Value &b = v["back"])
		e.back = Back{b.Str("dimension"), b.Str("label"), {b["motor"][0].AsInt(), b["motor"][1].AsInt(), b["motor"][2].AsInt()}, b.Int("floor"), b.Str("direction") == "up"};
	if (!v["half"] || !v["cabin"])
		Upgrade(e);
	return e;
}

// ── Dimension courante ──────────────────────────────────────────────────────

Records &All() { return State<Store>().records; }

Elevator *Find(std::string_view id) {
	const auto it = All().find(id);
	return it == All().end() ? nullptr : &it->second;
}

Elevator *FindAt(Cell c) {
	for (auto &[id, e] : All()) {
		const int r = e.half + 2;
		if (std::abs(c.x - e.motor.x) <= r && std::abs(c.z - e.motor.z) <= r && c.y < e.motor.y && c.y >= e.floors.front().y - 1)
			return &e;
	}
	return nullptr;
}

void Save() {
	Map all;
	for (const auto &[id, e] : All())
		all.emplace(id, ToValue(e));
	world::SetData("elevators", std::move(all));
}

void LoadDimension() {
	Store &store = State<Store>();
	std::string dimension = world::Dimension();
	if (store.dimension == dimension)
		return;
	store.dimension = std::move(dimension);
	ReloadSettings();
	Trips().clear();
	store.records.clear();
	const Value data = world::Data("elevators");
	for (const auto &[id, v] : data.Entries())
		if (Elevator e = FromValue(v); !e.floors.empty()) {
			e.pendingRestore = true;
			store.records.emplace(id, std::move(e));
		}
}

void ForgetDimension() { State<Store>().dimension.reset(); }
bool DimensionLoaded() { return State<Store>().dimension.has_value(); }

} // namespace elevators
