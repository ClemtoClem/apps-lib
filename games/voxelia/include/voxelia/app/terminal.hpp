#pragma once
// Terminal de commandes du jeu, à la manière d'un terminal Linux : invite, retour à la ligne
// automatique, sélection à la souris, copier / coller, historique, complétion.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <sdl3/render/canvas.hpp>
#include <ui/text_edit.hpp>

namespace ui {
class Context;
}

namespace voxelia {

class Game;

/// Rangée affichée d'une ligne de texte : octets [start, start + length), décalée de `indent` colonnes.
struct TerminalRow {
	size_t start = 0, length = 0;
	int indent = 0;
};

/// Coupe `line` (sans '\n') en rangées de `columns` colonnes, aux espaces si possible. La suite d'une
/// ligne reprend son indentation ; `hang` : indentation imposée (-1 : déduite du texte).
[[nodiscard]] std::vector<TerminalRow> WrapTerminalLine(std::string_view line, int columns, int hang = -1);
/// Script incomplet (accolade, parenthèse ou texte non fermé) : Entrée ajoute une ligne.
[[nodiscard]] bool NeedsMoreInput(std::string_view source);
/// Clé du premier message `i18n::Msg` contenu dans `text` (vide : aucun).
[[nodiscard]] std::string_view MessageKey(std::string_view text) noexcept;
/// Vrai si `text` porte un message d'erreur, d'après sa clé (« …error… », « …unknown… »).
[[nodiscard]] bool IsErrorMessage(std::string_view text) noexcept;

class Terminal {
public:
	/// Ouvre le terminal ; `text` : début de la saisie (« / »).
	void Open(std::string_view text = {});
	/// Historique des commandes gardé dans ce fichier.
	void SetHistoryFile(std::filesystem::path file);
	/// Affiche le terminal et traite clavier et souris. Faux : demande de fermeture.
	bool Draw(ui::Context &u, const sdl3::FRect &area, Game &game, float dt);

	std::string input;
	[[nodiscard]] const std::vector<std::string> &History() const noexcept { return m_history; }
	/// Touches du terminal (Ctrl+…, flèches, Entrée) ; `game` nul : sans exécution ni complétion (tests).
	bool HandleKey(uint32_t keycode, bool ctrl, bool shift, bool alt, Game *game);
	void InsertText(std::string_view text);
	[[nodiscard]] const ui::TextEdit &Edit() const noexcept { return m_edit; }

private:
	struct Row {
		size_t start = 0, length = 0; // dans `m_doc`
		float x = 0;
		int line = 0; // ligne logique
	};
	struct Line {
		enum class Kind : uint8_t { Info, Prompt, Error, Warning, Usage, Title } kind = Kind::Info;
		size_t start = 0, length = 0;
	};
	void Rebuild(Game &game, int columns);
	void Submit(Game *game);
	void Complete(Game *game);
	void Recall(int step);
	void Copy(bool primary = false) const;
	void Paste(bool primary = false);
	void ClearSelection() noexcept { m_selA = m_selB = 0; }
	[[nodiscard]] bool HasSelection() const noexcept { return m_selA != m_selB; }
	/// La sélection, si elle est tout entière dans la saisie, devient celle de l'éditeur.
	void SelectionToInput();
	void SaveHistory() const;

	ui::TextEdit m_edit;
	std::vector<std::string> m_history;
	std::filesystem::path m_historyFile;
	int m_historyIndex = -1; // -1 : saisie en cours
	std::string m_draft;	 // saisie mise de côté pendant le rappel
	std::string m_lastTab;	 // saisie au Tab précédent : le second liste les choix
	// Texte affiché : messages, invite, saisie.
	std::string m_doc, m_prompt;
	std::vector<Line> m_lines;
	std::vector<Row> m_rows;
	size_t m_inputStart = 0;
	uint64_t m_revision = ~0ull, m_language = 0;
	int m_columns = 0;
	std::string m_builtInput;
	size_t m_selA = 0, m_selB = 0; // sélection dans `m_doc`
	bool m_dragging = false, m_follow = true, m_firstFrame = true;
	float m_scroll = 0, m_caretTime = 0;
	int m_clicks = 0;
	float m_clickTimer = 0, m_clickX = 0, m_clickY = 0;
	bool m_close = false;
};

} // namespace voxelia
