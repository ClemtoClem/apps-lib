#pragma once
/**
 * @file studio.hpp
 * @brief Personnage en cours d'édition : brouillon, historique, garde-robe, fichiers et dossier de travail.
 *        L'interface est dans le Studio (`studio/avatar_workshop.hpp`) ; l'inspecteur du corps, dans
 *        `studio_panels.cpp`.
 *
 * Tout ce que fait l'interface modifie `draft`. L'annulation n'a rien à demander aux panneaux :
 * `Update` compare l'empreinte du brouillon à la dernière version stable et range celle-ci quand
 * le geste est fini, qu'il vienne d'un curseur, d'une couleur, d'une pièce ou de la sculpture.
 * Les actions qui changent la forme des données (ajout, suppression, chargement) passent par
 * `Do` : elles s'exécutent avant la reconstruction de l'interface, dont les widgets pointent dans
 * le brouillon.
 */
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jobs/jobs.hpp>
#include <ui/builder.hpp>

#include "voxelia/avatar/appearance.hpp"
#include "voxelia/avatar/bundle.hpp"
#include "voxelia/avatar/library.hpp"
#include "voxelia/avatar/preview.hpp"

namespace ui {
class Context;
}

namespace voxelia {

class App;

namespace avatar {

enum class StudioCategory : uint8_t { Morphology, Face, Outfit, Colors, Voxels, Wardrobe, Count };
/// Onglets de « Morphologie » et de « Visage et expressions », dans l'ordre des menus.
enum class MorphologyMenu : uint8_t { Species, Body, Chest, Lower, Wings, Tail, Appendices, Shapes, Count };
enum class FaceMenu : uint8_t { Head, Eyes, Features, Ears, Horns, Hair, Expressions, Count };
enum class VoxelTool : uint8_t { Pencil, Eraser, Fill, Line, Sphere, Cylinder, Extrude, Count };
enum class FileTask : uint8_t { None, ImportLook, ExportJson, ExportPng, ImportVoxels, ExportVoxels, ImportBundle, ExportBundle, ImportImage, ImportSound, ImportMesh, ExportMesh };

struct ExpressionTriggers {
	float damage = 0.f, emote = 0.f, jump = 0.f, fall = 0.f, attack = 0.f, cold = 0.f, rain = 0.f, heal = 0.f;
	float forcedBlink = 0.f, micro = 0.f;
	float manualTime = 0.f; // l'expression forcée s'arrête d'elle-même (0 : elle reste)
	bool dead = false, inventoryFull = false, sprinting = false, manualOverride = false;
	Expression manual = Expression::Neutral;
	MicroExpression microKind = MicroExpression::None;
};

/// Pièce que le joueur a rangée dans « Mes modèles ».
struct OwnPiece {
	std::string id, label;
	PieceGroup group = PieceGroup::Torso;
	uint64_t meshHash = 0;
	std::string source;
	std::function<std::string(Appearance &)> add; ///< identifiant de la pièce ajoutée, vide si une limite est atteinte
};

class AvatarStudio {
public:
	explicit AvatarStudio(App &app);

	/// La fenêtre du Studio affiche le personnage : ses entrées et ses notifications servent à l'édition.
	void Attach(App &app, ui::Context &view);
	void Detach(); ///< la fenêtre se ferme : textures rendues
	[[nodiscard]] ui::Context &Ui(App &app) const;
	/// Recharge l'apparence appliquée dans le brouillon, avec ce qui a changé dans son dossier de travail.
	void Open(App &app);
	/// Revient à l'apparence appliquée.
	void Cancel(App &app);
	[[nodiscard]] bool Dirty() const { return m_seenHash != m_appliedHash; }
	/// Dossier de travail (images, sons, maillages et animations en fichiers ordinaires).
	[[nodiscard]] const std::filesystem::path &Folder() const noexcept { return m_folder; }
	/// Écrit tout de suite le brouillon dans son dossier ; faux si c'est impossible.
	bool SyncFolder();
	/// Valide et applique l'apparence au joueur ; faux si la validation échoue.
	bool Apply(App &app);
	/// Actions en attente, horloges, historique : une fois par image, avant l'interface.
	void Update(App &app, float dt);

	/// Diffère une modification jusqu'à la prochaine image.
	void Do(std::function<void()> action) { m_actions.push_back(std::move(action)); }
	void Undo();
	void Redo();
	void Touch() { ++m_revision; }
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }
	[[nodiscard]] bool CanUndo() const noexcept { return !m_undo.empty(); }
	[[nodiscard]] bool CanRedo() const noexcept { return !m_redo.empty(); }
	[[nodiscard]] ExpressionState CurrentExpression() const;
	/// Contrôle du brouillon, refait seulement quand il change.
	[[nodiscard]] const Validation &CurrentValidation();
	/// Cadre la partie du corps que règle le panneau ouvert.
	void FocusCamera();
	void Randomize(uint64_t seed, std::string_view theme);
	void SaveLibraryFile(App &app) const; // tenues et favoris (sans écraser l'apparence active)
	void SetStatus(std::string text) { statusMessage = std::move(text), Touch(); }
	[[nodiscard]] CustomVoxelLayer *ActiveVoxelLayer();
	void AddVoxelLayer();
	/// Lance un import ou un export sur `path` ; vide : ouvre la boîte de dialogue du système.
	void RunFile(FileTask task, std::string path);
	/// Remplace le brouillon par une apparence venue d'ailleurs, si elle tient dans les budgets.
	bool Import(std::optional<Appearance> look);
	[[nodiscard]] std::span<const uint8_t> SkinPixels(App &app);
	/// Skin de l'apparence appliquée (menu principal).
	[[nodiscard]] std::span<const uint8_t> AppliedSkin(App &app);
	/// Rang de la pièce visée par `ImportMesh` (son maillage est remplacé) et `ExportMesh` ; −1 : nouvelle pièce.
	int filePiece = -1;
	[[nodiscard]] int &Tab() { return tabs[size_t(category)]; }
	void Select(StudioCategory c, int tab = -1);

	Appearance draft;
	Appearance applied;
	Library library;

	// Navigation & aperçu
	StudioCategory category = StudioCategory::Morphology;
	std::array<int, size_t(StudioCategory::Count)> tabs{};
	PreviewPose pose = PreviewPose::Idle;
	StudioLight light = StudioLight::Neutral;
	bool gridBackground = true;
	bool gameplayPreview = false;
	PreviewCamera camera;
	AvatarPreview preview, menuPreview; // Studio ; menu principal
	ThumbnailCache thumbnails;
	float animTime = 0.f;
	bool dragging = false;
	float panelWidth = 460.f; // largeur du panneau « Personnage » : nombre de colonnes de ses grilles
	bool hold = false; // un geste sans bouton est en cours : il ne fera qu'une étape de l'historique
	float dragX = 0.f, dragY = 0.f, spin = 0.f;
	float lookX = 0.f, lookY = 0.f; // pointeur dans la vue : le regard le suit
	// Galerie de skins de base
	bool skinPickerOpen = false;
	int skinPage = 0;
	std::string skinQuery;
	std::string selectedSkin;

	// Inspecteur
	std::string search;
	int slotFilter = -1;
	int paletteRole = 0;
	std::string openColor; // couleur dont le sélecteur est déplié
	std::string hexEdit;
	std::string selectedLayerId;
	int selectedShape = 0, selectedAppendix = 0;
	std::map<std::string, int> selectedOrnament; // par liste d'accessoires
	std::string selectedPiece;					 // pièce de la bibliothèque réglée dans le menu ouvert
	std::vector<OwnPiece> ownPieces;			 // « Mes modèles », tenus à jour par l'atelier
	std::function<void(const std::string &)> editPiece; // ouvre une pièce dans la vue 3D
	ExpressionTriggers trig;

	// Sculpteur voxel
	VoxelTool voxelTool = VoxelTool::Pencil;
	int voxelAxis = 1;
	int voxelSlice = kVoxelDim / 2;
	int activeCustomLayer = 0;
	sdl3::Color voxelColor{0, 229, 255, 255};
	int voxelMaterial = 0;
	int voxelRadius = 1;
	int importSize = 16;
	bool voxelMirrorX = false, voxelMirrorY = false, voxelMirrorZ = false;
	bool voxelHideBody = false;
	bool showVoxelGrid = true;
	struct Stroke {
		bool active = false, view3d = false;
		std::array<int, 3> first{}, last{}; // case (3D) ou (u, v, tranche)
		std::vector<std::array<int, 3>> placed; // posées pendant ce geste : elles ne s'empilent pas
	} stroke;
	std::optional<std::array<int, 3>> cursor;
	std::string voxelPath;

	// Garde-robe & partage
	std::string outfitName;
	int randomTheme = 0;
	std::string randomSeedText;
	std::string shareText;
	std::string filePath;
	std::string statusMessage;

private:
	void FinishFile(App &app, FileTask task, const std::string &path);
	void FollowFolder(App &app, float dt, bool busy);

	std::vector<std::function<void()>> m_actions;
	std::vector<Appearance> m_undo, m_redo;
	Appearance m_stable; // dernière version rangée dans l'historique
	uint64_t m_stableHash = 0, m_seenHash = 0;
	Validation m_validation;
	uint64_t m_validationHash = 0;
	uint64_t m_revision = 1;
	bool m_refresh = false; // à redessiner dès que la souris est relâchée
	struct SkinImage {
		std::string id;
		std::vector<uint8_t> pixels;
		[[nodiscard]] std::span<const uint8_t> Get(App &app, const std::string &wanted);
	};
	SkinImage m_skin, m_appliedSkin;
	/// Réponse de la boîte de dialogue : elle peut arriver d'un autre thread, après la fermeture.
	struct Pending {
		std::mutex mutex;
		FileTask task = FileTask::None;
		std::string path;
	};
	std::shared_ptr<Pending> m_pending = std::make_shared<Pending>();

	ui::Context *m_view = nullptr;
	uint64_t m_appliedHash = 0;
	/// Dernier état commun au brouillon et au dossier.
	struct Synced {
		BundleHashes files;
		uint64_t look = 0, stamp = 0;
		bool ok = false;
	};
	std::filesystem::path m_folder, m_folders;
	Synced m_synced;
	jobs::AsyncValue<Synced> m_writing;
	std::vector<std::string> m_unreadable; // laissés tels quels
	float m_idle = 0.f, m_check = 0.f;
	uint64_t m_lastStamp = 0;
};

/// Inspecteur du corps, du visage, des vêtements du catalogue, des couleurs et des voxels (ou la galerie de skins).
[[nodiscard]] ui::WidgetBuilder BuildAvatarInspector(App &app, float width);
/// Sculpture de voxels dans la vue 3D : clic gauche, l'outil ; clic du milieu, la pipette.
void SculptVoxels(AvatarStudio &studio, ui::Context &view, bool hovered);
/// Thèmes de l'aléatoire, dans l'ordre du menu.
inline constexpr std::array<const char *, 7> kRandomThemes = {"random", "hybrid", "cyber", "medieval", "pastel", "mono", "creature"};
/// Nom affiché d'une tenue : traduit pour les tenues fournies, tel quel pour celles du joueur.
[[nodiscard]] std::string OutfitLabel(const std::string &name);

} // namespace avatar
} // namespace voxelia
