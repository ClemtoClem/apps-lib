// Modules `text` (chaînes) et `re` (expressions régulières).
#include <algorithm>
#include <cctype>
#include <regex>
#include <unordered_map>

#include "internal.hpp"

namespace stdlib {

namespace {

std::string Upper(std::string s) {
	for (char &c : s)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	return s;
}
std::string Lower(std::string s) {
	for (char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}
constexpr std::string_view kSpaces = " \t\r\n\v\f";

std::string_view TrimLeft(std::string_view s) {
	const size_t p = s.find_first_not_of(kSpaces);
	return p == std::string_view::npos ? std::string_view() : s.substr(p);
}
std::string_view TrimRight(std::string_view s) {
	const size_t p = s.find_last_not_of(kSpaces);
	return p == std::string_view::npos ? std::string_view() : s.substr(0, p + 1);
}

/// Nombre de points de code UTF-8.
size_t Utf8Length(std::string_view s) {
	return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

std::string Pad(const std::string &s, double width, const std::optional<std::string> &fill, int side) {
	const size_t w = static_cast<size_t>(std::max(0.0, width)), n = Utf8Length(s);
	if (n >= w)
		return s;
	const std::string f = fill && !fill->empty() ? *fill : std::string(" ");
	const size_t missing = w - n;
	auto repeat = [&](size_t k) {
		std::string r;
		for (size_t i = 0; i < k; ++i)
			r += f;
		return r;
	};
	if (side < 0)
		return repeat(missing) + s;
	if (side > 0)
		return s + repeat(missing);
	return repeat(missing / 2) + s + repeat(missing - missing / 2);
}

/// Expressions régulières compilées, en cache (les scripts réutilisent souvent le même motif).
class RegexCache {
public:
	Result<const std::regex *, std::string> Get(const std::string &pattern, std::string_view flags) {
		const std::string key = pattern + '\x1f' + std::string(flags);
		if (const auto it = m_cache.find(key); it != m_cache.end())
			return Ok<const std::regex *>(&it->second);
		auto opts = std::regex::ECMAScript;
		if (flags.find('i') != std::string_view::npos)
			opts |= std::regex::icase;
		if (flags.find('m') != std::string_view::npos)
			opts |= std::regex::multiline;
		if (auto error = Validate(pattern))
			return Err(std::format("motif invalide : « {} » ({})", pattern, *error));
		if (m_cache.size() > 256)
			m_cache.clear();
		const auto [it, ok] = m_cache.emplace(key, std::regex(pattern, opts));
		return Ok<const std::regex *>(&it->second);
	}

private:
	/// Le projet compile sans exceptions : un motif que std::regex refuserait l'arrêterait.
	/// Les erreurs de syntaxe courantes sont donc détectées avant (groupes, classes, quantificateurs).
	static std::optional<std::string_view> Validate(std::string_view p) {
		int depth = 0;
		bool inClass = false, canRepeat = false;
		for (size_t i = 0; i < p.size(); ++i) {
			const char c = p[i];
			if (c == '\\') {
				if (++i >= p.size())
					return "« \\ » final";
				canRepeat = true;
				continue;
			}
			if (inClass) {
				if (c == ']')
					inClass = false, canRepeat = true;
				continue;
			}
			switch (c) {
			case '[':
				inClass = true;
				if (i + 1 < p.size() && p[i + 1] == ']')
					++i; // « []…] » : crochet littéral en tête de classe
				break;
			case '(':
				++depth;
				if (i + 2 < p.size() && p[i + 1] == '?' && p[i + 2] != ':' && p[i + 2] != '=' && p[i + 2] != '!')
					return "groupe « (? » non pris en charge";
				canRepeat = false;
				break;
			case ')':
				if (--depth < 0)
					return "parenthèse fermante en trop";
				canRepeat = true;
				break;
			case '*':
			case '+':
			case '?':
				if (!canRepeat && !(c == '?' && i > 0 && (p[i - 1] == '*' || p[i - 1] == '+' || p[i - 1] == '?' || p[i - 1] == '}')))
					return "quantificateur sans élément";
				canRepeat = false;
				break;
			case '{': {
				const size_t close = p.find('}', i);
				if (close == std::string_view::npos)
					return "« { » non fermée";
				const std::string_view body = p.substr(i + 1, close - i - 1);
				if (body.empty() || body.find_first_not_of("0123456789,") != std::string_view::npos || body[0] == ',')
					return "quantificateur {n,m} invalide";
				if (!canRepeat)
					return "quantificateur sans élément";
				i = close;
				canRepeat = false;
				break;
			}
			case '|': canRepeat = false; break;
			default: canRepeat = c != '^'; break;
			}
		}
		if (inClass)
			return "classe « [ » non fermée";
		if (depth != 0)
			return "parenthèse non fermée";
		return std::nullopt;
	}

	std::unordered_map<std::string, std::regex> m_cache;
};

Value Groups(const std::smatch &m) {
	List l;
	for (size_t i = 0; i < m.size(); ++i)
		l.emplace_back(m[i].matched ? Value(m[i].str()) : Value());
	return Value(std::move(l));
}

} // namespace

void RegisterText(Registrar &vm) {
	vm.RegisterNativeModule("text", [](script::Interpreter &) {
		return Table("text")
			.Fn("replace", [](std::string s, std::string from, std::string to, std::optional<double> max) {
				if (from.empty())
					return s;
				size_t limit = max ? static_cast<size_t>(std::max(0.0, *max)) : SIZE_MAX, pos = 0;
				std::string out;
				while (limit--) {
					const size_t at = s.find(from, pos);
					if (at == std::string::npos)
						break;
					out.append(s, pos, at - pos).append(to);
					pos = at + from.size();
				}
				return out.append(s, pos, std::string::npos);
			})
			.Fn("split", [](std::string s, std::optional<std::string> sep, std::optional<double> max) {
				List parts;
				size_t limit = max ? static_cast<size_t>(std::max(0.0, *max)) : SIZE_MAX;
				if (!sep || sep->empty()) { // blancs : champs non vides
					size_t i = 0;
					while (i < s.size()) {
						while (i < s.size() && kSpaces.find(s[i]) != std::string_view::npos)
							++i;
						if (i >= s.size())
							break;
						size_t j = i;
						while (j < s.size() && (limit == 0 || kSpaces.find(s[j]) == std::string_view::npos))
							++j;
						parts.emplace_back(s.substr(i, j - i));
						if (limit)
							--limit;
						i = j;
					}
					return Value(std::move(parts));
				}
				size_t pos = 0;
				while (limit--) {
					const size_t at = s.find(*sep, pos);
					if (at == std::string::npos)
						break;
					parts.emplace_back(s.substr(pos, at - pos));
					pos = at + sep->size();
				}
				parts.emplace_back(s.substr(pos));
				return Value(std::move(parts));
			})
			.Fn("join", [](Value list, std::optional<std::string> sep) {
				std::string out;
				if (const List *l = list.AsList())
					for (size_t i = 0; i < l->size(); ++i)
						out += (i ? sep.value_or("") : std::string()) + (*l)[i].ToString();
				return out;
			})
			.Fn("find", [](std::string s, std::string sub, std::optional<double> start) {
				const size_t p = s.find(sub, static_cast<size_t>(std::max(0.0, start.value_or(0))));
				return p == std::string::npos ? -1.0 : static_cast<double>(p);
			})
			.Fn("rfind", [](std::string s, std::string sub) {
				const size_t p = s.rfind(sub);
				return p == std::string::npos ? -1.0 : static_cast<double>(p);
			})
			.Fn("count", [](std::string s, std::string sub) {
				if (sub.empty())
					return 0.0;
				double n = 0;
				for (size_t p = s.find(sub); p != std::string::npos; p = s.find(sub, p + sub.size()))
					++n;
				return n;
			})
			.Fn("contains", [](std::string s, std::string sub) { return s.find(sub) != std::string::npos; })
			.Fn("starts_with", [](std::string s, std::string p) { return s.starts_with(p); })
			.Fn("ends_with", [](std::string s, std::string p) { return s.ends_with(p); })
			.Fn("upper", [](std::string s) { return Upper(std::move(s)); })
			.Fn("lower", [](std::string s) { return Lower(std::move(s)); })
			.Fn("capitalize", [](std::string s) {
				if (!s.empty())
					s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
				return s;
			})
			.Fn("trim", [](std::string s) { return std::string(TrimRight(TrimLeft(s))); })
			.Fn("trim_left", [](std::string s) { return std::string(TrimLeft(s)); })
			.Fn("trim_right", [](std::string s) { return std::string(TrimRight(s)); })
			.Fn("pad_left", [](std::string s, double w, std::optional<std::string> f) { return Pad(s, w, f, -1); })
			.Fn("pad_right", [](std::string s, double w, std::optional<std::string> f) { return Pad(s, w, f, 1); })
			.Fn("center", [](std::string s, double w, std::optional<std::string> f) { return Pad(s, w, f, 0); })
			.Fn("repeat", [](std::string s, double n) {
				std::string out;
				const auto k = static_cast<size_t>(std::clamp(n, 0.0, 1e7));
				out.reserve(s.size() * k);
				for (size_t i = 0; i < k; ++i)
					out += s;
				return out;
			})
			.Fn("reverse", [](std::string s) {
				std::ranges::reverse(s);
				return s;
			})
			// text.slice(s, début [, fin]) : octets ; indices négatifs depuis la fin.
			.Fn("slice", [](std::string s, double a, std::optional<double> b) {
				const auto n = static_cast<double>(s.size());
				auto norm = [n](double i) { return static_cast<size_t>(std::clamp(i < 0 ? n + i : i, 0.0, n)); };
				const size_t from = norm(a), to = norm(b.value_or(n));
				return from < to ? s.substr(from, to - from) : std::string();
			})
			.Fn("length", [](std::string s) { return static_cast<double>(Utf8Length(s)); })
			.Fn("lines", [](std::string s) {
				List l;
				size_t start = 0;
				while (start <= s.size()) {
					size_t end = s.find('\n', start);
					if (end == std::string::npos) {
						if (start < s.size())
							l.emplace_back(s.substr(start));
						break;
					}
					l.emplace_back(s.substr(start, end - start - (end > start && s[end - 1] == '\r' ? 1 : 0)));
					start = end + 1;
				}
				return Value(std::move(l));
			})
			.Fn("is_digit", [](std::string s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }); })
			.Fn("is_alpha", [](std::string s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return std::isalpha(static_cast<unsigned char>(c)); }); })
			.Fn("is_space", [](std::string s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return std::isspace(static_cast<unsigned char>(c)); }); })
			.Fn("char", [](double code) { // point de code → UTF-8
				const auto c = static_cast<uint32_t>(std::max(0.0, code));
				std::string out;
				if (c < 0x80)
					out += static_cast<char>(c);
				else if (c < 0x800) {
					out += static_cast<char>(0xC0 | (c >> 6));
					out += static_cast<char>(0x80 | (c & 0x3F));
				} else if (c < 0x10000) {
					out += static_cast<char>(0xE0 | (c >> 12));
					out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
					out += static_cast<char>(0x80 | (c & 0x3F));
				} else {
					out += static_cast<char>(0xF0 | (c >> 18));
					out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
					out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
					out += static_cast<char>(0x80 | (c & 0x3F));
				}
				return out;
			})
			.Fn("code", [](std::string s) { return s.empty() ? -1.0 : static_cast<double>(static_cast<unsigned char>(s[0])); })
			.Build();
	});

	vm.RegisterNativeModule("re", [](script::Interpreter &) {
		auto cache = std::make_shared<RegexCache>();
		return Table("re")
			// re.test(motif, texte [, options « im »]) → vrai si le motif apparaît.
			.Fn("test", [cache](std::string p, std::string s, std::optional<std::string> f) -> Result<Value, std::string> {
				auto r = cache->Get(p, f.value_or(""));
				if (!r)
					return Err(r.Error());
				return Ok(Value(std::regex_search(s, *r.Value())));
			})
			// re.match(motif, texte) → [tout, groupe1, …] de la première occurrence, ou nil.
			.Fn("match", [cache](std::string p, std::string s, std::optional<std::string> f) -> Result<Value, std::string> {
				auto r = cache->Get(p, f.value_or(""));
				if (!r)
					return Err(r.Error());
				std::smatch m;
				if (!std::regex_search(s, m, *r.Value()))
					return Ok(Value());
				return Ok(Groups(m));
			})
			// re.find_all(motif, texte) → occurrences (texte, ou listes de groupes s'il y en a).
			.Fn("find_all", [cache](std::string p, std::string s, std::optional<std::string> f) -> Result<Value, std::string> {
				auto r = cache->Get(p, f.value_or(""));
				if (!r)
					return Err(r.Error());
				List out;
				for (auto it = std::sregex_iterator(s.begin(), s.end(), *r.Value()); it != std::sregex_iterator(); ++it)
					out.push_back(it->size() > 1 ? Groups(*it) : Value(it->str()));
				return Ok(Value(std::move(out)));
			})
			// re.replace(motif, texte, remplacement) : `$1`, `$&` dans le remplacement.
			.Fn("replace", [cache](std::string p, std::string s, std::string repl, std::optional<std::string> f) -> Result<Value, std::string> {
				auto r = cache->Get(p, f.value_or(""));
				if (!r)
					return Err(r.Error());
				return Ok(Value(std::regex_replace(s, *r.Value(), repl)));
			})
			.Fn("split", [cache](std::string p, std::string s, std::optional<std::string> f) -> Result<Value, std::string> {
				auto r = cache->Get(p, f.value_or(""));
				if (!r)
					return Err(r.Error());
				List out;
				for (auto it = std::sregex_token_iterator(s.begin(), s.end(), *r.Value(), -1); it != std::sregex_token_iterator(); ++it)
					out.emplace_back(it->str());
				return Ok(Value(std::move(out)));
			})
			.Build();
	});
}

} // namespace stdlib
