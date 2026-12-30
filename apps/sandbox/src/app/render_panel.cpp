// Rendu d'image : réglages, calcul (temps réel ou lancer de rayons), image obtenue.
#include <algorithm>
#include <cmath>
#include <format>

#include <sdl3/io/dialog.hpp>
#include <sdl3/io/filesystem.hpp>

#include "sandbox/render/scene_view.hpp"
#include "ui_kit.hpp"

namespace sandbox {

namespace {

constexpr double kRefresh = 0.25; ///< secondes entre deux reprises de l'image en cours

struct SizePreset {
	std::string_view title;
	int width, height;
};
constexpr SizePreset kSizes[] = {{"HD 1280 × 720", 1280, 720}, {"Full HD 1920 × 1080", 1920, 1080}, {"QHD 2560 × 1440", 2560, 1440}, {"4K 3840 × 2160", 3840, 2160}, {"1:1 1080 × 1080", 1080, 1080}, {"4:5 1080 × 1350", 1080, 1350}, {"9:16 1080 × 1920", 1080, 1920}};

} // namespace

// ── Réglages ────────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildRenderPanel() {
	constexpr std::string_view kUndo = "sandbox.render.settings";
	const auto change = [this](bool merge, const std::function<void(RenderSettings &)> &edit) {
		m_editor.Change(String(kUndo), merge);
		RenderSettings &r = m_editor.Doc().Render();
		edit(r);
		r = r.Clamped();
		m_editor.Doc().Touch();
	};
	const auto number = [&](std::string_view label, int RenderSettings::*field, float lo, float hi, float step, std::string_view suffix = {}) {
		return ui::PropertyRow(ui::Tr(label), ui::SpinBox(lo, hi, step).ShowValue(0, suffix).Width(kControlWidth).Height(26.f).BindValue([this, field] { return float(m_editor.Doc().Render().*field); }, [change, field](float v) {
			change(true, [&](RenderSettings &r) { r.*field = int(std::lround(v)); });
		}));
	};
	const auto flag = [&](std::string_view label, bool RenderSettings::*field) { return SwitchOf(ui::Tr(label), std::string(kUndo), [this, field] { return &(m_editor.Doc().Render().*field); }); };
	const bool traced = m_editor.Doc().Render().engine == RenderEngine::PathTrace;
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(Card("card.render", "sandbox.rendering", MI::CAMERA, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(7.f);
		col.Child(ui::Segments("render.engine", {{std::string(ui::Tr("sandbox.engine.raster")), Ico(MI::SPEED), std::string(ui::Tr("sandbox.engine.raster.help"))}, {std::string(ui::Tr("sandbox.engine.pathtrace")), Ico(MI::AUTO_AWESOME), std::string(ui::Tr("sandbox.engine.pathtrace.help"))}}, traced ? 1 : 0,
							   [change](int i) { change(false, [i](RenderSettings &r) { r.engine = i ? RenderEngine::PathTrace : RenderEngine::Raster; }); }));
		if (traced) {
			col.Child(number("sandbox.samples", &RenderSettings::samples, 1.f, 4096.f, 16.f));
			col.Child(number("sandbox.bounces", &RenderSettings::bounces, 0.f, 32.f, 1.f));
			col.Child(ui::PropertyRow(ui::Tr("sandbox.aperture"), ui::Slider(0.f, 100.f).Step(0.5f).ShowValue(1, " mm").Width(kControlWidth).BindValue([this] { return m_editor.Doc().Render().aperture * 1000.f; }, [change](float v) {
				change(true, [v](RenderSettings &r) { r.aperture = v / 1000.f; });
			})).Tooltip(ui::Tr("sandbox.aperture.help")));
			col.Child(flag("sandbox.transparent.background", &RenderSettings::transparent));
		} else {
			col.Child(number("sandbox.supersampling", &RenderSettings::supersampling, 1.f, 4.f, 1.f, " ×"));
			col.Child(flag("sandbox.shadows", &RenderSettings::shadows));
			col.Child(flag("sandbox.edges", &RenderSettings::edges));
		}
		if (Rendering())
			return col.Child(ui::Button(ui::Tr("sandbox.render.stop")).Id("render.stop").Icon(Ico(MI::STOP)).Class("danger").Height(32.f).OnClick([this] { StopRender(); }));
		return col.Child(ui::Button(ui::Tr("sandbox.render.start")).Id("render.start").Icon(Ico(MI::PLAY_ARROW)).Class("primary").Height(32.f).Tooltip(CommandTip("render.start")).OnClick([this] { StartRender(); }));
	}));
	page.Child(Card("card.output", "sandbox.output", MI::IMAGE, [&] {
		std::vector<ui::MenuItem> sizes;
		for (const SizePreset &p : kSizes)
			sizes.push_back(Action(p.title, [change, p] {
				change(false, [p](RenderSettings &r) {
					r.width = p.width;
					r.height = p.height;
				});
			}));
		sizes.push_back(Separation());
		sizes.push_back(Action("sandbox.size.of.view", [this, change] {
			change(false, [this](RenderSettings &r) { r.width = int(std::lround(float(r.height) * std::max(0.1f, m_viewport.Aspect()))); });
		}));
		return ui::Column().Gap(6.f).Children({
			number("sandbox.width", &RenderSettings::width, 16.f, 8192.f, 16.f, " px"),
			number("sandbox.height", &RenderSettings::height, 16.f, 8192.f, 16.f, " px"),
			ui::Button(ui::Tr("sandbox.format")).Id("render.format").Icon(Ico(MI::ASPECT_RATIO)).Class("small").DropMenu(std::move(sizes)),
			Hint(ui::Tr("sandbox.render.camera.help")),
		});
	}));
	page.Child(Card("card.render.light", "sandbox.environment", MI::WB_SUNNY, [&] {
		const auto value = [&](std::string_view label, float EnvironmentSettings::*field, float lo, float hi, std::string_view suffix = {}) {
			return SliderOf(ui::Tr(label), "sandbox.environment", [this, field] { return &(m_editor.Doc().Environment().*field); }, lo, hi, 2, suffix);
		};
		std::vector<ui::MenuItem> ambiences;
		for (const auto &[name, preset] : EnvironmentPresets())
			ambiences.push_back(Action(name, [this, preset] {
				m_editor.Change("sandbox.environment", false);
				m_editor.Doc().Environment() = preset;
				m_editor.Doc().Touch();
			}));
		return ui::Column().Gap(6.f).Children({
			value("sandbox.time.of.day", &EnvironmentSettings::sunHour, 5.f, 21.f, " h"),
			value("sandbox.sun", &EnvironmentSettings::sunIntensity, 0.f, 5.f),
			value("sandbox.sky.light", &EnvironmentSettings::ambient, 0.f, 2.f),
			value("sandbox.exposure", &EnvironmentSettings::exposure, 0.2f, 3.f),
			ui::Button(ui::Tr("sandbox.ambiences")).Id("render.ambience").Icon(Ico(MI::AUTO_AWESOME)).Class("small").DropMenu(std::move(ambiences)),
		});
	}));
	return page;
}

// ── Image ───────────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildImagePanel() {
	ui::WidgetBuilder bar = PanelBar().Children({
		CommandButton("render.start"),
		CommandButton("render.stop"),
		CommandButton("render.save"),
		BarLine(),
		ui::ProgressBar().Id("image.progress").Width(150.f).Height(6.f).Shrink(0.f).BindShown([this] { return m_tracer.Running(); }).BindValue([this] { return float(m_tracer.Samples()) / float(std::max(1, m_tracer.Target())); }),
		ui::Text("").Id("image.info").BindText([this] { return m_pictureInfo; }).Class("muted").FontSize(12.f).Ellipsis().Grow().MinWidth(0.f),
		ui::ToolButton(Ico(MI::TUNE)).Id("image.settings").Width(30.f).Height(30.f).Shrink(0.f).Tooltip(ui::Tr("sandbox.render.settings")).OnClick([this] { m_later.push_back([this] { ShowPanel("render"); }); }),
	});
	ui::WidgetBuilder root = ui::Column().Grow().MinHeight(0.f).Child(std::move(bar));
	if (m_picture.Empty() && !Rendering())
		return root.Child(ui::Column().Grow().Justify(ui::Justify::Center).Gap(12.f).Children({
			ui::EmptyState(Ico(MI::IMAGE), ui::Tr("sandbox.image.empty"), ui::Tr("sandbox.image.empty.help")),
			ui::Button(ui::Tr("sandbox.render.start")).Icon(Ico(MI::CAMERA)).Class("primary").Height(32.f).AlignSelf(ui::Align::Center).OnClick([this] { StartRender(); }),
		}));
	return root.Child(ui::Custom([this](sdl3::Canvas &, const sdl3::FRect &area) { DrawPicture(area); }).Id("image.canvas").Grow());
}

void SandboxApp::DrawPicture(const sdl3::FRect &area) {
	sdl3::Canvas &c = Canvas();
	c.PushClip(area);
	c.FillRect(area, sdl3::Rgba(18, 19, 23));
	if (m_picture.Empty()) {
		c.TextCentered(area, ui::Tr("sandbox.rendering.in.progress"), m_ui->GetTheme().textDim, 13.f);
		c.PopClip();
		return;
	}
	if (std::exchange(m_pictureDirty, false)) {
		m_pictureTexture.reset();
		if (auto surface = sdl3::Surface::FromRgba8(m_picture.rgba, m_picture.width, m_picture.height); surface.IsOk())
			if (auto texture = sdl3::Texture::CreateFromSurface(Renderer(), surface.Value()); texture.IsOk())
				m_pictureTexture.emplace(std::move(texture.Value()));
	}
	const float scale = std::min({(area.w - 24.f) / float(m_picture.width), (area.h - 24.f) / float(m_picture.height), 1.f / Canvas().Scale()});
	if (scale > 0.f && m_pictureTexture) {
		const float w = float(m_picture.width) * scale, h = float(m_picture.height) * scale;
		const sdl3::FRect r{std::round(area.x + (area.w - w) * 0.5f), std::round(area.y + (area.h - h) * 0.5f), w, h};
		if (m_rendered.transparent) { // damier sous les pixels transparents
			c.FillRect(r, sdl3::Rgba(70, 72, 78));
			for (int y = 0; float(y) * 12.f < h; ++y)
				for (int x = y % 2; float(x) * 12.f < w; x += 2)
					c.FillRect({r.x + float(x) * 12.f, r.y + float(y) * 12.f, std::min(12.f, w - float(x) * 12.f), std::min(12.f, h - float(y) * 12.f)}, sdl3::Rgba(96, 98, 104));
		}
		c.Image(*m_pictureTexture, r);
	}
	c.PopClip();
}

// ── Calcul ──────────────────────────────────────────────────────────────────

void SandboxApp::StartRender(std::optional<RenderSettings> given) {
	if (Rendering() || m_game || m_home)
		return;
	const RenderSettings settings = m_rendered = given.value_or(m_editor.Doc().Render()).Clamped();
	m_renderError.clear();
	m_pictureInfo = std::string(ui::Tr("sandbox.rendering.in.progress"));
	ShowPanel("image");
	if (settings.engine == RenderEngine::Raster) {
		m_rasterPending = true; // au prochain passage hors écran
		return;
	}
	m_editor.Doc().RefreshModifiers();
	m_tracer.Start(m_editor.Doc(), MaterialFolder(m_path), m_editor.camera.Camera(), settings);
	m_traceShown = false;
	m_pictureTime = 0.0;
	for (const String &w : m_tracer.Warnings())
		Log({.text = w, .error = true});
}

void SandboxApp::StopRender() {
	m_rasterPending = false;
	m_tracer.Stop();
}

void SandboxApp::RenderRaster() {
	if (!std::exchange(m_rasterPending, false))
		return;
	const uint64_t start = SDL_GetTicksNS();
	auto picture = m_viewport.RenderImage(m_editor.Doc(), m_editor.camera.Camera(), m_rendered);
	if (picture.IsError()) {
		m_pictureInfo = m_renderError = Shown(picture.Error());
		Say(picture.Error(), Tone::Danger, 6.f);
		return;
	}
	m_picture = std::move(picture.Value());
	m_pictureDirty = true;
	m_pictureInfo = ui::TrF("sandbox.render.done", m_picture.width, m_picture.height, std::format("{:.1f}", double(SDL_GetTicksNS() - start) * 1e-9));
}

void SandboxApp::UpdateRender() {
	if (m_traceShown || m_tracer.Target() == 0)
		return;
	const bool running = m_tracer.Running();
	const double now = double(SDL_GetTicksNS()) * 1e-9;
	if (running && now - m_pictureTime < kRefresh)
		return;
	m_pictureTime = now;
	if (m_tracer.Latest(m_picture, m_pictureVersion))
		m_pictureDirty = true;
	const std::string seconds = std::format("{:.1f}", m_tracer.Seconds());
	m_pictureInfo = running ? ui::TrF("sandbox.render.progress", m_tracer.Samples(), m_tracer.Target(), seconds) : ui::TrF("sandbox.render.traced", m_picture.width, m_picture.height, m_tracer.Samples(), seconds);
	if (!running) {
		m_traceShown = true;
		if (m_tracer.Samples() == m_tracer.Target())
			Say("sandbox.render.finished", Tone::Success);
	}
}

void SandboxApp::SavePictureDialog() {
	if (m_picture.Empty())
		return;
	const std::filesystem::path name = m_path.empty() ? std::filesystem::path("image") : std::filesystem::path(m_path).stem();
	sdl3::dialog::ShowSaveFile(Answer(4), Window(), {{"PNG", "png"}, {"JPEG", "jpg"}, {"WebP", "webp"}}, String((std::filesystem::path(sdl3::filesystem::AppDataDir("sandbox").c_str()) / name).string() + ".png"));
}

} // namespace sandbox
