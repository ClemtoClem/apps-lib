#pragma once
/**
 * @file shell.hpp
 * @brief Coquille du Studio : barre de titre, menus, espaces de travail, dock, barre d'état, palette de
 *        commandes et dialogues. Elle place les panneaux (`Panel`) sans rien savoir de leur contenu.
 */
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ui/dock.hpp>
#include <ui/window_frame.hpp>

#include "voxelia/studio/panels.hpp"
#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

class ScriptPanel;

class Shell {
public:
	Shell(Workbench &bench, fs::path layoutFile);
	~Shell();

	/// Une image complète : raccourcis, panneaux, coquille, dialogues.
	void Frame(float dt);
	/// Demande de fermeture : immédiate, ou après la question sur les documents non enregistrés.
	void RequestClose();
	[[nodiscard]] bool Closed() const noexcept { return m_closed; }

	void ShowPanel(std::string_view id);
	bool ShowWorkspace(std::string_view id);
	/// Agrandit la région d'un panneau (les autres se cachent) ; vide : revient à la disposition.
	void Maximize(std::string_view panel);
	void OpenFile(const fs::path &file, int line = 0, int column = 1, bool show = true);
	void Build(bool test);

	void FilesChanged(const FileChanges &changes);
	void BuildFinished();
	void ReleaseGame();
	[[nodiscard]] Panel *Find(std::string_view id) const;

	/// Lance une commande de la palette (« view.palette », « file.close »…).
	void Run(std::string_view id);

private:
	using Side = ui::DockLayout::Side;
	struct Action : Command {
		SDL_Keycode key = 0; // lu dans `shortcut`
		bool ctrl = false, shift = false;
	};
	enum class Dialog : uint8_t { None, Commands, Files, Confirm, Unsaved, NewPlugin };

	void AddCommands();
	void Add(std::string id, std::string title, MI icon, std::string shortcut, std::function<void()> run, std::function<bool()> enabled = {}, std::function<bool()> checked = {});
	[[nodiscard]] const Action *FindAction(std::string_view id) const;
	void Shortcuts();
	[[nodiscard]] Panel *Document() const;

	[[nodiscard]] uint64_t Key(float width, float height) const;
	[[nodiscard]] ui::WidgetBuilder Build(float width, float height);
	[[nodiscard]] ui::WidgetBuilder TitleBar();
	[[nodiscard]] ui::WidgetBuilder Toolbar();
	[[nodiscard]] ui::WidgetBuilder Activities();
	[[nodiscard]] ui::WidgetBuilder Dock(float width, float height);
	[[nodiscard]] ui::WidgetBuilder Region(Side side);
	[[nodiscard]] ui::WidgetBuilder StatusBar();
	[[nodiscard]] std::vector<ui::Menu> Menus();
	void ReadSplitters(float width, float height);
	void MoveTab(std::string_view id, Side to);
	void CloseTab(std::string_view id);
	void SwitchWorkspace(size_t index);
	void SaveLayout();

	void Open(Dialog dialog);
	void Dismiss();
	[[nodiscard]] ui::WidgetBuilder BuildDialog(float width, float height);
	[[nodiscard]] ui::WidgetBuilder Palette(float width, float height);
	void FillPalette();
	void Choose(size_t index);
	void CreatePlugin();

	Workbench &m_bench;
	fs::path m_layoutFile;
	std::unique_ptr<ui::Ui> m_ui, m_overlay;
	ui::WindowChrome m_chrome;
	PanelList m_panels;
	ScriptPanel *m_script = nullptr;
	std::vector<ui::DockTab> m_catalog;
	ui::DockLayout m_dock;
	std::vector<Workspace> m_workspaces;
	size_t m_workspace = 0;
	std::vector<Action> m_actions;
	std::string m_document = "script"; // panneau que visent Enregistrer et Annuler
	std::optional<Side> m_maximized;
	uint64_t m_revision = 0;
	bool m_closed = false;
	struct Split {
		std::string id;
		float value = 0;
	};
	std::vector<Split> m_splits; // rapports posés à la dernière construction
	std::vector<std::function<void()>> m_later; // actions qui remplacent l'arbre pendant qu'il s'affiche

	// État lié aux widgets.
	bool m_canSave = false, m_canUndo = false, m_canRedo = false, m_canBuild = false, m_hasGame = false, m_paused = false, m_canReload = false;
	std::string m_status, m_where, m_game, m_errors, m_warnings;

	Dialog m_dialog = Dialog::None;
	uint64_t m_dialogRevision = 0;
	std::string m_query;
	struct Entry {
		std::string title, detail;
		char32_t icon = 0;
		bool enabled = true;
		std::function<void()> run;
	};
	std::vector<Entry> m_entries;
	size_t m_chosen = 0;
	struct {
		std::string title, text, action;
		std::function<void()> run;
	} m_confirm;
	std::vector<std::string> m_unsaved;
	struct {
		std::string id, name, author = "studio", version = "0.1.0", description, error;
		int kind = 0; // indice dans voxel::kPluginKinds
	} m_plugin;
};

} // namespace voxelia::studio
