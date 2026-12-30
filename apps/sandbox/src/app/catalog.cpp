// Catalogue des outils et fonctionnalités (Aide → Catalogue) : recherche plein texte, description,
// raccourci courant. Textes : `sandbox.catalog.<id>`, `.summary`, `.text` ; une entrée qui porte
// l'identifiant d'une commande en prend le titre et l'icône.
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

struct Entry {
	std::string_view id, category;
};
constexpr Entry kEntries[] = {
	{"tool.select", "tools"},
	{"tool.line", "tools"},
	{"tool.rectangle", "tools"},
	{"tool.circle", "tools"},
	{"tool.polygon", "tools"},
	{"tool.push_pull", "tools"},
	{"tool.offset", "tools"},
	{"tool.follow_me", "tools"},
	{"tool.move", "tools"},
	{"tool.rotate", "tools"},
	{"tool.scale", "tools"},
	{"tool.eraser", "tools"},
	{"tool.paint", "tools"},
	{"tool.tape", "tools"},
	{"sketch.toggle", "sketch"},
	{"model.fillet", "sketch"},
	{"model.chamfer", "sketch"},
	{"modifiers", "sketch"},
	{"mirror", "sketch"},
	{"array.radial", "sketch"},
	{"boolean", "sketch"},
	{"model.loft", "sketch"},
	{"nav.orbit", "navigation"},
	{"nav.pan", "navigation"},
	{"view.extents", "navigation"},
	{"window.palette", "navigation"},
	{"workspaces", "navigation"},
	{"inspector", "panels"},
	{"outliner", "panels"},
	{"materials", "panels"},
	{"render.start", "rendering"},
	{"lod", "rendering"},
	{"bake.occlusion", "rendering"},
	{"uv", "rendering"},
	{"groups", "notions"},
	{"components", "notions"},
	{"overlay", "notions"},
	{"projects", "notions"},
	{"edit.undo", "notions"},
	{"remote", "notions"},
	{"game.play", "game"},
	{"particles", "game"},
	{"ambience", "game"},
	{"script.behaviour", "scripts"},
	{"script.scene", "scripts"},
	{"script.physicsbody", "scripts"},
	{"script.light3d", "scripts"},
	{"script.audiosource", "scripts"},
	{"script.callbacks", "scripts"},
	{"script.export", "scripts"},
	{"script.import", "scripts"},
};

} // namespace

void SandboxApp::PopulateCatalog() {
	m_catalog.entries.clear(); // refait à chaque changement de langue
	m_catalogSelected = -1;
	for (const Entry &e : kEntries) {
		const std::string base = "sandbox.catalog." + std::string(e.id);
		const Command *command = FindCommand(e.id);
		m_catalog.Add({std::string(e.id), std::string(ui::Tr("sandbox.catalog.category." + std::string(e.category))), std::string(ui::Tr(command ? command->title : base)), command ? command->icon : Ico(MI::HELP_OUTLINE),
					   std::string(ui::Tr(base + ".summary")), std::string(ui::Tr(base + ".text"))});
	}
}

ui::WidgetBuilder SandboxApp::BuildCatalogModal() {
	const ui::Theme &th = m_ui->GetTheme();
	const std::vector<size_t> matches = m_catalog.Search(m_catalogFilter);
	if (std::ranges::find(matches, size_t(m_catalogSelected)) == matches.end())
		m_catalogSelected = matches.empty() ? -1 : int(matches.front());
	ui::WidgetBuilder list = ui::Column().Gap(1.f);
	std::string_view category;
	for (const size_t index : matches) {
		const ui::CatalogEntry &e = m_catalog.entries[index];
		if (e.category != category) {
			category = e.category;
			list.Child(ui::Text(category).Class("muted").Bold().FontSize(11.f).Margin(math::Sides{8.f, 8.f, 0.f, 3.f}));
		}
		ui::WidgetBuilder row = ListRow(e.icon, e.name);
		if (int(index) == m_catalogSelected)
			row.Class("selected");
		list.Child(std::move(row.Id("catalog." + e.id).OnClick([this, index] { m_catalogSelected = int(index); })));
	}
	if (matches.empty())
		list.Child(ui::Box().Padding(8.f).Child(Hint(ui::Tr("sandbox.catalog.no.result"))));
	ui::WidgetBuilder detail = ui::Column().Gap(10.f).Grow().MinWidth(0.f).Padding(math::Sides{18.f, 6.f, 6.f, 6.f});
	if (m_catalogSelected >= 0) {
		const ui::CatalogEntry &e = m_catalog.entries[size_t(m_catalogSelected)];
		ui::WidgetBuilder head = ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Children({
			ui::ImageView(e.icon).Width(24.f).Height(24.f).Shrink(0.f).Color(th.accent),
			ui::Text(e.name).Bold().FontSize(18.f).Grow().MinWidth(0.f).Ellipsis(),
		});
		if (const std::string keys = ShortcutLabel(e.id); !keys.empty())
			head.Child(ui::Text(keys).Class("chip").FontSize(12.f).Padding(math::Sides{8.f, 3.f, 8.f, 3.f}).Shrink(0.f));
		detail.Children({std::move(head), ui::Label(e.summary).FontSize(14.f).WordWrap(), ui::Label(e.description).Class("muted").FontSize(13.f).WordWrap()});
		if (CommandEnabled(e.id))
			detail.Child(ui::Row().Child(ui::Button(ui::Tr("sandbox.run.command")).Id("catalog.run").Icon(Ico(MI::PLAY_ARROW)).Class("small").Class("primary").OnClick([this, id = e.id] {
				m_later.push_back([this, id] {
					m_showCatalog = false;
					(void)RunCommand(id);
				});
			})));
	}
	return ui::Modal().Id("modal.catalog").Title(ui::Tr("sandbox.catalog")).Width(880.f).Height(600.f).OnClose([this] { m_showCatalog = false; }).Children({
		ui::LineEdit().Id("catalog.search").Bind(m_catalogFilter).AutoFocus(true).Height(32.f).Shrink(0.f).Icon(Ico(MI::SEARCH)).Placeholder(ui::Tr("sandbox.catalog.search.placeholder")),
		ui::Row().Grow().MinHeight(0.f).AlignItems(ui::Align::Stretch).Children({ui::Scroll().Id("catalog.list").Width(290.f).Shrink(0.f).Child(std::move(list)), std::move(detail)}),
	});
}

} // namespace sandbox
