#pragma once
/**
 * @file appearance.hpp
 * @brief Système d'apparence complet du joueur : rig, morphologie, palette/matériaux,
 *        visage et expressions, calques d'équipement, appendices, voxels personnalisés,
 *        sockets, garde-robe et validation (partagé par l'interface, l'aperçu et le jeu).
 *
 * Le modèle est volontairement séparé en quatre couches :
 *  - `Rig` / `Proportions` : squelette, proportions, symétrie et style des joints ;
 *  - `Face` + `ExpressionState` : visage modulaire et résolution des expressions ;
 *  - `palette`, `layers`, `appendices`, `sockets`, `customLayers` : couleurs/matières,
 *    vêtements multi-couches, silhouettes et voxels libres ;
 *  - `Library` : apparence active, tenues sauvegardées et couleurs favorites.
 *
 * Tout est sérialisable en JSON (et en code de partage compact `VXA1:…`) et validé par
 * `Validate` avant application ou import.
 */
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <dataio/json.hpp>
#include <math/math.hpp>
#include <polymesh/polymesh.hpp>
#include <sdl3/core/structs.hpp>

#include "voxelia/avatar/clip.hpp"
#include "voxelia/studio/parameters.hpp"

namespace voxelia::avatar {

// ── Matériaux, motifs et rôles de palette ───────────────────────────────────

enum class MaterialType : uint8_t { Matte, Plastic, Metallic, Glass, Emissive, Fabric, Stone, Count };
enum class PatternType : uint8_t { None, Stripes, Camo, Marble, Checker, VerticalGradient, Triplanar, Scales, Spots, Feathers, Fur, Count };

[[nodiscard]] const char *MaterialId(MaterialType m) noexcept;
[[nodiscard]] std::optional<MaterialType> ParseMaterial(std::string_view id);
[[nodiscard]] const char *PatternId(PatternType p) noexcept;
[[nodiscard]] std::optional<PatternType> ParsePattern(std::string_view id);

enum class PaletteRole : uint8_t { Primary, Secondary, Accent, Skin, Hair, Eyes, Metal, Cloth, Leather, Glow, Count };
inline constexpr size_t kPaletteRoles = size_t(PaletteRole::Count);
[[nodiscard]] const char *PaletteRoleId(PaletteRole r) noexcept;
[[nodiscard]] std::optional<PaletteRole> ParsePaletteRole(std::string_view id);

struct PaletteEntry {
	sdl3::Color color{128, 128, 128, 255};
	MaterialType material = MaterialType::Matte;
	float roughness = parameters::surface::kRoughness.value; // 0 poli … 1 rugueux
	float emission = parameters::surface::kEmission.value;	 // intensité des matériaux émissifs
	PatternType pattern = PatternType::None;
};

// ── Rig, proportions, symétrie, joints ──────────────────────────────────────

enum class RigTemplate : uint8_t { Humanoid, Stocky, Slender, Chibi, Monster, Robot, Skeleton, Neutral, Count };
enum class Gender : uint8_t { Feminine, Masculine, Neutral, Count };
/// Bas du corps. Seul `Humanoid` a des jambes humaines : pantalons, bottes et genoux n'existent que pour lui.
enum class BodyPlan : uint8_t {
	Humanoid, Centaur, Lamia, Arachnid, Avian, Reptilian, Merfolk,
	Satyr, Beast, Quadruped, Octopus, Scorpion, Crab, Insect, Centipede, Slime, Ghost, Dryad, Wheel, Tracks, Hover, Count
};
enum class Species : uint8_t {
	Human, Elf, Cat, Tiger, Wolf, Fox, Centaur, Lamia, Arachne, Bird, Lizard, Dragon, Rabbit, Minotaur, Demon, Angel, Fairy, Merfolk, Count
};
/// `Sculpted` : corps profilé, vêtements ajustés ; les autres gardent des membres en boîtes.
enum class JointStyle : uint8_t { Cubes, Chamfer, Spherical, Floating, Sculpted, Count };

[[nodiscard]] const char *TemplateId(RigTemplate t) noexcept;
[[nodiscard]] std::optional<RigTemplate> ParseTemplate(std::string_view id);
[[nodiscard]] const char *JointStyleId(JointStyle j) noexcept;
[[nodiscard]] std::optional<JointStyle> ParseJointStyle(std::string_view id);
[[nodiscard]] const char *GenderId(Gender g) noexcept;
[[nodiscard]] std::optional<Gender> ParseGender(std::string_view id);
[[nodiscard]] const char *BodyPlanId(BodyPlan b) noexcept;
[[nodiscard]] std::optional<BodyPlan> ParseBodyPlan(std::string_view id);
[[nodiscard]] const char *SpeciesId(Species s) noexcept;
[[nodiscard]] std::optional<Species> ParseSpecies(std::string_view id);

struct Proportions {
	float globalScale = parameters::body::kGlobalScale.value;
	float shoulderWidth = parameters::body::kShoulderWidth.value;
	float waist = parameters::body::kWaist.value;
	float torsoDepth = parameters::body::kTorsoDepth.value;
	float torsoLength = parameters::body::kTorsoLength.value;
	float headScale = parameters::body::kHeadScale.value;
	float legLength = parameters::body::kLegLength.value;
	float armLength = parameters::body::kArmLength.value;
	float armThickness = parameters::body::kArmThickness.value;
	float bust = parameters::body::kBust.value; // volume de la poitrine ; ne compte que pour `Gender::Feminine`
};

// ── Accessoires d'une partie ajoutée ────────────────────────────────────────

/// Petit accessoire porté par une oreille, une corne, une aile, une queue ou une patte.
enum class OrnamentShape : uint8_t { Ring, Stud, Chain, Cuff, Band, Gem, Flower, Feather, Bow, Bell, Spikes, Bandage, Blade, Light, Count };
enum class OrnamentSide : uint8_t { Both, Right, Left, Count };
[[nodiscard]] const char *OrnamentShapeId(OrnamentShape s) noexcept;
[[nodiscard]] const char *OrnamentSideId(OrnamentSide s) noexcept;

struct Ornament {
	OrnamentShape shape = OrnamentShape::Ring;
	OrnamentSide side = OrnamentSide::Both;
	float at = parameters::ornament::kAt.value; ///< place le long de la partie : 0 à la base, 1 au bout
	float size = parameters::ornament::kSize.value;
	std::string role = "metal";
	bool ownColor = false; ///< `color` au lieu de la couleur du rôle
	sdl3::Color color{230, 190, 90, 255};
};
inline constexpr size_t kMaxOrnaments = parameters::avatarLimits::kOrnaments;

/// Réglages du bas du corps, communs à tous les modèles.
struct LowerBody {
	float width = parameters::body::kLowerWidth.value;	///< grosseur
	float length = parameters::body::kLowerLength.value; ///< longueur de la partie arrière ou de la queue
	float spread = parameters::body::kLowerSpread.value; ///< écartement des pattes, tentacules et nageoires
	int limbs = parameters::body::kLowerLimbs.value;		///< pattes, tentacules ou anneaux ; 0 : le nombre du modèle
	std::string colorRole, accentRole; ///< vides : les couleurs du modèle
	bool ownColors = false;			   ///< `color` et `accentColor` au lieu des rôles
	sdl3::Color color{150, 110, 80, 255}, accentColor{230, 210, 180, 255};
	std::vector<Ornament> ornaments{};
};
/// Ce qu'un modèle de bas du corps laisse régler.
struct LowerTraits {
	int limbs = 0, least = 0, most = 0; ///< nombre de départ et bornes ; 0 : fixe
	int step = 1;						///< 2 : toujours par paires
	bool width = false, length = false, spread = false;
};
[[nodiscard]] LowerTraits LowerTraitsOf(BodyPlan plan) noexcept;
/// Nombre de pattes, tentacules ou anneaux réellement construits.
[[nodiscard]] int LowerLimbs(BodyPlan plan, const LowerBody &lower) noexcept;

struct Symmetry {
	bool mirrorX = true;
	bool mirrorY = false;
	bool mirrorZ = false;
	bool asymmetric = false; // autorise les différences gauche/droite (yeux, membres, accessoires)
};

struct Rig {
	RigTemplate baseTemplate = RigTemplate::Humanoid;
	Gender gender = Gender::Neutral;
	BodyPlan bodyPlan = BodyPlan::Humanoid;
	Symmetry symmetry;
	JointStyle jointStyle = JointStyle::Sculpted;
	bool floatingLimbs = false;
	Proportions proportions;
	/// Rôle de palette de chaque membre (bras D, bras G, jambe D, jambe G) ; vide : la peau.
	/// « metal » ou « glow » donnent un membre mécanique. Sans effet si `symmetry.asymmetric` est faux.
	std::array<std::string, 4> limbRoles{};
	LowerBody lower;
};

// ── Visage, coiffure et expressions ─────────────────────────────────────────

enum class HeadShape : uint8_t { Cube, Round, Long, Skull, Crt, Mask, Circular, Conical, Triangular, Spherical, Count };
enum class EyeShape : uint8_t { Slit, Round, Anime, Pixel, Cross, Heart, Visor, Natural, Count };
enum class MouthShape : uint8_t { None, Line, Smile, Frown, Open, Fang, Grin, Count };
enum class NoseShape : uint8_t { None, Dot, Bridge, Snout, Beak, Count };
enum class BrowShape : uint8_t { None, Neutral, Angry, Sad, Raised, Count };
enum class EarShape : uint8_t { None, Small, Pointed, Round, Finned, Robot, Long, Drooping, Count };
enum class Expression : uint8_t { Neutral, Happy, Angry, Sad, Surprised, Focused, Ko, Count };
enum class HairStyle : uint8_t { None, Short, Spiky, Long, Ponytail, Mohawk, Bob, Afro, Flame, Antenna, Swept, Wavy, Twintails, Braids, Bun, Curly, Dreadlocks, Count };
enum class BeardStyle : uint8_t { None, Stubble, Goatee, Full, Long, Braided, Count };
enum class MustacheStyle : uint8_t { None, Thin, Handlebar, Count };

[[nodiscard]] const char *HeadShapeId(HeadShape s) noexcept;
[[nodiscard]] const char *EyeShapeId(EyeShape s) noexcept;
[[nodiscard]] const char *MouthShapeId(MouthShape s) noexcept;
[[nodiscard]] const char *NoseShapeId(NoseShape s) noexcept;
[[nodiscard]] const char *BrowShapeId(BrowShape s) noexcept;
[[nodiscard]] const char *EarShapeId(EarShape s) noexcept;
[[nodiscard]] const char *ExpressionId(Expression e) noexcept;
[[nodiscard]] const char *HairStyleId(HairStyle h) noexcept;
[[nodiscard]] const char *BeardStyleId(BeardStyle b) noexcept;
[[nodiscard]] const char *MustacheStyleId(MustacheStyle m) noexcept;

struct Face {
	HeadShape headShape = HeadShape::Cube;
	EyeShape eyeShape = EyeShape::Natural;
	float eyeSize = parameters::face::kEyeSize.value;
	float eyeSpacing = parameters::face::kEyeSpacing.value;
	float eyeHeight = parameters::face::kEyeHeight.value;
	bool eyeTracking = true;
	bool autoBlink = true;
	bool pupilDilation = true;
	float blinkMin = parameters::face::kBlinkMin.value;
	float blinkMax = parameters::face::kBlinkMax.value;
	float eyeEmission = parameters::face::kEyeEmission.value;
	sdl3::Color irisColor{78, 132, 150, 255};
	bool heterochromia = false; // l'œil gauche prend `irisLeftColor`
	sdl3::Color irisLeftColor{240, 170, 60, 255};
	float eyeTilt = parameters::face::kEyeTilt.value; // −1 … 1 : coins externes vers le bas ou le haut
	sdl3::Color scleraColor{245, 245, 250, 255};
	MouthShape mouth = MouthShape::Line;
	float mouthScale = parameters::face::kMouthScale.value;
	float mouthOffsetX = parameters::face::kMouthOffsetX.value;
	float mouthOffsetY = parameters::face::kMouthOffsetY.value;
	float mouthTilt = parameters::face::kMouthTilt.value;
	sdl3::Color mouthColor{110, 45, 50, 255};
	NoseShape nose = NoseShape::Dot;
	float noseScale = parameters::face::kNoseScale.value;
	float noseOffsetY = parameters::face::kNoseOffsetY.value;
	BrowShape brow = BrowShape::Neutral;
	float browTilt = parameters::face::kBrowTilt.value;
	EarShape ears = EarShape::Small;
	float earScale = parameters::face::kEarScale.value;
	Expression defaultExpression = Expression::Neutral;
	HairStyle hair = HairStyle::Short;
	float hairLength = parameters::face::kHairLength.value;
	bool hairPhysics = true;
	sdl3::Color hairColor{60, 42, 34, 255};
	BeardStyle beard = BeardStyle::None;
	MustacheStyle mustache = MustacheStyle::None;
	bool scar = false;
	sdl3::Color scarColor{180, 95, 95, 255};
	bool makeup = false;
	sdl3::Color makeupColor{90, 120, 200, 255};
	bool warPaint = false;
	sdl3::Color warPaintColor{180, 40, 40, 255};
	bool blush = false;
	sdl3::Color blushColor{220, 100, 110, 255};
	bool whiskers = false;
	std::array<float, 3> earOffset{0.f, 0.f, 0.f};	 ///< oreille droite ; la gauche en est le reflet
	std::array<float, 3> earRotation{0.f, 0.f, 0.f}; ///< degrés
	bool earOwnColor = false;						 ///< `earColor` au lieu de la peau
	sdl3::Color earColor{230, 190, 165, 255};
	std::vector<Ornament> earOrnaments{};
};

/// Micro-expressions ajoutées à l'expression en cours (roue d'émotes).
enum class MicroExpression : uint8_t { None, WinkLeft, WinkRight, Tongue, BrowRaise, Count };
[[nodiscard]] const char *MicroExpressionId(MicroExpression m) noexcept;
[[nodiscard]] std::optional<Expression> ParseExpression(std::string_view id);
[[nodiscard]] std::optional<MicroExpression> ParseMicroExpression(std::string_view id);

/// État d'entrée des déclencheurs d'expression (durées en secondes restantes ou temps écoulé).
struct ExpressionInputs {
	bool dead = false;
	float damage = 0.f;
	float emote = 0.f;
	bool sprinting = false;
	float jump = 0.f;
	float fall = 0.f;
	float attack = 0.f;
	float cold = 0.f;
	float rain = 0.f;
	bool inventoryFull = false;
	float heal = 0.f;
	bool manualOverride = false;
	Expression manual = Expression::Neutral;
	MicroExpression micro = MicroExpression::None;
	float time = 0.f;
	float lookX = 0.f, lookY = 0.f;
};

struct ExpressionState {
	Expression expression = Expression::Neutral;
	float blink = 0.f;	// 0 ouvert … 1 fermé
	float pupil = 1.f;	// dilatation (0.7 … 1.4)
	float lookX = 0.f, lookY = 0.f; // −1 … 1 (regard vers la droite / le haut)
	MicroExpression micro = MicroExpression::None;
};

/// Résout la priorité : KO > dégâts > emote manuelle > action (chute/attaque/saut/sprint)
/// > froid/pluie > sac plein > soin > base, avec clignement et micro-saccades.
[[nodiscard]] ExpressionState ResolveExpression(const Face &face, const ExpressionInputs &in);

// ── Calques, pièces et accessoires ──────────────────────────────────────────

enum class Slot : uint8_t { Head, Face, Neck, Torso, Back, Hands, Belt, Legs, Feet, Underlay, Count };
enum class LayerMode : uint8_t { Replace, Shell, Socket, Mask, Count };
enum class BodyAnchor : uint8_t { Head, Torso, Back, ArmRight, ArmLeft, LegRight, LegLeft, Count };

[[nodiscard]] const char *SlotId(Slot s) noexcept;
[[nodiscard]] std::optional<Slot> ParseSlot(std::string_view id);
[[nodiscard]] const char *LayerModeId(LayerMode m) noexcept;
[[nodiscard]] std::optional<LayerMode> ParseLayerMode(std::string_view id);
[[nodiscard]] const char *BodyAnchorId(BodyAnchor a) noexcept;
[[nodiscard]] std::optional<BodyAnchor> ParseBodyAnchor(std::string_view id);

struct PartDef {
	std::string id;
	Slot slot = Slot::Torso;
	LayerMode defaultMode = LayerMode::Shell;
	float shellOffset = parameters::layer::kShellOffset.value;
	bool physics = false;
	std::string shape;
	std::array<float, 4> params{1.f, 1.f, 1.f, 1.f};
	std::array<std::string, 2> roles{"primary", "secondary"};
	std::vector<std::string> tags;
	bool profiled = false; // dessinée par profils dans tous les styles (wear.cpp)
};

struct AvatarLayer {
	std::string partId;
	Slot slot = Slot::Torso;
	int priority = parameters::layer::kPriority.value;
	LayerMode mode = LayerMode::Shell;
	float shellOffset = parameters::layer::kShellOffset.value;
	bool visible = true;
	bool hideBodyVoxels = false;
	std::string mainRole = "primary";
	std::string accentRole = "secondary";
	bool physics = false;
	float stiffness = parameters::layer::kStiffness.value;
	float damping = parameters::layer::kDamping.value;
};

struct SocketDef {
	std::string id;
	std::string socket; // spine_upper, belt, shoulder_left, chest…
	std::string shape;
	std::string defaultRole = "metal";
	std::vector<std::string> tags;
};

struct SocketAttachment {
	std::string id;
	std::string socket;
	std::string shape;
	std::string role = "metal";
	bool visible = true;
};

enum class AppendixType : uint8_t { Tail, Ears, Horns, Wings, Fins, Tentacles, Wheels, Tracks, RobotTail, Spines, Count };

[[nodiscard]] const char *AppendixId(AppendixType t) noexcept;
[[nodiscard]] std::optional<AppendixType> ParseAppendix(std::string_view id);

struct Appendix {
	AppendixType type = AppendixType::Tail;
	std::string variant; // style de l'appendice (félin, tigre, elfe, plumes, écaille…)
	int count = 1;
	float size = parameters::appendix::kSize.value;
	float length = parameters::appendix::kLength.value;
	float spread = parameters::appendix::kSpread.value;
	bool deployable = false;
	bool physics = true;
	std::string colorRole = "primary";
	std::string accentRole = "accent";
	std::array<float, 3> offset{0.f, 0.f, 0.f};	  ///< côté droit ; le gauche en est le reflet
	std::array<float, 3> rotation{0.f, 0.f, 0.f}; ///< degrés, autour de l'attache
	bool ownColors = false;						  ///< `color` et `accentColor` au lieu des rôles
	sdl3::Color color{150, 110, 80, 255}, accentColor{230, 210, 180, 255};
	std::vector<Ornament> ornaments{};
};

// ── Voxels personnalisés ────────────────────────────────────────────────────

inline constexpr int kVoxelDim = parameters::voxels::kSide, kMaxVoxelDim = parameters::voxels::kMaxSide;
/// Côté d'un pixel de skin, en blocs ; un voxel sculpté en vaut un, un demi ou un quart.
inline constexpr float kPixelSize = 0.05625f;

struct Voxel {
	uint8_t r = 0, g = 0, b = 0, a = 0;
	uint8_t material = 0; // MaterialType, i18n: data
	[[nodiscard]] bool Empty() const noexcept { return a == 0; }
};

struct CustomVoxelGrid {
	BodyAnchor anchor = BodyAnchor::Head;
	std::array<float, 3> offset{0.f, 0.f, 0.f}; // décalage (unités du corps) autour de l'ancre
	int sx = kVoxelDim, sy = kVoxelDim, sz = kVoxelDim;
	int subVoxel = 1; // 1, 2 ou 4 voxels par pixel de skin
	std::vector<Voxel> voxels; // sx × sy × sz (vide : grille pleine de vide)

	CustomVoxelGrid() = default;
	void EnsureSize();
	/// Change les dimensions en gardant les voxels, centrés.
	void Resize(int nx, int ny, int nz);
	[[nodiscard]] float Cell() const noexcept { return kPixelSize / float(subVoxel < 1 ? 1 : subVoxel); }
	[[nodiscard]] bool InBounds(int x, int y, int z) const noexcept;
	[[nodiscard]] size_t Index(int x, int y, int z) const noexcept;
	[[nodiscard]] const Voxel &At(int x, int y, int z) const noexcept;
	[[nodiscard]] Voxel &At(int x, int y, int z) noexcept;
	[[nodiscard]] int Count() const noexcept;
	void Clear();
};

struct CustomVoxelLayer {
	std::string name = "Calque";
	bool visible = true;
	bool hideBody = false;
	sdl3::Color color{0, 229, 255, 255};
	CustomVoxelGrid grid;
};

// ── Formes libres ───────────────────────────────────────────────────────────

/// Volume simple posé sur une partie du corps : de quoi composer une silhouette sans modèle.
enum class ShapeKind : uint8_t { Box, Cylinder, Disc, Cone, Pyramid, Wedge, Sphere, Capsule, Ring, Count };
[[nodiscard]] const char *ShapeKindId(ShapeKind k) noexcept;
[[nodiscard]] std::optional<ShapeKind> ParseShapeKind(std::string_view id);

struct ShapePiece {
	ShapeKind kind = ShapeKind::Sphere;
	BodyAnchor anchor = BodyAnchor::Head;
	std::array<float, 3> offset{parameters::shape::kOffset.value, parameters::shape::kStartHeight, parameters::shape::kOffset.value};
	std::array<float, 3> size{parameters::shape::kSize.value, parameters::shape::kSize.value, parameters::shape::kSize.value};
	std::array<float, 3> rotation{0.f, 0.f, 0.f}; // degrés
	std::string role = "accent";
	bool mirror = false; // copie symétrique (gauche/droite)
	bool visible = true;
};

// ── Pièces modelées ─────────────────────────────────────────────────────────

/// Pièce libre d'un personnage : maillage modifiable par le joueur (opérations : piece.hpp).
enum class PieceKind : uint8_t { Body, Clothing, Hair, Accessory, Count };
/// `Rigid` : tenue par un seul os. `Fitted` : chaque sommet suit le corps, sa forme et ses articulations.
enum class PieceFit : uint8_t { Rigid, Fitted, Count };
[[nodiscard]] const char *PieceKindId(PieceKind k) noexcept;
[[nodiscard]] const char *PieceFitId(PieceFit f) noexcept;

/// Image RGBA d'un personnage, partagée par ses pièces.
struct PieceImage {
	static constexpr int kMaxSide = parameters::avatarLimits::kImageSide;
	std::string name;
	int width = 0, height = 0;
	std::shared_ptr<const std::vector<uint8_t>> pixels;
	uint64_t hash = 0; ///< tenu à jour par `SetPixels`
	bool solid = true; ///< aucun texel transparent
	[[nodiscard]] bool Opaque() const noexcept { return solid; }
	void SetPixels(int w, int h, std::vector<uint8_t> rgba);
	[[nodiscard]] bool Valid() const noexcept { return width > 0 && height > 0 && width <= kMaxSide && height <= kMaxSide && pixels && pixels->size() == size_t(width) * size_t(height) * 4; }
};

/// Matière d'une pièce : un rôle de palette ou une couleur propre, et une image qu'elle teinte.
struct PieceMaterial {
	std::string role = "primary"; ///< vide : `color`
	sdl3::Color color{255, 255, 255, 255};
	sdl3::Color alt{0, 0, 0, 0}; ///< seconde couleur du motif ; transparente : ombre de la première
	std::string image; ///< nom dans `Appearance::images` ; vide : aucune
	MaterialType surface = MaterialType::Matte;
	PatternType pattern = PatternType::None;
	float roughness = parameters::piece::kRoughness.value;
	float emission = parameters::piece::kEmission.value;
};

struct MeshPiece {
	std::string id; ///< unique dans l'apparence
	std::string name;
	std::string source; ///< modèle de la bibliothèque dont elle vient ; vide : aucun
	PieceKind kind = PieceKind::Accessory;
	PieceFit fit = PieceFit::Rigid;
	BodyAnchor anchor = BodyAnchor::Torso;
	std::array<float, 3> offset{0.f, 0.f, 0.f};
	std::array<float, 3> rotation{0.f, 0.f, 0.f}; ///< degrés
	std::array<float, 3> scale{1.f, 1.f, 1.f};
	uint8_t limbs = 0;		///< membres suivis (`Fitted`), un bit par `BodyAnchor` ; 0 : choisis d'après la place des sommets
	float margin = parameters::piece::kMargin.value;	///< espace gardé avec le corps (`Fitted`)
	float softness = parameters::piece::kSoftness.value;	///< 0 : raide, 1 : le bas flotte librement
	bool mirror = false;	///< copie symétrique, de l'autre côté du corps
	bool visible = true;
	bool replace = false;	///< prend la place de la partie du corps de son ancre
	/// Corps sur lequel la pièce a été modelée : elle s'adapte aux proportions de celui qui la porte.
	Proportions shaped{};
	Gender shapedGender = Gender::Neutral;
	HeadShape shapedHead = HeadShape::Cube;
	std::vector<PieceMaterial> materials{PieceMaterial{}};
	std::shared_ptr<const polymesh::Mesh> mesh;
	uint64_t meshHash = 0; ///< tenu à jour par `SetMesh`

	/// Range les sommets sur la grille du fichier : enregistrer puis relire ne change rien.
	void SetMesh(polymesh::Mesh m);
	[[nodiscard]] const polymesh::Mesh &Mesh() const noexcept;
};

/// Ce qu'une apparence peut contenir de pièces modelées.
struct PieceLimits {
	size_t pieces = parameters::avatarLimits::kPieces, images = parameters::avatarLimits::kImages, materials = parameters::avatarLimits::kMaterials;
	size_t points = parameters::avatarLimits::kPiecePoints, triangles = parameters::avatarLimits::kPieceTriangles; ///< par pièce
	size_t allTriangles = parameters::avatarLimits::kAllPieceTriangles;
	size_t imageTexels = parameters::avatarLimits::kImageTexels;			 ///< toutes images réunies
};
/// Encombrement permis au repos (mètres), ailes, queue et cornes comprises.
inline constexpr math::FVector3 kMaxAvatarSize{parameters::avatarLimits::kSide, parameters::avatarLimits::kSide, parameters::avatarLimits::kSide};

// ── Effets de surface globaux ───────────────────────────────────────────────

struct SurfaceFx {
	bool dithering = false;
	bool outline = false;
	bool celShading = false;
	float wear = parameters::surface::kWear.value; // 0 … 1 (salissure/usure générale)
	bool mud = false;
	bool dust = false;
	bool snow = false;
	float worldVoxelScale = parameters::surface::kWorldVoxelScale.value;
	int subVoxelResolution = parameters::surface::kSubVoxelResolution.value;
	/// Salissures ajoutées par le jeu (0 … 3), jamais enregistrées.
	uint8_t liveMud = 0, liveDust = 0, liveSnow = 0;
	bool dynamicDirt = true;
};

// ── Budgets, apparence complète, garde-robe ─────────────────────────────────

struct BudgetLimits {
	int maxActiveVoxels = parameters::avatarLimits::kActiveVoxels;
	int maxEmitters = parameters::avatarLimits::kEmitters;
	int maxLayers = parameters::avatarLimits::kLayers;
	int maxAppendices = parameters::avatarLimits::kAppendices;
	float maxGlobalScale = parameters::body::kGlobalScale.max;
	int maxShapes = parameters::avatarLimits::kShapes;
	int maxTriangles = parameters::avatarLimits::kTriangles;
};

struct BudgetStats {
	int activeVoxels = 0;
	int exposedFaces = 0;
	int layers = 0;
	int appendices = 0;
	int emitters = 0;
	int shapes = 0;
	int triangles = 0;
	int pieces = 0;
	int pieceTriangles = 0; ///< à part : budget de `PieceLimits`
	math::FVector3 size{}; ///< encombrement au repos (mètres)
};

struct Appearance {
	/// 2 : corps sculpté par défaut ; une apparence plus ancienne aux membres cubiques y passe à la lecture.
	/// 3 : pièces modelées et images.
	static constexpr int kSchemaVersion = 3;
	int schemaVersion = kSchemaVersion;
	std::string avatarId = "player_custom_01";
	std::string name = "Kuro Vox";
	std::string baseSkin; // identifiant qualifié du skin plugin de base
	bool wearSkin = false; // le corps porte l'image de `baseSkin` au lieu de la palette
	bool skinFace = true;  // avec `wearSkin` : garder le visage dessiné du skin
	std::vector<std::string> tags{"custom"};
	Species species = Species::Human;
	Rig rig;
	std::array<PaletteEntry, kPaletteRoles> palette{};
	Face face;
	std::vector<AvatarLayer> layers;
	std::vector<Appendix> appendices;
	std::vector<CustomVoxelLayer> customLayers;
	std::vector<ShapePiece> shapes;
	std::vector<MeshPiece> pieces;
	std::vector<PieceImage> images;
	std::vector<AvatarClip> clips;
	std::vector<AvatarSound> sounds;
	std::vector<SocketAttachment> sockets;
	SurfaceFx fx;
	BudgetLimits budgets;
	/// Armure portée en jeu (tête, torse, jambes, pieds), rôles `gear0`…`gear3` : ni enregistrée ni transmise.
	std::array<PaletteEntry, 4> gear{};
};

struct OutfitData {
	std::string name;
	Appearance appearance;
};

struct Library {
	Appearance active;
	std::vector<OutfitData> outfits;
	std::vector<std::string> favoriteColors;
	std::string folder; ///< dossier de travail de `active`, dans `avatars/`
};

// ── Catalogue et opérations ─────────────────────────────────────────────────

[[nodiscard]] Appearance DefaultAppearance();
/// Le personnage d'origine : un corps nu qui porte l'image d'un skin, sans aucune pièce.
[[nodiscard]] Appearance SkinAppearance(std::string_view skin);
void ApplyTemplate(Appearance &a, RigTemplate t);
/// Applique une espèce demi-humaine (silhouette, plan corporel, traits, palette) avec un genre.
void ApplySpecies(Appearance &a, Species species, Gender gender);
[[nodiscard]] std::vector<std::string> AppendixVariants(AppendixType type);
[[nodiscard]] std::string DefaultAppendixVariant(AppendixType type);
[[nodiscard]] const std::vector<PartDef> &PartCatalog();
[[nodiscard]] const PartDef *FindPart(std::string_view id);
[[nodiscard]] const std::vector<SocketDef> &SocketCatalog();
[[nodiscard]] const SocketDef *FindSocket(std::string_view id);
[[nodiscard]] std::vector<Appendix> DefaultAppendixSet();
/// Appendice prêt à porter : nombre, couleurs et mouvement qui vont à son modèle (vide : celui de départ).
[[nodiscard]] Appendix MakeAppendix(AppendixType type, std::string_view variant = {});
/// Bornes du nombre d'exemplaires (paires d'ailes, cornes, queues…) ; égales : ce nombre ne se règle pas.
[[nodiscard]] std::pair<int, int> AppendixCounts(AppendixType type) noexcept;
[[nodiscard]] const PaletteEntry &PaletteAt(const Appearance &a, PaletteRole role);
[[nodiscard]] const PaletteEntry &PaletteAt(const Appearance &a, std::string_view roleName);
[[nodiscard]] PaletteRole RoleFromName(std::string_view name);

/// Équipe/déséquipe une pièce (retire les calques du même identifiant, sinon ajoute).
bool TogglePart(Appearance &a, std::string_view partId);
[[nodiscard]] const AvatarLayer *FindLayer(const Appearance &a, std::string_view partId);
[[nodiscard]] AvatarLayer *FindLayer(Appearance &a, std::string_view partId);
bool ToggleSocket(Appearance &a, std::string_view socketId);
/// Armure du jeu : 0 tête, 1 torse, 2 jambes, 3 pieds. Elle remplace le vêtement de même emplacement.
void WearArmor(Appearance &a, size_t piece, sdl3::Color color);

struct PalettePreset {
	std::string id;
	std::array<sdl3::Color, kPaletteRoles> colors;
	std::array<MaterialType, 4> materials{}; // primaire, secondaire, accent, métal (reste mat)
};
[[nodiscard]] const std::vector<PalettePreset> &PalettePresets();
void ApplyPalettePreset(Appearance &a, std::string_view presetId);

[[nodiscard]] BudgetStats ComputeStats(const Appearance &a);
struct Validation {
	std::vector<std::string> errors;   // clés i18n
	std::vector<std::string> warnings; // clés i18n
	BudgetStats stats;
};
/// Contrôle contre `limits` : jamais celles du fichier, qu'un joueur pourrait relever.
[[nodiscard]] Validation Validate(const Appearance &a, const BudgetLimits &limits = {});
/// Ramène toutes les valeurs dans leurs bornes et retire le superflu (import, réseau).
void Sanitize(Appearance &a, const BudgetLimits &limits = {});
/// Empreinte du contenu visible : deux joueurs identiques partagent maillage et texture.
[[nodiscard]] uint64_t AppearanceHash(const Appearance &a);
/// Empreinte de tout ce qui s'enregistre, animations et sons compris (historique, réseau).
[[nodiscard]] uint64_t ContentHash(const Appearance &a);

/// Génération aléatoire sous contraintes : thème, harmonie chromatique, budgets.
[[nodiscard]] Appearance RandomizeAppearance(const Appearance &base, uint64_t seed, std::string_view theme);
[[nodiscard]] std::optional<Appearance> RandomAppearance(uint64_t seed, std::string_view theme);

// ── JSON, partage et fichiers ───────────────────────────────────────────────

[[nodiscard]] dataio::NodePtr ToNode(const Appearance &a);
[[nodiscard]] std::optional<Appearance> FromNode(const dataio::NodePtr &node);
[[nodiscard]] std::string ToJsonText(const Appearance &a, bool pretty = false);
[[nodiscard]] std::optional<Appearance> FromJsonText(std::string_view text);
[[nodiscard]] std::string EncodeShareCode(const Appearance &a);
[[nodiscard]] std::optional<Appearance> DecodeShareCode(std::string_view code);
/// Image PNG qui porte l'apparence dans un bloc `tEXt` : une vignette partageable et relisible.
bool SaveSharePng(const std::string &path, std::span<const uint8_t> rgba, int width, int height, const Appearance &a);
[[nodiscard]] std::optional<Appearance> LoadSharePng(const std::string &path);

[[nodiscard]] std::string ColorToHex(sdl3::Color c);
[[nodiscard]] std::optional<sdl3::Color> ParseHexColor(std::string_view text);

void EnsureDefaultLibrary(Library &lib);
bool LoadLibrary(const std::string &path, Library &lib);
bool SaveLibrary(const std::string &path, const Library &lib);

// ── Intégration au jeu (texture de peau et tuiles de couleurs) ───────────────

/// Couleur d'une pièce d'équipement/custom pour l'atlas du jeu (rôle de palette).
[[nodiscard]] sdl3::Color RoleColor(const Appearance &a, std::string_view roleName);

} // namespace voxelia::avatar
