// Inspection de l'interface (ui/inspect.hpp) : chaque partie annoncée est cliquée là où elle se dit
// être, et c'est bien elle qui répond.
#include <cpp-maker/test.hpp>

#include "ui_fixture.hpp"

using uitest::Fixture;

namespace {

struct Bench {
	Fixture f;
	ui::Ui ui{f.canvas, f.events};

	void Frame() {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, uitest::kW, uitest::kH});
		f.canvas.End();
	}
	void Mount(ui::WidgetBuilder root) {
		ui.Root(std::move(root));
		Frame();
		Frame();
	}
	void Click(const sdl3::FRect &r) {
		const float x = r.x + r.w * 0.5f, y = r.y + r.h * 0.5f;
		uitest::Motion(f, x, y);
		Frame();
		uitest::Mouse(f, x, y, SDL_BUTTON_LEFT, true);
		Frame();
		uitest::Mouse(f, x, y, SDL_BUTTON_LEFT, false);
		Frame();
		f.events.Poll();
		Frame();
	}
	[[nodiscard]] ui::Node &Node(std::string_view id) { return *ui.Find(id).Get(); }
	[[nodiscard]] std::vector<ui::WidgetPart> Parts(std::string_view id) { return ui.Parts(Node(id)); }
};

[[nodiscard]] const ui::WidgetPart *Named(const std::vector<ui::WidgetPart> &parts, std::string_view text) {
	for (const ui::WidgetPart &p : parts)
		if (p.text == text)
			return &p;
	return nullptr;
}

[[nodiscard]] ui::TableModel Rows(size_t count) {
	ui::TableModel m;
	m.rowCount = [count] { return count; };
	m.columnCount = [] { return size_t(2); };
	m.text = [](size_t r, size_t c) { return c == 0 ? std::format("ligne {}", r) : std::format("{}", 100 - r); };
	return m;
}

} // namespace

TEST(Inspect, MenuItemsAreWhereTheySay) {
	Bench b;
	if (!b.f.ok)
		SKIP("polices absentes");
	std::string chosen;
	const auto item = [&](std::string name) {
		ui::MenuItem i;
		i.label = name;
		i.action = [&chosen, name] { chosen = name; };
		return i;
	};
	ui::MenuItem line, more = item("Exporter"), off = item("Grisé");
	line.separator = true;
	off.enabled = false;
	more.children = {item("PNG"), item("SVG")};
	b.Mount(ui::Column().Children({
		ui::MenuBar().Id("menu").Menus({{"Fichier", {item("Ouvrir"), line, off, more}}, {"Édition", {item("Copier")}}}),
		ui::Button("fond").Id("back"),
	}));
	auto titles = b.Parts("menu");
	REQUIRE(titles.size() == 2);
	CHECK(b.ui.PopupParts().empty());
	b.Click(titles[1].bounds);
	CHECK(b.Parts("menu")[1].expanded);
	const ui::WidgetPart *copy = nullptr;
	auto items = b.ui.PopupParts();
	copy = Named(items, "Copier");
	REQUIRE(copy != nullptr);
	b.Click(copy->bounds);
	CHECK_EQ(chosen, "Copier");
	CHECK(b.ui.PopupOwner() == nullptr);

	b.Click(titles[0].bounds);
	items = b.ui.PopupParts();
	CHECK_EQ(items.size(), 3u); // sans le séparateur
	CHECK(!Named(items, "Grisé")->enabled);
	CHECK(Named(items, "Exporter")->expandable);
	b.Click(Named(items, "Exporter")->bounds);
	items = b.ui.PopupParts();
	REQUIRE(Named(items, "SVG") != nullptr);
	CHECK_EQ(Named(items, "SVG")->parent, 3);
	b.Click(Named(items, "SVG")->bounds);
	CHECK_EQ(chosen, "SVG");
}

TEST(Inspect, TabsAndRowsRevealed) {
	Bench b;
	if (!b.f.ok)
		SKIP("polices absentes");
	std::vector<std::string> tabs;
	for (int i = 0; i < 20; ++i)
		tabs.push_back(std::format("onglet numéro {}", i));
	b.Mount(ui::Column().Children({
		ui::TabBar().Id("tabs").Tabs(tabs).Height(28.f),
		ui::ListView().Id("list").Model(Rows(200)).Height(200.f),
		ui::TableView().Id("table").Model(Rows(80)).Headers({"Nom", "Valeur"}).Height(200.f),
	}));
	auto parts = b.Parts("tabs");
	REQUIRE(parts.size() == 20);
	CHECK(!parts[17].shown);
	CHECK(b.ui.Reveal(b.Node("tabs"), &parts[17]));
	b.Frame();
	parts = b.Parts("tabs");
	CHECK(parts[17].shown);
	b.Click(parts[17].bounds);
	CHECK_EQ(b.Node("tabs").selectedIndex, 17);

	parts = b.Parts("list");
	REQUIRE(parts.size() == 200);
	CHECK(!parts[150].shown);
	CHECK(b.ui.Reveal(b.Node("list"), &parts[150]));
	b.Frame();
	b.Click(b.Parts("list")[150].bounds);
	CHECK_EQ(b.Node("list").selectedIndex, 150);
	CHECK(b.Parts("list")[150].selected);
	CHECK_EQ(b.ui.Parts(b.Node("list"), 10, 5).size(), 5u);
	CHECK_EQ(b.ui.Parts(b.Node("list"), 198, 5).size(), 2u);
	CHECK(b.ui.Parts(b.Node("list"), 500, 5).empty());

	// Tableau trié par la seconde colonne : les lignes suivent l'ordre affiché.
	parts = b.Parts("table");
	REQUIRE(parts.size() == 82);
	CHECK((parts[1].kind == ui::WidgetPart::Kind::Header));
	b.Click(parts[1].bounds);
	parts = b.Parts("table");
	CHECK_EQ(parts[2].text, "ligne 79 | 21");
	b.Click(parts[3].bounds);
	CHECK_EQ(b.Node("table").selectedIndex, 78);
}

TEST(Inspect, TreeComboAndWindow) {
	Bench b;
	if (!b.f.ok)
		SKIP("polices absentes");
	ui::TreeItem root{"/", "racine", 0, {}, true, {{"/a", "feuille", 0, {}, false, {}}}};
	std::vector<std::string> options;
	for (int i = 0; i < 40; ++i)
		options.push_back(std::format("choix {}", i));
	b.Mount(ui::Column().Children({
		ui::TreeView().Id("tree").Nodes({root}).Expanded({"/"}).Height(120.f),
		ui::ComboBox().Id("combo").Options(options).Width(200.f).Height(28.f),
	}));
	auto rows = b.Parts("tree");
	REQUIRE(rows.size() == 2);
	CHECK(rows[0].expanded);
	CHECK_EQ(rows[1].depth, 1);
	b.Click(rows[1].bounds);
	CHECK_EQ(b.Node("tree").modelView.selectedId, "/a");

	b.Click(b.Node("combo").bounds);
	auto choices = b.ui.PopupParts();
	REQUIRE(choices.size() == 40);
	CHECK(!choices[35].shown);
	CHECK(b.ui.Reveal(b.Node("combo"), &choices[35]));
	b.Frame();
	b.Click(b.ui.PopupParts()[35].bounds);
	CHECK_EQ(b.Node("combo").selectedIndex, 35);
}

TEST(Inspect, VisibleBoundsFollowScrollAndTabs) {
	Bench b;
	if (!b.f.ok)
		SKIP("polices absentes");
	ui::WidgetBuilder column = ui::Column().Shrink(0.f);
	for (int i = 0; i < 40; ++i)
		column.Child(ui::Button(std::format("b{}", i)).Id(std::format("b{}", i)).Height(30.f).Shrink(0.f));
	b.Mount(ui::TabWidget().Id("pages").Tabs({"un", "deux"}).SelectedIndex(0).Children({ui::Scroll().Id("scroll").Height(300.f).Child(std::move(column)), ui::Button("autre").Id("other")}));
	CHECK(b.ui.VisibleBounds(b.Node("b0")).h > 20.f);
	CHECK(b.ui.VisibleBounds(b.Node("b35")).h <= 0.f);
	CHECK(b.ui.VisibleBounds(b.Node("other")).h <= 0.f);
	CHECK(b.ui.Reveal(b.Node("b35")));
	b.Frame();
	b.Frame();
	const sdl3::FRect r = b.ui.VisibleBounds(b.Node("b35"));
	CHECK(r.h > 20.f);
	CHECK(b.ui.NodeAt(r.x + 5.f, r.y + 5.f) == &b.Node("b35"));
	CHECK(!b.ui.Reveal(b.Node("b35"))); // déjà visible
	CHECK(b.ui.NodeAt(-5.f, -5.f) == nullptr);
}
