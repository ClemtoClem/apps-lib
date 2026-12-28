#include "edit.hpp"

namespace edit {

namespace {

struct Editors {
	std::map<std::string, Editor> players;
};

void ShowSelection(Entity p) {
	const Editor &s = EditorOf(p);
	const std::string id = "edit:sel:" + PlayerKey(p);
	if (!s.pos1 && !s.pos2)
		return game::ClearHighlight(id);
	game::Highlight(id, s.pos1.value_or(s.pos2.value_or(Cell{})), s.pos2.value_or(s.pos1.value_or(Cell{})), {255, 214, 60, 255});
}

struct Checked {
	Box box{};
	std::string error;
};
/// Sélection dans les limites, ou message d'erreur.
Checked CheckedSelection(Entity p, const std::string &what) {
	const auto box = Selection(p);
	if (!box)
		return {.error = i18n::Msg("plugin.edit.msg.selection.needed")};
	return {*box, TooBig(box->Size(), CopyLimits(), what)};
}

// ── Annulations ─────────────────────────────────────────────────────────────

Step TakeSnapshots(Entity p, std::span<const Box> boxes) {
	Step step;
	for (const Box &b : boxes) {
		std::string clip = std::format("edit:undo:{}:{}", PlayerKey(p), ++EditorOf(p).serial);
		structure::Copy(clip, b);
		step.push_back({std::move(clip), b});
	}
	return step;
}

void Forget(const Step &step) {
	for (const Snapshot &s : step)
		structure::Forget(s.clip);
}

/// Repose la dernière étape de `from` et garde l'état présent dans `to` ; rend le nombre de blocs changés.
int Restore(Entity p, std::vector<Step> &from, std::vector<Step> &to) {
	const Step step = std::move(from.back());
	from.pop_back();
	std::vector<Box> boxes;
	for (const Snapshot &s : step)
		boxes.push_back(s.box);
	to.push_back(TakeSnapshots(p, boxes));
	int n = 0;
	for (auto s = step.rbegin(); s != step.rend(); ++s)
		n += structure::Paste(s->clip, s->box.min);
	Forget(step);
	return n;
}

} // namespace

// ── Joueurs, réglages ───────────────────────────────────────────────────────

std::string PlayerKey(Entity p) { return NumberToString(static_cast<double>(p.bits)); }
Editor &EditorOf(Entity p) { return State<Editors>().players[PlayerKey(p)]; }
std::string Clipboard(Entity p) { return "edit:clip:" + PlayerKey(p); }

bool Allowed() { return !voxel::Setting("require_cheats").Truthy() || game::Creative() || game::Rule("commands").Truthy(); }
std::string Forbidden() { return i18n::Msg("plugin.edit.msg.forbidden"); }

int Setting(std::string_view id) { return voxel::Setting(id).AsInt(); }
Cell CopyLimits() { return {Setting("copy_max_x"), Setting("copy_max_y"), Setting("copy_max_z")}; }
Cell ShapeLimits() { return {Setting("shape_max_x"), Setting("shape_max_y"), Setting("shape_max_z")}; }

std::string SizeText(Cell s) { return std::format("{}×{}×{}", s.x, s.y, s.z); }
int Volume(Cell s) { return s.x * s.y * s.z; }

std::string TooBig(Cell size, Cell limit, const std::string &what) {
	if (size.x <= limit.x && size.y <= limit.y && size.z <= limit.z)
		return {};
	return i18n::Msg("plugin.edit.msg.too_big", what, SizeText(size), SizeText(limit));
}

std::string BlockName(std::string_view id) {
	if (id == "air" || id == kAirName)
		return std::string(kAirName);
	std::string full = Qualify(id, "vanilla");
	return !full.empty() && content::Get("block", full) ? full : std::string();
}
std::string UnknownBlock(std::string_view id) { return i18n::Msg("plugin.edit.msg.unknown_block", id); }

std::string Names(std::span<const std::string_view> ids) { return Join(std::vector<std::string>(ids.begin(), ids.end()), ", "); }

std::optional<Cell> TargetCell(Entity p) {
	const auto hit = entity::Target(p);
	return hit ? std::optional(hit->before) : std::nullopt;
}

// ── Sélection ───────────────────────────────────────────────────────────────

std::optional<Box> Selection(Entity p) {
	const Editor &s = EditorOf(p);
	if (!s.pos1 || !s.pos2)
		return std::nullopt;
	const auto [a, b] = std::pair(*s.pos1, *s.pos2);
	return Box{{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}, {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}};
}

std::string SetCorner(Entity p, int which, Cell at) {
	Editor &s = EditorOf(p);
	(which == 1 ? s.pos1 : s.pos2) = at;
	ShowSelection(p);
	if (const auto box = Selection(p))
		return i18n::Msg("plugin.edit.msg.corner.set_area", which, at.x, at.y, at.z, SizeText(box->Size()), Volume(box->Size()));
	return i18n::Msg("plugin.edit.msg.corner.set", which, at.x, at.y, at.z);
}

std::string ClearSelection(Entity p) {
	EditorOf(p).pos1.reset();
	EditorOf(p).pos2.reset();
	ShowSelection(p);
	return i18n::Msg("plugin.edit.msg.selection.cleared");
}

void Remember(Entity p, std::initializer_list<Box> boxes) {
	Editor &s = EditorOf(p);
	std::ranges::for_each(s.redo, Forget);
	s.redo.clear();
	const auto levels = static_cast<size_t>(std::max(0, Setting("undo_levels")));
	if (levels == 0)
		return;
	s.undo.push_back(TakeSnapshots(p, {boxes.begin(), boxes.size()}));
	while (s.undo.size() > levels) {
		Forget(s.undo.front());
		s.undo.erase(s.undo.begin());
	}
}

std::string Undo(Entity p) {
	Editor &s = EditorOf(p);
	return s.undo.empty() ? i18n::Msg("plugin.edit.msg.undo.empty") : i18n::Msg("plugin.edit.msg.undo.done", Restore(p, s.undo, s.redo));
}
std::string Redo(Entity p) {
	Editor &s = EditorOf(p);
	return s.redo.empty() ? i18n::Msg("plugin.edit.msg.redo.empty") : i18n::Msg("plugin.edit.msg.redo.done", Restore(p, s.redo, s.undo));
}

// ── Copier, coller, déplacer ────────────────────────────────────────────────

std::string Copy(Entity p, bool cut) {
	const auto [box, error] = CheckedSelection(p, i18n::Msg("plugin.edit.msg.area.copy"));
	if (!error.empty())
		return error;
	// Ancrage : le premier coin, posé au point de collage.
	const auto info = structure::Copy(Clipboard(p), box, *EditorOf(p).pos1);
	if (!cut)
		return i18n::Msg("plugin.edit.msg.copy.done", SizeText(info.size), info.blocks, info.containers);
	Remember(p, {box});
	world::Fill(box.min, box.max, kAirName);
	return i18n::Msg("plugin.edit.msg.cut.done", SizeText(info.size), info.blocks);
}

std::string Paste(Entity p, Cell at) {
	const std::string clip = Clipboard(p);
	const auto info = structure::Find(clip);
	if (!info)
		return i18n::Msg("plugin.edit.msg.clipboard.empty_hint");
	if (std::string error = TooBig(info->size, CopyLimits(), i18n::Msg("plugin.edit.msg.area.paste")); !error.empty())
		return error;
	Remember(p, {structure::Bounds(clip, at)});
	return i18n::Msg("plugin.edit.msg.paste.done", at.x, at.y, at.z, structure::Paste(clip, at, EditorOf(p).keepAir));
}

std::string MoveTo(Entity p, Cell at) {
	const auto [box, error] = CheckedSelection(p, i18n::Msg("plugin.edit.msg.area.move"));
	if (!error.empty())
		return error;
	Editor &s = EditorOf(p);
	const Cell by = at - *s.pos1;
	const std::string clip = "edit:move:" + PlayerKey(p);
	structure::Copy(clip, box, *s.pos1);
	Remember(p, {box, structure::Bounds(clip, at)});
	world::Fill(box.min, box.max, kAirName);
	structure::Paste(clip, at);
	structure::Forget(clip);
	s.pos1 = *s.pos1 + by; // la sélection suit la zone
	s.pos2 = *s.pos2 + by;
	ShowSelection(p);
	return i18n::Msg("plugin.edit.msg.move.done", by.x, by.y, by.z);
}

std::string RotateClipboard(Entity p, double degrees) {
	if (!structure::Exists(Clipboard(p)))
		return i18n::Msg("plugin.edit.msg.clipboard.empty");
	const int quarters = Floor(degrees / 90);
	return i18n::Msg("plugin.edit.msg.clipboard.rotated", quarters * 90, SizeText(structure::Rotate(Clipboard(p), quarters).size));
}

std::string FlipClipboard(Entity p, std::string_view axis) {
	if (!structure::Exists(Clipboard(p)))
		return i18n::Msg("plugin.edit.msg.clipboard.empty");
	if (axis != "x" && axis != "y" && axis != "z")
		return i18n::Msg("plugin.edit.msg.axis_expected");
	structure::Mirror(Clipboard(p), axis);
	return i18n::Msg("plugin.edit.msg.clipboard.flipped", axis);
}

// ── Remplir, effacer, remplacer ─────────────────────────────────────────────

std::string Fill(Entity p, std::string_view block, std::string_view mode) {
	static constexpr std::pair<std::string_view, std::string_view> kAliases[] = {{"plein", "all"}, {"creux", "hollow"}, {"murs", "walls"}, {"aretes", "outline"}, {"air", "keep"}};
	const auto [box, error] = CheckedSelection(p, i18n::Msg("plugin.edit.msg.area.fill"));
	if (!error.empty())
		return error;
	const std::string id = BlockName(block);
	if (id.empty())
		return UnknownBlock(block);
	for (const auto &[alias, name] : kAliases)
		if (mode == alias)
			mode = name;
	if (!std::ranges::contains(kFillModes, mode))
		return i18n::Msg("plugin.edit.msg.fill.unknown_mode", mode);
	Remember(p, {box});
	return i18n::Msg("plugin.edit.msg.fill.done", id, world::Fill(box.min, box.max, id, mode));
}

std::string Delete(Entity p) {
	const auto [box, error] = CheckedSelection(p, i18n::Msg("plugin.edit.msg.area.delete"));
	if (!error.empty())
		return error;
	Remember(p, {box});
	return i18n::Msg("plugin.edit.msg.delete.done", world::Fill(box.min, box.max, kAirName));
}

std::string Replace(Entity p, std::string_view from, std::string_view to) {
	const auto [box, error] = CheckedSelection(p, i18n::Msg("plugin.edit.msg.area.modify"));
	if (!error.empty())
		return error;
	const bool any = from.empty() || from == "*"; // tout bloc
	const std::string a = any ? std::string() : BlockName(from), b = BlockName(to);
	if (!any && a.empty())
		return UnknownBlock(from);
	if (b.empty())
		return UnknownBlock(to);
	Remember(p, {box});
	return i18n::Msg("plugin.edit.msg.replace.done", world::Replace(box.min, box.max, a, b), b);
}

// ── Bibliothèque ────────────────────────────────────────────────────────────

std::string SaveClipboard(Entity p, std::string_view name) {
	if (!structure::Exists(Clipboard(p)))
		return i18n::Msg("plugin.edit.msg.clipboard.empty");
	const auto r = structure::Save(Clipboard(p), name);
	return r.ok ? i18n::Msg("plugin.edit.msg.save.done", r.path) : r.error;
}

std::string SaveSelection(Entity p, std::string_view name) {
	const auto [box, error] = CheckedSelection(p, i18n::Msg("plugin.edit.msg.area.copy"));
	if (!error.empty())
		return error;
	(void)Copy(p, false);
	return SaveClipboard(p, name);
}

static std::string Ignored(const structure::Info &r) { return r.unknown.empty() ? std::string() : i18n::Msg("plugin.edit.msg.unknown_blocks_ignored", Join(r.unknown, ", ")); }

std::string LoadFile(Entity p, std::string_view file) {
	const auto r = structure::Load(file, Clipboard(p));
	return r.ok ? i18n::Msg("plugin.edit.msg.load.done", file, SizeText(r.size), r.blocks, Ignored(r)) : r.error;
}

std::string DeleteFile(std::string_view file) {
	const auto r = structure::Delete(file);
	return r.ok ? i18n::Msg("plugin.edit.msg.library.deleted", file) : r.error;
}

std::string Export(Entity p, std::string_view name, std::string_view format) {
	if (!structure::Exists(Clipboard(p)))
		return i18n::Msg("plugin.edit.msg.clipboard.empty");
	if (!std::ranges::contains(kFormats, format))
		return i18n::Msg("plugin.edit.msg.export.unknown_format", format, Names(kFormats));
	const auto r = structure::Save(Clipboard(p), std::format("{}.{}", name, format), true);
	return r.ok ? i18n::Msg("plugin.edit.msg.export.done", r.path) : r.error;
}

std::string Import(Entity p, std::string_view file, std::string_view name) {
	const auto r = structure::Load(file, Clipboard(p), true);
	if (!r.ok)
		return r.error;
	if (const auto saved = structure::Save(Clipboard(p), name); !saved.ok)
		return saved.error;
	return i18n::Msg("plugin.edit.msg.import.done", file, name, SizeText(r.size), r.blocks, Ignored(r));
}

} // namespace edit
