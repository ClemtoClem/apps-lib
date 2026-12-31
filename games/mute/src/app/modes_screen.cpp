// Écran « Modes de difficulté » : liste des modes, graphiques en toile d'araignée, paramètres.
#include <algorithm>
#include <cmath>
#include <format>

#include <ui/radar.hpp>
#include <ui/tool_style.hpp>

#include "mute/app/style.hpp"
#include "screen_parts.hpp"

namespace mute {

using namespace parts;

namespace {

constexpr int kSubjects = 1 + int(kSpecies); ///< le robot, puis chaque espèce

std::string SubjectName(int subject) { return subject == 0 ? T("mute.modes.robot") : T(Key("mute.species.", SpeciesDef(Species(subject - 1)).id)); }
std::string AxisId(int subject, size_t axis) {
	return subject == 0 ? Key("mute.robot.", ScaleOf(RobotTrait(axis)).id) : Key("mute.trait.", ScaleOf(MonsterTrait(axis)).id);
}
float *ScoreOf(CustomMode &mode, int subject, size_t axis) {
	return subject == 0 ? &mode.rules.robot[axis] : &mode.rules.monsters[size_t(subject - 1)][axis];
}
size_t Axes(int subject) { return subject == 0 ? kRobotTraits : kMonsterTraits; }

/// Grandeur réelle d'un axe, telle qu'on la rencontre en jeu, ratios compris : « 4,1 m/s ».
std::string Reading(const Rules &rules, int subject, size_t axis) {
	const auto number = [](float v, int decimals) { return std::format("{:.{}f}", double(v), decimals); };
	const std::string unit = AxisId(subject, axis) + ".unit";
	if (subject == 0) {
		const RobotTrait trait = RobotTrait(axis);
		return i18n::Fmt(unit, number(rules.Of(trait), trait == RobotTrait::Speed || trait == RobotTrait::Strength || trait == RobotTrait::Endurance ? 1 : 0));
	}
	const SpeciesDefinition d = rules.Tuned(Species(subject - 1));
	switch (MonsterTrait(axis)) {
	case MonsterTrait::Speed: return i18n::Fmt(unit, number(d.chaseSpeed, 1));
	case MonsterTrait::Hearing: return d.hearingDb > 200.f ? T("mute.trait.hearing.none") : i18n::Fmt(unit, number(d.hearingDb, 0));
	case MonsterTrait::Light: return d.lightRange < 0.5f ? T("mute.trait.light.none") : i18n::Fmt(d.fearsLight ? "mute.trait.light.fear" : "mute.trait.light.unit", number(d.lightRange, 0));
	case MonsterTrait::Motion: return d.sight < 0.5f ? T("mute.trait.motion.none") : i18n::Fmt(unit, number(d.sight, 0));
	case MonsterTrait::Reaction: return i18n::Fmt(unit, number(d.alert, 2));
	case MonsterTrait::Strength: return i18n::Fmt(unit, number(d.damage, 0));
	case MonsterTrait::Count: break;
	}
	return {};
}

// ── Liste ────────────────────────────────────────────────────────────────────

WidgetBuilder ModeEntry(Shell &s, int index, std::string_view name) {
	const std::string id = index == ModeEditor::kDraft ? "mode.draft" : index == ModeEditor::kHost ? "mode.host" : std::format("mode.{}", index);
	WidgetBuilder row = ui::Row().Id(id).Class("pick").Gap(8.f).Height(34.f).Shrink(0.f).Padding(math::Sides{12.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center)
							.Cursor(sdl3::SystemCursor::POINTER).OnClick([&s, index] { s.Do(Kind::PickMode, index); })
							.Child(ui::Text(name).Ellipsis().Grow().MinWidth(0.f).PassThrough());
	if (index == s.modes.Chosen())
		row.Class("selected").Child(ui::Text("•").Class("amber").PassThrough().BindShown([&s] { return s.modes.Dirty(); }));
	return row;
}

WidgetBuilder ModeList(Shell &s) {
	WidgetBuilder list = ui::Scroll().Id("modes").Grow().MinHeight(0.f).Gap(2.f);
	list.Child(Heading("mute.modes.builtin"));
	for (int i = 0; i < kPresets; ++i)
		list.Child(ModeEntry(s, i, Key("mute.difficulty.", DifficultyName(Difficulty(i)))));
	list.Children({ui::Box().Height(8.f).Shrink(0.f), Heading("mute.modes.mine")});
	const std::vector<CustomMode> &all = s.modes.library.All();
	for (size_t i = 0; i < all.size(); ++i)
		list.Child(ModeEntry(s, kPresets + int(i), all[i].name));
	if (s.modes.Chosen() == ModeEditor::kDraft)
		list.Child(ModeEntry(s, ModeEditor::kDraft, s.modes.draft.name));
	else if (all.empty())
		list.Child(Dim("mute.modes.empty").WordWrap().Margin(math::Sides{12.f, 4.f, 6.f, 4.f}));
	if (s.modes.Chosen() == ModeEditor::kHost)
		list.Children({ui::Box().Height(8.f).Shrink(0.f), Heading("mute.modes.host"), ModeEntry(s, ModeEditor::kHost, s.modes.draft.name.empty() ? T("mute.difficulty.custom") : s.modes.draft.name)});
	return ui::Column().Class("plate").Width(216.f).Shrink(0.f).Padding(10.f).Gap(8.f).Children({
		std::move(list),
		ui::Button("mute.modes.new").Icon(ui::icons::Codepoint(MI::ADD)).Id("mode.new").OnClick([&s] { s.Do(Kind::NewMode); }),
	});
}

// ── Graphiques ───────────────────────────────────────────────────────────────

/// Graphique d'un sujet : notes du mode, et contour ambre des notes en jeu si les ratios les changent.
ui::RadarChartOptions Chart(Shell &s, int subject) {
	ui::RadarChartOptions o;
	o.axes = Axes(subject);
	o.font = sdl3::CanvasFont::Mono;
	o.series.push_back({.get = [&s, subject](size_t i) { return *ScoreOf(s.modes.draft, subject, i); }, .color = style::kAccent});
	if (subject > 0)
		o.series.push_back({.get = [&s, subject](size_t i) { return s.modes.draft.rules.Effective(Species(subject - 1))[i]; }, .color = style::kAmber, .filled = false});
	return o;
}

WidgetBuilder Gallery(Shell &s) {
	WidgetBuilder row = ui::Row().Gap(4.f).Shrink(0.f);
	for (int i = 0; i < kSubjects; ++i) {
		WidgetBuilder tile = ui::Column().Id(std::format("subject.{}", i)).Class("tile").Width(1.f).Grow().MinWidth(0.f).Height(84.f).Padding(math::Sides{4.f, 5.f, 4.f, 4.f}).Gap(3.f).AlignItems(ui::Align::Center)
								 .Cursor(sdl3::SystemCursor::POINTER).OnClick([&s, i] { s.modes.subject = i; })
								 .Children({ui::RadarChart(Chart(s, i)).Width(54.f).Height(54.f).Shrink(0.f).PassThrough(), ui::Text(SubjectName(i)).FontSize(11.f).Ellipsis().MinWidth(0.f).PassThrough()});
		if (i == s.modes.subject)
			tile.Class("selected");
		row.Child(std::move(tile));
	}
	return row;
}

WidgetBuilder ScoreSlider(Shell &s, int subject, size_t axis, bool editable) {
	const std::string id = AxisId(subject, axis);
	WidgetBuilder line = ui::Column().Gap(3.f).Shrink(0.f).Children({
		ui::Row().Gap(8.f).Children({ui::Text(id).FontSize(13.f).Tooltip(id + ".text"), ui::Spacer(), Dim("").BindText([&s, subject, axis] { return Reading(s.modes.draft.rules, subject, axis); })}),
	});
	line.Child(ui::Slider(0.f, 100.f).Id(std::format("score.{}", axis)).Step(1.f).ShowValue(0, "").Disabled(!editable).BindValue([&s, subject, axis] { return *ScoreOf(s.modes.draft, subject, axis); }, [&s, subject, axis](float v) {
		*ScoreOf(s.modes.draft, subject, axis) = std::round(v);
	}));
	return line;
}

WidgetBuilder Charts(Shell &s) {
	const int subject = std::clamp(s.modes.subject, 0, kSubjects - 1);
	const bool editable = s.modes.Editable();
	ui::RadarChartOptions o = Chart(s, subject);
	WidgetBuilder sliders = ui::Scroll().Id("scores").Width(286.f).Shrink(0.f).Gap(8.f);
	for (size_t i = 0; i < Axes(subject); ++i) {
		o.labels.push_back(T(AxisId(subject, i)));
		sliders.Child(ScoreSlider(s, subject, i, editable));
	}
	o.value = [&s, subject](size_t i) { return Reading(s.modes.draft.rules, subject, i); };
	if (editable) {
		o.onChange = [&s, subject](size_t i, float v) { *ScoreOf(s.modes.draft, subject, i) = v; };
		o.onReset = [&s, subject](size_t i) { *ScoreOf(s.modes.draft, subject, i) = subject == 0 ? 50.f : NatureOf(Species(subject - 1))[i]; };
	}
	WidgetBuilder left = ui::Column().Grow().MinWidth(0.f).MinHeight(0.f).Gap(4.f).Children({ui::RadarChart(std::move(o)).Id("radar").Grow().MinHeight(0.f)});
	left.Child(Dim(subject == 0 ? "mute.modes.robot.text" : "mute.modes.legend").WordWrap().Shrink(0.f));
	return ui::Column().Grow().MinHeight(0.f).Gap(10.f).Children({Gallery(s), ui::Row().Grow().MinHeight(0.f).Gap(16.f).Children({std::move(left), std::move(sliders)})});
}

// ── Paramètres ───────────────────────────────────────────────────────────────

WidgetBuilder RuleRow(Shell &s, Rule rule) {
	const RuleSpec &spec = SpecOf(rule);
	const std::string id = Key("mute.rule.", spec.id);
	const bool editable = s.modes.Editable();
	WidgetBuilder control = rule == Rule::Shelter
		? ui::Switch().Id(Key("rule.", spec.id)).Disabled(!editable).BindChecked([&s] { return s.modes.draft.rules[Rule::Shelter] > 0.5f; }, [&s](bool on) { s.modes.draft.rules[Rule::Shelter] = on ? 1.f : 0.f; })
		: ui::Slider(spec.low * spec.scale, spec.high * spec.scale).Id(Key("rule.", spec.id)).Step(spec.step * spec.scale).ShowValue(0, spec.suffix).Width(260.f).Disabled(!editable)
			  .BindValue([&s, rule, k = spec.scale] { return s.modes.draft.rules[rule] * k; }, [&s, rule, k = spec.scale](float v) {
				  s.modes.draft.rules[rule] = v / k;
				  s.modes.draft.rules.Snap();
			  });
	return ui::SettingRow(id, id + ".text").Shrink(0.f).Children({std::move(control)});
}

/// Le bruit des pas est la discrétion du graphique, dite en décibels.
WidgetBuilder StepNoiseRow(Shell &s) {
	const Scale &scale = ScaleOf(RobotTrait::Stealth);
	const auto score = [&s]() -> float & { return s.modes.draft.rules.robot[size_t(RobotTrait::Stealth)]; };
	return ui::SettingRow("mute.rule.steps", "mute.rule.steps.text").Shrink(0.f).Children({
		ui::Slider(scale.high, scale.low).Id("rule.steps").Step(1.f).ShowValue(0, " dB").Width(260.f).Disabled(!s.modes.Editable())
			.BindValue([score, &scale] { return scale.At(score()); }, [score, &scale](float db) { score() = std::round(scale.Score(db)); })});
}

WidgetBuilder Parameters(Shell &s) {
	WidgetBuilder page = ui::Scroll().Id("rules").Grow().MinHeight(0.f).Gap(2.f).Padding(math::Sides{0.f, 0.f, 12.f, 0.f});
	const auto section = [&](std::string_view title, std::initializer_list<Rule> rules) {
		page.Child(Heading(title));
		for (const Rule r : rules)
			page.Child(RuleRow(s, r));
		page.Child(ui::Box().Height(10.f).Shrink(0.f));
	};
	page.Children({Heading("mute.modes.section.noise"), StepNoiseRow(s), RuleRow(s, Rule::Voice), ui::Box().Height(10.f).Shrink(0.f)});
	section("mute.modes.section.creatures", {Rule::Speed, Rule::Hearing, Rule::Light, Rule::Motion, Rule::Reaction, Rule::Damage});
	section("mute.modes.section.pace", {Rule::Start, Rule::Most, Rule::Hunters, Rule::Grace, Rule::Interval, Rule::Stalk, Rule::Quiet, Rule::Rest});
	section("mute.modes.section.mission", {Rule::Quota, Rule::Minutes, Rule::Finds, Rule::Spares, Rule::Shelter, Rule::Tools});
	section("mute.modes.section.loads", {Rule::Carry, Rule::CartLoad});
	return page;
}

// ── Bas de page ──────────────────────────────────────────────────────────────

WidgetBuilder Footer(Shell &s) {
	WidgetBuilder foot = ui::Row().Class("bar").Height(62.f).Shrink(0.f).Gap(10.f).Padding(math::Sides{20.f, 0.f, 20.f, 0.f}).AlignItems(ui::Align::Center);
	const ModeEditor &modes = s.modes;
	if (s.asking) {
		const bool removing = s.asking->kind == Kind::DeleteMode;
		foot.Children({ui::Text(i18n::Fmt(removing ? "mute.modes.ask.delete" : "mute.modes.ask.unsaved", modes.draft.name)).Class("amber").Ellipsis().Grow().MinWidth(0.f),
					   ui::Button(removing ? "mute.modes.cancel" : "mute.modes.stay").Id("ask.stay").OnClick([&s] { s.Do(Kind::Stay); })});
		if (removing)
			foot.Child(ui::DangerButton("mute.modes.delete").Id("ask.delete").OnClick([&s] { s.Do(Kind::DropChanges); }));
		else
			foot.Children({ui::DangerButton("mute.modes.drop").Id("ask.drop").OnClick([&s] { s.Do(Kind::DropChanges); }), ui::PrimaryButton("mute.modes.save").Id("ask.save").OnClick([&s] { s.Do(Kind::KeepChanges); })});
		return foot;
	}
	foot.Child(ui::Column().Grow().MinWidth(0.f).Child(Notice(s)));
	if (modes.Editable()) {
		const auto dirty = [&s] { return s.modes.Dirty(); };
		if (modes.Chosen() != ModeEditor::kDraft)
			foot.Child(ui::DangerButton("mute.modes.delete").Id("mode.delete").OnClick([&s] { s.Do(Kind::DeleteMode); }));
		foot.Children({ui::Button("mute.modes.revert").Id("mode.revert").BindShown(dirty).OnClick([&s] { s.Do(Kind::RevertMode); }),
					   ui::PrimaryButton("mute.modes.save").Id("mode.save").BindShown(dirty).OnClick([&s] { s.Do(Kind::SaveMode); })});
	} else {
		foot.Child(Dim("mute.modes.readonly"));
	}
	if (s.modesFrom == Page::Lobby && s.Leads())
		foot.Child(ui::Button("mute.modes.play").Icon(ui::icons::Codepoint(MI::PLAY_ARROW)).Id("mode.play").OnClick([&s] { s.Do(Kind::PlayMode); }));
	return foot;
}

} // namespace

ui::WidgetBuilder BuildModes(Shell &s) {
	ModeEditor &modes = s.modes;
	const int chosen = modes.Chosen();
	WidgetBuilder title = modes.Editable()
		? ui::LineEdit().Id("mode.name").Bind(modes.draft.name).Placeholder("mute.modes.name").Width(300.f).MinWidth(0.f)
		: ui::Text(chosen >= 0 ? Key("mute.difficulty.", DifficultyName(Difficulty(chosen))) : modes.draft.name.empty() ? std::string("mute.difficulty.custom") : modes.draft.name).FontSize(20.f).Ellipsis().MinWidth(0.f);
	WidgetBuilder sheet = ui::Column().Class("plate").Grow().MinWidth(0.f).Padding(14.f).Gap(10.f).Children({
		ui::Row().Gap(10.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
			std::move(title),
			ui::Button("mute.modes.copy").Icon(ui::icons::Codepoint(MI::CONTENT_COPY)).Id("mode.copy").Shrink(0.f).OnClick([&s] { s.Do(Kind::CopyMode); }),
			ui::Spacer(),
			ui::Segments("modes.tab", {{"mute.modes.tab.charts"}, {"mute.modes.tab.rules"}}, modes.tab, [&s](int i) { s.modes.tab = i; }).Width(230.f),
		}),
		modes.tab == 0 ? Charts(s) : Parameters(s),
	});
	return ui::Column().Children({
		TopBar(s, "mute.modes.title", s.modesFrom == Page::Lobby ? "mute.back" : "mute.back.menu"),
		ui::Row().Grow().MinHeight(0.f).Gap(14.f).Padding(math::Sides{20.f, 14.f, 20.f, 12.f}).Children({ModeList(s), std::move(sheet)}),
		Footer(s),
	});
}

} // namespace mute
