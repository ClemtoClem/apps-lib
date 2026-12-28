// Voxelia — expressions mathématiques des plugins : analyse descendante récursive vers un code
// à pile (évaluation sans allocation), multiplication implicite à la mathplot.
#include "voxelia/plugins/formula.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>

namespace voxelia::formula {

enum class Program::Op : uint8_t {
	Const, Var, Neg, Not, Add, Sub, Mul, Div, Plugin, Pow, Lt, Le, Gt, Ge, Eq, Ne, And, Or,
	Fn1, Fn2, Min, Max, Clamp
};

namespace {

using Op = Program::Op;
using Fn1 = double (*)(double);
using Fn2 = double (*)(double, double);

constexpr double kPi = 3.14159265358979323846;

struct UnaryFn {
	std::string_view name;
	Fn1 fn;
};
const UnaryFn kUnary[] = {
	{"sin", [](double v) { return std::sin(v); }},	   {"cos", [](double v) { return std::cos(v); }},
	{"tan", [](double v) { return std::tan(v); }},	   {"asin", [](double v) { return std::asin(v); }},
	{"acos", [](double v) { return std::acos(v); }},   {"atan", [](double v) { return std::atan(v); }},
	{"sinh", [](double v) { return std::sinh(v); }},   {"cosh", [](double v) { return std::cosh(v); }},
	{"tanh", [](double v) { return std::tanh(v); }},   {"sqrt", [](double v) { return std::sqrt(v); }},
	{"cbrt", [](double v) { return std::cbrt(v); }},   {"abs", [](double v) { return std::fabs(v); }},
	{"floor", [](double v) { return std::floor(v); }}, {"ceil", [](double v) { return std::ceil(v); }},
	{"round", [](double v) { return std::round(v); }}, {"exp", [](double v) { return std::exp(v); }},
	{"ln", [](double v) { return std::log(v); }},	   {"log", [](double v) { return std::log(v); }},
	{"log2", [](double v) { return std::log2(v); }},   {"log10", [](double v) { return std::log10(v); }},
	{"sign", [](double v) { return double((v > 0) - (v < 0)); }},
};
struct BinaryFn {
	std::string_view name;
	Fn2 fn;
};
const BinaryFn kBinary[] = {
	{"atan2", [](double a, double b) { return std::atan2(a, b); }},
	{"pow", [](double a, double b) { return std::pow(a, b); }},
	{"hypot", [](double a, double b) { return std::hypot(a, b); }},
	{"mod", [](double a, double b) { return b == 0 ? 0.0 : a - b * std::floor(a / b); }},
};

enum class Tok : uint8_t { End, Number, Ident, Symbol };

struct Token {
	Tok kind = Tok::End;
	std::string_view text;
	double number = 0;
	size_t at = 0;
};

} // namespace

class Parser {
public:
	Parser(std::string_view src, std::span<const std::string> vars) : m_src(src), m_vars(vars) { Next(); }

	Result<Program, std::string> Run() {
		if (!Expression())
			return Err(m_error);
		if (m_tok.kind != Tok::End) {
			Fail(i18n::Msg("script.formula.error.unexpected", m_tok.text));
			return Err(m_error);
		}
		if (m_prog.m_code.empty())
			return Err(i18n::Msg("script.formula.error.empty"));
		const Op last = m_prog.m_code.back().op;
		m_prog.m_relation = last == Op::Lt || last == Op::Le || last == Op::Gt || last == Op::Ge || last == Op::Eq || last == Op::Ne || last == Op::And ||
							last == Op::Or || last == Op::Not;
		std::ranges::sort(m_prog.m_used);
		return Ok(std::move(m_prog));
	}

private:
	// ── Lexique ──────────────────────────────────────────────────────────
	void Next() {
		while (m_pos < m_src.size() && std::isspace(static_cast<unsigned char>(m_src[m_pos])))
			++m_pos;
		m_tok = {};
		m_tok.at = m_pos;
		if (m_pos >= m_src.size())
			return;
		const char c = m_src[m_pos];
		if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && m_pos + 1 < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos + 1])))) {
			size_t end = m_pos;
			while (end < m_src.size() && (std::isdigit(static_cast<unsigned char>(m_src[end])) || m_src[end] == '.'))
				++end;
			// Exposant « 1e3 » (mais « 2e » seul = 2 × e).
			if (end + 1 < m_src.size() && (m_src[end] == 'e' || m_src[end] == 'E') &&
				(std::isdigit(static_cast<unsigned char>(m_src[end + 1])) ||
				 ((m_src[end + 1] == '-' || m_src[end + 1] == '+') && end + 2 < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[end + 2]))))) {
				end += 2;
				while (end < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[end])))
					++end;
			}
			m_tok.kind = Tok::Number;
			m_tok.text = m_src.substr(m_pos, end - m_pos);
			m_tok.number = std::strtod(std::string(m_tok.text).c_str(), nullptr);
			m_pos = end;
			return;
		}
		if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
			size_t end = m_pos;
			while (end < m_src.size() && (std::isalnum(static_cast<unsigned char>(m_src[end])) || m_src[end] == '_'))
				++end;
			m_tok.kind = Tok::Ident;
			m_tok.text = m_src.substr(m_pos, end - m_pos);
			m_pos = end;
			return;
		}
		static constexpr std::string_view kTwo[] = {"<=", ">=", "==", "!=", "&&", "||", "**"};
		for (std::string_view two : kTwo)
			if (m_src.substr(m_pos, 2) == two) {
				m_tok.kind = Tok::Symbol;
				m_tok.text = two;
				m_pos += 2;
				return;
			}
		m_tok.kind = Tok::Symbol;
		m_tok.text = m_src.substr(m_pos, 1);
		++m_pos;
	}
	bool IsOp(std::string_view s) const { return m_tok.kind == Tok::Symbol && m_tok.text == s; }
	bool IsWord(std::string_view s) const { return m_tok.kind == Tok::Ident && m_tok.text == s; }
	bool Fail(std::string msg) {
		if (m_error.empty())
			m_error = i18n::Msg("script.formula.error.at", msg, m_tok.at + 1);
		return false;
	}

	// ── Émission ────────────────────────────────────────────────────────
	void Emit(Op op, int stackDelta, uint8_t arg = 0, double value = 0) {
		m_prog.m_code.push_back({op, arg, value});
		m_depth += stackDelta;
		m_prog.m_maxStack = std::max(m_prog.m_maxStack, size_t(std::max(0, m_depth)));
	}

	// ── Grammaire ───────────────────────────────────────────────────────
	bool Expression() { return Or(); }
	bool Or() {
		if (!And())
			return false;
		while (IsWord("or") || IsOp("||")) {
			Next();
			if (!And())
				return false;
			Emit(Op::Or, -1);
		}
		return true;
	}
	bool And() {
		if (!NotExpr())
			return false;
		while (IsWord("and") || IsOp("&&")) {
			Next();
			if (!NotExpr())
				return false;
			Emit(Op::And, -1);
		}
		return true;
	}
	bool NotExpr() {
		if (IsWord("not") || IsOp("!")) {
			Next();
			if (!NotExpr())
				return false;
			Emit(Op::Not, 0);
			return true;
		}
		return Compare();
	}
	bool Compare() {
		if (!Sum())
			return false;
		static constexpr std::pair<std::string_view, Op> kCmp[] = {{"<=", Op::Le}, {">=", Op::Ge}, {"<", Op::Lt}, {">", Op::Gt},
																   {"==", Op::Eq}, {"=", Op::Eq},  {"!=", Op::Ne}};
		for (const auto &[text, op] : kCmp)
			if (IsOp(text)) {
				Next();
				if (!Sum())
					return false;
				Emit(op, -1);
				return true;
			}
		return true;
	}
	bool Sum() {
		if (!Product())
			return false;
		while (IsOp("+") || IsOp("-")) {
			const Op op = IsOp("+") ? Op::Add : Op::Sub;
			Next();
			if (!Product())
				return false;
			Emit(op, -1);
		}
		return true;
	}
	/// Début d'un facteur sans opérateur : multiplication implicite (« 2pi », « 3(x+1) »).
	bool StartsImplicitFactor() const {
		if (m_tok.kind == Tok::Number || IsOp("("))
			return true;
		return m_tok.kind == Tok::Ident && !IsWord("and") && !IsWord("or") && !IsWord("not");
	}
	bool Product() {
		if (!Unary())
			return false;
		while (true) {
			Op op;
			if (IsOp("*"))
				op = Op::Mul;
			else if (IsOp("/"))
				op = Op::Div;
			else if (IsOp("%"))
				op = Op::Plugin;
			else if (StartsImplicitFactor()) {
				if (!Unary())
					return false;
				Emit(Op::Mul, -1);
				continue;
			} else
				break;
			Next();
			if (!Unary())
				return false;
			Emit(op, -1);
		}
		return true;
	}
	bool Unary() {
		if (IsOp("-")) {
			Next();
			if (!Unary())
				return false;
			Emit(Op::Neg, 0);
			return true;
		}
		if (IsOp("+")) {
			Next();
			return Unary();
		}
		return Power();
	}
	bool Power() {
		if (!Primary())
			return false;
		if (IsOp("^") || IsOp("**")) {
			Next();
			if (!Unary()) // associatif à droite ; « 2^-1 » permis
				return false;
			Emit(Op::Pow, -1);
		}
		return true;
	}
	bool Primary() {
		if (m_tok.kind == Tok::Number) {
			Emit(Op::Const, 1, 0, m_tok.number);
			Next();
			return true;
		}
		if (IsOp("(")) {
			Next();
			if (!Expression())
				return false;
			if (!IsOp(")"))
				return Fail(i18n::Msg("script.formula.error.closing_parenthesis"));
			Next();
			return true;
		}
		if (IsOp("|")) { // |x| : valeur absolue
			Next();
			if (!Sum())
				return false;
			if (!IsOp("|"))
				return Fail(i18n::Msg("script.formula.error.closing_bar"));
			Next();
			Emit(Op::Fn1, 0, uint8_t(std::ranges::find(kUnary, std::string_view("abs"), &UnaryFn::name) - std::begin(kUnary)));
			return true;
		}
		if (m_tok.kind == Tok::Ident)
			return Identifier();
		if (m_tok.kind == Tok::End)
			return Fail(i18n::Msg("script.formula.error.incomplete"));
		return Fail(i18n::Msg("script.formula.error.unexpected", m_tok.text));
	}
	bool Identifier() {
		const std::string name(m_tok.text);
		Next();
		for (size_t i = 0; i < m_vars.size(); ++i)
			if (m_vars[i] == name) {
				Emit(Op::Var, 1, uint8_t(i));
				if (std::ranges::find(m_prog.m_used, uint8_t(i)) == m_prog.m_used.end())
					m_prog.m_used.push_back(uint8_t(i));
				return true;
			}
		if (name == "pi") {
			Emit(Op::Const, 1, 0, kPi);
			return true;
		}
		if (name == "tau") {
			Emit(Op::Const, 1, 0, 2 * kPi);
			return true;
		}
		if (name == "e") {
			Emit(Op::Const, 1, 0, std::exp(1.0));
			return true;
		}
		const bool isFunction = std::ranges::find(kUnary, name, &UnaryFn::name) != std::end(kUnary) ||
								std::ranges::find(kBinary, name, &BinaryFn::name) != std::end(kBinary) || name == "min" || name == "max" ||
								name == "clamp";
		if (!isFunction) {
			std::string known;
			for (const std::string &v : m_vars)
				known += (known.empty() ? "" : ", ") + v;
			return Fail(known.empty() ? i18n::Msg("script.formula.error.unknown_name", name) : i18n::Msg("script.formula.error.unknown_name_known", name, known));
		}
		if (!IsOp("("))
			return Fail(i18n::Msg("script.formula.error.open_after", name));
		Next();
		size_t args = 0;
		if (!IsOp(")")) {
			while (true) {
				if (!Expression())
					return false;
				++args;
				if (IsOp(",")) {
					Next();
					continue;
				}
				break;
			}
		}
		if (!IsOp(")"))
			return Fail(i18n::Msg("script.formula.error.close_expected"));
		Next();
		if (const auto u = std::ranges::find(kUnary, name, &UnaryFn::name); u != std::end(kUnary)) {
			if (args != 1)
				return Fail(i18n::Msg("script.formula.error.argument_count", 1, name));
			Emit(Op::Fn1, 0, uint8_t(u - std::begin(kUnary)));
		} else if (const auto b = std::ranges::find(kBinary, name, &BinaryFn::name); b != std::end(kBinary)) {
			if (args != 2)
				return Fail(i18n::Msg("script.formula.error.argument_count", 2, name));
			Emit(Op::Fn2, -1, uint8_t(b - std::begin(kBinary)));
		} else if (name == "clamp") {
			if (args != 3)
				return Fail(i18n::Msg("script.formula.error.argument_count", 3, name));
			Emit(Op::Clamp, -2);
		} else {
			if (args < 1 || args > 255)
				return Fail(i18n::Msg("script.formula.error.argument_min", name));
			Emit(name == "min" ? Op::Min : Op::Max, -int(args) + 1, uint8_t(args));
		}
		return true;
	}

	std::string_view m_src;
	std::span<const std::string> m_vars;
	size_t m_pos = 0;
	Token m_tok;
	Program m_prog;
	int m_depth = 0;
	std::string m_error;
};

Result<Program, std::string> Program::Compile(std::string_view text, std::span<const std::string> variables) {
	if (variables.size() > 250)
		return Err(i18n::Msg("script.formula.error.too_many_variables"));
	if (text.size() > 4096)
		return Err(i18n::Msg("script.formula.error.too_long"));
	return Parser(text, variables).Run();
}

double Program::Eval(std::span<const double> values) const noexcept {
	double stackStore[64];
	std::vector<double> heap;
	double *st = stackStore;
	if (m_maxStack > std::size(stackStore)) {
		heap.resize(m_maxStack);
		st = heap.data();
	}
	size_t sp = 0;
	for (const Instr &in : m_code) {
		switch (in.op) {
		case Op::Const: st[sp++] = in.value; break;
		case Op::Var: st[sp++] = in.arg < values.size() ? values[in.arg] : 0.0; break;
		case Op::Neg: st[sp - 1] = -st[sp - 1]; break;
		case Op::Not: st[sp - 1] = st[sp - 1] == 0.0 ? 1.0 : 0.0; break;
		case Op::Fn1: st[sp - 1] = kUnary[in.arg].fn(st[sp - 1]); break;
		case Op::Clamp: {
			const double hi = st[--sp], lo = st[--sp];
			st[sp - 1] = std::clamp(st[sp - 1], std::min(lo, hi), std::max(lo, hi));
			break;
		}
		case Op::Min:
		case Op::Max: {
			double r = st[sp - in.arg];
			for (size_t i = sp - in.arg + 1; i < sp; ++i)
				r = in.op == Op::Min ? std::min(r, st[i]) : std::max(r, st[i]);
			sp -= in.arg;
			st[sp++] = r;
			break;
		}
		default: {
			const double b = st[--sp];
			double &a = st[sp - 1];
			switch (in.op) {
			case Op::Add: a += b; break;
			case Op::Sub: a -= b; break;
			case Op::Mul: a *= b; break;
			case Op::Div: a = b == 0.0 ? (a == 0.0 ? 0.0 : std::copysign(1e300, a)) : a / b; break;
			case Op::Plugin: a = b == 0.0 ? 0.0 : a - b * std::floor(a / b); break;
			case Op::Pow: a = std::pow(a, b); break;
			case Op::Lt: a = a < b; break;
			case Op::Le: a = a <= b; break;
			case Op::Gt: a = a > b; break;
			case Op::Ge: a = a >= b; break;
			case Op::Eq: a = std::fabs(a - b) < 1e-9; break;
			case Op::Ne: a = std::fabs(a - b) >= 1e-9; break;
			case Op::And: a = (a != 0.0 && b != 0.0); break;
			case Op::Or: a = (a != 0.0 || b != 0.0); break;
			case Op::Fn2: a = kBinary[in.arg].fn(a, b); break;
			default: break;
			}
		}
		}
	}
	return sp ? st[sp - 1] : 0.0;
}

std::string Check(std::string_view text, std::span<const std::string> variables) {
	auto r = Program::Compile(text, variables);
	return r ? std::string() : r.Error();
}

} // namespace voxelia::formula
