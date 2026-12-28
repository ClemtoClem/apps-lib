#pragma once
// Voxelia Studio — éditeur de code (phase 4) : scripts des plugins et JSON.
//
//  - Sélection (souris, Maj + flèches, double-clic : mot, Ctrl+A), presse-papiers (Ctrl+C/X/V),
//    annuler / rétablir (Ctrl+Z / Ctrl+Y, frappe regroupée par mot).
//  - Recherche et remplacement (Ctrl+F, Ctrl+H), aller à la ligne (Ctrl+G), commenter
//    (Ctrl+/), dupliquer la ligne (Ctrl+D), indentation automatique et Tab sur sélection.
//  - Script, JSON, GLSL, OBJ, MTL et Markdown (voir code_language.hpp) ; prototype de la fonction en
//    cours d'appel, argument courant en gras ; survol d'un nom : prototype et description ; F12 ou
//    Ctrl+clic : définition ; F4 : problème suivant ; parenthèses et guillemets fermés à la frappe.
//  - Coloration syntaxique, diagnostic en direct (analyse 0,4 s après la dernière frappe :
//    ligne soulignée, marqueur dans la gouttière, message), complétion (Ctrl+Espace ou
//    automatique après « . » / 2 lettres : fonctions et modules de l'interpréteur).
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <ui/form.hpp>
#include <ui/ui.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/studio/code_language.hpp"

namespace voxelia::studio {

[[nodiscard]] size_t ColumnToByte(const std::string &line, size_t col, size_t tab = 1);
[[nodiscard]] size_t ByteToColumn(const std::string &line, size_t byte, size_t tab = 1);

/// Fichier ouvert dans l'éditeur.
struct CodeDocument {
	fs::path path;
	std::string plugin;
	std::vector<std::string> lines{""};
	size_t cx = 0, cy = 0;			  // curseur : octet dans la ligne, ligne
	size_t ax = 0, ay = 0;			  // ancre de la sélection
	bool selecting = false;			  // sélection active (ancre ≠ curseur)
	float scrollX = 0, scrollY = 0;	  // défilement (pixels)
	bool dirty = false;
	int errorLine = -1;				  // diagnostic (ligne 0-based, -1 : aucun)
	int errorColumn = 0;
	std::string errorMessage;		  // première erreur (vide : aucune)
	std::vector<Diagnostic> diagnostics; // toutes les erreurs et tous les avertissements
	std::vector<Symbol> symbols;	  // fonctions du fichier
	// Mise en forme, refaite quand le texte change.
	uint64_t layoutVersion = UINT64_MAX;
	std::vector<int> states; // état du lexeur au début de chaque ligne
	size_t columns = 0;		 // plus longue ligne
	// Annulation.
	struct Snapshot {
		std::vector<std::string> lines;
		size_t cx, cy;
	};
	std::vector<Snapshot> undo, redo;
	int lastEdit = 0; // 1 : frappe (regroupée), 2 : effacement, 0 : autre
	uint64_t lastEditTicks = 0;
	uint64_t version = 0, checkedVersion = 0; // diagnostic en direct

	[[nodiscard]] std::string Text() const;
	void SetText(std::string_view text);
	[[nodiscard]] Language Lang() const { return LanguageOf(path); }
};

/// Réglages et services fournis par le Studio.
struct EditorEnv {
	bool tabMode = false; // tabulation réelle, sinon espaces
	int tabSize = 4;
	std::span<const Symbol> symbols;						// fonctions du SDK et des autres fichiers des plugins
	std::function<void(const fs::path &, int line)> open; // ouvre une définition (ligne à partir de 1)
};

class CodeEditor {
public:
	/// Affiche et édite `doc` dans `r` (`focus` : le clavier va à l'éditeur).
	void Draw(ui::Context &u, const sdl3::FRect &r, CodeDocument &doc, const EditorEnv &env, bool &focus);
	/// Place le curseur (lien de la console, diagnostic) ; ligne et colonne 1-based.
	void Goto(CodeDocument &doc, int line, int column = 1);
	/// Vérifie le document ; `compile` : aussi avec le compilateur de shaders (à l'enregistrement).
	static void Check(CodeDocument &doc, bool compile = false);

	void Undo(CodeDocument &doc);
	void Redo(CodeDocument &doc);
	/// Barre de recherche, de remplacement ou « aller à la ligne », quand elle est ouverte.
	void Bar(ui::Form &f, CodeDocument &doc, bool &focus);
	void OpenFind(bool replace = false);

private:
	void Edit(CodeDocument &doc, int kind);
	void DeleteSelection(CodeDocument &doc);
	void Insert(CodeDocument &doc, std::string_view text);
	[[nodiscard]] std::string SelectedText(const CodeDocument &doc) const;
	void FindNext(CodeDocument &doc, bool backwards);
	void AcceptCompletion(CodeDocument &doc);
	void NextProblem(CodeDocument &doc, bool backwards);
	/// Va à la déclaration de `name` (fichier courant, sinon les autres) ; faux si inconnue.
	bool GotoDefinition(CodeDocument &doc, const EditorEnv &env, std::string_view name);
	[[nodiscard]] std::optional<Signature> SignatureOf(const CodeDocument &doc, const EditorEnv &env, std::string_view name) const;
	void DrawSignature(ui::Context &u, const sdl3::FRect &view, const CodeDocument &doc, const EditorEnv &env, float x, float y);

	bool m_findOpen = false, m_replaceOpen = false, m_gotoOpen = false;
	std::string m_find, m_replace, m_goto;
	bool m_focusField = false;
	// Complétion.
	bool m_completing = false;
	std::vector<std::string> m_items;
	int m_item = 0;
	std::string m_prefix;
	// Souris.
	bool m_dragging = false;
	uint64_t m_lastClick = 0;
	float m_charW = 8.f;
	size_t m_lastCx = SIZE_MAX, m_lastCy = SIZE_MAX;
};

} // namespace voxelia::studio
