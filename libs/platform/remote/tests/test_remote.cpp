// Tests de remote : description et vérification des paramètres, appels immédiats et différés,
// puis serveur et client réels sur une socket du dossier temporaire.
#include <atomic>
#include <filesystem>
#include <thread>

#include <cpp-maker/test.hpp>
#include <remote/server.hpp>

#include <csignal>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace remote;

namespace {

/// API d'essai : une valeur, une addition, un compte à rebours sur plusieurs images.
struct Sample {
	Api api{"sample", "Test application."};
	int value = 0;

	Sample() {
		api.SetGuide("Values are integers.");
		api.Read("value.get", "Current value.", {}, [this](const Args &) -> Reply { return Object({{"value", value}}); });
		api.Change("value.set", "Changes the value.",
				   {Int("value", "New value").Between(-10, 10).Required(), Text("mode", "How").OneOf({"replace", "add"}).Default("replace")},
				   [this](const Args &a) -> Reply {
					   value = (a.Str("mode") == "add" ? value : 0) + int(a.Int("value"));
					   return Object({{"value", value}});
				   });
		api.Read("echo", "Returns its argument.", {Anything("data", "Anything")}, [](const Args &a) -> Reply { return a.Node("data"); });
		api.Read("sum", "Adds numbers.", {ArrayOf("items", Type::Number, "Numbers").Required()}, [](const Args &a) -> Reply {
			double total = 0;
			for (const Json &n : a.Items("items"))
				total += n->AsNumber();
			return Object({{"sum", total}});
		});
		api.Change("count", "Takes several frames.", {Int("frames", "How many").Default(3)}, [this](const Args &a) -> Reply { return Count(int(a.Int("frames"))); });
		api.Read("broken", "Never answers.", {}, [](const Args &) -> Reply { return Nothing(); });
	}
	Task Count(int frames) {
		for (int i = 0; i < frames; ++i) {
			++value;
			co_yield Wait();
		}
		co_yield Done(Object({{"value", value}}));
	}
	static Task Nothing() { co_return; }

	/// Appelle et attend la réponse, au plus `frames` images.
	Json Call(std::string_view request, int frames = 1) {
		Json answer;
		api.SubmitText(request, [&](const Json &r) { answer = r; });
		for (int i = 0; i < frames; ++i)
			api.Poll();
		return answer;
	}
};

[[nodiscard]] int Code(const Json &response) { return response ? int((*(*response)["error"])["code"]->AsInt()) : 1; }
[[nodiscard]] std::string Message(const Json &response) { return std::string((*(*response)["error"])["message"]->AsString()); }

/// Dossier de sockets privé, effacé à la fin.
struct Directory {
	fs::path path;
	explicit Directory(std::string_view name) : path(fs::temp_directory_path() / std::format("remote-{}-{}", name, ::getpid())) { fs::remove_all(path); }
	~Directory() { fs::remove_all(path); }
	Directory(const Directory &) = delete;
	Directory &operator=(const Directory &) = delete;
};

/// Application dans un fil : `Poll` toutes les millisecondes.
struct Running {
	Sample sample;
	Server server{sample.api};
	std::atomic<bool> stop{false};
	std::thread thread;
	fs::path path;

	explicit Running(const fs::path &directory) {
		if (auto started = server.Start(directory))
			path = *started;
		thread = std::thread([this] {
			while (!stop) {
				server.Poll();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		});
	}
	~Running() {
		stop = true;
		thread.join();
	}
	Running(const Running &) = delete;
	Running &operator=(const Running &) = delete;
};

/// Client brut : envoie des octets quelconques, lit jusqu'à la fermeture ou `lines` lignes.
std::string Raw(const fs::path &path, std::string_view bytes, int lines, bool halfClose = false) {
	const int s = ::socket(AF_UNIX, SOCK_STREAM, 0);
	sockaddr_un a{};
	a.sun_family = AF_UNIX;
	path.string().copy(a.sun_path, sizeof(a.sun_path) - 1);
	std::string out;
	if (::connect(s, static_cast<const sockaddr *>(static_cast<const void *>(&a)), sizeof(a)) == 0) {
		for (size_t at = 0; at < bytes.size(); at += 7) // par petits morceaux
			(void)::send(s, bytes.data() + at, std::min<size_t>(7, bytes.size() - at), MSG_NOSIGNAL);
		if (halfClose)
			::shutdown(s, SHUT_WR);
		char c[4096];
		for (ssize_t n; std::ranges::count(out, '\n') < lines && (n = ::recv(s, c, sizeof(c), 0)) > 0;)
			out.append(c, size_t(n));
	}
	::close(s);
	return out;
}

} // namespace

TEST(Json, BuildsValues) {
	CHECK_EQ(Compact(Object({{"a", 1}, {"b", true}, {"c", "x\"y"}, {"d", nullptr}, {"e", Array({1.5, 0.1f})}})), "{\"a\":1,\"b\":true,\"c\":\"x\\\"y\",\"d\":null,\"e\":[1.5,0.1]}");
	CHECK_EQ(Compact(Array({1.0 / 0.0 * 0.0})), "[null]");
	CHECK_EQ(Compact(Strings({"a", "b"})), "[\"a\",\"b\"]");
}

TEST(Api, CallsAndDefaults) {
	Sample s;
	CHECK_EQ(Compact(s.Call(R"({"id":7,"method":"value.set","params":{"value":4}})")), R"({"jsonrpc":"2.0","id":7,"result":{"value":4}})");
	(void)s.Call(R"({"id":"x","method":"value.set","params":{"value":3.0,"mode":"add"}})");
	CHECK_EQ(s.value, 7);
	CHECK_EQ(Compact((*s.Call(R"({"id":1,"method":"sum","params":{"items":[1,2.5]}})"))["result"]), R"({"sum":3.5})");
	CHECK((*s.Call(R"({"id":1,"method":"echo","params":{"data":null}})"))["result"]->IsNone());
}

TEST(Api, RejectsBadParameters) {
	Sample s;
	const auto code = [&](std::string_view params) { return Code(s.Call(std::format(R"({{"id":1,"method":"value.set","params":{}}})", params))); };
	CHECK_EQ(code("{}"), -32602);
	CHECK_EQ(code(R"({"value":"4"})"), -32602);
	CHECK_EQ(code(R"({"value":1.5})"), -32602);
	CHECK_EQ(code(R"({"value":11})"), -32602);
	CHECK_EQ(code(R"({"value":1,"mode":"other"})"), -32602);
	CHECK_EQ(code(R"({"value":1,"extra":2})"), -32602);
	CHECK_EQ(code("[1]"), -32602);
	CHECK_EQ(code(R"({"value":null})"), -32602);
	CHECK_EQ(s.value, 0);
	CHECK_EQ(Code(s.Call(R"({"id":1,"method":"sum","params":{"items":[1,"2"]}})")), -32602);
	CHECK(Message(s.Call(R"({"id":1,"method":"value.set","params":{"valeur":1}})")).contains("accepted: value, mode"));
}

TEST(Api, RejectsBadRequests) {
	Sample s;
	CHECK_EQ(Code(s.Call("{oops")), -32700);
	CHECK_EQ(Code(s.Call("[1,2]")), -32600);
	CHECK_EQ(Code(s.Call(R"({"id":1})")), -32600);
	CHECK_EQ(Code(s.Call(R"({"id":1,"method":"value.gte"})")), -32601);
	CHECK(Message(s.Call(R"({"id":1,"method":"value.gte"})")).contains("value.get"));
	CHECK_EQ(Code(s.Call(R"({"id":1,"method":"broken"})")), -32603);
}

TEST(Api, NotificationHasNoReply) {
	Sample s;
	CHECK(!s.Call(R"({"jsonrpc":"2.0","method":"value.set","params":{"value":5}})"));
	CHECK_EQ(s.value, 5);
	CHECK(s.Call(R"({"method":"value.get"})")); // sans « jsonrpc » : oubli de l'id, répondu quand même
}

TEST(Api, DeferredCallsKeepOrder) {
	Sample s;
	std::vector<std::string> answers;
	const auto keep = [&](const Json &r) { answers.push_back(Compact((*r)["result"])); };
	s.api.SubmitText(R"({"id":1,"method":"count","params":{"frames":2}})", keep);
	s.api.SubmitText(R"({"id":2,"method":"value.set","params":{"value":9}})", keep);
	s.api.Poll();
	CHECK(answers.empty());
	CHECK(!s.api.Idle());
	s.api.Poll();
	CHECK(answers.empty());
	s.api.Poll();
	REQUIRE(answers.size() == 2);
	CHECK_EQ(answers[0], R"({"value":2})");
	CHECK_EQ(answers[1], R"({"value":9})");
	CHECK(s.api.Idle());
}

TEST(Api, DescribesItself) {
	Sample s;
	const Json all = s.api.Describe();
	CHECK_EQ(std::string((*all)["guide"]->AsString()), "Values are integers.");
	const Json value = s.api.Describe("value.");
	REQUIRE((*value)["methods"]->Size() == 2);
	const Json set = (*(*value)["methods"])[1];
	CHECK_EQ(Compact((*(*set)["params"])["required"]), R"(["value"])");
	CHECK_EQ(Compact(set->At("params.properties.mode")), R"({"type":"string","description":"How","enum":["replace","add"],"default":"replace"})");
	CHECK_EQ(std::string((*set)["effect"]->AsString()), "change");
	CHECK(!(*(*s.api.Describe("", true))["methods"])[1]->Has("params"));
}

TEST(Server, ServesClients) {
	const Directory dir("serve");
	Running app(dir.path);
	REQUIRE(!app.path.empty());
	struct stat info{};
	REQUIRE(::stat(dir.path.c_str(), &info) == 0);
	CHECK_EQ(int(info.st_mode & 0777), 0700);
	const auto instances = Discover(dir.path);
	REQUIRE(instances.size() == 1);
	CHECK_EQ(instances[0].application, "sample");
	CHECK_EQ(instances[0].pid, int64_t(::getpid()));

	auto a = Connection::Open(app.path), b = Connection::Open(app.path);
	REQUIRE(a.IsOk());
	REQUIRE(b.IsOk());
	CHECK_EQ(Compact(a->Call("value.set", Object({{"value", 3}})).UnwrapOr(nullptr)), R"({"value":3})");
	CHECK_EQ(Compact(b->Call("count", Object({{"frames", 5}})).UnwrapOr(nullptr)), R"({"value":8})");
	const std::string large(3'000'000, 'a'); // réponse en plusieurs écritures
	CHECK_EQ(a->Call("echo", Object({{"data", large}})).UnwrapOr(Object())->AsString().size(), large.size());
	const Outcome wrong = a->Call("value.set", Object({{"value", 300}}));
	REQUIRE(wrong.IsError());
	CHECK((wrong.Error().code == ErrorCode::InvalidParams));
	const Outcome late = a->Call("count", Object({{"frames", 200}}), std::chrono::milliseconds(20));
	REQUIRE(late.IsError());
	CHECK((late.Error().code == ErrorCode::Timeout));
	CHECK_EQ(Compact(a->Call("sum", Object({{"items", Array({1, 2})}})).UnwrapOr(nullptr)), R"({"sum":3.0})"); // la réponse tardive est sautée
}

TEST(Server, HandlesFragmentsAndHalfClose) {
	const Directory dir("raw");
	Running app(dir.path);
	const std::string two = Raw(app.path, "{\"id\":1,\"method\":\"value.get\"}\n\r\n{\"id\":2,\"method\":\"value.get\"}\n", 2);
	CHECK(two.contains("\"id\":1"));
	CHECK(two.contains("\"id\":2"));
	// Comme `echo … | nc -U` : dernière ligne sans saut, écriture fermée, réponse différée attendue.
	CHECK(Raw(app.path, R"({"id":3,"method":"count","params":{"frames":4}})", 99, true).contains("\"id\":3"));
	CHECK(Raw(app.path, "nonsense\n", 1).contains("-32700"));
	// Client parti avant sa réponse : le serveur continue.
	(void)Raw(app.path, "{\"id\":4,\"method\":\"count\"}\n", 0);
	CHECK(Raw(app.path, "{\"id\":5,\"method\":\"value.get\"}\n", 1).contains("\"id\":5"));
}

TEST(Server, CleansUpAndRefusesSharedDirectory) {
	const Directory dir("clean");
	fs::path path;
	{
		Sample s;
		Server server(s.api);
		REQUIRE(server.Start(dir.path).IsOk());
		path = server.Path();
		CHECK(fs::exists(path));
		auto client = Connection::Open(path);
		REQUIRE(client.IsOk());
		server.Stop();
		CHECK(!fs::exists(path));
		const Outcome gone = client->Call("value.get", nullptr, std::chrono::seconds(2));
		REQUIRE(gone.IsError());
		CHECK((gone.Error().code == ErrorCode::Connection));
		CHECK(!client->Connected());
	}
	// Socket orpheline (programme tué) : ignorée et effacée.
	const fs::path orphan = dir.path / "ghost-1.sock";
	const int s = ::socket(AF_UNIX, SOCK_STREAM, 0);
	sockaddr_un a{};
	a.sun_family = AF_UNIX;
	orphan.string().copy(a.sun_path, sizeof(a.sun_path) - 1);
	REQUIRE(::bind(s, static_cast<const sockaddr *>(static_cast<const void *>(&a)), sizeof(a)) == 0);
	::close(s);
	CHECK(Discover(dir.path).empty());
	CHECK(!fs::exists(orphan));

	fs::permissions(dir.path, fs::perms::owner_all | fs::perms::others_read | fs::perms::others_exec);
	Sample sample;
	Server server(sample.api);
	CHECK(server.Start(dir.path).IsError());
}
