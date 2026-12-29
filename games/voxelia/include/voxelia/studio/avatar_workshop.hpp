#pragma once
/**
 * @file avatar_workshop.hpp
 * @brief Voxelia Studio — atelier du personnage : modelage, sculpture, peinture, pose et animation de chaque
 *        partie du corps, vêtement et accessoire, autour du même document (`avatar::AvatarStudio`).
 *
 * L'image vient d'un modèle cuit en arrière-plan (`Baked`) : un geste modifie le brouillon tout de suite, les
 * repères de l'atelier suivent à la même image et le rendu les rattrape. Les coordonnées « repos » sont celles
 * de `BodyShape` ; « vue » celles de l'aperçu, posées et à l'échelle du personnage.
 *
 *  - `avatar_workshop.cpp` : état, cuisson, gestes et opérations ;
 *  - `avatar_workshop_view.cpp` : vue 3D, poignées, pinceaux, raccourcis ;
 *  - `avatar_workshop_panels.cpp` : bibliothèque, contenu, propriétés, animation.
 */
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jobs/jobs.hpp>
#include <physics/surface.hpp>
#include <ui/form.hpp>
#include <ui/ui.hpp>

#include "voxelia/avatar/library.hpp"
#include "voxelia/avatar/studio.hpp"
#include "voxelia/studio/avatar_tools.hpp"
#include "voxelia/studio/parameters.hpp"

namespace voxelia::studio {

enum class AvatarMode : uint8_t { View, Object, Mesh, Sculpt, Paint, Pose, Count };
enum class HandleKind : uint8_t { Move, Rotate, Scale, Count };
enum class LibraryTab : uint8_t { Pieces, Catalog, Shapes, Clips, Bodies, Mine, Count };
enum class PaintTool : uint8_t { Brush, Eraser, Fill, Picker, Count };

/// Nom affiché d'une pièce : celui du joueur, sinon celui du modèle dont elle vient.
[[nodiscard]] std::string PieceLabel(const avatar::MeshPiece &piece);
[[nodiscard]] std::string PieceTemplateLabel(std::string_view id);
/// Clé i18n d'une partie animée (`voxel::AvatarPart`).
[[nodiscard]] const char *PartKey(int part) noexcept;

class AvatarWorkshop {
public:
	AvatarWorkshop(App &app, ui::Context &view);
	~AvatarWorkshop();
	AvatarWorkshop(const AvatarWorkshop &) = delete;
	AvatarWorkshop &operator=(const AvatarWorkshop &) = delete;

	/// À chaque image, avant les panneaux. Le personnage n'est ouvert qu'à la première apparition d'un panneau.
	void Update(float dt, bool visible, bool keyboardBusy);
	[[nodiscard]] bool Opened() const noexcept { return m_open; }
	[[nodiscard]] avatar::AvatarStudio &Doc() const noexcept;
	[[nodiscard]] std::string TakeStatus() { return std::exchange(m_status, {}); }
	[[nodiscard]] std::string Where() const;

	// ── Panneaux ──
	void Library(ui::Form &f);
	void Parts(ui::Form &f);
	void View(ui::Form &f);
	void Properties(ui::Form &f);
	void Timeline(ui::Form &f);

	/// Ouvre une image du personnage dans le panneau « Peinture » (fourni par la coquille).
	std::function<void(const std::filesystem::path &, const std::string &)> paintImage;
	/// Met en avant le panneau de la pièce choisie, s'il est ouvert.
	std::function<void()> revealPiece;

private:
	/// Personnage prêt à montrer, calculé hors du thread de l'interface.
	struct Baked {
		uint64_t key = 0;
		avatar::Appearance look;
		std::shared_ptr<const avatar::AvatarModel> model;
		std::shared_ptr<const avatar::BodyShape> body;
		std::vector<physics::Surface> surfaces; // une par pièce placée
		std::vector<avatar::PieceOverlap> overlaps;
		math::FAABB bounds{};
	};
	/// Maillage en cours d'édition, au repos : ce que visent la souris et les pinceaux.
	struct EditShape {
		uint64_t key = 0;
		std::vector<FVector3> points;
		physics::Surface surface;
		std::vector<uint32_t> owners;
		std::vector<polymesh::Edge> edges;
		std::vector<std::array<uint32_t, 2>> sides; // faces de chaque arête
	};
	struct Handles {
		bool on = false;
		FVector3 center{}; // vue
		std::array<FVector3, 3> axes{FVector3{1, 0, 0}, FVector3{0, 1, 0}, FVector3{0, 0, 1}};
		std::array<bool, 3> use{true, true, true};
	};
	/// Déplacement, rotation ou échelle en cours, à la poignée ou au clavier (G, R, S).
	struct Gesture {
		bool on = false, modal = false, magnet = false;
		HandleKind kind = HandleKind::Move;
		int axis = -1;
		float mx = 0.f, my = 0.f;
		Handles handles;
		avatar::MeshPiece start, cancel;
		avatar::PieceFrame frame;
		std::vector<polymesh::Index> points, twins;
		std::array<float, 3> angles{}, shift{}; // pose
		std::string typed;
		float amount = 0.f;
	};
	struct Hit {
		int piece = -1;		// rang dans `Appearance::pieces` ; −1 : le corps
		bool body = false;
		avatar::BodyAnchor anchor = avatar::BodyAnchor::Torso;
		FVector3 at{}, normal{}; // repos
		float distance = 1e9f;
		size_t placed = 0;
		uint32_t triangle = 0;
	};
	struct Item {
		std::string id, label;
		avatar::ThumbnailCache::Request thumb;
		std::function<void()> use, remove;
	};

	// ── État et opérations (avatar_workshop.cpp) ──
	void Bake(float dt);
	[[nodiscard]] const Baked *Now() const noexcept;
	[[nodiscard]] avatar::MeshPiece *Selected();
	[[nodiscard]] int SelectedIndex() const;
	void Select(const std::string &pieceId);
	void Reveal() const {
		if (revealPiece)
			revealPiece();
	}
	void SetMode(AvatarMode mode);
	void Do(std::function<void()> action);
	void Say(std::string_view key);
	/// Ajoute la pièce et la sélectionne ; faux si le personnage est plein.
	bool Add(std::optional<avatar::MeshPiece> piece);
	void AddTo(const Hit *where, std::optional<avatar::MeshPiece> piece);
	void MakeEditable(avatar::BodyAnchor part);
	void Duplicate();
	void Remove(const std::string &pieceId);
	void FreeSelected();
	void SnapSelected();
	/// À appeler avant de modifier les sommets : ils prennent la place où on les voit.
	bool BeginEdit();
	void FinishEdit(polymesh::Mesh mesh);
	void Apply(MeshTool tool, float amount = 0.f);
	void ExtrudeAndMove();
	[[nodiscard]] const EditShape &Shape();
	[[nodiscard]] Handles HandlesNow();
	void StartGesture(HandleKind kind, int axis, float mx, float my, bool modal);
	void UpdateGesture(ui::Context &u);
	void EndGesture(bool keep);
	void ApplyGesture(const FVector3 &move, float angle, const FVector3 &scale, const Hit *surface);
	[[nodiscard]] FVector3 ToView(const FVector3 &rest) const;
	[[nodiscard]] FVector3 ToRest(const FVector3 &view, bool direction = false) const;
	[[nodiscard]] FVector3 HingeAt(size_t bone) const; // milieu du coude ou du genou d'un os, posture affichée
	[[nodiscard]] math::FRay RestRay(float mx, float my) const;
	[[nodiscard]] std::optional<Hit> Pick(const math::FRay &ray, int except = -1) const;
	void SaveSelectedTemplate();

	// Animation
	[[nodiscard]] avatar::AvatarClip *Clip();
	[[nodiscard]] voxel::AvatarPose PoseNow();
	[[nodiscard]] voxel::AvatarPose BasePose() const;
	void SetPart(int part, const std::array<float, 3> *angles, const std::array<float, 3> *shift);
	void AddClip(std::optional<avatar::AvatarClip> clip);
	void PlaySound(const std::string &name);
	void Play(float dt);

	// ── Vue (avatar_workshop_view.cpp) ──
	void DrawView(ui::Context &u);
	void Navigate(ui::Context &u, const ui::Context::Interaction &it, const sdl3::FRect &area);
	void Shortcuts(ui::Context &u, const sdl3::FRect &area);
	void ObjectInput(ui::Context &u, bool hovered);
	void MeshInput(ui::Context &u, bool hovered);
	void SculptInput(ui::Context &u, bool hovered);
	void PaintInput(ui::Context &u, bool hovered);
	void PoseInput(ui::Context &u, bool hovered);
	void DrawOverlays(ui::Context &u, const sdl3::FRect &area);
	void DrawMesh(ui::Context &u);
	void DrawOverlaps(ui::Context &u);
	void DrawHandles(ui::Context &u);
	void DrawLimits(ui::Context &u);
	void DrawBrush(ui::Context &u);
	void DrawJoints(ui::Context &u);
	[[nodiscard]] int HandleAt(float mx, float my);
	[[nodiscard]] float HandleSize(const Handles &h) const; // en blocs, pour une taille constante à l'écran
	void SelectInBox(float x0, float y0, float x1, float y1, bool add);
	void SelectAt(float mx, float my, bool add, bool loop);

	// ── Panneaux (avatar_workshop_panels.cpp) ──
	[[nodiscard]] std::vector<Item> LibraryItems();
	void MeshBar(ui::Form &f);
	void Materials(ui::Form &f, avatar::MeshPiece &p);
	void DrawTracks(ui::Context &u);
	[[nodiscard]] std::filesystem::path TemplateFolder() const;

	App &m_app;
	ui::Context &m_view;
	bool m_open = false, m_keyboardBusy = false;
	std::string m_status;
	float m_time = 0.f;

	jobs::AsyncValue<std::shared_ptr<const Baked>> m_bake;
	uint64_t m_asked = 0;

	AvatarMode m_mode = AvatarMode::View;
	std::string m_piece;
	int m_bodyPart = -1; // partie du corps choisie sans être une pièce
	MeshSelection m_selection;
	EditShape m_shape;
	uint64_t m_placedHash = 0; // maillage dont les sommets sont déjà à leur place visible
	HandleKind m_handle = HandleKind::Move;
	Gesture m_gesture;
	int m_hotHandle = -1;
	bool m_magnet = true, m_local = false, m_symmetry = true, m_xray = false, m_showOverlaps = true, m_showLimits = false;
	bool m_navigating = false, m_panning = false, m_boxing = false;
	float m_lastX = 0.f, m_lastY = 0.f, m_boxX = 0.f, m_boxY = 0.f;
	std::optional<Hit> m_drop; // dernier point visé : un modèle s'y pose

	// Pinceaux
	polymesh::BrushKind m_brush = polymesh::BrushKind::Draw;
	float m_radius = parameters::brush::kSculptRadius.value, m_strength = parameters::brush::kSculptStrength.value;
	bool m_carve = false, m_stroke = false;
	std::optional<Hit> m_brushAt;
	FVector3 m_grab{};
	std::vector<polymesh::Index> m_grabbed;
	PaintTool m_paint = PaintTool::Brush;
	sdl3::Color m_color{226, 92, 72, 255};
	float m_paintRadius = parameters::brush::kPaintRadius.value;
	bool m_soft = false;
	uint16_t m_material = 0;
	UvMap m_uv;
	uint64_t m_uvKey = 0;

	// Animation
	std::string m_clip;
	float m_playhead = 0.f;
	bool m_playing = false;
	int m_part = 0; // piste de `ClipKey` : `AvatarPart`, tout le corps, coudes et genoux
	int m_key = -1, m_dragKey = -1, m_dragCue = -1;

	// Bibliothèque
	LibraryTab m_tab = LibraryTab::Pieces;
	int m_group = -1;
	std::string m_search;
	std::vector<SavedTemplate> m_saved;
	bool m_savedStale = true;
	uint64_t m_savedVersion = 0;
	void LoadSaved();
};

} // namespace voxelia::studio
