// Textes en anglais, sans traduction : ils sont lus par des modèles et des programmes.
#include "pilot/mcp.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <format>
#include <iostream>

namespace pilot {

using remote::Error;
using remote::ErrorCode;
using remote::Json;
using remote::Object;
using remote::Outcome;
using remote::Type;

namespace {

constexpr std::string_view kModern = "2026-07-28";
/// Versions ouvertes par `initialize`, la plus récente d'abord.
constexpr std::array<std::string_view, 4> kLegacy = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
constexpr std::string_view kVersionKey = "io.modelcontextprotocol/protocolVersion", kCapabilitiesKey = "io.modelcontextprotocol/clientCapabilities", kServerKey = "io.modelcontextprotocol/serverInfo";
constexpr auto kUnsupportedVersion = ErrorCode(-32022);

constexpr std::string_view kInstructions = R"(Use the applications of this computer: 'daw' (music studio), 'sandbox' (3D modeler and game editor) and 'rea' (reverse-engineering workbench for compiled programs).
1. list_apps shows those that are open; launch_app opens one.
2. describe_app explains how an application works and lists its methods; with 'methods' (for example "track.", "scene.", "function." or "ui."), it gives the exact parameters. Read it before the first call.
3. call runs a method: it reads or changes the document, saves, exports, clicks in the interface. For rea: document.open, binary.info, functions.list, function.get, entities.list, strings.list, security.get, tools.list, tools.run, report.export.
4. screenshot shows the window: check the result with your own eyes.
The user may be using the same window. Do not discard unsaved changes or overwrite files without being asked to. For rea, prefer exact read methods to UI gestures.)";

/// Membre d'un objet ; un nœud vide, jamais nul, s'il manque : les messages reçus peuvent avoir n'importe quelle forme.
Json Member(const Json &object, std::string_view key) { return (*object)[StringView(key.data(), key.size())]; }

using Tool = remote::Method;

const std::vector<Tool> &Tools() {
	static const std::vector<Tool> kTools = [] {
		const auto app = [] { return remote::Text("app", "Name of the application (\"daw\", \"sandbox\", \"rea\"), or its pid if it is open several times. Default: the only one open"); };
		std::vector<std::string> names;
		for (const AppInfo &a : kApps)
			names.emplace_back(a.name);
		using remote::Effect;
		return std::vector<Tool>{
			{"list_apps", "Lists the open applications that accept requests, and those that can be launched.", {}, {}, Effect::Read},
			{"launch_app", "Opens an application in a new window and waits until it is ready. Returns its pid and its state.", {remote::Text("app", "Application").OneOf(std::move(names)).Required()}, {}, Effect::Change},
			{"describe_app", "Explains an application: concepts, units, working method, and list of its methods. With 'methods', gives instead the parameters of the methods whose name starts with this text.",
			 {app(), remote::Text("methods", "Start of the names, for example \"document.\", \"ui.\" or \"clip.add\"")}, {}, Effect::Read},
			{"call", "Runs a method of an application, described by describe_app, and returns its result.",
			 {app(), remote::Text("method", "Name of the method, for example \"document.save\"").Required(), remote::Fields("params", "Parameters of the method"), remote::Number("timeout", "Longest wait in seconds; increase it for a long export").Between(1, 3600).Default(60)}, {}, Effect::Change},
			{"screenshot", "Captures the window of an application, or a single element of its interface. The point (x, y) of the image is the point origin + (x, y) / scale of the window, to be given to ui.click.",
			 {app(), remote::Text("target", "Only this element: a ref given by ui.tree, or its visible text"), remote::Int("max_size", "Longest side of the image, in pixels").Between(64, 4096).Default(1440)}, {}, Effect::Read},
			{"close_app", "Closes an application. Refused if there are unsaved changes, unless 'discard' is true.", {app(), remote::Flag("discard", "Lose the unsaved changes").Default(false)}, {}, Effect::Change},
		};
	}();
	return kTools;
}

/// Schéma JSON d'un paramètre, écrit par le registre des méthodes : une API sans autre rôle le produit.
Json InputSchema(const Tool &tool) {
	remote::Api api("pilot", "");
	api.Read(tool.name, tool.description, tool.params, {});
	return Member(Member(api.Describe(tool.name), "methods")->At(size_t(0)), "params");
}

Json TextContent(const std::string &text) { return Object({{"type", "text"}, {"text", text}}); }

Json ServerInfo() { return Object({{"name", "pilot"}, {"title", "Applications: music studio, 3D modeler and reverse-engineering workbench"}, {"version", "0.1.0"}}); }

Json ToolResult(const Outcome &outcome) {
	if (!outcome) {
		const Error &e = outcome.Error();
		std::string text = e.message;
		if (e.data && !e.data->IsNone())
			text += '\n' + remote::Compact(e.data);
		return Object({{"content", remote::Array({TextContent(text)})}, {"isError", true}});
	}
	const Json &result = *outcome;
	Json content = remote::Array();
	if (result->IsObject() && Member(result, "mime")->AsString() == "image/png" && Member(result, "data")->IsString()) {
		content->Push(Object({{"type", "image"}, {"data", Member(result, "data")}, {"mimeType", "image/png"}}));
		result->Remove("data");
	}
	content->Push(TextContent(remote::Compact(result)));
	return Object({{"content", content}, {"isError", false}});
}

} // namespace

Json McpServer::CallTool(const std::string &name, const Json &arguments) {
	const auto tool = std::ranges::find(Tools(), name, &Tool::name);
	const auto checked = remote::Api::Check(*tool, arguments);
	if (!checked)
		return ToolResult(Err(checked.Error()));
	const remote::Args &a = *checked;
	const std::string app = a.Str("app");
	if (name == "list_apps")
		return ToolResult(Ok(m_bridge.Applications()));
	if (name == "launch_app")
		return ToolResult(m_bridge.Launch(app));
	if (name == "close_app")
		return ToolResult(m_bridge.Quit(app, a.Bool("discard")));
	if (name == "screenshot") {
		Json params = Object({{"max_size", a.Int("max_size")}});
		if (a.Has("target"))
			remote::Put(params, "target", a.Str("target"));
		return ToolResult(m_bridge.Call(app, "ui.screenshot", params, std::chrono::seconds(30)));
	}
	if (name == "describe_app") {
		const std::string prefix = a.Str("methods");
		const Outcome told = m_bridge.Call(app, "api.describe", Object({{"prefix", prefix}, {"brief", prefix.empty()}}), std::chrono::seconds(30));
		if (!told)
			return ToolResult(told);
		if (!prefix.empty())
			return ToolResult(Ok(Object({{"methods", Member((*told), "methods")}})));
		// Le guide se lit mieux comme un texte que dans une chaîne JSON ; puis une ligne par méthode.
		std::string text = std::format("{}\n\n{}\n\n# Methods (parameters: describe_app with 'methods')\n", Member((*told), "summary")->AsString(), Member((*told), "guide")->AsString());
		for (const Json &m : Member((*told), "methods")->AsArray())
			text += std::format("- {}: {}\n", Member(m, "name")->AsString(), Member(m, "description")->AsString());
		return Object({{"content", remote::Array({TextContent(text)})}, {"isError", false}});
	}
	Json params = a.Node("params");
	const std::string method = a.Str("method");
	return ToolResult(m_bridge.Call(app, method, params, std::chrono::milliseconds(int64_t(a.Number("timeout") * 1000.0))));
}

Outcome McpServer::Dispatch(const std::string &method, const Json &params, bool modern) {
	if (method == "server/discover")
		return Ok(Object({{"supportedVersions", remote::Array({kModern})}, {"capabilities", Object({{"tools", Object()}})}, {"instructions", kInstructions}, {"ttlMs", 3600000}, {"cacheScope", "public"}}));
	if (method == "initialize") {
		const std::string asked(Member(params, "protocolVersion")->AsString());
		const bool known = std::ranges::find(kLegacy, asked) != kLegacy.end();
		m_initialized = true;
		return Ok(Object({{"protocolVersion", known ? std::string_view(asked) : kLegacy.front()}, {"capabilities", Object({{"tools", Object()}})}, {"serverInfo", ServerInfo()}, {"instructions", kInstructions}}));
	}
	if (method == "ping")
		return Ok(Object());
	if (method != "tools/list" && method != "tools/call")
		return Err(Error{ErrorCode::UnknownMethod, std::format("unknown method: {}", method)});
	if (!modern && !m_initialized)
		return Err(Error{ErrorCode::InvalidParams, std::format("missing _meta[\"{}\"]; or open the session with 'initialize'", kVersionKey), Object({{"supported", remote::Array({kModern})}})});
	if (method == "tools/list") {
		Json out = Object({{"tools", remote::List(Tools(), [](const Tool &t) {
								const bool read = t.effect == remote::Effect::Read;
								return Object({{"name", t.name}, {"description", t.description}, {"inputSchema", InputSchema(t)}, {"annotations", Object({{"readOnlyHint", read}, {"openWorldHint", false}})}});
							})}});
		if (modern) {
			remote::Put(out, "ttlMs", 3600000);
			remote::Put(out, "cacheScope", "public");
		}
		return Ok(out);
	}
	const std::string name(Member(params, "name")->AsString());
	if (std::ranges::find(Tools(), name, &Tool::name) == Tools().end())
		return Err(Error{ErrorCode::InvalidParams, std::format("unknown tool: {}", name)});
	return Ok(CallTool(name, Member(params, "arguments")));
}

std::optional<std::string> McpServer::Handle(std::string_view line) {
	const auto respond = [](const Json &id, const Outcome &outcome) {
		// `remote::MakeResponse` ajoute un nom d'erreur propre à nos API ; ici la forme est celle de JSON-RPC.
		Json out = Object({{"jsonrpc", "2.0"}, {"id", id}});
		if (outcome) {
			remote::Put(out, "result", *outcome);
		} else {
			Json error = Object({{"code", int(outcome.Error().code)}, {"message", outcome.Error().message}});
			if (outcome.Error().data)
				remote::Put(error, "data", outcome.Error().data);
			remote::Put(out, "error", error);
		}
		return remote::Compact(out);
	};
	const auto parsed = dataio::ParseJson(StringView(line.data(), line.size()));
	if (!parsed)
		return respond(nullptr, Err(Error{ErrorCode::Parse, "the message is not valid JSON"}));
	const Json message = *parsed;
	if (!message->IsObject() || !Member(message, "method")->IsString()) {
		if (message->IsObject() && (message->Has("result") || message->Has("error")))
			return std::nullopt; // réponse : ce serveur ne demande rien
		return respond(message->IsObject() ? Member(message, "id") : Json(nullptr), Err(Error{ErrorCode::InvalidRequest, "a JSON-RPC request object is expected"}));
	}
	const std::string method(Member(message, "method")->AsString());
	const Json id = Member(message, "id");
	if (!message->Has("id"))
		return std::nullopt; // `notifications/initialized`, `notifications/cancelled`
	const Json params = Member(message, "params"), meta = Member(params, "_meta");
	const Json version = Member(meta, kVersionKey);
	const bool modern = version->IsString();
	if (modern && version->AsString() != kModern)
		return respond(id, Err(Error{kUnsupportedVersion, "Unsupported protocol version", Object({{"supported", remote::Array({kModern})}, {"requested", version}})}));
	if (modern && !Member(meta, kCapabilitiesKey)->IsObject())
		return respond(id, Err(Error{ErrorCode::InvalidParams, std::format("missing _meta[\"{}\"]", kCapabilitiesKey)}));
	const Outcome outcome = Dispatch(method, params, modern);
	if (outcome && (modern || method == "server/discover")) {
		remote::Put(*outcome, "resultType", "complete");
		remote::Put(*outcome, "_meta", Object({{kServerKey, ServerInfo()}}));
	}
	return respond(id, outcome);
}

int RunMcp(Bridge &bridge) {
	McpServer server(bridge);
	for (std::string line; std::getline(std::cin, line);) {
		if (line.empty() || line == "\r")
			continue;
		const auto answer = server.Handle(line);
		if (!answer)
			continue;
		std::fwrite(answer->data(), 1, answer->size(), stdout);
		std::fputc('\n', stdout);
		if (std::fflush(stdout) != 0)
			return 1; // le client est parti
	}
	return 0;
}

} // namespace pilot
