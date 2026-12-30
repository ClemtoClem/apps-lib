// Application entière, sans écran, pilotée par la socket comme le ferait une IA : documents, caméra, outils,
// panneaux qui tiennent des copies, mode Jeu, capture, fermeture. Le profil de l'utilisateur n'est pas touché.
#include <cstdlib>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <thread>

#include <cpp-maker/test.hpp>

#include <SDL3/SDL_hints.h>
#include <unistd.h>

#include "sandbox/app/sandbox_app.hpp"

namespace fs = std::filesystem;
using remote::ErrorCode;
using remote::Json;
using remote::Object;

namespace {

/// Variable d'environnement remplacée le temps d'un test.
struct Variable {
	const char *name;
	bool existed = false;
	std::string before{};
	Variable(const char *n, const std::string &value) : name(n) {
		if (const char *v = std::getenv(n)) {
			existed = true;
			before = v;
		}
		::setenv(n, value.c_str(), 1);
	}
	~Variable() {
		if (existed)
			::setenv(name, before.c_str(), 1);
		else
			::unsetenv(name);
	}
};

struct Client {
	std::optional<remote::Connection> link;

	bool Open(const fs::path &folder, const std::atomic<bool> &ended) {
		while (!ended) {
			if (const auto all = remote::Discover(folder); !all.empty())
				if (auto opened = remote::Connection::Open(all.front().path)) {
					link.emplace(std::move(opened.Value()));
					return true;
				}
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		return false;
	}
	/// Résultat ; un objet vide et un test en échec si la demande est refusée.
	Json Ask(std::string_view method, const Json &params = nullptr) {
		const remote::Outcome out = link->Call(method, params);
		if (!out)
			std::printf("  %s : %s\n", std::string(method).c_str(), out.Error().message.c_str());
		CHECK(out.IsOk());
		return out ? *out : Object();
	}
	void Refused(std::string_view method, const Json &params, ErrorCode code) {
		const remote::Outcome out = link->Call(method, params);
		CHECK(out.IsError());
		if (out.IsError())
			CHECK(out.Error().code == code);
	}
};

std::string Str(const Json &object, std::string_view path) { return std::string(object->At(StringView(path.data(), path.size()))->AsString()); }

void Scenario(Client &c, const fs::path &folder) {
	const std::string scene = (folder / "essai.scene").string(), model = (folder / "essai.obj").string();
	CHECK_EQ(Str(c.Ask("app.state"), "mode"), std::string("home"));
	// Une première forme quitte l'accueil.
	const Json box = c.Ask("entity.add_shape", Object({{"shape", "box"}, {"size", remote::Array({2, 1, 2})}, {"name", "Bloc"}}));
	const int64_t id = (*box)["id"]->AsInt();
	Json state = c.Ask("app.state");
	CHECK_EQ(Str(state, "mode"), std::string("editor"));
	CHECK(state->At("document.modified")->AsBool());
	// Rien n'est perdu sans l'avoir demandé.
	c.Refused("document.new", nullptr, ErrorCode::Refused);
	c.Refused("document.save", nullptr, ErrorCode::InvalidParams);
	c.Refused("document.save", Object({{"path", "essai.scene"}}), ErrorCode::InvalidParams);
	c.Refused("app.quit", nullptr, ErrorCode::Refused);
	c.Refused("actions.run", Object({{"action", "file.open"}}), ErrorCode::Refused);
	c.Refused("actions.run", Object({{"action", "file.nwe"}}), ErrorCode::NotFound);
	// L'inspecteur et l'éditeur de script gardent des copies : une requête doit l'emporter.
	c.Ask("entity.select", Object({{"entities", remote::Array({id})}}));
	for (const char *color : {"#ff0000", "#00ff00"}) {
		c.Ask("entity.set_behavior", Object({{"entity", id}, {"light", true}, {"light_color", color}}));
		c.Ask("ui.wait", Object({{"seconds", 0.1}}));
		CHECK_EQ(Str(c.Ask("entity.get", Object({{"entity", id}})), "behavior.light_color"), std::string(color));
	}
	c.Ask("panels.show", Object({{"panel", "script"}}));
	for (const char *text : {"A", "B"}) {
		const std::string source = std::format("class Main extends Scene {{\n\tfn OnStart() {{ print(\"{}\") }}\n}}\n", text);
		c.Ask("script.set", Object({{"entity", 0}, {"source", source}}));
		c.Ask("ui.wait", Object({{"seconds", 0.1}}));
		CHECK_EQ(Str(c.Ask("script.get"), "source"), source);
	}
	CHECK((*c.Ask("script.check", Object({{"entity", 0}})))["valid"]->AsBool());
	CHECK(!(*c.Ask("script.check", Object({{"source", "class {"}})))["valid"]->AsBool(true));
	// Dessin à la souris : deux clics placés par `view.project`, puis une cote exacte.
	c.Ask("entity.select", Object({{"entities", remote::Array()}}));
	c.Ask("tool.set", Object({{"tool", "rectangle"}}));
	c.Refused("camera.set", Object({{"view", "top"}, {"eye", remote::Array({1, 1, 1})}}), ErrorCode::InvalidParams);
	c.Ask("camera.set", Object({{"eye", remote::Array({6, 7, 9})}, {"target", remote::Array({0, 0, 1})}, {"fov", 50}}));
	const Json at = (*c.Ask("view.project", Object({{"points", remote::Array({remote::Array({-1, 0, 2}), remote::Array({1, 0, 3}), remote::Array({12, 14, 18})})}})))["points"];
	CHECK((*(*at)[size_t(2)])["behind_camera"]->AsBool());
	for (size_t i = 0; i < 2; ++i) {
		CHECK((*(*at)[i])["visible"]->AsBool());
		c.Ask("ui.click", Object({{"x", (*(*at)[i])["x"]}, {"y", (*(*at)[i])["y"]}}));
	}
	c.Ask("tool.measure", Object({{"value", "1,5;0,5"}}));
	CHECK_EQ((*c.Ask("scene.get"))["loose_face_count"]->AsInt(), int64_t(1));
	c.Ask("view.add", Object({{"name", "Coin"}}));
	c.Ask("camera.set", Object({{"view", "top"}, {"entities", remote::Array({id})}}));
	CHECK_NEAR((*(*c.Ask("view.show", Object({{"name", "Coin"}})))["eye"])[size_t(1)]->AsNumber(), 7.0, 0.01);
	c.Refused("view.show", Object({{"name", "?"}}), ErrorCode::NotFound);
	// Jeu : la scène du document n'est pas touchée, la console rapporte le script.
	const Json game = c.Ask("game.play", Object({{"wait", 0.2}}));
	CHECK((*game)["playing"]->AsBool());
	CHECK_EQ((*game)["errors"]->AsInt(), int64_t(0));
	CHECK(remote::Compact((*game)["messages"]).contains(" B"));
	c.Refused("game.play", nullptr, ErrorCode::Refused);
	c.Refused("panels.show", Object({{"panel", "entity"}}), ErrorCode::Refused);
	CHECK_EQ(Str(c.Ask("game.stop"), "mode"), std::string("editor"));
	c.Refused("game.stop", nullptr, ErrorCode::Refused);
	// Fichiers.
	CHECK_EQ(Str(c.Ask("document.save", Object({{"path", scene}})), "title"), std::string("essai"));
	c.Ask("document.save");
	CHECK((*c.Ask("document.export", Object({{"path", model}})))["bytes"]->AsInt() > 100);
	c.Refused("document.export", Object({{"path", model}}), ErrorCode::Refused);
	c.Refused("document.export", Object({{"path", scene}}), ErrorCode::InvalidParams);
	const Json project = c.Ask("project.create", Object({{"folder", folder.string()}, {"name", "jeu"}}));
	CHECK(Str(project, "project").ends_with("jeu/jeu.project"));
	c.Refused("project.create", Object({{"folder", folder.string()}, {"name", "../jeu"}}), ErrorCode::InvalidParams);
	// Le script de ce projet est un fichier : enregistrer ailleurs ne remplace pas celui d'un autre.
	fs::create_directories(folder / "autre" / "scenes");
	fs::copy(folder / "jeu" / "scripts", folder / "autre" / "scripts");
	c.Ask("script.set", Object({{"entity", 0}, {"source", "# nouveau\n"}}));
	c.Refused("document.save", Object({{"path", (folder / "autre" / "scenes" / "main.scene").string()}}), ErrorCode::Refused);
	c.Refused("document.open", Object({{"path", scene}}), ErrorCode::Refused);
	c.Ask("document.open", Object({{"path", scene}, {"discard", true}}));
	c.Refused("document.open", Object({{"path", (folder / "absent.scene").string()}}), ErrorCode::NotFound);
	CHECK_EQ((*c.Ask("document.get"))["entity_count"]->AsInt(), int64_t(1));
	CHECK(!(*c.Ask("document.get"))["modified"]->AsBool(true));
	// Interface : capture, menu, catalogue.
	const Json shot = c.Ask("ui.screenshot", Object({{"path", (folder / "vue.png").string()}}));
	CHECK((*shot)["width"]->AsInt() > 600 && fs::file_size(folder / "vue.png") > 5000);
	CHECK((*c.Ask("actions.list"))["actions"]->Size() > size_t(30));
	// Palette de commandes : ouverte par son bouton, elle prend le clavier, filtre et exécute.
	c.Ask("ui.click", Object({{"target", "cmd.window.palette"}}));
	c.Ask("ui.type", Object({{"text", "Vue de dessus"}, {"submit", true}}));
	c.Ask("ui.wait", Object({{"seconds", 0.4}}));
	CHECK((*(*c.Ask("camera.get"))["eye"])[size_t(1)]->AsNumber() > 3.0);
	CHECK_EQ(Str(c.Ask("app.state"), "mode"), std::string("editor"));
	// Rendu final, par les deux moteurs.
	for (const char *engine : {"raster", "pathtrace"}) {
		const fs::path image = folder / std::format("{}.png", engine);
		const Json render = c.Ask("render.image", Object({{"path", image.string()}, {"engine", engine}, {"width", 96}, {"height", 64}, {"samples", 2}}));
		CHECK((*render)["finished"]->AsBool());
		CHECK(fs::exists(image) && fs::file_size(image) > 200);
	}
	CHECK((*c.Ask("catalog.list", Object({{"category", "Scripts"}})))["entries"]->Size() > size_t(4));
	c.Ask("document.new");
	CHECK((*c.Ask("app.quit"))["quitting"]->AsBool());
}

} // namespace

TEST(Remote, Application) {
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
	SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
	const fs::path folder = fs::temp_directory_path() / std::format("sandbox-remote-{}", ::getpid());
	fs::create_directories(folder);
	int status = 0;
	std::atomic<bool> ended = false;
	{
		const Variable config("XDG_CONFIG_HOME", (folder / "config").string()), data("XDG_DATA_HOME", (folder / "data").string());
		sandbox::LaunchOptions launch;
		launch.language = "fr";
		launch.remote = true;
		launch.remoteFolder = folder / "socket";
		sandbox::SandboxApp app(std::move(launch));
		app::AppConfig window;
		window.width = 1280;
		window.height = 800;
		window.customFrame = window.ownTitleBar = window.gpu = true;
		window.vsync = false;
		window.fixedFrameSeconds = 1.0 / 60.0;
		window.clock.stepSeconds = 1.0 / 120.0;
		std::thread client([&] {
			Client c;
			if (!c.Open(folder / "socket", ended))
				return;
			Scenario(c, folder);
			if (!ended) // une vérification a échoué avant la fermeture : l'application ne doit pas rester ouverte
				(void)c.link->Call("app.quit", Object({{"discard", true}}), std::chrono::seconds(5));
		});
		status = app.Run(window);
		ended = true;
		client.join();
	}
	std::error_code ec;
	fs::remove_all(folder, ec);
	if (status != 0)
		SKIP("pas de GPU utilisable sans écran");
}
