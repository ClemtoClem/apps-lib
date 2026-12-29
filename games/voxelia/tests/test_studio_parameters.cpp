// Constantes du Studio : concordance avec les documents, leur validation et les composants du moteur.
#include <cmath>
#include <limits>

#include <cpp-maker/test.hpp>
#include <voxel/entities.hpp>
#include <voxel/mechanics.hpp>
#include <voxel/model.hpp>
#include <voxel/plugins.hpp>
#include <voxel/terrain.hpp>

#include "voxelia/avatar/appearance.hpp"
#include "voxelia/avatar/preview.hpp"
#include "voxelia/studio/image_tools.hpp"
#include "voxelia/studio/parameters.hpp"

using namespace voxelia;
namespace P = voxelia::studio::parameters;

namespace {
/// Un champ de l'apparence et le réglage qui le décrit.
struct Bound {
	const char *name;
	float &(*field)(avatar::Appearance &);
	const math::F32Parameter &p;
};
#define FIELD(expr, param) Bound{#expr, [](avatar::Appearance &a) -> float & { return a.expr; }, P::param}
const Bound kFields[] = {
	FIELD(rig.proportions.globalScale, body::kGlobalScale), FIELD(rig.proportions.headScale, body::kHeadScale),
	FIELD(rig.proportions.shoulderWidth, body::kShoulderWidth), FIELD(rig.proportions.waist, body::kWaist),
	FIELD(rig.proportions.torsoDepth, body::kTorsoDepth), FIELD(rig.proportions.torsoLength, body::kTorsoLength),
	FIELD(rig.proportions.armLength, body::kArmLength), FIELD(rig.proportions.armThickness, body::kArmThickness),
	FIELD(rig.proportions.legLength, body::kLegLength), FIELD(rig.proportions.bust, body::kBust),
	FIELD(rig.lower.width, body::kLowerWidth), FIELD(rig.lower.length, body::kLowerLength), FIELD(rig.lower.spread, body::kLowerSpread),
	FIELD(face.eyeSize, face::kEyeSize), FIELD(face.eyeSpacing, face::kEyeSpacing), FIELD(face.eyeHeight, face::kEyeHeight),
	FIELD(face.eyeTilt, face::kEyeTilt), FIELD(face.eyeEmission, face::kEyeEmission), FIELD(face.mouthScale, face::kMouthScale),
	FIELD(face.mouthOffsetX, face::kMouthOffsetX), FIELD(face.mouthOffsetY, face::kMouthOffsetY), FIELD(face.mouthTilt, face::kMouthTilt),
	FIELD(face.noseScale, face::kNoseScale), FIELD(face.noseOffsetY, face::kNoseOffsetY), FIELD(face.browTilt, face::kBrowTilt),
	FIELD(face.earScale, face::kEarScale), FIELD(face.earOffset[0], face::kEarOffset), FIELD(face.earRotation[2], kTilt),
	FIELD(face.hairLength, face::kHairLength), FIELD(fx.wear, surface::kWear),
};
#undef FIELD
} // namespace

/// Les documents neufs prennent les valeurs par défaut, et la validation les bornes du même réglage.
TEST(StudioParameters_AvatarFieldsFollowTheirParameter) {
	const avatar::Proportions plain;
	const avatar::Face face;
	CHECK_NEAR(plain.waist, P::body::kWaist.value, 0.f);
	CHECK_NEAR(face.blinkMax, P::face::kBlinkMax.value, 0.f);
	for (const Bound &b : kFields)
		for (const auto &[given, kept] : {std::pair{1e6f, b.p.max}, {-1e6f, b.p.min}, {std::numeric_limits<float>::quiet_NaN(), b.p.value}}) {
			avatar::Appearance a = avatar::DefaultAppearance();
			b.field(a) = given;
			avatar::Sanitize(a, {});
			// La taille globale peut encore baisser pour que le personnage tienne dans son volume.
			const bool fits = std::string_view(b.name) == "rig.proportions.globalScale" ? b.field(a) <= kept + 1e-4f : std::fabs(b.field(a) - kept) < 1e-4f;
			if (!fits)
				std::printf("%s : %g donne %g, attendu %g\n", b.name, double(given), double(b.field(a)), double(kept));
			CHECK(fits);
		}
}

/// Les valeurs répétées pour le Studio restent celles du moteur, qui ne connaît pas l'application.
TEST(StudioParameters_MatchEngineDefaults) {
	const voxel::TerrainShape t;
	CHECK_NEAR(P::terrain::kContinentScale.value, t.continentScale, 0.f);
	CHECK_NEAR(P::terrain::kContinentAmplitude.value, t.continentAmplitude, 0.f);
	CHECK_NEAR(P::terrain::kHillsScale.value, t.hillsScale, 0.f);
	CHECK_NEAR(P::terrain::kHillsAmplitude.value, t.hillsAmplitude, 0.f);
	CHECK_NEAR(P::terrain::kMountainScale.value, t.mountainScale, 0.f);
	CHECK_NEAR(P::terrain::kMountainAmplitude.value, t.mountainAmplitude, 0.f);
	CHECK_NEAR(P::terrain::kMountainMaskScale.value, t.mountainMaskScale, 0.f);
	CHECK_NEAR(P::terrain::kDetailAmplitude.value, t.detailAmplitude, 0.f);
	CHECK_NEAR(P::terrain::kClimateScale.value, t.climateScale, 0.f);
	CHECK_NEAR(P::terrain::kTemperature.value, t.temperatureBias, 0.f);
	CHECK_NEAR(P::terrain::kHumidity.value, t.humidityBias, 0.f);
	CHECK_NEAR(P::terrain::kTreeDensity.value, t.treeDensity, 0.f);
	CHECK_EQ(P::terrain::kOctaves.value, t.octaves);
	CHECK_NEAR(P::terrain::kRelief.value, voxel::TerrainSettings{}.relief, 0.f);
	CHECK_NEAR(P::terrain::kStructureChance.value, voxel::StructureRule{}.chance * 100.f, 1e-4f);
	CHECK_EQ(P::terrain::kStructureSpacing.value, voxel::StructureRule{}.spacing);
	CHECK_NEAR(P::entity::kGravity.value, voxel::Body{}.gravity, 0.f);
	CHECK_NEAR(P::entity::kHealth.value, voxel::Health{}.current, 0.f);
	CHECK_NEAR(P::entity::kMaxHealth.value, voxel::Health{}.max, 0.f);
	CHECK_NEAR(P::entity::kWalkSpeed.value, voxel::Wander{}.speed, 0.f);
	CHECK_NEAR(P::entity::kMass.value, voxel::Mass{}.kg, 0.f);
	CHECK_NEAR(P::entity::kLightIntensity.value, voxel::LightEmitter{}.intensity, 0.f);
	CHECK_NEAR(P::entity::kLightRange.value, voxel::LightEmitter{}.range, 0.f);
	CHECK_NEAR(P::entity::kSoundVolume.value, voxel::SoundEmitter{}.volume, 0.f);
	CHECK_NEAR(P::entity::kSoundRange.value, voxel::SoundEmitter{}.range, 0.f);
	CHECK_NEAR(P::model::kSwingTime.value, voxel::Model{}.swingTime, 0.f);
	CHECK_EQ(P::model::kSwingTurn.value, voxel::Model{}.swingTurn);
	CHECK_NEAR(P::image::kAnimationSpeed.value, voxel::TextureAnimation{}.fps, 0.f);
	CHECK_EQ(P::image::kAnimationFrames.value, voxel::TextureAnimation{}.frames);
	CHECK_NEAR(P::image::kHue.value, studio::Adjustment{}.hue, 0.f);
}
