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
#include <script/script.hpp>
#include <sdl3/io/process.hpp>

namespace voxelia::studio {

namespace {

#include "api_table.inc"

constexpr std::string_view kScriptKeywords[] = {"let", "var", "const", "fn", "if", "else", "while", "for", "in", "return", "break", "continue", "and", "or",
												"not", "nil", "true", "false", "import", "export", "class", "extends", "this", "super", "try", "catch", "throw"};
constexpr std::string_view kScriptModules[] = {"voxel", "world", "entity", "player", "game", "content", "sql", "math", "structure", "formula", "features", "i18n", "gen"};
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
/// Champs des définitions des mods (voir mods/README.md).
constexpr std::string_view kJsonFields[] = {"type", "id", "displayName", "description", "tags", "graphics", "material", "texture", "textures", "top", "bottom", "side", "north",
											"south", "east", "west", "tint", "biomeTint", "reflectivity", "light", "gameplay", "hardness", "blastResistance", "tool", "solid",
											"physics", "collision", "shape", "fixed", "surface", "slipperiness", "speed", "viscosity", "liquid", "range", "tick", "renewable",
											"flowingTexture", "simulation", "falling", "enabled", "sounds", "nodebox", "interact", "toggle", "action", "call", "orientation", "climate",
											"temperature", "humidity", "terrain", "height", "variation", "roughness", "blocks", "subsurface", "filler", "underwater",
											"decorations", "structure", "chance", "on", "layers", "palette", "anchor", "maxStack", "icon", "schemaVersion"};

enum State : int { kNormal = 0, kBlockComment = 1, kFence = 2 };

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

/// Texte sans commentaires ni chaînes (remplacés par des espaces) : repérage des accolades.
std::string Blank(Language language, std::string_view text) {
	std::string out;
	int state = kNormal;
	std::vector<Token> tokens;
	for (const std::string_view line : SplitLines(text)) {
		tokens.clear();
		state = Tokenize(language, line, state, tokens);
		std::string l(line);
		for (const Token &t : tokens)
			if (t.kind == TokenKind::Comment || t.kind == TokenKind::String)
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

/// Appels à une fonction inexistante d'un module du jeu (« wolrd.get » passe, « world.gte » non).
void DiagnoseScriptCalls(std::string_view text, std::vector<Diagnostic> &out) {
	const std::string code = Blank(Language::Script, text);
	const auto lines = SplitLines(code);
	for (size_t i = 0; i < lines.size(); ++i) {
		const std::string_view l = lines[i];
		for (size_t p = 0; p < l.size();) {
			if (!IdentStart(l[p])) {
				++p;
				continue;
			}
			size_t e = p;
			while (e < l.size() && Ident(l[e]))
				++e;
			const std::string_view module = l.substr(p, e - p);
			const bool member = p > 0 && l[p - 1] == '.';
			if (!member && e < l.size() && l[e] == '.' && In(kScriptModules, module)) {
				size_t f = e + 1;
				while (f < l.size() && Ident(l[f]))
					++f;
				const std::string_view name = l.substr(p, f - p);
				// Le nom d'un module peut être celui d'une variable du script (« player » : une entité).
				const bool shadowed = code.find(std::format("let {}", module)) != std::string::npos || code.find(std::format("({},", module)) != std::string::npos ||
									  code.find(std::format("{})", module)) != std::string::npos || code.find(std::format(", {},", module)) != std::string::npos ||
									  code.find(std::format("({} in", module)) != std::string::npos;
				if (f < l.size() && l[f] == '(' && !shadowed && std::ranges::find(kScriptApi, name, &ApiFunction::name) == std::end(kScriptApi))
					out.push_back({int(i), int(p), true, i18n::Msg("studio.lint.unknown_function", name)});
				e = f;
			}
			p = e;
		}
	}
}

std::vector<std::string> SplitParams(std::string_view params) {
	std::vector<std::string> out;
	std::string cur;
	int depth = 0;
	bool optional = false;
	auto flush = [&] {
		const std::string t(StringView(cur).Trim());
		if (!t.empty())
			out.push_back(optional ? "[" + t + "]" : t);
		cur.clear();
	};
	for (const char c : params) { // « [a, b] » : deux paramètres facultatifs
		if (c == '[' && depth == 0 && !optional) {
			flush();
			optional = true;
			continue;
		}
		if (c == ']' && depth == 0 && optional) {
			flush();
			optional = false;
			continue;
		}
		if (c == ',' && depth == 0) {
			flush();
			continue;
		}
		depth += c == '(' || c == '{' || c == '[' ? 1 : c == ')' || c == '}' || c == ']' ? -1 : 0;
		cur += c;
	}
	flush();
	return out;
}

} // namespace

std::span<const ApiFunction> ScriptApi() noexcept { return kScriptApi; }
std::span<const ApiFunction> GlslApi() noexcept { return kGlslApi; }

Language LanguageOf(const std::filesystem::path &file) {
	const std::string ext = String(file.extension().string()).ToLower().CStr();
	if (ext == ".script")
		return Language::Script;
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
	static constexpr std::string_view kNames[] = {"Text", "Script", "JSON", "GLSL", "OBJ", "MTL", "Markdown"};
	return kNames[size_t(language)];
}

std::string_view LineComment(Language language) noexcept {
	switch (language) {
	case Language::Script:
	case Language::Obj:
	case Language::Mtl: return "#";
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
	const bool script = language == Language::Script, glsl = language == Language::Glsl, json = language == Language::Json;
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
	if (glsl && p == 0)
		if (const size_t a = SkipSpaces(line, 0); a < line.size() && line[a] == '#') {
			const size_t e = std::min(line.find("//", a), line.size());
			out.push_back({0, e, TokenKind::Preprocessor});
			if (e < line.size())
				out.push_back({e, line.size(), TokenKind::Comment});
			return kNormal;
		}
	while (p < line.size()) {
		size_t e = p + 1;
		TokenKind kind = TokenKind::Text;
		const char c = line[p];
		if (((script || mesh) && c == '#') || (!mesh && line.substr(p, 2) == "//")) {
			e = line.size();
			kind = TokenKind::Comment;
		} else if ((glsl || json || script) && line.substr(p, 2) == "/*") {
			const size_t close = line.find("*/", p + 2);
			if (close == std::string_view::npos) {
				out.push_back({p, line.size(), TokenKind::Comment});
				return kBlockComment;
			}
			e = close + 2;
			kind = TokenKind::Comment;
		} else if ((script || json) && (c == '"' || (c == '\'' && script))) {
			while (e < line.size() && line[e] != c)
				e += line[e] == '\\' ? 2u : 1u;
			e = std::min(e + 1, line.size());
			const size_t after = SkipSpaces(line, e);
			kind = json && after < line.size() && line[after] == ':' ? TokenKind::Property : TokenKind::String;
		} else if (Digit(c) || ((mesh || json) && (c == '-' || c == '.') && e < line.size() && (Digit(line[e]) || line[e] == '.'))) {
			while (e < line.size() && (std::isalnum(static_cast<unsigned char>(line[e])) || line[e] == '.' || (mesh && (line[e] == '-' || line[e] == '/'))))
				++e;
			kind = TokenKind::Number;
		} else if (IdentStart(c)) {
			while (e < line.size() && Ident(line[e]))
				++e;
			const std::string_view word = line.substr(p, e - p);
			const bool call = SkipSpaces(line, e) < line.size() && line[SkipSpaces(line, e)] == '(';
			const bool member = p > 0 && line[p - 1] == '.';
			if (script)
				kind = In(kScriptKeywords, word) && !member ? TokenKind::Keyword : In(kScriptModules, word) && !member ? TokenKind::Module : call ? TokenKind::Function : TokenKind::Text;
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
	case Language::Script: {
		script::Interpreter vm;
		if (auto r = vm.Check(text, file.filename().string()); !r)
			out.push_back({r.Error().line - 1, std::max(0, r.Error().column - 1), false, r.Error().Format()});
		else
			DiagnoseScriptCalls(text, out);
		break;
	}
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

std::vector<Symbol> ParseSymbols(Language language, std::string_view text, const std::filesystem::path &file) {
	std::vector<Symbol> out;
	if (language != Language::Script && language != Language::Glsl)
		return out;
	const auto lines = SplitLines(text);
	const std::string code = Blank(language, text);
	const auto clean = SplitLines(code);
	for (size_t i = 0; i < lines.size() && i < clean.size(); ++i) {
		const std::string_view l = clean[i];
		std::string_view name;
		size_t open = std::string_view::npos;
		if (language == Language::Script) {
			size_t p = SkipSpaces(l, 0);
			if (l.substr(p).starts_with("export "))
				p = SkipSpaces(l, p + 7);
			const bool assigned = l.substr(p).starts_with("let ") || l.substr(p).starts_with("const ");
			if (!assigned && !l.substr(p).starts_with("fn "))
				continue;
			p = SkipSpaces(l, l.find(' ', p));
			size_t e = p;
			while (e < l.size() && Ident(l[e]))
				++e;
			name = l.substr(p, e - p);
			if (assigned) {
				const size_t eq = SkipSpaces(l, e);
				if (eq >= l.size() || l[eq] != '=' || !l.substr(SkipSpaces(l, eq + 1)).starts_with("fn"))
					continue;
			}
			open = l.find('(', e);
		} else {
			const auto w = Words(l);
			if (w.size() < 2 || l.starts_with(' ') || l.starts_with('\t') || !In(kGlslTypes, w[0]))
				continue;
			const size_t p = size_t(w[1].data() - l.data());
			size_t e = p;
			while (e < l.size() && Ident(l[e]))
				++e;
			name = l.substr(p, e - p);
			open = SkipSpaces(l, e);
			if (open >= l.size() || l[open] != '(')
				continue;
		}
		const size_t close = open == std::string_view::npos ? open : l.find(')', open);
		if (name.empty() || close == std::string_view::npos)
			continue;
		Symbol s;
		s.name = std::string(name);
		s.params = std::string(l.substr(open + 1, close - open - 1));
		s.file = file;
		s.line = int(i);
		const std::string_view mark = LineComment(language);
		size_t top = i;
		while (top > 0 && lines[top - 1].substr(SkipSpaces(lines[top - 1], 0)).starts_with(mark))
			--top;
		for (size_t k = top; k < i; ++k) {
			std::string_view c = lines[k].substr(SkipSpaces(lines[k], 0));
			c.remove_prefix(std::min(c.find_first_not_of("#/ "), c.size()));
			s.doc += (s.doc.empty() ? "" : " ") + std::string(c);
		}
		out.push_back(std::move(s));
	}
	return out;
}

std::string Signature::Text() const {
	std::string out = name + "(";
	for (size_t i = 0; i < params.size(); ++i)
		out += (i ? ", " : "") + params[i];
	out += ")";
	return result.empty() ? out : out + " → " + result;
}

std::optional<Signature> FindSignature(Language language, std::string_view name, std::span<const Symbol> symbols) {
	if (language != Language::Script && language != Language::Glsl)
		return std::nullopt;
	const std::span<const ApiFunction> api = language == Language::Script ? ScriptApi() : GlslApi();
	// Les fonctions du fichier et du mod priment sur les fonctions globales de même nom.
	if (const auto it = std::ranges::find(symbols, name, &Symbol::name); it != symbols.end())
		return Signature{it->name, SplitParams(it->params), {}, it->doc};
	auto it = std::ranges::find(api, name, &ApiFunction::name);
	if (it == api.end() && language == Language::Script && name.find('.') == std::string_view::npos) // « floor » : aussi « math.floor »
		it = std::ranges::find(api, std::format("math.{}", name), &ApiFunction::name);
	if (it == api.end())
		return std::nullopt;
	Signature s{std::string(name), SplitParams(it->params), std::string(it->result), {}};
	if (language == Language::Script)
		s.doc = i18n::Msg(std::format("api.{}", it->name));
	return s;
}

std::optional<CallSite> FindCall(Language language, std::span<const std::string> lines, size_t line, size_t column) {
	if ((language != Language::Script && language != Language::Glsl) || line >= lines.size())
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
				while (b > 0 && (Ident(l[b - 1]) || l[b - 1] == '.'))
					--b;
				const std::string name = l.substr(b, x - b);
				if (name.empty() || (In(kScriptKeywords, name) || (language == Language::Glsl && In(kGlslKeywords, name))))
					return std::nullopt;
				return CallSite{name, commas, y, x};
			} else if (c == ',' && depth == 0) {
				++commas;
			} else if (c == ';' && depth == 0 && language == Language::Glsl) {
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
