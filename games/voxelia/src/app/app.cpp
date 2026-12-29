// Voxelia — application : boucle SDL, routage des événements (jeu / Studio),
// monde animé derrière les menus, musique. Le point d'entrée (main.cpp) n'appelle
// que `voxelia::Run` : le reste est lié aussi aux tests.
//
//   voxelia [--world DOSSIER] [--new] [--seed N] [--generator MOD:ID] [--plugins DIR] [--data DIR] [--frames N]
//           [--screenshot FICHIER] [--screen ÉCRAN] [--exec "commande"] [--studio] [--open FICHIER] [--studio-tab ID] [--no-vsync]
#include <algorithm>
#include <ranges>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <string>
#include <vector>

#include <core/clock.hpp>
#include <core/hash.hpp>
#include <core/log.hpp>
#include <diagnostics/trace.hpp>
#include <sdl3/core/events_manager.hpp>
#include <sdl3/core/locale.hpp>
#include <sdl3/io/filesystem.hpp>
#include <sdl3/input/input.hpp>
#include <ui/icons.hpp>

#include "voxelia/ui/style.hpp"
#include "voxelia/app/app.hpp"
#include "voxelia/core/worlds.hpp"
#include "voxelia/editor/world_editor.hpp"
#include "voxelia/net/server.hpp"

namespace voxelia {

namespace {

Options ParseArgs(int argc, char **argv) {
	Options o;
	o.data = sdl3::filesystem::AppDataDir("voxelia").c_str(); // ~/.local/share/apps-lib/voxelia
	for (int i = 1; i < argc; ++i) {
		const std::string_view a = argv[i];
		auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
		if (a == "--world") o.world = next();
		else if (a == "--new") o.fresh = true;
		else if (a == "--seed") { o.seed = std::strtoull(next().c_str(), nullptr, 10); o.seedSet = true; }
		else if (a == "--plugins") o.plugins = next();
		else if (a == "--generator" || a.starts_with("--generator=")) o.generator = a.starts_with("--generator=") ? std::string(a.substr(12)) : next();
		else if (a == "--data") o.data = next();
		else if (a.starts_with("--lang=")) o.language = std::string(a.substr(7));
		else if (a == "--frames") o.frames = std::atoi(next().c_str());
		else if (a == "--wait") o.wait = std::strtof(next().c_str(), nullptr); // durée minimale (s) avant l'arrêt de --frames
		else if (a == "--screenshot") o.screenshot = next();
		else if (a == "--screen") o.screen = next();
		else if (a == "--exec") o.exec.push_back(next());
		else if (a == "--no-input") o.noInput = true;
		else if (a == "--check") o.check = true;
		else if (a == "--test-plugins") o.testPlugins = next();
		else if (a == "--i18n-dump") o.i18nDump = next();
		else if (a == "--hold") { o.hold = next(); o.noInput = true; }
		else if (a == "--studio") o.studio = true;
		else if (a == "--studio-edit") { o.studio = true; o.studioEdit = true; }
		else if (a == "--servers") o.servers = true;
		else if (a == "--open") { o.studioFiles.emplace_back(next()); o.studio = true; }
		else if (a == "--studio-drag") { o.studioDrags.push_back(next()); o.studio = true; }
		else if (a == "--studio-tab") { o.studioTabs.push_back(next()); o.studio = true; }
		else if (a == "--click") { o.clicks.push_back("click:" + next()); o.noInput = true; }
		else if (a == "--drag") { o.clicks.push_back("drag:" + next()); o.noInput = true; }
		else if (a == "--type") { o.clicks.push_back("type:" + next()); o.noInput = true; }
		else if (a == "--key") { o.clicks.push_back("key:" + next()); o.noInput = true; }
		else if (a == "--server") o.server = next();
		else if (a == "--port") o.port = uint16_t(parameters::server::kNewPort.Clamp(std::atoi(next().c_str())));
		else if (a == "--join") o.join = next();
		else if (a == "--name") o.name = next();
		else if (a == "--role") o.role = next();
		else if (a == "--editor") o.editor = true;
		else if (a == "--no-vsync") { o.vsyncOverride = true; o.vsync = false; }
		else if (a == "--help" || a == "-h") {
			Content().ApplyLanguage(o.language); // seulement les catalogues du jeu
			const std::string_view folder = ui::Tr("app.help.folder"), text = ui::Tr("app.help.text"), address = ui::Tr("app.help.address"), name = ui::Tr("app.help.name"),
								   passwords = ui::Tr("app.help.passwords");
			std::puts(std::vformat(R"(voxelia [--world {0}] [--new] [--seed N] [--generator MOD:ID] [--plugins {0}] [--data {0}] [--lang=fr|en|ja|zh-CN] [--frames N] [--wait S] [--screenshot F.png]
        [--screen main|new|worlds|world|plugins|plugin|pluginsettings|settings|pause] [--exec CMD] [--studio] [--servers] [--open F]
        [--studio-tab ID|3d] [--editor] [--check] [--test-plugins A,B [--exec CMD | --exec "wait N"]] [--i18n-dump F] [--no-input] [--no-vsync]
        [--click x,y[,right|middle][,shift]] [--drag x0,y0,x1,y1] [--type {1}] [--key ctrl+shift+c]
        [--hold primary,secondary,use,jump,sprint,crouch,forward,back,left,right]
        [--server {0} [--port N]] [--join {2}[:PORT] --name {3} [--role visitor|survival|creative|developer|admin]]
        ({4}))",
								   std::make_format_args(folder, text, address, name, passwords))
						  .c_str());
			std::exit(0);
		}
	}
	o.plugins = sdl3::filesystem::LocateResource(o.plugins.string()); // lancement depuis n'importe quel dossier
	return o;
}

} // namespace

// ══════════════════════════════════════════════════════════════════════════
// App
// ══════════════════════════════════════════════════════════════════════════
std::vector<std::pair<std::string, WorldSettings>> App::ListWorlds() const {
	std::vector<std::pair<std::string, WorldSettings>> out;
	for (WorldEntry &w : voxelia::ListWorlds(WorldsDir()))
		out.emplace_back(std::move(w.folder), std::move(w.settings));
	return out;
}

void App::SaveThumbnail() {
	if (!game || game->WorldDir().empty())
		return;
	// Image du jeu sans l'interface : copie réduite de la scène.
	auto pixels = Renderer().ReadPixels();
	if (!pixels.IsOk())
		return;
	const int w = pixels.Value().GetWidth(), h = pixels.Value().GetHeight();
	std::vector<uint8_t> src = pixels.Value().ToRgba8();
	constexpr int kW = 320, kH = 180;
	if (w < 64 || h < 64 || src.size() < size_t(w) * size_t(h) * 4)
		return;
	std::vector<uint8_t> dst(size_t(kW) * kH * 4, 255);
	const float scale = std::min(float(w) / kW, float(h) / kH); // recadrage au centre
	for (int y = 0; y < kH; ++y)
		for (int x = 0; x < kW; ++x) {
			const int sx = std::clamp(int((float(x) - kW * 0.5f) * scale + float(w) * 0.5f), 0, w - 1);
			const int sy = std::clamp(int((float(y) - kH * 0.5f) * scale + float(h) * 0.5f), 0, h - 1);
			std::memcpy(&dst[(size_t(y) * kW + size_t(x)) * 4], &src[(size_t(sy) * size_t(w) + size_t(sx)) * 4], 3);
		}
	if (auto img = sdl3::Surface::FromRgba8(dst, kW, kH))
		(void)img.Value().SavePng(String((game->WorldDir() / "vignette.png").string()));
}

void App::CaptureMouse(bool on) {
	if (on && editor && editor->active)
		on = false; // mode éditeur : souris libre (sélection, gizmo), regard au clic droit
	mouseCaptured = on;
	Window().SetRelativeMouseMode(on);
	if (on)
		Window().StopTextInput();
	else
		Window().StartTextInput();
}

void App::ReloadContentIfNeeded() {
	if (!contentDirty)
		return;
	background.reset();
	content.connectedTextures = settings.connectedGlass;
	content.Load(opt.plugins, PluginChoice(), pool);
	audio.IndexSounds(content.plugins);
	content.UploadTextures(*renderer);
	contentDirty = false;
}

void App::OpenAvatarStudio() {
	OpenStudio();
	if (studio)
		studio->ActivateTab("avatar");
}

bool App::StartGame(const std::string &folder, const std::optional<WorldSettings> &fresh) {
	ReloadContentIfNeeded();
	background.reset(); // libère le monde de fond (et ses maillages GPU)
	ResetGame();
	const fs::path dir = WorldsDir() / folder;
	WorldSettings ws;
	if (fresh) {
		std::error_code ec;
		fs::remove_all(dir, ec);
		ws = *fresh;
		if (ws.created.empty())
			ws.created = NowText();
	} else {
		ws = WorldSettings::Load(dir).value_or(WorldSettings{});
		if (!fs::exists(dir / "world.json")) {
			ws.name = folder;
			ws.created = NowText();
			ws.seed = opt.seedSet ? opt.seed : core::Mix64(sdl3::GetTicksMS()) % 1000000000;
		}
	}
	game = std::make_unique<Game>(content, settings, pluginSettings, pool, renderer.get(), Ui());
	if (!game->Open(dir, ws)) {
		Ui().Notify(i18n::Fmt("app.error.open_world", folder), Ui().Style().danger);
		ResetGame();
		return false;
	}
	if (game && playerAppearance)
		game->SetPlayerAppearance(playerAppearance);
	settings.lastWorld = folder;
	settings.Save(settingsFile);
	screen = Screen::Playing;
	consoleOpen = false;
	SetSceneVisible(true);
	CaptureMouse(true);
	audio.PlayGame();
	return true;
}

void App::Join(net::JoinRequest request) {
	client = std::make_unique<net::Client>(std::move(request));
	screen = Screen::Connecting;
	formsDirty = true;
}

void App::UpdateClient(double now) {
	if (!client)
		return;
	client->Update(now);
	if (client->GetStage() == net::Client::Stage::Accepted) {
		ReloadContentIfNeeded();
		background.reset();
		ResetGame();
		const fs::path dir = opt.data / "multiplayer_cache"; // rien n'y est gardé d'une partie à l'autre
		std::error_code ec;
		fs::remove_all(dir, ec);
		fs::create_directories(dir, ec);
		game = std::make_unique<Game>(content, settings, pluginSettings, pool, renderer.get(), Ui());
		GameOptions o;
		o.plugins = false; // les plugins tournent sur le serveur
		o.persistent = false;
		o.link = client.get();
		o.maxViewDistance = client->ViewDistance();
		if (!game->Open(dir, client->World(), o)) {
			client.reset();
			LeaveGame();
			Ui().Notify(std::string(ui::Tr("app.error.prepare_game")), Ui().Style().danger);
			return;
		}
		if (playerAppearance)
			game->SetPlayerAppearance(playerAppearance);
		client->Attach(*game);
		if (playerAppearance)
			client->SendAppearance(*playerAppearance);
		screen = Screen::Playing;
		consoleOpen = false;
		SetSceneVisible(true);
		CaptureMouse(true);
		audio.PlayGame();
	} else if (client->GetStage() == net::Client::Stage::Closed && game && game->Remote()) {
		LeaveGame();
		screen = Screen::Connecting; // dit pourquoi la partie s'est arrêtée
		formsDirty = true;
	}
}

void App::ResetGame() {
	if (studio)
		studio->ReleaseGame();
	if (editor)
		editor->active = false;
	game.reset();
}

void App::ApplyHotReload() {
	FileChanges ch = hotReload.Take();
	if (ch.Empty())
		return;
	DIAG_ZONE("App::ApplyHotReload");
	std::vector<std::string> parts;
	if (!ch.definitions.empty()) {
		// Blocs redéfinis dans le même registre (identifiants stables), textures et tables
		// de maillage refaites, chunks remaillés : le monde reste ouvert.
		content.ReloadDefinitions(pool);
		audio.IndexSounds(content.plugins);
		ApplyLanguage(); // catalogues i18n des plugins rechargés comme les autres JSON
		content.UploadTextures(*renderer);
		for (Game *g : {game.get(), background.get()})
			if (g) {
				g->World().SetMeshContext(content.meshContext);
				g->World().RemeshAll();
			}
		parts.push_back(i18n::Msg("app.reload.definitions", ch.definitions.size()));
	} else if (!ch.textures.empty()) {
		const size_t layers = content.ReloadTextureFiles(ch.textures);
		if (layers)
			content.UploadTextures(*renderer);
		parts.push_back(i18n::Msg("app.reload.textures", ch.textures.size(), layers));
	}
	if (!ch.sources.empty()) {
		std::vector<fs::path> dirs;
		for (const voxel::PluginInfo &m : content.plugins.Plugins())
			if (std::ranges::any_of(ch.sources, [&](const fs::path &p) { return p.generic_string().starts_with(m.directory.generic_string() + "/"); }))
				dirs.push_back(m.directory);
		BuildPlugins(dirs);
		parts.push_back(i18n::Msg("app.reload.sources", ch.sources.size()));
	}
	if (!ch.models.empty() || !ch.definitions.empty()) {
		// Rigs des créatures et modèles articulés rechargés (édition dans le Studio) :
		// les entités sont remaillées à la prochaine image.
		content.LoadEntityRigs();
		for (Game *g : {game.get(), background.get()})
			if (g)
				g->ReloadEntityModels();
	}
	if (!ch.models.empty())
		parts.push_back(i18n::Msg("app.reload.models", ch.models.size()));
	if (studio)
		studio->FilesChanged(ch);
	std::string files;
	size_t listed = 0;
	for (const auto *list : {&ch.sources, &ch.definitions, &ch.textures, &ch.models})
		for (const fs::path &p : *list)
			if (listed++ < 3)
				files += (files.empty() ? "" : ", ") + p.filename().string();
	if (listed > 3)
		files += std::format(" (+{})", listed - 3);
	std::string summary;
	for (const std::string &p : parts)
		summary += (summary.empty() ? "" : ", ") + p;
	const std::string msg = i18n::Msg("app.reload.summary", summary, files);
	if (game)
		game->Log(msg);
	else
		core::log::Info("{}", i18n::Localize(msg));
	Ui().Notify(i18n::Localize(msg), Ui().Style().info);
	reloadLog.push_back(msg);
	if (reloadLog.size() > 50)
		reloadLog.erase(reloadLog.begin());
}

void App::BuildPlugins(const std::vector<fs::path> &pluginDirs, bool test) {
	if (builder.Running()) {
		for (const fs::path &dir : pluginDirs)
			if (std::ranges::find(pendingBuilds, dir) == pendingBuilds.end())
				pendingBuilds.push_back(dir);
		return;
	}
	if (auto commands = PluginBuildCommands(pluginDirs, test); !commands.empty())
		builderCompiles = builder.Start(std::move(commands));
}

void App::UpdateBuilder() {
	if (builder.Poll() && std::exchange(builderCompiles, false)) {
		const std::string message = i18n::Msg(builder.Succeeded() ? "plugin.log.built" : "plugin.log.build_errors");
		if (builder.Succeeded() && game && game->PluginsHost())
			game->ReloadPlugins(); // hooks, systèmes et commandes ; entités et blocs conservés
		if (game)
			game->Log(message);
		Ui().Notify(i18n::Localize(message), builder.Succeeded() ? Ui().Style().success : Ui().Style().danger);
		if (studio)
			studio->BuildFinished();
	}
	if (!builder.Running() && !pendingBuilds.empty())
		BuildPlugins(std::exchange(pendingBuilds, {}));
}

void App::LeaveGame() {
	const bool remote = game && game->Remote();
	if (remote && client)
		client->Leave();
	ResetGame(); // sauvegarde dans le destructeur
	if (remote && client && client->Error().empty())
		client.reset();
	screen = Screen::Main;
	CaptureMouse(false);
	if (settings.menuMusic)
		audio.PlayMenu();
	else
		audio.Stop();
	EnsureBackground();
}

void App::EnsureBackground() {
	if (game || !settings.menuBackground) {
		if (!game)
			background.reset();
		SetSceneVisible(game != nullptr || background != nullptr);
		return;
	}
	if (background)
		return;
	// Aperçu du menu : monde partiel (surface seule), sans entités ni plugins,
	// régénéré à chaque lancement (jamais sauvegardé).
	WorldSettings ws;
	ws.name = "menu";
	ws.seed = 20261110;
	ws.relief = 1.25f;
	ws.creatures = false;
	ws.startTime = 0.36f;
	ws.dayCycle = false;
	const fs::path dir = opt.data / "menu_background";
	std::error_code ec;
	fs::remove_all(dir, ec);
	background = std::make_unique<Game>(content, settings, pluginSettings, pool, renderer.get(), Ui());
	GameOptions o;
	o.plugins = false;
	o.persistent = false;
	o.cinematic = true;
	o.preview = true; // seulement une partie du monde (surface), sans entités
	if (!background->Open(dir, ws, o)) {
		background.reset();
		return;
	}
	background->Teleport({40.5f, float(background->World().Terrain().SurfaceHeight(40, 40)) + 26.f, 40.5f});
	SetSceneVisible(true);
}

void App::ApplyLanguage() { content.ApplyLanguage(!opt.language.empty() ? opt.language : settings.language); }

void App::ApplySettings() {
	ApplyLanguage();
	SetVSync(settings.vsync);
	audio.SetVolumes(settings.masterVolume, settings.musicVolume, settings.effectsVolume);
	audio.SetShuffle(settings.shuffleMusic);
	Canvas().SetScale(displayScale * parameters::graphics::kUiScale.Clamp(settings.uiScale));
	if (content.connectedTextures != settings.connectedGlass) {
		content.connectedTextures = settings.connectedGlass;
		content.meshContext = voxel::MeshContext::Build(content.blocks, content.connectedTextures);
		for (Game *g : {game.get(), background.get()})
			if (g) {
				g->World().SetMeshContext(content.meshContext);
				g->World().RemeshAll();
			}
	}
	if (game)
		game->ApplySettings();
	if (background)
		background->ApplySettings();
	if (!game) {
		if (settings.menuMusic)
			audio.PlayMenu();
		else
			audio.Stop();
		EnsureBackground();
	}
}

void App::OpenStudio() {
	if (!studio)
		studio = std::make_unique<Studio>(*this);
	if (studio->Open())
		CaptureMouse(false); // libère la souris : le monde continue de tourner derrière le Studio
}

void App::OpenServers() {
	if (!servers)
		servers = std::make_unique<ServersWindow>(*this);
	if (servers->Open())
		CaptureMouse(false);
}

voxel::PluginSelection App::PluginChoice() const { return Content::Selection(settings.disabledPlugins, settings.game, opt.check); }

std::vector<voxel::PluginInfo> App::PluginPlan() const {
	std::vector<voxel::PluginInfo> plan = content.plugins.Plugins();
	voxel::ResolvePlugins(plan, PluginChoice());
	return plan;
}

void App::TogglePlugin(const std::string &id, bool enabled) {
	const std::vector<voxel::PluginInfo> before = PluginPlan();
	voxel::PluginSelection choice = PluginChoice();
	voxel::SelectPlugin(before, choice, id, enabled);
	settings.disabledPlugins = std::move(choice.disabled);
	settings.game = std::move(choice.game);
	contentDirty = true;
	formsDirty = true;
	settings.Save(settingsFile);
	// Un choix peut en entraîner d'autres (dépendances, jeu remplacé) : on les nomme.
	std::string on, off;
	for (const voxel::PluginInfo &p : PluginPlan()) {
		const auto old = std::ranges::find(before, p.id, &voxel::PluginInfo::id);
		if (p.id != id && old != before.end() && old->enabled != p.enabled) {
			std::string &list = p.enabled ? on : off;
			list += (list.empty() ? "" : ", ") + p.name;
		}
	}
	if (!on.empty())
		Ui().Notify(i18n::Fmt("ui.plugins.also_enabled", on), Ui().Style().info);
	if (!off.empty())
		Ui().Notify(i18n::Fmt("ui.plugins.also_disabled", off), Ui().Style().warning);
}

void App::ToggleStudio() {
	if (!studio || !studio->IsOpen()) {
		OpenStudio();
		return;
	}
	// Bascule le focus entre la fenêtre du jeu et celle du Studio.
	if (Window().HasInputFocus())
		studio->Raise();
	else
		FocusGame();
}

void App::ToggleServers() {
	if (!servers || !servers->IsOpen()) {
		OpenServers();
		return;
	}
	// Bascule le focus entre la fenêtre du jeu et celle des serveurs.
	if (Window().HasInputFocus())
		servers->Raise();
	else
		FocusGame();
}

void App::FocusGame() {
	Window().Raise();
	if (game && screen == Screen::Playing && !consoleOpen && !game->ModalOpen())
		CaptureMouse(true);
}

void App::TitleButtons(std::vector<ui::FrameButton> &left, std::vector<ui::FrameButton> &) {
	using ui::icons::MaterialIcons;
	left.push_back({.id = "studio",
					.icon = ui::icons::Codepoint(MaterialIcons::VIEW_IN_AR),
					.tooltip = std::string(ui::Tr("app.titlebar.studio"))});
	left.push_back({.id = "servers",
					.icon = ui::icons::Codepoint(MaterialIcons::DNS),
					.tooltip = std::string(ui::Tr("app.titlebar.servers"))});
}

void App::OnTitleButton(std::string_view id) {
	if (id == "studio")
		ToggleStudio();
	else if (id == "servers")
		ToggleServers();
}

namespace {

void HandleEvents(App &app) {
	DIAG_ZONE("HandleEvents");
	if (app.Events().IsQuitRequested())
		app.RequestQuit();

	app.player.lookDX = app.player.lookDY = 0;
	app.player.hotbarDelta = 0;
	app.player.hotbarSelect = -1;
	app.player.gesture = 0;
	app.player.cycleSwimStyle = app.player.cycleCamera = app.player.swapHands = false;
	app.player.pickBlock = app.player.drop = app.player.dropStack = false;

	auto justPressed = [&](SDL_Keycode k) { return app.Events()[k].IsJustPressed(); };
	const bool playing = app.screen == Screen::Playing && !app.consoleOpen;

	// Caméra libre (éditeur) : regard au clic droit, vitesse à la molette.
	if (playing && app.editor && app.editor->active && app.Window().HasInputFocus()) {
		if (app.Events()[sdl3::MouseButton::Right].IsPressed()) {
			app.player.lookDX += app.Events().MouseRelX();
			app.player.lookDY += app.Events().MouseRelY();
		}
		if (app.Events().WheelY() != 0.f && !app.Ui().WantsMouse())
			app.editorWheel += app.Events().WheelY();
	}

	// Souris capturée (jeu) : regard aux déplacements, molette = barre d'outils.
	if (playing && app.mouseCaptured) {
		app.player.lookDX += app.Events().MouseRelX();
		app.player.lookDY += app.Events().MouseRelY();
		const float wy = app.Events().WheelY();
		if (wy != 0.f)
			app.player.hotbarDelta -= wy > 0.f ? 1 : (wy < 0.f ? -1 : 0);
	}

	// Raccourcis clavier (appui simple, sans répétition) — « return » sort du bloc.
	auto shortcuts = [&]() {
		if (justPressed(SDLK_F10)) { // global : ouvre le Studio ou bascule le focus entre les deux fenêtres
			app.ToggleStudio();
			return;
		}
		if (justPressed(SDLK_F9)) { // global : fenêtre « Serveurs » ou bascule le focus
			app.ToggleServers();
			return;
		}
		if (!app.Window().HasInputFocus() && app.opt.clicks.empty()) // les gestes simulés n'ont pas besoin du focus
			return; // le Studio a le focus : les touches ne pilotent pas le jeu
		if (justPressed(SDLK_F2)) {
			std::error_code ec;
			fs::create_directories("screenshots", ec);
			app.opt.screenshot = std::format("screenshots/voxelia_{}.png", std::chrono::system_clock::now().time_since_epoch().count());
		}
		if (justPressed(SDLK_F11))
			app.Window().SetFullscreen(!app.Window().IsFullscreen());
		if (app.screen == Screen::Playing && app.game) {
			if (app.consoleOpen) {
				if (justPressed(SDLK_ESCAPE)) {
					app.consoleOpen = false;
					app.CaptureMouse(true);
					return;
				}
			} else {
				if (app.game->EmoteWheelOpen()) {
					if (justPressed(SDLK_ESCAPE) || justPressed(SDLK_C))
						app.game->ToggleEmoteWheel();
					return;
				}
				if (justPressed(SDLK_ESCAPE)) {
					if (app.game->SlotsOpen()) {
						app.game->CloseSlots();
						app.CaptureMouse(true);
						return;
					}
					if (app.game->FormOpen()) {
						app.game->CloseForm();
						app.CaptureMouse(true);
						return;
					}
					if (app.game->InventoryOpen()) {
						app.game->ToggleInventory();
						app.CaptureMouse(true);
						return;
					}
					app.SaveThumbnail();
					app.screen = Screen::Paused;
					app.CaptureMouse(false);
					return;
				}
				if (app.game->SlotsOpen()) { // Tab referme le rangement ; les autres touches attendent
					if (justPressed(SDLK_TAB)) {
						app.game->CloseSlots();
						app.CaptureMouse(true);
					}
					return;
				}
				if (app.game->FormOpen()) // formulaire : le clavier va aux champs
					return;
				if (justPressed(SDLK_TAB) && !(app.game->InventoryOpen() && app.game->InventoryTextFocused())) {
					app.game->ToggleInventory();
					app.CaptureMouse(!app.game->InventoryOpen());
					return;
				}
				if (justPressed(SDLK_T) || justPressed(SDLK_RETURN) || justPressed(SDLK_SLASH)) {
					app.consoleOpen = true;
					app.terminal.SetHistoryFile(app.opt.data / "console_history.txt");
					app.terminal.Open(justPressed(SDLK_SLASH) ? "/" : "");
					app.CaptureMouse(false);
					return;
				}
				if (justPressed(SDLK_F1))
					app.hudHidden = !app.hudHidden;
				if (justPressed(SDLK_F3))
					app.settings.showDebug = !app.settings.showDebug;
				// Q : jeter un objet ; Ctrl+Q : toute la pile (touche physique, comme ZQSD/WASD).
				if (!(app.editor && app.editor->active) && app.Events()[SDL_SCANCODE_Q].IsJustPressed()) {
					const bool ctrl = sdl3::keyboard::IsPressed(SDL_SCANCODE_LCTRL) || sdl3::keyboard::IsPressed(SDL_SCANCODE_RCTRL);
					app.player.drop = !ctrl;
					app.player.dropStack = ctrl;
				}
				if (justPressed(SDLK_F4)) { // mode éditeur du monde : caméra libre, gizmo, superpositions
					if (!app.editor)
						app.editor = std::make_unique<InGameEditor>();
					app.editor->Toggle(*app.game);
					app.CaptureMouse(!app.editor->active);
					app.Ui().Notify(std::string(ui::Tr(app.editor->active ? "app.world_editor.on" : "app.world_editor.off")));
					return;
				}
				if (app.editor && app.editor->active && !app.Ui().WantsKeyboard()) {
					if (justPressed(SDLK_G))
						app.editor->gizmo.mode = TransformGizmo::Mode::Translate;
					if (justPressed(SDLK_R))
						app.editor->gizmo.mode = TransformGizmo::Mode::Rotate;
					if (justPressed(SDLK_DELETE) && app.editor->selected && app.editor->selected != app.game->Player()) {
						app.game->World().DespawnEntity(app.editor->selected);
						app.editor->selected = {};
					}
				}
				const bool saveShortcut = justPressed(SDLK_F5) ||
										  (justPressed(SDLK_S) && (sdl3::keyboard::IsPressed(SDL_SCANCODE_LCTRL) || sdl3::keyboard::IsPressed(SDL_SCANCODE_RCTRL)));
				if (saveShortcut && !app.game->Remote()) {
					app.game->Save();
					app.Ui().Notify(std::string(ui::Tr("app.world_saved")));
				}
				if (justPressed(SDLK_F) && app.game->CanFly())
					app.game->SetFlying(!app.game->Flying());
				// Avatar : coucous, style de nage, caméra, main gauche.
				if (!(app.editor && app.editor->active)) {
					if (justPressed(SDLK_V))
						app.player.gesture = int(voxel::AvatarGesture::Wave);
					if (justPressed(SDLK_B))
						app.player.gesture = int(voxel::AvatarGesture::WaveBoth);
					if (justPressed(SDLK_N))
						app.player.gesture = int(voxel::AvatarGesture::WaveSmall);
					if (justPressed(SDLK_C)) // roue des émotes : la souris est libérée avec les fenêtres du jeu
						app.game->ToggleEmoteWheel();
					if (justPressed(SDLK_K))
						app.player.cycleSwimStyle = true;
					if (justPressed(SDLK_X))
						app.player.swapHands = true;
				}
				if (justPressed(SDLK_F6))
					app.player.cycleCamera = true;
				for (int i = 0; i < 9; ++i)
					if (justPressed(SDL_Keycode(SDLK_1 + Uint32(i))))
						app.player.hotbarSelect = i;
			}
		} else if (app.screen == Screen::Paused && justPressed(SDLK_ESCAPE) && !app.Ui().WantsKeyboard()) {
			app.screen = Screen::Playing;
			app.CaptureMouse(true);
		} else if (justPressed(SDLK_ESCAPE) && app.screen != Screen::Main && !app.Ui().WantsKeyboard()) {
			switch (app.screen) {
			case Screen::Settings:
				app.audio.SetVolumes(app.settings.masterVolume, app.settings.musicVolume, app.settings.effectsVolume);
				app.screen = app.settingsReturn;
				break;
			case Screen::PluginDetail: app.screen = Screen::Plugins; break;
			case Screen::PluginSettings: app.screen = app.pluginReturn; break;
			case Screen::WorldSettings: app.screen = app.game ? Screen::Paused : Screen::Worlds; break;
			case Screen::Features: app.screen = app.game ? Screen::Paused : Screen::Main; break;
			case Screen::Connecting:
				app.client.reset();
				app.screen = Screen::Multiplayer;
				break;
			default: app.screen = Screen::Main; break;
			}
		}
	};
	shortcuts();

	// Fenêtre modale ouverte ou fermée par un plugin (formulaire) : souris libérée / reprise.
	if (app.game && app.screen == Screen::Playing) {
		const bool modal = app.game->ModalOpen();
		if (modal != app.modalShown) {
			app.modalShown = modal;
			if (!app.consoleOpen)
				app.CaptureMouse(!modal);
		}
	}
	// États continus lus directement auprès de SDL, seulement si la fenêtre du jeu a le focus.
	PlayerInput &p = app.player;
	const bool focused = app.Window().HasInputFocus();
	const bool active = focused && app.screen == Screen::Playing && !app.consoleOpen && (!app.game || !app.game->ModalOpen());
	auto key = [&](SDL_Scancode s) { return active && sdl3::keyboard::IsPressed(s); };
	p.moveZ = float(key(SDL_SCANCODE_W)) - float(key(SDL_SCANCODE_S));
	p.moveX = float(key(SDL_SCANCODE_D)) - float(key(SDL_SCANCODE_A));
	p.jump = key(SDL_SCANCODE_SPACE);
	p.descend = key(SDL_SCANCODE_LSHIFT) && app.game && app.game->Flying();
	// Maj : s'accroupir au sol (descendre en vol) ; Ctrl ou double-tap W : courir.
	const double nowSec = double(sdl3::GetTicksMS()) / 1000.0;
	const bool doubleTapOk = !(app.editor && app.editor->active);
	if (active && doubleTapOk && app.Events()[SDL_SCANCODE_W].IsJustPressed()) {
		if (nowSec - app.lastWPress <= 0.30)
			app.sprintLatch = true;
		app.lastWPress = nowSec;
	}
	if (!active || !sdl3::keyboard::IsPressed(SDL_SCANCODE_W) || (app.editor && app.editor->active))
		app.sprintLatch = false;
	if (active && doubleTapOk && app.game && app.game->CanFly() && app.Events()[SDL_SCANCODE_SPACE].IsJustPressed()) {
		if (nowSec - app.lastSpacePress <= 0.30) { // double-tap Espace : bascule le vol
			app.game->SetFlying(!app.game->Flying());
			app.lastSpacePress = -10.0;
		} else {
			app.lastSpacePress = nowSec;
		}
	}
	p.crouch = key(SDL_SCANCODE_LSHIFT) && app.game && !app.game->Flying();
	p.sprint = key(SDL_SCANCODE_LCTRL) || key(SDL_SCANCODE_RCTRL) || (p.moveZ > 0.f && app.sprintLatch);
	const sdl3::MouseState mouse = sdl3::mouse::State();
	// Les évènements simulés (--click) passent par la file SDL sans toucher l'état souris global.
	const bool eventLeft = app.Events()[sdl3::MouseButton::Left].IsPressed();
	const bool eventRight = app.Events()[sdl3::MouseButton::Right].IsPressed();
	p.primary = active && app.mouseCaptured && (mouse.Left() || eventLeft);
	p.secondary = active && app.mouseCaptured && (mouse.Right() || eventRight);
	p.pickBlock = active && app.mouseCaptured && app.Events()[sdl3::MouseButton::Middle].IsJustPressed();
	p.use = key(SDL_SCANCODE_E);
	if (app.opt.noInput) { // captures automatisées : le joueur n'obéit qu'aux commandes (--exec)
		const PlayerInput oneShots = p;
		p = PlayerInput{};
		p.gesture = oneShots.gesture;
		p.cycleCamera = oneShots.cycleCamera;
		p.pickBlock = oneShots.pickBlock;
		p.drop = oneShots.drop;
		p.dropStack = oneShots.dropStack;
		p.primary = oneShots.primary;
		p.secondary = oneShots.secondary;
		p.use = oneShots.use;
		const std::string &h = app.opt.hold; // --hold : touches maintenues par l'essai automatique, une fois les --exec appliqués
		if (!h.empty() && app.screen == Screen::Playing && app.execDone && ++app.holdFrame > 30) {
			const auto held = [&h](std::string_view action) { return h.find(action) != std::string::npos; };
			p.primary = held("primary");
			p.secondary = held("secondary");
			p.use = held("use");
			if (const size_t at = h.find("use:"); at != std::string::npos) { // « use:2 » : deux pressions, une par seconde
				const int frame = app.holdFrame - 31;
				p.use = frame / 60 < std::atoi(h.c_str() + at + 4) && frame % 60 < 6;
			}
			p.jump = held("jump");
			p.sprint = held("sprint");
			p.crouch = held("crouch");
			p.moveZ = float(held("forward")) - float(held("back"));
			p.moveX = float(held("right")) - float(held("left"));
		}
	}
}

/// Écran demandé en ligne de commande (captures automatisées de chaque menu).
void SelectScreen(App &app, const std::string &name) {
	app.draft = app.settings;
	app.pluginDraft = app.pluginSettings;
	for (const auto &m : app.content.plugins.Plugins())
		if (!m.settings.empty())
			app.selectedPlugin = m.id;
	app.PrepareNewWorld();
	app.newSeedText = "257417211";
	if (const auto worlds = app.ListWorlds(); !worlds.empty()) {
		app.editWorldFolder = worlds.front().first;
		app.editWorld = worlds.front().second;
	}
	if (name == "skins")
		app.OpenAvatarStudio();
	const std::pair<std::string_view, Screen> map[] = {{"main", Screen::Main},		 {"new", Screen::NewWorld},		   {"worlds", Screen::Worlds},
													   {"world", Screen::WorldSettings}, {"plugins", Screen::Plugins},			   {"plugin", Screen::PluginDetail},
													   {"pluginsettings", Screen::PluginSettings}, {"settings", Screen::Settings},
													   {"pause", Screen::Paused}, {"features", Screen::Features}, {"multiplayer", Screen::Multiplayer}};
	for (const auto &[key, s] : map)
		if (name == key && ((s != Screen::Paused && s != Screen::Features) || app.game)) {
			app.screen = s;
			if (s == Screen::Paused)
				app.CaptureMouse(false);
		}
}

} // namespace

void App::PrepareNewWorld() {
	newWorld = WorldSettings{};
	newWorld.name = std::string(ui::Tr("newworld.name.example"));
	newWorld.seed = core::Mix64(sdl3::GetTicksMS() * 7919) % 1000000000;
	newSeedText = std::to_string(newWorld.seed);
	// Un jeu actif vient avec son terrain : proposé d'office, il reste modifiable.
	for (const voxel::PluginInfo &m : content.plugins.Plugins())
		if (m.enabled && m.kind == voxel::PluginKind::Game && !m.generators.empty())
			UsePluginGenerator(newWorld, m.generators.front());
}

/// --no-input : la vraie souris et le vrai clavier ne touchent à rien, seuls passent les gestes simulés.
static bool SDLCALL OnlySimulatedInput(void *, SDL_Event *e) {
	switch (e->type) {
	case SDL_EVENT_MOUSE_MOTION: return e->motion.which == kSimulatedMouse;
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
	case SDL_EVENT_MOUSE_BUTTON_UP: return e->button.which == kSimulatedMouse;
	case SDL_EVENT_MOUSE_WHEEL: return e->wheel.which == kSimulatedMouse;
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP: return e->key.which == kSimulatedMouse;
	case SDL_EVENT_TEXT_INPUT: return e->text.reserved == kSimulatedMouse;
	default: return true;
	}
}

void App::SimulateClicks() {
	constexpr int kFirst = 120, kEach = 12; // images avant le premier geste, puis entre deux
	if (clickIndex >= opt.clicks.size() || (opt.world.empty() && opt.join.empty() && !opt.fresh ? false : !execDone))
		return;
	const int step = ++clickFrame - kFirst - int(clickIndex) * kEach;
	if (step < 0)
		return;
	const std::string &action = opt.clicks[clickIndex];
	const size_t colon = action.find(':');
	const std::string kind = action.substr(0, colon), what = action.substr(colon + 1);
	if (step >= kEach - 1) {
		++clickIndex;
		return;
	}
	const sdl3::WindowID target = opt.servers && servers && servers->IsOpen() ? servers->WindowId() : Window().GetId(); // --servers : gestes dans sa fenêtre
	auto key = [&](SDL_Keycode code, SDL_Keymod mod, bool down) {
		SDL_Event k{};
		k.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
		k.key.windowID = target;
		k.key.which = kSimulatedMouse;
		k.key.key = code;
		k.key.scancode = SDL_GetScancodeFromKey(code, nullptr);
		k.key.mod = mod;
		k.key.down = down;
		SDL_PushEvent(&k);
	};
	auto mouse = [&](float x, float y) {
		SDL_Event e{};
		e.type = SDL_EVENT_MOUSE_MOTION;
		e.motion.windowID = target;
		e.motion.which = kSimulatedMouse;
		e.motion.x = x;
		e.motion.y = y;
		SDL_PushEvent(&e);
	};
	auto button = [&](float x, float y, uint8_t which, bool down) {
		SDL_Event b{};
		b.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
		b.button.windowID = target;
		b.button.which = kSimulatedMouse;
		b.button.button = which;
		b.button.down = down;
		b.button.clicks = 1;
		b.button.x = x;
		b.button.y = y;
		SDL_PushEvent(&b);
	};
	if (kind == "type") {
		if (step == 2) {
			SDL_Event t{};
			t.type = SDL_EVENT_TEXT_INPUT;
			t.text.windowID = target;
			t.text.reserved = kSimulatedMouse;
			t.text.text = action.c_str() + colon + 1; // reste valable jusqu'à la lecture de l'évènement
			SDL_PushEvent(&t);
		}
		return;
	}
	if (kind == "key") { // « ctrl+shift+c », « return », « tab »…
		SDL_Keymod mod = SDL_KMOD_NONE;
		SDL_Keycode code = SDLK_UNKNOWN;
		for (const String &part : String(what).Split('+')) {
			const std::string name(part);
			if (name == "ctrl")
				mod = SDL_Keymod(mod | SDL_KMOD_LCTRL);
			else if (name == "shift")
				mod = SDL_Keymod(mod | SDL_KMOD_LSHIFT);
			else
				code = SDL_GetKeyFromName(name.c_str());
		}
		if (step == 2)
			key(code, mod, true);
		else if (step == 5)
			key(code, SDL_KMOD_NONE, false);
		return;
	}
	const auto v = String(what).Split(',');
	auto number = [&](size_t i) { return i < v.size() ? std::strtof(v[i].c_str(), nullptr) : 0.f; };
	if (kind == "drag") {
		const float k = std::clamp(float(step - 3) / 5.f, 0.f, 1.f), x = number(0) + (number(2) - number(0)) * k, y = number(1) + (number(3) - number(1)) * k;
		mouse(x, y);
		if (step == 2 || step == 9)
			button(x, y, SDL_BUTTON_LEFT, step == 2);
		return;
	}
	const bool right = std::ranges::find(v, String("right")) != v.end(), middle = std::ranges::find(v, String("middle")) != v.end();
	const bool shift = std::ranges::find(v, String("shift")) != v.end();
	if (shift && (step == 1 || step == 8))
		key(SDLK_LSHIFT, step == 1 ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE, step == 1);
	mouse(number(0), number(1));
	if (step == 3 || step == 6)
		button(number(0), number(1), middle ? SDL_BUTTON_MIDDLE : (right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT), step == 3);
}

bool App::OnInit() {
	if (opt.noInput)
		SDL_SetEventFilter(OnlySimulatedInput, nullptr);
	displayScale = Window().DisplayScale();
	if (displayScale <= 0)
		displayScale = 1.f;
	Canvas().SetScale(displayScale * settings.uiScale);
	// Traductions : découvre games/voxelia/i18n (ou lang) automatiquement avant de construire l'interface.
	i18n::SetupOptions setup;
	setup.appName = "voxelia";
	setup.source = "fr";
	setup.fallback = "en";
	setup.preferred = ui::SystemLanguages();
	(void)i18n::Setup(setup);
	avatarStudio = std::make_unique<avatar::AvatarStudio>(*this);
	playerAppearance = std::make_shared<avatar::Appearance>(avatarStudio->applied);
	BuildInterface(*this); // interface conservée (factory builder), rendue par Begin/Render/End
	// Les entrées (souris, clavier) sont filtrées sur la fenêtre du jeu : elles ne
	// proviennent plus du Studio, et réciproquement.
	Ui().SetWindow(Window().GetId());
	interface->SetWindow(Window().GetId());
	ApplyLanguage(); // réglage, --lang, sinon langue du système la plus proche
	interface->SetTranslator(&ui::I18n());
	BuildFormScreens(); // écran « Paramètres » retenu (factory builder + CSS statique + i18n)
	renderer = voxel::Renderer::Create(Device());
	if (!renderer)
		return false;

	SetSceneVisible(false);
	content.connectedTextures = settings.connectedGlass;
	content.Load(opt.plugins, PluginChoice(), pool);
	ApplyLanguage(); // catalogues des plugins chargés : superposition à chaud, sans redémarrage
	content.UploadTextures(*renderer);
	const fs::path corePlugin = opt.plugins / "vanilla";
	audio.Init(corePlugin / "sounds" / "musics", corePlugin / "sounds" / "UI");
	audio.IndexSounds(content.plugins);
	if (!opt.i18nDump.empty()) { // --i18n-dump : textes visibles des plugins (clé → texte du JSON), puis sortie
		const dataio::NodePtr texts = dataio::Node::MakeObject();
		for (const auto &[key, text] : content.sourceTexts)
			texts->Set(key, dataio::Node::MakeString(text));
		std::ofstream(opt.i18nDump, std::ios::binary) << dataio::WriteJson(texts, 1).CStr() << '\n';
		RequestQuit();
	}
	if (opt.check) { // --check : erreurs des plugins, une par ligne, puis sortie
		auto problems = content.Check([this](std::string_view id) { return audio.ResolveSound(id).has_value(); });
		for (Content::PluginProblem &p : Content::CheckPlugins(content.plugins.Plugins()))
			problems.push_back(std::move(p.message));
		for (const std::string &p : problems)
			std::puts(i18n::Localize(p).c_str());
		std::puts(i18n::TrN("app.check.problems", int64_t(problems.size())).c_str());
		std::fflush(stdout);
		RequestQuit();
	}
	audio.SetVolumes(settings.masterVolume, settings.musicVolume, settings.effectsVolume);
	audio.SetShuffle(settings.shuffleMusic);
	Window().StartTextInput();

	if (opt.join.empty() && (!opt.world.empty() || opt.fresh || !opt.exec.empty())) {
		const std::string folder = opt.world.empty() ? settings.lastWorld : opt.world;
		std::optional<WorldSettings> fresh;
		if (opt.fresh) {
			WorldSettings ws;
			ws.name = folder;
			ws.seed = opt.seedSet ? opt.seed : core::Mix64(sdl3::GetTicksMS()) % 1000000000;
			if (!opt.generator.empty()) {
				if (const voxel::PluginGenerator *g = FindPluginGenerator(content.plugins, opt.generator))
					UsePluginGenerator(ws, *g);
				else
					core::log::Warn("--generator : générateur « {} » non déclaré par un plugin activé", opt.generator);
			}
			fresh = ws;
		}
		StartGame(folder, fresh);
	} else if (!opt.join.empty()) {
		EnsureBackground();
		net::JoinRequest r;
		if (!net::ParseAddress(opt.join, r.host, r.port))
			core::log::Warn("--join : adresse illisible « {} »", opt.join);
		r.name = opt.name.empty() ? "Joueur" : opt.name;
		r.role = ParseRole(opt.role).value_or(Role::Survival);
		r.skin = settings.playerSkin;
		if (const char *p = std::getenv("VOXELIA_PASSWORD"))
			r.accountPassword = p;
		if (const char *p = std::getenv("VOXELIA_ROLE_PASSWORD"))
			r.rolePassword = p;
		Join(std::move(r));
	} else {
		if (settings.menuMusic)
			audio.PlayMenu();
		EnsureBackground();
	}
	if (!opt.screen.empty())
		SelectScreen(*this, opt.screen);
	if (opt.studio) {
		OpenStudio();
		for (const fs::path &f : opt.studioFiles)
			studio->QueueOpen(f);
		for (const std::string &t : opt.studioTabs)
			studio->ActivateTab(t);
		// Gestes simulés : joués l'un après l'autre, les derniers peu avant la capture.
		for (size_t i = 0; i < opt.studioDrags.size(); ++i)
			if (const auto v = String(opt.studioDrags[i]).Split(','); v.size() >= 4) { // x0,y0,x1,y1[,alt|shift|ctrl][,=texte ou =key:ctrl+r]
				uint16_t mods = 0;
				std::string typed;
				for (size_t k = 4; k < v.size(); ++k) {
					const std::string word(v[k]);
					mods = uint16_t(mods | (word == "alt" ? SDL_KMOD_LALT : word == "shift" ? SDL_KMOD_LSHIFT : word == "ctrl" ? SDL_KMOD_LCTRL : SDL_KMOD_NONE));
					if (word.starts_with('='))
						typed = word.substr(1);
				}
				studio->SimulateDrag(std::strtof(v[0].c_str(), nullptr), std::strtof(v[1].c_str(), nullptr), std::strtof(v[2].c_str(), nullptr),
									 std::strtof(v[3].c_str(), nullptr), i == 0 ? std::max(1, opt.frames - 40 - 34 * int(opt.studioDrags.size())) : 20, mods, std::move(typed));
			}
		// --screenshot F.png : la fenêtre du Studio est capturée aussi (F_studio.png), peu avant la fin.
		if (!opt.screenshot.empty()) {
			fs::path shot = opt.screenshot;
			shot.replace_filename(shot.stem().string() + "_studio" + shot.extension().string());
			studio->RequestScreenshot(shot.string(), std::max(1, opt.frames - 3));
		}
	}
	if (opt.studioEdit && studio)
		studio->SetWorldEdit();
	if (opt.servers) {
		OpenServers();
		if (!opt.screenshot.empty()) {
			fs::path shot = opt.screenshot;
			shot.replace_filename(shot.stem().string() + "_serveurs" + shot.extension().string());
			servers->RequestScreenshot(shot.string(), std::max(1, opt.frames - 3));
		}
	}
	return true;
}

void App::OnUpdate(double frameSeconds) {
	const float dt = float(frameSeconds);
	HandleEvents(*this);
	SimulateClicks();
	const double now = double(sdl3::GetTicksMS()) / 1000.0;
	UpdateClient(now);
	UpdateMultiplayer(*this, now);
	if (FormScreenActive())
		SyncFormScreens(); // catégorie active, curseurs entiers, choix indexés
	if (game) {
		if (!execDone && game->WorldLoaded()) {
			for (const auto &cmd : opt.exec)
				game->ExecuteConsole(cmd);
			execDone = true;
			if (opt.editor && !(editor && editor->active)) {
				editor = std::make_unique<InGameEditor>();
				editor->Toggle(*game);
				CaptureMouse(false);
			}
		}
		if (editor && editor->active) { // les commandes pilotent la caméra libre, le joueur attend
			PlayerInput cam = player;
			const bool keys = screen == Screen::Playing && !consoleOpen && !Ui().WantsKeyboard() && Window().HasInputFocus();
			if (keys) {
				cam.jump = sdl3::keyboard::IsPressed(SDL_SCANCODE_SPACE) || sdl3::keyboard::IsPressed(SDL_SCANCODE_E);
				cam.descend = sdl3::keyboard::IsPressed(SDL_SCANCODE_LSHIFT) || sdl3::keyboard::IsPressed(SDL_SCANCODE_Q);
			}
			editor->Update(*game, cam, dt, keys && sdl3::keyboard::IsPressed(SDL_SCANCODE_LCTRL), editorWheel);
			editorWheel = 0;
			game->Update(PlayerInput{}, dt);
		} else {
			game->Update(screen == Screen::Playing ? player : PlayerInput{}, dt);
		}
	} else if (background) {
		background->Update(PlayerInput{}, dt);
	}
	if (client && game && game->Remote())
		client->SendInput(now);
	hotReload.Update(content.plugins, pool);
	ApplyHotReload();
	UpdateBuilder();
	audio.Update(dt);
	{ // sons des entités (émetteurs), spatialisés autour de la caméra du joueur
		static std::vector<SoundSource> sources;
		sources.clear();
		if (game)
			game->CollectSounds(game->Camera().position, sources);
		audio.UpdateEmitters(sources, game ? game->Camera().position : math::FVector3{}, game ? game->Camera().yaw : 0.f);
		if (game)
			game->DropFinishedSounds(audio.Finished());
		audio.HoldPlaylist(game && game->MusicTaken()); // une seule musique à la fois
	}
	if (studio && studio->IsOpen())
		studio->Frame(dt);
	if (servers && servers->IsOpen())
		servers->Frame(dt);
}

void App::OnOffscreen() {
	if (game)
		game->Render(*this);
	else if (background)
		background->Render(*this);
}

void App::OnRender(const sdl3::FRect &area, double) {
	const float dt = FrameSeconds();
	// Le HUD et l'éditeur du monde sont bornés à la zone de contenu (sous la barre de titre).
	Canvas().PushClip(area);
	if (!hudHidden && game && (screen == Screen::Playing || screen == Screen::Paused || screen == Screen::Features)) {
		game->DrawHud(Canvas(), dt, area);
		if (screen == Screen::Playing)
			game->DrawEmoteWheel(Canvas(), area);
		if (editor && editor->active && screen == Screen::Playing)
			editor->Draw(Ui(), *game);
	}
	Canvas().PopClip();
	if (screen == Screen::Main && !background) // pas de monde animé derrière le menu : dégradé
		Canvas().FillGradientV(area, sdl3::Rgba(28, 46, 78), sdl3::Rgba(10, 12, 18));
	UpdateInterface(*this, dt);	  // arbre reconstruit seulement si l'écran affiché a changé
	interface->Present(dt, area); // menus ou console, bornés à la zone de contenu
	if (FormScreenActive())
		PresentFormScreens(area, dt); // écran de formulaire retenu
	if (Ui().Clicked())
		audio.Click();
}

void App::OnShutdown() {
	if (studio)
		studio->Close();
	if (servers)
		servers->Close();
	if (client)
		client->Leave();
	ResetGame();
	client.reset();
	background.reset();
	settings.Save(settingsFile);
}

int Run(int argc, char **argv) {
	DIAG_THREAD_NAME("main");
	App app;
	app.opt = ParseArgs(argc, argv);
	if (std::getenv("VOXELIA_DEBUG"))
		core::log::SetMinLevel(core::log::Level::Debug);
	if (!app.opt.server.empty()) {
		net::ServerOptions o;
		o.directory = app.opt.server;
		o.plugins = app.opt.plugins;
		o.port = app.opt.port;
		o.language = app.opt.language;
		int code = 75;
		while (code == 75) // redémarrage demandé
			code = net::RunServer(o);
		return code;
	}
	if (!app.opt.testPlugins.empty()) {
		std::vector<std::string> ids;
		for (const auto part : std::views::split(app.opt.testPlugins, ','))
			ids.emplace_back(std::string_view(part));
		return TestPlugins(app.opt.plugins, ids, app.opt.language, app.opt.exec);
	}
	// Réglages dans le dossier de configuration (~/.config/apps-lib/voxelia/, repris de l'ancien
	// emplacement), sauf dossier de données imposé par --data (installation portable, tests).
	if (app.opt.data == std::filesystem::path(sdl3::filesystem::AppDataDir("voxelia").c_str())) {
		app.settingsFile = sdl3::filesystem::AppConfigFile("voxelia", "settings.json").c_str();
		app.pluginSettingsFile = sdl3::filesystem::AppConfigFile("voxelia", "mod_settings.json").c_str();
	} else {
		app.settingsFile = app.opt.data / "settings.json";
		app.pluginSettingsFile = app.opt.data / "mod_settings.json";
	}
	app.settings = Settings::Load(app.settingsFile);
	app.pluginSettings.Load(app.pluginSettingsFile);
	if (app.opt.vsyncOverride)
		app.settings.vsync = app.opt.vsync;

	app::AppConfig config;
	config.title = "Voxelia";
	config.theme = style::Theme(); // palette du menu principal, partagée par le Studio
	config.width = 1440;
	config.height = 860;
	config.vsync = app.settings.vsync;
	config.scene = true; // scène 3D hors écran (couleur + profondeur + post)
	config.customFrame = true; // barre de titre dessinée (bouton « Studio »)
	config.icon = ui::icons::Codepoint(ui::icons::MaterialIcons::VIEW_IN_AR);
	config.maxFrames = app.opt.frames >= 0 ? uint64_t(app.opt.frames) : 0;
	config.minSeconds = std::max(0.f, app.opt.wait);
	config.screenshot = app.opt.screenshot;
	return app.Run(config);
}

} // namespace voxelia
