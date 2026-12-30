// Tests de pilot : environnement nettoyé, puis le serveur MCP devant une application factice qui écoute
// sur une vraie socket. Aucun programme n'est lancé.
#include <atomic>
#include <filesystem>
#include <thread>

#include <cpp-maker/test.hpp>

#include <unistd.h>

#include "pilot/bridge.hpp"
#include "pilot/mcp.hpp"

namespace fs = std::filesystem;
using namespace pilot;
using remote::Json;
using remote::Object;

namespace {

/// Application factice : un compteur, une image, une fermeture.
struct FakeApp {
	fs::path folder;
	remote::Api api{"fake", "Test application."};
	remote::Server server{api};
	int value = 0;
	bool quit = false;
	std::atomic<bool> stop{false};
	std::thread loop;

	FakeApp() : folder(fs::temp_directory_path() / ("pilot-test-" + std::to_string(::getpid()))) {
		api.SetGuide("Values are integers.");
		api.Read("app.state", "State.", {}, [this](const remote::Args &) -> remote::Reply { return Object({{"value", value}}); });
		api.Change("value.set", "Changes the value.", {remote::Int("value", "New value").Between(0, 10).Required()}, [this](const remote::Args &a) -> remote::Reply { return Object({{"value", value = int(a.Int("value"))}}); });
		api.Read("ui.screenshot", "Captures.", {remote::Int("max_size", "Size"), remote::Text("target", "Element")}, [](const remote::Args &a) -> remote::Reply { return Object({{"width", a.Int("max_size")}, {"mime", "image/png"}, {"data", "iVBORw=="}}); });
		api.Change("app.quit", "Quits.", {remote::Flag("discard", "Lose the changes").Default(false)}, [this](const remote::Args &a) -> remote::Reply {
			if (value != 0 && !a.Bool("discard"))
				return remote::Error{remote::ErrorCode::Refused, "unsaved changes"};
			quit = true;
			return Object({{"quitting", true}});
		});
		started = server.Start(folder).IsOk();
		loop = std::thread([this] {
			for (int left = 3; !stop && left > 0; left -= quit ? 1 : 0) {
				server.Poll();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			server.Stop();
		});
	}
	~FakeApp() {
		stop = true;
		loop.join();
		std::error_code ec;
		fs::remove_all(folder, ec);
	}
	bool started = false;
};

struct Client {
	McpServer server;
	int64_t id = 0;
	explicit Client(Bridge &bridge) : server(bridge) {}

	/// Réponse complète à une requête ; `modern` : version portée par la requête.
	Json Ask(std::string_view method, Json params = Object(), bool modern = true) {
		if (modern)
			remote::Put(params, "_meta", Object({{"io.modelcontextprotocol/protocolVersion", "2026-07-28"}, {"io.modelcontextprotocol/clientCapabilities", Object()}}));
		const auto text = server.Handle(remote::Compact(remote::MakeRequest(++id, method, params)));
		if (!text || text->contains('\n'))
			return Object();
		const auto parsed = dataio::ParseJson(StringView(*text));
		return parsed && (**parsed)["id"]->AsInt() == id ? *parsed : Object();
	}
	/// Résultat d'un outil.
	Json Tool(std::string_view name, const Json &arguments = Object()) { return (*Ask("tools/call", Object({{"name", name}, {"arguments", arguments}})))["result"]; }
};

/// Texte de tous les contenus d'un résultat, précédé de « ! » pour une erreur.
std::string Text(const Json &result) {
	std::string out = (*result)["isError"]->AsBool() ? "!" : "";
	for (const Json &c : (*result)["content"]->AsArray())
		out += std::string((*c)["text"]->AsString());
	return out;
}

int64_t Code(const Json &response) { return (*(*response)["error"])["code"]->AsInt(); }

} // namespace

TEST(Launcher, CleanEnvironment) {
	const std::vector<std::string> plain = {"PATH=/usr/bin", "GTK_PATH=/snap/x"};
	CHECK(CleanEnvironment(plain) == plain); // hors d'un paquet, rien ne change
	const std::vector<std::string> out = CleanEnvironment({"SNAP=/snap/code/1", "SNAP_NAME=code", "HOME=/home/me", "PATH=/snap/code/1/bin:/usr/bin:/bin", "GTK_PATH=/snap/code/1/gtk",
														   "LOCPATH=/snap/code/1/locale", "LOCPATH_VSCODE_SNAP_ORIG=", "XDG_DATA_DIRS=/snap/code/1/share:/usr/share", "XDG_DATA_DIRS_VSCODE_SNAP_ORIG=/usr/local/share:/usr/share", "TEXT=a=b"});
	CHECK(out == (std::vector<std::string>{"HOME=/home/me", "PATH=/usr/bin:/bin", "TEXT=a=b", "XDG_DATA_DIRS=/usr/local/share:/usr/share"}));
}

TEST(Launcher, Refusals) {
	const auto unknown = Launch({.app = "../evil", .arguments = {}, .binaries = "/usr/bin", .sockets = "/nonexistent"});
	REQUIRE(unknown.IsError());
	CHECK(unknown.Error().code == remote::ErrorCode::NotFound);
	const auto missing = Launch({.app = "daw", .arguments = {}, .binaries = "/nonexistent", .sockets = "/nonexistent"});
	REQUIRE(missing.IsError());
	CHECK(missing.Error().message.contains("cpp-maker build daw"));
}

TEST(Mcp, Protocol) {
	Bridge bridge("/nonexistent", "/nonexistent");
	Client c(bridge);
	// Messages mal formés, notifications.
	const auto code = [&](std::string_view line) {
		const auto answer = c.server.Handle(line);
		const auto parsed = answer ? dataio::ParseJson(StringView(*answer)) : dataio::ParseJson("{}");
		return parsed ? Code(*parsed) : -1;
	};
	CHECK_EQ(code("{"), -32700);
	CHECK_EQ(code("[]"), -32600);
	CHECK_EQ(code("42"), -32600);
	CHECK_EQ(code(R"({"id":1})"), -32600);
	CHECK_EQ(code(R"({"id":1,"method":"nope","params":7})"), -32601);
	CHECK(!c.server.Handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));
	CHECK(!c.server.Handle(R"({"jsonrpc":"2.0","id":1,"result":{}})"));
	// Une requête sans version n'est acceptée qu'après `initialize`.
	CHECK_EQ(Code(c.Ask("tools/list", Object(), false)), -32602);
	const Json opened = (*c.Ask("initialize", Object({{"protocolVersion", "2025-06-18"}}), false))["result"];
	CHECK_EQ(std::string((*opened)["protocolVersion"]->AsString()), std::string("2025-06-18"));
	const Json newest = (*c.Ask("initialize", Object({{"protocolVersion", "1999-01-01"}}), false))["result"];
	CHECK_EQ(std::string((*newest)["protocolVersion"]->AsString()), std::string("2025-11-25"));
	const Json old = (*c.Ask("tools/list", Object(), false))["result"];
	CHECK_EQ((*old)["tools"]->Size(), size_t(6));
	CHECK(!old->Has("resultType"));
	CHECK((*c.Ask("ping", Object(), false))["result"]->IsObject());
	// Version portée par la requête.
	const Json found = (*c.Ask("server/discover"))["result"];
	CHECK_EQ(std::string((*(*found)["supportedVersions"])[size_t(0)]->AsString()), std::string("2026-07-28"));
	CHECK_EQ(std::string((*found)["resultType"]->AsString()), std::string("complete"));
	CHECK((*(*found)["_meta"])["io.modelcontextprotocol/serverInfo"]->IsObject());
	const Json tools = (*c.Ask("tools/list"))["result"];
	CHECK((*tools)["ttlMs"]->AsInt() > 0);
	for (const Json &t : (*tools)["tools"]->AsArray()) {
		CHECK((*(*t)["inputSchema"])["type"]->AsString() == "object");
		CHECK(!(*t)["description"]->AsString().empty());
	}
	const Json future = c.Ask("tools/list", Object({{"_meta", Object({{"io.modelcontextprotocol/protocolVersion", "2099-01-01"}})}}), false);
	CHECK_EQ(Code(future), -32022);
	CHECK((*(*(*future)["error"])["data"])["supported"]->IsArray());
	CHECK_EQ(Code(c.Ask("tools/list", Object({{"_meta", Object({{"io.modelcontextprotocol/protocolVersion", "2026-07-28"}})}}), false)), -32602);
	// Outils.
	CHECK_EQ(Code(c.Ask("tools/call", Object({{"name", "nope"}}))), -32602);
	CHECK(Text(c.Tool("list_apps")).contains("\"running\":[]"));
	CHECK(Text(c.Tool("list_apps")).contains("\"app\":\"rea\""));
	CHECK(Text(c.Tool("call", Object({{"method", "app.state"}}))).starts_with("!no application"));
	CHECK(Text(c.Tool("launch_app", Object({{"app", "sh"}}))).starts_with("!parameter 'app' must be one of"));
	CHECK(Text(c.Tool("call")).starts_with("!"));
}

TEST(Mcp, DrivesAnApplication) {
	FakeApp app;
	REQUIRE(app.started);
	Bridge bridge(app.folder, "/nonexistent");
	Client c(bridge);
	CHECK(Text(c.Tool("list_apps")).contains("\"app\":\"fake\""));
	const std::string guide = Text(c.Tool("describe_app"));
	CHECK(guide.contains("Values are integers.") && guide.contains("- value.set: Changes the value."));
	CHECK(Text(c.Tool("describe_app", Object({{"methods", "value."}}))).contains("\"maximum\":10"));
	CHECK_EQ(Text(c.Tool("call", Object({{"method", "value.set"}, {"params", Object({{"value", 7}})}}))), std::string("{\"value\":7}"));
	CHECK_EQ(Text(c.Tool("call", Object({{"app", "fake"}, {"method", "app.state"}}))), std::string("{\"value\":7}"));
	CHECK(Text(c.Tool("call", Object({{"method", "value.set"}, {"params", Object({{"value", 11}})}}))).starts_with("!"));
	CHECK(Text(c.Tool("call", Object({{"method", "value.sat"}}))).contains("did you mean: value.set"));
	CHECK(Text(c.Tool("call", Object({{"app", "other"}, {"method", "app.state"}}))).starts_with("!'other' is not running"));
	// La capture devient une image, sans répéter ses données dans le texte.
	const Json shot = c.Tool("screenshot", Object({{"max_size", 640}}));
	const Json image = (*(*shot)["content"])[size_t(0)];
	CHECK((*image)["type"]->AsString() == "image" && (*image)["mimeType"]->AsString() == "image/png" && (*image)["data"]->AsString() == "iVBORw==");
	CHECK_EQ(Text(shot), std::string("{\"width\":640,\"mime\":\"image/png\"}"));
	// Fermeture refusée, puis forcée ; l'application partie n'est plus proposée.
	CHECK(Text(c.Tool("close_app")).starts_with("!unsaved changes"));
	CHECK(Text(c.Tool("close_app", Object({{"discard", true}}))).contains("\"closed\":true"));
	CHECK(Text(c.Tool("list_apps")).contains("\"running\":[]"));
}
