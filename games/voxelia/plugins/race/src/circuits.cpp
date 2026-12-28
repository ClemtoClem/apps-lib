// Circuits du monde : celui du générateur et ceux que les joueurs tracent (/circuit).
#include "race.hpp"

namespace race {

namespace {

constexpr std::string_view kStore = "race:circuits";

/// Circuit en cours de tracé, par joueur.
struct Drafts {
	std::map<std::string, Circuit> byPlayer;
};

Value ToValue(const Circuit &c) {
	List gates;
	for (const Gate &g : c.gates)
		gates.emplace_back(List{g.at.x, g.at.y, g.at.z, g.radius});
	return Map{{"id", c.id}, {"title", c.title}, {"yaw", c.yaw}, {"gates", std::move(gates)}};
}

Circuit FromValue(const Value &v) {
	Circuit c{.id = v.Str("id"), .title = v.Str("title"), .yaw = v.Num("yaw")};
	for (const Value &g : v["gates"].Items())
		if (const auto n = g.Items(); n.size() >= 4)
			c.gates.push_back({{n[0].AsNumber(), n[1].AsNumber(), n[2].AsNumber()}, n[3].AsNumber()});
	return c;
}

std::vector<Circuit> Saved() {
	std::vector<Circuit> out;
	const Value saved = world::Data(kStore);
	for (const Value &v : saved.Items())
		out.push_back(FromValue(v));
	return out;
}

void Save(const std::vector<Circuit> &circuits) {
	List list;
	for (const Circuit &c : circuits)
		list.push_back(ToValue(c));
	world::SetData(kStore, std::move(list));
}

void ShowGate(std::string_view circuit, size_t index, const Gate &g) {
	const Cell c{g.at.X(), g.at.Y(), g.at.Z()}, r{Floor(g.radius), 0, Floor(g.radius)};
	game::Highlight(std::format("race:{}:{}", circuit, index), c - r, c + r + Cell{0, 3, 0}, {255, 190, 60, 255});
}

void HideGates(const Circuit &c) {
	for (size_t i = 0; i < c.gates.size(); ++i)
		game::ClearHighlight(std::format("race:{}:{}", c.id, i));
}

std::string Create(Entity p, const Args &args) {
	if (args.size() < 2)
		return i18n::Msg("plugin.race.msg.edit.name");
	if (FindCircuit(args[1]))
		return i18n::Msg("plugin.race.msg.edit.exists");
	State<Drafts>().byPlayer[entity::PlayerName(p)] = {.id = args[1], .title = Join(std::span(args).subspan(1), " ")};
	return i18n::Msg("plugin.race.msg.edit.started", args[1]);
}

std::string AddGate(Entity p, Circuit &draft, const Args &args) {
	if (draft.gates.empty()) {
		const Vec3 f = entity::Forward(p);
		draft.yaw = std::atan2(f.x, -f.z);
	}
	const double radius = args.size() > 1 ? ToNumber(args[1]).value_or(5) : 5;
	draft.gates.push_back({entity::Pos(p) - Vec3{0, 0.9, 0}, std::clamp(radius, 2.0, 16.0)});
	ShowGate(draft.id, draft.gates.size() - 1, draft.gates.back());
	return i18n::Msg("plugin.race.msg.edit.gate", draft.gates.size());
}

std::string Edit(Entity p, const Args &args) {
	const std::string action = args.empty() ? "" : args[0];
	if (action == "create")
		return Create(p, args);
	if (action == "delete" && args.size() > 1) {
		std::vector<Circuit> all = Saved();
		if (!std::erase_if(all, [&](const Circuit &c) { return c.id == args[1]; }))
			return i18n::Msg("plugin.race.msg.unknown", args[1], "—");
		Save(all);
		return i18n::Msg("plugin.race.msg.edit.deleted", args[1]);
	}
	auto &drafts = State<Drafts>().byPlayer;
	const auto it = drafts.find(entity::PlayerName(p));
	if (action != "gate" && action != "done" && action != "cancel")
		return i18n::Msg("plugin.race.command.circuit.usage");
	if (it == drafts.end())
		return i18n::Msg("plugin.race.msg.edit.none");
	if (action == "gate")
		return AddGate(p, it->second, args);
	const bool save = action == "done";
	if (save && it->second.gates.size() < 3)
		return i18n::Msg("plugin.race.msg.edit.few");
	const Circuit done = drafts.extract(it).mapped();
	HideGates(done);
	if (!save)
		return i18n::Msg("plugin.race.msg.edit.cancelled");
	std::vector<Circuit> all = Saved();
	all.push_back(done);
	Save(all);
	return i18n::Msg("plugin.race.msg.edit.saved", done.title, done.gates.size(), done.id);
}

} // namespace

std::vector<Circuit> Circuits() {
	std::vector<Circuit> out = Saved();
	if (world::Generator() == "race:circuit" && world::Dimension() == world::DefaultDimension())
		out.insert(out.begin(), BuiltInCircuit());
	return out;
}

std::optional<Circuit> FindCircuit(std::string_view id) {
	for (Circuit &c : Circuits())
		if (id.empty() || c.id == id)
			return std::move(c);
	return std::nullopt;
}

void RegisterCircuits() {
	voxel::Command("circuit", i18n::Msg("plugin.race.command.circuit.usage"), i18n::Msg("plugin.race.command.circuit.description"), {.roles = "creative"}, Edit);
}

} // namespace race
