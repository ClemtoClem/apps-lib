#pragma once
/**
 * @file model.hpp
 * @brief Modèles 3D des plugins : représentation commune éditable, lecture et écriture de
 *        tous les formats rencontrés dans les fichiers JSON des plugins, animation à images
 *        clés et géométrie (quadrilatères texturés) pour l'affichage.
 *
 * Formats lus (cf. plugins `vanilla`, `backrooms`, `elevators`) :
 *
 * | Format    | Source                                                                  | Unités             |
 * |-----------|-------------------------------------------------------------------------|--------------------|
 * | `Cube`    | bloc plein (`shape: FULL_CUBE` ou absent)                               | bloc, centré       |
 * | `Cross`   | végétation (`shape: cross`) : deux plans en croix                        | bloc, centré       |
 * | `Nodebox` | `nodebox: [[x0,y0,z0,x1,y1,z1]…]`, `{fixed: […]}`, `{type|shape: FIXED}` | bloc, centré       |
 * | `Boxes`   | modèle `format: json`, `data.boxes` (même liste que nodebox)            | bloc, centré       |
 * | `Rig`     | modèle `format: rig` : parties (pivot, rotation), boîtes `from/size/uv`  | pixel (1/16), pieds |
 * | `Obj`     | Wavefront `.obj` (`v`, `vt`, `f`, groupes `o`/`g` → parties)             | fichier            |
 * | `B3d`     | Blitz3D binaire (`BB3D` : maillages, matières, os, poids et clés)        | fichier            |
 *
 * Les boîtes d'un rig utilisent le dépliage « box UV » (texture `textureSize`) ; celles
 * d'un nodebox prennent la région de la tuile 16×16 correspondant à leur position dans
 * le bloc (comme Minetest). Les clés inconnues sont conservées (`extra`, JSON compact)
 * pour que l'écriture ne perde rien.
 *
 * Animation : pistes de rotation (degrés, ajoutées à la rotation de repos) et de
 * position (unités du modèle) par partie, images clés interpolées linéairement.
 */
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>
#include <dataio/json.hpp>
#include <math/math.hpp>

#include "blocks.hpp"

namespace voxel {

enum class ModelFormat : uint8_t { Cube, Cross, Nodebox, Boxes, Rig, Obj, B3d };
[[nodiscard]] const char *ModelFormatLabel(ModelFormat format) noexcept; ///< « nodebox », « rig »…

/// Faces d'une boîte : +X, -X, +Y, -Y, +Z (avant), -Z (arrière).
enum class BoxFace : uint8_t { PosX, NegX, PosY, NegY, PosZ, NegZ };

/// Rectangle de texture (texels) d'une face ; u1 < u0 ou v1 < v0 : retournée.
struct UvRect {
	float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
	bool operator==(const UvRect &) const = default;
};
/// Image d'une face placée à la main (rig) : elle remplace celle du dépliage de la boîte.
struct FaceUv {
	UvRect rect;
	uint8_t turns = 0; // quarts de tour horaires de l'image sur la face
	bool operator==(const FaceUv &) const = default;
};

struct ModelBox {
	math::FVector3 from{};
	math::FVector3 size{1, 1, 1};
	math::FVector2 uv{};	// origine du dépliage « box UV » (texels), rig seulement
	float inflate = 0.f;	// agrandissement uniforme (couche de vêtement)
	bool mirror = false;	// dépliage miroir (membres gauches)
	bool visible = true;	// affichage dans l'éditeur (non enregistré)
	std::array<std::optional<FaceUv>, 6> faces{}; // ordre `BoxFace` ; vide : dépliage de la boîte
	std::string extra{};	// autres clés (JSON compact) : only64, uv64…
	BoxCuts cuts{};			// arêtes enlevées (boîte triangulaire) : blocs seulement
	[[nodiscard]] math::FVector3 To() const noexcept { return from + size; }
};

struct MeshVertex {
	math::FVector3 position;
	math::FVector2 uv; // 0..1, origine en haut à gauche
};

/// Mouvement procédural d'une partie (`walk`, `idle` : [axe, phase°, amplitude°]).
struct PartMotion {
	int axis = -1; // 0 x, 1 y, 2 z ; −1 : aucun
	float phase = 0.f;		 // avance ou retard (degrés)
	float amplitude = 0.f;	 // degrés (rotation) ou unités du modèle (déplacement)
	float rate = 2.5f;		 // vitesse du mouvement de repos (radians par seconde)
	bool offset = false;	 // déplacement (`walk_pos`, `idle_pos`) au lieu d'une rotation
};

/// Os qui portent un sommet (au plus quatre ; poids nul : place libre).
struct VertexSkin {
	std::array<uint16_t, 4> bones{};
	std::array<float, 4> weights{};
};

/// Os d'un maillage animé. Les clés donnent la transformation locale, qui remplace celle du repos.
struct Bone {
	struct Pose {
		math::FVector3 position{};
		math::FVector3 scale{1, 1, 1};
		math::FVector4 rotation{0, 0, 0, 1}; // quaternion x, y, z, w
		[[nodiscard]] math::FMatrix4 Matrix() const noexcept;
	};
	struct Key {
		float frame = 0.f;
		math::FVector4 value{};
	};
	std::string name;
	int parent = -1; // toujours avant l'os dans la liste
	Pose rest;
	std::vector<Key> positions, scales, rotations; // triées par image
	math::FMatrix4 fromRest{}; // repère du modèle au repos → repère de l'os

	[[nodiscard]] Pose At(float frame) const noexcept;
};

/// Squelette d'un maillage (`.b3d`), partagé entre les copies du modèle.
struct Skeleton {
	std::vector<Bone> bones;
	float frames = 0.f; // dernière image animée
	float fps = 30.f;	// cadence écrite dans le fichier
	/// Matrices qui mènent un sommet du repos à sa place à l'image `frame`.
	void Pose(float frame, std::vector<math::FMatrix4> &out) const;
	[[nodiscard]] int Find(std::string_view name) const noexcept;
};

/// Partie (groupe) : pivot et rotation de repos, boîtes et/ou maillage.
struct ModelPart {
	std::string name;
	math::FVector3 pivot{};
	math::FVector3 rotation{}; // degrés : X, puis Y, puis Z, autour du pivot
	std::vector<ModelBox> boxes;
	std::vector<MeshVertex> vertices;
	std::vector<uint32_t> indices; // triangles
	std::vector<VertexSkin> skin;  // un par sommet (vide : maillage rigide)
	int material = 0;			   // rang de l'image de cette partie
	bool visible = true;
	std::string extra; // walk, idle, look… (JSON compact)
	PartMotion walk, idle, walkPos, idlePos; // lus de `extra` (non enregistrés)
	bool look = false;	   // suit le regard (tête)
};

struct Keyframe {
	float time = 0.f;
	math::FVector3 value{};
};

struct AnimationTrack {
	std::string part;
	std::vector<Keyframe> rotation; // degrés, ajoutés à la rotation de repos
	std::vector<Keyframe> position; // unités du modèle, ajoutées à la position
};

struct Animation {
	std::string name;
	float length = 1.f;
	bool loop = true;
	std::vector<AnimationTrack> tracks;
	float from = -1.f, to = -1.f; // plage d'images du squelette (from < 0 : animation par pistes)
	AnimationTrack root{}; // piste racine facultative (rotation/position de tout le modèle, en degrés et unités)
	[[nodiscard]] AnimationTrack *Track(std::string_view part, bool create);
	[[nodiscard]] const AnimationTrack *Track(std::string_view part) const;
};

struct ModelBounds {
	math::FVector3 min{}, max{};
	[[nodiscard]] math::FVector3 Size() const noexcept { return max - min; }
	[[nodiscard]] math::FVector3 Center() const noexcept { return (min + max) * 0.5f; }
};

/// Mécanique générique d'un modèle : comportement réutilisable déclaré sur un rig
/// (`mechanic: {type, animation, toggle}`) et partagé par plusieurs objets.
/// Exemple : une porte générique a `type: "door"`, `animation: "ouvrir"` (rotation du
/// panneau autour de sa charnière) et `toggle: true` (aller-retour).
struct ModelMechanic {
	std::string type;	   // « door », « drawer », « switch »… (vide : aucune)
	std::string animation; // nom de l'animation jouée à l'activation
	bool toggle = true;	// bascule (aller-retour) ou simple déclenchement
	[[nodiscard]] bool Empty() const noexcept { return type.empty(); }
};

struct Model {
	std::string id;
	ModelFormat format = ModelFormat::Nodebox;
	float unitsPerBlock = 1.f; // rig : 16 (pixels)
	int textureWidth = 16, textureHeight = 16;
	bool boxUv = false; // dépliage « box UV » (rig) ; sinon projection par face (nodebox)
	std::vector<ModelPart> parts;
	std::vector<ModelBox> collision; // boîtes de collision d'un bloc (unités du modèle)
	std::vector<Animation> animations;
	std::optional<ModelMechanic> mechanic; // comportement réutilisable (rig)
	// Bloc qui bascule (porte, trappe, volet) : battants, durée, quarts de tour à l'arrivée.
	std::vector<BlockSwing> swing;
	float swingTime = 0.25f;
	int swingTurn = 0;
	std::shared_ptr<const Skeleton> skeleton; // maillage animé
	bool unitHeight = false; // ramené à une hauteur de 1 bloc (`MeshCreature`)

	/// Nombre d'images (matières) que le modèle emploie.
	[[nodiscard]] int Materials() const noexcept;
	[[nodiscard]] int FindPart(std::string_view name) const noexcept;
	/// Boîte englobante au repos (unités du modèle), parties visibles ou non.
	[[nodiscard]] ModelBounds Bounds() const noexcept;
	[[nodiscard]] size_t BoxCount() const noexcept;
	[[nodiscard]] size_t TriangleCount() const noexcept;
	/// Les boîtes s'éditent (les maillages .obj/.b3d se déplacent et tournent en bloc).
	[[nodiscard]] bool HasMeshes() const noexcept;
};

// ── Lecture ──────────────────────────────────────────────────────────────────

/// Liste `[[x0,y0,z0,x1,y1,z1]…]` (bornes dans n'importe quel ordre).
[[nodiscard]] std::vector<ModelBox> ParseBoxList(const dataio::NodePtr &list);
/// Nodebox d'un bloc : liste, `{fixed: […]}`, `{type|shape: "FIXED", fixed: […]}`.
[[nodiscard]] Result<Model, std::string> ParseNodebox(const dataio::NodePtr &nodebox);
[[nodiscard]] Model MakeCubeModel();
[[nodiscard]] Model MakeCrossModel();
/// Définition `{type: model, format: rig, textureSize, parts: […], animations?}`.
[[nodiscard]] Result<Model, std::string> ParseRig(const dataio::NodePtr &def);
/// Définition `{type: model, format: json, data: {boxes: […]}}`.
[[nodiscard]] Result<Model, std::string> ParseBoxesModel(const dataio::NodePtr &def);
[[nodiscard]] Result<Model, std::string> ParseObj(std::string_view text);
[[nodiscard]] Result<Model, std::string> ParseB3d(std::span<const uint8_t> bytes);
/// Collision d'un bloc (`physics.collision` : `FIXED` + `fixed`, ou `FROM_NODEBOX`).
[[nodiscard]] std::vector<ModelBox> ParseCollision(const dataio::NodePtr &blockDef, const Model &shape);
/// Morceau d'un assemblage : où poser un maillage et comment en nommer les parties.
struct ModelPiece {
	std::string name;			 // nom donné à ses parties (vide : ceux du fichier)
	math::FVector3 position{};	 // unités du modèle
	math::FVector3 rotation{};	 // degrés
	float scale = 1.f;
	std::vector<int> materials;	 // image de chaque matière du fichier (négatif : non affichée ; vide : à la suite)
	std::vector<std::pair<std::string, std::string>> bones{}; // os → partie détachée (vide : non affichée)
};
/// Ajoute un maillage au repos à `into`. Ce que porte un os cité devient une partie à part, qui tourne autour de lui.
void AddPiece(Model &into, const Model &mesh, const ModelPiece &piece);
/// Lit un morceau `{name, path, position, rotation, scale, materials, bones: {os: partie}}` (sans le fichier).
[[nodiscard]] ModelPiece ParsePiece(const dataio::NodePtr &json);
/// Boîte de toutes les parties de ce nom au repos (unités du modèle), boîtes et maillages.
[[nodiscard]] std::optional<ModelBounds> PartBounds(const Model &model, std::string_view part) noexcept;

/// Animations `[{name, length, loop, tracks: [{part, rotation: [[t,x,y,z]…], position}]}]`.
[[nodiscard]] std::vector<Animation> ParseAnimations(const dataio::NodePtr &list);

// ── Écriture ─────────────────────────────────────────────────────────────────

/// Boîtes visibles de toutes les parties (pivots/rotations ignorés : nodebox).
[[nodiscard]] dataio::NodePtr BoxListToJson(const Model &model);
[[nodiscard]] dataio::NodePtr BoxListToJson(std::span<const ModelBox> boxes);
/// Définition rig complète ; les clés de `original` (et de ses parties, par nom) non
/// gérées par l'éditeur sont conservées.
[[nodiscard]] dataio::NodePtr RigToJson(const Model &model, const dataio::NodePtr &original);
[[nodiscard]] dataio::NodePtr AnimationsToJson(std::span<const Animation> animations);
/// Wavefront : un groupe `o` par partie (boîtes triangulées, maillages tels quels).
[[nodiscard]] std::string ObjToText(const Model &model);
/// Convertit en rig (unités pixel, box UV) — pour animer un nodebox ou un maillage.
[[nodiscard]] Model ToRig(const Model &model);

// ── Animation ────────────────────────────────────────────────────────────────

/// Valeur d'une piste à `time` (interpolation linéaire ; avant la première clé : la
/// première ; boucle : `time` ramené dans [0, length)).
[[nodiscard]] math::FVector3 SampleKeys(std::span<const Keyframe> keys, float time) noexcept;
/// Insère ou remplace la clé à `time` (à 1e-3 près), triée par temps.
void SetKey(std::vector<Keyframe> &keys, float time, const math::FVector3 &value);
/// Supprime la clé à `time` ; vrai si elle existait.
bool RemoveKey(std::vector<Keyframe> &keys, float time) noexcept;

/// Décalages de pose d'une partie (ajoutés au repos).
struct PartOffset {
	math::FVector3 rotation{}; // degrés
	math::FVector3 position{}; // unités du modèle
	float frame = -1.f;		   // image du squelette (< 0 : repos)
};

/// Pose à `time` : animation (facultative) + mouvements procéduraux des rigs
/// (`walk: [axe, phase°, amplitude°]`, `idle`) si `motionTime >= 0`.
[[nodiscard]] std::vector<PartOffset> SamplePose(const Model &model, const Animation *animation, float time, float motionTime = -1.f);

/// État d'animation procédurale d'une créature : chaque état produit une pose cohérente
/// pour les animaux, monstres et PNJ (membres, ailes, queue, tête, corps).
enum class MotionState : uint8_t { Idle, Walk, Sprint, Jump, Fall, Swim, Sleep, Eat, Fly, Death, Count };
[[nodiscard]] const char *MotionStateId(MotionState s) noexcept; // "idle", "walk", "sprint"…

/// Mouvements d'une créature dans le jeu.
struct MotionInput {
	float walkPhase = 0.f;	// avance avec la distance parcourue (radians)
	float walkAmount = 0.f; // 0 à l'arrêt, 1 en marche
	float time = 0.f;		// secondes (mouvements de repos)
	float lookPitch = 0.f;	// degrés, vers le haut
	float lookYaw = 0.f;	// degrés, vers la gauche, relatif au corps
};

/// Animation d'un état. Un maillage à squelette, qui n'a pas de mouvements procéduraux, se rabat sur la
/// plus proche (courir → marcher → repos) ; sinon vide quand l'état n'a pas la sienne.
[[nodiscard]] const Animation *ClipFor(const Model &model, MotionState state) noexcept;
/// Clips d'un maillage animé : `[{name, from, to, fps, loop}]`, en images du fichier.
[[nodiscard]] std::vector<Animation> ParseClips(const dataio::NodePtr &list, const Skeleton &skeleton);

/// Rotation de la tête « look » seule (quand la pose vient déjà d'une animation JSON).
void ApplyLook(const Model &model, float lookPitch, float lookYaw, std::vector<PartOffset> &pose);
/// Pose racine d'une animation (rotation en degrés, position en unités du modèle), boucle gérée.
[[nodiscard]] PartOffset SampleRoot(const Animation &animation, float time) noexcept;
/// Ajoute à `pose` la marche, le repos et le regard des parties.
void ApplyMotion(const Model &model, const MotionInput &in, std::vector<PartOffset> &pose);

/// Animation à images clés (« walk » ou « idle ») tirée des mouvements procéduraux du rig.
[[nodiscard]] Animation BakeMotion(const Model &model, bool walk);

/// Ajuste un rig à la taille réelle de son image : mêmes proportions horizontales, hauteur
/// réelle (un skin 64×64 sur un rig déclaré 64×32 garde ses coordonnées). Les boîtes « uv64 »
/// prennent leurs coordonnées du skin haut, les calques « only64 » sont masqués sinon.
void FitToTexture(Model &model, int width, int height);
/// Créature faite d'un maillage (.obj) : posée au sol, centrée, d'une hauteur de 1 bloc ;
/// une seule partie, qui se dandine en marchant.
[[nodiscard]] Model MeshCreature(Model mesh);

// ── Géométrie ────────────────────────────────────────────────────────────────

/// Dépliage d'une boîte de rig (ordre `BoxFace`) : « box UV », sauf les faces placées à la main.
[[nodiscard]] std::array<UvRect, 6> BoxUvLayout(const ModelBox &box) noexcept;
/// Cadrillage UV automatique : range le dépliage « box UV » de **toutes** les boîtes
/// (toutes parties) dans une grille sans chevauchement (emballage par étagères), en
/// agrandissant la texture si nécessaire. `margin` : espace (texels) entre deux boîtes.
/// Les faces placées à la main reviennent au dépliage de leur boîte.
/// Ne fait rien si le modèle n'utilise pas le dépliage « box UV ».
void AutoBoxUv(Model &model, int margin = 2);

/// Quadrilatère texturé en unités BLOC (repère du monde du modèle : y vers le haut).
struct ModelQuad {
	math::FVector3 p[4];
	math::FVector2 uv[4]; // 0..1
	math::FVector3 normal;
	int part = -1, box = -1; // box = -1 : triangle de maillage (p[3] == p[2])
	uint8_t face = 0;
};

/// Matrice de rotation (degrés, X puis Y puis Z) appliquée à `v`.
[[nodiscard]] math::FVector3 RotateEuler(const math::FVector3 &v, const math::FVector3 &degrees) noexcept;
/// Quadrilatères de toutes les parties et boîtes visibles, posées par `pose` (vide : repos).
void BuildQuads(const Model &model, std::span<const PartOffset> pose, std::vector<ModelQuad> &out);

/// Sommet texturé prêt pour le rendu (position en blocs, normale, UV 0..1) —
/// même disposition que `voxel::ModelVertex`.
struct ModelVertex {
	float x, y, z, nx, ny, nz, u, v;
};
/// Triangles du modèle posé (repos si `pose` vide), en unités blocs, face avant en
/// sens antihoraire (compatible avec l'élimination des faces arrière du pipeline).
/// `material` ≥ 0 : seulement les parties qui portent cette image.
void BuildModelMesh(const Model &model, std::span<const PartOffset> pose, std::vector<ModelVertex> &out, int material = -1);

} // namespace voxel
