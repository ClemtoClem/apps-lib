// Terminal de commandes : retour à la ligne, saisie sur plusieurs lignes, historique.
#include <filesystem>
#include <format>
#include <string>

#include <SDL3/SDL.h>
#include <unistd.h>

#include <cpp-maker/test.hpp>

#include "voxelia/app/terminal.hpp"

using namespace voxelia;

namespace {
std::string Row(std::string_view line, const TerminalRow &r) { return std::string(line.substr(r.start, r.length)); }
void Key(Terminal &t, uint32_t key, bool ctrl = false, bool shift = false) { (void)t.HandleKey(key, ctrl, shift, false, nullptr); }
} // namespace

TEST(Terminal_WrapsAtSpacesAndKeepsIndent) {
	const std::string_view line = "    un texte assez long pour deux rangées";
	const auto rows = WrapTerminalLine(line, 24);
	REQUIRE(rows.size() == size_t{2} || rows.size() == size_t{3});
	CHECK_EQ(Row(line, rows[0]), std::string("    un texte assez long"));
	CHECK_EQ(rows[1].indent, 4); // la suite reprend l'indentation
	// Rien n'est perdu : seules les espaces de coupure disparaissent.
	size_t letters = 0, kept = 0;
	for (const char c : line)
		letters += c != ' ';
	for (const TerminalRow &r : rows)
		for (const char c : Row(line, r))
			kept += c != ' ';
	CHECK_EQ(letters, kept);
	// Un mot trop long est coupé, sans couper un caractère accentué.
	const std::string_view word = "éééééééééééééééééééé";
	for (const TerminalRow &r : WrapTerminalLine(word, 8)) {
		CHECK_EQ(r.start % 2, size_t{0});
		CHECK(r.length % 2 == 0 && r.length <= 16);
	}
	// Deux colonnes : la suite s'aligne sous la seconde.
	const std::string_view two = "nom      une description assez longue pour passer à la ligne";
	const auto columns = WrapTerminalLine(two, 30);
	REQUIRE(columns.size() >= 2);
	CHECK_EQ(columns[1].indent, 9);
	CHECK_EQ(WrapTerminalLine("", 40).size(), size_t{1});
}

TEST(Terminal_KnowsUnfinishedScripts) {
	CHECK(NeedsMoreInput("fn f(x) {"));
	CHECK(NeedsMoreInput("print(\"abc"));
	CHECK(!NeedsMoreInput("fn f(x) { return x }"));
	CHECK(!NeedsMoreInput("let s = \"{\""));   // accolade dans un texte
	CHECK(!NeedsMoreInput("let a = 1 # {")); // ou dans un commentaire
	CHECK(!NeedsMoreInput("/tp (1"));		   // une commande part toujours
}

TEST(Terminal_IndentsCodeByItself) {
	Terminal t;
	t.Open();
	t.InsertText("fn f(x) {");
	Key(t, SDLK_RETURN);
	CHECK_EQ(t.input, std::string("fn f(x) {\n    "));
	t.InsertText("if (x) {");
	Key(t, SDLK_RETURN);
	t.InsertText("return 1");
	Key(t, SDLK_RETURN);
	t.InsertText("}");
	Key(t, SDLK_RETURN);
	t.InsertText("}");
	CHECK_EQ(t.input, std::string("fn f(x) {\n    if (x) {\n        return 1\n    }\n}"));
	Key(t, SDLK_RETURN); // complet : envoyé
	CHECK(t.input.empty());
	REQUIRE(t.History().size() == size_t{1});
}

TEST(Terminal_LinuxKeysAndHistory) {
	const auto file = std::filesystem::temp_directory_path() / std::format("voxelia-history-{}", ::getpid());
	std::filesystem::remove(file);
	{
		Terminal t;
		t.SetHistoryFile(file);
		t.Open("/");
		t.InsertText("seed");
		Key(t, SDLK_RETURN);
		t.InsertText("let a = [1,");
		Key(t, SDLK_RETURN, false, true); // Maj+Entrée : nouvelle ligne
		t.InsertText("2]");
		Key(t, SDLK_RETURN);
		t.InsertText("brouillon");
		Key(t, SDLK_UP);
		Key(t, SDLK_UP);
		Key(t, SDLK_UP); // dans une saisie de plusieurs lignes : d'abord la ligne du dessus
		CHECK_EQ(t.input, std::string("/seed"));
		Key(t, SDLK_N, true);
		Key(t, SDLK_N, true);
		CHECK_EQ(t.input, std::string("brouillon")); // la saisie mise de côté revient
		Key(t, SDLK_A, true);
		t.InsertText("mon ");
		CHECK_EQ(t.input, std::string("mon brouillon"));
		Key(t, SDLK_E, true);
		Key(t, SDLK_W, true);
		CHECK_EQ(t.input, std::string("mon "));
		Key(t, SDLK_U, true);
		CHECK(t.input.empty());
	}
	Terminal again; // l'historique survit, lignes multiples comprises
	again.SetHistoryFile(file);
	REQUIRE(again.History().size() == size_t{2});
	CHECK_EQ(again.History()[0], std::string("/seed"));
	CHECK(again.History()[1].starts_with("let a = [1,\n"));
	std::filesystem::remove(file);
}
