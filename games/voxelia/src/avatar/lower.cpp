// Bas du corps : pattes, queues, coques et engins qui remplacent les deux jambes humaines.
//
// Repère : bassin à l'origine, sol à `rg.legBottom`. Les pattes suivent les jambes de la posture (os `LegRight` et
// `LegLeft`, ou des os ajoutés qui en prennent une part) ; le reste tient à l'os `kLower`. Un vêtement de jambes ne va
// à aucun de ces modèles : `BuildGeometry` le retire.
#include <algorithm>
#include <cmath>

#include <sdl3/render/canvas.hpp>

#include "sculpt.hpp"

namespace voxelia::avatar::build {

TailRoot TailAt(const Appearance &a, const RigGeom &rg) {
	const float len = a.rig.lower.length, thick = a.rig.lower.width;
	switch (rg.plan) {
	case BodyPlan::Centaur: return {kLower, {0.f, -0.04f, 0.72f * len + 0.14f * thick}};
	case BodyPlan::Quadruped: return {kLower, {0.f, -0.06f, 0.66f * len + 0.15f * thick}};
	case BodyPlan::Arachnid: return {kLower, {0.f, 0.02f, 0.22f + 0.76f * len}};
	case BodyPlan::Insect: return {kLower, {0.f, 0.02f, 0.20f + 0.80f * len}};
	case BodyPlan::Crab: return {kLower, {0.f, 0.f, 0.30f}};
	default: return {int(AvatarPart::Body), {0.f, 0.06f, rg.TorsoDepth()}};
	}
}

namespace {

struct Paints {
	Paint main, accent;
};
/// Couleurs du modèle, ou celles choisies.
Paints PaintsOf(const Appearance &a, std::string_view mainRole, std::string_view accentRole) {
	const LowerBody &l = a.rig.lower;
	const std::string_view m = l.colorRole.empty() ? mainRole : std::string_view(l.colorRole), c = l.accentRole.empty() ? accentRole : std::string_view(l.accentRole);
	Paints p{MakePaint(a, m, c), MakePaint(a, c, m)};
	if (l.ownColors)
		p.main.color = p.accent.alt = l.color, p.main.alt = p.accent.color = l.accentColor;
	return p;
}

/// Sabot, patte griffue ou serre au bout d'un os de jambe.
void AddClawFoot(Geom &g, BoneId bone, float y, float half, const Paint &skin, const Paint &claw, int toes) {
	AddBoxC(g, bone, -half, y, -half * 1.6f, half, y + 0.07f, half * 0.9f, skin);
	for (int k = 0; k < toes; ++k) {
		const float x = toes == 1 ? 0.f : (float(k) / float(toes - 1) * 2.f - 1.f) * half * 0.72f;
		AddFrustum(g, bone, {x, y + 0.03f, -half * 1.5f}, {x, y + 0.008f, -half * 1.5f - 0.10f}, 0.026f, 0.f, 4, claw);
	}
}
/// Patte ronde de félin ou de loup : coussin, doigts, griffes courtes.
void AddPaw(Geom &g, BoneId bone, float y, float half, const Paint &fur, const Paint &claw) {
	AddEllipsoid(g, bone, {0, y + half * 0.48f, -half * 0.28f}, {half, half * 0.50f, half * 1.22f}, fur, 10, 5);
	for (int k = -1; k <= 1; ++k) {
		const float x = float(k) * half * 0.60f, z = -half * (1.28f - 0.14f * std::fabs(float(k)));
		AddEllipsoid(g, bone, {x, y + half * 0.34f, z}, {half * 0.34f, half * 0.34f, half * 0.42f}, fur, 7, 4);
		AddFrustum(g, bone, {x, y + half * 0.26f, z - half * 0.28f}, {x, y + 0.004f, z - half * 0.62f}, half * 0.11f, 0.f, 4, claw);
	}
}

} // namespace

void BuildLowerBody(Geom &g, const Appearance &a, const RigGeom &rg) {
	const LowerBody &set = a.rig.lower;
	const float wide = set.width, len = set.length, open = set.spread;
	const float ground = rg.legBottom, hips = rg.waist * wide, w = std::max(0.2f * hips, 0.13f), depth = rg.TorsoDepth();
	const int limbs = LowerLimbs(rg.plan, set);
	const Paint hoof = MakePaint(a, "leather", "metal"), claw = Solid(sdl3::Rgba(58, 50, 46), MaterialType::Plastic, PatternType::None, {}, 0.4f);
	const BoneId lower(kLower);
	std::vector<Guide> guides;
	const auto guide = [&](BoneId b, int side, std::vector<FVector3> pts, std::vector<float> radii, int chain = -1, FVector3 out = {0.f, 0.f, -1.f}) {
		guides.push_back({b.v, chain, side, std::move(pts), std::move(radii), {}, out});
	};
	const auto pair = [&](const auto &leg) { // les deux jambes de la posture
		leg(BoneId(AvatarPart::LegRight), 1);
		leg(BoneId(AvatarPart::LegLeft), -1);
	};
	/// Patte articulée d'arthropode : hanche, genou haut, pointe au sol.
	const auto jointed = [&](int side, float x, float z, float y, float fan, bool even, float reach, float kneeUp, float thick, const Paint &upper, const Paint &tip) {
		const float s = float(side);
		const int b = AddBone(g, even ? AvatarPart::LegRight : AvatarPart::LegLeft, kLower, {s * x, y, z}, {0.f, s * 0.45f, (even ? 1.f : -1.f) * 0.10f}, {0.f, s * fan, 0.f});
		const FVector3 knee{s * reach * 0.60f, kneeUp, 0}, shin{s * reach * 0.86f, (ground - y) * 0.48f, 0}, foot{s * reach, ground - y, 0};
		AddFrustum(g, BoneId(b), {0, 0, 0}, knee, thick, thick * 0.74f, 6, upper);
		AddEllipsoid(g, BoneId(b), knee, FVector3(thick * 0.86f), tip, 7, 4);
		AddFrustum(g, BoneId(b), knee, shin, thick * 0.72f, thick * 0.50f, 6, tip);
		AddFrustum(g, BoneId(b), shin, foot, thick * 0.50f, 0.f, 6, tip);
		guide(BoneId(b), side, {{0, 0, 0}, knee, shin, foot}, {thick, thick * 0.74f, thick * 0.5f, 0.004f});
	};
	/// Pince : bras court, mors fixe et mors mobile.
	const auto pincer = [&](int side, FVector3 at, float yaw, float size, const Paint &shell, const Paint &inside) {
		const float s = float(side);
		const int b = AddBone(g, side > 0 ? AvatarPart::ArmRight : AvatarPart::ArmLeft, kLower, at, {0.16f, 0.f, 0.f}, {0.f, s * yaw, 0.f});
		const FVector3 elbow = FVector3{s * 0.13f, -0.05f, -0.15f} * size, wrist = FVector3{s * 0.06f, -0.09f, -0.33f} * size;
		AddFrustum(g, BoneId(b), {0, 0, 0}, elbow, 0.045f * size, 0.040f * size, 7, shell);
		AddFrustum(g, BoneId(b), elbow, wrist, 0.040f * size, 0.048f * size, 7, shell);
		const FVector3 palm = wrist + FVector3{0, 0, -0.09f} * size;
		AddEllipsoid(g, BoneId(b), palm, FVector3{0.090f, 0.062f, 0.120f} * size, shell, 10, 6);
		for (int k = -1; k <= 1; k += 2) {
			const FVector3 root = palm + FVector3{float(k) * 0.045f, 0, -0.08f} * size, mid = palm + FVector3{float(k) * 0.078f, 0, -0.18f} * size, end = palm + FVector3{float(k) * 0.012f, 0, -0.29f} * size;
			AddFrustum(g, BoneId(b), root, mid, 0.036f * size, 0.027f * size, 6, k * side > 0 ? shell : inside);
			AddFrustum(g, BoneId(b), mid, end, 0.027f * size, 0.f, 6, k * side > 0 ? shell : inside);
		}
		guide(BoneId(b), side, {{0, 0, 0}, elbow, wrist, palm}, {0.045f * size, 0.040f * size, 0.048f * size, 0.085f * size});
	};

	switch (rg.plan) {
	case BodyPlan::Humanoid: // les jambes sont bâties avec le corps : il ne reste que leurs accessoires, par-dessus les vêtements
		pair([&](BoneId b, int side) {
			const float r = rg.legHalf;
			guide(b, side, {{0, ground * 0.06f, 0}, {0, ground * 0.5f, 0}, {0, ground * 0.80f, 0}}, {r * 1.30f, r * 1.28f, r * 1.50f});
		});
		break;
	case BodyPlan::Centaur: {
		// Poitrail, tonneau et croupe ; les jambes de la posture animent les pattes avant.
		const Paint coat = PaintsOf(a, "secondary", "hair").main;
		const float back = 0.74f * len;
		AddEllipsoid(g, lower, {0, -0.14f, 0.f}, {0.215f * hips, 0.235f, 0.205f * wide}, coat, 12, 7);
		AddFrustum(g, lower, {0, -0.15f, 0.10f}, {0, -0.13f, back - 0.04f}, 0.215f * hips, 0.205f * hips, 10, coat);
		AddEllipsoid(g, lower, {0, -0.12f, back - 0.02f}, {0.225f * hips, 0.22f, 0.22f * wide}, coat);
		const auto leg = [&](BoneId b, int side, bool hind) {
			const float t = wide, bend = hind ? 0.050f : -0.012f, knee = ground * 0.52f;
			AddEllipsoid(g, b, {0, -0.13f, hind ? 0.02f : 0.f}, {0.098f * t, hind ? 0.20f : 0.17f, (hind ? 0.150f : 0.115f) * t}, coat, 10, 6);
			AddFrustum(g, b, {0, knee, bend}, {0, -0.16f, 0}, 0.055f * t, 0.088f * t, 10, coat);
			AddEllipsoid(g, b, {0, knee, bend}, {0.058f * t, 0.060f, 0.058f * t}, coat, 8, 5);
			AddFrustum(g, b, {0, ground + 0.10f, 0}, {0, knee, bend}, 0.043f * t, 0.052f * t, 8, coat);
			AddEllipsoid(g, b, {0, ground + 0.11f, 0}, {0.056f * t, 0.045f, 0.056f * t}, coat, 8, 5);
			AddFrustum(g, b, {0, ground, -0.012f}, {0, ground + 0.09f, 0}, 0.078f * t, 0.054f * t, 10, hoof);
			guide(b, side, {{0, 0, 0}, {0, knee, bend}, {0, ground + 0.10f, 0}}, {0.095f * t, 0.055f * t, 0.050f * t});
		};
		pair([&](BoneId b, int side) { leg(b, side, false); });
		const float x = rg.pivotLegX * open;
		leg(BoneId(AddBone(g, AvatarPart::LegLeft, kLower, {x, 0.f, back}, {1, 0, 0})), 1, true);
		leg(BoneId(AddBone(g, AvatarPart::LegRight, kLower, {-x, 0.f, back}, {1, 0, 0})), -1, true);
		break;
	}
	case BodyPlan::Quadruped: { // fauve ou loup : dos souple, cuisses, pattes à coussinets
		const auto [fur, pale] = PaintsOf(a, "primary", "secondary");
		const float back = 0.70f * len;
		AddEllipsoid(g, lower, {0, -0.13f, 0.0f}, {0.205f * hips, 0.215f, 0.20f * wide}, fur, 12, 7);
		AddEllipsoid(g, lower, {0, -0.19f, -0.05f}, {0.150f * hips, 0.170f, 0.17f * wide}, pale, 10, 6);
		AddFrustum(g, lower, {0, -0.13f, 0.05f}, {0, -0.10f, back * 0.55f}, 0.185f * hips, 0.158f * hips, 12, fur, 1.f, 0.f, false, false);
		AddFrustum(g, lower, {0, -0.10f, back * 0.55f}, {0, -0.12f, back}, 0.158f * hips, 0.185f * hips, 12, fur, 1.f, 0.f, false, false);
		AddEllipsoid(g, lower, {0, -0.10f, back * 0.55f}, {0.161f * hips, 0.161f * hips, 0.09f}, fur, 12, 7); // couvre la jonction du dos
		AddEllipsoid(g, lower, {0, -0.12f, back}, {0.195f * hips, 0.195f, 0.17f * wide}, fur, 12, 7);
		const auto leg = [&](BoneId b, int side, bool hind) {
			const float bend = hind ? 0.085f : -0.015f, t = wide;
			AddFrustum(g, b, {0, ground * 0.46f, hind ? -0.05f : 0.f}, {0, -0.14f, 0.f}, 0.060f * t, hind ? 0.105f * t : 0.085f * t, 10, fur);
			AddEllipsoid(g, b, {0, -0.13f, hind ? 0.01f : 0.f}, {0.092f * t, 0.160f, (hind ? 0.145f : 0.105f) * t}, fur, 10, 6);
			AddFrustum(g, b, {0, ground * 0.78f, bend}, {0, ground * 0.44f, hind ? -0.05f : 0.f}, 0.043f * t, 0.062f * t, 8, fur);
			AddFrustum(g, b, {0, ground + 0.05f, 0}, {0, ground * 0.80f, bend}, 0.047f * t, 0.044f * t, 8, pale);
			AddPaw(g, b, ground, 0.075f * t, pale, claw);
			guide(b, side, {{0, 0, 0}, {0, ground * 0.45f, hind ? -0.05f : 0.f}, {0, ground * 0.79f, bend}, {0, ground + 0.08f, 0}}, {0.11f * t, 0.062f * t, 0.045f * t, 0.048f * t});
		};
		pair([&](BoneId b, int side) { leg(b, side, false); });
		const float x = rg.pivotLegX * open;
		leg(BoneId(AddBone(g, AvatarPart::LegLeft, kLower, {x, 0.f, back}, {1, 0, 0})), 1, true);
		leg(BoneId(AddBone(g, AvatarPart::LegRight, kLower, {-x, 0.f, back}, {1, 0, 0})), -1, true);
		break;
	}
	case BodyPlan::Lamia:
	case BodyPlan::Merfolk: {
		const bool fish = rg.plan == BodyPlan::Merfolk;
		const auto [main, belly] = PaintsOf(a, "primary", "secondary");
		std::vector<FVector3> pts;
		std::vector<float> radii;
		if (fish) {
			pts = {{0, 0.05f, 0}, {0, -0.14f, -0.01f}, {0, -0.3f, 0.02f}, {0, ground * 0.72f, 0.10f}, {0, ground + 0.11f, 0.24f * len}, {0, ground + 0.06f, 0.42f * len}};
			radii = {w * 1.02f, w * 1.08f, w * 0.92f, w * 0.66f, w * 0.42f, w * 0.26f};
		} else {
			pts = {{0, 0.05f, 0}, {0, -0.16f, -0.02f}, {0, ground * 0.62f, -0.02f}, {0.02f, ground + 0.15f, 0.12f}, {0.13f, ground + 0.12f, 0.38f},
				   {0.10f, ground + 0.10f, 0.66f}, {-0.10f, ground + 0.085f, 0.92f}, {-0.16f, ground + 0.07f, 1.20f}, {0.0f, ground + 0.055f, 1.46f}, {0.14f, ground + 0.045f, 1.70f}};
			for (size_t i = 4; i < pts.size(); ++i)
				pts[i].x *= open * open * 1.0f, pts[i].z = 0.12f + (pts[i].z - 0.12f) * len;
			radii = {w * 1.02f, w * 1.1f, w * 0.98f, w * 0.86f, w * 0.72f, w * 0.6f, w * 0.48f, w * 0.36f, w * 0.24f, w * 0.1f};
		}
		TubeStyle st;
		st.sides = 10;
		st.stiffness = 0.75f;
		st.squash = 0.86f;
		st.wave = fish ? 0.05f : 0.07f;
		st.waveSpeed = fish ? 2.2f : 1.6f;
		st.grounded = !fish;
		st.vertical = fish;
		AddTube(g, lower, pts, radii, st, [&](int i) { return i % 2 ? belly : main; });
		const int chain = int(g.chains.size()) - 1;
		if (fish) { // nageoire caudale : deux palmes, et deux petites aux hanches
			const Paint fin = a.rig.lower.ownColors || !a.rig.lower.accentRole.empty() ? belly : MakePaint(a, "accent", "primary");
			for (int s = -1; s <= 1; s += 2) {
				const float z = 0.42f * len;
				const FVector3 root{0, ground + 0.06f, z - 0.02f}, tip{float(s) * 0.34f * open, ground + 0.05f, z + 0.26f}, mid{float(s) * 0.05f, ground + 0.06f, z + 0.18f};
				const size_t first = g.quads.size();
				AddSail(g, lower, root, mid, tip, tip, fin);
				BindFrom(g, first, chain, 1.f);
				for (size_t i = first; i < g.quads.size(); ++i)
					for (size_t k = 0; k < 4; ++k)
						if (g.quads[i].p[k] == root)
							g.quads[i].t[k] = 0.95f;
				AddSail(g, lower, {float(s) * w * 0.86f, -0.05f, 0.f}, {float(s) * w * 0.98f, -0.20f, 0.02f}, {float(s) * (w + 0.13f * open), -0.25f, 0.10f}, {float(s) * (w + 0.13f * open), -0.25f, 0.10f}, fin);
			}
		}
		guide(lower, 0, pts, radii, chain, {0.f, 1.f, -0.3f});
		break;
	}
	case BodyPlan::Arachnid: {
		const auto [main, belly] = PaintsOf(a, "primary", "secondary");
		const float z = 0.62f * len, r = 0.33f * wide;
		AddEllipsoid(g, lower, {0, -0.10f, 0.06f}, {0.25f * hips, 0.17f, 0.26f}, main, 10, 6);
		AddEllipsoid(g, lower, {0, -0.02f, z}, {r, 0.28f * wide, 0.40f * len}, main, 12, 8);
		AddEllipsoid(g, lower, {0, -0.02f + 0.15f * wide, z + 0.04f}, {0.13f * wide, 0.15f * wide, 0.2f * len}, a.rig.lower.ownColors ? belly : MakePaint(a, "accent", "primary"), 8, 4);
		AddFrustum(g, lower, {0, -0.06f, z + 0.36f * len}, {0, -0.02f, z + 0.36f * len + 0.12f}, 0.07f * wide, 0.f, 6, belly);
		// Pattes en deux articles ; les groupes alternent comme chez une vraie araignée.
		const int row = limbs / 2;
		for (int s = -1; s <= 1; s += 2)
			for (int k = 0; k < row; ++k) {
				const float u = row == 1 ? 0.5f : float(k) / float(row - 1), fan = (0.95f - 1.86f * u) * std::min(open, 1.2f); // vers l'avant … vers l'arrière
				const float reach = (0.42f + 0.12f * std::fabs(u - 0.5f) * 2.f) * (0.55f + 0.45f * open);
				const int b = AddBone(g, (k + (s > 0 ? 0 : 1)) % 2 == 0 ? AvatarPart::LegRight : AvatarPart::LegLeft, kLower, {float(s) * 0.17f * hips, -0.10f, -0.10f + 0.30f * u},
									  {0.f, float(s) * 0.45f, ((k + (s > 0 ? 0 : 1)) % 2 == 0 ? 1.f : -1.f) * 0.10f}, {0.f, float(s) * fan, 0.f});
				const FVector3 knee{float(s) * reach, 0.24f, 0}, foot{float(s) * (reach + 0.27f * open), ground + 0.10f, 0};
				AddFrustum(g, BoneId(b), {0, 0, 0}, knee, 0.05f * wide, 0.036f * wide, 6, main);
				AddFrustum(g, BoneId(b), knee, foot, 0.036f * wide, 0.f, 6, belly);
				guide(BoneId(b), s, {{0, 0, 0}, knee, foot}, {0.05f * wide, 0.036f * wide, 0.004f});
			}
		break;
	}
	case BodyPlan::Scorpion: { // carapace basse, anneaux, queue dressée au dard luisant
		const auto [shell, joint] = PaintsOf(a, "primary", "secondary");
		AddEllipsoid(g, lower, {0, -0.10f, 0.02f}, {0.24f * hips, 0.16f, 0.24f}, shell, 12, 7);
		const int rings = 5;
		for (int k = 0; k < rings; ++k) {
			const float u = float(k) / float(rings - 1);
			AddEllipsoid(g, lower, {0, -0.17f, (0.20f + 0.13f * float(k)) * len}, {(0.255f - 0.085f * u) * wide, (0.125f - 0.030f * u) * wide, 0.105f * len}, k % 2 ? joint : shell, 12, 6);
		}
		std::vector<FVector3> pts;
		std::vector<float> radii;
		for (int i = 0; i < 11; ++i) {
			const float t = float(i) / 10.f, an = -0.5f + 3.1f * t;
			pts.push_back({0, -0.17f + (0.40f * (1.f - std::cos(an)) - 0.05f) * (0.6f + 0.4f * len), (0.74f + 0.38f * std::sin(an) + 0.10f * std::sin(t * kPi)) * len});
			radii.push_back((0.085f - 0.036f * t) * wide * (i % 2 ? 1.f : 0.80f));
		}
		TubeStyle st;
		st.sides = 8, st.stiffness = 0.85f, st.wave = 0.02f;
		AddTube(g, lower, pts, radii, st, [&](int i) { return i % 2 ? joint : shell; });
		const int chain = int(g.chains.size()) - 1;
		const size_t first = g.quads.size();
		const FVector3 dir = (pts[10] - pts[9]).Normalized(), bulb = pts[10] + dir * 0.05f;
		AddEllipsoid(g, lower, bulb, FVector3(0.070f * wide), shell, 10, 6);
		AddFrustum(g, lower, bulb + dir * 0.045f, bulb + dir * 0.165f - FVector3{0, 0.05f, 0}, 0.026f * wide, 0.f, 7, Glow(a, 1.2f));
		BindFrom(g, first, chain, 1.f);
		guide(lower, 0, pts, radii, chain, {0.f, 0.f, 1.f});
		const int row = limbs / 2;
		for (int s = -1; s <= 1; s += 2) {
			for (int k = 0; k < row; ++k)
				jointed(s, 0.19f * wide, (0.08f + 0.44f * float(k) / float(std::max(row - 1, 1))) * len, -0.17f, (0.55f - 1.2f * float(k) / float(std::max(row - 1, 1))) * open, (k + (s > 0)) % 2 == 0, 0.50f * (0.5f + 0.5f * open), 0.13f, 0.036f * wide, shell, joint);
			pincer(s, {float(s) * 0.17f * hips, -0.12f, -0.14f}, 0.10f + 0.30f * open, 0.95f * wide, shell, joint);
		}
		break;
	}
	case BodyPlan::Crab: { // large carapace bombée, pinces devant, pattes de côté
		const auto [shell, pale] = PaintsOf(a, "accent", "secondary");
		AddEllipsoid(g, lower, {0, -0.13f, 0.04f}, {0.44f * wide, 0.17f, 0.30f * wide}, shell, 16, 8);
		AddEllipsoid(g, lower, {0, -0.20f, 0.03f}, {0.40f * wide, 0.13f, 0.27f * wide}, pale, 14, 6);
		for (int k = -3; k <= 3; ++k) { // picots du bord
			const float an = float(k) * 0.42f;
			const FVector3 d{std::sin(an), 0, -std::cos(an)};
			const FVector3 at{d.x * 0.42f * wide, -0.13f, 0.04f + d.z * 0.285f * wide};
			AddFrustum(g, lower, at, at + d * 0.055f + FVector3{0, 0.012f, 0}, 0.024f, 0.f, 5, shell);
		}
		const int row = limbs / 2;
		for (int s = -1; s <= 1; s += 2) {
			for (int k = 0; k < row; ++k) {
				const float u = float(k) / float(std::max(row - 1, 1));
				jointed(s, 0.34f * wide, -0.02f + 0.22f * u, -0.18f, (0.18f - 0.75f * u) * open, (k + (s > 0)) % 2 == 0, 0.42f * (0.5f + 0.5f * open), 0.12f, 0.040f * wide, shell, pale);
			}
			pincer(s, {float(s) * 0.30f * wide, -0.15f, -0.16f}, 0.10f * open, 1.25f * wide, shell, pale);
		}
		break;
	}
	case BodyPlan::Insect: { // thorax, abdomen rayé, six pattes fines
		const auto [main, stripe] = PaintsOf(a, "primary", "accent");
		AddEllipsoid(g, lower, {0, -0.09f, 0.05f}, {0.22f * hips, 0.16f, 0.22f}, main, 12, 7);
		AddFrustum(g, lower, {0, -0.08f, 0.20f}, {0, -0.06f, 0.34f * len}, 0.075f * wide, 0.085f * wide, 8, stripe);
		for (int k = 0; k < 6; ++k) {
			const float u = float(k) / 5.f, r = 0.075f + 0.165f * std::sin(kPi * (0.20f + 0.70f * u));
			AddEllipsoid(g, lower, {0, -0.03f - 0.07f * u * u, (0.38f + 0.56f * u) * len}, {r * wide, r * 0.92f * wide, 0.092f * len}, k % 2 ? stripe : main, 12, 6);
		}
		guide(lower, 0, {{0, -0.08f, 0.24f}, {0, -0.04f, 0.60f * len}, {0, -0.10f, 0.96f * len}}, {0.09f * wide, 0.23f * wide, 0.09f * wide}, -1, {0.f, 1.f, 0.f});
		const int row = limbs / 2;
		for (int s = -1; s <= 1; s += 2)
			for (int k = 0; k < row; ++k) {
				const float u = float(k) / float(std::max(row - 1, 1));
				jointed(s, 0.15f * hips, -0.09f + 0.24f * u, -0.12f, (0.72f - 1.45f * u) * open, (k + (s > 0)) % 2 == 0, 0.58f * (0.5f + 0.5f * open), 0.20f, 0.028f * wide, main, stripe);
			}
		break;
	}
	case BodyPlan::Centipede: { // anneaux qui descendent du bassin puis courent au sol, une paire de pattes chacun
		const auto [shell, joint] = PaintsOf(a, "primary", "accent");
		std::vector<FVector3> line = Curve({{0, -0.02f, 0}, {0, ground * 0.55f, -0.04f}, {0, ground + 0.20f, 0.16f}, {0.10f * open, ground + 0.15f, 0.55f * len}, {-0.10f * open, ground + 0.14f, 1.f * len}, {0.f, ground + 0.13f, 1.40f * len}}, limbs + 3);
		std::vector<float> radii;
		for (size_t i = 0; i < line.size(); ++i) {
			const float u = float(i) / float(line.size() - 1), r = (0.205f - 0.110f * u) * wide;
			radii.push_back(r);
			const FVector3 d = (line[std::min(i + 1, line.size() - 1)] - line[i ? i - 1 : 0]).Normalized();
			const size_t first = g.quads.size();
			AddEllipsoid(g, lower, {0, 0, 0}, {r * 1.08f, r * 0.74f, r * 0.80f + 0.02f}, i % 2 ? Tinted(shell, 0.86f) : shell, 12, 6);
			TransformFrom(g, first, {std::asin(std::clamp(-d.y, -1.f, 1.f)), std::atan2(d.x, d.z), 0.f}, line[i]);
			if (i < 2)
				continue;
			for (int s = -1; s <= 1; s += 2) {
				const bool even = (i + size_t(s > 0)) % 2 == 0;
				const int b = AddBone(g, even ? AvatarPart::LegRight : AvatarPart::LegLeft, kLower, line[i] + FVector3{float(s) * r * 0.85f, 0, 0}, {0.f, float(s) * 0.55f, 0.f}, {0.f, float(s) * (0.25f - 0.6f * u), 0.f});
				const FVector3 knee{float(s) * 0.11f * open, 0.05f, 0}, foot{float(s) * 0.20f * open, ground - line[i].y, 0};
				AddFrustum(g, BoneId(b), {0, 0, 0}, knee, 0.022f * wide, 0.017f * wide, 5, joint);
				AddFrustum(g, BoneId(b), knee, foot, 0.017f * wide, 0.f, 5, joint);
			}
		}
		for (int s = -1; s <= 1; s += 2) // deux filets au bout
			AddFrustum(g, lower, line.back(), line.back() + FVector3{float(s) * 0.09f, 0.04f, 0.20f}, 0.018f, 0.f, 5, joint);
		guide(lower, 0, line, radii, -1, {0.f, 1.f, 0.f});
		break;
	}
	case BodyPlan::Octopus: { // manteau court, tentacules à ventouses
		const auto [skin, sucker] = PaintsOf(a, "primary", "secondary");
		AddEllipsoid(g, lower, {0, -0.06f, 0}, {0.235f * hips, 0.17f, (depth + 0.09f) * wide}, skin, 14, 7);
		for (int k = 0; k < limbs; ++k) {
			const float an = 2.f * kPi * (float(k) + 0.5f) / float(limbs), curl = k % 2 ? 1.f : -1.f;
			const FVector3 d{std::sin(an), 0, std::cos(an)}, side{d.z, 0, -d.x};
			std::vector<FVector3> pts;
			std::vector<float> radii;
			for (int i = 0; i < 9; ++i) {
				const float t = float(i) / 8.f, out = (0.09f + (0.10f * t + 0.62f * std::pow(t, 1.5f)) * 0.95f * len) * (0.45f + 0.55f * open);
				const float y = -0.08f + (ground + 0.05f + 0.08f) * std::min(1.f, 1.18f * std::sin(std::min(t * 1.55f, 1.f) * kPi * 0.5f)) + 0.12f * std::pow(std::max(0.f, t - 0.78f) / 0.22f, 2.f);
				pts.push_back(d * out + side * (curl * 0.15f * std::sin(t * kPi * 1.4f) * t) + FVector3{0, std::max(y, ground + 0.045f), 0});
				radii.push_back((0.078f * (1.f - 0.82f * t) + 0.004f) * wide);
			}
			TubeStyle st;
			st.sides = 7, st.stiffness = 0.65f, st.wave = 0.05f, st.waveSpeed = 1.4f + 0.1f * float(k % 3), st.phase = float(k) * 0.9f, st.grounded = true;
			AddTube(g, lower, pts, radii, st, [&](int i) { return i >= 7 ? sucker : skin; });
			const int chain = int(g.chains.size()) - 1;
			for (int i = 2; i < 8 && g.lod == 0; ++i) { // ventouses, côté extérieur
				const size_t first = g.quads.size();
				AddEllipsoid(g, lower, pts[size_t(i)] + (d + FVector3{0, 0.55f, 0}).Normalized() * (radii[size_t(i)] * 0.86f), FVector3(radii[size_t(i)] * 0.34f), sucker, 6, 3);
				BindFrom(g, first, chain, float(i) / 8.f);
			}
			guide(lower, std::fabs(d.x) < 0.15f ? 0 : d.x > 0.f ? 1 : -1, pts, radii, chain, d);
		}
		break;
	}
	case BodyPlan::Avian: {
		const auto [main, scale] = PaintsOf(a, "primary", "accent");
		AddEllipsoid(g, lower, {0, -0.03f, 0.01f}, {0.25f * hips, 0.13f, depth + 0.05f}, main, 10, 5);
		pair([&, main = main, scale = scale](BoneId p, int side) {
			AddFrustum(g, p, {0, ground * 0.48f, 0.05f}, {0, 0.02f, 0}, 0.045f * wide, 0.125f * wide, 8, main);
			AddFrustum(g, p, {0, ground + 0.03f, 0}, {0, ground * 0.48f, 0.05f}, 0.026f * wide, 0.036f * wide, 6, scale);
			for (int k = -1; k <= 1; ++k)
				AddFrustum(g, p, {0, ground + 0.03f, 0}, {float(k) * 0.085f, ground + 0.012f, -0.17f}, 0.026f * wide, 0.f, 4, scale);
			AddFrustum(g, p, {0, ground + 0.03f, 0}, {0, ground + 0.012f, 0.11f}, 0.024f * wide, 0.f, 4, scale);
			guide(p, side, {{0, 0, 0}, {0, ground * 0.48f, 0.05f}, {0, ground + 0.04f, 0}}, {0.115f * wide, 0.040f * wide, 0.028f * wide});
		});
		break;
	}
	case BodyPlan::Reptilian: {
		const auto [main, belly] = PaintsOf(a, "primary", "secondary");
		AddChamfer(g, lower, {-0.25f * hips, -0.10f, -depth}, {0.25f * hips, 0.04f, depth}, main);
		pair([&, main = main, belly = belly](BoneId p, int side) { // cuisse, jarret, patte
			AddFrustum(g, p, {0, ground * 0.45f, -0.06f}, {0, 0.02f, 0}, 0.085f * wide, 0.13f * wide, 8, main);
			AddFrustum(g, p, {0, ground * 0.78f, 0.08f}, {0, ground * 0.42f, -0.06f}, 0.055f * wide, 0.088f * wide, 8, main);
			AddFrustum(g, p, {0, ground + 0.05f, -0.01f}, {0, ground * 0.80f, 0.08f}, 0.055f * wide, 0.058f * wide, 8, belly);
			AddClawFoot(g, p, ground, 0.085f * wide, main, claw, 3);
			guide(p, side, {{0, 0, 0}, {0, ground * 0.44f, -0.06f}, {0, ground * 0.79f, 0.08f}, {0, ground + 0.08f, 0}}, {0.12f * wide, 0.085f * wide, 0.056f * wide, 0.055f * wide});
		});
		break;
	}
	case BodyPlan::Satyr:
	case BodyPlan::Beast: { // jarret en arrière ; sabot fendu ou patte griffue
		const bool goat = rg.plan == BodyPlan::Satyr;
		const auto [fur, pale] = goat ? PaintsOf(a, "hair", "leather") : PaintsOf(a, "primary", "secondary");
		AddEllipsoid(g, lower, {0, -0.03f, 0}, {0.235f * hips, 0.12f, (depth + 0.02f) * wide}, fur, 12, 6);
		pair([&, fur = fur, pale = pale](BoneId p, int side) {
			const FVector3 knee{0, ground * 0.42f, -0.065f}, hock{0, ground * 0.72f, 0.095f}, ankle{0, ground + 0.085f, 0.005f};
			AddFrustum(g, p, knee, {0, 0.02f, 0}, 0.078f * wide, 0.130f * wide, 12, fur);
			AddEllipsoid(g, p, knee, FVector3(0.079f * wide), fur, 10, 6);
			AddFrustum(g, p, hock, knee, 0.050f * wide, 0.076f * wide, 10, fur);
			AddEllipsoid(g, p, hock, FVector3(0.051f * wide), fur, 8, 5);
			AddFrustum(g, p, ankle, hock, 0.046f * wide, 0.049f * wide, 10, goat ? Tinted(fur, 0.86f) : pale);
			if (goat) {
				if (g.lod == 0) // fanons au-dessus du sabot
					for (int k = 0; k < 6; ++k) {
						const float an = 2.f * kPi * float(k) / 6.f;
						const FVector3 d{std::sin(an), 0, std::cos(an)};
						AddFin(g, p, ankle + d * (0.040f * wide) + FVector3{0, 0.05f, 0}, ankle + d * (0.050f * wide), ankle + d * (0.074f * wide) - FVector3{0, 0.03f, 0}, 0.018f, fur);
					}
				for (int s = -1; s <= 1; s += 2)
					AddFrustum(g, p, {float(s) * 0.026f * wide, ground, -0.030f}, {float(s) * 0.020f * wide, ground + 0.10f, 0.f}, 0.046f * wide, 0.032f * wide, 8, pale);
			} else {
				AddPaw(g, p, ground, 0.086f * wide, pale, claw);
			}
			guide(p, side, {{0, 0, 0}, knee, hock, ankle}, {0.115f * wide, 0.079f * wide, 0.051f * wide, 0.047f * wide});
		});
		break;
	}
	case BodyPlan::Slime: { // gelée translucide, noyau et bulles
		auto [gel, core] = PaintsOf(a, "accent", "glow");
		core.mat = MaterialType::Emissive, core.emission = 0.8f;
		const Paint solid = Tinted(gel, 0.80f);
		gel.mat = MaterialType::Glass, gel.pattern = PatternType::None, gel.color.a = 165;
		const float r = 0.36f * wide, mid = ground * 0.62f;
		AddEllipsoid(g, lower, {0, mid, 0}, {r, -mid * 0.98f, r * 0.94f}, gel, 18, 10);
		AddEllipsoid(g, lower, {0, ground + 0.045f, 0.02f}, {r * (1.f + 0.28f * open), 0.045f, r * (0.96f + 0.28f * open)}, solid, 18, 4);
		AddEllipsoid(g, lower, {0, mid * 1.12f, 0}, FVector3(0.085f * wide), core, 10, 6);
		for (int k = 0; k < 7; ++k) {
			const float an = float(k) * 2.4f, rr = r * (0.42f + 0.07f * float(k % 4));
			AddEllipsoid(g, lower, {std::sin(an) * rr, ground * (0.32f + 0.085f * float(k)), std::cos(an) * rr}, FVector3(0.018f + 0.007f * float(k % 3)), solid, 7, 4);
		}
		for (int k = 0; k < 4; ++k) { // gouttes qui s'écartent
			const float an = float(k) * 1.7f + 0.5f, rr = r * (1.24f + 0.34f * open);
			AddEllipsoid(g, lower, {std::sin(an) * rr, ground + 0.026f, std::cos(an) * rr}, {0.050f, 0.026f, 0.045f}, solid, 9, 4);
		}
		guide(lower, 0, {{0, -0.08f, 0}, {0, mid, 0}, {0, ground + 0.06f, 0}}, {0.18f * wide, r, r}, -1);
		break;
	}
	case BodyPlan::Ghost: { // le corps s'effile et ne touche pas le sol
		const auto [veil, edge] = PaintsOf(a, "primary", "secondary");
		const std::vector<FVector3> pts = Curve({{0, 0.05f, 0}, {0, ground * 0.30f, -0.01f}, {0, ground * 0.62f, 0.06f}, {0.03f * open, ground * 0.84f, 0.20f * len}, {-0.04f * open, ground * 0.86f, 0.42f * len}}, 9);
		std::vector<float> radii;
		for (size_t i = 0; i < pts.size(); ++i) {
			const float t = float(i) / float(pts.size() - 1);
			radii.push_back(std::max(w * (1.04f + 0.30f * std::sin(t * 2.4f) - 1.20f * t * t), 0.006f));
		}
		TubeStyle st;
		st.sides = 10, st.stiffness = 0.5f, st.wave = 0.07f, st.waveSpeed = 1.5f, st.squash = 0.90f;
		AddTube(g, lower, pts, radii, st, [&](int i) { return i >= 6 ? edge : veil; });
		const int chain = int(g.chains.size()) - 1;
		for (int k = 0; k < Fine(g, 9, 6, 0); ++k) { // lambeaux
			const float an = 2.f * kPi * float(k) / 9.f, t = 0.42f + 0.05f * float(k % 3);
			const FVector3 d{std::sin(an), 0, std::cos(an)}, at = pts[size_t(t * 8.f)] + d * (radii[size_t(t * 8.f)] * 0.96f);
			const size_t first = g.quads.size();
			AddStrand(g, lower, {at + FVector3{0, 0.05f, 0}, at + d * (0.045f * open) - FVector3{0, 0.09f, 0}, at + d * (0.075f * open) - FVector3{0, 0.20f * len, -0.03f}}, {d}, {0.050f * wide, 0.044f * wide, 0.002f}, 0.007f, k % 2 ? edge : veil);
			BindFrom(g, first, chain, t);
		}
		guide(lower, 0, pts, radii, chain);
		break;
	}
	case BodyPlan::Dryad: { // tronc, racines qui courent au sol, feuilles
		auto [bark, leaf] = PaintsOf(a, "leather", "primary");
		bark.grain = Grain::Leather;
		const float low = ground * 0.62f;
		AddLoft(g, lower, {{low, 0.150f * wide, 0.130f * wide, 0, 0, 2.3f}, {ground * 0.34f, 0.135f * wide, 0.115f * wide, 0, 0, 2.3f}, {-0.03f, 0.215f * hips, (depth + 0.01f) * wide, 0, 0, 2.5f}, {0.045f, 0.19f * hips, depth * 0.9f * wide, 0, 0, 2.5f}}, bark);
		for (int k = 0; k < limbs; ++k) {
			const float an = 2.f * kPi * (float(k) + 0.35f) / float(limbs), bend = (k % 2 ? 0.16f : -0.13f);
			const FVector3 d{std::sin(an), 0, std::cos(an)}, side{d.z, 0, -d.x};
			const float reach = (0.36f + 0.09f * float(k % 3)) * len * (0.5f + 0.5f * open);
			const std::vector<FVector3> pts = Curve({d * (0.05f * wide) + FVector3{0, low * 0.55f, 0}, d * (0.13f * wide) + FVector3{0, low * 1.12f, 0}, d * (0.13f + reach * 0.45f) + side * (bend * 0.5f) + FVector3{0, ground + 0.06f, 0}, d * (0.13f + reach) + side * bend + FVector3{0, ground + 0.016f, 0}}, Fine(g, 9, 6, 4));
			std::vector<float> radii;
			for (size_t i = 0; i < pts.size(); ++i)
				radii.push_back((0.072f * (1.f - 0.86f * float(i) / float(pts.size() - 1)) + 0.004f) * wide);
			TubeStyle st;
			st.soft = false, st.sides = 7;
			AddTube(g, lower, pts, radii, st, [&](int i) { return i % 2 ? Tinted(bark, 0.90f) : bark; });
			guide(lower, std::fabs(d.x) < 0.15f ? 0 : d.x > 0.f ? 1 : -1, pts, radii, -1, {0.f, 1.f, 0.f});
			if (g.lod == 0)
				for (int f = 0; f < 2; ++f) { // rejets
					const FVector3 at = pts[size_t(3 + f * 3)], up = (FVector3{0, 1.f, 0} + side * (f ? 0.7f : -0.7f) + d * 0.3f).Normalized();
					AddStrand(g, lower, {at, at + up * 0.045f, at + up * 0.095f}, {d}, {0.006f, 0.026f, 0.002f}, 0.006f, f ? Tinted(leaf, 0.86f) : leaf);
				}
		}
		break;
	}
	case BodyPlan::Wheel: { // une grande roue dans sa fourche
		const auto [frame, light] = PaintsOf(a, "metal", "glow");
		const float r = -ground * 0.50f, half = 0.062f * wide;
		const Paint tyre = Solid(sdl3::Rgba(38, 38, 44), MaterialType::Plastic, PatternType::None, {}, 0.8f);
		AddEllipsoid(g, lower, {0, -0.03f, 0}, {0.21f * hips, 0.10f, (depth + 0.01f) * wide}, frame, 12, 6);
		const int b = int(g.bones.size());
		Bone wheel;
		wheel.parent = kLower, wheel.pivot = {0, ground + r, 0}, wheel.gain = {}, wheel.spin = std::min(0.45f / r, 4.f);
		g.bones.push_back(wheel);
		AddFrustum(g, BoneId(b), {-half, 0, 0}, {half, 0, 0}, r, r, 20, tyre);
		for (int s = -1; s <= 1; s += 2) {
			AddFrustum(g, BoneId(b), {float(s) * half, 0, 0}, {float(s) * (half + 0.014f), 0, 0}, r * 0.74f, r * 0.62f, 16, frame);
			AddFrustum(g, BoneId(b), {float(s) * (half + 0.012f), 0, 0}, {float(s) * (half + 0.022f), 0, 0}, r * 0.26f, r * 0.20f, 10, light);
			for (int k = 0; k < 5; ++k) { // rayons : la rotation se voit
				const float an = 2.f * kPi * float(k) / 5.f;
				AddFrustum(g, BoneId(b), {float(s) * (half + 0.012f), std::cos(an) * r * 0.22f, std::sin(an) * r * 0.22f}, {float(s) * (half + 0.012f), std::cos(an) * r * 0.64f, std::sin(an) * r * 0.64f}, 0.012f, 0.009f, 5, light);
			}
			const float x = float(s) * (half + 0.055f * open);
			AddFrustum(g, lower, {x, -0.05f, 0}, {x, ground + r, 0}, 0.034f * wide, 0.026f * wide, 8, frame);
			AddEllipsoid(g, lower, {x, ground + r, 0}, {0.026f, 0.050f, 0.050f}, frame, 9, 5);
			guide(lower, s, {{x, -0.05f, 0}, {x, ground + r, 0}}, {0.034f * wide, 0.026f * wide});
		}
		for (int k = 0; k < 12; ++k) { // crampons
			const float an = 2.f * kPi * float(k) / 12.f, y = std::cos(an) * r, z = std::sin(an) * r;
			AddBoxC(g, BoneId(b), -half * 0.86f, y - 0.013f, z - 0.013f, half * 0.86f, y + 0.013f, z + 0.013f, tyre);
		}
		break;
	}
	case BodyPlan::Tracks: { // châssis et deux chenilles
		const auto [hull, light] = PaintsOf(a, "metal", "accent");
		const float r = 0.13f, half = 0.32f * len, x = (0.18f + 0.06f * open) * wide;
		const Paint belt = Solid(sdl3::Rgba(44, 44, 50), MaterialType::Plastic, PatternType::None, {}, 0.85f);
		AddFrustum(g, lower, {0, ground + 0.27f, 0}, {0, -0.01f, 0}, 0.13f * wide, 0.185f * hips, 12, hull);
		AddBoxC(g, lower, -x, ground + 0.10f, -half * 0.72f, x, ground + 0.30f, half * 0.72f, hull);
		AddBoxC(g, lower, -x * 0.5f, ground + 0.16f, -half * 0.72f - 0.012f, x * 0.5f, ground + 0.22f, -half * 0.70f, light);
		for (int s = -1; s <= 1; s += 2) {
			const float c = float(s) * (x + 0.055f * wide), h = 0.065f * wide, y = ground + r;
			AddBoxC(g, lower, c - h, y - r, -half, c + h, y + r, half, belt);
			for (int e = -1; e <= 1; e += 2)
				AddFrustum(g, lower, {c - h, y, float(e) * half}, {c + h, y, float(e) * half}, r, r, 12, belt);
			for (int k = -1; k <= 1; ++k) {
				const int b = int(g.bones.size());
				Bone wheel;
				wheel.parent = kLower, wheel.pivot = {c, y, float(k) * half * 0.88f}, wheel.gain = {}, wheel.spin = 4.f;
				g.bones.push_back(wheel);
				AddFrustum(g, BoneId(b), {-h - 0.012f, 0, 0}, {h + 0.012f, 0, 0}, r * 0.66f, r * 0.66f, 10, hull);
				AddBoxC(g, BoneId(b), -h - 0.018f, -r * 0.5f, -0.012f, h + 0.018f, r * 0.5f, 0.012f, light);
			}
			const int plates = Fine(g, 9, 5, 0);
			for (int k = 0; k < plates; ++k) {
				const float z = (float(k) / float(std::max(plates - 1, 1)) * 2.f - 1.f) * half;
				AddBoxC(g, lower, c - h - 0.006f, y + r - 0.004f, z - 0.018f, c + h + 0.006f, y + r + 0.014f, z + 0.018f, Tinted(belt, 1.5f));
			}
			guide(lower, s, {{c, y + r, -half}, {c, y + r, half}}, {0.02f, 0.02f}, -1, {0.f, 1.f, 0.f});
		}
		break;
	}
	case BodyPlan::Hover: { // soucoupe portée par des anneaux de lumière
		const auto [hull, light] = PaintsOf(a, "metal", "glow");
		const float y = ground * 0.46f, r = 0.36f * wide;
		AddFrustum(g, lower, {0, y, 0}, {0, 0.f, 0}, 0.15f * wide, 0.19f * hips, 14, hull);
		AddEllipsoid(g, lower, {0, y, 0}, {r, 0.080f, r * len}, hull, 20, 7);
		AddEllipsoid(g, lower, {0, y - 0.05f, 0}, {r * 0.70f, 0.070f, r * 0.70f * len}, Tinted(hull, 0.72f), 18, 6);
		for (int k = 0; k < 10; ++k) { // feux du pourtour
			const float an = 2.f * kPi * float(k) / 10.f;
			AddEllipsoid(g, lower, {std::sin(an) * r * 0.90f, y + 0.032f, std::cos(an) * r * 0.90f * len}, FVector3(0.018f), light, 7, 4);
		}
		for (int k = 0; k < 3; ++k)
			AddHoop(g, lower, {0, y - 0.13f - 0.075f * float(k), 0}, r * (0.56f - 0.13f * float(k)), 0.011f, light, {}, 20);
		guide(lower, 0, {{0, 0, 0}, {0, y * 0.5f, 0}, {0, y, 0}}, {0.185f * hips, 0.165f * wide, r}, -1);
		break;
	}
	default: break;
	}
	AddOrnaments(g, a, set.ornaments, guides);
}

} // namespace voxelia::avatar::build
