// Animations et sons d'un personnage.
#include "voxelia/avatar/clip.hpp"

#include <functional>
#include <initializer_list>

#include <core/hash.hpp>

#include "voxelia/avatar/appearance.hpp"
#include "data_io.hpp"

namespace voxelia::avatar {

using namespace data;
using voxel::AvatarPart;
using voxel::AvatarPose;
using voxel::AvatarState;

namespace {

constexpr float kPi = 3.14159265358979f, kDeg = 180.f / kPi;
using Vec3 = std::array<float, 3>;

math::FVector3 Radians(const Vec3 &v) { return {v[0] / kDeg, v[1] / kDeg, v[2] / kDeg}; }
Vec3 Degrees(const math::FVector3 &v) {
	const auto r = [](float f) { return std::round(f * kDeg * 10.f) / 10.f; };
	return {r(v.x), r(v.y), r(v.z)};
}
math::FVector3 Mix(const math::FVector3 &a, const math::FVector3 &b, float t) { return a + (b - a) * t; }

} // namespace

const char *ClipUseId(ClipUse u) noexcept {
	static constexpr std::array<const char *, size_t(ClipUse::Count)> kIds{"emote", "stand", "walk", "crouch", "sit", "sleep", "swim", "freefall", "fly", "climb", "ride", "attack"};
	return kIds[std::min(size_t(u), kIds.size() - 1)];
}
const char *KeyEaseId(KeyEase e) noexcept {
	static constexpr std::array<const char *, size_t(KeyEase::Count)> kIds{"smooth", "linear", "hold"};
	return kIds[std::min(size_t(e), kIds.size() - 1)];
}

Vec3 ClipKey::Angles(size_t track) const noexcept { return track < kWholeTrack ? rotation[track] : track == kWholeTrack ? turn : track < kTracks ? Vec3{bend[track - kHingeTrack], 0.f, 0.f} : Vec3{}; }
void ClipKey::SetAngles(size_t track, const Vec3 &angles) noexcept {
	if (track < kTracks && track >= kHingeTrack)
		bend[track - kHingeTrack] = angles[0];
	else if (track <= kWholeTrack)
		(track == kWholeTrack ? turn : rotation[track]) = angles;
}

void AvatarClip::Sort() {
	std::ranges::stable_sort(keys, {}, &ClipKey::time);
	std::ranges::stable_sort(cues, {}, &ClipCue::time);
}

void AvatarSound::SetData(std::vector<uint8_t> bytes) {
	hash = core::HashBytes(bytes.data(), bytes.size());
	data = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
}
const char *AvatarSound::Extension() const noexcept {
	const auto at = [&](size_t i, std::string_view tag) { return data && data->size() >= i + tag.size() && std::equal(tag.begin(), tag.end(), data->begin() + std::ptrdiff_t(i), [](char a, uint8_t b) { return uint8_t(a) == b; }); };
	return at(0, "RIFF") && at(8, "WAVE") ? "wav" : at(0, "OggS") ? "ogg" : "";
}
bool AvatarSound::Valid() const noexcept { return *Extension() != 0; }

// ── Lecture ──────────────────────────────────────────────────────────────────

AvatarPose SampleClip(const AvatarClip &clip, float time, const AvatarPose &base) {
	AvatarPose out = base;
	const float span = std::max(clip.duration, 0.01f);
	time = clip.loop ? time - std::floor(time / span) * span : std::clamp(time, 0.f, span);
	const auto channel = [&](uint16_t bit, auto &&value, auto &&put) {
		const ClipKey *before = nullptr, *after = nullptr, *first = nullptr, *last = nullptr;
		for (const ClipKey &k : clip.keys) {
			if (!(k.parts & bit))
				continue;
			first = first ? first : &k;
			last = &k;
			if (k.time <= time)
				before = &k;
			else if (!after)
				after = &k;
		}
		if (!first)
			return;
		float from = before ? before->time : 0.f, to = after ? after->time : 0.f;
		if (!before)
			before = clip.loop ? last : first, from = clip.loop ? last->time - span : first->time;
		if (!after)
			after = clip.loop ? first : last, to = clip.loop ? first->time + span : last->time;
		float t = to > from + 1e-5f ? std::clamp((time - from) / (to - from), 0.f, 1.f) : 0.f;
		if (before->ease == KeyEase::Smooth)
			t = t * t * (3.f - 2.f * t);
		else if (before->ease == KeyEase::Hold)
			t = 0.f;
		put(Mix(value(*before), value(*after), t));
	};
	for (size_t p = 0; p < voxel::kAvatarParts; ++p)
		channel(ClipKey::Bit(p), [p](const ClipKey &k) { return Radians(k.rotation[p]); }, [&](const math::FVector3 &v) { out.rotation[p] = v; });
	channel(ClipKey::kRoot, [](const ClipKey &k) { return Radians(k.turn); }, [&](const math::FVector3 &v) { out.rootRotation = v; });
	channel(ClipKey::kRoot, [](const ClipKey &k) { return math::FVector3{k.shift[0], k.shift[1], k.shift[2]}; }, [&](const math::FVector3 &v) { out.rootOffset = v; });
	for (size_t k = 0; k < 4; ++k)
		channel(ClipKey::Bit(ClipKey::kHingeTrack + k), [k](const ClipKey &key) { return math::FVector3{key.bend[k] / kDeg, 0.f, 0.f}; }, [&](const math::FVector3 &v) { (k < 2 ? out.elbow[k] : out.knee[k - 2]) = v.x; });
	return out;
}

AvatarPose BlendShortest(const AvatarPose &from, const AvatarPose &to, float t) {
	AvatarPose near = from;
	const auto wrap = [](math::FVector3 &a, const math::FVector3 &b) {
		for (float math::FVector3::*axis : {&math::FVector3::x, &math::FVector3::y, &math::FVector3::z})
			a.*axis = b.*axis + std::remainder(a.*axis - b.*axis, 2.f * kPi);
	};
	for (size_t p = 0; p < voxel::kAvatarParts; ++p)
		wrap(near.rotation[p], to.rotation[p]);
	wrap(near.rootRotation, to.rootRotation);
	return voxel::BlendPose(near, to, t);
}

const AvatarClip *ClipFor(std::span<const AvatarClip> clips, ClipUse use) {
	const auto it = std::ranges::find(clips, use, &AvatarClip::use);
	return it == clips.end() ? nullptr : &*it;
}

ClipUse UseOf(AvatarState s) noexcept {
	switch (s) {
	case AvatarState::Walk: return ClipUse::Walk;
	case AvatarState::Crouch: return ClipUse::Crouch;
	case AvatarState::Sit: return ClipUse::Sit;
	case AvatarState::Sleep: return ClipUse::Sleep;
	case AvatarState::Swim: return ClipUse::Swim;
	case AvatarState::FreeFall: return ClipUse::FreeFall;
	case AvatarState::Fly: return ClipUse::Fly;
	case AvatarState::Climb: return ClipUse::Climb;
	case AvatarState::Ride: return ClipUse::Ride;
	default: return ClipUse::Stand;
	}
}

AvatarPose ClipPlayer::Update(const Appearance *look, const voxel::AvatarInput &in, const AvatarPose &base, float dt, std::vector<std::string> *cues) {
	if (!look || look->clips.empty()) {
		m_emote = -1;
		return base;
	}
	AvatarPose out = base;
	const auto crossed = [&](const AvatarClip &c, float from, float to) { // instants de ]from, to]
		if (!cues || to <= from)
			return;
		for (const ClipCue &q : c.cues) {
			float at = q.time;
			if (c.loop && c.duration > 0.f && from >= 0.f)
				at += (std::floor((from - at) / c.duration) + 1.f) * c.duration;
			if (at > from && at <= to)
				cues->push_back(q.sound);
		}
	};
	constexpr float kStart = -1e-3f; // un son placé à l'instant 0 est franchi au départ
	// Posture de l'état, calée sur les pas pendant la marche.
	const ClipUse use = UseOf(in.state);
	const bool entered = use != m_use;
	if (entered)
		m_use = use, m_state = 0.f;
	if (const AvatarClip *c = ClipFor(look->clips, use)) {
		const bool steps = (in.state == AvatarState::Walk || in.state == AvatarState::Crouch) && in.speed > 0.3f;
		const float before = m_state;
		m_state = steps ? in.walkPhase / (2.f * kPi) * c->duration : m_state + dt;
		out = SampleClip(*c, m_state, base);
		crossed(*c, entered && !steps ? kStart : steps ? std::max(before, m_state - c->duration) : before, m_state);
	}
	if (in.swing > 0.f && in.swing < 1.f)
		if (const AvatarClip *c = ClipFor(look->clips, ClipUse::Attack))
			out = SampleClip(*c, in.swing * c->duration, out);
	if (in.gesture != voxel::AvatarGesture::None) // un geste du jeu passe devant
		for (const AvatarPart arm : {AvatarPart::ArmRight, AvatarPart::ArmLeft})
			out.rotation[size_t(arm)] = base.rotation[size_t(arm)];
	if (m_emote >= int(look->clips.size()))
		m_emote = -1;
	if (m_emote >= 0) {
		const AvatarClip &c = look->clips[size_t(m_emote)];
		const float before = m_fresh ? kStart : m_time;
		if (!m_fresh)
			m_time += dt;
		m_fresh = false;
		const bool moved = c.loop && in.state != AvatarState::Stand; // une boucle s'arrête dès qu'on bouge
		if (moved || (!c.loop && m_time >= c.duration))
			m_emote = -1;
		else {
			out = SampleClip(c, m_time, out);
			crossed(c, before, m_time);
		}
	}
	if (in.firstPerson) { // la caméra reste à hauteur d'œil ; hors émote, les bras restent dans le champ
		out.rootOffset = base.rootOffset, out.rootRotation = base.rootRotation;
		if (m_emote < 0)
			out.rotation = base.rotation, out.knee = base.knee, out.elbow = base.elbow;
	}
	return out;
}

// ── Modèles ──────────────────────────────────────────────────────────────────

ClipKey KeyFromPose(const AvatarPose &pose, float time) {
	ClipKey k;
	k.time = time;
	for (size_t p = 0; p < voxel::kAvatarParts; ++p)
		k.rotation[p] = Degrees(pose.rotation[p]);
	k.turn = Degrees(pose.rootRotation);
	for (const auto &[i, v] : {std::pair{0, pose.rootOffset.x}, {1, pose.rootOffset.y}, {2, pose.rootOffset.z}})
		k.shift[size_t(i)] = std::round(v * 1000.f) / 1000.f;
	for (size_t i = 0; i < k.bend.size(); ++i)
		k.bend[i] = std::round((i < 2 ? pose.elbow[i] : pose.knee[i - 2]) * kDeg * 10.f) / 10.f;
	return k;
}

namespace {

constexpr int H = 0, B = 1, R = 2, L = 3, P = 4, Q = 5; // tête, buste, bras droit et gauche, jambe droite et gauche
constexpr int M = int(ClipKey::kHingeTrack), N = M + 1, J = M + 2, K = M + 3; // coude droit et gauche, genou droit et gauche

struct Pose {
	std::initializer_list<std::pair<int, Vec3>> parts;
	std::optional<Vec3> turn{}, shift{};
};
struct Maker {
	AvatarClip clip;
	Maker &Key(float time, const Pose &pose, KeyEase ease = KeyEase::Smooth) {
		ClipKey k;
		k.time = time, k.ease = ease, k.parts = 0;
		for (const auto &[p, v] : pose.parts)
			k.SetAngles(size_t(p), v), k.parts |= ClipKey::Bit(size_t(p));
		if (pose.turn || pose.shift)
			k.parts |= ClipKey::kRoot, k.turn = pose.turn.value_or(Vec3{}), k.shift = pose.shift.value_or(Vec3{});
		clip.keys.push_back(k);
		return *this;
	}
	/// Aller-retour entre deux poses, `times` fois.
	Maker &Swing(const Pose &a, const Pose &b, float from, float step, int times) {
		for (int i = 0; i < times; ++i)
			Key(from + step * float(i), i % 2 ? b : a);
		return *this;
	}
};
struct Entry {
	ClipTemplate about;
	float duration;
	bool loop;
	std::function<void(Maker &)> make;
};

const std::vector<Entry> &Entries() {
	using U = ClipUse;
	constexpr auto E = U::Emote;
	static const std::vector<Entry> kEntries{
		{{"jumping_jacks", E}, 1.f, true, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 8}}, {L, {0, 0, -8}}, {P, {0, 0, 2}}, {Q, {0, 0, -2}}}, {}, Vec3{0, 0, 0}}).Key(0.25f, {{}, {}, Vec3{0, 0.16f, 0}}).Key(0.5f, {{{R, {0, 0, 165}}, {L, {0, 0, -165}}, {P, {0, 0, 24}}, {Q, {0, 0, -24}}}, {}, Vec3{0, -0.04f, 0}}).Key(0.75f, {{}, {}, Vec3{0, 0.16f, 0}}); }},
		{{"backflip", E}, 1.4f, false, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}, {L, {0, 0, -5}}, {N, {8, 0, 0}}, {P, {}}, {Q, {}}, {J, {}}, {K, {}}, {B, {}}}, Vec3{}, Vec3{}}).Key(0.3f, {{{R, {-50, 0, 12}}, {L, {-50, 0, -12}}, {M, {30, 0, 0}}, {N, {30, 0, 0}}, {P, {66, 0, 3}}, {Q, {66, 0, -3}}, {J, {74, 0, 0}}, {K, {74, 0, 0}}, {B, {-28, 0, 0}}}, Vec3{0, 0, 0}, Vec3{0, -0.1f, 0}}).Key(0.55f, {{{R, {170, 0, 8}}, {L, {170, 0, -8}}, {M, {4, 0, 0}}, {N, {4, 0, 0}}, {P, {115, 0, 3}}, {Q, {115, 0, -3}}, {J, {125, 0, 0}}, {K, {125, 0, 0}}, {B, {0, 0, 0}}}, Vec3{70, 0, 0}, Vec3{0, 0.75f, 0}}, KeyEase::Linear).Key(0.95f, {{{R, {50, 0, 14}}, {L, {50, 0, -14}}, {M, {45, 0, 0}}, {N, {45, 0, 0}}, {P, {80, 0, 3}}, {Q, {80, 0, -3}}, {J, {85, 0, 0}}, {K, {85, 0, 0}}}, Vec3{300, 0, 0}, Vec3{0, 0.55f, 0}}).Key(1.15f, {{{R, {30, 0, 35}}, {L, {30, 0, -35}}, {P, {54, 0, 4}}, {Q, {54, 0, -4}}, {J, {58, 0, 0}}, {K, {58, 0, 0}}, {B, {-22, 0, 0}}}, Vec3{360, 0, 0}, Vec3{0, -0.055f, 0}}).Key(1.4f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}, {L, {0, 0, -5}}, {N, {8, 0, 0}}, {P, {}}, {Q, {}}, {J, {}}, {K, {}}, {B, {}}}, Vec3{360, 0, 0}, Vec3{}}); }},
		{{"cartwheel", E}, 1.5f, false, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 150}}, {L, {0, 0, -150}}, {M, {0, 0, 0}}, {N, {0, 0, 0}}, {P, {0, 0, 4}}, {Q, {0, 0, -4}}}, Vec3{}, Vec3{}}).Key(0.5f, {{{P, {0, 0, 38}}, {Q, {0, 0, -38}}}, Vec3{0, 0, -90}, Vec3{0, -0.05f, 0}}, KeyEase::Linear).Key(0.95f, {{{P, {0, 0, 38}}, {Q, {0, 0, -38}}}, Vec3{0, 0, -240}, Vec3{0, 0, 0}}, KeyEase::Linear).Key(1.5f, {{{R, {0, 0, 10}}, {L, {0, 0, -10}}, {P, {0, 0, 4}}, {Q, {0, 0, -4}}}, Vec3{0, 0, -360}, Vec3{}}); }},
		{{"push_ups", E}, 1.4f, true, [](Maker &m) { m.Key(0.f, {{{R, {92, 0, 8}}, {L, {92, 0, -8}}, {M, {2, 0, 0}}, {N, {2, 0, 0}}, {P, {}}, {Q, {}}, {J, {}}, {K, {}}, {H, {25, 0, 0}}}, Vec3{-78, 0, 0}, Vec3{0, -0.42f, 0}}).Key(0.7f, {{{R, {4, -5, 55}}, {M, {90, 0, 0}}, {L, {4, 5, -55}}, {N, {90, 0, 0}}, {H, {30, 0, 0}}}, Vec3{-87, 0, 0}, Vec3{0, -0.70f, 0}}); }},
		{{"sit_ups", E}, 1.6f, true, [](Maker &m) { m.Key(0.f, {{{B, {}}, {R, {155, -44, -24}}, {M, {127, 0, 0}}, {L, {155, 44, 24}}, {N, {127, 0, 0}}, {P, {48, 0, 4}}, {Q, {48, 0, -4}}, {J, {96, 0, 0}}, {K, {96, 0, 0}}, {H, {-8, 0, 0}}}, Vec3{88, 0, 0}, Vec3{0, -0.76f, 0}}).Key(0.8f, {{{B, {-62, 0, 0}}, {R, {131, -47, -2}}, {M, {130, 0, 0}}, {L, {131, 47, 2}}, {N, {130, 0, 0}}, {P, {48, 0, 4}}, {Q, {48, 0, -4}}, {J, {96, 0, 0}}, {K, {96, 0, 0}}, {H, {-12, 0, 0}}}, Vec3{88, 0, 0}, Vec3{0, -0.76f, 0}}); }},
		{{"squats", E}, 1.3f, true, [](Maker &m) { m.Key(0.f, {{{R, {70, 0, 2}}, {L, {70, 0, -2}}, {M, {20, 0, 0}}, {N, {20, 0, 0}}, {P, {0, 0, 6}}, {Q, {0, 0, -6}}, {J, {}}, {K, {}}, {B, {}}}, Vec3{}, Vec3{}}).Key(0.65f, {{{R, {100, 0, 2}}, {L, {100, 0, -2}}, {M, {4, 0, 0}}, {N, {4, 0, 0}}, {P, {90, 0, 12}}, {Q, {90, 0, -12}}, {J, {95, 0, 0}}, {K, {95, 0, 0}}, {B, {-26, 0, 0}}}, Vec3{}, Vec3{0, -0.235f, 0.12f}}); }},
		{{"dance_robot", E}, 2.f, true, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 7}}, {M, {90, 0, 0}}, {L, {0, -11, -7}}, {N, {6, 0, 0}}, {H, {0, 25, 0}}, {B, {0, 12, 0}}}, {}, {}}, KeyEase::Hold).Key(0.5f, {{{R, {0, -87, 90}}, {M, {90, 0, 0}}, {L, {0, -87, -90}}, {N, {90, 0, 0}}, {H, {0, -25, 0}}, {B, {0, 0, 0}}}, {}, {}}, KeyEase::Hold).Key(1.f, {{{R, {0, 11, 7}}, {M, {6, 0, 0}}, {L, {0, 0, -7}}, {N, {90, 0, 0}}, {H, {0, -25, 0}}, {B, {0, -12, 0}}}, {}, {}}, KeyEase::Hold).Key(1.5f, {{{R, {0, 87, 90}}, {M, {90, 0, 0}}, {L, {0, 87, -90}}, {N, {90, 0, 0}}, {H, {0, 25, 0}}, {B, {0, 0, 0}}}, {}, {}}, KeyEase::Hold); }},
		{{"dance_twist", E}, 0.9f, true, [](Maker &m) { m.Key(0.f, {{{B, {0, 26, 0}}, {H, {0, -20, 0}}, {R, {30, 0, 25}}, {L, {5, 0, -30}}, {M, {80, 0, 0}}, {N, {65, 0, 0}}, {P, {26, 0, 4}}, {Q, {16, 0, -8}}, {J, {26, 0, 0}}, {K, {16, 0, 0}}}, Vec3{0, -16, 0}, Vec3{0, -0.015f, 0}}).Key(0.45f, {{{B, {0, -26, 0}}, {H, {0, 20, 0}}, {R, {5, 0, 30}}, {L, {30, 0, -25}}, {M, {65, 0, 0}}, {N, {80, 0, 0}}, {P, {16, 0, 8}}, {Q, {26, 0, -4}}, {J, {16, 0, 0}}, {K, {26, 0, 0}}}, Vec3{0, 16, 0}, Vec3{0, -0.015f, 0}}); }},
		{{"dance_wave", E}, 1.8f, true, [](Maker &m) { m.Key(0.f, {{{R, {0, -80, 65}}, {M, {50, 0, 0}}, {L, {0, 80, -110}}, {N, {15, 0, 0}}, {B, {0, 0, 9}}, {H, {0, 0, -10}}}, Vec3{0, 0, 3}, {}}).Key(0.9f, {{{R, {0, -80, 110}}, {M, {15, 0, 0}}, {L, {0, 80, -65}}, {N, {50, 0, 0}}, {B, {0, 0, -9}}, {H, {0, 0, 10}}}, Vec3{0, 0, -3}, {}}); }},
		{{"moonwalk", E}, 1.2f, true, [](Maker &m) { m.Key(0.f, {{{P, {28, 0, 2}}, {Q, {6, 0, -2}}, {J, {4, 0, 0}}, {K, {22, 0, 0}}, {R, {-26, 0, 8}}, {L, {16, 0, -8}}, {M, {22, 0, 0}}, {N, {45, 0, 0}}, {B, {-10, 0, 0}}, {H, {8, 0, 0}}}, {}, Vec3{0, -0.03f, 0.10f}}).Key(0.6f, {{{P, {6, 0, 2}}, {Q, {28, 0, -2}}, {J, {22, 0, 0}}, {K, {4, 0, 0}}, {R, {16, 0, 8}}, {L, {-26, 0, -8}}, {M, {45, 0, 0}}, {N, {22, 0, 0}}, {B, {-10, 0, 0}}, {H, {8, 0, 0}}}, {}, Vec3{0, -0.03f, -0.10f}}); }},
		{{"spin_ballet", E}, 1.2f, true, [](Maker &m) { m.Key(0.f, {{{R, {78, -69, 61}}, {M, {67, 0, 0}}, {L, {78, 69, -61}}, {N, {67, 0, 0}}, {P, {0, 0, 1}}, {Q, {58, 0, -40}}, {J, {0, 0, 0}}, {K, {105, 0, 0}}, {H, {6, 0, 0}}}, Vec3{0, 0, 0}, Vec3{0, 0.04f, 0}}, KeyEase::Linear).Key(1.2f, {{{Q, {58, 0, -40}}}, Vec3{0, 360, 0}, Vec3{0, 0.04f, 0}}); }},
		{{"headbang", E}, 0.5f, true, [](Maker &m) { m.Key(0.f, {{{H, {28, 0, 0}}, {B, {-6, 0, 0}}, {R, {91, -47, 12}}, {M, {80, 0, 0}}}, {}, {}}).Key(0.25f, {{{H, {-42, 0, 0}}, {B, {-24, 0, 0}}, {R, {74, -42, 25}}, {M, {79, 0, 0}}}, {}, {}}); }},
		{{"air_guitar", E}, 0.6f, true, [](Maker &m) { m.Key(0.f, {{{L, {32, 21, -32}}, {N, {77, 0, 0}}, {R, {-5, 51, 18}}, {M, {106, 0, 0}}, {B, {8, 10, 0}}, {H, {-10, 0, 8}}, {P, {18, 0, 14}}, {Q, {4, 0, -14}}, {J, {20, 0, 0}}, {K, {6, 0, 0}}}, {}, Vec3{0, -0.015f, 0}}).Key(0.3f, {{{L, {32, 18, -29}}, {N, {76, 0, 0}}, {R, {-5, 55, 17}}, {M, {77, 0, 0}}, {B, {2, 10, 0}}, {H, {-26, 0, 8}}, {P, {18, 0, 14}}, {Q, {4, 0, -14}}, {J, {20, 0, 0}}, {K, {6, 0, 0}}}, {}, Vec3{0, -0.015f, 0}}); }},
		{{"salute", E}, 1.8f, false, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}, {H, {}}}, {}, {}}).Key(0.3f, {{{R, {41, -39, 55}}, {M, {131, 0, 0}}, {H, {4, 0, 0}}}, {}, {}}).Key(1.4f, {{{R, {41, -39, 55}}, {M, {131, 0, 0}}, {H, {4, 0, 0}}}, {}, {}}).Key(1.8f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}, {H, {}}}, {}, {}}); }},
		{{"facepalm", E}, 2.2f, false, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}, {H, {}}}, {}, {}}).Key(0.4f, {{{R, {78, 19, 41}}, {M, {90, 0, 0}}, {H, {-24, 0, 0}}}, {}, {}}).Key(0.9f, {{{R, {78, 19, 41}}, {M, {90, 0, 0}}, {H, {-24, 9, 0}}}, {}, {}}).Key(1.4f, {{{R, {78, 19, 41}}, {M, {90, 0, 0}}, {H, {-24, -9, 0}}}, {}, {}}).Key(2.2f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}, {H, {}}}, {}, {}}); }},
		{{"bow", E}, 1.8f, false, [](Maker &m) { m.Key(0.f, {{{B, {}}, {R, {0, 0, 5}}, {M, {8, 0, 0}}, {L, {0, 0, -5}}, {N, {8, 0, 0}}, {H, {}}}, {}, {}}).Key(0.6f, {{{B, {-52, 0, 0}}, {R, {44, 59, 49}}, {M, {94, 0, 0}}, {L, {48, -125, -60}}, {N, {97, 0, 0}}, {H, {-14, 0, 0}}}, {}, {}}).Key(1.1f, {{{B, {-52, 0, 0}}, {R, {44, 59, 49}}, {M, {94, 0, 0}}, {L, {48, -125, -60}}, {N, {97, 0, 0}}, {H, {-14, 0, 0}}}, {}, {}}).Key(1.8f, {{{B, {}}, {R, {0, 0, 5}}, {M, {8, 0, 0}}, {L, {0, 0, -5}}, {N, {8, 0, 0}}, {H, {}}}, {}, {}}); }},
		{{"clap", E}, 0.4f, true, [](Maker &m) { m.Key(0.f, {{{R, {38, 11, 27}}, {M, {77, 0, 0}}, {L, {38, -11, -27}}, {N, {77, 0, 0}}}, {}, {}}).Key(0.2f, {{{R, {48, 34, 44}}, {M, {85, 0, 0}}, {L, {48, -34, -44}}, {N, {85, 0, 0}}}, {}, {}}); }},
		{{"cheer", E}, 0.7f, true, [](Maker &m) { m.Key(0.f, {{{R, {98, -67, 16}}, {M, {67, 0, 0}}, {L, {98, 67, -16}}, {N, {67, 0, 0}}, {H, {12, 0, 0}}, {P, {14, 0, 3}}, {Q, {14, 0, -3}}, {J, {16, 0, 0}}, {K, {16, 0, 0}}}, {}, Vec3{0, -0.02f, 0}}).Key(0.35f, {{{R, {52, -83, 103}}, {M, {16, 0, 0}}, {L, {52, 83, -103}}, {N, {16, 0, 0}}, {H, {12, 0, 0}}, {P, {-4, 0, 3}}, {Q, {-4, 0, -3}}, {J, {42, 0, 0}}, {K, {42, 0, 0}}}, {}, Vec3{0, 0.17f, 0}}); }},
		{{"shrug", E}, 1.4f, false, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}, {L, {0, 0, -5}}, {N, {8, 0, 0}}, {H, {}}}, {}, {}}).Key(0.35f, {{{R, {0, -48, 19}}, {M, {95, 0, 0}}, {L, {0, 48, -19}}, {N, {95, 0, 0}}, {H, {4, 0, 14}}}, {}, {}}).Key(0.9f, {{{R, {0, -48, 19}}, {M, {95, 0, 0}}, {L, {0, 48, -19}}, {N, {95, 0, 0}}, {H, {4, 0, 14}}}, {}, {}}).Key(1.4f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}, {L, {0, 0, -5}}, {N, {8, 0, 0}}, {H, {}}}, {}, {}}); }},
		{{"point_ahead", E}, 1.6f, false, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}}, {}, {}}).Key(0.25f, {{{R, {92, 0, 0}}, {M, {2, 0, 0}}}, {}, {}}).Key(1.2f, {{{R, {92, 0, 0}}, {M, {2, 0, 0}}}, {}, {}}).Key(1.6f, {{{R, {0, 0, 5}}, {M, {8, 0, 0}}}, {}, {}}); }},
		{{"laugh", E}, 0.5f, true, [](Maker &m) { m.Key(0.f, {{{B, {6, 0, 0}}, {H, {22, 0, 0}}, {R, {0, 57, 21}}, {M, {98, 0, 0}}, {L, {0, -57, -21}}, {N, {98, 0, 0}}}, {}, {}}).Key(0.25f, {{{B, {-6, 0, 0}}, {H, {12, 0, 0}}, {R, {0, 60, 26}}, {M, {107, 0, 0}}, {L, {0, -60, -26}}, {N, {107, 0, 0}}}, {}, {}}); }},
		{{"cry", E}, 1.f, true, [](Maker &m) { m.Key(0.f, {{{B, {-14, 0, 0}}, {H, {-26, 0, 4}}, {R, {75, 9, 32}}, {M, {111, 0, 0}}, {L, {75, -9, -32}}, {N, {111, 0, 0}}}, {}, {}}).Key(0.5f, {{{B, {-20, 0, 0}}, {H, {-32, 0, -4}}, {R, {70, 12, 30}}, {M, {108, 0, 0}}, {L, {70, -12, -30}}, {N, {108, 0, 0}}}, {}, {}}); }},
		{{"meditate", E}, 4.f, true, [](Maker &m) { m.Key(0.f, {{{P, {127.5f, -10.2f, -84.4f}}, {Q, {127.5f, 10.2f, 84.4f}}, {J, {120, 0, 0}}, {K, {120, 0, 0}}, {R, {7, 16, 17}}, {M, {47, 0, 0}}, {L, {7, -16, -17}}, {N, {47, 0, 0}}, {H, {-4, 0, 0}}}, Vec3{}, Vec3{0, 0.05f, 0}}).Key(2.f, {{{P, {127.5f, -10.2f, -84.4f}}, {Q, {127.5f, 10.2f, 84.4f}}, {J, {120, 0, 0}}, {K, {120, 0, 0}}, {R, {9, 18, 22}}, {M, {50, 0, 0}}, {L, {9, -18, -22}}, {N, {50, 0, 0}}, {H, {0, 0, 0}}}, Vec3{}, Vec3{0, 0.22f, 0}}); }},
		{{"zombie_walk", U::Walk}, 1.6f, true, [](Maker &m) { m.Key(0.f, {{{R, {82, 0, -4}}, {L, {70, 0, 6}}, {M, {12, 0, 0}}, {N, {18, 0, 0}}, {P, {24, 0, 3}}, {Q, {-18, 0, -3}}, {J, {6, 0, 0}}, {K, {14, 0, 0}}, {H, {-6, 0, 14}}, {B, {-8, 0, 5}}}, {}, {}}).Key(0.8f, {{{R, {74, 0, -4}}, {L, {84, 0, 6}}, {M, {18, 0, 0}}, {N, {12, 0, 0}}, {P, {-18, 0, 3}}, {Q, {24, 0, -3}}, {J, {14, 0, 0}}, {K, {6, 0, 0}}, {H, {-6, 0, 6}}, {B, {-8, 0, -5}}}, {}, {}}).Key(0.4f, {{{J, {4, 0, 0}}, {K, {24, 0, 0}}}, {}, {}}).Key(1.2f, {{{J, {24, 0, 0}}, {K, {4, 0, 0}}}, {}, {}}); m.clip.Sort(); }},
		{{"proud_walk", U::Walk}, 1.f, true, [](Maker &m) { m.Key(0.f, {{{P, {36, 0, 2}}, {Q, {-30, 0, -2}}, {J, {6, 0, 0}}, {K, {18, 0, 0}}, {R, {-40, 0, 20}}, {L, {18, 0, -20}}, {M, {28, 0, 0}}, {N, {62, 0, 0}}, {B, {6, 8, 0}}, {H, {8, -8, 0}}}, {}, {}}).Key(0.5f, {{{P, {-30, 0, 2}}, {Q, {36, 0, -2}}, {J, {18, 0, 0}}, {K, {6, 0, 0}}, {R, {18, 0, 20}}, {L, {-40, 0, -20}}, {M, {62, 0, 0}}, {N, {28, 0, 0}}, {B, {6, -8, 0}}, {H, {8, 8, 0}}}, {}, {}}).Key(0.25f, {{{J, {4, 0, 0}}, {K, {58, 0, 0}}}, {}, {}}).Key(0.75f, {{{J, {58, 0, 0}}, {K, {4, 0, 0}}}, {}, {}}); m.clip.Sort(); }},
		{{"ninja_run", U::Walk}, 0.8f, true, [](Maker &m) { m.Key(0.f, {{{P, {66, 0, 2}}, {Q, {-44, 0, -2}}, {J, {48, 0, 0}}, {K, {34, 0, 0}}, {R, {-62, 0, 16}}, {L, {-62, 0, -16}}, {M, {6, 0, 0}}, {N, {6, 0, 0}}, {B, {-32, 0, 0}}, {H, {28, 0, 0}}}, {}, Vec3{0, -0.06f, 0}}).Key(0.4f, {{{P, {-44, 0, 2}}, {Q, {66, 0, -2}}, {J, {34, 0, 0}}, {K, {48, 0, 0}}, {R, {-66, 0, 18}}, {L, {-66, 0, -18}}, {M, {6, 0, 0}}, {N, {6, 0, 0}}, {B, {-32, 0, 0}}, {H, {28, 0, 0}}}, {}, Vec3{0, -0.06f, 0}}).Key(0.2f, {{{J, {20, 0, 0}}, {K, {105, 0, 0}}}, {}, {}}).Key(0.6f, {{{J, {105, 0, 0}}, {K, {20, 0, 0}}}, {}, {}}); m.clip.Sort(); }},
		{{"march", U::Walk}, 1.f, true, [](Maker &m) { m.Key(0.f, {{{P, {82, 0, 0}}, {Q, {0, 0, 0}}, {J, {86, 0, 0}}, {K, {0, 0, 0}}, {R, {-34, 0, 4}}, {L, {30, 0, -4}}, {M, {60, 0, 0}}, {N, {90, 0, 0}}, {B, {2, 0, 0}}}, {}, {}}).Key(0.5f, {{{P, {0, 0, 0}}, {Q, {82, 0, 0}}, {J, {0, 0, 0}}, {K, {86, 0, 0}}, {R, {30, 0, 4}}, {L, {-34, 0, -4}}, {M, {90, 0, 0}}, {N, {60, 0, 0}}, {B, {2, 0, 0}}}, {}, {}}); }},
		{{"sneak_low", U::Crouch}, 1.2f, true, [](Maker &m) { m.Key(0.f, {{{B, {-42, 0, 0}}, {H, {34, 0, 0}}, {P, {80, 0, 8}}, {Q, {60, 0, -8}}, {J, {74, 0, 0}}, {K, {62, 0, 0}}, {R, {45, 0, 10}}, {L, {10, 0, -10}}, {M, {70, 0, 0}}, {N, {80, 0, 0}}}, Vec3{}, Vec3{0, -0.15f, 0.08f}}).Key(0.6f, {{{B, {-42, 0, 0}}, {H, {34, 0, 0}}, {P, {60, 0, 8}}, {Q, {80, 0, -8}}, {J, {62, 0, 0}}, {K, {74, 0, 0}}, {R, {10, 0, 10}}, {L, {45, 0, -10}}, {M, {80, 0, 0}}, {N, {70, 0, 0}}}, Vec3{}, Vec3{0, -0.15f, 0.08f}}); }},
		{{"idle_crossed", U::Stand}, 4.f, true, [](Maker &m) { m.Key(0.f, {{{R, {60, 54, 61}}, {M, {92, 0, 0}}, {L, {69, -63, -74}}, {N, {88, 0, 0}}, {B, {3, 0, 0}}}, {}, {}}).Key(2.f, {{{R, {61, 52, 61}}, {M, {93, 0, 0}}, {L, {70, -60, -74}}, {N, {89, 0, 0}}, {B, {5, 0, 0}}}, {}, {}}); }},
		{{"idle_hero", U::Stand}, 3.f, true, [](Maker &m) { m.Key(0.f, {{{R, {-50, 79, 0}}, {M, {104, 0, 0}}, {L, {-50, -79, 0}}, {N, {104, 0, 0}}, {P, {0, 0, 11}}, {Q, {0, 0, -11}}, {B, {4, 0, 0}}}, {}, {}}).Key(1.5f, {{{R, {-55, 80, -1}}, {M, {108, 0, 0}}, {L, {-55, -80, 1}}, {N, {108, 0, 0}}, {P, {0, 0, 11}}, {Q, {0, 0, -11}}, {B, {6, 0, 0}}}, {}, {}}); }},
		{{"sit_crossed", U::Sit}, 4.f, true, [](Maker &m) { m.Key(0.f, {{{P, {127.5f, -10.2f, -84.4f}}, {Q, {127.5f, 10.2f, 84.4f}}, {J, {120, 0, 0}}, {K, {120, 0, 0}}, {R, {7, 16, 17}}, {M, {47, 0, 0}}, {L, {7, -16, -17}}, {N, {47, 0, 0}}}, {}, {}}).Key(2.f, {{{P, {127.5f, -10.2f, -84.4f}}, {Q, {127.5f, 10.2f, 84.4f}}, {J, {120, 0, 0}}, {K, {120, 0, 0}}, {R, {9, 18, 22}}, {M, {50, 0, 0}}, {L, {9, -18, -22}}, {N, {50, 0, 0}}}, {}, {}}); }},
		{{"sit_relaxed", U::Sit}, 4.f, true, [](Maker &m) { m.Key(0.f, {{{B, {20, 0, 0}}, {R, {-34, 0, 18}}, {L, {-34, 0, -18}}, {M, {8, 0, 0}}, {N, {8, 0, 0}}, {P, {98, 0, 10}}, {Q, {114, 0, -4}}, {J, {42, 0, 0}}, {K, {64, 0, 0}}, {H, {-12, 0, 0}}}, {}, {}}).Key(2.f, {{{B, {22, 0, 0}}, {R, {-36, 0, 18}}, {L, {-36, 0, -18}}, {P, {98, 0, 10}}, {Q, {114, 0, -4}}, {J, {42, 0, 0}}, {K, {64, 0, 0}}, {H, {-14, 0, 0}}}, {}, {}}); }},
		{{"sleep_star", U::Sleep}, 5.f, true, [](Maker &m) { m.Key(0.f, {{{R, {0, 0, 95}}, {L, {0, 0, -110}}, {P, {0, 0, 22}}, {Q, {26, 0, -22}}, {J, {0, 0, 0}}, {K, {52, 0, 0}}, {H, {0, 28, 0}}}, {}, {}}).Key(2.5f, {{{R, {0, 0, 98}}, {L, {0, 0, -108}}, {P, {0, 0, 22}}, {Q, {26, 0, -22}}, {J, {0, 0, 0}}, {K, {52, 0, 0}}, {H, {0, 32, 0}}}, {}, {}}); }},
		{{"fly_hero", U::Fly}, 2.f, true, [](Maker &m) { m.Key(0.f, {{{R, {172, 0, 4}}, {L, {-14, 0, -8}}, {M, {2, 0, 0}}, {N, {20, 0, 0}}, {P, {-6, 0, 2}}, {Q, {22, 0, -2}}, {J, {6, 0, 0}}, {K, {74, 0, 0}}, {H, {52, 0, 0}}}, Vec3{-68, 0, 0}, Vec3{}}).Key(1.f, {{{R, {174, 0, 4}}, {L, {-18, 0, -8}}, {P, {-12, 0, 2}}, {Q, {26, 0, -2}}, {J, {4, 0, 0}}, {K, {80, 0, 0}}, {H, {52, 0, 0}}}, Vec3{-68, 0, 3}, Vec3{0, 0.04f, 0}}); }},
		{{"swim_dolphin", U::Swim}, 1.2f, true, [](Maker &m) { m.Key(0.f, {{{R, {176, 0, 3}}, {L, {176, 0, -3}}, {M, {2, 0, 0}}, {N, {2, 0, 0}}, {P, {20, 0, 1}}, {Q, {20, 0, -1}}, {J, {10, 0, 0}}, {K, {10, 0, 0}}, {H, {26, 0, 0}}}, Vec3{-82, 0, 0}, Vec3{0, 0.03f, 0}}).Key(0.6f, {{{R, {168, 0, 3}}, {L, {168, 0, -3}}, {P, {-18, 0, 1}}, {Q, {-18, 0, -1}}, {J, {48, 0, 0}}, {K, {48, 0, 0}}, {H, {34, 0, 0}}}, Vec3{-98, 0, 0}, Vec3{0, -0.03f, 0}}); }},
		{{"fall_flail", U::FreeFall}, 0.6f, true, [](Maker &m) { m.Key(0.f, {{{R, {130, 0, 40}}, {L, {50, 0, -70}}, {M, {45, 0, 0}}, {N, {60, 0, 0}}, {P, {50, 0, 12}}, {Q, {-20, 0, -12}}, {J, {70, 0, 0}}, {K, {30, 0, 0}}, {H, {20, 0, 0}}}, Vec3{-20, 0, 8}, {}}).Key(0.3f, {{{R, {50, 0, 70}}, {L, {130, 0, -40}}, {M, {60, 0, 0}}, {N, {45, 0, 0}}, {P, {-20, 0, 12}}, {Q, {50, 0, -12}}, {J, {30, 0, 0}}, {K, {70, 0, 0}}, {H, {20, 0, 0}}}, Vec3{-20, 0, -8}, {}}); }},
		{{"attack_punch", U::Attack}, 0.35f, false, [](Maker &m) { m.Key(0.f, {{{R, {-19, 1, 20}}, {M, {122, 0, 0}}, {B, {0, 0, 0}}}, {}, {}}).Key(0.10f, {{{R, {-49, 0, 32}}, {M, {149, 0, 0}}, {B, {0, -24, 0}}}, {}, {}}).Key(0.20f, {{{R, {92, 0, -8}}, {M, {4, 0, 0}}, {B, {-6, 26, 0}}}, {}, {}}).Key(0.35f, {{{R, {-6, 4, 15}}, {M, {103, 0, 0}}, {B, {0, 0, 0}}}, {}, {}}); }},
		{{"attack_overhead", U::Attack}, 0.4f, false, [](Maker &m) { m.Key(0.f, {{{R, {70, 0, 6}}, {L, {70, 0, -6}}, {M, {50, 0, 0}}, {N, {50, 0, 0}}, {B, {}}}, {}, {}}).Key(0.14f, {{{R, {150, 0, -6}}, {L, {150, 0, 6}}, {M, {85, 0, 0}}, {N, {85, 0, 0}}, {B, {14, 0, 0}}}, {}, {}}).Key(0.26f, {{{R, {52, 0, -12}}, {L, {52, 0, 12}}, {M, {8, 0, 0}}, {N, {8, 0, 0}}, {B, {-26, 0, 0}}}, {}, {}}).Key(0.4f, {{{R, {24, 0, 4}}, {L, {24, 0, -4}}, {M, {25, 0, 0}}, {N, {25, 0, 0}}, {B, {}}}, {}, {}}); }},
	};
	return kEntries;
}

/// Posture d'origine d'un état ou d'un geste du jeu, relevée en clés.
AvatarClip Recorded(voxel::AvatarInput in, ClipUse use, float duration, bool loop, int keys) {
	AvatarClip c;
	c.use = use, c.duration = duration, c.loop = loop;
	for (int i = 0; i < keys; ++i) {
		const float t = duration * float(i) / float(loop ? keys : keys - 1);
		in.time = t;
		in.walkPhase = 2.f * kPi * t / duration;
		if (in.gesture != voxel::AvatarGesture::None)
			in.gestureTime = std::min(t, duration - 0.001f);
		if (use == ClipUse::Attack)
			in.swing = std::clamp(t / duration, 0.001f, 0.999f);
		ClipKey k = KeyFromPose(voxel::ComputeAvatarPose(in), t);
		if (use == ClipUse::Emote || use == ClipUse::Attack)
			k.parts = ClipKey::Bit(R) | ClipKey::Bit(L) | ClipKey::Bit(M) | ClipKey::Bit(N);
		c.keys.push_back(k);
	}
	return c;
}

} // namespace

const std::vector<ClipTemplate> &ClipTemplates() {
	static const std::vector<ClipTemplate> kList = [] {
		std::vector<ClipTemplate> l;
		for (const Entry &e : Entries())
			l.push_back(e.about);
		for (uint8_t s = 0; s < uint8_t(AvatarState::Count); ++s)
			l.push_back({std::string("state_") + voxel::AvatarStateId(AvatarState(s)), UseOf(AvatarState(s))});
		l.push_back({"state_attack", ClipUse::Attack});
		for (const voxel::AvatarGesture g : {voxel::AvatarGesture::Wave, voxel::AvatarGesture::WaveBoth, voxel::AvatarGesture::WaveSmall})
			l.push_back({std::string("gesture_") + voxel::AvatarGestureId(g), ClipUse::Emote});
		return l;
	}();
	return kList;
}

std::string FreeClipId(const Appearance &look, std::string_view base) {
	std::string stem = SafeName(base);
	if (stem.empty())
		stem = "clip";
	std::string id = stem;
	for (int n = 2; std::ranges::contains(look.clips, id, &AvatarClip::id); ++n)
		id = stem + "_" + std::to_string(n);
	return id;
}

std::optional<AvatarClip> MakeClip(const Appearance &look, std::string_view id) {
	std::optional<AvatarClip> out;
	for (const Entry &e : Entries())
		if (e.about.id == id) {
			Maker m;
			m.clip.use = e.about.use, m.clip.duration = e.duration, m.clip.loop = e.loop;
			e.make(m);
			out = std::move(m.clip);
		}
	voxel::AvatarInput in;
	if (id == "state_attack")
		out = Recorded(in, ClipUse::Attack, 0.31f, false, 7);
	else if (id.starts_with("gesture_")) {
		if (const auto g = voxel::ParseAvatarGesture(id.substr(8))) {
			in.gesture = *g;
			out = Recorded(in, ClipUse::Emote, voxel::AvatarGestureDuration(*g), false, 16);
		}
	} else if (id.starts_with("state_"))
		for (uint8_t s = 0; s < uint8_t(AvatarState::Count); ++s)
			if (id.substr(6) == voxel::AvatarStateId(AvatarState(s))) {
				in.state = AvatarState(s);
				in.speed = in.state == AvatarState::Walk ? 4.3f : in.state == AvatarState::Crouch ? 1.6f : in.state == AvatarState::Swim ? 2.f : 0.f;
				const bool still = in.state != AvatarState::Walk && in.state != AvatarState::Crouch && in.state != AvatarState::Swim && in.state != AvatarState::Climb;
				const float period = in.state == AvatarState::Climb ? 2.f * kPi / 7.5f : in.state == AvatarState::FreeFall ? 2.f * kPi / 9.f : still ? 2.f * kPi / 1.6f : 1.2f;
				out = Recorded(in, UseOf(in.state), period, true, still ? 6 : 12);
			}
	if (!out)
		return std::nullopt;
	out->source = id;
	out->name = id;
	out->id = FreeClipId(look, id);
	return out;
}

// ── Données ──────────────────────────────────────────────────────────────────

static constexpr std::array<const char *, 4> kHingeIds{"elbow_right", "elbow_left", "knee_right", "knee_left"};

NodePtr ClipToNode(const AvatarClip &c) {
	NodePtr n = Node::MakeObject();
	const auto str = [](std::string_view s) { return Node::MakeString(String(s)); };
	const auto num = [](float f) { return Node::MakeFloat(std::round(double(f) * 1e4) / 1e4); };
	n->Set("id", str(c.id));
	n->Set("name", str(c.name));
	n->Set("source", str(c.source));
	n->Set("use", str(ClipUseId(c.use)));
	n->Set("duration", num(c.duration));
	n->Set("loop", Node::MakeBool(c.loop));
	NodePtr keys = Node::MakeArray(), cues = Node::MakeArray();
	for (const ClipKey &k : c.keys) {
		NodePtr e = Node::MakeObject(), parts = Node::MakeObject();
		e->Set("time", num(k.time));
		e->Set("ease", str(KeyEaseId(k.ease)));
		for (size_t p = 0; p < voxel::kAvatarParts; ++p)
			if (k.parts >> p & 1)
				parts->Set(BodyAnchorId(std::array{BodyAnchor::Head, BodyAnchor::Torso, BodyAnchor::ArmRight, BodyAnchor::ArmLeft, BodyAnchor::LegRight, BodyAnchor::LegLeft}[p]), Vec(k.rotation[p]));
		for (size_t i = 0; i < k.bend.size(); ++i)
			if (k.parts & ClipKey::Bit(ClipKey::kHingeTrack + i))
				parts->Set(kHingeIds[i], num(k.bend[i]));
		e->Set("parts", parts);
		if (k.parts & ClipKey::kRoot)
			e->Set("turn", Vec(k.turn)), e->Set("shift", Vec(k.shift));
		keys->Push(e);
	}
	for (const ClipCue &q : c.cues) {
		NodePtr e = Node::MakeObject();
		e->Set("time", num(q.time));
		e->Set("sound", str(q.sound));
		cues->Push(e);
	}
	n->Set("keys", keys);
	n->Set("sounds", cues);
	return n;
}

std::optional<AvatarClip> ClipFromNode(const NodePtr &n, const ClipLimits &limits) {
	if (!n || !n->IsObject())
		return std::nullopt;
	AvatarClip c;
	c.id = Text(n, "id"), c.name = Text(n, "name"), c.source = Text(n, "source");
	c.use = Pick(Text(n, "use"), ClipUseId, c.use);
	c.duration = Num(n, "duration", c.duration);
	c.loop = Flag(n, "loop", c.loop);
	if (const NodePtr keys = n->Get("keys"); keys && keys->IsArray())
		for (const NodePtr &e : keys->AsArray()) {
			if (!e || !e->IsObject() || c.keys.size() >= limits.keys)
				continue;
			ClipKey k;
			k.time = Num(e, "time", 0.f);
			k.ease = Pick(Text(e, "ease"), KeyEaseId, k.ease);
			k.parts = 0;
			if (const NodePtr parts = e->Get("parts"); parts && parts->IsObject()) {
				for (size_t i = 0; i < k.bend.size(); ++i)
					if (parts->Get(kHingeIds[i]))
						k.bend[i] = Num(parts, kHingeIds[i], 0.f), k.parts |= ClipKey::Bit(ClipKey::kHingeTrack + i);
				for (size_t p = 0; p < voxel::kAvatarParts; ++p) {
					const char *id = BodyAnchorId(std::array{BodyAnchor::Head, BodyAnchor::Torso, BodyAnchor::ArmRight, BodyAnchor::ArmLeft, BodyAnchor::LegRight, BodyAnchor::LegLeft}[p]);
					if (parts->Get(id))
						k.rotation[p] = VecOf(parts, id, {}), k.parts |= ClipKey::Bit(p);
				}
			}
			if (e->Get("turn") || e->Get("shift"))
				k.turn = VecOf(e, "turn", {}), k.shift = VecOf(e, "shift", {}), k.parts |= ClipKey::kRoot;
			c.keys.push_back(k);
		}
	if (const NodePtr cues = n->Get("sounds"); cues && cues->IsArray())
		for (const NodePtr &e : cues->AsArray())
			if (e && e->IsObject() && c.cues.size() < limits.cues)
				c.cues.push_back({Num(e, "time", 0.f), Text(e, "sound")});
	return c;
}

NodePtr SoundToNode(const AvatarSound &s) {
	NodePtr n = Node::MakeObject();
	n->Set("name", Node::MakeString(String(s.name)));
	n->Set("data", Node::MakeString(String(s.data ? Pack(*s.data) : std::string())));
	return n;
}

std::optional<AvatarSound> SoundFromNode(const NodePtr &n, const ClipLimits &limits) {
	if (!n || !n->IsObject())
		return std::nullopt;
	AvatarSound s;
	s.name = Text(n, "name");
	auto bytes = Unpack(Text(n, "data"), limits.soundBytes);
	if (!bytes)
		return std::nullopt;
	s.SetData(std::move(*bytes));
	return s.Valid() ? std::optional(std::move(s)) : std::nullopt;
}

void SanitizeClips(Appearance &a, const ClipLimits &limits) {
	std::vector<AvatarSound> sounds;
	size_t bytes = 0;
	for (AvatarSound &s : a.sounds) {
		s.name = SafeName(s.name);
		if (sounds.size() >= limits.sounds || s.name.empty() || !s.Valid() || s.data->size() > limits.soundBytes || bytes + s.data->size() > limits.allSoundBytes ||
			std::ranges::contains(sounds, s.name, &AvatarSound::name))
			continue;
		bytes += s.data->size();
		sounds.push_back(std::move(s));
	}
	a.sounds = std::move(sounds);
	std::vector<AvatarClip> clips = std::exchange(a.clips, {});
	for (AvatarClip &c : clips) {
		if (a.clips.size() >= limits.clips)
			break;
		c.id = SafeName(c.id);
		if (c.id.empty() || std::ranges::contains(a.clips, c.id, &AvatarClip::id))
			c.id = FreeClipId(a, c.id);
		Printable(c.name, 40), Printable(c.source, 64);
		if (uint8_t(c.use) >= uint8_t(ClipUse::Count))
			c.use = ClipUse::Emote;
		Limit(c.duration, 0.05f, limits.duration, 1.f);
		// Grille du fichier : enregistrer puis relire ne change rien.
		const auto snap = [](float &v, float steps) { v = std::round(v * steps) / steps; };
		snap(c.duration, 1000.f);
		if (c.keys.size() > limits.keys)
			c.keys.resize(limits.keys);
		if (c.cues.size() > limits.cues)
			c.cues.resize(limits.cues);
		for (ClipKey &k : c.keys) {
			Limit(k.time, 0.f, c.duration, 0.f), snap(k.time, 1000.f);
			k.parts &= ClipKey::kAll;
			if (uint8_t(k.ease) >= uint8_t(KeyEase::Count))
				k.ease = KeyEase::Smooth;
			for (Vec3 &r : k.rotation)
				for (float &f : r)
					Limit(f, -360.f, 360.f, 0.f), snap(f, 100.f);
			for (float &f : k.turn)
				Limit(f, -1080.f, 1080.f, 0.f), snap(f, 100.f);
			for (float &f : k.shift) // le corps reste près de sa boîte de collision
				Limit(f, -1.f, 1.f, 0.f), snap(f, 1000.f);
			for (size_t p = 0; p < voxel::kAvatarParts; ++p) // rien de caché : seules les parties marquées s'enregistrent
				if (!(k.parts >> p & 1))
					k.rotation[p] = {};
			if (!(k.parts & ClipKey::kRoot))
				k.turn = k.shift = {};
			for (size_t i = 0; i < k.bend.size(); ++i) {
				Limit(k.bend[i], 0.f, voxel::kMaxBend * kDeg, 0.f), snap(k.bend[i], 100.f);
				if (!(k.parts & ClipKey::Bit(ClipKey::kHingeTrack + i)))
					k.bend[i] = 0.f;
			}
		}
		std::erase_if(c.keys, [](const ClipKey &k) { return k.parts == 0; });
		for (ClipCue &q : c.cues) {
			Limit(q.time, 0.f, c.duration, 0.f), snap(q.time, 1000.f);
			std::erase_if(q.sound, [](char ch) { return uint8_t(ch) <= 32 || uint8_t(ch) >= 127; });
			q.sound.resize(std::min(q.sound.size(), size_t(80)));
		}
		c.Sort();
		a.clips.push_back(std::move(c));
	}
}

uint64_t ClipsHash(const Appearance &a) noexcept {
	uint64_t h = a.clips.size() * 131 + a.sounds.size();
	const auto add = [&h](uint64_t v) {
		h = (h ^ v) * 0xD6E8FEB86659FD93ull;
		h ^= h >> 32;
	};
	const auto num = [&](float f) { add(uint64_t(std::llround(double(f) * 1000.0))); }; // pas du fichier
	for (const AvatarClip &c : a.clips) {
		add(core::HashString(c.id)), add(core::HashString(c.name));
		add(uint64_t(c.use) | uint64_t(c.loop) << 8 | uint64_t(c.keys.size()) << 16 | uint64_t(c.cues.size()) << 32);
		num(c.duration);
		for (const ClipKey &k : c.keys) {
			num(k.time), add(uint64_t(k.ease) | uint64_t(k.parts) << 8);
			for (const Vec3 &r : k.rotation)
				for (const float f : r)
					num(f);
			for (size_t i = 0; i < 3; ++i)
				num(k.turn[i]), num(k.shift[i]);
			num(k.bend[0]), num(k.bend[1]);
		}
		for (const ClipCue &q : c.cues)
			num(q.time), add(core::HashString(q.sound));
	}
	for (const AvatarSound &s : a.sounds)
		add(core::HashString(s.name)), add(s.hash);
	return h;
}

} // namespace voxelia::avatar
