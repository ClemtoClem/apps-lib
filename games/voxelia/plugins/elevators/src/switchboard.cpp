// Tableau électrique : le poste de commande d'un ascenseur (diagnostic, mise en service, numérotation, essais,
// configuration). Posé avec chaque ascenseur construit, à droite de la porte de l'étage le plus bas ; on peut aussi en
// poser un à 8 blocs au plus. Il retient son moteur (« elevator_boards ») et sait dire que ce moteur a disparu.
#include "elevator.hpp"

namespace elevators {

namespace {

constexpr std::string_view kBoardForm = "elevators:board:", kBoards = "elevator_boards", kBoardBlock = "elevators:switchboard";
constexpr int kRange = 8; ///< distance horizontale au moteur

void Link(Cell board, Cell motor) {
	Map all = world::Data(kBoards).Entries();
	all[Key(board)] = Key(motor);
	world::SetData(kBoards, std::move(all));
}

/// Moteur pas encore en service, posé dans les environs.
std::optional<Cell> MotorNear(Cell c) {
	const auto motor = world::Find(kMotor);
	for (int y = c.y - 4; y <= c.y + 8; ++y)
		for (int z = c.z - kRange; z <= c.z + kRange; ++z)
			for (int x = c.x - kRange; x <= c.x + kRange; ++x)
				if (world::At(x, y, z) == motor)
					return Cell{x, y, z};
	return std::nullopt;
}

/// Moteur que commande un tableau : celui qui lui est lié (même disparu), sinon le premier trouvé à portée.
std::optional<Cell> MotorOf(Cell board) {
	if (const Value linked = world::Data(kBoards)[Key(board)])
		return FromKey(linked.AsString());
	std::optional<Cell> found;
	for (const auto &[id, e] : All())
		if (std::abs(board.x - e.motor.x) <= kRange && std::abs(board.z - e.motor.z) <= kRange && board.y <= e.motor.y + 4 && board.y >= e.floors.front().y - 8) {
			found = e.motor;
			break;
		}
	if (!found)
		found = MotorNear(board);
	if (found)
		Link(board, *found);
	return found;
}

struct Report {
	std::string text;
	bool ok = false;
};

/// Rapport complet : moteur, installation, état de marche, verdict.
class Diagnosis {
public:
	explicit Diagnosis(Cell motor) : m_motor(motor) {}

	Report Run() {
		const Cell m = m_motor;
		if (world::Get(m) != kMotor) {
			Line("plugin.elevators.msg.board.report.motor_missing", m.x, m.y, m.z);
			Line("plugin.elevators.msg.board.report.verdict_no_motor");
			return {Join(m_lines, "\n"), false};
		}
		Line("plugin.elevators.msg.board.report.motor_ok", m.x, m.y, m.z);
		const Scan scan = ScanShaft(m);
		Installation(scan);
		const bool sound = scan.problems.empty(), running = Running(scan);
		if (!sound)
			Line("plugin.elevators.msg.board.report.verdict_faulty");
		else if (running)
			Line("plugin.elevators.msg.board.report.verdict_ok");
		else
			Line("plugin.elevators.msg.board.report.verdict_stopped");
		return {Join(m_lines, "\n"), sound && running};
	}

private:
	template <typename... A> void Line(std::string_view key, const A &...args) { m_lines.push_back(i18n::Msg(key, args...)); }
	void Bullets(std::string_view mark, const std::vector<std::string> &texts) {
		for (const std::string &t : texts)
			m_lines.push_back(std::format("  {} {}", mark, t));
	}

	void Installation(const Scan &scan) {
		if (scan.problems.empty())
			Line("plugin.elevators.msg.board.report.install_ok");
		else
			Line("plugin.elevators.msg.board.report.install_faults", scan.problems.size());
		Bullets("✗", scan.problems);
		if (!scan.warnings.empty())
			Line("plugin.elevators.msg.board.report.warnings", scan.warnings.size());
		Bullets("!", scan.warnings);
		Line("plugin.elevators.msg.board.report.configuration");
		Bullets("·", scan.info);
		if (scan.record)
			for (int i = 0; i < scan.record->FloorCount(); ++i) {
				const Stop &f = scan.record->At(i);
				Line("plugin.elevators.msg.board.report.stop", i, f.y, DoorNames(f.doors), f.calls.size(), f.displays.size());
			}
	}

	bool Running(const Scan &scan) {
		Line("plugin.elevators.msg.board.report.running");
		const Elevator *e = Find(Key(m_motor));
		if (!e) {
			Line("plugin.elevators.msg.board.report.not_in_service");
			return false;
		}
		Line("plugin.elevators.msg.board.report.state", PhaseName(e->phase), e->Label(e->floor), e->FloorName(e->floor), e->queue.size());
		if (e->phase == Phase::Failed)
			Line("plugin.elevators.msg.board.report.failed");
		if (e->phase == Phase::Maintenance)
			Line("plugin.elevators.msg.board.report.maintenance");
		bool running = !e->OutOfService();
		for (int i = 0; i < e->FloorCount(); ++i)
			for (const Door &d : e->At(i).doors) {
				const Traits &t = TraitsAt(d.at);
				if (!t.Is("landing_door")) {
					running = false;
					Line("plugin.elevators.msg.board.report.door_missing", i, d.Label());
				} else if (i != e->floor && (t.Has("_open") || t.Has("_half"))) { // ouverte sans la cabine derrière
					running = false;
					Line("plugin.elevators.msg.board.report.door_open", i, d.Label());
				}
			}
		if (scan.record && scan.record->floor != e->floor && !Trips().contains(e->id))
			Line("plugin.elevators.msg.board.report.stale");
		return running;
	}

	Cell m_motor;
	std::vector<std::string> m_lines;
};

/// Voyant : vert (en ordre) ou rouge.
void Lamp(Cell board, bool ok) {
	if (world::Get(board).starts_with(kBoardBlock))
		SetBlockState(board, ok ? "ok" : "fault");
}
Report Diagnose(Cell board, Cell motor) {
	Report r = Diagnosis(motor).Run();
	Lamp(board, r.ok);
	return r;
}

void Open(Entity p, Cell board, Cell motor, std::string report) {
	const std::string id = Key(motor);
	const Elevator *e = Find(id);
	const std::string status = e									 ? i18n::Msg("plugin.elevators.msg.board.status.at", PhaseName(e->phase), e->Label(e->floor), e->FloorName(e->floor))
							   : world::Get(motor) != kMotor ? i18n::Msg("plugin.elevators.msg.board.status.no_motor")
																 : i18n::Msg("plugin.elevators.msg.board.status.not_in_service");
	List fields{Map{{"id", "report"}, {"type", "textarea"}, {"label", i18n::Msg("plugin.elevators.form.board.report")}, {"rows", 12}, {"default", std::move(report)}}};
	List buttons;
	auto button = [&](std::string name, std::string label) { buttons.emplace_back(Map{{"id", std::move(name)}, {"label", std::move(label)}}); };
	button("diag", i18n::Msg("plugin.elevators.form.board.diagnose"));
	button("register", i18n::Msg("plugin.elevators.form.board.register"));
	button("renumber", i18n::Msg("plugin.elevators.form.board.renumber"));
	button("ground", i18n::Msg("plugin.elevators.form.board.ground"));
	if (e) {
		button("down", i18n::Msg("plugin.elevators.form.board.down"));
		button("up", i18n::Msg("plugin.elevators.form.board.up"));
		for (int i = 0; i < e->FloorCount(); ++i)
			button(std::format("floor:{}", i), "→ " + e->Label(i));
		button("open", i18n::Msg("plugin.elevators.form.doors.open"));
		button("close", i18n::Msg("plugin.elevators.form.doors.close"));
		fields.emplace_back(Map{{"id", "_config"}, {"type", "label"}, {"text", i18n::Msg("plugin.elevators.form.board.config")}});
		std::ranges::move(ConfigFields(*e), std::back_inserter(fields));
	}
	game::OpenUi(p, "form",
				 {{"id", std::format("{}{}@{}", kBoardForm, id, Key(board))},
				  {"title", i18n::Msg("plugin.elevators.form.board.title")},
				  {"width", 760},
				  {"description", i18n::Msg("plugin.elevators.form.board.description", id, status)},
				  {"fields", std::move(fields)},
				  {"buttons", std::move(buttons)},
				  {"submit", e ? i18n::Msg("plugin.elevators.form.board.save") : std::string()},
				  {"cancel", i18n::Msg("plugin.elevators.form.board.close")}});
}

// ── Actions des boutons : chacune rend le texte du rapport ──────────────────

std::string PutInService(Cell board, Cell motor) {
	const Elevator *old = Find(Key(motor));
	const bool maintenance = old && old->phase == Phase::Maintenance;
	Elevator *e = Trips().contains(Key(motor)) ? nullptr : Register(motor, true);
	if (e && maintenance)
		e->phase = Phase::Maintenance;
	const std::string message = e ? i18n::Msg("plugin.elevators.msg.board.in_service", e->FloorCount(), e->Label(e->floor)) : i18n::Msg("plugin.elevators.msg.board.register_failed");
	return message + "\n\n" + Diagnose(board, motor).text;
}

/// Étages recherchés à nouveau et numérotés, noms gardés : 0 à l'arrêt `ground`, négatifs au-dessous.
std::string Renumber(Cell board, Cell motor, int ground) {
	Elevator *e = Trips().contains(Key(motor)) ? nullptr : Register(motor, true);
	if (!e)
		return i18n::Msg("plugin.elevators.msg.board.renumber_failed") + "\n\n" + Diagnose(board, motor).text;
	for (int i = 0; i < e->FloorCount(); ++i)
		e->floors[static_cast<size_t>(i)].label = std::to_string(i - ground);
	RefreshDisplays(*e);
	Save();
	Lamp(board, true);
	std::vector<std::string> lines{i18n::Msg("plugin.elevators.msg.board.renumbered", e->FloorCount(), e->Label(0), e->Label(e->FloorCount() - 1))};
	for (int i = 0; i < e->FloorCount(); ++i)
		lines.push_back(i18n::Msg("plugin.elevators.msg.board.renumbered_stop", e->Label(i), e->At(i).y, e->FloorName(i)));
	return Join(lines, "\n");
}

/// Trajet d'essai vers l'arrêt voisin.
std::string Test(Elevator &e, int dir) {
	if (e.OutOfService())
		return i18n::Msg("plugin.elevators.msg.board.refused", PhaseName(e.phase));
	const int target = e.floor + dir;
	if (target >= e.FloorCount())
		return i18n::Msg("plugin.elevators.msg.board.last_stop");
	if (target < 0)
		return i18n::Msg("plugin.elevators.msg.board.first_stop");
	if (!Request(e, target))
		return i18n::Msg("plugin.elevators.msg.board.call_refused");
	return i18n::Msg("plugin.elevators.msg.board.trip", e.Label(e.floor), e.Label(target), e.FloorName(target));
}

std::string Drive(Elevator &e, Entity player, const std::string &button, const Value &values) {
	if (button == "up" || button == "down")
		return Test(e, button == "up" ? 1 : -1);
	if (button.starts_with("floor:")) {
		const int i = Floor(ToNumber(button.substr(6)).value_or(-1));
		return Request(e, i) ? i18n::Msg("plugin.elevators.msg.board.called", e.Label(i), e.FloorName(i)) : i18n::Msg("plugin.elevators.msg.board.call_refused");
	}
	if (button == "open") {
		HoldDoors(e);
		return i18n::Msg("plugin.elevators.msg.board.doors_open", e.Label(e.floor));
	}
	if (button == "close") {
		CloseNow(e);
		return i18n::Msg("plugin.elevators.msg.board.doors_closing");
	}
	return ApplyConfig(e, player, values);
}

void Submit(const Event &ev) {
	const std::string form = ev.Str("form"), button = ev["v"].Str("_button");
	if (!form.starts_with(kBoardForm) || button.empty())
		return;
	const Args keys = Split(std::string_view(form).substr(kBoardForm.size()), '@');
	if (keys.size() != 2)
		return;
	const Cell motor = FromKey(keys[0]), board = FromKey(keys[1]);
	const Entity player = ev.Ent("player");
	LoadDimension();
	Sound("button", board);
	Elevator *e = Find(keys[0]);
	std::string report;
	if (button == "diag" || world::Get(motor) != kMotor)
		report = Diagnose(board, motor).text;
	else if (button == "register")
		report = PutInService(board, motor);
	else if (button == "renumber" || button == "ground")
		report = Renumber(board, motor, button == "ground" && e ? e->floor : 0);
	else if (e)
		report = Drive(*e, player, button, ev["v"]);
	else
		report = i18n::Msg("plugin.elevators.msg.board.register_first") + "\n\n" + Diagnosis(motor).Run().text;
	Open(player, board, motor, std::move(report));
}

} // namespace

/// Dans le mur de la gaine, à droite de l'encadrement de la première porte, à hauteur du bouton.
void PlaceSwitchboard(const Elevator &e) {
	if (e.floors.empty() || e.floors.front().doors.empty())
		return;
	const Stop &f = e.floors.front();
	const Door &d = f.doors.front();
	const SideInfo &s = Info(d.side);
	const int u = s.ux * s.ax + s.uz * s.az > 0 ? d.u + d.width + 1 : d.u - 2;
	if (std::abs(u) > e.Wall())
		return;
	const Cell board = FaceCell(e.motor, d.side, e.Wall(), f.y + 2, u);
	world::Set(board, kBoardBlock, s.facing);
	Link(board, e.motor);
}

void RegisterSwitchboard() {
	voxel::On("block_use", [](const Event &ev) {
		if (!ev.Str("block").starts_with(kBoardBlock))
			return true;
		LoadDimension();
		const Cell board = ev.At();
		if (const auto motor = MotorOf(board)) {
			Sound("button", board);
			Open(ev.Ent("actor"), board, *motor, Diagnosis(*motor).Run().text);
		} else {
			Say(i18n::Msg("plugin.elevators.msg.board.no_motor", kRange));
		}
		return false;
	});
	voxel::On("form_submit", Submit);
	voxel::On("block_broken", [](const Event &ev) { // un tableau démonté oublie son moteur
		if (!ev.Str("block").starts_with(kBoardBlock))
			return;
		Map all = world::Data(kBoards).Entries();
		if (all.erase(Key(ev.At())) > 0)
			world::SetData(kBoards, std::move(all));
	});
}

} // namespace elevators
