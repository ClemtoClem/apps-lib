// Déroulement : arène, décompte, combat, pluie de bombes, vainqueur, puis arène suivante.
#include "bomber.hpp"

namespace bomber {

namespace {

constexpr std::string_view kPanel = "bomber", kWins = "bomber:wins", kMusic = "bomber";
constexpr std::array<std::string_view, 7> kSuits{"red", "blue", "green", "yellow", "violet", "orange", "cyan"};

struct Wins {
	std::map<std::string, int> session; ///< adversaires compris
};

int Rivals() { return std::clamp(Now().choice.rivals.value_or(voxel::Setting("rivals").AsInt(3)), 0, 11); }

void Everyone(std::string_view text) {
	for (const Entity e : entity::Players())
		game::Say(e, text);
}
void Titles(std::string_view text, std::string_view detail, double seconds) {
	for (const Entity e : entity::Players())
		game::Title(e, text, detail, seconds);
}

int Standing(bool playersOnly = false) {
	return int(std::ranges::count_if(Now().fighters, [&](const Fighter &f) { return f.alive && !(playersOnly && f.rival); }));
}

// ── Bonus ───────────────────────────────────────────────────────────────────

void ToGallery(Entity p) {
	entity::SetInventory(p);
	entity::SetVelocity(p, {});
	entity::SetPos(p, Gallery());
}

void Enter(Fighter &f, Spot at) {
	f.Reset();
	f.alive = true;
	f.turned = false;
	if (f.rival) {
		f.entity = world::Spawn("bomber:rival", at.Middle(kStand + 0.9));
		(void)entity::SetSkin(f.entity, "bomber:entities/rival_" + std::string(kSuits[std::hash<std::string>{}(f.name) % kSuits.size()]));
	} else {
		entity::SetVelocity(f.entity, {});
		entity::SetPos(f.entity, at.Middle(kStand + 0.95));
	}
}

void Revive() {
	bool any = false;
	for (Fighter &f : Now().fighters)
		if (!f.alive) {
			Enter(f, f.start);
			game::Sound("bomber:revive", f.start.Middle());
			world::Particles(f.start.Up(), "vanilla:sea_lantern", {.count = 30, .speed = 3, .life = 1});
			any = true;
		}
	if (any)
		Titles(i18n::Msg("plugin.bomber.msg.revived"), {}, 2);
}

void Collect(Fighter &f, Spot s) {
	const auto prize = PrizeAt(s);
	if (!prize)
		return;
	SetTile(s, "vanilla:air");
	const size_t i = size_t(*prize);
	if (Bad(*prize))
		f.bad[i] = kBadTime;
	else if (*prize == Power::Multi)
		f.has[i] = std::min(9, f.has[i] + 3);
	else if (*prize != Power::Revive)
		f.has[i] = std::min(9, f.has[i] + 1);
	game::Sound(Bad(*prize) ? "bomber:bad" : "bomber:good", s.Middle(), f.rival ? 0.25 : 0.6);
	if (!f.rival)
		game::Title(f.entity, content::Text("block", PowerBlock(*prize)), content::Text("block", PowerBlock(*prize), "description"), 1.6);
	if (*prize == Power::Revive)
		Revive();
}

/// Barre d'objets : ce que l'on a, puis ce dont on souffre.
void ShowPowers(Fighter &f) {
	List items;
	std::string key;
	const auto put = [&](std::string item, int count) {
		key += std::format("{}:{} ", item, count);
		items.emplace_back(List{int(items.size()), std::move(item), count});
	};
	if (const int n = f.Has(Power::Bomb); n > 0)
		put("bomber:bomb", n);
	else
		put(PowerBlock(Power::NoBomb), 1); // la première case reste celle des bombes
	for (size_t p = size_t(Power::Fire); p < kPowers; ++p)
		if (const int n = Bad(Power(p)) ? int(std::ceil(f.bad[p])) : f.has[p]; n > 0)
			put(PowerBlock(Power(p)), n);
	if (key == f.shown)
		return;
	f.shown = std::move(key);
	entity::SetInventory(f.entity, std::move(items));
}

// ── Éliminations ────────────────────────────────────────────────────────────

void Eliminate(Fighter &f, std::string_view reason, std::string_view sound) {
	f.alive = false;
	const Vec3 at = entity::Pos(f.entity);
	game::Sound(sound, at);
	Everyone(reason);
	if (f.rival) {
		world::Particles(SpotOf(at).Up(), "bomber:blast", {.count = 20, .speed = 2.5});
		entity::Remove(f.entity);
		f.entity = {};
		return;
	}
	f.turned = false;
	game::Title(f.entity, i18n::Msg("plugin.bomber.msg.eliminated"), reason, 3);
	ToGallery(f.entity);
}

void CheckFlames(Fighter &f, Spot s) {
	const auto &flames = Now().flames;
	const auto it = flames.find(s);
	if (it == flames.end() || f.safe > 0 || it->second.left < 0.1)
		return;
	if (f.Has(Power::Life) > 0) {
		--f.has[size_t(Power::Life)];
		f.safe = 1.5;
		if (!f.rival)
			game::Title(f.entity, i18n::Msg("plugin.bomber.msg.saved"), {}, 1.5);
		return;
	}
	const Fighter *killer = Find(it->second.owner);
	Eliminate(f, !killer ? i18n::Msg("plugin.bomber.msg.out", f.name) : killer == &f ? i18n::Msg("plugin.bomber.msg.self", f.name) : i18n::Msg("plugin.bomber.msg.killed", killer->name, f.name), "bomber:death");
}

/// Direction (indice de `kWays`) la plus proche de celle que vise le combattant.
int WayOf(Vec3 aim) { return std::abs(aim.x) > std::abs(aim.z) ? (aim.x > 0 ? 1 : 3) : (aim.z > 0 ? 2 : 0); }

void UpdateFighter(Fighter &f, double dt) {
	const auto at = entity::FindPos(f.entity);
	if (!at)
		return;
	f.safe -= dt;
	for (double &b : f.bad)
		b = std::max(0.0, b - dt);
	if (at->y < kFloor - 5)
		return Eliminate(f, i18n::Msg("plugin.bomber.msg.fell", f.name), "bomber:fall");
	if (Feet(f.entity) < kStand - 0.4)
		return; // il tombe
	const Spot s = SpotOf(*at);
	CheckFlames(f, s);
	if (!f.alive)
		return;
	Collect(f, s);
	if (f.Suffers(Power::Party) && Random() < dt * 1.3)
		DropFrom(f);
	if (f.Has(Power::Kick) > 0 && f.pushing > 0) {
		const int way = WayOf(f.aim);
		const Spot next = s + kWays[size_t(way)];
		const Vec3 d = next.Middle() - *at;
		if (Bomb *b = BombAt(next); b && b->barrier && std::abs(d.x) + std::abs(d.z) < 1.25)
			Kick(*b, way);
	}
	if (!f.rival)
		ShowPowers(f);
}

// ── Joueurs ─────────────────────────────────────────────────────────────────

/// Commandes d'un joueur : direction, pose, lancer.
void UpdatePlayer(Fighter &f) {
	const player::Input in = player::GetInput(f.entity);
	const Vec3 ahead = entity::Forward(f.entity);
	const double n = std::max(1e-6, std::hypot(ahead.x, ahead.z)), fx = ahead.x / n, fz = ahead.z / n;
	const Vec3 want{fx * in.forward - fz * in.right, 0, fz * in.forward + fx * in.right};
	f.pushing = std::hypot(want.x, want.z);
	f.aim = f.pushing > 0.1 ? want : Vec3{fx, 0, fz};
	if (in.sneak && !f.sneaked)
		DropFrom(f);
	if (in.jump && !f.jumped && f.Has(Power::Throw) > 0)
		if (Bomb *b = BombAt(SpotOf(entity::Pos(f.entity))))
			Throw(*b, WayOf({fx, 0, fz}));
	f.sneaked = in.sneak;
	f.jumped = in.jump;
}

/// Vitesse, saut et vertige : ces appels visent le joueur courant.
void Move(double dt) {
	if (!Active())
		return;
	const std::vector<Entity> me = entity::Players(); // un joueur à la fois (« perPlayer »)
	if (me.empty())
		return;
	Match &m = Now();
	player::SetHunger(20);
	constexpr double kDegrees = 180 / 3.14159265358979;
	const auto it = std::ranges::find(m.fighters, me[0], &Fighter::entity);
	if (it == m.fighters.end() || !it->alive) {
		if (it != m.fighters.end() && !std::exchange(it->turned, true)) // éliminé : la suite se regarde d'en haut
			(void)Invoke<"player.look">(0, -75);
		return player::SetModifiers({.jump = 0});
	}
	if (!std::exchange(it->turned, true)) { // on arrive face à l'arène
		const Vec3 to = Vec3{0.5, 0, 0.5} - it->start.Middle();
		(void)Invoke<"player.look">(std::atan2(to.x, -to.z) * kDegrees, -14);
	}
	if (m.phase == Phase::Countdown)
		return player::SetModifiers({.speed = 0, .jump = 0});
	player::SetModifiers({.speed = it->Suffers(Power::Slow) ? 0.4 : it->Suffers(Power::Superfast) ? 2.4 : 0.8 + 0.12 * it->Has(Power::Speed), .jump = 0});
	if (it->Suffers(Power::Dizzy)) {
		const Value look = Invoke<"entity.look">();
		(void)Invoke<"player.look">((look.Num("yaw") + std::sin(m.clock * 1.6) * 1.5 * dt) * kDegrees, look.Num("pitch") * kDegrees);
	}
}

// ── Étapes ──────────────────────────────────────────────────────────────────

void Dismiss() {
	Match &m = Now();
	ClearBombs();
	for (const Fighter &f : m.fighters)
		if (f.rival && f.entity)
			entity::Remove(f.entity);
	m.fighters.clear();
}

void Prepare() {
	Match &m = Now();
	Dismiss();
	const std::vector<Entity> players = entity::Players();
	Build(int(players.size()), int(players.size()) + Rivals());
	game::SetTime(0.5);
	std::vector<Spot> starts = m.arena.starts;
	std::vector<std::string> names = Strings(content::Config("bomber.names"));
	const auto take = [](auto &list) {
		const size_t i = size_t(RandomInt(int(list.size())));
		auto out = std::move(list[i]);
		list.erase(list.begin() + std::ptrdiff_t(i));
		return out;
	};
	const auto add = [&](Fighter f) {
		f.start = take(starts);
		m.fighters.push_back(std::move(f));
		Enter(m.fighters.back(), m.fighters.back().start);
	};
	for (const Entity p : players) {
		game::CloseUi(p);
		if (starts.empty())
			ToGallery(p);
		else
			add({.entity = p, .name = entity::PlayerName(p)});
	}
	for (int i = 0; i < Rivals() && !starts.empty() && !names.empty(); ++i)
		add({.name = take(names), .rival = true});
	++m.round;
	m.phase = Phase::Countdown;
	m.clock = 0;
	m.sudden = false;
	for (const Entity p : players)
		game::Say(p, m.arena.title + " — " + i18n::Msg("plugin.bomber.msg.by", m.arena.author));
	toolkit::Countdown(3, [round = m.round] {
		const Match &now = Now();
		return now.phase == Phase::Countdown && now.round == round ? entity::Players() : std::vector<Entity>{};
	}, [] { Now().phase = Phase::Running; });
}

void Finish() {
	Match &m = Now();
	m.phase = Phase::Over;
	m.wait = 5;
	const auto winner = std::ranges::find_if(m.fighters, &Fighter::alive);
	if (winner == m.fighters.end())
		return Titles(i18n::Msg("plugin.bomber.msg.draw"), {}, 4);
	++State<Wins>().session[winner->name];
	if (!winner->rival)
		(void)toolkit::Submit(kWins, winner->name, toolkit::Best(kWins, winner->name).value_or(0) + 1, toolkit::Order::Points);
	const std::string text = i18n::Msg("plugin.bomber.msg.winner", winner->name);
	for (const Entity p : entity::Players()) {
		game::Title(p, p == winner->entity ? i18n::Msg("plugin.bomber.msg.won") : text, p == winner->entity ? std::string() : m.arena.title, 4);
		game::Sound("bomber:win", entity::Pos(p));
	}
}

/// Plus la partie dure, plus il pleut de bombes.
void Rain(double dt) {
	Match &m = Now();
	const double late = m.clock - std::max(30, voxel::Setting("sudden").AsInt(180));
	if (late < 0 && Standing(true) > 0)
		return;
	if (!std::exchange(m.sudden, true)) {
		Titles(i18n::Msg("plugin.bomber.msg.sudden"), i18n::Msg("plugin.bomber.msg.sudden.detail"), 3);
		for (const Entity p : entity::Players())
			game::Sound("bomber:alarm", entity::Pos(p), 0.3);
	}
	const std::vector<Spot> floors = Floors();
	if (!floors.empty() && Random() < dt * (1.5 + std::max(late, 20.0) * 0.06))
		(void)Drop({}, RandomOf(floors), 1 + RandomInt(2), false);
}

void ShowPanels() {
	const Match &m = Now();
	if (!Active() || m.fighters.empty())
		return;
	std::vector<game::BoardLine> lines{{i18n::Msg("plugin.bomber.board.alive"), std::format("{}/{}", Standing(), m.fighters.size())}, {i18n::Msg("plugin.bomber.board.time"), toolkit::Time(m.clock, false)}};
	for (const Fighter &f : m.fighters) {
		const auto &wins = State<Wins>().session;
		const auto won = wins.find(f.name);
		lines.push_back({(f.alive ? "● " : "✗ ") + f.name, std::to_string(won != wins.end() ? won->second : 0)});
	}
	for (const Entity p : entity::Players())
		game::Board(p, kPanel, m.arena.title, lines);
}

void Update(double dt) {
	if (!Active())
		return;
	Match &m = Now();
	if (entity::Players().empty()) {
		if (!m.fighters.empty())
			Dismiss();
		m.phase = Phase::Waiting;
		m.wait = 1;
		return;
	}
	if (!Ready()) { // le monde se charge : on attend en l'air
		for (const Entity p : entity::Players())
			entity::SetVelocity(p, {}), entity::SetPos(p, Gallery());
		return;
	}
	switch (m.phase) {
	case Phase::Waiting:
	case Phase::Over:
		UpdateBombs(dt);
		if ((m.wait -= dt) <= 0)
			Prepare();
		return;
	case Phase::Countdown: return;
	case Phase::Running: break;
	}
	m.clock += dt;
	UpdateBombs(dt);
	UpdateRivals(dt);
	for (size_t i = 0; i < m.fighters.size(); ++i) {
		if (m.fighters[i].alive && !m.fighters[i].rival)
			UpdatePlayer(m.fighters[i]);
		if (m.fighters[i].alive)
			UpdateFighter(m.fighters[i], dt);
	}
	Rain(dt);
	if (Standing() <= (m.fighters.size() > 1 ? 1 : 0))
		Finish();
}

std::string Command(Entity p, const Args &args) {
	if (!Active())
		return i18n::Msg("plugin.bomber.msg.other_world");
	Match &m = Now();
	const std::string what = args.empty() ? "" : args[0];
	if (what.empty()) {
		OpenMenu(p);
		return {};
	}
	const std::string all = ArenaList();
	const Args known = Split(all, ',');
	if (what == "list")
		return i18n::Msg("plugin.bomber.msg.unknown", all);
	if (what != "next") {
		if (!std::ranges::any_of(known, [&](const std::string &id) { return Trim(id) == what; }))
			return i18n::Msg("plugin.bomber.msg.unknown", all);
		m.choice.arena = what;
	}
	m.phase = Phase::Over;
	m.wait = 0;
	return {};
}

} // namespace

Fighter *Find(Entity e) {
	auto &all = Now().fighters;
	const auto it = std::ranges::find(all, e, &Fighter::entity);
	return e && it != all.end() ? &*it : nullptr;
}

double Feet(Entity e) {
	const auto body = entity::GetBody(e);
	return entity::Pos(e).y - (body ? body->half.y : 0.9);
}

int Skill() { return std::clamp(Now().choice.skill.value_or(voxel::Setting("skill").AsInt(2)), 1, 3); }

void RegisterMatch() {
	voxel::System("bomber", Update);
	voxel::System("bomber_move", Move, {.perPlayer = true});
	(void)voxel::Every(0.3, ShowPanels);
	voxel::On("player_join", [](const Event &ev) {
		if (!Active())
			return;
		const Entity p = ev.Ent("player");
		player::SetMode("survival"); // voler serait tricher
		player::SetSpawn(Gallery());
		ToGallery(p);
		game::Ambient("bomber:theme", 0.35, {.channel = std::string(kMusic), .loop = true, .music = true});
		if (Now().phase == Phase::Running || Now().phase == Phase::Countdown)
			game::Say(p, i18n::Msg("plugin.bomber.msg.wait"));
		else
			game::Say(p, i18n::Msg("plugin.bomber.form.help"));
	});
	voxel::On("player_leave", [](const Event &ev) {
		const Entity p = ev.Ent("player");
		if (Fighter *f = Find(p)) // garde sa place dans la liste : il est éliminé
			f->alive = false, f->entity = {}, f->rival = true;
	});
	voxel::Function("bomber:place", [](const Event &ev) {
		if (Fighter *f = Find(ev.Ent("player")))
			DropFrom(*f);
		return false;
	});
	voxel::On("form_submit", [](const Event &ev) {
		if (ev.Str("form") != "bomber:menu" || !Active())
			return;
		const Value v = ev["v"];
		Match &m = Now();
		m.choice = {.arena = v.Str("arena"), .theme = v.Str("theme"), .rivals = int(ToNumber(v.Str("rivals")).value_or(3)), .skill = int(ToNumber(v.Str("skill")).value_or(2))};
		m.phase = Phase::Over;
		m.wait = 0;
	});
	const auto untouched = [](const Event &) { return !Active(); };
	voxel::On("block_place", untouched);
	voxel::On("block_break", untouched);
	voxel::On("entity_damage", untouched); // seules les bombes éliminent
	voxel::On("item_dropped", [](const Event &ev) { // jeté : il revient dans la barre
		if (!Active())
			return;
		const Entity p = ev.Ent("player");
		for (const Entity e : world::Near(entity::Pos(p), 4, "item"))
			entity::Remove(e);
		if (Fighter *f = Find(p))
			f->shown = "?";
	});
	voxel::Command("bomber", i18n::Msg("plugin.bomber.command.usage"), i18n::Msg("plugin.bomber.command.description"), {}, Command);
}

} // namespace bomber
