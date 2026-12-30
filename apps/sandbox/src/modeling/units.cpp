// Définitions de modeling/units.hpp
#include "sandbox/modeling/units.hpp"

#include "sandbox/phrase.hpp"

#include <cmath>
#include <numbers>

namespace modeling {

const char *MeasureKindName(MeasureKind kind) noexcept {
	switch (kind) {
	case MeasureKind::Scalar: return "sandbox.msg.dimensionless";
	case MeasureKind::Length: return "sandbox.msg.length.2";
	case MeasureKind::Angle: return "sandbox.msg.angle.2";
	case MeasureKind::Area: return "sandbox.msg.area";
	case MeasureKind::Volume: return "sandbox.msg.volume";
	}
	return "";
}

double LengthFactor(LengthUnit unit) noexcept {
	switch (unit) {
	case LengthUnit::Micrometer: return 1e-6;
	case LengthUnit::Millimeter: return 1e-3;
	case LengthUnit::Centimeter: return 1e-2;
	case LengthUnit::Meter: return 1.0;
	case LengthUnit::Inch: return 0.0254;
	case LengthUnit::Foot: return 0.3048;
	}
	return 1.0;
}

double ToMeters(LengthUnit unit, double value) noexcept { return value * LengthFactor(unit); }
double FromMeters(LengthUnit unit, double meters) noexcept { return meters / LengthFactor(unit); }

StringView UnitSymbol(LengthUnit unit) noexcept {
	switch (unit) {
	case LengthUnit::Micrometer: return "µm";
	case LengthUnit::Millimeter: return "mm";
	case LengthUnit::Centimeter: return "cm";
	case LengthUnit::Meter: return "m";
	case LengthUnit::Inch: return "in";
	case LengthUnit::Foot: return "ft";
	}
	return "";
}

double AngleFactor(AngleUnit unit) noexcept {
	switch (unit) {
	case AngleUnit::Degree: return std::numbers::pi / 180.0;
	case AngleUnit::Radian: return 1.0;
	}
	return 1.0;
}

StringView AngleSymbol(AngleUnit unit) noexcept {
	switch (unit) {
	case AngleUnit::Degree: return "°";
	case AngleUnit::Radian: return "rad";
	}
	return "";
}

namespace {

String Number(double value, int decimals) {
	const int digits = decimals < 0 ? 0 : decimals;
	const double threshold = 0.5 * std::pow(10.0, -static_cast<double>(digits));
	if (std::fabs(value) < threshold)
		value = 0.0; // jamais « -0,00 »
	return String::Format("{:.{}f}", value, digits).Replace('.', ',');
}

} // namespace

String FormatQuantity(const Quantity &q, const UnitSettings &units) {
	const int digits = units.decimals < 0 ? 0 : units.decimals;
	switch (q.kind) {
	case MeasureKind::Scalar:
		return Number(q.si, digits);
	case MeasureKind::Length:
		return String::Format("{} {}", Number(FromMeters(units.length, q.si), digits), UnitSymbol(units.length));
	case MeasureKind::Angle:
		if (units.angle == AngleUnit::Degree)
			return String::Format("{}°", Number(q.si / AngleFactor(AngleUnit::Degree), digits));
		return String::Format("{} rad", Number(q.si, digits));
	case MeasureKind::Area: {
		const double factor = LengthFactor(units.length) * LengthFactor(units.length);
		return String::Format("{} {}²", Number(q.si / factor, digits), UnitSymbol(units.length));
	}
	case MeasureKind::Volume: {
		const double factor = LengthFactor(units.length) * LengthFactor(units.length) * LengthFactor(units.length);
		return String::Format("{} {}³", Number(q.si / factor, digits), UnitSymbol(units.length));
	}
	}
	return {};
}

String FormatMeasurement(double value, MeasureKind kind, const UnitSettings &units) {
	return FormatQuantity(Quantity{value, kind}, units);
}

} // namespace modeling
