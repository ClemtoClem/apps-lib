// Vérifier qu'une gaine forme un ascenseur, poser cabines et paliers (README.md, « Construire un ascenseur »).
#include "elevator.hpp"

namespace elevators {

namespace {

using Spot = std::pair<Side, int>;

/// Place libre pour un panneau ou un afficheur : ni dans un angle, ni dans une porte.
bool FreeSpot(const std::vector<Door> &doors, Spot spot, int half) {
	return std::abs(spot.second) <= half - 1 && std::ranges::none_of(doors, [&](const Door &d) { return d.Covers(spot.first, spot.second); });
}

/// Plancher de cabine continu depuis `c` vers (dx, dz).
int FloorExtent(Cell c, int dx, int dz) {
	int k = 0;
	while (k < 5 && TraitsAt({c.x + dx * (k + 1), c.y, c.z + dz * (k + 1)}).cabinFloor)
		++k;
	return k;
}

/// Vide continu depuis `c` vers (dx, dz), 10 blocs au plus.
int AirRun(Cell c, int dx, int dz) {
	int k = 0;
	while (k < 10 && world::At(c.x + dx * (k + 1), c.y, c.z + dz * (k + 1)) == kAir)
		++k;
	return k;
}

/// Compte les cellules du carré de la cabine, à l'altitude `y`, qui ne remplissent pas `ok`.
template <typename F> int CountBad(Cell motor, int half, int y, F ok) {
	int bad = 0;
	for (int z = motor.z - half; z <= motor.z + half; ++z)
		for (int x = motor.x - half; x <= motor.x + half; ++x)
			bad += !ok(TraitsAt({x, y, z}));
	return bad;
}

/// Vérification d'une gaine, étape par étape ; une étape rend faux si la suite n'a pas de sens.
class Scanner {
public:
	explicit Scanner(Cell motor) {
		m_e.motor = motor;
		m_e.id = Key(motor);
		m_e.reach = ReachOf(m_e.id);
	}

	Scan Run() {
		if (!FindCabinFloor() || !FindCeiling())
			return std::move(m_scan);
		ReadCabinDoors();
		ReadCabinItems();
		ReadLandings();
		for (int i = 0; i < m_e.FloorCount(); ++i)
			CheckLanding(i);
		CheckTravel();
		Summarize();
		if (m_scan.problems.empty()) {
			m_e.side = m_e.cabin.doors.front().side;
			m_scan.record = std::move(m_e);
		}
		return std::move(m_scan);
	}

private:
	template <typename... A> void Problem(std::string_view key, const A &...args) { m_scan.problems.push_back(i18n::Msg(key, args...)); }
	template <typename... A> void Warn(std::string_view key, const A &...args) { m_scan.warnings.push_back(i18n::Msg(key, args...)); }
	template <typename... A> void Note(std::string_view key, const A &...args) { m_scan.info.push_back(i18n::Msg(key, args...)); }

	bool FindCabinFloor() {
		const Cell m = m_e.motor;
		if (world::Get(m) != kMotor)
			return Problem("plugin.elevators.msg.scan.no_motor"), false;
		int y = m.y - 1;
		while (y >= m.y - m_e.reach && !TraitsAt({m.x, y, m.z}).cabinFloor)
			--y;
		if (y < m.y - m_e.reach)
			return Problem("plugin.elevators.msg.scan.no_cabin_floor", m_e.reach), false;
		const Cell c{m.x, y, m.z};
		const int e = FloorExtent(c, 1, 0), w = FloorExtent(c, -1, 0), s = FloorExtent(c, 0, 1), n = FloorExtent(c, 0, -1);
		if (w != e || s != e || n != e)
			return Problem("plugin.elevators.msg.scan.floor_off_center", e, w, s, n), false;
		m_y0 = y;
		m_e.half = e;
		const Settings &cfg = Config();
		if (const int size = 2 * e + 3; e < 1 || size < cfg.shaftMin || size > cfg.shaftMax)
			return Problem("plugin.elevators.msg.scan.cabin_size", m_e.Width(), m_e.Width(), size, size, cfg.shaftMin, cfg.shaftMin, cfg.shaftMax, cfg.shaftMax), false;
		if (const std::string &style = TraitsAt(c).style; !style.empty()) // plancher d'un autre plugin : sons et afficheurs modernes
			m_e.style = style;
		if (const int bad = CountBad(m, e, y, [](const Traits &t) { return t.cabinFloor; }); bad > 0)
			Problem("plugin.elevators.msg.scan.floor_incomplete", bad);
		return true;
	}

	bool FindCeiling() {
		const Cell m = m_e.motor;
		int h = kCabinMin;
		while (h <= kCabinMax && m_y0 + h - 1 < m.y && !TraitsAt({m.x, m_y0 + h - 1, m.z}).cabinCeiling)
			++h;
		if (h > kCabinMax || m_y0 + h - 1 >= m.y)
			return Problem("plugin.elevators.msg.scan.no_ceiling", kCabinMin - 1, kCabinMax - 1), false;
		m_e.h = h;
		if (const int bad = CountBad(m, m_e.half, m_y0 + h - 1, [](const Traits &t) { return t.cabinCeiling || t.Is("display"); }); bad > 0)
			Problem("plugin.elevators.msg.scan.ceiling_incomplete", bad);
		return true;
	}

	void ReadCabinDoors() {
		const int half = m_e.half;
		for (const Side s : kSides)
			for (int u = -half; u <= half; ++u) {
				const Cell c = FaceCell(m_e.motor, s, half, m_y0 + 1, u);
				auto found = DoorAt(c, s, "cabin_door");
				if (!found)
					continue;
				Door &d = found->door;
				d.u += u;
				if (!found->error.empty())
					Problem("plugin.elevators.msg.scan.cabin_door", d.Label(), found->error);
				else if (d.u < -(half - 1) || d.u + d.width - 1 > half - 1)
					Problem("plugin.elevators.msg.scan.cabin_door_corner", d.Label());
				else if (!TraitsAt(c + Cell{0, 1, 0}).Has("_top"))
					Problem("plugin.elevators.msg.scan.cabin_door_no_top", d.Label());
				else
					m_e.cabin.doors.push_back(std::move(d));
			}
		if (m_e.cabin.doors.empty())
			Problem("plugin.elevators.msg.scan.no_cabin_door");
	}

	void ReadCabinItems() {
		const Cell min{m_e.motor.x - m_e.half, m_y0, m_e.motor.z - m_e.half};
		for (int y = 1; y < m_e.h; ++y)
			for (int z = 0; z < m_e.Width(); ++z)
				for (int x = 0; x < m_e.Width(); ++x) {
					const Traits &t = TraitsAt(min + Cell{x, y, z});
					if (t.Is("display"))
						m_e.cabin.displays.push_back({{x, y, z}, t.style});
					if (t.Is("cabin_panel"))
						m_e.cabin.panels.push_back({x, y, z});
				}
		if (m_e.cabin.panels.empty())
			Warn("plugin.elevators.msg.scan.no_panel");
		if (m_e.cabin.displays.empty())
			Note("plugin.elevators.msg.scan.no_display");
	}

	/// Portes palières dans les murs de la gaine, de bas en haut.
	void ReadLandings() {
		const int wall = m_e.Wall();
		for (int y = m_e.motor.y - m_e.reach; y <= m_e.motor.y - 2; ++y) {
			Stop f{.y = y - 1, .name = {}, .label = {}, .doors = {}, .calls = {}, .displays = {}, .arrows = {}};
			for (const Side s : kSides)
				for (int u = -(wall - 1); u <= wall - 1; ++u) {
					const Cell c = FaceCell(m_e.motor, s, wall, y, u);
					auto found = DoorAt(c, s, "landing_door");
					if (!found)
						continue;
					Door &d = found->door;
					d.u += u;
					d.at = FaceCell(m_e.motor, s, wall, y, d.u);
					if (!found->error.empty()) {
						Problem("plugin.elevators.msg.scan.landing_door", y, d.Label(), found->error);
						continue;
					}
					if (!TraitsAt(c + Cell{0, 1, 0}).Has("_top"))
						Warn("plugin.elevators.msg.scan.landing_door_no_top", y, d.Label());
					f.doors.push_back(std::move(d));
				}
			if (f.doors.empty())
				continue;
			f.label = std::to_string(m_e.FloorCount());
			if (f.y == m_y0)
				m_current = m_e.FloorCount();
			m_e.floors.push_back(std::move(f));
		}
		if (m_e.floors.empty())
			Problem("plugin.elevators.msg.scan.no_landing", wall);
		else if (!m_current)
			Problem("plugin.elevators.msg.scan.cabin_not_at_landing");
		m_e.floor = m_current.value_or(0);
	}

	void CheckLanding(int i) {
		Stop &f = m_e.floors[static_cast<size_t>(i)];
		const int wall = m_e.Wall();
		// Boutons, afficheurs et sens : dans les murs, sur trois rangs ; les angles comptent une fois.
		for (int y = f.y + 1; y <= f.y + 3; ++y)
			for (const Side s : kSides)
				for (int lim = Info(s).ax ? wall : wall - 1, u = -lim; u <= lim; ++u) {
					const Cell c = FaceCell(m_e.motor, s, wall, y, u);
					const Traits &t = TraitsAt(c);
					if (t.Is("call"))
						f.calls.push_back(c);
					if (t.Is("display"))
						f.displays.push_back(c);
					if (t.Is("arrow"))
						f.arrows.push_back(c);
				}
		if (f.calls.empty())
			Warn("plugin.elevators.msg.scan.no_call", i, f.y + 1);
		for (const Door &d : f.doors)
			if (!m_e.FacingDoor(d))
				Problem("plugin.elevators.msg.scan.door_not_aligned", i, f.y + 1, d.Label());
		if (i > 0)
			if (const int gap = f.y - m_e.At(i - 1).y; gap < Config().floorGap)
				Problem("plugin.elevators.msg.scan.floors_too_close", i - 1, i, gap, Config().floorGap);
	}

	/// Trajectoire libre, murs sans trou, du plus bas au plus haut arrêt.
	void CheckTravel() {
		if (m_e.floors.empty())
			return;
		const Cell m = m_e.motor;
		const int half = m_e.half, wall = m_e.Wall(), low = m_e.floors.front().y, top = m_e.floors.back().y + m_e.h - 1;
		if (top >= m.y)
			Problem("plugin.elevators.msg.scan.motor_too_low", top);
		for (int y = low, blocked = 0; y <= top && y < m.y && blocked < 3; ++y)
			if ((y < m_y0 || y > m_y0 + m_e.h - 1) && AirCount({m.x - half, y, m.z - half}, {m.x + half, y, m.z + half}) < m_e.Width() * m_e.Width()) {
				Problem("plugin.elevators.msg.scan.obstacle", y, m_e.Width(), m_e.Width());
				++blocked;
			}
		for (const Side s : kSides)
			if (const int holes = AirCount(FaceCell(m, s, wall, low, -wall), FaceCell(m, s, wall, top, wall)); holes > 0)
				Warn("plugin.elevators.msg.scan.wall_open", SideName(s), holes, low, top);
	}

	void Summarize() {
		const int size = 2 * m_e.half + 3, w = m_e.Width(), useful = w - 2;
		Note("plugin.elevators.msg.scan.summary", size, size, w, w, w, m_e.h, w, useful, useful, m_e.style);
		Note("plugin.elevators.msg.scan.cabin_doors", DoorNames(m_e.cabin.doors));
		Note("plugin.elevators.msg.scan.landings", m_e.FloorCount(), m_e.reach);
	}

	Elevator m_e;
	Scan m_scan;
	int m_y0 = 0; ///< plancher de la cabine
	std::optional<int> m_current;
};

} // namespace

Scan ScanShaft(Cell motor) { return Scanner(motor).Run(); }

Elevator *Register(Cell motor, bool quiet) {
	Scan scan = ScanShaft(motor);
	if (!scan.record) {
		if (!quiet)
			for (const std::string &p : scan.problems)
				Say(i18n::Msg("plugin.elevators.msg.todo", p));
		return nullptr;
	}
	Elevator &e = *scan.record;
	if (const Elevator *old = Find(e.id)) {
		e.external = old->external;
		e.doorTime = old->doorTime;
		e.speed = old->speed;
		e.owner = old->owner;
		e.back = old->back;
		for (Stop &f : e.floors)
			for (const Stop &o : old->floors)
				if (o.y == f.y) {
					f.name = o.name;
					f.label = o.label;
				}
	}
	Elevator &kept = All()[e.id] = std::move(e);
	RefreshDisplays(kept);
	Save();
	if (!quiet) {
		for (const std::string &w : scan.warnings)
			Say(i18n::Msg("plugin.elevators.msg.warning", w));
		Say(i18n::Msg("plugin.elevators.msg.in_service", kept.FloorCount(), kept.Width(), kept.Width(), kept.style, kept.Label(kept.floor)));
	}
	return &kept;
}

// ── Cabine ──────────────────────────────────────────────────────────────────

void BuildCabin(Cell min, const std::string &style, int half, int h, const std::vector<Door> &doors) {
	auto block = [&](std::string_view part) { return std::format("elevators:{}_{}", style, part); };
	const int w = 2 * half + 1;
	const Cell max = min + Cell{w - 1, h - 1, w - 1}, center{min.x + half, min.y, min.z + half};
	world::Fill(min, max, block("cabin_wall"));
	world::Fill(min + Cell{1, 1, 1}, max - Cell{1, 1, 1}, kAirName);
	world::Fill(min, {max.x, min.y, max.z}, block("cabin_floor"));
	world::Fill({min.x, max.y, min.z}, max, block("cabin_ceiling"));
	world::Set({center.x, max.y, center.z}, block("cabin_lamp"));
	for (const Door &d : doors)
		PlaceDoor(FaceCell(center, d.side, half, min.y + 1, d.u), d.side, block(d.width == 2 ? "cabin_door_wide" : "cabin_door"));
	if (doors.empty())
		return;

	// Panneau : à droite de la première porte, sinon à gauche, sinon sur une paroi sans porte.
	const Door &d = doors.front();
	std::vector<Spot> spots{{d.side, d.u + d.width}, {d.side, d.u - 1}};
	for (const Side s : kSides)
		spots.emplace_back(s, 0);
	std::optional<Spot> panel;
	if (const auto it = std::ranges::find_if(spots, [&](Spot s) { return FreeSpot(doors, s, half); }); it != spots.end()) {
		panel = *it;
		world::Set(FaceCell(center, it->first, half, min.y + 2, it->second), block("cabin_panel"));
	}

	// Afficheur : au-dessus de la porte s'il y a la place ; dans une cabine de 4, en haut d'une paroi latérale, le plus
	// près possible de la porte ; à défaut, dans le plafond.
	const std::string display = block("display");
	if (h >= 5)
		return void(world::Set(FaceCell(center, d.side, half, min.y + 3, d.u), display));
	const int near = (Info(d.side).dx + Info(d.side).dz) * (half - 1);
	spots.clear();
	for (const Side s : Info(d.side).ax ? std::array{Side::East, Side::West} : std::array{Side::North, Side::South}) {
		spots.emplace_back(s, near);
		spots.emplace_back(s, 0);
	}
	spots.emplace_back(d.side, d.u - 1);
	spots.emplace_back(d.side, d.u + d.width + 1);
	const auto it = std::ranges::find_if(spots, [&](Spot s) { return FreeSpot(doors, s, half) && s != panel; });
	world::Set(it != spots.end() ? FaceCell(center, it->first, half, min.y + 2, it->second) : FaceCell(center, d.side, half, max.y, d.u), display);
}

Shaft ShaftAround(Cell c) {
	const int xp = AirRun(c, 1, 0), xn = AirRun(c, -1, 0), zp = AirRun(c, 0, 1), zn = AirRun(c, 0, -1);
	const int wx = xp + xn + 1, wz = zp + zn + 1, size = wx + 2;
	const Settings &cfg = Config();
	Shaft shaft{{c.x + (xp - xn) / 2, c.y, c.z + (zp - zn) / 2}, (wx - 1) / 2, {}};
	if (wx != wz || wx % 2 == 0)
		shaft.error = i18n::Msg("plugin.elevators.msg.shaft.not_odd_square", wx, wz);
	else if (size < cfg.shaftMin || size > cfg.shaftMax)
		shaft.error = i18n::Msg("plugin.elevators.msg.shaft.bad_size", size, size, cfg.shaftMin, cfg.shaftMin, cfg.shaftMax, cfg.shaftMax);
	return shaft;
}

std::vector<Door> LandingDoorsAt(Cell center, int y, int half) {
	std::vector<Door> out;
	for (const Side s : kSides)
		for (int u = -half; u <= half; ++u)
			if (auto found = DoorAt(FaceCell(center, s, half + 1, y, u), s, "landing_door"); found && found->error.empty()) {
				found->door.u += u;
				out.push_back(std::move(found->door));
			}
	return out;
}

void PlaceCabinKit(Entity actor, Cell c, const std::string &item) {
	const Shaft shaft = ShaftAround(c + Cell{0, 1, 0});
	if (!shaft.error.empty())
		return Say(i18n::Msg("plugin.elevators.msg.kit.aim_bottom", shaft.error));
	const int half = shaft.half, w = 2 * half + 1, h = Config().cabinHeight;
	const Cell min{shaft.center.x - half, c.y + 1, shaft.center.z - half};
	if (AirCount(min, min + Cell{w - 1, h - 1, w - 1}) < w * w * h)
		return Say(i18n::Msg("plugin.elevators.msg.kit.no_room", w, h, w));
	// En face des portes palières déjà posées à ce niveau, sinon une porte tournée vers le joueur.
	std::vector<Door> doors = LandingDoorsAt(shaft.center, c.y + 2, half);
	if (doors.empty()) {
		const Vec3 to = entity::Pos(actor) - shaft.center.Center();
		doors.push_back({.side = SideToward(to.x, to.z), .base = {}});
	}
	BuildCabin(min, StyleOf(item), half, h, doors);
	entity::Take(actor, item, 1);
	Say(i18n::Msg("plugin.elevators.msg.kit.cabin_placed", w, w, DoorNames(doors)));
}

// ── Paliers ─────────────────────────────────────────────────────────────────

void PlaceLanding(Stop &floor, Cell c, Side side, int u, const std::string &style, int width, bool glass) {
	auto block = [&](std::string_view part) { return std::format("elevators:{}_{}", style, part); };
	const SideInfo &s = Info(side);
	const bool wide = width == 2;
	// Le long du mur : une porte simple se lit de l'extérieur, une double suit sa seconde moitié.
	auto at = [&](int along, int up) { return c + (wide ? Cell{s.ax * along, up, s.az * along} : Cell{s.ux * along, up, s.uz * along}); };
	const std::string door = block(wide ? "landing_door_wide" : glass ? "landing_door_glass" : "landing_door");
	const Cell display = at(0, 2), arrow = at(wide ? 1 : -1, 2), call = at(wide ? 2 : 1, 1);
	PlaceDoor(c, side, door);
	world::Set(display, block("display"));
	world::Set(arrow, block("arrow"));
	world::Set(call, block("call"));
	for (const Cell &f : wide ? std::vector{at(-1, 0), at(-1, 1), at(-1, 2), at(2, 0), at(2, 2)} : std::vector{at(-1, 0), at(-1, 1), at(1, 0), at(1, 2)})
		world::Set(f, block("frame"));
	floor.doors.push_back({side, u, width, door, c});
	floor.displays.push_back(display);
	floor.arrows.push_back(arrow);
	floor.calls.push_back(call);
}

void PlaceLandingKit(Entity actor, Cell c, const std::string &item) {
	const Vec3 to = entity::Pos(actor) - c.Center();
	Stop floor;
	PlaceLanding(floor, c, SideToward(to.x, to.z), 0, StyleOf(item), 1, item.ends_with("_glass"));
	entity::Take(actor, item, 1);
	Say(i18n::Msg("plugin.elevators.msg.kit.landing_placed"));
}

// ── Ascenseur d'exemple (/elevator build) ───────────────────────────────────

Elevator *BuildDemo(Entity player, const std::string &style, int floors, int size, std::string_view mode, int h) {
	const int half = (size - 3) / 2, wall = half + 1, gap = std::max(h + 1, Config().floorGap);
	const Vec3 p = entity::Pos(player);
	const int cx = p.X() + wall + 3, cz = p.Z(), y0 = p.Y() - 1, top = y0 + gap * (floors - 1) + h + 1;
	const Cell motor{cx, top, cz};
	const bool wide = mode == "wide" && half >= 2, multi = mode == "multi";
	world::Fill({cx - wall, y0 - 1, cz - wall}, {cx + wall, top, cz + wall}, "elevators:shaft_wall");
	world::Fill({cx - half, y0, cz - half}, {cx + half, top - 1, cz + half}, kAirName);
	for (const int x : {cx - 1, cx + 1}) // rails de guidage, sur la paroi nord
		world::Fill({x, y0, cz - wall}, {x, top - 1, cz - wall}, "elevators:rail");
	world::Set(motor, kMotor);

	std::vector<Door> doors{{.side = Side::West, .u = wide ? -1 : 0, .width = wide ? 2 : 1, .base = {}}};
	if (multi) // une seconde porte à l'est, desservie un étage sur deux
		doors.push_back({.side = Side::East, .base = {}});
	Stop ignored;
	for (int i = 0; i < floors; ++i) {
		const int y = y0 + gap * i;
		for (const Door &d : doors) {
			if (d.side == Side::East && i % 2 != 0)
				continue;
			FillBox(FaceCell(motor, d.side, wall + 1, y, 1 - wall), FaceCell(motor, d.side, wall + 4, y, wall - 1), "vanilla:stone");
			FillBox(FaceCell(motor, d.side, wall + 1, y + 1, 1 - wall), FaceCell(motor, d.side, wall + 4, y + h - 1, wall - 1), kAirName);
			PlaceLanding(ignored, FaceCell(motor, d.side, wall, y + 1, d.u), d.side, d.u, style, d.width, d.side == Side::West && i % 2 == 1);
		}
	}
	BuildCabin({cx - half, y0, cz - half}, style, half, h, doors);
	Elevator *e = Register(motor, false);
	if (e)
		PlaceSwitchboard(*e);
	return e;
}

} // namespace elevators
