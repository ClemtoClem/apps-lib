// Langages de l'éditeur de code (voir code_language.hpp).
#include "voxelia/studio/code_language.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <format>
#include <fstream>
#include <set>

#include <core/string.hpp>
#include <dataio/json.hpp>
#include <i18n/i18n.hpp>
#include <sdl3/io/process.hpp>

namespace voxelia::studio {

namespace {

struct ApiFunction {
	std::string_view name, params, result;
};
#include "glsl_api.inc"

constexpr std::string_view kCppKeywords[] = {"alignas", "auto", "break", "case", "catch", "class", "concept", "const", "consteval", "constexpr", "constinit", "continue",
											 "co_await", "co_return", "co_yield", "decltype", "default", "delete", "do", "else", "enum", "explicit", "extern", "false",
											 "final", "for", "friend", "goto", "if", "inline", "mutable", "namespace", "new", "noexcept", "nullptr", "operator", "override",
											 "private", "protected", "public", "requires", "return", "sizeof", "static", "static_assert", "static_cast", "struct", "switch",
											 "template", "this", "thread_local", "throw", "true", "try", "typename", "union", "using", "virtual", "volatile", "while"};
constexpr std::string_view kCppTypes[] = {"void", "bool", "char", "short", "int", "long", "signed", "unsigned", "float", "double", "size_t", "int8_t", "int16_t", "int32_t",
										  "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "string", "string_view", "vector", "array", "map", "set", "optional",
										  "span", "function", "Args", "BlockId", "Cell", "Entity", "Event", "List", "Map", "Value", "Vec3"};
constexpr std::string_view kGlslKeywords[] = {"if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue", "return", "discard", "struct", "const", "in",
											  "out", "inout", "uniform", "buffer", "shared", "layout", "location", "set", "binding", "push_constant", "std140", "std430", "flat",
											  "smooth", "noperspective", "centroid", "readonly", "writeonly", "precision", "highp", "mediump", "lowp", "true", "false"};
constexpr std::string_view kGlslTypes[] = {"void", "bool", "int", "uint", "float", "double", "vec2", "vec3", "vec4", "ivec2", "ivec3", "ivec4", "uvec2", "uvec3", "uvec4", "bvec2",
										   "bvec3", "bvec4", "mat2", "mat3", "mat4", "mat3x4", "mat4x3", "sampler2D", "sampler3D", "samplerCube", "sampler2DArray",
										   "sampler2DShadow", "sampler2DArrayShadow", "image2D", "texture2D", "sampler"};
constexpr std::string_view kGlslBuiltins[] = {"gl_Position", "gl_FragCoord", "gl_VertexIndex", "gl_InstanceIndex", "gl_FrontFacing", "gl_FragDepth", "gl_PointSize"};
constexpr std::string_view kObjKeywords[] = {"v", "vt", "vn", "vp", "f", "l", "p", "o", "g", "s", "usemtl", "mtllib"};
constexpr std::string_view kMtlKeywords[] = {"newmtl", "Ka", "Kd", "Ks", "Ke", "Ns", "Ni", "d", "Tr", "Tf", "illum", "map_Ka", "map_Kd", "map_Ks", "map_Ke", "map_Ns", "map_d",
											 "map_Bump", "map_bump", "bump", "disp", "refl", "norm", "Pr", "Pm", "map_Pr", "map_Pm"};
/// Champs des définitions des plugins (voir plugins/README.md).
constexpr std::string_view kJsonFields[] = {"type", "id", "displayName", "description", "tags", "graphics", "material", "texture", "textures", "top", "bottom", "side", "north",
											"south", "east", "west", "tint", "biomeTint", "reflectivity", "light", "gameplay", "hardness", "blastResistance", "tool", "solid",
											"physics", "collision", "shape", "fixed", "surface", "slipperiness", "speed", "viscosity", "liquid", "range", "tick", "renewable",
											"flowingTexture", "simulation", "falling", "enabled", "sounds", "nodebox", "interact", "toggle", "action", "call", "orientation", "climate",
											"temperature", "humidity", "terrain", "height", "variation", "roughness", "blocks", "subsurface", "filler", "underwater",
											"decorations", "structure", "chance", "on", "layers", "palette", "anchor", "maxStack", "icon", "schemaVersion"};

enum State : int { kNormal = 0, kBlockComment = 1, kFence = 2, kMacro = 3 };

bool IdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool Ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool Digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

template <size_t N> bool In(const std::string_view (&list)[N], std::string_view word) { return std::ranges::find(list, word) != std::end(list); }

size_t SkipSpaces(std::string_view s, size_t p) {
	while (p < s.size() && (s[p] == ' ' || s[p] == '\t'))
		++p;
	return p;
}

std::vector<std::string_view> Words(std::string_view line) {
	std::vector<std::string_view> out;
	for (size_t p = SkipSpaces(line, 0); p < line.size(); p = SkipSpaces(line, p)) {
		const size_t e = std::min(line.find_first_of(" \t", p), line.size());
		out.push_back(line.substr(p, e - p));
		p = e;
	}
	return out;
}

std::vector<std::string_view> SplitLines(std::string_view text) {
	std::vector<std::string_view> out;
	for (size_t p = 0; p <= text.size();) {
		const size_t e = std::min(text.find('\n', p), text.size());
		std::string_view l = text.substr(p, e - p);
		if (l.ends_with('\r'))
			l.remove_suffix(1);
		out.push_back(l);
		p = e + 1;
	}
	return out;
}

bool Number(std::string_view w, double *out = nullptr) {
	const std::string s(w);
	char *end = nullptr;
	const double v = std::strtod(s.c_str(), &end);
	if (out)
		*out = v;
	return !s.empty() && *end == '\0';
}

int TokenizeMarkdown(std::string_view line, int state, std::vector<Token> &out) {
	const size_t first = SkipSpaces(line, 0);
	if (line.substr(first).starts_with("```")) {
		out.push_back({0, line.size(), TokenKind::Preprocessor});
		return state == kFence ? kNormal : kFence;
	}
	if (state == kFence) {
		out.push_back({0, line.size(), TokenKind::String});
		return kFence;
	}
	if (first < line.size() && line[first] == '#') {
		out.push_back({0, line.size(), TokenKind::Heading});
		return kNormal;
	}
	size_t p = 0, plain = 0;
	auto emit = [&](size_t end, TokenKind kind) {
		if (p > plain)
			out.push_back({plain, p, TokenKind::Text});
		out.push_back({p, end, kind});
		p = plain = end;
	};
	if (first < line.size() && (line[first] == '-' || line[first] == '*' || line[first] == '>' || line[first] == '|') && (first + 1 >= line.size() || line[first + 1] == ' ')) {
		p = first;
		emit(first + 1, TokenKind::Keyword);
	}
	while (p < line.size()) {
		if (line[p] == '`') {
			if (const size_t e = line.find('`', p + 1); e != std::string_view::npos) {
				emit(e + 1, TokenKind::String);
				continue;
			}
		} else if (line.substr(p, 2) == "**") {
			if (const size_t e = line.find("**", p + 2); e != std::string_view::npos) {
				emit(e + 2, TokenKind::Emphasis);
				continue;
			}
		} else if (line[p] == '[') {
			if (const size_t close = line.find("](", p); close != std::string_view::npos)
				if (const size_t e = line.find(')', close); e != std::string_view::npos) {
					emit(e + 1, TokenKind::Link);
					continue;
				}
		}
		++p;
	}
	if (p > plain)
		out.push_back({plain, p, TokenKind::Text});
	return kNormal;
}

/// Texte sans commentaires, chaînes ni directives (remplacés par des espaces) : repérage des accolades.
std::string Blank(Language language, std::string_view text) {
	std::string out;
	int state = kNormal;
	std::vector<Token> tokens;
	for (const std::string_view line : SplitLines(text)) {
		tokens.clear();
		state = Tokenize(language, line, state, tokens);
		std::string l(line);
		for (const Token &t : tokens)
			if (t.kind == TokenKind::Comment || t.kind == TokenKind::String || (language == Language::Cpp && t.kind == TokenKind::Preprocessor))
				std::fill(l.begin() + std::ptrdiff_t(t.begin), l.begin() + std::ptrdiff_t(t.end), ' ');
		out += l;
		out += '\n';
	}
	return out;
}

void CheckBrackets(Language language, std::string_view text, std::vector<Diagnostic> &out) {
	struct Open {
		char c;
		int line, column;
	};
	std::vector<Open> stack;
	int line = 0, column = 0;
	for (const char c : Blank(language, text)) {
		if (c == '\n') {
			++line;
			column = 0;
			continue;
		}
		if (c == '(' || c == '[' || c == '{')
			stack.push_back({c, line, column});
		if (c == ')' || c == ']' || c == '}') {
			const char want = c == ')' ? '(' : c == ']' ? '[' : '{';
			if (stack.empty() || stack.back().c != want) {
				out.push_back({line, column, false, i18n::Msg("studio.lint.unexpected_bracket", std::string(1, c))});
				return;
			}
			stack.pop_back();
		}
		++column;
	}
	if (!stack.empty())
		out.push_back({stack.back().line, stack.back().column, false, i18n::Msg("studio.lint.unclosed_bracket", std::string(1, stack.back().c))});
}

void DiagnoseGlsl(std::string_view text, const std::filesystem::path &file, std::vector<Diagnostic> &out) {
	CheckBrackets(Language::Glsl, text, out);
	const auto lines = SplitLines(text);
	const std::string code = Blank(Language::Glsl, text);
	const auto codeLines = SplitLines(code);
	const auto ext = file.extension();
	const bool stage = ext == ".vert" || ext == ".frag" || ext == ".comp";
	size_t first = 0;
	while (first < codeLines.size() && SkipSpaces(codeLines[first], 0) >= codeLines[first].size())
		++first;
	if (stage && (first >= lines.size() || !lines[first].substr(SkipSpaces(lines[first], 0)).starts_with("#version")))
		out.push_back({int(std::min(first, lines.size() - 1)), 0, true, i18n::Msg("studio.lint.glsl.no_version")});
	if (stage && code.find("main") == std::string::npos)
		out.push_back({0, 0, false, i18n::Msg("studio.lint.glsl.no_main")});
	// Instruction sans « ; » : la ligne suivante commence une nouvelle instruction.
	int depth = 0;
	for (size_t i = 0; i < codeLines.size(); ++i) {
		std::string_view l = codeLines[i];
		const size_t a = SkipSpaces(l, 0);
		const size_t b = l.find_last_not_of(" \t");
		const bool blank = a >= l.size() || l[a] == '#';
		const int before = depth;
		if (!blank)
			for (const char c : l)
				depth += c == '(' || c == '[' ? 1 : c == ')' || c == ']' ? -1 : 0;
		if (blank || depth != 0 || before != 0)
			continue;
		const char last = l[b];
		if (!Ident(last) && last != ')' && last != ']')
			continue;
		size_t next = i + 1;
		while (next < codeLines.size() && (SkipSpaces(codeLines[next], 0) >= codeLines[next].size()))
			++next;
		if (next >= codeLines.size())
			continue;
		const std::string_view n = codeLines[next].substr(SkipSpaces(codeLines[next], 0));
		const auto words = Words(l);
		const bool control = words[0].starts_with("if") || words[0].starts_with("for") || words[0].starts_with("while") || words[0] == "else" || words[0].starts_with("switch") ||
							 words[0] == "do" || words[0].starts_with("layout");
		if (!control && (IdentStart(n[0]) || n[0] == '}') && !n.starts_with("else"))
			out.push_back({int(i), int(b), false, i18n::Msg("studio.lint.missing_semicolon")});
	}
}

void DiagnoseObj(std::string_view text, std::vector<Diagnostic> &out) {
	const auto lines = SplitLines(text);
	size_t total[3] = {0, 0, 0}; // v, vt, vn du fichier entier
	for (const std::string_view l : lines) {
		const auto w = Words(l);
		if (!w.empty())
			for (size_t k = 0; k < 3; ++k)
				total[k] += w[0] == (k == 0 ? "v" : k == 1 ? "vt" : "vn");
	}
	size_t seen[3] = {0, 0, 0};
	for (size_t i = 0; i < lines.size() && out.size() < 100; ++i) {
		const auto w = Words(lines[i].substr(0, lines[i].find('#')));
		if (w.empty())
			continue;
		const auto at = [&](std::string_view word) { return int(word.data() - lines[i].data()); };
		if (!In(kObjKeywords, w[0])) {
			out.push_back({int(i), at(w[0]), true, i18n::Msg("studio.lint.obj.unknown_statement", w[0])});
			continue;
		}
		const bool v = w[0] == "v", vt = w[0] == "vt", vn = w[0] == "vn";
		if (v || vt || vn) {
			++seen[v ? 0 : vt ? 1 : 2];
			const size_t need = vt ? 2 : 3;
			if (w.size() - 1 < need)
				out.push_back({int(i), at(w[0]), false, i18n::Msg("studio.lint.obj.values_expected", w[0], need, w.size() - 1)});
			for (size_t k = 1; k < w.size(); ++k)
				if (!Number(w[k])) {
					out.push_back({int(i), at(w[k]), false, i18n::Msg("studio.lint.not_a_number", w[k])});
					break;
				}
		} else if (w[0] == "f") {
			if (w.size() < 4)
				out.push_back({int(i), 0, false, i18n::Msg("studio.lint.obj.face_too_small")});
			for (size_t k = 1; k < w.size(); ++k) {
				size_t p = 0;
				for (size_t part = 0; part < 3 && p <= w[k].size(); ++part) {
					const size_t e = std::min(w[k].find('/', p), w[k].size());
					const std::string_view index = w[k].substr(p, e - p);
					p = e + 1;
					if (index.empty() && part == 1)
						continue;
					double value = 0;
					if (!Number(index, &value) || value == 0.0) {
						out.push_back({int(i), at(w[k]), false, i18n::Msg("studio.lint.obj.bad_index", w[k])});
						break;
					}
					const double count = double(value < 0 ? seen[part] : total[part]);
					if (std::abs(value) > count) {
						out.push_back({int(i), at(w[k]), false, i18n::Msg("studio.lint.obj.index_out_of_range", index, part == 0 ? "v" : part == 1 ? "vt" : "vn", count)});
						break;
					}
				}
			}
		}
	}
}

void DiagnoseMtl(std::string_view text, const std::filesystem::path &file, std::vector<Diagnostic> &out) {
	const auto lines = SplitLines(text);
	bool material = false;
	for (size_t i = 0; i < lines.size(); ++i) {
		const auto w = Words(lines[i].substr(0, lines[i].find('#')));
		if (w.empty())
			continue;
		const auto at = [&](std::string_view word) { return int(word.data() - lines[i].data()); };
		if (!In(kMtlKeywords, w[0])) {
			out.push_back({int(i), at(w[0]), true, i18n::Msg("studio.lint.obj.unknown_statement", w[0])});
			continue;
		}
		if (w[0] == "newmtl") {
			material = true;
			if (w.size() < 2)
				out.push_back({int(i), 0, false, i18n::Msg("studio.lint.mtl.name_expected")});
			continue;
		}
		if (!material)
			out.push_back({int(i), 0, false, i18n::Msg("studio.lint.mtl.before_newmtl")});
		if (w[0].starts_with("map_") || w[0] == "bump" || w[0] == "norm" || w[0] == "disp") {
			std::error_code ec;
			if (w.size() < 2 || !std::filesystem::exists(file.parent_path() / std::string(w.back()), ec))
				out.push_back({int(i), at(w.back()), true, i18n::Msg("studio.lint.missing_file", w.back())});
		} else if (w[0].starts_with('K')) {
			if (w.size() < 4)
				out.push_back({int(i), at(w[0]), false, i18n::Msg("studio.lint.obj.values_expected", w[0], 3, w.size() - 1)});
			for (size_t k = 1; k < w.size(); ++k)
				if (!Number(w[k]))
					out.push_back({int(i), at(w[k]), false, i18n::Msg("studio.lint.not_a_number", w[k])});
		}
	}
}

void DiagnoseMarkdown(std::string_view text, const std::filesystem::path &file, std::vector<Diagnostic> &out) {
	const auto lines = SplitLines(text);
	int fence = -1;
	for (size_t i = 0; i < lines.size(); ++i) {
		const std::string_view l = lines[i];
		const size_t a = SkipSpaces(l, 0);
		if (l.substr(a).starts_with("```")) {
			fence = fence < 0 ? int(i) : -1;
			continue;
		}
		if (fence >= 0)
			continue;
		if (const size_t text0 = l.find_first_not_of('#'); l.starts_with('#') && text0 != std::string_view::npos && text0 <= 6 && l[text0] != ' ')
			out.push_back({int(i), int(text0), true, i18n::Msg("studio.lint.md.heading_space")});
		for (size_t p = l.find("]("); p != std::string_view::npos; p = l.find("](", p + 2)) {
			const size_t e = l.find(')', p);
			if (e == std::string_view::npos)
				break;
			std::string target(l.substr(p + 2, e - p - 2));
			target = target.substr(0, target.find_first_of("# "));
			if (target.empty() || target.find(':') != std::string::npos)
				continue;
			std::error_code ec;
			if (!std::filesystem::exists(file.parent_path() / target, ec))
				out.push_back({int(i), int(p + 2), true, i18n::Msg("studio.lint.missing_file", target)});
		}
	}
	if (fence >= 0)
		out.push_back({fence, 0, false, i18n::Msg("studio.lint.md.unclosed_fence")});
}

std::vector<std::string> SplitParams(std::string_view params) {
	std::vector<std::string> out;
	std::string cur;
	int depth = 0;
	for (const char c : params) {
		if (c == ',' && depth == 0) {
			out.emplace_back(StringView(cur).Trim());
			cur.clear();
			continue;
		}
		depth += c == '(' || c == '{' || c == '[' || c == '<' ? 1 : c == ')' || c == '}' || c == ']' || c == '>' ? -1 : 0;
		cur += c;
	}
	if (const std::string last(StringView(cur).Trim()); !last.empty())
		out.push_back(last);
	return out;
}

/// Commentaire qui précède la ligne `line`, sans ses marques.
std::string DocAbove(std::span<const std::string_view> lines, size_t line) {
	size_t top = line;
	while (top > 0 && lines[top - 1].substr(SkipSpaces(lines[top - 1], 0)).starts_with("//"))
		--top;
	std::string doc;
	for (size_t k = top; k < line; ++k) {
		std::string_view c = lines[k].substr(SkipSpaces(lines[k], 0));
		c.remove_prefix(std::min(c.find_first_not_of("/ "), c.size()));
		if (!c.starts_with("──")) // titre de section
			doc += (doc.empty() ? "" : " ") + std::string(c);
	}
	return doc;
}

/// Dernier mot « nom » ou « classe::nom » de `s` ; `begin` : sa position.
std::string_view LastName(std::string_view s, size_t &begin) {
	const size_t end = std::min(s.find_last_not_of(" \t\n") + 1, s.size());
	begin = end;
	while (begin > 0 && (Ident(s[begin - 1]) || s[begin - 1] == ':'))
		--begin;
	return s.substr(begin, end - begin);
}

/// Type de retour écrit avant un nom, sans attributs ni spécificateurs.
std::string ResultType(std::string_view s) {
	std::string out;
	for (size_t p = 0; p < s.size();) {
		if (s.substr(p, 2) == "[[") {
			p = std::min(s.find("]]", p), s.size() - 2) + 2;
			continue;
		}
		if (s.substr(p).starts_with("template")) {
			int depth = 0;
			for (p = std::min(s.find('<', p), s.size()); p < s.size(); ++p) {
				depth += s[p] == '<' ? 1 : s[p] == '>' ? -1 : 0;
				if (depth == 0)
					break;
			}
			++p;
			continue;
		}
		out += s[p] == '\n' || s[p] == '\t' ? ' ' : s[p];
		++p;
	}
	std::string kept;
	for (const std::string_view w : Words(out))
		if (w != "inline" && w != "static" && w != "constexpr" && w != "consteval" && w != "virtual" && w != "explicit" && w != "friend" && w != "extern")
			kept += (kept.empty() ? "" : " ") + std::string(w);
	return kept;
}

/// Fonctions déclarées ou définies hors des corps de fonctions, nommées avec leur espace de noms ou leur
/// classe (« world::Fill ») ; ceux du SDK (`voxelia::sdk`) sont sous-entendus, `detail` est ignoré.
std::vector<Symbol> ParseCpp(std::string_view text, const std::filesystem::path &file) {
	std::vector<Symbol> out;
	const std::string code = Blank(Language::Cpp, text);
	const auto lines = SplitLines(text);
	std::string plain; // même découpage que `code`, avec ses chaînes
	for (const std::string_view l : lines)
		(plain += l) += '\n';
	struct Scope {
		std::string prefix;
		bool skip = false;
	};
	std::vector<Scope> scopes{{}};
	const auto record = [&](size_t begin, size_t open) {
		size_t at = 0;
		const std::string_view head = std::string_view(code).substr(begin, open - begin);
		const std::string_view name = LastName(head, at);
		const std::string result = ResultType(head.substr(0, at));
		if (name.empty() || !IdentStart(name[0]) || result.empty() || head.find("operator") != std::string_view::npos || head.find('=') != std::string_view::npos ||
			In(kCppKeywords, name) || result == "return" || result == "using" || result.starts_with("requires"))
			return;
		int depth = 0;
		size_t close = open;
		for (; close < code.size(); ++close)
			if ((depth += code[close] == '(' ? 1 : code[close] == ')' ? -1 : 0) == 0)
				break;
		Symbol s;
		s.name = scopes.back().prefix + std::string(name);
		s.params = plain.substr(open + 1, std::min(close, plain.size()) - open - 1);
		s.result = result == "void" ? std::string() : result;
		s.file = file;
		s.line = int(std::count(code.begin(), code.begin() + std::ptrdiff_t(begin + at), '\n'));
		size_t first = begin;
		while (first < code.size() && std::isspace(static_cast<unsigned char>(code[first])))
			++first;
		s.doc = DocAbove(lines, size_t(std::count(code.begin(), code.begin() + std::ptrdiff_t(first), '\n')));
		out.push_back(std::move(s));
	};
	size_t begin = 0, open = std::string::npos; // début de la déclaration, sa première parenthèse
	int parens = 0;
	for (size_t p = 0; p < code.size(); ++p) {
		const char c = code[p];
		if (scopes.back().skip) { // corps : seules les accolades comptent
			if (c == '{')
				scopes.push_back({{}, true});
			else if (c == '}')
				scopes.pop_back(), begin = p + 1;
			continue;
		}
		if (c == '(' && parens++ == 0 && open == std::string::npos)
			open = p;
		else if (c == ')')
			parens = std::max(0, parens - 1);
		if (parens > 0)
			continue;
		if (c == ';') {
			if (open != std::string::npos)
				record(begin, open);
		} else if (c == '{') {
			const std::string_view head = std::string_view(code).substr(begin, p - begin);
			std::vector<std::string_view> words;
			const std::string flat = ResultType(head);
			words = Words(flat);
			Scope scope{scopes.back().prefix, true};
			if (open != std::string::npos) {
				record(begin, open);
			} else if (!words.empty() && (words[0] == "namespace" || words[0] == "struct" || words[0] == "class")) {
				const std::string name(words.size() > 1 ? words[1] : std::string_view());
				scope.skip = name.ends_with("detail");
				if (!name.empty() && !name.starts_with("voxelia"))
					scope.prefix += name + "::";
			}
			scopes.push_back(std::move(scope));
		} else if (c == '}') {
			if (scopes.size() > 1)
				scopes.pop_back();
		} else if (c != ':' || code.substr(begin, p - begin).find_first_of("(") != std::string::npos || (p + 1 < code.size() && code[p + 1] == ':') || code[p - 1] == ':') {
			continue; // « public: » termine aussi une déclaration
		}
		begin = p + 1;
		open = std::string::npos;
	}
	return out;
}

} // namespace

Language LanguageOf(const std::filesystem::path &file) {
	const std::string ext = String(file.extension().string()).ToLower().CStr();
	if (ext == ".cpp" || ext == ".hpp" || ext == ".h")
		return Language::Cpp;
	if (ext == ".json")
		return Language::Json;
	if (ext == ".vert" || ext == ".frag" || ext == ".comp" || ext == ".glsl")
		return Language::Glsl;
	if (ext == ".obj")
		return Language::Obj;
	if (ext == ".mtl")
		return Language::Mtl;
	if (ext == ".md")
		return Language::Markdown;
	return Language::Text;
}

bool IsCodeFile(const std::filesystem::path &file) { return LanguageOf(file) != Language::Text || file.extension() == ".txt"; }

std::string_view LanguageName(Language language) noexcept {
	static constexpr std::string_view kNames[] = {"Text", "C++", "JSON", "GLSL", "OBJ", "MTL", "Markdown"};
	return kNames[size_t(language)];
}

std::string_view LineComment(Language language) noexcept {
	switch (language) {
	case Language::Obj:
	case Language::Mtl: return "#";
	case Language::Cpp:
	case Language::Json:
	case Language::Glsl: return "//";
	default: return {};
	}
}

int Tokenize(Language language, std::string_view line, int state, std::vector<Token> &out) {
	if (line.empty())
		return state;
	if (language == Language::Markdown)
		return TokenizeMarkdown(line, state, out);
	if (language == Language::Text) {
		out.push_back({0, line.size(), TokenKind::Text});
		return kNormal;
	}
	const bool cpp = language == Language::Cpp, glsl = language == Language::Glsl, json = language == Language::Json;
	const bool mesh = language == Language::Obj || language == Language::Mtl;
	size_t p = 0;
	if (state == kBlockComment) {
		const size_t e = line.find("*/");
		if (e == std::string_view::npos) {
			out.push_back({0, line.size(), TokenKind::Comment});
			return kBlockComment;
		}
		out.push_back({0, e + 2, TokenKind::Comment});
		p = e + 2;
	}
	if ((glsl || cpp) && p == 0)
		if (const size_t a = SkipSpaces(line, 0); state == kMacro || (a < line.size() && line[a] == '#')) {
			const size_t e = std::min(line.find("//", a), line.size());
			out.push_back({0, e, TokenKind::Preprocessor});
			if (e < line.size())
				out.push_back({e, line.size(), TokenKind::Comment});
			return cpp && line.ends_with('\\') ? kMacro : kNormal;
		}
	while (p < line.size()) {
		size_t e = p + 1;
		TokenKind kind = TokenKind::Text;
		const char c = line[p];
		if ((mesh && c == '#') || (!mesh && line.substr(p, 2) == "//")) {
			e = line.size();
			kind = TokenKind::Comment;
		} else if ((glsl || json || cpp) && line.substr(p, 2) == "/*") {
			const size_t close = line.find("*/", p + 2);
			if (close == std::string_view::npos) {
				out.push_back({p, line.size(), TokenKind::Comment});
				return kBlockComment;
			}
			e = close + 2;
			kind = TokenKind::Comment;
		} else if ((cpp || json) && (c == '"' || (c == '\'' && cpp))) {
			while (e < line.size() && line[e] != c)
				e += line[e] == '\\' ? 2u : 1u;
			e = std::min(e + 1, line.size());
			const size_t after = SkipSpaces(line, e);
			kind = json && after < line.size() && line[after] == ':' ? TokenKind::Property : TokenKind::String;
		} else if (Digit(c) || ((mesh || json) && (c == '-' || c == '.') && e < line.size() && (Digit(line[e]) || line[e] == '.'))) {
			while (e < line.size() && (std::isalnum(static_cast<unsigned char>(line[e])) || line[e] == '.' || (cpp && line[e] == '\'') || (mesh && (line[e] == '-' || line[e] == '/'))))
				++e;
			kind = TokenKind::Number;
		} else if (IdentStart(c)) {
			while (e < line.size() && Ident(line[e]))
				++e;
			const std::string_view word = line.substr(p, e - p);
			const bool call = SkipSpaces(line, e) < line.size() && line[SkipSpaces(line, e)] == '(';
			if (cpp)
				kind = In(kCppKeywords, word) ? TokenKind::Keyword : line.substr(e, 2) == "::" ? TokenKind::Module : In(kCppTypes, word) ? TokenKind::Type : call ? TokenKind::Function : TokenKind::Text;
			else if (glsl)
				kind = In(kGlslTypes, word) ? TokenKind::Type : In(kGlslKeywords, word) ? TokenKind::Keyword : In(kGlslBuiltins, word) ? TokenKind::Module : call ? TokenKind::Function : TokenKind::Text;
			else if (json)
				kind = word == "true" || word == "false" || word == "null" ? TokenKind::Keyword : TokenKind::Text;
			else if (SkipSpaces(line, 0) == p)
				kind = In(kObjKeywords, word) || In(kMtlKeywords, word) ? TokenKind::Keyword : TokenKind::Text;
			else
				kind = TokenKind::String;
		} else if (std::string_view("{}()[]").find(c) != std::string_view::npos) {
			kind = TokenKind::Punctuation;
		} else { // regroupe le reste (espaces, opérateurs, UTF-8)
			while (e < line.size() && !Ident(line[e]) && std::string_view("{}()[]\"'#/-.").find(line[e]) == std::string_view::npos)
				++e;
		}
		out.push_back({p, e, kind});
		p = e;
	}
	return kNormal;
}

std::vector<Diagnostic> Diagnose(Language language, std::string_view text, const std::filesystem::path &file) {
	std::vector<Diagnostic> out;
	switch (language) {
	case Language::Json:
		if (auto r = dataio::ParseJson(text); !r)
			out.push_back({r.Error().line - 1, std::max(0, r.Error().column - 1), false, std::string(r.Error().Format())});
		break;
	case Language::Cpp: CheckBrackets(language, text, out); break; // le reste : compilation du plugin
	case Language::Glsl: DiagnoseGlsl(text, file, out); break;
	case Language::Obj: DiagnoseObj(text, out); break;
	case Language::Mtl: DiagnoseMtl(text, file, out); break;
	case Language::Markdown: DiagnoseMarkdown(text, file, out); break;
	case Language::Text: break;
	}
	std::ranges::stable_sort(out, {}, &Diagnostic::line);
	return out;
}

std::vector<Diagnostic> CompileShader(std::string_view text, const std::filesystem::path &file) {
	std::vector<Diagnostic> out;
	const std::string ext = file.extension().string();
	if (ext != ".vert" && ext != ".frag" && ext != ".comp")
		return out;
	std::error_code ec;
	const std::filesystem::path source = std::filesystem::temp_directory_path(ec) / ("voxelia_studio_shader" + ext);
	std::ofstream(source, std::ios::binary | std::ios::trunc) << text;
	sdl3::ProcessOptions options;
	options.args = {"glslc", "--target-env=vulkan1.1", "-I", String(file.parent_path().string()), String(source.string()), "-o", "-"};
	options.stdoutMode = sdl3::ProcessIO::APP;
	auto r = sdl3::Process::Run(options);
	std::filesystem::remove(source, ec);
	if (!r || r.Value().exitCode == 0) // pas de compilateur, ou rien à signaler
		return out;
	const std::string log(r.Value().data.begin(), r.Value().data.end());
	const std::string prefix = source.string() + ":";
	for (const std::string_view l : SplitLines(log)) {
		if (!l.starts_with(prefix))
			continue;
		const std::string rest(l.substr(prefix.size())); // « 12: error: … »
		const int line = std::atoi(rest.c_str());
		const size_t colon = rest.find(": ");
		if (line > 0 && colon != std::string::npos)
			out.push_back({line - 1, 0, rest.find("warning:") != std::string::npos, rest.substr(colon + 2)});
	}
	return out;
}

std::vector<CompilerMessage> ParseCompilerOutput(std::string_view log) {
	std::vector<CompilerMessage> out;
	for (const std::string_view l : SplitLines(log)) {
		// « chemin:ligne:colonne: error: message »
		size_t at = std::string_view::npos;
		bool warning = false;
		for (const std::string_view mark : {": fatal error: ", ": error: ", ": warning: "})
			if (at = l.find(mark); at != std::string_view::npos) {
				warning = mark == ": warning: ";
				break;
			}
		if (at == std::string_view::npos)
			continue;
		const size_t column = l.rfind(':', at - 1);
		const size_t line = column == std::string_view::npos || column == 0 ? column : l.rfind(':', column - 1);
		double lineNumber = 0, columnNumber = 0;
		if (line == std::string_view::npos || !Number(l.substr(line + 1, column - line - 1), &lineNumber) || !Number(l.substr(column + 1, at - column - 1), &columnNumber))
			continue;
		out.push_back({std::string(l.substr(SkipSpaces(l, 0), line - SkipSpaces(l, 0))),
					   {std::max(0, int(lineNumber) - 1), std::max(0, int(columnNumber) - 1), warning, std::string(l.substr(l.find(": ", at + 2) + 2))}});
	}
	return out;
}

std::vector<Symbol> ParseSymbols(Language language, std::string_view text, const std::filesystem::path &file) {
	if (language == Language::Cpp)
		return ParseCpp(text, file);
	std::vector<Symbol> out;
	if (language != Language::Glsl)
		return out;
	const auto lines = SplitLines(text);
	const std::string code = Blank(language, text);
	const auto clean = SplitLines(code);
	for (size_t i = 0; i < lines.size() && i < clean.size(); ++i) {
		const std::string_view l = clean[i];
		const auto w = Words(l);
		if (w.size() < 2 || l.starts_with(' ') || l.starts_with('\t') || !In(kGlslTypes, w[0]))
			continue;
		const size_t open = l.find('('), close = open == std::string_view::npos ? open : l.find(')', open);
		if (close == std::string_view::npos)
			continue;
		size_t at = 0;
		const std::string_view name = LastName(l.substr(0, open), at);
		if (name.empty() || at < w[0].size())
			continue;
		out.push_back({std::string(name), std::string(l.substr(open + 1, close - open - 1)), DocAbove(lines, i), file, int(i), w[0] == "void" ? std::string() : std::string(w[0])});
	}
	return out;
}

const Symbol *FindSymbol(std::span<const Symbol> symbols, std::string_view name) {
	const Symbol *suffix = nullptr;
	const std::string tail = std::format("::{}", name.substr(name.rfind('.') + 1)); // « ev.Str » : une méthode de n'importe quelle classe
	for (const Symbol &s : symbols) {
		if (s.name == name)
			return &s;
		if (!suffix && s.name.ends_with(tail))
			suffix = &s;
	}
	return suffix;
}

size_t MemberStart(std::string_view name) {
	const size_t scope = name.rfind(':'), member = name.rfind('.');
	return std::max(scope == std::string_view::npos ? 0 : scope + 1, member == std::string_view::npos ? 0 : member + 1);
}

std::vector<std::string> CompleteSymbols(std::span<const Symbol> symbols, std::string_view prefix) {
	const size_t start = MemberStart(prefix);
	const std::string_view scope = prefix.substr(0, start), typed = prefix.substr(start);
	std::set<std::string> found;
	for (const Symbol &s : symbols) {
		if (scope.ends_with('.')) { // membre d'un objet : son type est inconnu, toutes les méthodes sont proposées
			const size_t m = MemberStart(s.name);
			if (m > 0 && std::isupper(static_cast<unsigned char>(s.name[0])) && std::string_view(s.name).substr(m).starts_with(typed))
				found.insert(s.name.substr(m));
			continue;
		}
		const size_t at = s.name.starts_with(scope) ? 0 : scope.empty() ? std::string::npos : s.name.find("::" + std::string(scope));
		if (at == std::string::npos)
			continue;
		const std::string_view rest = std::string_view(s.name).substr(at + (at ? 2 : 0) + scope.size());
		if (rest.starts_with(typed) && !(typed.empty() && scope.empty()))
			found.emplace(rest.substr(0, rest.find("::"))); // une fonction, ou l'espace de noms qui la contient
	}
	return {found.begin(), found.end()};
}

std::string Signature::Text() const {
	std::string out = name + "(";
	for (size_t i = 0; i < params.size(); ++i)
		out += (i ? ", " : "") + params[i];
	out += ")";
	return result.empty() ? out : out + " → " + result;
}

std::optional<Signature> FindSignature(Language language, std::string_view name, std::span<const Symbol> symbols) {
	if (language != Language::Cpp && language != Language::Glsl)
		return std::nullopt;
	if (const Symbol *s = FindSymbol(symbols, name))
		return Signature{s->name, SplitParams(s->params), s->result, s->doc};
	if (language == Language::Glsl)
		if (const auto it = std::ranges::find(kGlslApi, name, &ApiFunction::name); it != std::end(kGlslApi))
			return Signature{std::string(name), SplitParams(it->params), std::string(it->result), {}};
	return std::nullopt;
}

std::optional<CallSite> FindCall(Language language, std::span<const std::string> lines, size_t line, size_t column) {
	if ((language != Language::Cpp && language != Language::Glsl) || line >= lines.size())
		return std::nullopt;
	int depth = 0, commas = 0;
	const size_t last = line >= 40 ? line - 40 : 0;
	std::vector<Token> tokens;
	for (size_t y = line + 1; y-- > last;) {
		std::string l = lines[y].substr(0, y == line ? std::min(column, lines[y].size()) : lines[y].size());
		tokens.clear();
		(void)Tokenize(language, l, kNormal, tokens);
		for (const Token &t : tokens)
			if (t.kind == TokenKind::Comment || t.kind == TokenKind::String)
				std::fill(l.begin() + std::ptrdiff_t(t.begin), l.begin() + std::ptrdiff_t(t.end), ' ');
		for (size_t x = l.size(); x-- > 0;) {
			const char c = l[x];
			if (c == ')' || c == ']' || c == '}') {
				++depth;
			} else if (c == '[' || c == '{') {
				if (depth-- == 0) { // dans une table ou une fonction passée en argument : virgules de l'intérieur
					depth = 0;
					commas = 0;
				}
			} else if (c == '(') {
				if (depth > 0) {
					--depth;
					continue;
				}
				size_t b = x;
				while (b > 0 && (Ident(l[b - 1]) || l[b - 1] == '.' || l[b - 1] == ':'))
					--b;
				const std::string name = l.substr(b, x - b);
				if (name.empty() || ((language == Language::Cpp && In(kCppKeywords, name)) || (language == Language::Glsl && In(kGlslKeywords, name))))
					return std::nullopt;
				return CallSite{name, commas, y, x};
			} else if (c == ',' && depth == 0) {
				++commas;
			} else if (c == ';' && depth == 0) {
				return std::nullopt;
			}
		}
	}
	return std::nullopt;
}

std::vector<std::string> LanguageWords(Language language, std::string_view prefix, std::span<const std::string> lines) {
	std::vector<std::string> out;
	std::set<std::string, std::less<>> seen;
	const auto add = [&](std::string_view w) {
		if (w.size() > prefix.size() && w.starts_with(prefix) && seen.insert(std::string(w)).second)
			out.emplace_back(w);
	};
	if (prefix.empty())
		return out;
	if (language == Language::Glsl) {
		for (const auto w : kGlslTypes)
			add(w);
		for (const auto w : kGlslKeywords)
			add(w);
		for (const auto w : kGlslBuiltins)
			add(w);
		for (const ApiFunction &f : kGlslApi)
			add(f.name);
	} else if (language == Language::Cpp) {
		for (const auto w : kCppTypes)
			add(w);
		for (const auto w : kCppKeywords)
			add(w);
	} else if (language == Language::Json) {
		for (const auto w : kJsonFields)
			add(w);
	} else if (language == Language::Obj) {
		for (const auto w : kObjKeywords)
			add(w);
	} else if (language == Language::Mtl) {
		for (const auto w : kMtlKeywords)
			add(w);
	}
	if (language != Language::Obj) // mots déjà écrits dans le fichier
		for (const std::string &l : lines)
			for (size_t p = 0; p < l.size();) {
				if (!IdentStart(l[p])) {
					++p;
					continue;
				}
				size_t e = p;
				while (e < l.size() && Ident(l[e]))
					++e;
				if (e - p >= 3)
					add(std::string_view(l).substr(p, e - p));
				p = e;
			}
	return out;
}

} // namespace voxelia::studio
