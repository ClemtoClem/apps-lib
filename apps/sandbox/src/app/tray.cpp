// Panneaux du dock du sandbox : inspecteur (entité, sélection, modèle, scène),
// structure, matériaux, balises, scènes, ressources et commandes — tous construits
// statiquement via le factory builder (`ui::WidgetBuilder`) et mis à jour par
// `Ui::Patch` ciblé quand leurs données changent.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

#include <sdl3/io/filesystem.hpp>

#include "sandbox/app/sandbox_app.hpp"
#include "ui_style.hpp"

namespace sandbox {

namespace {

sdl3::Color ToGfx(const modeling::Color &c) {
	return sdl3::Rgba(uint8_t(std::clamp(c.r, 0.f, 1.f) * 255.f), uint8_t(std::clamp(c.g, 0.f, 1.f) * 255.f), uint8_t(std::clamp(c.b, 0.f, 1.f) * 255.f));
}

modeling::Color ToModel(sdl3::Color c) { return {float(c.r) / 255.f, float(c.g) / 255.f, float(c.b) / 255.f, 1.f}; }

constexpr sdl3::Color kRed{226, 72, 72, 255}, kGreen{86, 196, 92, 255}, kBlue{76, 140, 236, 255}, kGray{150, 150, 160, 255};

/// Champ numérique d'un axe : légende au-dessus, glisser pour ajuster, cliquer pour taper.
ui::WidgetBuilder AxisField(std::string_view caption, float value, sdl3::Color accent, float step, int decimals, std::string_view suffix, float lo,
							float hi, bool disabled, std::function<void(float)> apply, sdl3::Color dim = kGray) {
	return ui::Column().Gap(2).Grow().Children({
		ui::Label(caption).FontSize(11.f).Color(dim).Ellipsis(),
		ui::SpinBox(lo, hi, step).Value(value).ShowValue(decimals, suffix).Swatch(accent).Height(26.f).Disabled(disabled).OnChange(std::move(apply)),
	});
}

/// Proportions liées : la cote modifiée entraîne les autres dans le même rapport.
math::FVector3 KeepRatio(const math::FVector3 &before, const math::FVector3 &after) {
	for (int i = 0; i < 3; ++i)
		if (std::abs(after[i] - before[i]) > 1e-7f && before[i] > 1e-6f) {
			const float k = after[i] / before[i];
			return {before.x * k, before.y * k, before.z * k};
		}
	return after;
}

} // namespace

void SandboxApp::ShowPanel(std::string_view id) {
	using Side = ui::DockLayout::Side;
	Side side = m_dock.Find(id);
	if (side == Side::Count) { // panneau absent de l'espace courant : ajouté à sa région habituelle
		const bool work = id == "viewport" || id == "overlay" || id == "script";
		const bool left = id == "outliner" || id == "scenes";
		const bool right = id == "entity" || id == "materials" || id == "tags";
		side = work ? Side::Center : left ? Side::Left : right ? Side::Right : Side::Bottom;
		std::vector<ui::DockTab> tabs = m_dock.Tabs(side);
		for (const ui::DockTab &t : PanelCatalog())
			if (t.id == id)
				tabs.push_back(t);
		m_dock.SetTabs(side, std::move(tabs));
	}
	m_dock.Show(side);
	m_dock.Activate(side, id);
	if (id == "viewport" || id == "overlay" || id == "script")
		m_workspace = std::string(id);
	RequestDockRebuild();
}

// ── Inspecteur ───────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildSceneSettings() {
	Document &doc = m_editor.Doc();
	EnvironmentSettings &env = doc.Environment();
	constexpr float kControlW = 170.f;
	const auto slider = [&](float lo, float hi, float &value, int decimals, std::string_view suffix = {}) {
		return ui::Slider(lo, hi).Bind(value).ShowValue(decimals, suffix).Width(kControlW);
	};
	ui::WidgetBuilder col = ui::Column().Gap(4);
	col.Child(ui::Section(ui::Tr("sandbox.inferences"), ui::icons::Codepoint(ui::icons::MaterialIcons::GPS_FIXED)).Id("inspector.sec.inference"));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.axes.from.previous.point"), ui::Switch().Bind(m_editor.inference.inferAxes)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.origin"), ui::Switch().Bind(m_editor.inference.inferOrigin)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.ground.grid"), slider(0.f, 1.f, m_editor.inference.gridStep, 2, " m")));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.angle.step"), slider(0.f, 90.f, m_editor.inference.angleStepDeg, 0, "°")));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.tolerance"), slider(4.f, 24.f, m_editor.inference.pixelTolerance, 0, " px")));
	col.Child(ui::Section(ui::Tr("sandbox.environment"), ui::icons::Codepoint(ui::icons::MaterialIcons::WB_SUNNY)).Id("inspector.sec.env"));
	// Ambiances prêtes à l'emploi (comme les WorldEnvironment de Godot).
	ui::WidgetBuilder presets = ui::Flow().Gap(4);
	for (const auto &[name, preset] : EnvironmentPresets())
		presets.Child(ui::Button(std::string(ui::Tr(name))).FontSize(11.f).Padding(math::Sides{8.f, 4.f, 8.f, 4.f})
						  .OnClick([this, preset] { m_editor.Change("Ambiance", false); m_editor.Doc().Environment() = preset; m_editor.Doc().Touch(); }));
	col.Child(presets);
	col.Child(ui::PropertyRow(ui::Tr("sandbox.time.of.day"), slider(5.f, 21.f, env.sunHour, 1, " h")));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.sun"), slider(0.f, 5.f, env.sunIntensity, 2)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.sky"), slider(0.f, 2.f, env.ambient, 2)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.fog"), slider(0.f, 0.2f, env.fogDensity, 3)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.exposure"), slider(0.2f, 3.f, env.exposure, 2)));
	// Audio d'environnement : son en boucle et réverbération.
	col.Child(ui::Section(ui::Tr("sandbox.ambient.audio"), ui::icons::Codepoint(ui::icons::MaterialIcons::VOLUME_UP)).Id("inspector.sec.ambient"));
	std::vector<std::string> sounds{std::string(ui::Tr("sandbox.none"))};
	int soundIndex = 0;
	for (const std::string &f : m_sound.Files()) {
		sounds.push_back(f);
		if (f == env.ambientSound.c_str())
			soundIndex = int(sounds.size()) - 1;
	}
	col.Child(ui::PropertyRow(ui::Tr("sandbox.ambient.sound"), ui::ComboBox().Options(sounds).SelectedIndex(soundIndex).Width(kControlW)
										 .OnIndexChanged([this](int i) {
											 const std::vector<std::string> files = m_sound.Files();
											 m_editor.Change("Son d'ambiance", false);
											 m_editor.Doc().Environment().ambientSound = i <= 0 || size_t(i - 1) >= files.size() ? String() : String(files[size_t(i - 1)]);
											 m_editor.Doc().Touch();
										 })));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.ambient.volume"), slider(0.f, 1.5f, env.ambientVolume, 2)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.reverb.mix"), slider(0.f, 1.f, env.reverbMix, 2)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.reverb.room"), slider(0.f, 1.f, env.reverbRoom, 2)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.reverb.damping"), slider(0.f, 1.f, env.reverbDamping, 2)));
	col.Child(ui::Section(ui::Tr("sandbox.rendering"), ui::icons::Codepoint(ui::icons::MaterialIcons::TUNE)).Id("inspector.sec.render"));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.quality"), ui::ComboBox().Id("inspector.quality").Options({std::string(ui::Tr("sandbox.low")), std::string(ui::Tr("sandbox.medium")), std::string(ui::Tr("sandbox.high")), std::string(ui::Tr("sandbox.ultra"))}).SelectedIndex(int(m_display.quality))
											 .OnIndexChanged([this](int i) { m_display.quality = RenderQuality(i); }).Width(kControlW)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.triangle.budget"),
							  ui::Slider(1000.f, 1000000.f).Id("inspector.budget.slider").Value(float(m_display.triangleBudget)).ShowValue(0)
								  .OnChange([this](float v) { m_display.triangleBudget = int(std::lround(v)); }).Width(kControlW))
				  .Id("inspector.budget").Tooltip(std::string(ui::Tr("sandbox.warns.when.the.model.exceeds.this.number.of"))));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.shadows"), ui::Switch().Bind(m_display.shadows)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.lamps"), ui::Switch().Bind(m_display.lamps)));
	return col;
}

ui::WidgetBuilder SandboxApp::BuildEntityInspector(Entity &e) {
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	const EntityId id = e.id;
	const ui::Theme &th = Theme();
	ui::WidgetBuilder col = ui::Column().Gap(6);
	col.Child(ui::Section(ui::Tr("sandbox.group.2"), icon::Entity));
	const auto rename = [this, id] {
		Entity *target = m_editor.Doc().Find(id);
		if (target && !m_nameEdit.empty() && m_nameEdit != target->name.c_str()) {
			m_editor.Checkpoint("Renommer");
			target->name = String(m_nameEdit.c_str());
			m_editor.Doc().Touch();
		}
	};
	col.Child(ui::LineEdit().Id("entity.name").Bind(m_nameEdit).Placeholder(std::string(ui::Tr("sandbox.group.name"))).OnSubmit(rename).OnLoseFocus(rename));
	std::vector<std::string> tagNames;
	for (const Tag &t : doc.Tags())
		tagNames.push_back(t.name.c_str());
	const int tag = tagNames.empty() ? -1 : int(std::min<size_t>(e.tag, tagNames.size() - 1));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.tag"), ui::ComboBox().Options(std::move(tagNames)).SelectedIndex(tag).Width(170.f).OnIndexChanged([this, id](int i) {
		if (Entity *target = m_editor.Doc().Find(id)) {
			m_editor.Checkpoint("Balise");
			target->tag = uint32_t(i);
			m_editor.Doc().Touch();
		}
	})));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.visible"), ui::Switch().Selected(e.visible).OnClick([this, id] {
		if (Entity *target = m_editor.Doc().Find(id)) {
			m_editor.Checkpoint(target->visible ? "Masquer" : "Afficher");
			target->visible = !target->visible;
			m_editor.Doc().Touch();
		}
	})));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.locked"), ui::Switch().Selected(e.locked).OnClick([this, id] {
		if (Entity *target = m_editor.Doc().Find(id)) {
			m_editor.Checkpoint(target->locked ? "Déverrouiller" : "Verrouiller");
			target->locked = !target->locked;
			m_editor.Doc().Touch();
		}
	})));
	if (const ComponentDef *def = doc.FindComponent(e.component)) {
		const size_t n = doc.InstanceCount(def->id);
		col.Child(ui::Label(ui::TrF("sandbox.component.instance", def->name.c_str(), n, n > 1 ? "s" : "")).WordWrap().Color(th.accent).FontSize(12.f));
		col.Child(ui::Button(ui::Tr("sandbox.make.unique")).OnClick([this] { (void)m_editor.MakeUnique(); }));
	} else {
		col.Child(ui::Button(ui::Tr("sandbox.make.component")).OnClick([this] { (void)m_editor.MakeComponent(); }));
	}
	col.Child(ui::Section(ui::Tr("sandbox.position.and.size"), ui::icons::Codepoint(ui::icons::MaterialIcons::TRANSFORM)));
	const Editor::Placement p = ed.EntityPlacement(id).Unwrap();
	const bool locked = e.locked;
	const auto place = [this, id](std::string_view label, auto &&edit) {
		return [this, id, label = String(label), edit](float v) {
			const Option<Editor::Placement> current = m_editor.EntityPlacement(id);
			if (!current)
				return;
			Editor::Placement next = *current;
			edit(next, *current, v);
			(void)m_editor.SetEntityPlacement(id, next, label, Ui().MouseDown());
		};
	};
	const auto sized = [this](Editor::Placement &next, const Editor::Placement &before) {
		if (m_lockRatio)
			next.size = KeepRatio(before.size, next.size);
	};
	col.Child(ui::Row().Gap(6).Children({
		AxisField(ui::Tr("sandbox.x"), p.position.x, kRed, 0.01f, 3, " m", -1e6f, 1e6f, locked, place("Déplacer le groupe", [](auto &n, auto &, float v) { n.position.x = v; })),
		AxisField(ui::Tr("sandbox.z"), p.position.z, kGreen, 0.01f, 3, " m", -1e6f, 1e6f, locked, place("Déplacer le groupe", [](auto &n, auto &, float v) { n.position.z = v; })),
		AxisField(ui::Tr("sandbox.height"), p.position.y, kBlue, 0.01f, 3, " m", -1e6f, 1e6f, locked, place("Déplacer le groupe", [](auto &n, auto &, float v) { n.position.y = v; })),
	}));
	col.Child(ui::Row().Children({AxisField(ui::Tr("sandbox.rotation.around.vertical.axis"), p.yawDegrees, kGray, 0.5f, 1, "°", -360.f, 360.f, locked,
											place("Tourner le groupe", [](auto &n, auto &, float v) { n.yawDegrees = v; }))}));
	col.Child(ui::Row().Gap(6).Children({
		AxisField(ui::Tr("sandbox.width"), p.size.x, kRed, 0.01f, 3, " m", 0.001f, 1e6f, locked, place("Dimensions du groupe", [sized](auto &n, auto &b, float v) { n.size.x = v; sized(n, b); })),
		AxisField(ui::Tr("sandbox.depth"), p.size.z, kGreen, 0.01f, 3, " m", 0.001f, 1e6f, locked, place("Dimensions du groupe", [sized](auto &n, auto &b, float v) { n.size.z = v; sized(n, b); })),
		AxisField(ui::Tr("sandbox.height"), p.size.y, kBlue, 0.01f, 3, " m", 0.001f, 1e6f, locked, place("Dimensions du groupe", [sized](auto &n, auto &b, float v) { n.size.y = v; sized(n, b); })),
	}));
	col.Child(ui::Checkbox(ui::Tr("sandbox.lock.proportions")).Bind(m_lockRatio));
	if (locked)
		col.Child(ui::Label(ui::Tr("sandbox.group.locked.unlock.it.to.edit.it")).WordWrap().Color(th.warning).FontSize(12.f));
	col.Child(ui::Label(ui::TrF("sandbox.faces.edges", e.model.FaceCount(), e.model.EdgeCount())).Color(th.textDim).FontSize(12.f));
	// LOD : simplification au-delà d'une distance à la caméra.
	col.Child(ui::PropertyRow(ui::Tr("sandbox.lod.distance"), ui::SpinBox(0.f, 1000.f, 1.f).Value(e.lodDistance).ShowValue(0, " m").Width(170.f)
										 .OnChange([this, id](float v) {
											 if (Entity *t = m_editor.Doc().Find(id)) {
												 m_editor.Change("LOD", true);
												 t->lodDistance = v;
												 m_editor.Doc().Touch();
											 }
										 })));
	col.Child(ui::Row().Gap(8).Children({
		ui::Button(ui::Tr("sandbox.open.2")).Grow().OnClick([this, id] { (void)m_editor.OpenGroup(id); }),
		ui::Button(ui::Tr("sandbox.explode")).Grow().OnClick([this] { (void)m_editor.ExplodeSelection(); }),
	}));
	return col;
}

ui::WidgetBuilder SandboxApp::BuildSelectionInspector() {
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	const modeling::Model &model = ed.ActiveModel();
	const modeling::Selection &sel = ed.Selection();
	const ui::Theme &th = Theme();
	ui::WidgetBuilder col = ui::Column().Gap(6);
	col.Child(ui::Section(ui::Tr("sandbox.selection"), icon::Entity));
	float area = 0.f, length = 0.f;
	size_t tris = 0;
	for (modeling::FaceId f : sel.faces) {
		area += model.FaceArea(f);
		if (f < model.Faces().size() && model.Faces()[f].outer.size() >= 3)
			tris += model.Faces()[f].outer.size() - 2 + 2 * model.Faces()[f].holes.size();
	}
	for (modeling::EdgeId e : sel.edges)
		length += model.Position(model.Edges()[e].a).Distance(model.Position(model.Edges()[e].b));
	col.Child(ui::Label(ui::TrF("sandbox.face.s.edge.s.triangles", sel.faces.size(), sel.edges.size(), tris)));
	if (!sel.faces.empty())
		col.Child(ui::Label(ui::TrF("sandbox.area.m2", area)).Color(th.textDim));
	if (!sel.edges.empty())
		col.Child(ui::Label(ui::TrArg("sandbox.length", modeling::FormatLength(length).c_str())).Color(th.textDim));
	if (const Option<math::FAABB> box = ed.SelectionBounds()) {
		const math::FVector3 size = box->max - box->min;
		col.Child(ui::Section(ui::Tr("sandbox.dimensions"), ui::icons::Codepoint(ui::icons::MaterialIcons::STRAIGHTEN)));
		const auto resize = [this](int axis) {
			return [this, axis](float v) {
				const Option<math::FAABB> now = m_editor.SelectionBounds();
				if (!now)
					return;
				const math::FVector3 before = now->max - now->min;
				math::FVector3 next = before;
				next[axis] = v;
				if (m_lockRatio)
					next = KeepRatio(before, next);
				(void)m_editor.ResizeSelection(next, "Dimensions", Ui().MouseDown());
			};
		};
		col.Child(ui::Row().Gap(6).Children({
			AxisField(ui::Tr("sandbox.width"), size.x, kRed, 0.01f, 3, " m", 0.f, 1e6f, false, resize(0)),
			AxisField(ui::Tr("sandbox.depth"), size.z, kGreen, 0.01f, 3, " m", 0.f, 1e6f, false, resize(2)),
			AxisField(ui::Tr("sandbox.height"), size.y, kBlue, 0.01f, 3, " m", 0.f, 1e6f, false, resize(1)),
		}));
		col.Child(ui::Checkbox(ui::Tr("sandbox.lock.proportions")).Bind(m_lockRatio));
	}
	if (sel.faces.size() == 1) {
		const uint32_t m = model.Faces()[sel.faces[0]].material;
		col.Child(ui::Label(ui::TrArg("sandbox.material", m < doc.Materials().size() ? std::string_view(doc.Materials()[m].name.c_str()) : ui::Tr("sandbox.default"))).Color(th.textDim));
	}
	// Édition UV des faces sélectionnées : échelle, décalage, rotation (première face).
	if (!sel.faces.empty()) {
		col.Child(ui::Section(ui::Tr("sandbox.uv.editing"), ui::icons::Codepoint(ui::icons::MaterialIcons::GRID_ON)));
		modeling::Face &face = ed.ActiveModel().Faces()[sel.faces[0]];
		const auto commit = [this] {
			m_editor.Change("UV", true);
			m_editor.ActiveModel().Touch();
		};
		col.Child(ui::VectorField(ui::Tr("sandbox.uv.scale"), std::span<const float>(&face.uvScale.x, 2), 0.01f, 2,
								  [this, commit](int axis, float v) {
									  if (m_editor.Selection().faces.empty())
										  return;
									  for (modeling::FaceId f : m_editor.Selection().faces)
										  if (m_editor.ActiveModel().IsAlive(f))
											  (&m_editor.ActiveModel().Faces()[f].uvScale.x)[axis] = std::max(0.01f, v);
									  commit();
								  }));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.uv.rotation"), ui::SpinBox(-360.f, 360.f, 1.f).Value(face.uvRotation * math::RAD2DEG).ShowValue(0, "°").Width(170.f)
											 .OnChange([this, commit](float deg) {
												 if (m_editor.Selection().faces.empty())
													 return;
												 for (modeling::FaceId f : m_editor.Selection().faces)
													 if (m_editor.ActiveModel().IsAlive(f))
														 m_editor.ActiveModel().Faces()[f].uvRotation = deg * math::DEG2RAD;
												 commit();
											 })));
		col.Child(ui::Row().Gap(6).Children({
			ui::Button(ui::Tr("sandbox.fit.uv")).Grow().OnClick([this] { m_editor.FitUvSelection(); }),
			ui::Button(ui::Tr("sandbox.reset.uv")).Grow().OnClick([this] { m_editor.ResetUvSelection(); }),
		}));
	}
	col.Child(ui::Row().Gap(8).Children({
		ui::Button(ui::Tr("sandbox.group")).Grow().Disabled(ed.Context() != kRootId).OnClick([this] { (void)m_editor.GroupSelection(); }),
		ui::DangerButton(ui::Tr("sandbox.delete")).Grow().OnClick([this] { (void)m_editor.DeleteSelection(); }),
	}));
	if (sel.faces.size() == 2)
		col.Child(ui::Button(ui::Tr("sandbox.loft")).OnClick([this] { (void)m_editor.LoftSelection(); }));
	return col;
}

ui::WidgetBuilder SandboxApp::BuildModelInspector() {
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	const ui::Theme &th = Theme();
	ui::WidgetBuilder col = ui::Column().Gap(6);
	col.Child(ui::Section(ui::Tr(ed.Context() == kRootId ? "Modèle" : "Groupe ouvert"), ui::icons::Codepoint(ui::icons::MaterialIcons::INFO)));
	col.Child(ui::Label(ui::TrF("sandbox.faces.edges.triangles", doc.Root().FaceCount(), doc.Root().EdgeCount(), doc.Root().TriangleCount())));
	col.Child(ui::Label(ui::TrF("sandbox.mesh.memory", modeling::FormatBytes(doc.Root().MemoryEstimate()).c_str())).Color(th.textDim).FontSize(12.f));
	if (doc.Root().TriangleCount() > size_t(std::max(0, m_display.triangleBudget)))
		col.Child(ui::Label(ui::TrF("sandbox.triangle.budget.exceeded", doc.Root().TriangleCount(), m_display.triangleBudget)).WordWrap().Color(th.warning).FontSize(12.f));
	if (const modeling::Model::TopologyInfo topo = doc.Root().Topology(); topo.nonManifoldEdges || topo.openEdges)
		col.Child(ui::Label(ui::TrF("sandbox.topology.non.manifold.edge.s.border.edge.s", topo.nonManifoldEdges, topo.openEdges))
					  .WordWrap().Color(th.warning).FontSize(12.f));
	col.Child(ui::Label(ui::TrF("sandbox.groups.materials.scenes", doc.Entities().size(), doc.Materials().size(), doc.Views().size())).Color(th.textDim));
	if (const math::FAABB box = doc.Bounds(); box.min.x <= box.max.x)
		col.Child(ui::Label(ui::TrF("sandbox.footprint", modeling::FormatLength(box.max.x - box.min.x).c_str(), modeling::FormatLength(box.max.z - box.min.z).c_str(),
										modeling::FormatLength(box.max.y - box.min.y).c_str()))
					  .Color(th.textDim).FontSize(12.f));
	if (!doc.Entities().empty()) {
		std::vector<std::pair<size_t, const Entity *>> heavy;
		size_t total = doc.Root().TriangleCount();
		for (const Entity &e : doc.Entities()) {
			const size_t tris = e.model.TriangleCount();
			total += tris;
			heavy.emplace_back(tris, &e);
		}
		std::ranges::sort(heavy, std::greater<>{}, &std::pair<size_t, const Entity *>::first);
		col.Child(ui::Section(ui::Tr("sandbox.diagnostics"), ui::icons::Codepoint(ui::icons::MaterialIcons::SPEED)));
		col.Child(ui::Label(ui::TrF("sandbox.triangles.in.total.budget", total, m_display.triangleBudget))
					  .Color(total > size_t(std::max(0, m_display.triangleBudget)) ? th.warning : th.textDim)
					  .FontSize(12.f));
		for (size_t i = 0; i < heavy.size() && i < 8 && heavy[i].first > 0; ++i) {
			const Entity &e = *heavy[i].second;
			const float share = total ? float(heavy[i].first) / float(total) : 0.f;
			const EntityId id = e.id;
			col.Child(ui::Row().Gap(6).Children({
				ui::Button(std::string(e.name.c_str())).Grow().Tooltip(std::string(ui::Tr("sandbox.select.this.group"))).OnClick([this, id] { m_editor.SelectEntity(id); }),
				ui::Label(std::format("{} tris · {:.0f} %", heavy[i].first, share * 100.f)).Color(share > 0.25f ? th.warning : th.textDim).FontSize(12.f),
			}));
		}
	}
	col.Child(ui::Label(ui::Tr("sandbox.click.a.face.an.edge.or.a.group.double.click.open.2"))
				  .WordWrap().Color(th.textDim).FontSize(12.f));
	col.Child(BuildSceneSettings());
	return col;
}

ui::WidgetBuilder SandboxApp::BuildEntityPanelWidget() {
	if (m_workspace == "overlay")
		return BuildOverlayPanel();
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	ui::WidgetBuilder col = ui::Column().Gap(6);
	Entity *entity = ed.SelectedEntities().size() == 1 ? doc.Find(ed.SelectedEntities().front()) : nullptr;
	if (entity) {
		if (m_nameFor != entity->id) {
			m_nameFor = entity->id;
			m_nameEdit = entity->name.c_str();
		}
		col.Child(BuildEntityInspector(*entity));
	} else if (!ed.Selection().IsEmpty()) {
		col.Child(BuildSelectionInspector());
	} else {
		col.Child(BuildModelInspector());
	}
	if (entity || ed.Selection().IsEmpty()) {
		col.Child(BuildBehaviorWidget());
		col.Child(BuildScriptSectionWidget());
		col.Child(BuildScriptParamsWidget());
	}
	return col;
}

// ── Balises, scènes, matériaux, commandes ──────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildTagsPanelWidget() {
	Document &doc = m_editor.Doc();
	ui::WidgetBuilder col = ui::Column().Gap(4);
	col.Child(ui::Section(ui::Tr("sandbox.tags"), icon::Tag));
	col.Child(ui::Label(ui::Tr("sandbox.tags.help")).WordWrap().Color(Theme().textDim).FontSize(12.f));
	for (size_t i = 0; i < doc.Tags().size(); ++i) {
		Tag &t = doc.Tags()[i];
		size_t count = 0;
		for (const Entity &e : doc.Entities())
			count += e.tag == i ? 1 : 0;
		col.Child(ui::Checkbox(std::format("{} ({})", t.name.c_str(), count)).Selected(t.visible).OnClick([this, i] {
			if (i < m_editor.Doc().Tags().size()) {
				m_editor.Change("Balise", false);
				m_editor.Doc().Tags()[i].visible = !m_editor.Doc().Tags()[i].visible;
				m_editor.Doc().Touch();
			}
		}));
	}
	col.Child(ui::Row().Gap(8).Children({
		ui::LineEdit().Bind(m_newTag).Placeholder(ui::Tr("sandbox.new.tag")).Grow(),
		ui::Button(ui::Tr("sandbox.add.tag")).Disabled(m_newTag.empty()).OnClick([this] {
			m_editor.Checkpoint("Nouvelle balise");
			m_editor.Doc().Tags().push_back({String(m_newTag.c_str()), true});
			m_newTag.clear();
		}),
	}));
	return col;
}

ui::WidgetBuilder SandboxApp::BuildScenesPanelWidget() {
	Document &doc = m_editor.Doc();
	ui::WidgetBuilder col = ui::Column().Gap(4);
	col.Child(ui::Section(ui::Tr("sandbox.scenes"), icon::Scenes));
	col.Child(ui::Label(ui::Tr("sandbox.scenes.help")).WordWrap().Color(Theme().textDim).FontSize(12.f));
	for (size_t i = 0; i < doc.Views().size(); ++i) {
		const SceneView &v = doc.Views()[i];
		col.Child(ui::Row().Gap(8).Children({
			ui::Button(std::format("{}{}", v.name.c_str(), v.orthographic ? " · " + std::string(ui::Tr("sandbox.parallel")) : "")).Grow().OnClick([this, i] {
				if (i < m_editor.Doc().Views().size())
					m_editor.camera.Restore(m_editor.Doc().Views()[i]);
			}),
			ui::ToolButton(ui::icons::Codepoint(ui::icons::MaterialIcons::DELETE)).Tooltip(ui::Tr("sandbox.delete.scene")).OnClick([this, i] {
				if (i < m_editor.Doc().Views().size()) {
					m_editor.Checkpoint("Supprimer la scène");
					m_editor.Doc().Views().erase(m_editor.Doc().Views().begin() + std::ptrdiff_t(i));
				}
			}),
		}));
	}
	col.Child(ui::Row().Gap(8).Children({
		ui::LineEdit().Bind(m_newView).Placeholder(ui::Tr("sandbox.scene.name")).Grow(),
		ui::Button(ui::Tr("sandbox.add.current.view")).OnClick([this] {
			m_editor.Checkpoint("Ajouter une scène");
			m_editor.Doc().Views().push_back(m_editor.camera.Save(m_newView.empty() ? String::Format("Scène {}", m_editor.Doc().Views().size() + 1)
																					  : String(m_newView.c_str())));
			m_newView.clear();
		}),
	}));
	return col;
}

ui::WidgetBuilder SandboxApp::BuildMaterialsPanel() {
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	const ui::Theme &th = Theme();
	ui::WidgetBuilder col = ui::Column().Gap(6);
	col.Child(ui::Section(ui::Tr("sandbox.materials"), icon::Materials));
	col.Child(ui::Label(ui::Tr("sandbox.materials.help")).WordWrap().Color(th.textDim).FontSize(12.f));
	ui::WidgetBuilder flow = ui::Flow().Gap(8.f);
	for (size_t i = 0; i < doc.Materials().size(); ++i) {
		const modeling::Material &m = doc.Materials()[i];
		const bool active = ed.material == i;
		flow.Child(ui::Column().Width(66.f).Gap(2.f).AlignItems(ui::Align::Center).Children({
			ui::ToolButton(ui::icons::Codepoint(ui::icons::MaterialIcons::CIRCLE)).Id("mat." + std::to_string(i)).Width(48.f).Height(48.f)
				.Tooltip(std::string(m.name.c_str())).Swatch(ToGfx(m.color)).Selected(active).OnClick([this, i] {
					m_editor.PaintSelection(uint32_t(i));
					if (i < m_editor.Doc().Materials().size()) {
						m_pickColor = ToGfx(m_editor.Doc().Materials()[i].color);
						if (m_editor.Selection().IsEmpty() && m_editor.SelectedEntities().empty())
							m_editor.SetTool(modeling::ToolKind::PAINT);
					}
				}),
			ui::Label(std::string(m.name.c_str())).FontSize(11.f).Color(th.textDim).Ellipsis().Width(64.f).TextAlign(ui::TextAlign::Center),
		}));
	}
	col.Child(std::move(flow));
	col.Child(ui::Section(ui::Tr("sandbox.color"), ui::icons::Codepoint(ui::icons::MaterialIcons::PALETTE)));
	col.Child(ui::ColorPicker("material.color", m_pickColor, 150.f));
	col.Child(ui::Row().Gap(8).Children({
		ui::Button(ui::Tr("sandbox.apply")).Grow().OnClick([this] {
			m_editor.Checkpoint("Couleur du matériau");
			m_editor.Doc().SetMaterialColor(m_editor.material, ToModel(m_pickColor));
		}),
		ui::Button(ui::Tr("sandbox.new.material")).Grow().OnClick([this] {
			m_editor.Checkpoint("Nouveau matériau");
			m_editor.material = m_editor.Doc().AddMaterial(String::Format("Matériau {}", m_editor.Doc().Materials().size() + 1), ToModel(m_pickColor));
		}),
	}));
	if (ed.material < doc.Materials().size()) {
		const uint32_t index = ed.material;
		Editor *edp = &m_editor;
		const modeling::Material &mat = doc.Materials()[index];
		static constexpr std::array<std::string_view, 7> kKinds = {"Plastique", "Métal", "Verre", "Émissif", "Uni (sans éclairage)", "Damier (placeholder)", "PBR"};
		col.Child(ui::Section(ui::Tr("sandbox.material.rendering"), icon::Materials));
		col.Child(ui::SettingRow(ui::Tr("Type"), "").Child(
			ui::ComboBox().Id("material.kind").Options({kKinds[0], kKinds[1], kKinds[2], kKinds[3], kKinds[4], kKinds[5], kKinds[6]})
				.SelectedIndex(int(mat.kind)).OnIndexChanged([this, edp, index](int i) {
					if (index >= edp->Doc().Materials().size())
						return;
					edp->Change("Rendu du matériau", false);
					edp->Doc().Materials()[index].kind = modeling::MaterialKind(i);
					edp->Doc().SyncMaterials();
					edp->Doc().Touch();
				}).Width(170.f)));
		const auto matSlider = [&](std::string_view label, float value, float lo, float hi, float step, std::function<void(modeling::Material &, float)> set, std::string_view suffix = {}) {
			return ui::PropertyRow(label, ui::Slider(lo, hi).Value(value).Step(step).ShowValue(2, suffix).Width(160.f).OnChange([this, edp, index, set](float v) {
				if (index < edp->Doc().Materials().size()) {
					edp->Change("Rendu du matériau", true);
					set(edp->Doc().Materials()[index], v);
					edp->Doc().SyncMaterials();
					edp->Doc().Touch();
				}
			}));
		};
		col.Child(matSlider(ui::Tr("sandbox.roughness"), mat.roughness, 0.02f, 1.f, 0.01f, [](modeling::Material &m, float v) { m.roughness = v; }));
		col.Child(matSlider(ui::Tr("sandbox.metallic"), mat.metallic, 0.f, 1.f, 0.01f, [](modeling::Material &m, float v) { m.metallic = v; }));
		col.Child(matSlider(ui::Tr("sandbox.intensity"), mat.strength, 0.f, 20.f, 0.1f, [](modeling::Material &m, float v) { m.strength = v; }));
		col.Child(matSlider(ui::Tr("sandbox.opacity"), mat.color.a, 0.05f, 1.f, 0.01f, [](modeling::Material &m, float v) { m.color.a = v; }));
		col.Child(matSlider(ui::Tr("sandbox.texture.scale"), mat.textureScale, 0.05f, 10.f, 0.05f, [](modeling::Material &m, float v) { m.textureScale = v; }, " m"));
	}
	return col;
}

ui::WidgetBuilder SandboxApp::BuildCommandsPanelWidget() {
	Editor &ed = m_editor;
	const History &h = ed.Undos();
	const std::vector<String> undo = h.UndoLabels();
	const std::vector<String> redo = h.RedoLabels();
	ui::WidgetBuilder col = ui::Column().Gap(3);
	col.Child(ui::Section(ui::Tr("sandbox.commands"), ui::icons::Codepoint(ui::icons::MaterialIcons::HISTORY)));
	col.Child(ui::Label(ui::Tr("sandbox.commands.help")).WordWrap().Color(Theme().textDim).FontSize(11.f));
	col.Child(ui::Row().Gap(6).Children({
		ui::Button(ui::Tr("sandbox.undo.short")).Disabled(!h.CanUndo()).OnClick([this] { (void)m_editor.Undo(); }),
		ui::Button(ui::Tr("sandbox.redo.short")).Disabled(!h.CanRedo()).OnClick([this] { (void)m_editor.Redo(); }),
		ui::Button(ui::Tr("sandbox.clear")).Disabled(!h.CanUndo() && !h.CanRedo()).OnClick([this] { m_editor.ClearHistory(); }),
	}));
	const auto list = [&](std::string_view title, const std::vector<String> &labels, bool isRedo) {
		if (labels.empty())
			return;
		col.Child(ui::Text(std::format("{} — {} étape{}", title, labels.size(), labels.size() > 1 ? "s" : "")).Class("muted").FontSize(11.f));
		for (size_t i = 0; i < labels.size(); ++i)
			col.Child(ui::Selectable(std::string(labels[i].c_str())).OnClick([this, i, isRedo] {
				for (size_t k = 0; k <= i; ++k)
					(void)(isRedo ? m_editor.Redo() : m_editor.Undo());
			}));
	};
	list(ui::Tr("sandbox.undo.short"), undo, false);
	list(ui::Tr("sandbox.redo.short"), redo, true);
	if (undo.empty() && redo.empty())
		col.Child(ui::Text(ui::Tr("sandbox.no.command.yet")).Class("muted").FontSize(12.f));
	return col;
}

// ── Structure (Outliner) ────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildOutlinerPanel() {
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	const ui::Theme &th = Theme();
	ui::WidgetBuilder col = ui::Column().Gap(3);
	col.Child(ui::Section(ui::Tr("sandbox.structure"), icon::Outline));
	col.Child(ui::Label(ui::Tr("sandbox.outliner.help")).WordWrap().Color(th.textDim).FontSize(11.f));
	col.Child(ui::LineEdit().Id("outliner.filter").Bind(m_outlinerFilter).Placeholder(ui::Tr("sandbox.filter.by.name")));
	const auto lower = [](std::string_view s) {
		std::string out(s);
		std::ranges::transform(out, out.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
		return out;
	};
	const bool filtering = !m_outlinerFilter.empty();
	const std::string needle = filtering ? lower(m_outlinerFilter) : std::string();
	const auto nameMatches = [&](EntityId id) -> bool {
		const Entity *e = doc.Find(id);
		return e && lower(e->name.c_str()).find(needle) != std::string::npos;
	};
	const std::function<bool(EntityId)> subtreeMatches = [&](EntityId id) -> bool {
		if (nameMatches(id))
			return true;
		for (EntityId child : doc.Children(id))
			if (subtreeMatches(child))
				return true;
		return false;
	};
	// Ligne racine (géométrie libre).
	col.Child(ui::Box().DropTarget([this](std::string payload) {
		if (payload.starts_with("entity:")) {
			const EntityId id = EntityId(std::stoull(payload.substr(7)));
			if (m_editor.Reparent(id, 0)) {
				m_collapsed.erase(0);
				m_editor.Doc().Touch();
			}
		}
	}).Child(ui::Row().Gap(6).AlignItems(ui::Align::Center).Padding(math::Sides{4.f, 3.f, 4.f, 3.f}).Background(ed.Context() == kRootId ? sdl3::WithAlpha(th.accent, 45) : th.widget)
				 .Children({
					 ui::ImageView(ui::icons::Codepoint(ui::icons::MaterialIcons::CATEGORY)).Width(18.f).Height(18.f),
					 ui::Column().Grow().Gap(0).Children({
						 ui::Label(std::to_string(doc.Root().FaceCount()) + " " + std::string(ui::Tr("sandbox.faces")) + " · " + std::string(ui::Tr("sandbox.free.geometry"))).FontSize(13.f).Ellipsis(),
						 ui::Label(ui::Tr("sandbox.model.root")).FontSize(10.5f).Color(th.textDim).Ellipsis(),
					 }),
					 ui::Button(ui::Tr("sandbox.edit.root")).FontSize(11.f).Height(24.f).OnClick([this] {
						 m_editor.CloseAllGroups();
						 m_editor.ClearSelection();
					 }),
				 })));
	const bool dragging = m_dragNode != 0 && Ui().MouseDown() && std::abs(Ui().MouseY() - m_dragFromY) > 4.f;
	if (!dragging)
		m_dropTarget = ~EntityId(0);
	std::function<void(EntityId, int)> addNode = [&](EntityId id, int depth) {
		Entity *e = doc.Find(id);
		if (!e)
			return;
		const std::vector<EntityId> children = doc.Children(id);
		if (filtering && !nameMatches(id) && !subtreeMatches(id))
			return;
		const bool collapsed = m_collapsed.contains(id) && !filtering;
		const bool selected = std::ranges::find(ed.SelectedEntities(), id) != ed.SelectedEntities().end();
		const bool active = ed.Context() == id;
		const std::string tag = e->tag < doc.Tags().size() ? std::string(doc.Tags()[e->tag].name.c_str()) : std::string();
		std::string detail = std::format("{} · {} {}", e->type.c_str(), e->model.FaceCount(), ui::Tr("sandbox.faces"));
		if (!children.empty())
			detail += std::format(" · {} {}", children.size(), ui::Tr("sandbox.children"));
		if (e->component)
			detail += std::format(" · {} ×{}", ui::Tr("sandbox.component"), doc.InstanceCount(e->component));
		if (!tag.empty() && e->tag != 0)
			detail += " · " + tag;
		ui::WidgetBuilder row = ui::Row().Gap(4).AlignItems(ui::Align::Center).Padding(math::Sides{4.f + float(depth) * 14.f, 2.f, 4.f, 2.f})
									.Background(selected ? sdl3::WithAlpha(th.accent, 60) : active ? sdl3::WithAlpha(th.accent, 25) : th.widget)
									.DropTarget([this, id](std::string payload) {
										if (!payload.starts_with("entity:"))
											return;
										const EntityId moved = EntityId(std::stoull(payload.substr(7)));
										if (moved != id && m_editor.Reparent(moved, id)) {
											m_collapsed.erase(id);
											m_editor.Doc().Touch();
										}
									});
		if (!children.empty())
			row.Child(ui::ToolButton(ui::icons::Codepoint(collapsed ? ui::icons::MaterialIcons::CHEVRON_RIGHT : ui::icons::MaterialIcons::EXPAND_MORE))
						  .Width(22.f).Height(22.f).OnClick([this, id, collapsed] {
							  if (collapsed)
								  m_collapsed.erase(id);
							  else
								  m_collapsed.insert(id);
						  }));
		else
			row.Child(ui::ImageView(icon::Group).Width(20.f).Height(20.f).Color(doc.IsVisible(*e) ? th.accent : th.textDim));
		row.Child(ui::Selectable(std::string(e->name.c_str())).Grow().Selected(selected).Draggable("entity:" + std::to_string(id))
					  .Tooltip(detail).OnClick([this, id] {
						  if (Ui().Shift() || Ui().Ctrl())
							  m_editor.SelectEntity(id, true);
						  else
							  m_editor.Reveal(id);
					  }));
		row.Child(ui::Label(detail).Color(th.textDim).FontSize(10.5f).Width(150.f).Ellipsis());
		row.Child(ui::ToolButton(ui::icons::Codepoint(e->visible ? ui::icons::MaterialIcons::VISIBILITY : ui::icons::MaterialIcons::VISIBILITY_OFF))
					  .Width(24.f).Height(24.f).Tooltip(ui::Tr(e->visible ? "sandbox.hide" : "sandbox.show"))
					  .OnClick([this, id] {
						  if (Entity *t = m_editor.Doc().Find(id)) {
							  m_editor.Checkpoint(t->visible ? "Masquer" : "Afficher");
							  t = m_editor.Doc().Find(id);
							  t->visible = !t->visible;
							  m_editor.Doc().Touch();
						  }
					  }));
		row.Child(ui::ToolButton(ui::icons::Codepoint(ui::icons::MaterialIcons::LOCK)).Width(24.f).Height(24.f)
					  .Tooltip(ui::Tr(e->locked ? "sandbox.unlock" : "sandbox.lock")).Selected(e->locked)
					  .OnClick([this, id] {
						  if (Entity *t = m_editor.Doc().Find(id)) {
							  m_editor.Checkpoint(t->locked ? "Déverrouiller" : "Verrouiller");
							  t = m_editor.Doc().Find(id);
							  t->locked = !t->locked;
							  m_editor.Doc().Touch();
						  }
					  }));
		col.Child(std::move(row));
		if (!collapsed)
			for (EntityId child : children)
				addNode(child, depth + 1);
	};
	for (EntityId id : doc.Children(0))
		addNode(id, 0);
	if (filtering && !std::ranges::any_of(doc.Entities(), [&](const Entity &e) { return nameMatches(e.id); }))
		col.Child(ui::Label(ui::TrF("sandbox.no.group.matches", m_outlinerFilter)).WordWrap().Color(th.textDim).FontSize(12.f));
	else if (doc.Entities().empty())
		col.Child(ui::Label(ui::Tr("sandbox.no.group.yet")).WordWrap().Color(th.textDim).FontSize(12.f));
	// Fin d'un glisser-déposer (le Retenue gère le dépôt via DropTarget).
	if (m_dragNode != 0 && !Ui().MouseDown())
		m_dragNode = 0;
	if (m_editor.Selection().faces.size() == 0 && !m_editor.SelectedEntities().empty())
		col.Child(ui::Label(ui::Tr("sandbox.outliner.drag.hint")).WordWrap().Color(th.textDim).FontSize(10.5f));
	return col;
}

// ── Ressources ───────────────────────────────────────────────────────────────

void SandboxApp::ScanAssets() {
	namespace fs = std::filesystem;
	m_assets.clear();
	m_assetsFor = m_path;
	std::error_code ec;
	const auto lower = [](std::string s) {
		std::ranges::transform(s, s.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
		return s;
	};
	const auto scan = [&](const fs::path &root, bool project) {
		if (!fs::is_directory(root, ec))
			return;
		for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator();
			 it.increment(ec)) {
			if (ec || it.depth() > 3)
				break;
			if (!it->is_regular_file(ec))
				continue;
			const fs::path &p = it->path();
			const std::string ext = lower(p.extension().string());
			Asset a;
			a.path = p.string();
			a.name = fs::relative(p, root, ec).generic_string();
			if (ext == ".gltf" || ext == ".glb" || ext == ".model")
				a.kind = Asset::Kind::Model;
			else if (project && ext == ".scene")
				a.kind = Asset::Kind::Scene;
			else if (project && ext == ".object")
				a.kind = Asset::Kind::Object;
			else if (project && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp"))
				a.kind = Asset::Kind::Image;
			else if (project && ext == ".script")
				a.kind = Asset::Kind::Script;
			else
				continue;
			if (a.kind == Asset::Kind::Image || a.kind == Asset::Kind::Script)
				a.value = m_path.empty() ? a.name : fs::relative(p, fs::path(m_path).parent_path(), ec).generic_string();
			m_assets.push_back(std::move(a));
		}
	};
	if (m_project)
		scan(m_project->Folder(), true);
	else if (!m_path.empty())
		scan(fs::path(m_path).parent_path(), true);
	scan(sdl3::filesystem::LocateResource("assets/models"), false);
	for (const std::string &file : m_sound.Files())
		m_assets.push_back({Asset::Kind::Sound, file, file, file});
	std::ranges::stable_sort(m_assets, {}, [](const Asset &a) { return int(a.kind); });
}

ui::WidgetBuilder SandboxApp::BuildAssetsPanel() {
	Editor &ed = m_editor;
	const ui::Theme &th = Theme();
	if (m_assetsFor != m_path)
		ScanAssets();
	ui::WidgetBuilder col = ui::Column().Gap(4);
	col.Child(ui::Section(ui::Tr("sandbox.assets"), ui::icons::Codepoint(ui::icons::MaterialIcons::PERM_MEDIA)));
	col.Child(ui::Row().Gap(6).Children({
		ui::LineEdit().Id("asset.filter").Bind(m_assetFilter).Placeholder(ui::Tr("sandbox.filter.assets")).Grow(),
		ui::Button(ui::Tr("sandbox.refresh")).OnClick([this] { ScanAssets(); }),
	}));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.import.scale"), ui::SpinBox(0.01f, 10.f, 0.05f).Value(m_importScale).ShowValue(2, " ×").Width(150.f)
										 .OnChange([this](float v) { m_importScale = v; })));
	EntityId targetId = ed.SelectedEntities().size() == 1 ? ed.SelectedEntities().front() : 0;
	Entity *target = targetId ? ed.Doc().Find(targetId) : nullptr;
	if (m_project) {
		col.Child(ui::Button(ui::Tr("sandbox.save.group.as.object")).Disabled(target == nullptr).OnClick([this] {
			Editor &e = m_editor;
			Entity *t = e.SelectedEntities().size() == 1 ? e.Doc().Find(e.SelectedEntities().front()) : nullptr;
			if (!t || !m_project)
				return;
			const std::string fileName = std::string(t->name) + ".object";
			const std::filesystem::path file = m_project->Folder() / "objects" / fileName;
			if (auto error = e.Doc().SaveObject(t->id, file)) {
				Ui().Notify(std::string(*error), Theme().danger, 5.f);
			} else {
				sandbox::Project::AddUnique(m_project->objects, m_project->Relative(file));
				if (auto error2 = m_project->Save())
					Ui().Notify(std::string(*error2), Theme().danger, 5.f);
				else
					Ui().Notify(ui::TrF("sandbox.object.saved", fileName), Theme().success);
				ScanAssets();
				m_assetsFor = "\x01";
			}
		}));
	}
	Item2D *image = ed.Doc().Overlay().Find(m_item2D);
	if (image && image->shape != Shape2D::Image)
		image = nullptr;
	static constexpr std::array<std::string_view, 6> kTitles = {"sandbox.assets.scenes", "sandbox.assets.objects", "sandbox.assets.models", "sandbox.sounds",
																"sandbox.assets.scripts", "sandbox.assets.images"};
	static constexpr std::array<ui::icons::MaterialIcons, 6> kIcons = {ui::icons::MaterialIcons::DASHBOARD, ui::icons::MaterialIcons::CATEGORY,
																	   ui::icons::MaterialIcons::VIEW_IN_AR, ui::icons::MaterialIcons::VOLUME_UP,
																	   ui::icons::MaterialIcons::CODE, ui::icons::MaterialIcons::IMAGE};
	int section = -1;
	size_t rowIndex = 0;
	for (const Asset &a : m_assets) {
		if (!m_assetFilter.empty() && a.name.find(m_assetFilter) == std::string::npos)
			continue;
		if (int(a.kind) != section) {
			section = int(a.kind);
			col.Child(ui::Section(ui::Tr(kTitles[size_t(section)]), ui::icons::Codepoint(kIcons[size_t(section)])));
		}
		const std::string path = a.path;
		const Asset::Kind kind = a.kind;
		const std::string value = a.value;
		const std::string name = a.name;
		ui::WidgetBuilder row = ui::Row().Gap(6).AlignItems(ui::Align::Center).Id("asset.row." + std::to_string(rowIndex++));
		row.Child(ui::Label(name).Grow().Ellipsis().FontSize(12.5f).Tooltip(path));
		if (kind == Asset::Kind::Scene) {
			row.Child(ui::Button(ui::Tr("sandbox.open.3")).FontSize(11.f).Height(24.f).OnClick([this, path] {
				if (m_editor.Modified() && m_pendingScene != path) {
					m_pendingScene = path;
					Ui().Notify(std::string(ui::Tr("sandbox.scene.modified.click.again")), Theme().warning, 4.f);
				} else {
					m_pendingScene.clear();
					(void)LoadScene(path);
				}
			}));
		} else if (kind == Asset::Kind::Object) {
			row.Child(ui::Button(ui::Tr("sandbox.insert")).FontSize(11.f).Height(24.f).OnClick([this, path] {
				const math::FVector3 t = m_editor.camera.Target();
				m_editor.Checkpoint("Insérer un objet");
				if (auto r = m_editor.Doc().InsertObject(path, {t.x, 0.f, t.z}); r.IsError())
					Ui().Notify(std::string(r.Error()), Theme().danger, 5.f);
				else {
					m_editor.ClearSelection();
					m_editor.SelectEntity(r.Value());
					ShowPanel("viewport");
				}
			}));
		} else if (kind == Asset::Kind::Model) {
			row.Child(ui::Button(ui::Tr("sandbox.import")).FontSize(11.f).Height(24.f).OnClick([this, path] {
				const math::FVector3 t = m_editor.camera.Target();
				if (auto r = m_editor.ImportModel(String(path), {t.x, 0.f, t.z}, m_importScale); r.IsError())
					Ui().Notify(std::string(r.Error()), Theme().danger, 5.f);
				else
					ShowPanel("viewport");
			}));
		} else if (kind == Asset::Kind::Image) {
			row.Child(ui::Button(ui::Tr("sandbox.assign")).FontSize(11.f).Height(24.f).Disabled(image == nullptr).OnClick([this, value] {
				if (Item2D *it = m_editor.Doc().Overlay().Find(m_item2D); it && it->shape == Shape2D::Image) {
					m_editor.Change("Image (2D)", false);
					it->image = String(value.c_str());
				}
			}));
		} else {
			row.Child(ui::Button(ui::Tr("sandbox.assign")).FontSize(11.f).Height(24.f).Disabled(target == nullptr).OnClick([this, kind, value, path] {
				if (m_editor.SelectedEntities().size() != 1)
					return;
				Entity *e = m_editor.Doc().Find(m_editor.SelectedEntities().front());
				if (!e)
					return;
				m_editor.Checkpoint(kind == Asset::Kind::Sound ? "Attribuer un son" : "Attribuer un script");
				e = m_editor.Doc().Find(e->id);
				if (kind == Asset::Kind::Sound) {
					e->behavior.sound = String(value.c_str());
				} else {
					std::ifstream in(path, std::ios::binary);
					std::stringstream text;
					text << in.rdbuf();
					e->behavior.scriptFile = String(value.c_str());
					e->behavior.script = String(text.str());
				}
				m_editor.Doc().Touch();
			}));
		}
		col.Child(std::move(row));
	}
	if (m_assets.empty())
		col.Child(ui::Label(ui::Tr("sandbox.no.asset")).WordWrap().Color(th.textDim).FontSize(12.f));
	return col;
}

} // namespace sandbox
