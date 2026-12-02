// Module `array` : tableaux numériques natifs (float64). Les opérations parcourent la mémoire
// contiguë en C++ (vectorisable), en parallèle au-delà d'une taille seuil : un calcul sur un
// million d'éléments ne passe pas par l'interpréteur.
#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>

#include <jobs/jobs.hpp>

#include "internal.hpp"

namespace stdlib {

namespace {

struct Array {
	std::vector<double> data;
};
using ArrayClass = NativeClass<Array>;
using ArrayRef = ClassRef<Array>;

constexpr size_t kParallel = 1u << 16; // au-delà : opérations élément par élément en parallèle
constexpr size_t kGrain = 1u << 14;
constexpr size_t kMaxElements = size_t(1) << 31;

/// `fn(first, last)` sur [0, n), en parallèle pour les grands tableaux.
template <typename F> void ForRange(size_t n, F &&fn) {
	if (n < kParallel)
		fn(size_t{0}, n);
	else
		jobs::ParallelFor(0, n, kGrain, [&](size_t first, size_t last) { fn(first, last); });
}

/// Résultat d'une opération élément par élément entre `a` et `b` (tableau de même taille ou nombre).
template <typename Op> Result<Value, std::string> Binary(const ArrayRef &cls, const Array &a, const Value &b, Op op) {
	auto out = std::make_shared<Array>();
	out->data.resize(a.data.size());
	if (b.IsNumber()) {
		const double y = b.AsNumber();
		ForRange(a.data.size(), [&](size_t f, size_t l) {
			for (size_t i = f; i < l; ++i)
				out->data[i] = op(a.data[i], y);
		});
	} else if (const Array *other = cls.Of(b)) {
		if (other->data.size() != a.data.size())
			return Err(std::format("tailles différentes ({} et {})", a.data.size(), other->data.size()));
		ForRange(a.data.size(), [&](size_t f, size_t l) {
			for (size_t i = f; i < l; ++i)
				out->data[i] = op(a.data[i], other->data[i]);
		});
	} else {
		return Err(std::format("nombre ou tableau attendu, {} reçu", b.TypeName()));
	}
	return Ok(cls.Wrap(std::move(out)));
}

template <typename Op> Value Unary(const ArrayRef &cls, const Array &a, Op op) {
	auto out = std::make_shared<Array>();
	out->data.resize(a.data.size());
	ForRange(a.data.size(), [&](size_t f, size_t l) {
		for (size_t i = f; i < l; ++i)
			out->data[i] = op(a.data[i]);
	});
	return cls.Wrap(std::move(out));
}

/// Somme compensée (Kahan-Neumaier) : précise même sur des millions de valeurs.
double Sum(const std::vector<double> &v) {
	double s = 0, c = 0;
	for (double x : v) {
		const double t = s + x;
		c += std::fabs(s) >= std::fabs(x) ? (s - t) + x : (x - t) + s;
		s = t;
	}
	return s + c;
}

Result<size_t, std::string> Count(double n) {
	if (!(n >= 0) || n > double(kMaxElements))
		return Err(std::format("taille invalide : {}", n));
	return Ok(static_cast<size_t>(n));
}

} // namespace

void RegisterArray(Registrar &vm) {
	vm.RegisterNativeModule("array", [](script::Interpreter &) {
		auto cls = std::make_shared<ArrayClass>("Array");
		const auto ref = std::make_shared<const ArrayRef>(cls->Ref());
		auto make = [ref](std::vector<double> data) {
			auto a = std::make_shared<Array>();
			a->data = std::move(data);
			return ref->Wrap(std::move(a));
		};
		auto index = [](const Array &a, double i) -> Result<size_t, std::string> {
			const double n = static_cast<double>(a.data.size());
			const double k = i < 0 ? n + i : i;
			if (!(k >= 0 && k < n))
				return Err(std::format("index {} hors du tableau ({} éléments)", i, a.data.size()));
			return Ok(static_cast<size_t>(k));
		};
		cls->Method("len", [](Array &a) { return static_cast<double>(a.data.size()); })
			.Method("get", [index](Array &a, double i) -> Result<Value, std::string> {
				auto k = index(a, i);
				if (!k)
					return Err(k.Error());
				return Ok(Value(a.data[k.Value()]));
			})
			.Method("set", [index](Array &a, double i, double v) -> Result<Value, std::string> {
				auto k = index(a, i);
				if (!k)
					return Err(k.Error());
				a.data[k.Value()] = v;
				return Ok(Value());
			})
			.Method("to_list", [](Array &a) {
				List l;
				l.reserve(a.data.size());
				for (double x : a.data)
					l.emplace_back(x);
				return Value(std::move(l));
			})
			.Method("copy", [make](Array &a) { return make(a.data); })
			.Method("fill", [](Array &a, double v) { std::ranges::fill(a.data, v); })
			.Method("push", [](Array &a, double v) { a.data.push_back(v); })
			// Réductions.
			.Method("sum", [](Array &a) { return Sum(a.data); })
			.Method("mean", [](Array &a) { return a.data.empty() ? 0.0 : Sum(a.data) / static_cast<double>(a.data.size()); })
			.Method("min", [](Array &a) { return a.data.empty() ? 0.0 : *std::ranges::min_element(a.data); })
			.Method("max", [](Array &a) { return a.data.empty() ? 0.0 : *std::ranges::max_element(a.data); })
			.Method("argmin", [](Array &a) { return a.data.empty() ? -1.0 : static_cast<double>(std::ranges::min_element(a.data) - a.data.begin()); })
			.Method("argmax", [](Array &a) { return a.data.empty() ? -1.0 : static_cast<double>(std::ranges::max_element(a.data) - a.data.begin()); })
			.Method("std", [](Array &a) {
				if (a.data.size() < 2)
					return 0.0;
				const double m = Sum(a.data) / static_cast<double>(a.data.size());
				double s = 0;
				for (double x : a.data)
					s += (x - m) * (x - m);
				return std::sqrt(s / static_cast<double>(a.data.size()));
			})
			.Method("dot", [ref](Array &a, Value b) -> Result<Value, std::string> {
				const Array *o = ref->Of(b);
				if (!o || o->data.size() != a.data.size())
					return Err(std::string("dot : tableau de même taille attendu"));
				return Ok(Value(std::transform_reduce(a.data.begin(), a.data.end(), o->data.begin(), 0.0)));
			})
			// Opérations élément par élément (tableau ou nombre) → nouveau tableau.
			.Method("add", [ref](Array &a, Value b) { return Binary(*ref, a, b, [](double x, double y) { return x + y; }); })
			.Method("sub", [ref](Array &a, Value b) { return Binary(*ref, a, b, [](double x, double y) { return x - y; }); })
			.Method("mul", [ref](Array &a, Value b) { return Binary(*ref, a, b, [](double x, double y) { return x * y; }); })
			.Method("div", [ref](Array &a, Value b) { return Binary(*ref, a, b, [](double x, double y) { return x / y; }); })
			.Method("pow", [ref](Array &a, Value b) { return Binary(*ref, a, b, [](double x, double y) { return std::pow(x, y); }); })
			.Method("gt", [ref](Array &a, Value b) { return Binary(*ref, a, b, [](double x, double y) { return x > y ? 1.0 : 0.0; }); })
			.Method("lt", [ref](Array &a, Value b) { return Binary(*ref, a, b, [](double x, double y) { return x < y ? 1.0 : 0.0; }); })
			.Method("sqrt", [ref](Array &a) { return Unary(*ref, a, [](double x) { return std::sqrt(x); }); })
			.Method("abs", [ref](Array &a) { return Unary(*ref, a, [](double x) { return std::fabs(x); }); })
			.Method("exp", [ref](Array &a) { return Unary(*ref, a, [](double x) { return std::exp(x); }); })
			.Method("log", [ref](Array &a) { return Unary(*ref, a, [](double x) { return std::log(x); }); })
			.Method("sin", [ref](Array &a) { return Unary(*ref, a, [](double x) { return std::sin(x); }); })
			.Method("cos", [ref](Array &a) { return Unary(*ref, a, [](double x) { return std::cos(x); }); })
			.Method("floor", [ref](Array &a) { return Unary(*ref, a, [](double x) { return std::floor(x); }); })
			.Method("clamp", [ref](Array &a, double lo, double hi) { return Unary(*ref, a, [lo, hi](double x) { return std::clamp(x, std::min(lo, hi), std::max(lo, hi)); }); })
			.Method("scale", [](Array &a, double k) { // en place
				ForRange(a.data.size(), [&](size_t f, size_t l) {
					for (size_t i = f; i < l; ++i)
						a.data[i] *= k;
				});
			})
			// Réorganisations.
			.Method("sorted", [make](Array &a) {
				std::vector<double> d = a.data;
				std::ranges::sort(d);
				return make(std::move(d));
			})
			.Method("reversed", [make](Array &a) { return make(std::vector<double>(a.data.rbegin(), a.data.rend())); })
			.Method("cumsum", [make](Array &a) {
				std::vector<double> d(a.data.size());
				std::partial_sum(a.data.begin(), a.data.end(), d.begin());
				return make(std::move(d));
			})
			.Method("slice", [make](Array &a, double from, std::optional<double> to) {
				const auto n = static_cast<double>(a.data.size());
				auto norm = [n](double i) { return static_cast<size_t>(std::clamp(i < 0 ? n + i : i, 0.0, n)); };
				const size_t f = norm(from), l = norm(to.value_or(n));
				return make(f < l ? std::vector<double>(a.data.begin() + static_cast<std::ptrdiff_t>(f), a.data.begin() + static_cast<std::ptrdiff_t>(l))
								  : std::vector<double>{});
			})
			.Method("concat", [ref, make](Array &a, Value b) -> Result<Value, std::string> {
				const Array *o = ref->Of(b);
				if (!o)
					return Err(std::string("concat : tableau attendu"));
				std::vector<double> d = a.data;
				d.insert(d.end(), o->data.begin(), o->data.end());
				return Ok(make(std::move(d)));
			})
			// a.map(fn) : fonction du script appliquée à chaque élément (souplesse, pas vitesse).
			.RawMethod("map", [make](Array &a, Args args, script::Interpreter &interp) -> R {
				const Value &fn = Arg(args, 0);
				if (!fn.IsCallable())
					return Err(std::string("map(fn) : fonction attendue"));
				std::vector<double> d(a.data.size());
				for (size_t i = 0; i < a.data.size(); ++i) {
					const Value x[] = {Value(a.data[i])};
					auto r = interp.Call(fn, x);
					if (!r)
						return Err(r.Error().message);
					d[i] = r.Value().AsNumber();
				}
				return Ok(make(std::move(d)));
			})
			.Method("to_string", [](Array &a) {
				std::string s = "array[";
				for (size_t i = 0; i < a.data.size() && i < 8; ++i)
					s += (i ? ", " : "") + Value(a.data[i]).ToString();
				return s + (a.data.size() > 8 ? std::format(", … ({} éléments)]", a.data.size()) : std::string("]"));
			});

		return Table("array")
			.Fn("zeros", [make](double n) -> Result<Value, std::string> {
				auto k = Count(n);
				if (!k)
					return Err(k.Error());
				return Ok(make(std::vector<double>(k.Value(), 0.0)));
			})
			.Fn("full", [make](double n, double v) -> Result<Value, std::string> {
				auto k = Count(n);
				if (!k)
					return Err(k.Error());
				return Ok(make(std::vector<double>(k.Value(), v)));
			})
			.Fn("from", [make](Value list) -> Result<Value, std::string> {
				const List *l = list.AsList();
				if (!l)
					return Err(std::string("from(liste) : liste attendue"));
				std::vector<double> d;
				d.reserve(l->size());
				for (const Value &v : *l)
					d.push_back(v.AsNumber());
				return Ok(make(std::move(d)));
			})
			// array.range(fin) / range(début, fin [, pas]).
			.Fn("range", [make](double a, std::optional<double> b, std::optional<double> step) -> Result<Value, std::string> {
				const double from = b ? a : 0.0, to = b ? *b : a, st = step.value_or(1.0);
				if (st == 0)
					return Err(std::string("range : pas nul"));
				const double n = std::ceil((to - from) / st);
				auto k = Count(std::max(0.0, n));
				if (!k)
					return Err(k.Error());
				std::vector<double> d(k.Value());
				for (size_t i = 0; i < d.size(); ++i)
					d[i] = from + st * static_cast<double>(i);
				return Ok(make(std::move(d)));
			})
			.Fn("linspace", [make](double a, double b, double n) -> Result<Value, std::string> {
				auto k = Count(n);
				if (!k)
					return Err(k.Error());
				std::vector<double> d(k.Value());
				for (size_t i = 0; i < d.size(); ++i)
					d[i] = d.size() == 1 ? a : a + (b - a) * static_cast<double>(i) / static_cast<double>(d.size() - 1);
				return Ok(make(std::move(d)));
			})
			.Fn("random", [make](double n, std::optional<double> seed) -> Result<Value, std::string> {
				auto k = Count(n);
				if (!k)
					return Err(k.Error());
				std::mt19937_64 rng(seed ? static_cast<uint64_t>(*seed) : std::random_device{}());
				std::uniform_real_distribution<double> dist(0.0, 1.0);
				std::vector<double> d(k.Value());
				for (double &x : d)
					x = dist(rng);
				return Ok(make(std::move(d)));
			})
			.Fn("is_array", [ref](Value v) { return ref->Of(v) != nullptr; })
			.Set("Array", Value(cls->Class()))
			.Build();
	});
}

} // namespace stdlib
