// Panneaux du document : structure (arbre des groupes), scènes, balises, historique.
#include <algorithm>
#include <charconv>
#include <format>
#include <ranges>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

constexpr std::string_view kEntityPayload = "entity:";

/// Groupe transporté par un glisser-déposer, ou 0.
EntityId DraggedEntity(std::string_view payload) {
	EntityId id = 0;
	if (payload.starts_with(kEntityPayload))
		std::from_chars(payload.data() + kEntityPayload.size(), payload.data() + payload.size(), id);
	return id;
}

} // namespace

// ── Structure ───────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildOutlinerPanel() {
	Editor &ed = m_editor;
	const Document &doc = ed.Doc();
	const ui::Theme &th = m_ui->GetTheme();
	const std::string needle = Lower(m_outlinerFilter);
	const std::function<bool(EntityId)> matches = [&](EntityId id) {
		const Entity *e = doc.Find(id);
		return e && (Lower(e->name).contains(needle) || std::ranges::any_of(doc.Children(id), matches));
	};
	ui::WidgetBuilder list = ui::Column().Gap(1.f).Padding(6.f);
	const auto drop = [this](EntityId parent) {
		return [this, parent](std::string payload) {
			if (const EntityId moved = DraggedEntity(payload); moved && moved != parent && m_editor.Reparent(moved, parent))
				m_collapsed.erase(parent);
		};
	};
	ui::WidgetBuilder root = ListRow(Ico(MI::CATEGORY), ui::Tr("sandbox.model.root"));
	root.Id("outliner.root").DropTarget(drop(kRootId)).Tooltip(ui::Tr("sandbox.edit.root")).OnClick([this] {
		m_editor.CloseAllGroups();
		m_editor.ClearSelection();
	});
	if (ed.Context() == kRootId)
		root.Class("active");
	list.Child(std::move(root.Child(ui::Text(ui::TrF("sandbox.face.count", doc.Root().FaceCount())).Class("muted").FontSize(11.f).Shrink(0.f).PassThrough())));

	const std::function<void(EntityId, int)> add = [&](EntityId id, int depth) {
		const Entity *e = doc.Find(id);
		if (!e || (!needle.empty() && !matches(id)))
			return;
		const std::vector<EntityId> children = doc.Children(id);
		const bool folded = needle.empty() && m_collapsed.contains(id);
		const bool visible = doc.IsVisible(*e);
		std::string detail = ui::TrF("sandbox.face.count", e->model.FaceCount());
		if (!children.empty())
			detail += " · " + ui::TrF("sandbox.child.count", children.size());
		if (e->component)
			detail += " · " + ui::TrF("sandbox.instance.count", doc.InstanceCount(e->component));
		if (e->tag && e->tag < doc.Tags().size())
			detail += " · " + Shown(doc.Tags()[e->tag].name);
		ui::WidgetBuilder row = ui::Row().Id(std::format("outliner.{}", id)).Class("list-row").Height(27.f).Shrink(0.f).Gap(4.f).Padding(math::Sides{4.f + float(depth) * 14.f, 0.f, 2.f, 0.f}).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER);
		if (std::ranges::contains(ed.SelectedEntities(), id))
			row.Class("selected");
		else if (ed.Context() == id)
			row.Class("active");
		row.Child(children.empty() ? ui::Box().Width(18.f).Shrink(0.f).PassThrough() : ui::ToolButton(Ico(folded ? MI::CHEVRON_RIGHT : MI::EXPAND_MORE)).Width(18.f).Height(22.f).Shrink(0.f).OnClick([this, id] {
			if (!m_collapsed.erase(id))
				m_collapsed.insert(id);
		}));
		row.Child(ui::ImageView(Ico(e->bodyId ? MI::TIMELINE : e->component ? MI::WIDGETS : MI::VIEW_IN_AR)).Width(16.f).Height(16.f).Shrink(0.f).Color(visible ? th.accent : th.textDim).PassThrough());
		row.Child(ui::Text(std::string(e->name)).FontSize(12.5f).Ellipsis().Grow().MinWidth(0.f).Color(visible ? th.text : th.textDim).PassThrough());
		if (!e->modifiers.empty())
			row.Child(ui::ImageView(Ico(MI::LAYERS)).Class("muted").Width(14.f).Height(14.f).Shrink(0.f).PassThrough());
		if (!e->behavior.script.IsEmpty() || !e->behavior.scriptFile.IsEmpty())
			row.Child(ui::ImageView(Ico(MI::CODE)).Class("muted").Width(14.f).Height(14.f).Shrink(0.f).PassThrough());
		const auto flip = [this, id](bool Entity::*field, std::string_view undo) { EditEntity(id, undo, false, [field](Entity &t) { t.*field = !(t.*field); }); };
		row.Child(MiniButton(e->locked ? MI::LOCK : MI::LOCK_OPEN, ui::Tr(e->locked ? "sandbox.unlock" : "sandbox.lock"), [flip] { flip(&Entity::locked, "sandbox.locked"); }).Opacity(e->locked ? 1.f : 0.35f));
		row.Child(MiniButton(e->visible ? MI::VISIBILITY : MI::VISIBILITY_OFF, ui::Tr(e->visible ? "sandbox.hide" : "sandbox.show"), [flip] { flip(&Entity::visible, "sandbox.visible"); }));
		row.Tooltip(detail).Draggable(std::string(kEntityPayload) + std::to_string(id)).DragLabel(std::string(e->name)).DropTarget(drop(id)).OnMouseEvent([this, id](const ui::PointerEvent &p) {
			if (p.button != sdl3::MouseButton::Left)
				return;
			if (p.kind == ui::PointerEvent::Kind::Press && p.clicks == 2) {
				m_later.push_back([this, id] { (void)m_editor.OpenGroup(id); });
			} else if (p.kind == ui::PointerEvent::Kind::Click && p.clicks < 2) {
				if (p.Shift() || p.Ctrl())
					m_editor.SelectEntity(id, true);
				else
					m_editor.Reveal(id);
			}
		});
		// Une action du menu porte sur le groupe sous la souris, sélectionné au passage.
		const auto on = [this, id](std::string_view command) {
			return [this, id, name = std::string(command)] {
				m_later.push_back([this, id, name] {
					m_editor.Reveal(id);
					(void)RunCommand(name);
				});
			};
		};
		row.ContextMenu({
			Action("sandbox.open.2", [this, id] { m_later.push_back([this, id] { (void)m_editor.OpenGroup(id); }); }, !e->locked),
			Action("sandbox.rename", [this, id] { m_later.push_back([this, id] { AskName(id); }); }),
			Action("sandbox.duplicate", on("edit.duplicate")),
			Separation(),
			Action(e->visible ? "sandbox.hide" : "sandbox.show", [flip] { flip(&Entity::visible, "sandbox.visible"); }),
			Action(e->locked ? "sandbox.unlock" : "sandbox.lock", [flip] { flip(&Entity::locked, "sandbox.locked"); }),
			Action(e->component ? "sandbox.make.unique" : "sandbox.make.component", on(e->component ? "edit.make_unique" : "edit.make_component")),
			Action("sandbox.move.to.root", [this, id] { (void)m_editor.Reparent(id, kRootId); }, e->parent != kRootId),
			Separation(),
			Action("sandbox.delete", on("edit.delete"), !e->locked),
		});
		list.Child(std::move(row));
		if (!folded)
			for (const EntityId child : children)
				add(child, depth + 1);
	};
	for (const EntityId id : doc.Children(kRootId))
		add(id, 0);
	if (doc.Entities().empty())
		list.Child(ui::EmptyState(Ico(MI::ACCOUNT_TREE), ui::Tr("sandbox.structure"), ui::Tr("sandbox.no.group.yet")));
	else if (!needle.empty() && !std::ranges::any_of(doc.Children(kRootId), matches))
		list.Child(ui::Box().Padding(8.f).Child(Hint(ui::TrF("sandbox.no.group.matches", m_outlinerFilter))));
	ui::WidgetBuilder bar = PanelBar().Children({
		ui::LineEdit().Id("outliner.filter").Bind(m_outlinerFilter).Placeholder(ui::Tr("sandbox.filter.by.name")).Icon(Ico(MI::SEARCH)).Height(27.f).Grow().MinWidth(0.f),
		CommandButton("edit.group", 27.f),
		ui::ToolButton(Ico(MI::UNFOLD_LESS)).Id("outliner.fold").Width(27.f).Height(27.f).Shrink(0.f).Tooltip(ui::Tr("sandbox.fold.all")).OnClick([this] {
			if (!m_collapsed.empty())
				return m_collapsed.clear();
			for (const Entity &e : m_editor.Doc().Entities())
				if (!m_editor.Doc().Children(e.id).empty())
					m_collapsed.insert(e.id);
		}),
	});
	return Sheet(std::move(bar), std::move(list), "outliner.scroll");
}

// ── Scènes : points de vue ──────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildScenesPanel() {
	const std::vector<SceneView> &views = m_editor.Doc().Views();
	const auto edit = [this](std::string_view undo, size_t i, const std::function<void(std::vector<SceneView> &)> &apply) {
		if (i >= m_editor.Doc().Views().size())
			return;
		m_editor.Checkpoint(String(undo));
		apply(m_editor.Doc().Views());
		m_editor.Doc().Touch();
	};
	return Card("card.scenes", "sandbox.scenes", MI::PHOTO_CAMERA, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(3.f);
		for (size_t i = 0; i < views.size(); ++i) {
			const auto rename = [this, i, edit] {
				if (i < m_editor.Doc().Views().size())
					AskText("sandbox.rename", Shown(m_editor.Doc().Views()[i].name), [i, edit](const std::string &name) { edit("sandbox.rename", i, [&](auto &all) { all[i].name = String(name); }); });
			};
			const auto update = [this, i, edit] { edit("sandbox.update.scene", i, [&](auto &all) { all[i] = m_editor.camera.Save(all[i].name); }); };
			const auto erase = [i, edit] { edit("sandbox.delete.scene", i, [&](auto &all) { all.erase(all.begin() + std::ptrdiff_t(i)); }); };
			ui::WidgetBuilder row = ListRow(Ico(views[i].orthographic ? MI::CROP_SQUARE : MI::VIDEOCAM), Shown(views[i].name));
			row.Id(std::format("scene.{}", i)).Tooltip(ui::Tr("sandbox.show.scene")).OnClick([this, i] {
				if (i < m_editor.Doc().Views().size())
					m_editor.camera.Restore(m_editor.Doc().Views()[i]);
			});
			row.Child(MiniButton(MI::SYNC, ui::Tr("sandbox.update.scene"), update)).Child(MiniButton(MI::DELETE, ui::Tr("sandbox.delete.scene"), erase));
			row.ContextMenu({Action("sandbox.rename", [this, rename] { m_later.push_back(rename); }), Action("sandbox.update.scene", update), Separation(), Action("sandbox.delete.scene", erase)});
			col.Child(std::move(row));
		}
		if (views.empty())
			col.Child(Hint(ui::Tr("sandbox.scenes.help")));
		const auto save = [this] {
			m_editor.Checkpoint("sandbox.add.current.view");
			Document &doc = m_editor.Doc();
			doc.Views().push_back(m_editor.camera.Save(m_newView.empty() ? String(ui::TrF("sandbox.scene.numbered", doc.Views().size() + 1)) : String(std::exchange(m_newView, {}))));
			doc.Touch();
		};
		return col.Child(ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({
			ui::LineEdit().Id("scene.name").Bind(m_newView).Placeholder(ui::Tr("sandbox.scene.name")).Height(28.f).Grow().MinWidth(0.f).OnSubmit(save),
			SmallButton(ui::Tr("sandbox.add"), save).Id("scene.add").Class("primary").Icon(Ico(MI::ADD)),
		}));
	});
}

// ── Balises ─────────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildTagsPanel() {
	const Document &doc = m_editor.Doc();
	return Card("card.tags", "sandbox.tags", MI::LABEL, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(3.f);
		for (size_t i = 0; i < doc.Tags().size(); ++i) {
			const Tag &tag = doc.Tags()[i];
			const auto count = std::ranges::count(doc.Entities(), uint32_t(i), &Entity::tag);
			const auto select = [this, i] {
				m_editor.CloseAllGroups();
				m_editor.ClearSelection();
				for (const Entity &e : m_editor.Doc().Entities())
					if (e.tag == i && e.parent == kRootId)
						m_editor.SelectEntity(e.id, true);
			};
			const auto rename = [this, i] {
				if (i < m_editor.Doc().Tags().size())
					AskText("sandbox.rename", Shown(m_editor.Doc().Tags()[i].name), [this, i](const std::string &name) {
						m_editor.Checkpoint("sandbox.tag");
						m_editor.Doc().Tags()[i].name = String(name);
						m_editor.Doc().Touch();
					});
			};
			const auto erase = [this, i] {
				if (i == 0 || i >= m_editor.Doc().Tags().size())
					return;
				m_editor.Checkpoint("sandbox.delete.tag");
				Document &d = m_editor.Doc();
				d.Tags().erase(d.Tags().begin() + std::ptrdiff_t(i));
				for (Entity &e : d.Entities()) // ses groupes reviennent à la première balise
					e.tag = e.tag == i ? 0 : e.tag > i ? e.tag - 1 : e.tag;
				d.Touch();
			};
			ui::WidgetBuilder row = ListRow(Ico(MI::LABEL), Shown(tag.name), tag.visible ? m_ui->GetTheme().accent : m_ui->GetTheme().textDim);
			row.Id(std::format("tag.{}", i)).Tooltip(ui::Tr("sandbox.select.tag.groups")).OnClick(select);
			row.Child(ui::Text(std::to_string(count)).Class("muted").FontSize(11.5f).Shrink(0.f).PassThrough());
			row.Child(MiniButton(tag.visible ? MI::VISIBILITY : MI::VISIBILITY_OFF, ui::Tr(tag.visible ? "sandbox.hide" : "sandbox.show"), [this, i] {
				if (i >= m_editor.Doc().Tags().size())
					return;
				m_editor.Change("sandbox.tag", false);
				m_editor.Doc().Tags()[i].visible = !m_editor.Doc().Tags()[i].visible;
				m_editor.Doc().Touch();
			}));
			row.ContextMenu({Action("sandbox.select.tag.groups", select, count > 0), Action("sandbox.rename", [this, rename] { m_later.push_back(rename); }), Separation(), Action("sandbox.delete.tag", erase, i > 0)});
			col.Child(std::move(row));
		}
		const auto create = [this] {
			if (m_newTag.empty())
				return;
			m_editor.Checkpoint("sandbox.new.tag");
			m_editor.Doc().Tags().push_back({String(std::exchange(m_newTag, {})), true});
			m_editor.Doc().Touch();
		};
		col.Child(ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({
			ui::LineEdit().Id("tag.name").Bind(m_newTag).Placeholder(ui::Tr("sandbox.new.tag")).Height(28.f).Grow().MinWidth(0.f).OnSubmit(create),
			SmallButton(ui::Tr("sandbox.add"), create).Id("tag.add").Class("primary").Icon(Ico(MI::ADD)),
		}));
		return col.Child(Hint(ui::Tr("sandbox.tags.help")));
	});
}

// ── Historique : une ligne par état, du plus ancien au plus récent ──────────

ui::WidgetBuilder SandboxApp::BuildHistoryPanel() {
	const History &h = m_editor.Undos();
	const std::vector<String> undo = h.UndoLabels(), redo = h.RedoLabels(); // le premier est le plus proche de l'état courant
	const ui::Theme &th = m_ui->GetTheme();
	ui::WidgetBuilder list = ui::Column().Gap(1.f).Padding(6.f);
	const auto state = [&](MI icon, std::string text, size_t steps, bool redoing) {
		const bool current = steps == 0;
		ui::WidgetBuilder row = ListRow(Ico(icon), text, current ? th.accent : sdl3::Color{0, 0, 0, 0});
		if (current)
			row.Class("selected");
		row.Opacity(redoing ? 0.55f : 1.f).OnClick([this, steps, redoing] {
			for (size_t i = 0; i < steps; ++i)
				(void)(redoing ? m_editor.Redo() : m_editor.Undo());
		});
		list.Child(std::move(row));
	};
	state(MI::FLAG, std::string(ui::Tr("sandbox.initial.state")), undo.size(), false);
	for (size_t i = undo.size(); i-- > 0;)
		state(MI::CHECK, Shown(undo[i]), i, false);
	for (size_t i = 0; i < redo.size(); ++i)
		state(MI::REDO, Shown(redo[i]), i + 1, true);
	ui::WidgetBuilder bar = PanelBar().Children({
		CommandButton("edit.undo", 27.f),
		CommandButton("edit.redo", 27.f),
		ui::Text(ui::TrF("sandbox.history.count", undo.size(), redo.size())).Class("muted").FontSize(12.f).Ellipsis().Grow().MinWidth(0.f),
		SmallButton(ui::Tr("sandbox.clear"), [this] { m_editor.ClearHistory(); }).Id("history.clear").Disabled(undo.empty() && redo.empty()),
	});
	return Sheet(std::move(bar), std::move(list), "history.scroll");
}

} // namespace sandbox
