// Inspecteur : ce qui est sélectionné (groupe, faces et arêtes, modèle entier), en pages de cartes
// repliables — objet, modificateurs, comportement dans le jeu, script, environnement.
#include <algorithm>
#include <array>
#include <cmath>
#include <format>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

using modeling::features::Feature;
using modeling::modifiers::Modifier;
namespace mods = modeling::modifiers;

/// Paramètre qui donne la cote principale d'une étape, s'il y en a un.
const modeling::parametric::Parameter *ValueOf(const Document &doc, const Feature &f) {
	SketchId sketch = 0;
	modeling::parametric::ParameterId id = modeling::parametric::kNoParameter;
	if (const auto *e = std::get_if<modeling::features::ExtrudeFeature>(&f.data))
		sketch = e->sketch, id = e->depth;
	else if (const auto *r = std::get_if<modeling::features::RevolveFeature>(&f.data))
		sketch = r->sketch, id = r->angle;
	else if (const auto *b = std::get_if<modeling::features::EdgeFeature>(&f.data))
		sketch = b->sketch, id = b->size;
	const SketchEntry *entry = doc.FindSketch(sketch);
	if (!entry)
		return nullptr;
	const auto &all = entry->parameters.All();
	const auto it = std::ranges::find_if(all, [&](const auto &p) { return p.id == id; });
	return it == all.end() ? nullptr : &*it;
}

const Feature *FindFeature(const Document &doc, EntityId entity, modeling::features::FeatureId feature) {
	const Entity *e = doc.Find(entity);
	const modeling::features::Body *body = e ? doc.FindBody(e->bodyId) : nullptr;
	if (!body)
		return nullptr;
	const auto it = std::ranges::find(body->timeline, feature, &Feature::id);
	return it == body->timeline.end() ? nullptr : &*it;
}

std::string ModeTitle(modeling::features::FeatureMode mode) {
	using enum modeling::features::FeatureMode;
	return std::string(mode == Add ? ui::Tr("sandbox.mode.add") : mode == Cut ? ui::Tr("sandbox.mode.cut") : mode == Intersect ? ui::Tr("sandbox.mode.intersect") : std::string_view{});
}

constexpr std::array<std::string_view, 3> kAxisNames = {"X", "Y", "Z"};
std::vector<std::string> AxisOptions() { return {kAxisNames.begin(), kAxisNames.end()}; }

} // namespace

ui::WidgetBuilder SandboxApp::BuildInspector() {
	if (m_workspace == "overlay")
		return Scrolling("inspector.overlay").Child(ui::Column().Gap(8.f).Padding(8.f).Child(OverlayPage()));
	Entity *entity = OnlySelected();
	const size_t groups = m_editor.SelectedEntities().size();
	const bool geometry = !entity && !m_editor.Selection().IsEmpty();
	const int tab = std::clamp(m_inspectorTab, 0, 3);
	ui::WidgetBuilder body = ui::Column().Gap(8.f).Padding(8.f);
	ui::WidgetBuilder head = ui::Column().Gap(8.f).Padding(math::Sides{8.f, 8.f, 8.f, 2.f}).Shrink(0.f);
	if (geometry || groups > 1) {
		body.Child(SelectionPage());
	} else {
		std::vector<ui::Segment> pages;
		if (entity)
			pages = {{std::string(ui::Tr("sandbox.object.page")), Ico(MI::VIEW_IN_AR)}, {std::string(ui::Tr("sandbox.modifiers")), Ico(MI::LAYERS)}, {std::string(ui::Tr("sandbox.play")), Ico(MI::SPORTS_ESPORTS)}, {std::string(ui::Tr("sandbox.script")), Ico(MI::CODE)}};
		else
			pages = {{std::string(ui::Tr("sandbox.model")), Ico(MI::VIEW_IN_AR)}, {std::string(ui::Tr("sandbox.environment")), Ico(MI::WB_SUNNY)}, {std::string(ui::Tr("sandbox.visit")), Ico(MI::SPORTS_ESPORTS)}, {std::string(ui::Tr("sandbox.script")), Ico(MI::CODE)}};
		for (ui::Segment &s : pages) { // icônes seules, le titre de la page est dans sa première carte
			s.tooltip = std::exchange(s.label, {});
		}
		head.Child(ui::Segments("inspector.tab", std::move(pages), tab, [this](int i) { m_inspectorTab = i; }));
		if (tab == kScriptTab)
			body.Child(ScriptPage());
		else if (entity)
			body.Child(tab == kObjectTab ? ObjectPage(*entity) : tab == kModifierTab ? ModifiersPage(*entity) : BehaviorPage(*entity));
		else
			body.Child(tab == kObjectTab ? ModelPage() : tab == kModifierTab ? EnvironmentPage() : VisitPage());
	}
	return ui::Column().Grow().MinHeight(0.f).Children({std::move(head), Scrolling("inspector.scroll").Child(std::move(body))});
}

// ── Groupe ──────────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::ObjectPage(Entity &e) {
	const EntityId id = e.id;
	const Document &doc = m_editor.Doc();
	const ui::Theme &th = m_ui->GetTheme();
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	const auto flag = [this, id](bool Entity::*field) {
		return [this, id, field]() -> bool * {
			Entity *t = m_editor.Doc().Find(id);
			return t ? &(t->*field) : nullptr;
		};
	};
	page.Child(Card("card.identity", "sandbox.group.2", MI::VIEW_IN_AR, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		col.Child(TextField("entity.name", id, [this, id] {
			const Entity *t = m_editor.Doc().Find(id);
			return t ? std::string(t->name) : std::string();
		}, [this, id](const std::string &text) {
			if (!text.empty())
				EditEntity(id, "sandbox.rename", true, [&](Entity &t) { t.name = String(text); });
		}).Placeholder(ui::Tr("sandbox.group.name")));
		std::vector<std::string> tags;
		for (const Tag &t : doc.Tags())
			tags.push_back(Shown(t.name));
		col.Child(ChoiceOf(ui::Tr("sandbox.tag"), std::move(tags), [this, id] {
			const Entity *t = m_editor.Doc().Find(id);
			return t ? int(t->tag) : 0;
		}, [this, id](int i) { EditEntity(id, "sandbox.tag", false, [&](Entity &t) { t.tag = uint32_t(std::max(0, i)); }); }));
		col.Child(SwitchOf(ui::Tr("sandbox.visible"), "sandbox.visible", flag(&Entity::visible)));
		col.Child(SwitchOf(ui::Tr("sandbox.locked"), "sandbox.locked", flag(&Entity::locked)));
		if (const ComponentDef *def = doc.FindComponent(e.component)) {
			const size_t n = doc.InstanceCount(def->id);
			col.Child(ui::Label(ui::TrF("sandbox.component.instance", def->name.c_str(), n, n > 1 ? "s" : "")).WordWrap().Color(th.accent).FontSize(12.f));
		}
		col.Child(ui::Row().Gap(6.f).Children({
			SmallButton(ui::Tr("sandbox.open.2"), [this, id] { (void)m_editor.OpenGroup(id); }).Id("entity.open").Grow(),
			SmallButton(ui::Tr("sandbox.explode"), [this] { (void)m_editor.ExplodeSelection(); }).Grow(),
			SmallButton(ui::Tr(e.component ? "sandbox.make.unique" : "sandbox.make.component"), [this, component = e.component != 0] { (void)(component ? m_editor.MakeUnique() : m_editor.MakeComponent()); }).Grow(),
		}));
		return col;
	}, std::format("n° {}", id)));

	page.Child(Card("card.placement", "sandbox.position.and.size", MI::TRANSFORM, [&] {
		using Placement = Editor::Placement;
		const auto field = [&](std::string_view label, int ink, float step, int decimals, std::string_view suffix, float lo, float hi, std::function<float &(Placement &)> at, std::string undo, bool size = false) {
			return AxisField(label, ink < 0 ? th.textDim : kAxisInk[ink], step, decimals, suffix, lo, hi, [this, id, at] {
				Option<Placement> p = m_editor.EntityPlacement(id);
				return p ? at(*p) : 0.f;
			}, [this, id, at, undo = std::move(undo), size](float v) {
				const Option<Placement> now = m_editor.EntityPlacement(id);
				if (!now)
					return;
				Placement next = *now;
				at(next) = v;
				if (size && m_lockRatio)
					next.size = KeepRatio(now->size, next.size);
				(void)m_editor.SetEntityPlacement(id, next, String(undo), Ui().MouseDown());
			}).Disabled(e.locked);
		};
		ui::WidgetBuilder col = ui::Column().Gap(8.f);
		col.Child(ui::Row().Gap(6.f).Children({
			field(ui::Tr("sandbox.x"), 0, 0.01f, 3, " m", -1e6f, 1e6f, [](Placement &p) -> float & { return p.position.x; }, "sandbox.undo.move"),
			field(ui::Tr("sandbox.z"), 2, 0.01f, 3, " m", -1e6f, 1e6f, [](Placement &p) -> float & { return p.position.z; }, "sandbox.undo.move"),
			field(ui::Tr("sandbox.altitude"), 1, 0.01f, 3, " m", -1e6f, 1e6f, [](Placement &p) -> float & { return p.position.y; }, "sandbox.undo.move"),
		}));
		col.Child(ui::Row().Gap(6.f).Children({
			field(ui::Tr("sandbox.width"), 0, 0.01f, 3, " m", 0.001f, 1e6f, [](Placement &p) -> float & { return p.size.x; }, "sandbox.undo.resize", true),
			field(ui::Tr("sandbox.depth"), 2, 0.01f, 3, " m", 0.001f, 1e6f, [](Placement &p) -> float & { return p.size.z; }, "sandbox.undo.resize", true),
			field(ui::Tr("sandbox.height"), 1, 0.01f, 3, " m", 0.001f, 1e6f, [](Placement &p) -> float & { return p.size.y; }, "sandbox.undo.resize", true),
		}));
		col.Child(field(ui::Tr("sandbox.rotation.around.vertical.axis"), -1, 0.5f, 1, "°", -360.f, 360.f, [](Placement &p) -> float & { return p.yawDegrees; }, "sandbox.undo.rotate"));
		col.Child(ui::Checkbox(ui::Tr("sandbox.lock.proportions")).Bind(m_lockRatio));
		if (e.locked)
			col.Child(ui::Box().Class("notice").Class("warning").Padding(8.f).Child(Hint(ui::Tr("sandbox.group.locked.unlock.it.to.edit.it"))));
		return col;
	}));

	if (e.bodyId)
		page.Child(TimelineCards(e));

	page.Child(Card("card.mesh", "sandbox.mesh", MI::GRID_ON, [&] {
		return ui::Column().Gap(6.f).Children({
			Hint(ui::TrF("sandbox.faces.edges.triangles", e.model.FaceCount(), e.model.EdgeCount(), e.model.TriangleCount())),
			SliderOf(ui::Tr("sandbox.lod.distance"), "sandbox.lod.distance", [this, id]() -> float * {
				Entity *t = m_editor.Doc().Find(id);
				return t ? &t->lodDistance : nullptr;
			}, 0.f, 200.f, 0, " m").Tooltip(ui::Tr("sandbox.lod.help")),
		});
	}));
	return page;
}

ui::WidgetBuilder SandboxApp::TimelineCards(const Entity &e) {
	const Document &doc = m_editor.Doc();
	const modeling::features::Body *body = doc.FindBody(e.bodyId);
	if (!body)
		return ui::Box();
	const EntityId id = e.id;
	return Card("card.timeline", "sandbox.timeline", MI::TIMELINE, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		for (size_t rank = 0; rank < body->timeline.size(); ++rank) {
			const Feature &f = body->timeline[rank];
			const modeling::features::FeatureId feature = f.id;
			const auto *extrude = std::get_if<modeling::features::ExtrudeFeature>(&f.data);
			const auto *revolve = std::get_if<modeling::features::RevolveFeature>(&f.data);
			const auto *edge = std::get_if<modeling::features::EdgeFeature>(&f.data);
			const std::string detail = f.suppressed ? std::string(ui::Tr("sandbox.suppressed")) : edge ? ui::TrF("sandbox.edge.count", edge->edges.size()) : ModeTitle(extrude ? extrude->mode : revolve->mode);
			std::vector<ui::WidgetBuilder> actions;
			actions.push_back(MiniButton(MI::ARROW_UPWARD, ui::Tr("sandbox.move.up"), [this, id, feature] { (void)m_editor.MoveFeature(id, feature, -1); }).Disabled(rank == 0));
			actions.push_back(MiniButton(MI::ARROW_DOWNWARD, ui::Tr("sandbox.move.down"), [this, id, feature] { (void)m_editor.MoveFeature(id, feature, 1); }).Disabled(rank + 1 == body->timeline.size()));
			actions.push_back(MiniButton(f.suppressed ? MI::VISIBILITY_OFF : MI::VISIBILITY, ui::Tr(f.suppressed ? "sandbox.activate" : "sandbox.suppress"), [this, id, feature, on = f.suppressed] { (void)m_editor.SetFeatureSuppressed(id, feature, !on); }));
			actions.push_back(MiniButton(MI::DELETE, ui::Tr("sandbox.delete"), [this, id, feature] { (void)m_editor.RemoveFeature(id, feature); }));
			col.Child(Card(std::format("feature.{}", feature), f.name, extrude ? MI::PUBLISH : revolve ? MI::THREED_ROTATION : edge->round ? MI::ROUNDED_CORNER : MI::CHANGE_HISTORY, [&] {
				ui::WidgetBuilder fields = ui::Column().Gap(6.f);
				if (ValueOf(doc, f)) {
					const bool angle = revolve != nullptr;
					fields.Child(ui::PropertyRow(ui::Tr(angle ? "sandbox.angle" : extrude ? "sandbox.depth" : edge->round ? "sandbox.radius" : "sandbox.setback"),
												 ui::SpinBox(angle ? 1.f : extrude ? -1000.f : 0.0005f, angle ? 360.f : 1000.f, angle ? 1.f : extrude ? 0.01f : 0.001f).ShowValue(angle ? 1 : 4, angle ? "°" : " m").Width(kControlWidth).Height(26.f).BindValue([this, id, feature, angle] {
													 const Feature *now = FindFeature(m_editor.Doc(), id, feature);
													 const auto *p = now ? ValueOf(m_editor.Doc(), *now) : nullptr;
													 return p ? float(p->value.si) * (angle ? math::RAD2DEG : 1.f) : 0.f;
												 }, [this, id, feature, angle](float v) { (void)m_editor.SetFeatureValue(id, feature, angle ? String::Format("{:.6g}°", v) : String::Format("{:.6g} m", v), Ui().MouseDown()); })));
					fields.Child(ui::PropertyRow(ui::Tr("sandbox.expression"), TextField(std::format("feature.{}.expression", feature), id, [this, id, feature] {
						const Feature *now = FindFeature(m_editor.Doc(), id, feature);
						const auto *p = now ? ValueOf(m_editor.Doc(), *now) : nullptr;
						return p ? std::string(p->expression) : std::string();
					}, [this, id, feature](const std::string &text) {
						if (!m_editor.SetFeatureValue(id, feature, String(text)))
							Say("sandbox.expression.refused", Tone::Warning);
					}, false).Width(kControlWidth).Tooltip(ui::Tr("sandbox.expression.help"))));
				}
				if (!extrude && (revolve || edge->round))
					fields.Child(ui::PropertyRow(ui::Tr("sandbox.segments"), ui::SpinBox(revolve ? 3.f : 1.f, revolve ? 256.f : 64.f, 1.f).ShowValue(0).Width(kControlWidth).Height(26.f).BindValue([this, id, feature] {
						const Feature *now = FindFeature(m_editor.Doc(), id, feature);
						if (const auto *r = now ? std::get_if<modeling::features::RevolveFeature>(&now->data) : nullptr)
							return float(r->segments);
						const auto *b = now ? std::get_if<modeling::features::EdgeFeature>(&now->data) : nullptr;
						return b ? float(b->segments) : 1.f;
					}, [this, id, feature](float v) { (void)m_editor.SetFeatureSegments(id, feature, int(std::lround(v)), Ui().MouseDown()); })));
				return fields;
			}, detail, std::move(actions), f.suppressed));
		}
		if (!body->error.IsEmpty())
			col.Child(ui::Box().Class("notice").Class("warning").Padding(8.f).Child(ui::Label(Shown(body->error)).FontSize(12.f).WordWrap()));
		col.Child(ui::Row().Gap(6.f).Children({
			SmallButton(ui::Tr("sandbox.add.sketch"), [this, id] { (void)m_editor.BeginAddSketch(id); }).Grow(),
			SmallButton(ui::Tr("sandbox.cut.sketch"), [this, id] { (void)m_editor.BeginCutSketch(id); }).Grow(),
		}));
		col.Child(Hint(ui::Tr("sandbox.timeline.help")));
		return col;
	}, std::to_string(body->timeline.size()));
}

// ── Modificateurs ───────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::ModifiersPage(const Entity &e) {
	const EntityId id = e.id;
	const auto find = [this, id](mods::ModifierId modifier) -> const Modifier * {
		const Entity *t = m_editor.Doc().Find(id);
		if (!t)
			return nullptr;
		const auto it = std::ranges::find(t->modifiers, modifier, &Modifier::id);
		return it == t->modifiers.end() ? nullptr : &*it;
	};
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({
		ui::Text(ui::Tr("sandbox.modifiers")).Bold().FontSize(13.f).Grow(),
		ui::Button(ui::Tr("sandbox.add")).Id("modifier.add").Icon(Ico(MI::ADD)).Class("small").Class("primary").DropMenu(MenuItems({"modifier.mirror", "modifier.array", "modifier.subdivide", "modifier.bevel"})),
		SmallButton(ui::Tr("sandbox.modifier.apply"), [this] { (void)RunCommand("modifier.apply"); }).Id("modifier.apply").Disabled(e.modifiers.empty()),
	}));
	if (e.modifiers.empty())
		return page.Child(ui::EmptyState(Ico(MI::LAYERS), ui::Tr("sandbox.modifiers.empty"), ui::Tr("sandbox.modifiers.help")));
	for (size_t rank = 0; rank < e.modifiers.size(); ++rank) {
		const Modifier &m = e.modifiers[rank];
		const mods::ModifierId mid = m.id;
		const std::string_view kind = mods::KindOf(m.data);
		std::vector<ui::WidgetBuilder> actions;
		actions.push_back(MiniButton(MI::ARROW_UPWARD, ui::Tr("sandbox.move.up"), [this, id, mid] { (void)m_editor.MoveModifier(id, mid, -1); }).Disabled(rank == 0));
		actions.push_back(MiniButton(MI::ARROW_DOWNWARD, ui::Tr("sandbox.move.down"), [this, id, mid] { (void)m_editor.MoveModifier(id, mid, 1); }).Disabled(rank + 1 == e.modifiers.size()));
		actions.push_back(MiniButton(m.enabled ? MI::VISIBILITY : MI::VISIBILITY_OFF, ui::Tr(m.enabled ? "sandbox.suppress" : "sandbox.activate"), [this, id, mid, find] {
			if (const Modifier *now = find(mid)) {
				Modifier next = *now;
				next.enabled = !next.enabled;
				(void)m_editor.SetModifier(id, next);
			}
		}));
		actions.push_back(MiniButton(MI::DELETE, ui::Tr("sandbox.delete"), [this, id, mid] { (void)m_editor.RemoveModifier(id, mid); }));
		page.Child(Card(std::format("modifier.{}", mid), "sandbox.modifier." + std::string(kind), kind == "mirror" ? MI::FLIP : kind == "array" ? MI::GRID_VIEW : kind == "subdivide" ? MI::BLUR_ON : MI::ROUNDED_CORNER, [&] {
			ui::WidgetBuilder col = ui::Column().Gap(6.f);
			// Un réglage : lecture et écriture du champ `at` de ce modificateur.
			const auto number = [&]<typename T>(std::string_view label, std::function<float(const T &)> read, std::function<void(T &, float)> write, float lo, float hi, float step, int decimals, std::string_view suffix = {}) {
				col.Child(ui::PropertyRow(ui::Tr(label), ui::SpinBox(lo, hi, step).ShowValue(decimals, suffix).Width(kControlWidth).Height(26.f).BindValue([find, mid, read] {
					const Modifier *now = find(mid);
					const T *data = now ? std::get_if<T>(&now->data) : nullptr;
					return data ? read(*data) : 0.f;
				}, [this, id, find, mid, write](float v) {
					const Modifier *now = find(mid);
					if (!now)
						return;
					Modifier next = *now;
					write(std::get<T>(next.data), v);
					(void)m_editor.SetModifier(id, next, Ui().MouseDown());
				})));
			};
			const auto toggle = [&]<typename T>(std::string_view label, bool T::*field) {
				col.Child(ui::PropertyRow(ui::Tr(label), ui::Switch().BindChecked([find, mid, field] {
					const Modifier *now = find(mid);
					return now && std::get<T>(now->data).*field;
				}, [this, id, find, mid, field](bool on) {
					if (const Modifier *now = find(mid)) {
						Modifier next = *now;
						std::get<T>(next.data).*field = on;
						(void)m_editor.SetModifier(id, next);
					}
				})));
			};
			const auto axis = [&]<typename T>(std::string_view label, int T::*field) {
				col.Child(ChoiceOf(ui::Tr(label), AxisOptions(), [find, mid, field] {
					const Modifier *now = find(mid);
					return now ? std::get<T>(now->data).*field : 0;
				}, [this, id, find, mid, field](int i) {
					if (const Modifier *now = find(mid)) {
						Modifier next = *now;
						std::get<T>(next.data).*field = std::clamp(i, 0, 2);
						(void)m_editor.SetModifier(id, next);
					}
				}));
			};
			if (std::holds_alternative<mods::Mirror>(m.data)) {
				axis("sandbox.axis", &mods::Mirror::axis);
				number.template operator()<mods::Mirror>("sandbox.offset", [](const mods::Mirror &d) { return d.offset; }, [](mods::Mirror &d, float v) { d.offset = v; }, -1000.f, 1000.f, 0.01f, 3, " m");
				toggle("sandbox.weld", &mods::Mirror::weld);
			} else if (const auto *array = std::get_if<mods::Array>(&m.data)) {
				toggle("sandbox.circular", &mods::Array::circular);
				number.template operator()<mods::Array>("sandbox.copies", [](const mods::Array &d) { return float(d.count); }, [](mods::Array &d, float v) { d.count = int(std::lround(v)); }, 1.f, 500.f, 1.f, 0);
				if (array->circular) {
					axis("sandbox.axis", &mods::Array::axis);
					number.template operator()<mods::Array>("sandbox.angle", [](const mods::Array &d) { return d.angle; }, [](mods::Array &d, float v) { d.angle = v; }, -360.f, 360.f, 1.f, 1, "°");
					for (int i = 0; i < 3; ++i)
						number.template operator()<mods::Array>(std::array<std::string_view, 3>{"sandbox.center.x", "sandbox.center.y", "sandbox.center.z"}[size_t(i)], [i](const mods::Array &d) { return d.center[i]; }, [i](mods::Array &d, float v) { d.center[i] = v; }, -1000.f, 1000.f, 0.01f, 3, " m");
				} else {
					toggle("sandbox.relative.step", &mods::Array::relative);
					for (int i = 0; i < 3; ++i)
						number.template operator()<mods::Array>(std::array<std::string_view, 3>{"sandbox.step.x", "sandbox.step.y", "sandbox.step.z"}[size_t(i)], [i](const mods::Array &d) { return d.step[i]; }, [i](mods::Array &d, float v) { d.step[i] = v; }, -1000.f, 1000.f, 0.01f, 3, array->relative ? " ×" : " m");
				}
				toggle("sandbox.weld.the.copies", &mods::Array::weld);
			} else if (std::holds_alternative<mods::Subdivide>(m.data)) {
				number.template operator()<mods::Subdivide>("sandbox.levels", [](const mods::Subdivide &d) { return float(d.levels); }, [](mods::Subdivide &d, float v) { d.levels = int(std::lround(v)); }, 1.f, 4.f, 1.f, 0);
				number.template operator()<mods::Subdivide>("sandbox.crease", [](const mods::Subdivide &d) { return d.crease; }, [](mods::Subdivide &d, float v) { d.crease = v; }, 0.f, 180.f, 1.f, 0, "°");
			} else {
				toggle("sandbox.rounded", &mods::Bevel::round);
				number.template operator()<mods::Bevel>("sandbox.size", [](const mods::Bevel &d) { return d.size; }, [](mods::Bevel &d, float v) { d.size = v; }, 0.0005f, 100.f, 0.001f, 4, " m");
				if (std::get<mods::Bevel>(m.data).round)
					number.template operator()<mods::Bevel>("sandbox.segments", [](const mods::Bevel &d) { return float(d.segments); }, [](mods::Bevel &d, float v) { d.segments = int(std::lround(v)); }, 1.f, 32.f, 1.f, 0);
				number.template operator()<mods::Bevel>("sandbox.minimum.angle", [](const mods::Bevel &d) { return d.angle; }, [](mods::Bevel &d, float v) { d.angle = v; }, 1.f, 179.f, 1.f, 0, "°");
			}
			if (const auto error = std::ranges::find(e.modifierErrors, mid, &std::pair<mods::ModifierId, String>::first); error != e.modifierErrors.end())
				col.Child(ui::Box().Class("notice").Class("warning").Padding(8.f).Child(ui::Label(Shown(error->second)).FontSize(12.f).WordWrap()));
			return col;
		}, {}, std::move(actions), !m.enabled));
	}
	return page.Child(Hint(ui::TrF("sandbox.modifiers.result", e.base.FaceCount(), e.model.FaceCount())));
}

// ── Faces, arêtes, plusieurs groupes ────────────────────────────────────────

ui::WidgetBuilder SandboxApp::SelectionPage() {
	Editor &ed = m_editor;
	const modeling::Model &model = ed.ActiveModel();
	const modeling::Selection &sel = ed.Selection();
	const Document &doc = ed.Doc();
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(Card("card.selection", "sandbox.selection", MI::SELECT_ALL, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		if (!ed.SelectedEntities().empty())
			col.Child(ui::Label(ui::TrF("sandbox.groups.selected", ed.SelectedEntities().size())).FontSize(13.f));
		if (!sel.IsEmpty()) {
			float area = 0.f, length = 0.f;
			size_t triangles = 0;
			for (const modeling::FaceId f : sel.faces) {
				area += model.FaceArea(f);
				if (f < model.Faces().size() && model.Faces()[f].outer.size() >= 3)
					triangles += model.Faces()[f].outer.size() - 2 + 2 * model.Faces()[f].holes.size();
			}
			for (const modeling::EdgeId e : sel.edges)
				length += model.Position(model.Edges()[e].a).Distance(model.Position(model.Edges()[e].b));
			col.Child(ui::Label(ui::TrF("sandbox.face.s.edge.s.triangles", sel.faces.size(), sel.edges.size(), triangles)).FontSize(13.f).WordWrap());
			if (!sel.faces.empty())
				col.Child(Hint(ui::TrF("sandbox.area.m2", area)));
			if (!sel.edges.empty())
				col.Child(Hint(ui::TrArg("sandbox.length", modeling::FormatLength(length).c_str())));
			if (sel.faces.size() == 1)
				if (const uint32_t m = model.Faces()[sel.faces[0]].material; m < doc.Materials().size())
					col.Child(Hint(ui::TrArg("sandbox.material", Shown(doc.Materials()[m].name))));
		}
		col.Child(ui::Row().Gap(6.f).Children({
			SmallButton(ui::Tr("sandbox.group"), [this] { (void)RunCommand("edit.group"); }).Icon(Ico(MI::GROUP_WORK)).Grow().Disabled(!CommandEnabled("edit.group")),
			SmallButton(ui::Tr("sandbox.delete"), [this] { (void)m_editor.DeleteSelection(); }).Icon(Ico(MI::DELETE)).Class("danger").Grow(),
		}));
		return col;
	}));
	if (!sel.edges.empty())
		page.Child(Card("card.bevel", "sandbox.fillet.and.chamfer", MI::ROUNDED_CORNER, [&] {
			return ui::Column().Gap(6.f).Children({
				ui::PropertyRow(ui::Tr("sandbox.size"), ui::LineEdit().Id("bevel.size").Bind(m_bevelSize).Width(kControlWidth).Height(28.f).Placeholder("20 mm").OnSubmit([this] { ApplyBevel(true); })),
				ui::PropertyRow(ui::Tr("sandbox.segments"), ui::SpinBox(1.f, 32.f, 1.f).ShowValue(0).Width(kControlWidth).Height(26.f).BindValue([this] { return float(m_bevelSegments); }, [this](float v) { m_bevelSegments = int(std::lround(v)); })),
				ui::Row().Gap(6.f).Children({
					SmallButton(ui::Tr("sandbox.fillet"), [this] { ApplyBevel(true); }).Id("bevel.fillet").Class("primary").Grow(),
					SmallButton(ui::Tr("sandbox.chamfer"), [this] { ApplyBevel(false); }).Id("bevel.chamfer").Grow(),
				}),
				Hint(ui::Tr("sandbox.bevel.help")),
			});
		}));
	if (ed.SelectionBounds())
		page.Child(Card("card.dimensions", "sandbox.dimensions", MI::STRAIGHTEN, [&] {
			const auto field = [&](std::string_view label, int axis) {
				return AxisField(ui::Tr(label), kAxisInk[axis], 0.01f, 3, " m", 0.f, 1e6f, [this, axis] {
					const Option<math::FAABB> box = m_editor.SelectionBounds();
					return box ? (box->max - box->min)[axis] : 0.f;
				}, [this, axis](float v) {
					const Option<math::FAABB> box = m_editor.SelectionBounds();
					if (!box)
						return;
					const math::FVector3 before = box->max - box->min;
					math::FVector3 next = before;
					next[axis] = v;
					(void)m_editor.ResizeSelection(m_lockRatio ? KeepRatio(before, next) : next, "sandbox.undo.resize", Ui().MouseDown());
				});
			};
			return ui::Column().Gap(8.f).Children({
				ui::Row().Gap(6.f).Children({field("sandbox.width", 0), field("sandbox.depth", 2), field("sandbox.height", 1)}),
				ui::Checkbox(ui::Tr("sandbox.lock.proportions")).Bind(m_lockRatio),
			});
		}));
	if (!sel.faces.empty()) {
		// La première face montre les valeurs ; l'édition les pose sur toutes.
		const auto each = [this](const std::function<void(modeling::Face &)> &edit) {
			m_editor.Change("sandbox.uv.editing", true);
			for (const modeling::FaceId f : m_editor.Selection().faces)
				if (m_editor.ActiveModel().IsAlive(f))
					edit(m_editor.ActiveModel().Faces()[f]);
			m_editor.ActiveModel().Touch();
			m_editor.Doc().Touch();
		};
		const auto first = [this](const std::function<float(const modeling::Face &)> &read) {
			const auto &faces = m_editor.Selection().faces;
			return !faces.empty() && m_editor.ActiveModel().IsAlive(faces[0]) ? read(m_editor.ActiveModel().Faces()[faces[0]]) : 0.f;
		};
		page.Child(Card("card.uv", "sandbox.uv.editing", MI::GRID_ON, [&] {
			const auto field = [&](std::string_view label, float lo, float hi, float step, int decimals, std::string_view suffix, std::function<float(const modeling::Face &)> read, std::function<void(modeling::Face &, float)> write) {
				return ui::PropertyRow(ui::Tr(label), ui::SpinBox(lo, hi, step).ShowValue(decimals, suffix).Width(kControlWidth).Height(26.f).BindValue([first, read] { return first(read); }, [each, write](float v) { each([&](modeling::Face &f) { write(f, v); }); }));
			};
			return ui::Column().Gap(6.f).Children({
				field("sandbox.uv.scale.u", 0.01f, 100.f, 0.01f, 2, " ×", [](const modeling::Face &f) { return f.uvScale.x; }, [](modeling::Face &f, float v) { f.uvScale.x = v; }),
				field("sandbox.uv.scale.v", 0.01f, 100.f, 0.01f, 2, " ×", [](const modeling::Face &f) { return f.uvScale.y; }, [](modeling::Face &f, float v) { f.uvScale.y = v; }),
				field("sandbox.uv.rotation", -360.f, 360.f, 1.f, 0, "°", [](const modeling::Face &f) { return f.uvRotation * math::RAD2DEG; }, [](modeling::Face &f, float v) { f.uvRotation = v * math::DEG2RAD; }),
				ui::Row().Gap(6.f).Children({
					SmallButton(ui::Tr("sandbox.fit.uv"), [this] { m_editor.FitUvSelection(); }).Grow(),
					SmallButton(ui::Tr("sandbox.reset.uv"), [this] { m_editor.ResetUvSelection(); }).Grow(),
				}),
			});
		}));
	}
	if (sel.faces.size() == 2)
		page.Child(SmallButton(ui::Tr("sandbox.loft"), [this] { (void)m_editor.LoftSelection(); }));
	return page;
}

// ── Modèle entier ───────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::ModelPage() {
	Editor &ed = m_editor;
	const Document &doc = ed.Doc();
	const ui::Theme &th = m_ui->GetTheme();
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(Card("card.model", ed.Context() == kRootId ? "sandbox.model" : "sandbox.open.group.title", MI::VIEW_IN_AR, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(5.f);
		col.Child(ui::Label(ui::TrF("sandbox.groups.materials.scenes", doc.Entities().size(), doc.Materials().size(), doc.Views().size())).FontSize(13.f).WordWrap());
		col.Child(Hint(ui::TrF("sandbox.free.geometry.count", doc.Root().FaceCount(), doc.Root().EdgeCount(), doc.Root().TriangleCount())));
		if (const math::FAABB box = doc.Bounds(); box.min.x <= box.max.x)
			col.Child(Hint(ui::TrF("sandbox.footprint", modeling::FormatLength(box.max.x - box.min.x).c_str(), modeling::FormatLength(box.max.z - box.min.z).c_str(), modeling::FormatLength(box.max.y - box.min.y).c_str())));
		if (const modeling::Model::TopologyInfo topo = doc.Root().Topology(); topo.nonManifoldEdges || topo.openEdges)
			col.Child(ui::Label(ui::TrF("sandbox.topology.non.manifold.edge.s.border.edge.s", topo.nonManifoldEdges, topo.openEdges)).WordWrap().Color(th.warning).FontSize(12.f));
		col.Child(ui::Row().Gap(6.f).Children({
			SmallButton(ui::Tr("sandbox.check"), [this] { CheckModel(); }).Icon(Ico(MI::FACT_CHECK)).Grow(),
			SmallButton(ui::Tr("sandbox.export.short"), [this] { ExportModelDialog(); }).Icon(Ico(MI::FILE_DOWNLOAD)).Grow(),
		}));
		col.Child(Hint(ui::Tr("sandbox.click.a.face.an.edge.or.a.group.double.click.open.2")));
		return col;
	}));
	std::vector<std::pair<size_t, const Entity *>> heavy;
	size_t total = doc.Root().TriangleCount();
	for (const Entity &e : doc.Entities()) {
		heavy.emplace_back(e.model.TriangleCount(), &e);
		total += heavy.back().first;
	}
	std::ranges::sort(heavy, std::greater<>{}, &std::pair<size_t, const Entity *>::first);
	page.Child(Card("card.diagnostics", "sandbox.diagnostics", MI::SPEED, [&] {
		const bool over = total > size_t(std::max(0, m_display.triangleBudget));
		ui::WidgetBuilder col = ui::Column().Gap(5.f);
		col.Child(ui::Label(ui::TrF("sandbox.triangles.in.total.budget", total, m_display.triangleBudget)).Color(over ? th.warning : th.textDim).FontSize(12.f).WordWrap());
		col.Child(ui::ProgressBar(std::min(1.f, float(total) / float(std::max(1, m_display.triangleBudget)))).Height(5.f));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.triangle.budget"), ui::SpinBox(1000.f, 1e7f, 1000.f).ShowValue(0).Width(kControlWidth).Height(26.f).BindValue([this] { return float(m_display.triangleBudget); }, [this](float v) {
			m_display.triangleBudget = int(std::lround(v));
			++m_uiRevision;
		})));
		for (size_t i = 0; i < heavy.size() && i < 8 && heavy[i].first > 0; ++i) {
			const float share = total ? float(heavy[i].first) / float(total) : 0.f;
			col.Child(ui::Row().Class("list-row").Gap(6.f).Height(26.f).Padding(math::Sides{6.f, 0.f, 6.f, 0.f}).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).Tooltip(ui::Tr("sandbox.select.this.group")).OnClick([this, id = heavy[i].second->id] { m_editor.Reveal(id); }).Children({
				ui::Text(std::string(heavy[i].second->name)).FontSize(12.5f).Ellipsis().Grow().MinWidth(0.f).PassThrough(),
				ui::Text(ui::TrF("sandbox.triangle.share", heavy[i].first, std::format("{:.0f}", share * 100.f))).FontSize(11.5f).Color(share > 0.25f ? th.warning : th.textDim).PassThrough(),
			}));
		}
		return col;
	}));
	page.Child(Card("card.inference", "sandbox.inferences", MI::GPS_FIXED, [&] {
		modeling::InferenceSettings &s = ed.inference;
		return ui::Column().Gap(6.f).Children({
			SwitchOf(ui::Tr("sandbox.axes.from.previous.point"), {}, [&s] { return &s.inferAxes; }),
			SwitchOf(ui::Tr("sandbox.origin"), {}, [&s] { return &s.inferOrigin; }),
			SliderOf(ui::Tr("sandbox.ground.grid"), {}, [&s] { return &s.gridStep; }, 0.f, 1.f, 2, " m"),
			SliderOf(ui::Tr("sandbox.angle.step"), {}, [&s] { return &s.angleStepDeg; }, 0.f, 90.f, 0, "°"),
			SliderOf(ui::Tr("sandbox.tolerance"), {}, [&s] { return &s.pixelTolerance; }, 4.f, 24.f, 0, " px"),
		});
	}));
	page.Child(Card("card.display", "sandbox.display", MI::VISIBILITY, [&] {
		return ui::Column().Gap(6.f).Children({
			ChoiceOf(ui::Tr("sandbox.quality"), {std::string(ui::Tr("sandbox.low")), std::string(ui::Tr("sandbox.medium")), std::string(ui::Tr("sandbox.high")), std::string(ui::Tr("sandbox.ultra"))}, [this] { return int(m_display.quality); }, [this](int i) { m_display.quality = RenderQuality(std::clamp(i, 0, 3)); }),
			SwitchOf(ui::Tr("sandbox.shadows"), {}, [this] { return &m_display.shadows; }),
			SwitchOf(ui::Tr("sandbox.lamps"), {}, [this] { return &m_display.lamps; }),
			SwitchOf(ui::Tr("sandbox.x.ray"), {}, [this] { return &m_display.xray; }),
		});
	}));
	return page;
}

ui::WidgetBuilder SandboxApp::EnvironmentPage() {
	const auto value = [&](std::string_view label, float EnvironmentSettings::*field, float lo, float hi, int decimals, std::string_view suffix = {}) {
		return SliderOf(ui::Tr(label), "sandbox.environment", [this, field] { return &(m_editor.Doc().Environment().*field); }, lo, hi, decimals, suffix);
	};
	const auto color = [&](std::string id, std::string_view label, modeling::Color EnvironmentSettings::*field) {
		return ColorField("env." + id, ui::Tr(label), 0, [this, field] { return m_editor.Doc().Environment().*field; }, [this, field](modeling::Color c) {
			m_editor.Change("sandbox.environment", true);
			m_editor.Doc().Environment().*field = c;
			m_editor.Doc().Touch();
		});
	};
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(Card("card.ambience", "sandbox.ambiences", MI::AUTO_AWESOME, [&] {
		ui::WidgetBuilder flow = ui::Flow().Gap(5.f);
		for (const auto &[name, preset] : EnvironmentPresets())
			flow.Child(SmallButton(ui::Tr(name), [this, preset] {
				m_editor.Change("sandbox.environment", false);
				m_editor.Doc().Environment() = preset;
				m_editor.Doc().Touch();
			}));
		return flow;
	}));
	page.Child(Card("card.sun", "sandbox.sun", MI::WB_SUNNY, [&] {
		return ui::Column().Gap(6.f).Children({
			value("sandbox.time.of.day", &EnvironmentSettings::sunHour, 5.f, 21.f, 1, " h"),
			value("sandbox.intensity", &EnvironmentSettings::sunIntensity, 0.f, 5.f, 2),
			color("sun", "sandbox.color", &EnvironmentSettings::sunColor),
			value("sandbox.exposure", &EnvironmentSettings::exposure, 0.2f, 3.f, 2),
		});
	}));
	page.Child(Card("card.sky", "sandbox.sky", MI::CLOUD, [&] {
		return ui::Column().Gap(6.f).Children({
			value("sandbox.sky.light", &EnvironmentSettings::ambient, 0.f, 2.f, 2),
			color("zenith", "sandbox.zenith", &EnvironmentSettings::zenith),
			color("horizon", "sandbox.horizon", &EnvironmentSettings::horizon),
			color("ground", "sandbox.ground", &EnvironmentSettings::ground),
			value("sandbox.fog", &EnvironmentSettings::fogDensity, 0.f, 0.2f, 3),
			color("fog", "sandbox.fog.color", &EnvironmentSettings::fog),
		});
	}));
	page.Child(Card("card.audio", "sandbox.ambient.audio", MI::VOLUME_UP, [&] {
		if (m_soundFiles.empty())
			m_soundFiles = m_sound.Files();
		std::vector<std::string> names{std::string(ui::Tr("sandbox.none"))};
		names.insert(names.end(), m_soundFiles.begin(), m_soundFiles.end());
		return ui::Column().Gap(6.f).Children({
			ChoiceOf(ui::Tr("sandbox.ambient.sound"), std::move(names), [this] {
				const auto it = std::ranges::find(m_soundFiles, std::string(m_editor.Doc().Environment().ambientSound));
				return it == m_soundFiles.end() ? 0 : int(it - m_soundFiles.begin()) + 1;
			}, [this](int i) {
				m_editor.Change("sandbox.ambient.sound", false);
				m_editor.Doc().Environment().ambientSound = i <= 0 || size_t(i) > m_soundFiles.size() ? String() : String(m_soundFiles[size_t(i - 1)]);
				m_editor.Doc().Touch();
			}),
			value("sandbox.ambient.volume", &EnvironmentSettings::ambientVolume, 0.f, 1.5f, 2),
			value("sandbox.reverb.mix", &EnvironmentSettings::reverbMix, 0.f, 1.f, 2),
			value("sandbox.reverb.room", &EnvironmentSettings::reverbRoom, 0.f, 1.f, 2),
			value("sandbox.reverb.damping", &EnvironmentSettings::reverbDamping, 0.f, 1.f, 2),
		});
	}));
	return page;
}

// ── Jeu ─────────────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::VisitPage() {
	const auto value = [&](std::string_view label, float GameSettings::*field, float lo, float hi, int decimals, std::string_view suffix) {
		return SliderOf(ui::Tr(label), "sandbox.game.settings", [this, field] { return &(m_editor.Doc().Game().*field); }, lo, hi, decimals, suffix);
	};
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(Card("card.visit", "sandbox.visit", MI::SPORTS_ESPORTS, [&] {
		return ui::Column().Gap(6.f).Children({
			Hint(ui::Tr("sandbox.visit.help")),
			ui::Button(ui::Tr("sandbox.play.walkthrough")).Id("visit.play").Icon(Ico(MI::PLAY_ARROW)).Class("small").Class("success").OnClick([this] { m_later.push_back([this] { StartGame(); }); }),
			Hint(ui::Tr("sandbox.visit.start.help")),
		});
	}));
	page.Child(Card("card.player", "sandbox.player", MI::DIRECTIONS_WALK, [&] {
		return ui::Column().Gap(6.f).Children({
			value("sandbox.walk", &GameSettings::walkSpeed, 0.5f, 12.f, 1, " m/s"),
			value("sandbox.run", &GameSettings::runSpeed, 1.f, 20.f, 1, " m/s"),
			value("sandbox.jump", &GameSettings::jumpSpeed, 0.f, 12.f, 1, " m/s"),
			value("sandbox.eyes", &GameSettings::eyeHeight, 0.5f, 2.5f, 2, " m"),
			value("sandbox.step.height", &GameSettings::stepHeight, 0.f, 0.8f, 2, " m"),
			value("sandbox.gravity", &GameSettings::gravity, 0.f, 30.f, 2, " m/s²"),
		});
	}));
	page.Child(Card("card.metrics", "sandbox.3c.metrics", MI::STRAIGHTEN, [&] {
		const GameSettings &g = m_editor.Doc().Game();
		ui::WidgetBuilder col = ui::Column().Gap(5.f);
		if (g.gravity > 0.01f) {
			const float jump = g.jumpSpeed * g.jumpSpeed / (2.f * g.gravity), air = 2.f * g.jumpSpeed / g.gravity;
			col.Child(ui::Label(ui::TrF("sandbox.3c.jump", jump, air)).FontSize(12.5f).WordWrap());
			col.Child(ui::Label(ui::TrF("sandbox.3c.ditch", g.walkSpeed * air, g.runSpeed * air)).FontSize(12.5f).WordWrap());
			col.Child(ui::Label(ui::TrF("sandbox.3c.obstacle", g.stepHeight, jump + g.stepHeight)).FontSize(12.5f).WordWrap());
		} else {
			col.Child(Hint(ui::Tr("sandbox.3c.no.gravity")));
		}
		col.Child(ui::Label(ui::TrF("sandbox.3c.passage", g.eyeHeight + 0.25f)).FontSize(12.5f).WordWrap());
		return col.Child(Hint(ui::Tr("sandbox.3c.help")));
	}));
	return page;
}

ui::WidgetBuilder SandboxApp::BehaviorPage(const Entity &e) {
	const EntityId id = e.id;
	const Behavior &b = e.behavior;
	constexpr std::string_view kUndo = "sandbox.behavior";
	const auto value = [&](std::string_view label, float Behavior::*field, float lo, float hi, int decimals, std::string_view suffix = {}) {
		return SliderOf(ui::Tr(label), std::string(kUndo), [this, id, field]() -> float * {
			Entity *t = m_editor.Doc().Find(id);
			return t ? &(t->behavior.*field) : nullptr;
		}, lo, hi, decimals, suffix);
	};
	const auto flag = [&](std::string_view label, bool Behavior::*field) {
		return SwitchOf(ui::Tr(label), std::string(kUndo), [this, id, field]() -> bool * {
			Entity *t = m_editor.Doc().Find(id);
			return t ? &(t->behavior.*field) : nullptr;
		});
	};
	const auto choice = [&]<typename E>(std::string_view label, E Behavior::*field, std::initializer_list<std::string_view> keys) {
		std::vector<std::string> options;
		for (const std::string_view key : keys)
			options.emplace_back(ui::Tr(key));
		return ChoiceOf(ui::Tr(label), std::move(options), [this, id, field] {
			const Entity *t = m_editor.Doc().Find(id);
			return t ? int(t->behavior.*field) : 0;
		}, [this, id, field, count = int(keys.size())](int i) { EditEntity(id, kUndo, false, [&](Entity &t) { t.behavior.*field = E(std::clamp(i, 0, count - 1)); }); });
	};
	const auto color = [&](std::string field, modeling::Color Behavior::*at) {
		return ColorField("behavior." + std::move(field), ui::Tr("sandbox.color"), id, [this, id, at] {
			const Entity *t = m_editor.Doc().Find(id);
			return t ? t->behavior.*at : modeling::Color{};
		}, [this, id, at](modeling::Color c) { EditEntity(id, kUndo, true, [&](Entity &t) { t.behavior.*at = c; }); });
	};
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(Card("card.body", "sandbox.body", MI::SPORTS_ESPORTS, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		col.Child(choice("sandbox.body", &Behavior::body, {"sandbox.body.solid", "sandbox.body.dynamic", "sandbox.body.ghost"}));
		if (b.body == BodyKind::Dynamic) {
			col.Child(value("sandbox.mass", &Behavior::mass, 0.1f, 200.f, 1, " kg"));
			col.Child(value("sandbox.bounce", &Behavior::bounce, 0.f, 1.f, 2));
			col.Child(value("sandbox.friction", &Behavior::friction, 0.f, 1.f, 2));
			col.Child(flag("sandbox.destructible.breaks.into.debris", &Behavior::destructible));
			if (b.destructible)
				col.Child(value("sandbox.break.speed", &Behavior::breakSpeed, 2.f, 40.f, 1, " m/s"));
			return col;
		}
		col.Child(Hint(ui::Tr(b.body == BodyKind::Solid ? "sandbox.solid.help" : "sandbox.ghost.help")));
		if (b.body == BodyKind::Ghost) {
			col.Child(ui::PropertyRow(ui::Tr("sandbox.event"), TextField("trigger.event", id, [this, id] {
				const Entity *t = m_editor.Doc().Find(id);
				return t ? std::string(t->behavior.triggerEvent) : std::string();
			}, [this, id](const std::string &text) { EditEntity(id, kUndo, true, [&](Entity &t) { t.behavior.triggerEvent = String(text); }); }).Width(kControlWidth).Placeholder(ui::Tr("sandbox.free.event.name"))));
			col.Child(flag("sandbox.once.per.game", &Behavior::triggerOnce));
		}
		return col;
	}));
	page.Child(Card("card.sound", "sandbox.sound", MI::VOLUME_UP, [&] {
		if (m_soundFiles.empty())
			m_soundFiles = m_sound.Files();
		std::vector<std::string> names{std::string(ui::Tr("sandbox.none"))};
		names.insert(names.end(), m_soundFiles.begin(), m_soundFiles.end());
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		col.Child(ChoiceOf(ui::Tr("sandbox.file"), std::move(names), [this, id] {
			const Entity *t = m_editor.Doc().Find(id);
			const auto it = std::ranges::find(m_soundFiles, t ? std::string(t->behavior.sound) : std::string());
			return it == m_soundFiles.end() ? 0 : int(it - m_soundFiles.begin()) + 1;
		}, [this, id](int i) { EditEntity(id, kUndo, false, [&](Entity &t) { t.behavior.sound = i <= 0 || size_t(i) > m_soundFiles.size() ? String() : String(m_soundFiles[size_t(i - 1)]); }); }));
		if (b.sound.IsEmpty())
			return col;
		col.Child(choice("sandbox.trigger", &Behavior::soundTrigger, {"sandbox.trigger.start", "sandbox.trigger.touch", "sandbox.trigger.use", "sandbox.trigger.script"}));
		col.Child(value("sandbox.volume", &Behavior::volume, 0.f, 2.f, 2));
		col.Child(flag("sandbox.loop", &Behavior::loop));
		return col.Child(flag("sandbox.spatial", &Behavior::spatial));
	}));
	page.Child(Card("card.light", "sandbox.light", MI::LIGHTBULB, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		col.Child(flag("sandbox.lamp.at.center", &Behavior::light));
		if (!b.light)
			return col;
		col.Child(choice("sandbox.type", &Behavior::lightKind, {"sandbox.light.point", "sandbox.light.spot"}));
		if (b.lightKind == LightKind::Spot) {
			col.Child(value("sandbox.angle", &Behavior::spotAngle, 5.f, 85.f, 0, "°"));
			col.Child(value("sandbox.penumbra", &Behavior::penumbra, 0.f, 1.f, 2));
		}
		col.Child(value("sandbox.intensity", &Behavior::lightIntensity, 0.f, 60.f, 1));
		col.Child(value("sandbox.range", &Behavior::lightRange, 1.f, 40.f, 1, " m"));
		col.Child(color("light", &Behavior::lightColor));
		ui::WidgetBuilder temperatures = ui::Row().Gap(5.f);
		for (const auto &[key, kelvin] : {std::pair<std::string_view, float>{"sandbox.light.warm", 2700.f}, {"sandbox.light.neutral", 5000.f}, {"sandbox.light.cold", 10000.f}})
			temperatures.Child(SmallButton(ui::Tr(key), [this, id, k = kelvin] { EditEntity(id, kUndo, false, [&](Entity &t) { t.behavior.lightColor = modeling::ColorFromTemperature(k); }); }).Grow().Tooltip(std::format("{:.0f} K", kelvin)));
		return col.Child(std::move(temperatures));
	}));
	page.Child(Card("card.particles", "sandbox.particles", MI::AUTO_AWESOME, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		col.Child(flag("sandbox.particle.emitter", &Behavior::particles));
		if (!b.particles)
			return col;
		col.Child(value("sandbox.particle.rate", &Behavior::particleRate, 1.f, 120.f, 0, " /s"));
		col.Child(value("sandbox.particle.speed", &Behavior::particleSpeed, 0.1f, 12.f, 1, " m/s"));
		col.Child(value("sandbox.particle.spread", &Behavior::particleSpread, 0.f, 3.1f, 2, " rad"));
		col.Child(value("sandbox.particle.life", &Behavior::particleLife, 0.1f, 8.f, 1, " s"));
		col.Child(value("sandbox.particle.size", &Behavior::particleSize, 0.01f, 0.8f, 2, " m"));
		return col.Child(color("particle", &Behavior::particleColor));
	}));
	return page;
}

} // namespace sandbox
