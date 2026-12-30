// test_interface.cpp — L'application entière, sans écran ni son, pilotée à la souris et au clavier.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <atomic>
#include <generator>
#include <thread>
#include <optional>

#include <unistd.h>

#include <jobs/jobs.hpp>

#include "daw/app.hpp"
#include "daw/demo.hpp"
#include "daw/storage.hpp"

namespace {

using daw::Id;
using daw::Place;
using daw::TrackKind;

/// Banque de trois programmes, numérotés 0 à 2, qui jouent le même instrument : les tables de
/// préréglages d'une banque d'un seul programme sont remplacées.
void WriteBank(const std::filesystem::path &file) {
	audio::SoundProgram p{.name = "Programme 0", .font = "Banque d'essai", .regions = {}, .recordings = {}};
	audio::SoundRecording tone{.name = "la", .rootKey = 69, .loopStart = 100, .loopEnd = 4100, .data = {}};
	for (int i = 0; i < 4400; ++i)
		tone.data.push_back(std::round(16000.f * std::sin(float(i) * 6.2831853f / 100.f)) / 32768.f);
	p.recordings.push_back(std::move(tone));
	p.regions.emplace_back();
	const std::vector<std::byte> bytes = audio::EncodeSoundFont(p);
	std::string raw(reinterpret_cast<const char *>(bytes.data()), bytes.size());
	const auto number = [](uint32_t v, size_t width) { return std::string(reinterpret_cast<const char *>(&v), width); };
	const auto replace = [&](std::string_view id, const std::string &data) {
		const size_t at = raw.find(id);
		uint32_t size = 0;
		std::memcpy(&size, raw.data() + at + 4, 4);
		raw.replace(at + 4, 4 + size, number(uint32_t(data.size()), 4) + data);
	};
	std::string headers, bags, generators;
	for (uint32_t n = 0; n < 4; ++n) { // le quatrième n'est qu'une borne
		std::string name = n < 3 ? std::format("Programme {}", n) : "EOP";
		name.resize(20);
		headers += name + number(n < 3 ? n : 0, 2) + number(0, 2) + number(n, 2) + std::string(12, '\0');
		bags += number(n, 2) + number(0, 2);
		generators += n < 3 ? number(41, 2) + number(0, 2) : std::string(4, '\0');
	}
	replace("phdr", headers);
	replace("pbag", bags);
	replace("pgen", generators);
	raw.replace(4, 4, number(uint32_t(raw.size() - 8), 4));
	const size_t tables = raw.find("pdta") - 4;
	raw.replace(tables, 4, number(uint32_t(raw.size() - tables - 4), 4));
	std::ofstream(file, std::ios::binary) << raw;
}

/// Exécute un scénario : chaque `co_yield n` laisse passer `n` images.
class Probe : public daw::DawApp {
public:
	using Script = std::generator<int> (*)(Probe &);
	Probe(daw::LaunchOptions options, Script script) : DawApp(std::move(options)), m_script(script) {}
	bool finished = false;
	std::filesystem::path folder;

	// Scénarios : membres, pour accéder à l'application.
	static std::generator<int> Compose(Probe &a);
	static std::generator<int> Perform(Probe &a);
	static std::generator<int> Produce(Probe &a);
	static std::generator<int> Language(Probe &a);
	static std::generator<int> Loop(Probe &a);
	static std::generator<int> Plugins(Probe &a);
	static std::generator<int> SoundFonts(Probe &a);
	static std::generator<int> Typing(Probe &a);
	static std::generator<int> Pump(Probe &a);
	static std::generator<int> Tour(Probe &a);
	static std::generator<int> Remote(Probe &a);
	static std::generator<int> RemoteLimits(Probe &a);
	static std::generator<int> RemoteSocket(Probe &a);

	/// Requête JSON d'un programme ; `answer` reçoit la réponse entière.
	std::generator<int> Ask(std::string method, std::string params, remote::Json &answer) {
		auto got = std::make_shared<remote::Json>();
		m_service->Methods().SubmitText(std::format(R"({{"jsonrpc":"2.0","id":1,"method":"{}","params":{}}})", method, params), [got](const remote::Json &r) { *got = r; });
		for (int i = 0; !*got && i < 2000; ++i)
			co_yield 1;
		CHECK(bool(*got));
		answer = *got ? *got : remote::Object();
	}
	/// Requête qui doit réussir ; rend son résultat.
	std::generator<int> Tell(std::string method, std::string params, remote::Json &result) {
		remote::Json answer;
		co_yield std::ranges::elements_of(Ask(method, params, answer));
		if (answer->Has("error"))
			std::printf("%s : %s\n", method.c_str(), remote::Compact(answer).c_str());
		CHECK(!answer->Has("error"));
		result = (*answer)["result"];
	}
	/// Requête qui doit être refusée avec ce code.
	std::generator<int> Refused(std::string method, std::string params, remote::ErrorCode code) {
		remote::Json answer;
		co_yield std::ranges::elements_of(Ask(method, params, answer));
		if ((*answer)["error"]->IsNone() || answer->At("error.code")->AsInt() != int64_t(code))
			std::printf("%s %s : %s\n", method.c_str(), params.c_str(), remote::Compact(answer).c_str());
		CHECK(answer->At("error.code")->AsInt() == int64_t(code));
	}

	// ── Gestes ──────────────────────────────────────────────────────────
	void Mouse(uint32_t type, sdl3::FPoint at, uint8_t button = SDL_BUTTON_LEFT, uint8_t clicks = 1) {
		SDL_Event e{};
		e.type = type;
		if (type == SDL_EVENT_MOUSE_MOTION) {
			e.motion.windowID = Window().GetId();
			e.motion.x = at.x;
			e.motion.y = at.y;
		} else {
			e.button.windowID = Window().GetId();
			e.button.button = button;
			e.button.clicks = clicks;
			e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
			e.button.x = at.x;
			e.button.y = at.y;
		}
		SDL_PushEvent(&e);
	}
	void Key(SDL_Keycode key, SDL_Scancode scan, bool down, SDL_Keymod mods = SDL_KMOD_NONE) {
		SDL_Event e{};
		e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
		e.key.windowID = Window().GetId();
		e.key.key = key;
		e.key.scancode = scan;
		e.key.down = down;
		e.key.mod = mods;
		SDL_PushEvent(&e);
	}
	std::generator<int> Click(sdl3::FPoint at, uint8_t button = SDL_BUTTON_LEFT, uint8_t clicks = 1) {
		Mouse(SDL_EVENT_MOUSE_MOTION, at);
		co_yield 1;
		for (uint8_t c = 1; c <= clicks; ++c) {
			Mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, at, button, c);
			co_yield 1;
			Mouse(SDL_EVENT_MOUSE_BUTTON_UP, at, button, c);
			co_yield 1;
		}
		co_yield 2;
	}
	std::generator<int> Drag(sdl3::FPoint from, sdl3::FPoint to, uint8_t button = SDL_BUTTON_LEFT) {
		Mouse(SDL_EVENT_MOUSE_MOTION, from);
		co_yield 1;
		Mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, from, button);
		co_yield 1;
		for (int i = 1; i <= 6; ++i) {
			const float f = float(i) / 6.f;
			Mouse(SDL_EVENT_MOUSE_MOTION, {from.x + (to.x - from.x) * f, from.y + (to.y - from.y) * f});
			co_yield 1;
		}
		Mouse(SDL_EVENT_MOUSE_BUTTON_UP, to, button);
		co_yield 3;
	}
	std::generator<int> Press(SDL_Keycode key, SDL_Scancode scan, SDL_Keymod mods = SDL_KMOD_NONE) {
		Key(key, scan, true, mods);
		co_yield 1;
		Key(key, scan, false);
		co_yield 2;
	}
	/// Texte tapé, lettre par lettre.
	std::generator<int> Type(std::string text) {
		for (const char c : text) {
			static char one[2] = {};
			one[0] = c;
			SDL_Event e{};
			e.type = SDL_EVENT_TEXT_INPUT;
			e.text.windowID = Window().GetId();
			e.text.text = one;
			SDL_PushEvent(&e);
			co_yield 2;
		}
	}
	/// Clic droit en `at`, puis sur la ligne `row` du menu.
	std::generator<int> Menu(sdl3::FPoint at, int row) {
		co_yield std::ranges::elements_of(Click(at, SDL_BUTTON_RIGHT));
		co_yield std::ranges::elements_of(Click({at.x + 20.f, at.y + 26.f * (float(row) + 0.5f)}));
	}
	/// Centre d'un widget ; signale un identifiant absent.
	sdl3::FPoint At(std::string_view id) {
		const ui::Widget w = m_ui->Find(id);
		if (!w)
			std::printf("widget absent : %.*s\n", int(id.size()), id.data());
		CHECK(bool(w));
		if (!w)
			return {-1.f, -1.f};
		const sdl3::FRect r = w.Bounds();
		return {r.x + r.w * 0.5f, r.y + r.h * 0.5f};
	}
	sdl3::FPoint OnLane(int lane, int64_t tick) {
		const auto &lanes = E().lanes;
		return {E().songAxis.X(double(tick), lanes.area), lanes.area.y + (float(lane) + 0.6f) * lanes.laneHeight};
	}
	const daw::Track *TrackAt(size_t lane) { return P().FindTrack(E().laneTracks[lane]); }

	[[nodiscard]] Id TrackOf(Id clip) {
		daw::Track *owner = nullptr;
		(void)P().FindClip(clip, &owner);
		return owner ? owner->id : 0;
	}

	/// Garde l'image suivante si `DAW_SHOTS` nomme un dossier (contrôle à l'œil).
	void Shot(const char *name) {
		if (const char *shots = std::getenv("DAW_SHOTS"))
			m_shot = std::filesystem::path(shots) / (std::string(name) + ".png");
	}

protected:
	void OnRender(const sdl3::FRect &area, double alpha) override {
		DawApp::OnRender(area, alpha);
		if (!m_shot.empty())
			CHECK(SaveScreenshot(std::exchange(m_shot, {})));
	}
	void OnUpdate(double seconds) override {
		if (!m_scene) {
			m_scene.emplace(m_script(*this));
			m_at.emplace(m_scene->begin());
			m_wait = 3; // première mise en page
		} else if (--m_wait <= 0) {
			++*m_at;
			if (*m_at == m_scene->end()) {
				finished = true;
				RequestQuit();
			} else {
				m_wait = **m_at;
			}
		}
		if (FrameCount() > 6000) // scénario bloqué
			RequestQuit();
		DawApp::OnUpdate(seconds);
	}

private:
	Script m_script;
	std::optional<std::generator<int>> m_scene;
	std::optional<std::ranges::iterator_t<std::generator<int>>> m_at;
	int m_wait = 0;
	std::filesystem::path m_shot;
};

/// Déroule un scénario dans une application neuve ; faux si l'affichage hors écran manque.
void Play(Probe::Script script, bool demo, bool remote = false) {
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
	SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
	daw::LaunchOptions options;
	options.silent = options.isolated = true;
	options.demo = demo;
	options.language = "fr";
	const std::filesystem::path folder = std::filesystem::temp_directory_path() / std::format("daw-interface-{}", ::getpid());
	options.remote = remote;
	options.remoteFolder = folder / "socket";
	Probe probe(std::move(options), script);
	probe.folder = folder;
	std::filesystem::create_directories(probe.folder);
	app::AppConfig config;
	config.vsync = false;
	config.fixedFrameSeconds = 1.0 / 60.0;
	CHECK_EQ(probe.app::Application::Run(daw::WindowConfig(std::move(config))), 0);
	CHECK(probe.finished);
	std::filesystem::remove_all(probe.folder);
}

#define DO(gesture) co_yield std::ranges::elements_of(gesture)

/// Composer : pistes, extraits, notes, annulation, lecture.
std::generator<int> Probe::Compose(Probe &a) {
	co_yield 3;
	const size_t tracks = a.P().tracks.size();
	DO(a.Click(a.At("browser.factory/electric_piano"), SDL_BUTTON_LEFT, 2)); // double-clic : nouvelle piste
	CHECK_EQ(a.P().tracks.size(), tracks + 1);
	CHECK(a.E().doc.Dirty());
	DO(a.Press(SDLK_Z, SDL_SCANCODE_W, SDL_KMOD_CTRL));
	CHECK_EQ(a.P().tracks.size(), tracks);

	// Double-clic dans le vide : un extrait naît ; un second double-clic l'ouvre.
	CHECK(a.TrackAt(0)->kind == TrackKind::Instrument);
	DO(a.Click(a.OnLane(0, 100), SDL_BUTTON_LEFT, 2));
	CHECK_EQ(a.TrackAt(0)->clips.size(), size_t(1));
	CHECK_EQ(a.TrackAt(0)->clips.front().start, int64_t(0));
	DO(a.Click(a.OnLane(0, 100), SDL_BUTTON_LEFT, 2));
	co_yield 4;
	const Id clip = a.TrackAt(0)->clips.front().id;
	CHECK_EQ(a.E().noteClip, clip);

	// Une note au crayon, qui sonne tant que le bouton est tenu.
	auto &notes = a.E().notes;
	const sdl3::FPoint at{a.E().rollAxis.X(50.0, notes.grid), notes.KeyY(notes.KeyAt(notes.grid.y + 60.f)) + 4.f};
	DO(a.Click(at));
	CHECK_EQ(a.P().FindClip(clip)->notes.size(), size_t(1));
	DO(a.Click(at, SDL_BUTTON_RIGHT));
	CHECK(a.P().FindClip(clip)->notes.empty());
	DO(a.Press(SDLK_Z, SDL_SCANCODE_W, SDL_KMOD_CTRL)); // annule l'effacement
	CHECK_EQ(a.P().FindClip(clip)->notes.size(), size_t(1));
	DO(a.Press(SDLK_Z, SDL_SCANCODE_W, SDL_Keymod(SDL_KMOD_CTRL | SDL_KMOD_SHIFT)));
	CHECK(a.P().FindClip(clip)->notes.empty());
	DO(a.Press(SDLK_Z, SDL_SCANCODE_W, SDL_KMOD_CTRL));

	// Déplacer l'extrait d'une mesure.
	a.ShowPanel("song");
	co_yield 3;
	DO(a.Drag(a.OnLane(0, 90), a.OnLane(0, 90 + a.P().BarTicks())));
	CHECK_EQ(a.P().FindClip(clip)->start, a.P().BarTicks());

	DO(a.Press(SDLK_SPACE, SDL_SCANCODE_SPACE));
	co_yield 10;
	CHECK(a.m_engine->Playing());
	CHECK(a.m_engine->Tick() > 0.0);
	DO(a.Press(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE));
	co_yield 4;
	CHECK(!a.m_engine->Playing());
}

/// Jouer au clavier, enregistrer ce qui est joué, poser des pas.
std::generator<int> Probe::Perform(Probe &a) {
	co_yield 3;
	const Id piano = a.TrackAt(0)->id;
	DO(a.Click({a.At(std::format("track.{}", piano)).x - 60.f, a.At(std::format("track.{}", piano)).y - 12.f}));
	CHECK_EQ(a.E().track, piano);
	a.Key(SDLK_C, SDL_SCANCODE_C, true);
	co_yield 6;
	CHECK(a.m_held[64] != 0);
	CHECK(a.m_engine->Voices() > 0);
	a.Key(SDLK_C, SDL_SCANCODE_C, false);
	co_yield 3;
	CHECK(a.m_held[64] == 0);

	DO(a.Press(SDLK_F12, SDL_SCANCODE_F12));
	co_yield 20;
	a.Key(SDLK_B, SDL_SCANCODE_B, true);
	co_yield 12;
	a.Key(SDLK_B, SDL_SCANCODE_B, false);
	co_yield 6;
	DO(a.Press(SDLK_F12, SDL_SCANCODE_F12));
	co_yield 4;
	const daw::Track *track = a.P().FindTrack(piano);
	CHECK_EQ(track->clips.size(), size_t(1));
	if (!track->clips.empty()) {
		CHECK_EQ(track->clips.front().notes.size(), size_t(1));
		CHECK_EQ(track->clips.front().notes.front().key, 67);
	}

	// Beats : un clic pose un pas, un autre le retire.
	a.ShowPanel("beat");
	co_yield 4;
	const std::vector<Id> drums = a.P().TracksIn(Place::Beat);
	CHECK(!drums.empty());
	const ui::Widget steps = a.m_ui->Find(std::format("steps.{}", drums.front()));
	CHECK(bool(steps));
	const sdl3::FPoint first{steps.Bounds().x + 6.f, steps.Bounds().y + 10.f};
	const auto count = [&] {
		const daw::Clip *pattern = a.P().Pattern(*a.P().FindTrack(drums.front()), a.E().beat, false);
		return pattern ? pattern->notes.size() : size_t(0);
	};
	DO(a.Click(first));
	CHECK_EQ(count(), size_t(1));
	DO(a.Click(first));
	CHECK_EQ(count(), size_t(0));
}

/// Régler, router, automatiser ; plusieurs projets et presse-papiers commun ; fichier.
std::generator<int> Probe::Produce(Probe &a) {
	co_yield 3;
	// Un effet déposé sur un canal, un préréglage déposé dans le morceau.
	const Id channel = a.P().channels[1].id;
	const size_t effects = a.P().channels[1].effects.size(), tracks = a.P().tracks.size();
	DO(a.Click(a.At("browser.search")));
	DO(a.Type("piano"));
	CHECK(!bool(a.m_ui->Find("browser.factory/kick"))); // filtré
	const sdl3::FPoint lane = a.OnLane(2, 0);
	DO(a.Drag(a.At("browser.factory/electric_piano"), {lane.x + 300.f, lane.y}));
	co_yield 2;
	CHECK(a.P().tracks.size() == tracks + 1 || a.TrackAt(2)->instrument.kind == audio::InstrumentKind::PolySynth);
	DO(a.Click(a.At(std::format("strip.{}", channel))));
	a.DropOnChannel("effect:delay", channel);
	co_yield 3;
	CHECK_EQ(a.P().FindChannel(channel)->effects.size(), effects + 1);
	const Id effect = a.P().FindChannel(channel)->effects.back().id;
	a.Shot("canal");
	co_yield 2;
	CHECK(bool(a.m_ui->Find(std::format("rack.{}", effect))));

	// Un réglage glissé ne fait qu'une étape d'annulation.
	const daw::Target volume{daw::Target::Kind::Track, a.TrackAt(2)->id, 0, "volume"};
	const float before = a.Value(volume);
	a.SetValue(volume, 0.4f);
	a.SetValue(volume, 0.2f);
	co_yield 3;
	CHECK_NEAR(a.Value(volume), 0.2f, 1e-4f);
	a.Run("undo");
	co_yield 3;
	CHECK_NEAR(a.Value(volume), before, 1e-4f);
	a.Automate(volume);
	co_yield 3;
	CHECK(a.E().curveClip != 0);
	CHECK(a.P().FindTrack(a.E().track)->kind == TrackKind::Automation);

	// Copier une piste dans un autre projet.
	a.SelectTrack(a.TrackAt(2)->id);
	co_yield 2;
	a.ShowPanel("song");
	const std::string name = a.P().FindTrack(a.E().track)->name;
	a.E().lanes.SelectAll(false);
	a.m_clipboard = daw::CopyTracks(a.P(), std::span(&a.E().track, 1));
	a.Run("new");
	co_yield 4;
	CHECK_EQ(a.m_editors.size(), size_t(2));
	const size_t own = a.P().tracks.size();
	a.Run("paste");
	co_yield 3;
	CHECK_EQ(a.P().tracks.size(), own + 1);
	CHECK(std::ranges::contains(a.P().tracks, name, &daw::Track::name));

	// Enregistrer, puis relire.
	const std::filesystem::path file = a.folder / "essai.sounddb";
	a.SaveTo(a.E(), file);
	for (int i = 0; i < 300 && a.E().doc.Dirty(); ++i)
		co_yield 1;
	CHECK(!a.E().doc.Dirty());
	const auto loaded = daw::LoadProject(file);
	CHECK(loaded.IsOk());
	if (loaded)
		CHECK_EQ(loaded->tracks.size(), own + 1);

	// Fermer : le projet enregistré part sans question, l'autre demande.
	a.RequestClose(a.m_current);
	co_yield 3;
	CHECK_EQ(a.m_editors.size(), size_t(1));
	a.RequestClose(0);
	co_yield 3;
	CHECK(a.m_dialog == Dialog::Unsaved);
	DO(a.Press(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE));
	CHECK(a.m_dialog == Dialog::None);
	CHECK_EQ(a.m_editors.size(), size_t(1));
}

/// Langue : le bouton de la barre de titre ouvre la liste, un choix traduit toute l'interface.
std::generator<int> Probe::Language(Probe &a) {
	co_yield 3;
	const auto button = [&] {
		const sdl3::FRect r = a.TitleButtonBounds("language");
		return sdl3::FPoint{r.x + r.w * 0.5f, r.y + r.h * 0.5f};
	};
	CHECK(a.TitleButtonBounds("language").x > a.Canvas().Width() * 0.5f); // à droite
	const auto list = [&] { return a.m_ui->MenuOpen("language.menu"); };
	DO(a.Click(button()));
	CHECK(list());
	a.Shot("langues");
	co_yield 2;
	DO(a.Click(button())); // un second clic referme
	CHECK(!list());
	DO(a.Click(button()));
	CHECK(list());
	DO(a.Click({200.f, 400.f})); // ailleurs aussi
	CHECK(!list());
	const auto languages = i18n::Languages();
	const auto rank = std::ranges::find(languages, std::string("ja"), &i18n::LanguageInfo::code) - languages.begin();
	CHECK(size_t(rank) < languages.size());
	DO(a.Click(button()));
	const sdl3::FRect r = a.TitleButtonBounds("language");
	DO(a.Click({r.x + 20.f, r.Bottom() + 4.f + 26.f * (float(rank) + 0.5f)}));
	co_yield 3;
	CHECK(!list());
	CHECK_EQ(a.m_settings.language, std::string("ja"));
	CHECK_EQ(std::string(i18n::CurrentLanguage("fr")), std::string("ja"));
	a.Shot("japonais");
	co_yield 2;
	a.SetLanguage("fr");
	co_yield 3;
}

/// Boucle : le clic droit sur la règle déplace la borne la plus proche, Maj + glisser trace une zone.
std::generator<int> Probe::Loop(Probe &a) {
	co_yield 3;
	a.ShowPanel("song");
	co_yield 3;
	const int64_t bar = a.P().BarTicks();
	const float y = a.At("song.ruler").y;
	const auto at = [&](double bars) { return sdl3::FPoint{a.E().songAxis.X(bars * double(bar), a.E().lanes.area), y}; };
	const auto loop = [&] { return std::pair(a.P().loopStart / bar, a.P().loopEnd / bar); };
	using Range = std::pair<int64_t, int64_t>;
	a.P().loopStart = 4 * bar;
	a.P().loopEnd = 12 * bar;
	a.Commit("loop");
	co_yield 3;
	DO(a.Drag(at(12), at(10), SDL_BUTTON_RIGHT)); // la fin
	CHECK(loop() == Range(4, 10));
	DO(a.Drag(at(4), at(2), SDL_BUTTON_RIGHT)); // le début
	CHECK(loop() == Range(2, 10));
	DO(a.Click(at(8), SDL_BUTTON_RIGHT)); // sans glisser : la borne la plus proche vient au clic
	CHECK(loop() == Range(2, 8));
	CHECK(a.P().loop);
	a.Run("undo"); // un geste, une étape
	co_yield 3;
	CHECK(loop() == Range(2, 10));
	DO(a.Drag(at(2), at(14), SDL_BUTTON_RIGHT)); // le début passe la fin : les bornes s'échangent
	CHECK(loop() == Range(10, 14));
	a.Key(SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, true, SDL_KMOD_LSHIFT);
	DO(a.Drag(at(3), at(6)));
	a.Key(SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, false);
	co_yield 2;
	CHECK(loop() == Range(3, 6));
}

/// Plugins : panneau, code, mise en service ; effet et instrument de plugin dans un projet.
std::generator<int> Probe::Plugins(Probe &a) {
	co_yield 3;
	a.ShowPanel("plugins");
	co_yield 3;
	CHECK(a.m_plugins->Plugins().size() >= 14);
	const daw::Plugin *samplers = a.m_plugins->Find("samplers");
	CHECK(samplers && samplers->status == daw::Plugin::Status::Loaded);
	if (!samplers || samplers->status != daw::Plugin::Status::Loaded)
		co_return; // compiler d'abord : `cpp-maker build release <plugins>`
	a.SelectPlugin("modulation");
	co_yield 3;
	a.Shot("plugins-fiche");
	co_yield 2;
	DO(a.Click(a.At("plugins.tab.code")));
	co_yield 3;
	CHECK_EQ(a.m_pluginTab, 1);
	CHECK_EQ(a.m_pluginFile, std::string("src/main.cpp"));
	CHECK(a.m_pluginCode.contains("DAW_PLUGIN"));
	CHECK_EQ(a.m_pluginCode, a.m_pluginSaved);
	a.Shot("plugins-code");
	co_yield 2;
	DO(a.Click(a.At("plugins.tab.log")));
	co_yield 2;
	CHECK_EQ(a.m_pluginTab, 2);

	// Couper un plugin garde l'effet du canal et ses réglages ; le rétablir le fait revenir.
	const Id channel = a.P().channels[1].id;
	a.DropOnChannel("effect:modulation:flanger", channel);
	co_yield 3;
	const Id effect = a.P().FindChannel(channel)->effects.back().id;
	const daw::Target rate{daw::Target::Kind::Effect, effect, 0, "rate"};
	a.SetValue(rate, 1.5f);
	a.E().channel = channel;
	a.E().inspectChannel = true;
	co_yield 3;
	CHECK(bool(a.m_ui->Find(std::format("rack.{}", effect))));
	a.Shot("plugins-effet");
	co_yield 2;
	for (const bool on : {false, true}) {
		a.m_plugins->SetEnabled("modulation", on);
		a.ApplyPlugins();
		co_yield 4;
		CHECK_EQ(audio::EffectInfo(a.P().FindEffect(effect)->kind).available, on);
		CHECK(bool(a.m_ui->Find(std::format("rack.{}", effect))));
	}
	CHECK_NEAR(a.Value(rate), 1.5f, 1e-4f);

	// Un son par zone du multi-échantillonneur, posé puis annulé.
	a.DropOnTrack("preset:plugin/samplers:multi_sampler", 0);
	co_yield 3;
	const Id track = a.E().track;
	CHECK_EQ(audio::InstrumentId(a.P().FindTrack(track)->instrument.kind), std::string_view("samplers:multi_sampler"));
	const Id sample = a.P().AddSample(daw::MakeSample("Essai", {.sampleRate = 48000.f, .left = std::vector<float>(4800, 0.25f), .right = std::vector<float>(4800, 0.25f)}));
	const daw::Target self{daw::Target::Kind::Instrument, track, 0, {}};
	a.E().inspectChannel = false;
	co_yield 3;
	CHECK(bool(a.m_ui->Find(std::format("slot.{}.{}.3", int(self.kind), track))));
	a.DropOnSlot(std::format("sample:{}", sample), self, 3);
	co_yield 3;
	CHECK_EQ(a.P().FindTrack(track)->instrument.samples.At(3), sample);
	CHECK_EQ(a.P().FindTrack(track)->instrument.samples.At(0), Id(0));
	a.Shot("plugins-sampler");
	co_yield 2;
	a.Run("undo");
	co_yield 3;
	CHECK_EQ(a.P().FindTrack(track)->instrument.samples.At(3), Id(0));

	// Un préréglage d'une banque se trouve par son nom traduit et apporte ses réglages.
	const auto bagpipe = std::ranges::find_if(a.m_pluginPresets, [](const daw::Preset &p) { return p.name.ends_with("choice.bagpipe"); });
	CHECK(bagpipe != a.m_pluginPresets.end());
	if (bagpipe != a.m_pluginPresets.end()) {
		a.m_search = "cornemuse";
		co_yield 3;
		CHECK(bool(a.m_ui->Find("browser." + bagpipe->id)));
		CHECK(a.At("browser." + bagpipe->id).y > 0.f); // section dépliée
		a.Shot("recherche-instrument");
		co_yield 2;
		a.m_search.clear();
		a.DropOnTrack("preset:" + bagpipe->id, 0);
		co_yield 3;
		const daw::Target section{daw::Target::Kind::Instrument, a.E().track, 0, "section"};
		const auto info = std::ranges::find(audio::InstrumentParams(bagpipe->state.kind), std::string_view("section"), &audio::ParamInfo::id);
		CHECK_EQ(info->choices[size_t(a.Value(section))], std::string_view("bagpipe"));
	}

	// Chaque instrument et chaque effet de plugin a son inspecteur.
	for (const audio::InstrumentKind kind : audio::InstrumentKinds()) {
		const std::string id(audio::InstrumentId(kind));
		if (!id.contains(':') || !audio::InstrumentInfo(kind).available)
			continue;
		a.DropOnTrack("preset:plugin/" + id, 0);
		co_yield 3;
		CHECK_EQ(std::string(audio::InstrumentId(a.P().FindTrack(a.E().track)->instrument.kind)), id);
		std::string shot = "instrument-" + id;
		std::ranges::replace(shot, ':', '-');
		a.Shot(shot.c_str());
		co_yield 2;
	}
	a.E().inspectChannel = true;
	for (const audio::EffectKind kind : audio::EffectKinds()) {
		const std::string id(audio::EffectId(kind));
		if (!id.contains(':') || !audio::EffectInfo(kind).available)
			continue;
		a.E().channel = channel;
		a.P().FindChannel(channel)->effects.clear();
		a.DropOnChannel("effect:" + id, channel);
		co_yield 3;
		std::string shot = "effet-" + id;
		std::ranges::replace(shot, ':', '-');
		a.Shot(shot.c_str());
		co_yield 2;
	}
	DO(a.Press(SDLK_SPACE, SDL_SCANCODE_SPACE));
	co_yield 10;
	CHECK(a.m_engine->Playing());
}

/// Banques SoundFont : ajout, écoute, choix d'un programme, remplacement, annulation.
std::generator<int> Probe::SoundFonts(Probe &a) {
	const std::filesystem::path file = a.folder / "essai.sf2";
	WriteBank(file);
	/// Laisse finir la lecture en arrière-plan.
	const auto settle = [&]() -> std::generator<int> {
		jobs::ThreadPool::Global().WaitIdle();
		co_yield 3;
	};
	a.DropOnSong("file:" + file.string(), -1, -1);
	DO(settle());
	CHECK_EQ(a.m_soundFonts.size(), size_t(1));
	if (a.m_soundFonts.empty())
		co_return;
	const std::string path = a.m_soundFonts[0].path.string();
	CHECK(bool(a.m_ui->Find("browser.bank." + path)));
	CHECK(bool(a.m_ui->Find("browser.soundfont.2." + path))); // dépliée aussitôt

	a.AuditionProgram(path, 1);
	DO(settle());
	CHECK_EQ(a.m_auditionId, std::format("soundfont:1:{}", path));
	a.StopAudition();

	const size_t tracks = a.P().tracks.size(), sounds = a.P().samples.size();
	a.DropOnSong(std::format("soundfont:1:{}", path), -1, -1);
	DO(settle());
	CHECK_EQ(a.P().tracks.size(), tracks + 1);
	const Id track = a.E().track;
	const auto program = [&] {
		const daw::Track *t = a.P().FindTrack(track);
		const daw::Sample *s = t ? a.P().FindSample(t->instrument.samples.At()) : nullptr;
		return s && s->data->program ? s->data->program->program : -1;
	};
	CHECK_EQ(program(), 1);
	CHECK_EQ(a.P().FindTrack(track)->name, std::string("Programme 1"));
	CHECK(bool(a.m_ui->Find("soundfont.program")));
	a.Shot("soundfont");
	co_yield 2;

	// Changer de programme garde les réglages, renomme la piste et ne laisse pas l'ancien dans le projet.
	a.SetValue({daw::Target::Kind::Instrument, track, 0, "transpose"}, 12.f);
	a.UseProgram(path, 2, track);
	DO(settle());
	CHECK_EQ(program(), 2);
	CHECK_EQ(a.P().samples.size(), sounds + 1);
	CHECK_EQ(a.P().FindTrack(track)->name, std::string("Programme 2"));
	CHECK_EQ(a.Value({daw::Target::Kind::Instrument, track, 0, "transpose"}), 12.f);
	a.Run("undo");
	co_yield 3;
	CHECK_EQ(program(), 1);
	a.Run("redo");
	co_yield 3;
	CHECK_EQ(program(), 2);

	// Un programme du projet se rejoue sur une nouvelle piste, jamais en extrait audio.
	a.AddAudioClip(a.P().FindTrack(track)->instrument.samples.At(), -1, 0);
	co_yield 3;
	CHECK(a.P().FindTrack(a.E().track)->kind == TrackKind::Instrument);
	CHECK_EQ(a.P().samples.size(), sounds + 1);

	// Déposée sur une piste d'un autre instrument, la banque prend sa place ; choisir un synthé l'en retire.
	a.DropOnTrack("preset:factory/warm_pad", a.E().track);
	co_yield 2;
	CHECK_EQ(a.P().FindTrack(a.E().track)->instrument.samples.At(), Id(0));
	a.DropOnTrack("file:" + file.string(), a.E().track);
	DO(settle());
	DO(settle());
	CHECK(a.P().FindTrack(a.E().track)->instrument.kind == audio::InstrumentKind::SoundFont);

	// Recherche par nom de programme ; banque retirée : le projet joue encore.
	a.m_search = "programme 2";
	co_yield 3;
	CHECK(bool(a.m_ui->Find("browser.soundfont.2." + path)));
	CHECK(!bool(a.m_ui->Find("browser.soundfont.1." + path)));
	a.m_search.clear();
	a.RemoveSoundFont(path);
	a.SelectTrack(track);
	co_yield 3;
	CHECK(a.m_soundFonts.empty());
	CHECK(!bool(a.m_ui->Find("soundfont.program")));
	CHECK_EQ(program(), 2);

	// Un dossier entier, retenu pour le prochain lancement, puis retiré.
	std::filesystem::create_directories(a.folder / "banques/sous");
	WriteBank(a.folder / "banques/une.sf2");
	WriteBank(a.folder / "banques/sous/deux.SF2");
	a.ImportAudio(a.folder / "banques");
	DO(settle());
	const std::string banks = (a.folder / "banques").string();
	CHECK_EQ(a.m_soundFonts.size(), size_t(2));
	CHECK(a.m_settings.soundFontFolders == std::vector<std::string>{banks});
	CHECK(bool(a.m_ui->Find("browser.bankfolder." + banks)));
	a.RemoveSoundFontFolder(banks);
	co_yield 3;
	CHECK(a.m_soundFonts.empty() && a.m_settings.soundFontFolders.empty());
	std::filesystem::create_directories(a.folder / "vide");
	a.ImportAudio(a.folder / "vide");
	DO(settle());
	CHECK(a.m_messageWarning);

	// Un fichier abîmé est refusé avec un message.
	std::ofstream(a.folder / "faux.sf2") << "rien";
	a.ImportAudio(a.folder / "faux.sf2");
	DO(settle());
	CHECK(a.m_messageWarning);
	CHECK(a.m_soundFonts.empty());
}

/// Valeur d'un potentiomètre tapée au clavier, depuis son menu.
std::generator<int> Probe::Typing(Probe &a) {
	co_yield 3;
	const daw::Target volume{daw::Target::Kind::Channel, daw::kMaster, 0, "volume"};
	const auto value = [&] { return *a.P().Resolve(volume).first; };
	const float before = value();
	const uint64_t start = a.E().doc.Revision();
	DO(a.Menu(a.At("master.knob"), 2));
	CHECK(a.m_entry.open);
	CHECK(bool(a.m_ui->Find("entry.bubble")));
	a.Shot("saisie-potard");
	co_yield 2;
	DO(a.Type("-7,5 db"));
	CHECK_EQ(a.m_entry.fields[0].text, std::string("-7,5 db"));
	CHECK_NEAR(value(), before, 1e-6f); // rien n'est appliqué avant Entrée
	DO(a.Press(SDLK_RETURN, SDL_SCANCODE_RETURN));
	CHECK(!a.m_entry.open);
	CHECK_NEAR(value(), audio::FromDb(-7.5f), 1e-5f);
	CHECK_EQ(a.E().doc.Revision(), start + 1); // une seule étape
	a.Run("undo");
	co_yield 3;
	CHECK_NEAR(value(), before, 1e-6f);

	// Illisible : la bulle reste ouverte ; Échap l'abandonne sans arrêter la lecture.
	a.Run("play");
	co_yield 3;
	DO(a.Menu(a.At("master.knob"), 2));
	DO(a.Type("fort"));
	DO(a.Press(SDLK_RETURN, SDL_SCANCODE_RETURN));
	CHECK(a.m_entry.open);
	a.Shot("saisie-refusee");
	co_yield 2;
	DO(a.Press(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE));
	CHECK(!a.m_entry.open);
	CHECK(a.m_engine->Playing());
	CHECK_NEAR(value(), before, 1e-6f);
	a.Run("stop");
	co_yield 2;

	// Un tempo, et le fader d'un canal, ont le même menu.
	DO(a.Menu(a.At("bpm"), 2));
	DO(a.Type("97.5"));
	DO(a.Press(SDLK_RETURN, SDL_SCANCODE_RETURN));
	CHECK_NEAR(*a.P().Resolve({daw::Target::Kind::Transport, 0, 0, "bpm"}).first, 97.5f, 1e-3f);
	a.ShowPanel("mixer");
	co_yield 3;
	DO(a.Menu(a.At(std::format("fader.{}", daw::kMaster)), 2));
	CHECK(a.m_entry.open);
	DO(a.Type("50 %"));
	DO(a.Press(SDLK_RETURN, SDL_SCANCODE_RETURN));
	CHECK_NEAR(value(), 0.5f, 1e-5f);
}

/// Refait à la main, dans l'éditeur, le « Pompage des accords » de la démo.
std::generator<int> Probe::Pump(Probe &a) {
	co_yield 3;
	const auto track = std::ranges::find_if(a.P().tracks, [](const daw::Track &t) { return t.kind == TrackKind::Automation && t.clips.size() == 3 && t.clips.front().Motif() == math::RepeatZone{0, daw::kBeat}; });
	CHECK(track != a.P().tracks.end());
	if (track == a.P().tracks.end())
		co_return;
	const Id clip = track->clips.front().id;
	const daw::Clip original = track->clips.front();
	std::vector<daw::Point> wanted; // le même, point par point
	for (int64_t beat = 0; beat < original.length / daw::kBeat; ++beat)
		for (daw::Point q : original.points) {
			q.tick += beat * daw::kBeat;
			wanted.push_back(q);
		}
	CHECK_EQ(wanted.size(), size_t(128));
	const auto points = [&] { return a.P().FindClip(clip)->points; };
	a.OpenClip(clip);
	co_yield 4;
	auto &curve = a.E().curve;
	const auto at = [&](double tick, float v) { return sdl3::FPoint{a.E().curveAxis.X(tick, curve.area), curve.area.Bottom() - v * curve.area.h}; };
	const auto type = [&](std::string value, std::string position) -> std::generator<int> {
		co_yield std::ranges::elements_of(a.Type(value));
		co_yield std::ranges::elements_of(a.Press(SDLK_TAB, SDL_SCANCODE_TAB));
		co_yield std::ranges::elements_of(a.Type(position));
		a.Shot("saisie-point");
		co_yield 2;
		co_yield std::ranges::elements_of(a.Press(SDLK_RETURN, SDL_SCANCODE_RETURN));
	};
	DO(a.Click(at(20, 0.02f))); // donne le clavier au panneau
	a.Run("select_all");
	a.Run("delete");
	co_yield 3;
	CHECK(points().empty());
	DO(a.Click(a.At("curve.repeat"))); // sans répétition d'abord
	CHECK(!a.P().FindClip(clip)->Motif().Active());

	// Deux points hors de la grille, à peu près en place, puis exacts.
	a.Key(SDLK_LALT, SDL_SCANCODE_LALT, true, SDL_KMOD_LALT);
	DO(a.Click(at(7, 0.6f)));
	CHECK_EQ(points().size(), size_t(1));
	CHECK(points().front().tick % (daw::kBeat / 4) != 0);
	co_yield 30;
	DO(a.Click(at(40, 0.8f)));
	a.Key(SDLK_LALT, SDL_SCANCODE_LALT, false);
	co_yield 30;
	CHECK_EQ(points().size(), size_t(2));
	const auto place = [&](size_t i) { return curve.At(curve.points[i]); };
	DO(a.Click(place(0), SDL_BUTTON_LEFT, 2));
	CHECK(a.m_entry.open);
	CHECK_EQ(points().size(), size_t(2));
	DO(type("42 %", "1.1.0"));
	CHECK(!a.m_entry.open);
	curve.SetKind(math::CurveKeyKind::Smooth); // bouton « Douce », sur le point choisi
	co_yield 30;
	DO(a.Click(place(1), SDL_BUTTON_LEFT, 2));
	DO(a.Type("0 dB"));
	DO(a.Press(SDLK_TAB, SDL_SCANCODE_TAB));
	DO(a.Type("1.1.0")); // déjà pris : refusé
	DO(a.Press(SDLK_RETURN, SDL_SCANCODE_RETURN));
	CHECK(a.m_entry.open);
	DO(a.Press(SDLK_A, SDL_SCANCODE_A, SDL_KMOD_CTRL));
	DO(a.Type("1.1.30"));
	DO(a.Press(SDLK_RETURN, SDL_SCANCODE_RETURN));
	CHECK(!a.m_entry.open);
	curve.SetKind(math::CurveKeyKind::Constant); // « Palier »
	co_yield 2;

	// Le motif, encadré sur la règle, se répète sur la longueur de l'extrait, puis plus loin quand on l'étire.
	const sdl3::FPoint ruler = a.At("curve.ruler");
	const auto mark = [&](double tick) { return sdl3::FPoint{a.E().curveAxis.X(tick, curve.area), ruler.y}; };
	const auto clipNow = [&]() -> const daw::Clip & { return *a.P().FindClip(clip); };
	const uint64_t before = a.E().doc.Revision();
	a.Key(SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, true, SDL_KMOD_LSHIFT);
	DO(a.Drag(mark(3), mark(daw::kBeat * 2)));
	a.Key(SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, false);
	co_yield 2;
	CHECK(clipNow().Motif() == (math::RepeatZone{0, daw::kBeat * 2}));
	CHECK_EQ(a.E().doc.Revision(), before + 1); // un geste, une étape
	DO(a.Drag(mark(daw::kBeat * 2), mark(daw::kBeat))); // le marqueur de fin se tire
	CHECK(clipNow().Motif() == original.Motif());
	const auto heard = [](const daw::Clip &c, double tick) { return daw::ToCurve(c.points).ValueAt(float(c.Motif().Fold(tick + double(c.CurveShift())))); };
	for (double tick = 1.0; tick < double(original.length); tick += 7.0)
		CHECK_NEAR(heard(clipNow(), tick), heard(original, tick), 1e-4f);
	a.Shot("motif");
	co_yield 2;
	a.ShowPanel("song");
	co_yield 3;
	const auto &lanes = a.E().lanes;
	const int lane = int(std::ranges::find(a.E().laneTracks, a.TrackOf(clip)) - a.E().laneTracks.begin());
	a.m_ui->Find("song.scroll")->scroll.y = float(lane) * lanes.laneHeight - 60.f;
	a.E().songAxis.scroll = double(original.start) - 100.0;
	co_yield 4;
	const auto edge = [&](int64_t tick) { return sdl3::FPoint{a.E().songAxis.X(double(tick), lanes.area) - 2.f, a.OnLane(lane, 0).y}; };
	const int64_t wide = clipNow().End() + daw::kBeat * 4 * 4;
	DO(a.Drag(edge(clipNow().End()), edge(wide)));
	CHECK_EQ(clipNow().End(), wide);
	CHECK_EQ(clipNow().points.size(), size_t(2));
	CHECK_NEAR(heard(clipNow(), double(original.length + daw::kBeat * 4 * 2 + 40)), 1.f, 1e-5f); // le bout étiré pompe aussi
	CHECK_NEAR(heard(clipNow(), double(original.length + daw::kBeat * 4 * 2 + 1)), heard(original, 1.0), 1e-4f);
	a.Shot("motif-etire");
	co_yield 2;
	a.Run("undo");
	co_yield 2;
	CHECK_EQ(clipNow().length, original.length);
	a.OpenClip(clip);
	co_yield 4;
	DO(a.Click(a.At("curve.repeat"))); // éteint : les marqueurs restent, le motif n'est joué qu'une fois
	CHECK(!clipNow().Motif().Active() && clipNow().loopTo == daw::kBeat);
	DO(a.Click(at(300, 0.02f)));
	a.Run("undo"); // le point posé par ce clic
	co_yield 2;

	// Ou bien en clair : 1, 2, 4… 64 temps.
	for (int i = 0; i < 6; ++i) {
		a.Run("select_all");
		a.Run("duplicate");
		co_yield 2;
	}
	const std::vector<daw::Point> made = points();
	CHECK_EQ(made.size(), wanted.size());
	for (size_t i = 0; i < std::min(made.size(), wanted.size()); ++i) {
		CHECK_EQ(made[i].tick, wanted[i].tick);
		CHECK_NEAR(made[i].value, wanted[i].value, 1e-4f);
		CHECK(made[i].kind == wanted[i].kind);
	}
	a.Shot("pompage");
	co_yield 2;

	// Couper, coller : la courbe revient, au début de la vue.
	a.Run("select_all");
	a.Run("copy");
	a.Run("delete");
	co_yield 2;
	CHECK(points().empty());
	a.Run("paste");
	co_yield 2;
	CHECK(points() == made);
}

/// Toutes les vues, boîtes, langues et thèmes se construisent pendant la lecture.
std::generator<int> Probe::Tour(Probe &a) {
	a.Run("play");
	for (const char *language : {"en", "ja", "zh-CN", "fr"}) {
		a.SetLanguage(language);
		a.m_nextTheme = language[0] == 'e' ? "light" : language[0] == 'j' ? "contrast" : "midnight";
		co_yield 3;
		for (const char *panel : {"beat", "pianoroll", "automation", "song", "analysis", "plugins", "mixer"}) {
			a.ShowPanel(panel);
			co_yield 3;
		}
		for (const Dialog d : {Dialog::Export, Dialog::Audio, Dialog::Shortcuts, Dialog::Guide, Dialog::About}) {
			a.ShowDialog(d);
			co_yield 3;
			CHECK(bool(a.m_ui->Find("dialog")));
			DO(a.Press(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE));
			CHECK(a.m_dialog == Dialog::None);
		}
	}
	// Un son importé : extrait audio et inspecteur.
	audio::SampleBuffer tone;
	tone.sampleRate = 48000.f;
	for (int i = 0; i < 96000; ++i) {
		tone.left.push_back(std::sin(float(i) * 0.05f) * std::exp(-float(i % 24000) / 6000.f));
		tone.right.push_back(tone.left.back());
	}
	a.AddAudioClip(a.P().AddSample(daw::MakeSample("Essai", std::move(tone))), -1, 0);
	co_yield 3;
	CHECK(a.P().FindTrack(a.E().track)->kind == TrackKind::Audio);
	a.E().inspectChannel = false;
	a.E().lanes.laneHeight = 40.f;
	co_yield 2;
	a.Shot("audio");
	co_yield 2;
	a.E().channel = daw::kMaster;
	a.E().inspectChannel = true;
	co_yield 2;
	a.Shot("general");
	co_yield 2;
	for (const daw::Track &t : std::vector(a.P().tracks)) { // l'inspecteur de chaque piste
		a.SelectTrack(t.id);
		co_yield 2;
	}
	CHECK(a.m_engine->Playing());
	a.Run("stop");
	co_yield 2;
}

/// Un programme compose, mixe, écoute, regarde, enregistre et exporte, sans rien d'autre que des requêtes.
std::generator<int> Probe::Remote(Probe &a) {
	remote::Json r;
	const auto id = [&](const char *path = "id") { return r->At(std::string_view(path))->AsInt(); };
	DO(a.Tell("api.describe", "{}", r));
	CHECK(r->At("application")->AsString() == "daw" && (*r)["methods"]->Size() > 50 && (*r)["guide"]->AsString().Length() > 1000);
	DO(a.Tell("app.state", "{}", r));
	CHECK(!r->At("document.modified")->AsBool(true) && !r->At("transport.playing")->AsBool(true));

	DO(a.Tell("document.new", R"({"content":"empty"})", r));
	CHECK(a.m_editors.size() == 2 && a.m_current == 1);
	DO(a.Tell("project.set", R"({"title":"Essai","tempo":96,"beats_per_bar":3,"beat_unit":4,"loop":true,"loop_start":0,"loop_end":12})", r));
	CHECK(a.P().Bpm() == 96.f && a.P().BarTicks() == 3 * daw::kBeat && a.P().loopEnd == 12 * daw::kBeat);

	DO(a.Tell("catalog.presets", R"({"query":"piano"})", r));
	CHECK((*r)["presets"]->Size() >= 1);
	const std::string preset((*r)["presets"]->At(size_t(0))->At("id")->AsString());
	DO(a.Tell("track.add", std::format(R"({{"kind":"instrument","preset":"{}","name":"Piano","color":"SeaGreen","volume":"-6 dB"}})", preset), r));
	const auto piano = Id(id());
	CHECK(a.P().FindTrack(piano) && std::abs(a.P().FindTrack(piano)->strip[0] - 0.5012f) < 1e-3f);
	DO(a.Tell("clip.add", std::format(R"({{"track":{},"start":0,"notes":[[0,1,"C4",0.9],[1,1,64],{{"start":2,"length":4.5,"key":"G4"}}]}})", piano), r));
	const auto melody = Id(id());
	const daw::Clip *clip = a.P().FindClip(melody);
	CHECK(clip && clip->notes.size() == 3 && clip->notes[0].key == 60 && clip->length == 9 * daw::kBeat); // jusqu'à la mesure suivante
	DO(a.Tell("notes.change", std::format(R"({{"clip":{},"low":"D4","transpose":12,"scale_velocity":0.5}})", melody), r));
	CHECK((*r)["changed"]->AsInt() == 2 && a.P().FindClip(melody)->notes[1].key == 76 && a.P().FindClip(melody)->notes[0].key == 60);
	DO(a.Tell("clip.duplicate", std::format(R"({{"clip":{},"count":2}})", melody), r));
	CHECK((*r)["clips"]->Size() == 2 && a.P().FindTrack(piano)->clips.back().start == 18 * daw::kBeat);

	// Un beat : deux rangées, répétées par l'extrait.
	DO(a.Tell("track.add", R"({"kind":"beat","steps":12,"step_length":0.25})", r));
	const auto beat = Id(id());
	for (const auto &[drum, steps] : {std::pair{"kick", "X..|x..|x..|..."}, {"closed_hat", "ooo ooo ooo ooo"}}) {
		DO(a.Tell("track.add", std::format(R"({{"kind":"instrument","place":"beat","preset":"{}"}})", drum), r));
		DO(a.Tell("beat.set_steps", std::format(R"({{"row":{},"beat":{},"steps":"{}"}})", id(), beat, steps), r));
		CHECK((*r)["notes"]->Size() == (drum[0] == 'k' ? 3u : 12u));
	}
	DO(a.Tell("clip.add", std::format(R"({{"track":{},"start":0,"length":27}})", beat), r));

	// Mixage et automation.
	DO(a.Tell("channel.add", std::format(R"({{"name":"Piano","tracks":[{}]}})", piano), r));
	const auto channel = Id(id());
	CHECK(a.P().FindTrack(piano)->channel == channel);
	DO(a.Tell("catalog.effects", R"({"query":"reverb"})", r));
	const std::string reverb((*r)["effects"]->At(size_t(0))->At("id")->AsString());
	DO(a.Tell("effect.add", std::format(R"({{"channel":{},"type":"{}","params":{{"mix":"30 %"}}}})", channel, reverb), r));
	const auto effect = Id(id());
	DO(a.Tell("param.get", std::format(R"({{"params":["effect:{}/mix"]}})", effect), r));
	CHECK_NEAR((*r)["params"]->At(size_t(0))->At("value")->AsNumber(), 0.3, 1e-4);
	DO(a.Tell("param.set", std::format(R"({{"values":{{"effect:{}/mix":0.5,"channel:{}/pan":"30 L","transport/bpm":100}}}})", effect, channel), r));
	CHECK_NEAR(a.P().FindChannel(channel)->strip[1], -0.3f, 1e-4f);
	CHECK(a.P().Bpm() == 100.f);
	DO(a.Tell("track.add", std::format(R"({{"kind":"automation","target":"channel:{}/volume"}})", channel), r));
	DO(a.Tell("clip.add", std::format(R"({{"track":{},"start":0,"points":[[0,"-12 dB"],[9,"0 dB","smooth"]],"loop":true}})", id()), r));
	const auto curve = Id(id());
	DO(a.Tell("clip.get", std::format(R"({{"clip":{}}})", curve), r));
	CHECK((*r)["points"]->Size() == 2 && r->At("points")->At(size_t(1))->At(size_t(2))->AsString() == "smooth" && (*r)["loop"]->AsBool());
	daw::Project copy = a.P();
	CHECK(daw::Sanitize(copy) == 0); // rien d'impossible n'a été écrit
	CHECK(copy == a.P());

	// L'annulation suit chaque requête.
	const daw::Project whole = a.P();
	DO(a.Tell("track.remove", std::format(R"({{"track":{}}})", beat), r));
	CHECK(!a.P().FindTrack(beat));
	DO(a.Tell("document.undo", "{}", r));
	CHECK(a.P() == whole);

	// Écouter et regarder.
	DO(a.Tell("transport.play", R"({"from":0})", r));
	CHECK((*r)["playing"]->AsBool());
	double peak = -120.0;
	for (int i = 0; i < 30; ++i) {
		co_yield 2;
		DO(a.Tell("transport.levels", "{}", r));
		peak = std::max(peak, (*r)["channels"]->At(size_t(0))->At("peak_db")->AsNumber());
	}
	CHECK(peak > -60.0);
	DO(a.Tell("transport.stop", R"({"rewind":true})", r));
	CHECK(!(*r)["playing"]->AsBool(true) && (*r)["position"]->AsNumber() == 0.0);
	DO(a.Tell("clip.open", std::format(R"({{"clip":{}}})", melody), r));
	CHECK(a.E().noteClip == melody);
	DO(a.Tell("ui.tree", "{}", r));
	CHECK((*r)["elements"]->Size() > 30);
	const std::string shot = (a.folder / "capture.png").string();
	DO(a.Tell("ui.screenshot", std::format(R"({{"path":"{}","max_size":800}})", shot), r));
	CHECK(std::filesystem::file_size(shot) > 5000);
	DO(a.Tell("actions.run", R"({"action":"view_mixer"})", r));

	// Enregistrer, exporter, rouvrir.
	const std::string file = (a.folder / "essai").string();
	DO(a.Tell("document.save", std::format(R"({{"path":"{}"}})", file), r));
	CHECK((*r)["path"]->AsString() == file + ".sounddb" && !(*r)["modified"]->AsBool(true));
	DO(a.Tell("document.export", std::format(R"({{"path":"{}.wav","format":"pcm16","loop_only":true,"tail":1}})", file), r));
	CHECK((*r)["files"]->Size() == 1 && (*r)["peak_db"]->AsNumber() > -60.0 && std::filesystem::exists(file + ".wav"));
	const daw::Project saved = a.P();
	DO(a.Tell("document.close", "{}", r));
	DO(a.Tell("document.open", std::format(R"({{"path":"{}.sounddb"}})", file), r));
	CHECK(a.P().tracks.size() == saved.tracks.size() && a.P().title == "Essai");
	DO(a.Tell("project.get", "{}", r));
	CHECK((*r)["tracks"]->Size() == saved.tracks.size() && (*r)["channels"]->Size() == 2);
}

/// Ce qui est refusé ne change rien.
std::generator<int> Probe::RemoteLimits(Probe &a) {
	using enum remote::ErrorCode;
	remote::Json r;
	const daw::Project before = a.P();
	const auto instrument = std::ranges::find_if(before.tracks, [](const daw::Track &t) { return t.kind == TrackKind::Instrument && t.place == Place::Song; })->id;
	const auto automation = std::ranges::find(before.tracks, TrackKind::Automation, &daw::Track::kind)->id;
	const auto row = std::ranges::find(before.tracks, Place::Beat, &daw::Track::place)->id;
	for (const auto &[method, params, code] : std::vector<std::tuple<std::string, std::string, remote::ErrorCode>>{
			 {"track.add", R"({"kind":"piano"})", InvalidParams},
			 {"track.add", R"({"kind":"instrument","preset":"does_not_exist"})", NotFound},
			 {"track.add", R"({"kind":"instrument","color":"NotAColor"})", InvalidParams},
			 {"track.add", R"({"kind":"instrument","params":{"cutof":1}})", InvalidParams},
			 {"track.add", R"({"kind":"automation","target":"effect:99999/mix"})", NotFound},
			 {"track.add", R"({"kind":"audio","place":"beat"})", InvalidParams},
			 {"track.set", R"({"track":4294967296,"name":"x"})", NotFound},
			 {"track.set", R"({"track":-1,"name":"x"})", NotFound},
			 {"clip.add", std::format(R"({{"track":{},"start":0,"notes":[[0,1,60],[1,1,"H9"]]}})", instrument), InvalidParams},
			 {"clip.add", std::format(R"({{"track":{},"start":0,"notes":[[0,0,60]]}})", instrument), InvalidParams},
			 {"clip.add", std::format(R"({{"track":{},"start":0,"points":[]}})", instrument), InvalidParams},
			 {"clip.add", std::format(R"({{"track":{},"start":-1}})", instrument), InvalidParams},
			 {"clip.add", std::format(R"({{"track":{},"start":0,"points":[[0,1e30]]}})", automation), InvalidParams},
			 {"clip.add", std::format(R"({{"track":{},"start":0}})", row), InvalidParams},
			 {"clip.remove", R"({"clips":[99999]})", NotFound},
			 {"param.set", std::format(R"({{"values":{{"track:{}/volume":0.5,"track:{}/nothing":1}}}})", instrument, instrument), NotFound},
			 {"param.set", R"({"values":{"transport/bpm":"fast"}})", InvalidParams},
			 {"project.set", R"({"loop_start":8,"loop_end":4})", InvalidParams},
			 {"channel.remove", R"({"channel":0})", InvalidParams},
			 {"send.add", R"({"from":0,"to":0})", InvalidParams},
			 {"actions.run", R"({"action":"open"})", Refused},
			 {"document.save", "{}", InvalidParams},
			 {"document.save", R"({"path":"relative.sounddb"})", InvalidParams},
			 {"document.open", R"({"path":"/nowhere/song.sounddb"})", NotFound},
		 })
		DO(a.Refused(method, params, code));
	CHECK(a.P() == before && !a.E().doc.CanUndo());

	// Rien n'est perdu ni remplacé sans qu'on le demande.
	const std::string file = (a.folder / "occupé.sounddb").string();
	std::ofstream(file) << "un autre document";
	DO(a.Refused("document.save", std::format(R"({{"path":"{}"}})", file), Refused));
	DO(a.Tell("track.remove", std::format(R"({{"track":{}}})", instrument), r));
	DO(a.Refused("document.close", "{}", Refused));
	DO(a.Refused("app.quit", "{}", Refused));
	DO(a.Refused("document.open", std::format(R"({{"path":"{}"}})", file), Failed));
	std::string text;
	std::getline(std::ifstream(file), text);
	CHECK(text == "un autre document");
	DO(a.Tell("document.close", R"({"discard":true})", r));
	CHECK(a.m_editors.size() == 1 && !a.E().doc.Dirty());
}

/// Par la socket, comme un vrai client.
std::generator<int> Probe::RemoteSocket(Probe &a) {
	CHECK(a.m_service->Running());
	std::atomic<bool> done = false;
	std::string title, refused;
	size_t documents = 0;
	std::jthread client([&, folder = a.folder / "socket"] {
		const auto found = remote::Discover(folder);
		if (auto c = found.size() == 1 && found.front().application == "daw" ? remote::Connection::Open(found.front().path) : Err(std::string("introuvable"))) {
			if (const auto state = c->Call("app.state"))
				title = (*state)->At("document.title")->AsString();
			if (const auto wrong = c->Call("track.ad"); !wrong)
				refused = wrong.Error().message;
			if (const auto list = c->Call("document.list"))
				documents = (*(*list))["documents"]->Size();
		}
		done = true;
	});
	for (int i = 0; !done && i < 1000; ++i)
		co_yield 1;
	client.join();
	CHECK(!title.empty() && documents == 1);
	CHECK(refused.contains("track.add"));
	a.Run("remote");
	co_yield 2;
	CHECK(!a.m_service->Running() && remote::Discover(a.folder / "socket").empty());
}

} // namespace

TEST(Interface, Compose) { Play(Probe::Compose, false); }
TEST(Interface, Perform) { Play(Probe::Perform, false); }
TEST(Interface, Produce) { Play(Probe::Produce, true); }
TEST(Interface, Language) { Play(Probe::Language, true); }
TEST(Interface, Loop) { Play(Probe::Loop, true); }
TEST(Interface, Plugins) { Play(Probe::Plugins, true); }
TEST(Interface, SoundFonts) { Play(Probe::SoundFonts, true); }
TEST(Interface, TypedValues) { Play(Probe::Typing, true); }
TEST(Interface, PumpByHand) { Play(Probe::Pump, true); }
TEST(Interface, TourOfEveryPanel) { Play(Probe::Tour, true); }
TEST(Interface, RemoteSong) { Play(Probe::Remote, false); }
TEST(Interface, RemoteLimits) { Play(Probe::RemoteLimits, true); }
TEST(Interface, RemoteSocket) { Play(Probe::RemoteSocket, false, true); }
