// Définitions de modeling/parametric/parameter.hpp : évaluateur d'expressions à unités et
// table de paramètres (ParseQuantity de units.hpp est le point d'entrée d'une valeur isolée).
#include "sandbox/modeling/parametric/parameter.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <numbers>
#include <string>

namespace modeling::parametric {

namespace {

enum class Tok : uint8_t {
	End, Number, Ident, Plus, Minus, Star, Slash, Caret, LParen, RParen, Degree, Foot, Inch,
};

struct Token {
	Tok kind = Tok::End;
	std::string text;
	double number = 0.0;
	size_t pos = 0;
};

bool IsIdentStart(unsigned char c) noexcept { return std::isalpha(c) != 0 || c == '_' || c >= 0x80; }
bool IsIdentContinue(unsigned char c) noexcept { return std::isalnum(c) != 0 || c == '_' || c >= 0x80; }

std::string LowerAscii(std::string_view text) {
	std::string out;
	out.reserve(text.size());
	for (const char c : text)
		out.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
	return out;
}

struct LexResult {
	bool ok = false;
	std::vector<Token> tokens;
	String error;
};

LexResult Lex(std::string_view text) {
	LexResult out;
	auto fail = [&](size_t at, std::string_view message) {
		out.ok = false;
		out.error = sandbox::Phrase("sandbox.msg.position", at + 1, message);
		return out;
	};
	size_t i = 0;
	while (i < text.size()) {
		const unsigned char c = static_cast<unsigned char>(text[i]);
		if (std::isspace(c) != 0) {
			++i;
			continue;
		}
		const size_t start = i;
		// Symboles UTF-8 usuels en cotation : degré, prime (pieds), double prime (pouces).
		if (text.substr(i, 2) == "\xC2\xB0") {
			Token t;
			t.kind = Tok::Degree;
			t.pos = start;
			out.tokens.push_back(std::move(t));
			i += 2;
			continue;
		}
		if (text.substr(i, 3) == "\xE2\x80\xB2") {
			Token t;
			t.kind = Tok::Foot;
			t.pos = start;
			out.tokens.push_back(std::move(t));
			i += 3;
			continue;
		}
		if (text.substr(i, 3) == "\xE2\x80\xB3") {
			Token t;
			t.kind = Tok::Inch;
			t.pos = start;
			out.tokens.push_back(std::move(t));
			i += 3;
			continue;
		}
		if (std::isdigit(c) != 0 ||
			(c == '.' && i + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[i + 1])) != 0)) {
			std::string buffer;
			bool seenDot = false;
			while (i < text.size()) {
				const unsigned char d = static_cast<unsigned char>(text[i]);
				if (std::isdigit(d) != 0) {
					buffer.push_back(static_cast<char>(d));
					++i;
				} else if ((d == '.' || d == ',') && !seenDot) {
					if (d == ',' && (i + 1 >= text.size() || std::isdigit(static_cast<unsigned char>(text[i + 1])) == 0))
						break;
					buffer.push_back('.');
					seenDot = true;
					++i;
				} else {
					break;
				}
			}
			if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
				size_t j = i + 1;
				if (j < text.size() && (text[j] == '+' || text[j] == '-'))
					++j;
				if (j < text.size() && std::isdigit(static_cast<unsigned char>(text[j])) != 0) {
					buffer.push_back('e');
					++i;
					if (text[i] == '+' || text[i] == '-') {
						buffer.push_back(text[i]);
						++i;
					}
					while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) != 0) {
						buffer.push_back(text[i]);
						++i;
					}
				}
			}
			double value = 0.0;
			const auto [ptr, ec] =
				std::from_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::general);
			if (ec != std::errc{} || ptr != buffer.data() + buffer.size())
				return fail(start, "sandbox.msg.invalid.number");
			Token t;
			t.kind = Tok::Number;
			t.number = value;
			t.pos = start;
			out.tokens.push_back(std::move(t));
			continue;
		}
		if (IsIdentStart(c)) {
			size_t end = i + 1;
			while (end < text.size() && IsIdentContinue(static_cast<unsigned char>(text[end])))
				++end;
			Token t;
			t.kind = Tok::Ident;
			t.text = std::string(text.substr(i, end - i));
			t.pos = start;
			out.tokens.push_back(std::move(t));
			i = end;
			continue;
		}
		Tok kind = Tok::End;
		switch (text[i]) {
		case '+': kind = Tok::Plus; break;
		case '-': kind = Tok::Minus; break;
		case '*': kind = Tok::Star; break;
		case '/': kind = Tok::Slash; break;
		case '^': kind = Tok::Caret; break;
		case '(': kind = Tok::LParen; break;
		case ')': kind = Tok::RParen; break;
		case '\'': kind = Tok::Foot; break;
		case '"': kind = Tok::Inch; break;
		default: return fail(start, "sandbox.msg.unexpected.character");
		}
		Token t;
		t.kind = kind;
		t.pos = start;
		out.tokens.push_back(std::move(t));
		++i;
	}
	Token end;
	end.kind = Tok::End;
	end.pos = text.size();
	out.tokens.push_back(std::move(end));
	out.ok = true;
	return out;
}

/// Valeur d'une unité explicite dans le texte (« cm » → 0,01 m, « ° » → π/180 rad, « m² »…).
Option<Quantity> UnitByName(std::string_view raw) {
	const std::string name = LowerAscii(raw);
	const auto length = [](LengthUnit unit) { return Some(Quantity{LengthFactor(unit), MeasureKind::Length}); };
	const auto area = [](LengthUnit unit) {
		const double f = LengthFactor(unit);
		return Some(Quantity{f * f, MeasureKind::Area});
	};
	const auto volume = [](LengthUnit unit) {
		const double f = LengthFactor(unit);
		return Some(Quantity{f * f * f, MeasureKind::Volume});
	};
	if (name == "um" || name == "µm" || name == "micron" || name == "microns" || name == "micrometre" ||
		name == "micrometres" || name == "micromètre" || name == "micromètres")
		return length(LengthUnit::Micrometer);
	if (name == "mm" || name == "millimetre" || name == "millimetres" || name == "millimètre" || name == "millimètres")
		return length(LengthUnit::Millimeter);
	if (name == "cm" || name == "centimetre" || name == "centimetres" || name == "centimètre" ||
		name == "centimètres")
		return length(LengthUnit::Centimeter);
	if (name == "m" || name == "metre" || name == "metres" || name == "mètre" || name == "mètres")
		return length(LengthUnit::Meter);
	if (name == "in" || name == "inch" || name == "inches" || name == "pouce" || name == "pouces" || name == "po")
		return length(LengthUnit::Inch);
	if (name == "ft" || name == "foot" || name == "feet" || name == "pied" || name == "pieds")
		return length(LengthUnit::Foot);
	if (name == "deg" || name == "degree" || name == "degrees" || name == "degré" || name == "degrés")
		return Some(Quantity{AngleFactor(AngleUnit::Degree), MeasureKind::Angle});
	if (name == "rad" || name == "radian" || name == "radians")
		return Some(Quantity{1.0, MeasureKind::Angle});
	if (name == "mm2" || name == "mm²") return area(LengthUnit::Millimeter);
	if (name == "cm2" || name == "cm²") return area(LengthUnit::Centimeter);
	if (name == "m2" || name == "m²") return area(LengthUnit::Meter);
	if (name == "in2" || name == "in²") return area(LengthUnit::Inch);
	if (name == "ft2" || name == "ft²") return area(LengthUnit::Foot);
	if (name == "mm3" || name == "mm³") return volume(LengthUnit::Millimeter);
	if (name == "cm3" || name == "cm³") return volume(LengthUnit::Centimeter);
	if (name == "m3" || name == "m³") return volume(LengthUnit::Meter);
	if (name == "in3" || name == "in³") return volume(LengthUnit::Inch);
	if (name == "ft3" || name == "ft³") return volume(LengthUnit::Foot);
	return NONE;
}

bool IsInchUnit(const Token &token) {
	if (token.kind == Tok::Inch)
		return true;
	if (token.kind != Tok::Ident)
		return false;
	const Option<Quantity> unit = UnitByName(token.text);
	return unit && unit->kind == MeasureKind::Length && std::fabs(unit->si - LengthFactor(LengthUnit::Inch)) < 1e-12;
}

Option<MeasureKind> ProductKind(MeasureKind a, MeasureKind b) noexcept {
	if (a == MeasureKind::Scalar)
		return Some(b);
	if (b == MeasureKind::Scalar)
		return Some(a);
	if (a == MeasureKind::Length && b == MeasureKind::Length)
		return Some(MeasureKind::Area);
	if ((a == MeasureKind::Length && b == MeasureKind::Area) || (a == MeasureKind::Area && b == MeasureKind::Length))
		return Some(MeasureKind::Volume);
	return NONE;
}

Option<MeasureKind> QuotientKind(MeasureKind a, MeasureKind b) noexcept {
	if (b == MeasureKind::Scalar)
		return Some(a);
	if (a == b)
		return Some(MeasureKind::Scalar);
	if (a == MeasureKind::Scalar)
		return NONE;
	if (a == MeasureKind::Area && b == MeasureKind::Length)
		return Some(MeasureKind::Length);
	if (a == MeasureKind::Volume && b == MeasureKind::Length)
		return Some(MeasureKind::Area);
	if (a == MeasureKind::Volume && b == MeasureKind::Area)
		return Some(MeasureKind::Length);
	return NONE;
}

Quantity Scale(Quantity value, double factor) noexcept {
	value.si *= factor;
	return value;
}

class Parser {
public:
	Parser(std::vector<Token> tokens, ParameterLookup resolve)
		: m_tokens(std::move(tokens)), m_resolve(std::move(resolve)) {}

	Result<Quantity, String> Parse() {
		Result<Quantity, String> result = ParseAdditive();
		if (result.IsError())
			return result;
		if (Peek().kind != Tok::End)
			return Err(Unexpected("sandbox.msg.unexpected.symbol.after.the.expression"));
		if (!std::isfinite(result.Value().si))
			return Err(Unexpected("sandbox.msg.the.result.is.not.finite"));
		return result;
	}

	/// Vrai si l'expression ne contient ni unité explicite ni paramètre : un scalaire issu d'un
	/// tel calcul peut être interprété dans l'unité d'affichage (`2 + 3` → 5 mm), alors qu'un
	/// rapport de longueurs (`largeur / largeur`) reste une erreur de dimension.
	[[nodiscard]] bool PureUnitless() const noexcept { return !m_usedParameter && !m_usedUnit; }

private:
	const Token &Peek(size_t ahead = 0) const noexcept {
		const size_t index = std::min(m_pos + ahead, m_tokens.size() - 1);
		return m_tokens[index];
	}
	const Token &Advance() noexcept {
		const Token &t = Peek();
		if (m_pos + 1 < m_tokens.size())
			++m_pos;
		return t;
	}
	bool Match(Tok kind) noexcept {
		if (Peek().kind != kind)
			return false;
		Advance();
		return true;
	}
	String Unexpected(std::string_view message) const {
		return sandbox::Phrase("sandbox.msg.position", Peek().pos + 1, message);
	}

	Result<Quantity, String> ParseAdditive() {
		Result<Quantity, String> left = ParseMultiplicative();
		if (left.IsError())
			return left;
		Quantity value = left.Value();
		while (Peek().kind == Tok::Plus || Peek().kind == Tok::Minus) {
			const Tok op = Advance().kind;
			Result<Quantity, String> right = ParseMultiplicative();
			if (right.IsError())
				return right;
			const Quantity &rhs = right.Value();
			if (rhs.kind != value.kind)
				return Err(Unexpected(sandbox::Phrase("sandbox.msg.incompatible.dimensions.and", MeasureKindName(value.kind),
													MeasureKindName(rhs.kind))));
			value.si = op == Tok::Plus ? value.si + rhs.si : value.si - rhs.si;
		}
		return Ok(value);
	}

	Result<Quantity, String> ParseMultiplicative() {
		Result<Quantity, String> left = ParseUnary();
		if (left.IsError())
			return left;
		Quantity value = left.Value();
		while (Peek().kind == Tok::Star || Peek().kind == Tok::Slash) {
			const Tok op = Advance().kind;
			Result<Quantity, String> right = ParseUnary();
			if (right.IsError())
				return right;
			const Quantity &rhs = right.Value();
			if (op == Tok::Star) {
				const Option<MeasureKind> kind = ProductKind(value.kind, rhs.kind);
				if (!kind)
					return Err(Unexpected(sandbox::Phrase("sandbox.msg.incompatible.product", MeasureKindName(value.kind),
														MeasureKindName(rhs.kind))));
				value = Quantity{value.si * rhs.si, *kind};
			} else {
				if (rhs.si == 0.0)
					return Err(Unexpected("sandbox.msg.division.by.zero"));
				const Option<MeasureKind> kind = QuotientKind(value.kind, rhs.kind);
				if (!kind)
					return Err(Unexpected(sandbox::Phrase("sandbox.msg.incompatible.quotient", MeasureKindName(value.kind),
														MeasureKindName(rhs.kind))));
				value = Quantity{value.si / rhs.si, *kind};
			}
		}
		return Ok(value);
	}

	Result<Quantity, String> ParseUnary() {
		if (Match(Tok::Plus))
			return ParseUnary();
		if (Match(Tok::Minus)) {
			Result<Quantity, String> inner = ParseUnary();
			if (inner.IsError())
				return inner;
			return Ok(Scale(inner.Value(), -1.0));
		}
		return ParsePower();
	}

	Result<Quantity, String> ParsePower() {
		Result<Quantity, String> base = ParsePrimary();
		if (base.IsError())
			return base;
		if (!Match(Tok::Caret))
			return base;
		Result<Quantity, String> exponent = ParseUnary(); // ^ est associatif à droite
		if (exponent.IsError())
			return exponent;
		const Quantity &e = exponent.Value();
		if (e.kind != MeasureKind::Scalar)
			return Err(Unexpected("sandbox.msg.a.dimensionless.exponent.is.expected"));
		Quantity value = base.Value();
		if (value.kind == MeasureKind::Scalar) {
			value.si = std::pow(value.si, e.si);
			if (!std::isfinite(value.si))
				return Err(Unexpected("sandbox.msg.the.result.is.not.finite"));
			return Ok(value);
		}
		const double rounded = std::round(e.si);
		if (std::fabs(e.si - rounded) > 1e-9)
			return Err(Unexpected("sandbox.msg.an.integer.exponent.is.expected.for.a.quantity"));
		const int power = static_cast<int>(rounded);
		if (power == 1)
			return Ok(value);
		if (value.kind == MeasureKind::Length && power == 2)
			return Ok(Quantity{value.si * value.si, MeasureKind::Area});
		if (value.kind == MeasureKind::Length && power == 3)
			return Ok(Quantity{value.si * value.si * value.si, MeasureKind::Volume});
		if (value.kind == MeasureKind::Length && power == 0)
			return Ok(Quantity::Scalars(1.0));
		return Err(Unexpected("sandbox.msg.power.not.supported.for.this.dimension"));
	}

	Result<Quantity, String> ParsePrimary() {
		const Token &token = Peek();
		if (token.kind == Tok::Number)
			return ParseNumber();
		if (token.kind == Tok::LParen) {
			Advance();
			Result<Quantity, String> inner = ParseAdditive();
			if (inner.IsError())
				return inner;
			if (!Match(Tok::RParen))
				return Err(Unexpected("sandbox.msg.closing.parenthesis.expected"));
			return inner;
		}
		if (token.kind == Tok::Ident) {
			Token name = Advance();
			if (Match(Tok::LParen)) {
				Result<Quantity, String> argument = ParseAdditive();
				if (argument.IsError())
					return argument;
				if (!Match(Tok::RParen))
					return Err(Unexpected("sandbox.msg.closing.parenthesis.expected"));
				return ApplyFunction(name, argument.Value());
			}
			if (m_resolve) {
				if (Option<Quantity> value = m_resolve(name.text)) {
					m_usedParameter = true;
					return Ok(value.Unwrap());
				}
			}
			return Err(Unexpected(sandbox::Phrase("sandbox.msg.unknown.parameter", name.text)));
		}
		return Err(Unexpected("sandbox.msg.a.number.a.parameter.or.a.parenthesis.is"));
	}

	Result<Quantity, String> ParseNumber() {
		const Token number = Advance();
		Quantity value = Quantity::Scalars(number.number);
		bool isFoot = false;
		const Token &next = Peek();
		if (next.kind == Tok::Degree || next.kind == Tok::Foot || next.kind == Tok::Inch || next.kind == Tok::Ident) {
			Option<Quantity> unit;
			if (next.kind == Tok::Degree) {
				Advance();
				unit = Some(Quantity{AngleFactor(AngleUnit::Degree), MeasureKind::Angle});
			} else if (next.kind == Tok::Foot) {
				Advance();
				unit = Some(Quantity{LengthFactor(LengthUnit::Foot), MeasureKind::Length});
			} else if (next.kind == Tok::Inch) {
				Advance();
				unit = Some(Quantity{LengthFactor(LengthUnit::Inch), MeasureKind::Length});
			} else {
				unit = UnitByName(next.text);
				if (unit)
					Advance();
			}
			if (unit) {
				value = Quantity{number.number * unit->si, unit->kind};
				m_usedUnit = true;
				isFoot = unit->kind == MeasureKind::Length &&
						 std::fabs(unit->si - LengthFactor(LengthUnit::Foot)) < 1e-12;
			}
		}
		// « 5' 3" », « 5 pieds 3 pouces » : les pouces s'ajoutent aux pieds.
		if (isFoot && Peek().kind == Tok::Number && IsInchUnit(Peek(1))) {
			const Token inches = Advance();
			Advance(); // unité pouces
			if (inches.number < 0.0)
				return Err(Unexpected("sandbox.msg.negative.number.of.inches"));
			value.si += inches.number * LengthFactor(LengthUnit::Inch);
		}
		return Ok(value);
	}

	Result<Quantity, String> ApplyFunction(const Token &name, const Quantity &argument) {
		const std::string function = LowerAscii(name.text);
		const auto angleOrScalar = [](const Quantity &q) {
			return q.kind == MeasureKind::Angle || q.kind == MeasureKind::Scalar;
		};
		if (function == "sin" || function == "cos" || function == "tan") {
			if (!angleOrScalar(argument))
				return Err(Unexpected(sandbox::Phrase("sandbox.msg.angle.or.scalar.expected.got", function,
													MeasureKindName(argument.kind))));
			const double x = argument.si; // un scalaire est déjà en radians
			const double y = function == "sin" ? std::sin(x) : function == "cos" ? std::cos(x) : std::tan(x);
			return Ok(Quantity::Scalars(y));
		}
		if (function == "sqrt") {
			if (argument.si < 0.0)
				return Err(Unexpected("sandbox.msg.sqrt.negative.argument"));
			if (argument.kind == MeasureKind::Scalar)
				return Ok(Quantity::Scalars(std::sqrt(argument.si)));
			if (argument.kind == MeasureKind::Area)
				return Ok(Quantity::Meters(std::sqrt(argument.si)));
			return Err(Unexpected(sandbox::Phrase("sandbox.msg.sqrt.scalar.or.area.expected.got",
												MeasureKindName(argument.kind))));
		}
		if (function == "abs")
			return Ok(Quantity{std::fabs(argument.si), argument.kind});
		return Err(Unexpected(sandbox::Phrase("sandbox.msg.unknown.function", name.text)));
	}

	std::vector<Token> m_tokens;
	ParameterLookup m_resolve;
	size_t m_pos = 0;
	bool m_usedParameter = false;
	bool m_usedUnit = false;
};

String DimensionMismatch(MeasureKind expected, MeasureKind actual) {
	return sandbox::Phrase("sandbox.msg.incompatible.dimension.expected.got", MeasureKindName(expected),
						  MeasureKindName(actual));
}

Result<Quantity, String> ApplyExpected(Quantity value, MeasureKind expected, const UnitSettings &units) {
	if (value.kind == expected)
		return Ok(value);
	if (value.kind == MeasureKind::Scalar &&
		(expected == MeasureKind::Length || expected == MeasureKind::Angle)) {
		value.si *= expected == MeasureKind::Length ? LengthFactor(units.length) : AngleFactor(units.angle);
		value.kind = expected;
		return Ok(value);
	}
	return Err(DimensionMismatch(expected, value.kind));
}

} // namespace

bool IsValidParameterName(std::string_view name) noexcept {
	if (name.empty() || !IsIdentStart(static_cast<unsigned char>(name.front())))
		return false;
	for (const char c : name)
		if (!IsIdentContinue(static_cast<unsigned char>(c)))
			return false;
	return true;
}

Result<Quantity, String> EvaluateLiteralExpression(std::string_view text) {
	LexResult lexed = Lex(text);
	if (!lexed.ok)
		return Err(std::move(lexed.error));
	Parser parser(std::move(lexed.tokens), ParameterLookup{});
	return parser.Parse();
}

Result<Quantity, String> EvaluateExpression(std::string_view text, MeasureKind expected,
											const ParameterLookup &resolve, const UnitSettings &units) {
	LexResult lexed = Lex(text);
	if (!lexed.ok)
		return Err(std::move(lexed.error));
	Parser parser(std::move(lexed.tokens), resolve);
	Result<Quantity, String> value = parser.Parse();
	if (value.IsError())
		return value;
	if (value.Value().kind == MeasureKind::Scalar &&
		(expected == MeasureKind::Length || expected == MeasureKind::Angle) && !parser.PureUnitless())
		return Err(DimensionMismatch(expected, MeasureKind::Scalar));
	return ApplyExpected(value.Value(), expected, units);
}

Option<String> ParameterTable::RecomputeAll() {
	std::vector<uint8_t> state(m_params.size(), 0);
	for (size_t i = 0; i < m_params.size(); ++i) {
		String error;
		if (!EvalParam(ParameterId(i), state, error))
			return Some(error);
	}
	return NONE;
}

bool ParameterTable::EvalParam(ParameterId id, std::vector<uint8_t> &state, String &error) {
	if (state[id] == 2)
		return true;
	if (state[id] == 1) {
		if (error.IsEmpty())
			error = sandbox::Phrase("sandbox.msg.parameter.cycle.around", m_params[id].name);
		return false;
	}
	state[id] = 1;
	std::vector<ParameterId> dependencies;
	bool dependencyFailed = false;
	const ParameterLookup lookup = [&](std::string_view name) -> Option<Quantity> {
		const auto it = m_byName.find(std::string(name));
		if (it == m_byName.end()) {
			if (error.IsEmpty())
				error = sandbox::Phrase("sandbox.msg.unknown.parameter", std::string(name));
			dependencyFailed = true;
			return NONE;
		}
		const ParameterId dependency = it->second;
		if (!EvalParam(dependency, state, error)) {
			dependencyFailed = true;
			return NONE;
		}
		if (std::find(dependencies.begin(), dependencies.end(), dependency) == dependencies.end())
			dependencies.push_back(dependency);
		return Some(m_params[dependency].value);
	};
	Result<Quantity, String> result =
		EvaluateExpression(m_params[id].expression, m_params[id].kind, lookup, m_units);
	if (dependencyFailed) {
		state[id] = 0;
		return false;
	}
	if (result.IsError()) {
		if (error.IsEmpty())
			error = sandbox::Phrase("sandbox.msg.detail", m_params[id].name, result.Error());
		state[id] = 0;
		return false;
	}
	m_params[id].value = result.Value();
	m_deps[id] = std::move(dependencies);
	state[id] = 2;
	return true;
}

Result<ParameterId, String> ParameterTable::Add(String name, String expression, MeasureKind expected) {
	if (!IsValidParameterName(name))
		return Err(sandbox::Phrase("sandbox.msg.invalid.parameter.name", std::string(name)));
	if (m_byName.contains(std::string(name)))
		return Err(sandbox::Phrase("sandbox.msg.parameter.is.already.defined", std::string(name)));
	ParameterTable next = *this;
	const ParameterId id = static_cast<ParameterId>(next.m_params.size());
	next.m_params.push_back(Parameter{id, std::move(name), std::move(expression), expected, Quantity{}});
	next.m_deps.emplace_back();
	next.m_byName[std::string(next.m_params[id].name)] = id;
	if (Option<String> error = next.RecomputeAll())
		return Err(sandbox::Phrase("sandbox.msg.parameter", next.m_params[id].name, error.Unwrap()));
	*this = std::move(next);
	++m_generation;
	return Ok(id);
}

Option<String> ParameterTable::Set(ParameterId id, const String &expression) {
	if (id >= m_params.size())
		return Some(sandbox::Phrase("sandbox.msg.unknown.parameter.2"));
	ParameterTable next = *this; // transaction : noms, expressions, doubles
	next.m_params[id].expression = expression;
	if (Option<String> error = next.RecomputeAll())
		return error; // *this reste intact : aucune géométrie n'est invalidée
	*this = std::move(next);
	++m_generation;
	return NONE;
}

Option<Quantity> ParameterTable::Get(ParameterId id) const noexcept {
	if (id >= m_params.size())
		return NONE;
	return Some(m_params[id].value);
}

Option<ParameterId> ParameterTable::Find(std::string_view name) const {
	const auto it = m_byName.find(std::string(name));
	return it == m_byName.end() ? Option<ParameterId>(NONE) : Some(it->second);
}

std::vector<ParameterId> ParameterTable::DependentsOf(ParameterId id) const {
	std::vector<ParameterId> dependents;
	if (id >= m_params.size())
		return dependents;
	std::vector<uint8_t> affected(m_params.size(), 0);
	affected[id] = 1;
	bool changed = true;
	while (changed) {
		changed = false;
		for (size_t p = 0; p < m_params.size(); ++p) {
			if (affected[p] != 0)
				continue;
			for (const ParameterId dependency : m_deps[p])
				if (affected[dependency] != 0) {
					affected[p] = 1;
					dependents.push_back(ParameterId(p));
					changed = true;
					break;
				}
		}
	}
	std::sort(dependents.begin(), dependents.end());
	return dependents;
}

} // namespace modeling::parametric

namespace modeling {

Result<Quantity, String> ParseQuantity(std::string_view text, MeasureKind expected, const UnitSettings &units) {
	return parametric::EvaluateExpression(text, expected, {}, units);
}

} // namespace modeling
