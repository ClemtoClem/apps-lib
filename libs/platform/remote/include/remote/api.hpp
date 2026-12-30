#pragma once
/**
 * @file api.hpp
 * @brief API JSON d'une application : méthodes décrites, paramètres vérifiés, réponses immédiates
 *        ou différées. Ne connaît ni le transport (`server.hpp`) ni l'application.
 *
 * @code{.cpp}
 * remote::Api api("notes", "A note-taking application.");
 * api.Add("note.add", "Adds a note and returns its id.",
 *         {remote::Text("title", "Title of the note").Required(), remote::Number("size", "Font size").Between(6, 72).Default(14)},
 *         [&](const remote::Args &a) -> remote::Reply { return remote::Object({{"id", notes.Add(a.Str("title"), a.Float("size"))}}); });
 * @endcode
 *
 * Les appels sont exécutés un par un, dans l'ordre d'arrivée, par `Poll()` — donc dans le fil de
 * l'application, entre deux images : une méthode peut lire et modifier son état sans verrou.
 * Une méthode qui a besoin de plusieurs images (geste, chargement) rend une coroutine `Task` :
 * `co_yield Wait()` rend la main jusqu'à l'image suivante, `co_yield Done(...)` répond.
 */
#include <deque>
#include <functional>
#include <generator>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <core/result.hpp>

#include "json.hpp"

namespace remote {

/// Codes de JSON-RPC 2.0, puis ceux de cette bibliothèque.
enum class ErrorCode : int {
	Parse = -32700,			 ///< texte qui n'est pas du JSON
	InvalidRequest = -32600, ///< objet qui n'est pas une requête
	UnknownMethod = -32601,
	InvalidParams = -32602,
	Internal = -32603,
	Refused = -32000,  ///< demande comprise mais refusée (modifications non enregistrées…)
	NotFound = -32001, ///< l'objet visé n'existe pas
	Failed = -32002,   ///< l'opération a échoué (fichier illisible…)
	Timeout = -32003,
	Connection = -32004, ///< côté client : application injoignable ou partie
};

[[nodiscard]] std::string_view ErrorName(ErrorCode code) noexcept;

struct Error {
	ErrorCode code = ErrorCode::Internal;
	std::string message;
	Json data = nullptr; ///< détails facultatifs
};

using Outcome = Result<Json, Error>;

/// Réponse en plusieurs images : vide tant qu'elle n'est pas prête.
using Step = std::optional<Outcome>;
using Task = std::generator<Step>;
[[nodiscard]] inline Step Wait() { return std::nullopt; }
[[nodiscard]] inline Step Done(Json result) { return Step(Outcome(Ok(std::move(result)))); }
[[nodiscard]] inline Step Done(Error error) { return Step(Outcome(Err(std::move(error)))); }

/// Ce que rend une méthode : un résultat, une erreur ou une `Task`.
class Reply {
public:
	Reply(Json result) : m_state(Outcome(Ok(std::move(result)))) {}
	Reply(Error error) : m_state(Outcome(Err(std::move(error)))) {}
	Reply(Outcome outcome) : m_state(std::move(outcome)) {}
	Reply(Task task) : m_state(std::move(task)) {}

	[[nodiscard]] bool Deferred() const noexcept { return std::holds_alternative<Task>(m_state); }
	[[nodiscard]] Outcome &Immediate() noexcept { return std::get<Outcome>(m_state); }
	[[nodiscard]] Task TakeTask() { return std::move(std::get<Task>(m_state)); }

private:
	std::variant<Outcome, Task> m_state;
};

enum class Type : uint8_t { Any, Bool, Int, Number, Text, Array, Object };

/// Paramètre d'une méthode. Les fabriques ci-dessous (`Text`, `Int`…) se lisent à la suite.
struct Param {
	std::string name;
	Type type = Type::Any;
	std::string description;
	bool required = false;
	Json fallback = nullptr; ///< valeur prise si le paramètre est absent
	std::vector<std::string> choices{};
	std::optional<double> min{}, max{};
	Type items = Type::Any; ///< éléments d'un tableau

	Param Required() && {
		required = true;
		return std::move(*this);
	}
	Param Default(const Value &value) && {
		fallback = value.Node();
		return std::move(*this);
	}
	Param Between(double low, double high) && {
		min = low;
		max = high;
		return std::move(*this);
	}
	Param AtLeast(double low) && {
		min = low;
		return std::move(*this);
	}
	Param OneOf(std::vector<std::string> values) && {
		choices = std::move(values);
		return std::move(*this);
	}
	Param Of(Type element) && {
		items = element;
		return std::move(*this);
	}
};

[[nodiscard]] inline Param Text(std::string name, std::string description) { return {std::move(name), Type::Text, std::move(description)}; }
[[nodiscard]] inline Param Int(std::string name, std::string description) { return {std::move(name), Type::Int, std::move(description)}; }
[[nodiscard]] inline Param Number(std::string name, std::string description) { return {std::move(name), Type::Number, std::move(description)}; }
[[nodiscard]] inline Param Flag(std::string name, std::string description) { return {std::move(name), Type::Bool, std::move(description)}; }
[[nodiscard]] inline Param ArrayOf(std::string name, Type element, std::string description) {
	return Param{std::move(name), Type::Array, std::move(description)}.Of(element);
}
[[nodiscard]] inline Param Fields(std::string name, std::string description) { return {std::move(name), Type::Object, std::move(description)}; }
[[nodiscard]] inline Param Anything(std::string name, std::string description) { return {std::move(name), Type::Any, std::move(description)}; }

/// Paramètres d'un appel, déjà vérifiés : types, bornes et choix sont ceux de la description.
class Args {
public:
	explicit Args(Json values) : m_values(std::move(values)) {}

	/// Vrai si le paramètre est donné (ou a une valeur par défaut) et n'est pas `null`.
	[[nodiscard]] bool Has(std::string_view name) const;
	[[nodiscard]] std::string Str(std::string_view name, std::string_view fallback = {}) const;
	[[nodiscard]] int64_t Int(std::string_view name, int64_t fallback = 0) const;
	[[nodiscard]] double Number(std::string_view name, double fallback = 0.0) const;
	[[nodiscard]] float Float(std::string_view name, float fallback = 0.f) const { return float(Number(name, double(fallback))); }
	[[nodiscard]] bool Bool(std::string_view name, bool fallback = false) const;
	/// Nœud brut ; un nœud vide si le paramètre est absent (jamais nul).
	[[nodiscard]] Json Node(std::string_view name) const;
	[[nodiscard]] std::vector<Json> Items(std::string_view name) const;
	[[nodiscard]] std::vector<std::string> Strings(std::string_view name) const;
	[[nodiscard]] const Json &All() const noexcept { return m_values; }

private:
	Json m_values;
};

/// Effet d'une méthode, annoncé au client pour qu'il sache ce qu'il peut appeler sans risque.
enum class Effect : uint8_t { Read, Change };

struct Method {
	std::string name;
	std::string description;
	std::vector<Param> params;
	std::function<Reply(const Args &)> run;
	Effect effect = Effect::Read;
};

class Api {
public:
	Api(std::string application, std::string summary);
	Api(const Api &) = delete;
	Api &operator=(const Api &) = delete;

	/// Méthode qui ne fait que lire.
	void Read(std::string name, std::string description, std::vector<Param> params, std::function<Reply(const Args &)> run);
	/// Méthode qui change quelque chose : document, interface, fichier.
	void Change(std::string name, std::string description, std::vector<Param> params, std::function<Reply(const Args &)> run);

	[[nodiscard]] const std::string &Application() const noexcept { return m_application; }
	[[nodiscard]] const std::vector<Method> &Methods() const noexcept { return m_methods; }
	[[nodiscard]] const Method *Find(std::string_view name) const;

	/// Texte d'introduction lu par le modèle avant les méthodes : notions, unités, marche à suivre.
	void SetGuide(std::string guide) { m_guide = std::move(guide); }
	/// Description de l'API : `{application, summary, guide, methods: [{name, description, effect, params}]}`.
	/// `prefix` : seulement les méthodes dont le nom commence ainsi ; `brief` : nom et description seuls.
	[[nodiscard]] Json Describe(std::string_view prefix = {}, bool brief = false) const;

	/// Vérifie les paramètres d'une méthode et complète les valeurs par défaut.
	[[nodiscard]] static Result<Args, Error> Check(const Method &method, const Json &params);

	/// Dépose une requête JSON-RPC ; `respond` reçoit la réponse (une fois), ou n'est jamais appelé
	/// pour une notification (`"jsonrpc": "2.0"` sans `id`).
	using Respond = std::function<void(const Json &response)>;
	void Submit(const Json &request, Respond respond);
	/// Idem depuis le texte reçu : une erreur de syntaxe produit aussi une réponse.
	void SubmitText(std::string_view text, Respond respond);

	/// Avance les appels en attente ; à appeler une fois par image. Au plus `kBurst` appels
	/// immédiats par image, un seul appel différé à la fois.
	void Poll();
	[[nodiscard]] bool Idle() const noexcept { return m_queue.empty() && !m_running; }
	static constexpr int kBurst = 64;

	/// Appelé avant chaque méthode exécutée (journal, indicateur dans l'interface).
	std::function<void(const Method &)> onCall;

private:
	struct Call {
		Json id;
		std::string method;
		Json params;
		Respond respond;
	};
	struct Running {
		Call call;
		Task task;
		std::optional<std::ranges::iterator_t<Task>> at; ///< vide : pas encore commencée
	};
	void Insert(Method method);
	/// Exécute un appel ; vrai s'il a répondu, faux s'il continue (`m_running`).
	bool Start(Call call);
	void AdvanceRunning();
	static void Answer(const Call &call, const Outcome &outcome);

	std::string m_application, m_summary, m_guide;
	std::vector<Method> m_methods;
	std::deque<Call> m_queue;
	std::unique_ptr<Running> m_running;
};

/// Réponse JSON-RPC (`result` ou `error`).
[[nodiscard]] Json MakeResponse(const Json &id, const Outcome &outcome);
/// Requête JSON-RPC.
[[nodiscard]] Json MakeRequest(int64_t id, std::string_view method, const Json &params);
/// Résultat ou erreur portés par une réponse JSON-RPC.
[[nodiscard]] Outcome ReadResponse(const Json &response);

/// Noms de `known` les plus proches de `name` (faute de frappe), au plus `count`.
[[nodiscard]] std::vector<std::string> Closest(std::string_view name, const std::vector<std::string> &known, size_t count = 3);

} // namespace remote
