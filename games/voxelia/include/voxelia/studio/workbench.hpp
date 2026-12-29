#pragma once
/**
 * @file workbench.hpp
 * @brief Base modulaire du Studio : services partagés (`Workbench`) et panneaux (`Panel`).
 *
 * Un panneau est une classe autonome qui possède son interface retenue (`ui::Ui`) et décrit ses
 * widgets avec la fabrique : par un formulaire (`FormPanel`) ou par un arbre (`BuilderPanel`). Il ne
 * connaît ni le dock ni les autres panneaux : il passe par le `Workbench`. Ajouter un panneau, c'est
 * écrire sa classe et l'inscrire dans `CreatePanels`.
 */
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jobs/jobs.hpp>
#include <sdl3/sdl3.hpp>
#include <ui/form.hpp>
#include <ui/icons.hpp>
#include <ui/retained.hpp>
#include <ui/ui.hpp>
#include <ui/viewport3d.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/studio/code_language.hpp"

namespace voxelia::studio {

using MI = ui::icons::MaterialIcons;
[[nodiscard]] constexpr char32_t Ico(MI icon) { return ui::icons::Codepoint(icon); }

class AvatarWorkshop;
class ModelWorkshop;
class WorldgenWorkshop;

/// Défaut relevé dans un fichier ou une définition (panneau « Problèmes »).
struct Problem {
	std::string source;	 // « build », « data », « content »
	std::string message; // message i18n
	bool warning = false;
	fs::path file;
	int line = 0; // à partir de 1 ; 0 : inconnue
	int column = 1;
	std::string definition; // clé d'une définition à ouvrir dans l'éditeur de données
	std::string path;		// champ de cette définition
};

/// Entrée de la palette de commandes et des menus.
struct Command {
	std::string id;
	std::string title;	  // clé i18n
	std::string shortcut; // affiché
	char32_t icon = 0;
	std::function<void()> run;
	std::function<bool()> enabled{};
	std::function<bool()> checked{};
};

/// Services partagés par les panneaux.
class Workbench {
public:
	Workbench(App &application, sdl3::Window &win, sdl3::Renderer &ren, ui::Context &immediate);
	~Workbench();
	Workbench(const Workbench &) = delete;
	Workbench &operator=(const Workbench &) = delete;

	App &app;
	sdl3::Window &window;
	sdl3::Renderer &renderer;
	ui::Context &context; // entrées de la fenêtre, surfaces dessinées
	jobs::ThreadPool worker{1}; // un thread : lectures en arrière-plan, dans l'ordre

	/// À chaque image, avant les panneaux.
	void Update();

	/// Partie en cours ; `World` : à défaut, le monde animé des menus.
	[[nodiscard]] Game *Playing() const { return app.game.get(); }
	[[nodiscard]] Game *World() const { return app.game ? app.game.get() : app.background.get(); }

	// ── Messages ──
	void SetStatus(std::string message) { m_status = std::move(message); }
	[[nodiscard]] const std::string &Status() const noexcept { return m_status; }

	// ── Navigation (relié par la coquille) ──
	std::function<void(std::string_view id)> showPanel;
	std::function<void(std::string_view id)> revealPanel; ///< seulement s'il est déjà ouvert dans cet espace
	std::function<void(std::string_view id)> showWorkspace;
	std::function<bool(std::string_view id)> panelVisible;
	std::function<void(const fs::path &, int line, int column)> openFile; // ligne 0 : sans déplacer le curseur
	std::function<void(std::string_view key, std::string_view path)> openDefinition;
	/// Montre une clé i18n d'un plugin dans l'onglet Traductions.
	std::function<void(std::string_view plugin, std::string_view key)> openTranslation;
	/// Définitions dont le nom contient ce texte : clé, nom affiché (fourni par le navigateur de données).
	std::function<std::vector<std::pair<std::string, std::string>>(std::string_view query, size_t limit)> findDefinitions;
	std::function<void()> newPlugin;
	std::function<void(bool test)> build;
	std::function<void(std::string title, std::string text, std::string action, std::function<void()> confirm)> confirm;

	// ── Sélection partagée ──
	ecs::Entity selected;
	ecs::Entity follow; // entité suivie par la caméra
	std::string texture; // texture choisie dans la liste
	/// Cadre l'entité dans la vue 3D, avec la caméra déclarée par son modèle.
	void FrameEntity(ecs::Entity e, bool resetOrbit = true);

	// ── Vue du monde et pinceau de blocs ──
	ui::Viewport3D viewport;
	struct Brush {
		bool on = false;
		int tool = 0; // 0 poser, 1 casser, 2 remplacer
		int radius = 0;
		voxel::BlockId block = voxel::kAir;
		std::string name;
		bool pick = false; // pipette armée
	} brush;
	void SetBrushBlock(std::string_view name);

	// ── Plugins ──
	/// Fichiers modifiables des plugins, relevés en arrière-plan.
	struct FileIndex {
		std::vector<ui::TreeItem> tree;
		std::vector<std::pair<std::string, fs::path>> files; // chemin affiché, fichier
	};
	[[nodiscard]] const FileIndex *Files() const noexcept { return m_files.Get(); }
	[[nodiscard]] uint64_t FilesVersion() const noexcept { return m_filesVersion; }
	void RefreshFiles() noexcept { m_filesStale = true; }
	[[nodiscard]] std::string PluginOf(const fs::path &path) const;
	/// Fichier cité par un message : relatif au projet, au dossier des plugins ou à un plugin.
	[[nodiscard]] std::optional<fs::path> ResolveFile(std::string_view cited) const;
	/// Insère du texte dans le fichier ouvert (fourni par l'éditeur de code).
	std::function<bool(std::string_view)> insertText;

	/// Aperçu d'une texture de bloc ; nul si elle est inconnue.
	[[nodiscard]] sdl3::Texture *TexturePreview(const std::string &name);
	/// Couleur moyenne de la face du dessus d'un bloc.
	[[nodiscard]] sdl3::Color BlockColor(std::string_view name);
	void ForgetTextures();

	// ── Ateliers partagés par plusieurs panneaux ──
	std::unique_ptr<ModelWorkshop> models;
	std::unique_ptr<WorldgenWorkshop> worldgen;
	std::unique_ptr<AvatarWorkshop> avatar;

	/// Problèmes par origine ; `ProblemsVersion` change avec eux.
	void SetProblems(std::string_view source, std::vector<Problem> problems);
	[[nodiscard]] const std::vector<Problem> &Problems() const noexcept { return m_problems; }
	[[nodiscard]] uint64_t ProblemsVersion() const noexcept { return m_problemsVersion; }

private:
	std::string m_status;
	std::vector<Problem> m_problems;
	uint64_t m_problemsVersion = 1;
	jobs::AsyncValue<FileIndex> m_files;
	bool m_filesStale = true;
	uint64_t m_filesVersion = 0, m_pluginsStamp = 0;
	std::map<std::string, sdl3::Texture> m_textures;
	std::map<std::string, sdl3::Color, std::less<>> m_colors;
};

/// Panneau du dock.
class Panel {
public:
	struct Info {
		std::string id;
		std::string title; // clé i18n
		MI icon;
		bool needsWorld = false; // sans monde, la coquille affiche une invitation à en ouvrir un
	};

	Panel(Workbench &bench, Info info);
	virtual ~Panel() = default;
	Panel(const Panel &) = delete;
	Panel &operator=(const Panel &) = delete;

	[[nodiscard]] const Info &About() const noexcept { return m_info; }

	/// À chaque image, affiché ou non.
	virtual void Update(float dt) { (void)dt; }
	/// Affiche le panneau ; appelé seulement quand il est visible.
	virtual void Present(const sdl3::FRect &area, float dt) = 0;

	// ── Document : Ctrl+S, Ctrl+Z et Ctrl+Y vont au dernier panneau de travail touché ──
	[[nodiscard]] virtual bool HasDocument() const { return false; }
	[[nodiscard]] virtual bool Dirty() const { return false; }
	/// Point « non enregistré » sur l'onglet ; des panneaux qui partagent un document ne le montrent qu'une fois.
	[[nodiscard]] virtual bool Marked() const { return Dirty(); }
	/// Documents à enregistrer, tous confondus (fermeture du Studio).
	[[nodiscard]] virtual std::vector<std::string> Unsaved() const { return {}; }
	virtual void SaveAll() {}
	[[nodiscard]] virtual bool CanUndo() const { return false; }
	[[nodiscard]] virtual bool CanRedo() const { return false; }
	virtual void Save() {}
	virtual void Undo() {}
	virtual void Redo() {}
	/// Ce que le panneau écrit dans la barre d'état (position du curseur, dimensions…).
	[[nodiscard]] virtual std::string Where() const { return {}; }
	/// Le clavier appartient au panneau (Ctrl+Z d'un champ de texte…).
	[[nodiscard]] virtual bool Typing() const { return m_ui->Typing(); }

	virtual void FilesChanged(const FileChanges &changes) { (void)changes; }
	/// La partie change ou se termine : oublier ce qui s'y rapporte.
	virtual void GameReleased() {}

	[[nodiscard]] ui::Ui &Host() noexcept { return *m_ui; }
	[[nodiscard]] const ui::Ui &Host() const noexcept { return *m_ui; }

protected:
	Workbench &bench;

private:
	Info m_info;
	std::unique_ptr<ui::Ui> m_ui;
};

/// Panneau décrit par un formulaire à chaque image.
class FormPanel : public Panel {
public:
	FormPanel(Workbench &b, Info info) : Panel(b, std::move(info)), form(Host()) {}
	void Present(const sdl3::FRect &area, float dt) override {
		form.Begin();
		Describe(form);
		form.End(dt, area);
	}

protected:
	virtual void Describe(ui::Form &f) = 0;
	ui::Form form;
};

/// Panneau bâti par la fabrique, reconstruit quand `Key` change.
class BuilderPanel : public Panel {
public:
	using Panel::Panel;
	void Present(const sdl3::FRect &area, float dt) override {
		Host().Rebuild(ui::Signature{}.Add(Key()).Add(m_revision).Add(ui::I18n().Version()).value, [this] { return Build(); });
		Host().Present(dt, area);
		for (const auto &action : std::exchange(m_later, {}))
			action();
	}

protected:
	[[nodiscard]] virtual uint64_t Key() const { return 0; }
	[[nodiscard]] virtual ui::WidgetBuilder Build() = 0;
	void Refresh() noexcept { ++m_revision; }
	/// Action qui détruirait le widget appelant : exécutée après l'affichage.
	void Later(std::function<void()> action) { m_later.push_back(std::move(action)); }

private:
	uint64_t m_revision = 0;
	std::vector<std::function<void()>> m_later;
};

// ── Panneaux, par groupe (un fichier chacun, `src/studio/panels/`) ──
using PanelList = std::vector<std::unique_ptr<Panel>>;
void AddFilePanels(Workbench &bench, PanelList &out);	  // explorateur
void AddCodePanels(Workbench &bench, PanelList &out);	  // éditeur de code
void AddOutputPanels(Workbench &bench, PanelList &out);	  // console, terminal, problèmes
void AddWorldPanels(Workbench &bench, PanelList &out);	  // vue 3D, entités, propriétés, mécanismes, performances
void AddInspectPanels(Workbench &bench, PanelList &out);  // monde, faune, blocs, SQL
void AddWorkshopPanels(Workbench &bench, PanelList &out); // modèles, peinture, UV, textures, génération du monde
void AddDataPanels(Workbench &bench, PanelList &out);	  // données : navigateur, éditeur
void AddTextPanels(Workbench &bench, PanelList &out);	  // traductions
void AddPluginPanels(Workbench &bench, PanelList &out);	  // plugins
void AddAvatarPanels(Workbench &bench, PanelList &out);	  // personnage : bibliothèque, contenu, vue, corps, propriétés, animation
[[nodiscard]] PanelList CreatePanels(Workbench &bench);

} // namespace voxelia::studio
