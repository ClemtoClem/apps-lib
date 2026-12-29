// Le courant. Une case touchée est recalculée au pas suivant ; un réseau de fils l'est en une fois, en le parcourant.
// Portes, torches et pistons répondent avec un retard : une boucle bat donc dans le temps au lieu de tourner sans fin.
#include "circuits.hpp"

namespace circuits {

namespace {

constexpr std::string_view kSaved = "circuits:live";
constexpr size_t kBudget = 1500; ///< cases recalculées par pas

struct Pending {
	double left = 0;
	bool on = false;
};
struct Network {
	std::set<Cell> queue;
	std::map<Cell, Pending> pending;
	std::map<Cell, double> watched; ///< depuis combien de temps
	std::set<Cell> raised;			///< portes, TNT et notes déjà sous tension : elles ne réagissent qu'au changement
	std::optional<std::string> dimension; ///< celle de ces cases ; vide : rien de chargé
};
Network &Net() { return State<Network>(); }

struct Parts {
	std::map<BlockId, Part> known;
	std::map<BlockId, bool> solid;
};

Part Parse(const std::string &name) {
	Value j = content::Get("block", name)["circuit"];
	if (!j)
		j = content::Config("circuits.blocks")[name];
	Part p;
	if (!j) {
		if (content::Get("block", name)["interact"]["toggle"] && (content::BlockHasTag(name, "door") || content::BlockHasTag(name, "trapdoor") || content::BlockHasTag(name, "shutter")))
			p.role = Role::Opening, p.on = name.ends_with("_open");
		return p;
	}
	const auto pick = [&](std::string_view key, const auto &names, auto first) {
		const std::string v = j.Str(key);
		const auto it = std::ranges::find(names, v);
		return it == std::end(names) ? first : decltype(first)(it - std::begin(names));
	};
	using namespace std::string_view_literals;
	p.role = pick("role", std::array{""sv, "wire"sv, "source"sv, "gate"sv, "torch"sv, "clock"sv, "load"sv, "piston"sv, "head"sv, "note"sv, "tnt"sv}, Role::None);
	p.trigger = pick("trigger", std::array{""sv, "use"sv, "step"sv, "light"sv, "near"sv, "clock"sv}, Trigger::None);
	p.logic = pick("logic", std::array{"or"sv, "and"sv, "nand"sv, "nor"sv, "xor"sv}, Logic::Or);
	p.on = j.Flag("on");
	p.attached = j.Flag("attached");
	p.floor = content::BlockHasTag(name, "circuit_floor") || p.role == Role::Wire;
	p.items = j.Flag("items");
	p.sticky = j.Flag("sticky");
	p.back = j["inputs"].Contains("back");
	p.sides = j["inputs"].Contains("left") || j["inputs"].Contains("right");
	p.delay = j.Num("delay");
	p.seconds = j.Num("seconds");
	const auto block = [&](std::string_view key) { return j.Str(key).empty() ? kAir : world::Find(j.Str(key)).value_or(kAir); };
	p.other = block("other"), p.next = block("next"), p.head = block("head");
	return p;
}

Cell FrontOf(int orient) { return kCompass[size_t(orient & 3)]; }

/// Le bloc de `from` (hors fils) envoie-t-il du courant à sa voisine `to` ?
bool Emits(Cell from, Cell to) {
	const Part &p = PartAt(from);
	if (!p.on)
		return false;
	switch (p.role) {
	case Role::Source:
	case Role::Clock: return true;
	case Role::Torch: return to != from - UpOf(world::Param(from)); // pas au bloc qui la porte
	case Role::Gate: return to == from - FrontOf(world::Param(from));
	default: return false;
	}
}

/// Le bloc plein `c` porte-t-il un levier, un bouton ou une dalle allumés ? Il transmet alors leur courant.
bool Charged(Cell c) {
	for (const Cell d : kFaces) {
		const Cell n = c + d;
		const Part &p = PartAt(n);
		if (p.role == Role::Source && p.on && p.attached && UpOf(world::Param(n)) == d)
			return true;
	}
	return false;
}

/// Courant reçu du côté `from`.
bool PoweredFrom(Cell c, Cell from) {
	const Part &p = PartAt(from);
	if (p.role == Role::Wire)
		return p.on;
	return Emits(from, c) || (p.role == Role::None && Solid(from) && Charged(from));
}

bool Evaluate(Cell c, const Part &p) {
	const Cell front = FrontOf(world::Param(c));
	const Cell side{-front.z, 0, front.x};
	const bool a = p.back ? PoweredFrom(c, c + front) : PoweredFrom(c, c + side), b = p.sides ? PoweredFrom(c, c - side) : a;
	switch (p.logic) {
	case Logic::Or: return a || b;
	case Logic::And: return a && b;
	case Logic::Nand: return !(a && b);
	case Logic::Nor: return !(a || b);
	case Logic::Xor: return a != b;
	}
	return false;
}

/// Tous les fils reliés à celui-ci : de plain-pied, et d'une marche quand rien ne les coupe.
std::vector<Cell> WiresFrom(Cell start) {
	const size_t most = size_t(std::max(16.0, features::Num("circuits:wires", "maxLength", 1024)));
	std::vector<Cell> out{start};
	std::set<Cell> seen{start};
	const Cell up{0, 1, 0};
	for (size_t i = 0; i < out.size() && out.size() < most; ++i) {
		const bool open = !world::Opaque(out[i].x, out[i].y + 1, out[i].z);
		for (const Cell d : kCompass) {
			const Cell n = out[i] + d;
			const auto visit = [&](Cell c) {
				if (PartAt(c).role == Role::Wire && seen.insert(c).second)
					out.push_back(c);
			};
			visit(n);
			if (open)
				visit(n + up);
			if (!world::Opaque(n.x, n.y, n.z))
				visit(n - up);
		}
	}
	return out;
}

void UpdateWires(Cell start) {
	const std::vector<Cell> wires = WiresFrom(start);
	const bool on = std::ranges::any_of(wires, [](Cell c) {
		return std::ranges::any_of(kFaces, [&](Cell d) { return PartAt(c + d).role != Role::Wire && PoweredFrom(c, c + d); });
	});
	for (const Cell c : wires)
		Net().queue.erase(c);
	for (const Cell c : wires)
		if (PartAt(c).on != on) {
			(void)world::Set(c.x, c.y, c.z, PartAt(c).other);
			for (const Cell d : kFaces)
				if (PartAt(c + d).role != Role::Wire)
					Net().queue.insert(c + d);
		}
}

/// Portes (et leurs battants du haut), TNT et notes : vrai au moment où le courant arrive ou s'en va.
bool Edge(Cell c, bool on) { return on ? Net().raised.insert(c).second : Net().raised.erase(c) > 0; }

void UpdateOpening(Cell c, const Part &p) {
	bool on = Powered(c);
	for (const Value &part : content::Get("block", world::Get(c))["parts"].Items())
		if (const int up = part["offset"][1].AsInt(); up != 0) // battant du haut
			on = on || Powered(c + Cell{0, up, 0});
	if (Edge(c, on) && p.on != on && features::Enabled("circuits:openings"))
		(void)world::Toggle(c.x, c.y, c.z);
}

void Update(Cell c) {
	const Part p = PartAt(c); // copie : le bloc peut changer en chemin
	if (p.role == Role::None) {
		// Le haut d'une porte prévient le bas.
		if (const Cell below = c - Cell{0, 1, 0}; At(c) != kAir && PartAt(below).role == Role::Opening)
			UpdateOpening(below, PartAt(below));
		return;
	}
	if ((p.attached && !Solid(c - UpOf(world::Param(c)))) || (p.floor && !Solid(c - Cell{0, 1, 0})))
		return Break(c);
	const auto delayed = [&](bool want) {
		auto &pending = Net().pending;
		if (const auto it = pending.find(c); it != pending.end()) {
			if (want == p.on && p.role != Role::Gate) // l'ordre n'a plus lieu d'être ; une porte rejoue l'impulsion
				pending.erase(it);
			return;
		}
		if (want != p.on)
			pending[c] = {std::max(0.05, p.delay), want};
	};
	switch (p.role) {
	case Role::Wire: return UpdateWires(c);
	case Role::Gate: return delayed(Evaluate(c, p));
	case Role::Torch: return delayed(!Powered(c - UpOf(world::Param(c))));
	case Role::Piston: return delayed(Powered(c) && features::Enabled("circuits:pistons"));
	case Role::Load:
		if (Powered(c) != p.on)
			Switch(c, !p.on);
		return;
	case Role::Opening: return UpdateOpening(c, p);
	case Role::Note:
		if (const bool on = Powered(c); Edge(c, on) && on)
			PlayNote(c);
		return;
	case Role::Tnt:
		if (Powered(c))
			(void)voxel::CallService("vanilla:ignite_tnt", c.x, c.y, c.z);
		return;
	case Role::Source:
		if (p.trigger == Trigger::Light || p.trigger == Trigger::Near)
			Watch(c);
		return;
	case Role::Clock: return Watch(c);
	default: return;
	}
}

/// Un ordre retardé arrive à échéance.
void Apply(Cell c, bool on) {
	const Part &p = PartAt(c);
	if (p.role == Role::Piston) {
		if (p.on != on)
			MovePiston(c, on);
	} else if ((p.role == Role::Gate || p.role == Role::Torch) && p.on != on) {
		Switch(c, on);
	}
	Net().queue.insert(c); // l'entrée a pu changer pendant l'attente
}

/// Horloges, capteurs, boutons : faux quand il n'y a plus rien à surveiller ici.
bool Observe(Cell c, double &time, double dt) {
	if (!world::Loaded(c))
		return true;
	const Part &p = PartAt(c);
	const double before = time;
	time += dt;
	const auto passed = [&](double period) { return int(time / period) != int(before / period); };
	switch (p.trigger) {
	case Trigger::Use:
		if (p.on && p.seconds > 0 && time < p.seconds)
			return true;
		if (p.on && p.seconds > 0) {
			game::Sound("circuits:click_off", c.Center(), 0.5);
			Switch(c, false);
		}
		return false;
	case Trigger::Step: {
		if (!p.on)
			return false;
		if (std::ranges::any_of(world::Near(c.Center(), 1.6), [&](Entity e) { return Presses(e, c, p); }))
			time = 0; // toujours occupée
		if (time < p.seconds)
			return true;
		game::Sound("circuits:click_off", c.Center(), 0.4);
		Switch(c, false);
		return false;
	}
	case Trigger::Light:
		if (passed(1)) {
			const double hour = game::Time();
			const bool day = features::Enabled("circuits:sensors") && hour > 0.24 && hour < 0.76 && world::SkyLight(c + Cell{0, 1, 0}) > 11;
			if (day != p.on)
				Switch(c, day);
		}
		return true;
	case Trigger::Near:
		if (passed(0.25)) {
			const bool near = features::Enabled("circuits:sensors") && !world::Near(c.Center(), features::Num("circuits:sensors", "radius", 6), "player").empty();
			if (near != p.on)
				Switch(c, near);
		}
		return true;
	case Trigger::Clock:
		if (passed(std::max(0.1, features::Num("circuits:wires", "clockPeriod", 1) / 2)))
			Switch(c, !p.on);
		return true;
	case Trigger::None: return false;
	}
	return false;
}

List Cells(const auto &cells) {
	List out;
	for (const Cell c : cells)
		out.emplace_back(List{c.x, c.y, c.z});
	return out;
}
Cell CellFrom(const Value &v) { return {v[0].AsInt(), v[1].AsInt(), v[2].AsInt()}; }

void Save() {
	const Network &n = Net();
	if (n.dimension != world::Dimension())
		return;
	std::set<Cell> live;
	for (const auto &[c, time] : n.watched)
		live.insert(c);
	for (const auto &[c, order] : n.pending)
		live.insert(c);
	world::SetData(kSaved, live.empty() && n.raised.empty() ? Value() : Value(Map{{"live", Cells(live)}, {"raised", Cells(n.raised)}}));
}

/// Circuits de la dimension où l'on est : chargés à la première case touchée, ou au premier pas.
void Sync() {
	Network &n = Net();
	std::string here = world::Dimension();
	if (n.dimension == here)
		return;
	n = {};
	n.dimension = std::move(here);
	const Value saved = world::Data(kSaved);
	for (const Value &v : saved["live"].Items())
		n.watched[CellFrom(v)] = 0;
	for (const Value &v : saved["raised"].Items())
		n.raised.insert(CellFrom(v));
}

void Run(double dt) {
	Sync();
	Network &n = Net();
	if (!features::Enabled("circuits:wires"))
		return;
	for (auto it = n.watched.begin(); it != n.watched.end();) {
		const Cell c = it->first;
		const bool fresh = it->second == 0 && world::Loaded(c);
		if (Observe(c, it->second, dt)) {
			++it;
		} else {
			it = n.watched.erase(it);
			if (fresh) // un ordre en attente quand le monde a été fermé
				n.queue.insert(c);
		}
	}
	std::vector<std::pair<Cell, bool>> due;
	for (auto it = n.pending.begin(); it != n.pending.end();)
		if ((it->second.left -= dt) <= 1e-6) {
			due.emplace_back(it->first, it->second.on);
			it = n.pending.erase(it);
		} else {
			++it;
		}
	for (const auto &[c, on] : due)
		Apply(c, on);
	for (size_t i = 0; i < kBudget && !n.queue.empty(); ++i) {
		const Cell c = *n.queue.begin();
		n.queue.erase(n.queue.begin());
		if (world::Loaded(c))
			Update(c);
	}
}

} // namespace

const Part &PartOf(BlockId id) {
	auto &known = State<Parts>().known;
	const auto it = known.find(id);
	return it != known.end() ? it->second : known.emplace(id, id == kAir ? Part{} : Parse(world::Name(id))).first->second;
}

bool Solid(Cell c) {
	const BlockId id = At(c);
	if (id == kAir || PartOf(id).role == Role::Head)
		return false;
	auto &solid = State<Parts>().solid;
	const auto it = solid.find(id);
	return it != solid.end() ? it->second : solid.emplace(id, world::Opaque(c.x, c.y, c.z) || (PartOf(id).role == Role::None && content::BlockHasTag(world::Name(id), "glass"))).first->second;
}

bool Powered(Cell c) {
	return std::ranges::any_of(kFaces, [&](Cell d) { return PoweredFrom(c, c + d); });
}

void Touch(Cell c) {
	Sync();
	auto &queue = Net().queue;
	const auto add = [&](Cell n) {
		if (PartAt(n).role != Role::None || PartAt(n - Cell{0, 1, 0}).role == Role::Opening)
			queue.insert(n);
	};
	add(c);
	for (const Cell d : kFaces) {
		add(c + d);
		if (Solid(c + d)) // il a pu transmettre le courant d'un levier
			for (const Cell e : kFaces)
				add(c + d + e);
		else // une marche de fil
			for (const Cell e : {Cell{0, 1, 0}, Cell{0, -1, 0}})
				add(c + d + e);
	}
}

void Switch(Cell c, bool on) {
	const Part &p = PartAt(c);
	if (p.on == on || p.other == kAir)
		return;
	(void)world::Set(c.x, c.y, c.z, p.other, world::Param(c));
	Touch(c);
}

void Watch(Cell c) { Net().watched.try_emplace(c, 0.0); }

bool Presses(Entity e, Cell c, const Part &p) {
	const auto at = entity::FindPos(e);
	const auto body = entity::GetBody(e);
	return at && body && std::abs(at->x - c.x - 0.5) < 0.45 + body->half.x && std::abs(at->z - c.z - 0.5) < 0.45 + body->half.z && std::abs(at->y - body->half.y - c.y) < 0.3 && (p.items || (entity::Health(e) > 0 && entity::Kind(e) != "voxel:item"));
}

void Break(Cell c) {
	const std::string block = world::Get(c);
	std::string item = content::Get("block", block)["gameplay"].Str("drops");
	(void)world::Set(c, "vanilla:air");
	(void)world::Drop(item.empty() ? block : Qualify(item, "circuits"), 1, c.Center());
	Touch(c);
}

void RegisterNetwork() {
	voxel::System("circuits", Run);
	voxel::On("world_save", [](const Event &) { Save(); });
}

} // namespace circuits
