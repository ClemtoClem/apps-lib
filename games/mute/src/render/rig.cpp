// Définitions de mute/render/rig.hpp
#include "mute/render/rig.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <string>

namespace mute {

namespace {

using math::FMatrix4;

FMatrix4 Turn(float x, float y = 0.f, float z = 0.f) {
	FMatrix4 m = FMatrix4::Rotation({0.f, 1.f, 0.f}, y);
	if (x != 0.f)
		m = m * FMatrix4::Rotation({1.f, 0.f, 0.f}, x);
	if (z != 0.f)
		m = m * FMatrix4::Rotation({0.f, 0.f, 1.f}, z);
	return m;
}

/// Partie qui porte `name` : la main suit le bras, la tête et les bras suivent le torse.
std::string ParentOf(std::string_view name) {
	const auto side = [&] { return std::string(name.substr(name.size() - 2)); };
	if (name.starts_with("hand_"))
		return "arm" + side();
	if (name.starts_with("shin_"))
		return "leg" + side();
	if (name == "jaw")
		return "head";
	if (name == "scythe" || name == "sword")
		return "hand_r";
	if (name.starts_with("arm_") || name == "head" || name.starts_with("head_") || name.starts_with("wing_") || name.starts_with("tail_") || (name.starts_with("leg") && name != "leg_l" && name != "leg_r"))
		return "torso";
	return {};
}

struct Pose {
	const Model &model;
	FMatrix4 root;
	std::map<std::string, FMatrix4, std::less<>> local; ///< rotation (et décalage) propre à chaque partie
	std::set<std::string, std::less<>> hidden; ///< parties masquées (têtes détachées de la masse de chair)

	[[nodiscard]] const ModelPart *Find(std::string_view name) const {
		for (const ModelPart &p : model.parts)
			if (p.name == name)
				return &p;
		return nullptr;
	}
	[[nodiscard]] FMatrix4 World(const ModelPart &part) const {
		const std::string parent = ParentOf(part.name);
		const ModelPart *up = parent.empty() ? nullptr : Find(parent);
		const FMatrix4 base = up ? World(*up) : root;
		const FMatrix4 at = FMatrix4::Translation(part.pivot - (up ? up->pivot : math::FVector3{}));
		const auto it = local.find(part.name);
		return it != local.end() ? base * at * it->second : base * at;
	}
	void Draw(const PartSink &sink) const {
		for (const ModelPart &part : model.parts) {
			if (hidden.contains(part.name))
				continue;
			const FMatrix4 world = World(part);
			for (const ModelMesh &mesh : part.meshes)
				sink(mesh, world);
		}
	}
};

void Follow(float &value, float target, float rate, float dt) { value += (target - value) * (1.f - std::exp(-rate * dt)); }

/// Jambes humaines : la cuisse balance, le genou se plie quand elle revient.
void Legs(Pose &pose, float phase, float swing, float lift, float bent = 0.f) {
	for (const float side : {-1.f, 1.f}) {
		const char *k = side < 0.f ? "_r" : "_l";
		const float p = phase + (side < 0.f ? 0.f : kPi);
		pose.local[std::string("leg") + k] = Turn(-swing * std::sin(p) - bent);
		pose.local[std::string("shin") + k] = Turn(lift * std::max(0.f, std::cos(p)) + bent * 1.7f);
	}
}

} // namespace

Rigs::Grip Rigs::DrawRobot(const Model &model, const PlayerView &player, bool holding, float dt, const PartSink &sink) {
	Motion &m = m_motion[player.id];
	const float speed = math::FVector3{player.velocity.x, 0.f, player.velocity.z}.Length();
	Follow(m.pace, player.downed ? 0.f : speed, 10.f, dt);
	m.phase += m.pace * dt * (player.crouching ? 4.6f : 2.9f);
	Follow(m.hold, holding ? 1.f : 0.f, 9.f, dt);
	Follow(m.crouch, player.crouching ? 1.f : 0.f, 10.f, dt);
	Follow(m.down, player.downed ? 1.f : 0.f, 5.f, dt);

	const float run = std::min(1.f, m.pace / 5.f), c = m.crouch;
	Pose pose{model, FMatrix4::Translation(player.visualFeet) * FMatrix4::Rotation({0.f, 1.f, 0.f}, player.yaw + kPi), {}, {}};
	if (m.down > 0.01f) // couché sur le côté
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.17f * m.down, 0.f}) * FMatrix4::Rotation({0.f, 0.f, 1.f}, 1.45f * m.down);
	const float bob = 0.03f * run * std::abs(std::sin(m.phase));
	// Replié : le bassin descend au sol, les genoux remontent, le buste plonge vers l'avant.
	pose.local["torso"] = FMatrix4::Translation({0.f, bob - 0.62f * c, -0.05f * c}) * Turn(0.1f * run + 1.15f * c, 0.06f * std::sin(m.phase) * run);
	pose.local["head"] = Turn(-player.pitch * 0.8f - 1.1f * c - 0.1f * run);
	Legs(pose, m.phase, 0.15f * std::min(1.f, m.pace) + 0.55f * run, 1.1f * run + 0.25f * std::min(1.f, m.pace), 0.f);
	if (c > 0.01f)
		for (const char *k : {"_r", "_l"}) {
			const float p = m.phase + (k[1] == 'r' ? 0.f : kPi);
			pose.local[std::string("leg") + k] = FMatrix4::Translation({0.f, -0.62f * c, 0.f}) * Turn((-1.5f - 0.3f * run * std::sin(p)) * c);
			pose.local[std::string("shin") + k] = Turn(2.3f * c);
		}
	for (const float side : {-1.f, 1.f}) {
		const char *k = side < 0.f ? "_r" : "_l";
		const float swing = 0.6f * run * std::sin(m.phase + (side < 0.f ? kPi : 0.f));
		const float raised = std::clamp(player.pitch, -0.7f, 0.7f);
		pose.local[std::string("arm") + k] = Turn(-swing * (1.f - m.hold) - (0.75f + raised) * m.hold - 0.9f * c, 0.f, side * 0.06f * (1.f - m.hold));
		pose.local[std::string("hand") + k] = Turn(-0.35f - 0.4f * run - 0.75f * m.hold - 0.3f * c, -side * 0.35f * m.hold);
	}
	pose.Draw(sink);
	const ModelPart *hand = pose.Find("hand_r"), *torso = pose.Find("torso");
	return {hand ? pose.World(*hand) * FMatrix4::Translation({0.f, -0.3f, 0.08f}) : pose.root, torso ? pose.World(*torso) * FMatrix4::Translation({0.f, 0.02f, 0.f}) : pose.root};
}

void Rigs::DrawSeated(const Model &model, uint16_t id, const math::FVector3 &feet, float yaw, float time, float sway, const PartSink &sink) {
	constexpr float kSeat = 0.56f; ///< hauteur du bassin sur la banquette (m)
	Pose pose{model, FMatrix4::Identity(), {}, {}};
	const ModelPart *hip = pose.Find("leg_l");
	pose.root = FMatrix4::Translation(feet + math::FVector3{0.f, kSeat - (hip ? hip->pivot.y : 0.9f), 0.f}) * FMatrix4::Rotation({0.f, 1.f, 0.f}, yaw + kPi);
	const float own = float(id) * 2.3f, nod = 0.05f * std::sin(time * 0.7f + own);
	pose.local["torso"] = Turn(0.1f + 0.4f * nod, 0.f, sway);
	// De temps en temps, l'un regarde l'écran ou son voisin.
	pose.local["head"] = Turn(0.12f + nod, 0.55f * std::sin(time * 0.31f + own) * std::sin(time * 0.17f + own * 2.f), -0.7f * sway);
	for (const float side : {-1.f, 1.f}) {
		const char *k = side < 0.f ? "_r" : "_l";
		pose.local[std::string("leg") + k] = Turn(-1.5f, 0.f, side * 0.1f);
		pose.local[std::string("shin") + k] = Turn(1.45f);
		pose.local[std::string("arm") + k] = Turn(-0.45f, 0.f, side * 0.1f);
		pose.local[std::string("hand") + k] = Turn(-0.75f, -side * 0.3f);
	}
	pose.Draw(sink);
}

void Rigs::DrawMonster(const Model &model, const MonsterView &monster, float time, float dt, const PartSink &sink) {
	Motion &m = m_motion[65536u + monster.id];
	if (!m.started) {
		m.started = true;
		m.last = monster.visualFeet;
		m.yaw = monster.yaw;
	}
	// La vitesse se lit sur le déplacement : un client ne reçoit que des positions.
	const math::FVector3 step = monster.visualFeet - m.last;
	m.last = monster.visualFeet;
	const float speed = dt > 1e-4f ? math::FVector3{step.x, 0.f, step.z}.Length() / dt : 0.f;
	Follow(m.pace, std::min(speed, 8.f), 9.f, dt);
	m.yaw += WrapAngle(monster.yaw - m.yaw) * (1.f - std::exp(-9.f * dt));
	const bool hunting = monster.state == AIState::Chase || monster.state == AIState::Attack;
	Follow(m.alert, hunting ? 1.f : monster.state == AIState::Investigate || monster.state == AIState::Search ? 0.5f : 0.f, 4.f, dt);
	Follow(m.reach, monster.state == AIState::Attack ? 1.f : 0.f, 14.f, dt);
	Follow(m.open, monster.state == AIState::Scream ? 1.f : m.reach * 0.5f, 10.f, dt);
	const float id = float(monster.id) * 1.7f, breath = std::sin(time * 1.6f + id), run = std::min(1.f, m.pace / 4.5f);
	// Un tic de tête, bref et irrégulier.
	const float beat = time * 0.9f + id, tick = std::sin(beat * 7.3f) * std::sin(beat * 2.9f) > 0.86f ? 0.22f : 0.f;

	Pose pose{model, FMatrix4::Translation(monster.visualFeet) * FMatrix4::Rotation({0.f, 1.f, 0.f}, m.yaw + kPi), {}, {}};
	const auto arms = [&](float hang, float swing, float raise, float elbow) {
		for (const float side : {-1.f, 1.f}) {
			const char *k = side < 0.f ? "_r" : "_l";
			const float s = swing * std::sin(m.phase + (side < 0.f ? kPi : 0.f));
			pose.local[std::string("arm") + k] = Turn(-hang - s - raise * m.reach, 0.f, side * (0.05f + 0.25f * m.reach));
			pose.local[std::string("hand") + k] = Turn(-elbow - 0.5f * m.alert * elbow - 0.4f * m.reach);
		}
	};
	switch (monster.species) {
	case Species::Listener:
		m.phase += m.pace * dt * 2.6f;
		pose.local["torso"] = FMatrix4::Translation({0.f, 0.02f * breath - 0.06f * m.alert, 0.f}) * Turn(0.22f + 0.25f * m.alert, 0.05f * std::sin(m.phase));
		// Elle balaie : la tête cherche d'où vient le son, puis se fige quand elle l'a trouvé.
		pose.local["head"] = Turn(-0.2f, (1.f - m.alert) * 0.55f * std::sin(time * 0.7f + id) + tick, 0.12f * std::sin(time * 0.43f + id));
		Legs(pose, m.phase, 0.25f * std::min(1.f, m.pace) + 0.4f * run, 0.9f * run + 0.2f, 0.12f);
		arms(0.12f, 0.35f * run, 1.7f, 0.3f);
		break;
	case Species::Watcher:
		m.phase += m.pace * dt * 2.1f;
		pose.local["torso"] = FMatrix4::Translation({0.f, 0.025f * std::abs(std::sin(m.phase)) * run, 0.f}) * Turn(0.12f + 0.12f * m.alert, 0.f, 0.05f * std::sin(m.phase) * run);
		pose.local["head"] = Turn(0.12f, (1.f - m.alert) * 0.8f * std::sin(time * 0.5f + id), tick * 0.6f);
		Legs(pose, m.phase, 0.2f * std::min(1.f, m.pace) + 0.32f * run, 0.6f * run);
		arms(0.02f, 0.22f * run, 1.5f, 0.12f);
		break;
	case Species::Howler:
		m.phase += m.pace * dt * 1.9f;
		pose.local["torso"] = FMatrix4::Translation({0.f, 0.02f * breath, 0.f}) * Turn(0.1f + 0.3f * run - 0.3f * m.open, 0.f, 0.03f * breath);
		pose.local["head"] = Turn(-0.35f * m.open, (1.f - m.alert) * 0.5f * std::sin(time * 0.6f + id), 0.25f * std::sin(time * 0.31f + id) + tick);
		pose.local["jaw"] = Turn(0.1f + 0.04f * breath + 0.75f * m.open);
		Legs(pose, m.phase, 0.25f * std::min(1.f, m.pace) + 0.45f * run, 0.8f * run + 0.15f, 0.06f);
		arms(0.05f - 0.35f * m.open, 0.4f * run, 1.9f, 0.18f + 0.5f * m.open);
		break;
	case Species::Shade:
		m.phase += dt;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.05f + 0.04f * std::sin(time * 1.1f + id), 0.f});
		pose.local["torso"] = Turn(0.05f + 0.18f * run, 0.f, 0.03f * std::sin(time * 0.8f + id));
		pose.local["head"] = Turn(0.1f, 0.f, 0.2f * std::sin(time * 0.37f + id) + tick);
		arms(0.1f + 0.5f * m.alert, 0.05f, 1.2f, 0.25f + 0.3f * m.alert);
		break;
	case Species::Crawler:
		m.phase += m.pace * dt * 7.5f;
		pose.local["torso"] = FMatrix4::Translation({0.f, 0.015f * std::sin(m.phase * 2.f) * run, 0.25f * m.reach}) * Turn(-0.25f * m.reach, 0.06f * std::sin(m.phase));
		pose.local["head"] = Turn(0.1f * breath - 0.3f * m.reach, 0.3f * std::sin(time * 1.3f + id) * (1.f - m.alert));
		for (int i = 0; i < 3; ++i)
			for (const float side : {-1.f, 1.f}) {
				const float p = m.phase + ((i + (side > 0.f ? 1 : 0)) % 2 == 0 ? 0.f : kPi), live = std::min(1.f, m.pace);
				pose.local["leg" + std::to_string(i) + (side < 0.f ? "_r" : "_l")] = Turn(0.f, side * 0.42f * live * std::sin(p), side * (0.3f * live * std::max(0.f, std::cos(p)) + 0.02f * std::sin(time * 3.f + float(i))));
			}
		break;
	case Species::Moth: {
		m.phase += dt * (13.f + 9.f * m.alert);
		const float beatUp = std::sin(m.phase);
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.06f * std::sin(time * 1.9f + id) - 0.035f * beatUp, 0.f});
		pose.local["torso"] = Turn(0.25f + 0.35f * run, 0.f, 0.08f * std::sin(time * 1.3f + id));
		pose.local["head"] = Turn(-0.2f - 0.2f * run, tick);
		for (const float side : {-1.f, 1.f}) {
			const char *k = side < 0.f ? "_r" : "_l";
			pose.local[std::string("wing") + k] = Turn(0.f, side * (0.35f + 0.75f * beatUp));
			pose.local[std::string("tail") + k] = Turn(0.f, side * (0.3f + 0.6f * std::sin(m.phase - 0.6f)));
			pose.local[std::string("arm") + k] = Turn(-0.3f - 0.9f * m.reach + 0.08f * std::sin(time * 4.f));
		}
		break;
	}
	case Species::Serpent:
		m.phase += m.pace * dt * 1.9f + dt * 0.8f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.03f * std::sin(time * 1.3f + id), 0.f});
		pose.local["torso"] = Turn(0.025f * std::sin(m.phase), 0.12f * std::sin(m.phase * 0.73f), 0.04f * std::sin(time * 0.8f + id));
		pose.local["head"] = Turn(-0.12f - 0.5f * m.reach + 0.06f * std::sin(time * 2.2f + id), 0.4f * std::sin(time * 0.75f + id) * (1.f - 0.45f * m.alert), 0.08f * std::sin(time * 1.1f + id));
		pose.local["jaw"] = Turn(0.05f + 0.65f * m.open + 0.3f * m.reach);
		break;
	case Species::Skeleton:
		m.phase += m.pace * dt * 3.1f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.025f * std::abs(std::sin(m.phase)) * run, 0.f});
		pose.local["torso"] = Turn(0.08f + 0.18f * run + 0.04f * breath, 0.08f * std::sin(m.phase) * run, 0.04f * std::sin(time * 2.3f + id) * (1.f + m.alert));
		pose.local["head"] = Turn(0.05f + 0.08f * std::sin(time * 1.7f + id), 0.3f * std::sin(time * 0.8f + id) + 0.25f * m.alert * std::sin(time * 5.3f + id), 0.08f * std::sin(time * 1.3f + id));
		pose.local["jaw"] = Turn(0.08f + 0.18f * std::abs(std::sin(time * 9.f + id)) * (0.4f + m.alert) + 0.35f * m.open);
		Legs(pose, m.phase, 0.3f * std::min(1.f, m.pace) + 0.55f * run, 0.85f * run + 0.18f);
		arms(0.06f, 0.55f * run, 1.75f, 0.2f);
		break;
	case Species::Doll: {
		m.phase += m.pace * dt * 4.6f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.02f * std::abs(std::sin(m.phase)) * run, 0.f});
		pose.local["torso"] = Turn(0.04f + 0.14f * run, 0.22f * std::sin(m.phase * 0.5f) * run, 0.12f * std::sin(time * 0.8f + id));
		// Tête de poupée : à-coups brusques, regard qui se fige puis tourne d'un coup.
		const float snap = std::sin(time * 0.9f + id) > 0.55f ? 0.75f : 0.1f * std::sin(time * 2.2f + id);
		pose.local["head"] = Turn(0.05f * std::sin(time * 1.3f + id), snap * (0.4f + m.alert), 0.22f * snap);
		Legs(pose, m.phase, 0.16f * std::min(1.f, m.pace) + 0.35f * run, 0.55f * run + 0.1f);
		arms(0.25f, 0.25f * run, 1.45f, 0.55f + 0.35f * m.reach);
		break;
	}
	case Species::Reaper:
		m.phase += m.pace * dt * 1.8f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.02f * breath, 0.f});
		pose.local["torso"] = Turn(0.1f + 0.12f * run, 0.03f * std::sin(m.phase * 0.5f) * run, 0.02f * std::sin(time * 0.7f + id));
		pose.local["head"] = Turn(0.08f + 0.06f * std::sin(time * 0.9f + id), 0.18f * std::sin(time * 0.4f + id), 0.06f * std::sin(time * 0.6f + id));
		pose.local["jaw"] = Turn(0.06f + 0.4f * m.open);
		Legs(pose, m.phase, 0.18f * std::min(1.f, m.pace) + 0.3f * run, 0.45f * run);
		arms(0.12f, 0.12f * run, 1.4f, 0.3f);
		// La faux se lève puis s'abat.
		pose.local["arm_r"] = Turn(-0.35f - 1.1f * m.reach + 0.18f * std::sin(m.phase * 0.5f), 0.f, -0.2f - 0.35f * m.reach);
		pose.local["hand_r"] = Turn(-0.25f - 0.85f * m.reach, 0.f, 0.1f);
		pose.local["scythe"] = Turn(0.25f * m.reach + 0.08f * std::sin(time * 1.1f + id), 0.f, 0.3f * m.reach);
		break;
	case Species::FleshMass:
		m.phase += m.pace * dt * 2.1f + dt * 1.7f;
		for (int i = int(monster.heads); i < 6; ++i)
			pose.hidden.insert("head_" + std::to_string(i));
		pose.root = pose.root * FMatrix4::Scale({1.f + 0.025f * breath, 1.f - 0.02f * breath, 1.f + 0.025f * breath});
		pose.local["torso"] = FMatrix4::Translation({0.f, 0.04f * breath - 0.03f * run, 0.f}) * Turn(0.08f * run, 0.05f * std::sin(m.phase * 0.6f), 0.04f * std::sin(time * 0.9f + id));
		for (int i = 0; i < 6; ++i) {
			const float own = float(i) * 1.37f;
			pose.local["head_" + std::to_string(i)] = Turn(0.18f * std::sin(time * 2.1f + own) + 0.28f * m.reach * std::sin(time * 3.4f + own),
																	0.28f * std::sin(time * 1.3f + own) + 0.18f * m.alert * std::sin(time * 2.6f + own), 0.16f * std::sin(time * 1.7f + own));
		}
		arms(0.16f, 0.22f * run, 1.55f, 0.25f);
		break;
	case Species::Banshee:
		m.phase += dt * (1.4f + 0.8f * m.alert);
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.07f + 0.055f * std::sin(time * 1.5f + id), 0.f});
		pose.local["torso"] = Turn(0.1f + 0.16f * run, 0.08f * std::sin(time * 0.9f + id), 0.05f * std::sin(time * 0.7f + id));
		pose.local["head"] = Turn(-0.12f - 0.35f * m.open, 0.25f * std::sin(time * 0.6f + id), 0.16f * std::sin(time * 0.8f + id) + tick);
		pose.local["jaw"] = Turn(0.15f + 0.75f * m.open + 0.08f * breath);
		arms(0.25f, 0.12f * run, 1.65f, 0.25f + 0.45f * m.open);
		for (const float side : {-1.f, 1.f}) {
			const char *k = side < 0.f ? "_r" : "_l";
			pose.local[std::string("tail") + k] = Turn(0.15f * std::sin(time * 1.4f + side), 0.f, side * 0.18f * std::sin(time * 1.1f + id));
		}
		break;
	case Species::Gargoyle:
		m.phase += m.pace * dt * 4.f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.04f * std::abs(std::sin(m.phase)) * run, 0.f});
		pose.local["torso"] = Turn(0.35f - 0.22f * run + 0.1f * breath, 0.05f * std::sin(m.phase * 0.5f), 0.04f * std::sin(time * 1.2f + id));
		pose.local["head"] = Turn(-0.2f - 0.22f * m.reach + 0.06f * std::sin(time * 1.6f + id), 0.3f * std::sin(time * 0.7f + id) + tick, 0.06f * std::sin(time * 1.1f + id));
		pose.local["jaw"] = Turn(0.08f + 0.55f * m.open + 0.25f * m.reach);
		for (const float side : {-1.f, 1.f}) {
			const char *k = side < 0.f ? "_r" : "_l";
			pose.local[std::string("wing") + k] = Turn(0.f, side * (0.12f + 0.35f * m.alert + 0.6f * m.reach + 0.1f * std::sin(m.phase * 1.6f)), side * 0.12f * m.reach);
		}
		pose.local["tail_l"] = Turn(0.15f * std::sin(time * 1.6f + id), 0.35f * std::sin(time * 0.9f + id), 0.f);
		Legs(pose, m.phase, 0.2f * std::min(1.f, m.pace) + 0.4f * run, 0.55f * run + 0.1f);
		arms(0.25f, 0.32f * run, 1.7f, 0.25f);
		break;
	case Species::Ghoul:
		m.phase += m.pace * dt * 5.6f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.025f * std::abs(std::sin(m.phase)) * run, 0.f});
		pose.local["torso"] = Turn(0.55f + 0.18f * run + 0.05f * breath, 0.07f * std::sin(m.phase) * run, 0.05f * std::sin(time * 2.4f + id));
		pose.local["head"] = Turn(-0.48f + 0.08f * breath, 0.3f * std::sin(time * 1.8f + id) * (1.f - 0.5f * m.alert) + tick, 0.08f * std::sin(time * 1.4f + id));
		pose.local["jaw"] = Turn(0.12f + 0.5f * m.open + 0.3f * m.reach + 0.1f * std::abs(std::sin(time * 4.f + id)));
		Legs(pose, m.phase, 0.35f * std::min(1.f, m.pace) + 0.6f * run, 1.f * run + 0.2f, 0.25f);
		arms(0.55f, 0.6f * run, 1.5f + 0.3f * m.reach, 0.2f);
		break;
	case Species::Spectre:
		m.phase += dt * (1.2f + 0.6f * m.alert);
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.07f + 0.05f * std::sin(time * 1.2f + id), 0.f});
		pose.local["torso"] = Turn(0.06f + 0.16f * run, 0.06f * std::sin(time * 0.8f + id), 0.04f * std::sin(time * 0.9f + id));
		pose.local["head"] = Turn(0.12f, 0.4f * std::sin(time * 0.45f + id) * (1.f - 0.4f * m.alert) + tick, 0.18f * std::sin(time * 0.55f + id));
		arms(0.25f, 0.1f * run, 1.6f + 0.4f * m.reach, 0.2f + 0.35f * m.alert);
		for (const float side : {-1.f, 1.f}) {
			const char *k = side < 0.f ? "_r" : "_l";
			pose.local[std::string("tail") + k] = Turn(0.2f * std::sin(time * 1.3f + side), 0.f, side * 0.22f * std::sin(time * 1.0f + id));
		}
		break;
	case Species::AnimatedArmor:
		m.phase += m.pace * dt * 2.35f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.035f * std::abs(std::sin(m.phase)) * (0.4f + run), 0.f});
		pose.local["torso"] = Turn(0.06f + 0.12f * run, 0.05f * std::sin(m.phase) * run, 0.03f * std::sin(m.phase) * run);
		pose.local["head"] = Turn(0.05f + 0.06f * std::sin(time * 1.1f + id), 0.18f * std::sin(time * 0.5f + id), 0.04f * std::sin(m.phase) * run);
		Legs(pose, m.phase, 0.25f * std::min(1.f, m.pace) + 0.48f * run, 0.85f * run + 0.2f);
		arms(0.08f, 0.32f * run, 1.4f, 0.22f);
		pose.local["arm_r"] = Turn(-0.5f - 0.9f * m.reach + 0.12f * std::sin(m.phase * 0.5f), 0.f, -0.18f);
		pose.local["hand_r"] = Turn(-0.35f - 0.65f * m.reach, 0.f, 0.f);
		pose.local["sword"] = Turn(0.18f * m.reach + 0.04f * std::sin(time * 1.3f + id), 0.f, 0.25f * m.reach);
		break;
	case Species::Zombie:
		m.phase += m.pace * dt * 2.4f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.03f * std::abs(std::sin(m.phase)) * run, 0.f});
		pose.local["torso"] = Turn(0.34f + 0.08f * breath + 0.1f * run, 0.08f * std::sin(m.phase) * run, 0.1f + 0.08f * std::sin(m.phase) * (0.4f + run));
		pose.local["head"] = Turn(-0.16f + 0.08f * std::sin(time * 1.1f + id), 0.28f * std::sin(time * 0.7f + id), 0.3f + 0.12f * std::sin(m.phase * 0.5f + id));
		pose.local["jaw"] = Turn(0.1f + 0.18f * breath + 0.4f * m.open);
		Legs(pose, m.phase, 0.2f * std::min(1.f, m.pace) + 0.32f * run, 0.4f * run + 0.1f, 0.2f);
		pose.local["leg_r"] = Turn(0.06f * std::sin(time * 1.4f + id));
		arms(0.08f, 0.12f * run, 1.2f, 0.25f);
		pose.local["arm_l"] = Turn(-1.2f - 0.15f * breath - 0.35f * m.reach, 0.f, 0.18f);
		pose.local["hand_l"] = Turn(-0.15f + 0.1f * std::sin(time * 2.f + id), 0.f, 0.f);
		break;
	case Species::FleshHead:
		m.phase += dt * 9.f;
		pose.root = pose.root * FMatrix4::Translation({0.f, 0.13f * std::abs(std::sin(m.phase)), 0.f}) *
					FMatrix4::Rotation({0.f, 0.f, 1.f}, 0.1f * std::sin(m.phase * 0.5f)) *
					FMatrix4::Scale({1.f + 0.07f * std::sin(m.phase * 0.5f), 1.f - 0.05f * std::sin(m.phase * 0.5f), 1.f + 0.07f * std::sin(m.phase * 0.5f)});
		pose.local["torso"] = Turn(0.08f * std::sin(time * 4.1f + id), 0.08f * std::sin(time * 2.7f + id), 0.06f * std::sin(time * 3.3f + id));
		pose.local["jaw"] = Turn(0.35f + 0.4f * std::max(0.f, std::sin(m.phase)) + 0.25f * std::sin(time * 5.3f + id));
		break;
	default: break;
	}
	pose.Draw(sink);
}

} // namespace mute
