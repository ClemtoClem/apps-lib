#pragma once
/**
 * @file app.hpp
 * @brief Application REA : analyse multi-formats (ELF, PE/.NET, Mach-O, WASM,
 *        Java/DEX/APK, bytecode, ROM, archives), interface dockable et API JSON
 *        distante (`remote_ui`) utilisable par `pilot`.
 */
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <app/app.hpp>
#include <disasm/disasm.hpp>
#include <rea/rea.hpp>
#include <remote_ui/service.hpp>
#include <ui/dock.hpp>
#include <ui/ui.hpp>

namespace reaapp {

/// Options de lancement de l'application.
struct LaunchOptions {
	std::string open;					///< fichier à ouvrir au démarrage
	std::string language;				///< langue de l'interface (`--lang=en`)
	bool remote = false;				///< accepte les requêtes JSON des programmes / IA
	std::filesystem::path remoteFolder; ///< dossier de la socket ; vide : dossier par défaut
	rea::Arch arch = rea::Arch::X86_64;
	uint64_t base = 0;
	size_t length = 0;
};

class ReaApp final : public app::Application {
public:
	explicit ReaApp(LaunchOptions options) : m_launch(std::move(options)) {}

	/// Charge un fichier et relance l'analyse (utilisé par l'interface et l'API distante).
	bool Load(const std::string &path, bool keepProject = false);
	/// État courant pour l'API distante.
	[[nodiscard]] bool Loaded() const noexcept { return m_loaded; }
	[[nodiscard]] const std::string &Path() const noexcept { return m_path; }
	[[nodiscard]] const rea::Binary *BinaryPtr() const noexcept { return m_binary ? &*m_binary : nullptr; }
	[[nodiscard]] const rea::BinaryAnalysis &Analysis() const noexcept { return m_analysis; }
	[[nodiscard]] rea::Project &ProjectState() noexcept { return m_project; }
	[[nodiscard]] const rea::Project &ProjectState() const noexcept { return m_project; }
	[[nodiscard]] std::string ProjectPath() const { return m_projectPath; }
	void SetProjectPath(std::string path) { m_projectPath = std::move(path); }
	/// Active/désactive l'écoute des requêtes JSON (menu « Pilotage par des programmes »).
	void SetRemote(bool on);
	[[nodiscard]] bool RemoteActive() const noexcept { return m_service && m_service->Running(); }
	[[nodiscard]] size_t RemoteClients() const noexcept { return m_service ? m_service->Clients() : 0; }
	/// Sélectionne une fonction par adresse/index (API distante) et bascule sur l'onglet Code.
	bool SelectFunction(uint64_t address);
	bool SelectFunctionByName(std::string_view name);
	/// Affiche un onglet du dock (`symbols`, `code`, `apercu`, `securite`, …).
	bool ShowTab(std::string_view tab);
	/// Oublie le document courant.
	void CloseDocument();

protected:
	bool OnInit() override;
	void OnUpdate(double frameSeconds) override;
	void OnBeforeEvents() override;
	void OnFrameDrawn() override { if (m_service) m_service->FrameDrawn(); }
	void OnShutdown() override;
	void OnRender(const sdl3::FRect &area, double alpha) override;
	bool OnCloseRequested() override;
	void TitleButtons(std::vector<ui::FrameButton> &left, std::vector<ui::FrameButton> &right) override;
	void OnTitleButton(std::string_view id) override;

private:
	// ── Chargement / analyse ──────────────────────────────────────────────
	void LoadLinear();
	[[nodiscard]] bool UsesLinearDisassembly() const;
	void NewProject();
	void SaveProjectTo(const std::string &path);
	void OpenProject(const std::string &path);
	void ExportCTo(const std::string &dir);
	void ExportReportTo(const std::string &path, std::string_view format);
	void GoToAddress(const std::string &text);
	void SelectByAddress(uint64_t addr);
	[[nodiscard]] std::string NameOf(uint64_t addr) const;
	[[nodiscard]] std::string DisplayName(const rea::AnalyzedFunction &f) const;
	[[nodiscard]] std::string_view CommentFor(uint64_t address) const;

	// ── Navigation ────────────────────────────────────────────────────────
	struct NavLocation {
		int func = 0;
		uint64_t focus = 0;
	};
	void NavigateTo(int func, uint64_t focus = 0);
	void GoBack();
	void GoForward();

	// ── Interface ─────────────────────────────────────────────────────────
	void DrawLoadPrompt(ui::Context &u);
	void DrawMenu(ui::Context &u);
	void DrawPathPrompt(ui::Context &u);
	void DrawSymbols(ui::Context &u, const sdl3::FRect &r);
	void DrawSections(ui::Context &u, const sdl3::FRect &r);
	void DrawDockTab(const sdl3::FRect &r, std::string_view tab);
	void DrawCodeView(ui::Context &u, const sdl3::FRect &body);
	void DrawLinear(ui::Context &u);
	void DrawListing(ui::Context &u);
	void DrawDecompiled(ui::Context &u);
	void DrawAnnotations(ui::Context &u, const sdl3::FRect &r);
	void DrawCfg(ui::Context &u, const sdl3::FRect &area);
	void DrawXrefs(ui::Context &u);
	void DrawReferences(ui::Context &u);
	void DrawStrings(ui::Context &u);
	void DrawBytes(ui::Context &u);
	void DrawSecurity(ui::Context &u);
	void DrawSignatures(ui::Context &u);
	void DrawHeader(ui::Context &u);
	void DrawOverview(ui::Context &u);
	void DrawMetadata(ui::Context &u);
	void DrawExternals(ui::Context &u);
	void DrawEntities(ui::Context &u);
	void DrawEntropy(ui::Context &u);
	void DrawTools(ui::Context &u);

	// ── API distante (remote.cpp) ─────────────────────────────────────────
	void SetupRemote();
	void RegisterRemoteMethods();
	void ApplyRemoteTouched();

	// ── État ──────────────────────────────────────────────────────────────
	LaunchOptions m_launch;
	std::string m_path;
	std::string m_loadPath;
	std::string m_error;
	std::string m_info;
	bool m_loaded = false;
	std::optional<rea::Binary> m_binary;
	rea::BinaryAnalysis m_analysis;
	std::vector<rea::Line> m_linearLines;
	bool m_linearBuilt = false;
	rea::Arch m_linearArch = rea::Arch::X86_64;

	ui::DockLayout m_dock;
	int m_selected = 0;
	uint64_t m_focusAddr = 0;
	std::vector<NavLocation> m_back;
	std::vector<NavLocation> m_forward;
	std::vector<rea::ExternalTool> m_tools;
	std::string m_toolMessage;

	rea::Project m_project;
	std::string m_projectPath;
	std::string m_prompt;
	std::string m_promptPath;
	std::string m_renameBuf;
	std::string m_commentBuf;
	std::set<std::string> m_collapsedSections;
	std::string m_entityFilter;
	std::string m_stringQuery;
	std::string m_functionQuery;

	std::unique_ptr<remote::AppService> m_service;
	bool m_remoteTouched = false;
	int m_remoteQuit = 0;
	bool m_remoteStatusShown = false;
};

/// Construit le chemin de rapport et écrit le rapport (utilisé par le mode `--report`).
[[nodiscard]] Result<size_t, String> RunHeadlessReport(const std::filesystem::path &input, const std::filesystem::path &output, std::string_view format);

} // namespace reaapp
