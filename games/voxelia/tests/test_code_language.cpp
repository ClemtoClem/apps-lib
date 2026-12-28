// Langages de l'éditeur du Studio : lexeurs, diagnostics, prototypes.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>

#include <i18n/i18n.hpp>

#include "voxelia/studio/code_language.hpp"

using namespace voxelia;
using namespace voxelia::studio;
namespace fs = std::filesystem;

namespace {
TokenKind KindOf(Language l, std::string_view line, std::string_view word, int state = 0) {
	std::vector<Token> t;
	(void)Tokenize(l, line, state, t);
	for (const Token &k : t)
		if (line.substr(k.begin, k.end - k.begin) == word)
			return k.kind;
	return TokenKind::Text;
}
std::string Read(const fs::path &p) {
	std::ifstream in(p, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
bool HasKey(const std::vector<Diagnostic> &d, std::string_view key, int line) {
	return std::ranges::any_of(d, [&](const Diagnostic &x) { return x.line == line && x.message.find(key) != std::string::npos; });
}
} // namespace

TEST(CodeLanguage_TokensCoverEveryByte) {
	CHECK(KindOf(Language::Cpp, "const int x = 1; // note", "const") == TokenKind::Keyword);
	CHECK(KindOf(Language::Cpp, "const int x = 1; // note", "// note") == TokenKind::Comment);
	CHECK(KindOf(Language::Cpp, "game::Say(\"a\");", "\"a\"") == TokenKind::String);
	CHECK(KindOf(Language::Json, R"({"id": "a"})", "\"id\"") == TokenKind::Property);
	CHECK(KindOf(Language::Glsl, "vec3 n = normalize(v);", "vec3") == TokenKind::Type);
	CHECK(KindOf(Language::Glsl, "vec3 n = normalize(v);", "normalize") == TokenKind::Function);
	CHECK(KindOf(Language::Glsl, "#version 450", "#version 450") == TokenKind::Preprocessor);
	CHECK(KindOf(Language::Obj, "v 1.0 -2 .5", "v") == TokenKind::Keyword);
	CHECK(KindOf(Language::Markdown, "## Titre", "## Titre") == TokenKind::Heading);
	CHECK(KindOf(Language::Markdown, "un **mot** ici", "**mot**") == TokenKind::Emphasis);
	std::vector<Token> t;
	CHECK_EQ(Tokenize(Language::Glsl, "a /* b", 0, t), 1);
	CHECK_EQ(Tokenize(Language::Glsl, "c */ d", 1, t), 0);
	// Chaque octet appartient à un seul jeton, dans l'ordre, pour tous les fichiers des plugins et les shaders.
	size_t files = 0;
	for (const char *root : {"games/voxelia/plugins", "libs/engine/voxel/shaders"})
		for (const auto &e : fs::recursive_directory_iterator(root)) {
			if (!e.is_regular_file() || !IsCodeFile(e.path()) || e.file_size() > 400'000)
				continue;
			++files;
			std::ifstream in(e.path());
			int state = 0;
			for (std::string line; std::getline(in, line);) {
				t.clear();
				state = Tokenize(LanguageOf(e.path()), line, state, t);
				size_t at = 0;
				bool ok = true;
				for (const Token &k : t) {
					ok = ok && k.begin == at && k.end > k.begin;
					at = k.end;
				}
				if (!ok || (at != line.size() && !line.empty())) {
					std::printf("  %s : %s\n", e.path().c_str(), line.c_str());
					CHECK(false);
					break;
				}
			}
		}
	CHECK(files > 60);
}

TEST(CodeLanguage_Diagnostics) {
	CHECK(Diagnose(Language::Glsl, "#version 450\nvoid main() {\n\tfloat a = 1.0;\n}\n", "x.frag").empty());
	CHECK(HasKey(Diagnose(Language::Glsl, "#version 450\nvoid main() {\n\tfloat a = 1.0\n\ta = 2.0;\n}\n", "x.frag"), "missing_semicolon", 2));
	CHECK(HasKey(Diagnose(Language::Glsl, "#version 450\nvoid main() {\n", "x.frag"), "unclosed_bracket", 1));
	CHECK(HasKey(Diagnose(Language::Glsl, "void main() {}\n", "x.vert"), "no_version", 0));
	const std::string obj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\nf 1 2 9\nv 1 b 0\nzz 1\nf -1 -2 -3\n";
	const auto d = Diagnose(Language::Obj, obj, "x.obj");
	CHECK(HasKey(d, "index_out_of_range", 4) && HasKey(d, "not_a_number", 5) && HasKey(d, "unknown_statement", 6));
	CHECK_EQ(d.size(), size_t{3});
	CHECK(HasKey(Diagnose(Language::Markdown, "#Titre\n```\ncode\n", "x.md"), "heading_space", 0));
	CHECK(HasKey(Diagnose(Language::Markdown, "#Titre\n```\ncode\n", "x.md"), "unclosed_fence", 1));
	CHECK(HasKey(Diagnose(Language::Cpp, "void F() {\n", "x.cpp"), "unclosed_bracket", 0));
	CHECK(Diagnose(Language::Cpp, "void F() { Call(\"}\", '{'); } // }\n", "x.cpp").empty());
	const auto built = ParseCompilerOutput("cc1plus\nsrc/main.cpp:12:5: error: 'x' was not declared\nsrc/main.cpp:14:1: warning: unused\n");
	REQUIRE(built.size() == 2);
	CHECK_EQ(built[0].file, std::string("src/main.cpp"));
	CHECK(built[0].diagnostic.line == 11 && built[0].diagnostic.column == 4 && !built[0].diagnostic.warning);
	CHECK(built[1].diagnostic.warning);
	CHECK(!Diagnose(Language::Json, "{\"a\": }", "x.json").empty());
}

// Les fichiers livrés ne déclenchent aucun faux positif.
TEST(CodeLanguage_ShippedFilesAreClean) {
	for (const char *root : {"games/voxelia/plugins", "libs/engine/voxel/shaders"})
		for (const auto &e : fs::recursive_directory_iterator(root)) {
			const Language l = LanguageOf(e.path());
			if (!e.is_regular_file() || (l != Language::Cpp && l != Language::Glsl && l != Language::Obj && l != Language::Json))
				continue;
			for (const Diagnostic &d : Diagnose(l, Read(e.path()), e.path())) {
				std::printf("  %s:%d : %s\n", e.path().c_str(), d.line + 1, i18n::Localize(d.message).c_str());
				CHECK(false);
			}
		}
}

TEST(CodeLanguage_SignaturesAndCalls) {
	const std::string text = "/// Double une valeur.\nint Double(int x, int y = 2) { return x * y; }\nnamespace world {\nvoid Fill(Cell a, Cell b);\n}\n";
	const auto symbols = ParseSymbols(Language::Cpp, text, "a.hpp");
	REQUIRE(symbols.size() == 2);
	CHECK_EQ(symbols[0].doc, std::string("Double une valeur."));
	CHECK_EQ(symbols[1].name, std::string("world::Fill"));
	CHECK_EQ(symbols[1].line, 3);
	const auto own = FindSignature(Language::Cpp, "Double", symbols);
	REQUIRE(own.has_value());
	CHECK_EQ(own->params.size(), size_t{2});
	CHECK_EQ(own->result, std::string("int"));
	CHECK(CompleteSymbols(symbols, "world::Fi") == std::vector<std::string>{"Fill"});
	const std::vector<std::string> lines = {"world::Set(1, foo(2, 3), \"a,b\", "};
	const auto call = FindCall(Language::Cpp, lines, 0, lines[0].size());
	REQUIRE(call.has_value());
	CHECK_EQ(call->name, std::string("world::Set"));
	CHECK_EQ(call->argument, 3);
	CHECK_EQ(FindCall(Language::Cpp, lines, 0, 20)->name, std::string("foo"));
	CHECK(!FindCall(Language::Cpp, std::vector<std::string>{"if (a"}, 0, 5).has_value());
	const auto glsl = ParseSymbols(Language::Glsl, "// Bruit.\nfloat Noise(vec2 p, float s) {\n}\n", "a.glsl");
	REQUIRE(glsl.size() == 1);
	CHECK_EQ(glsl[0].params, std::string("vec2 p, float s"));
}

// Le SDK est lu par l'éditeur : ses fonctions sont proposées et documentées.
TEST(CodeLanguage_ReadsThePluginSdk) {
	const fs::path sdk = "games/voxelia/include/voxelia/plugins/sdk.hpp";
	const auto symbols = ParseSymbols(Language::Cpp, Read(sdk), sdk);
	for (const char *name : {"world::Fill", "voxel::On", "voxel::Command", "game::Say"}) {
		const Symbol *s = FindSymbol(symbols, name);
		if (!s)
			std::printf("  absente : %s\n", name);
		CHECK(s != nullptr);
	}
}
