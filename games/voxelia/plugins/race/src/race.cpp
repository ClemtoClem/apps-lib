// Déroulement d'une course : grille, décompte, portes, tours, classement.
#include "race.hpp"

namespace race {

namespace {

constexpr std::string_view kPanel = "race";

struct Racer {
	Entity entity;
	std::string name;
	Vec3 grid;
	int lap = 0;		 ///< tours finis
	size_t next = 1;	 ///< prochaine porte
	double lapStart = 0; ///< heure de la course au début du tour
	double best = 0;	 ///< meilleur tour (0 : aucun)
};

enum class Phase { Grid, Countdown, Running };

struct Race {
	Circuit circuit;
	Phase phase = Phase::Grid;
	std::vector<Racer> racers = {};
	double clock = 0;
	int arrived = 0;
};

struct Races {
	std::map<std::string, Race> byCircuit;
	double panel = 0; ///< secondes avant le prochain affichage
};

int Laps() { return std::max(1, voxel::Setting("laps").AsInt(3)); }
std::string Board(const Circuit &c) { return "race:" + c.id; }

Race *RaceOf(Entity e) {
	for (auto &[id, race] : State<Races>().byCircuit)
		if (std::ranges::contains(race.racers, e, &Racer::entity))
			return &race;
	return nullptr;
}

Vec3 GridSlot(const Circuit &c, size_t index) {
	const Vec3 ahead = Ahead(c.yaw), right{-ahead.z, 0, ahead.x};
	return c.gates.front().at - ahead * (4.0 + 3.0 * double(index / 2)) + right * (index % 2 ? 2.2 : -2.2);
}

void PlaceOnGrid(const Race &race, const Racer &r) {
	entity::SetPos(r.entity, r.grid + Vec3{0, 0.95, 0});
	(void)voxel::Emit("race_ready", {{"player", r.entity}, {"circuit", race.circuit.id}, {"x", r.grid.x}, {"y", r.grid.y}, {"z", r.grid.z}, {"yaw", race.circuit.yaw}});
}

void Leave(Race &race, Entity e, bool finished) {
	std::erase_if(race.racers, [&](const Racer &r) { return r.entity == e; });
	game::ClearBoard(e, kPanel);
	(void)voxel::Emit("race_left", {{"player", e}, {"circuit", race.circuit.id}, {"finished", finished}});
}

void Start(const std::string &id) {
	const auto it = State<Races>().byCircuit.find(id);
	if (it == State<Races>().byCircuit.end() || it->second.phase != Phase::Grid)
		return;
	it->second.phase = Phase::Countdown;
	const auto racers = [id] {
		std::vector<Entity> out;
		if (const auto found = State<Races>().byCircuit.find(id); found != State<Races>().byCircuit.end())
			for (const Racer &r : found->second.racers)
				out.push_back(r.entity);
		return out;
	};
	toolkit::Countdown(3, racers, [id] {
		Race &race = State<Races>().byCircuit[id];
		race.phase = Phase::Running;
		race.clock = 0;
		(void)voxel::Emit("race_started", {{"circuit", id}});
	});
}

std::string JoinRace(Entity p, std::string_view id) {
	if (RaceOf(p))
		return i18n::Msg("plugin.race.msg.already");
	const auto circuit = FindCircuit(id);
	if (!circuit) {
		std::vector<std::string> names;
		for (const Circuit &c : Circuits())
			names.push_back(c.id);
		return names.empty() ? i18n::Msg("plugin.race.msg.no_circuit") : i18n::Msg("plugin.race.msg.unknown", id, voxelia::sdk::Join(names, ", "));
	}
	Race &race = State<Races>().byCircuit[circuit->id];
	if (race.racers.empty())
		race = {.circuit = *circuit};
	else if (race.phase != Phase::Grid)
		return i18n::Msg("plugin.race.msg.running");
	race.racers.push_back({.entity = p, .name = entity::PlayerName(p), .grid = GridSlot(*circuit, race.racers.size())});
	PlaceOnGrid(race, race.racers.back());
	if (race.racers.size() == 1) {
		const int wait = server::Dedicated() ? voxel::Setting("wait").AsInt(15) : 1; // seul : le départ suit aussitôt
		if (wait > 1)
			game::Title(p, circuit->title, i18n::Msg("plugin.race.msg.waiting", wait), 3);
		(void)voxel::After(wait, [id = circuit->id] { Start(id); });
	}
	return i18n::Msg("plugin.race.msg.joined", race.racers.back().name, circuit->title);
}

std::string LeaveRace(Entity p) {
	Race *race = RaceOf(p);
	if (!race)
		return i18n::Msg("plugin.race.msg.not_racing");
	Leave(*race, p, false);
	return i18n::Msg("plugin.race.msg.left");
}

std::string Records(std::string_view id) {
	const auto circuit = FindCircuit(id);
	if (!circuit)
		return i18n::Msg("plugin.race.msg.no_circuit");
	const auto top = toolkit::Top(Board(*circuit), 10);
	if (top.empty())
		return i18n::Msg("plugin.race.msg.no_record");
	std::string out = i18n::Msg("plugin.race.msg.records", circuit->title);
	for (int rank = 1; const toolkit::Record &r : top)
		out += std::format("\n{}. {} : {}", rank++, r.name, toolkit::Time(r.value));
	return out;
}

std::string List() {
	std::string out = i18n::Msg("plugin.race.msg.list");
	for (const Circuit &c : Circuits())
		out += std::format("\n{} : {}", c.id, i18n::Msg("plugin.race.msg.list.entry", c.title, c.gates.size()));
	return out;
}

std::string Command(Entity p, const Args &args) {
	const std::string action = args.empty() ? "join" : args[0], id = args.size() > 1 ? args[1] : "";
	if (action == "join")
		return JoinRace(p, id);
	if (action == "leave")
		return LeaveRace(p);
	if (action == "list")
		return List();
	if (action == "records")
		return Records(id);
	return i18n::Msg("plugin.race.command.race.usage");
}

/// Place d'un coureur : tours, puis portes, puis distance à la prochaine porte.
int PlaceOf(const Race &race, const Racer &me) {
	const auto score = [&](const Racer &r) {
		const Vec3 d = race.circuit.gates[r.next].at - entity::Pos(r.entity);
		const size_t n = race.circuit.gates.size();
		return (r.lap * double(n) + double(r.next ? r.next : n)) * 10000 - std::hypot(d.x, d.z);
	};
	return race.arrived + 1 + int(std::ranges::count_if(race.racers, [&](const Racer &r) { return r.entity != me.entity && score(r) > score(me); }));
}

void Finish(Race &race, Racer r) {
	const int place = ++race.arrived;
	const std::string time = toolkit::Time(race.clock);
	(void)toolkit::Submit(std::format("{}:{}", Board(race.circuit), Laps()), r.name, race.clock, toolkit::Order::Time);
	game::Title(r.entity, i18n::Msg("plugin.race.msg.finished"), i18n::Msg("plugin.race.msg.finished.detail", time, place), 5);
	game::Sound("achievement", entity::Pos(r.entity));
	for (const Entity e : entity::Players())
		game::Say(e, i18n::Msg("plugin.race.msg.announce", r.name, race.circuit.title, time, place));
	Leave(race, r.entity, true);
}

/// Vrai si le coureur vient de finir la course.
bool PassGate(Race &race, Racer &r) {
	const Gate &gate = race.circuit.gates[r.next];
	const Vec3 d = gate.at - entity::Pos(r.entity);
	if (std::hypot(d.x, d.z) > gate.radius || std::abs(d.y) > 6)
		return false;
	if (r.next != 0) { // porte intermédiaire
		r.next = (r.next + 1) % race.circuit.gates.size();
		game::Sound("ui_toggle_on", entity::Pos(r.entity), 0.6);
		return false;
	}
	const double lap = race.clock - r.lapStart;
	r.lapStart = race.clock;
	r.next = 1;
	++r.lap;
	r.best = r.best == 0 ? lap : std::min(r.best, lap);
	const bool record = toolkit::Submit(Board(race.circuit), r.name, lap, toolkit::Order::Time);
	if (r.lap >= Laps())
		return true;
	game::Title(r.entity, i18n::Msg("plugin.race.msg.lap", r.lap, toolkit::Time(lap)), record ? i18n::Msg("plugin.race.msg.lap_record") : std::string(), 2);
	game::Sound("xp", entity::Pos(r.entity));
	return false;
}

void ShowPanel(const Race &race, const Racer &r) {
	std::vector<game::BoardLine> lines{
		{i18n::Msg("plugin.race.board.lap"), std::format("{}/{}", std::min(r.lap + 1, Laps()), Laps())},
		{i18n::Msg("plugin.race.board.gate"), std::format("{}/{}", r.next ? r.next : race.circuit.gates.size(), race.circuit.gates.size())},
		{i18n::Msg("plugin.race.board.time"), toolkit::Time(race.clock, false)},
		{i18n::Msg("plugin.race.board.best"), r.best > 0 ? toolkit::Time(r.best) : "—"},
	};
	if (race.racers.size() + size_t(race.arrived) > 1)
		lines.push_back({i18n::Msg("plugin.race.board.place"), std::to_string(PlaceOf(race, r))});
	game::Board(r.entity, kPanel, race.circuit.title, lines);
}

void Update(double dt) {
	Races &races = State<Races>();
	races.panel -= dt;
	const bool show = races.panel <= 0;
	if (show)
		races.panel = 0.2;
	for (auto &[id, race] : races.byCircuit) {
		if (race.phase == Phase::Running)
			race.clock += dt;
		std::vector<Racer> finished;
		for (Racer &r : race.racers) {
			if (race.phase == Phase::Running) {
				if (PassGate(race, r))
					finished.push_back(r);
			} else if (!entity::Vehicle(r.entity)) { // faux départ : ramené sur sa case
				const Vec3 d = entity::Pos(r.entity) - r.grid;
				if (std::hypot(d.x, d.z) > 0.6)
					entity::SetPos(r.entity, r.grid + Vec3{0, 0.95, 0});
			}
			if (show)
				ShowPanel(race, r);
		}
		for (const Racer &r : finished)
			Finish(race, r);
	}
	std::erase_if(races.byCircuit, [](const auto &r) { return r.second.racers.empty(); });
}

} // namespace

void RegisterRaces() {
	voxel::Command("race", i18n::Msg("plugin.race.command.race.usage"), i18n::Msg("plugin.race.command.race.description"), {}, Command);
	voxel::System("race", Update);
	voxel::Service("race:locked", [](std::span<const Value> a) {
		const Race *race = a.empty() ? nullptr : RaceOf(Entity::From(a[0]));
		return Value(race && race->phase != Phase::Running);
	});
	voxel::Function("race:flag", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		game::Say(p, entity::Sneaking(p) ? LeaveRace(p) : JoinRace(p, ""));
		return false;
	});
	voxel::On("player_join", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		if (Circuits().empty())
			return;
		if (entity::CountOf(p, "race:flag") == 0)
			(void)entity::Give(p, "race:flag");
		game::Say(p, i18n::Msg("plugin.race.msg.welcome"));
	});
	const auto quit = [](Entity e) {
		if (Race *race = RaceOf(e))
			Leave(*race, e, false);
	};
	voxel::On("player_leave", [quit](const Event &ev) { quit(ev.Ent("player")); });
	voxel::On("entity_died", [quit](const Event &ev) { quit(ev.Ent("entity")); });
	voxel::On("dimension_changed", [quit](const Event &ev) { quit(ev.Ent("player")); });
	// Accélérateur à pied ; un véhicule le lit lui-même sous ses roues (étiquette « race_boost »).
	voxel::On("entity_touch_block", [](const Event &ev) {
		const Entity e = ev.Ent("e");
		if (!content::BlockHasTag(ev.Str("block"), "race_boost") || entity::Vehicle(e))
			return;
		entity::Effect(e, "speed", 3, 3);
		game::Sound("swing", entity::Pos(e));
	});
}

} // namespace race
