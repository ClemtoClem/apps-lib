// editor_views.cpp — Panneaux centraux : morceau, beats, piano roll, automation.
#include "daw/app.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>

namespace daw {

namespace {

constexpr float kHeaderWidth = 236.f, kToolbarHeight = 36.f, kBeatRow = 46.f;

ui::WidgetBuilder Bar() { return ui::Row().Class("bar").Height(kToolbarHeight).Shrink(0.f).Padding(math::Sides{8.f, 3.f, 8.f, 3.f}).Gap(4.f).AlignItems(ui::Align::Center); }
ui::WidgetBuilder Gap() { return ui::Separator().Vertical().Width(9.f).Height(24.f).Shrink(0.f); }

} // namespace

// ── En-têtes de pistes ──────────────────────────────────────────────────────

std::vector<ui::MenuItem> DawApp::AddTrackMenu(Place place) {
	const auto item = [this](std::string_view key, std::function<void()> run) {
		ui::MenuItem m;
		m.label = T(key);
		m.action = [this, run = std::move(run)] { m_inbox->Post(run); };
		return m;
	};
	if (place == Place::Beat) {
		std::vector<ui::MenuItem> items;
		for (const Preset &preset : FactoryPresets())
			if (preset.category == "daw.category.drums" || preset.state.kind == audio::InstrumentKind::Sampler)
				items.push_back(item(preset.name, [this, &preset] { AddTrack(TrackKind::Instrument, Place::Beat, &preset.state, T(preset.name)); }));
		return items;
	}
	return {
		item("daw.track.instrument", [this] { AddTrack(TrackKind::Instrument, Place::Song); }),
		item("daw.track.beat", [this] { AddTrack(TrackKind::Beat, Place::Song); }),
		item("daw.track.audio", [this] { AddTrack(TrackKind::Audio, Place::Song); }),
		item("daw.track.automation", [this] { AddTrack(TrackKind::Automation, Place::Song); }),
	};
}

std::vector<ui::MenuItem> DawApp::TrackMenu(const Track &track) {
	const Id id = track.id;
	const auto item = [this](std::string_view key, std::function<void()> run) {
		ui::MenuItem m;
		m.label = T(key);
		m.action = [this, run = std::move(run)] { m_inbox->Post(run); };
		return m;
	};
	std::vector<ui::MenuItem> items = {
		item("daw.track.rename", [this, id] {
			const Track *t = P().FindTrack(id);
			AskName("daw.track.rename", t ? t->name : std::string(), [this, id](const std::string &name) {
				if (Track *named = P().FindTrack(id)) {
					named->name = name;
					Commit("rename");
				}
			});
		}),
		item("daw.action.copy", [this, id] {
			m_clipboard = CopyTracks(P(), std::span(&id, 1));
			Say(T("daw.message.copied"));
		}),
		item("daw.action.duplicate", [this, id] {
			if (const Id copy = P().DuplicateTrack(id))
				E().track = copy;
			Commit("duplicate");
		}),
		item("daw.track.up", [this, id] {
			P().MoveTrack(id, -1);
			Commit("move.track");
		}),
		item("daw.track.down", [this, id] {
			P().MoveTrack(id, 1);
			Commit("move.track");
		}),
	};
	ui::MenuItem route;
	route.label = T("daw.track.route");
	for (const ChannelState &c : P().channels) {
		ui::MenuItem to = item("daw.master", [this, id, channel = c.id] {
			if (Track *t = P().FindTrack(id))
				t->channel = channel;
			Commit("route");
		});
		if (c.id != kMaster)
			to.label = c.name;
		to.checkable = true;
		to.checked = track.channel == c.id;
		to.radioGroup = "route";
		route.children.push_back(std::move(to));
	}
	if (track.kind == TrackKind::Instrument || track.kind == TrackKind::Audio)
		items.push_back(std::move(route));
	items.push_back(item("daw.action.delete", [this, id] {
		P().RemoveTrack(id);
		Commit("delete");
	}));
	return items;
}

ui::WidgetBuilder DawApp::MakeTrackHeader(const Track &track, float height) {
	const Id id = track.id;
	const bool sounding = track.kind == TrackKind::Instrument || track.kind == TrackKind::Audio;
	const Icon icon = track.kind == TrackKind::Instrument ? Icon::PIANO : track.kind == TrackKind::Audio ? Icon::GRAPHIC_EQ : track.kind == TrackKind::Beat ? Icon::GRID_VIEW : Icon::SHOW_CHART;
	const auto strip = [id](const char *param) { return Target{Target::Kind::Track, id, 0, param}; };
	ui::WidgetBuilder title = ui::Row().Gap(5.f).AlignItems(ui::Align::Center).Children({
		ui::ImageView(Glyph(icon)).Width(16.f).Height(16.f).Color(NamedColor(track.color)).PassThrough(),
		ui::Text(track.name).Grow().Ellipsis().PassThrough(),
	});
	title.Child(ParamToggle(strip("mute"), "M", "mute", "daw.param.mute"));
	if (track.kind != TrackKind::Automation)
		title.Child(ParamToggle(strip("solo"), "S", "solo", "daw.param.solo"));
	ui::WidgetBuilder body = ui::Column().Grow().Gap(3.f).Padding(math::Sides{6.f, 4.f, 6.f, 3.f}).Justify(ui::Justify::Center).Child(std::move(title));
	if (sounding && height >= 56.f) {
		const auto meter = [this, id] {
			const audio::Strip *s = E().doc.plans.TrackStrip(id);
			const audio::MeterReading r = s ? const_cast<audio::Strip *>(s)->Meter().Read() : audio::MeterReading{};
			return ui::LevelReading{r.peakLeft, r.peakRight, r.rmsLeft, r.rmsRight, false};
		};
		body.Child(ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({
			ParamKnob(strip("volume"), 24.f, false),
			ParamKnob(strip("pan"), 24.f, false),
			ui::LevelMeter({.read = meter, .onResetClip = {}, .horizontal = true}).Grow().Height(12.f),
		}));
	} else if (track.kind == TrackKind::Automation && height >= 50.f) {
		body.Child(ui::Text(TargetName(track.target)).Class("param-name").Ellipsis().PassThrough());
	}
	return ui::Row()
		.Id(std::format("track.{}", id))
		.Class(id == E().track ? "header-active" : "header")
		.Height(height)
		.Width(kHeaderWidth)
		.Shrink(0.f)
		.Border(math::Sides{0.f, 0.f, 1.f, 1.f}, Theme().panelBorder)
		.OnButtonLeft([this, id] { SelectTrack(id); })
		.ContextMenu(TrackMenu(track))
		.Draggable(std::format("track:{}", id))
		.DragLabel(track.name)
		.DropTarget([this, id](const std::string &payload) { m_inbox->Post([this, id, payload] { DropOnTrack(payload, id); }); })
		.Children({ui::Box().Width(4.f).Shrink(0.f).Background(NamedColor(track.color)).PassThrough(), std::move(body)});
}

// ── Morceau ─────────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::MakeSong() {
	Editor &e = E();
	using LaneTool = ui::ClipLanesModel::Tool;
	const auto tool = [&](Icon icon, const char *key, LaneTool value) { return Tool(icon, key, [this, value] { E().lanes.tool = value; }).Selected(e.lanes.tool == value); };
	ui::WidgetBuilder bar = Bar().Children({
		tool(Icon::EDIT, "daw.tool.edit", LaneTool::Edit),
		tool(Icon::SELECT_ALL, "daw.tool.select", LaneTool::Select),
		tool(Icon::CONTENT_CUT, "daw.tool.split", LaneTool::Split),
		tool(Icon::DELETE, "daw.tool.erase", LaneTool::Erase),
		Gap(),
		SnapBox(e.songAxis, "song.snap"),
		ZoomButtons(e.songAxis, "song"),
		Tool(Icon::EXPAND_MORE, "daw.song.height", [this] { E().lanes.laneHeight = E().lanes.laneHeight >= 96.f ? 40.f : E().lanes.laneHeight + 28.f; }),
		Gap(),
		ui::Button(T("daw.song.add")).Icon(Glyph(Icon::ADD)).Height(28.f).DropMenu(AddTrackMenu(Place::Song)),
		Tool(Icon::AUDIO_FILE, "daw.action.import", [this] { Run("import"); }),
		ui::Spacer(),
		ui::Text(T("daw.song.hint")).Class("hint").Ellipsis(),
	});
	ui::WidgetBuilder headers = ui::Column().Width(kHeaderWidth).Shrink(0.f);
	for (const Id id : e.laneTracks)
		headers.Child(MakeTrackHeader(*P().FindTrack(id), e.lanes.laneHeight));
	ui::WidgetBuilder lanes = ui::ClipLanes(e.lanes).Id("song.lanes").Grow().DropTargetAt([this](const std::string &payload, sdl3::FPoint at) {
		const int lane = E().lanes.LaneAt(at);
		const int64_t tick = E().lanes.TickAt(at);
		m_inbox->Post([this, payload, lane, tick] { DropOnSong(payload, lane, tick); });
	});
	ui::WidgetBuilder ruler = ui::TimeRuler(e.songAxis, {.inset = kHeaderWidth,
														  .playhead = [this] { return SongTick(); },
														  .onSeek = [this](int64_t tick) {
															  if (E().doc.scope.mode != PlayScope::Mode::Song)
																  SetScope(PlayScope::Mode::Song);
															  SeekTo(double(tick));
														  },
														  .loop = e.lanes.loop,
														  .onLoop = [this](int64_t from, int64_t to) {
															  P().loopStart = from;
															  P().loopEnd = std::max(to, from + 1);
															  P().loop = true;
														  },
														  .onLoopDone = [this] { Commit("loop"); }});
	// Sous les pistes, la zone vide accepte aussi les dépôts : une piste y naît.
	ui::WidgetBuilder below = ui::Box().Grow().MinHeight(60.f).DropTarget([this](const std::string &payload) { m_inbox->Post([this, payload] { DropOnSong(payload, -1, -1); }); });
	return ui::Column().Children({
		std::move(bar),
		std::move(ruler).Id("song.ruler").Shrink(0.f),
		ui::Scroll().Id("song.scroll").Grow().Child(ui::Column().Children({ui::Row().Shrink(0.f).Children({std::move(headers), std::move(lanes)}), std::move(below)})),
		ui::TimeScrollbar(e.songAxis, kHeaderWidth).Shrink(0.f),
	});
}

/// Aperçu du contenu d'un extrait : notes, motif répété, forme d'onde ou courbe.
void DawApp::PaintClip(Editor &e, sdl3::Canvas &c, const sdl3::FRect &body, const ui::ClipItem &item) {
	const auto it = e.where.find(Id(item.id));
	if (it == e.where.end() || body.w < 3.f || body.h < 6.f)
		return;
	const Track &track = e.doc.project.tracks[it->second.first];
	const Clip &clip = track.clips[it->second.second];
	const float perTick = body.w / float(std::max<int64_t>(1, item.length));
	const sdl3::Color ink = sdl3::WithAlpha(Theme().text, item.muted ? 90 : 210);
	const auto drawNotes = [&](const std::vector<Note> &notes, int low, int high, int64_t from, float y, float h) {
		const float row = h / float(std::max(1, high - low + 1));
		for (const Note &n : notes) {
			const float x = body.x + float(from + n.start) * perTick;
			if (x > body.Right() || from + n.start < 0)
				continue;
			c.FillRect({x, y + float(high - n.key) * row, std::clamp(float(n.length) * perTick - 0.5f, 1.f, body.Right() - x), std::max(1.5f, row - 0.5f)}, ink);
		}
	};
	switch (track.kind) {
		case TrackKind::Instrument: {
			if (clip.notes.empty())
				return;
			const auto [low, high] = std::ranges::minmax(clip.notes, {}, &Note::key);
			drawNotes(clip.notes, std::min(low.key, high.key - 7), high.key, 0, body.y + 2.f, body.h - 4.f);
			break;
		}
		case TrackKind::Beat: {
			std::vector<const Clip *> patterns;
			for (const Track &t : e.doc.project.tracks)
				if (t.place == Place::Beat)
					for (const Clip &p : t.clips)
						if (p.group == track.id && !p.notes.empty())
							patterns.push_back(&p);
			const int64_t length = track.PatternLength();
			if (float(length) * perTick < 6.f)
				return;
			const float row = body.h / float(std::max<size_t>(1, patterns.size()));
			const int64_t phase = ((clip.shift % length) + length) % length;
			for (int64_t base = -phase; base < item.length; base += length) {
				if (base > 0)
					c.FillRect({body.x + float(base) * perTick, body.y, 1.f, body.h}, sdl3::WithAlpha(ink, 70));
				for (size_t i = 0; i < patterns.size(); ++i)
					for (const Note &n : patterns[i]->notes)
						if (const int64_t at = base + n.start; n.start < length && at >= 0 && at < item.length)
							c.FillRect({body.x + float(at) * perTick, body.y + float(i) * row + 1.f, std::max(1.5f, float(track.stepTicks) * perTick * 0.6f), std::max(1.5f, row - 2.f)}, ink);
			}
			break;
		}
		case TrackKind::Audio: {
			const Sample *s = e.doc.project.FindSample(clip.sample);
			if (!s || !s->peaks || s->data->Frames() == 0)
				return;
			const double total = s->data->Seconds(), speed = double(audio::PitchRatio(clip.pitch));
			const double shown = e.doc.project.Seconds(item.length) * speed;
			const float from = float(clip.offset / total), to = float((clip.offset + shown) / total);
			const float width = to > 1.f ? body.w * std::max(0.f, (1.f - from) / (to - from)) : body.w; // la fin du son, puis du silence
			if (width > 0.5f)
				ui::PaintWaveform(c, {body.x, body.y, width, body.h}, s->peaks->low, s->peaks->high, from, std::min(to, 1.f), ink);
			break;
		}
		case TrackKind::Automation: {
			const audio::ParamInfo *info = e.doc.project.Resolve(track.target).second;
			if (!info || clip.points.empty())
				return;
			const math::Curve curve = ToCurve(clip.points);
			size_t hint = 0;
			const math::RepeatZone motif = clip.Motif();
			const int64_t shift = clip.CurveShift(), period = motif.to - motif.from;
			if (motif.Active() && float(period) * perTick >= 4.f) { // un trait à chaque reprise, comme pour les beats
				int64_t join = motif.to - shift;
				if (join <= 0)
					join += (-join / period + 1) * period;
				for (; join < item.length; join += period)
					c.FillRect({body.x + float(join) * perTick, body.y, 1.f, body.h}, sdl3::WithAlpha(ink, 70));
			}
			const auto y = [&](float x) { return body.y + 2.f + (1.f - audio::ToNormalized(*info, curve.ValueAt(float(motif.Fold(double(x / perTick) + double(shift))), hint))) * (body.h - 4.f); };
			for (float x = 0.f; x < body.w; x += 3.f)
				c.Line(body.x + x, y(x), body.x + std::min(x + 3.f, body.w), y(std::min(x + 3.f, body.w)), ink);
			break;
		}
	}
}

// ── Beats ───────────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::MakeBeat() {
	Editor &e = E();
	Project &p = P();
	std::vector<Id> beats;
	std::vector<std::string> names;
	for (const Track &t : p.tracks)
		if (t.kind == TrackKind::Beat) {
			beats.push_back(t.id);
			names.push_back(t.name);
		}
	const auto newBeat = [this] { m_inbox->Post([this] { AddTrack(TrackKind::Beat, Place::Song); }); };
	const Track *beat = p.FindTrack(e.beat);
	if (!beat)
		return ui::Column().Justify(ui::Justify::Center).AlignItems(ui::Align::Center).Gap(12.f).Children({
			ui::EmptyState(Glyph(Icon::GRID_VIEW), T("daw.beat.none"), T("daw.beat.none.text")).Width(420.f),
			ui::PrimaryButton(T("daw.beat.new")).OnClick(newBeat),
		});
	const Id beatId = beat->id;
	constexpr std::array<int64_t, 5> kDivisions = {kBeat / 2, kBeat / 4, kBeat / 8, kBeat / 3, kBeat / 6};
	const auto onBeat = [this, beatId](auto change) {
		if (Track *t = P().FindTrack(beatId)) {
			change(*t);
			for (Track &other : P().tracks) // les motifs suivent la longueur du beat
				if (Clip *c = other.place == Place::Beat ? P().Pattern(other, beatId, false) : nullptr)
					c->length = t->PatternLength();
			Commit("beat.length", "beat.length");
		}
	};
	ui::WidgetBuilder bar = Bar().Children({
		ui::ComboBox().Id("beat.which").Width(170.f).Height(26.f).Options(std::move(names)).BindIndex([this, beats] { return int(std::ranges::find(beats, E().beat) - beats.begin()); },
																										  [this, beats](int i) { SelectTrack(beats[size_t(i)]); }),
		Tool(Icon::ADD, "daw.beat.new", newBeat),
		Tool(Icon::PLAY_ARROW, "daw.beat.play", [this] {
			SetScope(PlayScope::Mode::Beat);
			TogglePlay();
		}),
		Gap(),
		ui::Text(T("daw.beat.steps")).Class("hint"),
		ui::SpinBox(1.f, float(kMaxSteps), 1.f).ShowValue(0).Id("beat.steps").Width(70.f).Height(26.f).BindValue([this] { const Track *t = P().FindTrack(E().beat); return t ? float(t->steps) : 16.f; },
																									  [onBeat](float v) { onBeat([v](Track &t) { t.steps = std::clamp(int(v), 1, kMaxSteps); }); }),
		ui::Text(T("daw.beat.division")).Class("hint"),
		ui::ComboBox().Id("beat.division").Width(84.f).Height(26.f).Options({"1/8", "1/16", "1/32", "1/8t", "1/16t"}).BindIndex(
			[this, kDivisions] {
				const Track *t = P().FindTrack(E().beat);
				const auto it = std::ranges::find(kDivisions, t ? t->stepTicks : kBeat / 4);
				return it == kDivisions.end() ? 1 : int(it - kDivisions.begin());
			},
			[onBeat, kDivisions](int i) { onBeat([ticks = kDivisions[size_t(i)]](Track &t) { t.stepTicks = ticks; }); }),
		Gap(),
		ui::Button(T("daw.beat.add")).Icon(Glyph(Icon::ADD)).Height(28.f).DropMenu(AddTrackMenu(Place::Beat)),
		ui::Button(T("daw.beat.place")).Icon(Glyph(Icon::QUEUE_MUSIC)).Height(28.f).Tooltip(T("daw.beat.place.tip")).OnClick([this, beatId] {
			m_inbox->Post([this, beatId] {
				Track *t = P().FindTrack(beatId);
				int64_t at = 0;
				for (const Clip &c : t->clips)
					at = std::max(at, c.End());
				Clip c;
				c.id = P().NewId();
				c.start = at;
				c.length = t->PatternLength();
				t->clips.push_back(std::move(c));
				Commit("add.clip");
				Say(i18n::Fmt("daw.message.beat.placed", t->name));
			});
		}),
		ui::Spacer(),
		ui::Text(T("daw.beat.hint")).Class("hint").Ellipsis(),
	});

	ui::WidgetBuilder rows = ui::Column();
	for (const Track &t : p.tracks) {
		if (t.place != Place::Beat)
			continue;
		const Id id = t.id;
		const Clip *pattern = p.Pattern(const_cast<Track &>(t), beatId, false);
		// La grille montre la touche de base ; un motif mélodique s'édite au piano roll.
		const bool melodic = pattern && std::ranges::any_of(pattern->notes, [&](const Note &n) { return n.key != t.stepKey || n.start % beat->stepTicks != 0; });
		ui::WidgetBuilder steps;
		if (melodic) {
			steps = ui::Custom([this, id, beatId](sdl3::Canvas &c, const sdl3::FRect &r) {
						Track *track = P().FindTrack(id);
						const Track *owner = P().FindTrack(beatId);
						const Clip *clip = track && owner ? P().Pattern(*track, beatId, false) : nullptr;
						if (!clip || clip->notes.empty())
							return;
						c.FillRoundRect(r, 4.f, Theme().widget);
						const auto [low, high] = std::ranges::minmax(clip->notes, {}, &Note::key);
						const float perTick = r.w / float(owner->PatternLength()), row = (r.h - 6.f) / float(std::max(8, high.key - low.key + 1));
						for (const Note &n : clip->notes)
							if (n.start < owner->PatternLength())
								c.FillRoundRect({r.x + float(n.start) * perTick, r.y + 3.f + float(high.key - n.key) * row, std::max(2.f, float(n.length) * perTick - 1.f), std::max(2.f, row - 1.f)}, 1.5f, NamedColor(track->color));
					})
						.Tooltip(T("daw.beat.melodic"));
		} else {
			steps = ui::StepRow({
				.steps = [this] { const Track *b = P().FindTrack(E().beat); return b ? b->steps : 0; },
				.get = [this, id, beatId](int step) {
					Track *track = P().FindTrack(id);
					const Track *b = P().FindTrack(beatId);
					const Clip *clip = track && b ? P().Pattern(*track, beatId, false) : nullptr;
					if (clip)
						for (const Note &n : clip->notes)
							if (n.start == b->stepTicks * step)
								return n.velocity;
					return 0.f;
				},
				.set = [this, id, beatId](int step, float value) {
					Track *track = P().FindTrack(id);
					const Track *b = P().FindTrack(beatId);
					Clip *clip = track && b ? P().Pattern(*track, beatId, true) : nullptr;
					if (!clip)
						return;
					const int64_t at = b->stepTicks * step, length = b->stepTicks;
					const bool fresh = std::erase_if(clip->notes, [&](const Note &n) { return n.start == at; }) == 0;
					if (value > 0.f) {
						clip->notes.push_back({at, length, track->stepKey, value, 0.f});
						if (fresh && !m_engine->Playing()) { // on entend le pas que l'on pose
							m_engine->NoteOn(id, uint8_t(track->stepKey), value);
							m_engine->NoteOff(id, uint8_t(track->stepKey));
						}
					}
				},
				.onCommit = [this] { Commit("steps"); },
				.playing = [this] { return BeatStep(); },
				.group = int(std::max<int64_t>(1, kBeat / beat->stepTicks)),
				.color = NamedColor(t.color),
			});
		}
		rows.Child(ui::Row().Height(kBeatRow).Shrink(0.f).AlignItems(ui::Align::Center).Children({
			MakeTrackHeader(t, kBeatRow),
			std::move(steps).Id(std::format("steps.{}", id)).Grow().Height(kBeatRow - 10.f).Margin(math::Sides{8.f, 0.f, 4.f, 0.f}),
			Tool(Icon::PIANO, "daw.beat.roll", [this, id, beatId] {
				m_inbox->Post([this, id, beatId] {
					Track *track = P().FindTrack(id);
					if (!track)
						return;
					const Clip *clip = P().Pattern(*track, beatId, true);
					const Id opened = clip->id;
					Commit("add.clip");
					OpenClip(opened);
				});
			}),
		}));
	}
	if (p.TracksIn(Place::Beat).empty())
		rows.Child(ui::EmptyState(Glyph(Icon::ALBUM), T("daw.beat.empty"), T("daw.beat.empty.text")));
	return ui::Column()
		.DropTarget([this](const std::string &payload) {
			m_inbox->Post([this, payload] {
				if (payload.starts_with("preset:") || payload.starts_with("soundfont:")) {
					m_focusPanel = "beat";
					DropOnTrack(payload, 0);
				} else if (payload.starts_with("file:") && IsSoundFont(payload.substr(5))) {
					DropOnTrack(payload, 0);
				} else if (payload.starts_with("sample:") || payload.starts_with("file:")) { // un son devient un fût
					const InstrumentState sampler = FactoryState("sampler");
					DropOnTrack(payload, AddTrack(TrackKind::Instrument, Place::Beat, &sampler));
				}
			});
		})
		.Children({std::move(bar), ui::Scroll().Id("beat.scroll").Grow().Child(std::move(rows))});
}

// ── Piano roll ──────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::MakeRoll() {
	Editor &e = E();
	using NoteTool = ui::NoteGridModel::Tool;
	const auto tool = [&](Icon icon, const char *key, NoteTool value) { return Tool(icon, key, [this, value] { E().notes.tool = value; }).Selected(e.notes.tool == value); };
	const auto it = e.where.find(e.noteClip);
	const std::string name = it == e.where.end() ? T("daw.roll.none") : P().tracks[it->second.first].name;
	const auto small = [this](std::string_view label, std::string_view tip, std::function<void()> run) { return ui::Button(label).Class("seg").Height(26.f).Tooltip(T(tip)).OnClick(std::move(run)); };
	ui::WidgetBuilder bar = Bar().Children({
		tool(Icon::EDIT, "daw.tool.draw", NoteTool::Draw),
		tool(Icon::SELECT_ALL, "daw.tool.select", NoteTool::Select),
		tool(Icon::DELETE, "daw.tool.erase", NoteTool::Erase),
		Gap(),
		SnapBox(e.rollAxis, "roll.snap"),
		ZoomButtons(e.rollAxis, "pianoroll"),
		Gap(),
		small(T("daw.action.quantize"), "daw.roll.quantize.tip", [this] { Quantize(); }),
		small("−12", "daw.action.octave_down", [this] { E().notes.Transpose(-12); }),
		small("−1", "daw.action.transpose_down", [this] { E().notes.Transpose(-1); }),
		small("+1", "daw.action.transpose_up", [this] { E().notes.Transpose(1); }),
		small("+12", "daw.action.octave_up", [this] { E().notes.Transpose(12); }),
		small("♪−", "daw.roll.softer", [this] { E().notes.ScaleVelocity(1.f / 1.15f); }),
		small("♪+", "daw.roll.louder", [this] { E().notes.ScaleVelocity(1.15f); }),
		Tool(Icon::LAYERS, "daw.roll.ghosts", [this] {
			m_ghosts = !m_ghosts;
			E().syncedCurve = 0; // fait relire les modèles de vue
			E().synced = 0;
		}).Selected(m_ghosts),
		Tool(Icon::PLAY_ARROW, "daw.roll.play", [this] {
			SetScope(PlayScope::Mode::Clip);
			TogglePlay();
		}),
		ui::Spacer(),
		ui::Text(name).Bold().Ellipsis(),
	});
	return ui::Column().Children({
		std::move(bar),
		ui::TimeRuler(e.rollAxis, {.inset = ui::kKeyColumnWidth,
									.playhead = [this] { return ClipPlayhead(E().noteClip); },
									.onSeek = [this](int64_t tick) {
										const Clip *c = E().ClipAt(E().noteClip);
										if (!c)
											return;
										const bool song = E().doc.scope.mode == PlayScope::Mode::Song && c->group == 0;
										SeekTo(double(song ? c->start + tick : std::min(tick, c->length - 1)));
									}}).Shrink(0.f),
		ui::NoteGrid(e.notes).Id("roll.grid").Grow(),
		ui::TimeScrollbar(e.rollAxis, ui::kKeyColumnWidth).Shrink(0.f),
	});
}

// ── Automation ──────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::MakeAutomation() {
	Editor &e = E();
	const auto it = e.where.find(e.curveClip);
	const Track *track = it == e.where.end() ? nullptr : &P().tracks[it->second.first];
	const auto shape = [&](const char *key, math::CurveKeyKind kind) {
		return ui::ToggleButton(T(key)).Class("seg").Height(26.f).BindChecked([this, kind] { return E().curve.newKind == kind; }).OnClick([this, kind] { E().curve.SetKind(kind); });
	};
	ui::WidgetBuilder bar = Bar().Children({
		ui::Text(T("daw.automation.shape")).Class("hint"),
		shape("daw.shape.linear", math::CurveKeyKind::Linear),
		shape("daw.shape.exponential", math::CurveKeyKind::Exponential),
		shape("daw.shape.smooth", math::CurveKeyKind::Smooth),
		shape("daw.shape.constant", math::CurveKeyKind::Constant),
		Gap(),
		SnapBox(e.curveAxis, "curve.snap"),
		ui::ToolButton(Glyph(Icon::REPEAT)).Id("curve.repeat").Width(26.f).Height(26.f).Shrink(0.f).Tooltip(T("daw.automation.repeat")).BindChecked([this] {
			const Clip *c = E().ClipAt(E().curveClip);
			return c && c->Motif().Active();
		}).OnClick([this] {
			if (const Clip *c = E().ClipAt(E().curveClip))
				RepeatMotif(c->id, !c->Motif().Active());
		}),
		ZoomButtons(e.curveAxis, "automation"),
		ui::Spacer(),
		ui::Text(track ? TargetName(track->target) : T("daw.automation.hint")).Bold().Ellipsis(),
	});
	return ui::Column().Children({
		std::move(bar),
		ui::Text(T("daw.automation.gestures")).Class("hint").Height(18.f).Shrink(0.f).Padding(math::Sides{8.f, 1.f, 8.f, 1.f}).Ellipsis().Tooltip(T("daw.automation.gestures")),
		ui::TimeRuler(e.curveAxis, {.inset = ui::kKeyColumnWidth,
									 .playhead = [this] { return ClipPlayhead(E().curveClip); },
									 .onSeek = [this](int64_t tick) {
										 const Clip *c = E().ClipAt(E().curveClip);
										 if (!c)
											 return;
										 int64_t at = tick - c->CurveShift();
										 if (const math::RepeatZone m = c->Motif(); m.Active() && at < 0 && tick >= m.from && tick < m.to) // déjà passé au début de l'extrait : à la reprise
											 at += (-at + m.to - m.from - 1) / (m.to - m.from) * (m.to - m.from);
										 SeekTo(double(c->start + std::max<int64_t>(at, 0)));
									 },
									 .loop = e.curve.loop,
									 .onLoop = [this](int64_t from, int64_t to) {
										 if (Clip *c = P().FindClip(E().curveClip))
											 c->RepeatMotif(from, to);
									 },
									 .onLoopDone = [this] { Commit("repeat"); }}).Id("curve.ruler").Shrink(0.f),
		ui::CurveEditor(e.curve).Id("curve.editor").Grow(),
		ui::TimeScrollbar(e.curveAxis, ui::kKeyColumnWidth).Shrink(0.f),
	});
}

} // namespace daw
