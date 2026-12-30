// inspector_view.cpp — Inspecteur : piste, instrument, extrait, canal et rack d'effets.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>

namespace daw {

namespace {

ui::WidgetBuilder Group(std::string_view title, ui::WidgetBuilder body) {
	return ui::Column().Class("group").Shrink(0.f).Padding(math::Sides{8.f, 2.f, 8.f, 8.f}).Gap(6.f).Children({ui::Section(title), std::move(body)});
}
ui::WidgetBuilder Line(std::string_view label, ui::WidgetBuilder control) {
	return ui::Row().Height(28.f).Shrink(0.f).Gap(8.f).AlignItems(ui::Align::Center).Children({ui::Text(label).Class("hint").Width(92.f).Ellipsis(), std::move(control).Width(40.f).Grow()}); // le plus long choix n'élargit pas le panneau
}

} // namespace

ui::WidgetBuilder DawApp::MakeInspector() {
	Editor &e = E();
	const auto tab = [&](const char *key, bool channel) {
		return ui::ToggleButton(T(key)).Class("seg").Grow().Height(26.f).BindChecked([this, channel] { return E().inspectChannel == channel; }).OnClick([this, channel] { E().inspectChannel = channel; });
	};
	ui::WidgetBuilder content = ui::Column().Gap(8.f).Padding(8.f);
	ui::WidgetBuilder keyboard;
	const Track *track = P().FindTrack(e.track);
	if (e.inspectChannel) {
		content.Child(InspectChannel(*P().FindChannel(e.channel)));
	} else if (track) {
		content.Child(InspectTrack(*track));
		if (const Clip *clip = e.ClipAt(e.clip); clip && std::ranges::contains(track->clips, clip->id, &Clip::id))
			content.Child(InspectClip(*track, *clip));
		if (track->kind == TrackKind::Instrument) {
			content.Child(InspectInstrument(*track));
			keyboard = ui::PianoKeyboard({.firstKey = 48, .lastKey = 83, .onNote = [this](int key, float velocity) {
											  m_focusPanel = "inspector";
											  NoteOn(key, velocity);
										  },
										  .onRelease = [this](int key) { NoteOff(key); },
										  .held = [this](int key) { return m_held[size_t(std::clamp(key, 0, 127))] != 0; }})
						   .Id("inspector.keys").Height(72.f).Shrink(0.f).Margin(math::Sides{6.f, 4.f, 6.f, 6.f});
		}
	} else {
		content.Child(ui::EmptyState(Glyph(Icon::TUNE), T("daw.inspector.empty"), T("daw.inspector.empty.text")));
	}
	ui::WidgetBuilder column = ui::Column().DropTarget([this](const std::string &payload) {
		m_inbox->Post([this, payload] {
			if (E().inspectChannel)
				DropOnChannel(payload, E().channel);
			else
				DropOnTrack(payload, E().track);
		});
	});
	column.Child(ui::Row().Class("bar").Height(36.f).Shrink(0.f).Padding(math::Sides{8.f, 5.f, 8.f, 5.f}).Gap(4.f).Children({tab("daw.inspector.track", false), tab("daw.inspector.channel", true)}));
	column.Child(ui::Scroll().Id("inspector.scroll").Grow().Child(std::move(content)));
	if (!e.inspectChannel && track && track->kind == TrackKind::Instrument)
		column.Child(std::move(keyboard));
	return column;
}

// ── Piste ───────────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::InspectTrack(const Track &track) {
	const Id id = track.id;
	ui::WidgetBuilder box = ui::Column().Gap(6.f).Shrink(0.f).Children({
		ui::Row().Height(26.f).Gap(6.f).AlignItems(ui::Align::Center).Children({
			ui::Text(track.name).Class("title").Grow().Ellipsis(),
			ui::ToolButton(Glyph(Icon::MORE_VERT)).Width(26.f).Height(26.f).DropMenu(TrackMenu(track)),
		}),
		ColorMenu(track.color, [this, id](std::string_view color) {
			if (Track *t = P().FindTrack(id)) {
				t->color = color;
				Commit("color");
			}
		}),
	});
	if (track.kind == TrackKind::Instrument || track.kind == TrackKind::Audio) {
		std::vector<std::string> names;
		std::vector<Id> ids;
		for (const ChannelState &c : P().channels) {
			names.push_back(c.id == kMaster ? T("daw.master") : c.name);
			ids.push_back(c.id);
		}
		box.Child(Line(T("daw.track.route"), ui::ComboBox().Id("inspector.route").Height(26.f).Options(std::move(names)).BindIndex(
												  [this, id, ids] {
													  const Track *t = P().FindTrack(id);
													  return t ? int(std::ranges::find(ids, t->channel) - ids.begin()) : 0;
												  },
												  [this, id, ids](int i) {
													  if (Track *t = P().FindTrack(id)) {
														  t->channel = ids[size_t(i)];
														  Commit("route");
													  }
												  })));
		box.Child(ui::Row().Justify(ui::Justify::Center).Gap(10.f).Children({ParamKnob({Target::Kind::Track, id, 0, "volume"}), ParamKnob({Target::Kind::Track, id, 0, "pan"})}));
	} else if (track.kind == TrackKind::Automation) {
		box.Child(Line(T("daw.automation.target"), ui::Text(TargetName(track.target)).Ellipsis()));
		box.Child(ui::Label(T("daw.automation.target.hint")).Class("hint").WordWrap());
	} else {
		box.Child(ui::Button(T("daw.beat.open")).Icon(Glyph(Icon::GRID_VIEW)).Height(28.f).OnClick([this, id] {
			m_inbox->Post([this, id] {
				E().beat = id;
				ShowPanel("beat");
			});
		}));
	}
	return box;
}

// ── Instrument ──────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::InspectInstrument(const Track &track) {
	const Id id = track.id;
	// Tous les types connus, groupés par famille ; celui de la piste même s'il n'est plus disponible.
	std::vector<audio::InstrumentKind> kinds = audio::InstrumentKinds();
	if (!std::ranges::contains(kinds, track.instrument.kind))
		kinds.push_back(track.instrument.kind);
	std::vector<std::string> names;
	for (const audio::InstrumentKind k : kinds) {
		const audio::NodeInfo info = audio::InstrumentInfo(k);
		names.push_back(info.category.empty() ? InstrumentText(info.id) : std::format("{} · {}", CategoryText(info.id, info.category), InstrumentText(info.id)));
	}
	const Target self{Target::Kind::Instrument, id, 0, {}};
	ui::WidgetBuilder box = ui::Column().Gap(8.f).Shrink(0.f).Child(ui::Row().Height(28.f).Gap(6.f).AlignItems(ui::Align::Center).Children({
		ui::ComboBox().Id("inspector.instrument").Width(40.f).Grow().Height(27.f).Options(std::move(names)).BindIndex(
			[this, id, kinds] {
				const Track *t = P().FindTrack(id);
				return t ? int(std::ranges::find(kinds, t->instrument.kind) - kinds.begin()) : 0;
			},
			[this, id, kinds](int i) { SetInstrument(id, MakeInstrumentState(kinds[size_t(i)])); }),
		Tool(Icon::SAVE, "daw.preset.save", [this, id] {
			m_inbox->Post([this, id] {
				AskName("daw.preset.save", {}, [this, id](const std::string &name) {
					const Track *t = P().FindTrack(id);
					if (!t)
						return;
					const Sample *sound = t->instrument.kind == audio::InstrumentKind::SoundFont ? P().FindSample(t->instrument.samples.At()) : nullptr;
					if (auto saved = SaveUserPreset(PresetDirectory(), name, t->instrument, sound ? sound->data->program.get() : nullptr); !saved) {
						Say(saved.Error(), true);
						return;
					}
					m_userPresets = LoadUserPresets(PresetDirectory());
					++m_libraryVersion;
					Say(i18n::Fmt("daw.message.preset.saved", name));
				});
			});
		}),
	}));

	const bool sampler = track.instrument.kind == audio::InstrumentKind::Sampler;
	if (sampler || (track.instrument.kind == audio::InstrumentKind::DrumKit && track.instrument.samples.At() != 0)) {
		const Target from{Target::Kind::Instrument, id, 0, "sample_start"}, to{Target::Kind::Instrument, id, 0, "sample_end"};
		ui::WaveformOptions wave;
		wave.peaks = [this, id]() -> std::pair<std::span<const float>, std::span<const float>> {
			const Track *t = P().FindTrack(id);
			const Sample *s = t ? P().FindSample(t->instrument.samples.At()) : nullptr;
			if (!s || !s->peaks)
				return {};
			return {s->peaks->low, s->peaks->high};
		};
		if (sampler) {
			wave.range = [this, from, to] { return std::pair(Value(from), Value(to)); };
			wave.onRange = [this, from, to](float a, float b) {
				SetValue(from, a);
				SetValue(to, b);
			};
		}
		wave.placeholder = T("daw.sampler.empty");
		const Sample *s = P().FindSample(track.instrument.samples.At());
		box.Child(Group(s ? s->name : T("daw.group.sample"), ui::WaveformView(std::move(wave)).Id("inspector.wave").Height(84.f)));
	}
	if (!audio::InstrumentInfo(track.instrument.kind).available)
		box.Child(ui::Label(i18n::Fmt("daw.plugin.unavailable", std::string(audio::InstrumentId(track.instrument.kind)))).Class("warn").WordWrap());
	const bool bank = track.instrument.kind == audio::InstrumentKind::SoundFont;
	if (bank)
		box.Child(Group(T("daw.group.soundfont"), InspectSoundFont(track)));
	if (!sampler && !bank && track.instrument.kind != audio::InstrumentKind::DrumKit && audio::InstrumentInfo(track.instrument.kind).samples > 0)
		box.Child(Group(T("daw.group.samples"), NodeSamples(self)));
	box.Child(NodeOutputs(self));
	box.Child(NodeControls(self));
	return box;
}

// ── Extrait ─────────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::InspectClip(const Track &track, const Clip &clip) {
	const Id id = clip.id;
	/// Réglage numérique d'un extrait, validé avec le geste.
	const auto number = [this, id](std::string_view key, float min, float max, float step, int decimals, std::string_view suffix, float Clip::*field) {
		return Line(T(key), ui::SpinBox(min, max, step).ShowValue(decimals, suffix).Height(26.f).BindValue([this, id, field] {
																											  const Clip *c = P().FindClip(id);
																											  return c ? c->*field : 0.f;
																										  },
																										  [this, id, field](float v) {
																											  if (Clip *c = P().FindClip(id)) {
																												  c->*field = v;
																												  Commit("clip", std::format("clip/{}", id));
																											  }
																										  }));
	};
	const auto flag = [this, id](std::string_view key, bool Clip::*field) {
		return Line(T(key), ui::Row().Child(ui::Switch().BindChecked([this, id, field] {
															 const Clip *c = P().FindClip(id);
															 return c && c->*field;
														 },
														 [this, id, field](bool on) {
															 if (Clip *c = P().FindClip(id)) {
																 c->*field = on;
																 Commit("clip");
															 }
														 })));
	};
	ui::WidgetBuilder body = ui::Column().Gap(4.f);
	if (track.kind == TrackKind::Audio) {
		body.Child(number("daw.clip.gain", 0.f, 4.f, 0.05f, 2, "×", &Clip::gain));
		body.Child(number("daw.clip.pitch", -24.f, 24.f, 1.f, 0, " st", &Clip::pitch));
		body.Child(number("daw.clip.fade.in", 0.f, 10.f, 0.05f, 2, " s", &Clip::fadeIn));
		body.Child(number("daw.clip.fade.out", 0.f, 10.f, 0.05f, 2, " s", &Clip::fadeOut));
		body.Child(flag("daw.clip.loop", &Clip::loop));
		body.Child(flag("daw.clip.reverse", &Clip::reverse));
	}
	if (track.kind == TrackKind::Automation)
		body.Child(Line(T("daw.clip.loop"), ui::Row().Child(ui::Switch().Id("clip.repeat").BindChecked([this, id] {
															  const Clip *c = P().FindClip(id);
															  return c && c->Motif().Active();
														  },
														  [this, id](bool on) { RepeatMotif(id, on); }))));
	body.Child(flag("daw.clip.muted", &Clip::muted));
	body.Child(ui::Row().Height(28.f).Gap(6.f).Children({
		ui::Button(T("daw.track.rename")).Grow().Height(26.f).OnClick([this, id] {
			m_inbox->Post([this, id] {
				const Clip *c = P().FindClip(id);
				AskName("daw.clip.rename", c ? c->name : std::string(), [this, id](const std::string &name) {
					if (Clip *named = P().FindClip(id)) {
						named->name = name;
						Commit("rename");
					}
				});
			});
		}),
		track.kind == TrackKind::Audio ? ui::Box() : ui::Button(T("daw.clip.edit")).Grow().Height(26.f).OnClick([this, id] { m_inbox->Post([this, id] { OpenClip(id); }); }),
	}));
	return Group(T("daw.group.clip"), std::move(body));
}

// ── Canal ───────────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::InspectChannel(const ChannelState &channel) {
	const Id id = channel.id;
	const bool master = id == kMaster;
	ui::WidgetBuilder box = ui::Column().Gap(8.f).Shrink(0.f).Child(ui::Text(master ? T("daw.master") : channel.name).Class("title").Height(24.f));
	if (!master)
		box.Child(ColorMenu(channel.color, [this, id](std::string_view color) {
			if (ChannelState *c = P().FindChannel(id)) {
				c->color = color;
				Commit("color");
			}
		}));

	if (!master) {
		ui::WidgetBuilder sends = ui::Column().Gap(4.f);
		std::vector<ui::MenuItem> targets;
		for (const ChannelState &c : P().channels)
			if (P().CanSend(id, c.id)) {
				ui::MenuItem item;
				item.label = c.id == kMaster ? T("daw.master") : c.name;
				item.action = [this, id, to = c.id] {
					m_inbox->Post([this, id, to] {
						if (ChannelState *from = P().FindChannel(id); from && P().CanSend(id, to)) {
							from->sends.push_back({to, 0.5f});
							Commit("send");
						}
					});
				};
				targets.push_back(std::move(item));
			}
		for (const SendState &s : channel.sends) {
			const ChannelState *to = P().FindChannel(s.target);
			const Target amount{Target::Kind::Send, id, s.target, "amount"};
			sends.Child(ui::Row().Height(32.f).Gap(8.f).AlignItems(ui::Align::Center).Children({
				ui::Text("→ " + (s.target == kMaster ? T("daw.master") : to ? to->name : std::string())).Grow().Ellipsis(),
				ui::Text("").Class("param-value").Width(62.f).TextAlign(ui::TextAlign::Right).BindText([this, amount] { return ValueText(amount); }),
				ParamKnob(amount, 28.f, false),
				Tool(Icon::CLOSE, "daw.action.delete", [this, id, target = s.target] {
					m_inbox->Post([this, id, target] {
						if (ChannelState *from = P().FindChannel(id)) {
							std::erase_if(from->sends, [&](const SendState &x) { return x.target == target; });
							Commit("send");
						}
					});
				}).Width(22.f).Height(22.f),
			}));
		}
		if (channel.sends.empty())
			sends.Child(ui::Label(T("daw.mixer.unrouted")).Class("warn").WordWrap());
		if (!targets.empty())
			sends.Child(ui::Button(T("daw.mixer.send")).Icon(Glyph(Icon::ADD)).Height(26.f).DropMenu(std::move(targets)));
		box.Child(Group(T("daw.mixer.sends"), std::move(sends)));
	}

	for (size_t i = 0; i < channel.effects.size(); ++i) {
		const EffectState &e = channel.effects[i];
		const Id effect = e.id;
		const auto target = [effect](std::string_view param) { return Target{Target::Kind::Effect, effect, 0, std::string(param)}; };
		const auto move = [this, id, effect](int delta) {
			m_inbox->Post([this, id, effect, delta] {
				ChannelState *c = P().FindChannel(id);
				const auto it = c ? std::ranges::find(c->effects, effect, &EffectState::id) : std::vector<EffectState>::iterator{};
				if (!c || it == c->effects.end())
					return;
				const std::ptrdiff_t at = it - c->effects.begin(), to = at + delta;
				if (to < 0 || to >= std::ptrdiff_t(c->effects.size()))
					return;
				std::swap(c->effects[size_t(at)], c->effects[size_t(to)]);
				Commit("move.effect");
			});
		};
		ui::WidgetBuilder card = ui::Column().Id(std::format("rack.{}", effect)).Class("group").Shrink(0.f).Padding(8.f).Gap(6.f);
		if (effect == E().effect)
			card.Border(math::Sides{1.f}, Theme().accent);
		card.Child(ui::Row().Height(26.f).Gap(3.f).AlignItems(ui::Align::Center).Children({
			ui::Switch().BindChecked([this, t = target("enabled")] { return Value(t) >= 0.5f; }, [this, t = target("enabled")](bool on) { SetValue(t, on ? 1.f : 0.f); }),
			ui::Text(EffectText(audio::EffectId(e.kind))).Bold().Grow().Ellipsis(),
			Tool(Icon::ARROW_UPWARD, "daw.track.up", [move] { move(-1); }).Width(22.f).Height(22.f),
			Tool(Icon::ARROW_DOWNWARD, "daw.track.down", [move] { move(1); }).Width(22.f).Height(22.f),
			Tool(Icon::CLOSE, "daw.action.delete", [this, effect] {
				m_inbox->Post([this, effect] {
					P().RemoveEffect(effect);
					Commit("delete");
				});
			}).Width(22.f).Height(22.f),
		}));
		if (e.kind == audio::EffectKind::Equalizer)
			card.Child(ui::ResponseCurve([this, effect](float hz) {
						   const auto live = E().doc.plans.Live({Target::Kind::Effect, effect, 0, "low_freq"}).first;
						   return live ? audio::EqualizerResponseDb(*live, m_engine->SampleRate(), hz) : 0.f;
					   }).Height(110.f));
		const Target self{Target::Kind::Effect, effect, 0, {}};
		const audio::NodeInfo info = audio::EffectInfo(e.kind);
		if (!info.available)
			card.Child(ui::Label(i18n::Fmt("daw.plugin.unavailable", std::string(info.id))).Class("warn").WordWrap());
		card.Child(NodeOutputs(self));
		if (info.samples > 0)
			card.Child(NodeSamples(self));
		card.Child(NodeControls(self));
		card.Child(ParamControl(target("mix")));
		box.Child(std::move(card));
	}
	if (channel.effects.empty())
		box.Child(ui::Label(T("daw.mixer.rack.empty")).Class("hint").WordWrap());
	return box;
}

} // namespace daw
