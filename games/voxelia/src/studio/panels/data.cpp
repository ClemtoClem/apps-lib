// Voxelia Studio — données des plugins : navigateur des définitions, éditeur (formulaire, grille de structure, JSON).
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

#include <core/string.hpp>
#include <ui/i18n.hpp>

#include "voxelia/studio/content_model.hpp"
#include "voxelia/studio/data_form.hpp"
#include "voxelia/studio/model_workshop.hpp"
#include "voxelia/studio/parameters.hpp"
#include "voxelia/studio/workbench.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

using dataio::Node;
using dataio::NodePtr;

namespace {

using Rect = sdl3::FRect;

std::string Lower(std::string_view text) { return std::string(String(std::string(text)).ToLower()); }

/// Les schémas nomment leur icône ; celles qui servent.
char32_t IconNamed(std::string_view name) {
	static constexpr std::pair<std::string_view, MI> kIcons[] = {
		{"ACCESSIBILITY", MI::ACCESSIBILITY}, {"ANIMATION", MI::ANIMATION}, {"BOLT", MI::BOLT}, {"CATEGORY", MI::CATEGORY}, {"EXTENSION", MI::EXTENSION},
		{"HOUSE", MI::HOUSE}, {"LAYERS", MI::LAYERS}, {"LOCAL_FIRE_DEPARTMENT", MI::LOCAL_FIRE_DEPARTMENT}, {"PALETTE", MI::PALETTE}, {"PARK", MI::PARK},
		{"PETS", MI::PETS}, {"PUBLIC", MI::PUBLIC}, {"RULE", MI::RULE}, {"SETTINGS", MI::SETTINGS}, {"TABLE_CHART", MI::TABLE_CHART}, {"TERRAIN", MI::TERRAIN},
		{"TRANSFORM", MI::TRANSFORM}, {"TUNE", MI::TUNE}, {"VIEW_IN_AR", MI::VIEW_IN_AR}, {"VOLUME_UP", MI::VOLUME_UP},
	};
	const auto it = std::ranges::find(kIcons, name, &std::pair<std::string_view, MI>::first);
	return Ico(it == std::end(kIcons) ? MI::DATA_OBJECT : it->second);
}
std::string KindLabel(const KindSchema &kind) {
	const std::string key = "schema.kind." + kind.id;
	return ui::I18n().Contains(key) ? std::string(ui::Tr(key)) : kind.id;
}

// ── Navigateur ──

class BrowserPanel final : public BuilderPanel {
public:
	BrowserPanel(Workbench &b, std::shared_ptr<DataStore> store) : BuilderPanel(b, {"data", "studio.data", MI::INVENTORY2}), m_store(std::move(store)) {
		b.findDefinitions = [this](std::string_view query, size_t limit) {
			std::vector<std::pair<std::string, std::string>> out;
			const std::string wanted = Lower(query);
			for (const Definition &d : m_store->Definitions())
				if (out.size() < limit && (Lower(d.id).contains(wanted) || Lower(Shown(d)).contains(wanted)))
					out.emplace_back(d.Key(), d.name.empty() ? d.id : std::format("{}  —  {}", Shown(d), d.id));
			return out;
		};
	}
	void Update(float) override { m_store->Update(); }
	void FilesChanged(const FileChanges &) override { m_store->FilesChanged(); }
	std::vector<std::string> Unsaved() const override { return m_store->Unsaved(); }
	void SaveAll() override { m_store->SaveAll(); }

protected:
	uint64_t Key() const override {
		const DataDocument *doc = m_store->Current();
		return ui::Signature{}.Add(m_store->Version()).Add(doc ? doc->definition.Key() : std::string()).Add(m_store->Unsaved().size()).value;
	}

	ui::WidgetBuilder Build() override {
		if (!m_store->Ready())
			return ui::Column().Grow().Justify(ui::Justify::Center).Child(ui::EmptyState(Ico(MI::INVENTORY2), ui::Tr("studio.data.loading")));
		if (const DataDocument *doc = m_store->Current(); doc && doc->definition.Key() != m_shown) { // ouverte d'ailleurs : la liste suit
			m_shown = doc->definition.Key();
			m_kind = doc->definition.kind;
		}
		std::map<std::string, size_t, std::less<>> counts;
		const std::string query = Lower(m_search);
		const auto rows = std::make_shared<std::vector<Definition>>();
		for (const Definition &d : m_store->Definitions()) {
			if (!m_plugin.empty() && d.plugin != m_plugin)
				continue;
			if (!query.empty() && !Lower(d.id).contains(query) && !Lower(Shown(d)).contains(query))
				continue;
			++counts[d.kind];
			if (d.kind == m_kind)
				rows->push_back(d);
		}

		std::vector<std::string> plugins{std::string(ui::Tr("studio.data.all_plugins"))};
		int chosen = 0;
		for (const voxel::PluginInfo &p : bench.app.content.plugins.Plugins()) {
			if (p.id == m_plugin)
				chosen = int(plugins.size());
			plugins.push_back(p.id);
		}
		m_pluginIndex = chosen;
		ui::WidgetBuilder root = ui::Column().Grow();
		root.Child(ui::Row().Class("form-bar").Shrink(0.f).Gap(6.f).Padding(math::Sides{8.f, 5.f, 8.f, 5.f}).AlignItems(ui::Align::Center).Children({
			ui::LineEdit().Icon(ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH)).Id("data.search").Bind(m_search).Grow().MinWidth(80.f).Placeholder(ui::Tr("studio.data.search")).OnEdited([this] { Refresh(); }),
			ui::ComboBox().Id("data.plugin").Options(plugins).Bind(m_pluginIndex).Width(120.f).Height(28.f).OnChange([this, plugins](float index) {
				m_plugin = index > 0 && size_t(index) < plugins.size() ? plugins[size_t(index)] : std::string();
				Later([this] { Refresh(); });
			}),
			ui::ToolButton(Ico(MI::ADD)).Tooltip(ui::Tr("studio.data.new")).Selected(m_creating).OnClick([this] {
				m_creating = !m_creating;
				Refresh();
			}),
		}));
		if (m_creating)
			root.Child(CreateForm(plugins));

		ui::WidgetBuilder kinds = ui::Column().Gap(1.f).Padding(4.f);
		for (const KindSchema &kind : m_store->Schemas().Kinds()) {
			const size_t count = counts.contains(kind.id) ? counts.find(kind.id)->second : 0;
			ui::WidgetBuilder row = ui::Row().Id("data.kind." + kind.id).Class("form-item").Height(28.f).Shrink(0.f).Gap(8.f).Padding(math::Sides{8.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center);
			if (kind.id == m_kind)
				row.Class("selected");
			else if (count == 0)
				row.Opacity(0.45f);
			kinds.Child(row.Tooltip(KindLabel(kind)).OnClick([this, id = kind.id] {
				m_kind = id;
				Refresh();
			}).Children({
				ui::ImageView(IconNamed(kind.icon)).Width(18.f).Height(18.f).Shrink(0.f).PassThrough(),
				ui::Text(std::string(KindLabel(kind))).Ellipsis().Grow().MinWidth(0.f).PassThrough(),
				ui::Text(std::to_string(count)).Class("muted").FontSize(11.f).PassThrough(),
			}));
		}
		ui::WidgetBuilder list = ui::Column().Grow().MinWidth(0.f);
		if (rows->empty())
			list.Child(ui::Column().Grow().Justify(ui::Justify::Center).Child(ui::EmptyState(Ico(MI::SEARCH), ui::Tr("studio.data.empty"))));
		else
			list.Child(ui::Scroll().Id("data.list").Grow().MinHeight(0.f).Child(List(rows)));
		return root.Child(ui::Row().Grow().MinHeight(0.f).AlignItems(ui::Align::Stretch).Children({
			ui::Column().Class("form-side").Width(188.f).Shrink(0.f).Child(ui::Scroll().Id("data.kinds").Grow().MinHeight(0.f).Child(std::move(kinds))),
			std::move(list),
		}));
	}

private:
	ui::WidgetBuilder List(const std::shared_ptr<std::vector<Definition>> &rows) {
		const std::vector<std::string> dirty = m_store->Unsaved();
		ui::CellGridOptions grid;
		grid.count = rows->size();
		grid.cellHeight = 40.f;
		grid.gap = 1.f;
		grid.paint = [this, rows, dirty, th = Host().GetTheme()](sdl3::Canvas &c, const Rect &r, size_t i, bool hovered) {
			const Definition &d = (*rows)[i];
			const bool open = m_store->Current() && m_store->Current()->definition.Key() == d.Key();
			if (open || hovered)
				c.FillRoundRect(r, 5, open ? sdl3::WithAlpha(th.accent, 70) : th.widgetHover);
			float x = r.x + 10;
			if (d.kind == "block" || d.kind == "texture") {
				const Rect icon{r.x + 8, r.y + 8, 24, 24};
				if (sdl3::Texture *t = d.kind == "texture" ? bench.TexturePreview(d.id) : nullptr)
					c.Image(*t, icon);
				else if (d.kind == "block")
					c.FillRoundRect(icon, 4, bench.BlockColor(d.id));
				x += 32;
			}
			const std::string title = d.name.empty() ? d.id.substr(d.id.find(':') == std::string::npos ? 0 : d.id.find(':') + 1) : Shown(d);
			c.Text(x, r.y + 4, c.Ellipsize(title, r.Right() - x - 20, 13), th.text, 13);
			c.Text(x, r.y + 21, c.Ellipsize(d.id, r.Right() - x - 20, 11), th.textDim, 11);
			if (std::ranges::contains(dirty, d.id))
				c.FillCircle(r.Right() - 12, r.y + r.h * 0.5f, 4, th.warning);
		};
		grid.onClick = [this, rows](size_t i, const ui::PointerEvent &) {
			if (i >= rows->size())
				return;
			m_selected = (*rows)[i];
			Later([this] { bench.openDefinition(m_selected.Key(), {}); });
		};
		std::vector<ui::MenuItem> menu;
		const auto entry = [&](std::string_view key, std::function<void()> run) {
			ui::MenuItem item;
			item.label = std::string(ui::Tr(key));
			item.action = std::move(run);
			menu.push_back(std::move(item));
		};
		entry("studio.explorer.duplicate", [this] {
			if (m_selected.id.empty())
				return;
			m_copy = m_selected.Key();
			m_newId = m_selected.id.substr(m_selected.id.find(':') + 1) + "_2";
			m_newPlugin = m_selected.plugin;
			m_creating = true;
			Refresh();
		});
		entry("studio.data.open_file", [this] {
			if (!m_selected.file.empty())
				bench.openFile(m_selected.file, 0, 0);
		});
		entry("ui.action.delete", [this] {
			if (m_selected.id.empty())
				return;
			bench.confirm(std::string(ui::Tr("ui.action.delete")), i18n::Fmt("studio.data.delete.confirm", m_selected.id), std::string(ui::Tr("ui.action.delete")), [this, key = m_selected.Key()] {
				m_store->Remove(key);
				m_selected = {};
				Refresh();
			});
		});
		return ui::CellGrid(std::move(grid)).ContextMenu(std::move(menu));
	}
	/// Nom affiché : le fichier en donne la clé i18n.
	static std::string Shown(const Definition &d) {
		return std::string(ui::Tr(d.name));
	}
	ui::WidgetBuilder CreateForm(const std::vector<std::string> &all) {
		const std::vector<std::string> plugins(all.begin() + 1, all.end());
		if (m_newPlugin.empty())
			m_newPlugin = !m_plugin.empty() ? m_plugin : plugins.empty() ? std::string() : plugins.front();
		m_newIndex = int(std::ranges::find(plugins, m_newPlugin) - plugins.begin());
		const KindSchema *kind = m_store->Schemas().Find(m_kind);
		const auto create = [this] {
			Later([this] {
				NodePtr value;
				if (!m_copy.empty())
					if (const Definition *source = m_store->Find(m_copy)) {
						Definition from = *source;
						if (const auto read = ReadDefinition(from))
							value = read.Value();
					}
				if (!m_store->Create(m_kind, m_newPlugin, m_newId, value))
					return;
				m_creating = false;
				m_copy.clear();
				m_newId.clear();
				bench.showPanel("definition");
				Refresh();
			});
		};
		return ui::Column().Class("form-body").Shrink(0.f).Gap(6.f).Padding(10.f).Children({
			ui::Label(i18n::Fmt(m_copy.empty() ? "studio.data.new_of" : "studio.data.copy_of", m_copy.empty() ? (kind ? KindLabel(*kind) : m_kind) : m_copy.substr(m_copy.find(' ') + 1))).Bold().FontSize(13.f).Ellipsis(),
			ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({
				ui::LineEdit().Id("data.newid").Bind(m_newId).Grow().AutoFocus().Placeholder(ui::Tr("studio.data.new_id")).OnSubmit(create),
				ui::ComboBox().Id("data.newplugin").Options(plugins).Bind(m_newIndex).Width(110.f).Height(28.f).OnChange([this, plugins](float index) {
					if (index >= 0 && size_t(index) < plugins.size())
						m_newPlugin = plugins[size_t(index)];
				}),
			}),
			ui::Row().Gap(6.f).Children({
				ui::Spacer(),
				ui::Button(ui::Tr("ui.action.cancel")).Class("small").OnClick([this] {
					m_creating = false;
					m_copy.clear();
					Refresh();
				}),
				ui::Button(ui::Tr("studio.newmod.create")).Class("small").Class("primary").OnClick(create),
			}),
		});
	}

	std::shared_ptr<DataStore> m_store;
	std::string m_kind = "block", m_plugin, m_search, m_shown;
	int m_pluginIndex = 0, m_newIndex = 0;
	bool m_creating = false;
	std::string m_newId, m_newPlugin, m_copy;
	Definition m_selected;
};

// ── Éditeur d'une définition ──

class DefinitionPanel final : public FormPanel {
public:
	DefinitionPanel(Workbench &b, std::shared_ptr<DataStore> store) : FormPanel(b, {"definition", "studio.data.definition", MI::EDIT_NOTE}), m_store(std::move(store)), m_form(b, *m_store) {
		b.openDefinition = [this](std::string_view key, std::string_view path) {
			m_store->Open(key, path);
			bench.showPanel("definition");
		};
	}
	bool HasDocument() const override { return m_store->Current() != nullptr; }
	bool Dirty() const override { return HasDocument() && m_store->Current()->dirty; }
	bool CanUndo() const override { return HasDocument() && !m_store->Current()->undo.empty(); }
	bool CanRedo() const override { return HasDocument() && !m_store->Current()->redo.empty(); }
	void Save() override {
		if (HasDocument())
			(void)m_store->Save(*m_store->Current());
	}
	void Undo() override {
		if (HasDocument())
			m_store->Undo(*m_store->Current());
	}
	void Redo() override {
		if (HasDocument())
			m_store->Redo(*m_store->Current());
	}
	std::string Where() const override { return HasDocument() ? m_store->Current()->definition.file.generic_string() : std::string(); }

protected:
	void Describe(ui::Form &f) override {
		DataDocument *doc = m_store->Current();
		const KindSchema *kind = doc ? m_store->Schemas().Find(doc->definition.kind) : nullptr;
		if (!doc || !kind) {
			f.Empty(Ico(MI::EDIT_NOTE), ui::Tr("studio.data.none"), ui::Tr("studio.data.none.text"));
			return;
		}
		if (doc != m_doc) {
			m_doc = doc;
			m_form.Reset();
			m_filter.clear();
			m_gridVersion = 0;
			m_view = kind->editor == "grid" ? View::Grid : View::Form;
		}
		if (const std::string path = m_store->TakeFocus(); !path.empty()) {
			m_view = View::Form;
			m_form.Reveal(path);
			m_filter = std::string(path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1));
			if (std::ranges::all_of(m_filter, [](unsigned char c) { return std::isdigit(c) != 0; })) // élément d'une liste
				m_filter = path.substr(0, path.find('/'));
		}
		f.PushId(doc->definition.Key());
		Bar(f, *doc, *kind);
		Issues(f, *doc);
		if (m_view == View::Grid) {
			Structure(f, *doc);
		} else if (m_view == View::Json) {
			m_form.DescribeJson(f, *doc); // l'éditeur défile lui-même
		} else {
			f.BeginScroll("fields");
			(void)f.TextInput("##filter", m_filter, nullptr, ui::Tr("studio.data.filter"), ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH));
			m_form.Describe(f, *doc, *kind, m_filter);
			f.EndScroll();
		}
		f.PopId();
	}

private:
	enum class View : uint8_t { Form, Grid, Json };

	void Bar(ui::Form &f, DataDocument &doc, const KindSchema &kind) {
		const ui::Theme &th = f.Host().GetTheme();
		f.BeginBar();
		if (f.ToolButton(Ico(MI::SAVE), ui::Tr("ui.action.save"), doc.dirty))
			Save();
		if (f.ToolButton(Ico(MI::UNDO), ui::Tr("studio.edit.undo"), CanUndo()))
			Undo();
		if (f.ToolButton(Ico(MI::REDO), ui::Tr("studio.edit.redo"), CanRedo()))
			Redo();
		if (f.ToolButton(Ico(MI::RESTART_ALT), ui::Tr("studio.data.revert"), doc.dirty))
			m_store->Revert(doc);
		f.Separator();
		const auto view = [&](MI icon, std::string_view tip, View v) {
			if (f.ToolButton(Ico(icon), ui::Tr(tip), true, m_view == v))
				m_view = v;
		};
		if (kind.editor == "grid")
			view(MI::GRID_ON, "studio.data.view.grid", View::Grid);
		view(MI::TUNE, "studio.data.view.form", View::Form);
		view(MI::DATA_OBJECT, "studio.data.view.json", View::Json);
		f.Separator();
		if (kind.id == "block") {
			const ui::Form::MenuEntry natures[] = {{ui::Tr("studio.content.nature.solid")}, {ui::Tr("studio.content.nature.decor")}, {ui::Tr("studio.content.nature.liquid")},
												   {ui::Tr("studio.content.nature.falling")}, {ui::Tr("studio.content.nature.light")}, {ui::Tr("studio.content.nature.slippery")}};
			if (const int picked = f.Menu(Ico(MI::CATEGORY), ui::Tr("studio.content.nature"), natures); picked >= 0)
				m_store->Edit(doc, "nature", [&](const NodePtr &root) { ApplyNature(root, BlockNature(picked)); });
			if (f.ToolButton(Ico(MI::BRUSH), ui::Tr("studio.data.use_brush"), bench.app.content.blocks.Find(doc.definition.id) != voxel::kAir))
				bench.SetBrushBlock(doc.definition.id);
		}
		if (kind.id == "block" || kind.id == "model" || kind.id == "rig_template" || kind.id == "entity")
			if (f.ToolButton(Ico(MI::VIEW_IN_AR), ui::Tr("studio.data.open_model"))) {
				const NodePtr shape = ValueAt(doc.value, "shape/template");
				const std::string rig(shape ? shape->AsString() : std::string_view{});
				if (bench.models->Open(kind.id == "entity" && !rig.empty() ? rig : doc.definition.id))
					bench.showWorkspace("modeling");
				else
					bench.SetStatus(i18n::Msg("studio.data.no_model"));
			}
		if (kind.id == "texture" && f.ToolButton(Ico(MI::PALETTE), ui::Tr("studio.paint.source")))
			if (const auto source = bench.app.content.plugins.ResolveTexture(doc.definition.id); source && !source->path.empty() && bench.models->OpenImage(source->path, doc.definition.id))
				bench.showWorkspace("painting");
		if (f.ToolButton(Ico(MI::CODE), ui::Tr("studio.data.open_file")))
			bench.openFile(doc.definition.file, LineOf(doc), 1);
		f.Fill();
		f.Label(doc.dirty ? doc.definition.id + " •" : doc.definition.id, doc.dirty ? th.warning : th.text, 13);
		f.EndBar();
	}
	/// Ligne de la définition dans son fichier.
	static int LineOf(const DataDocument &doc) {
		if (doc.definition.index == Definition::kWholeFile)
			return 1;
		std::ifstream in(doc.definition.file, std::ios::binary);
		const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
		const auto spans = dataio::JsonArrayElementSpans(StringView(text));
		return doc.definition.index < spans.size() ? 1 + int(std::count(text.begin(), text.begin() + std::ptrdiff_t(spans[doc.definition.index].first), '\n')) : 1;
	}
	void Issues(ui::Form &f, const DataDocument &doc) {
		size_t shown = 0;
		const auto wrong = [](const SchemaIssue &i) { return !i.unknown; };
		if (std::ranges::none_of(doc.issues, wrong))
			return;
		f.BeginBody();
		for (const SchemaIssue &issue : doc.issues)
			if (wrong(issue) && shown++ < 4) {
				f.PushId(issue.path);
				if (f.Item(std::format("{} — {}##issue", DataForm::Label(doc.definition.kind, issue.path), i18n::Localize(issue.message)), {.icon = Ico(MI::ERROR), .iconColor = f.Host().GetTheme().danger, .tooltip = issue.path}).clicked) {
					m_view = View::Form;
					m_form.Reveal(issue.path);
				}
				f.PopId();
			}
		f.EndBody();
	}

	// ── Structure : couches peintes case par case ──
	void Structure(ui::Form &f, DataDocument &doc) {
		if (m_gridVersion != doc.version) {
			m_grid = StructureGrid::FromJson(doc.value);
			m_gridVersion = doc.version;
			if (m_grid && !m_grid->palette.contains(m_letter))
				m_letter = m_grid->palette.empty() ? ' ' : m_grid->palette.begin()->first;
		}
		if (!m_grid) {
			f.Empty(Ico(MI::WARNING), ui::Tr("studio.content.structure.unsupported"));
			return;
		}
		StructureGrid &g = *m_grid;
		m_layer = std::clamp(m_layer, 0, g.height - 1);
		f.BeginColumns();
		f.BeginColumn();
		f.Canvas("grid", 0, [this](ui::Context &u) { DrawGrid(u); });
		f.EndColumn();
		f.BeginColumn(260.f);
		f.BeginScroll("side");
		f.Section(Ico(MI::LAYERS), ui::Tr("studio.content.structure.layer"));
		if (g.height > 1)
			(void)f.SliderInt(ui::Tr("studio.content.structure.layer"), m_layer, 0, g.height - 1);
		(void)f.Checkbox(ui::Tr("studio.content.structure.onion"), m_onion);
		(void)f.Checkbox(ui::Tr("studio.content.structure.erase"), m_erase);
		if (f.Button(ui::Tr("studio.content.structure.fill"))) {
			for (int z = 0; z < g.depth; ++z)
				for (int x = 0; x < g.width; ++x)
					g.Set(x, m_layer, z, m_erase ? ' ' : m_letter);
			WriteGrid("fill");
		}
		if (f.Button(ui::Tr("studio.content.structure.copy_below"), m_layer > 0)) {
			for (int z = 0; z < g.depth; ++z)
				for (int x = 0; x < g.width; ++x)
					g.Set(x, m_layer, z, g.At(x, m_layer - 1, z));
			WriteGrid("copy");
		}
		f.Section(Ico(MI::TRANSFORM), ui::Tr("studio.content.structure.size"));
		int size[3] = {g.width, g.height, g.depth};
		static constexpr std::string_view kSizes[] = {"studio.content.structure.width", "studio.content.structure.height", "studio.content.structure.depth"};
		bool resized = false;
		for (size_t i = 0; i < 3; ++i) {
			resized |= f.Number(ui::Tr(kSizes[i]), size[i], parameters::structure::kSide);
		}
		if (resized) {
			g.Resize(size[0], size[1], size[2]);
			WriteGrid("size");
		}
		f.Section(Ico(MI::PALETTE), ui::Tr("studio.content.structure.palette"));
		for (const auto &[letter, block] : g.palette)
			if (f.Item(std::format("{}   {}##p{}", letter, block, letter), {.icon = Ico(MI::SQUARE), .iconColor = ColorOf(block), .selected = letter == m_letter && !m_erase}).clicked) {
				m_letter = letter;
				m_erase = false;
			}
		(void)f.TextInput("##add", m_blocks, nullptr, ui::Tr("studio.content.structure.add_block"), ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH));
		if (!m_blocks.empty()) {
			const std::string query = Lower(m_blocks);
			size_t shown = 0;
			for (const voxel::BlockDef &d : bench.app.content.blocks.All())
				if (shown < 24 && d.material != voxel::Material::Air && Lower(d.name).contains(query)) {
					++shown;
					if (f.Item(d.name, {.icon = Ico(MI::ADD), .iconColor = bench.BlockColor(d.name)}).clicked) {
						if (const char letter = g.LetterOf(d.name)) {
							m_letter = letter;
							m_erase = false;
							m_blocks.clear();
							WriteGrid("palette");
							break;
						}
					}
				}
		}
		f.EndScroll();
		f.EndColumn();
		f.EndColumns();
	}
	sdl3::Color ColorOf(const std::string &block) { return bench.BlockColor(voxel::BlockRegistry::Qualify(block, m_doc->definition.plugin)); }
	void WriteGrid(std::string_view step) {
		m_store->Edit(*m_doc, step, [this](const NodePtr &root) { m_grid->ToJson(root); });
		m_gridVersion = m_doc->version;
	}
	void DrawGrid(ui::Context &u) {
		if (!m_grid || !m_doc)
			return;
		StructureGrid &g = *m_grid;
		sdl3::Canvas &c = u.Canvas();
		const ui::Theme &th = u.Style();
		const Rect area = u.Remaining();
		c.FillRect(area, style::kCanvas);
		const int y = std::clamp(m_layer, 0, g.height - 1);
		const float cell = std::floor(std::clamp(std::min((area.w - 24) / float(g.width), (area.h - 64) / float(g.depth)), 4.f, 48.f));
		const Rect board{std::floor(area.x + (area.w - cell * float(g.width)) * 0.5f), std::floor(area.y + (area.h - cell * float(g.depth)) * 0.5f), cell * float(g.width), cell * float(g.depth)};
		const auto colorOf = [&](char letter) {
			const auto it = g.palette.find(letter);
			return it == g.palette.end() ? sdl3::Rgba(150, 110, 190) : ColorOf(it->second);
		};
		for (int z = 0; z < g.depth; ++z)
			for (int x = 0; x < g.width; ++x) {
				const Rect r{board.x + float(x) * cell, board.y + float(z) * cell, cell, cell};
				c.FillRect(r, (x + z) % 2 ? sdl3::Rgba(34, 38, 47) : sdl3::Rgba(29, 32, 40));
				if (m_onion && y > 0 && g.At(x, y - 1, z) != ' ')
					c.FillRect(r, sdl3::WithAlpha(colorOf(g.At(x, y - 1, z)), 60));
				if (const char at = g.At(x, y, z); at != ' ') {
					c.FillRect({r.x + 1, r.y + 1, r.w - 2, r.h - 2}, colorOf(at));
					if (cell >= 18)
						c.TextCentered(r, std::string(1, at), sdl3::Rgba(0, 0, 0, 150), 12);
				}
				if (g.anchor[0] == x && g.anchor[1] == y && g.anchor[2] == z)
					c.StrokeRect(r, th.warning, 2.f);
			}
		c.StrokeRect(board, th.panelBorder);
		c.Text(area.x + 10, area.Bottom() - 22, c.Ellipsize(ui::Tr("studio.content.structure.hint"), area.w - 20, 12), th.textDim, 12);
		const auto it = u.Interact(u.MakeId("##grid"), area, sdl3::SystemCursor::CROSSHAIR);
		const int hx = int(std::floor((u.MouseX() - board.x) / cell)), hz = int(std::floor((u.MouseY() - board.y) / cell));
		const bool inside = it.hovered && g.Contains(hx, y, hz);
		if (inside) {
			c.StrokeRect({board.x + float(hx) * cell, board.y + float(hz) * cell, cell, cell}, th.accentHover, 2.f);
			const char at = g.At(hx, y, hz);
			c.Text(area.x + 10, area.y + 8, std::format("{} {} {}   {}", hx, y, hz, at == ' ' ? std::string() : g.palette[at]), th.text, 12);
		}
		if (it.hovered && u.WheelY() != 0) // molette : couche suivante
			m_layer = std::clamp(y + (u.WheelY() > 0 ? 1 : -1), 0, g.height - 1);
		const bool left = u.MouseDown(sdl3::MouseButton::Left), right = u.MouseDown(sdl3::MouseButton::Right);
		if (!left && !right) {
			m_stroke += std::exchange(m_painting, false) ? 1 : 0; // un trait : une étape d'annulation
			return;
		}
		if (!inside)
			return;
		if (u.Shift() && left) { // Maj+clic : point d'ancrage
			if (g.anchor != std::array{hx, y, hz}) {
				g.anchor = {hx, y, hz};
				WriteGrid("anchor");
			}
			return;
		}
		const char put = right || m_erase ? ' ' : m_letter;
		if (g.At(hx, y, hz) != put) {
			m_painting = true;
			g.Set(hx, y, hz, put);
			WriteGrid("stroke" + std::to_string(m_stroke));
		}
	}

	std::shared_ptr<DataStore> m_store;
	DataForm m_form;
	DataDocument *m_doc = nullptr;
	View m_view = View::Form;
	std::string m_filter;
	std::optional<StructureGrid> m_grid;
	uint64_t m_gridVersion = 0;
	int m_layer = 0, m_stroke = 0;
	char m_letter = ' ';
	bool m_onion = true, m_erase = false, m_painting = false;
	std::string m_blocks;
};

} // namespace

void AddDataPanels(Workbench &bench, PanelList &out) {
	const auto store = std::make_shared<DataStore>(bench);
	out.push_back(std::make_unique<BrowserPanel>(bench, store));
	out.push_back(std::make_unique<DefinitionPanel>(bench, store));
}

} // namespace voxelia::studio
