// Voxelia Studio — ateliers : modèles 3D, animation, peinture, UV, textures de blocs, génération du monde.
#include <algorithm>

#include <core/string.hpp>
#include <ui/i18n.hpp>

#include "voxelia/studio/model_workshop.hpp"
#include "voxelia/studio/workbench.hpp"
#include "voxelia/studio/worldgen_workshop.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

namespace {

using Rect = sdl3::FRect;

/// Panneau de l'atelier de modélisation : tous partagent le même document.
class ModelPanel : public FormPanel {
public:
	using Draw = std::function<void(ui::Form &)>;
	ModelPanel(Workbench &b, Info info, Draw draw) : FormPanel(b, std::move(info)), m_draw(std::move(draw)) {}
	bool HasDocument() const override { return bench.models->HasDocument() || bench.models->HasImage(); }
	bool Dirty() const override { return bench.models->Dirty(); }
	bool CanUndo() const override { return bench.models->CanUndo(); }
	bool CanRedo() const override { return bench.models->CanRedo(); }
	void Save() override { bench.models->Save(); }
	void Undo() override { bench.models->Undo(); }
	void Redo() override { bench.models->Redo(); }

protected:
	void Describe(ui::Form &f) override { m_draw(f); }

private:
	Draw m_draw;
};

/// Catalogue des modèles ; il répond des documents non enregistrés de l'atelier.
class CatalogPanel final : public Panel {
public:
	explicit CatalogPanel(Workbench &b) : Panel(b, {"models", "studio.models", MI::VIEW_IN_AR}) {}
	void Present(const Rect &area, float dt) override { bench.models->PresentCatalog(Host(), bench.context, area, dt); }
	std::vector<std::string> Unsaved() const override { return bench.models->Unsaved(); }
	void SaveAll() override {
		if (bench.models->Dirty())
			bench.models->Save();
	}
	void FilesChanged(const FileChanges &) override { bench.models->ReloadCatalog(); }
};

// ── Textures de blocs ──

class TexturesPanel final : public BuilderPanel {
public:
	explicit TexturesPanel(Workbench &b) : BuilderPanel(b, {"texture", "studio.textures", MI::PALETTE}) {}

protected:
	uint64_t Key() const override { return ui::Signature{}.Add(bench.app.content.revision).Add(bench.app.content.layerOf.Size()).value; }
	ui::WidgetBuilder Build() override {
		const auto names = std::make_shared<std::vector<std::string>>();
		const auto lower = [](std::string_view s) { return String(std::string(s)).ToLower(); };
		const String query = lower(m_filter);
		for (const auto &e : bench.app.content.layerOf)
			if (query.empty() || lower(e.key).find(query) != std::string::npos)
				names->push_back(e.key);
		std::ranges::sort(*names);
		ui::WidgetBuilder root = ui::Column().Grow().Gap(6.f).Padding(8.f);
		root.Child(ui::Row().Gap(6.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
			ui::LineEdit().Icon(ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH)).Id("textures.search").Bind(m_filter).Grow().Placeholder(ui::Tr("studio.textures.search")).OnEdited([this] { Refresh(); }),
			ui::ToolButton(Ico(m_tiles ? MI::LIST : MI::GRID_ON)).Tooltip(ui::Tr("studio.textures.tiles")).OnClick([this] {
				m_tiles = !m_tiles;
				Refresh();
			}),
		}));
		if (names->empty())
			return root.Child(ui::Column().Grow().Justify(ui::Justify::Center).Child(ui::EmptyState(Ico(MI::SEARCH), ui::Tr("studio.textures.empty"))));
		ui::CellGridOptions grid;
		grid.count = names->size();
		grid.columns = m_tiles ? 4 : 1;
		grid.cellHeight = m_tiles ? 60.f : 30.f;
		grid.gap = m_tiles ? 4.f : 1.f;
		grid.tooltip = [names](size_t i) { return i < names->size() ? (*names)[i] : std::string(); };
		grid.paint = [this, names, tiles = m_tiles, th = Host().GetTheme()](sdl3::Canvas &c, const Rect &r, size_t i, bool hovered) {
			const std::string &name = (*names)[i];
			const bool chosen = name == bench.texture;
			if (chosen || hovered)
				c.FillRoundRect(r, 5, chosen ? sdl3::WithAlpha(th.accent, 80) : th.widgetHover);
			const float side = tiles ? std::min(r.w, r.h) - 10 : 22;
			const Rect image{tiles ? r.x + (r.w - side) * 0.5f : r.x + 6, r.y + (r.h - side) * 0.5f, side, side};
			if (sdl3::Texture *t = bench.TexturePreview(name))
				c.Image(*t, image);
			if (!tiles)
				c.Text(r.x + 36, r.y + 7, c.Ellipsize(name, r.w - 42, 13), th.text, 13);
		};
		grid.onClick = [this, names](size_t i, const ui::PointerEvent &) {
			if (i < names->size())
				bench.texture = (*names)[i];
		};
		return root.Child(ui::Scroll().Id("textures.list").Grow().MinHeight(0.f).Child(ui::CellGrid(std::move(grid))));
	}

private:
	std::string m_filter;
	bool m_tiles = true;
};

/// Texture choisie dans la liste, quand aucune image n'est ouverte dans l'atelier.
void DescribeTexture(Workbench &bench, ui::Form &f) {
	if (!bench.TexturePreview(bench.texture)) {
		f.Empty(Ico(MI::BRUSH), ui::Tr("studio.workspace.painting"), i18n::Fmt("studio.paint.choose", ui::Tr("studio.textures")));
		return;
	}
	const std::string name = bench.texture.substr(0, bench.texture.find('|'));
	const auto source = bench.app.content.plugins.ResolveTexture(name);
	std::error_code ec;
	const bool editable = source && source->compose.empty() && !source->path.empty() && fs::exists(source->path, ec); // pas les compositions « a^b »
	f.BeginBar();
	f.Label(name);
	f.Fill();
	if (f.Button(ui::Tr("studio.paint.source"), editable, true))
		(void)bench.models->OpenImage(source->path, name);
	f.EndBar();
	f.Canvas("texture", 0, [&bench](ui::Context &u) {
		const Rect area = u.Remaining();
		sdl3::Canvas &c = u.Canvas();
		c.FillRect(area, style::kCanvas);
		sdl3::Texture *t = bench.TexturePreview(bench.texture);
		if (!t)
			return;
		const float side = std::floor((std::min(area.w, area.h) - 32) / 16.f) * 16.f;
		if (side < 16)
			return;
		const Rect image{std::floor(area.x + (area.w - side) * 0.5f), std::floor(area.y + (area.h - side) * 0.5f), side, side};
		for (int y = 0; y < 8; ++y) // damier : transparence
			for (int x = 0; x < 8; ++x)
				c.FillRect({image.x + float(x) * side / 8, image.y + float(y) * side / 8, side / 8, side / 8}, (x + y) % 2 ? sdl3::Rgba(60, 64, 72) : sdl3::Rgba(44, 48, 56));
		c.Image(*t, image);
	});
}

// ── Génération du monde ──

class WorldgenPanel final : public FormPanel {
public:
	using Draw = std::function<void(ui::Form &)>;
	WorldgenPanel(Workbench &b, Info info, Draw draw) : FormPanel(b, std::move(info)), m_draw(std::move(draw)) {}

protected:
	void Describe(ui::Form &f) override { m_draw(f); }

private:
	Draw m_draw;
};

} // namespace

void AddWorkshopPanels(Workbench &bench, PanelList &out) {
	Workbench *b = &bench;
	const auto model = [&](std::string id, std::string title, MI icon, ModelPanel::Draw draw) {
		out.push_back(std::make_unique<ModelPanel>(bench, Panel::Info{std::move(id), std::move(title), icon, false}, std::move(draw)));
	};
	const auto world = [&](std::string id, std::string title, MI icon, WorldgenPanel::Draw draw) {
		out.push_back(std::make_unique<WorldgenPanel>(bench, Panel::Info{std::move(id), std::move(title), icon, false}, std::move(draw)));
	};
	out.push_back(std::make_unique<CatalogPanel>(bench));
	model("model", "studio.panel.model", MI::VIEW_IN_AR, [b](ui::Form &f) { b->models->View(f, b->renderer); });
	model("parts", "world.tree", MI::ACCOUNT_TREE, [b](ui::Form &f) { b->models->Parts(f); });
	model("element", "ui.element", MI::TUNE, [b](ui::Form &f) { b->models->Element(f, [b](const fs::path &file, const std::string &) { b->openFile(file, 0, 0); }); });
	model("animation", "ui.animation", MI::ANIMATION, [b](ui::Form &f) { b->models->Timeline(f); });
	model("paint", "ui.painting", MI::BRUSH, [b](ui::Form &f) {
		if (!b->models->Paint(f, b->renderer))
			DescribeTexture(*b, f);
	});
	model("uv", "studio.panel.uv", MI::GRID_ON, [b](ui::Form &f) {
		if (!b->models->Uv(f, b->renderer))
			f.Empty(Ico(MI::GRID_ON), ui::Tr("studio.panel.uv"), ui::Tr("studio.uv.no_document"));
	});
	out.push_back(std::make_unique<TexturesPanel>(bench));
	world("worldgen", "world.generator", MI::TERRAIN, [b](ui::Form &f) { b->worldgen->Settings(f); });
	world("worldmap", "ui.map", MI::MAP, [b](ui::Form &f) { b->worldgen->Map(f, b->renderer, b->worker); });
	world("sandbox", "ui.test.bench", MI::SCIENCE, [b](ui::Form &f) { b->worldgen->Sandbox(f); });
}

} // namespace voxelia::studio
