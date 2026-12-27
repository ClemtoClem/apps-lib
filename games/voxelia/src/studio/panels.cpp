// Voxelia Studio — espaces de travail, World Outliner, propriétés d'entité, mods.
#include "voxelia/studio/panels.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <format>
#include <numbers>

#include <sdl3/sdl3.hpp>

#include <core/robin_map.hpp>
#include <dataio/json.hpp>
#include <i18n/i18n.hpp>
#include <ui/i18n.hpp>

#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

namespace icons = ui::icons;
using Rect = sdl3::FRect;
using sdl3::Rgba;

// ══════════════════════════════════════════════════════════════════════════
// Panneaux et espaces de travail
// ══════════════════════════════════════════════════════════════════════════

// Titres : clés, traduites à l'affichage du dock.
const std::vector<ui::DockTab> &PanelCatalog() {
	static const std::vector<ui::DockTab> catalog = {
		{"explorer", "ui.explorer", icons::Codepoint(icons::MaterialIcons::FOLDER)},
		{"outliner", "studio.outliner", icons::Codepoint(icons::MaterialIcons::LIST)},
		{"mods", "ui.menu.mods", icons::Codepoint(icons::MaterialIcons::EXTENSION)},
		{"viewport", "studio.panel.viewport", icons::Codepoint(icons::MaterialIcons::VIEW_IN_AR)},
		{"script", "studio.script", icons::Codepoint(icons::MaterialIcons::CODE)},
		{"paint", "ui.painting", icons::Codepoint(icons::MaterialIcons::BRUSH)},
		{"properties", "studio.properties", icons::Codepoint(icons::MaterialIcons::TUNE)},
		{"world", "world.world", icons::Codepoint(icons::MaterialIcons::PUBLIC)},
		{"texture", "studio.textures", icons::Codepoint(icons::MaterialIcons::PALETTE)},
		{"uv", "studio.panel.uv", icons::Codepoint(icons::MaterialIcons::GRID_ON)},
		{"content", "studio.content", icons::Codepoint(icons::MaterialIcons::INVENTORY2)},
		{"console", "studio.console", icons::Codepoint(icons::MaterialIcons::TERMINAL)},
		{"nodal", "ui.mechanics", icons::Codepoint(icons::MaterialIcons::BUILD)},
		{"perf", "ui.performance", icons::Codepoint(icons::MaterialIcons::SPEED)},
		// Phase 6 : génération du monde.
		{"worldgen", "world.generator", icons::Codepoint(icons::MaterialIcons::TERRAIN)},
		{"worldmap", "ui.map", icons::Codepoint(icons::MaterialIcons::PUBLIC)},
		{"sandbox", "ui.test.bench", icons::Codepoint(icons::MaterialIcons::PLAY_ARROW)},
		// Phase 2 : atelier de modélisation.
		{"models", "studio.models", icons::Codepoint(icons::MaterialIcons::CATEGORY)},
		{"model", "studio.panel.model", icons::Codepoint(icons::MaterialIcons::TRANSFORM)},
		{"parts", "world.tree", icons::Codepoint(icons::MaterialIcons::LAYERS)},
		{"element", "ui.element", icons::Codepoint(icons::MaterialIcons::TUNE)},
		{"animation", "ui.animation", icons::Codepoint(icons::MaterialIcons::ANIMATION)},
	};
	return catalog;
}

namespace {

constexpr int kLayoutVersion = 4; // 2 : atelier de modélisation ; 3 : performances ; 4 : génération (phase 6)

// Dispositions : structure, défauts et JSON communs à toutes les applications (ui/dock.hpp).
ui::DockRegionState Region(std::vector<std::string> tabs, std::string active, float size, bool visible = true) {
	return ui::DockRegion(std::move(tabs), std::move(active), size, visible);
}

Workspace MakeWorkspace(std::string id, std::string title, char32_t icon, std::string tooltip, ui::DockState layout) {
	return ui::MakeDockWorkspace(std::move(id), std::move(title), icon, std::move(tooltip), std::move(layout));
}

} // namespace

// Titres et info-bulles : clés, traduites à l'affichage de la barre d'outils.
std::vector<Workspace> DefaultWorkspaces() {
	using R = ui::DockState;
	std::vector<Workspace> w;
	w.push_back(MakeWorkspace("world", "world.in.game.world", icons::Codepoint(icons::MaterialIcons::PUBLIC), "world.the.game.in.the.3d.view.live.entities.properties.pause",
							  R{{Region({"outliner", "mods"}, "outliner", 270), Region({"viewport", "script"}, "viewport", 0),
								 Region({"properties", "world"}, "properties", 340), Region({"console", "nodal", "perf"}, "console", 180)}}));
	w.push_back(MakeWorkspace("content", "studio.content", icons::Codepoint(icons::MaterialIcons::INVENTORY2), "studio.content.tooltip",
							  R{{Region({"explorer", "mods"}, "explorer", 240, false), Region({"content", "viewport", "script"}, "content", 0),
								 Region({"properties"}, "properties", 320, false), Region({"console"}, "console", 160, false)}}));
	w.push_back(MakeWorkspace("modeling", "studio.modeling", icons::Codepoint(icons::MaterialIcons::VIEW_IN_AR),
							  "studio.mod.3d.shapes.nodebox.rig.obj.b3d.cubes.pivots.collision",
							  R{{Region({"models", "parts", "explorer"}, "models", 270), Region({"model", "viewport", "script"}, "model", 0),
								 Region({"element", "uv", "parts"}, "element", 330), Region({"animation", "console"}, "animation", 190)}}));
	w.push_back(MakeWorkspace("painting", "studio.workspace.painting", icons::Codepoint(icons::MaterialIcons::BRUSH), "studio.pixel.art.model.or.block.texture.palette.uv.face",
							  R{{Region({"texture", "models"}, "texture", 270), Region({"paint", "model"}, "paint", 0), Region({"uv", "element"}, "uv", 320),
								 Region({"console"}, "console", 150, false)}}));
	w.push_back(MakeWorkspace("scripting", "studio.scripting", icons::Codepoint(icons::MaterialIcons::CODE), "studio.mod.scripts.editing.checking.hot.reload",
							  R{{Region({"explorer", "mods"}, "explorer", 260), Region({"script"}, "script", 0), Region({"perf", "world"}, "perf", 340),
								 Region({"console", "nodal"}, "console", 220)}}));
	w.push_back(MakeWorkspace("entities", "world.entity.properties", icons::Codepoint(icons::MaterialIcons::TUNE), "world.entity.selection.and.component.editing",
							  R{{Region({"outliner"}, "outliner", 280), Region({"viewport"}, "viewport", 0), Region({"properties"}, "properties", 380),
								 Region({"nodal", "console"}, "nodal", 200)}}));
	w.push_back(MakeWorkspace("worldgen", "ui.generation", icons::Codepoint(icons::MaterialIcons::TERRAIN), "world.relief.climate.biomes.structures.map.test.bench",
							  R{{Region({"worldgen"}, "worldgen", 360), Region({"worldmap", "viewport"}, "worldmap", 0),
								 Region({"sandbox", "mods"}, "sandbox", 320), Region({"console", "perf"}, "console", 160)}}));
	return w;
}

bool LoadWorkspaces(const fs::path &file, std::vector<Workspace> &workspaces, std::string &active) {
	return ui::LoadDockWorkspaces(file, workspaces, active, kLayoutVersion);
}

bool SaveWorkspaces(const fs::path &file, const std::vector<Workspace> &workspaces, std::string_view active) {
	return ui::SaveDockWorkspaces(file, workspaces, active, kLayoutVersion);
}

// ══════════════════════════════════════════════════════════════════════════
// World Outliner
// ══════════════════════════════════════════════════════════════════════════

namespace {

constexpr float kDistances[] = {0.f, 16.f, 32.f, 64.f, 128.f, 256.f};

std::string_view CategoryLabel(voxel::EntityCategory c) {
	switch (c) {
	case voxel::EntityCategory::Player: return ui::Tr("studio.outliner.category.players");
	case voxel::EntityCategory::Creature: return ui::Tr("studio.outliner.category.creatures");
	case voxel::EntityCategory::Item: return ui::Tr("studio.outliner.category.items");
	case voxel::EntityCategory::Projectile: return ui::Tr("studio.outliner.category.projectiles");
	default: return ui::Tr("studio.outliner.category.others");
	}
}

char32_t CategoryIcon(voxel::EntityCategory c) {
	switch (c) {
	case voxel::EntityCategory::Player: return icons::Codepoint(icons::MaterialIcons::PERSON);
	case voxel::EntityCategory::Creature: return icons::Codepoint(icons::MaterialIcons::PETS);
	case voxel::EntityCategory::Item: return icons::Codepoint(icons::MaterialIcons::STORAGE);
	case voxel::EntityCategory::Projectile: return icons::Codepoint(icons::MaterialIcons::ARROW_FORWARD);
	default: return icons::Codepoint(icons::MaterialIcons::CIRCLE);
	}
}

sdl3::Color CategoryColor(const ui::Theme &th, voxel::EntityCategory c) {
	switch (c) {
	case voxel::EntityCategory::Player: return th.info;
	case voxel::EntityCategory::Creature: return th.warning;
	case voxel::EntityCategory::Item: return th.success;
	case voxel::EntityCategory::Projectile: return th.danger;
	default: return th.textDim;
	}
}

} // namespace


// ══════════════════════════════════════════════════════════════════════════
// Propriétés d'entité
// ══════════════════════════════════════════════════════════════════════════

namespace {

std::string EntityLabel(ecs::World &w, ecs::Entity e) {
	const auto *k = w.Get<voxel::Kind>(e);
	return std::format("{} #{}", k ? k->id : std::string(ui::Tr("studio.entity")), e.index);
}

std::string_view JointLabel(voxel::JointType t) {
	switch (t) {
	case voxel::JointType::Attach: return ui::Tr("studio.joint.type.attach");
	case voxel::JointType::Hinge: return ui::Tr("studio.joint.type.hinge");
	case voxel::JointType::Slider: return ui::Tr("studio.joint.type.slider");
	case voxel::JointType::Pulley: return ui::Tr("studio.joint.type.pulley");
	case voxel::JointType::Rope: return ui::Tr("studio.joint.type.rope");
	}
	return "?";
}

/// Libellés des types de joints, dans l'ordre de `voxel::JointType`.
std::vector<std::string_view> JointLabels() {
	std::vector<std::string_view> out;
	for (int t = 0; t <= int(voxel::JointType::Rope); ++t)
		out.push_back(JointLabel(voxel::JointType(t)));
	return out;
}

std::string_view JointLimitsLabel(voxel::JointType t) {
	return ui::Tr(t == voxel::JointType::Hinge ? "studio.joint.limits.angle" : t == voxel::JointType::Pulley ? "studio.joint.limits.height" : "studio.joint.limits.distance");
}

std::string_view JointMotorLabel(voxel::JointType t) {
	return ui::Tr(t == voxel::JointType::Hinge ? "studio.joint.motor.angular" : "studio.joint.motor.linear");
}

/// Réglages d'un joint (partagés par les propriétés et l'éditeur de mécanismes).
/// Retourne faux si le joint doit être supprimé.
bool JointEditor(ui::Context &u, voxel::Joint &j, std::string_view target) {
	const ui::Theme &th = u.Style();
	u.Row({3, 1}, 26);
	int type = int(j.type);
	if (u.Choice(u.Next(), "##type", type, JointLabels())) {
		j.type = voxel::JointType(type);
		j.initialized = false; // nouvel état de référence
		j.position = j.velocity = 0;
	}
	const bool keep = !u.Button(std::string(ui::Tr("ui.action.delete")) + "##joint");
	u.Label(i18n::Fmt("studio.joint.target_position", target, j.position, j.type == voxel::JointType::Hinge ? "°" : " m"), th.textDim, 12);
	float anchor[3] = {j.anchor.x, j.anchor.y, j.anchor.z};
	if (u.DragFloats(ui::Tr("ui.anchor.carrier.frame"), anchor, 0.02f, "{:.2f}")) {
		j.anchor = {anchor[0], anchor[1], anchor[2]};
		j.initialized = false;
	}
	if (j.type == voxel::JointType::Slider) {
		float axis[3] = {j.axis.x, j.axis.y, j.axis.z};
		if (u.DragFloats(ui::Tr("ui.slide.axis"), axis, 0.02f, "{:.2f}"))
			j.axis = {axis[0], axis[1], axis[2]};
	}
	if (j.type == voxel::JointType::Pulley) {
		float rl[2] = {j.ratio, j.length};
		if (u.DragFloats(ui::Tr("ui.ratio.cable.length"), rl, 0.01f, "{:.2f}")) {
			j.ratio = std::max(0.05f, rl[0]);
			j.length = rl[1];
		}
	}
	if (j.type == voxel::JointType::Rope) {
		float len[1] = {j.length};
		if (u.DragFloats(ui::Tr("studio.joint.rope_length"), len, 0.02f, "{:.2f}", 0.f, 256.f))
			j.length = len[0];
	}
	if (j.type != voxel::JointType::Attach && j.type != voxel::JointType::Rope) {
		float lim[2] = {j.minLimit, j.maxLimit};
		if (u.DragFloats(JointLimitsLabel(j.type),
						 lim, j.type == voxel::JointType::Hinge ? 1.f : 0.05f, "{:.2f}")) {
			j.minLimit = lim[0];
			j.maxLimit = lim[1];
		}
		u.Checkbox(ui::Tr("ui.motor"), j.motor);
		if (j.motor) {
			float mv[2] = {j.motorSpeed, j.motorForce};
			if (u.DragFloats(JointMotorLabel(j.type), mv, 0.05f, "{:.2f}")) {
				j.motorSpeed = mv[0];
				j.motorForce = std::max(0.f, mv[1]);
			}
			u.Row({1, 1, 1}, 26);
			if (u.Button(ui::Tr("ui.reverse")))
				j.motorSpeed = -j.motorSpeed;
			if (u.Button(ui::Tr("ui.stop")))
				j.motorSpeed = 0;
			if (u.Button(ui::Tr("world.restart")))
				j.motorSpeed = j.motorSpeed == 0 ? 1.f : j.motorSpeed;
		}
	}
	return keep;
}

} // namespace

namespace {

using MI = icons::MaterialIcons;

[[nodiscard]] char32_t Ico(MI i) { return icons::Codepoint(i); }

/// Carte titrée : en-tête de section (icône, titre en capitales, filet) puis contenu sur fond relevé.
ui::WidgetBuilder Card(std::string_view title, MI icon, ui::WidgetBuilder body) {
	return ui::Column().Gap(6).Children({ui::Section(title, Ico(icon)), std::move(body).Class("card").Padding(10)});
}

/// Ligne « libellé : interrupteur » qui bascule un champ booléen d'un composant.
template <typename C> ui::WidgetBuilder ToggleRow(std::string_view label, Game &game, ecs::Entity e, bool value, bool C::*field) {
	return ui::PropertyRow(label, ui::Switch().Selected(value).OnClick([&game, e, field] {
		if (C *c = game.Ecs().Get<C>(e))
			c->*field = !(c->*field);
	}));
}

/// Ligne « libellé : curseur » sur un champ flottant d'un composant.
template <typename C> ui::WidgetBuilder SliderRow(std::string_view label, Game &game, ecs::Entity e, float value, float C::*field, float lo, float hi,
												  int decimals, std::string_view suffix = {}) {
	return ui::PropertyRow(label, ui::Slider(lo, hi).Value(value).ShowValue(decimals, suffix).Width(190.f).OnChange([&game, e, field](float v) {
		if (C *c = game.Ecs().Get<C>(e))
			c->*field = v;
	}));
}

/// Ligne « libellé : champ numérique » (glisser / taper) ; `apply` reçoit le composant et la valeur.
template <typename C, typename Fn>
ui::WidgetBuilder NumberRow(std::string_view label, Game &game, ecs::Entity e, float value, float step, int decimals, std::string_view suffix, float lo,
							float hi, Fn apply) {
	return ui::PropertyRow(label, ui::SpinBox(lo, hi, step).Value(value).ShowValue(decimals, suffix).Width(190.f).OnChange([&game, e, apply](float v) {
		if (C *c = game.Ecs().Get<C>(e))
			apply(*c, v);
	}));
}

/// Champ vectoriel sur un composant : `apply(composant, axe, valeur)`.
template <typename C, typename Fn>
ui::WidgetBuilder VectorRow(std::string_view label, Game &game, ecs::Entity e, std::initializer_list<float> values, float step, int decimals, Fn apply,
							std::string_view suffix = {}, float lo = -1e9f, float hi = 1e9f) {
	const std::vector<float> v(values);
	return ui::VectorField(label, v, step, decimals, [&game, e, apply](int axis, float x) {
		if (C *c = game.Ecs().Get<C>(e))
			apply(*c, axis, x);
	}, suffix, lo, hi);
}

std::vector<std::string> JointOptions() {
	const std::vector<std::string_view> labels = JointLabels();
	return {labels.begin(), labels.end()};
}

/// Réglages d'un joint (`index` dans `Joints` de `e`), en retenu.
ui::WidgetBuilder JointCard(Game &game, ecs::Entity e, size_t index, const voxel::Joint &j, const std::string &target) {
	const auto edit = [&game, e, index](auto fn) {
		return [&game, e, index, fn](auto... args) {
			if (auto *js = game.Ecs().Get<voxel::Joints>(e); js && index < js->list.size())
				fn(js->list[index], args...);
		};
	};
	const bool hinge = j.type == voxel::JointType::Hinge;
	ui::WidgetBuilder col = ui::Column().Class("subcard").Gap(6).Padding(8);
	col.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
		ui::Label(std::format("{} {} → {}", JointLabel(j.type), index + 1, target)).Bold().Ellipsis().Grow(),
		ui::ToolButton(Ico(MI::DELETE)).Tooltip(std::string(ui::Tr("net.delete.joint"))).OnClick([&game, e, index] {
			if (auto *js = game.Ecs().Get<voxel::Joints>(e); js && index < js->list.size())
				js->list.erase(js->list.begin() + std::ptrdiff_t(index));
		}),
	}));
	col.Child(ui::PropertyRow(ui::Tr("studio.joint.type"), ui::ComboBox().Options(JointOptions()).SelectedIndex(int(j.type))
												  .Width(190.f).OnIndexChanged(edit([](voxel::Joint &jt, int t) {
													  jt.type = voxel::JointType(t);
													  jt.initialized = false; // nouvel état de référence
													  jt.position = jt.velocity = 0;
												  }))));
	col.Child(ui::Label(i18n::Fmt("studio.joint.position", j.position, hinge ? "°" : " m")).FontSize(12.f).Opacity(0.7f));
	const std::vector<float> anchor = {j.anchor.x, j.anchor.y, j.anchor.z};
	col.Child(ui::VectorField(ui::Tr("ui.anchor.carrier.frame"), anchor, 0.02f, 2, edit([](voxel::Joint &jt, int a, float v) {
		jt.anchor[a] = v;
		jt.initialized = false;
	})));
	if (j.type == voxel::JointType::Slider) {
		const std::vector<float> axis = {j.axis.x, j.axis.y, j.axis.z};
		col.Child(ui::VectorField(ui::Tr("ui.slide.axis"), axis, 0.02f, 2, edit([](voxel::Joint &jt, int a, float v) { jt.axis[a] = v; })));
	}
	if (j.type == voxel::JointType::Pulley) {
		const std::vector<float> rl = {j.ratio, j.length};
		col.Child(ui::VectorField(ui::Tr("ui.ratio.cable.length"), rl, 0.01f, 2, edit([](voxel::Joint &jt, int a, float v) {
			(a == 0 ? jt.ratio : jt.length) = a == 0 ? std::max(0.05f, v) : v;
		})));
	}
	if (j.type == voxel::JointType::Rope)
		col.Child(ui::PropertyRow(ui::Tr("ui.rope.length"), ui::SpinBox(0.f, 256.f, 0.02f).Value(j.length).ShowValue(2, " m").Width(190.f)
																	 .OnChange(edit([](voxel::Joint &jt, float v) { jt.length = v; }))));
	if (j.type != voxel::JointType::Attach && j.type != voxel::JointType::Rope) {
		const std::vector<float> lim = {j.minLimit, j.maxLimit};
		col.Child(ui::VectorField(JointLimitsLabel(j.type), lim,
								  hinge ? 1.f : 0.05f, 2, edit([](voxel::Joint &jt, int a, float v) { (a == 0 ? jt.minLimit : jt.maxLimit) = v; })));
		col.Child(ui::PropertyRow(ui::Tr("ui.motor"), ui::Switch().Selected(j.motor).OnClick(edit([](voxel::Joint &jt) { jt.motor = !jt.motor; }))));
		if (j.motor) {
			const std::vector<float> mv = {j.motorSpeed, j.motorForce};
			col.Child(ui::VectorField(JointMotorLabel(j.type), mv, 0.05f, 2,
									  edit([](voxel::Joint &jt, int a, float v) { (a == 0 ? jt.motorSpeed : jt.motorForce) = a == 0 ? v : std::max(0.f, v); })));
			col.Child(ui::Row().Gap(6).Children({
				ui::Button(ui::Tr("ui.reverse")).Grow().OnClick(edit([](voxel::Joint &jt) { jt.motorSpeed = -jt.motorSpeed; })),
				ui::Button(ui::Tr("ui.stop")).Grow().OnClick(edit([](voxel::Joint &jt) { jt.motorSpeed = 0; })),
				ui::Button(ui::Tr("world.restart")).Grow().OnClick(edit([](voxel::Joint &jt) { jt.motorSpeed = jt.motorSpeed == 0 ? 1.f : jt.motorSpeed; })),
			}));
		}
	}
	return col;
}

ui::WidgetBuilder BuildProperties(PropertiesState &st, Game &game, ecs::Entity e, bool following, const std::vector<std::string> &sounds,
								  const ui::Theme &th) {
	ecs::World &w = game.Ecs();
	if (!e || !w.IsAlive(e))
		return ui::Column().Children({ui::EmptyState(Ico(MI::TOUCH_APP), ui::Tr("world.no.entity.selected"),
													 ui::Tr("studio.properties.empty_hint"))});
	const auto *kind = w.Get<voxel::Kind>(e);
	const bool isPlayer = e == game.Player();
	const voxel::EntityCategory cat = voxel::CategorizeEntity(kind ? kind->id : "", isPlayer, w.Has<voxel::Wander>(e));
	ui::WidgetBuilder page = ui::Column().Class("page").Gap(14);

	// ── En-tête : type, identifiant, actions ──
	{
		const auto *t = w.Get<voxel::Transform>(e);
		const math::IVec3 chunk = t ? voxel::ChunkOfPosition(t->position) : math::IVec3{};
		page.Child(ui::Row().Class("card").Gap(12).AlignItems(ui::Align::Center).Padding(12).Children({
			ui::ImageView(CategoryIcon(cat)).Width(30.f).Height(30.f).Color(CategoryColor(th, cat)),
			ui::Column().Gap(2).Grow().Children({
				ui::Label(kind ? kind->id : std::string(ui::Tr("ui.untyped"))).Bold().FontSize(16.f).Ellipsis(),
				ui::Label(i18n::Fmt("studio.properties.identity", CategoryLabel(cat), e.index, e.generation, chunk.x, chunk.y, chunk.z))
					.FontSize(12.f).Opacity(0.7f).Ellipsis(),
			}),
		}));
		page.Child(ui::Row().Wrap().Gap(6).Children({
			ui::Button(ui::Tr("ui.frame.f")).Grow().OnClick([&st] { st.pending.focus = true; }),
			ui::Button(ui::Tr(following ? "studio.properties.unfollow" : "studio.properties.follow")).Grow().OnClick([&st] { st.pending.toggleFollow = true; }),
			ui::DangerButton(ui::Tr("ui.action.delete")).Grow().Disabled(isPlayer).OnClick([&st, &game, e] {
				if (!game.Ecs().IsAlive(e))
					return;
				game.World().DespawnEntity(e);
				st.pending.despawned = true;
			}),
		}));
	}

	// ── Transform et vitesse ──
	if (const auto *t = w.Get<voxel::Transform>(e)) {
		ui::WidgetBuilder body = ui::Column().Gap(8);
		body.Child(VectorRow<voxel::Transform>(ui::Tr("ui.position"), game, e, {t->position.x, t->position.y, t->position.z}, 0.05f, 2,
											   [](voxel::Transform &c, int a, float v) { c.position[a] = v; }));
		body.Child(NumberRow<voxel::Transform>(ui::Tr("ui.orientation.yaw"), game, e, t->yaw * 180.f / std::numbers::pi_v<float>, 0.5f, 1, "°", -720.f, 720.f,
											   [](voxel::Transform &c, float v) { c.yaw = v * std::numbers::pi_v<float> / 180.f; }));
		if (const auto *v = w.Get<voxel::Velocity>(e))
			body.Child(VectorRow<voxel::Velocity>(ui::Tr("ui.speed.m.s"), game, e, {v->value.x, v->value.y, v->value.z}, 0.05f, 2,
												  [](voxel::Velocity &c, int a, float x) { c.value[a] = x; }));
		page.Child(Card(ui::Tr("ui.transform"), MI::OPEN_WITH, std::move(body)));
	}

	// ── Physique & collision (AABB) ──
	if (const auto *b = w.Get<voxel::Body>(e)) {
		ui::WidgetBuilder body = ui::Column().Gap(6);
		body.Child(VectorRow<voxel::Body>(ui::Tr("ui.collision.box.m"), game, e, {b->halfExtents.x * 2, b->halfExtents.y * 2, b->halfExtents.z * 2}, 0.01f, 2,
										  [](voxel::Body &c, int a, float v) { c.halfExtents[a] = v * 0.5f; }, {}, 0.05f, 64.f));
		body.Child(SliderRow<voxel::Body>(ui::Tr("ui.gravity"), game, e, b->gravity, &voxel::Body::gravity, -1.f, 1.f, 1));
		body.Child(ToggleRow<voxel::Body>(ui::Tr("ui.collide.with.blocks"), game, e, b->collide, &voxel::Body::collide));
		body.Child(ui::PropertyRow(ui::Tr("ui.state"), ui::Badge(ui::Tr(b->onGround ? "studio.properties.on_ground" : "studio.properties.in_air"), b->onGround ? th.success : th.textDim)));
		page.Child(Card(ui::Tr("ui.physics.collision"), MI::VIEW_IN_AR, std::move(body)));
	}

	// ── Santé ──
	if (const auto *h = w.Get<voxel::Health>(e)) {
		ui::WidgetBuilder body = ui::Column().Gap(6);
		body.Child(SliderRow<voxel::Health>(ui::Tr("ui.health.points"), game, e, h->current, &voxel::Health::current, 0.f, std::max(1.f, h->max), 1));
		body.Child(NumberRow<voxel::Health>(ui::Tr("ui.maximum"), game, e, h->max, 0.1f, 1, {}, 1.f, 10000.f, [](voxel::Health &c, float v) {
			c.max = v;
			c.current = std::min(c.current, c.max);
		}));
		page.Child(Card(ui::Tr("ui.health"), MI::FAVORITE, std::move(body)));
	}

	// ── Comportement ──
	if (const auto *wd = w.Get<voxel::Wander>(e)) {
		ui::WidgetBuilder body = ui::Column().Gap(6);
		body.Child(NumberRow<voxel::Wander>(ui::Tr("ui.walk.speed"), game, e, wd->speed, 0.02f, 2, " m/s", 0.f, 20.f, [](voxel::Wander &c, float v) { c.speed = v; }));
		body.Child(ui::Label(ui::TrF("ui.next_turn", wd->timer)).FontSize(12.f).Opacity(0.7f));
		page.Child(Card(ui::Tr("ui.behavior.wandering"), MI::PETS, std::move(body)));
	}

	// ── Apparence et données des mods ──
	if (const auto *sk = w.Get<voxel::Skin>(e))
		page.Child(Card(ui::Tr("ui.appearance"), MI::FACE,
						ui::Column().Child(ui::PropertyRow(ui::Tr("ui.menu.skin"), ui::Label(sk->id.empty() ? std::string(ui::Tr("ui.default")) : sk->id).Ellipsis()))));
	if (const auto *p = w.Get<voxel::Props>(e); p && !p->json.empty())
		page.Child(Card(ui::Tr("ui.mods.properties_json"), MI::DESCRIPTION, ui::Column().Child(ui::Label(p->json).WordWrap().FontSize(12.f).Opacity(0.8f))));

	// ── Éclairage ──
	{
		ui::WidgetBuilder body = ui::Column().Gap(6);
		body.Child(ui::PropertyRow(ui::Tr("ui.emit.light"), ui::Switch().Selected(w.Has<voxel::LightEmitter>(e)).OnClick([&game, e] {
			ecs::World &world = game.Ecs();
			if (world.Has<voxel::LightEmitter>(e))
				world.Remove<voxel::LightEmitter>(e);
			else
				world.Add(e, voxel::LightEmitter{});
		})));
		if (const auto *l = w.Get<voxel::LightEmitter>(e)) {
			body.Child(SliderRow<voxel::LightEmitter>(ui::Tr("ui.intensity"), game, e, l->intensity, &voxel::LightEmitter::intensity, 0.f, 4.f, 2));
			body.Child(SliderRow<voxel::LightEmitter>(ui::Tr("ui.range"), game, e, l->range, &voxel::LightEmitter::range, 1.f, 32.f, 1, " " + std::string(ui::Tr("studio.unit.blocks"))));
			body.Child(VectorRow<voxel::LightEmitter>(ui::Tr("ui.color.r.g.b"), game, e, {l->color.x * 255.f, l->color.y * 255.f, l->color.z * 255.f}, 1.f, 0,
													  [](voxel::LightEmitter &c, int a, float v) { c.color[a] = v / 255.f; }, {}, 0.f, 255.f));
			body.Child(VectorRow<voxel::LightEmitter>(ui::Tr("ui.light.position"), game, e, {l->offset.x, l->offset.y, l->offset.z}, 0.02f, 2,
													  [](voxel::LightEmitter &c, int a, float v) { c.offset[a] = v; }));
			body.Child(ToggleRow<voxel::LightEmitter>(ui::Tr("ui.on"), game, e, l->enabled, &voxel::LightEmitter::enabled));
		}
		page.Child(Card(ui::Tr("ui.lighting"), MI::LIGHTBULB, std::move(body)));
	}

	// ── Son ──
	{
		ui::WidgetBuilder body = ui::Column().Gap(6);
		body.Child(ui::PropertyRow(ui::Tr("ui.emit.sound"), ui::Switch().Selected(w.Has<voxel::SoundEmitter>(e)).OnClick([&game, e, first = sounds.empty() ? std::string() : sounds.front()] {
			ecs::World &world = game.Ecs();
			if (world.Has<voxel::SoundEmitter>(e))
				world.Remove<voxel::SoundEmitter>(e);
			else
				world.Add(e, voxel::SoundEmitter{first, 1.f, 16.f, true, true});
		})));
		if (const auto *snd = w.Get<voxel::SoundEmitter>(e)) {
			int index = -1;
			for (size_t i = 0; i < sounds.size(); ++i)
				if (sounds[i] == snd->sound)
					index = int(i);
			if (!sounds.empty())
				body.Child(ui::PropertyRow(ui::Tr("ui.sound"), ui::ComboBox().Options(sounds).SelectedIndex(index).Width(190.f).OnIndexChanged([&game, e, sounds](int i) {
					if (auto *c = game.Ecs().Get<voxel::SoundEmitter>(e); c && i >= 0 && size_t(i) < sounds.size())
						c->sound = sounds[size_t(i)];
				})));
			body.Child(SliderRow<voxel::SoundEmitter>(ui::Tr("ui.volume"), game, e, snd->volume, &voxel::SoundEmitter::volume, 0.f, 2.f, 2));
			body.Child(SliderRow<voxel::SoundEmitter>(ui::Tr("ui.range"), game, e, snd->range, &voxel::SoundEmitter::range, 2.f, 64.f, 0, " " + std::string(ui::Tr("studio.unit.blocks"))));
			body.Child(ToggleRow<voxel::SoundEmitter>(ui::Tr("ui.loop"), game, e, snd->loop, &voxel::SoundEmitter::loop));
			body.Child(ToggleRow<voxel::SoundEmitter>(ui::Tr("ui.active"), game, e, snd->enabled, &voxel::SoundEmitter::enabled));
		}
		page.Child(Card(ui::Tr("ui.sound"), MI::VOLUME_UP, std::move(body)));
	}

	// ── Masse ──
	page.Child(Card(ui::Tr("ui.mass"), MI::SPEED, ui::Column().Child(ui::PropertyRow(ui::Tr("ui.mass.pulleys.counterweights"),
		ui::SpinBox(0.1f, 100000.f, 1.f).Value(w.Has<voxel::Mass>(e) ? w.Get<voxel::Mass>(e)->kg : 70.f).ShowValue(0, " kg").Width(190.f).OnChange([&game, e](float v) {
			if (auto *m = game.Ecs().Get<voxel::Mass>(e))
				m->kg = v;
			else
				game.Ecs().Add(e, voxel::Mass{v});
		})))));

	// ── Mécanique : joints portés, reçus, nouveau joint ──
	{
		ui::WidgetBuilder body = ui::Column().Gap(8);
		if (const auto *js = w.Get<voxel::Joints>(e))
			for (size_t i = 0; i < js->list.size(); ++i) {
				const ecs::Entity target = voxel::FindByUid(w, js->list[i].target);
				body.Child(JointCard(game, e, i, js->list[i], target ? EntityLabel(w, target) : std::string(ui::Tr("ui.target.not.loaded"))));
			}
		if (const auto *uid = w.Get<voxel::Uid>(e))
			w.MakeQuery<const voxel::Joints>().Each([&](ecs::Entity owner, const voxel::Joints &js) {
				for (const voxel::Joint &j : js.list)
					if (j.target == uid->value)
						body.Child(ui::Label(ui::TrF("ui.received_from", JointLabel(j.type), EntityLabel(w, owner))).FontSize(12.f).Opacity(0.7f));
			});
		std::vector<ecs::Entity> near;
		std::vector<std::string> labels;
		if (const auto *t = w.Get<voxel::Transform>(e)) {
			std::vector<std::pair<float, ecs::Entity>> cand;
			w.MakeQuery<const voxel::Transform>().Each([&](ecs::Entity o, const voxel::Transform &ot) {
				if (o != e && o != game.Player())
					cand.push_back({(ot.position - t->position).LengthSq(), o});
			});
			std::ranges::sort(cand, {}, &std::pair<float, ecs::Entity>::first);
			for (size_t i = 0; i < cand.size() && i < 24; ++i) {
				near.push_back(cand[i].second);
				labels.push_back(std::format("{} ({:.1f} m)", EntityLabel(w, cand[i].second), std::sqrt(cand[i].first)));
			}
		}
		if (!near.empty()) {
			st.newJointTarget = std::clamp(st.newJointTarget, 0, int(near.size()) - 1);
			body.Child(ui::PropertyRow(ui::Tr("net.new.joint.to"), ui::ComboBox().Options(std::move(labels)).Bind(st.newJointTarget).Width(190.f)));
			body.Child(ui::Row().Gap(6).Children({
				ui::ComboBox().Options(JointOptions()).Bind(st.newJointType).Grow(),
				ui::PrimaryButton(ui::Tr("net.add.joint")).OnClick([&game, &st, e, near] {
					ecs::World &world = game.Ecs();
					if (st.newJointTarget < 0 || size_t(st.newJointTarget) >= near.size() || !world.IsAlive(near[size_t(st.newJointTarget)]))
						return;
					voxel::Joint j;
					j.type = voxel::JointType(std::clamp(st.newJointType, 0, 4));
					j.target = voxel::EnsureUid(world, near[size_t(st.newJointTarget)]);
					voxel::EnsureUid(world, e);
					if (auto *js = world.Get<voxel::Joints>(e))
						js->list.push_back(j);
					else
						world.Add(e, voxel::Joints{{j}});
				}),
			}));
		} else {
			body.Child(ui::Label(ui::Tr("world.no.nearby.entity")).FontSize(12.f).Opacity(0.7f));
		}
		page.Child(Card(ui::Tr("net.mechanics.joints"), MI::BUILD, std::move(body)));
	}

	// ── Composants présents ──
	{
		std::vector<std::string> names;
		const auto has = [&]<typename C>(const char *name) {
			if (w.Has<C>(e))
				names.emplace_back(name);
		};
		has.template operator()<voxel::Transform>("Transform");
		has.template operator()<voxel::Velocity>("Velocity");
		has.template operator()<voxel::Body>("Body");
		has.template operator()<voxel::Health>("Health");
		has.template operator()<voxel::Kind>("Kind");
		has.template operator()<voxel::Skin>("Skin");
		has.template operator()<voxel::Props>("Props");
		has.template operator()<voxel::Wander>("Wander");
		has.template operator()<voxel::Transient>("Transient");
		has.template operator()<voxel::GridCell>("GridCell");
		has.template operator()<voxel::Uid>("Uid");
		has.template operator()<voxel::Mass>("Mass");
		has.template operator()<voxel::LightEmitter>("LightEmitter");
		has.template operator()<voxel::SoundEmitter>("SoundEmitter");
		has.template operator()<voxel::Joints>("Joints");
		page.Child(Card(ui::Tr("ui.ecs.components"), MI::LAYERS, ui::Column().Child(ui::ChipList(names, th.info))));
	}
	return ui::Scroll().Child(std::move(page));
}

} // namespace

PropertiesActions PresentProperties(ui::Ui &ui, const Rect &r, PropertiesState &st, Game &game, ecs::Entity e, bool following,
									const std::vector<std::string> &sounds, float dt) {
	// Valeurs vivantes (la simulation tourne) : relues à chaque image sous le pointeur, dix fois par seconde
	// ailleurs, jamais sans entité. `Rebuild` garde l'état d'interaction (défilement, saisie, glissé, liste ouverte).
	st.age += dt;
	if (game.Ecs().IsAlive(e) && (st.age >= 0.1f || r.Contains(ui.PointerPosition()))) {
		++st.frame;
		st.age = 0.f;
	}
	const uint64_t key = ui::Signature{}.Add(st.frame).Add(e.Bits()).Add(game.Ecs().IsAlive(e)).Add(following).Add(i18n::I18n().Version()).value;
	ui.Rebuild(key, [&] { return BuildProperties(st, game, e, following, sounds, ui.GetTheme()); });
	st.pending = {};
	ui.Present(dt, r);
	return std::exchange(st.pending, PropertiesActions{});
}

std::optional<OutlinerEvent> PresentOutliner(ui::Ui &ui, const Rect &r, OutlinerState &st, Game &game, ecs::Entity selected, const math::FVector3 &from,
											 uint64_t now, float dt) {
	// ── Relevé (5 Hz, et à chaque changement de filtre) : lecture directe de l'ECS vivant ──
	if (now >= st.nextRefresh) {
		st.nextRefresh = now + 200;
		voxel::OutlinerFilter f;
		f.text = st.text;
		if (st.category > 0)
			f.category = voxel::EntityCategory(st.category - 1);
		f.maxDistance = kDistances[std::clamp(st.distance, 0, int(std::size(kDistances)) - 1)];
		st.rows = std::make_shared<const voxel::OutlinerResult>(voxel::CollectEntities(game.Ecs(), game.Player(), f, from, 20000));
		++st.version;
	}
	const ui::Signature key = ui::Signature{}.Add(st.version).Add(selected.Bits());
	ui.Rebuild(key.value, [&] {
		const ui::Theme &th = ui.GetTheme();
		const std::shared_ptr<const voxel::OutlinerResult> rows = st.rows;
		size_t shown = 0;
		for (size_t n : rows->perCategory)
			shown += n;
		const auto refresh = [&st](auto...) { st.nextRefresh = 0; };
		std::vector<std::string> cats;
		cats.emplace_back(ui::Tr("studio.outliner.category.all"));
		for (size_t c = 0; c < size_t(voxel::EntityCategory::Count); ++c)
			cats.emplace_back(CategoryLabel(voxel::EntityCategory(c)));
		std::vector<std::string> dists;
		for (const float d : kDistances)
			dists.push_back(d > 0.f ? std::format("{:.0f} m", d) : std::string(ui::Tr("studio.outliner.anywhere")));
		ui::WidgetBuilder col = ui::Column().Gap(8).Padding(8);
		col.Child(ui::LineEdit().Id("outliner.filter").Bind(st.text).Placeholder(std::string(ui::Tr("ui.filter.by.identifier"))).OnEdited(refresh));
		col.Child(ui::Row().Gap(6).Children({
			ui::ComboBox().Options(std::move(cats)).Bind(st.category).Grow().OnIndexChanged(refresh).Tooltip(std::string(ui::Tr("ui.category"))),
			ui::ComboBox().Options(std::move(dists)).Bind(st.distance).Grow().OnIndexChanged(refresh).Tooltip(std::string(ui::Tr("ui.maximum.distance"))),
		}));
		// Compteurs par catégorie (pastilles colorées) et total.
		ui::WidgetBuilder counts = ui::Row().Wrap().Gap(6).AlignItems(ui::Align::Center);
		for (size_t c = 0; c < rows->perCategory.size(); ++c)
			if (rows->perCategory[c] > 0)
				counts.Child(ui::Badge(std::format("{} {}", CategoryLabel(voxel::EntityCategory(c)), rows->perCategory[c]),
									   CategoryColor(th, voxel::EntityCategory(c))));
		col.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
			ui::Label(ui::Tr("world.world.entities")).FontSize(11.f).Bold().Opacity(0.7f).Grow(),
			ui::Label(std::format("{} / {}", shown, rows->total)).FontSize(12.f).Opacity(0.7f).Tooltip(std::string(ui::Tr("ui.shown.total"))),
		}));
		col.Child(std::move(counts));
		if (rows->entries.empty()) {
			col.Child(ui::EmptyState(Ico(MI::SEARCH), ui::Tr(rows->total ? "studio.outliner.no_match" : "studio.outliner.empty")).Grow());
			return col;
		}
		// Tableau virtualisé et triable (clic sur un en-tête) ; double-clic : cadrer.
		ui::TableModel model;
		model.rowCount = [rows] { return rows->entries.size(); };
		model.columnCount = [] { return size_t(3); };
		model.text = [rows](size_t i, size_t c) -> std::string {
			const voxel::OutlinerEntry &e = rows->entries[i];
			return c == 0 ? e.kind : c == 1 ? std::string(CategoryLabel(e.category)) : std::format("{:.0f} m", e.distance);
		};
		model.icon = [rows](size_t i) { return CategoryIcon(rows->entries[i].category); };
		int selectedRow = -1;
		for (size_t i = 0; i < rows->entries.size(); ++i)
			if (rows->entries[i].entity == selected)
				selectedRow = int(i);
		col.Child(ui::TableView().Id("outliner.table").Model(std::move(model)).Headers({ui::Tr("world.entity"), ui::Tr("ui.category"), ui::Tr("ui.distance")}).ColumnWeights({5.f, 3.f, 2.2f})
					  .SelectedIndex(selectedRow).Grow()
					  .OnSelect([&st, rows](int i) {
						  if (i >= 0 && size_t(i) < rows->entries.size())
							  st.pending = OutlinerEvent{rows->entries[size_t(i)].entity, false};
					  })
					  .OnActivate([&st, rows](int i) {
						  if (i >= 0 && size_t(i) < rows->entries.size())
							  st.pending = OutlinerEvent{rows->entries[size_t(i)].entity, true};
					  }));
		col.Child(ui::Label(ui::Tr("ui.click.select.double.click.frame.in.3d.view.click.header")).FontSize(11.f).Opacity(0.6f).Ellipsis());
		return col;
	});
	st.pending.reset();
	ui.Present(dt, r);
	return std::exchange(st.pending, std::nullopt);
}

// ══════════════════════════════════════════════════════════════════════════
// Gestionnaire de mods : surveillance du dossier (thread de fond) + panneau retenu
// ══════════════════════════════════════════════════════════════════════════

namespace {

/// Signature du dossier des mods : chemins relatifs, tailles et dates de modification de
/// tous ses fichiers (un ajout, une suppression ou une modification la change).
uint64_t DirectorySignature(const fs::path &dir, const std::stop_token &stop) {
	ui::Signature sig;
	std::error_code ec;
	std::vector<std::tuple<std::string, uintmax_t, int64_t>> files; // trié : ordre de parcours indifférent
	for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
		if (stop.stop_requested())
			return 0;
		if (!it->is_regular_file(ec))
			continue;
		const auto when = it->last_write_time(ec).time_since_epoch().count();
		files.emplace_back(fs::relative(it->path(), dir, ec).generic_string(), it->file_size(ec), int64_t(when));
	}
	std::ranges::sort(files);
	for (const auto &[path, size, when] : files)
		sig.Add(path).Add(size).Add(when);
	return sig.Add(files.size()).value;
}

} // namespace

bool ModWatcher::Update(jobs::ThreadPool &pool, const fs::path &dir, const std::set<std::string> &disabled, uint64_t now, uint64_t periodMs) {
	bool changed = false;
	if (m_scan.Poll())
		if (const Scan *scan = m_scan.Get(); scan && !scan->unchanged) {
			m_latest = scan->snapshot;
			++m_version;
			changed = true;
		}
	if (now >= m_next && !m_scan.Loading()) {
		m_next = now + periodMs;
		// Copies seulement : la tâche ne touche à rien de partagé (pas de verrou côté interface).
		m_scan.Request(
			pool,
			[dir, disabled, known = m_latest.signature, first = m_version == 0](std::stop_token stop) {
				Scan scan;
				scan.snapshot.signature = DirectorySignature(dir, stop);
				if (stop.stop_requested() || (!first && scan.snapshot.signature == known)) {
					scan.unchanged = true;
					return scan;
				}
				voxel::ModManager mods;
				mods.Discover(dir, disabled); // lecture des mod.json hors du thread de l'interface
				scan.snapshot.mods = std::move(mods.Mods());
				return scan;
			},
			jobs::Priority::Low);
	}
	return changed;
}

std::string ApplyModsSnapshot(App &app, const ModsSnapshot &snapshot) {
	std::vector<std::string> added, removed, updated;
	std::vector<voxel::ModInfo> next = snapshot.mods;
	app.content.LocalizeMods(next); // comparé et affiché dans la langue courante
	for (const voxel::ModInfo &m : next) {
		const voxel::ModInfo *cur = app.content.mods.Find(m.id);
		if (!cur)
			added.push_back(m.name.empty() ? m.id : m.name);
		else if (cur->version != m.version || cur->name != m.name || cur->description != m.description || cur->settings.size() != m.settings.size())
			updated.push_back(m.name.empty() ? m.id : m.name); // le nombre de blocs n'est connu qu'au chargement du contenu
	}
	for (const voxel::ModInfo &m : app.content.mods.Mods())
		if (std::ranges::none_of(snapshot.mods, [&](const voxel::ModInfo &s) { return s.id == m.id; }))
			removed.push_back(m.name.empty() ? m.id : m.name);
	if (added.empty() && removed.empty() && updated.empty())
		return {};
	const auto join = [](const std::vector<std::string> &v) {
		std::string out;
		for (const std::string &s : v)
			out += (out.empty() ? "" : ", ") + s;
		return out;
	};
	std::string message;
	if (!added.empty())
		message += ui::TrArg("ui.mods.added", join(added));
	if (!removed.empty())
		message += (message.empty() ? "" : " · ") + ui::TrArg("ui.removed", join(removed));
	if (!updated.empty())
		message += (message.empty() ? "" : " · ") + ui::TrArg("ui.updated", join(updated));
	if (app.game) // partie en cours : contenu figé, pris en compte au prochain monde
		return message + " · " + std::string(ui::Tr("world.applies.to.next.world"));
	// Listes à jour (menus, Studio) ; le contenu sera rechargé au prochain monde. Les nombres de
	// blocs, comptés au chargement du contenu, sont repris pour les mods déjà chargés.
	for (voxel::ModInfo &m : next)
		if (const voxel::ModInfo *cur = app.content.mods.Find(m.id); cur && m.blockCount == 0)
			m.blockCount = cur->blockCount;
	app.content.mods.Mods() = std::move(next);
	app.contentDirty = true;
	return message;
}

std::optional<ModFileRequest> PresentMods(ui::Ui &ui, const Rect &r, ModsPanelState &st, App &app, const ModWatcher &watcher, float dt) {
	st.createMod = false;
	ui::Signature key;
	key.Add(watcher.Version()).Add(app.content.mods.Mods().size()).Add(app.contentDirty).Add(app.hotReload.enabled).Add(app.game != nullptr)
		.Add(app.reloadLog.size()).Add(app.content.blocks.Count());
	for (const std::string &d : app.settings.disabledMods)
		key.Add(d);
	ui.Rebuild(key.value, [&] {
		const ui::Theme &th = ui.GetTheme();
		const auto &mods = app.content.mods.Mods();
		const bool inGame = app.game != nullptr;
		size_t enabled = 0;
		for (const voxel::ModInfo &m : mods)
			enabled += !app.settings.disabledMods.contains(m.id);
		ui::WidgetBuilder page = ui::Column().Class("page").Gap(12).Padding(8);
		// Tableau de bord.
		page.Child(ui::Row().Wrap().Gap(8).Children({
			ui::StatTile(ui::Tr("ui.menu.mods"), std::to_string(mods.size()), Ico(MI::EXTENSION)).Grow(),
			ui::StatTile(ui::Tr("ui.active.2"), std::to_string(enabled), Ico(MI::CHECK_CIRCLE), th.success).Grow(),
			ui::StatTile(ui::Tr("ui.blocks"), std::to_string(app.content.blocks.Count()), Ico(MI::VIEW_IN_AR)).Grow(),
			ui::StatTile(ui::Tr("studio.textures"), std::to_string(app.content.layerCount), Ico(MI::PALETTE)).Grow(),
		}));
		// Actions : rechargement des scripts, rechargement à chaud.
		page.Child(ui::Row().Wrap().Class("card").Gap(10).AlignItems(ui::Align::Center).Padding(10).Children({
			ui::PrimaryButton(ui::Tr("ui.mods.new_mod")).Id("studio.mods.new").OnClick([&st] { st.createMod = true; })
				.Tooltip(std::string(ui::Tr("world.create.a.starter.mod.in.the.mods.folder"))),
			ui::Button(ui::Tr("studio.reload.scripts")).Id("studio.mods.reload").Disabled(!inGame || !app.game->Scripts()).OnClick([&app] {
				if (app.game && app.game->Scripts())
					app.game->ReloadScripts();
			}).Tooltip(std::string(ui::Tr("world.world.state.is.preserved"))),
			ui::Spacer(),
			ui::Label(ui::Tr("studio.hot.reload")).Id("studio.mods.hotreload").FontSize(12.f).Opacity(0.8f),
			ui::Switch().Bind(app.hotReload.enabled).Tooltip(std::string(ui::Tr("studio.scripts.definitions.and.textures.reloaded.when.modified"))),
		}));
		if (app.contentDirty)
			page.Child(ui::Label(ui::Tr("studio.pending.changes.content.will.be.reloaded.on.the.next")).WordWrap().Color(th.warning).FontSize(12.f));
		if (const ModsSnapshot *snap = watcher.Latest(); snap && inGame) {
			size_t fresh = 0;
			for (const voxel::ModInfo &m : snap->mods)
				fresh += app.content.mods.Find(m.id) == nullptr;
			if (fresh)
				page.Child(ui::Label(ui::TrF("ui.mods.detected", fresh)).WordWrap().Color(th.info).FontSize(12.f));
		}
		if (!app.reloadLog.empty())
			page.Child(ui::Label(i18n::Localize(app.reloadLog.back())).Ellipsis().Tooltip(i18n::Localize(app.reloadLog.back())).Color(th.info).FontSize(12.f));
		if (mods.empty())
			page.Child(ui::EmptyState(Ico(MI::EXTENSION), ui::Tr("studio.no.mod"), ui::TrArg("studio.add.a.mod.folder.in.it.appears.here.automatically", app.opt.mods.string())));
		// Une carte par mod.
		for (const voxel::ModInfo &m : mods) {
			const bool on = !app.settings.disabledMods.contains(m.id);
			const std::string id = m.id;
			ui::WidgetBuilder card = ui::Column().Class("card").Gap(8).Padding(12);
			card.Child(ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({
				ui::ImageView(Ico(MI::EXTENSION)).Width(24.f).Height(24.f).Color(on ? th.accent : th.textDim),
				ui::Column().Gap(1).Grow().Children({
					ui::Label(m.name.empty() ? m.id : m.name).Bold().Ellipsis(),
					ui::Label(std::format("{} · v{}{}", m.id, m.version.empty() ? "?" : m.version, m.author.empty() ? "" : " · " + m.author)).FontSize(12.f).Opacity(0.65f).Ellipsis(),
				}),
				ui::Switch().Id("studio.mod." + id).Selected(on).Disabled(inGame || id == "core")
					.Tooltip(std::string(ui::Tr(inGame ? "studio.mods.toggle_in_game" : id == "core" ? "ui.base.content.always.enabled" : "studio.enable.or.disable.the.mod")))
					.OnClick([&app, id] {
						if (const voxel::ModInfo *mod = app.content.mods.Find(id); mod && !app.game)
							app.ToggleMod(*mod, app.settings.disabledMods.contains(id));
					}),
			}));
			if (!m.description.empty())
				card.Child(ui::Label(m.description).WordWrap().FontSize(12.f).Opacity(0.8f));
			std::vector<std::string> chips = {ui::TrF("ui.count.blocks", m.blockCount), ui::TrF("ui.count.scripts", m.scripts.size()), ui::TrF("ui.count.settings", m.settings.size())};
			for (const std::string &d : m.dependencies)
				chips.push_back(ui::TrArg("ui.depends.on", d));
			card.Child(ui::ChipList(chips, on ? th.info : th.textDim));
			// Fichiers du mod à ouvrir dans l'éditeur du Studio.
			ui::WidgetBuilder files = ui::Row().Wrap().Gap(6);
			const auto fileButton = [&](std::string label, const fs::path &file) {
				files.Child(ui::Button(label).Class("small").Disabled(!fs::exists(file)).Tooltip(file.string()).OnClick([&st, file, id] { st.request = ModFileRequest{file, id}; }));
			};
			fileButton("mod.json", m.directory / "mod.json");
			if (m.hasConfig)
				fileButton("config.json", m.directory / "config.json");
			for (size_t i = 0; i < m.scripts.size() && i < 3; ++i)
				fileButton(fs::relative(m.scripts[i], m.directory).generic_string(), m.scripts[i]);
			card.Child(std::move(files));
			page.Child(std::move(card));
		}
		return ui::Scroll().Child(std::move(page));
	});
	st.request.reset();
	ui.Present(dt, r);
	return std::exchange(st.request, std::nullopt);
}

// ══════════════════════════════════════════════════════════════════════════
// Création d'un mod de départ
// ══════════════════════════════════════════════════════════════════════════

bool ValidModId(std::string_view id) noexcept {
	if (id.empty() || id.size() > 48 || id == "core")
		return false;
	for (const char c : id)
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
			return false;
	return true;
}

Result<fs::path, std::string> CreateStarterMod(const fs::path &modsDir, std::string_view id, std::string_view name, std::string_view description,
											   std::string_view author, std::string_view version) {
	if (!ValidModId(id))
		return Err(i18n::Msg("studio.newmod.error.invalid_id"));
	const std::string modId(id);
	const fs::path dir = modsDir / modId;
	std::error_code ec;
	if (fs::exists(dir, ec))
		return Err(i18n::Msg("studio.newmod.error.exists", dir.string()));
	for (const char *sub : {"textures", "blocks", "recipes"})
		fs::create_directories(dir / sub, ec);
	if (ec)
		return Err(i18n::Msg("studio.newmod.error.folder", ec.message()));
	const std::string displayName = name.empty() ? modId : std::string(name);
	const std::string desc = description.empty() ? std::string(ui::Tr("studio.starter.description")) : std::string(description);
	const std::string who = author.empty() ? std::string("studio") : std::string(author);
	const std::string ver = version.empty() ? std::string("0.1.0") : std::string(version);

	// mod.json
	dataio::NodePtr meta = dataio::Node::MakeObject();
	meta->Set("id", dataio::Node::MakeString(modId));
	meta->Set("name", dataio::Node::MakeString(displayName));
	meta->Set("author", dataio::Node::MakeString(who));
	meta->Set("version", dataio::Node::MakeString(ver));
	meta->Set("priority", dataio::Node::MakeInt(10));
	meta->Set("category", dataio::Node::MakeString(std::string(ui::Tr("studio.starter.tag"))));
	meta->Set("description", dataio::Node::MakeString(desc));
	dataio::NodePtr deps = dataio::Node::MakeArray();
	deps->Push(dataio::Node::MakeString("core"));
	meta->Set("dependencies", std::move(deps));
	dataio::NodePtr tags = dataio::Node::MakeArray();
	tags->Push(dataio::Node::MakeString(std::string(ui::Tr("studio.starter.tag"))));
	tags->Push(dataio::Node::MakeString("studio"));
	meta->Set("tags", std::move(tags));
	dataio::NodePtr added = dataio::Node::MakeArray();
	added->Push(dataio::Node::MakeString("starter_block"));
	meta->Set("addedBlocks", std::move(added));
	if (!dataio::SaveJsonFile((dir / "mod.json").string(), meta))
		return Err(i18n::Msg("studio.newmod.error.write", "mod.json"));

	// config.json
	dataio::NodePtr cfg = dataio::Node::MakeObject();
	cfg->Set("type", dataio::Node::MakeString("config"));
	cfg->Set("values", dataio::Node::MakeObject());
	if (!dataio::SaveJsonFile((dir / "config.json").string(), cfg))
		return Err(i18n::Msg("studio.newmod.error.write", "config.json"));

	// textures/assets.json : texture procédurale (aucun PNG à fournir pour démarrer).
	dataio::NodePtr assets = dataio::Node::MakeArray();
	dataio::NodePtr tex = dataio::Node::MakeObject();
	tex->Set("type", dataio::Node::MakeString("texture"));
	tex->Set("id", dataio::Node::MakeString("starter_block"));
	dataio::NodePtr proc = dataio::Node::MakeObject();
	dataio::NodePtr color = dataio::Node::MakeArray();
	for (const int v : {96, 158, 232})
		color->Push(dataio::Node::MakeInt(v));
	proc->Set("color", std::move(color));
	tex->Set("procedural", std::move(proc));
	assets->Push(std::move(tex));
	if (!dataio::SaveJsonFile((dir / "textures" / "assets.json").string(), assets))
		return Err(i18n::Msg("studio.newmod.error.write", "textures/assets.json"));

	// blocks/starter_block.json
	dataio::NodePtr blocks = dataio::Node::MakeArray();
	dataio::NodePtr block = dataio::Node::MakeObject();
	block->Set("id", dataio::Node::MakeString("starter_block"));
	block->Set("displayName", dataio::Node::MakeString(std::string(ui::Tr("studio.starter.block.name"))));
	block->Set("description", dataio::Node::MakeString(i18n::Fmt("studio.starter.block.description", modId)));
	dataio::NodePtr btags = dataio::Node::MakeArray();
	btags->Push(dataio::Node::MakeString("starter"));
	block->Set("tags", std::move(btags));
	dataio::NodePtr graphics = dataio::Node::MakeObject();
	graphics->Set("texture", dataio::Node::MakeString("starter_block"));
	graphics->Set("material", dataio::Node::MakeString("OPAQUE"));
	block->Set("graphics", std::move(graphics));
	block->Set("sounds", dataio::Node::MakeString("core:stone"));
	dataio::NodePtr gameplay = dataio::Node::MakeObject();
	gameplay->Set("hardness", dataio::Node::MakeFloat(1.5));
	gameplay->Set("tool", dataio::Node::MakeString("pickaxe"));
	gameplay->Set("drops", dataio::Node::MakeString(modId + ":starter_block"));
	block->Set("gameplay", std::move(gameplay));
	blocks->Push(std::move(block));
	if (!dataio::SaveJsonFile((dir / "blocks" / "starter_block.json").string(), blocks))
		return Err(i18n::Msg("studio.newmod.error.write", "blocks/starter_block.json"));

	// recipes/starter.json : recette simple (planches + pierre → bloc de départ).
	dataio::NodePtr recipes = dataio::Node::MakeArray();
	dataio::NodePtr recipe = dataio::Node::MakeObject();
	recipe->Set("type", dataio::Node::MakeString("recipe"));
	recipe->Set("id", dataio::Node::MakeString(modId + ":starter_block"));
	recipe->Set("result", dataio::Node::MakeString(modId + ":starter_block"));
	recipe->Set("count", dataio::Node::MakeInt(1));
	dataio::NodePtr ingredients = dataio::Node::MakeArray();
	ingredients->Push(dataio::Node::MakeString("core:oak_planks"));
	ingredients->Push(dataio::Node::MakeString("core:stone"));
	recipe->Set("ingredients", std::move(ingredients));
	recipes->Push(std::move(recipe));
	if (!dataio::SaveJsonFile((dir / "recipes" / "starter.json").string(), recipes))
		return Err(i18n::Msg("studio.newmod.error.write", "recipes/starter.json"));

	// init.script : commande et message de bienvenue, prêts à étendre. L'identifiant de
	// commande remplace les tirets du nom de mod (les deux restent valides en script).
	std::string scriptId = modId;
	std::ranges::replace(scriptId, '-', '_');
	{
		std::ofstream script(dir / "init.script", std::ios::binary | std::ios::trunc);
		if (!script)
			return Err(i18n::Msg("studio.newmod.error.write", "init.script"));
		script << "# " << i18n::Fmt("studio.starter.script.title", modId) << "\n"
			   << "# " << ui::Tr("studio.starter.script.content") << "\n\n"
			   << "voxel.command(\"hello_" << scriptId << "\", \"/hello_" << scriptId << "\", \"" << i18n::Fmt("studio.starter.script.help", modId) << "\", fn(sender, args) {\n"
			   << "    return \"" << i18n::Fmt("studio.starter.script.hello", modId) << "\"\n"
			   << "})\n\n"
			   << "voxel.on(\"player_join\", fn(player) {\n"
			   << "    game.say(\"" << i18n::Fmt("studio.starter.script.loaded", modId, "/hello_" + scriptId) << "\")\n"
			   << "})\n";
		if (!script)
			return Err(i18n::Msg("studio.newmod.error.write", "init.script"));
	}
	{
		std::ofstream readme(dir / "README.md", std::ios::binary | std::ios::trunc);
		readme << "# " << displayName << "\n\n"
			   << ui::Tr("studio.starter.readme.intro") << "\n\n"
			   << "- " << i18n::Fmt("studio.starter.readme.mod", "`mod.json`") << "\n"
			   << "- " << i18n::Fmt("studio.starter.readme.block", "`blocks/starter_block.json`", "`" + modId + ":starter_block`", "`textures/assets.json`") << "\n"
			   << "- " << i18n::Fmt("studio.starter.readme.recipe", "`recipes/starter.json`") << "\n"
			   << "- " << i18n::Fmt("studio.starter.readme.script", "`init.script`", "`/hello_" + scriptId + "`") << "\n\n"
			   << ui::Tr("studio.starter.readme.reload") << "\n";
	}
	return Ok(dir);
}

// ── Panneau « Monde » retenu : heure + actions (les statistiques restent immédiates) ──

ui::WidgetBuilder BuildWorldPanel(App &app) {
	// Les rappels relisent `app.game` au clic : la partie peut changer pendant que le Studio est ouvert.
	const auto setTime = [&app](float t) {
		if (app.game)
			app.game->SetTimeOfDay(t);
	};
	return ui::Column().Gap(10).Padding(4).Children({
		ui::Section(ui::Tr("world.time"), Ico(MI::SCHEDULE)).Id("world.sec.time"),
		ui::Slider(0.f, 0.999f).Id("world.time").OnChange(setTime),
		ui::Row().Gap(6).Children({
			ui::Button(ui::Tr("world.start_time.dawn")).Grow().OnClick([setTime] { setTime(0.27f); }),
			ui::Button(ui::Tr("world.start_time.noon")).Grow().OnClick([setTime] { setTime(0.5f); }),
			ui::Button(ui::Tr("world.start_time.night")).Grow().OnClick([setTime] { setTime(0.0f); }),
		}),
		ui::Section(ui::Tr("ui.actions"), Ico(MI::BOLT)).Id("world.sec.actions"),
		ui::Row().Wrap().Gap(6).Children({
			ui::Button(ui::Tr("world.save.world")).Grow().OnClick([&app] {
				if (app.game)
					app.game->Save();
			}),
			ui::Button(ui::Tr("net.teleport.to.spawn")).Grow().OnClick([&app] {
				if (app.game)
					app.game->Teleport({0.5f, float(app.game->World().SurfaceHeight(0, 0)) + 2.5f, 0.5f});
			}),
		}),
		ui::Section(ui::Tr("ui.menu.multiplayer"), Ico(MI::LAN)).Id("world.sec.multiplayer"),
		ui::Label(ui::Tr("ui.tip.mods_server"))
			.Class("muted").FontSize(12).WordWrap(),
		ui::Button(ui::Tr("net.open.servers.window.f9")).Grow().OnClick([&app] { app.OpenServers(); }),
	});
}

void SyncWorldPanel(ui::Ui &ui, Game *game) {
	if (ui::Widget w = ui.Find("world.time"); w && game)
		w.SetValue(game->TimeOfDay());
}

// ══════════════════════════════════════════════════════════════════════════
// Mécanismes : graphe des entités et de leurs joints
// ══════════════════════════════════════════════════════════════════════════

namespace {

sdl3::Color JointColor(voxel::JointType t) {
	switch (t) {
	case voxel::JointType::Attach: return Rgba(160, 168, 186);
	case voxel::JointType::Hinge: return Rgba(236, 160, 60);
	case voxel::JointType::Slider: return Rgba(86, 200, 220);
	case voxel::JointType::Pulley: return Rgba(198, 120, 221);
	case voxel::JointType::Rope: return Rgba(236, 210, 90);
	}
	return Rgba(200, 200, 200);
}

/// Courbe de Bézier (sortie → entrée) dessinée en segments.
void Wire(sdl3::Canvas &c, float x0, float y0, float x1, float y1, sdl3::Color col, float t) {
	const float dx = std::max(40.f, std::fabs(x1 - x0) * 0.5f);
	float pts[2 * 25];
	for (int i = 0; i <= 24; ++i) {
		const float k = float(i) / 24.f, a = 1 - k;
		const float bx = a * a * a * x0 + 3 * a * a * k * (x0 + dx) + 3 * a * k * k * (x1 - dx) + k * k * k * x1;
		const float by = a * a * a * y0 + 3 * a * a * k * y0 + 3 * a * k * k * y1 + k * k * k * y1;
		pts[i * 2] = bx;
		pts[i * 2 + 1] = by;
	}
	c.Polyline(pts, 25, col, t);
}

math::FVector2 *NodePos(MechanismState &st, uint64_t uid) {
	for (auto &[u, p] : st.nodes)
		if (u == uid)
			return &p;
	return nullptr;
}

} // namespace

std::optional<MechanismEvent> DrawMechanisms(ui::Context &u, const Rect &r, MechanismState &st, Game &game, ecs::Entity selected) {
	sdl3::Canvas &c = u.Canvas();
	const ui::Theme &th = u.Style();
	ecs::World &w = game.Ecs();
	std::optional<MechanismEvent> event;
	u.PushId("mechanisms");
	// ── Barre d'outils ──
	const float barH = 34;
	c.FillRect({r.x, r.y, r.w, barH}, style::kSurface);
	float bx = r.x + 6;
	auto button = [&](std::string_view label, bool enabled = true) {
		const float bw = c.MeasureText(label, th.fontSize) + 26;
		const bool clicked = u.ButtonAt({bx, r.y + 4, bw, 26}, label, enabled);
		bx += bw + 6;
		return clicked;
	};
	const bool hasSel = selected && w.IsAlive(selected);
	if (button(ui::Tr("studio.mechanisms.add_selection"), hasSel)) {
		const uint64_t uid = voxel::EnsureUid(w, selected);
		if (!NodePos(st, uid))
			st.nodes.push_back({uid, {40.f + float(st.nodes.size() % 4) * 190.f - st.panX, 30.f + float(st.nodes.size() / 4) * 90.f - st.panY}});
	}
	const auto *pt = w.Get<voxel::Transform>(game.Player());
	const math::FVector3 front = pt ? pt->position + math::FVector3{std::sin(pt->yaw) * 6.f, 0, -std::cos(pt->yaw) * 6.f} : math::FVector3{};
	if (button(ui::Tr("studio.mechanisms.demo_elevator"), pt != nullptr)) {
		const ecs::Entity cabin = BuildDemoElevator(game, front, {});
		event = MechanismEvent{cabin, true};
	}
	if (button(ui::Tr("studio.mechanisms.demo_door"), pt != nullptr)) {
		const ecs::Entity door = BuildDemoDoor(game, front);
		event = MechanismEvent{door, true};
	}
	const std::string stats = i18n::Fmt("studio.mechanisms.stats", game.Mechanics().joints, game.Mechanics().active);
	c.Text(r.Right() - c.MeasureText(stats, 12) - 10, r.y + 10, stats, th.textDim, 12);

	// ── Nœuds : entités à joints (ajoutées automatiquement) + entités épinglées ──
	core::RobinMap<uint64_t, ecs::Entity> byUid;
	w.MakeQuery<const voxel::Uid>().Each([&](ecs::Entity e, const voxel::Uid &id) { byUid.InsertOrAssign(id.value, e); });
	// Disposition automatique : porteurs en colonne, leurs cibles en éventail à droite.
	float nextOwnerY = 20.f;
	for (const auto &[uid, p] : st.nodes)
		nextOwnerY = std::max(nextOwnerY, p.y + 70.f);
	w.MakeQuery<const voxel::Joints, const voxel::Uid>().Each([&](const voxel::Joints &js, const voxel::Uid &id) {
		if (!NodePos(st, id.value)) {
			st.nodes.push_back({id.value, {30.f, nextOwnerY}});
			nextOwnerY += 70.f;
		}
		const math::FVector2 owner = *NodePos(st, id.value);
		int k = 0;
		for (const voxel::Joint &j : js.list)
			if (byUid.Find(j.target) && !NodePos(st, j.target)) {
				st.nodes.push_back({j.target, {owner.x + 300.f, owner.y + float(k++) * 66.f}});
				nextOwnerY = std::max(nextOwnerY, owner.y + float(k) * 66.f);
			}
	});
	std::erase_if(st.nodes, [&](const auto &n) { return !byUid.Find(n.first); }); // entités disparues

	const Rect canvas{r.x, r.y + barH, r.w, r.h - barH};
	c.FillRect(canvas, style::kCanvas);
	c.PushClip(canvas);
	for (float gx = std::fmod(st.panX, 24.f); gx < canvas.w; gx += 24.f) // trame
		c.Line(canvas.x + gx, canvas.y, canvas.x + gx, canvas.Bottom(), Rgba(255, 255, 255, 8));
	for (float gy = std::fmod(st.panY, 24.f); gy < canvas.h; gy += 24.f)
		c.Line(canvas.x, canvas.y + gy, canvas.Right(), canvas.y + gy, Rgba(255, 255, 255, 8));
	constexpr float kW = 170, kH = 54;
	auto nodeRect = [&](const math::FVector2 &p) { return Rect{canvas.x + st.panX + p.x, canvas.y + st.panY + p.y, kW, kH}; };

	// Liens (joints).
	struct LinkHit {
		uint64_t owner;
		int joint;
		float x, y;
	};
	std::vector<LinkHit> linkHits;
	w.MakeQuery<voxel::Joints, const voxel::Uid>().Each([&](voxel::Joints &js, const voxel::Uid &id) {
		const math::FVector2 *pa = NodePos(st, id.value);
		if (!pa)
			return;
		for (size_t i = 0; i < js.list.size(); ++i) {
			const voxel::Joint &j = js.list[i];
			const math::FVector2 *pb = NodePos(st, j.target);
			if (!pb)
				continue;
			const Rect ra = nodeRect(*pa), rb = nodeRect(*pb);
			const float x0 = ra.Right(), y0 = ra.y + kH * 0.5f, x1 = rb.x, y1 = rb.y + kH * 0.5f;
			const bool sel = st.selOwner == id.value && st.selJoint == int(i);
			Wire(c, x0, y0, x1, y1, sel ? Rgba(255, 230, 120) : JointColor(j.type), sel ? 3.f : 2.f);
			const float mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f;
			const std::string label = std::string(JointLabel(j.type)) + (j.motor ? " · " + std::string(ui::Tr("studio.mechanisms.motor")) : "");
			const float lw = c.MeasureText(label, 11) + 12;
			c.FillRoundRect({mx - lw * 0.5f, my - 9, lw, 18}, 9, Rgba(24, 27, 35, 235));
			c.StrokeRoundRect({mx - lw * 0.5f, my - 9, lw, 18}, 9, JointColor(j.type));
			c.Text(mx - lw * 0.5f + 6, my - 8, label, th.text, 11);
			linkHits.push_back({id.value, int(i), mx, my});
		}
	});

	// Nœuds.
	uint64_t hoverNode = 0;
	for (auto &[uid, pos] : st.nodes) {
		const ecs::Entity *ep = byUid.Find(uid);
		if (!ep)
			continue;
		const Rect nr = nodeRect(pos);
		const bool isSel = *ep == selected;
		const bool hover = u.MouseIn(nr);
		if (hover)
			hoverNode = uid;
		c.FillRoundRect(nr, 7, hover ? th.widgetHover : th.widget);
		c.StrokeRoundRect(nr, 7, isSel ? th.accent : th.panelBorder, isSel ? 2.f : 1.f);
		const auto *k = w.Get<voxel::Kind>(*ep);
		c.Text(nr.x + 10, nr.y + 7, c.Ellipsize(k ? k->id : std::string(ui::Tr("studio.entity")), kW - 20, 13), th.text, 13, sdl3::CanvasFont::Bold);
		std::string sub = std::format("#{}", ep->index);
		if (const auto *m = w.Get<voxel::Mass>(*ep))
			sub += std::format(" · {:.0f} kg", m->kg);
		if (w.Has<voxel::LightEmitter>(*ep))
			sub += " · " + std::string(ui::Tr("studio.mechanisms.light"));
		if (w.Has<voxel::SoundEmitter>(*ep))
			sub += " · " + std::string(ui::Tr("studio.mechanisms.sound"));
		c.Text(nr.x + 10, nr.y + 29, c.Ellipsize(sub, kW - 20, 11), th.textDim, 11);
		c.FillCircle(nr.x, nr.y + kH * 0.5f, 5, th.info);			// entrée (cible)
		c.FillCircle(nr.Right(), nr.y + kH * 0.5f, 5, th.success); // sortie (porteur)
		const bool onOut = std::hypot(u.MouseX() - nr.Right(), u.MouseY() - (nr.y + kH * 0.5f)) < 9.f;
		if (u.MousePressed(sdl3::MouseButton::Left) && u.MouseIn(canvas)) {
			if (onOut) {
				st.linkFrom = uid;
			} else if (hover) {
				st.dragNode = uid;
				st.dragOffset = {u.MouseX() - nr.x, u.MouseY() - nr.y};
				event = MechanismEvent{*ep, false};
			}
		}
	}
	// Glisser un nœud.
	if (st.dragNode) {
		if (u.MouseDown(sdl3::MouseButton::Left)) {
			if (math::FVector2 *p = NodePos(st, st.dragNode))
				*p = {u.MouseX() - st.dragOffset.x - canvas.x - st.panX, u.MouseY() - st.dragOffset.y - canvas.y - st.panY};
		} else {
			st.dragNode = 0;
		}
	}
	// Créer un lien : glisser d'une sortie vers un autre nœud (attache par défaut).
	if (st.linkFrom) {
		if (const math::FVector2 *pa = NodePos(st, st.linkFrom)) {
			const Rect ra = nodeRect(*pa);
			Wire(c, ra.Right(), ra.y + kH * 0.5f, u.MouseX(), u.MouseY(), Rgba(255, 230, 120), 2.f);
		}
		if (!u.MouseDown(sdl3::MouseButton::Left)) {
			if (hoverNode && hoverNode != st.linkFrom)
				if (const ecs::Entity *owner = byUid.Find(st.linkFrom)) {
					voxel::Joint j;
					j.target = hoverNode;
					if (auto *js = w.Get<voxel::Joints>(*owner))
						js->list.push_back(j);
					else
						w.Add(*owner, voxel::Joints{{j}});
					st.selOwner = st.linkFrom;
					st.selJoint = int(w.Get<voxel::Joints>(*owner)->list.size()) - 1;
				}
			st.linkFrom = 0;
		}
	}
	// Sélection d'un lien (clic sur son étiquette).
	if (u.MousePressed(sdl3::MouseButton::Left) && !st.dragNode && !st.linkFrom && u.MouseIn(canvas))
		for (const LinkHit &h : linkHits)
			if (std::fabs(u.MouseX() - h.x) < 40 && std::fabs(u.MouseY() - h.y) < 10) {
				st.selOwner = h.owner;
				st.selJoint = h.joint;
			}
	// Déplacer la vue (milieu ou clic droit).
	if ((u.MousePressed(sdl3::MouseButton::Right) || u.MousePressed(sdl3::MouseButton::Middle)) && u.MouseIn(canvas)) {
		st.panning = true;
		st.lastX = u.MouseX();
		st.lastY = u.MouseY();
	}
	if (st.panning) {
		st.panX += u.MouseX() - st.lastX;
		st.panY += u.MouseY() - st.lastY;
		st.lastX = u.MouseX();
		st.lastY = u.MouseY();
		if (!u.MouseDown(sdl3::MouseButton::Right) && !u.MouseDown(sdl3::MouseButton::Middle))
			st.panning = false;
	}
	if (st.nodes.empty())
		c.TextCentered(canvas, i18n::Fmt("studio.mechanisms.empty", ui::Tr("studio.mechanisms.add_selection")),
					   th.textDim, 13);
	c.PopClip();

	// ── Réglages du lien sélectionné ──
	if (const ecs::Entity *owner = byUid.Find(st.selOwner))
		if (auto *js = w.Get<voxel::Joints>(*owner); js && st.selJoint >= 0 && size_t(st.selJoint) < js->list.size()) {
			const Rect panel{canvas.Right() - 300, canvas.y + 8, 290, std::min(canvas.h - 16, 330.f)};
			c.FillRoundRect(panel, 8, sdl3::WithAlpha(style::kSurface, 245));
			c.StrokeRoundRect(panel, 8, th.panelBorder);
			voxel::Joint &j = js->list[size_t(st.selJoint)];
			const ecs::Entity *target = byUid.Find(j.target);
			u.BeginScroll("joint", panel.Inset(10, 8));
			u.Label(std::format("{} : {} → {}", JointLabel(j.type), EntityLabel(w, *owner), target ? EntityLabel(w, *target) : "?"),
					th.text, 13);
			const bool keep = JointEditor(u, j, target ? EntityLabel(w, *target) : "?");
			u.EndScroll();
			if (!keep) {
				js->list.erase(js->list.begin() + st.selJoint);
				st.selJoint = -1;
			}
		}
	u.PopId();
	return event;
}

// ══════════════════════════════════════════════════════════════════════════
// Démonstrations
// ══════════════════════════════════════════════════════════════════════════

namespace {

ecs::Entity SpawnPart(Game &game, std::string kind, const math::FVector3 &pos, const math::FVector3 &half, float kg) {
	voxel::EntityRecord rec;
	rec.kind = std::move(kind);
	rec.position = pos;
	rec.halfExtents = half;
	rec.health = rec.maxHealth = 100.f;
	const ecs::Entity e = game.World().SpawnEntity(rec);
	ecs::World &w = game.Ecs();
	w.Add(e, voxel::Mass{kg});
	if (auto *b = w.Get<voxel::Body>(e)) {
		b->gravity = 0.f; // posées par leurs joints
		b->collide = false;
	}
	voxel::EnsureUid(w, e);
	return e;
}

} // namespace

ecs::Entity BuildDemoElevator(Game &game, const math::FVector3 &origin, const std::vector<std::string> &) {
	ecs::World &w = game.Ecs();
	const float ground = float(game.World().SurfaceHeight(int(std::floor(origin.x)), int(std::floor(origin.z))));
	const math::FVector3 base{std::floor(origin.x) + 0.5f, ground + 1.1f, std::floor(origin.z) + 0.5f};
	// Cabine (A) sur poulie avec contrepoids (B) à côté ; porte coulissante sur la cabine.
	const ecs::Entity cabin = SpawnPart(game, "studio:elevator_cabin", base, {0.8f, 1.1f, 0.8f}, 650.f);
	const ecs::Entity weight = SpawnPart(game, "studio:elevator_counterweight", base + math::FVector3{2.2f, 6.f, 0}, {0.3f, 0.7f, 0.3f}, 600.f);
	const ecs::Entity door = SpawnPart(game, "studio:elevator_door", base + math::FVector3{0, 0, 0.85f}, {0.75f, 1.0f, 0.06f}, 40.f);
	voxel::Joint pulley;
	pulley.type = voxel::JointType::Pulley;
	pulley.name = "câble";  // i18n: nom enregistré dans le monde
	pulley.target = voxel::EnsureUid(w, weight);
	pulley.motor = true;
	pulley.motorSpeed = 1.2f;
	pulley.motorForce = 30000.f;
	pulley.minLimit = base.y;
	pulley.maxLimit = base.y + 8.f;
	voxel::Joint slide;
	slide.type = voxel::JointType::Slider;
	slide.name = "porte";
	slide.target = voxel::EnsureUid(w, door);
	slide.axis = {1, 0, 0};
	slide.motor = true;
	slide.motorSpeed = 0.6f;
	slide.maxLimit = 1.4f;
	w.Add(cabin, voxel::Joints{{pulley, slide}});
	w.Add(cabin, voxel::LightEmitter{{1.f, 0.85f, 0.6f}, 1.6f, 9.f, {0, 1.2f, 0}, true});
	w.Add(weight, voxel::SoundEmitter{"elevators:elevator_motor_loop", 0.6f, 18.f, true, true});
	return cabin;
}

ecs::Entity BuildDemoDoor(Game &game, const math::FVector3 &origin) {
	ecs::World &w = game.Ecs();
	const float ground = float(game.World().SurfaceHeight(int(std::floor(origin.x)), int(std::floor(origin.z))));
	const math::FVector3 base{std::floor(origin.x) + 0.5f, ground + 1.1f, std::floor(origin.z) + 0.5f};
	const ecs::Entity frame = SpawnPart(game, "studio:door_frame", base, {0.1f, 1.1f, 0.1f}, 200.f);
	const ecs::Entity door = SpawnPart(game, "studio:door_panel", base + math::FVector3{0.55f, 0, 0}, {0.45f, 1.0f, 0.05f}, 30.f);
	voxel::Joint hinge;
	hinge.type = voxel::JointType::Hinge;
	hinge.name = "gonds";
	hinge.target = voxel::EnsureUid(w, door);
	hinge.motor = true;
	hinge.motorSpeed = 45.f;
	hinge.minLimit = 0.f;
	hinge.maxLimit = 100.f;
	w.Add(frame, voxel::Joints{{hinge}});
	w.Add(frame, voxel::SoundEmitter{"core:door", 0.8f, 12.f, false, true});
	return frame;
}

// ══════════════════════════════════════════════════════════════════════════
// Performances
// ══════════════════════════════════════════════════════════════════════════

void PresentPerformance(ui::Ui &ui, const Rect &r, PerfState &st, App &app, Game *game, float dt) {
	st.frameMs += (dt * 1000.f - st.frameMs) * 0.1f;
	// Le nom d'une série est un message (`i18n::Msg`), traduit à l'affichage.
	auto push = [&](const std::string &name, float v) {
		for (auto &[n, q] : st.series)
			if (n == name) {
				q.push_back(v);
				if (q.size() > 150)
					q.pop_front();
				return;
			}
		st.series.push_back({name, std::deque<float>{v}});
	};
	const uint64_t now = sdl3::GetTicksMS();
	if (!st.paused && now >= st.next) { // 10 échantillons par seconde
		st.next = now + 100;
		++st.samples;
		push(i18n::Msg("studio.perf.frame"), dt * 1000.f);
		if (game) {
			push(i18n::Msg("studio.perf.update"), float(game->LastUpdateMs()));
			for (const auto &sys : game->Schedule().Stats())
				push(i18n::Msg("studio.perf.system", sys.name), float(sys.lastMs));
			push(i18n::Msg("studio.perf.entities"), float(game->Ecs().EntityCount()));
			push(i18n::Msg("studio.perf.chunks"), float(game->World().LoadedChunkCount()));
		}
		if (app.renderer) {
			push(i18n::Msg("studio.perf.draw_calls"), float(app.renderer->Stats().drawCalls));
			push(i18n::Msg("studio.perf.vertices"), float(app.renderer->Stats().verticesDrawn) / 1000.f);
		}
	}
	// Reconstruit à chaque échantillon (10 Hz) ; figé, l'arbre ne change plus.
	ui.Rebuild(ui::Signature{}.Add(st.samples).Add(st.paused).Add(game != nullptr).value, [&] {
		const ui::Theme &th = ui.GetTheme();
		ui::WidgetBuilder page = ui::Column().Class("page").Gap(12).Padding(8);
		ui::WidgetBuilder tiles = ui::Row().Wrap().Gap(8);
		tiles.Child(ui::StatTile(ui::Tr("ui.frames.s"), std::format("{:.0f}", st.frameMs > 0 ? 1000.f / st.frameMs : 0.f), Ico(MI::SPEED), th.success).Grow());
		tiles.Child(ui::StatTile(ui::Tr("ui.frame"), std::format("{:.2f} ms", st.frameMs), Ico(MI::TIMER)).Grow());
		if (game) {
			const voxel::WorldStats ws = game->World().Stats();
			tiles.Child(ui::StatTile(ui::Tr("ui.tick"), std::to_string(game->Tick()), Ico(MI::SCHEDULE)).Grow());
			tiles.Child(ui::StatTile(ui::Tr("world.entities"), std::to_string(game->Ecs().EntityCount()), Ico(MI::PETS)).Grow());
			tiles.Child(ui::StatTile(ui::Tr("world.chunks"), i18n::Fmt("studio.perf.chunk_memory", ws.loadedChunks, double(ws.memoryBytes) / 1048576.0), Ico(MI::VIEW_IN_AR)).Grow());
		}
		if (app.renderer)
			tiles.Child(ui::StatTile(ui::Tr("ui.draw.calls"), std::to_string(app.renderer->Stats().drawCalls), Ico(MI::LAYERS)).Grow());
		page.Child(std::move(tiles));
		// Détails textuels + figer / reprendre.
		ui::WidgetBuilder details = ui::Column().Gap(3).Grow();
		if (game) {
			const voxel::WorldStats ws = game->World().Stats();
			details.Child(ui::Label(ui::TrF("ui.loads.pending.meshes", ws.pendingLoads, ws.pendingMeshes)).FontSize(12.f).Opacity(0.75f).Ellipsis());
			details.Child(ui::Label(ui::TrF("net.mechanics.joint.s.active", game->Mechanics().joints, game->Mechanics().active) +
									(game->Paused() ? std::string(" · ") + std::string(ui::Tr("ui.simulation.paused")) : std::string()))
							  .FontSize(12.f).Opacity(0.75f).Ellipsis());
		}
		if (app.renderer) {
			const auto &rs = app.renderer->Stats();
			details.Child(ui::Label(ui::TrF("world.render.chunks.k.vertices.mb.gpu", rs.chunksDrawn, rs.chunksResident, double(rs.verticesDrawn) / 1000.0,
											double(rs.gpuBytes) / 1048576.0))
							  .FontSize(12.f).Opacity(0.75f).Ellipsis());
		}
		page.Child(ui::Row().Class("card").Gap(10).AlignItems(ui::Align::Center).Padding(10).Children({
			std::move(details),
			ui::Button(ui::Tr(st.paused ? "ui.resume" : "studio.perf.freeze")).OnClick([&st] { st.paused = !st.paused; }),
		}));
		// Une courbe par mesure.
		static constexpr sdl3::Color kColors[] = {sdl3::Color{76, 196, 84, 255}, sdl3::Color{86, 156, 255, 255}, sdl3::Color{236, 180, 72, 255},
												 sdl3::Color{198, 120, 221, 255}, sdl3::Color{86, 200, 220, 255}, sdl3::Color{226, 72, 72, 255}};
		ui::WidgetBuilder curves = ui::Column().Gap(10);
		size_t k = 0;
		for (const auto &[name, q] : st.series) {
			const sdl3::Color color = kColors[k++ % std::size(kColors)];
			float mx = 0.f;
			for (float v : q)
				mx = std::max(mx, v);
			curves.Child(ui::Column().Gap(3).Children({
				ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
					ui::Label(i18n::Localize(name)).FontSize(12.f).Ellipsis().Grow(),
					ui::Label(std::format("{:.3g}", q.empty() ? 0.f : q.back())).FontSize(12.f).Bold().Color(color),
					ui::Label(i18n::Fmt("studio.perf.max", mx)).FontSize(11.f).Opacity(0.6f),
				}),
				ui::Sparkline(std::vector<float>(q.begin(), q.end()), color, 0.f, mx > 0.f ? mx * 1.15f : 1.f).Height(34.f),
			}));
		}
		page.Child(Card(ui::Tr("ui.measurements.15.s"), MI::SHOW_CHART, std::move(curves)));
		if (!app.reloadLog.empty()) {
			ui::WidgetBuilder log = ui::Column().Gap(3);
			for (size_t i = app.reloadLog.size(); i-- > 0 && i + 6 >= app.reloadLog.size();)
				log.Child(ui::Label(i18n::Localize(app.reloadLog[i])).WordWrap().FontSize(12.f).Opacity(0.75f));
			page.Child(Card(ui::Tr("studio.hot.reloads"), MI::REPLAY, std::move(log)));
		}
		return ui::Scroll().Child(std::move(page));
	});
	ui.Present(dt, r);
}

} // namespace voxelia::studio
