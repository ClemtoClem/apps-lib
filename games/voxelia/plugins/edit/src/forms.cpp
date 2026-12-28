#include "edit.hpp"

namespace edit {

namespace {

// ── Champs ──────────────────────────────────────────────────────────────────

Map Field(std::string_view id, std::string_view type, std::string label, Value def, Map more = {}) {
	more.insert({{"id", id}, {"type", type}, {"label", std::move(label)}, {"default", std::move(def)}});
	return more;
}
Map Note(std::string_view id, std::string text) { return {{"id", id}, {"type", "label"}, {"text", std::move(text)}}; }
Map Button(std::string_view id, std::string label) { return {{"id", id}, {"label", std::move(label)}}; }
Map BlockField(std::string_view id, std::string label) { return Field(id, "block", std::move(label), kDefaultBlock); }

/// Liste de choix ; `labels` : préfixe des clés i18n des libellés.
template <size_t N> Map Choice(std::string_view id, std::string label, const std::array<std::string_view, N> &options, std::string_view labels, std::string_view def) {
	List names;
	for (const std::string_view o : options)
		names.emplace_back(i18n::Msg(std::format("{}.{}", labels, o)));
	return Field(id, "choice", std::move(label), def, {{"options", List(options.begin(), options.end())}, {"labels", std::move(names)}});
}

/// Champ montré seulement pour certains choix du champ `field`.
Map VisibleIf(Map f, std::string_view field, std::initializer_list<std::string_view> values) {
	f.emplace("visible_if", Map{{"field", field}, {"in", List(values.begin(), values.end())}});
	return f;
}

// ── Remplir, remplacer, coller ──────────────────────────────────────────────

void OpenFill(Entity p) {
	const auto box = Selection(p);
	game::OpenUi(p, "form",
				 {{"id", "edit:fill"},
				  {"title", i18n::Msg("plugin.edit.form.fill.title")},
				  {"description", box ? i18n::Msg("plugin.edit.msg.selection.size", SizeText(box->Size()), Volume(box->Size())) : i18n::Msg("plugin.edit.msg.selection.needed_wand")},
				  {"submit", i18n::Msg("plugin.edit.form.fill.submit")},
				  {"fields", List{BlockField("block", i18n::Msg("plugin.edit.form.block")), Choice("mode", i18n::Msg("plugin.edit.form.fill.mode"), kFillModes, "plugin.edit.msg.fill_mode", "all")}}});
}

void OpenReplace(Entity p) {
	const auto box = Selection(p);
	if (!box)
		return game::Say(i18n::Msg("plugin.edit.msg.selection.needed_wand"));
	if (const std::string error = TooBig(box->Size(), CopyLimits(), i18n::Msg("plugin.edit.msg.area.modify")); !error.empty())
		return game::Say(error);
	List present{"*"}, labels{i18n::Msg("plugin.edit.form.replace.any")};
	const Value counts = world::Count(box->min, box->max);
	for (const auto &[id, n] : counts.Entries()) {
		present.emplace_back(id);
		labels.emplace_back(std::format("{} ({})", id, n.ToString()));
	}
	game::OpenUi(p, "form",
				 {{"id", "edit:replace"},
				  {"title", i18n::Msg("plugin.edit.form.replace.title")},
				  {"submit", i18n::Msg("plugin.edit.form.replace.submit")},
				  {"fields", List{Field("from", "choice", i18n::Msg("plugin.edit.form.replace.submit"), "*", {{"options", std::move(present)}, {"labels", std::move(labels)}}),
								  BlockField("to", i18n::Msg("plugin.edit.form.replace.to"))}}});
}

void OpenPaste(Entity p) {
	const auto info = structure::Find(Clipboard(p));
	if (!info)
		return game::Say(i18n::Msg("plugin.edit.msg.clipboard.empty_hint"));
	const std::string no = i18n::Msg("plugin.edit.form.no");
	game::OpenUi(p, "form",
				 {{"id", "edit:paste"},
				  {"title", i18n::Msg("plugin.edit.form.paste.title")},
				  {"description", i18n::Msg("plugin.edit.msg.clipboard.info", SizeText(info->size), info->blocks)},
				  {"submit", i18n::Msg("plugin.edit.form.apply")},
				  {"fields", List{Field("rotate", "choice", i18n::Msg("plugin.edit.form.paste.rotate"), "0", {{"options", List{"0", "90", "180", "270"}}, {"labels", List{no, "90°", "180°", "270°"}}}),
								  Field("mirror", "choice", i18n::Msg("plugin.edit.form.paste.mirror"), "",
										{{"options", List{"", "x", "z", "y"}},
										 {"labels", List{no, i18n::Msg("plugin.edit.form.paste.mirror.x"), i18n::Msg("plugin.edit.form.paste.mirror.z"), i18n::Msg("plugin.edit.form.paste.mirror.y")}}}),
								  Field("keep_air", "bool", i18n::Msg("plugin.edit.form.paste.keep_air"), EditorOf(p).keepAir, {{"description", i18n::Msg("plugin.edit.form.paste.keep_air.description")}})}}});
}

std::string SubmitPaste(Entity p, const Value &v) {
	EditorOf(p).keepAir = v.Flag("keep_air");
	std::string message = i18n::Msg("plugin.edit.msg.paste.options_saved");
	if (const double degrees = v.Num("rotate"); degrees != 0)
		message = RotateClipboard(p, degrees);
	if (const std::string axis = v.Str("mirror"); !axis.empty())
		message = FlipClipboard(p, axis);
	return message;
}

// ── Formes ──────────────────────────────────────────────────────────────────

List ShapeFields() {
	const Cell limit = ShapeLimits();
	auto slider = [](std::string_view id, std::string label, int max) { return Field(id, "slider", std::move(label), std::min(9, max), {{"min", 1}, {"max", max}, {"step", 1}}); };
	auto number = [](std::string_view id, std::string label, int def) { return VisibleIf(Field(id, "number", std::move(label), def), "shape", {"line"}); };
	return {Choice("shape", i18n::Msg("plugin.edit.form.shape"), kShapes, "plugin.edit.msg.shape", "sphere"),
			BlockField("block", i18n::Msg("plugin.edit.form.block")),
			VisibleIf(slider("sx", i18n::Msg("plugin.edit.form.shape.width"), limit.x), "shape",
					  {"circle", "ellipse", "rectangle", "parallelepiped", "sphere", "ellipsoid", "cylinder", "cone", "pyramid", "dome", "torus"}),
			VisibleIf(slider("sy", i18n::Msg("plugin.edit.form.shape.height"), limit.y), "shape",
					  {"ellipse", "rectangle", "parallelepiped", "ellipsoid", "cylinder", "cone", "pyramid", "dome", "torus"}),
			VisibleIf(slider("sz", i18n::Msg("plugin.edit.form.shape.depth"), limit.z), "shape", {"ellipse", "rectangle", "parallelepiped", "ellipsoid", "cylinder", "cone", "pyramid", "dome"}),
			VisibleIf(Choice("axis", i18n::Msg("plugin.edit.form.shape.orientation"), std::array<std::string_view, 3>{"y", "x", "z"}, "plugin.edit.form.shape.axis", "y"), "shape",
					  {"circle", "ellipse", "rectangle", "cylinder"}),
			number("dx", i18n::Msg("plugin.edit.form.shape.dx"), 10),
			number("dy", i18n::Msg("plugin.edit.form.shape.dy"), 0),
			number("dz", i18n::Msg("plugin.edit.form.shape.dz"), 0),
			VisibleIf(Field("hollow", "bool", i18n::Msg("plugin.edit.form.shape.hollow"), false), "shape",
					  {"circle", "ellipse", "rectangle", "parallelepiped", "sphere", "ellipsoid", "cylinder", "cone", "pyramid", "dome", "torus"})};
}

void OpenShape(Entity p) {
	const auto at = TargetCell(p);
	if (!at)
		return game::Say(i18n::Msg("plugin.edit.msg.shape.aim"));
	EditorOf(p).at = at;
	game::OpenUi(p, "form",
				 {{"id", "edit:shape"},
				  {"title", i18n::Msg("plugin.edit.form.shape.title")},
				  {"width", 680},
				  {"description", i18n::Msg("plugin.edit.form.shape.description", at->x, at->y, at->z, SizeText(ShapeLimits()))},
				  {"submit", i18n::Msg("plugin.edit.form.build")},
				  {"fields", ShapeFields()}});
}

std::string SubmitShape(Entity p, const Value &v) {
	const auto &at = EditorOf(p).at;
	if (!at)
		return i18n::Msg("plugin.edit.msg.shape.aim");
	auto length = [&](std::string_view id) { return Floor(ReadNumber(v[id], 0).value_or(0)); };
	return PlaceShape(p, *at,
					  {.kind = v.Str("shape"), .block = v.Str("block"), .axis = v.Str("axis", "y"), .size = {v.Int("sx"), v.Int("sy"), v.Int("sz")}, .to = {length("dx"), length("dy"), length("dz")},
					   .hollow = v.Flag("hollow")});
}

// ── Formules ────────────────────────────────────────────────────────────────

/// Exemples repris de mathplot, z vers le haut.
Map Example(std::string_view name) {
	auto implicit = [](std::string_view expression, std::array<int, 6> b) {
		return Map{{"kind", "implicit"}, {"expression", expression}, {"xmin", b[0]}, {"ymin", b[1]}, {"zmin", b[2]}, {"xmax", b[3]}, {"ymax", b[4]}, {"zmax", b[5]}};
	};
	if (name == "hemisphere")
		return implicit("x^2 + y^2 + (z-10)^2 - 20^2", {-20, -20, 10, 20, 20, 30});
	if (name == "solid_hemisphere")
		return implicit("x^2 + y^2 + (z-10)^2 <= 20^2", {-20, -20, 10, 20, 20, 30});
	if (name == "tunnel")
		return implicit("x^2 + y^2 <= 20^2 and x^2 + z^2 >= 10^2", {-20, -20, 0, 20, 20, 20});
	if (name == "saddle")
		return implicit("z - (x^2 - y^2)/20", {-15, -15, -12, 15, 15, 12});
	if (name == "helix")
		return {{"kind", "curve"}, {"x", "10cos(t)"}, {"y", "10sin(t)"}, {"z", "1.5t"}, {"umin", "0"}, {"umax", "6pi"}, {"un", "200"}};
	if (name == "torus")
		return {{"kind", "surface"}, {"x", "(12 + 4cos(v)) cos(u)"}, {"y", "(12 + 4cos(v)) sin(u)"}, {"z", "4sin(v) + 4"}, {"umin", "0"}, {"umax", "2pi"}, {"un", "96"},
				{"vmin", "0"},		 {"vmax", "2pi"},				 {"vn", "48"}};
	if (name == "ball")
		return {{"kind", "solid"}, {"x", "w sin(v) cos(u)"}, {"y", "w sin(v) sin(u)"}, {"z", "w cos(v) + 8"}, {"umin", "0"}, {"umax", "2pi"}, {"un", "60"},
				{"vmin", "0"},	   {"vmax", "pi"},			 {"vn", "30"},			   {"wmin", "0"},		   {"wmax", "8"},  {"wn", "12"}};
	return {};
}

List FormulaFields(const Value &example, std::string_view chosen) {
	auto text = [&](std::string_view id, std::string label, std::string_view def, std::initializer_list<std::string_view> kinds, std::string description = {}) {
		Map more;
		if (!description.empty())
			more.emplace("description", std::move(description));
		return VisibleIf(Field(id, "text", std::move(label), example.Str(id, def), std::move(more)), "kind", kinds);
	};
	List fields{Choice("kind", i18n::Msg("plugin.edit.form.formula.type"), kPlotKinds, "plugin.edit.msg.plot", example.Str("kind", "implicit")),
				text("expression", "f(x, y, z)", "x^2 + y^2 + z^2 <= 10^2", {"implicit"}, i18n::Msg("plugin.edit.form.formula.expression.description"))};
	for (const std::string axis : {"x", "y", "z"}) {
		fields.emplace_back(text(axis + "min", axis + " min", "-10", {"implicit"}));
		fields.emplace_back(text(axis + "max", axis + " max", "10", {"implicit"}));
	}
	fields.emplace_back(text("x", "x(u, v, w)", "10cos(t)", {"curve", "surface", "solid"}, i18n::Msg("plugin.edit.form.formula.x.description")));
	fields.emplace_back(text("y", "y(u, v, w)", "10sin(t)", {"curve", "surface", "solid"}));
	fields.emplace_back(text("z", "z(u, v, w)", "t", {"curve", "surface", "solid"}));
	fields.emplace_back(text("umin", i18n::Msg("plugin.edit.form.formula.u_from"), "0", {"curve", "surface", "solid"}));
	fields.emplace_back(text("umax", i18n::Msg("plugin.edit.form.formula.u_to"), "4pi", {"curve", "surface", "solid"}));
	fields.emplace_back(text("un", i18n::Msg("plugin.edit.form.formula.u_points"), "120", {"curve", "surface", "solid"}));
	fields.emplace_back(text("vmin", i18n::Msg("plugin.edit.form.formula.v_from"), "0", {"surface", "solid"}));
	fields.emplace_back(text("vmax", i18n::Msg("plugin.edit.form.formula.v_to"), "1", {"surface", "solid"}));
	fields.emplace_back(text("vn", i18n::Msg("plugin.edit.form.formula.v_points"), "32", {"surface", "solid"}));
	fields.emplace_back(text("wmin", i18n::Msg("plugin.edit.form.formula.w_from"), "0", {"solid"}));
	fields.emplace_back(text("wmax", i18n::Msg("plugin.edit.form.formula.w_to"), "1", {"solid"}));
	fields.emplace_back(text("wn", i18n::Msg("plugin.edit.form.formula.w_points"), "8", {"solid"}));
	fields.emplace_back(Field("scale", "text", i18n::Msg("plugin.edit.form.formula.scale"), "1"));
	fields.emplace_back(Field("z_up", "bool", i18n::Msg("plugin.edit.form.formula.z_up"), true, {{"description", i18n::Msg("plugin.edit.form.formula.z_up.description")}}));
	fields.emplace_back(Field("hollow", "bool", i18n::Msg("plugin.edit.form.formula.hollow"), false));
	fields.emplace_back(BlockField("block", i18n::Msg("plugin.edit.form.block")));
	fields.emplace_back(Note("note", i18n::Msg("plugin.edit.form.formula.note", SizeText(ShapeLimits()))));
	fields.emplace_back(Choice("example", i18n::Msg("plugin.edit.form.formula.example"), kExamples, "plugin.edit.msg.example", chosen));
	return fields;
}

void OpenFormula(Entity p, std::string_view example = {}) {
	Editor &s = EditorOf(p);
	if (const auto at = TargetCell(p))
		s.at = at;
	if (!s.at)
		return game::Say(i18n::Msg("plugin.edit.msg.formula.aim"));
	game::OpenUi(p, "form",
				 {{"id", "edit:formula"},
				  {"title", i18n::Msg("plugin.edit.form.formula.title")},
				  {"width", 760},
				  {"submit", i18n::Msg("plugin.edit.form.build")},
				  {"description", i18n::Msg("plugin.edit.form.formula.description")},
				  {"fields", FormulaFields(Example(example), example.empty() ? kExamples.front() : example)},
				  {"buttons", List{Button("example", i18n::Msg("plugin.edit.form.formula.load_example"))}}});
}

std::string SubmitFormula(Entity p, const Value &v) {
	if (v.Str("_button") == "example") {
		OpenFormula(p, v.Str("example"));
		return {};
	}
	const auto &at = EditorOf(p).at;
	return at ? PlaceFormula(p, *at, v) : i18n::Msg("plugin.edit.msg.formula.aim");
}

// ── Bibliothèque ────────────────────────────────────────────────────────────

void OpenLibrary(Entity p) {
	const auto files = structure::Files(), shared = structure::Files(true);
	const auto info = structure::Find(Clipboard(p));
	auto list = [](std::string_view id, std::string label, const std::vector<std::string> &names) { return Field(id, "choice", std::move(label), names.front(), {{"options", ToList(names)}}); };
	List formats, labels{i18n::Msg("plugin.edit.msg.format.vxs"), i18n::Msg("plugin.edit.msg.format.json"), i18n::Msg("plugin.edit.msg.format.worldedit"), i18n::Msg("plugin.edit.msg.format.schematic")};
	formats.assign(kFormats.begin(), kFormats.end());
	List fields{Field("name", "text", i18n::Msg("plugin.edit.form.library.name"), i18n::Tr("plugin.edit.form.library.name.default"), {{"description", i18n::Msg("plugin.edit.form.library.name.description")}}),
				Field("format", "choice", i18n::Msg("plugin.edit.form.library.format"), kFormats.front(), {{"options", std::move(formats)}, {"labels", std::move(labels)}}),
				files.empty() ? Note("nofile", i18n::Msg("plugin.edit.form.library.world_empty")) : list("file", i18n::Msg("plugin.edit.form.library.world"), files),
				shared.empty() ? Note("noshared", i18n::Msg("plugin.edit.msg.shared.empty", structure::Directory(true))) : list("shared", i18n::Msg("plugin.edit.form.library.shared"), shared)};
	const std::string clipboard = info ? i18n::Msg("plugin.edit.msg.clipboard.info", SizeText(info->size), info->blocks) : i18n::Msg("plugin.edit.msg.clipboard.empty");
	game::OpenUi(p, "form",
				 {{"id", "edit:library"},
				  {"title", i18n::Msg("plugin.edit.form.library.title")},
				  {"width", 700},
				  {"submit", ""},
				  {"description", i18n::Msg("plugin.edit.form.library.description", clipboard, structure::Directory())},
				  {"fields", std::move(fields)},
				  {"buttons", List{Button("save_selection", i18n::Msg("plugin.edit.form.library.save_selection")), Button("save", i18n::Msg("plugin.edit.form.library.save_clipboard")),
								   Button("load", i18n::Msg("plugin.edit.form.library.load")), Button("delete", i18n::Msg("plugin.edit.form.library.delete")),
								   Button("export", i18n::Msg("plugin.edit.form.library.export")), Button("import", i18n::Msg("plugin.edit.form.library.import"))}}});
}

std::string SubmitLibrary(Entity p, const Value &v) {
	const std::string button = v.Str("_button"), name = v.Str("name"), file = v.Str("file"), shared = v.Str("shared");
	if (button == "save_selection")
		return SaveSelection(p, name);
	if (button == "save")
		return SaveClipboard(p, name);
	if (button == "export")
		return Export(p, name, v.Str("format"));
	if (button == "import")
		return shared.empty() ? i18n::Msg("plugin.edit.msg.shared.none") : Import(p, shared, name);
	if (button != "load" && button != "delete")
		return {};
	if (file.empty())
		return i18n::Msg("plugin.edit.msg.library.none");
	return button == "load" ? LoadFile(p, file) : DeleteFile(file);
}

std::string Submit(Entity p, std::string_view form, const Value &v) {
	if (form == "edit:fill")
		return Fill(p, v.Str("block"), v.Str("mode"));
	if (form == "edit:replace")
		return Replace(p, v.Str("from"), v.Str("to"));
	if (form == "edit:paste")
		return SubmitPaste(p, v);
	if (form == "edit:shape")
		return SubmitShape(p, v);
	if (form == "edit:formula")
		return SubmitFormula(p, v);
	return form == "edit:library" ? SubmitLibrary(p, v) : std::string();
}

} // namespace

void OpenForm(Entity p, std::string_view form) {
	if (form == "fill")
		OpenFill(p);
	else if (form == "replace")
		OpenReplace(p);
	else if (form == "paste")
		OpenPaste(p);
	else if (form == "shape")
		OpenShape(p);
	else if (form == "formula")
		OpenFormula(p);
	else if (form == "library")
		OpenLibrary(p);
}

void RegisterForms() {
	voxel::On("form_submit", [](const Event &ev) {
		const std::string form = ev.Str("form");
		if (!form.starts_with("edit:"))
			return;
		if (const std::string message = Allowed() ? Submit(ev.Ent("player"), form, ev["v"]) : Forbidden(); !message.empty())
			game::Say(message);
	});
}

} // namespace edit
