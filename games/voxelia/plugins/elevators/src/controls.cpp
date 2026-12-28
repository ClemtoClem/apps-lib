// Commandes : boutons d'appel, panneau de cabine, configuration, kits, /elevator.
#include "elevator.hpp"

namespace elevators {

namespace {

constexpr std::string_view kPanelForm = "elevators:panel:";

Map Button(std::string id, std::string label) { return {{"id", std::move(id)}, {"label", std::move(label)}}; }

/// Arrêt dont fait partie un bouton d'appel ; sinon le plus proche en hauteur.
int FloorOf(const Elevator &e, Cell c) {
	int best = 0;
	for (int i = 0; i < e.FloorCount(); ++i) {
		if (std::ranges::contains(e.At(i).calls, c))
			return i;
		if (std::abs(e.At(i).y + 2 - c.y) < std::abs(e.At(best).y + 2 - c.y))
			best = i;
	}
	return best;
}

void OpenPanel(Entity p, const Elevator &e) {
	List buttons;
	for (int i = 0; i < e.FloorCount(); ++i) {
		const std::string label = std::format("{} — {}", e.Label(i), e.FloorName(i));
		buttons.emplace_back(Button(std::format("floor:{}", i), i == e.floor ? i18n::Msg("plugin.elevators.form.panel.here", label) : label));
	}
	for (const Destination &d : DestinationsOf(e))
		buttons.emplace_back(Button("dest:" + d.id, "▶ " + DestinationName(d)));
	buttons.emplace_back(Button("open", i18n::Msg("plugin.elevators.form.doors.open")));
	buttons.emplace_back(Button("close", i18n::Msg("plugin.elevators.form.doors.close")));
	game::OpenUi(p, "form",
				 {{"id", std::string(kPanelForm) + e.id},
				  {"title", i18n::Msg("plugin.elevators.form.panel.title")},
				  {"description", i18n::Msg("plugin.elevators.form.panel.description", e.Label(e.floor), e.FloorName(e.floor))},
				  {"fields", List{}},
				  {"buttons", std::move(buttons)},
				  {"submit", ""}});
}

void SubmitPanel(const Event &ev) {
	const std::string form = ev.Str("form"), button = ev["v"].Str("_button");
	if (!form.starts_with(kPanelForm) || button.empty())
		return;
	LoadDimension();
	Elevator *e = Find(std::string_view(form).substr(kPanelForm.size()));
	if (!e)
		return;
	Sound("button", e->Panel());
	if (button.starts_with("floor:"))
		Request(*e, Floor(ToNumber(button.substr(6)).value_or(-1)));
	else if (button.starts_with("dest:"))
		RequestDestination(*e, button.substr(5));
	else if (button == "open")
		HoldDoors(*e);
	else if (button == "close")
		CloseNow(*e);
}

bool Use(const Event &ev) {
	const Entity actor = ev.Ent("actor");
	const Cell c = ev.At();
	const std::string held = entity::Held(actor), block = ev.Str("block");
	LoadDimension();
	if (held.starts_with("elevators:") && held.contains("_kit")) {
		if (held.contains("cabin_kit"))
			PlaceCabinKit(actor, c, held);
		else
			PlaceLandingKit(actor, c, held);
		return false;
	}
	if (block == kMotor) {
		Say(i18n::Msg("plugin.elevators.msg.motor.use_board"));
		return false;
	}
	const Traits &t = TraitsAt(c);
	const bool call = t.Is("call"), panel = t.Is("cabin_panel"), door = t.Is("landing_door") || t.Is("cabin_door");
	if (!call && !panel && !door)
		return true;
	Elevator *e = FindAt(c);
	if (!e) {
		if (!door)
			Say(i18n::Msg("plugin.elevators.msg.not_registered"));
		return door;
	}
	if (panel) {
		OpenPanel(actor, *e);
	} else if (call) {
		Sound("button", c);
		Request(*e, FloorOf(*e, c));
	} else if (FloorOf(*e, c + Cell{0, 1, 0}) == e->floor && e->phase == Phase::Idle) {
		Request(*e, e->floor);
	} else { // une porte ne s'ouvre qu'avec la cabine derrière elle
		Sound("lock", c);
	}
	return false;
}

bool CabinItem(const std::string &block) {
	const auto id = world::Find(block);
	return id && (TraitsOf(*id).Is("display") || TraitsOf(*id).Is("cabin_panel"));
}

/// Un composant cassé : l'ascenseur est revérifié, et arrêté s'il lui manque l'essentiel.
void Broken(const Event &ev) {
	const std::string block = ev.Str("block");
	if (!block.starts_with("elevators:"))
		return;
	const Cell c = ev.At();
	if (block == kMotor) {
		if (All().erase(Key(c)) > 0) {
			Trips().erase(Key(c));
			Save();
			Say(i18n::Msg("plugin.elevators.msg.motor.removed"));
		}
		return;
	}
	Elevator *e = FindAt(c);
	if (!e)
		return;
	if (CabinItem(block)) {
		e->cabinDirty = true;
	} else if (e->phase == Phase::Idle && !Register(e->motor, true)) {
		e->phase = Phase::Failed;
		Save();
		Say(i18n::Msg("plugin.elevators.msg.broken"));
	}
}

// ── /elevator ───────────────────────────────────────────────────────────────

std::string StyleNames() { return Join(std::vector<std::string>(kStyles.begin(), kStyles.end()), ", "); }

/// /elevator build [style] [étages] [côté] [hauteur] [h4|h5] [wide|multi]
std::string Build(Entity sender, const Args &args) {
	const std::string style = args.size() > 1 ? args[1] : "modern";
	if (!std::ranges::contains(kStyles, style))
		return i18n::Msg("plugin.elevators.msg.command.unknown_style", style, StyleNames());
	const int floors = std::clamp(args.size() > 2 ? Floor(ToNumber(args[2]).value_or(3)) : 3, 1, 64);
	int size = 7, h = Config().cabinHeight, numbers = 0;
	std::string mode;
	for (size_t k = 3; k < args.size(); ++k) {
		const std::string &a = args[k];
		const auto v = ToNumber(a);
		if (a == "wide" || a == "multi") {
			mode = a;
		} else if (a == "h4" || a == "h5") {
			h = a[1] - '0';
		} else if (v && numbers == 0) {
			size = OddSize(*v, 7);
			++numbers;
		} else if (v && numbers == 1) {
			if (*v != 4 && *v != 5)
				return i18n::Msg("plugin.elevators.msg.command.bad_height");
			h = Floor(*v);
			++numbers;
		} else {
			return i18n::Msg("plugin.elevators.msg.command.unknown_argument", a, i18n::Msg("plugin.elevators.command.elevator.usage_error"));
		}
	}
	if (size < Config().shaftMin || size > Config().shaftMax)
		return i18n::Msg("plugin.elevators.msg.command.shaft_out_of_range", size, size, Config().shaftMin, Config().shaftMax);
	const Elevator *e = BuildDemo(sender, style, floors, size, mode, h);
	return e ? i18n::Msg("plugin.elevators.msg.command.built", style, floors, size, size, h, h - 2, e->id) : i18n::Msg("plugin.elevators.msg.command.cannot_build");
}

std::string Command(Entity sender, const Args &args) {
	LoadDimension();
	const std::string what = args.empty() ? "list" : args[0];
	std::vector<std::string> out;
	if (what == "build" || what == "demo")
		return Build(sender, args);
	if (what == "list") {
		for (const auto &[id, e] : All())
			out.push_back(i18n::Msg("plugin.elevators.msg.command.list_entry", id, e.style, 2 * e.half + 3, 2 * e.half + 3, e.FloorCount(), PhaseName(e.phase), e.Label(e.floor)));
		return out.empty() ? i18n::Msg("plugin.elevators.msg.command.none_here") : Join(out, " ; ");
	}
	if (what == "verify") {
		for (const auto &[id, e] : All()) {
			const Scan scan = ScanShaft(e.motor);
			out.push_back(scan.problems.empty() ? i18n::Msg("plugin.elevators.msg.command.verify_ok", id)
												: i18n::Msg("plugin.elevators.msg.command.verify_problems", id, Join(scan.problems, " ; ")));
		}
		return out.empty() ? i18n::Msg("plugin.elevators.msg.command.none_registered") : Join(out, "\n");
	}
	return what == "help" ? i18n::Msg("plugin.elevators.command.elevator.help", StyleNames()) : i18n::Msg("plugin.elevators.command.elevator.usage_error");
}

} // namespace

// ── Configuration (tableau électrique) ──────────────────────────────────────

List ConfigFields(const Elevator &e) {
	List fields;
	auto add = [&](std::string id, std::string_view type, std::string label, Value def, Map more = {}) {
		more.insert({{"id", std::move(id)}, {"type", type}, {"label", std::move(label)}, {"default", std::move(def)}});
		fields.emplace_back(std::move(more));
	};
	for (int i = 0; i < e.FloorCount(); ++i) {
		add(std::format("name:{}", i), "text", i18n::Msg("plugin.elevators.form.config.name", i, e.At(i).y + 1), e.At(i).name);
		add(std::format("label:{}", i), "text", i18n::Msg("plugin.elevators.form.config.number"), e.Label(i));
	}
	add("door_time", "number", i18n::Msg("plugin.elevators.form.config.door_time"), DoorTime(e), {{"min", 1}, {"max", 30}});
	add("speed", "number", i18n::Msg("plugin.elevators.form.config.speed"), e.speed.value_or(Config().speed), {{"min", 0.5}, {"max", 12}});
	for (const Destination &d : Destinations())
		add("ext:" + d.id, "bool", i18n::Msg("plugin.elevators.form.config.destination", DestinationName(d)), std::ranges::contains(e.external, d.id));
	add("maintenance", "bool", i18n::Msg("plugin.elevators.form.config.maintenance"), e.phase == Phase::Maintenance);
	return fields;
}

std::string ApplyConfig(Elevator &e, Entity player, const Value &v) {
	const std::string name = entity::PlayerName(player);
	if (Config().ownerOnly && !e.owner.empty() && e.owner != name && !game::Creative())
		return i18n::Msg("plugin.elevators.msg.config.denied");
	for (int i = 0; i < e.FloorCount(); ++i) {
		Stop &f = e.floors[static_cast<size_t>(i)];
		f.name = v.Str(std::format("name:{}", i), f.name);
		if (const std::string label = v.Str(std::format("label:{}", i)); !label.empty())
			f.label = label;
	}
	if (const double t = v.Num("door_time"); t >= 1 && t <= 30)
		e.doorTime = t;
	if (const double s = v.Num("speed"); s >= 0.5 && s <= 12)
		e.speed = s;
	e.external.clear();
	for (const Destination &d : Destinations())
		if (v.Flag("ext:" + d.id))
			e.external.push_back(d.id);
	if (v.Flag("maintenance") ? e.phase == Phase::Idle : e.phase == Phase::Maintenance)
		e.phase = v.Flag("maintenance") ? Phase::Maintenance : Phase::Idle;
	e.owner = name;
	RefreshDisplays(e);
	Save();
	return i18n::Msg("plugin.elevators.msg.config.saved");
}

void RegisterControls() {
	voxel::On("form_submit", SubmitPanel);
	voxel::On("block_use", Use);
	voxel::On("block_placed", [](const Event &ev) {
		if (CabinItem(ev.Str("block")))
			if (Elevator *e = FindAt(ev.At()))
				e->cabinDirty = true;
	});
	voxel::On("block_broken", Broken);
	voxel::Command("elevator", i18n::Msg("plugin.elevators.command.elevator.usage"), i18n::Msg("plugin.elevators.command.elevator.description"), {.roles = "creative"}, Command);
}

} // namespace elevators
