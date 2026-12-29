#pragma once
/**
 * @file geometry.hpp
 * @brief Géométrie modulaire du personnage : os, chaînes souples et quadrilatères colorés.
 *
 * Une seule construction sert à l'aperçu du Studio et au jeu. Repère du corps : hauteur de
 * référence 1,8 bloc, sol à y = −0,9, avant = −Z, droite du personnage = +X.
 *
 *  - un **os** (`Bone`) suit une partie de `voxel::AvatarPose` ; les six premiers sont les parties
 *    elles-mêmes, les suivants portent les pattes, ailes et roues ;
 *  - une **chaîne** (`Chain`) est une ligne de nœuds au repos : cape, mèche, queue, corps de lamia.
 *    Un sommet y est lié par sa position `t` (0 : attache, 1 : bout) ;
 *  - les **quadrilatères** portent leur peinture ; `Bake` (mesh.hpp) en fait un maillage et un atlas.
 */
#include <array>
#include <cstdint>
#include <vector>

#include <math/math.hpp>
#include <voxel/avatar.hpp>

#include "voxelia/avatar/appearance.hpp"

namespace voxelia::avatar {

using math::FVector3;

/// Grain propre à une matière vivante : peau et cheveux ont aussi leur éclairage.
enum class Grain : uint8_t { Plain, Skin, Hair, Leather };

struct Paint {
	sdl3::Color color{180, 180, 180, 255};
	sdl3::Color alt{120, 120, 120, 255};
	MaterialType mat = MaterialType::Matte;
	PatternType pattern = PatternType::None;
	float roughness = 0.65f;
	float emission = 0.f;
	Grain grain = Grain::Plain;
	bool operator==(const Paint &o) const noexcept {
		return color.r == o.color.r && color.g == o.color.g && color.b == o.color.b && color.a == o.color.a && alt.r == o.alt.r && alt.g == o.alt.g &&
			   alt.b == o.alt.b && mat == o.mat && pattern == o.pattern && roughness == o.roughness && emission == o.emission && grain == o.grain;
	}
};

/// Mesures du corps après proportions, genre et forme de tête.
struct RigGeom {
	float gs = 1.f; // échelle globale
	float sw = 1.f, waist = 1.f, td = 1.f, tl = 1.f;
	float al = 1.f, at = 1.f, ll = 1.f, hs = 1.f;
	float bodyTop = 0.65f;
	float headW = 0.25f, headD = 0.25f, headH = 0.5f;
	float armTop = 0.05f, armBottom = -0.60f, armHalf = 0.125f;
	float legTop = 0.f, legBottom = -0.65f, legHalf = 0.125f;
	float pivotArmX = 0.375f, pivotLegX = 0.125f;
	float groundLift = 0.f;
	BodyPlan plan = BodyPlan::Humanoid;
	Gender gender = Gender::Neutral;
	HeadShape head = HeadShape::Cube;
	bool soft = false; // corps sculpté : sections arrondies au lieu de boîtes

	[[nodiscard]] float TorsoHalf(float y) const noexcept;
	[[nodiscard]] float TorsoDepth() const noexcept { return 0.125f * td; }
	[[nodiscard]] FVector3 Pivot(voxel::AvatarPart p) const noexcept;
	/// Les jambes sont celles d'un humain : pantalons et bottes s'y posent.
	[[nodiscard]] bool HumanLegs() const noexcept { return plan == BodyPlan::Humanoid; }
};
[[nodiscard]] RigGeom MakeRigGeom(const Appearance &a);

/// Os : suit la rotation d'une partie de la posture, avec ses propres gains.
struct Bone {
	voxel::AvatarPart source = voxel::AvatarPart::Body;
	int parent = -1;			  // os parent (−1 : racine)
	FVector3 pivot{};			  // repère du parent
	FVector3 gain{1.f, 0.f, 0.f}; // part de la rotation X de `source` sur chaque axe
	FVector3 rest{};			  // rotation de repos
	FVector3 fold{};			  // rotation ajoutée quand l'appendice est replié
	float flap = 0.f;			  // battement (radians) autour de Z quand il est déployé
	float spin = 0.f;			  // tours de roue par radian de marche
	bool standard = false;		  // une des six parties : rotation entière, sans gain
};

/// Chaîne souple : nœuds au repos dans le repère de l'os.
struct Chain {
	static constexpr size_t kMaxNodes = 10;
	uint8_t bone = 0;
	uint8_t nodes = 2;
	std::array<FVector3, kMaxNodes> rest{};
	float stiffness = 0.6f, damping = 0.85f;
	float wave = 0.f;		 // ondulation propre (queue, corps de serpent), en blocs
	float waveSpeed = 2.f;
	float phase = 0.f;
	bool grounded = false;	 // posée au sol : ne se déplace qu'à l'horizontale
	bool vertical = false;	 // l'ondulation est verticale (nageoire)
	int8_t keepOut = 0;		 // −1 : reste devant le corps, +1 : reste derrière
};

enum class QuadGroup : uint8_t { Body, Face, Layer, Accessory, Appendix, Custom };

struct Quad {
	std::array<FVector3, 4> p; // p[3] == p[2] : triangle
	std::array<float, 4> t{};  // position sur la chaîne
	float gain = 0.f;		   // part du mouvement de la chaîne reçue
	Paint paint;
	uint8_t bone = 0;
	int16_t chain = -1;
	QuadGroup group = QuadGroup::Body;
	uint8_t detail = 0; // 0 : silhouette, 1 : détail (LOD 0 et 1), 2 : fin (LOD 0)
	uint8_t face = 0;	// visage : occulté par casque ou masque
	bool skinUv = false; // porte la peau du skin de base (`uv`, en texels)
	std::array<float, 8> uv{}; // texels (u, v) des quatre coins ; `flow` : pixels de skin le long de la surface
	bool flow = false;	 // la texture suit la surface ; `t` porte alors la hauteur dans la pièce
	bool smooth = false; // normales `n` continues d'une face à l'autre
	float shell = -1.f;	 // écart au corps d'une surface ajustée (−1 : autre)
	std::array<FVector3, 4> n{};
};

struct Geometry {
	std::vector<Quad> quads;
	std::vector<Bone> bones;
	std::vector<Chain> chains;
	int boxes = 0;
	int voxels = 0;
};

/// Valeur de `GeometryOptions::onlyPart` : les formes libres seules, sans le corps.
inline constexpr std::string_view kOnlyShapes = "@shapes";

struct GeometryOptions {
	ExpressionState expression{};
	bool hideBody = false;	 // masque le corps pendant le sculptage
	bool faceOnly = false;	 // reconstruction du visage seul (changement d'expression)
	bool cull = true;		 // retire les faces cachées par une pièce opaque
	int lod = 0;			 // finesse des surfaces profilées
	int voxelStep = 1;		 // pas de lecture des grilles sculptées (LOD)
	std::string_view onlyPart; // vignette : cette pièce seule
	std::string_view onlySocket;
};

/// Construit toute la géométrie visible (rig → corps → sous-couche → armure → voxels → accessoires).
[[nodiscard]] Geometry BuildGeometry(const Appearance &a, const GeometryOptions &options = {});

/// Rotation + translation d'un os dans le repère du corps (échelle globale comprise).
struct BoneMatrix {
	FVector3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, t{};
	[[nodiscard]] FVector3 Dir(const FVector3 &v) const noexcept { return x * v.x + y * v.y + z * v.z; }
	[[nodiscard]] FVector3 Point(const FVector3 &v) const noexcept { return Dir(v) + t; }
};
struct BoneInput {
	const voxel::AvatarPose *pose = nullptr;
	float walkPhase = 0.f;
	float time = 0.f;
	float deploy = 1.f; // 0 : ailes repliées, 1 : ouvertes
	float flap = 0.f;	// 0 : immobiles, 1 : plein battement
};
/// Matrices de tous les os ; les pieds restent au sol quelle que soit la taille.
void PoseBones(const RigGeom &rg, const std::vector<Bone> &bones, const BoneInput &in, std::vector<BoneMatrix> &out);

/// Position d'une grille sculptée : coin de la cellule (0, 0, 0) dans le repère de son os.
struct GridFrame {
	uint8_t bone = 0;
	FVector3 origin{};
	float cell = 0.f;
};
[[nodiscard]] GridFrame FrameOf(const RigGeom &rg, const CustomVoxelGrid &grid);

/// Ce que les pièces de tête cachent du visage (`faceOcclusionMask`).
struct FaceOcclusion {
	bool eyes = false, mouth = false, hairTop = false, hair = false, ears = false;
};
[[nodiscard]] FaceOcclusion OcclusionOf(const Appearance &a);

} // namespace voxelia::avatar
