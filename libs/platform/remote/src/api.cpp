#include "remote/api.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <ranges>

namespace remote {

namespace {

[[nodiscard]] std::string_view TypeName(Type type) noexcept {
	switch (type) {
	case Type::Bool: return "boolean";
	case Type::Int: return "integer";
	case Type::Number: return "number";
	case Type::Text: return "string";
	case Type::Array: return "array";
	case Type::Object: return "object";
	case Type::Any: break;
	}
	return "any";
}

/// Un nombre à virgule sans partie fractionnaire (« 3.0 ») est un entier pour JSON.
[[nodiscard]] bool IsWhole(const dataio::Node &n) {
	return n.IsInt() || (n.IsFloat() && std::abs(n.floatValue) < 9e15 && std::floor(n.floatValue) == n.floatValue);
}

[[nodiscard]] bool Matches(const dataio::Node &n, Type type) {
	switch (type) {
	case Type::Any: return true;
	case Type::Bool: return n.IsBool();
	case Type::Int: return IsWhole(n);
	case Type::Number: return n.IsNumber();
	case Type::Text: return n.IsString();
	case Type::Array: return n.IsArray();
	case Type::Object: return n.IsObject();
	}
	return false;
}

[[nodiscard]] std::string Join(const std::vector<std::string> &items) {
	std::string out;
	for (const std::string &s : items)
		out += (out.empty() ? "" : ", ") + s;
	return out;
}

[[nodiscard]] Error Invalid(std::string message) { return {ErrorCode::InvalidParams, std::move(message)}; }

/// Une valeur contre la description de son paramètre ; vide si elle convient.
[[nodiscard]] std::optional<Error> CheckValue(const Param &p, const dataio::Node &value) {
	if (!Matches(value, p.type))
		return Invalid(std::format("parameter '{}' must be of type {}", p.name, TypeName(p.type)));
	if (p.type == Type::Array && p.items != Type::Any)
		for (size_t i = 0; i < value.items.size(); ++i)
			if (!value.items[i] || !Matches(*value.items[i], p.items))
				return Invalid(std::format("parameter '{}': item {} must be of type {}", p.name, i, TypeName(p.items)));
	if (!p.choices.empty() && value.IsString() && !std::ranges::contains(p.choices, std::string(value.AsString())))
		return Invalid(std::format("parameter '{}' must be one of: {}", p.name, Join(p.choices)));
	if (value.IsNumber()) {
		const double v = value.AsNumber();
		if ((p.min && v < *p.min) || (p.max && v > *p.max))
			return Invalid(p.min && p.max ? std::format("parameter '{}' must be between {} and {}", p.name, *p.min, *p.max)
						   : p.min		  ? std::format("parameter '{}' must be at least {}", p.name, *p.min)
										  : std::format("parameter '{}' must be at most {}", p.name, *p.max));
	}
	return std::nullopt;
}

[[nodiscard]] Json Schema(const Method &method) {
	Json properties = Object();
	std::vector<std::string> required;
	for (const Param &p : method.params) {
		Json s = Object();
		if (p.type != Type::Any)
			Put(s, "type", TypeName(p.type));
		Put(s, "description", p.description);
		if (!p.choices.empty())
			Put(s, "enum", Strings(p.choices));
		if (p.min)
			Put(s, "minimum", *p.min);
		if (p.max)
			Put(s, "maximum", *p.max);
		if (p.type == Type::Array && p.items != Type::Any)
			Put(s, "items", Object({{"type", TypeName(p.items)}}));
		if (p.fallback)
			Put(s, "default", p.fallback);
		if (p.required)
			required.push_back(p.name);
		Put(properties, p.name, s);
	}
	Json out = Object({{"type", "object"}, {"properties", properties}});
	if (!required.empty())
		Put(out, "required", Strings(required));
	Put(out, "additionalProperties", false);
	return out;
}

/// Distance d'édition (Levenshtein).
[[nodiscard]] size_t Distance(std::string_view a, std::string_view b) {
	std::vector<size_t> row(b.size() + 1);
	for (size_t j = 0; j <= b.size(); ++j)
		row[j] = j;
	for (size_t i = 1; i <= a.size(); ++i) {
		size_t corner = std::exchange(row[0], i);
		for (size_t j = 1; j <= b.size(); ++j) {
			const size_t above = row[j];
			row[j] = std::min({above + 1, row[j - 1] + 1, corner + (a[i - 1] == b[j - 1] ? 0u : 1u)});
			corner = above;
		}
	}
	return row[b.size()];
}

} // namespace

std::string_view ErrorName(ErrorCode code) noexcept {
	switch (code) {
	case ErrorCode::Parse: return "parse_error";
	case ErrorCode::InvalidRequest: return "invalid_request";
	case ErrorCode::UnknownMethod: return "unknown_method";
	case ErrorCode::InvalidParams: return "invalid_params";
	case ErrorCode::Internal: return "internal";
	case ErrorCode::Refused: return "refused";
	case ErrorCode::NotFound: return "not_found";
	case ErrorCode::Failed: return "failed";
	case ErrorCode::Timeout: return "timeout";
	case ErrorCode::Connection: return "connection";
	}
	return "error";
}

std::vector<std::string> Closest(std::string_view name, const std::vector<std::string> &known, size_t count) {
	std::vector<std::pair<size_t, std::string>> ranked;
	for (const std::string &k : known) {
		const bool part = !name.empty() && (k.contains(name) || name.contains(k));
		const size_t d = part ? 0 : Distance(name, k);
		if (d <= std::max<size_t>(2, name.size() / 2))
			ranked.emplace_back(d, k);
	}
	std::ranges::sort(ranked);
	std::vector<std::string> out;
	for (const auto &[d, k] : ranked | std::views::take(count))
		out.push_back(k);
	return out;
}

// ── Args ─────────────────────────────────────────────────────────────────────

Json Args::Node(std::string_view name) const {
	const Json found = m_values ? m_values->Get(String(std::string(name))) : nullptr;
	return found ? found : dataio::Node::MakeNone();
}
bool Args::Has(std::string_view name) const { return !Node(name)->IsNone(); }
std::string Args::Str(std::string_view name, std::string_view fallback) const {
	const Json n = Node(name);
	return n->IsString() ? std::string(n->AsString()) : std::string(fallback);
}
int64_t Args::Int(std::string_view name, int64_t fallback) const {
	const Json n = Node(name);
	return IsWhole(*n) ? n->AsInt() : fallback;
}
double Args::Number(std::string_view name, double fallback) const { return Node(name)->AsNumber(fallback); }
bool Args::Bool(std::string_view name, bool fallback) const { return Node(name)->AsBool(fallback); }
std::vector<Json> Args::Items(std::string_view name) const { return Node(name)->AsArray(); }
std::vector<std::string> Args::Strings(std::string_view name) const {
	std::vector<std::string> out;
	for (const Json &n : Items(name))
		out.emplace_back(n->AsString());
	return out;
}

// ── Api ──────────────────────────────────────────────────────────────────────

Api::Api(std::string application, std::string summary) : m_application(std::move(application)), m_summary(std::move(summary)) {
	Read("api.describe",
		 "Describes this application: what it does, its concepts and units, and every method with the JSON Schema of its parameters. Start here.",
		 {Text("prefix", "Only the methods whose name starts with this text, for example 'ui.'"),
		  Flag("brief", "Only the names and descriptions of the methods, without their parameters").Default(false)},
		 [this](const Args &a) -> Reply { return Describe(a.Str("prefix"), a.Bool("brief")); });
}

void Api::Insert(Method method) {
	if (const auto it = std::ranges::find(m_methods, method.name, &Method::name); it != m_methods.end())
		*it = std::move(method); // redéfinie : la dernière l'emporte
	else
		m_methods.push_back(std::move(method));
}

void Api::Read(std::string name, std::string description, std::vector<Param> params, std::function<Reply(const Args &)> run) {
	Insert({std::move(name), std::move(description), std::move(params), std::move(run), Effect::Read});
}

void Api::Change(std::string name, std::string description, std::vector<Param> params, std::function<Reply(const Args &)> run) {
	Insert({std::move(name), std::move(description), std::move(params), std::move(run), Effect::Change});
}

const Method *Api::Find(std::string_view name) const {
	const auto it = std::ranges::find(m_methods, name, &Method::name);
	return it != m_methods.end() ? &*it : nullptr;
}

Json Api::Describe(std::string_view prefix, bool brief) const {
	Json out = Object({{"application", m_application}, {"summary", m_summary}});
	if (!m_guide.empty() && prefix.empty())
		Put(out, "guide", m_guide);
	Json methods = Array();
	for (const Method &m : m_methods) {
		if (!m.name.starts_with(prefix))
			continue;
		Json entry = Object({{"name", m.name}, {"description", m.description}});
		if (!brief) {
			Put(entry, "effect", m.effect == Effect::Read ? "read" : "change");
			Put(entry, "params", Schema(m));
		}
		methods->Push(entry);
	}
	Put(out, "methods", methods);
	return out;
}

Result<Args, Error> Api::Check(const Method &method, const Json &params) {
	if (params && !params->IsNone() && !params->IsObject())
		return Err(Invalid("'params' must be an object of named parameters"));
	Json values = Object();
	std::vector<std::string> names;
	for (const Param &p : method.params)
		names.push_back(p.name);
	if (params && params->IsObject())
		for (const auto &[key, value] : params->AsObject()) {
			const std::string name(key.c_str());
			const auto p = std::ranges::find(method.params, name, &Param::name);
			if (p == method.params.end()) {
				const std::string accepted = names.empty() ? "none" : Join(names);
				return Err(Invalid(std::format("unknown parameter '{}' for {}; accepted: {}", name, method.name, accepted)));
			}
			if (!value || value->IsNone())
				continue; // null : comme absent
			if (auto error = CheckValue(*p, *value))
				return Err(std::move(*error));
			values->Set(key, value);
		}
	for (const Param &p : method.params) {
		const String key(p.name);
		if (values->Has(key))
			continue;
		if (p.required)
			return Err(Invalid(std::format("missing parameter '{}' ({}): {}", p.name, TypeName(p.type), p.description)));
		if (p.fallback)
			values->Set(key, p.fallback);
	}
	return Ok(Args(values));
}

void Api::Answer(const Call &call, const Outcome &outcome) {
	if (call.respond)
		call.respond(MakeResponse(call.id, outcome));
}

void Api::Submit(const Json &request, Respond respond) {
	Call call{dataio::Node::MakeNone(), {}, nullptr, std::move(respond)};
	if (!request || !request->IsObject()) {
		Answer(call, Err(Error{ErrorCode::InvalidRequest, "a request is an object: {\"id\": 1, \"method\": \"…\", \"params\": {…}}"}));
		return;
	}
	if (const Json id = request->Get("id"))
		call.id = id;
	else if ((*request)["jsonrpc"]->AsString() == "2.0")
		call.respond = nullptr; // notification : pas de réponse
	const Json method = request->Get("method");
	if (!method || !method->IsString()) {
		Answer(call, Err(Error{ErrorCode::InvalidRequest, "'method' is missing or is not a string"}));
		return;
	}
	call.method = std::string(method->AsString());
	call.params = request->Get("params");
	m_queue.push_back(std::move(call));
}

void Api::SubmitText(std::string_view text, Respond respond) {
	const auto parsed = dataio::ParseJson(StringView(text.data(), text.size()));
	if (!parsed) {
		if (respond)
			respond(MakeResponse(dataio::Node::MakeNone(), Err(Error{ErrorCode::Parse, std::string("invalid JSON: ") + parsed.Error().Format().c_str()})));
		return;
	}
	Submit(*parsed, std::move(respond));
}

bool Api::Start(Call call) {
	const Method *method = Find(call.method);
	if (!method) {
		std::vector<std::string> names;
		for (const Method &m : m_methods)
			names.push_back(m.name);
		const std::vector<std::string> near = Closest(call.method, names);
		Answer(call, Err(Error{ErrorCode::UnknownMethod,
							   std::format("unknown method '{}'{}", call.method, near.empty() ? "; see api.describe" : "; did you mean: " + Join(near) + "?")}));
		return true;
	}
	const auto args = Check(*method, call.params);
	if (!args) {
		Answer(call, Err(args.Error()));
		return true;
	}
	if (onCall)
		onCall(*method);
	Reply reply = method->run(*args);
	if (!reply.Deferred()) {
		Answer(call, reply.Immediate());
		return true;
	}
	m_running.reset(new Running{std::move(call), reply.TakeTask(), std::nullopt});
	return false;
}

void Api::AdvanceRunning() {
	Running &r = *m_running;
	if (!r.at)
		r.at.emplace(r.task.begin());
	else
		++*r.at;
	Step step;
	if (*r.at == r.task.end())
		step = Done(Error{ErrorCode::Internal, "the method ended without a result"});
	else
		step = **r.at;
	if (!step)
		return;
	const std::unique_ptr<Running> finished = std::move(m_running); // la réponse peut déposer un autre appel
	Answer(finished->call, *step);
}

void Api::Poll() {
	if (m_running) {
		AdvanceRunning();
		if (m_running)
			return;
	}
	for (int i = 0; i < kBurst && !m_queue.empty(); ++i) {
		Call call = std::move(m_queue.front());
		m_queue.pop_front();
		if (!Start(std::move(call))) {
			AdvanceRunning();
			if (m_running)
				return;
		}
	}
}

// ── JSON-RPC ─────────────────────────────────────────────────────────────────

Json MakeResponse(const Json &id, const Outcome &outcome) {
	Json out = Object({{"jsonrpc", "2.0"}, {"id", id}});
	if (outcome) {
		Put(out, "result", *outcome);
		return out;
	}
	const Error &e = outcome.Error();
	Json error = Object({{"code", int(e.code)}, {"name", ErrorName(e.code)}, {"message", e.message}});
	if (e.data)
		Put(error, "data", e.data);
	Put(out, "error", error);
	return out;
}

Json MakeRequest(int64_t id, std::string_view method, const Json &params) {
	Json out = Object({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}});
	if (params)
		Put(out, "params", params);
	return out;
}

Outcome ReadResponse(const Json &response) {
	if (!response || !response->IsObject())
		return Err(Error{ErrorCode::InvalidRequest, "the reply is not a JSON-RPC response"});
	if (const Json error = response->Get("error"))
		return Err(Error{ErrorCode((*error)["code"]->AsInt(int64_t(ErrorCode::Internal))), std::string((*error)["message"]->AsString()), error->Get("data")});
	const Json result = response->Get("result");
	if (!result)
		return Err(Error{ErrorCode::InvalidRequest, "the reply has neither 'result' nor 'error'"});
	return Ok(result);
}

} // namespace remote
