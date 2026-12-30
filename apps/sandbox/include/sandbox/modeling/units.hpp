#pragma once
/**
 * @file units.hpp
 * @brief Quantités dimensionnelles du sandbox : longueurs, angles, surfaces et volumes.
 *
 * Une `Quantity` stocke toujours sa valeur canonique en unités SI (mètre, radian, m², m³) en
 * `double` ; l'affichage (`UnitSettings`) ne fait que convertir et arrondir au dernier moment.
 * Le parseur d'expressions vit dans `parametric/parameter.hpp` (`ParseQuantity` en est le
 * point d'entrée pour une valeur isolée) : les nombres nus sont interprétés dans l'unité
 * d'affichage courante, tandis qu'une valeur suffixée (`120cm`, `5 pieds`, `45°`) impose sa
 * dimension.
 */
#include <cstdint>

#include <core/core.hpp>

namespace modeling {

enum class MeasureKind : uint8_t { Scalar, Length, Angle, Area, Volume };

/// « sans dimension », « longueur », « angle », « surface », « volume ».
[[nodiscard]] const char *MeasureKindName(MeasureKind kind) noexcept;

struct Quantity {
	double si = 0.0; ///< mètre, radian, m², m³ ou scalaire
	MeasureKind kind = MeasureKind::Scalar;

	[[nodiscard]] static constexpr Quantity Scalars(double value) noexcept { return {value, MeasureKind::Scalar}; }
	[[nodiscard]] static constexpr Quantity Meters(double meters) noexcept { return {meters, MeasureKind::Length}; }
	[[nodiscard]] static constexpr Quantity Radians(double radians) noexcept { return {radians, MeasureKind::Angle}; }
	[[nodiscard]] static constexpr Quantity SquareMeters(double area) noexcept { return {area, MeasureKind::Area}; }
	[[nodiscard]] static constexpr Quantity CubicMeters(double volume) noexcept { return {volume, MeasureKind::Volume}; }
	[[nodiscard]] constexpr bool operator==(const Quantity &) const = default;
};

enum class LengthUnit : uint8_t { Micrometer, Millimeter, Centimeter, Meter, Inch, Foot };
enum class AngleUnit : uint8_t { Degree, Radian };

struct UnitSettings {
	LengthUnit length = LengthUnit::Millimeter; ///< affichage seulement ; le document reste en mètres
	AngleUnit angle = AngleUnit::Degree;
	int decimals = 2;
	[[nodiscard]] constexpr bool operator==(const UnitSettings &) const = default;
};

/// Facteur d'une unité de longueur vers le mètre (1 in = 0,0254 m exactement).
[[nodiscard]] double LengthFactor(LengthUnit unit) noexcept;
[[nodiscard]] double ToMeters(LengthUnit unit, double value) noexcept;
[[nodiscard]] double FromMeters(LengthUnit unit, double meters) noexcept;
[[nodiscard]] StringView UnitSymbol(LengthUnit unit) noexcept;

/// Facteur d'une unité d'angle vers le radian (1° = π/180 rad).
[[nodiscard]] double AngleFactor(AngleUnit unit) noexcept;
[[nodiscard]] StringView AngleSymbol(AngleUnit unit) noexcept;

/// Valeur isolée : « 100 mm », « 2,5 m », « 5 pieds », « 5' 3" », « 45° », « 120mm + 3cm »…
/// Un nombre nu prend l'unité d'affichage de `units` (mm par défaut, degrés pour un angle).
[[nodiscard]] Result<Quantity, String> ParseQuantity(std::string_view text, MeasureKind expected,
													 const UnitSettings &units = {});

/// Formate avec l'unité d'affichage et le nombre de décimales de `units` (« 100,00 mm », « 45,00° »).
[[nodiscard]] String FormatQuantity(const Quantity &q, const UnitSettings &units = {});
[[nodiscard]] String FormatMeasurement(double value, MeasureKind kind, const UnitSettings &units = {});

} // namespace modeling
