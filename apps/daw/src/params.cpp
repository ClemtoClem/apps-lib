// params.cpp — Réglages : lecture, écriture, automation, et leurs contrôles.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>

namespace daw {

std::string DawApp::KindOf(const Target &target) {
	if (target.kind == Target::Kind::Effect)
		if (const EffectState *e = P().FindEffect(target.owner))
			return std::string(audio::EffectId(e->kind));
	if (target.kind == Target::Kind::Instrument)
		if (const Track *t = P().FindTrack(target.owner))
			return std::string(audio::InstrumentId(t->instrument.kind));
	return {};
}

std::string DawApp::ParamName(const Target &target) { return ParamText(KindOf(target), target.param); }

float DawApp::Value(const Target &target) {
	const auto [value, info] = P().Resolve(target);
	if (!value)
		return 0.f;
	if (const auto [live, index] = E().doc.plans.Live(target); live && live->Automated(index))
		return live->Get(index);
	return *value;
}

void DawApp::SetValue(const Target &target, float value) {
	const auto [slot, info] = P().Resolve(target);
	if (!slot)
		return;
	const float clamped = audio::ClampParam(*info, value);
	if (*slot == clamped)
		return;
	if (m_pending && !(m_pending == target)) { // l'ancien geste fait sa propre étape
		const Target previous = std::exchange(m_pending, {});
		Commit("param", std::format("{}/{}/{}/{}", int(previous.kind), previous.owner, previous.extra, previous.param));
	}
	*slot = clamped;
	// Muet et solo dépendent des autres pistes : le plan les résout. Le reste s'entend tout de suite.
	const bool resolved = target.kind == Target::Kind::Track && (target.param == "mute" || target.param == "solo");
	if (!resolved)
		E().doc.plans.Apply(target, clamped);
	m_pending = target;
}

std::string DawApp::ValueText(const Target &target) {
	const auto [value, info] = P().Resolve(target);
	if (!value)
		return "—";
	const float v = Value(target);
	if (info->scale == audio::ParamScale::Choice)
		return ChoiceText(KindOf(target), audio::FormatParam(*info, v));
	return audio::FormatParam(*info, v);
}

std::string DawApp::TargetName(const Target &target) {
	if (!target)
		return T("daw.automation.unbound");
	std::string owner;
	Project &p = P();
	if (target.kind == Target::Kind::Track || target.kind == Target::Kind::Instrument) {
		if (const Track *t = p.FindTrack(target.owner))
			owner = t->name;
	} else if (target.kind == Target::Kind::Effect) {
		ChannelState *channel = nullptr;
		if (const EffectState *e = p.FindEffect(target.owner, &channel))
			owner = std::format("{} · {}", channel->id == kMaster ? T("daw.master") : channel->name, EffectText(audio::EffectId(e->kind)));
	} else if (target.kind == Target::Kind::Channel || target.kind == Target::Kind::Send) {
		if (const ChannelState *c = p.FindChannel(target.owner))
			owner = c->id == kMaster ? T("daw.master") : c->name;
	}
	const std::string param = ParamName(target);
	return owner.empty() ? param : std::format("{} · {}", owner, param);
}

/// Ouvre l'automation du réglage : sa piste si elle existe, sinon une nouvelle avec un extrait couvrant
/// le morceau à la valeur actuelle.
void DawApp::Automate(const Target &target) {
	Project &p = P();
	const auto [value, info] = p.Resolve(target);
	if (!value)
		return;
	auto it = std::ranges::find_if(p.tracks, [&](const Track &t) { return t.kind == TrackKind::Automation && t.target == target; });
	Id track = it == p.tracks.end() ? 0 : it->id;
	if (track == 0) {
		const float start = *value;
		const int64_t length = p.Length();
		Track &t = p.AddTrack(TrackKind::Automation, Place::Song, TargetName(target));
		t.target = target;
		Clip c;
		c.id = p.NewId();
		c.length = length;
		c.points.push_back({0, start, math::CurveKeyKind::Linear});
		t.clips.push_back(std::move(c));
		track = t.id;
	}
	const Track *t = p.FindTrack(track);
	const Id clip = t->clips.empty() ? 0 : t->clips.front().id;
	E().track = track;
	Commit("automation.track");
	Sync(E());
	if (clip)
		OpenClip(clip);
	else
		ShowPanel("song");
}

void DawApp::RepeatMotif(Id clip, bool on) {
	Clip *c = P().FindClip(clip);
	if (!c || c->Motif().Active() == on)
		return;
	const auto [from, to] = clip == E().curveClip ? E().curve.SelectionSpan() : std::pair<int64_t, int64_t>{};
	if (on && c->loopTo <= c->loopFrom && to > from)
		c->RepeatMotif(from, to);
	else
		c->RepeatMotif(on);
	Commit("repeat");
}

std::vector<ui::MenuItem> DawApp::ParamMenu(const Target &target) {
	std::vector<ui::MenuItem> items(2);
	using audio::ParamScale;
	if (const audio::ParamInfo *i = P().Resolve(target).second; i && i->scale != ParamScale::Choice && i->scale != ParamScale::Toggle && i->scale != ParamScale::Steps) {
		ui::MenuItem type;
		type.label = T("daw.param.menu.type");
		type.action = [this, target] { TypeValue(target); };
		items.push_back(std::move(type));
	}
	items[0].label = T("daw.param.menu.automate");
	items[0].action = [this, target] { m_inbox->Post([this, target] { Automate(target); }); };
	items[1].label = T("daw.param.menu.reset");
	items[1].action = [this, target] {
		if (const auto [value, info] = P().Resolve(target); value)
			SetValue(target, info->def);
	};
	return items;
}

ui::EntryReading DawApp::ReadValue(const Target &target, const std::string &text, float current) {
	const audio::ParamInfo *info = P().Resolve(target).second; // relu à chaque fois : un plugin a pu être rechargé
	const std::optional<float> v = info ? audio::ParseParam(*info, text, current) : std::nullopt;
	if (!v)
		return {false, T("daw.entry.invalid")};
	return {true, i18n::Fmt("daw.entry.value", audio::FormatParam(*info, *v), audio::FormatParam(*info, info->min), audio::FormatParam(*info, info->max))};
}

void DawApp::TypeValue(const Target &target) {
	const auto [value, info] = P().Resolve(target);
	if (!value)
		return;
	const float current = Value(target);
	m_entry.Open(TargetName(target), {{.text = audio::FormatParam(*info, current), .read = [this, target, current](const std::string &text) { return ReadValue(target, text, current); }}}, m_ui->MenuOwnerBounds(),
				 [this, target, current, serial = E().serial] {
					 const auto [slot, i] = P().Resolve(target);
					 if (!slot || E().serial != serial)
						 return;
					 if (const auto typed = audio::ParseParam(*i, m_entry.fields[0].text, current))
						 SetValue(target, *typed);
				 });
}

void DawApp::TypePoint(int index, const sdl3::FRect &at) {
	Editor &e = E();
	const Clip *clip = e.ClipAt(e.curveClip);
	const auto it = e.where.find(e.curveClip);
	if (!clip || it == e.where.end() || index < 0 || size_t(index) >= e.curve.points.size())
		return;
	const Target target = P().tracks[it->second.first].target;
	const audio::ParamInfo *info = P().Resolve(target).second;
	if (!info)
		return;
	const ui::CurvePoint &point = e.curve.points[size_t(index)];
	const int64_t tick = point.tick;
	const float current = audio::FromNormalized(*info, point.value);
	const auto readPosition = [this, tick](const std::string &text) -> ui::EntryReading {
		const Editor &now = E();
		const std::optional<int64_t> to = now.curveAxis.Parse(text);
		if (!to || *to > kMaxTick)
			return {false, T("daw.entry.position.invalid")};
		if (*to != tick && std::ranges::contains(now.curve.points, *to, &ui::CurvePoint::tick))
			return {false, T("daw.entry.position.taken")};
		return {true, i18n::Fmt("daw.entry.position.value", now.curveAxis.Format(*to), now.curveAxis.ticksPerBeat)};
	};
	m_entry.Open(TargetName(target),
				 {{.label = ParamName(target), .text = audio::FormatParam(*info, current), .read = [this, target, current](const std::string &text) { return ReadValue(target, text, current); }},
				  {.label = T("daw.entry.position"), .text = e.curveAxis.Format(tick), .read = readPosition}},
				 at, [this, target, current, tick, clip = e.curveClip, serial = e.serial, shown = audio::FormatParam(*info, current)] {
					 Editor &now = E();
					 const auto p = std::ranges::find(now.curve.points, tick, &ui::CurvePoint::tick);
					 const auto to = now.curveAxis.Parse(m_entry.fields[1].text);
					 const audio::ParamInfo *i = P().Resolve(target).second;
					 if (now.serial != serial || now.curveClip != clip || p == now.curve.points.end() || !to || !i)
						 return;
					 // Le texte affiché est arrondi : laissé tel quel, il ne touche pas à la valeur.
					 const std::string &typed = m_entry.fields[0].text;
					 const auto value = typed == shown ? std::nullopt : audio::ParseParam(*i, typed, current);
					 (void)now.curve.Place(int(p - now.curve.points.begin()), *to, value ? audio::ToNormalized(*i, *value) : p->value);
				 });
}

ui::WidgetBuilder DawApp::ParamKnob(const Target &target, float size, bool labels) {
	const auto [value, info] = P().Resolve(target);
	if (!value)
		return ui::Box();
	const audio::ParamInfo &i = *info;
	const std::string name = ParamName(target);
	ui::WidgetBuilder knob = ui::Knob(0.f, 1.f)
								 .Width(size)
								 .Height(size)
								 .BindValue([this, target, &i] { return audio::ToNormalized(i, Value(target)); }, [this, target, &i](float v) { SetValue(target, audio::FromNormalized(i, v)); })
								 .Default(audio::ToNormalized(i, i.def))
								 .Tooltip(name)
								 .ContextMenu(ParamMenu(target));
	if (i.min < 0.f && i.max > 0.f)
		knob.Origin(audio::ToNormalized(i, 0.f));
	if (!labels)
		return knob;
	return ui::Column().Width(74.f).Shrink(0.f).Gap(1.f).AlignItems(ui::Align::Center).Children({
		std::move(knob),
		ui::Text("").Class("param-value").Width(74.f).TextAlign(ui::TextAlign::Center).BindText([this, target] { return ValueText(target); }),
		ui::Text(name).Class("param-name").Width(74.f).TextAlign(ui::TextAlign::Center).Ellipsis().Tooltip(name),
	});
}

ui::WidgetBuilder DawApp::ParamControl(const Target &target) {
	const auto [value, info] = P().Resolve(target);
	if (!value)
		return ui::Box();
	const audio::ParamInfo &i = *info;
	const std::string name = ParamName(target);
	const auto framed = [&](float width, ui::WidgetBuilder control) { // une ou deux colonnes de boutons
		return ui::Column().Width(width).Shrink(0.f).Gap(4.f).AlignItems(ui::Align::Center).Children({
			std::move(control),
			ui::Text(name).Class("param-name").Width(width).TextAlign(ui::TextAlign::Center).Ellipsis(),
		});
	};
	if (i.scale == audio::ParamScale::Choice) {
		const std::string kind = KindOf(target);
		std::vector<std::string> options;
		for (const std::string_view choice : i.choices)
			options.push_back(ChoiceText(kind, choice));
		return framed(152.f, ui::ComboBox().Width(148.f).Height(26.f).Options(std::move(options)).BindIndex([this, target] { return int(Value(target) + 0.5f); }, [this, target](int v) { SetValue(target, float(v)); }));
	}
	if (i.scale == audio::ParamScale::Toggle)
		return framed(74.f, ui::Switch().BindChecked([this, target] { return Value(target) >= 0.5f; }, [this, target](bool on) { SetValue(target, on ? 1.f : 0.f); }));
	if (i.scale == audio::ParamScale::Steps)
		return ParamSteps(target, name);
	return ParamKnob(target);
}

ui::WidgetBuilder DawApp::ParamSteps(const Target &target, std::string_view label) {
	const auto [value, info] = P().Resolve(target);
	if (!value)
		return ui::Box();
	Target owner = target;
	owner.param.clear();
	const auto bit = [](float mask, int step) { return ((uint32_t(mask + 0.5f) >> uint32_t(step)) & 1u) != 0; };
	return ui::Row().Height(26.f).Width(ui::Length::Pct(100.f)).Shrink(0.f).Gap(6.f).AlignItems(ui::Align::Center).Children({
		ui::Text(label).Class("param-name").Width(74.f).Shrink(0.f).Ellipsis().Tooltip(label),
		ui::StepRow({.steps = [count = audio::StepCount(*info)] { return count; },
					 .get = [this, target, bit](int step) { return bit(Value(target), step) ? 0.9f : 0.f; },
					 .set = [this, target](int step, float v) {
						 const auto mask = uint32_t(Value(target) + 0.5f), one = 1u << uint32_t(step);
						 SetValue(target, float(v > 0.f ? mask | one : mask & ~one));
					 },
					 // Une mesure nommée « step » porte le pas en cours, compté depuis 1.
					 .playing = [this, owner] {
						 const auto outputs = E().doc.plans.Outputs(owner);
						 if (outputs)
							 for (size_t k = 0; k < outputs->Infos().size(); ++k)
								 if (outputs->Infos()[k].id == "step")
									 return int(outputs->Get(k)) - 1;
						 return -1;
					 },
					 .color = Theme().accent})
			.Grow().Height(24.f).ContextMenu(ParamMenu(target)),
	});
}

// ── Fiche d'un effet ou d'un instrument ─────────────────────────────────────

namespace {

struct Family {
	std::string title;
	std::vector<std::string> params;
};

/// Regroupement des réglages des instruments natifs, dont les fiches ne le disent pas.
std::vector<std::pair<std::string_view, std::vector<std::string_view>>> NativeGroups(std::string_view kind) {
	if (kind == "poly_synth")
		return {{"oscillators", {"osc1_wave", "osc1_pitch", "osc1_level", "osc2_wave", "osc2_pitch", "osc2_detune", "osc2_level", "noise_level"}},
				{"filter", {"filter_type", "cutoff", "resonance", "filter_amount", "key_track", "filter_attack", "filter_decay", "filter_sustain", "filter_release"}},
				{"envelope", {"attack", "decay", "sustain", "release"}},
				{"lfo", {"lfo_target", "lfo_rate", "lfo_depth"}},
				{"output", {"velocity", "level"}}};
	if (kind == "drum_kit")
		return {{"drum", {"pad", "tune", "drum_decay", "tone", "snap", "drive"}}, {"output", {"sample_mix", "level"}}};
	if (kind == "mono_synth")
		return {{"oscillators", {"osc1_wave", "octave", "sub_level", "glide", "legato"}},
				{"filter", {"cutoff", "resonance", "filter_amount", "filter_decay"}},
				{"envelope", {"attack", "decay", "sustain", "release"}},
				{"lfo", {"lfo_target", "lfo_rate", "lfo_depth"}},
				{"output", {"drive", "velocity", "level"}}};
	if (kind == "sampler")
		return {{"sample", {"root_key", "tune", "pitch_track", "loop", "reverse", "one_shot"}}, {"envelope", {"attack", "release"}}, {"output", {"velocity", "level"}}};
	return {};
}

} // namespace

ui::WidgetBuilder DawApp::NodeControls(const Target &owner) {
	const std::string kind = KindOf(owner);
	const auto at = [&](std::string_view param) { return Target{owner.kind, owner.owner, 0, std::string(param)}; };
	audio::EffectKind effect{};
	audio::InstrumentKind instrument{};
	std::span<const audio::ParamInfo> infos;
	if (owner.kind == Target::Kind::Effect && audio::EffectFromId(kind, effect))
		infos = audio::EffectParams(effect).subspan(audio::Effect::kFirstOwn);
	else if (owner.kind == Target::Kind::Instrument && audio::InstrumentFromId(kind, instrument))
		infos = audio::InstrumentParams(instrument);

	std::vector<Family> families;
	std::vector<std::pair<std::string, std::string>> steps; // (réglage, étiquette) : ensemble, comme une boîte à rythmes
	for (const auto &[group, params] : NativeGroups(kind))
		families.push_back({GroupText(kind, group), {params.begin(), params.end()}});
	if (families.empty())
		for (const audio::ParamInfo &p : infos) {
			const std::string title = p.group.empty() ? std::string() : GroupText(kind, p.group);
			if (p.scale == audio::ParamScale::Steps) {
				steps.emplace_back(p.id, p.id.starts_with("pattern") && !title.empty() ? title : ParamText(kind, p.id));
				continue;
			}
			auto it = std::ranges::find(families, title, &Family::title);
			if (it == families.end())
				it = families.insert(it, {title, {}});
			it->params.emplace_back(p.id);
		}
	ui::WidgetBuilder box = ui::Column().Gap(8.f).Shrink(0.f);
	const auto titled = [&](std::string_view title, ui::WidgetBuilder body) {
		return ui::Column().Class("group").Shrink(0.f).Padding(math::Sides{8.f, 2.f, 8.f, 8.f}).Gap(6.f).Children({ui::Section(title), std::move(body)});
	};
	if (!steps.empty()) {
		ui::WidgetBuilder rows = ui::Column().Gap(3.f);
		for (const auto &[param, label] : steps)
			rows.Child(ParamSteps(at(param), label));
		box.Child(titled(T("daw.group.pattern"), std::move(rows)));
	}
	for (size_t i = 0; i < families.size(); ++i) {
		ui::WidgetBuilder flow = ui::Row().Wrap().Gap(4.f);
		for (const std::string &param : families[i].params)
			flow.Child(ParamControl(at(param)));
		if (families[i].title.empty())
			box.Child(std::move(flow));
		else if (families.size() > 6) // zones, opérateurs, fûts : repliés sauf les deux premiers
			box.Child(ui::Expander(families[i].title).Id(std::format("group.{}.{}.{}", int(owner.kind), owner.owner, i)).Open(i < 2).Child(std::move(flow)));
		else
			box.Child(titled(families[i].title, std::move(flow)));
	}
	return box;
}

ui::WidgetBuilder DawApp::NodeOutputs(const Target &owner) {
	ui::WidgetBuilder box = ui::Column().Gap(4.f).Shrink(0.f);
	const std::string kind = KindOf(owner);
	audio::EffectKind effect{};
	audio::InstrumentKind instrument{};
	std::span<const audio::OutputInfo> infos;
	if (owner.kind == Target::Kind::Effect && audio::EffectFromId(kind, effect))
		infos = audio::EffectInfo(effect).outputs;
	else if (owner.kind == Target::Kind::Instrument && audio::InstrumentFromId(kind, instrument))
		infos = audio::InstrumentInfo(instrument).outputs;
	for (size_t k = 0; k < infos.size(); ++k) {
		const audio::OutputInfo &o = infos[k];
		const std::string name = OutputText(kind, o.id);
		// Le nœud peut être remplacé (plugin rechargé, fréquence changée) : il est retrouvé à chaque image.
		const auto one = [this, owner, k, rest = o.min] {
			const auto live = E().doc.plans.Outputs(owner);
			return live && k < live->Infos().size() ? live->Get(k) : rest;
		};
		const auto text = [unit = o.unit](float v) { return audio::FormatParam({.id = {}, .min = -1e9f, .max = 1e9f, .unit = unit}, v); };
		const auto line = [&](ui::WidgetBuilder view) {
			return ui::Row().Height(20.f).Shrink(0.f).Gap(8.f).AlignItems(ui::Align::Center).Children({ui::Text(name).Class("param-name").Width(92.f).Shrink(0.f).Ellipsis().Tooltip(name), std::move(view).Grow().Height(16.f)});
		};
		const auto many = [this, owner, k, buffer = std::make_shared<std::vector<float>>(o.size, o.min)]() -> const std::vector<float> & {
			if (const auto live = E().doc.plans.Outputs(owner); live && k < live->Infos().size() && live->Infos()[k].size == buffer->size())
				live->Read(k, *buffer);
			return *buffer;
		};
		switch (o.view) {
		case audio::OutputView::Value:
			if (o.id != "step") // déjà montré par les rangées de pas
				box.Child(line(ui::Text("").Class("param-value").BindText([one, text] { return text(one()); })));
			break;
		case audio::OutputView::Level: box.Child(line(ui::Gauge({.read = one, .min = o.min, .max = o.max, .text = text}))); break;
		case audio::OutputView::Reduction: box.Child(line(ui::Gauge({.read = one, .min = o.min, .max = o.max, .text = text, .fromRight = true}))); break;
		case audio::OutputView::Curve:
			box.Child(ui::ResponseCurve([many, values = std::make_shared<std::vector<float>>()](float hz) {
						  if (hz <= audio::kViewLowHz) // premier point du tracé : la courbe est relue une fois par image
							  *values = many();
						  if (values->empty())
							  return 0.f;
						  const float x = std::clamp(std::log(hz / audio::kViewLowHz) / std::log(audio::kViewHighHz / audio::kViewLowHz), 0.f, 1.f) * float(values->size() - 1);
						  const auto i = std::min(size_t(x), values->size() - 1), j = std::min(i + 1, values->size() - 1);
						  return (*values)[i] + ((*values)[j] - (*values)[i]) * (x - float(i));
					  }, std::max(std::fabs(o.min), std::fabs(o.max))).Height(110.f));
			break;
		case audio::OutputView::Spectrum:
			box.Child(ui::SpectrumAnalyzer([many](std::vector<float> &hz, std::vector<float> &db) {
						  db = many();
						  hz.resize(db.size());
						  for (size_t i = 0; i < hz.size(); ++i)
							  hz[i] = audio::kViewLowHz * std::pow(audio::kViewHighHz / audio::kViewLowHz, float(i) / float(std::max<size_t>(hz.size() - 1, 1)));
					  }, o.min, o.max).Height(130.f));
			break;
		case audio::OutputView::Scope: box.Child(ui::PhaseScope([many](std::span<float> out) { std::ranges::copy(many(), out.begin()); }, o.size / 2).Height(150.f)); break;
		}
	}
	return box;
}

ui::WidgetBuilder DawApp::NodeSamples(const Target &owner) {
	const std::string kind = KindOf(owner);
	const SampleSlots *slots = nullptr;
	size_t count = 0;
	if (const Track *t = owner.kind == Target::Kind::Instrument ? P().FindTrack(owner.owner) : nullptr) {
		slots = &t->instrument.samples;
		count = audio::InstrumentInfo(t->instrument.kind).samples;
	} else if (const EffectState *e = owner.kind == Target::Kind::Effect ? P().FindEffect(owner.owner) : nullptr) {
		slots = &e->samples;
		count = audio::EffectInfo(e->kind).samples;
	}
	ui::WidgetBuilder box = ui::Column().Gap(3.f).Shrink(0.f);
	for (size_t i = 0; i < count; ++i) {
		const Sample *s = P().FindSample(slots->At(i));
		ui::WidgetBuilder row = ui::Row().Id(std::format("slot.{}.{}.{}", int(owner.kind), owner.owner, i)).Class("slot").Height(26.f).Shrink(0.f).Padding(math::Sides{6.f, 0.f, 4.f, 0.f}).Gap(6.f).AlignItems(ui::Align::Center)
									.DropTarget([this, owner, i](const std::string &payload) { m_inbox->Post([this, payload, owner, i] { DropOnSlot(payload, owner, i); }); });
		row.Child(ui::Text(SlotText(kind, i, count)).Class("param-name").Width(74.f).Shrink(0.f).Ellipsis());
		row.Child(ui::Text(s ? s->name : T("daw.slot.empty")).Class(s ? "param-value" : "hint").Grow().Ellipsis().PassThrough());
		if (s) {
			row.Child(ui::ToolButton(Glyph(Icon::PLAY_ARROW)).Width(20.f).Height(20.f).Tooltip(T("daw.slot.listen")).OnClick([this, data = s->data] { AuditionSample(data); }));
			row.Child(ui::ToolButton(Glyph(Icon::CLOSE)).Width(20.f).Height(20.f).Tooltip(T("daw.slot.clear")).OnClick([this, owner, i] { m_inbox->Post([this, owner, i] { SetSample(owner, i, 0); }); }));
		}
		box.Child(std::move(row));
	}
	return box;
}

ui::WidgetBuilder DawApp::ParamToggle(const Target &target, std::string_view label, std::string_view cls, std::string_view tooltip) {
	return ui::ToggleButton(label)
		.Class("mini")
		.Class(std::string(cls))
		.Width(22.f)
		.Height(20.f)
		.Shrink(0.f)
		.Tooltip(T(tooltip))
		.BindChecked([this, target] { return Value(target) >= 0.5f; })
		.OnClick([this, target] { SetValue(target, Value(target) >= 0.5f ? 0.f : 1.f); });
}

} // namespace daw
