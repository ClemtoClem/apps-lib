/// Éditeurs temporels, liaisons calculées, capture du pointeur, vue ancrable.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <span>
#include <string>

#include <ui/dock_view.hpp>
#include <ui/meters.hpp>
#include <ui/paint.hpp>
#include <ui/radar.hpp>
#include <ui/timeline.hpp>
#include <ui/ui.hpp>

#include "ui_fixture.hpp"

namespace {

/// Interface d'un seul widget plein cadre, pilotée à la souris.
struct Stage {
	uitest::Fixture f;
	ui::Context immediate;
	std::optional<ui::Ui> ui;

	Stage() : immediate(f.canvas, f.events) {
		ui.emplace(f.canvas, f.events);
		ui->SetImmediateContext(&immediate);
	}
	void Show(ui::WidgetBuilder root) {
		ui->Root(std::move(root));
		Frame();
		Frame();
	}
	void Frame() {
		f.canvas.Begin();
		ui->Present(0.016f, sdl3::FRect{0, 0, uitest::kW, uitest::kH});
		f.canvas.End();
	}
	void Drag(sdl3::FPoint a, sdl3::FPoint b, uint8_t button = SDL_BUTTON_LEFT) {
		uitest::Motion(f, a.x, a.y);
		Frame();
		uitest::Mouse(f, a.x, a.y, button, true);
		Frame();
		uitest::Motion(f, (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
		Frame();
		uitest::Motion(f, b.x, b.y);
		Frame();
		uitest::Mouse(f, b.x, b.y, button, false);
		Frame();
	}
	void Click(sdl3::FPoint p, uint8_t button = SDL_BUTTON_LEFT) { Drag(p, p, button); }
	/// Attend que le prochain appui ne compte plus comme un double-clic.
	void Rest() {
		for (int i = 0; i < 30; ++i) {
			f.events.Poll();
			Frame();
		}
	}
};

} // namespace

TEST(TimeAxis, SnapZoomFollow) {
	ui::TimeAxis axis;
	axis.snap = 12;
	CHECK_EQ(axis.Snap(17.9), 12);
	CHECK_EQ(axis.Snap(18.1), 24);
	CHECK_EQ(axis.SnapDown(23.9), 12);
	CHECK_EQ(axis.Snap(-50.0), 0);
	const sdl3::FRect area{100, 0, 500, 100};
	axis.scroll = 96;
	const double under = axis.TickAt(300, area);
	axis.Zoom(2.0, 300, area);
	CHECK_NEAR(axis.TickAt(300, area), under, 1e-9); // le tick sous la souris ne bouge pas
	axis.Follow(5000, 500);
	CHECK(axis.scroll > 4000 && axis.scroll <= 5000);
}

TEST(Binding, ComputedValuesFollowAndWriteBack) {
	Stage s;
	if (!s.f.ok)
		return;
	std::vector<float> values = {0.25f};
	std::string text = "un";
	int writes = 0;
	s.Show(ui::Column().Children({
		ui::Knob(0.f, 1.f).Id("k").Width(80.f).Height(80.f).Default(0.5f).BindValue([&] { return values[0]; }, [&](float v) {
			values[0] = v;
			++writes;
		}),
		ui::Text("").Id("t").BindText([&] { return text; }),
	}));
	CHECK_EQ(s.ui->Find("k").Peek()->value, 0.25f);
	values.assign(1000, 0.75f); // la donnée a changé d'adresse
	text = "deux";
	s.Frame();
	CHECK_EQ(s.ui->Find("k").Peek()->value, 0.75f);
	CHECK_EQ(s.ui->Find("t").Peek()->text, "deux");
	CHECK_EQ(writes, 0);
	const sdl3::FRect k = s.ui->Find("k").Bounds();
	const sdl3::FPoint c{k.x + k.w * 0.5f, k.y + k.h * 0.5f};
	s.Drag(c, {c.x, c.y + 50.f}); // 50 px vers le bas : un quart de course, relatif au point saisi
	CHECK_NEAR(values[0], 0.5f, 0.01f);
	CHECK(writes > 0);
	values[0] = 0.9f;
	s.Rest();
	s.Click(c);
	s.Click(c); // double-clic : valeur par défaut
	CHECK_NEAR(values[0], 0.5f, 1e-4f);
}

TEST(Pointer, CaptureOutsideTheWidget) {
	Stage s;
	if (!s.f.ok)
		return;
	int moves = 0, releases = 0, clicks = 0;
	s.Show(ui::Column().Children({ui::Custom([](sdl3::Canvas &, const sdl3::FRect &) {}).Id("pad").Width(100.f).Height(100.f).CapturePointer().OnMouseEvent([&](const ui::PointerEvent &e) {
		moves += e.kind == ui::PointerEvent::Kind::Move && e.position.x > 200.f ? 1 : 0;
		releases += e.kind == ui::PointerEvent::Kind::Release ? 1 : 0;
		clicks = e.kind == ui::PointerEvent::Kind::Press ? e.clicks : clicks;
	})}));
	s.Drag({50, 50}, {400, 400});
	CHECK(moves > 0);
	CHECK_EQ(releases, 1);
	CHECK_EQ(clicks, 1);
	s.Rest();
	s.Click({50, 50});
	s.Click({50, 50});
	CHECK_EQ(clicks, 2);
}

TEST(NoteGrid, DrawResizeMoveErase) {
	Stage s;
	if (!s.f.ok)
		return;
	ui::TimeAxis axis;
	axis.scale = 2.0;
	axis.snap = 12;
	ui::NoteGridModel m;
	m.axis = &axis;
	int commits = 0, previews = 0;
	m.onCommit = [&] { ++commits; };
	m.onPreview = [&](int, float) { ++previews; };
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::NoteGrid(m).Grow()}));
	const auto at = [&](double tick, int key) { return sdl3::FPoint{axis.X(tick, m.grid), m.KeyY(key) + m.keyHeight * 0.5f}; };
	s.Click(at(50, 60));
	CHECK_EQ(m.notes.size(), 1u);
	CHECK_EQ(m.notes[0].start, 48);
	CHECK_EQ(m.notes[0].length, 48);
	CHECK_EQ(m.notes[0].key, 60);
	CHECK_EQ(commits, 1);
	CHECK_EQ(previews, 1);
	s.Drag(at(94.5, 60), at(119, 60)); // bord droit : +24
	CHECK_EQ(m.notes[0].length, 72);
	s.Drag(at(60, 60), at(84, 63)); // corps : +24 ticks, +3 demi-tons
	CHECK_EQ(m.notes[0].start, 72);
	CHECK_EQ(m.notes[0].key, 63);
	CHECK_EQ(commits, 3);
	m.SelectAll(true);
	m.Transpose(-3);
	CHECK_EQ(m.notes[0].key, 60);
	m.notes[0].start = 70;
	m.Quantize(24);
	CHECK_EQ(m.notes[0].start, 72);
	m.Transpose(100); // hors du clavier : refusé en bloc
	CHECK_EQ(m.notes[0].key, 60);
	const auto copy = m.Selection();
	m.Paste(copy, 192);
	CHECK_EQ(m.notes.size(), 2u);
	CHECK_EQ(m.notes[1].start, 192);
	s.Click(at(80, 60), SDL_BUTTON_RIGHT);
	CHECK_EQ(m.notes.size(), 1u);
	CHECK_EQ(m.notes[0].start, 192);
}

TEST(ClipLanes, MoveTrimAndRejectLane) {
	Stage s;
	if (!s.f.ok)
		return;
	ui::TimeAxis axis;
	axis.scale = 1.0;
	ui::ClipLanesModel m;
	m.axis = &axis;
	m.lanes = 3;
	m.clips.resize(1);
	m.clips[0].id = 7;
	m.clips[0].start = 48;
	m.clips[0].length = 96;
	std::vector<ui::ClipItem> got;
	bool copies = false;
	uint64_t opened = 0;
	m.onCommit = [&](std::span<const ui::ClipItem> c, bool d) {
		got.assign(c.begin(), c.end());
		copies = d;
	};
	m.onOpen = [&](uint64_t id) { opened = id; };
	m.accepts = [](const ui::ClipItem &, int lane) { return lane != 2; };
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::ClipLanes(m)}));
	s.Drag({100, 30}, {148, 94}); // +48 ticks, une piste plus bas
	CHECK_EQ(got.size(), 1u);
	CHECK_EQ(got[0].start, 96);
	CHECK_EQ(got[0].lane, 1);
	CHECK(!copies);
	CHECK_EQ(m.clips[0].start, 48); // l'application garde la main
	s.Rest();
	s.Drag({100, 30}, {100, 160}); // piste refusée : l'extrait reste où il est
	CHECK_EQ(got[0].start, 96);
	s.Rest();
	s.Drag({50, 30}, {98, 30}); // bord gauche : −48
	CHECK_EQ(got[0].start, 96);
	CHECK_EQ(got[0].length, 48);
	CHECK_EQ(got[0].trimmed, 48);
	s.Rest();
	s.Click({100, 30});
	s.Click({100, 30});
	CHECK_EQ(opened, 7u);
}

TEST(CurveEditor, PointsStayOrdered) {
	Stage s;
	if (!s.f.ok)
		return;
	ui::TimeAxis axis;
	axis.scale = 2.0;
	axis.snap = 1;
	ui::CurveModel m;
	m.axis = &axis;
	int commits = 0;
	m.onCommit = [&] { ++commits; };
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::CurveEditor(m).Grow()}));
	const auto at = [&](double tick, float v) { return sdl3::FPoint{axis.X(tick, m.area), m.area.Bottom() - v * m.area.h}; };
	s.Click(at(10, 0.25f));
	s.Click(at(100, 0.75f));
	CHECK_EQ(m.points.size(), 2u);
	CHECK_NEAR(m.ValueAt(55), 0.5f, 0.01f);
	s.Drag(at(10, 0.25f), at(200, 0.5f)); // ne dépasse pas son voisin
	CHECK_EQ(m.points[0].tick, 99);
	CHECK_NEAR(m.points[0].value, 0.5f, 0.01f);
	s.Click(at(100, 0.75f), SDL_BUTTON_RIGHT);
	CHECK_EQ(m.points.size(), 1u);
	CHECK_EQ(commits, 4);
}

TEST(TimeAxis, PositionsReadAndWritten) {
	ui::TimeAxis axis; // 48 ticks par temps, 4 temps
	CHECK_EQ(axis.Format(0), std::string("1.1.00"));
	CHECK_EQ(axis.Format(192 * 2 + 48 + 30), std::string("3.2.30"));
	CHECK_EQ(axis.Format(0, 3), std::string("001.1.00"));
	for (const int64_t t : {0, 7, 48, 191, 192, 5000})
		CHECK_EQ(axis.Parse(axis.Format(t)).value_or(-1), t);
	CHECK_EQ(axis.Parse("2").value_or(-1), 192);
	CHECK_EQ(axis.Parse("1.3").value_or(-1), 96);
	CHECK_EQ(axis.Parse(" 1 , 1 : 30 ").value_or(-1), 30);
	CHECK_EQ(axis.Parse("1 2 5").value_or(-1), 53);
	CHECK_EQ(axis.Parse("1.1.96").value_or(-1), 96); // déborde sur les temps suivants
	for (const char *text : {"", " ", ".", "1.", ".1", "1..2", "0", "1.0", "-1", "1.1.-2", "a", "1.1.1.1", "1.1x", "99999999999999999999"})
		CHECK(!axis.Parse(text));
	axis.ticksPerBeat = 24; // 6/8
	axis.beatsPerBar = 6;
	CHECK_EQ(axis.Parse("2.4.05").value_or(-1), 144 + 72 + 5);
}

/// Points hors de la grille, sélection déplacée ou répétée, double-clic.
TEST(CurveEditor, OffGridBlocksAndDoubleClick) {
	Stage s;
	if (!s.f.ok)
		SKIP("affichage indisponible");
	ui::TimeAxis axis;
	axis.scale = 2.0;
	axis.snap = 48;
	ui::CurveModel m;
	m.axis = &axis;
	int commits = 0, edited = -1;
	sdl3::FRect box;
	m.onCommit = [&] { ++commits; };
	m.onEdit = [&](int i, sdl3::FRect at) {
		edited = i;
		box = at;
	};
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::CurveEditor(m).Grow()}));
	const auto at = [&](double tick, float v) { return sdl3::FPoint{axis.X(tick, m.area), m.area.Bottom() - v * m.area.h}; };
	const auto ticks = [&] {
		std::vector<int64_t> out;
		for (const ui::CurvePoint &p : m.points)
			out.push_back(p.tick);
		return out;
	};
	using Ticks = std::vector<int64_t>;
	s.Click(at(30, 0.5f)); // aimanté au temps
	CHECK(ticks() == Ticks({48}));
	s.Rest();
	uitest::KeyDown(s.f, SDLK_LALT, false, SDL_KMOD_LALT);
	s.Click(at(30, 0.5f)); // Alt : là où est la souris
	CHECK(ticks() == Ticks({30, 48}));
	s.Rest();
	s.Drag(at(48, 0.5f), at(61, 0.5f));
	CHECK(ticks() == Ticks({30, 61}));
	uitest::KeyUp(s.f, SDLK_LALT);
	s.Rest();
	// Aimant actif : monter un point hors grille ne le ramène pas sur la grille.
	s.Drag(at(61, 0.5f), at(61, 0.8f));
	CHECK(ticks() == Ticks({30, 61}));
	CHECK_NEAR(m.points[1].value, 0.8f, 0.01f);
	axis.magnet = false;
	s.Rest();
	s.Click(at(100, 0.25f));
	CHECK(ticks() == Ticks({30, 61, 100}));
	axis.magnet = true;

	// Maj + glisser encadre ; saisir un point choisi emmène les autres, sans dépasser les voisins.
	uitest::KeyDown(s.f, SDLK_LSHIFT, false, SDL_KMOD_LSHIFT);
	s.Drag(at(20, 0.95f), at(70, 0.3f));
	uitest::KeyUp(s.f, SDLK_LSHIFT);
	CHECK(m.points[0].selected && m.points[1].selected && !m.points[2].selected);
	CHECK_EQ(m.points.size(), 3u);
	s.Rest();
	axis.magnet = false;
	s.Drag(at(30, 0.5f), at(40, 0.6f));
	CHECK(ticks() == Ticks({40, 71, 100}));
	CHECK_NEAR(m.points[1].value, 0.9f, 0.01f);
	s.Rest();
	s.Drag(at(40, 0.6f), at(140, 0.6f));
	CHECK(ticks() == Ticks({68, 99, 100}));

	// Répétition : la copie part de la graduation suivante et remplace ce qu'elle recouvre.
	axis.magnet = true;
	m.points = {{0, 0.2f, math::CurveKeyKind::Smooth, true}, {30, 1.f, math::CurveKeyKind::Constant, true}, {60, 0.5f}, {200, 0.5f}};
	m.DuplicateSelection();
	CHECK(ticks() == Ticks({0, 30, 48, 78, 200}));
	CHECK(m.points[2].kind == math::CurveKeyKind::Smooth && m.points[3].kind == math::CurveKeyKind::Constant);
	CHECK(!m.points[0].selected && m.points[2].selected && m.points[3].selected);
	m.SelectAll(false);
	const int before = commits;
	m.DuplicateSelection(); // rien de choisi : rien
	CHECK_EQ(commits, before);

	// Double-clic sur un point : édition, sans ajout ni déplacement ; le second appui ne valide rien.
	s.Rest();
	s.Click(at(30, 1.f));
	CHECK_EQ(edited, -1);
	s.Click(at(30, 1.f));
	CHECK_EQ(edited, 1);
	CHECK(box.Contains(at(30, 1.f).x, at(30, 1.f).y));
	CHECK_EQ(m.points.size(), 5u);
	CHECK_EQ(commits, before);
	CHECK(m.drag < 0);

	// Placement exact : un tick occupé est refusé, dépasser un voisin garde l'ordre.
	CHECK(!m.Place(1, 48, 0.3f));
	CHECK(!m.Place(1, -1, 0.3f));
	CHECK_EQ(commits, before);
	CHECK(m.Place(1, 131, 0.3f));
	CHECK(ticks() == Ticks({0, 48, 78, 131, 200}));
	CHECK_NEAR(m.points[3].value, 0.3f, 1e-6f);
	CHECK_EQ(commits, before + 1);
}

TEST(Meters, FaderStepsAndPiano) {
	Stage s;
	if (!s.f.ok)
		return;
	float fader = 0.5f;
	std::vector<float> steps(16, 0.f);
	std::vector<int> played;
	int released = 0;
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({
		ui::Fader({.get = [&] { return fader; }, .set = [&](float v) { fader = v; }}).Id("f").Height(222.f).Width(60.f),
		ui::StepRow({.steps = [&] { return int(steps.size()); }, .get = [&](int i) { return steps[size_t(i)]; }, .set = [&](int i, float v) { steps[size_t(i)] = v; }}).Id("s").Height(40.f).Width(640.f),
		ui::PianoKeyboard({.firstKey = 60, .lastKey = 71, .onNote = [&](int k, float) { played.push_back(k); }, .onRelease = [&](int) { ++released; }}).Id("p").Height(100.f).Width(700.f),
		ui::LevelMeter({.read = [] { return ui::LevelReading{0.5f, 0.5f, 0.2f, 0.2f, true}; }}).Height(40.f).Width(20.f),
	}));
	s.Drag({30, 111}, {30, 61}); // 50 px sur 200
	CHECK_NEAR(fader, 0.75f, 0.01f);
	const sdl3::FRect row = s.ui->Find("s").Bounds();
	s.Drag({row.x + 20.f, row.y + 20.f}, {row.x + 100.f, row.y + 20.f}); // le glissé peint trois pas
	CHECK(steps[0] > 0.f && steps[1] > 0.f && steps[2] > 0.f && steps[3] == 0.f);
	const sdl3::FRect p = s.ui->Find("p").Bounds();
	s.Drag({p.x + 50.f, p.y + 90.f}, {p.x + 150.f, p.y + 90.f});
	CHECK_EQ(played.size(), 2u);
	CHECK_EQ(played[0], 60);
	CHECK_EQ(played[1], 62);
	CHECK_EQ(released, 2);
}

TEST(Radar, VerticesFollowTheirAxis) {
	Stage s;
	if (!s.f.ok)
		return;
	std::vector<float> v(4, 50.f); // branches vers le haut, la droite, le bas, la gauche
	int resets = 0, shown = 0;
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({
		ui::RadarChart({.labels = {"a", "b", "c", "d"},
						.series = {{.get = [&](size_t i) { return v[i]; }}, {.get = [&](size_t) { ++shown; return 80.f; }, .filled = false}},
						.step = 5.f,
						.onChange = [&](size_t i, float x) { v[i] = x; },
						.onReset = [&](size_t) { ++resets; }}).Id("r").Width(400.f).Height(400.f),
		ui::RadarChart({.axes = 4, .series = {{.get = [&](size_t i) { return v[i]; }}}}).Id("vignette").Width(60.f).Height(60.f),
	}));
	CHECK(shown > 0);
	const sdl3::FRect r = s.ui->Find("r").Bounds();
	const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
	s.Drag({cx, cy - 60.f}, {cx + 40.f, cy - 199.f}); // le sommet reste sur sa branche et s'arrête au bord
	CHECK_NEAR(v[0], 100.f, 0.01f);
	CHECK_NEAR(v[1], 50.f, 0.01f);
	s.Drag({cx + 60.f, cy}, {cx, cy});
	CHECK_NEAR(v[1], 0.f, 0.01f);
	s.Drag({cx, cy}, {cx, cy + 100.f}); // parti du centre, la direction du geste choisit la branche
	CHECK(v[2] > 50.f && v[2] < 100.f);
	CHECK_NEAR(std::fmod(v[2], 5.f), 0.f, 0.01f);
	CHECK_NEAR(v[3], 50.f, 0.01f);
	const std::vector<float> before = v;
	s.Drag({r.x + 3.f, r.y + 3.f}, {cx, cy + 20.f}); // hors du graphique : rien
	const sdl3::FRect small = s.ui->Find("vignette").Bounds();
	s.Drag({small.x + 30.f, small.y + 10.f}, {small.x + 30.f, small.y + 28.f}); // lecture seule
	CHECK(v == before);
	CHECK_EQ(resets, 0);
}

TEST(ContextMenu, OpensFromCode) {
	Stage s;
	if (!s.f.ok)
		return;
	int chosen = 0;
	ui::MenuItem one, two;
	one.label = "un";
	one.action = [&] { chosen = 1; };
	two.label = "deux";
	two.action = [&] { chosen = 2; };
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::Box().Id("menu").Height(0.f).ContextMenu({one, two}), ui::Box().Id("nu").Height(20.f)}));
	CHECK(!s.ui->OpenMenu("absent", {0, 0}));
	CHECK(!s.ui->OpenMenu("nu", {0, 0})); // sans menu
	CHECK(s.ui->OpenMenu("menu", {300, 100}));
	CHECK(s.ui->MenuOpen("menu") && !s.ui->MenuOpen("nu"));
	s.Click({320, 100 + 26 + 13});
	CHECK_EQ(chosen, 2);
	CHECK(!s.ui->MenuOpen("menu"));
}

TEST(TimeRuler, RightButtonMovesTheNearestLoopEdge) {
	Stage s;
	if (!s.f.ok)
		return;
	ui::TimeAxis axis;
	axis.scale = 1.0;
	axis.snap = 10;
	int64_t from = 100, to = 300, seek = -1;
	int done = 0;
	ui::TimeRulerOptions o;
	o.onSeek = [&](int64_t t) { seek = t; };
	o.loop = [&](int64_t &a, int64_t &b) {
		a = from;
		b = to;
		return true;
	};
	o.onLoop = [&](int64_t a, int64_t b) {
		from = a;
		to = b;
	};
	o.onLoopDone = [&] { ++done; };
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::TimeRuler(axis, std::move(o))}));
	s.Click({352, 10}, SDL_BUTTON_RIGHT);
	CHECK(from == 100 && to == 350 && done == 1);
	s.Drag({110, 10}, {50, 10}, SDL_BUTTON_RIGHT); // attrapée près de la borne
	CHECK(from == 50 && to == 350 && done == 2);
	s.Drag({50, 10}, {500, 10}, SDL_BUTTON_RIGHT); // les bornes se croisent
	CHECK(from == 350 && to == 500 && done == 3);
	s.Click({500, 10}, SDL_BUTTON_RIGHT); // déjà en place : rien à valider
	CHECK_EQ(done, 3);
	from = to = 0; // aucune zone : le glissé en trace une
	s.Drag({200, 10}, {260, 10}, SDL_BUTTON_RIGHT);
	CHECK(from == 200 && to == 260);
	CHECK_EQ(seek, -1);
	s.Click({90, 10});
	CHECK_EQ(seek, 90);
}

TEST(Meters, GaugeAndPhaseScopeReadEveryFrame) {
	Stage s;
	if (!s.f.ok)
		return;
	float value = -6.f;
	int reads = 0, texts = 0, scopes = 0;
	size_t length = 0;
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({
		ui::Gauge({.read = [&] { ++reads; return value; }, .min = -24.f, .max = 0.f, .text = [&](float v) { ++texts; CHECK_EQ(v, value); return std::string("x"); }, .fromRight = true}).Height(18.f),
		ui::PhaseScope([&](std::span<float> pairs) { ++scopes; length = pairs.size(); std::ranges::fill(pairs, 0.5f); }, 64).Height(120.f).Width(120.f),
	}));
	CHECK(reads > 0 && texts > 0 && scopes > 0);
	CHECK_EQ(length, size_t{128});
	const int before = reads;
	value = 90.f; // hors bornes : la barre s'arrête au bord, le texte dit vrai
	s.Frame();
	CHECK(reads > before);
}

TEST(Switch, LabelFitsItsOwnWidth) {
	Stage s;
	if (!s.f.ok)
		return;
	const std::string label = "Recompiler en direct";
	s.Show(ui::Row().Width(800.f).Height(40.f).AlignItems(ui::Align::Center).Children({ui::Switch(label).Id("s").FontSize(14.f), ui::Spacer()}));
	CHECK(s.ui->Find("s").Bounds().w >= ui::paint::kSwitchW + 10.f + s.f.canvas.MeasureText(label, 14.f));
}

TEST(DockView, MoveToggleAndPersist) {
	using Side = ui::DockLayout::Side;
	ui::DockView dock;
	dock.catalog = {{"a", "A"}, {"b", "B"}, {"c", "C"}};
	dock.Reset({{ui::DockRegion({"a"}, "a", 280), ui::DockRegion({"b"}, "b", 0), ui::DockRegion({}, "", 280, false), ui::DockRegion({"c"}, "c", 200)}});
	CHECK(dock.TakeChanged());
	dock.Move("b", Side::Left); // dernier onglet du centre : il reste
	CHECK(dock.layout.Find("b") == Side::Center);
	dock.Move("a", Side::Center);
	CHECK(dock.layout.Find("a") == Side::Center);
	CHECK(!dock.layout.Visible(Side::Left));
	CHECK(dock.Shown("a") && !dock.Shown("b"));
	dock.Toggle("c");
	CHECK(!dock.Shown("c"));
	dock.Toggle("c");
	CHECK(dock.Shown("c"));
	const auto file = std::filesystem::temp_directory_path() / "ui-dock-view-test.json";
	dock.bottom = 0.5f;
	CHECK(dock.Save(file, 3));
	ui::DockView other;
	other.catalog = dock.catalog;
	CHECK(!other.Load(file, 4)); // version plus récente attendue
	CHECK(other.Load(file, 3));
	CHECK(other.layout.Find("a") == Side::Center);
	CHECK_NEAR(other.bottom, 0.5f, 1e-3f);
	std::filesystem::remove(file);
}

TEST(DragDrop, PositionAndClickDoNotMix) {
	Stage s;
	if (!s.f.ok)
		return;
	std::string got;
	sdl3::FPoint where{};
	s.Show(ui::Row().Children({ui::Button("src").Id("src").Width(100.f).Height(100.f).Draggable("sample:1"), ui::Box().Id("dst").Width(300.f).Height(300.f).DropTargetAt([&](const std::string &p, sdl3::FPoint at) {
		got = p;
		where = at;
	})}));
	s.Click({50, 50});
	CHECK(got.empty());
	s.Drag({50, 50}, {200, 80});
	CHECK_EQ(got, "sample:1");
	CHECK_NEAR(where.x, 200.f, 0.5f);
	CHECK(s.ui->DragPayload().empty());
}

TEST(TimeRuler, MarkersAreDraggedAndClickedThrough) {
	Stage s;
	if (!s.f.ok)
		SKIP("affichage indisponible");
	ui::TimeAxis axis;
	axis.scale = 1.0;
	axis.snap = 10;
	int64_t from = 100, to = 300, seek = -1;
	int done = 0;
	ui::TimeRulerOptions o;
	o.onSeek = [&](int64_t t) { seek = t; };
	o.loop = [&](int64_t &a, int64_t &b) {
		a = from;
		b = to;
		return true;
	};
	o.onLoop = [&](int64_t a, int64_t b) {
		from = a;
		to = b;
	};
	o.onLoopDone = [&] { ++done; };
	s.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::TimeRuler(axis, std::move(o)).Id("r")}));
	s.Drag({298, 10}, {400, 10}); // bouton gauche, sur le marqueur
	CHECK(from == 100 && to == 400 && done == 1);
	CHECK_EQ(seek, -1);
	s.Click({102, 10}); // simple clic : la lecture s'y place, la zone ne bouge pas
	CHECK(from == 100 && to == 400 && done == 1);
	CHECK_EQ(seek, 100);
	s.Drag({200, 10}, {250, 10}); // ailleurs : la lecture suit
	CHECK(from == 100 && to == 400);
	CHECK_EQ(seek, 250);
	s.Drag({100, 10}, {500, 10}); // un marqueur passe l'autre
	CHECK(from == 400 && to == 500 && done == 2);
}

TEST(CurveEditor, RepeatedMotif) {
	ui::TimeAxis axis;
	axis.snap = 48;
	ui::CurveModel m;
	m.axis = &axis;
	m.points = {{0, 0.f, math::CurveKeyKind::Linear, true}, {40, 1.f, math::CurveKeyKind::Constant, true}, {200, 0.5f}};
	CHECK_NEAR(m.ValueAt(100), 1.f, 1e-6f); // sans motif
	CHECK((m.SelectionSpan() == std::pair<int64_t, int64_t>(0, 48)));
	m.loop = [](int64_t &a, int64_t &b) {
		a = 0;
		b = 48;
		return true;
	};
	for (const int lap : {0, 1, 7}) {
		CHECK_NEAR(m.ValueAt(48 * lap + 20), 0.5f, 1e-5f);
		CHECK_NEAR(m.ValueAt(48 * lap + 44), 1.f, 1e-5f);
	}
	m.points[1].selected = false;
	CHECK((m.SelectionSpan() == std::pair<int64_t, int64_t>()));
}
