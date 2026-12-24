// Plateau du sandbox (colonne de droite, à onglets) : infos sur l'entité, structure du modèle,
// matériaux, balises et scènes.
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

/// Signature (hachage) de valeurs : clé de reconstruction d'un panneau retenu.
struct Signature {
	uint64_t value = 1469598103934665603ull;
	template <typename T> Signature &Add(const T &v) {
		value = (value ^ std::hash<T>{}(v)) * 1099511628211ull;
		return *this;
	}
};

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
}

/// Panneau « Entité » sans sélection : inférences, environnement, rendu — en retenu.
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
	col.Child(ui::PropertyRow(ui::Tr("sandbox.time.of.day"), slider(5.f, 21.f, env.sunHour, 1, " h")));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.sun"), slider(0.f, 5.f, env.sunIntensity, 2)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.sky"), slider(0.f, 2.f, env.ambient, 2)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.fog"), slider(0.f, 0.2f, env.fogDensity, 3)));
	col.Child(ui::PropertyRow(ui::Tr("sandbox.exposure"), slider(0.2f, 3.f, env.exposure, 2)));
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
	// Composant : instances qui partagent leur géométrie.
	if (const ComponentDef *def = doc.FindComponent(e.component)) {
		const size_t n = doc.InstanceCount(def->id);
		col.Child(ui::Label(ui::TrF("sandbox.component.instance", def->name.c_str(), n, n > 1 ? "s" : "")).WordWrap().Color(th.accent).FontSize(12.f));
		col.Child(ui::Button(ui::Tr("sandbox.make.unique")).OnClick([this] { (void)m_editor.MakeUnique(); }));
	} else {
		col.Child(ui::Button(ui::Tr("sandbox.make.component")).OnClick([this] { (void)m_editor.MakeComponent(); }));
	}
	// Position, rotation et dimensions exactes : glisser pour ajuster, cliquer pour taper.
	col.Child(ui::Section(ui::Tr("sandbox.position.and.size"), ui::icons::Codepoint(ui::icons::MaterialIcons::TRANSFORM)));
	const Editor::Placement p = ed.EntityPlacement(id).Unwrap();
	const bool locked = e.locked;
	// Modifie un champ du placement courant (relu à chaque changement : plusieurs champs d'un même geste).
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
	// Dimensions de la sélection (boîte englobante) : mise à l'échelle depuis son coin bas.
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
	col.Child(ui::Row().Gap(8).Children({
		ui::Button(ui::Tr("sandbox.group")).Grow().Disabled(ed.Context() != kRootId).OnClick([this] { (void)m_editor.GroupSelection(); }),
		ui::DangerButton(ui::Tr("sandbox.delete")).Grow().OnClick([this] { (void)m_editor.DeleteSelection(); }),
	}));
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
	// Diagnostic de performance : groupes les plus coûteux (triangles, mémoire), clic = sélection.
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

void SandboxApp::BuildTagsPanel() {
	Document &doc = m_editor.Doc();
	m_tagsBuilt = doc.Tags().size();
	m_tagsUi = std::make_unique<ui::Ui>(Canvas(), Events());
	m_tagsUi->SetImmediateContext(&Ui());
	m_tagsUi->SetTheme(Theme());
	m_tagsUi->Sheet(ui::StyleSheet::Parse(kUiCss, "sandbox-ui"));
	ui::WidgetBuilder col = ui::Column().Gap(2);
	for (size_t i = 0; i < doc.Tags().size(); ++i) {
		Tag &t = doc.Tags()[i];
		size_t count = 0;
		for (const Entity &e : doc.Entities())
			count += e.tag == i ? 1 : 0;
		col.Child(ui::Checkbox(std::format("{} ({})", t.name.c_str(), count)).Bind(t.visible));
	}
	col.Child(ui::Row().Gap(8).Children({
		ui::LineEdit().Bind(m_newTag).Placeholder("nouvelle balise…").Grow(),
		ui::Button("Ajouter la balise").Disabled(m_newTag.empty()).OnClick([this] {
			m_editor.Checkpoint("Nouvelle balise");
			m_editor.Doc().Tags().push_back({String(m_newTag.c_str()), true});
			m_newTag.clear();
		}),
	}));
	m_tagsUi->Root(std::move(col));
}

void SandboxApp::BuildScenesPanel() {
	Document &doc = m_editor.Doc();
	m_scenesBuilt = doc.Views().size();
	m_scenesUi = std::make_unique<ui::Ui>(Canvas(), Events());
	m_scenesUi->SetImmediateContext(&Ui());
	m_scenesUi->SetTheme(Theme());
	m_scenesUi->Sheet(ui::StyleSheet::Parse(kUiCss, "sandbox-ui"));
	ui::WidgetBuilder col = ui::Column().Gap(2);
	for (size_t i = 0; i < doc.Views().size(); ++i) {
		const SceneView &v = doc.Views()[i];
		col.Child(ui::Row().Gap(8).Children({
			ui::Button(std::format("{}{}", v.name.c_str(), v.orthographic ? " · parallèle" : "")).Grow().OnClick([this, i] {
				m_editor.camera.Restore(m_editor.Doc().Views()[i]);
			}),
			ui::ToolButton(ui::icons::Codepoint(ui::icons::MaterialIcons::DELETE)).Tooltip("Supprimer la scène").OnClick([this, i] {
				m_editor.Checkpoint("Supprimer la scène");
				m_editor.Doc().Views().erase(m_editor.Doc().Views().begin() + std::ptrdiff_t(i));
			}),
		}));
	}
	col.Child(ui::Row().Gap(8).Children({
		ui::LineEdit().Bind(m_newView).Placeholder("nom de la scène…").Grow(),
		ui::Button("Ajouter la vue actuelle").OnClick([this] {
			m_editor.Checkpoint("Ajouter une scène");
			m_editor.Doc().Views().push_back(m_editor.camera.Save(m_newView.empty() ? String::Format("Scène {}", m_editor.Doc().Views().size() + 1)
																					  : String(m_newView.c_str())));
			m_newView.clear();
		}),
	}));
	m_scenesUi->Root(std::move(col));
}

void SandboxApp::SyncTagsPanel() {
	if (m_tagsUi && m_tagsBuilt != m_editor.Doc().Tags().size())
		BuildTagsPanel();
}

void SandboxApp::SyncScenesPanel() {
	if (m_scenesUi && m_scenesBuilt != m_editor.Doc().Views().size())
		BuildScenesPanel();
}

void SandboxApp::BuildMaterialPanel() {
	Document &doc = m_editor.Doc();
	if (m_editor.material >= doc.Materials().size())
		return;
	m_materialBuilt = m_editor.material;
	m_materialEdit = doc.Materials()[m_editor.material];
	m_materialUi = std::make_unique<ui::Ui>(Canvas(), Events());
	m_materialUi->SetImmediateContext(&Ui());
	m_materialUi->SetTheme(Theme());
	m_materialUi->Sheet(ui::StyleSheet::Parse(kUiCss, "sandbox-ui"));
	// Écrit le miroir édité vers le document, avec un pas d'annulation fusionné.
	auto commit = [this] {
		m_editor.Change("Rendu du matériau", true);
		m_editor.Doc().SetMaterial(m_materialBuilt, m_materialEdit);
	};
	static constexpr std::string_view kKinds[] = {"Plastique", "Métal", "Verre", "Émissif", "Uni (sans éclairage)", "Damier (placeholder)", "PBR"};
	ui::WidgetBuilder col = ui::Column().Gap(2);
	col.Child(ui::Heading(std::format("Rendu de « {} »", m_materialEdit.name.c_str())));
	col.Child(ui::SettingRow("Type", "").Child(
		ui::ComboBox().Id("material.kind").Options({kKinds[0], kKinds[1], kKinds[2], kKinds[3], kKinds[4], kKinds[5], kKinds[6]})
			.OnIndexChanged([this, commit](int i) {
				m_materialEdit.kind = modeling::MaterialKind(i);
				commit();
			}).Width(170)));
	col.Child(ui::SettingRow("Rugosité", "").Child(
		ui::Slider(0.02f, 1.f).Bind(m_materialEdit.roughness).OnChange([commit](float) { commit(); }).Width(160)));
	col.Child(ui::SettingRow("Métallicité (PBR)", "").Child(
		ui::Slider(0.f, 1.f).Bind(m_materialEdit.metallic).OnChange([commit](float) { commit(); }).Width(160)));
	col.Child(ui::SettingRow("Intensité", "").Child(
		ui::Slider(0.f, 20.f).Bind(m_materialEdit.strength).OnChange([commit](float) { commit(); }).Width(160)));
	col.Child(ui::SettingRow("Opacité", "").Child(
		ui::Slider(0.05f, 1.f).Bind(m_materialEdit.color.a).OnChange([commit](float) { commit(); }).Width(160)));
	m_materialUi->Root(std::move(col));
}

void SandboxApp::SyncMaterialPanel() {
	if (m_materialBuilt != m_editor.material)
		BuildMaterialPanel();
	if (m_materialUi && m_editor.material < m_editor.Doc().Materials().size())
		if (ui::Widget w = m_materialUi->Find("material.kind"))
			w.SetSelectedIndex(int(m_editor.Doc().Materials()[m_editor.material].kind));
}

void SandboxApp::DrawEntityPanel() {
	if (m_workspace == "overlay") { // Vue 2D active : propriétés du calque
		DrawItem2DPanel();
		return;
	}
	ui::Context &u = Ui();
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	if (!m_inspectorUi) {
		m_inspectorUi = std::make_unique<ui::Ui>(Canvas(), Events());
		m_inspectorUi->SetImmediateContext(&u);
		m_inspectorUi->Sheet(ui::StyleSheet::Parse(kUiCss, "sandbox-ui"));
	}
	m_inspectorUi->SetTheme(Theme());
	// Panneau retenu reconstruit quand ce qu'il affiche change (document, sélection, réglages) ;
	// défilement, saisie et glissé en cours sont conservés d'une reconstruction à l'autre.
	Entity *entity = ed.SelectedEntities().size() == 1 ? doc.Find(ed.SelectedEntities().front()) : nullptr;
	if (ed.SelectedEntities().size() == 1 && !entity)
		return;
	if (entity && m_nameFor != entity->id) {
		m_nameFor = entity->id;
		m_nameEdit = entity->name.c_str();
	}
	Signature key;
	key.Add(doc.Revision()).Add(reinterpret_cast<uintptr_t>(&doc)).Add(ed.Context()).Add(m_lockRatio).Add(int(m_display.quality)).Add(m_display.triangleBudget);
	for (EntityId id : ed.SelectedEntities())
		key.Add(id);
	if (entity)
		key.Add(entity->visible).Add(entity->locked);
	for (modeling::FaceId f : ed.Selection().faces)
		key.Add(f);
	for (modeling::EdgeId e : ed.Selection().edges)
		key.Add(~e);
	m_inspectorUi->Rebuild(key.value, [&] {
		if (entity)
			return BuildEntityInspector(*entity);
		return ed.Selection().IsEmpty() ? BuildModelInspector() : BuildSelectionInspector();
	});
	m_inspectorUi->PresentInline(u);
	// Comportement, script et paramètres du nœud (comme l'inspecteur de Godot) ; sans sélection :
	// réglages de la visite et script de la scène.
	if (entity || ed.Selection().IsEmpty())
		DrawBehavior();
}

void SandboxApp::DrawOutliner() {
	ui::Context &u = Ui();
	sdl3::Canvas &c = Canvas();
	const ui::Theme &th = u.Style();
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	u.Section(icon::Outline, "Structure");
	u.Wrapped("Glisser un nœud sur un autre : il en devient l'enfant (sur « Modèle » : racine).", th.textDim, 11.f);
	// Recherche par nom : n'affiche que les nœuds correspondants (et leurs ancêtres).
	u.TextInput("outliner-filter", m_outlinerFilter, nullptr, "filtrer par nom…");
	const bool filtering = !m_outlinerFilter.empty();
	const auto lower = [](std::string_view s) {
		std::string out(s);
		std::ranges::transform(out, out.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
		return out;
	};
	const std::string needle = filtering ? lower(m_outlinerFilter) : std::string();
	const auto nameMatches = [&](EntityId id) -> bool {
		const Entity *e = doc.Find(id);
		return e && lower(e->name.c_str()).find(needle) != std::string::npos;
	};
	const auto subtreeMatches = [&](auto &&self, EntityId id) -> bool {
		if (nameMatches(id))
			return true;
		for (EntityId child : doc.Children(id))
			if (self(self, child))
				return true;
		return false;
	};
	const bool dragging = m_dragNode != 0 && u.MouseDown() && std::abs(u.MouseY() - m_dragFromY) > 4.f;
	if (!dragging)
		m_dropTarget = ~EntityId(0);
	const auto row = [&](uint64_t key, float indent, std::string_view name, std::string_view detail, bool selected, bool active, bool highlight = false) {
		const sdl3::FRect r = u.Next(38);
		u.PushId(key);
		const auto it = u.Interact(u.MakeId("row"), r);
		u.PopId();
		c.FillRoundRect(r, 6.f, selected ? sdl3::WithAlpha(th.accent, 90) : it.hovered ? th.widgetHover : th.widget);
		if (active)
			c.StrokeRoundRect(r, 6.f, th.accent);
		c.Text(r.x + 34.f + indent, r.y + 3.f, c.Ellipsize(name, r.w - 100.f - indent, 14.f), highlight ? th.accent : th.text, 14.f);
		c.Text(r.x + 34.f + indent, r.y + 20.f, c.Ellipsize(detail, r.w - 100.f - indent, 11.f), th.textDim, 11.f);
		return std::pair{it, r};
	};
	const auto dropZone = [&](const sdl3::FRect &r, EntityId target) { // survol pendant un glissé : cible
		if (dragging && r.Contains(u.MouseX(), u.MouseY()) && target != m_dragNode && !doc.IsAncestor(m_dragNode, target)) {
			m_dropTarget = target;
			c.StrokeRoundRect(r, 6.f, th.success, 2.f);
		}
	};
	{
		const auto [it, r] = row(0, 0.f, "Modèle (géométrie libre)", std::format("{} faces", doc.Root().FaceCount()), false, ed.Context() == kRootId);
		c.Icon({r.x + 6.f, r.y + 7.f, 24.f, 24.f}, ui::icons::Codepoint(ui::icons::MaterialIcons::CATEGORY), th.textDim, 18.f);
		dropZone(r, 0);
		if (it.leftClicked) {
			ed.CloseAllGroups();
			ed.ClearSelection();
		}
	}
	// Nœuds, en arbre (profondeur d'abord) ; un nœud replié cache sa descendance.
	const auto drawNode = [&](auto &&self, EntityId id, int depth) -> void {
		Entity *e = doc.Find(id);
		if (!e)
			return;
		const std::vector<EntityId> children = doc.Children(id);
		// Filtre : on n'affiche que les nœuds correspondants et leurs ancêtres.
		const bool match = filtering && nameMatches(id);
		if (filtering && !match) {
			bool any = false;
			for (EntityId child : children)
				if (subtreeMatches(subtreeMatches, child)) {
					any = true;
					break;
				}
			if (!any)
				return;
		}
		const float indent = float(depth) * 16.f;
		const bool selected = std::ranges::find(ed.SelectedEntities(), id) != ed.SelectedEntities().end();
		const std::string tag = e->tag < doc.Tags().size() ? std::string(doc.Tags()[e->tag].name.c_str()) : std::string();
		std::string detail = std::format("{} · {} faces", e->type.c_str(), e->model.FaceCount());
		if (!children.empty())
			detail += std::format(" · {} enfant{}", children.size(), children.size() > 1 ? "s" : "");
		if (e->component)
			detail += std::format(" · composant ×{}", doc.InstanceCount(e->component));
		if (!tag.empty() && e->tag != 0)
			detail += " · " + tag;
		const auto [it, r] = row(id, indent, e->name.c_str(), detail, selected, ed.Context() == id, match);
		const bool collapsed = m_collapsed.contains(id) && !filtering; // filtre : tout déplié
		if (!children.empty() && u.IconButton({r.x + 2.f + indent - 14.f + 12.f, r.y + 9.f, 20.f, 20.f},
											  ui::icons::Codepoint(collapsed ? ui::icons::MaterialIcons::CHEVRON_RIGHT : ui::icons::MaterialIcons::EXPAND_MORE),
											  collapsed ? "Déplier" : "Replier")) {
			if (collapsed)
				m_collapsed.erase(id);
			else
				m_collapsed.insert(id);
		} else if (children.empty()) {
			c.Icon({r.x + 6.f + indent, r.y + 7.f, 24.f, 24.f}, icon::Group, doc.IsVisible(*e) ? th.accent : th.textDim, 18.f);
		}
		dropZone(r, id);
		if (it.held && m_dragNode == 0 && u.MousePressed()) {
			m_dragNode = id;
			m_dragFromY = u.MouseY();
		}
		if (u.IconButton({r.Right() - 58.f, r.y + 6.f, 26.f, 26.f},
						 e->visible ? ui::icons::Codepoint(ui::icons::MaterialIcons::VISIBILITY) : ui::icons::Codepoint(ui::icons::MaterialIcons::VISIBILITY_OFF),
						 e->visible ? "Masquer" : "Afficher")) {
			ed.Checkpoint(e->visible ? "Masquer" : "Afficher");
			e = doc.Find(id);
			e->visible = !e->visible;
			doc.Touch();
		} else if (u.IconButton({r.Right() - 30.f, r.y + 6.f, 26.f, 26.f}, ui::icons::Codepoint(ui::icons::MaterialIcons::LOCK),
								e->locked ? "Déverrouiller" : "Verrouiller", true, e->locked ? th.warning : th.textDim)) {
			ed.Checkpoint(e->locked ? "Déverrouiller" : "Verrouiller");
			e = doc.Find(id);
			e->locked = !e->locked;
		} else if (it.leftClicked) {
			if (u.Shift() || u.Ctrl())
				ed.SelectEntity(id, true);
			else
				ed.Reveal(id); // ses ancêtres s'ouvrent : éditable à son niveau
		}
		if (!collapsed)
			for (const EntityId child : children)
				self(self, child, depth + 1);
	};
	for (const EntityId id : doc.Children(0))
		drawNode(drawNode, id, 0);
	if (filtering && !std::ranges::any_of(doc.Entities(), [&](const Entity &e) { return nameMatches(e.id); }))
		u.Wrapped(std::format("Aucun groupe ne correspond à « {} ».", m_outlinerFilter), th.textDim, 12.f);
	else if (doc.Entities().empty())
		u.Wrapped("Aucun groupe : sélectionnez de la géométrie puis Ctrl+G (des groupes choisis : un groupe parent).", th.textDim, 12.f);
	// Dépôt : changement de parent (un pas d'annulation).
	if (m_dragNode != 0 && !u.MouseDown()) {
		if (m_dropTarget != ~EntityId(0) && ed.Reparent(m_dragNode, m_dropTarget))
			m_collapsed.erase(m_dropTarget);
		m_dragNode = 0;
		m_dropTarget = ~EntityId(0);
	} else if (dragging) {
		if (const Entity *moving = doc.Find(m_dragNode)) // étiquette sous le curseur
			c.Text(u.MouseX() + 14.f, u.MouseY() + 6.f, moving->name.c_str(), th.accent, 13.f);
	}
}

void SandboxApp::DrawMaterials() {
	ui::Context &u = Ui();
	sdl3::Canvas &c = Canvas();
	const ui::Theme &th = u.Style();
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	u.Section(icon::Materials, "Matériaux");
	u.Wrapped("Cliquez une teinte : elle devient celle du pot de peinture (B) et peint la sélection.", th.textDim, 12.f);
	const auto &mats = doc.Materials();
	constexpr float kCell = 60.f, kGap = 8.f;
	const sdl3::FRect head = u.Next(0);
	const int perRow = std::max(1, int((head.w + kGap) / (kCell + kGap)));
	for (size_t i = 0; i < mats.size(); i += size_t(perRow)) {
		const sdl3::FRect line = u.Next(kCell + 18.f);
		for (size_t k = i; k < std::min(mats.size(), i + size_t(perRow)); ++k) {
			const sdl3::FRect cell{line.x + float(k - i) * (kCell + kGap), line.y, kCell, kCell};
			u.PushId(uint64_t(k) + 1);
			const auto it = u.Interact(u.MakeId("swatch"), cell);
			u.PopId();
			c.FillRoundRect(cell, 8.f, ToGfx(mats[k].color));
			c.StrokeRoundRect(cell, 8.f, ed.material == k ? th.accent : it.hovered ? th.text : th.panelBorder, ed.material == k ? 3.f : 1.f);
			c.Text(cell.x, cell.Bottom() + 2.f, c.Ellipsize(mats[k].name.c_str(), kCell + kGap - 2.f, 11.f), th.textDim, 11.f);
			if (it.leftClicked) {
				ed.PaintSelection(uint32_t(k));
				m_pickColor = ToGfx(mats[k].color);
				if (ed.Selection().IsEmpty() && ed.SelectedEntities().empty())
					ed.SetTool(modeling::ToolKind::PAINT);
			}
		}
	}
	u.Section(ui::icons::Codepoint(ui::icons::MaterialIcons::PALETTE), "Couleur");
	u.ColorPicker("material-color", m_pickColor, 150.f);
	u.Row({1.f, 1.f}, 30.f);
	if (u.Button("Appliquer")) { // couleur → matériau courant
		ed.Checkpoint("Couleur du matériau");
		doc.SetMaterialColor(ed.material, ToModel(m_pickColor));
	}
	if (u.Button("Nouveau")) { // nouveau matériau de cette couleur
		ed.Checkpoint("Nouveau matériau");
		ed.material = doc.AddMaterial(String::Format("Matériau {}", doc.Materials().size() + 1), ToModel(m_pickColor));
	}
	// Rendu du matériau courant : panneau retenu (factory builder).
	if (ed.material < doc.Materials().size()) {
		SyncMaterialPanel();
		if (!m_materialUi)
			BuildMaterialPanel();
		m_materialUi->Present(u.Dt(), u.Remaining());
	}
}

void SandboxApp::DrawTags() {
	ui::Context &u = Ui();
	const ui::Theme &th = u.Style();
	u.Section(icon::Tag, "Balises");
	u.Wrapped("Une balise masque d'un coup tous les groupes qui la portent (onglet Entité pour l'attribuer).", th.textDim, 12.f);
	SyncTagsPanel();
	if (!m_tagsUi)
		BuildTagsPanel();
	m_tagsUi->Present(u.Dt(), u.Remaining()); // liste retenue (factory builder)
}

void SandboxApp::DrawScenes() {
	ui::Context &u = Ui();
	const ui::Theme &th = u.Style();
	u.Section(icon::Scenes, "Scènes");
	u.Wrapped("Points de vue enregistrés avec le document : un clic y ramène la caméra.", th.textDim, 12.f);
	SyncScenesPanel();
	if (!m_scenesUi)
		BuildScenesPanel();
	m_scenesUi->Present(u.Dt(), u.Remaining()); // liste retenue (factory builder)
}

// ── Commandes (historique annuler/rétablir, comme le Command Stack de Fyrox) ──

void SandboxApp::DrawCommands() {
	ui::Context &u = Ui();
	const ui::Theme &th = u.Style();
	u.Section(ui::icons::Codepoint(ui::icons::MaterialIcons::HISTORY), "Commandes");
	u.Wrapped("Historique annuler/rétablir : un clic revient à l'étape choisie.", th.textDim, 11.f);
	SyncCommandsPanel();
	if (!m_commandsUi)
		BuildCommandsPanel();
	m_commandsUi->Present(u.Dt(), u.Remaining()); // historique retenu (factory builder)
}

void SandboxApp::BuildCommandsPanel() {
	Editor &ed = m_editor;
	const History &h = ed.Undos();
	const std::vector<String> undo = h.UndoLabels();
	const std::vector<String> redo = h.RedoLabels();
	m_commandsBuilt = h.UndoCount() + h.RedoCount();
	m_commandsUi = std::make_unique<ui::Ui>(Canvas(), Events());
	m_commandsUi->SetImmediateContext(&Ui());
	m_commandsUi->SetTheme(Theme());
	m_commandsUi->Sheet(ui::StyleSheet::Parse(kUiCss, "sandbox-ui"));
	ui::WidgetBuilder col = ui::Column().Gap(2);
	col.Child(ui::Row().Gap(6).Children({
		ui::Button("Annuler").Disabled(!h.CanUndo()).OnClick([&ed] { (void)ed.Undo(); }),
		ui::Button("Rétablir").Disabled(!h.CanRedo()).OnClick([&ed] { (void)ed.Redo(); }),
		ui::Button("Effacer").Disabled(!h.CanUndo() && !h.CanRedo()).OnClick([&ed] { ed.ClearHistory(); }),
	}));
	auto list = [&](std::string_view title, const std::vector<String> &labels, bool isRedo) {
		if (labels.empty())
			return;
		col.Child(ui::Text(std::format("{} — {} étape{}", title, labels.size(), labels.size() > 1 ? "s" : "")).Class("muted").FontSize(11));
		for (size_t i = 0; i < labels.size(); ++i)
			col.Child(ui::Selectable(std::string(labels[i].c_str())).OnClick([&ed, i, isRedo] {
				for (size_t k = 0; k <= i; ++k)
					(void)(isRedo ? ed.Redo() : ed.Undo());
			}));
	};
	list("Annuler", undo, false);
	list("Rétablir", redo, true);
	if (undo.empty() && redo.empty())
		col.Child(ui::Text("Aucune commande : les modifications apparaissent ici à mesure que vous modélisez.").Class("muted").FontSize(12));
	m_commandsUi->Root(std::move(col));
}

void SandboxApp::SyncCommandsPanel() {
	if (m_commandsUi && m_commandsBuilt != m_editor.Undos().UndoCount() + m_editor.Undos().RedoCount())
		BuildCommandsPanel();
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
			if (a.kind == Asset::Kind::Image || a.kind == Asset::Kind::Script) // attribués : relatifs à la scène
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

void SandboxApp::DrawAssets() {
	ui::Context &u = Ui();
	const ui::Theme &th = u.Style();
	Editor &ed = m_editor;
	if (m_assetsFor != m_path)
		ScanAssets();
	u.Row({2.2f, 1.f}, 30.f);
	u.TextInput("asset-filter", m_assetFilter, nullptr, "filtrer…");
	if (u.Button("Actualiser"))
		ScanAssets();
	u.SliderFloat("Échelle", m_importScale, 0.01f, 10.f, "×{:.2f}");
	Entity *target = ed.SelectedEntities().size() == 1 ? ed.Doc().Find(ed.SelectedEntities().front()) : nullptr;
	static constexpr std::array<std::string_view, 6> kTitles = {"Scènes du projet", "Objets du projet", "Modèles (glTF, .model)", "Sons",
																"Scripts du projet", "Images (calque 2D)"};
	static constexpr std::array<ui::icons::MaterialIcons, 6> kIcons = {ui::icons::MaterialIcons::DASHBOARD, ui::icons::MaterialIcons::CATEGORY,
																	   ui::icons::MaterialIcons::VIEW_IN_AR, ui::icons::MaterialIcons::VOLUME_UP,
																	   ui::icons::MaterialIcons::CODE, ui::icons::MaterialIcons::IMAGE};
	// Projet : le groupe sélectionné devient un objet réutilisable (objects/<nom>.object).
	if (m_project) {
		u.Label(std::format("Projet « {} »", m_project->name.c_str()), th.textDim, 12.f);
		if (u.Button("Enregistrer le groupe comme objet", target != nullptr) && target) {
			const std::string fileName = std::string(target->name) + ".object";
			const std::filesystem::path file = m_project->Folder() / "objects" / fileName;
			if (auto error = ed.Doc().SaveObject(target->id, file)) {
				u.Notify(std::string(*error), th.danger, 5.f);
			} else {
				sandbox::Project::AddUnique(m_project->objects, m_project->Relative(file));
				if (auto error2 = m_project->Save())
					u.Notify(std::string(*error2), th.danger, 5.f);
				else
					u.Notify("Objet enregistré : objects/" + fileName, th.success);
				ScanAssets();
			}
		}
	}
	Item2D *image = ed.Doc().Overlay().Find(m_item2D);
	if (image && image->shape != Shape2D::Image)
		image = nullptr;
	int section = -1;
	for (size_t i = 0; i < m_assets.size(); ++i) {
		const Asset &a = m_assets[i];
		if (!m_assetFilter.empty() && a.name.find(m_assetFilter) == std::string::npos)
			continue;
		if (int(a.kind) != section) {
			section = int(a.kind);
			u.Section(ui::icons::Codepoint(kIcons[size_t(section)]), kTitles[size_t(section)]);
			if (a.kind == Asset::Kind::Scene || a.kind == Asset::Kind::Object || a.kind == Asset::Kind::Model)
				; // actions sans cible
			else if (a.kind == Asset::Kind::Image)
				u.Wrapped(image ? std::format("Attribuer à l'élément « {} »", image->name.c_str()) : std::string("Sélectionnez une image du calque 2D"),
						  th.textDim, 11.f);
			else if (a.kind != Asset::Kind::Model)
				u.Wrapped(target ? std::format("Attribuer au groupe « {} »", target->name.c_str()) : std::string("Sélectionnez un groupe pour attribuer"),
						  th.textDim, 11.f);
		}
		u.PushId(uint64_t(i) + 900);
		u.Row({2.2f, 1.f}, 28.f);
		u.Label(a.name, th.text, 13.f);
		if (a.kind == Asset::Kind::Scene) {
			if (u.Button("Ouvrir", a.path != m_path)) {
				if (ed.Modified() && m_pendingScene != a.path) { // comme la fermeture : un second clic confirme
					m_pendingScene = a.path;
					u.Notify("Scène modifiée non enregistrée : cliquez à nouveau pour l'abandonner (ou Ctrl+S)", th.warning, 4.f);
				} else {
					m_pendingScene.clear();
					(void)LoadScene(a.path);
					return; // liste des ressources relue
				}
			}
		} else if (a.kind == Asset::Kind::Object) {
			if (u.Button("Insérer")) {
				const math::FVector3 t = ed.camera.Target();
				ed.Checkpoint("Insérer un objet");
				if (auto r = ed.Doc().InsertObject(a.path, {t.x, 0.f, t.z}); r.IsError())
					u.Notify(std::string(r.Error()), th.danger, 5.f);
				else {
					ed.ClearSelection();
					ed.SelectEntity(r.Value());
					ShowPanel("viewport");
				}
			}
		} else if (a.kind == Asset::Kind::Model) {
			if (u.Button("Importer")) {
				const math::FVector3 t = ed.camera.Target();
				if (auto r = ed.ImportModel(String(a.path), {t.x, 0.f, t.z}, m_importScale); r.IsError())
					u.Notify(std::string(r.Error()), th.danger, 5.f);
				else
					ShowPanel("viewport");
			}
		} else if (a.kind == Asset::Kind::Image) {
			if (u.Button("Attribuer", image != nullptr) && image) {
				ed.Change("Image (2D)", false);
				ed.Doc().Overlay().Find(m_item2D)->image = String(a.value);
			}
		} else if (u.Button("Attribuer", target != nullptr) && target) {
			ed.Checkpoint(a.kind == Asset::Kind::Sound ? "Attribuer un son" : "Attribuer un script");
			target = ed.Doc().Find(ed.SelectedEntities().front());
			if (a.kind == Asset::Kind::Sound) {
				target->behavior.sound = String(a.value);
			} else {
				std::ifstream in(a.path, std::ios::binary);
				std::stringstream text;
				text << in.rdbuf();
				target->behavior.scriptFile = String(a.value);
				target->behavior.script = String(text.str());
			}
		}
		u.PopId();
	}
	if (m_assets.empty())
		u.Wrapped("Aucune ressource : placez des modèles glTF dans le dossier du projet ou dans assets/models.", th.textDim, 12.f);
}

} // namespace sandbox
