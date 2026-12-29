#include "voxel/avatar.hpp"

#include <algorithm>
#include <iterator>
#include <cmath>
#include <initializer_list>

namespace voxel {

using math::FVector3;

namespace {

constexpr float kPi = 3.14159265358979f;

FVector3 RotateEulerXYZ(FVector3 v, const FVector3 &r) noexcept {
	if (r.x != 0.f) {
		const float c = std::cos(r.x), s = std::sin(r.x);
		v = {v.x, v.y * c - v.z * s, v.y * s + v.z * c};
	}
	if (r.y != 0.f) {
		const float c = std::cos(r.y), s = std::sin(r.y);
		v = {v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
	}
	if (r.z != 0.f) {
		const float c = std::cos(r.z), s = std::sin(r.z);
		v = {v.x * c - v.y * s, v.x * s + v.y * c, v.z};
	}
	return v;
}

float Smooth(float t) noexcept {
	t = std::clamp(t, 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}

float Fract(float x) noexcept { return x - std::floor(x); }

/// Interpolation par clés (temps croissants dans [0, 1]) avec lissage entre clés.
struct Key {
	float t, v;
};
float Keys(float c, std::initializer_list<Key> keys) noexcept {
	const Key *prev = keys.begin();
	if (c <= prev->t)
		return prev->v;
	for (const Key *k = keys.begin() + 1; k != keys.end(); ++k) {
		if (c <= k->t)
			return prev->v + (k->v - prev->v) * Smooth((c - prev->t) / std::max(k->t - prev->t, 1e-5f));
		prev = k;
	}
	return prev->v;
}

/// Écart angulaire ramené dans [−π, π] (interpolation par le plus court chemin).
float AngleDelta(float from, float to) noexcept {
	float d = std::fmod(to - from, 2.f * kPi);
	if (d > kPi)
		d -= 2.f * kPi;
	if (d < -kPi)
		d += 2.f * kPi;
	return d;
}

bool FollowsBody(AvatarPart p) noexcept { return p == AvatarPart::Head || p == AvatarPart::ArmRight || p == AvatarPart::ArmLeft; }

FVector3 &Rot(AvatarPose &p, AvatarPart part) noexcept { return p.rotation[size_t(part)]; }

/// Bras symétriques : `x` et `ry` identiques, écart `rz` miroir.
void Arms(AvatarPose &p, float rx, float rz, float ry = 0.f) {
	Rot(p, AvatarPart::ArmRight) = {rx, ry, rz};
	Rot(p, AvatarPart::ArmLeft) = {rx, -ry, -rz};
}
void Legs(AvatarPose &p, float rx, float rz) {
	Rot(p, AvatarPart::LegRight) = {rx, 0.f, rz};
	Rot(p, AvatarPart::LegLeft) = {rx, 0.f, -rz};
}

/// Battement de nage : le genou cède quand la jambe revient (`beat` de −1 à 1).
void Flutter(AvatarPose &p, float beat, float depth) {
	p.knee = {depth * (0.35f + 0.65f * std::max(0.f, beat)), depth * (0.35f + 0.65f * std::max(0.f, -beat))};
}

AvatarPose SwimPose(const AvatarInput &in) {
	AvatarPose p;
	const float t = in.time;
	const float moving = std::clamp(in.speed / 1.6f, 0.f, 1.f);
	// Sur place : nage verticale (godille des bras, pédalage des jambes).
	AvatarPose tread;
	tread.rootRotation = {-0.22f, 0.f, 0.f};
	Arms(tread, 0.55f, 0.95f + 0.3f * std::sin(t * 3.2f));
	Rot(tread, AvatarPart::LegRight) = {0.45f * std::sin(t * 3.2f), 0.f, 0.08f};
	Rot(tread, AvatarPart::LegLeft) = {-0.45f * std::sin(t * 3.2f), 0.f, -0.08f};
	Flutter(tread, std::cos(t * 3.2f), 1.f); // pédalage
	tread.elbow = {0.5f, 0.5f};
	Rot(tread, AvatarPart::Head) = {std::clamp(in.lookPitch, -0.8f, 0.8f) + 0.22f, 0.f, 0.f};
	tread.rootOffset = {0.f, 0.04f * std::sin(t * 1.7f), 0.f};

	switch (in.swim) {
	case SwimStyle::Crawl: {
		const float ph = t * 2.f * kPi * 0.75f;
		p.rootRotation = {-kPi * 0.5f + 0.08f, 0.f, 0.f};
		// Moulinet alterné : retour aérien au-dessus du dos, traction sous le corps.
		Rot(p, AvatarPart::ArmRight) = {-ph, 0.f, 0.12f};
		Rot(p, AvatarPart::ArmLeft) = {-(ph + kPi), 0.f, -0.12f};
		Rot(p, AvatarPart::Body) = {0.f, 0.32f * std::sin(ph), 0.f}; // roulis
		Rot(p, AvatarPart::LegRight) = {0.32f * std::sin(ph * 3.f), 0.f, 0.04f};
		Rot(p, AvatarPart::LegLeft) = {-0.32f * std::sin(ph * 3.f), 0.f, -0.04f};
		Flutter(p, std::cos(ph * 3.f), 0.45f);
		p.elbow = {0.15f, 0.15f};
		// Respiration sur le côté à chaque cycle.
		Rot(p, AvatarPart::Head) = {1.05f, 0.55f * std::max(0.f, std::sin(ph)), 0.f};
		break;
	}
	case SwimStyle::Backstroke: {
		const float ph = t * 2.f * kPi * 0.6f;
		// Sur le dos, tête dans le sens de la nage (locale −Z) et visage vers le ciel.
		p.rootRotation = {kPi * 0.5f - 0.08f, kPi, 0.f};
		const float stroke = std::sin(ph);
		Rot(p, AvatarPart::ArmRight) = {ph, 0.f, 0.22f};
		Rot(p, AvatarPart::ArmLeft) = {ph + kPi, 0.f, -0.22f};
		Rot(p, AvatarPart::Body) = {0.f, 0.22f * stroke, 0.f};
		Rot(p, AvatarPart::LegRight) = {0.28f * std::sin(ph * 3.f), 0.f, 0.05f};
		Rot(p, AvatarPart::LegLeft) = {-0.28f * std::sin(ph * 3.f), 0.f, -0.05f};
		Flutter(p, std::cos(ph * 3.f), 0.45f);
		Rot(p, AvatarPart::Head) = {0.08f, 0.f, 0.04f * stroke}; // menton relevé, regard au ciel
		break;
	}
	default: { // brasse
		const float c = Fract(t / 1.4f);
		p.rootRotation = {-kPi * 0.5f + 0.18f + 0.16f * Keys(c, {{0.3f, 0.f}, {0.55f, 1.f}, {0.8f, 0.f}}), 0.f, 0.f};
		const float rx = Keys(c, {{0.f, kPi}, {0.35f, kPi}, {0.65f, kPi - 1.25f}, {0.85f, 2.35f}, {1.f, kPi}});
		const float rz = Keys(c, {{0.f, 0.1f}, {0.35f, 0.1f}, {0.65f, 0.75f}, {0.85f, 0.05f}, {1.f, 0.1f}});
		Arms(p, rx, rz);
		const float pull = Keys(c, {{0.f, 0.05f}, {0.4f, 0.05f}, {0.72f, 1.1f}, {1.f, 0.05f}}); // mains ramenées sous le menton
		p.elbow = {pull, pull};
		const float spread = Keys(c, {{0.f, 0.05f}, {0.5f, 0.05f}, {0.68f, 0.6f}, {0.85f, 0.05f}});
		const float bend = Keys(c, {{0.f, 0.f}, {0.5f, 0.f}, {0.68f, 0.55f}, {0.8f, 0.f}});
		Legs(p, bend * 1.6f, spread);
		p.knee = {0.06f + bend * 2.9f, 0.06f + bend * 2.9f}; // talons ramenés, puis ciseau
		Rot(p, AvatarPart::Head) = {0.75f + 0.5f * Keys(c, {{0.3f, 0.f}, {0.55f, 1.f}, {0.8f, 0.f}}), 0.f, 0.f};
		p.rootOffset = {0.f, 0.05f * std::sin(c * 2.f * kPi), 0.f};
		break;
	}
	}
	return BlendPose(tread, p, moving);
}

AvatarPose GesturePose(const AvatarInput &in, const AvatarPose &base, float &weight) {
	AvatarPose g = base;
	const float gt = in.gestureTime;
	const float dur = AvatarGestureDuration(in.gesture);
	weight = std::min(Smooth(gt / 0.25f), Smooth((dur - gt) / 0.3f));
	switch (in.gesture) {
	case AvatarGesture::Wave: // coucou de la main droite, bras levé
		// Bras écarté, coude plié vers le haut : c'est l'avant-bras qui salue.
		Rot(g, AvatarPart::ArmRight) = {0.1f, -1.2f, 2.1f};
		g.elbow[0] = 0.85f + 0.42f * std::sin(gt * 11.f);
		Rot(g, AvatarPart::Head) = {base.rotation[size_t(AvatarPart::Head)].x, 0.15f, 0.f};
		break;
	case AvatarGesture::WaveBoth: { // grands signes des deux bras, petits sauts
		const float s = std::sin(gt * 9.f);
		Rot(g, AvatarPart::ArmRight) = {0.1f, -1.2f, 2.4f + 0.2f * s};
		Rot(g, AvatarPart::ArmLeft) = {0.1f, 1.2f, -(2.4f - 0.2f * s)};
		g.elbow = {0.5f + 0.3f * s, 0.5f - 0.3f * s};
		g.rootOffset.y += 0.06f * std::fabs(std::sin(gt * 4.5f));
		break;
	}
	case AvatarGesture::WaveSmall: // petit coucou devant soi (poignet)
		Rot(g, AvatarPart::ArmRight) = {in.firstPerson ? 1.95f : 0.85f, 0.35f * std::sin(gt * 14.f), 0.35f};
		g.elbow[0] = 1.5f;
		break;
	case AvatarGesture::EquipArmor: { // casque, plastron, jambières puis bottes
		const float k = gt / std::max(dur, 1e-3f);
		const float rx = Keys(k, {{0.f, 0.f}, {0.18f, 2.75f}, {0.3f, 2.75f}, {0.42f, 1.3f}, {0.56f, 0.4f}, {0.74f, 0.75f}, {0.9f, 0.2f}, {1.f, 0.f}});
		const float rz = Keys(k, {{0.f, 0.06f}, {0.18f, 0.35f}, {0.3f, 0.3f}, {0.42f, -0.3f}, {0.56f, 0.22f}, {0.74f, 0.1f}, {1.f, 0.06f}});
		const float bend = in.firstPerson ? 0.f : Keys(k, {{0.f, 0.1f}, {0.18f, 0.9f}, {0.3f, 0.9f}, {0.42f, 1.4f}, {0.56f, 0.7f}, {0.74f, 0.1f}, {1.f, 0.1f}});
		Arms(g, std::max(rx - 0.55f * bend, -0.2f), rz); // la main reste où l'épaule seule la menait
		g.elbow = {bend, bend};
		Rot(g, AvatarPart::Body) = {Keys(k, {{0.f, 0.f}, {0.56f, 0.f}, {0.74f, -0.6f}, {0.9f, 0.f}}), 0.f, 0.f};
		Rot(g, AvatarPart::Head) = {Keys(k, {{0.f, 0.f}, {0.18f, -0.25f}, {0.42f, -0.45f}, {0.74f, 0.2f}, {1.f, 0.f}}), 0.f, 0.f};
		break;
	}
	default: weight = 0.f; break;
	}
	return g;
}

} // namespace

const char *AvatarStateId(AvatarState s) noexcept {
	switch (s) {
	case AvatarState::Stand: return "stand";
	case AvatarState::Walk: return "walk";
	case AvatarState::Crouch: return "crouch";
	case AvatarState::Sit: return "sit";
	case AvatarState::Sleep: return "sleep";
	case AvatarState::Swim: return "swim";
	case AvatarState::FreeFall: return "freefall";
	case AvatarState::Fly: return "fly";
	case AvatarState::Climb: return "climb";
	case AvatarState::Ride: return "ride";
	default: return "?";
	}
}

const char *AvatarStateLabel(AvatarState s) noexcept {
	switch (s) {
	case AvatarState::Stand: return "Debout";
	case AvatarState::Walk: return "Marche";
	case AvatarState::Crouch: return "Accroupi";
	case AvatarState::Sit: return "Assis";
	case AvatarState::Sleep: return "Couché";
	case AvatarState::Swim: return "Nage";
	case AvatarState::FreeFall: return "Chute libre";
	case AvatarState::Fly: return "Vol";
	case AvatarState::Climb: return "Escalade";
	case AvatarState::Ride: return "Conduite";
	default: return "?";
	}
}

const char *SwimStyleId(SwimStyle s) noexcept {
	switch (s) {
	case SwimStyle::Crawl: return "crawl";
	case SwimStyle::Breaststroke: return "breaststroke";
	case SwimStyle::Backstroke: return "backstroke";
	default: return "?";
	}
}

const char *SwimStyleLabel(SwimStyle s) noexcept {
	switch (s) {
	case SwimStyle::Crawl: return "Crawl";
	case SwimStyle::Breaststroke: return "Brasse";
	case SwimStyle::Backstroke: return "Dos crawlé";
	default: return "?";
	}
}

std::optional<SwimStyle> ParseSwimStyle(std::string_view id) noexcept {
	for (uint8_t i = 0; i < uint8_t(SwimStyle::Count); ++i)
		if (id == SwimStyleId(SwimStyle(i)))
			return SwimStyle(i);
	if (id == "brasse")
		return SwimStyle::Breaststroke;
	if (id == "dos" || id == "back")
		return SwimStyle::Backstroke;
	return std::nullopt;
}

const char *AvatarGestureId(AvatarGesture g) noexcept {
	switch (g) {
	case AvatarGesture::None: return "none";
	case AvatarGesture::Wave: return "wave";
	case AvatarGesture::WaveBoth: return "wave_both";
	case AvatarGesture::WaveSmall: return "wave_small";
	case AvatarGesture::EquipArmor: return "equip_armor";
	default: return "?";
	}
}

const char *AvatarGestureLabel(AvatarGesture g) noexcept {
	switch (g) {
	case AvatarGesture::None: return "Aucun";
	case AvatarGesture::Wave: return "Coucou";
	case AvatarGesture::WaveBoth: return "Grands signes";
	case AvatarGesture::WaveSmall: return "Petit coucou";
	case AvatarGesture::EquipArmor: return "Enfiler l'armure";
	default: return "?";
	}
}

std::optional<AvatarGesture> ParseAvatarGesture(std::string_view id) noexcept {
	for (uint8_t i = 0; i < uint8_t(AvatarGesture::Count); ++i)
		if (id == AvatarGestureId(AvatarGesture(i)))
			return AvatarGesture(i);
	return std::nullopt;
}

float AvatarGestureDuration(AvatarGesture g) noexcept {
	switch (g) {
	case AvatarGesture::Wave:
	case AvatarGesture::WaveBoth: return 2.4f;
	case AvatarGesture::WaveSmall: return 1.8f;
	case AvatarGesture::EquipArmor: return 1.6f;
	default: return 0.f;
	}
}

AvatarPose BlendPose(const AvatarPose &a, const AvatarPose &b, float t) {
	t = std::clamp(t, 0.f, 1.f);
	auto angles = [t](const FVector3 &x, const FVector3 &y) {
		return FVector3{x.x + AngleDelta(x.x, y.x) * t, x.y + AngleDelta(x.y, y.y) * t, x.z + AngleDelta(x.z, y.z) * t};
	};
	AvatarPose r;
	for (size_t i = 0; i < kAvatarParts; ++i)
		r.rotation[i] = angles(a.rotation[i], b.rotation[i]);
	r.rootRotation = angles(a.rootRotation, b.rootRotation);
	r.rootOffset = a.rootOffset + (b.rootOffset - a.rootOffset) * t;
	for (size_t i = 0; i < r.knee.size(); ++i) {
		r.knee[i] = a.knee[i] + (b.knee[i] - a.knee[i]) * t;
		r.elbow[i] = a.elbow[i] + (b.elbow[i] - a.elbow[i]) * t;
	}
	return r;
}

AvatarPose ComputeAvatarPose(const AvatarInput &in) {
	AvatarPose p;
	const float t = in.time;
	const float pitch = std::clamp(in.lookPitch, -1.2f, 1.2f);
	const float idle = std::sin(t * 1.6f);
	auto walk = [&](float ampScale, float maxAmp) {
		const float amp = std::clamp(in.speed / 4.3f, 0.f, maxAmp) * ampScale;
		const float s = std::sin(in.walkPhase);
		return std::pair{amp, s};
	};
	switch (in.state) {
	case AvatarState::Stand:
	case AvatarState::Walk: {
		const auto [amp, s] = walk(1.f, 1.4f);
		Legs(p, 0.f, 0.f);
		Rot(p, AvatarPart::LegRight).x = 0.75f * amp * s;
		Rot(p, AvatarPart::LegLeft).x = -0.75f * amp * s;
		// La jambe qui revient vers l'avant lève la cuisse et plie le genou ; l'autre reste presque tendue à l'appui.
		const float swing = std::cos(in.walkPhase), right = std::max(0.f, swing), left = std::max(0.f, -swing);
		Rot(p, AvatarPart::LegRight).x += 0.5f * amp * right;
		Rot(p, AvatarPart::LegLeft).x += 0.5f * amp * left;
		p.knee = {amp * (0.08f + 0.68f * right), amp * (0.08f + 0.68f * left)};
		Rot(p, AvatarPart::ArmRight) = {-0.6f * amp * s + 0.04f * idle, 0.f, 0.07f + 0.025f * idle};
		Rot(p, AvatarPart::ArmLeft) = {0.6f * amp * s + 0.04f * idle, 0.f, -0.07f - 0.025f * idle};
		const float bend = 0.12f + 0.02f * idle + 0.45f * amp * amp; // coudes serrés à la course
		p.elbow = {bend + 0.25f * amp * std::max(0.f, -s), bend + 0.25f * amp * std::max(0.f, s)};
		Rot(p, AvatarPart::Head) = {pitch, 0.f, 0.f};
		p.rootOffset.y = -0.03f * amp * std::fabs(s); // plus bas quand les jambes s'écartent
		break;
	}
	case AvatarState::Crouch: {
		const auto [amp, s] = walk(2.4f, 0.4f);
		const float swing = std::cos(in.walkPhase), right = std::max(0.f, swing), left = std::max(0.f, -swing);
		Rot(p, AvatarPart::Body) = {-0.5f, 0.f, 0.f};
		Rot(p, AvatarPart::LegRight) = {1.15f + 0.3f * amp * (s + right), 0.f, 0.06f};
		Rot(p, AvatarPart::LegLeft) = {1.15f + 0.3f * amp * (left - s), 0.f, -0.06f};
		p.knee = {1.15f + 0.3f * amp * (s + right), 1.15f + 0.3f * amp * (left - s)}; // tibias droits, pieds à plat
		Rot(p, AvatarPart::ArmRight) = {0.25f - 0.3f * amp * s, 0.f, 0.1f};
		Rot(p, AvatarPart::ArmLeft) = {0.25f + 0.3f * amp * s, 0.f, -0.1f};
		p.elbow = {0.8f, 0.8f};
		Rot(p, AvatarPart::Head) = {pitch + 0.5f, 0.f, 0.f};
		p.rootOffset = {0.f, -0.136f, 0.06f};
		break;
	}
	case AvatarState::Sit:
		Rot(p, AvatarPart::Body) = {0.06f, 0.f, 0.f};
		Legs(p, 1.9f, 0.07f); // genoux au-dessus du siège, mollets par-dessus son bord
		p.knee = {0.85f, 0.85f};
		Arms(p, 0.3f + 0.02f * idle, 0.06f); // mains sur les cuisses
		p.elbow = {0.75f, 0.75f};
		Rot(p, AvatarPart::Head) = {pitch - 0.06f, 0.f, 0.f};
		break;
	case AvatarState::Ride: // assis, bras tendus vers un volant, un guidon ou des rênes
		Rot(p, AvatarPart::Body) = {0.03f, 0.f, 0.f};
		Legs(p, 1.85f, 0.07f);
		p.knee = {0.8f, 0.8f};
		Arms(p, 1.05f + 0.01f * idle, 0.f, 0.12f);
		p.elbow = {0.3f, 0.3f};
		Rot(p, AvatarPart::Head) = {pitch - 0.03f, 0.f, 0.f};
		break;
	case AvatarState::Sleep:
		p.rootRotation = {kPi * 0.5f, 0.f, 0.f};
		Arms(p, 0.f, 0.07f + 0.015f * std::sin(t * 1.1f));
		Legs(p, 0.f, 0.03f);
		p.knee = {0.05f, 0.05f};
		p.elbow = {0.12f, 0.12f};
		Rot(p, AvatarPart::Head) = {-0.08f, 0.f, 0.f};
		p.rootOffset.y = 0.008f * std::sin(t * 1.1f); // respiration
		break;
	case AvatarState::Swim: p = SwimPose(in); break;
	case AvatarState::FreeFall: {
		const float f = std::sin(t * 9.f);
		p.rootRotation = {-1.15f, 0.f, 0.04f * std::sin(t * 2.3f)};
		Arms(p, 0.35f + 0.05f * f, 1.5f + 0.07f * f);
		Legs(p, -0.25f, 0.42f + 0.04f * std::sin(t * 7.f));
		p.knee = {0.7f + 0.05f * f, 0.7f - 0.05f * f};
		p.elbow = {0.35f, 0.35f};
		Rot(p, AvatarPart::Head) = {0.85f, 0.f, 0.f};
		break;
	}
	case AvatarState::Fly: {
		const float lean = std::clamp(in.speed / 12.f, 0.f, 1.f);
		p.rootRotation = {-0.3f * lean, 0.f, 0.f};
		Legs(p, -0.12f * lean + 0.03f * idle, 0.03f);
		p.knee = {0.12f + 0.1f * lean, 0.2f + 0.25f * lean};
		p.elbow = {0.25f, 0.25f};
		Arms(p, -0.25f * lean + 0.04f * idle, 0.12f);
		Rot(p, AvatarPart::Head) = {pitch + 0.3f * lean, 0.f, 0.f};
		break;
	}
	case AvatarState::Climb: { // escalade d'un mur : bras et jambes alternés, corps collé à la paroi
		const float cycle = std::sin(t * 7.5f), cycle2 = std::sin(t * 7.5f + kPi);
		Rot(p, AvatarPart::Body) = {-0.18f, 0.f, 0.04f * cycle};
		Rot(p, AvatarPart::ArmRight) = {2.1f + 0.3f * cycle, 0.f, 0.28f};
		Rot(p, AvatarPart::ArmLeft) = {2.1f + 0.3f * cycle2, 0.f, -0.28f};
		p.elbow = {0.75f - 0.45f * cycle, 0.75f - 0.45f * cycle2};
		Rot(p, AvatarPart::LegRight) = {0.75f - 0.45f * cycle, 0.f, 0.12f};
		Rot(p, AvatarPart::LegLeft) = {0.75f - 0.45f * cycle2, 0.f, -0.12f};
		p.knee = {1.f - 0.6f * cycle, 1.f - 0.6f * cycle2};
		Rot(p, AvatarPart::Head) = {std::clamp(pitch, -0.4f, 0.6f) + 0.22f, 0.f, 0.f};
		p.rootOffset = {0.f, 0.02f * cycle, 0.f};
		break;
	}
	default: break;
	}

	// Objet tenu (vue extérieure) : avant-bras légèrement levé.
	if (!in.firstPerson && in.holdingRight && (in.state == AvatarState::Stand || in.state == AvatarState::Walk))
		Rot(p, AvatarPart::ArmRight).x += 0.05f, p.elbow[0] += 0.5f;
	if (!in.firstPerson && in.holdingLeft && (in.state == AvatarState::Stand || in.state == AvatarState::Walk))
		Rot(p, AvatarPart::ArmLeft).x += 0.05f, p.elbow[1] += 0.5f;

	// Vue à la première personne : les bras suivent le regard et restent dans le champ.
	const bool upright = in.state == AvatarState::Stand || in.state == AvatarState::Walk || in.state == AvatarState::Crouch ||
						 in.state == AvatarState::Sit || in.state == AvatarState::Fly || in.state == AvatarState::Climb;
	if (in.firstPerson && upright) {
		const float lean = Rot(p, AvatarPart::Body).x + p.rootRotation.x;
		const float bob = 0.05f * std::sin(in.walkPhase) * std::clamp(in.speed / 4.3f, 0.f, 1.f);
		const float aim = kPi * 0.5f + pitch * 0.92f + 0.3f - lean;
		// Bras droit toujours visible (il agit) ; le gauche seulement s'il tient un objet.
		Rot(p, AvatarPart::ArmRight) = {aim + bob, 0.2f, 0.f};
		if (in.holdingLeft)
			Rot(p, AvatarPart::ArmLeft) = {aim - bob, -0.2f, 0.f};
	}

	if (in.gesture != AvatarGesture::None) {
		float w = 0.f;
		const AvatarPose g = GesturePose(in, p, w);
		if (in.firstPerson && upright && in.gesture != AvatarGesture::EquipArmor) {
			// Le bras qui salue reste visible : le coucou se fait devant soi.
			AvatarInput small = in;
			small.gesture = AvatarGesture::WaveSmall;
			float ws = 0.f;
			const AvatarPose gs = GesturePose(small, p, ws);
			p = BlendPose(p, gs, std::min(w, 1.f));
		} else {
			p = BlendPose(p, g, w);
		}
	}

	if (in.swing > 0.f && in.swing < 1.f) {
		const float k = std::sin(in.swing * kPi);
		FVector3 &arm = Rot(p, AvatarPart::ArmRight);
		arm.x += k * (in.firstPerson ? -0.75f : 1.25f);
		arm.y += k * 0.35f;
		p.elbow[0] += 0.8f * std::sin(std::min(1.f, in.swing * 1.8f) * kPi); // plié à l'armé, tendu au coup
	}
	if (in.firstPerson) // bras tendus dans le champ de vision
		p.elbow = {};
	return p;
}

// ── Géométrie ─────────────────────────────────────────────────────────────

FVector3 AvatarPivot(AvatarPart p) noexcept {
	switch (p) {
	case AvatarPart::Head: return {0.f, 0.4f, 0.f};
	case AvatarPart::Body: return {0.f, -0.25f, 0.f};
	case AvatarPart::ArmRight: return {0.375f, 0.35f, 0.f};
	case AvatarPart::ArmLeft: return {-0.375f, 0.35f, 0.f};
	case AvatarPart::LegRight: return {0.1875f, -0.25f, 0.f};
	case AvatarPart::LegLeft: return {-0.1875f, -0.25f, 0.f};
	default: return {};
	}
}

AvatarBox AvatarPartBox(AvatarPart p, float inflate) {
	AvatarBox b;
	b.part = p;
	switch (p) {
	case AvatarPart::Head:
		b.min = {-0.25f, 0.f, -0.25f};
		b.max = {0.25f, 0.5f, 0.25f};
		b.uv = {{{0, 8, 8, 16}, {16, 8, 24, 16}, {8, 0, 16, 8}, {16, 0, 24, 8}, {24, 8, 32, 16}, {8, 8, 16, 16}}};
		break;
	case AvatarPart::Body:
		b.min = {-0.25f, 0.f, -0.125f};
		b.max = {0.25f, 0.65f, 0.125f};
		b.uv = {{{16, 20, 20, 32}, {28, 20, 32, 32}, {20, 16, 28, 20}, {28, 16, 36, 20}, {32, 20, 40, 32}, {20, 20, 28, 32}}};
		break;
	case AvatarPart::ArmRight:
	case AvatarPart::ArmLeft:
		b.min = {-0.125f, -0.6f, -0.125f};
		b.max = {0.125f, 0.05f, 0.125f};
		if (p == AvatarPart::ArmRight)
			b.uv = {{{40, 20, 44, 32}, {48, 20, 52, 32}, {44, 16, 48, 20}, {48, 16, 52, 20}, {52, 20, 56, 32}, {44, 20, 48, 32}}};
		else
			b.uv = {{{32, 52, 36, 64}, {40, 52, 44, 64}, {36, 48, 40, 52}, {40, 48, 44, 52}, {52, 52, 56, 64}, {36, 52, 40, 64}}};
		break;
	case AvatarPart::LegRight:
	case AvatarPart::LegLeft:
		b.min = {-0.125f, -0.65f, -0.125f};
		b.max = {0.125f, 0.f, 0.125f};
		if (p == AvatarPart::LegRight)
			b.uv = {{{0, 20, 4, 32}, {8, 20, 12, 32}, {4, 16, 8, 20}, {8, 16, 12, 20}, {12, 20, 16, 32}, {4, 20, 8, 32}}};
		else
			b.uv = {{{16, 52, 20, 64}, {24, 52, 28, 64}, {20, 48, 24, 52}, {24, 48, 28, 52}, {28, 52, 32, 64}, {20, 52, 24, 64}}};
		break;
	default: break;
	}
	b.min = b.min - FVector3(inflate);
	b.max = b.max + FVector3(inflate);
	return b;
}

FVector3 AvatarTransform(const AvatarPose &pose, AvatarPart part, const FVector3 &local) noexcept {
	FVector3 p = RotateEulerXYZ(local, pose.rotation[size_t(part)]) + AvatarPivot(part);
	if (FollowsBody(part)) {
		const FVector3 hip = AvatarPivot(AvatarPart::Body);
		p = RotateEulerXYZ(p - hip, pose.rotation[size_t(AvatarPart::Body)]) + hip;
	}
	return RotateEulerXYZ(p, pose.rootRotation) + pose.rootOffset;
}

FVector3 AvatarHandAnchor() noexcept { return {0.f, -0.58f, 0.f}; }

// Œil à l'avant du visage (la caméra est « sur le visage »).
FVector3 AvatarEye(const AvatarPose &pose) noexcept { return AvatarTransform(pose, AvatarPart::Head, {0.f, 0.32f, -0.18f}); }

AvatarBox AvatarHeldBox(bool rightHand, bool flatItem, const std::array<float, 4> &side, const std::array<float, 4> &top, float scale, float shiftY) {
	AvatarBox b;
	b.part = rightHand ? AvatarPart::ArmRight : AvatarPart::ArmLeft;
	if (flatItem) { // plaque tenue comme un outil, dans le plan de la main
		b.min = {-0.015f, -0.94f, -0.36f};
		b.max = {0.015f, -0.50f, 0.08f};
		// Les images ont le manche en bas à gauche : demi-tour, pour que la main tienne le manche.
		const std::array<float, 4> turned{side[2], side[3], side[0], side[1]};
		b.uv = {turned, turned, turned, turned, turned, turned};
		// Faces ±X : l'image entière ; les tranches reprennent une ligne du bord.
		b.uv[2] = b.uv[3] = b.uv[4] = b.uv[5] = {side[0], side[1], side[0] + 1.f, side[1] + 1.f};
	} else {
		b.min = {-0.09f, -0.72f, -0.24f};
		b.max = {0.09f, -0.54f, -0.06f};
		b.uv = {side, side, top, top, side, side};
	}
	// Mise à l'échelle autour de la main (ancre -0.58) et avancée dans le bras.
	constexpr float kAnchor = -0.58f;
	if (scale != 1.f || shiftY != 0.f) {
		b.min = (b.min - FVector3{0.f, kAnchor, 0.f}) * scale + FVector3{0.f, kAnchor + shiftY, 0.f};
		b.max = (b.max - FVector3{0.f, kAnchor, 0.f}) * scale + FVector3{0.f, kAnchor + shiftY, 0.f};
	}
	return b;
}

Model BuildAvatarRig() {
	Model m;
	m.id = "player";
	m.format = ModelFormat::Rig;
	m.unitsPerBlock = 16.f;
	m.textureWidth = 64;
	m.textureHeight = 64;
	m.boxUv = true;
	static constexpr std::pair<AvatarPart, std::string_view> kParts[] = {
		{AvatarPart::Head, "head"},		 {AvatarPart::Body, "body"},
		{AvatarPart::ArmRight, "arm_right"}, {AvatarPart::ArmLeft, "arm_left"},
		{AvatarPart::LegRight, "leg_right"}, {AvatarPart::LegLeft, "leg_left"},
	};
	for (const auto &[part, name] : kParts) {
		ModelPart p;
		p.name = std::string(name);
		// Rig face à +Z : l'avatar procédural (face à −Z) fait demi-tour, sa droite passe à −X.
		const FVector3 pivot = AvatarPivot(part);
		p.pivot = FVector3{-pivot.x, pivot.y, -pivot.z} * 16.f; // blocs → pixels (unitsPerBlock = 16)
		const AvatarBox ab = AvatarPartBox(part);
		ModelBox b;
		// Le `from` d'un rig est **absolu** (même repère que le pivot) : pivot + boîte
		// relative. L'avatar reste centré (pieds à −0,9 bloc), comme le maillage procédural.
		b.from = FVector3{-(pivot.x + ab.max.x), pivot.y + ab.min.y, -(pivot.z + ab.max.z)} * 16.f;
		b.size = (ab.max - ab.min) * 16.f;
		// Origine du dépliage « box UV » : coin supérieur gauche de la croix de la peau.
		b.uv = {ab.uv[size_t(BoxFace::PosX)][0], ab.uv[size_t(BoxFace::PosY)][1]};
		p.boxes.push_back(std::move(b));
		m.parts.push_back(std::move(p));
	}
	return m;
}

std::vector<PartOffset> AvatarPoseForRig(const AvatarPose &pose, const Model &rig) {
	std::vector<PartOffset> out(rig.parts.size());
	constexpr float kRad2Deg = 180.f / 3.14159265358979f;
	for (size_t i = 0; i < rig.parts.size(); ++i)
		for (size_t p = 0; p < kAvatarParts; ++p)
			if (rig.parts[i].name == kAvatarPartRigNames[p]) {
				const FVector3 &r = pose.rotation[p];
				out[i].rotation = FVector3{-r.x, r.y, -r.z} * kRad2Deg;
			}
	return out;
}

void BuildAvatarBoxes(std::span<const AvatarBox> boxes, float textureWidth, float textureHeight, const AvatarPlacer &place, std::vector<ModelVertex> &out) {
	const float su = 1.f / textureWidth, sv = 1.f / textureHeight;
	// Coins (bit 0 : x, bit 1 : y, bit 2 : z ; à 1 : côté max) en sens antihoraire vu de l'extérieur, et
	// UV (bit 0 : u1, bit 1 : v1) par face, ordre +X, −X, +Y, −Y, +Z, −Z.
	static constexpr uint8_t kCorner[6][4] = {{5, 1, 3, 7}, {0, 4, 6, 2}, {6, 7, 3, 2}, {0, 1, 5, 4}, {4, 5, 7, 6}, {1, 0, 2, 3}};
	static constexpr uint8_t kUv[6][4] = {{3, 2, 0, 1}, {2, 3, 1, 0}, {2, 3, 1, 0}, {0, 1, 3, 2}, {2, 3, 1, 0}, {3, 2, 0, 1}};
	for (const AvatarBox &b : boxes) {
		std::array<FVector3, 8> corner;
		for (size_t i = 0; i < 8; ++i)
			corner[i] = place(b.part, {i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z});
		for (size_t f = 0; f < 6; ++f) {
			const FVector3 &p0 = corner[kCorner[f][0]];
			FVector3 n = (corner[kCorner[f][1]] - p0).Cross(corner[kCorner[f][2]] - p0);
			const float len = n.Length();
			n = len > 1e-8f ? n * (1.f / len) : FVector3{0.f, 1.f, 0.f};
			for (size_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
				const FVector3 &w = corner[kCorner[f][i]];
				out.push_back({w.x, w.y, w.z, n.x, n.y, n.z, (kUv[f][i] & 1 ? b.uv[f][2] : b.uv[f][0]) * su, (kUv[f][i] & 2 ? b.uv[f][3] : b.uv[f][1]) * sv});
			}
		}
	}
}

void BuildAvatarMesh(const AvatarPose &pose, const AvatarMeshOptions &options, std::vector<AvatarVertex> &out) {
	const auto arm = [](AvatarPart p) { return p == AvatarPart::ArmRight || p == AvatarPart::ArmLeft; };
	const auto slim = [&](AvatarBox b) {
		if (arm(b.part)) {
			b.min.x *= options.armThickness, b.max.x *= options.armThickness;
			b.min.z *= options.armThickness, b.max.z *= options.armThickness;
		}
		return b;
	};
	std::vector<AvatarBox> boxes;
	for (size_t i = 0; i < kAvatarParts; ++i)
		if (options.head || AvatarPart(i) != AvatarPart::Head)
			boxes.push_back(slim(AvatarPartBox(AvatarPart(i))));
	for (const AvatarBox &b : options.extras)
		if (options.head || b.part != AvatarPart::Head)
			boxes.push_back(b.max.y - b.min.y > 0.5f ? slim(b) : b); // manches d'armure : affinées avec le bras
	BuildAvatarBoxes(boxes, options.textureWidth, options.textureHeight, [&](AvatarPart part, const FVector3 &p) { return AvatarTransform(pose, part, p); }, out);
}

void BuildAvatarExtrasMesh(const Model &rig, std::span<const PartOffset> pose, std::span<const AvatarBox> boxes, float textureWidth,
						   float textureHeight, std::vector<ModelVertex> &out) {
	struct Joint {
		FVector3 rotation, offset;
		bool known = false;
	};
	std::array<Joint, kAvatarParts> joints{};
	for (size_t p = 0; p < kAvatarParts; ++p)
		for (size_t i = 0; i < rig.parts.size() && i < pose.size(); ++i)
			if (rig.parts[i].name == kAvatarPartRigNames[p]) {
				// Les boîtes sont relatives à l'articulation (épaule, cou…) : elles tournent autour d'elle.
				joints[p] = {rig.parts[i].rotation + pose[i].rotation, (rig.parts[i].pivot + pose[i].position) * (1.f / rig.unitsPerBlock), true};
				break;
			}
	std::vector<AvatarBox> kept;
	std::ranges::copy_if(boxes, std::back_inserter(kept), [&](const AvatarBox &b) { return joints[size_t(b.part)].known; });
	// Boîtes décrites face à −Z : demi-tour vers le repère du rig (+Z).
	BuildAvatarBoxes(kept, textureWidth, textureHeight, [&](AvatarPart part, const FVector3 &p) {
		const Joint &j = joints[size_t(part)];
		return RotateEuler({-p.x, p.y, -p.z}, j.rotation) + j.offset;
	}, out);
}

} // namespace voxel
