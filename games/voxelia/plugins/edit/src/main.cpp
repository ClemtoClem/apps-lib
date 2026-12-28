// Plugin « edit » : outils (clic droit ; accroupi : action secondaire), aperçu du collage et commande /edit.
#include "edit.hpp"

namespace edit {

namespace {

constexpr std::string_view kToolPrefix = "edit:tool_";
constexpr std::array<std::string_view, 11> kTools{"wand", "copy", "paste", "move", "fill", "delete", "replace", "undo", "shape", "formula", "library"};

/// Utilise un outil ; `hit` : bloc visé.
std::string UseTool(Entity p, std::string_view item, const std::optional<world::Hit> &hit) {
	if (!Allowed())
		return Forbidden();
	const std::string_view tool = item.substr(kToolPrefix.size());
	const bool sneak = entity::Sneaking(p);
	Editor &s = EditorOf(p);
	if (tool == "wand") {
		if (sneak)
			return ClearSelection(p);
		if (!hit)
			return i18n::Msg("plugin.edit.msg.aim.corner");
		if (s.pos1 && !s.pos2)
			return SetCorner(p, 2, hit->block);
		s.pos2.reset(); // nouvelle zone
		return SetCorner(p, 1, hit->block);
	}
	if (tool == "copy")
		return Copy(p, sneak);
	if (tool == "paste" && !sneak)
		return hit ? Paste(p, hit->before) : i18n::Msg("plugin.edit.msg.aim.paste");
	if (tool == "move")
		return hit ? MoveTo(p, hit->before) : i18n::Msg("plugin.edit.msg.aim.move");
	if (tool == "delete")
		return Delete(p);
	if (tool == "undo")
		return sneak ? Redo(p) : Undo(p);
	OpenForm(p, tool);
	return {};
}

/// Clic droit : un outil prend le clic (pas de porte ouverte, de bloc posé…).
bool Click(Entity p, const std::string &item, const std::optional<world::Hit> &hit) {
	if (!item.starts_with(kToolPrefix))
		return true;
	if (const std::string message = UseTool(p, item, hit); !message.empty())
		game::Say(message);
	return false;
}

/// Boîte où arriverait le presse-papiers.
void Preview(double) {
	for (const Entity p : entity::Players()) {
		const std::string id = "edit:preview:" + PlayerKey(p);
		if (entity::Held(p) == "edit:tool_paste" && voxel::Setting("preview").Truthy() && structure::Exists(Clipboard(p)))
			if (const auto at = TargetCell(p)) {
				const Box b = structure::Bounds(Clipboard(p), *at);
				game::Highlight(id, b.min, b.max, {90, 200, 255, 255});
				continue;
			}
		game::ClearHighlight(id);
	}
}

// ── /edit ───────────────────────────────────────────────────────────────────

/// Commande en cours : joueur et mots après l'action.
struct Call {
	Entity p;
	Args args;
	[[nodiscard]] bool Has(size_t i) const { return i < args.size(); }
	[[nodiscard]] std::string Word(size_t i, std::string_view def = {}) const { return Has(i) ? args[i] : std::string(def); }
	[[nodiscard]] int Int(size_t i) const { return Has(i) ? Floor(ToNumber(args[i]).value_or(0)) : 0; }
	/// Coordonnées écrites, sinon bloc visé, sinon pieds du joueur.
	[[nodiscard]] Cell Point() const {
		if (Has(2))
			return {Int(0), Int(1), Int(2)};
		if (const auto hit = entity::Target(p))
			return hit->block;
		const Vec3 at = entity::Pos(p);
		return {at.X(), at.Y(), at.Z()};
	}
};

std::string Help() { return i18n::Msg("plugin.edit.msg.help", Names(kShapes)); }

std::string GiveTools(const Call &c) {
	for (const std::string_view tool : kTools)
		entity::Give(c.p, std::string(kToolPrefix) + std::string(tool));
	return i18n::Msg("plugin.edit.msg.tools_given");
}

std::string DescribeSelection(const Call &c) {
	const auto b = Selection(c.p);
	if (!b)
		return i18n::Msg("plugin.edit.msg.selection.none");
	return i18n::Msg("plugin.edit.msg.selection.info", b->min.x, b->min.y, b->min.z, b->max.x, b->max.y, b->max.z, SizeText(b->Size()));
}

std::string PasteCommand(const Call &c) {
	const auto at = TargetCell(c.p);
	if (!at)
		return i18n::Msg("plugin.edit.msg.aim.paste");
	if (c.Has(0))
		(void)RotateClipboard(c.p, c.Int(0));
	return Paste(c.p, *at);
}

std::string MoveCommand(const Call &c) {
	if (!Selection(c.p) || !c.Has(2))
		return i18n::Msg("plugin.edit.command.edit.usage.move");
	return MoveTo(c.p, *EditorOf(c.p).pos1 + Cell{c.Int(0), c.Int(1), c.Int(2)});
}

/// /edit shape <forme> <bloc> <x> [y] [z] [creuse]
std::string ShapeCommand(const Call &c) {
	if (!c.Has(2))
		return i18n::Msg("plugin.edit.command.edit.usage.shape", Names(kShapes));
	const auto at = TargetCell(c.p);
	if (!at)
		return i18n::Msg("plugin.edit.msg.aim.build");
	std::vector<int> sizes;
	Shape shape{.kind = c.Word(0), .block = c.Word(1)};
	for (size_t i = 2; i < c.args.size() && i < 6; ++i)
		if (c.args[i] == "creuse" || c.args[i] == "hollow")
			shape.hollow = true;
		else
			sizes.push_back(c.Int(i));
	if (sizes.empty())
		return i18n::Msg("plugin.edit.command.edit.usage.shape", Names(kShapes));
	auto size = [&](size_t i, int def) { return i < sizes.size() ? sizes[i] : def; };
	const int x = sizes[0];
	shape.size = {x, size(1, x), size(2, x)};
	shape.to = sizes.size() < 3 ? Cell{x, 0, 0} : shape.size;
	return PlaceShape(c.p, *at, shape);
}

/// /edit plot <bloc> <relation en x, y, z>, sur toute la taille permise
std::string PlotCommand(const Call &c) {
	if (!c.Has(1))
		return i18n::Msg("plugin.edit.command.edit.usage.plot");
	const auto at = TargetCell(c.p);
	if (!at)
		return i18n::Msg("plugin.edit.msg.aim.origin");
	const Cell limit = ShapeLimits(), half{(limit.x - 1) / 2, (limit.z - 1) / 2, (limit.y - 1) / 2}; // z vers le haut
	return PlaceFormula(c.p, *at,
						Map{{"kind", "implicit"}, {"expression", Join(std::span(c.args).subspan(1), " ")}, {"block", c.Word(0)}, {"z_up", true}, {"hollow", false}, {"scale", 1},
							{"xmin", -half.x},	  {"xmax", half.x}, {"ymin", -half.y}, {"ymax", half.y}, {"zmin", -half.z}, {"zmax", half.z}});
}

std::string ListFiles(bool shared) {
	const auto files = structure::Files(shared);
	const std::string names = Join(files, ", "), directory = structure::Directory(shared);
	if (shared)
		return files.empty() ? i18n::Msg("plugin.edit.msg.shared.none_in", directory) : i18n::Msg("plugin.edit.msg.shared.list", names);
	return files.empty() ? i18n::Msg("plugin.edit.msg.library.none_in", directory) : i18n::Msg("plugin.edit.msg.library.list", names);
}

struct Action {
	std::string_view name;
	size_t words;			///< mots attendus ; `usage` est rendu s'il en manque
	std::string_view usage; ///< clé i18n, ou texte
	std::string (*run)(const Call &);
};

constexpr Action kActions[] = {
	{"tools", 0, "", GiveTools},
	{"pos1", 0, "", [](const Call &c) { return SetCorner(c.p, 1, c.Point()); }},
	{"pos2", 0, "", [](const Call &c) { return SetCorner(c.p, 2, c.Point()); }},
	{"clear", 0, "", [](const Call &c) { return ClearSelection(c.p); }},
	{"sel", 0, "", DescribeSelection},
	{"copy", 0, "", [](const Call &c) { return Copy(c.p, false); }},
	{"cut", 0, "", [](const Call &c) { return Copy(c.p, true); }},
	{"paste", 0, "", PasteCommand},
	{"move", 0, "", MoveCommand},
	{"rotate", 1, "/edit rotate <90|180|270>", [](const Call &c) { return RotateClipboard(c.p, c.Int(0)); }},
	{"flip", 1, "/edit flip <x|y|z>", [](const Call &c) { return FlipClipboard(c.p, c.Word(0)); }},
	{"fill", 1, "plugin.edit.command.edit.usage.fill", [](const Call &c) { return Fill(c.p, c.Word(0), c.Word(1, "all")); }},
	{"delete", 0, "", [](const Call &c) { return Delete(c.p); }},
	{"replace", 2, "plugin.edit.command.edit.usage.replace", [](const Call &c) { return Replace(c.p, c.Word(0), c.Word(1)); }},
	{"undo", 0, "", [](const Call &c) { return Undo(c.p); }},
	{"redo", 0, "", [](const Call &c) { return Redo(c.p); }},
	{"shape", 0, "", ShapeCommand},
	{"plot", 0, "", PlotCommand},
	{"save", 1, "plugin.edit.command.edit.usage.save",
	 [](const Call &c) { return Selection(c.p) && !structure::Exists(Clipboard(c.p)) ? SaveSelection(c.p, c.Word(0)) : SaveClipboard(c.p, c.Word(0)); }},
	{"load", 1, "plugin.edit.command.edit.usage.load", [](const Call &c) { return LoadFile(c.p, c.Word(0)); }},
	{"list", 0, "", [](const Call &) { return ListFiles(false); }},
	{"shared", 0, "", [](const Call &) { return ListFiles(true); }},
	{"remove", 1, "plugin.edit.command.edit.usage.remove", [](const Call &c) { return DeleteFile(c.Word(0)); }},
	{"export", 1, "plugin.edit.command.edit.usage.export", [](const Call &c) { return Export(c.p, c.Word(0), c.Word(1, kFormats.front())); }},
	{"import", 1, "plugin.edit.command.edit.usage.import", [](const Call &c) { return Import(c.p, c.Word(0), c.Word(1, Split(c.Word(0), '.').front())); }},
	{"form", 0, "",
	 [](const Call &c) {
		 OpenForm(c.p, c.Word(0, "shape"));
		 return std::string();
	 }},
	{"limits", 0, "", [](const Call &) { return i18n::Msg("plugin.edit.msg.limits", SizeText(CopyLimits()), SizeText(ShapeLimits()), Setting("undo_levels")); }},
};

std::string Command(Entity sender, const Args &args) {
	if (args.empty() || args[0] == "help")
		return Help();
	if (!Allowed())
		return Forbidden();
	const auto action = std::ranges::find(kActions, args[0], &Action::name);
	if (action == std::end(kActions))
		return i18n::Msg("plugin.edit.msg.unknown_action", args[0], Help());
	const Call call{sender, {args.begin() + 1, args.end()}};
	if (call.args.size() < action->words)
		return action->usage.starts_with('/') ? std::string(action->usage) : i18n::Msg(action->usage);
	return action->run(call);
}

void Init() {
	voxel::On("block_use", [](const Event &ev) {
		const Entity actor = ev.Ent("actor");
		return Click(actor, entity::Held(actor), entity::Target(actor));
	});
	voxel::On("item_use", [](const Event &ev) { return Click(ev.Ent("actor"), ev.Str("item"), std::nullopt); });
	voxel::System("edit_preview", Preview);
	RegisterForms();
	voxel::Command("edit", i18n::Msg("plugin.edit.command.edit.usage"), i18n::Msg("plugin.edit.command.edit.description"), {.roles = "creative", .cheat = true}, Command);
}

} // namespace

} // namespace edit

VOXELIA_PLUGIN(edit::Init)
