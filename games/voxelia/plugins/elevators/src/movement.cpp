// Machine à états et trajets.
//
//   idle ─appel─▶ waiting_departure ─▶ moving_up | moving_down ─▶ decelerating
//     ▲                ▲                         │ (autre dimension)      │
//     │                │                         └──▶ transfer ──▶────────┤
//   doors_closing ◀─ doors_open ◀─ doors_opening ◀─ arrived ◀─ stopping ◀─┘
//
// Les portes ne bougent qu'à l'arrêt, et rien ne part porte ouverte. Pendant un trajet, la cabine (blocs) est copiée,
// effacée et remplacée par une entité mobile qui emporte ses passagers ; à l'arrivée, elle est reposée en blocs.
#include "elevator.hpp"

namespace elevators {

namespace {

struct Active {
	std::map<std::string, Trip, std::less<>> trips;
};

bool Allowed(Phase from, Phase to) {
	using enum Phase;
	if (to == Failed)
		return from != Arrived && from != Maintenance;
	switch (from) {
	case Idle: return to == DoorsOpening || to == WaitingDeparture || to == Maintenance;
	case DoorsOpening: return to == DoorsOpen;
	case DoorsOpen: return to == DoorsClosing || to == Maintenance;
	case DoorsClosing: return to == DoorsOpening || to == WaitingDeparture || to == Idle;
	case WaitingDeparture: return to == MovingUp || to == MovingDown || to == DoorsOpening || to == Idle;
	case MovingUp:
	case MovingDown: return to == Decelerating || to == Transfer;
	case Transfer: return to == Decelerating;
	case Decelerating: return to == Stopping;
	case Stopping: return to == Arrived;
	case Arrived: return to == DoorsOpening || to == Idle;
	case Maintenance: return to == Idle;
	case Failed: return to == Idle || to == Maintenance;
	}
	return false;
}

bool Moving(Phase p) { return p == Phase::MovingUp || p == Phase::MovingDown || p == Phase::Decelerating || p == Phase::Transfer; }

// ── Portes ──────────────────────────────────────────────────────────────────

/// Le corps en `c` est-il dans l'embrasure dont la première cellule est `at` ?
bool InDoorway(Cell c, Cell at, const Door &d) {
	const SideInfo &s = Info(d.side);
	for (int k = 0; k < d.width; ++k)
		if (c.x == at.x + s.ax * k && c.z == at.z + s.az * k && c.y >= at.y && c.y <= at.y + 1)
			return true;
	return false;
}

bool DoorwayBlocked(const Elevator &e) {
	for (const Entity p : entity::Players()) {
		const Vec3 q = entity::Pos(p);
		const Cell c{q.X(), q.Y(), q.Z()};
		for (const Door &d : e.Here().doors)
			if (const Door *cabin = e.FacingDoor(d); cabin && (InDoorway(c, d.at, d) || InDoorway(c, e.CabinDoor(e.floor, *cabin), d)))
				return true;
	}
	return false;
}

/// Une porte palière détruite pendant un trajet est remise en place.
void KeepLandingDoors(const Elevator &e) {
	for (const Stop &f : e.floors)
		for (const Door &d : f.doors) {
			const SideInfo &s = Info(d.side);
			const Cell next = d.at + Cell{s.ax, 0, s.az};
			if (!world::Loaded(d.at) || (TraitsAt(d.at).Is("landing_door") && (d.width == 1 || TraitsAt(next).Is("landing_door"))))
				continue;
			PlaceDoor(d.at, d.side, d.base);
			Say(i18n::Msg("plugin.elevators.msg.landing_door_restored"));
		}
}

// ── Afficheurs ──────────────────────────────────────────────────────────────

/// État d'afficheur d'une étiquette : « 12 », « m3 » (−3), « dash » (« -- »), « error » (« EE ») ou « unknown ».
std::string DisplayState(const std::string &label) {
	constexpr double kLowest = -19, kHighest = 39; // tools/gen_display.py
	if (label == "--")
		return "dash";
	if (label == "EE")
		return "error";
	const auto n = ToNumber(label);
	if (!n || NumberToString(*n) != label || *n != std::floor(*n) || *n < kLowest || *n > kHighest)
		return "unknown";
	return *n < 0 ? "m" + NumberToString(-*n) : label;
}

/// Afficheurs et panneaux de la cabine posée, là où ils sont maintenant.
void ReadCabinItems(Elevator &e) {
	const Cell min = e.CabinMin(e.floor);
	e.cabin.displays.clear();
	e.cabin.panels.clear();
	for (int y = 1; y < e.h; ++y)
		for (int z = 0; z < e.Width(); ++z)
			for (int x = 0; x < e.Width(); ++x) {
				const Traits &t = TraitsAt(min + Cell{x, y, z});
				if (t.Is("display"))
					e.cabin.displays.push_back({{x, y, z}, t.style});
				if (t.Is("cabin_panel"))
					e.cabin.panels.push_back({x, y, z});
			}
}

void ShowCabin(const Elevator &e) {
	const std::string state = DisplayState(e.Label(e.floor));
	for (const Fixture &d : e.cabin.displays)
		SetStateIf(e.CabinMin(e.floor) + d.at, "display", state);
}

/// Afficheurs de la cabine mobile.
void ShowInTrip(const Elevator &e, const Trip &trip) {
	const std::string state = DisplayState(e.Label(trip.shown));
	for (const Fixture &d : e.cabin.displays) {
		const std::string display = std::format("elevators:{}_display", d.style.empty() ? e.style : d.style);
		world::StructureSet(trip.cab, d.at, state == "0" ? display : display + "_" + state);
	}
}

// ── File d'appels et trajets ────────────────────────────────────────────────

/// L'arrêt demandé le plus proche, d'abord dans le sens du dernier trajet.
std::optional<int> NextTarget(const Elevator &e) {
	for (const bool anyway : {false, true}) {
		std::optional<int> best;
		int bestDistance = 0;
		for (const int i : e.queue) {
			const int dy = e.At(i).y - e.Here().y;
			if (i == e.floor || (!anyway && e.lastDir != 0 && dy * e.lastDir <= 0) || (best && std::abs(dy) >= bestDistance))
				continue;
			best = i;
			bestDistance = std::abs(dy);
		}
		if (best)
			return best;
	}
	return std::nullopt;
}

/// Dernier étage dont la cabine a atteint la hauteur.
int FloorPassed(const Elevator &e, double y, int dir, int from) {
	int at = from;
	for (int i = 0; i < e.FloorCount(); ++i) {
		const int f = e.At(i).y;
		if ((dir > 0 && y >= f - 0.2 && f >= e.At(at).y) || (dir < 0 && y <= f + 0.2 && f <= e.At(at).y))
			at = i;
	}
	return at;
}

/// Cabine mobile disparue (morceau déchargé…) : reposée à destination.
void FailSafe(Elevator &e, int target) {
	structure::Paste(e.Clip(), e.CabinMin(target));
	Trips().erase(e.id);
	e.floor = target;
	e.phase = Phase::Idle;
	StopMotor(e);
	RefreshDisplays(e);
	Save();
}

void UpdateTrip(Elevator &e, Trip &trip, double dt) {
	trip.t += dt;
	const auto found = entity::FindPos(trip.cab);
	if (!found)
		return FailSafe(e, trip.target);
	const Vec3 cab = *found;
	// Vitesse prévue, corrigée de l'écart à la position prévue : pas de dérive.
	const auto [s, v] = trip.profile.At(trip.t);
	entity::SetVelocity(trip.cab, {0, trip.dir * (v + 3 * (s - std::abs(cab.y - trip.startY))), 0});
	auto middle = [&](double up) { return Cell{Floor(cab.x) + e.half, Floor(cab.y + up), Floor(cab.z) + e.half}; };
	if (const int at = FloorPassed(e, cab.y, trip.dir, trip.shown); at != trip.shown) {
		trip.shown = at;
		ShowLandings(e, at, trip.dir);
		ShowInTrip(e, trip);
		Sound("tick", middle(2));
	}
	if ((trip.creak -= dt) <= 0) {
		trip.creak = 3 + Random() * 4;
		Sound("creak", middle(e.h - 1));
	}
	if (trip.destination)
		return UpdateExternal(e, trip);
	if (e.phase != Phase::Decelerating && trip.t >= trip.profile.ta + trip.profile.tc)
		SetPhase(e, Phase::Decelerating);
	if (trip.t < trip.profile.Duration())
		return;
	LandCabin(e, trip, trip.target);
	Trips().erase(e.id);
	SetPhase(e, Phase::Stopping);
	StopMotor(e);
	Sound("stop", e.CabinMin(e.floor));
	ShowLandings(e, e.floor, 0);
	Save();
}

void StartInner(Elevator &e, int target) {
	const int from = e.Here().y, to = e.At(target).y;
	Trip trip;
	trip.profile = Profile(std::abs(to - from), e.speed.value_or(Config().speed), Config().accel);
	trip.dir = to < from ? -1 : 1;
	trip.target = target;
	trip.creak = 2 + Random() * 3;
	e.lastDir = trip.dir;
	std::erase(e.queue, target);
	StartTrip(e, std::move(trip));
}

/// Portes fermées : part vers le prochain arrêt demandé, ou une autre dimension ; faux : rien à faire.
bool Depart(Elevator &e) {
	if (e.departure.empty()) {
		const auto target = NextTarget(e);
		if (!target)
			return false;
		e.target = target;
	}
	return SetPhase(e, Phase::WaitingDeparture);
}

/// Réaction à l'entrée dans un état.
void OnPhase(Elevator &e) {
	const Cell door = e.LandingDoor(e.floor);
	if (e.phase == Phase::DoorsOpening || e.phase == Phase::DoorsClosing) {
		SetDoors(e, "half");
		Sound(e.phase == Phase::DoorsOpening ? "door_open" : "door_close", door);
	} else if (e.phase == Phase::Arrived) {
		game::Sound(e.style == "backrooms" ? "elevators:elevator_backrooms_chime" : "elevators:elevator_chime", door.Center());
		ShowLandings(e, e.floor, 0);
	}
}

} // namespace

std::map<std::string, Trip, std::less<>> &Trips() { return State<Active>().trips; }

bool SetPhase(Elevator &e, Phase next) {
	if (e.phase == next)
		return true;
	if (!Allowed(e.phase, next)) {
		game::Log(std::format("[elevators] transition refusée {} → {} ({})", PhaseId(e.phase), PhaseId(next), e.id));
		return false;
	}
	e.phase = next;
	e.phaseTime = 0;
	OnPhase(e);
	return true;
}

bool Request(Elevator &e, int i) {
	if (i < 0 || i >= e.FloorCount())
		return false;
	if (e.OutOfService()) {
		Say(i18n::Msg("plugin.elevators.msg.out_of_service"));
		return false;
	}
	if (i == e.floor && e.phase == Phase::DoorsOpen) {
		e.phaseTime = 0;
		return true;
	}
	if (i == e.floor && (e.phase == Phase::Idle || e.phase == Phase::DoorsClosing))
		return SetPhase(e, Phase::DoorsOpening);
	if (!std::ranges::contains(e.queue, i))
		e.queue.push_back(i);
	const auto trip = Trips().find(e.id);
	ShowLandings(e, trip == Trips().end() ? e.floor : trip->second.shown, trip == Trips().end() ? 0 : trip->second.dir);
	Save();
	return true;
}

void CloseNow(Elevator &e) {
	if (e.phase == Phase::DoorsOpen) {
		e.hold = false;
		e.phaseTime = 1000;
	}
}
void HoldDoors(Elevator &e) {
	if (Request(e, e.floor))
		e.hold = true;
}
double DoorTime(const Elevator &e) { return e.doorTime.value_or(Config().doorTime); }

/// Chaque porte palière de l'étage et la porte de cabine qui lui fait face bougent ensemble.
void SetDoors(const Elevator &e, std::string_view state) {
	for (const Door &d : e.Here().doors)
		if (const Door *cabin = e.FacingDoor(d)) {
			SetStateIf(d.at, "landing_door", state);
			SetStateIf(e.CabinDoor(e.floor, *cabin), "cabin_door", state);
		}
}

/// Paliers : étage où est la cabine, sens de marche, appels allumés.
void ShowLandings(const Elevator &e, int at, int dir) {
	const std::string label = DisplayState(e.Label(at));
	for (int i = 0; i < e.FloorCount(); ++i) {
		const Stop &f = e.At(i);
		for (const Cell &c : f.displays)
			SetStateIf(c, "display", label);
		for (const Cell &c : f.arrows)
			SetStateIf(c, "arrow", dir > 0 ? "up" : dir < 0 ? "down" : "none");
		for (const Cell &c : f.calls)
			SetStateIf(c, "call", std::ranges::contains(e.queue, i) ? "lit" : "idle");
	}
}

void RefreshDisplays(Elevator &e) {
	if (Trips().contains(e.id))
		return;
	ReadCabinItems(e);
	ShowLandings(e, e.floor, 0);
	ShowCabin(e);
}

// ── Trajet ──────────────────────────────────────────────────────────────────

Profile::Profile(double d, double speed, double a) : distance(d), accel(a), cruise(std::min(speed, std::sqrt(a * d))) {
	ta = cruise / a;
	tc = cruise > 0 ? std::max(0.0, d / cruise - ta) : 0;
}

Profile::Sample Profile::At(double t) const {
	if (t <= 0)
		return {};
	if (t >= Duration())
		return {distance, 0};
	if (t < ta)
		return {0.5 * accel * t * t, accel * t};
	if (t < ta + tc)
		return {cruise * (t - ta / 2), cruise};
	const double left = Duration() - t;
	return {distance - 0.5 * accel * left * left, accel * left};
}

std::vector<Entity> Riders(const Elevator &e, Vec3 c) {
	const int w = e.Width();
	std::vector<Entity> out;
	for (const Entity p : entity::Players())
		if (const Vec3 q = entity::Pos(p) - c; q.x >= 0 && q.x <= w && q.z >= 0 && q.z <= w && q.y >= -0.5 && q.y <= e.h)
			out.push_back(p);
	return out;
}

/// Remplace la cabine par une entité mobile et lance le trajet (sens, cible et profil déjà choisis).
void StartTrip(Elevator &e, Trip trip) {
	ReadCabinItems(e);
	const Cell min = e.CabinMin(e.floor), max = e.CabinMax(e.floor);
	structure::Copy(e.Clip(), {min, max});
	if (const auto saved = structure::Save(e.Clip(), e.File()); !saved.ok) // reposée à l'étage après un arrêt brutal du jeu
		game::Log(std::format("[elevators] cabine non sauvegardée : {}", saved.error));
	world::Fill(min, max, kAirName);
	trip.cab = world::SpawnStructure(e.Clip(), {double(min.x), double(min.y), double(min.z)});
	trip.startY = min.y;
	trip.shown = e.floor;
	const int dir = trip.dir;
	Trips()[e.id] = std::move(trip);
	SetPhase(e, dir > 0 ? Phase::MovingUp : Phase::MovingDown);
	ShowLandings(e, e.floor, dir);
	Sound(dir > 0 ? "start" : "start_down", min);
	StartMotor(e);
	Save();
}

void LandCabin(Elevator &e, const Trip &trip, int i) {
	const Cell min = e.CabinMin(i);
	const Vec3 cab = entity::Pos(trip.cab);
	const std::vector<Entity> riders = Riders(e, cab);
	entity::Remove(trip.cab);
	structure::Paste(e.Clip(), min);
	for (const Entity p : riders) { // même hauteur dans la cabine, pieds sur le plancher
		const Vec3 q = entity::Pos(p);
		entity::SetPos(p, {q.x, std::max(min.y + 1.92, min.y + q.y - cab.y), q.z});
		entity::SetVelocity(p, {});
	}
	e.floor = i;
	ShowCabin(e); // la cabine reposée est la copie du départ
}

void Restore(Elevator &e) {
	e.pendingRestore = false;
	if (Moving(e.phase) && structure::Load(e.File(), e.Clip()).ok) {
		e.floor = e.target.value_or(e.floor);
		structure::Paste(e.Clip(), e.CabinMin(e.floor));
	}
	if (!e.OutOfService()) {
		e.phase = Phase::Idle;
		e.queue.clear();
	}
	e.target.reset();
	SetDoors(e, "closed");
	RefreshDisplays(e);
}

void Tick(Elevator &e, double dt) {
	const auto active = Trips().find(e.id);
	const bool travelling = active != Trips().end();
	// Hors de la zone chargée, l'ascenseur attend : sa cabine ne peut être ni lue ni déplacée.
	if (!travelling && !(world::Loaded(e.CabinMin(e.floor), e.CabinMax(e.floor)) && (!e.target || world::Loaded(e.CabinMin(*e.target), e.CabinMax(*e.target)))))
		return;
	if (e.pendingRestore)
		return Restore(e);
	e.phaseTime += dt;
	if (e.cabinDirty && !travelling) {
		e.cabinDirty = false;
		RefreshDisplays(e);
		Save();
	}
	switch (e.phase) {
	case Phase::Idle:
		if (!Depart(e) && std::erase(e.queue, e.floor) > 0)
			SetPhase(e, Phase::DoorsOpening);
		break;
	case Phase::DoorsOpening:
		if (e.phaseTime >= Config().doorSpeed) {
			SetDoors(e, "open");
			SetPhase(e, Phase::DoorsOpen);
		}
		break;
	case Phase::DoorsOpen: {
		if (std::erase(e.queue, e.floor) > 0)
			ShowLandings(e, e.floor, 0);
		const double wait = e.hold ? DoorTime(e) * 3 : e.queue.empty() ? DoorTime(e) : std::min(DoorTime(e), 2.5);
		if (e.phaseTime >= wait) {
			e.hold = false;
			SetPhase(e, Phase::DoorsClosing);
		}
		break;
	}
	case Phase::DoorsClosing:
		if (DoorwayBlocked(e)) { // quelqu'un dans l'embrasure : on rouvre
			SetPhase(e, Phase::DoorsOpening);
		} else if (e.phaseTime >= Config().doorSpeed) {
			SetDoors(e, "closed");
			Sound("lock", e.LandingDoor(e.floor));
			if (!Depart(e))
				SetPhase(e, Phase::Idle);
		}
		break;
	case Phase::WaitingDeparture:
		if (e.phaseTime < 0.5)
			break;
		if (!e.departure.empty())
			StartExternal(e);
		else if (e.target && *e.target != e.floor)
			StartInner(e, *e.target);
		else
			SetPhase(e, Phase::Idle);
		break;
	case Phase::MovingUp:
	case Phase::MovingDown:
	case Phase::Transfer:
	case Phase::Decelerating:
		if (!travelling)
			return Restore(e);
		KeepLandingDoors(e);
		UpdateTrip(e, active->second, dt);
		break;
	case Phase::Stopping:
		if (e.phaseTime >= 0.35)
			SetPhase(e, Phase::Arrived);
		break;
	case Phase::Arrived:
		if (e.phaseTime >= 0.4) {
			e.target.reset();
			SetPhase(e, Phase::DoorsOpening);
		}
		break;
	case Phase::Maintenance:
	case Phase::Failed: break;
	}
}

// ── Sons ────────────────────────────────────────────────────────────────────
// Chacun suit un changement d'état réel ; le grondement du moteur est une boucle, sur un canal propre à l'ascenseur.

void Sound(std::string_view name, Cell c) {
	static constexpr std::pair<std::string_view, std::string_view> kSounds[] = {
		{"button", "vanilla:controller_button_press"},	   {"door_open", "vanilla:industrial_door_open"},		{"door_close", "vanilla:industrial_door_close"},
		{"lock", "elevators:elevator_door_lock"},	   {"start", "vanilla:hydraulic_up"},					{"start_down", "vanilla:hydraulic_down"},
		{"stop", "elevators:elevator_stop"},		   {"tick", "elevators:elevator_display_tick"},		{"creak", "elevators:elevator_cable_creak"}};
	for (const auto &[key, sound] : kSounds)
		if (key == name)
			return game::Sound(sound, c.Center());
}

std::string MotorChannel(const Elevator &e) { return "elevator:" + e.id; }
void StartMotor(const Elevator &e) {
	game::Ambient(e.style == "backrooms" ? "elevators:elevator_backrooms_motor_loop" : "elevators:elevator_motor_loop", 0.55,
				  {.channel = MotorChannel(e), .loop = true, .fadeIn = 0.8, .fadeOut = 0.8});
}
void StopMotor(const Elevator &e) { game::StopAmbient(MotorChannel(e), 0.9); }

void Say(const std::string &text) { game::Say(i18n::Msg("plugin.elevators.msg.say", text)); }

} // namespace elevators
