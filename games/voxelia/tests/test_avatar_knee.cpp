// Genou d'un personnage : courbe du pli, découpe des faces, vêtements, animations.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>

#include "voxelia/avatar/clip.hpp"
#include "voxelia/avatar/library.hpp"
#include "voxelia/avatar/mesh.hpp"

using namespace voxelia::avatar;
using voxel::AvatarPart;

namespace {

constexpr size_t kRight = size_t(AvatarPart::LegRight);

Appearance Dressed() {
	Appearance a = DefaultAppearance();
	a.layers.clear();
	for (const char *id : {"jeans", "cowboy_boots"})
		if (auto p = MakePiece(a, id))
			a.pieces.push_back(std::move(*p));
	return a;
}
std::vector<voxel::ModelVertex> Built(AvatarInstance &instance, const voxel::AvatarPose &pose, int lod = 0) {
	AvatarFrame f;
	f.pose = &pose, f.dt = 0.016f, f.lod = lod;
	std::vector<voxel::ModelVertex> out;
	instance.Build(f, out);
	return out;
}

} // namespace

TEST(AvatarKnee, BendIsSmoothAndReversible) {
	const HingeJoint k = MakeRigGeom(DefaultAppearance()).Knee();
	ASSERT_TRUE(!k.Empty());
	for (const float angle : {0.2f, 0.8f, 1.57f, 2.2f, voxel::kMaxBend}) {
		const float radius = 2.f * k.half / angle;
		for (const float z : {-0.14f, -0.06f, 0.f, 0.05f, 0.1f}) {
			FVector3 last = k.Bend({0.05f, 0.f, z}, angle);
			for (int i = 1; i <= 130; ++i) {
				const FVector3 p{0.05f, -0.005f * float(i), z}, q = k.Bend(p, angle);
				EXPECT_LT((q - last).Length(), 0.005f * (1.f + (0.2f + std::fabs(z)) / radius) + 1e-4f); // ni saut ni déchirure
				last = q;
				if (z - k.back < 0.9f * radius)
					EXPECT_LT((k.Unbend(q, angle) - p).Length(), 2e-3f);
			}
		}
		// La cuisse ne bouge pas, le tibia garde sa longueur et part vers l'arrière.
		EXPECT_LT((k.Bend({0.f, -0.05f, 0.f}, angle) - FVector3{0.f, -0.05f, 0.f}).Length(), 1e-5f);
		const FVector3 ankle = k.Bend({0.f, -0.6f, 0.f}, angle), under = k.Bend({0.f, k.y - k.half, 0.f}, angle);
		EXPECT_NEAR((ankle - under).Length(), 0.6f + k.y - k.half, 1e-3f);
		EXPECT_GT(ankle.z, 0.03f);
		FVector3 n{0.f, 0.f, -1.f};
		(void)k.Bend({0.f, -0.6f, 0.f}, angle, &n);
		EXPECT_NEAR(n.y, -std::sin(angle), 1e-3f);
		EXPECT_NEAR(n.z, -std::cos(angle), 1e-3f);
	}
	Appearance snake = DefaultAppearance();
	snake.rig.bodyPlan = BodyPlan::Lamia;
	EXPECT_TRUE(MakeRigGeom(snake).Knee().Empty());
}

TEST(AvatarKnee, EveryLevelFollowsTheCurve) {
	const Appearance a = Dressed();
	EXPECT_GE(a.pieces.size(), size_t(1));
	const auto model = std::make_shared<const AvatarModel>(a, std::span<const uint8_t>{}, 1);
	const HingeJoint k = model->Rig().Knee();
	AvatarInstance instance;
	instance.SetModel(model);
	const int bands[] = {4, 2, 1};
	for (int lod = 0; lod < 3; ++lod) {
		const BakedMesh &m = model->Mesh(lod);
		EXPECT_EQ(m.collide.size(), m.points.size());
		int triangles = 0;
		for (size_t i = 0; i < m.quads.size(); ++i) {
			const BakedQuad &q = m.quads[i];
			triangles += q.triangle ? 1 : 2;
			EXPECT_EQ(q.code == SurfaceCode::Glass, i >= m.glass);
			if (q.skin >= 0 || (q.bone != kRight && q.bone != kRight + 1))
				continue;
			float lo = 1e9f, hi = -1e9f;
			for (const FVector3 &p : q.p)
				lo = std::min(lo, p.y), hi = std::max(hi, p.y);
			if (lod < 2 && lo > k.y - k.half - 1e-3f && hi < k.y + k.half + 1e-3f)
				EXPECT_LT(hi - lo, 2.f * k.half / float(bands[lod]) + 1e-3f);
			if (lod == 2) // au loin, un seul pli
				EXPECT_TRUE(hi < k.y + 1e-3f || lo > k.y - 1e-3f);
		}
		EXPECT_EQ(triangles, m.triangles);
		voxel::AvatarPose pose;
		const auto back = [](const std::vector<voxel::ModelVertex> &v) { return std::ranges::max(v, {}, &voxel::ModelVertex::z).z; };
		const std::vector<voxel::ModelVertex> flat = Built(instance, pose, lod);
		pose.knee = {1.57f, 1.57f};
		const std::vector<voxel::ModelVertex> bent = Built(instance, pose, lod);
		EXPECT_EQ(flat.size(), bent.size());
		EXPECT_GT(back(bent), back(flat) + 0.15f); // talons ramenés derrière
		for (const voxel::ModelVertex &v : bent)
			EXPECT_TRUE(std::isfinite(v.x) && std::isfinite(v.ny) && std::fabs(v.z) < 0.9f && v.y > -1.f);
	}
}

/// Accroupi, assis, en marche : les bottes et le pantalon ajustés restent autour de la jambe pliée.
TEST(AvatarKnee, ClothesStayOutsideTheBentLeg) {
	const Appearance a = Dressed();
	const auto model = std::make_shared<const AvatarModel>(a, std::span<const uint8_t>{}, 1);
	const BodyShape body(a);
	const HingeJoint k = model->Rig().Knee();
	AvatarInstance instance;
	instance.SetModel(model);
	voxel::AvatarPose pose;
	pose.rotation[kRight].x = 0.9f, pose.knee[0] = 1.4f;
	(void)Built(instance, pose);
	const BoneMatrix &m = instance.Bones()[kRight];
	size_t seen = 0;
	for (const SkinnedPoint &s : model->Mesh(0).points) {
		if (s.bone != kRight || s.mix > 0.f || s.at.z - k.back > 0.8f * 2.f * k.half / 1.4f)
			continue;
		const FVector3 d = instance.At(kRight, s.at) - m.t;
		const float unit = 1.f / m.x.LengthSq();
		const FVector3 local = k.Unbend({d.Dot(m.x) * unit, d.Dot(m.y) * unit, d.Dot(m.z) * unit}, 1.4f);
		EXPECT_LT((local - s.at).Length(), 2e-3f); // même écart à la peau que jambe tendue
		++seen;
	}
	EXPECT_GT(seen, size_t(50));
}

TEST(AvatarKnee, ClipsStoreBendAndOldOnesKeepTheGamePose) {
	AvatarClip c;
	c.id = c.name = "kneel", c.duration = 1.f;
	ClipKey key;
	key.parts = ClipKey::Bit(ClipKey::kHingeTrack + 2), key.ease = KeyEase::Linear;
	c.keys.push_back(key);
	key.time = 1.f, key.bend = {0.f, 0.f, 90.f, 0.f}, c.keys.push_back(key);
	voxel::AvatarPose base;
	base.knee = {0.3f, 0.4f};
	const voxel::AvatarPose half = SampleClip(c, 0.5f, base);
	EXPECT_NEAR(half.knee[0], 0.7854f, 1e-3f);
	EXPECT_EQ(half.knee[1], 0.4f); // piste sans clé : la posture du jeu
	const auto back = ClipFromNode(ClipToNode(c));
	ASSERT_TRUE(back.has_value());
	EXPECT_EQ(back->keys[1].parts, key.parts);
	EXPECT_EQ(back->keys[1].bend[2], 90.f);
	// Hors limites : ramené dans ce qu'un genou permet.
	Appearance a = DefaultAppearance();
	c.keys[0].bend[2] = -40.f, c.keys[1].bend[2] = 400.f;
	a.clips = {c};
	SanitizeClips(a);
	EXPECT_EQ(a.clips[0].keys[0].bend[2], 0.f);
	EXPECT_LT(a.clips[0].keys[1].bend[2], 150.f);
	EXPECT_NEAR(KeyFromPose(half, 0.f).Angles(ClipKey::kHingeTrack + 2)[0], 45.f, 0.1f);
}

TEST(AvatarKnee, GamePosturesBendTheKnees) {
	const auto pose = [](voxel::AvatarState s, float phase = 0.f, float speed = 0.f) {
		voxel::AvatarInput in;
		in.state = s, in.walkPhase = phase, in.speed = speed, in.time = 0.4f;
		return voxel::ComputeAvatarPose(in);
	};
	EXPECT_EQ(pose(voxel::AvatarState::Stand).knee[0], 0.f);
	EXPECT_GT(pose(voxel::AvatarState::Walk, 0.f, 4.3f).knee[0], pose(voxel::AvatarState::Walk, 0.f, 4.3f).knee[1] + 0.4f); // jambe qui avance
	EXPECT_GT(pose(voxel::AvatarState::Walk, 3.1416f, 4.3f).knee[1], 0.6f);
	for (const auto s : {voxel::AvatarState::Crouch, voxel::AvatarState::Sit, voxel::AvatarState::Ride, voxel::AvatarState::Climb, voxel::AvatarState::FreeFall})
		EXPECT_GT(pose(s).knee[0], 0.3f);
	// Accroupi : les pieds restent au sol.
	const auto model = std::make_shared<const AvatarModel>(DefaultAppearance(), std::span<const uint8_t>{}, 1);
	AvatarInstance instance;
	instance.SetModel(model);
	const auto low = [&](const voxel::AvatarPose &p) { return std::ranges::min(Built(instance, p), {}, &voxel::ModelVertex::y).y; };
	EXPECT_LT(std::fabs(low(pose(voxel::AvatarState::Crouch)) - low({})), 0.05f);
}

/// Coude : même courbe que le genou, vers l'avant ; ce que tient la main la suit d'un bloc.
TEST(AvatarElbow, ForearmFoldsForwardAndCarriesTheHand) {
	const HingeJoint e = MakeRigGeom(DefaultAppearance()).Elbow();
	ASSERT_TRUE(!e.Empty());
	for (const float angle : {0.3f, 1.2f, 2.4f}) {
		EXPECT_LT(e.Bend({0.f, -0.55f, 0.f}, angle).z, -0.05f);
		const FVector3 p{0.04f, -0.5f, 0.03f};
		EXPECT_LT((e.Unbend(e.Bend(p, angle), angle) - p).Length(), 2e-3f);
	}
	const auto model = std::make_shared<const AvatarModel>(DefaultAppearance(), std::span<const uint8_t>{}, 1);
	AvatarInstance instance;
	instance.SetModel(model);
	voxel::AvatarPose pose;
	pose.rotation[size_t(AvatarPart::ArmRight)] = {0.4f, 0.2f, 0.3f}, pose.elbow[0] = 1.3f;
	(void)Built(instance, pose);
	const size_t arm = size_t(AvatarPart::ArmRight);
	const BoneMatrix tip = instance.Tip(arm);
	for (const FVector3 &p : {FVector3{0.f, -0.55f, 0.f}, FVector3{0.05f, -0.45f, 0.04f}})
		EXPECT_LT((tip.Point(p) - instance.At(arm, p)).Length(), 1e-3f);
	EXPECT_NEAR(tip.x.Cross(tip.y).Dot(tip.z), tip.x.LengthSq() * tip.x.Length(), 1e-3f); // ni miroir ni cisaillement
	// Première personne : bras tendus, dans le champ.
	voxel::AvatarInput in;
	in.firstPerson = true, in.holdingRight = true;
	EXPECT_EQ(voxel::ComputeAvatarPose(in).elbow[0], 0.f);
	in.firstPerson = false;
	EXPECT_GT(voxel::ComputeAvatarPose(in).elbow[0], 0.4f);
}

/// Tunique du catalogue : le bas suit la cuisse levée au lieu de la laisser passer au travers.
TEST(AvatarElbow, CatalogueSkirtsFollowTheThighs) {
	const auto model = std::make_shared<const AvatarModel>(DefaultAppearance(), std::span<const uint8_t>{}, 1);
	const BakedMesh &m = model->Mesh(0);
	size_t draped = 0;
	for (const SkinnedPoint &p : m.points)
		draped += p.bone == uint8_t(AvatarPart::LegRight) || p.bone == uint8_t(AvatarPart::LegLeft);
	EXPECT_GT(draped, size_t(20));
	for (const BakedQuad &q : m.quads)
		EXPECT_TRUE(q.skin < 0 || size_t(q.skin) + 4 <= m.corners.size());
}
