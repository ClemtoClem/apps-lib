// Voxelia Studio — IDE des mods dans une seconde fenêtre SDL (son propre sdl3::Renderer,
// son canvas et son contexte d'interface) : explorateur de fichiers des mods, éditeur de
// code (onglets, coloration, vérification, exécution dans la partie), panneaux Monde,
// Entités, Blocs et SQL, console de la partie.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <deque>
#include <format>
#include <fstream>
#include <iterator>
#include <map>

#include <core/log.hpp>
#include <core/string.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <sdl3/render/image.hpp>
#include <stdlib/stdlib.hpp>
#include <sdl3/input/input.hpp>
#include <ui/builder.hpp>
#include <ui/dock.hpp>
#include <ui/i18n.hpp>
#include <ui/retained.hpp>
#include <ui/ui.hpp>
#include <ui/viewport3d.hpp>
#include <ui/window_frame.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/app/terminal.hpp"
#include "voxelia/studio/code_editor.hpp"
#include "voxelia/studio/content_editor.hpp"
#include "voxelia/studio/model_workshop.hpp"
#include "voxelia/studio/panels.hpp"
#include "voxelia/studio/worldgen_workshop.hpp"
#include "voxelia/scripting/completion.hpp"
#include "voxelia/ui/style.hpp"
#include "voxelia/editor/world_editor.hpp"

namespace voxelia {

using Rect = sdl3::FRect;
using sdl3::Rgba;
namespace icons = ui::icons;

namespace {

using Document = studio::CodeDocument;
using studio::ByteToColumn;
using studio::ColumnToByte;

enum class ConsoleKind : uint8_t { Info, Command, Warning, Error, Reload };

// ── Arborescence des fichiers (construite sur un thread) ──────────────────
/// Construit le nœud de `path` en un seul parcours ; renvoie vrai si le répertoire contient
/// au moins un script ou un JSON (les sous-répertoires vides sont ainsi élagués sans re-parcours).
bool BuildFileNode(const fs::path &path, std::string name, ui::TreeNode &out) {
	out = {};
	out.id = path.string();
	out.label = std::move(name);
	out.isDir = fs::is_directory(path);
	if (!out.isDir) {
		return studio::IsCodeFile(path);
	}
	std::error_code ec;
	std::vector<fs::path> dirs, files;
	for (const auto &e : fs::directory_iterator(path, fs::directory_options::skip_permission_denied, ec)) {
		if (e.is_directory()) {
			dirs.push_back(e.path());
		} else if (e.is_regular_file()) {
			if (studio::IsCodeFile(e.path()))
				files.push_back(e.path());
		}
	}
	std::ranges::sort(dirs);
	std::ranges::sort(files);
	for (const auto &d : dirs) {
		ui::TreeNode child;
		if (BuildFileNode(d, d.filename().string(), child))
			out.children.push_back(std::move(child));
	}
	for (const auto &f : files) {
		ui::TreeNode leaf;
		leaf.id = f.string();
		leaf.label = f.filename().string();
		leaf.isDir = false;
		out.children.push_back(std::move(leaf));
	}
	return !out.children.empty();
}

/// Racines de l'arbre : un nœud par mod (id, dossier).
std::vector<ui::TreeNode> BuildFileTree(const std::vector<std::pair<std::string, fs::path>> &mods) {
	std::vector<ui::TreeNode> roots;
	roots.reserve(mods.size());
	for (const auto &[id, dir] : mods)
		if (fs::is_directory(dir)) {
			ui::TreeNode node;
			(void)BuildFileNode(dir, id, node);
			roots.push_back(std::move(node)); // le mod reste visible même vide pour permettre d'y créer des fichiers
		}
	return roots;
}

/// Conversion de l'arbre de fichiers (u::TreeNode de l'explorateur immédiat) vers les nœuds
/// du widget retenu `TreeView`.
std::vector<ui::TreeItem> ToTreeItems(const std::vector<ui::TreeNode> &nodes) {
	std::vector<ui::TreeItem> out;
	out.reserve(nodes.size());
	for (const ui::TreeNode &n : nodes) {
		ui::TreeItem it;
		it.id = n.id;
		it.label = n.label;
		it.isDir = n.isDir;
		it.children = ToTreeItems(n.children);
		out.push_back(std::move(it));
	}
	return out;
}

/// Mots qui classent un message de la console, écrite dans la langue courante (séparés par « | »).
struct ConsoleWords {
	std::vector<std::string> error = Split(ui::Tr("studio.console.words.error"));
	std::vector<std::string> warning = Split(ui::Tr("studio.console.words.warning"));

	static std::vector<std::string> Split(std::string_view list) {
		std::vector<std::string> out;
		for (size_t at = 0; at < list.size();) {
			const size_t end = std::min(list.find('|', at), list.size());
			if (end > at)
				out.emplace_back(list.substr(at, end - at));
			at = end + 1;
		}
		return out;
	}
};

/// Type d'un message : à sa clé si c'est un message du jeu, sinon aux mots du texte affiché (mods, scripts).
ConsoleKind ClassifyConsole(std::string_view raw, std::string_view shown, const ConsoleWords &words) {
	if (raw.starts_with(">"))
		return ConsoleKind::Command;
	if (MessageKey(raw).starts_with("app.reload."))
		return ConsoleKind::Reload;
	if (IsErrorMessage(raw))
		return ConsoleKind::Error;
	const std::string low = String(std::string(shown)).ToLower();
	const auto has = [&](const std::string &w) { return low.find(w) != std::string::npos; };
	if (has("error") || has(".script:") || std::ranges::any_of(words.error, has))
		return ConsoleKind::Error;
	if (has("warning") || std::ranges::any_of(words.warning, has))
		return ConsoleKind::Warning;
	return ConsoleKind::Info;
}

/// Console du jeu dans la langue courante, refaite quand elle change (nouveau message, autre langue).
struct ConsoleText {
	std::vector<std::string> lines;
	std::vector<ConsoleKind> kinds;
	size_t counts[5]{}; // par filtre ; 0 : tous

	void Update(Game *game) {
		const uint64_t key = game ? ui::Signature{}.Add(reinterpret_cast<uintptr_t>(game)).Add(game->ConsoleRevision()).Add(i18n::I18n().Version()).value : 0;
		if (key == m_key)
			return;
		m_key = key;
		*this = ConsoleText{{}, {}, {}, key};
		if (!game)
			return;
		const ConsoleWords words;
		for (const std::string &raw : game->ConsoleLines()) {
			lines.push_back(i18n::Localize(raw));
			kinds.push_back(ClassifyConsole(raw, lines.back(), words));
			++counts[size_t(kinds.back() == ConsoleKind::Error ? 1 : kinds.back() == ConsoleKind::Warning ? 2 : kinds.back() == ConsoleKind::Command ? 3 : kinds.back() == ConsoleKind::Reload ? 4 : 0)];
		}
		counts[0] = lines.size();
	}

	uint64_t m_key = 1;
};

/// Problème bloquant de l'analyse (référence absente), reconnu à la clé du message.
bool IsHardProblem(std::string_view problem) {
	for (std::string_view w : {"unknown", "missing", "not_found", "dependency_disabled", "introuvable", "inconnu"})  // i18n: mots cherchés, jamais affichés
		if (problem.find(w) != std::string_view::npos)
			return true;
	return false;
}

/// Lien « chemin.script:ligne[:colonne] » (ou .json) dans un message de la console.
struct FileLink {
	std::string path;
	int line = 1, column = 1;
	size_t begin = 0, end = 0;
};

std::optional<FileLink> FindFileLink(std::string_view l) {
	for (std::string_view ext : {".script:", ".json:"}) {
		const size_t e = l.find(ext);
		if (e == std::string_view::npos)
			continue;
		size_t b = e;
		while (b > 0 && l[b - 1] != ' ' && l[b - 1] != '[' && l[b - 1] != '(' && l[b - 1] != '\'' && l[b - 1] != '"')
			--b;
		size_t p = e + ext.size();
		const size_t digits = p;
		while (p < l.size() && std::isdigit(static_cast<unsigned char>(l[p])))
			++p;
		if (p == digits)
			continue;
		FileLink link;
		link.path = std::string(l.substr(b, e + ext.size() - 1 - b));
		link.line = std::atoi(std::string(l.substr(digits, p - digits)).c_str());
		if (p + 1 < l.size() && l[p] == ':' && std::isdigit(static_cast<unsigned char>(l[p + 1]))) {
			const size_t c0 = ++p;
			while (p < l.size() && std::isdigit(static_cast<unsigned char>(l[p])))
				++p;
			link.column = std::atoi(std::string(l.substr(c0, p - c0)).c_str());
		}
		link.begin = b;
		link.end = p;
		return link;
	}
	return std::nullopt;
}

/// Chemin d'un fichier cité par un message (relatif au dossier des mods, au mod, ou suffixe).
std::optional<fs::path> ResolveModFile(App &app, std::string_view rel) {
	std::error_code ec;
	const fs::path direct = app.opt.mods / std::string(rel);
	if (fs::exists(direct, ec))
		return direct;
	for (const voxel::ModInfo &m : app.content.mods.Mods()) {
		if (fs::exists(m.directory / std::string(rel), ec))
			return m.directory / std::string(rel);
		for (const fs::path &script : m.scripts)
			if (script.generic_string().ends_with(std::string(rel)))
				return script;
	}
	return std::nullopt;
}

// ── Panneau de droite : onglets construits à l'ouverture, contenu chargé en arrière-plan ──
//
// Chaque panneau suit le même schéma : une capture légère sur le thread principal (seul
// propriétaire de l'ECS et du monde), puis le travail lourd (tri, filtrage, comptage, mise en
// forme, requêtes SQL) dans `jobs::AsyncValue` sur un thread dédié. Tant qu'aucune donnée n'est
// prête, le panneau affiche `ui::Context::Loader` ; pendant un rafraîchissement, l'ancienne
// valeur reste affichée.

enum class PanelKind : uint8_t { World, Entities, Blocks, Sql, Analysis };

struct RightPanel {
	PanelKind kind;
	ui::TabItem tab;
	bool needsGame = true;
};

struct WorldView {
	std::vector<std::string> info;
	std::vector<std::pair<std::string, double>> systems; // trié par coût décroissant
	double totalMs = 0;
};
struct EntityView {
	size_t total = 0;
	std::vector<std::pair<std::string, size_t>> byKind; // trié par effectif décroissant
	std::vector<std::string> nearest;
};
struct BlockRow {
	std::string name, label;
};
struct BlockView {
	std::vector<BlockRow> rows;
	size_t matched = 0, total = 0;
};
struct SqlTablesView {
	std::vector<std::string> tables;
};
struct SqlQueryView {
	std::vector<std::string> columns;
	std::vector<std::string> lines; // lignes mises en forme (colonnes séparées par « | »)
	size_t rowCount = 0;
	std::string plan, error;
	double ms = 0;
};

struct PanelsState {
	std::vector<RightPanel> tabs;
	int active = 0;
	std::unique_ptr<jobs::ThreadPool> worker; // un thread : chargement des panneaux
	jobs::AsyncValue<WorldView> world;
	jobs::AsyncValue<EntityView> entities;
	jobs::AsyncValue<BlockView> blocks;
	jobs::AsyncValue<SqlTablesView> tables;
	jobs::AsyncValue<SqlQueryView> query;
	uint64_t nextRefresh = 0;
	const void *game = nullptr; // partie dont les données sont affichées
	std::string blockFilter, loadedBlockFilter = "\x01";
	size_t loadedBlockCount = 0;
	float entityRadius = 48.f, loadedRadius = -1.f;
	std::string spawnKind = "core:sheep"; // créature à faire apparaître depuis le panneau Entités
	std::string sqlQuery = "SELECT type, mod, data FROM events ORDER BY tick DESC LIMIT 20";
	std::string structureFilter; // filtre du banc d'essai (structures)
	// Analyse du contenu (calcul synchrone, rafraîchi périodiquement ou à la demande).
	bool analysisBuilt = false;
	uint64_t analysisRefresh = 0;
	std::vector<std::string> analysisSummary, analysisProblems;

	/// Annule tout et attend le thread (avant de libérer les données qu'il lit).
	void Reset() {
		world.Clear();
		entities.Clear();
		tables.Clear();
		query.Clear();
		if (worker)
			worker->WaitIdle();
		nextRefresh = 0;
		loadedRadius = -1.f;
		analysisBuilt = false;
		analysisRefresh = 0;
	}
};

RightPanel MakePanel(PanelKind kind, std::string id, std::string label, char32_t icon, sdl3::Color color, std::string tooltip, bool needsGame) {
	RightPanel p{kind, {}, needsGame};
	p.tab.id = std::move(id);
	p.tab.label = std::move(label);
	p.tab.icon = icon;
	p.tab.iconColor = color;
	p.tab.buttons.clear(); // pas de bouton fermer
	p.tab.tooltip = std::move(tooltip);
	return p;
}

/// Onglets du panneau de droite (construits une fois, à l'ouverture du Studio) : libellés et
/// info-bulles sont des clés, traduites à l'affichage.
std::vector<RightPanel> BuildPanels(const ui::Theme &th) {
	return {
		MakePanel(PanelKind::World, "world", "world.world", ui::icons::Codepoint(ui::icons::MaterialIcons::PUBLIC), th.info, "studio.right.world.tooltip", true),
		MakePanel(PanelKind::Entities, "entities", "world.entities", ui::icons::Codepoint(ui::icons::MaterialIcons::PETS), th.warning, "studio.right.entities.tooltip", true),
		MakePanel(PanelKind::Blocks, "blocks", "ui.blocks", ui::icons::Codepoint(ui::icons::MaterialIcons::VIEW_IN_AR), th.success, "studio.right.blocks.tooltip", false),
		MakePanel(PanelKind::Sql, "sql", "studio.panel.sql", ui::icons::Codepoint(ui::icons::MaterialIcons::STORAGE), Rgba(198, 120, 221), "studio.right.sql.tooltip", true),
		MakePanel(PanelKind::Analysis, "analysis", "ui.analysis", ui::icons::Codepoint(ui::icons::MaterialIcons::FACT_CHECK),
				  th.warning, "studio.right.analysis.tooltip", false),
	};
}

/// Entité sous le rayon (AABB la plus proche), ou entité nulle.

/// Couleur moyenne d'une couche de texture 16×16 (pastille d'aperçu).
/// Repères de la mécanique dans la vue 3D : lumières (petits cubes de leur couleur), câbles
/// et poulie des contrepoids, ancres des autres joints.
void BuildMechanismBoxes(Game &g, std::vector<voxel::BoxInstance> &out) {
	ecs::World &w = g.Ecs();
	w.MakeQuery<const voxel::LightEmitter, const voxel::Transform>().Each([&](const voxel::LightEmitter &l, const voxel::Transform &t) {
		const math::FVector3 p = t.position + voxel::RotateYaw(l.offset, t.yaw);
		out.push_back({p, {0.08f, 0.08f, 0.08f}, uint8_t(std::min(1.f, l.color.x) * 255), uint8_t(std::min(1.f, l.color.y) * 255),
					   uint8_t(std::min(1.f, l.color.z) * 255), 255});
	});
	w.MakeQuery<const voxel::Joints, const voxel::Transform>().Each([&](const voxel::Joints &js, const voxel::Transform &ta) {
		for (const voxel::Joint &j : js.list) {
			const ecs::Entity b = voxel::FindByUid(w, j.target);
			const auto *tb = b ? w.Get<voxel::Transform>(b) : nullptr;
			const math::FVector3 anchor = ta.position + voxel::RotateYaw(j.anchor, ta.yaw);
			if (j.type == voxel::JointType::Pulley && tb) { // poulie au-dessus du plus haut, deux câbles verticaux
				const float top = std::max(ta.position.y, tb->position.y) + 3.f;
				const math::FVector3 pa{ta.position.x, top, ta.position.z}, pb{tb->position.x, top, tb->position.z};
				out.push_back({(pa + pb) * 0.5f, {std::fabs(pa.x - pb.x) * 0.5f + 0.3f, 0.25f, std::fabs(pa.z - pb.z) * 0.5f + 0.3f}, 120, 120, 130, 255});
				for (const math::FVector3 &q : {ta.position, tb->position}) {
					const float h = (top - q.y) * 0.5f;
					out.push_back({{q.x, q.y + h, q.z}, {0.03f, std::max(0.01f, h), 0.03f}, 40, 40, 44, 255});
				}
			} else {
				out.push_back({anchor, {0.06f, 0.06f, 0.06f}, 255, 200, 80, 255});
			}
		}
	});
}

sdl3::Color LayerColor(const Content &content, uint16_t layer) {
	const uint8_t *px = content.textureLayers.data() + size_t(layer) * voxel::kTextureSize * voxel::kTextureSize * 4;
	uint32_t acc[3] = {};
	for (int i = 0; i < voxel::kTextureSize * voxel::kTextureSize; ++i)
		for (int k = 0; k < 3; ++k)
			acc[k] += px[size_t(i) * 4 + size_t(k)];
	return sdl3::Rgba(uint8_t(acc[0] / voxel::kTextureSize * voxel::kTextureSize), uint8_t(acc[1] / voxel::kTextureSize * voxel::kTextureSize), uint8_t(acc[2] / voxel::kTextureSize * voxel::kTextureSize));
}

/// Texture 16×16 d'une couche (mise en cache par nom) pour l'aperçu, à l'échelle au plus proche.
sdl3::Texture *TexturePreview(sdl3::Renderer &ren, std::map<std::string, sdl3::Texture> &cache, const std::string &name,
							  const uint8_t *rgba) {
	if (auto it = cache.find(name); it != cache.end())
		return &it->second;
	auto tex = sdl3::Texture::Create(ren, voxel::kTextureSize, voxel::kTextureSize, sdl3::PixelFormat::RGBA32);
	if (!tex)
		return nullptr;
	tex.Value().SetScaleMode(sdl3::ScaleMode::NEAREST);
	tex.Value().Update(rgba, voxel::kTextureSize * 4);
	auto [ins, _] = cache.emplace(name, std::move(tex.Value()));
	return &ins->second;
}


} // namespace

struct Studio::Impl {
	App &app;
	Studio *studio = nullptr;
	explicit Impl(App &a, Studio *st) : app(a), studio(st) {}

	sdl3::Window window;
	sdl3::Renderer renderer;
	sdl3::Canvas canvas;
	std::unique_ptr<ui::Context> ui;
	std::unique_ptr<ui::Ui> shellUi; // interface principale retenue (factory builder : chrome, dock, panneaux)
	std::unique_ptr<ui::Ui> overlayUi; // vue 3D plein écran retenue (caméra studio)
	std::function<void(ui::Context &, std::string_view)> drawPanelImmediate; // panneau encore dessiné en mode immédiat (feuille Custom)
	std::vector<std::function<void()>> deferredJobs; // panneaux retenus (Ui dédiés) présentés après la coquille
	uint64_t shellRevision = 1;
	uint64_t shellBuiltKey = ~uint64_t(0);
	uint64_t explorerDataVersion = 0;
	float lastSplitLeft = -1.f, lastSplitRight = -1.f, lastSplitBottom = -1.f;
	std::function<void(const fs::path &, const std::string &, bool)> openFileAction;
	// Actions appelées par les widgets retenus (reliées chaque image aux lambdas de Frame).
	std::function<void()> actSave, actCheck, actRun, actReloadFile, actReloadScripts, actNewMod, actResetLayout;
	std::function<void()> actCreateMod, actCancelMod, actBack3d;
	// État lié des widgets de la coquille (mis à jour ciblé à chaque image, sans reconstruire l'arbre).
	bool uiCanSave = false, uiCanCheck = false, uiCanRun = false, uiCanReload = false, uiHasGame = false;
	bool uiHasDoc = false, uiIs3d = false, uiCanReloadScripts = false, uiEditWorld = false;
	bool rightDirty = true;
	bool consoleDirty = true;
	bool texturesDirty = true;
	bool editorDirty = true;
	uint64_t editorSignature = ~uint64_t(0);
	uint64_t consoleSignature = ~uint64_t(0);
	std::string uiStatusText, uiWhereText, uiGameText, uiTabLabel;
	std::unique_ptr<ui::WindowChrome> chrome; // encadrement custom (déplacement, réduire, agrandir, fermer)
	std::unique_ptr<ui::Ui> modsUi;			 // panneau « Mods » retenu (factory builder)
	std::unique_ptr<ui::Ui> outlinerUi;		 // World Outliner retenu (tableau virtualisé)
	std::unique_ptr<ui::Ui> propsUi;		 // inspecteur de l'entité sélectionnée (retenu)
	std::unique_ptr<ui::Ui> contentUi;		 // éditeur de contenu
	std::unique_ptr<ui::Ui> modelsUi;		 // catalogue des modèles
	std::unique_ptr<ui::Ui> perfUi;			 // performances (tuiles + courbes, retenu)
	studio::ModWatcher modWatcher;			 // surveillance du dossier des mods (thread de fond)
	studio::ModsPanelState modsPanel;		 // demandes du panneau « Mods » (fichier à ouvrir)
	studio::PropertiesState props;			 // état de l'inspecteur entre deux images
	std::vector<Document> docs;
	int active = -1;
	bool editorFocus = false;
	std::set<std::string> treeExpanded;	// nœuds dépliés de l'arborescence
	std::string explorerSelected;		   // nœud sélectionné (focus) de l'explorateur
	std::string renamingPath;			   // fichier/dossier en cours de renommage (vide : aucun)
	std::string renameBuffer;
	jobs::AsyncValue<std::vector<studio::Symbol>> symbols; // fonctions déclarées dans les mods
	std::optional<std::pair<fs::path, int>> pendingDefinition; // définition à ouvrir (fichier, ligne)
	jobs::AsyncValue<std::vector<ui::TreeNode>> fileTree; // arborescence construite sur un thread
	bool treeDirty = true;				   // arborescence à reconstruire (mod ajouté/retiré, fichier changé)
	std::string treeStamp;				   // liste des mods de la dernière arborescence demandée
	// Dialogue « Nouveau mod ».
	bool newModOpen = false;
	bool newModFocus = false;
	std::string newModId = std::string(ui::Tr("studio.newmod.default_id")), newModName = std::string(ui::Tr("studio.newmod.default_name")), newModAuthor = "studio", newModVersion = "0.1.0";
	std::string newModDesc, newModError;
	std::string consoleLine;
	std::string status = i18n::Msg("studio.status.ready"); // traduit à l'affichage (`i18n::Localize`)
	float charW = 8.f;
	struct SimulatedDrag {
		float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		int step = 0; // négatif : attente ; 0 : rien ; 1..14 : en cours
		uint16_t mods = 0;
		std::string typed;
	};
	std::string simulatedText; // lu par l'évènement après la fin du geste
	std::deque<SimulatedDrag> drags; // gestes simulés, joués l'un après l'autre
	std::string screenshot;
	int screenshotDelay = 0; // images à attendre avant la capture (panneaux chargés)
	bool firstFrame = true;
	std::vector<fs::path> pendingOpen;
	size_t lastCx = 0, lastCy = 0; // position du curseur à l'image précédente (défilement automatique)
	float consoleScrollX = 0, consoleScrollY = 0, consoleWidth = 0;
	bool consoleFollow = true;
	ConsoleText consoleText;
	PanelsState panels; // panneau de droite (onglets, chargement asynchrone)
	ui::Viewport3D viewport; // vue 3D du monde en direct (caméra studio)
	ui::DockLayout dock;	 // disposition ancrable (gauche/centre/droite/bas)
	ecs::Entity selectedEntity; // entité sélectionnée dans le viewport
	std::string textureQuery;	 // recherche de l'onglet Textures
	std::string selectedTexture; // texture sélectionnée (onglets Textures / UV)
	std::map<std::string, sdl3::Texture> texturePreviews; // aperçus de textures (cache)
	studio::MechanismState mechanisms; // éditeur de mécanismes (phase 3)
	studio::CodeEditor codeEditor;	   // éditeur de code (phase 4)
	int consoleFilter = 0;			   // 0 tout, 1 erreurs, 2 avertissements, 3 commandes, 4 rechargements
	std::vector<std::string> consoleHistory;
	int historyIndex = -1;
	std::string consoleHint; // propositions de complétion
	studio::PerfState perf;	 // métriques en temps réel
	DebugView debugView;	 // superpositions de la vue 3D (phase 5)
	bool tabMode = false;	   // false = espaces, true = caractère de tabulation
	int tabSize = 4;		   // largeur de la tabulation (en espaces)
	bool tabConfigOpen = false; // panneau de configuration de la tabulation ouvert
	bool show3d = false;
	std::vector<std::string> pendingTabs; // onglets à activer (--studio-tab)
	// Phase 1 : espaces de travail, outliner, suivi caméra.
	std::vector<studio::Workspace> workspaces;
	size_t workspace = 0;
	fs::path layoutFile;
	studio::OutlinerState outliner;
	ecs::Entity follow;			  // entité suivie par la caméra de la vue 3D
	const void *followGame = nullptr; // partie à laquelle `follow` appartient
	float paintZoom = 0, paintPanX = 0, paintPanY = 0; // panneau « Peinture »
	std::unique_ptr<studio::ContentEditor> content;		 // blocs, biomes, structures
	std::unique_ptr<studio::ModelWorkshop> models;		 // phase 2 : atelier de modélisation
	std::unique_ptr<studio::WorldgenWorkshop> worldgen;	 // phase 6 : génération du monde
	std::string pendingModel;							 // --studio-tab model:ID

	// ── Édition du monde (pinceau de blocs) ───────────────────────────────
	bool editWorld = false;		  // mode « édition des blocs » actif dans la vue 3D
	int editTool = 0;			  // 0 placer, 1 casser, 2 remplacer
	int editRadius = 0;			  // rayon du pinceau (0 : un bloc)
	voxel::BlockId editBlock = voxel::kAir; // bloc à poser
	std::string editBlockName;	  // identifiant qualifié du bloc du pinceau
	bool editPick = false;		  // pipette armée : le prochain clic choisit le bloc
	std::string editStatus;		  // dernier message (bloc posé, erreur…)
	struct EditChange {
		math::IVec3 pos;
		voxel::BlockId before;
	};
	std::vector<EditChange> editUndo, editRedo; // historique du pinceau
	bool editPress = false;		  // clic en cours (press/release) dans la vue
	float editPressX = 0, editPressY = 0;
	int editPressButton = 0;

	void SwitchWorkspace(size_t index) {
		if (index >= workspaces.size())
			return;
		workspaces[workspace].layout = dock.Capture();
		workspace = index;
		dock.Apply(workspaces[workspace].layout, studio::PanelCatalog());
	}
	void SaveLayout() {
		if (workspaces.empty() || layoutFile.empty())
			return;
		workspaces[workspace].layout = dock.Capture();
		studio::SaveWorkspaces(layoutFile, workspaces, workspaces[workspace].id);
	}

	/// Déplace un onglet du dock vers une autre région (glisser-déposer retenu).
	void MoveDockTab(std::string_view id, ui::DockLayout::Side target) {
		ui::DockState st = dock.Capture();
		std::string idStr(id);
		int from = -1;
		for (int i = 0; i < 4; ++i) {
			const auto &tabs = st.regions[size_t(i)].tabs;
			if (std::find(tabs.begin(), tabs.end(), idStr) != tabs.end()) {
				from = i;
				break;
			}
		}
		if (from < 0)
			return;
		if (from == int(target)) { // même région : simple activation
			dock.Activate(target, id);
			++shellRevision;
			return;
		}
		auto &src = st.regions[size_t(from)];
		const auto it = std::find(src.tabs.begin(), src.tabs.end(), idStr);
		const size_t idx = size_t(it - src.tabs.begin());
		const bool wasActive = src.active == idStr;
		src.tabs.erase(it);
		if (wasActive)
			src.active = src.tabs.empty() ? std::string() : src.tabs[std::min(idx, src.tabs.size() - 1)];
		auto &dst = st.regions[size_t(target)];
		dst.tabs.push_back(idStr);
		dst.active = idStr;
		dst.visible = true;
		dock.Apply(st, studio::PanelCatalog());
		++shellRevision;
	}

	// ── Explorateur de fichiers : arbre asynchrone et actions ──
	std::string ModOfPath(const fs::path &path) const {
		for (const voxel::ModInfo &m : app.content.mods.Mods())
			if (path.string().starts_with(m.directory.string()))
				return m.id;
		return {};
	}
	void RequestFileTree() {
		std::vector<std::pair<std::string, fs::path>> mods;
		std::string stamp;
		for (const voxel::ModInfo &m : app.content.mods.Mods()) {
			mods.emplace_back(m.id, m.directory);
			stamp += m.id + "|" + m.directory.string() + ";";
		}
		treeStamp = std::move(stamp);
		treeDirty = false;
		RequestSymbols();
		fileTree.Request(jobs::ThreadPool::Global(), [mods = std::move(mods)](std::stop_token) { return BuildFileTree(mods); });
	}
	/// Fonctions déclarées dans tous les fichiers des mods : prototypes, complétion, définitions.
	void RequestSymbols() {
		std::vector<fs::path> roots;
		for (const voxel::ModInfo &m : app.content.mods.Mods())
			roots.push_back(m.directory);
		symbols.Request(jobs::ThreadPool::Global(), [roots = std::move(roots)](std::stop_token stop) {
			std::vector<studio::Symbol> out;
			std::error_code ec;
			for (const fs::path &root : roots)
				for (const auto &e : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
					if (stop.stop_requested())
						return out;
					const studio::Language language = studio::LanguageOf(e.path());
					if (language != studio::Language::Script && language != studio::Language::Glsl)
						continue;
					std::ifstream in(e.path(), std::ios::binary);
					const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
					std::ranges::move(studio::ParseSymbols(language, text, e.path()), std::back_inserter(out));
				}
			return out;
		});
	}
	void PollFileTree() {
		(void)symbols.Poll();
		if (fileTree.Poll())
			++explorerDataVersion;
		std::string stamp;
		for (const voxel::ModInfo &m : app.content.mods.Mods())
			stamp += m.id + "|" + m.directory.string() + ";";
		if (treeDirty || stamp != treeStamp)
			RequestFileTree();
	}
	void OpenExplorerPath(const fs::path &path) {
		if (path.empty() || !openFileAction)
			return;
		std::error_code ec;
		if (fs::is_directory(path, ec))
			return;
		const std::string mod = ModOfPath(path);
		openFileAction(path, mod, true);
	}
	void CommitRename() {
		if (renamingPath.empty()) {
			renamingPath.clear();
			return;
		}
		if (!renameBuffer.empty()) {
			const fs::path src(renamingPath);
			const fs::path dst = src.parent_path() / renameBuffer;
			std::error_code ec;
			if (src != dst)
				fs::rename(src, dst, ec);
			status = ec ? i18n::Msg("studio.status.rename_failed", ec.message()) : i18n::Msg("studio.status.renamed", dst.filename().string());
			if (!ec)
				RequestFileTree();
		}
		renamingPath.clear();
		++shellRevision;
	}
	void DuplicateExplorerPath(const fs::path &target) {
		if (target.empty())
			return;
		const fs::path dst = target.parent_path() / (i18n::Fmt("studio.explorer.copy_name", target.stem().string()) + target.extension().string());
		std::error_code ec;
		if (fs::is_directory(target))
			fs::copy(target, dst, fs::copy_options::recursive, ec);
		else
			fs::copy(target, dst, ec);
		status = ec ? i18n::Msg("studio.status.duplicate_failed", ec.message()) : i18n::Msg("studio.status.duplicated", dst.filename().string());
		if (!ec)
			RequestFileTree();
		++shellRevision;
	}
	void DeleteExplorerPath(const fs::path &target) {
		if (target.empty())
			return;
		std::error_code ec;
		fs::remove_all(target, ec);
		status = ec ? i18n::Msg("studio.status.delete_failed", ec.message()) : i18n::Msg("studio.status.deleted", target.filename().string());
		std::erase_if(docs, [&](const Document &d) { return d.path.string().starts_with(target.string()); });
		active = docs.empty() ? -1 : std::min(active, int(docs.size()) - 1);
		if (!ec)
			RequestFileTree();
		++shellRevision;
	}

	/// Zone d'édition de code (feuille `Custom` du panneau Script retenu).
	void DrawEditorCanvas(ui::Context &u) {
		Document *d = active >= 0 && active < int(docs.size()) ? &docs[size_t(active)] : nullptr;
		const Rect editor = u.Remaining();
		if (!d) {
			u.Canvas().TextCentered(editor, ui::Tr("studio.editor.empty"), u.Style().textDim, 15.f);
			return;
		}
		studio::EditorEnv env;
		env.tabMode = tabMode;
		env.tabSize = tabSize;
		Game *game = app.game.get();
		env.symbols = symbols.Get() ? std::span<const studio::Symbol>(*symbols.Get()) : std::span<const studio::Symbol>();
		env.open = [this](const fs::path &file, int line) { pendingDefinition = {file, line}; };
		env.complete = [game](std::string_view prefix) { return Completions(game, prefix); };
		bool focused = editorFocus && !newModOpen;
		codeEditor.Draw(u, editor, *d, env, focused);
		if (!newModOpen)
			editorFocus = focused;
	}

	// ── Console : saisie (historique, complétion) et liste défilante ──
	void SetConsoleText(std::string text) {
		consoleLine = std::move(text);
		if (shellUi)
			if (ui::Widget w = shellUi->Find("console.input"); w)
				w.SetText(consoleLine);
	}
	void ConsoleKey(const ui::KeyEvent &ev) {
		if (ev.kind != ui::KeyEvent::Kind::Down)
			return;
		Game *game = app.game.get();
		const sdl3::keyboard::Key k = static_cast<sdl3::keyboard::Key>(ev.keycode);
		if ((k == sdl3::keyboard::Key::UP || k == sdl3::keyboard::Key::DOWN) && !consoleHistory.empty()) {
			const int n = int(consoleHistory.size());
			historyIndex = k == sdl3::keyboard::Key::UP ? std::max(0, (historyIndex < 0 ? n : historyIndex) - 1) : historyIndex + 1;
			if (historyIndex >= n) {
				historyIndex = -1;
				SetConsoleText({});
			} else {
				SetConsoleText(consoleHistory[size_t(historyIndex)]);
			}
			consoleDirty = true;
		} else if (k == sdl3::keyboard::Key::TAB && game) {
			const ConsoleCompletion done = CompleteConsole(game, consoleLine);
			consoleHint.clear();
			std::string next = consoleLine;
			if (!done.candidates.empty()) {
				next = consoleLine.substr(0, done.start) + done.common;
				if (done.candidates.size() > 1)
					for (size_t i = 0; i < done.candidates.size() && i < 12; ++i)
						consoleHint += done.candidates[i] + "  ";
			}
			SetConsoleText(std::move(next));
			consoleDirty = true;
		}
	}
	void ExecuteConsoleLine() {
		Game *game = app.game.get();
		if (!game || consoleLine.empty())
			return;
		if (consoleHistory.empty() || consoleHistory.back() != consoleLine)
			consoleHistory.push_back(consoleLine);
		historyIndex = -1;
		consoleHint.clear();
		const std::string command = consoleLine;
		SetConsoleText({});
		game->ExecuteConsole(command);
		consoleFollow = true;
		consoleDirty = true;
	}
	/// Dessin de la liste des messages (feuille `Custom` de la console retenue) : couleurs par
	/// type, liens cliquables « fichier:ligne », défilement horizontal et vertical.
	void DrawConsoleLog(ui::Context &u) {
		sdl3::Canvas &c = u.Canvas();
		const ui::Theme &th = u.Style();
		Rect area = u.Remaining();
		Game *game = app.game.get();
		consoleText.Update(game);
		const std::vector<std::string> &lines = consoleText.lines;
		c.FillRect(area, style::kCanvas);
		u.PushId("console-log");
		if (!game) {
			c.Text(area.x + 10, area.y + 10, std::string(ui::Tr("studio.console.no_game_log")), th.textDim, 13);
			u.PopId();
			return;
		}
		struct Shown {
			std::string_view text;
			ConsoleKind kind;
			size_t id;
		};
		std::vector<Shown> shown;
		shown.reserve(lines.size());
		for (size_t i = 0; i < lines.size(); ++i) {
			const ConsoleKind k = consoleText.kinds[i];
			const bool keep = consoleFilter == 0 || (consoleFilter == 1 && k == ConsoleKind::Error) || (consoleFilter == 2 && k == ConsoleKind::Warning) ||
							  (consoleFilter == 3 && k == ConsoleKind::Command) || (consoleFilter == 4 && k == ConsoleKind::Reload);
			if (!keep)
				continue;
			const std::string_view all = lines[i];
			for (size_t at = 0; at <= all.size();) {
				const size_t end = std::min(all.find('\n', at), all.size());
				shown.push_back({all.substr(at, end - at), k, shown.size()});
				at = end + 1;
			}
		}
		const ui::ScrollbarOptions bars{};
		const Rect view{area.x, area.y, std::max(0.f, area.w - bars.thickness), std::max(0.f, area.h - bars.thickness)};
		constexpr float kLineH = 17.f;
		const float contentH = float(shown.size()) * kLineH + 6.f;
		const float maxY = std::max(0.f, contentH - view.h);
		if (consoleFollow)
			consoleScrollY = maxY;
		const float maxX = std::max(0.f, consoleWidth + 20.f - view.w);
		u.ScrollInput(view, consoleScrollX, consoleScrollY, maxX, maxY, kLineH * 3.f);
		u.ScrollbarV("##console-v", {view.Right(), view.y, bars.thickness, view.h}, consoleScrollY, contentH, view.h, bars);
		u.ScrollbarH("##console-h", {view.x, view.Bottom(), view.w, bars.thickness}, consoleScrollX, consoleWidth + 20.f, view.w, bars);
		c.FillRect({view.Right(), view.Bottom(), bars.thickness, bars.thickness}, style::kSurfaceRaised);
		consoleFollow = consoleScrollY >= maxY - 1.f;
		c.PushClip(view);
		const size_t first = size_t(std::max(0.f, consoleScrollY / kLineH));
		for (size_t n = first; n < shown.size(); ++n) {
			const float y = view.y + 3.f + float(n) * kLineH - consoleScrollY;
			if (y > view.Bottom())
				break;
			const std::string line(shown[n].text);
			const ConsoleKind kind = shown[n].kind;
			const sdl3::Color col = kind == ConsoleKind::Error	  ? Rgba(255, 140, 140)
								   : kind == ConsoleKind::Warning ? Rgba(236, 190, 100)
								   : kind == ConsoleKind::Command ? th.accentHover
								   : kind == ConsoleKind::Reload  ? Rgba(120, 180, 255)
																  : th.text;
			if (kind == ConsoleKind::Error || kind == ConsoleKind::Warning)
				c.FillRect({view.x + 2.f, y + 1.f, 3.f, kLineH - 3.f}, col);
			const float x0 = view.x + 10.f - consoleScrollX;
			const float w = c.Text(x0, y, line, col, 13, sdl3::CanvasFont::Mono);
			consoleWidth = std::max(consoleWidth, w);
			if (const auto link = FindFileLink(line)) {
				const float lx = x0 + c.MeasureText(std::string_view(line).substr(0, link->begin), 13, sdl3::CanvasFont::Mono);
				const float lw = c.MeasureText(std::string_view(line).substr(link->begin, link->end - link->begin), 13, sdl3::CanvasFont::Mono);
				const Rect lr{lx, y, lw, kLineH};
				const auto lit = u.Interact(u.MakeId(std::format("##link{}", shown[n].id)), lr);
				c.FillRect({lx, y + kLineH - 3.f, lw, 1.f}, lit.hovered ? th.text : sdl3::WithAlpha(col, 160));
				if (lit.hovered)
					u.Tooltip(ui::Tr("studio.console.open_link"));
				if (lit.leftClicked)
					if (const auto path = ResolveModFile(app, link->path)) {
						const std::string mod = ModOfPath(*path);
						if (openFileAction)
							openFileAction(*path, mod, true);
						Document *d = active >= 0 && active < int(docs.size()) ? &docs[size_t(active)] : nullptr;
						if (d)
							codeEditor.Goto(*d, link->line, link->column);
						editorFocus = true;
					}
			}
		}
		c.PopClip();
		u.PopId();
	}



};

Studio::Studio(App &app) : m_app(app) {}
Studio::~Studio() { Close(); }

sdl3::WindowID Studio::WindowId() const noexcept { return m_window ? m_window->GetId() : 0; }

void Studio::QueueOpen(fs::path path) {
	if (m_impl)
		m_impl->pendingOpen.push_back(std::move(path));
}

void Studio::SimulateDrag(float x0, float y0, float x1, float y1, int delayFrames, uint16_t mods, std::string typed) {
	if (m_impl)
		m_impl->drags.push_back({x0, y0, x1, y1, -delayFrames, mods, std::move(typed)});
}

void Studio::RequestScreenshot(std::string path, int delayFrames) {
	if (m_impl) {
		m_impl->screenshot = std::move(path);
		m_impl->screenshotDelay = delayFrames;
	}
}

void Studio::Raise() {
	if (m_window)
		m_window->Raise();
}

bool Studio::Open() {
	if (m_impl) {
		Raise();
		return true;
	}
	auto impl = std::make_unique<Impl>(m_app, this);
	auto window = sdl3::Window::Create(String("Voxelia Studio"), 1400, 860, sdl3::windowFlags::RESIZABLE | sdl3::windowFlags::HIGH_PIXEL_DENSITY | sdl3::windowFlags::BORDERLESS);
	if (!window) {
		core::log::Error("studio : {}", window.Error());
		return false;
	}
	impl->window = std::move(window.Value());
	// Renderer 2D sur le MÊME device GPU que la fenêtre principale : il peut
	// ainsi afficher la texture 3D du viewport (widget ui::Viewport3D).
	auto renderer = sdl3::Renderer::CreateOnGpuDevice(m_app.Device().Get(), impl->window);
	if (!renderer) {
		core::log::Error("studio : {}", renderer.Error());
		return false;
	}
	impl->renderer = std::move(renderer.Value());
	impl->renderer.SetVSync(sdl3::Renderer::VSync(1));
	const float scale = impl->window.DisplayScale();
	if (!impl->canvas.Init(impl->renderer,
						   sdl3::DefaultFontSet(),
						   (scale > 0 ? scale : 1.f) * m_app.settings.uiScale))
		return false;
	impl->ui = std::make_unique<ui::Context>(impl->canvas, m_app.Events());
	impl->ui->Style() = style::Theme(); // même style que le jeu (palette du menu principal)
	impl->ui->Style().rowHeight = 28;
	impl->ui->SetWindow(impl->window.GetId()); // entrées filtrées sur la fenêtre du Studio
	impl->chrome = std::make_unique<ui::WindowChrome>(impl->window.Get()); // déplacement, redimensionnement, réduire/agrandir/fermer
	// Panneau « Mods » retenu (factory builder + CSS statique + i18n), présenté dans le dock.
	// Panneaux retenus (factory builder + CSS + i18n), reconstruits quand leurs données changent.
	const auto panel = [&] {
		auto made = style::MakeUi(*impl->ui, impl->window.GetId());
		made->SetClaimsKeyboard(true); // taper dans un champ ne déclenche pas les raccourcis des vues
		return made;
	};
	impl->modsUi = panel();		// Mods : mis à jour par la surveillance du dossier (thread de fond)
	impl->outlinerUi = panel(); // World Outliner
	impl->propsUi = panel();	// propriétés de l'entité sélectionnée
	impl->contentUi = panel();	// éditeur de contenu (blocs, biomes, structures)
	impl->modelsUi = panel();	// catalogue des modèles
	impl->perfUi = panel();		// performances
	impl->shellUi = panel(); // interface principale retenue (factory builder)
	impl->overlayUi = panel(); // vue 3D plein écran retenue
	m_window = &impl->window;
	m_window->StartTextInput();
	// Fermeture de la fenêtre du Studio (évènement routé via EventsManager).
	m_closeBindingId = m_app.Events().Bind(sdl3::EventType::WINDOW_CLOSE_REQUESTED, [this](const sdl3::Event &ev) {
		if (m_window && ev.Window().windowID == m_window->GetId())
			m_closeRequested = true;
	});
	m_impl = std::move(impl);
	m_impl->panels.tabs = BuildPanels(m_impl->ui->Style());
	m_impl->panels.worker = std::make_unique<jobs::ThreadPool>(1);
	// Arborescence des fichiers des mods construite sur un thread au démarrage.
	{
		std::vector<std::pair<std::string, fs::path>> mods;
		for (const voxel::ModInfo &m : m_app.content.mods.Mods())
			mods.emplace_back(m.id, m.directory);
		m_impl->fileTree.Request(jobs::ThreadPool::Global(), [mods = std::move(mods)](std::stop_token) {
			return BuildFileTree(mods);
		});
	}
	m_impl->content = std::make_unique<studio::ContentEditor>(m_app);
	m_impl->models = std::make_unique<studio::ModelWorkshop>(m_app);
	m_impl->worldgen = std::make_unique<studio::WorldgenWorkshop>(m_app);
	// Espaces de travail (dispositions du dock) : défauts, puis dispositions enregistrées.
	m_impl->workspaces = studio::DefaultWorkspaces();
	m_impl->layoutFile = m_app.opt.data / "studio_layout.json";
	std::string activeWorkspace = "world";
	studio::LoadWorkspaces(m_impl->layoutFile, m_impl->workspaces, activeWorkspace);
	for (size_t i = 0; i < m_impl->workspaces.size(); ++i)
		if (m_impl->workspaces[i].id == activeWorkspace)
			m_impl->workspace = i;
	m_impl->dock.Apply(m_impl->workspaces[m_impl->workspace].layout, studio::PanelCatalog());
	return true;
}

void Studio::Close() {
	if (!m_impl)
		return;
	if (m_closeBindingId) {
		m_app.Events().Unbind(m_closeBindingId);
		m_closeBindingId = 0;
	}
	m_closeRequested = false;
	if (m_window)
		m_window->StopTextInput();
	m_impl->SaveLayout();
	m_impl->panels.Reset(); // le thread de chargement ne lit plus rien
	m_impl.reset();
	m_window = nullptr;
}

void Studio::ActivateTab(std::string_view id) {
	if (!m_impl)
		return;
	if (id == "3d") {
		m_impl->show3d = true;
		return;
	}
	if (id.starts_with("model:")) { // ouvre un modèle dès que le catalogue est lu
		m_impl->pendingModel = std::string(id.substr(6));
		return;
	}
	// Onglets internes du panneau de droite (Monde, Entités, Blocs, SQL, Analyse).
	for (size_t i = 0; i < m_impl->panels.tabs.size(); ++i)
		if (m_impl->panels.tabs[i].tab.id == id) {
			m_impl->panels.active = int(i);
			if (const auto side = m_impl->dock.Find("world"); side != ui::DockLayout::Side::Count)
				m_impl->dock.Activate(side, "world");
			return;
		}
	for (size_t i = 0; i < m_impl->workspaces.size(); ++i)
		if (m_impl->workspaces[i].id == id) {
			m_impl->SwitchWorkspace(i);
			return;
		}
	m_impl->pendingTabs.emplace_back(id); // appliqué après l'ouverture des fichiers (qui montre l'éditeur)
}

void Studio::SetWorldEdit(bool on) {
	if (!m_impl)
		return;
	m_impl->editWorld = on;
	if (on && m_impl->editBlock == voxel::kAir) { // bloc par défaut du pinceau
		m_impl->editBlock = m_app.content.blocks.Find("core:stone");
		m_impl->editBlockName = "core:stone";
	}
}

void Studio::FilesChanged(const FileChanges &changes) {
	if (!m_impl)
		return;
	m_impl->texturePreviews.clear(); // aperçus 16×16 à refaire
	m_impl->treeDirty = true;		 // fichiers ajoutés / renommés / supprimés dans les mods
	if (!changes.models.empty() || !changes.definitions.empty())
		m_impl->models->ReloadCatalog();
	if (!changes.definitions.empty())
		m_impl->content->Reload();
	// Documents ouverts modifiés hors du Studio (et non modifiés ici) : relus.
	for (Document &d : m_impl->docs) {
		if (d.dirty)
			continue;
		for (const auto *list : {&changes.scripts, &changes.definitions, &changes.models}) {
			if (std::ranges::find(*list, d.path) == list->end())
				continue;
			std::ifstream f(d.path, std::ios::binary);
			const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			if (text != d.Text() + "\n" && text != d.Text()) {
				const size_t cy = d.cy;
				d.SetText(text);
				d.cy = std::min(cy, d.lines.size() - 1);
				studio::CodeEditor::Check(d);
			}
		}
	}
}

void Studio::ReleaseGame() {
	if (m_impl)
		m_impl->panels.Reset();
}

void Studio::Frame(float dt) {
	// Fermeture demandée (détectée via EventsManager dans la boucle principale).
	if (m_closeRequested) {
		bool dirty = false;
		if (m_impl)
			for (const auto &d : m_impl->docs)
				dirty |= d.dirty;
		if (dirty)
			core::log::Warn("studio fermé avec des fichiers non enregistrés");
		Close();
		return;
	}
	if (!m_impl)
		return;
	DIAG_ZONE("Studio::Frame");
	if (!m_impl->drags.empty() && (m_impl->drags.front().step = m_impl->drags.front().step == -1 ? 1 : m_impl->drags.front().step + 1) > 0) { // gestes simulés (tests)
		const auto d = m_impl->drags.front();
		const float k = std::clamp(float(d.step - 3) / 8.f, 0.f, 1.f);
		const float x = d.x0 + (d.x1 - d.x0) * k, y = d.y0 + (d.y1 - d.y0) * k;
		SDL_Event e{};
		e.type = SDL_EVENT_MOUSE_MOTION;
		e.motion.windowID = WindowId();
		e.motion.which = kSimulatedMouse;
		e.motion.x = x;
		e.motion.y = y;
		SDL_PushEvent(&e);
		if (d.step == 2 || d.step == 13) {
			SDL_Event b{};
			b.type = d.step == 2 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
			b.button.windowID = WindowId();
			b.button.which = kSimulatedMouse;
			b.button.button = SDL_BUTTON_LEFT;
			b.button.down = d.step == 2;
			b.button.clicks = 1;
			b.button.x = x;
			b.button.y = y;
			SDL_PushEvent(&b);
		}
		if (d.mods && (d.step == 1 || d.step == 14)) {
			SDL_Event ev{};
			ev.type = d.step == 1 ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
			ev.key.windowID = WindowId();
			ev.key.which = kSimulatedMouse;
			ev.key.key = d.mods & SDL_KMOD_ALT ? SDLK_LALT : d.mods & SDL_KMOD_SHIFT ? SDLK_LSHIFT : SDLK_LCTRL;
			ev.key.mod = d.step == 1 ? SDL_Keymod(d.mods) : SDL_KMOD_NONE;
			ev.key.down = d.step == 1;
			SDL_PushEvent(&ev);
		}
		if (d.step >= 16) {
			if (!d.typed.empty()) {
				m_impl->simulatedText = d.typed;
				SDL_Event t{};
				t.type = SDL_EVENT_TEXT_INPUT;
				t.text.windowID = WindowId();
				t.text.reserved = kSimulatedMouse;
				t.text.text = m_impl->simulatedText.c_str();
				SDL_PushEvent(&t);
			}
			m_impl->drags.pop_front();
		}
	}
	Impl &s = *m_impl;
	App &app = m_app;
	sdl3::Canvas &c = s.canvas;
	s.renderer.SetDrawColor(sdl3::Color{16, 18, 24, 255});
	s.renderer.Clear();
	c.Begin();
	ui::Context &u = *s.ui;
	u.Begin(dt);
	const ui::Theme &th = u.Style();
	const float W = c.Width(), H = c.Height();
	Game *game = app.game.get();
	using Side = ui::DockLayout::Side;
	s.charW = c.MeasureText("M", 14, sdl3::CanvasFont::Mono);

	// ── Encadrement de fenêtre custom (barre de titre + bouton « jeu ») ──
	ui::WindowFrameOptions frame;
	frame.title = "Voxelia Studio";
	frame.icon = icons::Codepoint(icons::MaterialIcons::VIEW_IN_AR);
	const ui::FrameButton gameButton[] = {{.id = "game", .icon = icons::Codepoint(icons::MaterialIcons::GAMEPAD), .tooltip = ui::Tr("studio.window.game")}};
	frame.right = gameButton;
	if (s.chrome) {
		frame.maximized = s.chrome->Maximized();
		frame.focused = s.chrome->Focused();
	}
	const ui::WindowFrameResult fr = ui::WindowFrame(u, {0, 0, W, H}, frame);
	const float top = s.chrome ? fr.layout.content.y : 0.f; // hauteur de la barre de titre
	if (s.chrome) {
		s.chrome->Update(fr.layout, s.canvas.Scale());
		if (fr.action == ui::FrameAction::Custom) {
			if (fr.custom == "game")
				m_app.FocusGame();
		} else if (s.chrome->Apply(fr.action)) {
			m_closeRequested = true;
			u.End();
			c.End();
			return;
		}
	}

	// ── Vue 3D du monde en direct (caméra studio), plein écran retenu ────
	if (s.show3d) {
		Game *g = game;
		if (g && app.renderer) {
			if (const auto *t = g->Ecs().Get<voxel::Transform>(g->Player()))
				s.viewport.SetTarget(t->position);
			s.viewport.Resize(app.Device(), s.renderer, s.renderer.GetOutputWidth(), s.renderer.GetOutputHeight(), app.renderer->DepthFormat());
			voxel::SceneParams params;
			s.viewport.Render(app.Device(), *app.renderer, params, {}, nullptr);
		}
		Impl *sp = &s;
		const float areaH = H - top;
		ui::WidgetBuilder root = ui::Box().Id("studio.view3d.root").Display(ui::Display::Stack).Width(W).Height(H).Background(style::kBackdrop);
		ui::WidgetBuilder viewCol = ui::Column().Width(W).Height(areaH).Margin(math::Sides{0.f, top, 0.f, 0.f});
		viewCol.Child(ui::Custom([sp, g](ui::Context &ctx) {
			sdl3::Canvas &canvas = ctx.Canvas();
			const Rect area = ctx.Remaining();
			if (g) {
				sp->viewport.Draw(ctx, area);
			} else {
				canvas.FillRect(area, style::kBackdrop);
				canvas.TextCentered(area, ui::Tr("studio.view3d.no_game"), ctx.Style().textDim, 15.f);
			}
		}).Grow());
		root.Child(std::move(viewCol));
		ui::WidgetBuilder header = ui::Row().Position(ui::Position::Absolute).Left(0.f).Top(top).Width(W).Height(46.f)
			.Padding(math::Sides{14.f, 0.f, 14.f, 0.f}).Gap(14.f).AlignItems(ui::Align::Center).Background(sdl3::WithAlpha(style::kSurface, 235));
		header.Child(ui::Label(ui::Tr("studio.view3d.title")).Bold().FontSize(16.f));
		header.Child(ui::Label(ui::Tr("studio.view3d.hint")).FontSize(12.f).Color(th.textDim).Ellipsis().Grow());
		header.Child(ui::Button(ui::Tr("studio.view3d.back")).Shrink(0.f).OnClick([sp] {
			sp->show3d = false;
			++sp->shellRevision;
		}));
		root.Child(std::move(header));
		const uint64_t viewKey = uint64_t(W) * 1315423911ull ^ (uint64_t(H) << 17) ^ (uint64_t(top * 10.f) << 33) ^ uint64_t(reinterpret_cast<uintptr_t>(g));
		s.overlayUi->Rebuild(viewKey, [&] { return std::move(root); });
		s.overlayUi->Present(dt);
		u.End();
		c.End();
		if (!s.screenshot.empty() && --s.screenshotDelay <= 0) {
			if (auto pixels = s.renderer.ReadPixels())
				(void)sdl3::ImgSavePng(pixels.Value(), String(s.screenshot));
			s.screenshot.clear();
		}
		s.renderer.Present();
		return;
	}

	auto openFile = [&](const fs::path &path, const std::string &mod, bool show = true) {
		if (path.extension() == ".png") { // image : dessin et réglages d'animation, pas du texte
			s.status = s.models->OpenImage(path, {}) ? i18n::Msg("studio.status.image_opened", path.filename().string()) : i18n::Msg("studio.status.image_unreadable", path.string());
			for (const std::string_view id : {"paint", "uv"})
				s.pendingTabs.emplace_back(id);
			return;
		}
		for (size_t i = 0; i < s.docs.size(); ++i)
			if (s.docs[i].path == path) {
				s.active = int(i);
				return;
			}
		Document d;
		d.path = path;
		d.mod = mod;
		std::ifstream f(path, std::ios::binary);
		const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		d.SetText(text);
		studio::CodeEditor::Check(d);
		s.docs.push_back(std::move(d));
		s.active = int(s.docs.size()) - 1;
		s.editorFocus = true;
		if (const auto side = s.dock.Find("script"); show && side != ui::DockLayout::Side::Count)
			s.dock.Activate(side, "script"); // montrer l'éditeur (dans sa région courante)
	};
	s.openFileAction = [&](const fs::path &p, const std::string &mod, bool show) { openFile(p, mod, show); };
	auto check = [&](Document &d, bool compile = false) {
		studio::CodeEditor::Check(d, compile);
		s.status = d.errorMessage.empty() ? i18n::Msg("studio.status.no_errors", d.path.filename().string()) : d.errorMessage;
	};
	auto save = [&](Document &d) {
		std::ofstream f(d.path, std::ios::binary | std::ios::trunc);
		const std::string text = d.Text() + "\n";
		f.write(text.data(), std::streamsize(text.size()));
		d.dirty = !f;
		check(d, true);
		s.RequestSymbols();
		if (f && d.path.extension() == ".script" && game && game->Scripts()) {
			game->ReloadScripts(); // rechargement à chaud : l'état du monde est conservé
			s.status = i18n::Msg("studio.status.saved_reloaded", d.path.string());
		} else {
			s.status = f ? i18n::Msg("studio.status.saved", d.path.string()) : i18n::Msg("studio.status.save_failed", d.path.string());
		}
	};
	auto run = [&](Document &d) {
		check(d);
		if (!d.errorMessage.empty())
			return;
		if (!game || !game->Scripts()) {
			s.status = i18n::Msg("studio.status.run_no_game");
			return;
		}
		const std::string out = game->Scripts()->RunSource(d.Text(), (fs::path(d.mod) / d.path.filename()).string());
		game->Log(std::format("[studio] {} : {}", d.path.filename().string(), out));
		s.status = i18n::Msg("studio.status.executed", game->WorldInfo().name, out);
	};
	if (const auto target = std::exchange(s.pendingDefinition, std::nullopt)) {
		openFile(target->first, s.ModOfPath(target->first));
		if (s.active >= 0 && s.active < int(s.docs.size()))
			s.codeEditor.Goto(s.docs[size_t(s.active)], target->second);
		s.editorDirty = true;
	}
	for (const fs::path &request : std::exchange(s.pendingOpen, {})) {
		// « fichier:ligne[:colonne] » : curseur placé.
		std::string name = request.string();
		int place[2] = {0, 0}, places = 0;
		for (size_t colon = name.rfind(':'); places < 2 && colon != std::string::npos && colon + 1 < name.size() && !fs::exists(name) &&
											 name.find_first_not_of("0123456789", colon + 1) == std::string::npos;
			 colon = name.rfind(':')) {
			place[1] = place[0];
			place[0] = std::atoi(name.c_str() + colon + 1);
			name.resize(colon);
			++places;
		}
		const fs::path p = name;
		std::string mod;
		for (const voxel::ModInfo &m : app.content.mods.Mods())
			if (p.string().starts_with(m.directory.string()))
				mod = m.id;
		if (fs::exists(p)) {
			openFile(p, mod);
			if (places > 0 && s.active >= 0 && s.active < int(s.docs.size()))
				s.codeEditor.Goto(s.docs[size_t(s.active)], place[0], std::max(1, place[1]));
			s.firstFrame = false;
		}
	}
	if (s.firstFrame) { // premier affichage : un script d'exemple ouvert
		s.firstFrame = false;
		if (const voxel::ModInfo *m = app.content.mods.Find("core"); m && !m->scripts.empty())
			openFile(m->scripts.front(), m->id, false); // sans changer d'onglet
	}
	Document *doc = s.active >= 0 && s.active < int(s.docs.size()) ? &s.docs[size_t(s.active)] : nullptr;
	for (const std::string &id : std::exchange(s.pendingTabs, {}))
		for (uint8_t side = 0; side < uint8_t(ui::DockLayout::Side::Count); ++side)
			s.dock.Activate(ui::DockLayout::Side(side), id);

	// Raccourcis (suspendus pendant la saisie du dialogue « Nouveau mod »).
	if (!s.newModOpen) {
		// Ctrl+S / Ctrl+Z / Ctrl+Y : vers l'atelier de modélisation s'il a reçu le dernier clic.
		if (u.Ctrl() && u.KeycodePressed(SDLK_S)) {
			if (s.content->Focused())
				s.content->Save();
			else if (s.models->Focused())
				s.models->Save();
			else if (doc)
				save(*doc);
		}
		if (s.content->Focused() && u.Ctrl() && u.KeycodePressed(SDLK_Z))
			s.content->Undo();
		if (s.models->Focused() && u.Ctrl() && !u.WantsKeyboard()) {
			if (u.KeycodePressed(SDLK_Z))
				u.Shift() ? s.models->Redo() : s.models->Undo();
			if (u.KeycodePressed(SDLK_Y))
				s.models->Redo();
		}
		if (doc && u.KeycodePressed(SDLK_F5))
			run(*doc);
		if (doc && u.KeycodePressed(SDLK_F7))
			check(*doc);
		if (game && u.KeycodePressed(SDLK_F8))
			game->SetPaused(!game->Paused());
		if (game && u.KeycodePressed(SDLK_F9) && game->Paused())
			game->Step();
	}

	auto drawUv = [&](const Rect &r) {
		if (s.selectedTexture.empty()) {
			u.BeginColumn(r.Inset(16, 20));
			u.Wrapped(i18n::Fmt("studio.uv.select", ui::Tr("studio.textures")), th.textDim, 14);
			u.EndColumn();
			return;
		}
		uint16_t layer = 0;
		bool found = false;
		for (const auto &e : app.content.layerOf)
			if (e.key == s.selectedTexture) {
				layer = e.value;
				found = true;
				break;
			}
		if (!found) {
			c.TextCentered(r, ui::Tr("studio.uv.not_found"), th.textDim, 14);
			return;
		}
		c.Text(r.x + 8, r.y + 4, c.Ellipsize(s.selectedTexture, r.w - 16, 13), th.text, 13);
		const float sq = std::min(r.w, r.h - 40) - 16;
		const Rect dst{r.x + (r.w - sq) * 0.5f, r.y + 28, sq, sq};
		c.FillRect(dst, style::kSurfaceRaised);
		const uint8_t *px = app.content.textureLayers.data() + size_t(layer) * voxel::kTextureSize * voxel::kTextureSize * 4;
		if (sdl3::Texture *t = TexturePreview(s.renderer, s.texturePreviews, s.selectedTexture, px))
			c.Image(*t, dst);
		for (int k = 0; k <= 4; ++k) { // grille UV 0..1
			const float f = float(k) / 4.f;
			c.Line(dst.x + dst.w * f, dst.y, dst.x + dst.w * f, dst.Bottom(), Rgba(255, 255, 255, 40));
			c.Line(dst.x, dst.y + dst.h * f, dst.Right(), dst.y + dst.h * f, Rgba(255, 255, 255, 40));
		}
		c.Text(r.x + 8, dst.Bottom() + 6, ui::Tr("studio.uv.info"), th.textDim, 12);
	};


	// ── Pinceau de blocs : édition du monde (solo : direct, multijoueur : /setblock) ──
	auto applyBlock = [&](Game &gm, const math::IVec3 &p, voxel::BlockId id) {
		if (gm.Remote()) {
			const std::string name = id == voxel::kAir ? std::string("air") : app.content.blocks.Get(id).name;
			gm.ExecuteConsole(std::format("/setblock {} {} {} {}", p.x, p.y, p.z, name));
		} else {
			gm.World().SetBlock(p.x, p.y, p.z, id);
		}
	};
	auto recordEdit = [&](Game &gm, const math::IVec3 &p, voxel::BlockId id) {
		const voxel::BlockId before = gm.World().GetBlock(p.x, p.y, p.z);
		if (before == id)
			return;
		if (s.editUndo.size() >= 4096)
			s.editUndo.erase(s.editUndo.begin());
		s.editUndo.push_back({p, before});
		s.editRedo.clear();
		applyBlock(gm, p, id);
	};
	auto undoEdit = [&](Game &gm) {
		if (s.editUndo.empty())
			return;
		const Impl::EditChange ch = s.editUndo.back();
		s.editUndo.pop_back();
		s.editRedo.push_back({ch.pos, gm.World().GetBlock(ch.pos.x, ch.pos.y, ch.pos.z)});
		applyBlock(gm, ch.pos, ch.before);
		s.editStatus = i18n::Msg("studio.edit.undone");
	};
	auto redoEdit = [&](Game &gm) {
		if (s.editRedo.empty())
			return;
		const Impl::EditChange ch = s.editRedo.back();
		s.editRedo.pop_back();
		s.editUndo.push_back({ch.pos, gm.World().GetBlock(ch.pos.x, ch.pos.y, ch.pos.z)});
		applyBlock(gm, ch.pos, ch.before);
		s.editStatus = i18n::Msg("studio.edit.redone");
	};
	auto editAt = [&](Game &gm, const Rect &view, float mx, float my, int button, bool shift) {
		const math::FVector3 o = s.viewport.Camera().position;
		const math::FVector3 d = s.viewport.RayDirection(mx, my, view);
		const auto hit = gm.World().Raycast(o, d, 320.f);
		if (!hit)
			return;
		if (s.editPick || shift) { // pipette : choisit le bloc visé
			s.editBlock = hit->id;
			s.editBlockName = app.content.blocks.Get(hit->id).name;
			s.editPick = false;
			s.editStatus = i18n::Msg("studio.edit.brush", s.editBlockName);
			return;
		}
		if (button == 1 && s.editTool == 0 && s.editBlock == voxel::kAir) {
			s.editStatus = i18n::Msg("studio.edit.choose_block", i18n::Msg("ui.blocks"));
			return;
		}
		const int radius = std::clamp(s.editRadius, 0, 4);
		const bool remove = button == 2 || s.editTool == 1;
		const bool replace = s.editTool == 2;
		const math::IVec3 base = remove || replace ? hit->block
												 : math::IVec3{hit->block.x + hit->normal.x, hit->block.y + hit->normal.y, hit->block.z + hit->normal.z};
		size_t n = 0;
		for (int y = base.y - radius; y <= base.y + radius; ++y)
			for (int z = base.z - radius; z <= base.z + radius; ++z)
				for (int x = base.x - radius; x <= base.x + radius; ++x) {
					if (radius > 0) { // sphère : pas de coins
						const int dx = x - base.x, dy = y - base.y, dz = z - base.z;
						if (dx * dx + dy * dy + dz * dz > radius * radius + 1)
							continue;
					}
					recordEdit(gm, {x, y, z}, remove ? voxel::kAir : s.editBlock);
					++n;
				}
		s.editStatus = remove ? i18n::Msg("studio.edit.broken", n)
					  : replace ? i18n::Msg("studio.edit.replaced", n, s.editBlockName)
								: i18n::Msg("studio.edit.placed", n, s.editBlockName);
	};

	// ── Vue 3D du monde en direct (onglet « viewport ») ──────────────────
	// Barre d'outils au-dessus de l'image (pause / pas à pas, gizmo, cadrage, suivi),
	// puis le monde rendu dans une texture : le Studio encapsule le jeu.
	auto drawViewport = [&](const Rect &area) {
		Game *g = game;
		const float barH = 34;
		const float editBarH = s.editWorld ? 32.f : 0.f;
		const Rect bar{area.x, area.y, area.w, barH};
		const Rect editBar{area.x, area.y + barH, area.w, editBarH};
		const Rect r{area.x, area.y + barH + editBarH, area.w, area.h - barH - editBarH};
		c.FillRect(bar, style::kSurface);
		c.FillRect({bar.x, bar.Bottom() - 1, bar.w, 1}, th.panelBorder);
		float x = bar.x + 6;
		auto button = [&](char32_t icon, std::string_view tip, bool enabled, bool on) {
			const Rect b{x, bar.y + 3, 28, 28};
			if (on)
				c.FillRoundRect(b, 5, style::kSelection);
			x += 31;
			return u.IconButton(b, icon, tip, enabled, on ? th.text : sdl3::Color{0, 0, 0, 0});
		};
		auto separator = [&] {
			c.FillRect({x + 2, bar.y + 8, 1, barH - 16}, th.panelBorder);
			x += 8;
		};
		const bool paused = game && game->Paused();
		if (button(paused ? icons::Codepoint(icons::MaterialIcons::PLAY_ARROW) : icons::Codepoint(icons::MaterialIcons::PAUSE), ui::Tr(paused ? "studio.viewport.resume" : "studio.viewport.pause"), game != nullptr,
				   paused))
			game->SetPaused(!paused);
		if (button(icons::Codepoint(icons::MaterialIcons::SKIP_NEXT), ui::Tr("studio.viewport.step"), paused, false))
			game->Step();
		separator();
		const bool translate = s.viewport.GetGizmo() == ui::Viewport3D::Gizmo::Translate;
		if (button(icons::Codepoint(icons::MaterialIcons::OPEN_WITH), ui::Tr("studio.viewport.gizmo_move"), true, translate))
			s.viewport.SetGizmo(ui::Viewport3D::Gizmo::Translate);
		if (button(icons::Codepoint(icons::MaterialIcons::ROTATE_RIGHT), ui::Tr("studio.viewport.gizmo_rotate"), true, !translate))
			s.viewport.SetGizmo(ui::Viewport3D::Gizmo::Rotate);
		separator();
		const bool hasSel = g && s.selectedEntity && g->Ecs().IsAlive(s.selectedEntity);
		bool focus = button(icons::Codepoint(icons::MaterialIcons::CENTER_FOCUS_STRONG), ui::Tr("studio.viewport.frame_selection"), hasSel, false);
		const bool following = g && s.follow && g->Ecs().IsAlive(s.follow);
		if (button(icons::Codepoint(icons::MaterialIcons::MY_LOCATION), ui::Tr(following ? "studio.viewport.unfollow" : "studio.viewport.follow"), g != nullptr, following))
			s.follow = following ? ecs::Entity{} : (hasSel ? s.selectedEntity : g->Player());
		separator();
		// Superpositions de débogage (phase 5).
		if (button(icons::Codepoint(icons::MaterialIcons::CROP_FREE), ui::Tr("studio.viewport.debug.boxes"), true, s.debugView.boxes))
			s.debugView.boxes = !s.debugView.boxes;
		if (button(icons::Codepoint(icons::MaterialIcons::ARROW_FORWARD), ui::Tr("studio.viewport.debug.velocity"), true, s.debugView.velocity))
			s.debugView.velocity = !s.debugView.velocity;
		if (button(icons::Codepoint(icons::MaterialIcons::GRID_ON), ui::Tr("studio.viewport.debug.chunks"), true, s.debugView.chunks))
			s.debugView.chunks = !s.debugView.chunks;
		if (button(icons::Codepoint(icons::MaterialIcons::LIGHTBULB), ui::Tr("studio.viewport.debug.lights"), true, s.debugView.lights))
			s.debugView.lights = !s.debugView.lights;
		if (button(icons::Codepoint(icons::MaterialIcons::BUILD), ui::Tr("studio.viewport.debug.joints"), true, s.debugView.joints))
			s.debugView.joints = !s.debugView.joints;
		separator();
		// Édition du monde : pinceau de blocs (poser / casser / remplacer).
		if (button(icons::Codepoint(icons::MaterialIcons::BRUSH), ui::Tr(s.editWorld ? "studio.edit.exit" : "studio.edit.enter"), g != nullptr, s.editWorld)) {
			s.editWorld = !s.editWorld;
			if (s.editWorld) { // pas de gizmo d'entité pendant l'édition des blocs
				s.selectedEntity = {};
				s.viewport.ClearSelection();
			}
		}
		if (s.editWorld && button(icons::Codepoint(icons::MaterialIcons::UNDO), ui::Tr("studio.edit.undo"), !s.editUndo.empty(), false)) {
			undoEdit(*g);
			s.status = s.editStatus;
		}
		if (s.editWorld && button(icons::Codepoint(icons::MaterialIcons::REDO), ui::Tr("studio.edit.redo"), !s.editRedo.empty(), false)) {
			redoEdit(*g);
			s.status = s.editStatus;
		}
		// État à droite de la barre.
		std::string state;
		if (game)
			state = i18n::Fmt(paused ? "studio.viewport.tick_paused" : "studio.viewport.tick", game->Tick());
		if (following)
			if (const auto *k = g->Ecs().Get<voxel::Kind>(s.follow))
				state += " · " + i18n::Fmt("studio.viewport.following", k->id);
		if (!state.empty()) {
			const float sw = std::min(c.MeasureText(state, 12), bar.Right() - x - 16);
			c.Text(bar.Right() - sw - 10, bar.y + (barH - c.LineHeight(12)) * 0.5f, c.Ellipsize(state, sw + 1, 12), paused ? th.warning : th.textDim, 12);
		}
		if (!g || !app.renderer) {
			c.FillRect(r, style::kBackdrop);
			c.TextCentered(r, ui::Tr("studio.view3d.no_game"), th.textDim, 14);
			return;
		}
		// Barre d'édition des blocs (pinceau).
		if (s.editWorld) {
			c.FillRect(editBar, style::kSurfaceRaised);
			c.FillRect({editBar.x, editBar.Bottom() - 1, editBar.w, 1}, th.panelBorder);
			float ex = editBar.x + 6;
			auto etool = [&](char32_t icon, std::string_view tip, bool on) {
				const Rect b{ex, editBar.y + 2, 28, 28};
				if (on)
					c.FillRoundRect(b, 5, style::kSelection);
				ex += 30;
				return u.IconButton(b, icon, tip, true, on ? th.text : sdl3::Color{0, 0, 0, 0});
			};
			if (etool(icons::Codepoint(icons::MaterialIcons::BRUSH), ui::Tr("studio.edit.tool.place"), s.editTool == 0))
				s.editTool = 0;
			if (etool(icons::Codepoint(icons::MaterialIcons::DELETE), ui::Tr("studio.edit.tool.break"), s.editTool == 1))
				s.editTool = 1;
			if (etool(icons::Codepoint(icons::MaterialIcons::SWAP_HORIZ), ui::Tr("studio.edit.tool.replace"), s.editTool == 2))
				s.editTool = 2;
			c.FillRect({ex + 2, editBar.y + 8, 1, editBar.h - 16}, th.panelBorder);
			ex += 10;
			if (u.IconButton({ex, editBar.y + 2, 24, 28}, icons::Codepoint(icons::MaterialIcons::REMOVE), ui::Tr("studio.edit.radius_less"), s.editRadius > 0))
				--s.editRadius;
			ex += 26;
			const std::string radius = i18n::Fmt("studio.edit.radius", s.editRadius);
			c.Text(ex, editBar.y + (editBar.h - c.LineHeight(12)) * 0.5f, radius, th.textDim, 12);
			ex += c.MeasureText(radius, 12) + 6;
			if (u.IconButton({ex, editBar.y + 2, 24, 28}, icons::Codepoint(icons::MaterialIcons::ADD), ui::Tr("studio.edit.radius_more"), s.editRadius < 4))
				++s.editRadius;
			ex += 30;
			c.FillRect({ex + 2, editBar.y + 8, 1, editBar.h - 16}, th.panelBorder);
			ex += 10;
			if (u.ButtonAt({ex, editBar.y + 4, 68, 24}, std::string(ui::Tr("studio.edit.pick")) + "##editpick", true, s.editPick))
				s.editPick = !s.editPick;
			ex += 76;
			const std::string blockText = s.editBlockName.empty() ? std::string(ui::Tr("studio.edit.no_block")) : s.editBlockName;
			const float saveW = 150.f;
			c.Text(ex, editBar.y + (editBar.h - c.LineHeight(12)) * 0.5f,
				   c.Ellipsize(i18n::Fmt("studio.edit.block", blockText), std::max(40.f, editBar.Right() - ex - saveW - 12.f), 12),
				   s.editBlock == voxel::kAir ? th.warning : th.text, 12);
			const bool canSave = !g->Remote(); // un client n'écrit pas le monde du serveur
			if (u.ButtonAt({editBar.Right() - saveW + 2, editBar.y + 4, saveW - 10, 24}, std::string(ui::Tr("world.save.world")) + "##editsave", canSave) && canSave) {
				g->Save();
				s.status = i18n::Msg("studio.status.world_saved");
			}
		}
		if (s.followGame != g) { // autre monde : on suit son joueur, sélection oubliée
			s.followGame = g;
			s.follow = g->Player();
			s.selectedEntity = {};
			s.viewport.ClearSelection();
		}
		// Raccourcis quand la souris survole la vue.
		if (u.MouseIn(r) && !u.WantsKeyboard()) {
			if (u.MousePressed(sdl3::MouseButton::Left))
				s.editorFocus = false;
			if (u.KeycodePressed(SDLK_F))
				focus = hasSel;
			if (u.KeycodePressed(SDLK_G))
				s.viewport.SetGizmo(translate ? ui::Viewport3D::Gizmo::Rotate : ui::Viewport3D::Gizmo::Translate);
			// Vol au clavier (ZQSD/WASD, Q/E : descendre/monter, Maj : rapide) : la cible orbitale
			// se déplace dans le repère de la caméra.
			if (s.window.HasInputFocus() && !u.Ctrl()) {
				const voxel::Camera &cam = s.viewport.Camera();
				const math::FVector3 f = cam.Forward(), rt{std::cos(cam.yaw), 0, std::sin(cam.yaw)};
				const float sp = std::max(4.f, (cam.position - s.viewport.Target()).Length() * 1.2f) * dt *
								 (sdl3::keyboard::IsPressed(SDL_SCANCODE_LSHIFT) ? 3.f : 1.f);
				math::FVector3 move{};
				move = move + f * float(int(sdl3::keyboard::IsPressed(SDL_SCANCODE_W)) - int(sdl3::keyboard::IsPressed(SDL_SCANCODE_S)));
				move = move + rt * float(int(sdl3::keyboard::IsPressed(SDL_SCANCODE_D)) - int(sdl3::keyboard::IsPressed(SDL_SCANCODE_A)));
				move.y += float(int(sdl3::keyboard::IsPressed(SDL_SCANCODE_E)) - int(sdl3::keyboard::IsPressed(SDL_SCANCODE_Q)));
				if (move.LengthSq() > 0) {
					s.follow = {};
					s.viewport.SetTarget(s.viewport.Target() + move.Normalized() * sp);
				}
			}
		}
		if (s.follow && g->Ecs().IsAlive(s.follow))
			if (const auto *t = g->Ecs().Get<voxel::Transform>(s.follow))
				s.viewport.SetTarget(t->position);
		if (focus && hasSel)
			if (const auto *t = g->Ecs().Get<voxel::Transform>(s.selectedEntity)) {
				s.viewport.SetTarget(t->position);
				s.follow = {};
			}
		// Gizmo synchronisé sur l'entité sélectionnée, sinon celle qui est suivie.
		const ecs::Entity gizmoEntity = hasSel ? s.selectedEntity : (g->Ecs().IsAlive(s.follow) ? s.follow : ecs::Entity{});
		if (gizmoEntity && !s.viewport.Dragging()) {
			if (const auto *t = g->Ecs().Get<voxel::Transform>(gizmoEntity)) {
				s.viewport.SetSelection(t->position);
				s.viewport.SetSelectionYaw(t->yaw);
			}
		} else if (!gizmoEntity && s.viewport.HasSelection()) {
			s.viewport.ClearSelection();
		}
		// Modèles texturés des entités (+ avatar) et boîtes de collision / mécanismes.
		voxel::BoxInstance outline;
		bool hasOutline = false;
		if (gizmoEntity) {
			const auto *t = g->Ecs().Get<voxel::Transform>(gizmoEntity);
			const auto *b = g->Ecs().Get<voxel::Body>(gizmoEntity);
			if (t && b) {
				outline = {t->position, b->halfExtents, 255, 210, 90, 255};
				hasOutline = true;
			}
		}
		const float sc = c.Scale();
		s.viewport.Resize(app.Device(), s.renderer, int(r.w * sc), int(r.h * sc), app.renderer->DepthFormat());
		voxel::SceneParams params;
		params.daylight = 1.f;  // vue d'édition : éclairage de plein jour
		params.minLight = 0.12f;
		g->CollectLights(s.viewport.Camera().position, params.lights);
		const voxel::SceneContent content = g->BuildSceneContent(s.viewport.Camera().position, params.daylight, params.minLight, true);
		std::vector<voxel::BoxInstance> boxes(g->SceneBoxes().begin(), g->SceneBoxes().end());
		BuildMechanismBoxes(*g, boxes); // sources de lumière, câbles des poulies, ancres des joints
		s.viewport.Render(app.Device(), *app.renderer, params, boxes, hasOutline ? &outline : nullptr, content);
		c.FillRect(r, style::kBackdrop);
		s.viewport.Draw(u, r);
		{ // superpositions de débogage projetées sur l'image
			std::vector<DebugLine> lines;
			CollectDebugLines(*g, s.debugView, s.viewport.Camera().position, s.selectedEntity, lines);
			DrawDebugLines(c, Projector::From(s.viewport.Camera(), r), lines);
		}
		// Picking + application du gizmo à l'entité sélectionnée.
		if (s.editWorld) {
			// Édition des blocs : un clic (sans glisser) pose/casse ; glisser = orbiter.
			if (s.viewport.PickRequested())
				s.viewport.ClearPickRequest(); // pas de sélection d'entité en édition
			const bool inside = r.Contains(u.MouseX(), u.MouseY());
			if (inside && (u.MousePressed(sdl3::MouseButton::Left) || u.MousePressed(sdl3::MouseButton::Right))) {
				s.editPress = true;
				s.editPressX = u.MouseX();
				s.editPressY = u.MouseY();
				s.editPressButton = u.MousePressed(sdl3::MouseButton::Left) ? 1 : 2;
			}
			if (s.editPress && !u.MouseDown(sdl3::MouseButton::Left) && !u.MouseDown(sdl3::MouseButton::Right)) {
				const float moved = std::max(std::abs(u.MouseX() - s.editPressX), std::abs(u.MouseY() - s.editPressY));
				if (inside && moved < 4.f) {
					editAt(*g, r, u.MouseX(), u.MouseY(), s.editPressButton, u.Shift());
					s.status = s.editStatus;
					core::log::Info("studio (édition) : {}", i18n::Localize(s.editStatus));
				}
				s.editPress = false;
			}
		} else if (s.viewport.PickRequested()) {
			const math::FVector3 o = s.viewport.RayOrigin();
			const math::FVector3 d = s.viewport.RayDirection(u.MouseX(), u.MouseY(), r);
			const ecs::Entity hit = PickEntity(*g, o, d);
			s.selectedEntity = hit;
			if (!hit)
				s.viewport.ClearSelection();
			s.viewport.ClearPickRequest();
		}
		if (!s.editWorld && s.viewport.Dragging() && gizmoEntity && g->Ecs().IsAlive(gizmoEntity))
			if (auto *t = g->Ecs().Get<voxel::Transform>(gizmoEntity)) {
				t->position = s.viewport.Selection();
				t->yaw = s.viewport.SelectionYaw();
			}
		const std::string_view hint = ui::Tr(s.editWorld				   ? "studio.edit.hint"
											 : !s.viewport.HasSelection() ? "studio.viewport.hint.select"
											 : translate				   ? "studio.viewport.hint.move"
																		   : "studio.viewport.hint.rotate");
		c.FillRect({r.x, r.Bottom() - 24, r.w, 24}, sdl3::WithAlpha(style::kBackdrop, 170));
		c.Text(r.x + 8, r.Bottom() - 19, c.Ellipsize(hint, r.w - 16, 12), th.textDim, 12);
	};

	// ── Peinture : texture sélectionnée au pixel (zoom, déplacement, pipette) ──
	auto drawPaint = [&](const Rect &r) {
		c.FillRect(r, style::kCanvas);
		const uint16_t *layerPtr = s.selectedTexture.empty() ? nullptr : app.content.layerOf.Find(s.selectedTexture);
		if (!layerPtr) {
			u.BeginColumn(r.Inset(20, 24));
			u.Wrapped(i18n::Fmt("studio.paint.choose", ui::Tr("studio.textures")),
					  th.textDim, 14);
			u.EndColumn();
			return;
		}
		const uint8_t *px = app.content.textureLayers.data() + size_t(*layerPtr) * voxel::kTextureSize * voxel::kTextureSize * 4;
		const Rect view{r.x, r.y, r.w, r.h - 26};
		const float fit = std::max(1.f, std::floor(std::min(view.w, view.h) * 0.85f / 16.f));
		if (s.paintZoom <= 0)
			s.paintZoom = fit;
		const bool hover = u.MouseIn(view);
		if (hover && u.WheelY() != 0) { // zoom vers le curseur
			const float old = s.paintZoom;
			s.paintZoom = std::clamp(std::round(s.paintZoom * (u.WheelY() > 0 ? 1.25f : 0.8f)), 2.f, 96.f);
			const float mx = u.MouseX() - (view.x + view.w * 0.5f), my = u.MouseY() - (view.y + view.h * 0.5f);
			s.paintPanX = mx - (mx - s.paintPanX) * s.paintZoom / old;
			s.paintPanY = my - (my - s.paintPanY) * s.paintZoom / old;
		}
		static float lastX = 0, lastY = 0;
		if (hover && (u.MouseDown(sdl3::MouseButton::Right) || u.MouseDown(sdl3::MouseButton::Middle)) && !u.MousePressed(sdl3::MouseButton::Right) && !u.MousePressed(sdl3::MouseButton::Middle)) {
			s.paintPanX += u.MouseX() - lastX;
			s.paintPanY += u.MouseY() - lastY;
		}
		lastX = u.MouseX();
		lastY = u.MouseY();
		const float size = 16 * s.paintZoom;
		const Rect img{view.x + (view.w - size) * 0.5f + s.paintPanX, view.y + (view.h - size) * 0.5f + s.paintPanY, size, size};
		c.PushClip(view);
		for (int cy = 0; cy < 8; ++cy) // damier (transparence)
			for (int cx = 0; cx < 8; ++cx)
				c.FillRect({img.x + float(cx) * size / 8, img.y + float(cy) * size / 8, size / 8, size / 8},
						   (cx + cy) % 2 ? Rgba(60, 64, 72) : Rgba(44, 48, 56));
		if (sdl3::Texture *t = TexturePreview(s.renderer, s.texturePreviews, s.selectedTexture, px))
			c.Image(*t, img);
		if (s.paintZoom >= 8)
			for (int k = 0; k <= 16; ++k) {
				const float f = float(k) * s.paintZoom;
				const sdl3::Color gc = k % 8 == 0 ? Rgba(255, 255, 255, 70) : Rgba(255, 255, 255, 26);
				c.Line(img.x + f, img.y, img.x + f, img.Bottom(), gc);
				c.Line(img.x, img.y + f, img.Right(), img.y + f, gc);
			}
		std::string info = i18n::Fmt("studio.paint.info", s.selectedTexture, s.paintZoom);
		if (img.Contains(u.MouseX(), u.MouseY()) && hover) {
			const int ix = std::clamp(int((u.MouseX() - img.x) / s.paintZoom), 0, 15), iy = std::clamp(int((u.MouseY() - img.y) / s.paintZoom), 0, 15);
			const uint8_t *p = px + size_t(iy * 16 + ix) * 4;
			c.StrokeRect({img.x + float(ix) * s.paintZoom, img.y + float(iy) * s.paintZoom, s.paintZoom, s.paintZoom}, th.accent, 2);
			info += " · " + i18n::Fmt("studio.paint.pixel", ix, iy, p[0], p[1], p[2], p[3]);
		}
		c.PopClip();
		c.FillRect({r.x, r.Bottom() - 26, r.w, 26}, style::kSurface);
		c.Text(r.x + 10, r.Bottom() - 20, c.Ellipsize(info, r.w - 250, 12), th.textDim, 12);
		// Peindre la source : image PNG du mod (pas les compositions « a^b »).
		const std::string texName = s.selectedTexture.substr(0, s.selectedTexture.find('|'));
		const auto src = app.content.mods.ResolveTexture(texName);
		const bool editable = src && src->compose.empty() && !src->path.empty() && fs::exists(src->path);
		if (u.ButtonAt({r.Right() - 228, r.Bottom() - 24, 126, 22}, std::string(ui::Tr("studio.paint.source")) + "##paintsrc", editable) && editable)
			s.models->OpenImage(src->path, texName);
		if (u.ButtonAt({r.Right() - 96, r.Bottom() - 24, 88, 22}, std::string(ui::Tr("studio.paint.fit")) + "##paintfit")) {
			s.paintZoom = fit;
			s.paintPanX = s.paintPanY = 0;
		}
	};

	// ── Disposition ancrable : chaque onglet s'affiche dans n'importe quelle région ──
	auto openFromPanel = [&](const fs::path &p, const std::string &mod) {
		openFile(p, mod);
		doc = s.active >= 0 && s.active < int(s.docs.size()) ? &s.docs[size_t(s.active)] : nullptr;
	};
	auto noWorld = [&](const Rect &r) {
		u.BeginColumn(r.Inset(16, 20));
		u.Wrapped(ui::Tr("studio.no_world.entities"), th.textDim, 13);
		u.EndColumn();
	};
	auto drawPanel = [&](const Rect &r, std::string_view tab) {
		Game *g = game ? game : app.background.get();
		if (tab == "viewport")
			drawViewport(r);
		else if (tab == "uv") {
			if (!s.models->DrawUv(u, r, s.renderer))
				drawUv(r);
		} else if (tab == "paint") {
			if (!s.models->DrawPaint(u, r, s.renderer))
				drawPaint(r);
		} else if (tab == "models") {
			const Rect rect = r;
			if (u.MousePressed(sdl3::MouseButton::Left) && u.MouseIn(r))
				s.models->SetFocused(true);
			s.deferredJobs.push_back([&, rect] { s.models->PresentCatalog(*s.modelsUi, u, rect, dt); });
		}
		else if (tab == "model")
			s.models->DrawView(u, r, s.renderer);
		else if (tab == "parts")
			s.models->DrawParts(u, r);
		else if (tab == "element")
			s.models->DrawElement(u, r, openFromPanel);
		else if (tab == "animation")
			s.models->DrawAnimation(u, r);
		else if (tab == "nodal") {
			if (!g)
				return noWorld(r);
			if (auto ev = studio::DrawMechanisms(u, r, s.mechanisms, *g, s.selectedEntity)) {
				s.selectedEntity = ev->select;
				if (ev->focus)
					if (const auto *t = g->Ecs().Get<voxel::Transform>(ev->select)) {
						s.viewport.SetTarget(t->position);
						s.follow = ev->select;
					}
			}
		}
		else if (tab == "worldgen")
			s.worldgen->DrawSettings(u, r);
		else if (tab == "worldmap")
			s.worldgen->DrawMap(u, r, s.renderer, *s.panels.worker);
		else if (tab == "sandbox")
			s.worldgen->DrawSandbox(u, r);
		else if (tab == "perf") {
			const Rect rect = r;
			s.deferredJobs.push_back([&, rect] { studio::PresentPerformance(*s.perfUi, rect, s.perf, app, game ? game : app.background.get(), dt); });
		} else if (tab == "content") {
			const Rect rect = r;
			if (u.MousePressed(sdl3::MouseButton::Left)) {
				s.content->SetFocused(u.MouseIn(r));
				if (u.MouseIn(r))
					s.models->SetFocused(false);
			}
			s.deferredJobs.push_back([&, rect] { s.content->Present(*s.contentUi, rect, dt); });
		} else if (tab == "mods") {
			// Panneau retenu, reconstruit quand le dossier des mods change (surveillé en arrière-plan).
			const Rect rect = r;
			s.deferredJobs.push_back([&, rect] {
				if (const auto request = studio::PresentMods(*s.modsUi, rect, s.modsPanel, app, s.modWatcher, dt))
					openFromPanel(request->file, request->mod);
				if (s.modsPanel.createMod) {
					s.modsPanel.createMod = false;
					s.newModOpen = true;
					s.newModFocus = true;
					s.newModError.clear();
				}
			});
		} else if (tab == "outliner") {
			if (!g)
				return noWorld(r);
			const Rect rect = r;
			math::FVector3 from{};
			if (s.viewport.Ready())
				from = s.viewport.Camera().position;
			else if (const auto *pt = g->Ecs().Get<voxel::Transform>(g->Player()))
				from = pt->position;
			Game *gg = g;
			s.deferredJobs.push_back([&, rect, from, gg] {
				if (auto ev = studio::PresentOutliner(*s.outlinerUi, rect, s.outliner, *gg, s.selectedEntity, from, sdl3::GetTicksMS(), dt)) {
					s.selectedEntity = ev->entity;
					if (ev->focus)
						if (const auto *t = gg->Ecs().Get<voxel::Transform>(ev->entity)) {
							s.viewport.SetTarget(t->position);
							s.follow = {};
							if (const auto side = s.dock.Find("viewport"); side != ui::DockLayout::Side::Count)
								s.dock.Activate(side, "viewport");
						}
				}
			});
		} else if (tab == "properties") {
			if (!g)
				return noWorld(r);
			const Rect rect = r;
			const bool following = s.follow && s.follow == s.selectedEntity;
			Game *gg = g;
			s.deferredJobs.push_back([&, rect, following, gg] {
				const studio::PropertiesActions act = studio::PresentProperties(*s.propsUi, rect, s.props, *gg, s.selectedEntity, following, app.audio.SoundIds(), dt);
				if (act.despawned) {
					s.selectedEntity = {};
					s.status = i18n::Msg("studio.status.entity_removed");
				}
				if (act.toggleFollow)
					s.follow = following ? ecs::Entity{} : s.selectedEntity;
				if (act.focus)
					if (const auto *t = gg->Ecs().Get<voxel::Transform>(s.selectedEntity)) {
						s.viewport.SetTarget(t->position);
						s.follow = {};
					}
			});
		}
	};
	s.models->Update(*s.panels.worker, u, u.WantsKeyboard(), dt);
	// Dossier des mods surveillé sur le thread des panneaux : un mod ajouté, retiré ou modifié
	// met à jour les listes (et le panneau « Mods », reconstruit sur la nouvelle version).
	if (s.modWatcher.Update(*s.panels.worker, app.opt.mods, app.settings.disabledMods, sdl3::GetTicksMS())) {
		s.treeDirty = true;
		if (std::string message = studio::ApplyModsSnapshot(app, *s.modWatcher.Latest()); !message.empty())
			s.status = std::move(message);
	}
	// Banc d'essai : action une fois le monde chargé, puis vue « Monde en jeu » sur le résultat.
	s.worldgen->Update(app.game.get());
	if (const auto focusAt = s.worldgen->TakeFocus()) {
		for (size_t i = 0; i < s.workspaces.size(); ++i)
			if (s.workspaces[i].id == "world" && i != s.workspace)
				s.SwitchWorkspace(i);
		s.followGame = app.game.get(); // nouveau monde déjà pris en compte : pas de retour au joueur
		s.selectedEntity = {};
		s.follow = {};
		s.viewport.SetTarget(*focusAt);
		if (const auto side = s.dock.Find("viewport"); side != ui::DockLayout::Side::Count)
			s.dock.Activate(side, "viewport");
	}
	if (std::string st = s.worldgen->TakeStatus(); !st.empty())
		s.status = std::move(st);
	if (!s.pendingModel.empty() && s.models->Open(s.pendingModel))
		s.pendingModel.clear();
	if (u.MousePressed(sdl3::MouseButton::Left))
		s.models->SetFocused(false); // repris par un panneau de l'atelier s'il reçoit le clic
	// ── Interface retenue (factory builder) : barre d'outils, dock, barre d'état, dialogues ──
	const float tb = 46.f;
	const float statusH = 24.f;
	const Rect dockArea{0, top + tb, W, H - top - tb - statusH};
	Impl *sp = &s;
	auto ico = [](icons::MaterialIcons m) { return icons::Codepoint(m); };

	// Actions des widgets retenus : reliées à l'état de l'image courante.
	s.actSave = [&] {
		if (doc)
			save(*doc);
	};
	s.actCheck = [&] {
		if (doc)
			check(*doc);
	};
	s.actRun = [&] {
		if (doc)
			run(*doc);
	};
	s.actReloadFile = [&] {
		if (!doc)
			return;
		const fs::path p = doc->path;
		const std::string mod = doc->mod;
		const int at = s.active;
		s.docs.erase(s.docs.begin() + std::ptrdiff_t(at));
		openFile(p, mod);
		doc = s.active >= 0 && s.active < int(s.docs.size()) ? &s.docs[size_t(s.active)] : nullptr;
	};
	s.actReloadScripts = [&] {
		if (game && game->Scripts())
			game->ReloadScripts();
	};
	s.actNewMod = [&] {
		s.newModOpen = true;
		s.newModFocus = true;
		s.newModError.clear();
		++s.shellRevision;
	};
	s.actResetLayout = [&] {
		s.workspaces[s.workspace].layout = s.workspaces[s.workspace].defaults;
		s.dock.Apply(s.workspaces[s.workspace].layout, studio::PanelCatalog());
		++s.shellRevision;
	};
	s.actCancelMod = [&] {
		s.newModOpen = false;
		++s.shellRevision;
	};
	s.actCreateMod = [&] {
		const auto result = studio::CreateStarterMod(app.opt.mods, s.newModId, s.newModName, s.newModDesc, s.newModAuthor, s.newModVersion);
		if (!result) {
			s.newModError = result.Error();
		} else {
			const fs::path dir = result.Value();
			const std::string id = s.newModId;
			// Liste des mods mise à jour immédiatement (le contenu sera rechargé au prochain monde).
			voxel::ModManager fresh;
			(void)fresh.Discover(app.opt.mods, app.settings.disabledMods);
			std::vector<voxel::ModInfo> next = fresh.Mods();
			for (voxel::ModInfo &m : next)
				if (const voxel::ModInfo *cur = app.content.mods.Find(m.id); cur && m.blockCount == 0)
					m.blockCount = cur->blockCount;
			app.content.LocalizeMods(next);
			app.content.mods.Mods() = std::move(next);
			app.contentDirty = true;
			s.treeDirty = true;
			s.newModOpen = false;
			s.newModError.clear();
			s.status = ui::TrArg("studio.newmod.created", id);
			core::log::Info("studio : mod « {} » créé dans {}", id, dir.string());
			openFile(dir / "mod.json", id);
			doc = s.active >= 0 && s.active < int(s.docs.size()) ? &s.docs[size_t(s.active)] : nullptr;
			++s.shellRevision;
		}
	};
	// Panneau imminent : le callback retenu (feuille `Custom`) appelle le dessinateur immédiat courant.
	s.drawPanelImmediate = [&](ui::Context &ctx, std::string_view tab) {
		doc = s.active >= 0 && s.active < int(s.docs.size()) ? &s.docs[size_t(s.active)] : nullptr;
		drawPanel(ctx.Remaining(), tab);
	};

	// État lié (variables poussées dans les widgets retenus à chaque image, sans reconstruire l'arbre).
	s.uiCanSave = doc && doc->dirty;
	s.uiCanCheck = doc != nullptr;
	s.uiCanRun = doc && game;
	s.uiCanReload = doc != nullptr;
	s.uiHasGame = game != nullptr;
	s.uiHasDoc = doc != nullptr;
	s.uiCanReloadScripts = game && game->Scripts();
	s.uiStatusText = i18n::Localize(s.status);
	s.uiWhereText = doc ? i18n::Fmt("studio.status.position", doc->path.string(), doc->cy + 1, ByteToColumn(doc->lines[doc->cy], doc->cx) + 1) : "";
	s.uiGameText = game ? i18n::Fmt(game->Paused() ? "studio.status.game_paused" : "studio.status.game", game->WorldInfo().name, game->Ecs().EntityCount(),
									game->World().LoadedChunkCount())
						: std::string(ui::Tr("studio.console.no_game"));
	s.uiTabLabel = std::format("{} · {}", ui::Tr(s.tabMode ? "studio.tabcfg.tab" : "studio.tabcfg.spaces"), s.tabSize);

	// ── Panneau de droite : sondage, rafraîchissement asynchrone et analyse ──
	PanelsState &ps = s.panels;
	if (ps.game != game) { // autre partie (ou aucune) : les données affichées sont périmées
		ps.Reset();
		ps.game = game;
		s.rightDirty = true;
	}
	if (ps.worker) {
		bool got = false;
		got |= ps.world.Poll();
		got |= ps.entities.Poll();
		got |= ps.blocks.Poll();
		got |= ps.tables.Poll();
		got |= ps.query.Poll();
		if (got)
			s.rightDirty = true;
	}
	const uint64_t nowMs = sdl3::GetTicksMS();
	const Side rightSide = s.dock.Find("world");
	const bool rightShown = rightSide != Side::Count && s.dock.Visible(rightSide) && s.dock.Active(rightSide) == "world";
	if (rightShown && ps.worker && !ps.tabs.empty()) {
		const PanelKind kind = ps.tabs[size_t(std::clamp(ps.active, 0, int(ps.tabs.size()) - 1))].kind;
		if (kind == PanelKind::World && game && nowMs >= ps.nextRefresh && !ps.world.Loading()) {
			ps.nextRefresh = nowMs + 500;
			struct Capture {
				std::string name;
				uint64_t seed;
				double updateMs;
				voxel::WorldStats stats;
				std::optional<math::FVector3> player;
				std::vector<std::pair<std::string, double>> systems;
			} cap{game->WorldInfo().name, game->World().Config().seed, game->LastUpdateMs(), game->World().Stats(), std::nullopt, {}};
			if (const auto *t = game->Ecs().Get<voxel::Transform>(game->Player()))
				cap.player = t->position;
			for (const auto &sys : game->Schedule().Stats())
				cap.systems.emplace_back(sys.name, sys.avgMs);
			ps.world.Request(*ps.worker, [cap = std::move(cap)](std::stop_token) mutable {
				WorldView v; // messages traduits à l'affichage : le catalogue ne se lit que sur le thread principal
				const auto &st = cap.stats;
				v.info.push_back(i18n::Msg("studio.right.world.summary", cap.name, cap.seed));
				v.info.push_back(i18n::Msg("studio.right.world.update", cap.updateMs, st.loadedChunks, double(st.memoryBytes) / 1048576.0));
				v.info.push_back(i18n::Msg("studio.right.world.entities", st.entities, st.gridMoves));
				v.info.push_back(i18n::Msg("studio.right.world.storage", st.chunksLoadedFromDisk, st.chunksGenerated, st.chunksSaved,
											 st.chunksUnloaded));
				v.info.push_back(i18n::Msg("studio.right.world.pending", st.pendingLoads, st.pendingMeshes));
				if (cap.player)
					v.info.push_back(i18n::Msg("studio.right.world.player", cap.player->x, cap.player->y, cap.player->z));
				v.systems = std::move(cap.systems);
				std::ranges::stable_sort(v.systems, std::greater{}, &std::pair<std::string, double>::second);
				for (const auto &sys : v.systems)
					v.totalMs += sys.second;
				return v;
			});
		} else if (kind == PanelKind::Entities && game && (ps.entityRadius != ps.loadedRadius || (nowMs >= ps.nextRefresh && !ps.entities.Loading()))) {
			ps.nextRefresh = nowMs + 500;
			ps.loadedRadius = ps.entityRadius;
			std::vector<std::pair<std::string, float>> samples;
			if (const auto *t = game->Ecs().Get<voxel::Transform>(game->Player())) {
				std::vector<ecs::Entity> found;
				game->World().QueryEntities(t->position, ps.entityRadius, found);
				samples.reserve(found.size());
				for (ecs::Entity e : found) {
					const auto *et = game->Ecs().Get<voxel::Transform>(e);
					const auto *k = game->Ecs().Get<voxel::Kind>(e);
					samples.emplace_back(k ? k->id : std::string("?"), et ? (et->position - t->position).Length() : 0.f);
				}
			}
			ps.entities.Request(*ps.worker, [samples = std::move(samples)](std::stop_token stop) mutable {
				EntityView v;
				v.total = samples.size();
				std::map<std::string, size_t> byKind;
				for (const auto &[kindName, d] : samples)
					++byKind[kindName];
				v.byKind.assign(byKind.begin(), byKind.end());
				std::ranges::stable_sort(v.byKind, std::greater{}, &std::pair<std::string, size_t>::second);
				if (stop.stop_requested())
					return v;
				const size_t n = std::min<size_t>(samples.size(), 40);
				std::ranges::partial_sort(samples, samples.begin() + std::ptrdiff_t(n), std::less{}, &std::pair<std::string, float>::second);
				for (size_t i = 0; i < n; ++i)
					v.nearest.push_back(std::format("{}  {:.1f} m", samples[i].first, samples[i].second));
				return v;
			});
		} else if (kind == PanelKind::Blocks) {
			const size_t count = app.content.blocks.Count();
			if (ps.blockFilter != ps.loadedBlockFilter || count != ps.loadedBlockCount) {
				ps.loadedBlockFilter = ps.blockFilter;
				ps.loadedBlockCount = count;
				std::vector<BlockRow> all;
				all.reserve(count);
				for (const auto &def : app.content.blocks.All())
					all.push_back({def.name, def.displayName});
				ps.blocks.Request(*ps.worker, [all = std::move(all), filter = String(ps.blockFilter).ToLower()](std::stop_token stop) mutable {
					BlockView v;
					v.total = all.size();
					for (BlockRow &row : all) {
						if (stop.stop_requested())
							break;
						if (!filter.empty() && String(row.name + " " + row.label).ToLower().find(filter) == std::string::npos)
							continue;
						if (++v.matched <= 300)
							v.rows.push_back(std::move(row));
					}
					return v;
				});
			}
		} else if (kind == PanelKind::Sql && game && nowMs >= ps.nextRefresh && !ps.tables.Loading()) {
			ps.nextRefresh = nowMs + 2000;
			sql::Database *db = &game->World().Storage().Db();
			ps.tables.Request(*ps.worker, [db](std::stop_token) { return SqlTablesView{db->TableNames()}; });
		} else if (kind == PanelKind::Analysis && (!ps.analysisBuilt || nowMs >= ps.analysisRefresh)) {
			ps.analysisBuilt = true;
			ps.analysisRefresh = nowMs + 2000;
			ps.analysisSummary.clear();
			ps.analysisProblems.clear();
			const auto &mods = app.content.mods.Mods();
			size_t enabled = 0;
			for (const voxel::ModInfo &m : mods)
				enabled += m.enabled ? 1u : 0u;
			ps.analysisSummary.push_back(ui::TrF("studio.analysis.mods.count", mods.size(), enabled));
			ps.analysisSummary.push_back(ui::TrF("studio.analysis.content.count", app.content.blocks.Count(), app.content.items.size(), app.content.recipes.size(),
												 app.content.smelting.size()));
			ps.analysisSummary.push_back(ui::TrF("studio.analysis.assets.count", app.content.layerOf.Size(), app.content.layerCount, app.content.missingNames.size()));
			std::vector<std::string> biomes;
			for (const BiomeRule &r : app.content.biomes.Rules())
				if (std::ranges::find(biomes, r.biome) == biomes.end())
					biomes.push_back(r.biome);
			ps.analysisSummary.push_back(ui::TrF("studio.analysis.world.count", biomes.size(), app.content.mods.Structures().size(), app.content.skins.size(),
												 app.content.features.All().size()));
			ps.analysisProblems = app.content.Check([&app](std::string_view id) { return app.audio.ResolveSound(id).has_value(); });
			for (const voxel::ModInfo &m : mods) {
				if (!m.enabled)
					continue;
				for (const std::string &dep : m.dependencies) {
					const voxel::ModInfo *found = app.content.mods.Find(dep);
					if (!found)
						ps.analysisProblems.push_back(i18n::Msg("studio.analysis.problem.dependency_missing", m.id, dep));
					else if (!found->enabled)
						ps.analysisProblems.push_back(i18n::Msg("studio.analysis.problem.dependency_disabled", m.id, dep));
				}
			}
			s.rightDirty = true;
		}
	}
	s.PollFileTree();
	{
		const uint64_t sig = game ? ui::Signature{}.Add(reinterpret_cast<uintptr_t>(game)).Add(game->ConsoleRevision()).value : 0;
		if (sig != s.consoleSignature) {
			s.consoleSignature = sig;
			s.consoleDirty = true;
		}
	}

	{
		uint64_t sig = uint64_t(s.docs.size()) * 1315423911ull ^ (uint64_t(s.active + 1) << 24);
		for (const Document &d : s.docs) {
			sig ^= uint64_t(d.dirty) << 3 ^ uint64_t(d.errorMessage.size()) << 7;
			for (char ch : d.path.string())
				sig = sig * 1315423911ull ^ uint64_t(static_cast<unsigned char>(ch));
		}
		if (sig != s.editorSignature) {
			s.editorSignature = sig;
			s.editorDirty = true;
		}
	}

	// Signature de la coquille : structure seulement (taille, espace, dock, dialogues). Les valeurs
	// vivantes passent par les liaisons et les mises à jour ciblées (`Patch`, `Find`).
	uint64_t shellKey = s.shellRevision * 0x9E3779B97F4A7C15ull;
	auto mixKey = [&shellKey](uint64_t v) { shellKey ^= v + 0x9E3779B97F4A7C15ull + (shellKey << 6) + (shellKey >> 2); };
	mixKey(uint64_t(W));
	mixKey(uint64_t(H));
	mixKey(uint64_t(top * 10.f));
	mixKey(uint64_t(s.workspace));
	mixKey(uint64_t(s.tabMode ? 1 : 0));
	mixKey(uint64_t(s.tabSize));
	mixKey(uint64_t(s.newModOpen));
	mixKey(uint64_t(s.tabConfigOpen));
	mixKey(s.explorerDataVersion);
	mixKey(uint64_t(s.renamingPath.size()));
	mixKey(uint64_t(s.explorerSelected.size()));
	mixKey(uint64_t(s.newModError.size()));
	for (char ch : s.newModError)
		mixKey(uint64_t(static_cast<unsigned char>(ch)));
	for (int i = 0; i < 4; ++i) {
		const Side side = Side(i);
		mixKey(uint64_t(s.dock.Visible(side)));
		for (const ui::DockTab &tab : s.dock.Tabs(side)) {
			mixKey(uint64_t(tab.id.size()));
			for (char q : tab.id)
				mixKey(uint64_t(static_cast<unsigned char>(q)));
		}
		const std::string activeId(s.dock.Active(side));
		mixKey(uint64_t(activeId.size()));
		for (char q : activeId)
			mixKey(uint64_t(static_cast<unsigned char>(q)));
	}
	for (const studio::Workspace &ws : s.workspaces)
		mixKey(uint64_t(ws.id.size()));
	// Largeur du nom du doc actif (barre d'onglets immédiate) non structurante.

	// Panneau Script retenu : onglets des fichiers ouverts (sélection, fermeture) et zone
	// d'édition de code en feuille `Custom` (curseur, coloration, complétion).
	auto buildEditorPanel = [&]() -> ui::WidgetBuilder {
		ui::WidgetBuilder panel = ui::Column().Id("panel.script").Grow().Background(style::kCanvas);
		ui::WidgetBuilder tabs = ui::Flow().Gap(2.f).Padding(math::Sides{4.f, 3.f, 4.f, 3.f}).AlignItems(ui::Align::Center);
		for (size_t i = 0; i < s.docs.size(); ++i) {
			const Document &d = s.docs[i];
			const bool on = int(i) == s.active;
			const bool json = d.path.extension() == ".json";
			const std::string label = std::format("{}{} · {}", d.path.filename().string(), d.dirty ? " •" : "", d.mod);
			const std::string pathStr = d.path.string();
			ui::WidgetBuilder tab = ui::Row().Height(26.f).Gap(0.f).AlignItems(ui::Align::Center);
			tab.Child(ui::Selectable(label).Icon(ico(json ? icons::MaterialIcons::DESCRIPTION : icons::MaterialIcons::CODE)).FontSize(12.f).Height(26.f)
				.Selected(on).Tooltip(pathStr + (d.dirty ? " — " + std::string(ui::Tr("studio.document.modified")) : "") + (d.errorMessage.empty() ? "" : " — " + i18n::Localize(d.errorMessage)))
				.Color(d.errorMessage.empty() ? th.text : Rgba(255, 150, 150))
				.OnClick([sp, i] {
					sp->active = int(i);
					sp->editorFocus = true;
					sp->editorDirty = true;
				}));
			tab.Child(ui::ToolButton(ico(icons::MaterialIcons::CLOSE)).Tooltip(std::string(ui::Tr("studio.editor.close")))
				.OnClick([sp, i] {
					if (size_t(i) >= sp->docs.size())
						return;
					sp->docs.erase(sp->docs.begin() + std::ptrdiff_t(i));
					if (sp->active > int(i) || sp->active >= int(sp->docs.size()))
						--sp->active;
					sp->active = sp->docs.empty() ? -1 : std::max(0, sp->active);
					sp->editorDirty = true;
				}));
			tabs.Child(std::move(tab));
		}
		panel.Child(std::move(tabs));
		if (s.active < 0 || s.active >= int(s.docs.size()))
			panel.Child(ui::EmptyState(ico(icons::MaterialIcons::CODE), ui::Tr("studio.editor.empty")).Grow());
		else
			panel.Child(ui::Custom([sp](ui::Context &ctx) { sp->DrawEditorCanvas(ctx); }).Id("editor.canvas").Grow());
		return panel;
	};

	// Liste des textures de blocs retenue : recherche, aperçu 16×16 et sélection.
	auto buildTexturesPanel = [&]() -> ui::WidgetBuilder {
		ui::WidgetBuilder panel = ui::Column().Id("panel.texture").Grow().Background(style::kSurface).Padding(math::Sides{6.f, 4.f, 6.f, 4.f}).Gap(4.f);
		panel.Child(ui::LineEdit().Id("textures.search").Bind(s.textureQuery).Placeholder(std::string(ui::Tr("studio.textures.search")))
			.OnEdited([sp] { sp->texturesDirty = true; }));
		std::vector<std::pair<std::string, uint16_t>> texs;
		texs.reserve(app.content.layerOf.Size());
		for (const auto &e : app.content.layerOf)
			texs.emplace_back(e.key, e.value);
		std::ranges::sort(texs, [](const auto &a, const auto &b) { return a.first < b.first; });
		const std::string query = String(s.textureQuery).ToLower();
		std::erase_if(texs, [&](const auto &t) { return !query.empty() && String(t.first).ToLower().find(query) == std::string::npos; });
		if (texs.empty()) {
			panel.Child(ui::EmptyState(ico(icons::MaterialIcons::SEARCH), ui::Tr("studio.textures.empty")).Grow());
			return panel;
		}
		ui::WidgetBuilder list = ui::Column().Gap(2.f);
		for (const auto &[name, layer] : texs) {
			const bool sel = name == s.selectedTexture;
			const std::string texName = name;
			ui::WidgetBuilder row = ui::Row().Height(26.f).Gap(4.f).Padding(math::Sides{4.f, 1.f, 4.f, 1.f}).AlignItems(ui::Align::Center)
				.Background(sel ? th.widgetActive : th.widget);
			row.Child(ui::Custom([sp, texName](sdl3::Canvas &canvas, const sdl3::FRect &r) {
				const uint16_t *layerPtr = sp->app.content.layerOf.Find(texName);
				if (!layerPtr)
					return;
				const uint8_t *px = sp->app.content.textureLayers.data() + size_t(*layerPtr) * voxel::kTextureSize * voxel::kTextureSize * 4;
				if (sdl3::Texture *t = TexturePreview(sp->renderer, sp->texturePreviews, texName, px))
					canvas.Image(*t, r);
				else
					canvas.FillRect(r, LayerColor(sp->app.content, *layerPtr));
			}).Width(18.f).Height(18.f));
			row.Child(ui::Selectable(texName).Grow().Selected(sel).FontSize(13.f).Ellipsis().OnClick([sp, texName] {
				sp->selectedTexture = texName;
				sp->texturesDirty = true;
			}));
			list.Child(std::move(row));
		}
		panel.Child(ui::Scroll().Grow().Child(std::move(list)));
		return panel;
	};

	// Console retenue : filtres, messages (feuille Custom virtualisée), complétion et historique.
	auto buildConsolePanel = [&]() -> ui::WidgetBuilder {
		static constexpr std::array<std::string_view, 5> kFilterKeys = {"studio.console.filter.all", "studio.console.filter.errors",
																		"studio.console.filter.warnings", "studio.console.filter.commands",
																		"studio.console.filter.reloads"};
		s.consoleText.Update(game);
		const size_t(&counts)[5] = s.consoleText.counts;
		ui::WidgetBuilder panel = ui::Column().Id("panel.console").Grow().Background(style::kCanvas);
		ui::WidgetBuilder bar = ui::Row().Shrink(0.f).Gap(4.f).Padding(math::Sides{8.f, 3.f, 8.f, 3.f}).AlignItems(ui::Align::Center);
		for (int f = 0; f < 5; ++f) {
			const std::string label = std::format("{} {}", ui::Tr(kFilterKeys[size_t(f)]), counts[f]);
			bar.Child(ui::Button(label).Class("small").Class(s.consoleFilter == f ? "primary" : "neutral").OnClick([sp, f] {
				sp->consoleFilter = f;
				sp->consoleFollow = true;
				sp->consoleDirty = true;
			}));
		}
		bar.Child(ui::Spacer());
		bar.Child(ui::Button(ui::Tr("studio.console.clear")).Class("small").Disabled(!game).OnClick([sp] {
			if (Game *g = sp->app.game.get())
				g->ClearConsole();
			sp->consoleDirty = true;
			sp->consoleFollow = true;
		}));
		panel.Child(std::move(bar));
		panel.Child(ui::Custom([sp](ui::Context &ctx) { sp->DrawConsoleLog(ctx); }).Id("console.log").Grow());
		panel.Child(ui::Label("").Bind(s.consoleHint).FontSize(12.f).Color(th.textDim).Height(16.f)
			.Padding(math::Sides{10.f, 0.f, 10.f, 0.f}).Ellipsis());
		ui::WidgetBuilder inputRow = ui::Row().Padding(math::Sides{8.f, 2.f, 8.f, 6.f}).AlignItems(ui::Align::Center);
		inputRow.Child(ui::LineEdit().Id("console.input").Bind(s.consoleLine).Grow()
			.Placeholder(std::string(ui::Tr(game ? "studio.console.placeholder" : "studio.console.no_game")))
			.OnSubmit([sp] { sp->ExecuteConsoleLine(); })
			.OnKeyEvent([sp](const ui::KeyEvent &ev) { sp->ConsoleKey(ev); }));
		panel.Child(std::move(inputRow));
		return panel;
	};

	// Panneau de droite retenu : un onglet par vue (Monde, Entités, Blocs, SQL, Analyse), contenu
	// construit en WidgetBuilder à partir des instantanés asynchrones (mis à jour par Patch ciblé).
	auto buildRightPanel = [&]() -> ui::WidgetBuilder {
		ui::WidgetBuilder panel = ui::Column().Id("panel.world").Grow().Background(style::kSurface);
		ui::WidgetBuilder tabRow = ui::Row().Height(34.f).Gap(2.f).Padding(math::Sides{6.f, 4.f, 6.f, 2.f}).AlignItems(ui::Align::Center);
		for (size_t i = 0; i < ps.tabs.size(); ++i) {
			const RightPanel &rp = ps.tabs[i];
			const bool on = int(i) == ps.active;
			const std::string label(ui::Tr(rp.tab.label));
			tabRow.Child(ui::Selectable(label).Icon(rp.tab.icon).FontSize(12.f).Height(26.f).Selected(on).Tooltip(std::string(ui::Tr(rp.tab.tooltip))).Shrink(0.f)
				.MinWidth(s.canvas.MeasureText(label, 12.f) + 58.f)
				.OnClick([sp, i] {
					sp->panels.active = int(i);
					sp->panels.nextRefresh = 0;
					sp->rightDirty = true;
				}));
		}
		panel.Child(std::move(tabRow));
		if (ps.tabs.empty())
			return panel;
		const PanelKind kind = ps.tabs[size_t(std::clamp(ps.active, 0, int(ps.tabs.size()) - 1))].kind;
		if (kind != PanelKind::Analysis && kind != PanelKind::Blocks && !game) {
			panel.Child(ui::EmptyState(ico(icons::MaterialIcons::PUBLIC), ui::Tr("studio.right.no_world"), ui::Tr("studio.right.no_world.text")).Grow());
			return panel;
		}
		ui::WidgetBuilder page = ui::Column().Class("page").Gap(8.f).Padding(8.f);
		ui::WidgetBuilder scroll = ui::Scroll().Grow();
		switch (kind) {
		case PanelKind::World: {
			page.Child(studio::BuildWorldPanel(app));
			page.Child(ui::Section(ui::Tr("studio.right.world.section"), ico(icons::MaterialIcons::PUBLIC)));
			const WorldView *v = ps.world.Get();
			if (!v) {
				page.Child(ui::Label(ui::Tr("studio.right.world.loading")).Class("muted").FontSize(12.f));
			} else {
				for (size_t i = 0; i < v->info.size(); ++i) {
					const std::string info = i18n::Localize(v->info[i]);
					page.Child(i ? ui::Label(info).Class("muted").FontSize(12.f).WordWrap() : ui::Label(info).FontSize(13.f).WordWrap());
				}
			}
			page.Child(ui::Section(v ? ui::TrF("studio.right.systems", v->totalMs) : std::string(ui::Tr("studio.right.systems.title")), ico(icons::MaterialIcons::SPEED)));
			if (!v) {
				page.Child(ui::Label(ui::Tr("studio.right.loading")).Class("muted").FontSize(12.f));
			} else {
				for (const auto &[name, ms] : v->systems)
					page.Child(ui::Label(std::format("{:<20} {:.3f} ms", name, ms)).FontSize(12.f));
			}
			page.Child(ui::Section(ui::Tr("studio.right.structures"), ico(icons::MaterialIcons::EXTENSION)));
			page.Child(ui::LineEdit().Id("right.structure.filter").Bind(ps.structureFilter)
				.Placeholder(std::string(ui::Tr("studio.right.structure.filter"))).OnEdited([sp] { sp->rightDirty = true; }));
			if (game) {
				const std::string sf = String(ps.structureFilter).ToLower();
				for (const auto &structure : game->GetContent().mods.Structures()) {
					if (!sf.empty() && String(structure.id).ToLower().find(sf) == std::string::npos)
						continue;
					const std::string id = structure.id;
					page.Child(ui::Button(ui::TrF("studio.right.structure.place", id)).Class("small").OnClick([sp, id] {
						Game *g = sp->app.game.get();
						if (!g)
							return;
						const voxel::Structure *st = g->GetContent().mods.FindStructure(id);
						if (!st)
							return;
						const auto *t = g->Ecs().Get<voxel::Transform>(g->Player());
						const int x = t ? int(std::floor(t->position.x)) : 0;
						const int z = t ? int(std::floor(t->position.z)) : 0;
						const int y = g->World().SurfaceHeight(x, z) + 1;
						const size_t placed = g->World().PlaceStructure(*st, x, y, z);
						sp->status = ui::TrF("studio.right.structure.placed", id, placed);
					}));
				}
			}
			break;
		}
		case PanelKind::Entities: {
			page.Child(ui::PropertyRow(ui::Tr("studio.right.radius"), ui::Slider(8.f, 160.f).Bind(ps.entityRadius).ShowValue(0, " m").Grow()));
			ui::WidgetBuilder spawnRow = ui::Row().Gap(6.f).AlignItems(ui::Align::Center);
			spawnRow.Child(ui::LineEdit().Id("right.spawn").Bind(ps.spawnKind).Grow()
				.Placeholder(std::string(ui::Tr("studio.entities.spawn.placeholder"))));
			spawnRow.Child(ui::Button(ui::Tr("studio.entities.spawn")).OnClick([sp] {
				Game *g = sp->app.game.get();
				if (!g)
					return;
				std::string creatureKind = sp->panels.spawnKind;
				const auto trim = [&] {
					while (!creatureKind.empty() && std::isspace(static_cast<unsigned char>(creatureKind.front())))
						creatureKind.erase(creatureKind.begin());
					while (!creatureKind.empty() && std::isspace(static_cast<unsigned char>(creatureKind.back())))
						creatureKind.pop_back();
				};
				trim();
				if (!creatureKind.empty() && creatureKind.find(':') == std::string::npos)
					creatureKind = "core:" + creatureKind;
				if (const auto *pt = g->Ecs().Get<voxel::Transform>(g->Player()); pt && !creatureKind.empty()) {
					const math::FVector3 at = pt->position + math::DirectionFromYawPitch(g->Yaw(), 0.f) * 4.f - math::FVector3{0.f, 0.9f, 0.f};
					const ecs::Entity spawned = g->SpawnCreature(creatureKind, at);
					if (spawned)
						sp->shellUi->Notify(ui::TrArg("studio.entities.spawned", creatureKind), sp->shellUi->GetTheme().success);
				} else {
					sp->shellUi->Notify(std::string(ui::Tr("studio.entities.spawn.failed")), sp->shellUi->GetTheme().danger);
				}
			}));
			page.Child(std::move(spawnRow));
			const EntityView *v = ps.entities.Get();
			if (!v) {
				page.Child(ui::Label(ui::Tr("studio.right.entities.loading")).Class("muted").FontSize(12.f));
			} else {
				page.Child(ui::Section(ui::TrF("studio.right.entities.count", v->total), ico(icons::MaterialIcons::PETS)));
				for (const auto &[k, n] : v->byKind)
					page.Child(ui::PropertyRow(k, ui::Label(std::to_string(n)).Color(th.accent).FontSize(13.f)));
				page.Child(ui::Section(ui::Tr("studio.right.entities.nearest"), ico(icons::MaterialIcons::GRID_ON)));
				for (const std::string &line : v->nearest)
					page.Child(ui::Label(line).Class("muted").FontSize(12.f));
			}
			break;
		}
		case PanelKind::Blocks: {
			page.Child(ui::LineEdit().Id("right.blocks.filter").Bind(ps.blockFilter)
				.Placeholder(std::string(ui::Tr("studio.right.blocks.filter"))).OnEdited([sp] { sp->rightDirty = true; }));
			const BlockView *v = ps.blocks.Get();
			if (!v) {
				page.Child(ui::Label(ui::Tr("studio.right.blocks.loading")).Class("muted").FontSize(12.f));
			} else {
				for (const BlockRow &row : v->rows) {
					const std::string name = row.name;
					page.Child(ui::Selectable(std::format("{}  —  {}", row.name, row.label)).OnClick([sp, name] {
						if (sp->editWorld) {
							sp->editBlock = sp->app.content.blocks.Find(name);
							sp->editBlockName = name;
							sp->editStatus = i18n::Msg("studio.edit.brush", name);
							return;
						}
						Document *d = sp->active >= 0 && sp->active < int(sp->docs.size()) ? &sp->docs[size_t(sp->active)] : nullptr;
						if (!d)
							return;
						d->lines[d->cy].insert(std::min(d->cx, d->lines[d->cy].size()), "\"" + name + "\"");
						d->dirty = true;
						sp->status = i18n::Msg("studio.status.inserted", name);
					}));
				}
				page.Child(ui::Label(sp->editWorld ? ui::TrF("studio.right.blocks.count.brush", v->matched, v->total) : ui::TrF("studio.right.blocks.count", v->matched, v->total))
					.Class("muted").FontSize(12.f));
			}
			break;
		}
		case PanelKind::Sql: {
			auto runSql = [sp] {
				Game *g = sp->app.game.get();
				PanelsState &p = sp->panels;
				if (!g || !p.worker || p.query.Loading() || p.sqlQuery.empty())
					return;
				sql::Database *db = &g->World().Storage().Db();
				p.query.Clear();
				p.query.Request(*p.worker, [db, sqlText = p.sqlQuery](std::stop_token stop) {
					SqlQueryView v;
					const auto start = std::chrono::steady_clock::now();
					auto r = db->Execute(sqlText);
					v.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
					if (!r) {
						v.error = r.Error();
						return v;
					}
					const sql::ResultSet &rs = r.Value();
					v.columns = rs.columns;
					v.rowCount = rs.rows.size();
					v.plan = rs.plan;
					for (size_t i = 0; i < rs.rows.size() && i < 500 && !stop.stop_requested(); ++i) {
						std::string line;
						for (size_t col = 0; col < rs.rows[i].size(); ++col)
							line += std::format("{}{}", col ? " | " : "", rs.rows[i][col].ToString());
						v.lines.push_back(std::move(line));
					}
					return v;
				});
				p.nextRefresh = 0;
				sp->rightDirty = true;
			};
			ui::WidgetBuilder qRow = ui::Row().Gap(6.f).AlignItems(ui::Align::Center);
			qRow.Child(ui::LineEdit().Id("right.sql.query").Bind(ps.sqlQuery).Grow().Placeholder(std::string(ui::Tr("studio.right.sql.placeholder")))
				.OnSubmit(runSql));
			qRow.Child(ui::Button(ui::Tr("studio.right.sql.run")).Disabled(ps.query.Loading()).OnClick(runSql));
			page.Child(std::move(qRow));
			if (ps.query.Loading() && !ps.query.Get()) {
				page.Child(ui::Label(ui::Tr("studio.right.sql.loading")).Class("muted").FontSize(12.f));
			} else if (const SqlQueryView *v = ps.query.Get()) {
				if (!v->error.empty()) {
					page.Child(ui::Label(v->error).Color(th.danger).FontSize(12.f).WordWrap());
				} else {
					page.Child(ui::Label(ui::TrF("studio.right.sql.summary", v->rowCount, v->ms, v->plan.empty() ? std::string("-") : v->plan)).Class("muted").FontSize(12.f));
					if (!v->columns.empty()) {
						std::string header;
						for (size_t i = 0; i < v->columns.size(); ++i)
							header += std::format("{}{}", i ? " | " : "", v->columns[i]);
						page.Child(ui::Label(header).Color(th.accent).FontSize(12.f));
					}
					for (const std::string &line : v->lines)
						page.Child(ui::Label(line).FontSize(12.f));
				}
			}
			page.Child(ui::Section(ui::Tr("studio.right.sql.tables"), ico(icons::MaterialIcons::TABLE_CHART)));
			const SqlTablesView *tables = ps.tables.Get();
			if (!tables) {
				page.Child(ui::Label(ui::Tr("studio.right.sql.schema.loading")).Class("muted").FontSize(12.f));
			} else {
				for (const auto &name : tables->tables) {
					const std::string table = name;
					page.Child(ui::Selectable(table).OnClick([sp, table] {
						sp->panels.sqlQuery = std::format("SELECT * FROM {} LIMIT 20", table);
						sp->rightDirty = true;
					}));
				}
			}
			break;
		}
		case PanelKind::Analysis: {
			page.Child(ui::Section(ui::Tr("studio.analysis.summary"), ico(icons::MaterialIcons::INSIGHTS)));
			for (size_t i = 0; i < ps.analysisSummary.size(); ++i)
				page.Child(i ? ui::Label(ps.analysisSummary[i]).Class("muted").FontSize(12.f).WordWrap()
							 : ui::Label(ps.analysisSummary[i]).FontSize(13.f).WordWrap());
			page.Child(ui::Section(std::string(ui::Tr("studio.analysis.validation")) + (ps.analysisProblems.empty() ? std::string() : std::format(" ({})", ps.analysisProblems.size())),
				ico(icons::MaterialIcons::FACT_CHECK)));
			if (ps.analysisProblems.empty()) {
				page.Child(ui::Label(ui::Tr("studio.analysis.ok")).Color(th.success).FontSize(12.f));
			} else {
				for (const std::string &problem : ps.analysisProblems) {
					page.Child(ui::Label("• " + i18n::Localize(problem)).Color(IsHardProblem(problem) ? th.danger : th.warning).FontSize(12.f).WordWrap());
				}
			}
			page.Child(ui::Button(ui::Tr("studio.analysis.refresh")).Class("small").OnClick([sp] {
				sp->panels.analysisBuilt = false;
				sp->panels.analysisRefresh = 0;
				sp->rightDirty = true;
			}));
			page.Child(ui::Section(ui::Tr("studio.analysis.mods"), ico(icons::MaterialIcons::EXTENSION)));
			for (const voxel::ModInfo &m : app.content.mods.Mods()) {
				const bool on = m.enabled;
				page.Child(ui::Label(ui::TrF("studio.right.analysis.mod", m.id, on ? ui::Tr("studio.right.active") : ui::Tr("studio.right.inactive"), m.blockCount, m.scripts.size(), m.settings.size()))
					.Color(on ? th.text : th.textDim).FontSize(12.f).WordWrap());
				if (!m.description.empty())
					page.Child(ui::Label(m.description).Class("muted").FontSize(11.f).WordWrap());
				if (!m.dependencies.empty()) {
					std::string deps;
					for (const std::string &d : m.dependencies)
						deps += (deps.empty() ? "" : ", ") + d;
					page.Child(ui::Label(ui::TrF("studio.right.analysis.deps", deps)).Class("muted").FontSize(11.f).WordWrap());
				}
			}
			break;
		}
		}
		scroll.Child(std::move(page));
		panel.Child(std::move(scroll));
		return panel;
	};

	// Explorateur retenu : arbre de fichiers virtualisé (TreeView), champ de renommage et menu
	// contextuel. L'état déplié / sélectionné est conservé par le widget entre deux images.
	auto buildExplorer = [&]() -> ui::WidgetBuilder {
		ui::WidgetBuilder col = ui::Column().Id("panel.explorer").Grow().Background(style::kSurface);
		ui::WidgetBuilder head = ui::Row().Height(34.f).Padding(math::Sides{10.f, 4.f, 8.f, 4.f}).Gap(6.f).AlignItems(ui::Align::Center);
		head.Child(ui::Label(ui::Tr("studio.explorer.title")).FontSize(10.f).Bold().Color(th.textDim).Ellipsis().Grow());
		head.Child(ui::Button(ui::Tr("studio.explorer.newmod")).Class("small").Shrink(0.f).OnClick([sp] {
			sp->newModOpen = true;
			sp->newModFocus = true;
			sp->newModError.clear();
			++sp->shellRevision;
		}));
		col.Child(std::move(head));
		if (!s.renamingPath.empty()) {
			ui::WidgetBuilder renameRow = ui::Row().Padding(math::Sides{8.f, 2.f, 8.f, 4.f}).Gap(4.f).AlignItems(ui::Align::Center);
			renameRow.Child(ui::LineEdit().Id("explorer.rename").Bind(s.renameBuffer).Grow().AutoFocus().Placeholder(std::string(ui::Tr("studio.explorer.rename")))
				.OnSubmit([sp] { sp->CommitRename(); })
				.OnKeyEvent([sp](const ui::KeyEvent &ev) {
					if (ev.kind == ui::KeyEvent::Kind::Down && ev.keycode == SDLK_ESCAPE) {
						sp->renamingPath.clear();
						++sp->shellRevision;
					}
				}));
			renameRow.Child(ui::ToolButton(ico(icons::MaterialIcons::CHECK)).Tooltip(std::string(ui::Tr("studio.explorer.rename"))).OnClick([sp] { sp->CommitRename(); }));
			renameRow.Child(ui::ToolButton(ico(icons::MaterialIcons::CLOSE)).Tooltip(std::string(ui::Tr("studio.newmod.cancel"))).OnClick([sp] {
				sp->renamingPath.clear();
				++sp->shellRevision;
			}));
			col.Child(std::move(renameRow));
		}
		const std::vector<ui::TreeNode> *tree = s.fileTree.Get();
		if (!tree) {
			col.Child(ui::EmptyState(ico(icons::MaterialIcons::FOLDER), ui::Tr("studio.explorer.loading")).Grow());
		} else {
			std::vector<ui::TreeItem> items = ToTreeItems(*tree);
			ui::WidgetBuilder tv = ui::TreeView().Id("explorer.tree").Grow().Nodes(std::move(items))
				.OnSelectId([sp](std::string id) { sp->explorerSelected = std::move(id); })
				.OnActivate([sp](int) { sp->OpenExplorerPath(fs::path(sp->explorerSelected)); });
			col.Child(std::move(tv));
		}
		// Menu contextuel de l'arborescence (clic droit sur un nœud ou dans la zone).
		std::vector<ui::MenuItem> menu = {
			{std::string(ui::Tr("studio.explorer.open")), "", false, false, false, "", [sp] { sp->OpenExplorerPath(fs::path(sp->explorerSelected)); }},
			{std::string(ui::Tr("studio.explorer.rename")), "F2", false, false, false, "", [sp] {
				if (sp->explorerSelected.empty())
					return;
				sp->renamingPath = sp->explorerSelected;
				sp->renameBuffer = fs::path(sp->explorerSelected).filename().string();
				++sp->shellRevision;
			}},
			{std::string(ui::Tr("studio.explorer.duplicate")), "", false, false, false, "", [sp] { sp->DuplicateExplorerPath(fs::path(sp->explorerSelected)); }},
			{"", "", true, false, false, "", nullptr},
			{std::string(ui::Tr("studio.explorer.delete")), "", false, false, false, "", [sp] { sp->DeleteExplorerPath(fs::path(sp->explorerSelected)); }},
		};
		col.ContextMenu(std::move(menu));
		return col;
	};

	// Un panneau du dock : arbre retenu (ou feuille Custom appelant le dessinateur immédiat).
	auto buildPanel = [&](std::string_view tab) -> ui::WidgetBuilder {
		if (tab == "explorer")
			return buildExplorer();
		if (tab == "world")
			return buildRightPanel();
		if (tab == "console")
			return buildConsolePanel();
		if (tab == "texture")
			return buildTexturesPanel();
		if (tab == "script")
			return buildEditorPanel();
		std::string tabStr(tab);
		ui::WidgetBuilder leaf = ui::Custom([sp, tabStr](ui::Context &ctx) {
			if (sp->drawPanelImmediate)
				sp->drawPanelImmediate(ctx, tabStr);
		}).Id("panel." + tabStr);
		return leaf;
	};

	auto buildRegion = [&](Side side) -> ui::WidgetBuilder {
		const char32_t collapseIcon = side == Side::Left ? ico(icons::MaterialIcons::CHEVRON_LEFT)
									   : side == Side::Right ? ico(icons::MaterialIcons::CHEVRON_RIGHT)
															 : ico(icons::MaterialIcons::ARROW_DROP_DOWN);
		if (!s.dock.Visible(side)) {
			const char32_t showIcon = side == Side::Left ? ico(icons::MaterialIcons::CHEVRON_RIGHT)
									  : side == Side::Right ? ico(icons::MaterialIcons::CHEVRON_LEFT)
															: ico(icons::MaterialIcons::ARROW_DROP_UP);
			return ui::Column().Grow().AlignItems(ui::Align::Center).Justify(ui::Justify::Center).Background(style::kSurface)
				.Child(ui::ToolButton(showIcon).Tooltip(std::string(ui::Tr("studio.dock.show"))).OnClick([sp, side] {
					sp->dock.Show(side, true);
					++sp->shellRevision;
				}));
		}
		const auto &tabs = s.dock.Tabs(side);
		const std::string active(s.dock.Active(side));
		ui::WidgetBuilder strip = ui::Flow().Gap(2.f).Padding(math::Sides{6.f, 2.f, 2.f, 2.f}).AlignItems(ui::Align::Center).Background(style::kSurface);
		for (const ui::DockTab &t : tabs) {
			const bool on = t.id == active;
			const std::string id = t.id;
			const std::string title(ui::Tr(t.title));
			ui::WidgetBuilder tbBtn = ui::Selectable(title).Icon(t.icon).FontSize(12.f).Height(26.f).Selected(on).Tooltip(title).Shrink(0.f)
				.Draggable(id)
				.OnClick([sp, side, id] {
					sp->dock.Activate(side, id);
					++sp->shellRevision;
				});
			strip.Child(std::move(tbBtn));
		}
		strip.Child(ui::ToolButton(collapseIcon).Tooltip(std::string(ui::Tr("studio.dock.collapse"))).OnClick([sp, side] {
			sp->dock.Show(side, false);
			++sp->shellRevision;
		}));
		strip.DropTarget([sp, side](std::string id) { sp->MoveDockTab(id, side); });
		ui::WidgetBuilder content = buildPanel(active);
		content.Grow();
		return ui::Column().Grow().Background(style::kCanvas).Children({std::move(strip), std::move(content)});
	};

	const auto buildShell = [&]() -> ui::WidgetBuilder {
		// Barre d'outils retenue.
		ui::WidgetBuilder toolbar = ui::Row().Id("studio.toolbar").Width(W).Height(tb).Gap(3.f).Padding(math::Sides{8.f, 0.f, 8.f, 0.f})
			.AlignItems(ui::Align::Center).Background(style::kSurface);
		toolbar.Child(ui::ImageView(ico(icons::MaterialIcons::VIEW_IN_AR)).Width(26.f).Height(26.f).Color(th.info));
		toolbar.Child(ui::Label("Voxelia Studio").Bold().FontSize(16.f).Margin(math::Sides{4.f, 0.f, 12.f, 0.f}));
		toolbar.Child(ui::ToolButton(ico(icons::MaterialIcons::SAVE)).Tooltip(std::string(ui::Tr("studio.toolbar.save"))).BindEnabled(s.uiCanSave)
			.OnClick([sp] { if (sp->actSave) sp->actSave(); }));
		toolbar.Child(ui::ToolButton(ico(icons::MaterialIcons::CHECK)).Tooltip(std::string(ui::Tr("studio.toolbar.check"))).BindEnabled(s.uiCanCheck)
			.OnClick([sp] { if (sp->actCheck) sp->actCheck(); }));
		toolbar.Child(ui::ToolButton(ico(icons::MaterialIcons::PLAY_ARROW)).Tooltip(std::string(ui::Tr("studio.toolbar.run"))).BindEnabled(s.uiCanRun)
			.OnClick([sp] { if (sp->actRun) sp->actRun(); }));
		toolbar.Child(ui::ToolButton(ico(icons::MaterialIcons::REFRESH)).Tooltip(std::string(ui::Tr("studio.toolbar.reload_file"))).BindEnabled(s.uiCanReload)
			.OnClick([sp] { if (sp->actReloadFile) sp->actReloadFile(); }));
		toolbar.Child(ui::ToolButton(ico(icons::MaterialIcons::VISIBILITY)).Tooltip(std::string(ui::Tr("studio.toolbar.view3d"))).BindEnabled(s.uiHasGame)
			.OnClick([sp] {
				sp->show3d = true;
				++sp->shellRevision;
			}));
		toolbar.Child(ui::ToolButton(ico(icons::MaterialIcons::REPLAY)).Tooltip(std::string(ui::Tr("studio.toolbar.reload_scripts"))).BindEnabled(s.uiCanReloadScripts)
			.OnClick([sp] { if (sp->actReloadScripts) sp->actReloadScripts(); }));
		toolbar.Child(ui::Separator().Vertical().Height(tb - 18.f).Margin(math::Sides{4.f, 0.f, 4.f, 0.f}));
		ui::WidgetBuilder wsRow = ui::Row().Gap(3.f).AlignItems(ui::Align::Center);
		for (size_t i = 0; i < s.workspaces.size(); ++i) {
			const studio::Workspace &ws = s.workspaces[i];
			wsRow.Child(ui::ToolButton(ws.icon).Tooltip(std::format("{} — {}", ui::Tr(ws.title), ui::Tr(ws.tooltip))).Selected(i == s.workspace).OnClick([sp, i] {
				sp->SwitchWorkspace(i);
				++sp->shellRevision;
			}));
		}
		wsRow.Child(ui::ToolButton(ico(icons::MaterialIcons::UNDO)).Tooltip(std::string(ui::Tr("studio.toolbar.reset_layout"))).OnClick([sp] {
			if (sp->actResetLayout)
				sp->actResetLayout();
		}));
		toolbar.Child(std::move(wsRow));
		toolbar.Child(ui::Spacer());
		toolbar.Child(ui::Label("").Bind(s.uiGameText).FontSize(12.f).Color(game ? th.success : th.textDim).Ellipsis().Shrink(1.f));

		// Dock retenu : séparateurs redimensionnables (ratios déduits des tailles de régions).
		const float lw = s.dock.Visible(Side::Left) ? s.dock.Size(Side::Left) : 24.f;
		const float rw = s.dock.Visible(Side::Right) ? s.dock.Size(Side::Right) : 24.f;
		const float bh = s.dock.Visible(Side::Bottom) ? s.dock.Size(Side::Bottom) : 24.f;
		const float dockH = std::max(1.f, dockArea.h);
		const float topH = std::max(1.f, dockH - bh);
		const float centerW = std::max(1.f, W - lw - rw);
		const float ratioBottom = std::clamp(topH / (topH + bh), 0.05f, 0.95f);
		const float ratioLeft = std::clamp(lw / std::max(1.f, lw + centerW + rw), 0.04f, 0.92f);
		const float ratioRight = std::clamp(centerW / std::max(1.f, centerW + rw), 0.08f, 0.92f);
		s.lastSplitLeft = ratioLeft;
		s.lastSplitRight = ratioRight;
		s.lastSplitBottom = ratioBottom;
		ui::WidgetBuilder rightCluster = ui::Splitter().Id("dock.splitRight").FlexDirection(ui::FlexDirection::Row).Value(ratioRight)
			.Children({buildRegion(Side::Center), buildRegion(Side::Right)});
		ui::WidgetBuilder topRow = ui::Splitter().Id("dock.splitLeft").FlexDirection(ui::FlexDirection::Row).Value(ratioLeft)
			.Children({buildRegion(Side::Left), std::move(rightCluster)});
		ui::WidgetBuilder dockTree = ui::Splitter().Id("dock.splitBottom").FlexDirection(ui::FlexDirection::Column).Value(ratioBottom).Grow()
			.Children({std::move(topRow), buildRegion(Side::Bottom)});

		// Barre d'état retenue.
		ui::WidgetBuilder statusBar = ui::Row().Id("studio.statusbar").Width(W).Height(statusH).Gap(8.f).Padding(math::Sides{10.f, 0.f, 10.f, 0.f})
			.AlignItems(ui::Align::Center).Background(style::kBackdrop);
		statusBar.Child(ui::Label("").Bind(s.uiStatusText).FontSize(12.f).Color(th.textDim).Ellipsis().Grow());
		statusBar.Child(ui::Button("").Bind(s.uiTabLabel).Class("small").Tooltip(std::string(ui::Tr("studio.status.tab_config")))
			.OnClick([sp] {
				sp->tabConfigOpen = !sp->tabConfigOpen;
				++sp->shellRevision;
			}));
		statusBar.Child(ui::Label("").Bind(s.uiWhereText).FontSize(12.f).Color(th.textDim).Ellipsis().Shrink(1.f));

		// Racine en pile : colonne principale + dialogues flottants/modal.
		ui::WidgetBuilder root = ui::Box().Id("studio.root").Display(ui::Display::Stack).Width(W).Height(H).Background(style::kBackdrop);
		ui::WidgetBuilder mainCol = ui::Column().Width(W).Height(H - top).Margin(math::Sides{0.f, top, 0.f, 0.f})
			.Children({std::move(toolbar), std::move(dockTree), std::move(statusBar)});
		root.Child(std::move(mainCol));

		// Dialogue « Nouveau mod » retenu (champs liés, erreur et actions).
		if (s.newModOpen) {
			ui::WidgetBuilder body = ui::Column().Gap(5.f).Padding(4.f).Children({
				ui::Label(ui::Tr("studio.newmod.subtitle")).FontSize(12.f).Color(th.textDim).WordWrap(),
				ui::Label(ui::Tr("studio.newmod.id")).FontSize(12.f).Color(th.textDim),
				ui::LineEdit().Id("newmod.id").Bind(s.newModId).Placeholder(std::string(ui::Tr("studio.newmod.default_id"))).AutoFocus(s.newModFocus),
				ui::Label(ui::Tr("studio.newmod.name")).FontSize(12.f).Color(th.textDim),
				ui::LineEdit().Id("newmod.name").Bind(s.newModName),
				ui::Row().Gap(12.f).Children({
					ui::Column().Grow().Gap(2.f).Children({
						ui::Label(ui::Tr("studio.newmod.author")).FontSize(12.f).Color(th.textDim),
						ui::LineEdit().Id("newmod.author").Bind(s.newModAuthor),
					}),
					ui::Column().Grow().Gap(2.f).Children({
						ui::Label(ui::Tr("studio.newmod.version")).FontSize(12.f).Color(th.textDim),
						ui::LineEdit().Id("newmod.version").Bind(s.newModVersion),
					}),
				}),
				ui::Label(ui::Tr("studio.newmod.description")).FontSize(12.f).Color(th.textDim),
				ui::LineEdit().Id("newmod.desc").Bind(s.newModDesc),
				ui::Spacer(),
			});
			if (!s.newModError.empty())
				body.Child(ui::Label(ui::TrF("studio.newmod.error", i18n::Localize(s.newModError))).FontSize(12.f).Color(th.danger).Ellipsis());
			body.Child(ui::Row().Gap(8.f).Children({
				ui::Spacer(),
				ui::Button(ui::Tr("studio.newmod.cancel")).OnClick([sp] { if (sp->actCancelMod) sp->actCancelMod(); }),
				ui::PrimaryButton(ui::Tr("studio.newmod.create")).Disabled(s.newModId.empty()).OnClick([sp] { if (sp->actCreateMod) sp->actCreateMod(); }),
			}));
			ui::WidgetBuilder modal = ui::Modal().Id("newmod.modal").Title(std::string(ui::Tr("studio.newmod.title"))).Width(std::min(560.f, W - 40.f)).Height(410.f)
				.OnClose([sp] { if (sp->actCancelMod) sp->actCancelMod(); });
			modal.Child(std::move(body));
			root.Child(std::move(modal));
		}

		// Panneau de configuration de la tabulation (popup retenu).
		if (s.tabConfigOpen) {
			ui::WidgetBuilder pop = ui::Popup().Id("tabcfg").At(W - 224.f, H - statusH - 104.f).Size(212.f, 96.f).Background(style::kSurface)
				.Padding(10.f).Gap(4.f);
			ui::WidgetBuilder typeRow = ui::Row().Gap(4.f).AlignItems(ui::Align::Center);
			typeRow.Child(ui::Label(ui::Tr("studio.tabcfg.type")).FontSize(12.f).Color(th.textDim).Width(42.f));
			typeRow.Child(ui::Button(ui::Tr("studio.tabcfg.spaces")).Class(!s.tabMode ? "primary" : "small").OnClick([sp] {
				sp->tabMode = false;
				++sp->shellRevision;
			}));
			typeRow.Child(ui::Button(ui::Tr("studio.tabcfg.tab")).Class(s.tabMode ? "primary" : "small").OnClick([sp] {
				sp->tabMode = true;
				++sp->shellRevision;
			}));
			ui::WidgetBuilder sizeRow = ui::Row().Gap(4.f).AlignItems(ui::Align::Center);
			sizeRow.Child(ui::Label(ui::Tr("studio.tabcfg.size")).FontSize(12.f).Color(th.textDim).Width(42.f));
			for (int sz : {2, 4, 8})
				sizeRow.Child(ui::Button(std::to_string(sz)).Class(s.tabSize == sz ? "primary" : "small").OnClick([sp, sz] {
					sp->tabSize = sz;
					++sp->shellRevision;
				}));
			ui::WidgetBuilder col = ui::Column().Gap(5.f).Children({
				ui::Label(ui::Tr("studio.tabcfg.title")).Bold().FontSize(13.f),
				std::move(typeRow),
				std::move(sizeRow),
			});
			pop.Child(std::move(col));
			root.Child(std::move(pop));
		}
		return root;
	};

	if (u.MousePressed(sdl3::MouseButton::Left))
		s.models->SetFocused(false);
	s.deferredJobs.clear();
	const bool shellRebuilt = s.shellUi->Rebuild(shellKey, buildShell);
	s.shellBuiltKey = shellKey;
	if (s.newModOpen && s.newModFocus) {
		(void)s.shellUi->Focus("newmod.id");
		s.newModFocus = false;
	}
	// Mise à jour ciblée du panneau de droite quand ses données changent (sans reconstruire la coquille).
	if (!shellRebuilt && s.rightDirty)
		(void)s.shellUi->Patch("panel.world", buildRightPanel());
	if (!shellRebuilt && s.consoleDirty)
		(void)s.shellUi->Patch("panel.console", buildConsolePanel());
	if (!shellRebuilt && s.texturesDirty)
		(void)s.shellUi->Patch("panel.texture", buildTexturesPanel());
	if (!shellRebuilt && s.editorDirty)
		(void)s.shellUi->Patch("panel.script", buildEditorPanel());
	s.rightDirty = false;
	s.consoleDirty = false;
	s.texturesDirty = false;
	s.editorDirty = false;
	if (game)
		if (ui::Widget w = s.shellUi->Find("world.time"); w)
			w.SetValue(game->TimeOfDay());
	s.shellUi->Present(dt);

	// Sous-panneaux retenus présentés dans les zones réservées (World, Blocs…) et panneaux
	// retenus à Ui dédié (Mods, Outliner, Propriétés, Performances). Suspendus pendant un
	// dialogue/popup pour ne jamais passer au-dessus de l'overlay.
	if (!s.newModOpen && !s.tabConfigOpen)
		for (const auto &job : s.deferredJobs)
			job();

	// Séparateurs du dock : applique les ratios déplacés par l'utilisateur aux tailles de régions.
	auto readSplit = [&](std::string_view id, float &last, auto apply) {
		if (ui::Widget w = s.shellUi->Find(id); w && std::fabs(w->value - last) > 1e-4f) {
			last = w->value;
			apply(w->value);
		}
	};
	readSplit("dock.splitBottom", s.lastSplitBottom, [&](float r) {
		if (s.dock.Visible(Side::Bottom))
			s.dock.SetSize(Side::Bottom, std::clamp(dockArea.h * (1.f - r) - 4.f, 120.f, dockArea.h - 120.f));
	});
	readSplit("dock.splitLeft", s.lastSplitLeft, [&](float r) {
		if (s.dock.Visible(Side::Left))
			s.dock.SetSize(Side::Left, std::clamp(W * r, 120.f, W - 240.f));
	});
	readSplit("dock.splitRight", s.lastSplitRight, [&](float r) {
		if (s.dock.Visible(Side::Right)) {
			const float rem = std::max(120.f, W - (s.dock.Visible(Side::Left) ? s.dock.Size(Side::Left) : 24.f) - 16.f);
			s.dock.SetSize(Side::Right, std::clamp(rem * (1.f - r), 120.f, rem - 120.f));
		}
	});
	if (s.tabConfigOpen)
		if (ui::Widget w = s.shellUi->Find("tabcfg"); w && w->hidden)
			s.tabConfigOpen = false;
	if (std::string st = s.content->TakeStatus(); !st.empty())
		s.status = std::move(st);
	if (auto file = s.content->TakeOpenFile())
		s.pendingDefinition = std::move(file);
	if (std::string st = s.models->TakeStatus(); !st.empty())
		s.status = std::move(st);
	if (s.models->TakeTexturesChanged()) {
		s.texturePreviews.clear(); // aperçus 16×16 à refaire (texture repeinte, rechargée à chaud)
		s.texturesDirty = true;
	}
	u.DrawNotifications(dt, 54);
	u.End();
	c.End();
	if (!s.screenshot.empty() && --s.screenshotDelay <= 0) {
		if (auto pixels = s.renderer.ReadPixels())
			(void)sdl3::ImgSavePng(pixels.Value(), String(s.screenshot));
		s.screenshot.clear();
	}
	s.renderer.Present();
	
}

} // namespace voxelia
