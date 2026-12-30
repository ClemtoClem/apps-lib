// Une petite application réelle (écran simulé) pilotée uniquement par des requêtes JSON.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <filesystem>
#include <format>
#include <generator>

#include <unistd.h>

#include <dataio/base64.hpp>
#include <remote_ui/service.hpp>

namespace {

using namespace remote;
namespace fs = std::filesystem;

struct Demo : app::Application {
	std::unique_ptr<ui::Ui> ui;
	std::unique_ptr<AppService> service;
	std::string name, chosen, code;
	float volume = 0.5f;
	bool muted = false;
	int clicks = 0, doubles = 0, rebuilds = 0;
	bool dialog = false;
	std::vector<sdl3::FPoint> stroke;
	std::function<std::generator<int>(Demo &)> script;
	std::optional<std::generator<int>> running;
	std::optional<std::ranges::iterator_t<std::generator<int>>> at;
	int frames = 0;

	[[nodiscard]] ui::MenuItem Item(std::string label) {
		ui::MenuItem i;
		i.label = label;
		i.action = [this, label] { chosen = label; };
		return i;
	}

	void Build() {
		ui::MenuItem more = Item("Exporter"), off = Item("Interdit");
		more.children = {Item("PNG"), Item("SVG")};
		off.enabled = false;
		ui::WidgetBuilder rows = ui::Column().Shrink(0.f);
		for (int i = 0; i < 30; ++i)
			rows.Child(ui::Button(std::format("ligne {}", i)).Height(28.f).Shrink(0.f).OnClick([this, i] { chosen = std::format("ligne {}", i); }));
		ui::WidgetBuilder root = ui::Column().Gap(4.f).Children({
			ui::MenuBar().Id("menu").Height(26.f).Menus({{"Fichier", {Item("Ouvrir…"), more, off}}}),
			ui::Row().Gap(6.f).Height(34.f).Children({
				ui::Button("Compter").Id("count").OnClick([this] { ++clicks; }),
				ui::Button("Boîte").Id("dialog").OnClick([this] { dialog = true; Build(); }),
				ui::Button("Gris").Id("grey").Disabled(),
				ui::Checkbox("Muet").Id("mute").Bind(muted),
				ui::Slider(0.f, 1.f).Id("volume").Bind(volume).Width(120.f),
				ui::LineEdit().Id("name").Bind(name).Width(160.f),
				ui::ComboBox().Id("kind").Options({"un", "deux", "trois"}).SelectedIndex(0).Width(100.f),
				ui::Button("Menu").Id("ctx").ContextMenu({Item("Copier"), Item("Coller")}),
			}),
			ui::CodeEditor().Id("code").Bind(code).Height(80.f),
			ui::Scroll().Id("list").Height(120.f).Child(std::move(rows)),
			ui::Custom([](sdl3::Canvas &c, const sdl3::FRect &r) { c.FillRect(r, sdl3::Rgba(200, 40, 40)); }).Id("canvas").Height(100.f).CapturePointer()
				.OnMouseEvent([this](const ui::PointerEvent &e) {
					if (e.kind == ui::PointerEvent::Kind::Press || e.kind == ui::PointerEvent::Kind::Move)
						stroke.push_back(e.position);
					if (e.kind == ui::PointerEvent::Kind::Press && e.clicks == 2)
						++doubles;
				}),
		});
		ui::WidgetBuilder stack = ui::Box().Display(ui::Display::Stack).Width(ui::Length::Pct(100.f)).Height(ui::Length::Pct(100.f)).Child(std::move(root));
		if (dialog)
			stack.Child(ui::Modal().Id("alert").Child(ui::Text("Attention")).Child(ui::Button("Fermer").Id("dismiss").OnClick([this] { dialog = false; Build(); })));
		ui->Root(std::move(stack));
		++rebuilds;
	}

	bool OnInit() override {
		ui = std::make_unique<ui::Ui>(Canvas(), Events());
		Build();
		service = std::make_unique<AppService>(*this, "demo", "Test application.");
		service->Driver().AddLayer("main", [this] { return ui.get(); });
		running.emplace(script(*this));
		return true;
	}
	void OnBeforeEvents() override { service->BeforeEvents(); }
	void OnFrameDrawn() override { service->FrameDrawn(); }
	void OnUpdate(double) override {
		if (!at)
			at.emplace(running->begin());
		else
			++*at;
		if (*at == running->end() || ++frames > 4000)
			RequestQuit();
	}
	void OnRender(const sdl3::FRect &area, double) override { ui->Present(FrameSeconds(), area); }
	void OnShutdown() override {
		at.reset();
		running.reset();
		service.reset();
		ui.reset();
	}
	void TitleButtons(std::vector<ui::FrameButton> &, std::vector<ui::FrameButton> &right) override { right.push_back({.id = "help", .icon = 'h', .tooltip = "Aide"}); }
	void OnTitleButton(std::string_view id) override { chosen = std::string(id); }

	/// Dépose un appel ; `*reply` est rempli quand il est traité.
	std::shared_ptr<Json> Send(std::string_view method, Json params = nullptr) {
		auto reply = std::make_shared<Json>();
		service->Methods().Submit(MakeRequest(1, method, params), [reply](const Json &r) { *reply = r; });
		return reply;
	}
};

[[nodiscard]] std::string ErrorOf(const Json &r) { return std::string((*(*r)["error"])["message"]->AsString()); }

void RunDemo(std::function<std::generator<int>(Demo &)> script) {
	(void)SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
	Demo app;
	app.script = std::move(script);
	app::AppConfig config;
	config.title = "Essai";
	config.width = 1000;
	config.height = 600;
	config.customFrame = true;
	config.vsync = false;
	config.fixedFrameSeconds = 1.0 / 60.0;
	CHECK_EQ(app.Run(config), 0);
	CHECK(app.frames < 4000);
}

/// Dans une coroutine : note l'échec et s'arrête.
#define REQUIRE_OR_STOP(condition)                                                                                                                   \
	CHECK((condition));                                                                                                                              \
	if (!(condition))                                                                                                                                \
	co_return

/// Appelle et attend la réponse dans `name`.
#define CALL(name, ...)                                                                                                                              \
	const auto name##_ = app.Send(__VA_ARGS__);                                                                                                      \
	for (int guard = 0; !*name##_ && guard < 600; ++guard)                                                                                           \
		co_yield 0;                                                                                                                                  \
	const Json name = *name##_ ? *name##_ : Object();                                                                                                \
	(void)name

} // namespace

TEST(RemoteUi, ParsesKeys) {
	const auto is = [](std::string_view text, SDL_Keycode key, unsigned mods) {
		const auto k = ParseKeys(text);
		return k && k->first == key && unsigned(k->second) == mods;
	};
	CHECK(is("Ctrl+Shift+Z", SDLK_Z, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT));
	CHECK(is("F5", SDLK_F5, 0));
	CHECK(is("ctrl++", SDLK_PLUS, SDL_KMOD_LCTRL));
	CHECK(is("+", SDLK_PLUS, 0));
	CHECK(is("Enter", SDLK_RETURN, 0));
	CHECK(is("esc", SDLK_ESCAPE, 0));
	CHECK(!ParseKeys("Hyper+Z"));
	CHECK(!ParseKeys("Nothing"));
	CHECK(!ParseKeys(""));
}

TEST(RemoteUi, ReadsTheTree) {
	RunDemo([](Demo &app) -> std::generator<int> {
		co_yield 0;
		co_yield 0;
		CALL(tree, "ui.tree");
		const Json elements = (*(*tree)["result"])["elements"];
		const auto find = [&](std::string_view ref) {
			for (const Json &e : elements->AsArray())
				if ((*e)["ref"]->AsString() == StringView(ref.data(), ref.size()))
					return e;
			return Object();
		};
		CHECK_EQ(std::string((*find("count"))["text"]->AsString()), "Compter");
		CHECK_EQ(std::string((*find("count"))["type"]->AsString()), "button");
		CHECK((*find("grey"))["enabled"]->IsBool());
		CHECK_NEAR((*find("volume"))["value"]->AsNumber(), 0.5, 1e-6);
		CHECK_EQ((*find("kind"))["options"]->Size(), 3u);
		CHECK_EQ(std::string((*find("canvas"))["type"]->AsString()), "canvas");
		CHECK_EQ(std::string((*find("menu#title0"))["text"]->AsString()), "Fichier");
		CHECK_EQ(std::string((*find("titlebar#help"))["text"]->AsString()), "Aide");
		CHECK_EQ(std::string((*find("ctx"))["menu"]->AsString()), "right-click");
		CHECK_EQ((*find("count"))["rect"]->Size(), 4u);

		CALL(filtered, "ui.tree", Object({{"contains", "LIGNE"}, {"hidden", true}}));
		CHECK_EQ((*(*filtered)["result"])["elements"]->Size(), 30u);
		CALL(few, "ui.tree", Object({{"contains", "ligne"}, {"hidden", true}, {"limit", 5}}));
		CHECK_EQ((*(*few)["result"])["omitted"]->AsInt(), 25);
		CALL(sub, "ui.tree", Object({{"root", "list"}}));
		const size_t shown = (*(*sub)["result"])["elements"]->Size();
		CHECK(shown >= 3);
		CHECK(shown < 10);
	});
}

TEST(RemoteUi, ClicksAndRefusals) {
	RunDemo([](Demo &app) -> std::generator<int> {
		co_yield 0;
		co_yield 0;
		CALL(one, "ui.click", Object({{"target", "count"}}));
		CHECK_EQ(app.clicks, 1);
		CHECK((*(*one)["result"])["clicked"]->IsObject());
		CALL(two, "ui.click", Object({{"target", "compter"}})); // par son texte, sans la casse
		CHECK_EQ(app.clicks, 2);
		CALL(grey, "ui.click", Object({{"target", "grey"}}));
		CHECK(ErrorOf(grey).contains("disabled"));
		CALL(lost, "ui.click", Object({{"target", "conut"}}));
		CHECK(ErrorOf(lost).contains("'count'"));
		CALL(row, "ui.click", Object({{"target", "ligne 25"}})); // hors de vue : amené par défilement
		CHECK_EQ(app.chosen, "ligne 25");
		app.chosen.clear();
		CALL(all, "ui.tree", Object({{"contains", "ligne 25"}, {"hidden", true}}));
		const std::string ref((*(*(*(*all)["result"])["elements"])[size_t(0)])["ref"]->AsString());
		CALL(far, "ui.click", Object({{"target", ref}}));
		CHECK_EQ(app.chosen, "ligne 25");
		CALL(title, "ui.click", Object({{"target", "titlebar#help"}}));
		CHECK_EQ(app.chosen, "help");

		CALL(open, "ui.click", Object({{"target", "dialog"}}));
		CHECK_EQ((*(*(*open)["result"])["state"])["dialogs"]->Size(), 1u);
		CALL(covered, "ui.click", Object({{"target", "count"}}));
		CHECK(ErrorOf(covered).contains("covered by"));
		CHECK_EQ(app.clicks, 2);
		CALL(close, "ui.click", Object({{"target", "dismiss"}}));
		CHECK(!app.dialog);
		CALL(again, "ui.click", Object({{"target", "count"}}));
		CHECK_EQ(app.clicks, 3);
		CALL(point, "ui.click", Object({{"x", 5000}, {"y", 5}}));
		CHECK(ErrorOf(point).contains("outside"));
	});
}

TEST(RemoteUi, MenusAndLists) {
	RunDemo([](Demo &app) -> std::generator<int> {
		co_yield 0;
		co_yield 0;
		CALL(open, "ui.choose", Object({{"target", "menu"}, {"path", Array({"fichier", "Ouvrir"})}}));
		CHECK_EQ(app.chosen, "Ouvrir…");
		CALL(sub, "ui.choose", Object({{"target", "menu"}, {"path", Array({"Fichier", "Exporter", "SVG"})}}));
		CHECK_EQ(app.chosen, "SVG");
		CALL(off, "ui.choose", Object({{"target", "menu"}, {"path", Array({"Fichier", "Interdit"})}}));
		CHECK(ErrorOf(off).contains("disabled"));
		CHECK(!app.ui->PopupOpen());
		CALL(none, "ui.choose", Object({{"target", "menu"}, {"path", Array({"Fichier", "Fermer"})}}));
		CHECK_EQ((*(*none)["error"])["data"]->Size(), 3u);
		CHECK(!app.ui->PopupOpen());
		CALL(context, "ui.choose", Object({{"target", "ctx"}, {"path", Array({"Coller"})}}));
		CHECK_EQ(app.chosen, "Coller");
		CALL(combo, "ui.set", Object({{"target", "kind"}, {"value", "trois"}}));
		CHECK_EQ(app.ui->Find("kind").Peek()->selectedIndex, 2);
		CALL(rank, "ui.set", Object({{"target", "kind"}, {"value", 1}}));
		CHECK_EQ(app.ui->Find("kind").Peek()->selectedIndex, 1);
	});
}

TEST(RemoteUi, ValuesAndText) {
	RunDemo([](Demo &app) -> std::generator<int> {
		co_yield 0;
		co_yield 0;
		CALL(volume, "ui.set", Object({{"target", "volume"}, {"value", 0.25}}));
		CHECK_NEAR(app.volume, 0.25f, 1e-6f);
		CHECK_NEAR(app.ui->Find("volume").Peek()->value, 0.25f, 1e-6f);
		CALL(mute, "ui.set", Object({{"target", "mute"}, {"value", true}}));
		CHECK(app.muted);
		CALL(same, "ui.set", Object({{"target", "mute"}, {"value", true}}));
		CHECK(app.muted);
		CALL(wrong, "ui.set", Object({{"target", "volume"}, {"value", "fort"}}));
		CHECK(ErrorOf(wrong).contains("a number between"));
		CALL(name, "ui.type", Object({{"target", "name"}, {"text", "Été 日本"}}));
		CHECK_EQ(app.name, "Été 日本");
		CHECK_EQ(std::string((*(*(*name)["result"])["state"])["focus"]->AsString()), "name");
		CALL(replace, "ui.set", Object({{"target", "name"}, {"value", "aa"}}));
		CHECK_EQ(app.name, "aa");
		CALL(more, "ui.type", Object({{"text", "a"}}));
		CALL(more2, "ui.type", Object({{"text", "a"}}));
		CHECK_EQ(app.name, "aaaa");
		CALL(keys, "ui.key", Object({{"keys", Array({"Backspace", "Home", "Delete"})}}));
		CHECK_EQ(app.name, "aa");
		CALL(empty, "ui.set", Object({{"target", "name"}, {"value", ""}}));
		CHECK_EQ(app.name, "");
		CALL(code, "ui.set", Object({{"target", "code"}, {"value", "if (a) {\n\tb();\n}\n"}}));
		CHECK_EQ(app.code, "if (a) {\n\tb();\n}\n");
		CHECK(!app.Events().Ctrl());
	});
}

TEST(RemoteUi, CanvasGestures) {
	RunDemo([](Demo &app) -> std::generator<int> {
		co_yield 0;
		co_yield 0;
		const sdl3::FRect r = app.ui->Find("canvas").Peek()->bounds;
		CALL(drag, "ui.drag", Object({{"target", "canvas"}, {"points", Array({Array({10, 10}), Array({60, 40}), Array({110, 10})})}, {"frames", 20}}));
		REQUIRE_OR_STOP(!app.stroke.empty());
		CHECK_NEAR(app.stroke.front().x, r.x + 10.f, 1.f);
		CHECK_NEAR(app.stroke.back().x, r.x + 110.f, 1.f);
		CHECK_NEAR(app.stroke.back().y, r.y + 10.f, 1.f);
		CALL(first, "ui.click", Object({{"target", "canvas"}, {"at", Array({30, 30})}}));
		CALL(second, "ui.click", Object({{"target", "canvas"}, {"at", Array({30, 30})}}));
		CHECK_EQ(app.doubles, 0); // deux appels ne font pas un double-clic
		CALL(twice, "ui.click", Object({{"target", "canvas"}, {"at", Array({30, 30})}, {"count", 2}}));
		CHECK_EQ(app.doubles, 1);
		CALL(outside, "ui.click", Object({{"target", "canvas"}, {"at", Array({30, 900})}}));
		CHECK(ErrorOf(outside).contains("outside the visible part"));
		CALL(scroll, "ui.scroll", Object({{"target", "list"}, {"dy", 3}}));
		CHECK(app.ui->Find("list").Peek()->scroll.y > 100.f);
	});
}

TEST(RemoteUi, Screenshots) {
	RunDemo([](Demo &app) -> std::generator<int> {
		co_yield 0;
		co_yield 0;
		CALL(whole, "ui.screenshot");
		const Json image = (*whole)["result"];
		CHECK_EQ((*image)["width"]->AsInt(), 1000);
		CHECK_EQ((*image)["height"]->AsInt(), 600);
		const auto png = dataio::Base64Decode(std::string((*image)["data"]->AsString()));
		REQUIRE_OR_STOP(png && png->size() > 100);
		CHECK(((*png)[1] == 'P' && (*png)[2] == 'N'));
		const fs::path file = fs::temp_directory_path() / std::format("remote-ui-{}.png", ::getpid());
		CALL(part, "ui.screenshot", Object({{"target", "canvas"}, {"path", file.string()}, {"max_size", 500}}));
		const auto loaded = sdl3::Surface::LoadPng(String(file.string()));
		REQUIRE_OR_STOP(loaded.IsOk());
		CHECK_EQ(loaded.Value().GetWidth(), 500);
		const std::vector<uint8_t> rgba = loaded.Value().ToRgba8();
		CHECK(rgba[0] > 180);
		CHECK(rgba[1] < 80);
		CALL(refused, "ui.screenshot", Object({{"path", file.string()}}));
		CHECK(ErrorOf(refused).contains("already exists"));
		CALL(relative, "ui.screenshot", Object({{"path", "x.png"}}));
		CHECK(ErrorOf(relative).contains("absolute"));
		fs::remove(file);
		CALL(waited, "ui.wait", Object({{"text", "jamais"}, {"seconds", 0.2}}));
		CHECK_EQ((*(*waited)["error"])["code"]->AsInt(), -32003);
		CALL(present, "ui.wait", Object({{"target", "count"}}));
		CHECK((*(*present)["result"])["found"]->AsBool());
	});
}
