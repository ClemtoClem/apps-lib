#pragma once
/**
 * @file parameters.hpp
 * @brief Toutes les constantes du Studio, en un seul endroit : valeur par défaut, minimum, maximum
 *        et pas de chaque réglage, puis dimensions, limites, couleurs et facteurs de l'interface.
 *
 * Un réglage s'écrit `{défaut, minimum, maximum, pas, décimales, unité}`. Les champs des documents
 * (`avatar::Proportions`…), leur validation et les curseurs du Studio lisent la même ligne : changer
 * une borne ici la change partout. Une ligne incohérente ne compile pas.
 *
 * Les valeurs par défaut des composants du moteur (`voxel::Body`, `voxel::TerrainShape`…) sont
 * répétées ici pour le Studio ; `tests/test_studio_parameters.cpp` vérifie qu'elles concordent.
 */
#include <array>
#include <cstddef>
#include <numbers>

#include <math/parameter.hpp>
#include <sdl3/core/structs.hpp>

#include "voxelia/core/parameters.hpp"

namespace voxelia::studio::parameters {

using math::F32Parameter;
using math::I32Parameter;

/// Part d'un tout, de 0 à 1.
inline constexpr F32Parameter kUnit{0.f, 0.f, 1.f, 0.01f};
/// Angle d'inclinaison d'un élément, en degrés.
inline constexpr F32Parameter kTilt{0.f, -180.f, 180.f, 1.f, 0, "°"};

// ── Avatar ──────────────────────────────────────────────────────────────────

/// Morphologie.
namespace body {
inline constexpr F32Parameter kGlobalScale{1.f, 0.55f, 1.65f, 0.01f};
inline constexpr F32Parameter kHeadScale{1.f, 0.75f, 1.55f, 0.01f};
inline constexpr F32Parameter kShoulderWidth{1.f, 0.7f, 1.6f, 0.01f};
inline constexpr F32Parameter kWaist{1.f, 0.65f, 1.6f, 0.01f};
inline constexpr F32Parameter kTorsoDepth{1.f, 0.65f, 1.6f, 0.01f};
inline constexpr F32Parameter kTorsoLength{1.f, 0.75f, 1.35f, 0.01f};
inline constexpr F32Parameter kArmLength{1.f, 0.65f, 1.45f, 0.01f};
inline constexpr F32Parameter kArmThickness{1.f, 0.65f, 1.6f, 0.01f};
inline constexpr F32Parameter kLegLength{1.f, 0.65f, 1.45f, 0.01f};
inline constexpr F32Parameter kBust{1.f, 0.f, 2.f, 0.01f};
/// Bas du corps (pattes, queue de sirène, tentacules…).
inline constexpr F32Parameter kLowerWidth{1.f, 0.6f, 1.5f, 0.01f};
inline constexpr F32Parameter kLowerLength{1.f, 0.5f, 1.6f, 0.01f};
inline constexpr F32Parameter kLowerSpread{1.f, 0.5f, 1.5f, 0.01f};
inline constexpr I32Parameter kLowerLimbs{0, 0, 12, 1}; ///< 0 : le nombre du modèle
} // namespace body

/// Visage.
namespace face {
inline constexpr F32Parameter kEyeSize{1.f, 0.5f, 1.6f, 0.01f};
inline constexpr F32Parameter kEyeSpacing{1.f, 0.5f, 1.6f, 0.01f};
inline constexpr F32Parameter kEyeHeight{0.f, -0.4f, 0.4f, 0.01f};
inline constexpr F32Parameter kEyeTilt{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kEyeEmission{0.f, 0.f, 4.f, 0.05f};
inline constexpr F32Parameter kBlinkMin{2.5f, 0.5f, 12.f, 0.1f, 1, " s"};
inline constexpr F32Parameter kBlinkMax{6.f, 0.5f, 12.f, 0.1f, 1, " s"};
inline constexpr F32Parameter kMouthScale{1.f, 0.5f, 1.6f, 0.01f};
inline constexpr F32Parameter kMouthOffsetX{0.f, -0.5f, 0.5f, 0.01f};
inline constexpr F32Parameter kMouthOffsetY{0.f, -0.4f, 0.4f, 0.01f};
inline constexpr F32Parameter kMouthTilt{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kNoseScale{1.f, 0.5f, 1.6f, 0.01f};
inline constexpr F32Parameter kNoseOffsetY{0.f, -0.4f, 0.4f, 0.01f};
inline constexpr F32Parameter kBrowTilt{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kEarScale{1.f, 0.5f, 1.8f, 0.01f};
inline constexpr F32Parameter kEarOffset{0.f, -0.3f, 0.3f, 0.01f};
inline constexpr F32Parameter kHairLength{0.f, 0.f, 1.6f, 0.01f};
} // namespace face

/// Accessoire accroché à une oreille, une corne, une aile, une queue ou au bas du corps.
namespace ornament {
inline constexpr F32Parameter kAt{0.5f, 0.f, 1.f, 0.01f};
inline constexpr F32Parameter kSize{1.f, 0.4f, 2.5f, 0.01f};
} // namespace ornament

/// Cornes, ailes, queue et autres appendices.
namespace appendix {
inline constexpr F32Parameter kSize{1.f, 0.3f, 2.f, 0.01f};
inline constexpr F32Parameter kLength{1.f, 0.3f, 2.f, 0.01f};
inline constexpr F32Parameter kSpread{1.f, 0.f, 2.f, 0.01f};
inline constexpr F32Parameter kOffset{0.f, -0.4f, 0.4f, 0.01f};
} // namespace appendix

/// Formes simples ajoutées au corps.
namespace shape {
inline constexpr F32Parameter kOffset{0.f, -1.f, 1.f, 0.01f};
inline constexpr float kStartHeight = 0.3f; ///< hauteur d'une forme qui vient d'être ajoutée
inline constexpr F32Parameter kSize{0.2f, 0.02f, 1.f, 0.01f};
} // namespace shape

/// Vêtements du catalogue.
namespace layer {
inline constexpr F32Parameter kShellOffset{0.04f, 0.f, 0.25f, 0.005f, 3};
inline constexpr F32Parameter kStiffness{0.6f, 0.f, 1.f, 0.01f};
inline constexpr F32Parameter kDamping{0.85f, 0.f, 1.f, 0.01f};
inline constexpr I32Parameter kPriority{10, 0, 999, 1};
} // namespace layer

/// Couleurs et effets de surface.
namespace surface {
inline constexpr F32Parameter kRoughness{0.65f, 0.f, 1.f, 0.01f};
inline constexpr F32Parameter kEmission{0.f, 0.f, 8.f, 0.05f};
inline constexpr float kStartEmission = 1.f; ///< d'une matière lumineuse qui vient d'être choisie
inline constexpr F32Parameter kWear{0.f, 0.f, 1.f, 0.01f};
inline constexpr F32Parameter kWorldVoxelScale{1.f, 0.25f, 16.f, 0.25f};
inline constexpr I32Parameter kSubVoxelResolution{2, 1, 4, 1};
} // namespace surface

/// Calques de voxels libres.
namespace voxels {
inline constexpr F32Parameter kOffset{0.f, -1.f, 1.f, 0.01f};
inline constexpr int kSide = 12, kMaxSide = 32; ///< côté d'une grille, et le plus grand permis
} // namespace voxels

/// Pièces modelées : place, vêtement, matière.
namespace piece {
inline constexpr F32Parameter kOffset{0.f, -3.f, 3.f, 0.005f, 3};
inline constexpr F32Parameter kRotation{0.f, -360.f, 360.f, 1.f, 1};
inline constexpr F32Parameter kScale{1.f, -8.f, 8.f, 0.01f, 3}; ///< négative : pièce retournée
inline constexpr float kAngleSnap = 15.f;						///< degrés, avec la touche d'aimantation
inline constexpr F32Parameter kMargin{0.012f, 0.f, 0.12f, 0.001f, 3, " m"};
inline constexpr F32Parameter kSoftness{0.f, 0.f, 1.f, 0.01f};
inline constexpr F32Parameter kRoughness = surface::kRoughness;
inline constexpr F32Parameter kEmission{0.f, 0.f, 1.f, 0.01f};
/// Curseurs simplifiés du menu « Personnage ».
inline constexpr F32Parameter kMenuOffset{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kMenuScale{1.f, 0.1f, 3.f, 0.01f};
} // namespace piece

/// Pinceaux du modelage et de la peinture des pièces.
namespace brush {
inline constexpr F32Parameter kSculptRadius{0.06f, 0.005f, 0.5f, 0.005f, 3, " m"};
inline constexpr F32Parameter kSculptStrength{0.5f, 0.05f, 1.f, 0.05f};
inline constexpr F32Parameter kPaintRadius{3.f, 0.5f, 48.f, 0.5f, 1, " px"};
inline constexpr float kGrowthPerNotch = 1.12f; ///< Ctrl + molette
} // namespace brush

/// Animations de l'avatar.
namespace clip {
inline constexpr F32Parameter kDuration{1.f, 0.05f, 30.f, 0.05f, 2, " s"};
} // namespace clip

/// Caméra de la vue de l'avatar.
namespace avatarCamera {
inline constexpr F32Parameter kZoom{1.f, 0.4f, 6.f, 0.1f};
inline constexpr F32Parameter kPitch{0.12f, -1.45f, 1.45f, 0.01f}; ///< radians
inline constexpr float kYaw = 0.45f;							  ///< radians
inline constexpr float kZoomPerNotch = 1.1f;
inline constexpr float kYawPerPixel = 0.012f, kPitchPerPixel = 0.008f; ///< radians
inline constexpr float kMaxSpin = 8.f;									///< élan après un glissé (radians par seconde)
inline constexpr int kPortraitWidth = 480, kPortraitHeight = 640;		///< image exportée
} // namespace avatarCamera

/// Ce qu'un avatar peut contenir.
namespace avatarLimits {
inline constexpr float kSide = 3.f; ///< encombrement permis sur chaque axe (mètres)
inline constexpr int kActiveVoxels = 12000, kEmitters = 2, kLayers = 24, kAppendices = 8, kShapes = 24, kTriangles = 24000;
inline constexpr size_t kOrnaments = 6, kCustomLayers = 8;
inline constexpr size_t kPieces = 48, kImages = 16, kMaterials = 8; ///< pièces modelées
inline constexpr size_t kPiecePoints = 8000, kPieceTriangles = 12000, kAllPieceTriangles = 40000;
inline constexpr size_t kImageTexels = 512 * 512; ///< toutes images réunies
inline constexpr int kImageSide = 256;
inline constexpr size_t kClips = 32, kClipKeys = 96, kClipCues = 16, kSounds = 16;
inline constexpr size_t kSoundBytes = 512u << 10, kAllSoundBytes = 1u << 20;
} // namespace avatarLimits

// ── Modèles 3D ──────────────────────────────────────────────────────────────

namespace model {
inline constexpr F32Parameter kTextureSize{16.f, 1.f, 4096.f, 1.f, 0};
inline constexpr F32Parameter kExtrude{0.25f, 0.001f, 16.f, 0.01f, 3};	 ///< blocs
inline constexpr F32Parameter kInset{0.0625f, 0.f, 8.f, 0.005f, 3};		 ///< blocs
inline constexpr I32Parameter kPatternCount{1, 1, 64, 1};				 ///< copies par axe
inline constexpr int kStartPatternCount = 2;							 ///< copies sur X au départ
inline constexpr F32Parameter kPatternSpacing{1.f, 0.f, 64.f, 0.05f};	 ///< blocs
/// Champs sans borne utile : la limite ne sert qu'à écarter les valeurs absurdes.
inline constexpr F32Parameter kPivot{0.f, -1e6f, 1e6f, 0.05f, 3};
inline constexpr F32Parameter kRotation{0.f, -1e6f, 1e6f, 0.5f, 1};
inline constexpr F32Parameter kPoseOffset{0.f, -1e6f, 1e6f, 0.05f};
inline constexpr F32Parameter kBoxPosition{0.f, -1e6f, 1e6f, 0.005f, 3}, kBoxPositionPixels{0.f, -1e6f, 1e6f, 0.1f, 3};
inline constexpr F32Parameter kBoxSize{1.f, 0.f, 1e6f, 0.005f, 3}, kBoxSizePixels{1.f, 0.f, 1e6f, 0.1f, 3};
inline constexpr F32Parameter kBoxUv{0.f, 0.f, 4096.f, 1.f, 0};
inline constexpr F32Parameter kBoxInflate{0.f, -4.f, 4.f, 0.01f};
inline constexpr F32Parameter kCollisionOrigin{0.f, -1e6f, 1e6f, 0.005f, 3};
inline constexpr F32Parameter kCollisionSize{1.f, 0.f, 64.f, 0.005f, 3};
/// Portes, trappes et volets.
inline constexpr F32Parameter kSwingPreview{0.f, 0.f, 1.f, 0.01f};
inline constexpr F32Parameter kSwingTime{0.25f, 0.05f, 2.f, 0.05f, 2, " s"};
inline constexpr I32Parameter kSwingTurn{0, 0, 3, 1}; ///< quarts de tour
inline constexpr F32Parameter kSwingPivot{0.f, -1e6f, 1e6f, 0.005f, 3};
inline constexpr F32Parameter kSwingAngle = kTilt;
inline constexpr F32Parameter kAnimationLength{1.f, 0.05f, 120.f, 0.05f, 2, " s"};
/// Caméra de la vue du modèle.
inline constexpr F32Parameter kDistance{3.f, 0.05f, 400.f, 0.05f};
inline constexpr F32Parameter kPitch{0.42f, -1.5f, 1.5f, 0.01f}; ///< radians
inline constexpr float kYaw = 0.75f;							///< radians
inline constexpr float kZoomPerNotch = 0.87f;
inline constexpr float kTurnPerPixel = 0.01f; ///< radians
} // namespace model

// ── Peinture des images ─────────────────────────────────────────────────────

namespace image {
inline constexpr I32Parameter kBrushSize{1, 1, 32, 1, 0, " px"};
inline constexpr F32Parameter kChannel{0.f, 0.f, 255.f, 1.f, 0};
inline constexpr F32Parameter kZoom{1.f, 1.f, 96.f, 1.f, 0};
inline constexpr float kZoomIn = 1.25f, kZoomOut = 0.8f; ///< par cran de molette
inline constexpr F32Parameter kBrightness{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kContrast{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kHue{0.f, -180.f, 180.f, 1.f, 0, "°"};
inline constexpr F32Parameter kSaturation{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kMapStrength{4.f, 0.2f, 16.f, 0.1f, 1};
inline constexpr F32Parameter kAnimationSpeed{8.f, 0.1f, 60.f, 0.5f, 1};
inline constexpr I32Parameter kAnimationFrames{1, 1, 256, 1};
} // namespace image

// ── Monde ouvert dans le Studio ─────────────────────────────────────────────

/// Composants d'une entité (panneau « Propriétés »).
namespace entity {
inline constexpr F32Parameter kPosition{0.f, -1e9f, 1e9f, 0.05f};
inline constexpr F32Parameter kYaw{0.f, -720.f, 720.f, 0.5f, 1, "°"};
inline constexpr F32Parameter kVelocity{0.f, -1e9f, 1e9f, 0.05f};
inline constexpr F32Parameter kCollisionSize{1.f, 0.05f, 64.f, 0.01f};
inline constexpr F32Parameter kGravity{1.f, -1.f, 1.f, 0.1f, 1};
inline constexpr F32Parameter kHealth{20.f, 0.f, 10000.f, 0.1f, 1};
inline constexpr F32Parameter kMaxHealth{20.f, 1.f, 10000.f, 0.1f, 1};
inline constexpr F32Parameter kWalkSpeed{1.5f, 0.f, 20.f, 0.02f, 2, " m/s"};
inline constexpr F32Parameter kMass{70.f, 0.1f, 100000.f, 1.f, 0, " kg"};
inline constexpr F32Parameter kLightIntensity{1.f, 0.f, 4.f, 0.05f};
inline constexpr F32Parameter kLightRange{8.f, 1.f, 32.f, 0.5f, 1};
inline constexpr F32Parameter kLightColor{255.f, 0.f, 255.f, 1.f, 0};
inline constexpr F32Parameter kLightOffset{0.f, -1e9f, 1e9f, 0.02f};
inline constexpr F32Parameter kSoundVolume{1.f, 0.f, 2.f, 0.01f};
inline constexpr F32Parameter kSoundRange{16.f, 2.f, 64.f, 1.f, 0};
} // namespace entity

/// Mécanismes reliant deux entités.
namespace joint {
inline constexpr F32Parameter kAnchor{0.f, -1e9f, 1e9f, 0.02f};
inline constexpr F32Parameter kAxis{0.f, -1e9f, 1e9f, 0.02f};
inline constexpr F32Parameter kPulley{1.f, -1e9f, 1e9f, 0.01f}; ///< rapport, longueur du câble
inline constexpr float kLeastPulleyRatio = 0.05f;
inline constexpr F32Parameter kRopeLength{0.f, 0.f, 256.f, 0.02f, 2, " m"}; ///< 0 : mesurée à la création
inline constexpr F32Parameter kLimit{0.f, -1e9f, 1e9f, 0.05f}, kAngleLimit{0.f, -1e9f, 1e9f, 1.f};
inline constexpr F32Parameter kMotor{0.f, -1e9f, 1e9f, 0.05f}; ///< vitesse, force
} // namespace joint

/// Heure, saison et recherche d'entités.
namespace world {
inline constexpr F32Parameter kTime{0.5f, 0.f, 0.999f, 0.001f, 3}; ///< part de la journée
inline constexpr float kDawn = 0.27f, kNoon = 0.5f, kNight = 0.f;
inline constexpr F32Parameter kSeason{0.5f, 0.f, 3.999f, 0.001f, 3}; ///< printemps 0 … hiver 3
inline constexpr float kSpring = 0.5f, kSummer = 1.5f, kAutumn = 2.5f, kWinter = 3.5f;
inline constexpr F32Parameter kSearchRadius{48.f, 8.f, 160.f, 1.f, 0, " m"};
inline constexpr std::array kOutlinerDistances{0.f, 16.f, 32.f, 64.f, 128.f, 256.f}; ///< 0 : sans limite
} // namespace world

/// Forme du relief et du climat (atelier « Terrain »).
namespace terrain {
inline constexpr F32Parameter kRelief = voxelia::parameters::world::kRelief; ///< même réglage que le menu du jeu
inline constexpr F32Parameter kContinentScale{900.f, 150.f, 4000.f, 10.f, 0};
inline constexpr F32Parameter kContinentAmplitude{36.f, 0.f, 120.f, 1.f, 0};
inline constexpr F32Parameter kHillsScale{160.f, 30.f, 800.f, 5.f, 0};
inline constexpr F32Parameter kHillsAmplitude{10.f, 0.f, 80.f, 1.f, 0};
inline constexpr F32Parameter kMountainScale{320.f, 60.f, 1500.f, 5.f, 0};
inline constexpr F32Parameter kMountainAmplitude{140.f, 0.f, 400.f, 1.f, 0};
inline constexpr F32Parameter kMountainMaskScale{1100.f, 200.f, 5000.f, 10.f, 0};
inline constexpr F32Parameter kDetailAmplitude{1.5f, 0.f, 8.f, 0.1f, 1};
inline constexpr I32Parameter kOctaves{4, 1, 8, 1};
inline constexpr F32Parameter kClimateScale{1200.f, 200.f, 5000.f, 10.f, 0};
inline constexpr F32Parameter kTemperature{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kHumidity{0.f, -1.f, 1.f, 0.01f};
inline constexpr F32Parameter kTreeDensity{1.f, 0.f, 4.f, 0.05f};
/// Structures placées par le générateur.
inline constexpr F32Parameter kStructureChance{25.f, 0.f, 100.f, 1.f, 0, " %"};
inline constexpr I32Parameter kStructureSpacing{96, 16, 512, 1};
/// Carte d'aperçu.
inline constexpr F32Parameter kMapScale{4.f, 0.25f, 64.f, 0.25f}; ///< blocs par pixel
inline constexpr float kMapZoomPerNotch = 0.8f;
inline constexpr int kMapSide = 256;							 ///< pixels
} // namespace terrain

/// Structures dessinées couche par couche (panneau « Données »).
namespace structure {
inline constexpr I32Parameter kSide{1, 1, 64, 1};
} // namespace structure

// ── Interface ───────────────────────────────────────────────────────────────

/// Pas annulables conservés par chaque éditeur.
namespace history {
inline constexpr size_t kAvatar = 60, kModel = 64, kCode = 200, kWorldEdits = 4096;
} // namespace history

/// Dimensions, en pixels d'interface.
namespace layout {
inline constexpr int kVersion = 7; ///< change quand un panneau s'ajoute ou disparaît (7 : personnage)
inline constexpr float kTitleHeight = 40.f, kToolbarHeight = 42.f, kStatusHeight = 26.f, kActivityWidth = 78.f, kTabsHeight = 34.f;
inline constexpr float kMinRegion = 160.f;	 ///< plus petite largeur d'un côté
inline constexpr float kDataLabel = 122.f;	 ///< intitulés des formulaires de données
inline constexpr float kAvatarLabel = 126.f; ///< intitulés du panneau « Personnage »
inline constexpr float kResetButton = 22.f;	 ///< flèche « valeur par défaut »
inline constexpr float kPropertyControl = 190.f;
inline constexpr float kConsoleLine = 18.f;
inline constexpr float kTrackNames = 150.f, kTrackRuler = 22.f; ///< piste d'animation
inline constexpr float kMinTrackRow = 14.f, kMaxTrackRow = 26.f;
inline constexpr float kGizmo = 82.f;							 ///< poignées de déplacement
inline constexpr size_t kListedElements = 200;					 ///< au-delà, la vue JSON
} // namespace layout

/// Couleurs des vues 3D.
namespace colors {
inline constexpr std::array<sdl3::Color, 3> kModelAxes{{{226, 72, 72, 255}, {86, 196, 92, 255}, {76, 140, 236, 255}}};
inline constexpr std::array<sdl3::Color, 3> kAvatarAxes{{{236, 84, 84, 255}, {122, 204, 84, 255}, {84, 142, 246, 255}}};
inline constexpr sdl3::Color kPicked{255, 168, 60, 255}, kWrong{255, 52, 52, 255};
} // namespace colors

inline constexpr float kRadians = std::numbers::pi_v<float> / 180.f, kDegrees = 180.f / std::numbers::pi_v<float>;

} // namespace voxelia::studio::parameters
