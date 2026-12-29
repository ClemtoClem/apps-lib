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
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <dataio/json.hpp>
#include <sdl3/core/structs.hpp>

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
	float roughness = 0.65f; // 0 poli … 1 rugueux
	float emission = 0.f;	 // intensité des matériaux émissifs
	PatternType pattern = PatternType::None;
};

// ── Rig, proportions, symétrie, joints ──────────────────────────────────────

enum class RigTemplate : uint8_t { Humanoid, Stocky, Slender, Chibi, Monster, Robot, Skeleton, Neutral, Count };
enum class Gender : uint8_t { Feminine, Masculine, Neutral, Count };
enum class BodyPlan : uint8_t { Humanoid, Centaur, Lamia, Arachnid, Avian, Reptilian, Merfolk, Count };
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
	float globalScale = 1.0f;
	float shoulderWidth = 1.0f;
	float waist = 1.0f;
	float torsoDepth = 1.0f;
	float torsoLength = 1.0f;
	float headScale = 1.0f;
	float legLength = 1.0f;
	float armLength = 1.0f;
	float armThickness = 1.0f;
};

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
};

// ── Visage, coiffure et expressions ─────────────────────────────────────────

enum class HeadShape : uint8_t { Cube, Round, Long, Skull, Crt, Mask, Circular, Conical, Triangular, Spherical, Count };
enum class EyeShape : uint8_t { Slit, Round, Anime, Pixel, Cross, Heart, Visor, Natural, Count };
enum class MouthShape : uint8_t { None, Line, Smile, Frown, Open, Fang, Grin, Count };
enum class NoseShape : uint8_t { None, Dot, Bridge, Snout, Beak, Count };
enum class BrowShape : uint8_t { None, Neutral, Angry, Sad, Raised, Count };
enum class EarShape : uint8_t { None, Small, Pointed, Round, Finned, Robot, Count };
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
	float eyeSize = 1.0f;
	float eyeSpacing = 1.0f;
	float eyeHeight = 0.0f;
	bool eyeTracking = true;
	bool autoBlink = true;
	bool pupilDilation = true;
	float blinkMin = 2.5f;
	float blinkMax = 6.0f;
	float eyeEmission = 0.0f;
	sdl3::Color irisColor{78, 132, 150, 255};
	bool heterochromia = false; // l'œil gauche prend `irisLeftColor`
	sdl3::Color irisLeftColor{240, 170, 60, 255};
	float eyeTilt = 0.0f; // −1 … 1 : coins externes vers le bas ou le haut
	sdl3::Color scleraColor{245, 245, 250, 255};
	MouthShape mouth = MouthShape::Line;
	float mouthScale = 1.0f;
	float mouthOffsetX = 0.0f;
	float mouthOffsetY = 0.0f;
	float mouthTilt = 0.0f;
	sdl3::Color mouthColor{110, 45, 50, 255};
	NoseShape nose = NoseShape::Dot;
	float noseScale = 1.0f;
	float noseOffsetY = 0.0f;
	BrowShape brow = BrowShape::Neutral;
	float browTilt = 0.0f;
	EarShape ears = EarShape::Small;
	float earScale = 1.0f;
	Expression defaultExpression = Expression::Neutral;
	HairStyle hair = HairStyle::Short;
	float hairLength = 0.0f;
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
	float shellOffset = 0.04f;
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
	int priority = 10;
	LayerMode mode = LayerMode::Shell;
	float shellOffset = 0.04f;
	bool visible = true;
	bool hideBodyVoxels = false;
	std::string mainRole = "primary";
	std::string accentRole = "secondary";
	bool physics = false;
	float stiffness = 0.6f;
	float damping = 0.85f;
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
	float size = 1.0f;
	float length = 1.0f;
	float spread = 1.0f;
	bool deployable = false;
	bool physics = true;
	std::string colorRole = "primary";
	std::string accentRole = "accent";
};

// ── Voxels personnalisés ────────────────────────────────────────────────────

inline constexpr int kVoxelDim = 12, kMaxVoxelDim = 32;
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
	std::array<float, 3> offset{0.f, 0.3f, 0.f};
	std::array<float, 3> size{0.2f, 0.2f, 0.2f};
	std::array<float, 3> rotation{0.f, 0.f, 0.f}; // degrés
	std::string role = "accent";
	bool mirror = false; // copie symétrique (gauche/droite)
	bool visible = true;
};

// ── Effets de surface globaux ───────────────────────────────────────────────

struct SurfaceFx {
	bool dithering = false;
	bool outline = false;
	bool celShading = false;
	float wear = 0.f; // 0 … 1 (salissure/usure générale)
	bool mud = false;
	bool dust = false;
	bool snow = false;
	float worldVoxelScale = 1.f;
	int subVoxelResolution = 2;
	/// Salissures ajoutées par le jeu (0 … 3), jamais enregistrées.
	uint8_t liveMud = 0, liveDust = 0, liveSnow = 0;
	bool dynamicDirt = true;
};

// ── Budgets, apparence complète, garde-robe ─────────────────────────────────

struct BudgetLimits {
	int maxActiveVoxels = 12000;
	int maxEmitters = 2;
	int maxLayers = 24;
	int maxAppendices = 8;
	float maxGlobalScale = 1.65f;
	int maxShapes = 24;
	int maxTriangles = 24000;
};

struct BudgetStats {
	int activeVoxels = 0;
	int exposedFaces = 0;
	int layers = 0;
	int appendices = 0;
	int emitters = 0;
	int shapes = 0;
	int triangles = 0;
};

struct Appearance {
	/// 2 : corps sculpté par défaut ; une apparence plus ancienne aux membres cubiques y passe à la lecture.
	static constexpr int kSchemaVersion = 2;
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
