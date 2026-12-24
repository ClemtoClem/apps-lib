// Module `gui` : fenêtre (graphics.app), widgets (ui::ScriptUi, module `ui`) et dessin 2D.
//
//   const gui = import "gui"
//   gui.run({title: "Compteur", width: 480, height: 320}, fn() {
//       let n = 0
//       let label = ui.label("0", {anchor: "center", font_size: 32})
//       ui.button("+1", fn(b) { n += 1 ; label.text = str(n) }, {anchor: "bottom", offset: [0, -40]})
//   }, fn(dt) { … }, fn(c) { c.circle(240, 120, 30, "#e07a5f") })
#include <app/application.hpp>
#include <sdl3/input/input.hpp>
#include <ui/retained.hpp>
#include <ui/script_ui.hpp>

#include "internal.hpp"

namespace stdlib {

namespace {

sdl3::Color ToSdl(math::Color c) { return sdl3::Color{c.r, c.g, c.b, c.a}; }

/// Canvas exposé au script pendant `draw` (pointeur valide le temps de l'appel).
struct CanvasRef {
	sdl3::Canvas *canvas = nullptr;
	float width = 0, height = 0;
};

class GuiApp final : public app::Application {
public:
	GuiApp(script::Interpreter &vm, Value setup, Value update, Value draw, std::shared_ptr<NativeClass<CanvasRef>> canvasClass)
		: m_vm(vm), m_setup(std::move(setup)), m_update(std::move(update)), m_draw(std::move(draw)), m_canvasClass(std::move(canvasClass)) {}

	[[nodiscard]] const std::string &Error() const noexcept { return m_error; }
	[[nodiscard]] const std::vector<std::string> &Warnings() const noexcept { return m_warnings; }

	bool OnInit() override {
		m_ui = std::make_unique<ui::Ui>(Canvas(), Events());
		m_scriptUi = std::make_unique<ui::ScriptUi>(m_vm, *m_ui, "ui");
		m_canvasState = std::make_shared<CanvasRef>();
		m_canvasValue = m_canvasClass->Wrap(m_canvasState);
		if (m_setup.IsCallable())
			Invoke(m_setup, {});
		return m_error.empty();
	}

	void OnUpdate(double frameSeconds) override {
		if (m_update.IsCallable()) {
			const Value dt[] = {Value(frameSeconds)};
			Invoke(m_update, dt);
		}
	}

	void OnRender(const sdl3::FRect &area, double) override {
		Canvas().FillRect(area, sdl3::Color{24, 26, 32, 255});
		if (m_draw.IsCallable()) {
			m_canvasState->canvas = &Canvas();
			m_canvasState->width = area.w;
			m_canvasState->height = area.h;
			const Value c[] = {m_canvasValue};
			Invoke(m_draw, c);
			m_canvasState->canvas = nullptr;
		}
		m_scriptUi->Sync();
		m_ui->Present(FrameSeconds(), area);
		m_scriptUi->Collect();
		for (std::string &e : m_scriptUi->Errors())
			m_warnings.push_back(std::move(e));
		m_scriptUi->Errors().clear();
	}

	void OnShutdown() override {
		m_scriptUi.reset();
		m_ui.reset();
	}

private:
	void Invoke(const Value &fn, std::span<const Value> args) {
		if (!m_error.empty())
			return;
		auto r = m_vm.Call(fn, args);
		if (!r) {
			m_error = r.Error().Format();
			RequestQuit();
		}
	}

	script::Interpreter &m_vm;
	Value m_setup, m_update, m_draw;
	std::shared_ptr<NativeClass<CanvasRef>> m_canvasClass;
	std::shared_ptr<CanvasRef> m_canvasState;
	Value m_canvasValue;
	std::unique_ptr<ui::Ui> m_ui;
	std::unique_ptr<ui::ScriptUi> m_scriptUi;
	std::string m_error;
	std::vector<std::string> m_warnings;
};

Result<sdl3::Canvas *, std::string> Drawing(CanvasRef &c) {
	if (!c.canvas)
		return Err(std::string("canvas utilisable seulement pendant la fonction de dessin"));
	return Ok(c.canvas);
}

} // namespace

void RegisterGui(Registrar &vm, const std::shared_ptr<Session> &session) {
	vm.RegisterNativeModule("gui", [session](script::Interpreter &) {
		auto canvas = std::make_shared<NativeClass<CanvasRef>>("Canvas");
		canvas->Method("width", [](CanvasRef &c) { return static_cast<double>(c.width); })
			.Method("height", [](CanvasRef &c) { return static_cast<double>(c.height); })
			.Method("clear", [](CanvasRef &c, Value color) -> Result<Value, std::string> {
				auto cv = Drawing(c);
				if (!cv)
					return Err(cv.Error());
				cv.Value()->FillRect({0, 0, c.width, c.height}, ToSdl(ColorOf(color)));
				return Ok(Value());
			})
			.Method("rect", [](CanvasRef &c, double x, double y, double w, double h, Value color, std::optional<double> stroke) -> Result<Value, std::string> {
				auto cv = Drawing(c);
				if (!cv)
					return Err(cv.Error());
				const sdl3::FRect r{static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h)};
				if (stroke)
					cv.Value()->StrokeRect(r, ToSdl(ColorOf(color)), static_cast<float>(*stroke));
				else
					cv.Value()->FillRect(r, ToSdl(ColorOf(color)));
				return Ok(Value());
			})
			.Method("round_rect", [](CanvasRef &c, double x, double y, double w, double h, double radius, Value color) -> Result<Value, std::string> {
				auto cv = Drawing(c);
				if (!cv)
					return Err(cv.Error());
				cv.Value()->FillRoundRect({static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h)}, static_cast<float>(radius),
										  ToSdl(ColorOf(color)));
				return Ok(Value());
			})
			.Method("circle", [](CanvasRef &c, double x, double y, double r, Value color) -> Result<Value, std::string> {
				auto cv = Drawing(c);
				if (!cv)
					return Err(cv.Error());
				cv.Value()->FillCircle(static_cast<float>(x), static_cast<float>(y), static_cast<float>(r), ToSdl(ColorOf(color)));
				return Ok(Value());
			})
			.Method("line", [](CanvasRef &c, double x0, double y0, double x1, double y1, Value color, std::optional<double> width) -> Result<Value, std::string> {
				auto cv = Drawing(c);
				if (!cv)
					return Err(cv.Error());
				cv.Value()->Line(static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1), static_cast<float>(y1), ToSdl(ColorOf(color)),
								 static_cast<float>(width.value_or(1.0)));
				return Ok(Value());
			})
			.Method("text", [](CanvasRef &c, double x, double y, Value text, Value color, std::optional<double> size) -> Result<Value, std::string> {
				auto cv = Drawing(c);
				if (!cv)
					return Err(cv.Error());
				const float w = cv.Value()->Text(static_cast<float>(x), static_cast<float>(y), text.ToString(), ToSdl(ColorOf(color, {230, 230, 230, 255})),
												 static_cast<float>(size.value_or(16.0)));
				return Ok(Value(static_cast<double>(w)));
			})
			.Method("measure", [](CanvasRef &c, Value text, std::optional<double> size) -> Result<Value, std::string> {
				auto cv = Drawing(c);
				if (!cv)
					return Err(cv.Error());
				return Ok(Value(static_cast<double>(cv.Value()->MeasureText(text.ToString(), static_cast<float>(size.value_or(16.0))))));
			});

		return Table("gui")
			// gui.run(options, setup [, update(dt), draw(canvas)]) : ouvre la fenêtre et tourne
			// jusqu'à sa fermeture. Options : title, width, height, resizable, vsync, frames
			// (arrêt après N images), screenshot (capture PNG de la dernière image).
			.Raw("run", [session, canvas](script::Interpreter &interp, Args a) -> R {
				if (!session->options.gui)
					return Err(std::string("interface graphique désactivée pour cette session"));
				const Value &opt = Arg(a, 0);
				app::AppConfig config;
				if (opt.IsMap()) {
					if (const Value t = opt.Get("title"); t.IsString())
						config.title = std::string(t.AsString());
					config.width = opt.Get("width").AsInt(config.width);
					config.height = opt.Get("height").AsInt(config.height);
					if (const Value r = opt.Get("resizable"); !r.IsNil())
						config.resizable = r.Truthy();
					if (const Value v = opt.Get("vsync"); !v.IsNil())
						config.vsync = v.Truthy();
					config.maxFrames = static_cast<uint64_t>(std::max(0, opt.Get("frames").AsInt(0)));
					if (const Value s = opt.Get("screenshot"); s.IsString())
						config.screenshot = std::string(s.AsString());
				}
				GuiApp gui(interp, Arg(a, 1), Arg(a, 2), Arg(a, 3), canvas);
				const int code = gui.Run(config);
				for (const std::string &w : gui.Warnings())
					session->Err(w + "\n");
				if (!gui.Error().empty())
					return Err(gui.Error());
				return Ok(Value(static_cast<double>(code)));
			})
			// gui.key(nom) : touche tenue (« a », « space », « left »…) pendant `update`.
			.Fn("key", [](std::string name) { return sdl3::keyboard::IsPressed(SDL_GetScancodeFromName(name.c_str())); })
			.Fn("rgb", [](double r, double g, double b, std::optional<double> alpha) {
				return Value(List{Value(r), Value(g), Value(b), Value(alpha.value_or(255.0))});
			})
			.Build();
	});
}

} // namespace stdlib
