// Langages de l'éditeur du Studio : lexeurs, diagnostics, prototypes.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <set>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <ui/ui.hpp>

#include "voxelia/content/content.hpp"
#include "voxelia/game/game.hpp"
#include "voxelia/scripting/script_host.hpp"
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
	CHECK(KindOf(Language::Script, "let x = world.get(1)", "world") == TokenKind::Module);
	CHECK(KindOf(Language::Script, "let x = 1 # note", "# note") == TokenKind::Comment);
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
	// Chaque octet appartient à un seul jeton, dans l'ordre, pour tous les fichiers des mods et les shaders.
	size_t files = 0;
	for (const char *root : {"games/voxelia/mods", "libs/engine/voxel/shaders"})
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
	CHECK(HasKey(Diagnose(Language::Script, "world.gte(1, 2, 3)\n", "x.script"), "unknown_function", 0));
	CHECK(!Diagnose(Language::Json, "{\"a\": }", "x.json").empty());
}

// Les fichiers livrés ne déclenchent aucun faux positif.
TEST(CodeLanguage_ShippedFilesAreClean) {
	for (const char *root : {"games/voxelia/mods", "libs/engine/voxel/shaders"})
		for (const auto &e : fs::recursive_directory_iterator(root)) {
			const Language l = LanguageOf(e.path());
			if (!e.is_regular_file() || (l != Language::Script && l != Language::Glsl && l != Language::Obj && l != Language::Json))
				continue;
			for (const Diagnostic &d : Diagnose(l, Read(e.path()), e.path())) {
				std::printf("  %s:%d : %s\n", e.path().c_str(), d.line + 1, i18n::Localize(d.message).c_str());
				CHECK(false);
			}
		}
}

TEST(CodeLanguage_SignaturesAndCalls) {
	const std::string text = "# Double une valeur.\nfn double(x, y) { return x * 2 }\nlet carre = fn(a) { return a * a }\n";
	const auto symbols = ParseSymbols(Language::Script, text, "a.script");
	REQUIRE(symbols.size() == 2);
	CHECK_EQ(symbols[0].doc, std::string("Double une valeur."));
	CHECK_EQ(symbols[1].params, std::string("a"));
	const auto own = FindSignature(Language::Script, "double", symbols);
	REQUIRE(own.has_value());
	CHECK_EQ(own->Text(), std::string("double(x, y)"));
	const auto fill = FindSignature(Language::Script, "world.fill", {});
	REQUIRE(fill.has_value());
	CHECK_EQ(fill->params.size(), size_t{8});
	CHECK_EQ(fill->params.back(), std::string("[mode]"));
	const std::vector<std::string> lines = {"world.set(1, foo(2, 3), \"a,b\", "};
	const auto call = FindCall(Language::Script, lines, 0, lines[0].size());
	REQUIRE(call.has_value());
	CHECK_EQ(call->name, std::string("world.set"));
	CHECK_EQ(call->argument, 3);
	CHECK_EQ(FindCall(Language::Script, lines, 0, 19)->name, std::string("foo"));
	CHECK(!FindCall(Language::Script, std::vector<std::string>{"if (a"}, 0, 5).has_value());
	const auto glsl = ParseSymbols(Language::Glsl, "// Bruit.\nfloat Noise(vec2 p, float s) {\n}\n", "a.glsl");
	REQUIRE(glsl.size() == 1);
	CHECK_EQ(glsl[0].params, std::string("vec2 p, float s"));
}

// Le tableau des prototypes suit l'interpréteur : une fonction ajoutée au jeu doit y être décrite.
TEST(CodeLanguage_ApiTableMatchesTheGame) {
	jobs::ThreadPool pool{4};
	Content content;
	REQUIRE(content.Load("games/voxelia/mods", {}, pool));
	content.ApplyLanguage("fr");
	Settings settings;
	ModSettingsStore modSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	const fs::path dir = fs::temp_directory_path() / "voxelia-api-table";
	fs::remove_all(dir);
	Game game(content, settings, modSettings, pool, nullptr, ui);
	WorldSettings w;
	REQUIRE(game.Open(dir, w));
	REQUIRE(game.Scripts() != nullptr);
	std::set<std::string> real;
	script::Interpreter &vm = game.Scripts()->Vm();
	for (const char *module : {"voxel", "world", "entity", "player", "game", "content", "sql", "structure", "formula", "features", "i18n", "gen", "math"})
		if (const script::Value v = vm.GetGlobal(module); v.IsMap())
			for (const auto &[name, value] : *v.AsMap())
				if (value.IsCallable())
					real.insert(std::string(module) + "." + std::string(name));
	std::set<std::string> table;
	for (const ApiFunction &f : ScriptApi()) {
		CHECK(table.insert(std::string(f.name)).second);
		CHECK(i18n::I18n().Contains("api." + std::string(f.name)));
		if (f.name.find('.') != std::string_view::npos && !real.contains(std::string(f.name))) {
			std::printf("  décrite mais absente du jeu : %s\n", std::string(f.name).c_str());
			CHECK(false);
		}
	}
	for (const std::string &name : real)
		if (!table.contains(name)) {
			std::printf("  sans prototype : %s\n", name.c_str());
			CHECK(false);
		}
	fs::remove_all(dir);
}
