#pragma once
// Bibliothèque standard du script : outils communs aux modules (tables, classes natives,
// conversions).
#include <algorithm>
#include <functional>
#include <format>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <dataio/json.hpp>
#include <math/color.hpp>
#include <sdl3/core/structs.hpp>
#include <script/script.hpp>

#include "stdlib/stdlib.hpp"

namespace stdlib {

using script::List;
using script::Map;
using script::Value;
using Args = std::span<const Value>;
using R = Result<Value, std::string>;

/// Marqueur de `sys.exit` dans le message d'erreur (reconnu par `IsExit`).
inline constexpr std::string_view kExitMarker = "\x01sys.exit";

[[nodiscard]] inline const Value &Arg(Args a, size_t i) noexcept {
	static const Value nil;
	return i < a.size() ? a[i] : nil;
}

/// Table d'un module en construction : fonctions typées (`script::Bind`), natives brutes,
/// constantes.
class Table {
public:
	explicit Table(std::string module) : m_module(std::move(module)) {}
	/// Fonction typée : arguments convertis (nombres, textes, booléens, `Value`, `std::optional`).
	template <typename F> Table &Fn(std::string_view name, F fn) {
		m_map.insert_or_assign(std::string(name), Value::MakeNative(std::format("{}.{}", m_module, name), script::Bind(std::move(fn))));
		return *this;
	}
	/// Fonction aux arguments bruts (nombre variable, types multiples).
	Table &Raw(std::string_view name, script::NativeFn fn) {
		m_map.insert_or_assign(std::string(name), Value::MakeNative(std::format("{}.{}", m_module, name), std::move(fn)));
		return *this;
	}
	Table &Set(std::string_view name, Value v) {
		m_map.insert_or_assign(std::string(name), std::move(v));
		return *this;
	}
	[[nodiscard]] Value Build() { return Value(std::move(m_map)); }

private:
	std::string m_module;
	Map m_map;
};

/// Référence faible à une classe native (capturée par ses propres méthodes : pas de cycle).
template <typename T> class ClassRef {
public:
	explicit ClassRef(const std::shared_ptr<script::ClassDef> &cls) : m_weak(cls), m_raw(cls.get()) {}
	/// État de l'instance `v` (nul si `v` n'est pas de cette classe).
	[[nodiscard]] T *Of(const Value &v) const noexcept {
		const script::Instance *o = v.AsInstance();
		return o ? static_cast<T *>(o->StateOf(m_raw)) : nullptr;
	}
	/// Instance portant `state` (nil si la classe a disparu).
	[[nodiscard]] Value Wrap(std::shared_ptr<T> state) const {
		const std::shared_ptr<script::ClassDef> cls = m_weak.lock();
		if (!cls)
			return Value();
		auto inst = std::make_shared<script::Instance>();
		inst->cls = cls;
		inst->states.emplace_back(cls.get(), std::move(state));
		return Value(std::move(inst));
	}

private:
	std::weak_ptr<script::ClassDef> m_weak;
	const script::ClassDef *m_raw;
};

/// Classe native dont chaque instance porte un objet C++ `T` (base SQL, tableau, image…) :
/// les méthodes reçoivent `T&` puis leurs arguments convertis comme pour `script::Bind`.
template <typename T> class NativeClass {
public:
	explicit NativeClass(std::string name) : m_class(std::make_shared<script::ClassDef>()) {
		m_class->name = std::move(name);
		m_class->native = true;
	}
	/// Méthode typée : `fn(T&, args…)`.
	template <typename F> NativeClass &Method(std::string_view name, F fn) {
		const script::ClassDef *self = m_class.get();
		m_class->nativeMethods.insert_or_assign(std::string(name), [fn = std::move(fn), self](script::Interpreter &, script::Instance &inst,
																							   Args args) mutable -> R {
			T *state = static_cast<T *>(inst.StateOf(self));
			if (!state)
				return Err(std::format("objet {} invalide", self->name));
			using A = typename script::detail::Callable<std::decay_t<F>>::Args;
			return Invoke(fn, *state, args, static_cast<A *>(nullptr));
		});
		return *this;
	}
	/// Méthode aux arguments bruts : `fn(T&, args, interpréteur)`.
	template <typename F> NativeClass &RawMethod(std::string_view name, F fn) {
		const script::ClassDef *self = m_class.get();
		m_class->nativeMethods.insert_or_assign(std::string(name), [fn = std::move(fn), self](script::Interpreter &vm, script::Instance &inst,
																							   Args args) mutable -> R {
			T *state = static_cast<T *>(inst.StateOf(self));
			if (!state)
				return Err(std::format("objet {} invalide", self->name));
			return fn(*state, args, vm);
		});
		return *this;
	}
	/// Instance portant `state`.
	[[nodiscard]] Value Wrap(std::shared_ptr<T> state) const {
		auto inst = std::make_shared<script::Instance>();
		inst->cls = m_class;
		inst->states.emplace_back(m_class.get(), std::move(state));
		return Value(std::move(inst));
	}
	/// État de l'instance `v` (nul si `v` n'est pas de cette classe).
	[[nodiscard]] T *Of(const Value &v) const noexcept {
		const script::Instance *o = v.AsInstance();
		return o ? static_cast<T *>(o->StateOf(m_class.get())) : nullptr;
	}
	[[nodiscard]] const std::shared_ptr<script::ClassDef> &Class() const noexcept { return m_class; }
	[[nodiscard]] ClassRef<T> Ref() const { return ClassRef<T>(m_class); }

private:
	template <typename F, typename First, typename... A> static R Invoke(F &fn, T &state, Args args, std::tuple<First, A...> *) {
		auto bound = [&](A... rest) { return fn(state, std::forward<A>(rest)...); };
		return script::detail::Invoke(bound, args, static_cast<std::tuple<A...> *>(nullptr), std::index_sequence_for<A...>{});
	}
	std::shared_ptr<script::ClassDef> m_class;
};

/// Couleur d'un argument : « #rrggbb[aa] », nom (« tomato », `sdl3::Color::FromName`), ou [r, g, b(, a)] (0..255).
[[nodiscard]] inline math::Color ColorOf(const Value &v, math::Color fallback = {0, 0, 0, 255}) {
	if (v.IsString()) {
		const std::string_view t = v.AsString();
		if (t.starts_with('#')) {
			if (auto c = math::Color::FromHex(t))
				return *c;
		} else if (auto c = sdl3::Color::FromName(t)) // couleurs nommées : une seule table, celle de sdl3
			return {c->r, c->g, c->b, c->a};
		return fallback;
	}
	if (const List *l = v.AsList(); l && l->size() >= 3) {
		auto chan = [&](size_t i, int def) { return static_cast<uint8_t>(i < l->size() ? std::clamp((*l)[i].AsInt(def), 0, 255) : def); };
		return {chan(0, 0), chan(1, 0), chan(2, 0), chan(3, 255)};
	}
	return fallback;
}

// ── Conversions (data.cpp) ────────────────────────────────────────────────
[[nodiscard]] Value FromJson(const dataio::NodePtr &j);
[[nodiscard]] dataio::NodePtr ToJson(const Value &v);

// ── Enregistrement des modules (un fichier chacun) ────────────────────────
/// Enregistre les modules que la session autorise (profil, liste blanche) ; ignore les autres.
class Registrar {
public:
	Registrar(script::Interpreter &vm, const Session &session) : m_vm(vm), m_session(session) {}
	void RegisterNativeModule(std::string_view name, std::function<Value(script::Interpreter &)> factory) {
		if (Allowed(m_session.options, name))
			m_vm.RegisterNativeModule(name, std::move(factory));
	}

private:
	script::Interpreter &m_vm;
	const Session &m_session;
};

void RegisterSys(Registrar &vm, const std::shared_ptr<Session> &session); // sys, time, random, process
void RegisterFiles(Registrar &vm);										  // fs, path
void RegisterData(Registrar &vm);										  // json, csv, sql
void RegisterText(Registrar &vm);										  // text, re
void RegisterArray(Registrar &vm);										  // array
void RegisterDocuments(Registrar &vm);									  // archive, pdf
void RegisterMedia(Registrar &vm);										  // image, dsp, noise
void RegisterGui(Registrar &vm, const std::shared_ptr<Session> &session); // gui
void RegisterStorage(Registrar &vm, const std::shared_ptr<Session> &session); // storage (dossier confiné)

} // namespace stdlib
