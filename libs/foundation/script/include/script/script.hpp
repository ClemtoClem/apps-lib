#pragma once
/**
 * @file script.hpp
 * @brief Langage de script des mods : valeurs, interpréteur, liaisons hôte.
 *
 * Langage
 * - commentaires `#`, `//` et blocs ; points-virgules facultatifs ;
 * - `nil`, `true`/`false`, nombres, chaînes `"…"`/`'…'`, listes `[1, 2]`,
 *   tables `{clé: valeur, "autre": v}`, fonctions de première classe et fermetures ;
 * - `let`/`var`/`const`, `fn nom(a, b) { … }`, `fn(x) { … }` ;
 * - `if / else if / else`, `while`, `for (x in liste|table|range(n))`, `break`,
 *   `continue`, `return` ;
 * - classes : `class Nom extends Parent, BaseNative { let champ = 0  fn init(a) { … }  fn m() { … } }`,
 *   `export let vitesse = 4` : paramètre réglable par l'hôte (valeur posée avant `init`),
 *   au plus une classe parente de script et des bases natives (C++, `ClassBinder`) ; `Nom(args)`
 *   crée une instance (champs initialisés, puis `init`) ; `this`, `super.m(…)` dans les méthodes ;
 * - modules : `const m = import "nom"` (table de ses définitions) ou `import "nom"` (ses
 *   définitions dans la portée courante), chargés par `SetModuleLoader` ;
 * - opérateurs `+ - * / % ^`, `..` (concaténation), `== != < <= > >=`,
 *   `and or not`, affectations `= += -= *= /= %=` sur variables, index et membres.
 *
 * Conventions de nommage (identificateurs) :
 * - `PascalCase` pour les fonctions, méthodes, classes et types ;
 * - `camelCase` pour les variables et les champs ;
 * - `UPPER_SNAKE_CASE` pour les constantes (`const`).
 *
 * Exécution : arbre syntaxique interprété, symboles interneés en entiers (aucune
 * comparaison de chaînes pour résoudre une variable), environnements chaînés,
 * aucune exception (erreurs positionnées via `Result`).
 */
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <tuple>
#include <type_traits>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <stop_token>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <core/result.hpp>

namespace script {

class Interpreter;
struct FunctionDef;
struct Environment;
class Value;
struct ClassDef;
struct Instance;

using List = std::vector<Value>;
using Map = std::map<std::string, Value, std::less<>>;
using NativeFn = std::function<Result<Value, std::string>(Interpreter &, std::span<const Value> args)>;

struct Closure {
	const FunctionDef *def = nullptr;
	std::shared_ptr<Environment> env;
	std::shared_ptr<const void> keepAlive; // maintient l'AST du fichier source en vie
	std::weak_ptr<ClassDef> owner;		   ///< classe qui la déclare (méthode), vide pour une fonction
};
struct Native {
	std::string name;
	NativeFn fn;
	/// Méthode liée (`obj.m`) : adresse stable de la méthode visée (fermeture de la classe ou
	/// méthode native), et nom de sa classe. Nul pour une fonction native ordinaire.
	const void *identity = nullptr;
	std::string owner;
};

/// Adresse mémoire au format `0x` + chiffres hexadécimaux majuscules, sur la largeur d'un
/// pointeur (8 chiffres en 32 bits, 16 en 64 bits) : `0xEFAB0458`.
[[nodiscard]] std::string FormatAddress(const void *address);

struct Future;

enum class ValueType : uint8_t { Nil, Bool, Number, Text, Array, Table, Function, Builtin, Class, Object, Future };

/// Valeur du langage : union étiquetée compacte (32 octets). Les scalaires (nil, booléen,
/// nombre) se copient sans indirection ; les autres types partagent un objet par comptage de
/// références (le texte est immuable, les listes, tables et instances sont partagées).
class Value {
public:
	Value() noexcept = default;
	Value(std::nullptr_t) noexcept {}
	Value(bool b) noexcept : m_type(ValueType::Bool) { m_scalar.b = b; }
	Value(double d) noexcept : m_type(ValueType::Number) { m_scalar.d = d; }
	Value(int i) noexcept : Value(static_cast<double>(i)) {}
	Value(int64_t i) noexcept : Value(static_cast<double>(i)) {}
	Value(float f) noexcept : Value(static_cast<double>(f)) {}
	Value(const char *s) : Value(std::string(s ? s : "")) {}
	Value(std::string s) : m_type(ValueType::Text), m_object(std::make_shared<const std::string>(std::move(s))) {}
	Value(std::string_view s) : Value(std::string(s)) {}
	Value(std::shared_ptr<const std::string> s) noexcept : m_type(s ? ValueType::Text : ValueType::Nil), m_object(std::move(s)) {}
	Value(List l) : Value(std::make_shared<List>(std::move(l))) {}
	Value(Map m) : Value(std::make_shared<Map>(std::move(m))) {}
	Value(std::shared_ptr<List> l) noexcept : m_type(ValueType::Array), m_object(std::move(l)) {}
	Value(std::shared_ptr<Map> m) noexcept : m_type(ValueType::Table), m_object(std::move(m)) {}
	Value(std::shared_ptr<Closure> c) noexcept : m_type(ValueType::Function), m_object(std::move(c)) {}
	Value(std::shared_ptr<Native> n) noexcept : m_type(ValueType::Builtin), m_object(std::move(n)) {}
	Value(std::shared_ptr<ClassDef> c) noexcept : m_type(ValueType::Class), m_object(std::move(c)) {}
	Value(std::shared_ptr<Instance> o) noexcept : m_type(ValueType::Object), m_object(std::move(o)) {}
	Value(std::shared_ptr<Future> f) noexcept : m_type(ValueType::Future), m_object(std::move(f)) {}

	[[nodiscard]] static Value MakeNative(std::string name, NativeFn fn) {
		return Value(std::make_shared<Native>(Native{std::move(name), std::move(fn), nullptr, {}}));
	}

	[[nodiscard]] ValueType Type() const noexcept { return m_type; }
	/// Adresse qui identifie la valeur (fonction, méthode, classe, objet, liste, table…) ;
	/// stable : une méthode liée (`obj.m`) rend l'adresse de la méthode de sa classe. Nulle
	/// pour nil, les booléens, les nombres et le texte.
	[[nodiscard]] const void *Identity() const noexcept;
	[[nodiscard]] bool IsNil() const noexcept { return m_type == ValueType::Nil; }
	[[nodiscard]] bool IsNumber() const noexcept { return m_type == ValueType::Number; }
	[[nodiscard]] bool IsString() const noexcept { return m_type == ValueType::Text; }
	[[nodiscard]] bool IsList() const noexcept { return m_type == ValueType::Array; }
	[[nodiscard]] bool IsMap() const noexcept { return m_type == ValueType::Table; }
	/// Fonction, fonction native ou classe (appeler une classe crée une instance).
	[[nodiscard]] bool IsCallable() const noexcept { return m_type >= ValueType::Function && m_type <= ValueType::Class; }
	[[nodiscard]] bool IsClass() const noexcept { return m_type == ValueType::Class; }
	[[nodiscard]] bool IsInstance() const noexcept { return m_type == ValueType::Object; }
	[[nodiscard]] bool IsFuture() const noexcept { return m_type == ValueType::Future; }
	[[nodiscard]] ClassDef *AsClass() const noexcept { return Ptr<ClassDef>(ValueType::Class); }
	[[nodiscard]] Instance *AsInstance() const noexcept { return Ptr<Instance>(ValueType::Object); }
	[[nodiscard]] Closure *AsClosure() const noexcept { return Ptr<Closure>(ValueType::Function); }
	[[nodiscard]] Native *AsNative() const noexcept { return Ptr<Native>(ValueType::Builtin); }
	[[nodiscard]] Future *AsFuture() const noexcept { return Ptr<Future>(ValueType::Future); }
	[[nodiscard]] std::shared_ptr<Instance> InstancePtr() const noexcept { return Shared<Instance>(ValueType::Object); }
	[[nodiscard]] std::shared_ptr<ClassDef> ClassPtr() const noexcept { return Shared<ClassDef>(ValueType::Class); }
	[[nodiscard]] std::shared_ptr<Closure> ClosurePtr() const noexcept { return Shared<Closure>(ValueType::Function); }
	[[nodiscard]] std::shared_ptr<Native> NativePtr() const noexcept { return Shared<Native>(ValueType::Builtin); }
	[[nodiscard]] std::shared_ptr<Future> FuturePtr() const noexcept { return Shared<Future>(ValueType::Future); }
	[[nodiscard]] std::shared_ptr<List> ListPtr() const noexcept { return Shared<List>(ValueType::Array); }
	[[nodiscard]] std::shared_ptr<Map> MapPtr() const noexcept { return Shared<Map>(ValueType::Table); }
	/// Objet partagé (texte, liste, table, fonction, classe, instance, future), nul pour un scalaire.
	[[nodiscard]] const std::shared_ptr<const void> &Object() const noexcept { return m_object; }

	[[nodiscard]] bool Truthy() const noexcept {
		return m_type == ValueType::Bool ? m_scalar.b : m_type != ValueType::Nil; // 0 et "" sont vrais (comme Lua)
	}
	[[nodiscard]] double AsNumber(double def = 0.0) const noexcept {
		return m_type == ValueType::Number ? m_scalar.d : SlowNumber(def);
	}
	[[nodiscard]] int AsInt(int def = 0) const noexcept { return static_cast<int>(AsNumber(def)); }
	[[nodiscard]] bool AsBool() const noexcept { return Truthy(); }
	[[nodiscard]] std::string_view AsString() const noexcept {
		return m_type == ValueType::Text ? std::string_view(*static_cast<const std::string *>(m_object.get())) : std::string_view();
	}
	[[nodiscard]] List *AsList() const noexcept { return Ptr<List>(ValueType::Array); }
	[[nodiscard]] Map *AsMap() const noexcept { return Ptr<Map>(ValueType::Table); }
	/// Membre d'une table (nil si absent).
	[[nodiscard]] Value Get(std::string_view key) const;

	/// Représentation lisible (`print`, `str`, concaténation).
	[[nodiscard]] std::string ToString() const;
	[[nodiscard]] std::string_view TypeName() const noexcept;
	[[nodiscard]] bool Equals(const Value &o) const noexcept;

	/// Affectations rapides d'un scalaire (chemin chaud de l'interpréteur).
	void SetNumber(double d) noexcept {
		if (m_type > ValueType::Number)
			m_object.reset();
		m_type = ValueType::Number;
		m_scalar.d = d;
	}
	void SetBool(bool b) noexcept {
		if (m_type > ValueType::Number)
			m_object.reset();
		m_type = ValueType::Bool;
		m_scalar.b = b;
	}

private:
	template <typename T> [[nodiscard]] T *Ptr(ValueType t) const noexcept {
		return m_type == t ? const_cast<T *>(static_cast<const T *>(m_object.get())) : nullptr;
	}
	template <typename T> [[nodiscard]] std::shared_ptr<T> Shared(ValueType t) const noexcept {
		return m_type == t ? std::const_pointer_cast<T>(std::static_pointer_cast<const T>(m_object)) : nullptr;
	}
	[[nodiscard]] double SlowNumber(double def) const noexcept;

	ValueType m_type = ValueType::Nil;
	union Scalar {
		bool b;
		double d;
	} m_scalar{.d = 0.0};
	std::shared_ptr<const void> m_object;
};

/// Résultat différé d'une fonction `async` : l'appel rend un `future` ; la fonction
/// tourne sur un fil possédé par l'interpréteur, sous son verrou global (un seul fil
/// exécute du script à la fois). `await` / `.wait()` bloquent jusqu'à la fin.
struct Future {
	enum class State : uint8_t { Pending, Done, Failed };
	mutable std::mutex mutex;
	std::condition_variable_any ready; ///< attente interruptible (`std::stop_token`)
	State state = State::Pending;
	Value value;       ///< résultat (Done)
	std::string error; ///< message (Failed)
	bool observed = false; ///< un `await` / `.error` a lu le résultat

	[[nodiscard]] State GetState() const noexcept {
		std::lock_guard<std::mutex> lock(mutex);
		return state;
	}
	void Complete(Value result) {
		{
			std::lock_guard<std::mutex> lock(mutex);
			value = std::move(result);
			state = State::Done;
		}
		ready.notify_all();
	}
	void Fail(std::string message) {
		{
			std::lock_guard<std::mutex> lock(mutex);
			error = std::move(message);
			state = State::Failed;
		}
		ready.notify_all();
	}
};

/// Méthode d'une classe native : l'instance de script et ses arguments.
using NativeMethod = std::function<Result<Value, std::string>(Interpreter &, Instance &self, std::span<const Value> args)>;

/// Classe : de script (`class` du langage) ou native (déclarée en C++ par `ClassBinder`).
struct ClassDef {
	std::string name;
	std::shared_ptr<ClassDef> parent;				 ///< classe de script parente (une au plus)
	std::vector<std::shared_ptr<ClassDef>> natives;	 ///< bases natives directes, dans l'ordre de `extends`
	std::vector<std::shared_ptr<ClassDef>> interfaces; ///< interfaces `implements`
	std::map<std::string, Value, std::less<>> methods; ///< méthodes de script (fermetures)
	std::map<std::string, Value, std::less<>> statics; ///< membres `static` (champs et méthodes)
	// Classe native.
	std::map<std::string, NativeMethod, std::less<>> nativeMethods;
	std::function<std::shared_ptr<void>()> makeState; ///< état C++ de chaque instance
	bool native = false;
	bool abstract = false; ///< `abstract class` : ne s'instancie pas directement (seulement ses dérivées)
	bool isInterface = false; ///< `interface` : ne s'instancie jamais
	// Champs `let` d'une classe de script (interne à l'interpréteur).
	std::vector<std::pair<std::string, const void *>> fields;
	std::vector<std::string> exported; ///< champs `export let` : paramètres réglables par l'hôte
	std::shared_ptr<void> scope;			   ///< environnement de déclaration
	std::shared_ptr<const void> keepAlive;	   ///< programme source

	/// La classe est `name`, ou en dérive (parents de script, bases natives et interfaces).
	[[nodiscard]] bool Derives(std::string_view name) const;
	/// Toutes les bases natives, de la classe et de ses ancêtres, sans doublon.
	[[nodiscard]] std::vector<const ClassDef *> AllNatives() const;
	/// Toutes les interfaces (la classe, ses ancêtres et leurs super-interfaces), sans doublon.
	[[nodiscard]] std::vector<const ClassDef *> AllInterfaces() const;
};

/// Instance d'une classe : champs de script et état C++ de chaque base native.
struct Instance {
	std::shared_ptr<ClassDef> cls;
	Map fields;
	std::vector<std::pair<const ClassDef *, std::shared_ptr<void>>> states;
	[[nodiscard]] void *StateOf(const ClassDef *native) const noexcept {
		for (const auto &[c, s] : states)
			if (c == native)
				return s.get();
		return nullptr;
	}
	/// Remplace l'état d'une base native (préparé par l'hôte avant `init`).
	void SetState(const ClassDef *native, std::shared_ptr<void> state);
};

struct ScriptError {
	std::string message;
	std::string file;
	int line = 0;
	int column = 0;
	[[nodiscard]] std::string Format() const;
};

class Interpreter {
public:
	Interpreter();
	~Interpreter();
	Interpreter(const Interpreter &) = delete;
	Interpreter &operator=(const Interpreter &) = delete;

	/// Exécute un fichier source (les définitions vont dans l'environnement global).
	[[nodiscard]] Result<Value, ScriptError> Run(std::string_view source, std::string_view fileName = "<script>");
	[[nodiscard]] Result<Value, ScriptError> RunFile(const std::string &path);
	/// Analyse seulement (aucune exécution) : diagnostics d'éditeur, validation de mods.
	[[nodiscard]] Result<bool, ScriptError> Check(std::string_view source, std::string_view fileName = "<script>");
	/// Appelle une valeur appelable (fermeture ou fonction native).
	[[nodiscard]] Result<Value, ScriptError> Call(const Value &fn, std::span<const Value> args);

	void SetGlobal(std::string_view name, Value v);
	[[nodiscard]] Value GetGlobal(std::string_view name) const;
	/// Noms des variables globales définies (fonctions, modules…), pour la complétion.
	[[nodiscard]] std::vector<std::string> GlobalNames() const;

	/// Introspection par adresse : description d'une valeur sous forme de table
	/// `{kind, name, address, id, file, line, params, class, methods, value…}` (`kind` :
	/// "function", "method", "builtin", "class", "interface", "object"…) ; nil pour un scalaire.
	[[nodiscard]] Value Inspect(const Value &v);
	/// Retrouve ce qui vit à `address` (fonction, méthode, classe, objet) : sa description, ou nil.
	[[nodiscard]] Value FindAddress(std::uintptr_t address);
	/// Fonctions, méthodes et classes vivantes (descriptions triées par sorte puis par nom).
	/// `kind` vide : tout sauf les fonctions natives ; "all" : tout ; sinon une seule sorte.
	[[nodiscard]] std::vector<Value> Symbols(std::string_view kind = {});
	/// Noms des paramètres d'une fermeture (vide pour une fonction native).
	[[nodiscard]] std::vector<std::string> ParamNames(const Value &fn) const;
	/// Appelle `fn` en liant ses paramètres par nom aux clés de la table `payload`
	/// (`fn(x, y, z, block)` reçoit `payload.x`…) ; si aucun nom ne correspond, ou si
	/// `payload` n'est pas une table, `fn` reçoit `payload` tel quel.
	[[nodiscard]] Result<Value, ScriptError> CallNamed(const Value &fn, const Value &payload);
	void RegisterFunction(std::string_view name, NativeFn fn);
	/// Classe native globale (ou membre d'une table `module`) ; voir `ClassBinder`.
	void RegisterClass(const std::shared_ptr<ClassDef> &cls, std::string_view module = {});
	/// Crée une instance de `cls` (classe de script ou native) : états natifs, champs, puis
	/// `prepare` (l'hôte y attache ses données aux bases natives), puis `init(args)`.
	[[nodiscard]] Result<Value, ScriptError> Instantiate(const Value &cls, std::span<const Value> args,
														 const std::function<void(Instance &)> &prepare = {});
	/// Méthode d'une instance (`this` lié) ; nil si elle n'existe pas.
	[[nodiscard]] Value Method(const Value &instance, std::string_view name) const;
	/// Appelle la méthode `name` de l'instance ; nil sans erreur si elle n'existe pas.
	[[nodiscard]] Result<Value, ScriptError> CallMethod(const Value &instance, std::string_view name, std::span<const Value> args);
	/// Paramètres d'une classe (`export let nom = défaut`, ancêtres compris) et leurs valeurs par
	/// défaut, évaluées sans créer d'instance.
	[[nodiscard]] Result<std::vector<std::pair<std::string, Value>>, ScriptError> Exports(const Value &cls);
	/// Classes définies dans l'environnement global (après `Run`), dans l'ordre de déclaration.
	[[nodiscard]] std::vector<Value> Classes() const;
	/// Appelée après chaque instance créée (par le script ou l'hôte), son `init` passé : l'hôte peut
	/// suivre les objets qu'un script fabrique (comportements attachés à la volée).
	void SetInstanceHook(std::function<void(const Value &)> hook) { m_instanceHook = std::move(hook); }
	/// Module natif (C++) importable : `const fs = import "fs"` ou `import "fs"`. `factory` construit
	/// sa table (fonctions, constantes, classes) au premier import ; les imports suivants la
	/// partagent. Prioritaire sur le chargeur de sources.
	void RegisterNativeModule(std::string_view name, std::function<Value(Interpreter &)> factory);
	/// Noms des modules natifs enregistrés (triés).
	[[nodiscard]] std::vector<std::string> NativeModuleNames() const;
	/// Source d'un module (`import "nom"`) ; sans chargeur, `import` d'un module non natif est sans
	/// effet (instruction) ou une erreur (expression).
	void SetModuleLoader(std::function<Result<std::string, std::string>(std::string_view name)> loader) { m_loader = std::move(loader); }
	/// Crée/complète une table globale de fonctions (`world.get`, `game.say`…).
	void RegisterModule(std::string_view name, std::vector<std::pair<std::string, NativeFn>> functions);

	void SetPrint(std::function<void(std::string_view)> print) { m_print = std::move(print); }
	void Print(std::string_view s) const;
	/// Limite d'instructions par appel hôte (0 = illimité) : protège des boucles infinies.
	void SetStepLimit(uint64_t steps) noexcept { m_stepLimit = steps; }
	/// Demande l'arrêt de l'exécution en cours : elle échoue à la prochaine instruction comptée
	/// (appel ou tour de boucle) avec `kInterruptedMessage`. Utilisable depuis un autre fil ou
	/// un gestionnaire de signal (Ctrl+C) ; la demande est consommée par cet échec.
	void Interrupt() noexcept { m_interrupted.store(true, std::memory_order_relaxed); }
	static constexpr std::string_view kInterruptedMessage = "interrompu";
	/// Libère les cycles de références devenus inaccessibles (fermetures locales, objets qui
	/// se référencent…) ; rend le nombre d'objets libérés. Aussi fait automatiquement à
	/// l'entrée de `Run` / `Call` / `Instantiate` après assez d'allocations, et à la
	/// destruction. Sans effet depuis une native (évaluation en cours).
	std::size_t CollectGarbage();

	struct Impl;

private:
	friend struct Impl;
	std::unique_ptr<Impl> m_impl;
	std::function<void(std::string_view)> m_print;
	std::function<Result<std::string, std::string>(std::string_view)> m_loader;
	std::function<void(const Value &)> m_instanceHook;
	uint64_t m_stepLimit = 50'000'000;
	std::atomic<bool> m_interrupted{false};
};

/// Formatage `format("x = {}, y = {}", x, y)` utilisé par la bibliothèque standard.
[[nodiscard]] std::string FormatValues(std::string_view fmt, std::span<const Value> args);

/// Mots-clés du langage (coloration syntaxique, complétion).
[[nodiscard]] std::span<const std::string_view> Keywords() noexcept;

// ── Liaisons typées ─────────────────────────────────────────────────────────
//
// Une fonction C++ ordinaire devient une fonction du script : ses arguments sont convertis
// depuis les valeurs du script (nombre → double/float/int, texte → std::string /
// std::string_view, bool, Value, std::optional<T> pour un argument facultatif), son résultat
// vers une valeur (void → nil, nombres, texte, bool, std::vector<double> → liste, Value,
// Result<T, std::string> → erreur du script). Un argument manquant ou d'un mauvais type est
// une erreur positionnée, sans exception.
//
//   script::Binder(interp, "self")
//       .Fn("move", [&](double dx, double dy, double dz) { … })
//       .Fn("name", [&] { return name; });

namespace detail {

template <typename T> struct Callable : Callable<decltype(&T::operator())> {};
template <typename C, typename R, typename... A> struct Callable<R (C::*)(A...) const> {
	using Ret = R;
	using Args = std::tuple<A...>;
};
template <typename C, typename R, typename... A> struct Callable<R (C::*)(A...)> : Callable<R (C::*)(A...) const> {};
template <typename R, typename... A> struct Callable<R (*)(A...)> {
	using Ret = R;
	using Args = std::tuple<A...>;
};

template <typename T> struct IsOptional : std::false_type {};
template <typename T> struct IsOptional<std::optional<T>> : std::true_type {};
template <typename T> struct IsResult : std::false_type {};
template <typename T, typename E> struct IsResult<Result<T, E>> : std::true_type {};

/// Valeur du script → type C++ (`v` nul : argument absent).
template <typename T> Result<T, std::string> FromValue(const Value *v, size_t index) {
	const auto missing = [index] { return std::format("argument {} manquant", index + 1); };
	if constexpr (IsOptional<T>::value) {
		if (!v || v->IsNil())
			return Ok(T{});
		auto inner = FromValue<typename T::value_type>(v, index);
		if (inner.IsError())
			return Err(inner.Error());
		return Ok(T{std::move(inner.Value())});
	} else if constexpr (std::is_same_v<T, Value>) {
		return Ok(v ? *v : Value());
	} else if constexpr (std::is_same_v<T, bool>) {
		if (!v)
			return Err(missing());
		return Ok(v->Truthy());
	} else if constexpr (std::is_arithmetic_v<T>) {
		if (!v)
			return Err(missing());
		if (!v->IsNumber())
			return Err(std::format("argument {} : nombre attendu, {} reçu", index + 1, v->TypeName()));
		return Ok(static_cast<T>(v->AsNumber()));
	} else if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, std::string_view>) {
		if (!v)
			return Err(missing());
		if (!v->IsString())
			return Err(std::format("argument {} : texte attendu, {} reçu", index + 1, v->TypeName()));
		return Ok(T(v->AsString()));
	} else {
		static_assert(sizeof(T) == 0, "type d'argument non pris en charge par script::Binder");
	}
}

template <typename R> Result<Value, std::string> ToValue(R &&r) {
	using D = std::remove_cvref_t<R>;
	if constexpr (IsResult<D>::value) {
		if (r.IsError())
			return Err(std::string(r.Error()));
		if constexpr (std::is_void_v<typename D::ValueType>)
			return Ok(Value());
		else
			return ToValue(std::move(r.Value()));
	} else if constexpr (std::is_same_v<D, Value>) {
		return Ok(std::forward<R>(r));
	} else if constexpr (std::is_same_v<D, std::vector<double>> || std::is_same_v<D, std::vector<float>>) {
		List list;
		for (const auto x : r)
			list.emplace_back(static_cast<double>(x));
		return Ok(Value(std::move(list)));
	} else if constexpr (std::is_same_v<D, bool>) {
		return Ok(Value(bool(r)));
	} else if constexpr (std::is_arithmetic_v<D>) {
		return Ok(Value(static_cast<double>(r)));
	} else {
		return Ok(Value(std::forward<R>(r)));
	}
}

template <typename F, typename... A, size_t... I>
Result<Value, std::string> Invoke(F &fn, std::span<const Value> args, std::tuple<A...> *, std::index_sequence<I...>) {
	std::tuple<Result<std::remove_cvref_t<A>, std::string>...> conv{FromValue<std::remove_cvref_t<A>>(I < args.size() ? &args[I] : nullptr, I)...};
	std::string error;
	((error.empty() && std::get<I>(conv).IsError() ? (void)(error = std::get<I>(conv).Error()) : (void)0), ...);
	if (!error.empty())
		return Err(std::move(error));
	using R = std::invoke_result_t<F &, A...>;
	if constexpr (std::is_void_v<R>) {
		fn(std::move(std::get<I>(conv).Value())...);
		return Ok(Value());
	} else {
		return ToValue(fn(std::move(std::get<I>(conv).Value())...));
	}
}

} // namespace detail

/// Fonction native typée (voir les conversions ci-dessus).
template <typename F> [[nodiscard]] NativeFn Bind(F fn) {
	return [fn = std::move(fn)](Interpreter &, std::span<const Value> args) mutable -> Result<Value, std::string> {
		using Args = typename detail::Callable<std::decay_t<F>>::Args;
		return detail::Invoke(fn, args, static_cast<Args *>(nullptr), std::make_index_sequence<std::tuple_size_v<Args>>{});
	};
}

/// Enregistre des fonctions typées dans une table globale (`module`, complétée si elle existe)
/// ou, si `module` est vide, comme fonctions globales.
class Binder {
public:
	Binder(Interpreter &interp, std::string_view module) : m_interp(interp), m_module(module) {}
	template <typename F> Binder &Fn(std::string_view name, F fn) {
		if (m_module.empty())
			m_interp.RegisterFunction(name, Bind(std::move(fn)));
		else
			m_interp.RegisterModule(m_module, {{std::string(name), Bind(std::move(fn))}});
		return *this;
	}

private:
	Interpreter &m_interp;
	std::string m_module;
};

/**
 * Classe native : l'état C++ `T` de chaque instance et ses méthodes typées (premier paramètre
 * `T&`, les suivants convertis comme pour `Bind`). Une classe de script en hérite par `extends` :
 *
 *   struct Corps { GameSession *game = nullptr; EntityId id = 0; };
 *   script::ClassBinder<Corps>(interp, "PhysicsBody")
 *       .Method("push", [](Corps &c, float vx, float vy, float vz) { c.game->Push(c.id, {vx, vy, vz}); })
 *       .Method("mass", [](Corps &c) { return c.game->MassOf(c.id); });
 *
 *   class Caisse extends PhysicsBody { fn OnUse() { this.push(0, 3, 0) } }
 *
 * `T` est construit par défaut pour chaque instance ; l'hôte le remplace dans le `prepare`
 * d'`Interpreter::Instantiate` (`StateOf<T>`, `Instance::SetState`).
 */
template <typename T> class ClassBinder {
public:
	ClassBinder(Interpreter &interp, std::string_view name, std::string_view module = {}) : m_class(std::make_shared<ClassDef>()) {
		m_class->name = std::string(name);
		m_class->native = true;
		if constexpr (std::is_default_constructible_v<T>)
			m_class->makeState = [] { return std::static_pointer_cast<void>(std::make_shared<T>()); };
		interp.RegisterClass(m_class, module);
	}
	template <typename F> ClassBinder &Method(std::string_view name, F fn) {
		const ClassDef *self = m_class.get();
		const std::string label = std::format("{}.{}", m_class->name, name);
		m_class->nativeMethods.insert_or_assign(std::string(name), [fn = std::move(fn), self, label](Interpreter &, Instance &inst,
																										  std::span<const Value> args) mutable -> Result<Value, std::string> {
			T *state = static_cast<T *>(inst.StateOf(self));
			if (!state)
				return Err(std::format("{} : instance sans base {}", label, self->name));
			using Args = typename detail::Callable<std::decay_t<F>>::Args;
			return InvokeOn(fn, *state, args, static_cast<Args *>(nullptr));
		});
		return *this;
	}
	[[nodiscard]] const std::shared_ptr<ClassDef> &Class() const noexcept { return m_class; }

private:
	template <typename F, typename First, typename... A>
	static Result<Value, std::string> InvokeOn(F &fn, T &state, std::span<const Value> args, std::tuple<First, A...> *) {
		static_assert(std::is_same_v<std::remove_cvref_t<First>, T>, "le premier paramètre d'une méthode native est T&");
		auto bound = [&](A... rest) { return fn(state, std::forward<A>(rest)...); };
		return detail::Invoke(bound, args, static_cast<std::tuple<A...> *>(nullptr), std::index_sequence_for<A...>{});
	}
	std::shared_ptr<ClassDef> m_class;
};

/// État C++ de la base native `native` d'une instance (nullptr si elle n'en dérive pas).
template <typename T> [[nodiscard]] T *StateOf(const Value &instance, const ClassDef &native) noexcept {
	const Instance *o = instance.AsInstance();
	return o ? static_cast<T *>(o->StateOf(&native)) : nullptr;
}

} // namespace script
