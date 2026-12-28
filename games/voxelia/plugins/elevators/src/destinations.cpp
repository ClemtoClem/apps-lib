// Destinations extérieures : un ascenseur qui mène dans une autre dimension (README.md).
//
// Déclarées en JSON par n'importe quel plugin ({"type": "config", "values": {"elevators": {"destinations": …}}}).
// « motor » : "auto" désigne une gaine que génère la dimension : le plugin qui la génère répond au service
// « elevators:shaft »(dimension, gaine) → {x, y, z, bottom}.
//
// TRANSFERT INVISIBLE. Le trajet est un seul profil sur D = D1 + D2 : D1 dans la gaine de départ (la place libre
// au-delà de la cabine, 6 blocs au plus), D2 dans celle d'arrivée. À D1, la cabine est reposée à son étage et le
// joueur change de dimension, à la même place dans une cabine identique, qui reprend le même profil au même instant.
#include "elevator.hpp"

namespace elevators {

namespace {

constexpr int kArrivalRun = 6; ///< distance parcourue dans la gaine d'arrivée
constexpr std::string_view kBack = "__back";

struct Transfer {
	Destination to;
	std::string clip, style, channel;
	Vec3 offset; ///< place du joueur dans la cabine
	int half = 2, h = 4;
	Cabin cabin;
	Trip trip;
	Back back;
};
struct Travel {
	std::optional<Transfer> transfer;
	std::map<std::string, std::optional<Cell>> shafts; ///< « dimension|gaine » → moteur
	std::map<std::string, int, std::less<>> reach;	   ///< profondeur des gaines générées
	std::map<std::string, int> tries;
	double timer = 0;
};

/// Moteur d'une gaine générée, demandé une fois à qui la génère.
std::optional<Cell> ShaftMotor(const std::string &dimension, const std::string &shaft) {
	Travel &t = State<Travel>();
	const auto [it, added] = t.shafts.try_emplace(dimension + "|" + shaft);
	if (added)
		if (const Value m = voxel::CallService("elevators:shaft", dimension, shaft)) {
			it->second = Cell::From(m);
			if (m["bottom"])
				t.reach[Key(*it->second)] = m.Int("y") - m.Int("bottom") + 1;
		}
	return it->second;
}

/// Vide si sa gaine est introuvable.
std::optional<Destination> ReadDestination(const std::string &id, const Value &v) {
	Destination d;
	d.id = id;
	d.label = v.Str("label", id);
	d.dimension = v.Str("dimension");
	d.style = v.Str("style", "backrooms");
	d.fromShaft = v.Str("fromShaft");
	d.surface = v.Str("mode") == "surface";
	d.up = v.Str("direction") == "up";
	d.floor = v.Int("floor");
	d.from = Strings(v["from"]);
	if (const Value &m = v["motor"]; m.IsList())
		d.motor = Cell{m[0].AsInt(), m[1].AsInt(), m[2].AsInt()};
	else if (m.AsString() == "auto")
		d.motor = ShaftMotor(d.dimension, v.Str("shaft"));
	return d.motor || d.surface ? std::optional(std::move(d)) : std::nullopt;
}

/// Place libre au-delà de la cabine, dans le sens `dir`.
int FreeRun(const Elevator &e, int dir) {
	const Cell min = e.CabinMin(e.floor);
	const int w = e.Width();
	int n = 0;
	for (int y = dir > 0 ? min.y + e.h : min.y - 1; n < 6 && AirCount({min.x, y, min.z}, {min.x + w - 1, y, min.z + w - 1}) == w * w; y += dir)
		++n;
	return n;
}

/// Même taille et mêmes portes : la cabine du voyage peut servir à l'arrivée.
bool SameCabin(const Elevator &e, const Transfer &t) { return e.half == t.half && e.h == t.h && std::ranges::equal(e.cabin.doors, t.cabin.doors, [](const Door &a, const Door &b) { return a.Faces(b); }); }

/// Retour à la surface : un kiosque (gaine, paliers, moteur) bâti là où le joueur arrive. Il reste en place, pour redescendre.
Elevator *BuildKiosk(Entity player, const Transfer &t) {
	const Vec3 p = entity::Pos(player);
	const int half = t.half, wall = half + 1, y0 = world::Surface(p.X(), p.Z()).value_or(p.Y() - 1), top = y0 + t.h + kArrivalRun + 1;
	const Cell motor{p.X(), top, p.Z()};
	world::Fill({motor.x - wall, y0 - 1, motor.z - wall}, {motor.x + wall, top, motor.z + wall}, "elevators:shaft_wall");
	world::Fill({motor.x - half, y0, motor.z - half}, {motor.x + half, top - 1, motor.z + half}, kAirName);
	world::Set(motor, kMotor);
	Elevator e;
	e.id = Key(motor);
	e.motor = motor;
	e.half = half;
	e.h = t.h;
	e.reach = top - y0 + 2;
	e.style = t.style;
	e.side = t.cabin.doors.front().side;
	e.cabin = t.cabin;
	Stop floor{.y = y0, .name = i18n::Tr("plugin.elevators.msg.floor.surface"), .label = "0", .doors = {}, .calls = {}, .displays = {}, .arrows = {}};
	for (const Door &d : t.cabin.doors) { // un palier dégagé en face de chaque porte
		FillBox(FaceCell(motor, d.side, wall + 1, y0 + 1, d.u - 1), FaceCell(motor, d.side, wall + 3, y0 + 3, d.u + d.width), kAirName);
		PlaceLanding(floor, FaceCell(motor, d.side, wall, y0 + 1, d.u), d.side, d.u, t.style, d.width, false);
	}
	e.floors.push_back(std::move(floor));
	Elevator &kept = All()[e.id] = std::move(e);
	PlaceSwitchboard(kept);
	return &kept;
}

/// Gaine générée, sans cabine : on lui en pose une au palier le plus bas, puis l'ascenseur est mis en service.
Elevator *Prepare(Cell motor, std::string style) {
	if (world::Get(motor) != kMotor)
		return nullptr;
	const Shaft shaft = ShaftAround(motor - Cell{0, 1, 0});
	if (!shaft.error.empty() || shaft.center.x != motor.x || shaft.center.z != motor.z) {
		game::Log(std::format("[elevators] gaine générée {} : {}", Key(motor), shaft.error));
		return nullptr;
	}
	const int half = shaft.half;
	int y = motor.y - ReachOf(Key(motor));
	std::vector<Door> doors;
	while (y <= motor.y - 2 && (doors = LandingDoorsAt(motor, y, half)).empty())
		++y;
	if (doors.empty())
		return nullptr;
	int next = y + 1;
	while (next < motor.y - 1 && LandingDoorsAt(motor, next, half).empty())
		++next;
	if (const std::string s = StyleOf(doors.front().base); !s.empty())
		style = s;
	const int h = next - y < Config().cabinHeight ? kCabinMin : Config().cabinHeight; // sans dépasser l'étage au-dessus
	BuildCabin({motor.x - half, y - 1, motor.z - half}, style, half, h, doors);
	Elevator *e = Register(motor, true);
	if (e)
		PlaceSwitchboard(*e);
	return e;
}

/// Le joueur est dans la dimension d'arrivée : la cabine y reprend son trajet.
void Arrive(Entity player) {
	const Transfer t = *std::exchange(State<Travel>().transfer, std::nullopt);
	LoadDimension();
	Elevator *e = nullptr;
	if (t.to.surface) {
		e = BuildKiosk(player, t);
	} else {
		if (Elevator *known = Find(Key(*t.to.motor)); known && known->pendingRestore)
			Restore(*known);
		e = Register(*t.to.motor, true);
		if (!e)
			e = Prepare(*t.to.motor, t.to.style);
	}
	if (!e) {
		game::StopAmbient(t.channel, 1);
		return Say(i18n::Msg("plugin.elevators.msg.destination.no_shaft"));
	}
	// Cabine du voyage si elle convient, sinon celle d'arrivée, dont les portes donnent sur ses paliers.
	const Cell from = e->CabinMin(e->floor), to = e->CabinMax(e->floor);
	const bool same = SameCabin(*e, t);
	if (same)
		structure::Duplicate(t.clip, e->Clip());
	else
		structure::Copy(e->Clip(), {from, to});
	(void)structure::Save(e->Clip(), e->File());
	world::Fill(from, to, kAirName);

	const int i = t.to.floor >= 0 && t.to.floor < e->FloorCount() ? t.to.floor : 0;
	e->floor = i;
	e->target = i;
	Trip trip = t.trip;
	trip.destination.reset();
	trip.target = trip.shown = i;
	trip.creak = 2;
	const Cell min = e->CabinMin(i);
	trip.startY = min.y - trip.dir * trip.profile.distance;
	const double cabY = min.y - trip.dir * kArrivalRun;
	trip.cab = world::SpawnStructure(e->Clip(), {double(min.x), cabY, double(min.z)});
	Vec3 offset = t.offset;
	if (!same) { // même place par rapport au centre
		offset.x = std::clamp(offset.x - t.half + e->half, 1.3, e->Width() - 1.3);
		offset.z = std::clamp(offset.z - t.half + e->half, 1.3, e->Width() - 1.3);
	}
	entity::SetPos(player, {min.x + offset.x, cabY + offset.y, min.z + offset.z});
	entity::SetVelocity(trip.cab, {0, trip.dir * trip.profile.At(trip.t).v, 0});
	e->phase = Phase::Transfer;
	e->lastDir = trip.dir;
	e->back = t.back;
	if (t.channel != MotorChannel(*e)) {
		StartMotor(*e);
		game::StopAmbient(t.channel, 1.5);
	}
	const int dir = trip.dir;
	Trips()[e->id] = std::move(trip);
	ShowLandings(*e, i, dir);
	Save();
}

} // namespace

int ReachOf(const std::string &id) {
	const auto &reach = State<Travel>().reach;
	if (const auto it = reach.find(id); it != reach.end())
		return it->second;
	const Elevator *e = Find(id);
	return std::max(e ? e->reach : 0, Config().maxHeight);
}

std::vector<Destination> Destinations() {
	std::vector<Destination> out;
	const Value all = content::Config("elevators.destinations");
	for (const auto &[id, v] : all.Entries())
		if (auto d = ReadDestination(id, v))
			out.push_back(std::move(*d));
	return out;
}

std::vector<Destination> DestinationsOf(const Elevator &e) {
	const std::string dimension = world::Dimension();
	std::vector<Destination> out;
	for (Destination &d : Destinations()) {
		bool offered = std::ranges::contains(e.external, d.id) || std::ranges::contains(d.from, "*") || std::ranges::contains(d.from, dimension);
		if (offered && !d.fromShaft.empty()) { // seulement par cette gaine : la sortie, pas l'ascenseur ordinaire du niveau
			const auto m = ShaftMotor(dimension, d.fromShaft);
			offered = m && Key(*m) == e.id;
		}
		const bool here = d.dimension == dimension && d.motor && Key(*d.motor) == e.id;
		if (offered && !here)
			out.push_back(std::move(d));
	}
	if (e.back) {
		Destination d;
		d.id = kBack;
		d.label = e.back->label;
		d.dimension = e.back->dimension;
		d.style = e.style;
		d.motor = e.back->motor;
		d.floor = e.back->floor;
		d.up = !e.back->wentUp;
		out.push_back(std::move(d));
	}
	return out;
}

std::string DestinationName(const Destination &d) {
	return i18n::Text(d.label);
}

void RequestDestination(Elevator &e, std::string_view id) {
	if (e.OutOfService())
		return Say(i18n::Msg("plugin.elevators.msg.out_of_service"));
	if (std::ranges::none_of(DestinationsOf(e), [&](const Destination &d) { return d.id == id; }))
		return Say(i18n::Msg("plugin.elevators.msg.destination.unknown"));
	e.departure = id;
	CloseNow(e);
}

void StartExternal(Elevator &e) {
	const std::string id = std::exchange(e.departure, {});
	auto all = DestinationsOf(e);
	const auto it = std::ranges::find(all, id, &Destination::id);
	if (it == all.end())
		return void(SetPhase(e, Phase::Idle));
	Trip trip;
	trip.dir = it->up ? 1 : -1;
	trip.target = e.floor;
	trip.leaveAfter = FreeRun(e, trip.dir);
	trip.profile = Profile(trip.leaveAfter + kArrivalRun, e.speed.value_or(Config().speed), Config().accel);
	trip.destination = std::move(*it);
	StartTrip(e, std::move(trip));
}

void UpdateExternal(Elevator &e, Trip &trip) {
	if (trip.profile.At(trip.t).s < trip.leaveAfter)
		return;
	const Vec3 cab = entity::Pos(trip.cab);
	const auto riders = Riders(e, cab);
	if (riders.empty()) { // personne à bord : la cabine revient à son étage
		LandCabin(e, trip, e.floor);
		Trips().erase(e.id);
		e.phase = Phase::Idle;
		StopMotor(e);
		RefreshDisplays(e);
		return Save();
	}
	const Entity player = riders.front();
	const Destination to = *trip.destination;
	const Vec3 offset = entity::Pos(player) - cab;
	State<Travel>().transfer = Transfer{.to = to,
										.clip = e.Clip(),
										.style = e.style,
										.channel = MotorChannel(e),
										.offset = offset,
										.half = e.half,
										.h = e.h,
										.cabin = e.cabin,
										.trip = trip,
										.back = {world::Dimension(), i18n::Msg("plugin.elevators.msg.destination.back", e.FloorName(e.floor)), e.motor, e.floor, to.up}};
	const Vec3 arrival = to.motor ? Vec3{to.motor->x - e.half + offset.x, double(to.motor->y), to.motor->z - e.half + offset.z} : Vec3{};
	// La cabine de départ reste à son étage.
	entity::Remove(trip.cab);
	structure::Paste(e.Clip(), e.CabinMin(e.floor));
	Trips().erase(e.id);
	e.phase = Phase::Idle;
	SetDoors(e, "closed");
	RefreshDisplays(e);
	Save();
	ForgetDimension();
	if (to.surface)
		entity::Travel(player, to.dimension);
	else
		entity::Travel(player, to.dimension, arrival);
}

/// Gaines générées de la dimension : mises en service dès qu'elles sont chargées, même pour qui arrive à pied.
void PrepareGenerated(double dt) {
	Travel &t = State<Travel>();
	if ((t.timer -= dt) > 0 || t.transfer)
		return;
	t.timer = 1;
	const std::string dimension = world::Dimension();
	std::map<std::string, std::pair<Cell, std::string>> shafts; // identifiant → moteur, style
	for (const Destination &d : Destinations()) {
		if (d.dimension == dimension && d.motor && !d.surface)
			shafts.try_emplace(Key(*d.motor), *d.motor, d.style);
		if (!d.fromShaft.empty() && std::ranges::contains(d.from, dimension))
			if (const auto m = ShaftMotor(dimension, d.fromShaft))
				shafts.try_emplace(Key(*m), *m, d.style);
	}
	constexpr int kReach = (kShaftMax - 1) / 2;
	for (const auto &[id, shaft] : shafts) {
		const Cell m = shaft.first, r{kReach, 0, kReach}, bottom{0, ReachOf(id), 0};
		if (Find(id) || !world::Loaded(m - r - bottom, m + r))
			continue;
		if (int &tries = t.tries[dimension + "|" + id]; tries < 3) {
			++tries;
			Prepare(m, shaft.second);
		}
	}
}

void RegisterDestinations() {
	voxel::On("dimension_changed", [](const Event &ev) {
		const auto &transfer = State<Travel>().transfer;
		if (transfer && transfer->to.dimension == ev.Str("to"))
			Arrive(ev.Ent("player"));
		else
			ForgetDimension();
	});
}

} // namespace elevators
