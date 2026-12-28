#pragma once
// Voxelia Studio — langages de l'éditeur de code : C++, JSON, GLSL (.vert/.frag/.comp/.glsl), OBJ, MTL, Markdown.
//
//  - Lexeur ligne par ligne (l'état passe d'une ligne à l'autre : commentaire de bloc, bloc de code Markdown).
//  - Diagnostics (erreurs et avertissements, ligne et colonne).
//  - Prototypes : fonctions de GLSL, fonctions déclarées dans les plugins et les en-têtes du SDK.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace voxelia::studio {

enum class Language : uint8_t { Text, Cpp, Json, Glsl, Obj, Mtl, Markdown };
[[nodiscard]] Language LanguageOf(const std::filesystem::path &file);
/// Fichier que l'éditeur de code sait ouvrir (explorateur).
[[nodiscard]] bool IsCodeFile(const std::filesystem::path &file);
[[nodiscard]] std::string_view LanguageName(Language language) noexcept;
/// Début d'un commentaire de fin de ligne (vide : le langage n'en a pas).
[[nodiscard]] std::string_view LineComment(Language language) noexcept;

enum class TokenKind : uint8_t { Text, Comment, String, Number, Keyword, Type, Function, Module, Property, Punctuation, Preprocessor, Heading, Emphasis, Link };
struct Token {
	size_t begin = 0, end = 0; // octets de la ligne
	TokenKind kind = TokenKind::Text;
};
/// Découpe une ligne ; `state` : état laissé par la ligne précédente (0 au début). Rend l'état suivant.
int Tokenize(Language language, std::string_view line, int state, std::vector<Token> &out);

struct Diagnostic {
	int line = 0, column = 0; // à partir de 0
	bool warning = false;
	std::string message; // à afficher avec `i18n::Localize`
};
/// Vérifie un texte, sans l'exécuter.
[[nodiscard]] std::vector<Diagnostic> Diagnose(Language language, std::string_view text, const std::filesystem::path &file);
/// Compilation GLSL complète avec `glslc` (s'il est installé) ; vide : rien à signaler. Bloquant (quelques
/// dizaines de millisecondes) : à l'enregistrement.
[[nodiscard]] std::vector<Diagnostic> CompileShader(std::string_view text, const std::filesystem::path &file);

/// Message du compilateur dans un fichier, tel que cité par sa sortie.
struct CompilerMessage {
	std::string file;
	Diagnostic diagnostic;
};
/// Erreurs et avertissements d'une compilation (« src/main.cpp:12:5: error: … »).
[[nodiscard]] std::vector<CompilerMessage> ParseCompilerOutput(std::string_view log);

/// Fonction déclarée dans un fichier (« void Fill(Cell a, Cell b) », « float nom(vec2 p) »).
struct Symbol {
	std::string name, params, doc; // nom complet (« world::Fill ») ; `doc` : commentaire qui précède
	std::filesystem::path file;
	int line = 0; // à partir de 0
	std::string result; // type rendu ; vide : aucun
};
[[nodiscard]] std::vector<Symbol> ParseSymbols(Language language, std::string_view text, const std::filesystem::path &file);
/// Symbole de ce nom, complet ou non (« Fill », « ev.Str ») ; nul s'il n'y en a pas.
[[nodiscard]] const Symbol *FindSymbol(std::span<const Symbol> symbols, std::string_view name);
/// Début du dernier nom de « world::Fi » ou « ev.St ».
[[nodiscard]] size_t MemberStart(std::string_view name);
/// Derniers noms possibles pour un préfixe (« world::Fi » → « Fill »).
[[nodiscard]] std::vector<std::string> CompleteSymbols(std::span<const Symbol> symbols, std::string_view prefix);

/// Prototype à afficher.
struct Signature {
	std::string name;
	std::vector<std::string> params;
	std::string result, doc;
	[[nodiscard]] std::string Text() const; // « world::Param(Cell c) → int »
};
/// Prototype de `name` (« world::Fill », « MaFonction ») : `symbols`, sinon fonctions du langage.
[[nodiscard]] std::optional<Signature> FindSignature(Language language, std::string_view name, std::span<const Symbol> symbols);

/// Appel qui entoure le curseur.
struct CallSite {
	std::string name;
	int argument = 0; // rang de l'argument en cours
	size_t line = 0, column = 0; // parenthèse ouvrante
};
[[nodiscard]] std::optional<CallSite> FindCall(Language language, std::span<const std::string> lines, size_t line, size_t column);

/// Mots proposés pour un préfixe, hors fonctions : mots-clés, types, champs JSON usuels, mots du texte.
[[nodiscard]] std::vector<std::string> LanguageWords(Language language, std::string_view prefix, std::span<const std::string> lines);

} // namespace voxelia::studio
