// mixer_view.cpp — Table de mixage et analyseurs.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

#include <audio/dsp.hpp>

namespace daw {

namespace {

constexpr size_t kFftSize = 4096;

} // namespace

std::vector<ui::MenuItem> DawApp::EffectMenu(Id channel) {
	std::vector<ui::MenuItem> menu;
	std::vector<std::string> families;
	for (const audio::EffectKind kind : audio::EffectKinds()) {
		const audio::NodeInfo info = audio::EffectInfo(kind);
		const std::string id(info.id), family = CategoryText(id, info.category);
		size_t at = size_t(std::ranges::find(families, family) - families.begin());
		if (at == families.size()) {
			families.push_back(family);
			menu.emplace_back().label = family;
		}
		ui::MenuItem item;
		item.label = EffectText(id);
		item.action = [this, channel, id] { m_inbox->Post([this, channel, id] { DropOnChannel("effect:" + id, channel); }); };
		menu[at].children.push_back(std::move(item));
	}
	return menu;
}

ui::WidgetBuilder DawApp::MakeStrip(const ChannelState &channel, size_t index) {
	const Id id = channel.id;
	const bool master = id == kMaster;
	const auto target = [id](const char *param) { return Target{Target::Kind::Channel, id, 0, param}; };
	const audio::ParamInfo &volume = audio::Strip::Infos()[audio::Strip::kVolume];
	const auto select = [this, id](Id effect) {
		E().channel = id;
		E().effect = effect;
		E().inspectChannel = true;
	};

	ui::WidgetBuilder slots = ui::Column().Gap(2.f);
	for (const EffectState &e : channel.effects) {
		const Target enabled{Target::Kind::Effect, e.id, 0, "enabled"};
		slots.Child(ui::Row().Id(std::format("slot.{}", e.id)).Class(e.id == E().effect ? "slot-active" : "slot").Height(20.f).Gap(3.f).Padding(math::Sides{3.f, 0.f, 4.f, 0.f}).AlignItems(ui::Align::Center)
						.OnButtonLeft([this, select, effect = e.id] {
							select(effect);
							ShowPanel("inspector");
							m_focusPanel = "mixer";
						})
						.Children({
							ui::ToolButton(Glyph(Icon::POWER_SETTINGS_NEW)).Width(16.f).Height(16.f).Tooltip(T("daw.param.enabled")).BindChecked([this, enabled] { return Value(enabled) >= 0.5f; }).OnClick([this, enabled] {
								SetValue(enabled, Value(enabled) >= 0.5f ? 0.f : 1.f);
							}),
							ui::Text(EffectText(audio::EffectId(e.kind))).Class(audio::EffectInfo(e.kind).available ? "slot-name" : "warn").Grow().Ellipsis().PassThrough(),
						}));
	}
	std::vector<ui::MenuItem> effects = EffectMenu(id);

	std::vector<ui::MenuItem> menu;
	const auto item = [&](std::string_view key, std::function<void()> run, bool enabled = true) {
		ui::MenuItem m;
		m.label = T(key);
		m.enabled = enabled;
		m.action = [this, run = std::move(run)] { m_inbox->Post(run); };
		menu.push_back(std::move(m));
	};
	item("daw.track.rename", [this, id] {
		const ChannelState *c = P().FindChannel(id);
		AskName("daw.mixer.rename", c ? c->name : std::string(), [this, id](const std::string &name) {
			if (ChannelState *named = P().FindChannel(id)) {
				named->name = name;
				Commit("rename");
			}
		});
	}, !master);
	item("daw.mixer.paste", [this, id] {
		(void)PasteEffects(P(), m_clipboard, id);
		Commit("paste");
	}, std::holds_alternative<Clipboard::Effects>(m_clipboard.data));
	item("daw.mixer.watch", [this, id] {
		m_analysisChannel = id;
		m_engine->SetTapChannel(E().doc.plans.ChannelIndex(id));
		ShowPanel("analysis");
	});
	item("daw.action.delete", [this, id] {
		P().RemoveChannel(id);
		Commit("delete");
	}, !master);

	const auto meter = [this, id] {
		audio::Strip *s = E().doc.plans.ChannelStrip(id);
		const audio::MeterReading r = s ? s->Meter().Read() : audio::MeterReading{};
		return ui::LevelReading{r.peakLeft, r.peakRight, r.rmsLeft, r.rmsRight, r.clipped};
	};
	std::vector<std::pair<float, std::string>> ticks;
	for (const int db : {0, 6, -12, -24, -40}) // le zéro d'abord : son chiffre reste quand la place manque
		ticks.emplace_back(audio::ToNormalized(volume, std::pow(10.f, float(db) / 20.f)), std::to_string(db));

	// Sortie du canal : ses départs, résumés.
	std::string output;
	for (const SendState &s : channel.sends) {
		const ChannelState *to = P().FindChannel(s.target);
		output += (output.empty() ? "→ " : ", ") + (s.target == kMaster ? T("daw.master") : to ? to->name : std::string("?"));
	}
	ui::WidgetBuilder buttons = ui::Row().Gap(4.f).Justify(ui::Justify::Center).Height(20.f).Shrink(0.f).Child(ParamToggle(target("mute"), "M", "mute", "daw.param.mute"));
	if (!master)
		buttons.Child(ParamToggle(target("solo"), "S", "solo", "daw.param.solo"));
	return ui::Column()
		.Id(std::format("strip.{}", id))
		.Class(id == E().channel ? "strip-active" : "strip")
		.Width(master ? 124.f : 108.f)
		.Shrink(0.f)
		.Padding(math::Sides{6.f, 5.f, 6.f, 5.f})
		.Gap(4.f)
		.OnButtonLeft([select] { select(0); })
		.ContextMenu(std::move(menu))
		.DropTarget([this, id](const std::string &payload) { m_inbox->Post([this, id, payload] { DropOnChannel(payload, id); }); })
		.Children({
			ui::Box().Height(3.f).Shrink(0.f).Background(master ? Theme().accent : NamedColor(channel.color)).PassThrough(),
			ui::Row().Height(18.f).Shrink(0.f).Gap(4.f).Children({
				ui::Text(master ? T("daw.master") : channel.name).Bold().Grow().Ellipsis().PassThrough(),
				ui::Text(master ? std::string() : std::to_string(index)).Class("param-name").PassThrough(),
			}),
			ui::Scroll().Id(std::format("slots.{}", id)).Grow(0.5f).MinHeight(44.f).Child(std::move(slots)),
			ui::Button(T("daw.mixer.effect")).Class("slot").Height(20.f).Shrink(0.f).DropMenu(std::move(effects)),
			ui::Row().Height(32.f).Shrink(0.f).Gap(6.f).Justify(ui::Justify::Center).AlignItems(ui::Align::Center).Children({
				ParamKnob(target("pan"), 28.f, false),
				ui::Text("").Class("param-value").Width(44.f).BindText([this, t = target("pan")] { return ValueText(t); }),
			}),
			std::move(buttons),
			ui::Row().Grow().MinHeight(84.f).Gap(4.f).Children({
				ui::Fader({.get = [this, &volume, t = target("volume")] { return audio::ToNormalized(volume, Value(t)); },
						   .set = [this, &volume, t = target("volume")](float v) { SetValue(t, audio::FromNormalized(volume, v)); },
						   .defaultValue = audio::ToNormalized(volume, 1.f),
						   .ticks = std::move(ticks)}).Id(std::format("fader.{}", id)).ContextMenu(ParamMenu(target("volume"))).Grow(),
				ui::LevelMeter({.read = meter, .onResetClip = [this, id] { if (audio::Strip *s = E().doc.plans.ChannelStrip(id)) s->Meter().ResetClip(); }}).Width(26.f).Shrink(0.f),
			}),
			ui::Text("").Class("param-value").Height(16.f).Shrink(0.f).TextAlign(ui::TextAlign::Center).BindText([this, t = target("volume")] { return ValueText(t); }),
			ui::Text(output).Class("param-name").Height(15.f).Shrink(0.f).Ellipsis().Tooltip(output).PassThrough(),
		});
}

ui::WidgetBuilder DawApp::MakeMixer() {
	ui::WidgetBuilder strips = ui::Row().Gap(5.f).Padding(6.f);
	const std::vector<ChannelState> &channels = P().channels;
	for (size_t i = 0; i < channels.size(); ++i)
		strips.Child(MakeStrip(channels[i], i));
	strips.Child(ui::Column().Width(124.f).Shrink(0.f).Justify(ui::Justify::Center).Child(ui::Button(T("daw.mixer.add")).Icon(Glyph(Icon::ADD)).Height(30.f).OnClick([this] {
		m_inbox->Post([this] {
			E().channel = P().AddChannel(std::format("{} {}", T("daw.mixer.channel"), P().channels.size())).id;
			E().effect = 0;
			E().inspectChannel = true;
			Commit("add.channel");
		});
	})));
	return ui::Column().Child(ui::Scroll().Id("mixer.scroll").Grow().OverflowX(ui::Overflow::Auto).OverflowY(ui::Overflow::Auto).Child(std::move(strips).MinHeight(296.f).Height(ui::Length::Pct(100.f))));
}

// ── Analyseurs ──────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::MakeAnalysis() {
	std::vector<std::string> names;
	std::vector<Id> ids;
	for (const ChannelState &c : P().channels) {
		names.push_back(c.id == kMaster ? T("daw.master") : c.name);
		ids.push_back(c.id);
	}
	if (!std::ranges::contains(ids, m_analysisChannel))
		m_analysisChannel = kMaster;
	const auto scope = [this](std::span<float> out) {
		m_tapLeft.resize(out.size());
		m_tapRight.resize(out.size());
		m_engine->Tap(m_tapLeft, m_tapRight);
		for (size_t i = 0; i < out.size(); ++i)
			out[i] = 0.5f * (m_tapLeft[i] + m_tapRight[i]);
	};
	const auto spectrum = [this](std::vector<float> &hz, std::vector<float> &db) {
		m_tapLeft.resize(kFftSize);
		m_tapRight.resize(kFftSize);
		m_engine->Tap(m_tapLeft, m_tapRight);
		for (size_t i = 0; i < kFftSize; ++i)
			m_tapLeft[i] = 0.5f * (m_tapLeft[i] + m_tapRight[i]);
		audio::ApplyWindow(m_tapLeft, audio::WindowFunction::Hann);
		std::vector<float> now = audio::MagnitudeDb(audio::Fft(m_tapLeft));
		// La fenêtre de Hann divise par deux l'amplitude lue : 0 dB reste une sinusoïde pleine échelle.
		constexpr float kWindowGain = 6.02f;
		m_spectrum.resize(now.size(), -120.f);
		for (size_t i = 0; i < now.size(); ++i) { // montée immédiate, retombée douce
			now[i] += kWindowGain;
			m_spectrum[i] = now[i] > m_spectrum[i] ? now[i] : std::max(now[i], m_spectrum[i] - 40.f * std::min(FrameSeconds(), 0.1f));
		}
		hz = audio::BinFrequencies(kFftSize, m_engine->SampleRate());
		db = m_spectrum;
	};
	const auto stat = [this](std::string_view key, std::function<std::string()> text) {
		return ui::Row().Height(24.f).AlignItems(ui::Align::Center).Children({ui::Text(T(key)).Class("hint").Grow(), ui::Text("").Bold().BindText(std::move(text))});
	};
	const auto reading = [this] {
		audio::Strip *s = E().doc.plans.ChannelStrip(m_analysisChannel);
		return s ? s->Meter().Read() : audio::MeterReading{};
	};
	const auto decibels = [](float v) { return v < 1e-5f ? std::string("−∞ dB") : std::format("{:.1f} dB", 20.0 * std::log10(double(v))); };
	return ui::Row().Padding(8.f).Gap(10.f).Children({
		ui::Column().Width(210.f).Shrink(0.f).Gap(4.f).Children({
			ui::ComboBox().Id("analysis.channel").Height(28.f).Options(std::move(names)).BindIndex([this, ids] { return int(std::ranges::find(ids, m_analysisChannel) - ids.begin()); },
																								  [this, ids](int i) {
																									  m_analysisChannel = ids[size_t(i)];
																									  m_engine->SetTapChannel(E().doc.plans.ChannelIndex(m_analysisChannel));
																								  }),
			stat("daw.analysis.peak", [reading, decibels] { return decibels(std::max(reading().peakLeft, reading().peakRight)); }),
			stat("daw.analysis.rms", [reading, decibels] { return decibels(std::max(reading().rmsLeft, reading().rmsRight)); }),
			stat("daw.analysis.lufs", [this] { return std::format("{:.1f} LUFS", double(m_engine->Lufs())); }),
			stat("daw.analysis.voices", [this] { return std::to_string(m_engine->Voices()); }),
		}),
		ui::Column().Grow().Gap(4.f).Children({ui::Text(T("daw.analysis.scope")).Class("hint"), ui::Oscilloscope(scope).Grow()}),
		ui::Column().Grow(1.6f).Gap(4.f).Children({ui::Text(T("daw.analysis.spectrum")).Class("hint"), ui::SpectrumAnalyzer(spectrum).Grow()}),
	});
}

} // namespace daw
