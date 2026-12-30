// Moteur YARA-lite : analyse de règles, recherche de motifs à jokers et
// évaluation d'expressions de condition simples.
#include "rea/yara.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <set>

#include "bin_util.hpp"

namespace rea {

namespace {

std::string Trim(std::string_view s) {
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
		s.remove_prefix(1);
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
		s.remove_suffix(1);
	return std::string(s);
}

std::string Lower(std::string_view s) {
	std::string out(s);
	for (char &c : out)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

/// Retire les commentaires // et /* */ en respectant les chaînes et motifs hex.
std::string StripComments(std::string_view in) {
	std::string out;
	out.reserve(in.size());
	bool inString = false;
	bool inHex = false;
	for (size_t i = 0; i < in.size();) {
		const char c = in[i];
		if (inString) {
			out += c;
			if (c == '\\' && i + 1 < in.size()) {
				out += in[i + 1];
				i += 2;
				continue;
			}
			if (c == '"')
				inString = false;
			++i;
			continue;
		}
		if (inHex) {
			out += c;
			if (c == '}')
				inHex = false;
			++i;
			continue;
		}
		if (c == '"') {
			inString = true;
			out += c;
			++i;
			continue;
		}
		if (c == '{' && i + 1 < in.size() && (std::isxdigit(static_cast<unsigned char>(in[i + 1])) || in[i + 1] == ' ' || in[i + 1] == '?')) {
			inHex = true;
			out += c;
			++i;
			continue;
		}
		if (c == '/' && i + 1 < in.size() && in[i + 1] == '/') {
			while (i < in.size() && in[i] != '\n')
				++i;
			out += '\n';
			continue;
		}
		if (c == '/' && i + 1 < in.size() && in[i + 1] == '*') {
			i += 2;
			while (i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/'))
				++i;
			i = std::min(in.size(), i + 2);
			out += ' ';
			continue;
		}
		out += c;
		++i;
	}
	return out;
}

int HexNibble(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

std::string Unescape(std::string_view s) {
	std::string out;
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '\\' && i + 1 < s.size()) {
			const char n = s[++i];
			switch (n) {
			case 'n': out += '\n'; break;
			case 'r': out += '\r'; break;
			case 't': out += '\t'; break;
			case '\\': out += '\\'; break;
			case '"': out += '"'; break;
			case 'x': {
				if (i + 2 < s.size()) {
					const int h = HexNibble(s[i + 1]), l = HexNibble(s[i + 2]);
					if (h >= 0 && l >= 0) {
						out += char((h << 4) | l);
						i += 2;
						break;
					}
				}
				out += 'x';
				break;
			}
			default: out += n; break;
			}
		} else {
			out += s[i];
		}
	}
	return out;
}

/// Parse un motif hexadécimal `{ 4D 5A ?? ?0 [2-4] }`.
bool ParseHexPattern(std::string_view text, YaraPattern &pattern, std::string &error) {
	size_t i = 0;
	auto skip = [&] {
		while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
			++i;
	};
	while (i < text.size()) {
		skip();
		if (i >= text.size())
			break;
		if (text[i] == '[') {
			const size_t close = text.find(']', i);
			if (close == std::string_view::npos) {
				error = "crochet non fermé dans un motif hexadécimal";
				return false;
			}
			std::string inner(text.substr(i + 1, close - i - 1));
			inner = Trim(inner);
			size_t dash = inner.find('-');
			unsigned minCount = 0;
			if (dash == std::string::npos)
				minCount = unsigned(std::strtoul(inner.c_str(), nullptr, 10));
			else
				minCount = unsigned(std::strtoul(inner.substr(0, dash).c_str(), nullptr, 10));
			if (minCount > 4096)
				minCount = 4096;
			for (unsigned k = 0; k < minCount; ++k) {
				pattern.bytes.push_back(0);
				pattern.mask.push_back(0);
			}
			i = close + 1;
			continue;
		}
		const char c0 = text[i];
		if (c0 == '?' || HexNibble(c0) >= 0) {
			char c1 = '?';
			size_t len = 1;
			if (i + 1 < text.size() && (text[i + 1] == '?' || HexNibble(text[i + 1]) >= 0)) {
				c1 = text[i + 1];
				len = 2;
			}
			const int hi = c0 == '?' ? -1 : HexNibble(c0);
			const int lo = c1 == '?' ? -1 : HexNibble(c1);
			const uint8_t value = uint8_t((hi < 0 ? 0 : hi << 4) | (lo < 0 ? 0 : lo));
			const uint8_t mask = uint8_t((hi < 0 ? 0 : 0xf0) | (lo < 0 ? 0 : 0x0f));
			pattern.bytes.push_back(value);
			pattern.mask.push_back(mask);
			i += len;
			continue;
		}
		if (c0 == '{' || c0 == '}' || std::isspace(static_cast<unsigned char>(c0))) {
			++i;
			continue;
		}
		error = std::format("caractère inattendu '{}' dans un motif hexadécimal", c0);
		return false;
	}
	if (pattern.bytes.empty()) {
		error = "motif hexadécimal vide";
		return false;
	}
	return true;
}

/// Extrait `"texte"` à `pos`, avance après le guillemet fermant.
bool ReadQuoted(std::string_view text, size_t &pos, std::string &out) {
	if (pos >= text.size() || text[pos] != '"')
		return false;
	++pos;
	std::string raw;
	while (pos < text.size()) {
		const char c = text[pos++];
		if (c == '\\' && pos < text.size()) {
			raw += c;
			raw += text[pos++];
			continue;
		}
		if (c == '"') {
			out = Unescape(raw);
			return true;
		}
		raw += c;
	}
	return false;
}

void ParseRuleStrings(std::string_view body, YaraRule &rule, std::string &error) {
	size_t pos = 0;
	while (pos < body.size()) {
		size_t lineEnd = body.find('\n', pos);
		if (lineEnd == std::string_view::npos)
			lineEnd = body.size();
		std::string_view line = body.substr(pos, lineEnd - pos);
		pos = lineEnd + 1;
		// Les motifs hexadécimaux peuvent s'étendre sur plusieurs lignes : on recolle jusqu'à '}'.
		const size_t dollar = line.find('$');
		if (dollar == std::string_view::npos)
			continue;
		const size_t eq = line.find('=', dollar);
		if (eq == std::string_view::npos)
			continue;
		YaraPattern pattern;
		const std::string id = Trim(line.substr(dollar, eq - dollar));
		if (id.size() < 2)
			continue;
		pattern.id = id;
		size_t p = eq + 1;
		while (p < line.size() && std::isspace(static_cast<unsigned char>(line[p])))
			++p;
		if (p >= line.size())
			continue;
		if (line[p] == '"') {
			std::string value;
			if (!ReadQuoted(line, p, value)) {
				error = "chaîne YARA non terminée pour " + id;
				return;
			}
			pattern.kind = "text";
			pattern.source = value;
			const std::string rest = Lower(line.substr(p));
			pattern.nocase = rest.find("nocase") != std::string::npos;
			pattern.wide = rest.find("wide") != std::string::npos;
			pattern.bytes.assign(value.begin(), value.end());
			if (pattern.wide) {
				std::vector<uint8_t> widened;
				for (uint8_t b : pattern.bytes) {
					widened.push_back(b);
					widened.push_back(0);
				}
				pattern.bytes = std::move(widened);
			}
			pattern.mask.assign(pattern.bytes.size(), 0xff);
			rule.strings.push_back(std::move(pattern));
		} else if (line[p] == '{') {
			// Recolte jusqu'à l'accolade fermante (sur la ligne ou les suivantes).
			std::string hexText;
			size_t close = line.find('}', p);
			if (close != std::string_view::npos) {
				hexText = std::string(line.substr(p, close - p + 1));
			} else {
				hexText = std::string(line.substr(p));
				while (pos < body.size()) {
					lineEnd = body.find('\n', pos);
					if (lineEnd == std::string_view::npos)
						lineEnd = body.size();
					const std::string_view next = body.substr(pos, lineEnd - pos);
					pos = lineEnd + 1;
					hexText += '\n';
					hexText += next;
					close = next.find('}');
					if (close != std::string_view::npos)
						break;
				}
			}
			pattern.kind = "hex";
			pattern.source = Trim(hexText);
			std::string err;
			if (!ParseHexPattern(hexText, pattern, err))
				error = id + " : " + err;
			rule.strings.push_back(std::move(pattern));
		}
	}
}

void ParseMeta(std::string_view body, YaraRule &rule) {
	size_t pos = 0;
	while (pos < body.size()) {
		size_t end = body.find('\n', pos);
		if (end == std::string_view::npos)
			end = body.size();
		const std::string line = Trim(body.substr(pos, end - pos));
		pos = end + 1;
		if (line.empty())
			continue;
		const size_t eq = line.find('=');
		if (eq == std::string::npos)
			continue;
		const std::string key = Trim(std::string_view(line).substr(0, eq));
		std::string value = Trim(std::string_view(line).substr(eq + 1));
		if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
			value = Unescape(std::string_view(value).substr(1, value.size() - 2));
		rule.meta.emplace_back(key, value);
	}
}

} // namespace

Result<std::vector<YaraRule>, String> ParseYaraRules(std::string_view text) {
	const std::string clean = StripComments(text);
	std::vector<YaraRule> rules;
	size_t pos = 0;
	while (pos < clean.size()) {
		const size_t ruleKw = clean.find("rule", pos);
		if (ruleKw == std::string::npos)
			break;
		const bool boundaryBefore = ruleKw == 0 || !std::isalnum(static_cast<unsigned char>(clean[ruleKw - 1]));
		const bool boundaryAfter = ruleKw + 4 >= clean.size() || !std::isalnum(static_cast<unsigned char>(clean[ruleKw + 4]));
		if (!boundaryBefore || !boundaryAfter) {
			pos = ruleKw + 4;
			continue;
		}
		size_t p = ruleKw + 4;
		while (p < clean.size() && std::isspace(static_cast<unsigned char>(clean[p])))
			++p;
		// Nom.
		const size_t nameStart = p;
		while (p < clean.size() && (std::isalnum(static_cast<unsigned char>(clean[p])) || clean[p] == '_'))
			++p;
		if (p == nameStart)
			return Err("règle YARA sans nom");
		YaraRule rule;
		rule.name = clean.substr(nameStart, p - nameStart);
		// Tags jusqu'à '{'.
		const size_t open = clean.find('{', p);
		if (open == std::string::npos)
			return Err("règle YARA sans corps : " + rule.name);
		{
			std::string_view tagRegion(clean.data() + p, open - p);
			tagRegion = std::string_view(tagRegion.data(), tagRegion.size());
			size_t t = tagRegion.find(':');
			if (t != std::string_view::npos) {
				std::string tags = Trim(tagRegion.substr(t + 1));
				size_t q = 0;
				while (q < tags.size()) {
					while (q < tags.size() && std::isspace(static_cast<unsigned char>(tags[q])))
						++q;
					size_t e = q;
					while (e < tags.size() && !std::isspace(static_cast<unsigned char>(tags[e])))
						++e;
					if (e > q)
						rule.tags.push_back(tags.substr(q, e - q));
					q = e;
				}
			}
		}
		// Corps : accolades équilibrées.
		int depth = 0;
		bool inString = false;
		size_t end = open;
		for (; end < clean.size(); ++end) {
			const char c = clean[end];
			if (inString) {
				if (c == '\\')
					++end;
				else if (c == '"')
					inString = false;
				continue;
			}
			if (c == '"') {
				inString = true;
			} else if (c == '{') {
				++depth;
			} else if (c == '}') {
				--depth;
				if (depth == 0)
					break;
			}
		}
		if (end >= clean.size())
			return Err("règle YARA non fermée : " + rule.name);
		const std::string body = clean.substr(open + 1, end - open - 1);
		// Découpe meta / strings / condition.
		const size_t metaPos = body.find("meta:");
		const size_t stringsPos = body.find("strings:");
		const size_t condPos = body.find("condition:");
		if (stringsPos != std::string::npos) {
			size_t bodyEnd = body.size();
			if (condPos != std::string::npos && condPos > stringsPos)
				bodyEnd = condPos;
			std::string err;
			ParseRuleStrings(std::string_view(body).substr(stringsPos + 8, bodyEnd - stringsPos - 8), rule, err);
			if (!err.empty())
				return Err(String("YARA " + rule.name + " : " + err));
		}
		if (metaPos != std::string::npos) {
			size_t metaEnd = body.size();
			if (stringsPos != std::string::npos && stringsPos > metaPos)
				metaEnd = stringsPos;
			if (condPos != std::string::npos && condPos > metaPos)
				metaEnd = std::min(metaEnd, condPos);
			ParseMeta(std::string_view(body).substr(metaPos + 5, metaEnd - metaPos - 5), rule);
		}
		if (condPos != std::string::npos)
			rule.condition = Trim(std::string_view(body).substr(condPos + 10));
		rules.push_back(std::move(rule));
		pos = end + 1;
	}
	return Ok(std::move(rules));
}

namespace {

bool MatchAt(const uint8_t *data, const YaraPattern &p, bool nocase) {
	// Cas général : motif préfixé (rapide) ou jokers.
	for (size_t i = 0; i < p.bytes.size(); ++i) {
		uint8_t b = data[i];
		if (nocase && b >= 'A' && b <= 'Z')
			b = uint8_t(b + 32);
		uint8_t expected = p.bytes[i];
		if (nocase && expected >= 'A' && expected <= 'Z')
			expected = uint8_t(expected + 32);
		if ((b & p.mask[i]) != (expected & p.mask[i]))
			return false;
	}
	return true;
}

/// Découpe une condition en jetons (`$a`, `and`, `or`, `not`, `any`, `all`, `them`, `of`, nombres, parenthèses).
std::vector<std::string> TokenizeCondition(std::string_view cond) {
	std::vector<std::string> tokens;
	size_t i = 0;
	while (i < cond.size()) {
		const char c = cond[i];
		if (std::isspace(static_cast<unsigned char>(c))) {
			++i;
			continue;
		}
		if (c == '(' || c == ')') {
			tokens.emplace_back(1, c);
			++i;
			continue;
		}
		if (c == '$') {
			size_t j = i + 1;
			while (j < cond.size() && (std::isalnum(static_cast<unsigned char>(cond[j])) || cond[j] == '_' || cond[j] == '*'))
				++j;
			tokens.push_back(Lower(cond.substr(i, j - i)));
			i = j;
			continue;
		}
		if (std::isdigit(static_cast<unsigned char>(c))) {
			size_t j = i;
			while (j < cond.size() && std::isdigit(static_cast<unsigned char>(cond[j])))
				++j;
			tokens.push_back(std::string(cond.substr(i, j - i)));
			i = j;
			continue;
		}
		size_t j = i;
		while (j < cond.size() && (std::isalpha(static_cast<unsigned char>(cond[j])) || cond[j] == '_'))
			++j;
		if (j == i) {
			++i;
			continue;
		}
		tokens.push_back(Lower(cond.substr(i, j - i)));
		i = j;
	}
	return tokens;
}

struct CondEval {
	const std::vector<std::string> &tokens;
	const std::map<std::string, size_t> &counts;
	size_t pos = 0;
	bool error = false;
	std::string errorMessage;

	CondEval(const std::vector<std::string> &t, const std::map<std::string, size_t> &c) : tokens(t), counts(c) {}

	std::set<std::string> SelectStrings(const std::string &pattern) const {
		std::set<std::string> out;
		if (pattern == "them") {
			for (const auto &[id, count] : counts)
				out.insert(id);
		} else if (pattern.ends_with('*')) {
			const std::string prefix = pattern.substr(0, pattern.size() - 1);
			for (const auto &[id, count] : counts)
				if (id.starts_with(prefix))
					out.insert(id);
		} else if (counts.contains(pattern)) {
			out.insert(pattern);
		}
		return out;
	}

	bool Primary() {
		if (pos >= tokens.size()) {
			error = true;
			errorMessage = "condition incomplète";
			return false;
		}
		const std::string tok = tokens[pos];
		if (tok == "(") {
			++pos;
			const bool value = Or();
			if (pos < tokens.size() && tokens[pos] == ")")
				++pos;
			else {
				error = true;
				errorMessage = "parenthèse fermante manquante";
			}
			return value;
		}
		if (tok == "not") {
			++pos;
			return !Primary();
		}
		if (tok == "true" || tok == "false") {
			++pos;
			return tok == "true";
		}
		if (tok == "any" || tok == "all" || tok == "none" || std::isdigit(static_cast<unsigned char>(tok.empty() ? 'a' : tok[0]))) {
			++pos;
			size_t threshold = 0;
			bool all = false, any = false, none = false;
			if (tok == "all") all = true;
			else if (tok == "any") any = true;
			else if (tok == "none") none = true;
			else threshold = size_t(std::strtoul(tok.c_str(), nullptr, 10));
			if (pos < tokens.size() && tokens[pos] == "of") {
				++pos;
				if (pos >= tokens.size()) {
					error = true;
					errorMessage = "identifiant attendu après 'of'";
					return false;
				}
				const auto set = SelectStrings(tokens[pos++]);
				size_t matched = 0;
				for (const std::string &id : set)
					if (counts.at(id) > 0)
						++matched;
				if (all) return set.empty() || matched == set.size();
				if (any) return matched > 0;
				if (none) return matched == 0;
				return matched >= threshold;
			}
			error = true;
			errorMessage = "mot-clé 'of' attendu";
			return false;
		}
		if (tok.starts_with('$')) {
			++pos;
			const auto set = SelectStrings(tok);
			for (const std::string &id : set)
				if (counts.at(id) > 0)
					return true;
			return false;
		}
		error = true;
		errorMessage = "jeton inattendu : " + tok;
		return false;
	}

	bool And() {
		bool value = Primary();
		while (pos < tokens.size() && tokens[pos] == "and") {
			++pos;
			const bool rhs = Primary();
			value = value && rhs;
		}
		return value;
	}

	bool Or() {
		bool value = And();
		while (pos < tokens.size() && tokens[pos] == "or") {
			++pos;
			const bool rhs = And();
			value = value || rhs;
		}
		return value;
	}
};

bool EvaluateCondition(const YaraRule &rule, const std::map<std::string, size_t> &counts) {
	const std::string cond = rule.condition.empty() ? "any of them" : rule.condition;
	const auto tokens = TokenizeCondition(cond);
	if (tokens.empty())
		return !counts.empty();
	CondEval eval(tokens, counts);
	const bool value = eval.Or();
	return eval.error ? false : value;
}

} // namespace

std::vector<YaraMatch> MatchYaraRules(const uint8_t *data, size_t size, const std::vector<YaraRule> &rules, size_t maxMatchesPerString) {
	std::vector<YaraMatch> out;
	for (const YaraRule &rule : rules) {
		std::map<std::string, size_t> counts;
		std::vector<YaraStringMatch> found;
		for (const YaraPattern &p : rule.strings) {
			counts[p.id] = 0;
			if (p.bytes.empty() || p.bytes.size() > size)
				continue;
			const bool nocase = p.nocase && !p.wide;
			const size_t limit = maxMatchesPerString;
			for (size_t i = 0; i + p.bytes.size() <= size; ++i) {
				if (!MatchAt(data + i, p, nocase))
					continue;
				++counts[p.id];
				if (counts[p.id] <= 256)
					found.push_back({p.id, i, p.bytes.size()});
				if (counts[p.id] >= limit)
					break;
			}
		}
		if (!EvaluateCondition(rule, counts))
			continue;
		// Ne garde que les occurrences des motifs effectivement présents.
		YaraMatch m;
		m.rule = rule.name;
		m.tags = rule.tags;
		m.meta = rule.meta;
		for (const YaraStringMatch &s : found)
			if (counts[s.id] > 0 && found.size() <= 512)
				m.strings.push_back(s);
		out.push_back(std::move(m));
	}
	return out;
}

std::vector<YaraMatch> MatchYaraRules(const Binary &binary, const std::vector<YaraRule> &rules, size_t maxMatchesPerString) {
	return MatchYaraRules(binary.Raw().data(), binary.Raw().size(), rules, maxMatchesPerString);
}

std::vector<YaraRule> BuiltinYaraRules() {
	// Règles simples de packers : chaînes magiques bien connues.
	auto textRule = [](const char *name, const char *pattern, const char *description) {
		YaraRule r;
		r.name = name;
		r.meta.emplace_back("description", description);
		YaraPattern p;
		p.id = "$magic";
		p.kind = "text";
		p.source = pattern;
		p.bytes.assign(pattern, pattern + std::strlen(pattern));
		p.mask.assign(p.bytes.size(), 0xff);
		r.strings.push_back(std::move(p));
		r.condition = "any of them";
		return r;
	};
	return {
		textRule("upx", "UPX!", "exécutable compressé UPX"),
		textRule("mpress", "MPRESS1", "exécutable compressé MPRESS"),
		textRule("vmprotect", "VMProtect", "protecteur VMProtect"),
		textRule("themida", ".themida", "protecteur Themida/WinLicense"),
		textRule("pyinstaller", "MEI\x0c\x0b\x0a\x0b\x0e", "archive PyInstaller"),
		textRule("electron", "Electron", "application Electron"),
		textRule("dotnet_cli", "BSJB", "métadonnées .NET (signature BSJB)"),
	};
}

} // namespace rea
