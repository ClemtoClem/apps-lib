// Smoke test Android : graphics.app + graphics.ui + ui::Viewport + thème casual.
// Compilé en module partagé (libui_smoke.so), renommé libmain.so par package.sh.
#include <format>
#include <memory>

#include <SDL3/SDL_main.h>

#include <app/app.hpp>
#include <ui/builder.hpp>
#include <ui/responsive.hpp>
#include <ui/retained.hpp>

namespace {

class Smoke final : public app::Application {
protected:
	bool OnInit() override {
		m_ui = std::make_unique<ui::Ui>(Canvas(), Events());
		m_ui->Root(ui::Box().Children({
			ui::Column()
				.Class("panel")
				.Position(ui::Position::Absolute)
				.Anchor(ui::Anchor::Center)
				.Width(330.f)
				.Gap(14.f)
				.Padding(22.f)
				.Children({
					ui::Text("Android UI OK").FontSize(26.f).Bold(),
					ui::Text("graphics.app + graphics.ui").Class("muted"),
					ui::Separator(),
					ui::Button("Toucher").Class("primary").OnClick([this] { ++m_count; }),
					ui::Text("Aucun toucher").Ref(m_status),
				}),
		}));
		return true;
	}

	void OnUpdate(double) override {
		if (Events().KeyScan(SDL_SCANCODE_ESCAPE).IsJustPressed())
			RequestQuit();
	}

	void OnRender(const sdl3::FRect &area, double) override {
		sdl3::FRect safe = area;
		if (const auto s = Window().SafeArea())
			safe = {static_cast<float>(s->x), static_cast<float>(s->y), static_cast<float>(s->w), static_cast<float>(s->h)};
		const ui::Viewport vp = ui::MakeViewport(area.w, area.h, Window().DisplayScale(), safe);
		const char *breakpoint = vp.IsCompact() ? "compact" : vp.IsExpanded() ? "large" : "medium";
		m_status.SetText(std::format("{} toucher(s) · {:.0f}×{:.0f} · {} · DPI {:.2f}", m_count, vp.width, vp.height, breakpoint,
									 vp.dpiScale));
		m_ui->Present(FrameSeconds(), area);
	}

private:
	std::unique_ptr<ui::Ui> m_ui;
	ui::Widget m_status;
	int m_count = 0;
};

} // namespace

int main(int argc, char **argv) {
	app::AppConfig config;
	config.title = "apps-lib UI smoke";
	config.width = 720;
	config.height = 1280;
	config.theme = app::CasualTheme();
	config.ParseArgs(argc, argv);
	return Smoke().Run(config);
}
