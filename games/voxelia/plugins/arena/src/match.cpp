// Déroulement : attente, décompte, combat chronométré, classement.
#include "arena.hpp"

namespace arena {

namespace {

constexpr std::string_view kPanel = "arena", kWins = "arena:wins";

std::string KeptKey(std::string_view name) { return "arena:kept:" + std::string(name); }
int Needed() { return std::max(1, voxel::Setting("players").AsInt(2)); }

void ToLobby(Fighter &f) {
	entity::SetInventory(f.entity);
	entity::SetHealth(f.entity, entity::MaxHealth(f.entity));
	entity::SetVelocity(f.entity, {});
	entity::SetPos(f.entity, LobbySpot());
}

void ToFight(Fighter &f) {
	Equip(f);
	f.safeUntil = game::Tick() + 60;
	entity::SetHealth(f.entity, entity::MaxHealth(f.entity));
	entity::SetVelocity(f.entity, {});
	entity::SetPos(f.entity, FightSpot());
}

void Everyone(std::string_view text) {
	for (const Entity e : entity::Players())
		game::Say(e, text);
}

/// Rend à un joueur ce qu'il portait et l'endroit où il était en arrivant.
void GiveBack(Entity p) {
	const std::string key = KeptKey(entity::PlayerName(p));
	const Value kept = world::Data(key);
	if (!kept)
		return;
	entity::SetInventory(p, kept["items"]);
	entity::SetVelocity(p, {});
	entity::SetPos(p, Vec3::From(kept["at"]));
	entity::SetHealth(p, kept.Num("health", 20));
	world::SetData(key, {});
}

void Arrive(Entity p) {
	const std::string name = entity::PlayerName(p);
	GiveBack(p); // le serveur s'est arrêté net : l'équipement de l'arène ne doit pas remplacer le sien
	const Vec3 at = entity::Pos(p);
	world::SetData(KeptKey(name), Map{{"items", entity::Inventory(p)}, {"at", Map{{"x", at.x}, {"y", at.y}, {"z", at.z}}}, {"health", entity::Health(p)}});
	Match &m = State<Match>();
	m.fighters.push_back({.entity = p, .name = name});
	Fighter &f = m.fighters.back();
	player::SetSpawn(LobbySpot());
	ToLobby(f);
	game::Title(p, i18n::Msg("plugin.arena.msg.welcome"), i18n::Msg("plugin.arena.msg.welcome.detail"), 5);
	(void)voxel::After(2, [p] {
		if (Find(p))
			OpenKits(p);
	});
	if (m.phase == Phase::Fighting)
		game::Say(p, i18n::Msg("plugin.arena.msg.next_match"));
}

void Finish() {
	Match &m = State<Match>();
	m.phase = Phase::Waiting;
	const auto winner = std::ranges::max_element(m.fighters, {}, &Fighter::kills);
	if (winner != m.fighters.end() && winner->kills > 0) {
		(void)toolkit::Submit(kWins, winner->name, toolkit::Best(kWins, winner->name).value_or(0) + 1, toolkit::Order::Points);
		Everyone(i18n::Msg("plugin.arena.msg.winner", winner->name, winner->kills));
	} else {
		Everyone(i18n::Msg("plugin.arena.msg.draw"));
	}
	for (Fighter &f : m.fighters) {
		game::Title(f.entity, i18n::Msg("plugin.arena.msg.over"), winner->kills > 0 ? i18n::Msg("plugin.arena.msg.winner", winner->name, winner->kills) : i18n::Msg("plugin.arena.msg.draw"), 5);
		game::Sound("achievement", entity::Pos(f.entity));
		f.kills = f.deaths = 0;
		ToLobby(f);
	}
}

void Begin() {
	Match &m = State<Match>();
	if (m.phase != Phase::Waiting || !m.built || m.fighters.empty())
		return;
	m.phase = Phase::Countdown;
	toolkit::Countdown(5, [] {
		std::vector<Entity> out;
		if (State<Match>().phase == Phase::Countdown) // annulé par /arena stop
			for (const Fighter &f : State<Match>().fighters)
				out.push_back(f.entity);
		return out;
	}, [] {
		Match &now = State<Match>();
		now.phase = Phase::Fighting;
		now.left = std::max(30, voxel::Setting("duration").AsInt(300));
		for (Fighter &f : now.fighters)
			ToFight(f);
	});
}

void ShowPanels() {
	Match &m = State<Match>();
	std::vector<const Fighter *> order;
	for (const Fighter &f : m.fighters)
		order.push_back(&f);
	std::ranges::stable_sort(order, std::greater{}, &Fighter::kills);
	std::vector<game::BoardLine> lines;
	if (m.phase == Phase::Fighting)
		lines.push_back({i18n::Msg("plugin.arena.board.left"), toolkit::Time(m.left, false)});
	else
		lines.push_back({i18n::Msg("plugin.arena.board.players"), std::format("{}/{}", m.fighters.size(), Needed())});
	for (const Fighter *f : order | std::views::take(8))
		lines.push_back({f->name, std::format("{} / {}", f->kills, f->deaths)});
	for (const Fighter &f : m.fighters)
		game::Board(f.entity, kPanel, i18n::Msg("plugin.arena.name"), lines);
}

void Update(double dt) {
	Match &m = State<Match>();
	Build();
	if (!m.built) { // le sol n'existe pas encore : on attend en l'air
		for (const Fighter &f : m.fighters) {
			entity::SetVelocity(f.entity, {});
			entity::SetPos(f.entity, player::Spawn());
		}
		return;
	}
	if (m.phase == Phase::Waiting && int(m.fighters.size()) >= Needed())
		Begin();
	if (m.phase == Phase::Countdown && m.fighters.empty())
		m.phase = Phase::Waiting;
	if (m.phase != Phase::Fighting)
		return;
	m.left -= dt;
	const int goal = voxel::Setting("goal").AsInt(15);
	if (m.left <= 0 || m.fighters.empty() || (goal > 0 && std::ranges::any_of(m.fighters, [&](const Fighter &f) { return f.kills >= goal; })))
		Finish();
}

void Died(const Event &ev) {
	Fighter *victim = Find(ev.Ent("entity"));
	if (!victim || State<Match>().phase != Phase::Fighting)
		return;
	++victim->deaths;
	Fighter *killer = Find(ev.Ent("killer"));
	if (!killer || killer == victim)
		return Everyone(i18n::Msg("plugin.arena.msg.died", victim->name));
	++killer->kills;
	entity::Heal(killer->entity, 6);
	game::Sound("xp", entity::Pos(killer->entity));
	Everyone(i18n::Msg("plugin.arena.msg.killed", killer->name, victim->name));
}

std::string Command(Entity, const Args &args) {
	const std::string action = args.empty() ? "" : args[0];
	Match &m = State<Match>();
	if (action == "start") {
		if (m.phase != Phase::Waiting)
			return i18n::Msg("plugin.arena.msg.running");
		Begin();
		return i18n::Msg("plugin.arena.msg.starting");
	}
	if (action == "stop") {
		if (m.phase == Phase::Fighting)
			Finish();
		m.phase = Phase::Waiting;
		return i18n::Msg("plugin.arena.msg.stopped");
	}
	return i18n::Msg("plugin.arena.command.arena.usage");
}

} // namespace

Fighter *Find(Entity e) {
	auto &all = State<Match>().fighters;
	const auto it = std::ranges::find(all, e, &Fighter::entity);
	return e && it != all.end() ? &*it : nullptr;
}

void RegisterMatch() {
	voxel::System("arena", Update);
	(void)voxel::Every(0.5, ShowPanels);
	voxel::On("player_join", [](const Event &ev) { Arrive(ev.Ent("player")); });
	voxel::On("player_leave", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		GiveBack(p); // avant l'enregistrement du joueur
		std::erase_if(State<Match>().fighters, [&](const Fighter &f) { return f.entity == p; });
	});
	voxel::On("entity_died", Died);
	voxel::On("player_respawn", [](const Event &ev) {
		if (Fighter *f = Find(ev.Ent("player")))
			State<Match>().phase == Phase::Fighting ? ToFight(*f) : ToLobby(*f);
	});
	// Hors combat, et juste après une réapparition, rien ne blesse.
	voxel::On("entity_damage", [](const Event &ev) {
		const Fighter *f = Find(ev.Ent("entity"));
		return !f || (State<Match>().phase == Phase::Fighting && f->safeUntil < game::Tick());
	});
	const auto keep = [](const Event &ev) { return !Inside(ev.At()) || entity::Role(ev.Ent("actor")) == "admin"; };
	voxel::On("block_place", keep);
	voxel::On("block_break", keep);
	voxel::On("explosion", [](const Event &ev) { return !Inside({Floor(ev.Num("x")), Floor(ev.Num("y")), Floor(ev.Num("z"))}); });
	voxel::Command("arena", i18n::Msg("plugin.arena.command.arena.usage"), i18n::Msg("plugin.arena.command.arena.description"), {.roles = "admin"}, Command);
}

} // namespace arena
