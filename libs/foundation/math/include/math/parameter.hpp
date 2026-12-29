#pragma once
/**
 * @file parameter.hpp
 * @brief Réglage numérique : valeur par défaut, bornes, pas, décimales et unité, réunis en une
 *        constante. Un réglage incohérent (défaut hors des bornes, pas nul) ne compile pas.
 *
 * @code
 * inline constexpr math::F32Parameter kRadius{0.06f, 0.005f, 0.5f, 0.005f, 3, " m"};
 * float radius = kRadius.value;
 * radius = kRadius.Clamp(read);      // hors bornes ou illisible : ramené
 * ui::Slider(kRadius).Bind(radius);  // bornes, pas et unité suivent
 * @endcode
 */
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "math.hpp"
#include "range.hpp"

namespace math {

/// Jamais définie : l'appeler pendant la compilation l'arrête, avec ce nom dans le message.
void InvalidParameter();

template <typename T>
struct Parameter {
	T value{}; ///< valeur par défaut
	T min{}, max{};
	T step{}; ///< écart entre deux valeurs proposées ; les valeurs proposées passent par `value`
	int decimals = std::is_floating_point_v<T> ? 2 : 0; ///< affichage
	std::string_view suffix{};							///< unité affichée (« ° », « m »)

	constexpr Parameter() = default;
	consteval Parameter(T byDefault, T least, T most, T by, int digits = std::is_floating_point_v<T> ? 2 : 0, std::string_view unit = {})
		: value(byDefault), min(least), max(most), step(by), decimals(digits), suffix(unit) {
		if (!(least < most) || !(least <= byDefault && byDefault <= most) || !(by > T(0)) || !(by <= most - least) || digits < 0 || digits > 6)
			InvalidParameter();
	}

	[[nodiscard]] constexpr NumericRange<T> Range() const noexcept { return {min, max}; }
	/// Ramène `v` dans les bornes ; une valeur illisible (NaN, infini) devient celle par défaut.
	[[nodiscard]] constexpr T Clamp(T v) const noexcept {
		if constexpr (std::is_floating_point_v<T>)
			if (!(v - v == T(0)))
				return value;
		return math::Clamp(v, min, max);
	}
	/// Valeur proposée la plus proche de `v` : la valeur par défaut, plus ou moins un nombre entier de pas.
	[[nodiscard]] constexpr T Snap(T v) const noexcept {
		if (!(step > T(0)))
			return Clamp(v);
		const double count = (double(Clamp(v)) - double(value)) / double(step);
		return math::Clamp(T(double(value) + double(int64_t(count + (count < 0. ? -0.5 : 0.5))) * double(step)), min, max);
	}
	/// `v` ne se distingue pas de la valeur par défaut.
	[[nodiscard]] constexpr bool IsDefault(T v) const noexcept {
		const double gap = double(v) - double(value);
		return (gap < 0. ? -gap : gap) < double(step) * 0.05;
	}

	/// Même réglage, avec un défaut ou un maximum connu seulement pendant l'exécution.
	[[nodiscard]] constexpr Parameter WithDefault(T v) const noexcept {
		Parameter p = *this;
		p.value = Clamp(v);
		return p;
	}
	[[nodiscard]] constexpr Parameter WithMax(T most) const noexcept {
		Parameter p = *this;
		p.max = most > min ? most : min;
		p.value = math::Clamp(value, p.min, p.max);
		return p;
	}
	/// Réglage entier présenté par un curseur ou un champ à virgule.
	[[nodiscard]] constexpr Parameter<float> Float() const noexcept {
		Parameter<float> p;
		p.value = float(value), p.min = float(min), p.max = float(max), p.step = float(step);
		p.decimals = decimals, p.suffix = suffix;
		return p;
	}
};

using F32Parameter = Parameter<float>;
using F64Parameter = Parameter<double>;
using I32Parameter = Parameter<int32_t>;
using I64Parameter = Parameter<int64_t>;
using U32Parameter = Parameter<uint32_t>;
using U64Parameter = Parameter<uint64_t>;

} // namespace math
