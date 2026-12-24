#pragma once
// Voxelia Studio — panneaux de la phase 1 (architecture unifiée moteur + studio) :
// espaces de travail (dispositions du dock), World Outliner (entités vivantes de l'ECS),
// propriétés d'entité modifiables à la volée, gestionnaire de mods.
//
// Le Studio n'a aucune copie du monde : ces panneaux lisent et écrivent directement les
// composants de la partie en cours, sur le thread principal, entre deux mises à jour.
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>
#include <jobs/jobs.hpp>
#include <ui/dock.hpp>
#include <ui/retained.hpp>
#include <ui/ui.hpp>
#include <voxel/inspect.hpp>

#include "voxelia/app/app.hpp"

namespace voxelia::studio {

// ── Panneaux et espaces de travail ─────────────────────────────────────────

/// Interface retenue d'un panneau du Studio : factory builder + feuille CSS de Voxelia + i18n,
/// entrées filtrées sur la fenêtre du Studio. Chaque panneau est reconstruit (`ui::Ui::Rebuild`)
/// quand ses données changent ; défilement, saisie et glissés en cours sont conservés.
[[nodiscard]] std::unique_ptr<ui::Ui> MakePanelUi(sdl3::Canvas &canvas, sdl3::EventsManager &events, ui::Context &immediate, sdl3::WindowID window);

/// Tous les panneaux que le dock peut accueillir ; chacun s'affiche dans n'importe
/// quelle région (les onglets se déplacent d'une région à l'autre par glisser-déposer).
[[nodiscard]] const std::vector<ui::DockTab> &PanelCatalog();

/// Espace de travail du Studio (structure commune : `ui::DockWorkspace`).
using Workspace = ui::DockWorkspace;

[[nodiscard]] std::vector<Workspace> DefaultWorkspaces();
/// Dispositions enregistrées (JSON) ; les espaces et panneaux inconnus sont ignorés.
bool LoadWorkspaces(const fs::path &file, std::vector<Workspace> &workspaces, std::string &active);
bool SaveWorkspaces(const fs::path &file, const std::vector<Workspace> &workspaces, std::string_view active);

// ── World Outliner ─────────────────────────────────────────────────────────

struct OutlinerEvent {
	ecs::Entity entity;
	bool focus = false; // double-clic : cadrer l'entité dans la vue 3D
};

struct OutlinerState {
	std::string text;
	int category = 0; // 0 : toutes, sinon EntityCategory + 1
	int distance = 0; // index dans les distances proposées (0 : sans limite)
	std::shared_ptr<const voxel::OutlinerResult> rows = std::make_shared<voxel::OutlinerResult>(); // dernier relevé (partagé avec le tableau)
	uint64_t version = 0;		// relevés effectués (clé de reconstruction)
	uint64_t nextRefresh = 0; // rafraîchissement à 5 Hz (et à chaque changement de filtre)
	std::optional<OutlinerEvent> pending; // clic / double-clic reçu pendant l'affichage
};

/// Tableau virtualisé et triable des entités vivantes (type, catégorie, distance), filtres
/// et compteurs par catégorie. Retourne l'entité cliquée (sélection) ou double-cliquée (cadrage).
std::optional<OutlinerEvent> PresentOutliner(ui::Ui &ui, const sdl3::FRect &r, OutlinerState &st, Game &game, ecs::Entity selected,
											 const math::FVector3 &from, uint64_t now, float dt);

// ── Propriétés de l'entité sélectionnée ────────────────────────────────────

struct PropertiesActions {
	bool focus = false;		// cadrer dans la vue 3D
	bool toggleFollow = false; // suivre / ne plus suivre avec la caméra
	bool despawned = false;	// entité supprimée du monde
};

/// État de l'inspecteur entre deux images (actions demandées, nouveau joint en préparation).
struct PropertiesState {
	PropertiesActions pending;
	int newJointTarget = 0, newJointType = 0;
	uint64_t frame = 0; // clé de reconstruction : les valeurs vivantes changent à chaque image
};

/// Inspecteur : une carte par composant présent, valeurs modifiables à la volée (position,
/// orientation, vitesse, boîte de collision, gravité, santé, lumière, son, masse, joints…).
PropertiesActions PresentProperties(ui::Ui &ui, const sdl3::FRect &r, PropertiesState &st, Game &game, ecs::Entity e, bool following,
									const std::vector<std::string> &sounds, float dt);

// ── Performances (phase 4) ─────────────────────────────────────────────────

/// Historique des mesures (échantillonnées 10 fois par seconde).
struct PerfState {
	std::vector<std::pair<std::string, std::deque<float>>> series;
	uint64_t next = 0;
	uint64_t samples = 0; // échantillons pris (clé de reconstruction du panneau)
	float frameMs = 0;
	bool paused = false;
};

/// Métriques en temps réel : tuiles (images/s, image, tick, entités, chunks, appels de dessin),
/// courbes par mesure (dont chaque système ECS), mécanique, rechargements à chaud.
void PresentPerformance(ui::Ui &ui, const sdl3::FRect &r, PerfState &st, App &app, Game *game, float dt);

// ── Mécanismes (phase 3) ───────────────────────────────────────────────────

/// Éditeur nodal des mécanismes : entités en nœuds, joints en liens (glisser d'une sortie
/// vers une entité pour créer un joint), réglages du lien sélectionné, démonstrations.
struct MechanismState {
	std::vector<std::pair<uint64_t, math::FVector2>> nodes; // Uid → position dans le graphe
	float panX = 0, panY = 0;
	uint64_t dragNode = 0;
	math::FVector2 dragOffset{};
	uint64_t linkFrom = 0; // sortie en cours de glissement
	uint64_t selOwner = 0;
	int selJoint = -1;
	bool panning = false;
	float lastX = 0, lastY = 0;
};

struct MechanismEvent {
	ecs::Entity select; // entité à sélectionner (clic sur un nœud)
	bool focus = false;
};

std::optional<MechanismEvent> DrawMechanisms(ui::Context &u, const sdl3::FRect &r, MechanismState &st, Game &game, ecs::Entity selected);

/// Démonstration : cabine d'ascenseur sur poulie avec contrepoids, porte coulissante,
/// lumière et son ; posée devant `origin`. Retourne la cabine.
ecs::Entity BuildDemoElevator(Game &game, const math::FVector3 &origin, const std::vector<std::string> &sounds);
/// Démonstration : porte sur charnière (moteur) devant `origin`.
ecs::Entity BuildDemoDoor(Game &game, const math::FVector3 &origin);

// ── Gestionnaire de mods ───────────────────────────────────────────────────

using OpenFileFn = std::function<void(const fs::path &, const std::string &)>;

/// Contenu du dossier des mods, relevé en arrière-plan.
struct ModsSnapshot {
	uint64_t signature = 0;			// chemins, tailles et dates des fichiers du dossier
	std::vector<voxel::ModInfo> mods; // mods découverts (mod.json lus sur le thread de fond)
};

/// Surveillance du dossier des mods sur un thread de fond (`jobs::ThreadPool`) : parcours
/// des fichiers et lecture des `mod.json` hors du thread de l'interface. Un mod ajouté,
/// retiré ou modifié produit un nouvel instantané, qui met à jour l'interface.
class ModWatcher {
public:
	/// Lance au plus un balayage toutes les `periodMs` ; vrai quand un instantané différent
	/// du précédent vient d'arriver (`Latest`).
	bool Update(jobs::ThreadPool &pool, const fs::path &dir, const std::set<std::string> &disabled, uint64_t now, uint64_t periodMs = 1000);
	[[nodiscard]] const ModsSnapshot *Latest() const noexcept { return m_version ? &m_latest : nullptr; }
	/// Nombre d'instantanés différents reçus (clé de reconstruction des panneaux).
	[[nodiscard]] uint64_t Version() const noexcept { return m_version; }
	/// Attend la fin d'un balayage en cours (fermeture du Studio).
	void Wait() const { m_scan.Wait(); }

private:
	struct Scan {
		ModsSnapshot snapshot;
		bool unchanged = false; // même signature que l'instantané connu : rien à relire
	};
	jobs::AsyncValue<Scan> m_scan;
	ModsSnapshot m_latest;
	uint64_t m_next = 0, m_version = 0;
};

/// Reporte un instantané dans le contenu du jeu : hors partie, la liste des mods est mise à
/// jour et le contenu sera rechargé au prochain monde ; en partie, le contenu reste figé.
/// Retourne un message d'état (vide si rien n'a changé).
std::string ApplyModsSnapshot(App &app, const ModsSnapshot &snapshot);

/// Panneau « Mods » retenu : statistiques, rechargement à chaud, une carte par mod (activation,
/// description, contenu, dépendances, fichiers à ouvrir dans l'éditeur). Reconstruit quand la
/// surveillance du dossier, l'activation ou l'état du contenu changent.
/// Fichier demandé par un bouton du panneau (ouvert ensuite dans l'éditeur par le Studio : les
/// rappels du panneau survivent à l'image, ils ne capturent donc que des données durables).
struct ModFileRequest {
	fs::path file;
	std::string mod;
};
struct ModsPanelState {
	std::optional<ModFileRequest> request;
	bool createMod = false; // demande d'ouverture du dialogue « Nouveau mod »
};
std::optional<ModFileRequest> PresentMods(ui::Ui &ui, const sdl3::FRect &r, ModsPanelState &st, App &app, const ModWatcher &watcher, float dt);

// ── Création d'un mod de départ ────────────────────────────────────────────
/// Identifiant de mod valide : minuscules, chiffres, « _ » ou « - », hors « core ».
[[nodiscard]] bool ValidModId(std::string_view id) noexcept;
/// Crée dans `modsDir/<id>` un mod fonctionnel prêt à être édité : `mod.json`, `config.json`,
/// bloc avec texture procédurale (`blocks/starter_block.json`, `textures/assets.json`),
/// recette et script d'exemple (`init.script`). Échoue si l'identifiant est invalide ou si
/// le dossier existe déjà.
[[nodiscard]] Result<fs::path, std::string> CreateStarterMod(const fs::path &modsDir, std::string_view id, std::string_view name,
															 std::string_view description, std::string_view author = {}, std::string_view version = "0.1.0");
/// Panneau « Monde » retenu (heure + actions), présenté dans le dock.
[[nodiscard]] ui::WidgetBuilder BuildWorldPanel(App &app);
/// Synchronise le curseur d'heure du panneau « Monde ».
void SyncWorldPanel(ui::Ui &ui, Game *game);

} // namespace voxelia::studio
