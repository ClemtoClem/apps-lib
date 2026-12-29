// Voxelia Studio — état de la partie : monde, faune, blocs, base SQL. Les relevés lourds se font sur le thread
// du `Workbench` ; l'ancienne valeur reste affichée en attendant.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>

#include <core/string.hpp>
#include <ui/i18n.hpp>

#include "voxelia/studio/panels.hpp"
#include "voxelia/studio/parameters.hpp"
#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

namespace {

bool Matches(std::string_view text, std::string_view filter) {
	return filter.empty() || String(std::string(text)).ToLower().find(String(std::string(filter)).ToLower()) != std::string::npos;
}

// ── Monde : heure, saison, météo, chiffres, structures à poser ──

class WorldPanel final : public BuilderPanel {
public:
	explicit WorldPanel(Workbench &b) : BuilderPanel(b, {"world", "world.world", MI::PUBLIC, true}) {}
	void Present(const sdl3::FRect &area, float dt) override {
		if (const uint64_t now = sdl3::GetTicksMS(); now >= m_next) {
			m_next = now + 500;
			Read();
		}
		BuilderPanel::Present(area, dt);
		SyncWorldPanel(Host(), bench.Playing());
	}

protected:
	uint64_t Key() const override { return bench.app.content.revision; }
	ui::WidgetBuilder Build() override {
		ui::WidgetBuilder page = ui::Column().Class("form-body").Gap(8.f).Padding(math::Sides{10.f, 8.f, 14.f, 14.f});
		page.Child(BuildWorldPanel(bench.app));
		page.Child(ui::Section(ui::Tr("studio.right.world.section"), Ico(MI::INSIGHTS)));
		for (std::string &line : m_lines)
			page.Child(ui::Label(line).Bind(line).Class("muted").FontSize(12.f).WordWrap());
		page.Child(ui::Section(ui::Tr("studio.right.structures"), Ico(MI::HOUSE)));
		page.Child(ui::LineEdit().Icon(ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH)).Id("world.structures").Bind(m_filter).Placeholder(ui::Tr("studio.right.structure.filter")).OnEdited([this] { Refresh(); }));
		ui::WidgetBuilder list = ui::Column().Gap(1.f);
		for (const voxel::Structure &st : bench.app.content.plugins.Structures())
			if (Matches(st.id, m_filter))
				list.Child(ui::Selectable(st.id).Icon(Ico(MI::ADD_LOCATION)).Height(26.f).FontSize(13.f).Tooltip(ui::TrF("studio.right.structure.place", st.id)).OnClick([this, id = st.id] { Place(id); }));
		page.Child(std::move(list));
		return ui::Scroll().Child(std::move(page));
	}

private:
	void Read() {
		Game *g = bench.Playing();
		if (!g)
			return;
		const voxel::WorldStats st = g->World().Stats();
		std::vector<std::string> lines = {
			i18n::Fmt("studio.right.world.summary", g->WorldInfo().name, g->World().Config().seed),
			i18n::Fmt("studio.right.world.update", g->LastUpdateMs(), st.loadedChunks, double(st.memoryBytes) / 1048576.0),
			i18n::Fmt("studio.right.world.entities", st.entities, st.gridMoves),
			i18n::Fmt("studio.right.world.storage", st.chunksLoadedFromDisk, st.chunksGenerated, st.chunksSaved, st.chunksUnloaded),
			i18n::Fmt("studio.right.world.pending", st.pendingLoads, st.pendingMeshes),
		};
		if (const auto *t = g->Ecs().Get<voxel::Transform>(g->Player()))
			lines.push_back(i18n::Fmt("studio.right.world.player", t->position.x, t->position.y, t->position.z));
		if (lines.size() == m_lines.size()) {
			std::ranges::move(lines, m_lines.begin()); // les libellés sont liés : rien à reconstruire
			return;
		}
		m_lines = std::move(lines);
		Refresh();
	}
	void Place(const std::string &id) {
		Game *g = bench.Playing();
		const voxel::Structure *st = g ? g->GetContent().plugins.FindStructure(id) : nullptr;
		if (!st)
			return;
		const auto *t = g->Ecs().Get<voxel::Transform>(g->Player());
		const int x = t ? int(std::floor(t->position.x)) : 0, z = t ? int(std::floor(t->position.z)) : 0;
		bench.SetStatus(i18n::Msg("studio.right.structure.placed", id, g->World().PlaceStructure(*st, x, g->World().SurfaceHeight(x, z) + 1, z)));
	}

	uint64_t m_next = 0;
	std::vector<std::string> m_lines;
	std::string m_filter;
};

// ── Faune : créatures à faire apparaître, recensement autour du joueur ──

class FaunaPanel final : public FormPanel {
public:
	explicit FaunaPanel(Workbench &b) : FormPanel(b, {"entities", "world.entities", MI::PETS, true}) {}

protected:
	void Describe(ui::Form &f) override {
		Game *g = bench.Playing();
		if (!g)
			return;
		const ui::Theme &th = f.Host().GetTheme();
		if (const uint64_t now = sdl3::GetTicksMS(); now >= m_next) {
			m_next = now + 500;
			Count(*g);
		}
		f.BeginScroll("body");
		f.Section(Ico(MI::ADD), ui::Tr("studio.entities.spawn"));
		f.TextInput("##kinds", m_filter, nullptr, ui::Tr("studio.entities.spawn.placeholder"), ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH));
		for (const auto &[kind, _] : g->GetContent().entityRigs)
			if (Matches(kind, m_filter) && f.Item(kind, {.icon = Ico(MI::PETS), .iconColor = th.warning, .tooltip = ui::Tr("studio.entities.spawn.tooltip")}).clicked)
				Spawn(*g, kind);
		f.Section(Ico(MI::MY_LOCATION), i18n::Fmt("studio.right.entities.count", m_total) + "##count");
		if (f.Slider(ui::Tr("studio.right.radius"), m_radius, parameters::world::kSearchRadius))
			m_next = 0;
		for (const auto &[kind, count] : m_kinds)
			f.Label(std::format("{} × {}", count, kind), sdl3::Color{0, 0, 0, 0}, 12);
		f.EndScroll();
	}

private:
	void Count(Game &g) {
		std::map<std::string, size_t> kinds;
		std::vector<ecs::Entity> found;
		if (const auto *t = g.Ecs().Get<voxel::Transform>(g.Player()))
			g.World().QueryEntities(t->position, m_radius, found);
		for (const ecs::Entity e : found) {
			const auto *k = g.Ecs().Get<voxel::Kind>(e);
			++kinds[k ? k->id : std::string("?")];
		}
		m_total = found.size();
		m_kinds.assign(kinds.begin(), kinds.end());
		std::ranges::stable_sort(m_kinds, std::greater{}, &std::pair<std::string, size_t>::second);
	}
	void Spawn(Game &g, const std::string &kind) {
		const auto *t = g.Ecs().Get<voxel::Transform>(g.Player());
		const ecs::Entity e = t ? g.SpawnCreature(kind, t->position + math::DirectionFromYawPitch(g.Yaw(), 0.f) * 4.f - math::FVector3{0.f, 0.9f, 0.f}) : ecs::Entity{};
		bench.SetStatus(e ? i18n::Msg("studio.entities.spawned", kind) : i18n::Msg("studio.entities.spawn.failed"));
		if (e)
			bench.selected = e;
		m_next = 0;
	}

	uint64_t m_next = 0;
	float m_radius = parameters::world::kSearchRadius.value;
	size_t m_total = 0;
	std::vector<std::pair<std::string, size_t>> m_kinds;
	std::string m_filter;
};

// ── Blocs : bloc du pinceau, ou identifiant à insérer dans le code ──

class BlocksPanel final : public BuilderPanel {
public:
	explicit BlocksPanel(Workbench &b) : BuilderPanel(b, {"blocks", "ui.blocks", MI::VIEW_IN_AR}) {}

protected:
	uint64_t Key() const override { return ui::Signature{}.Add(bench.app.content.revision).Add(bench.app.content.blocks.Count()).value; }
	ui::WidgetBuilder Build() override {
		struct Row {
			std::string name, label;
		};
		const auto rows = std::make_shared<std::vector<Row>>();
		size_t total = 0;
		for (const voxel::BlockDef &d : bench.app.content.blocks.All())
			if (d.material != voxel::Material::Air) {
				++total;
				if (Matches(d.name, m_filter) || Matches(d.displayName, m_filter))
					rows->push_back({d.name, d.displayName});
			}
		ui::CellGridOptions grid;
		grid.count = rows->size();
		grid.cellHeight = 38.f;
		grid.gap = 1.f;
		grid.paint = [this, rows, th = Host().GetTheme()](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			const Row &row = (*rows)[i];
			const bool chosen = row.name == bench.brush.name;
			if (hovered || chosen)
				c.FillRoundRect(r, 6, chosen ? sdl3::WithAlpha(th.accent, 70) : th.widgetHover);
			c.FillRoundRect({r.x + 8, r.y + 8, 22, 22}, 4, bench.BlockColor(row.name));
			c.Text(r.x + 40, r.y + 3, c.Ellipsize(row.label, r.w - 48, 13), th.text, 13);
			c.Text(r.x + 40, r.y + 20, c.Ellipsize(row.name, r.w - 48, 11), th.textDim, 11);
		};
		grid.onClick = [this, rows](size_t i, const ui::PointerEvent &) {
			if (i < rows->size())
				Pick((*rows)[i].name);
		};
		return ui::Column().Grow().Gap(6.f).Padding(8.f).Children({
			ui::LineEdit().Icon(ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH)).Id("blocks.filter").Bind(m_filter).Placeholder(ui::Tr("studio.right.blocks.filter")).OnEdited([this] { Refresh(); }),
			ui::Scroll().Id("blocks.list").Grow().MinHeight(0.f).Child(ui::CellGrid(std::move(grid))),
			ui::Label(ui::TrF("studio.right.blocks.count", rows->size(), total)).Class("muted").FontSize(12.f).WordWrap(),
		});
	}

private:
	void Pick(const std::string &name) {
		if (!bench.brush.on && bench.insertText && bench.panelVisible("script") && bench.insertText("\"" + name + "\""))
			bench.SetStatus(i18n::Msg("studio.status.inserted", name));
		else
			bench.SetBrushBlock(name);
	}
	std::string m_filter;
};

// ── Base SQL du monde ──

struct QueryResult {
	std::vector<std::string> columns;
	std::vector<std::vector<std::string>> rows;
	size_t total = 0;
	std::string plan, error;
	double ms = 0;
};

class SqlPanel final : public BuilderPanel {
public:
	explicit SqlPanel(Workbench &b) : BuilderPanel(b, {"sql", "studio.panel.sql", MI::STORAGE, true}) {}
	void Update(float) override {
		if (m_result.Poll() | m_tables.Poll())
			Refresh();
	}
	void GameReleased() override { // la base va être fermée
		m_result.Clear();
		m_tables.Clear();
		bench.worker.WaitIdle();
		m_next = 0;
	}
	void Present(const sdl3::FRect &area, float dt) override {
		if (Game *g = bench.Playing(); g && sdl3::GetTicksMS() >= m_next && !m_tables.Loading()) {
			m_next = sdl3::GetTicksMS() + 5000;
			sql::Database *db = &g->World().Storage().Db();
			m_tables.Request(bench.worker, [db](std::stop_token) { return db->TableNames(); });
		}
		BuilderPanel::Present(area, dt);
	}

protected:
	ui::WidgetBuilder Build() override {
		const ui::Theme &th = Host().GetTheme();
		ui::WidgetBuilder root = ui::Column().Grow().Gap(6.f).Padding(8.f);
		root.Child(ui::Row().Gap(6.f).Shrink(0.f).AlignItems(ui::Align::Center).Children({
			ui::LineEdit().Id("sql.query").Bind(m_query).Grow().Placeholder(ui::Tr("studio.right.sql.placeholder")).OnSubmit([this] { Run(); }),
			ui::Button(ui::Tr("studio.right.sql.run")).Class("small").Class("primary").Disabled(m_result.Loading()).OnClick([this] { Run(); }),
		}));
		if (const auto *tables = m_tables.Get()) {
			ui::WidgetBuilder chips = ui::Flow().Gap(4.f).Shrink(0.f);
			for (const std::string &name : *tables)
				chips.Child(ui::Button(name).Class("small").Icon(Ico(MI::TABLE_CHART)).OnClick([this, name] {
					m_query = std::format("SELECT * FROM {} LIMIT 100", name);
					Run();
				}));
			root.Child(std::move(chips));
		}
		const QueryResult *result = m_result.Get();
		if (!result)
			return root.Child(ui::Label(ui::Tr(m_result.Loading() ? "studio.right.sql.loading" : "studio.right.sql.hint")).Class("muted").FontSize(12.f).WordWrap());
		if (!result->error.empty())
			return root.Child(ui::Label(i18n::Localize(result->error)).Color(th.danger).FontSize(12.f).WordWrap());
		root.Child(ui::Label(ui::TrF("studio.right.sql.summary", result->total, result->ms, result->plan.empty() ? std::string("-") : result->plan)).Class("muted").FontSize(12.f).Ellipsis().Shrink(0.f));
		if (result->columns.empty())
			return root;
		const auto shared = std::make_shared<const QueryResult>(*result);
		ui::TableModel model;
		model.rowCount = [shared] { return shared->rows.size(); };
		model.columnCount = [shared] { return shared->columns.size(); };
		model.text = [shared](size_t row, size_t col) { return col < shared->rows[row].size() ? shared->rows[row][col] : std::string(); };
		ui::WidgetBuilder table = ui::TableView().Id("sql.rows").Grow().MinHeight(0.f).Model(std::move(model));
		table.Spec().modelView.headers = shared->columns;
		return root.Child(std::move(table));
	}

private:
	void Run() {
		Game *g = bench.Playing();
		if (!g || m_result.Loading() || m_query.empty())
			return;
		m_result.Request(bench.worker, [db = &g->World().Storage().Db(), text = m_query](std::stop_token stop) {
			QueryResult out;
			const auto start = std::chrono::steady_clock::now();
			const auto r = db->Execute(text);
			out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
			if (!r) {
				out.error = r.Error();
				return out;
			}
			out.columns = r.Value().columns;
			out.plan = r.Value().plan;
			out.total = r.Value().rows.size();
			for (const auto &row : r.Value().rows) {
				if (out.rows.size() >= 1000 || stop.stop_requested())
					break;
				std::vector<std::string> &cells = out.rows.emplace_back();
				for (const auto &value : row)
					cells.push_back(value.ToString());
			}
			return out;
		});
		Refresh();
	}

	std::string m_query = "SELECT type, plugin, data FROM events ORDER BY tick DESC LIMIT 20";
	jobs::AsyncValue<QueryResult> m_result;
	jobs::AsyncValue<std::vector<std::string>> m_tables;
	uint64_t m_next = 0;
};

} // namespace

void AddInspectPanels(Workbench &bench, PanelList &out) {
	out.push_back(std::make_unique<WorldPanel>(bench));
	out.push_back(std::make_unique<FaunaPanel>(bench));
	out.push_back(std::make_unique<BlocksPanel>(bench));
	out.push_back(std::make_unique<SqlPanel>(bench));
}

} // namespace voxelia::studio
