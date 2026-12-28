#pragma once
/**
 * @file script_panel.hpp
 * @brief Éditeur de code du Studio : fichiers ouverts en onglets, recherche, diagnostics.
 */
#include <vector>

#include "voxelia/studio/code_editor.hpp"
#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

class ScriptPanel final : public FormPanel {
public:
	explicit ScriptPanel(Workbench &bench);

	/// Ouvre un fichier (image : dans l'atelier de peinture) ; `line` à partir de 1, 0 : curseur inchangé.
	void Open(const fs::path &file, int line = 0, int column = 1, bool show = true);
	[[nodiscard]] CodeDocument *Current();
	[[nodiscard]] const CodeDocument *Current() const { return const_cast<ScriptPanel *>(this)->Current(); }
	void Check();
	/// Erreurs de la dernière compilation, reportées dans les documents et le panneau « Problèmes ».
	void BuildFinished();

	void Update(float dt) override;
	void FilesChanged(const FileChanges &changes) override;
	[[nodiscard]] bool HasDocument() const override { return Current() != nullptr; }
	[[nodiscard]] bool Dirty() const override { return Current() && Current()->dirty; }
	[[nodiscard]] std::vector<std::string> Unsaved() const override;
	[[nodiscard]] bool CanUndo() const override { return Current() && !Current()->undo.empty(); }
	[[nodiscard]] bool CanRedo() const override { return Current() && !Current()->redo.empty(); }
	void Save() override;
	void SaveAll() override;
	void Undo() override;
	void Redo() override;
	[[nodiscard]] std::string Where() const override;
	[[nodiscard]] bool Typing() const override { return m_focus || Panel::Typing(); } // l'éditeur a ses propres raccourcis

protected:
	void Describe(ui::Form &f) override;

private:
	bool Write(CodeDocument &doc);
	void Close(size_t index);
	void Reload(CodeDocument &doc);
	void RequestSymbols();
	[[nodiscard]] ui::WidgetBuilder Tabs();
	void DrawCode(ui::Context &u);

	std::vector<CodeDocument> m_docs;
	int m_active = -1;
	bool m_focus = false; // le clavier va au texte
	CodeEditor m_editor;
	bool m_realTabs = false;
	int m_tabSize = 4;
	jobs::AsyncValue<std::vector<Symbol>> m_symbols; // fonctions du SDK et des plugins
	uint64_t m_symbolsFor = ~0ull;
	std::optional<std::pair<fs::path, int>> m_definition; // demandée pendant l'affichage
	std::optional<size_t> m_close;
};

} // namespace voxelia::studio
