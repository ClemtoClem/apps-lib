// Voxelia — joueur porté par une entité (véhicule, monture) : `entity.mount`.
//
// Le moteur ne fait que tenir le joueur sur son siège ; la conduite est une règle du plugin,
// qui lit les commandes du passager (`player.input`) et règle la vitesse du véhicule.
#include <algorithm>
#include <array>
#include <cmath>

#include "voxelia/game/game.hpp"

namespace voxelia {

bool Game::Mount(ecs::Entity vehicle, const math::FVector3 &seat) {
	const auto *on = m_ecs.Get<voxel::Transform>(vehicle);
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	if (!on || !t || vehicle == m_player || IsPlayer(vehicle) || Dead() || Visitor())
		return false;
	Dismount();
	StandUp();
	(void)SetCrouch(false);
	m_climbing = m_flying = false;
	m_riding = Riding{vehicle, seat, on->yaw};
	t->position = m_restAnchor = SeatIn(vehicle, seat);
	if (auto *v = m_ecs.Get<voxel::Velocity>(m_player))
		v->value = {};
	m_yaw = on->yaw;
	Emit("player_mounted", Value(Map{{"player", Value(double(m_player.Bits()))}, {"vehicle", Value(double(vehicle.Bits()))}}));
	return true;
}

void Game::Dismount() {
	if (!m_riding)
		return;
	const Riding was = *m_riding;
	m_riding.reset();
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	const auto *b = m_ecs.Get<voxel::Body>(m_player);
	if (t && b) {
		if (const auto *on = m_ecs.Get<voxel::Transform>(was.vehicle)) {
			// Le premier côté libre : gauche, droite, arrière, avant, sinon au-dessus.
			const auto *body = m_ecs.Get<voxel::Body>(was.vehicle);
			const math::FVector3 half = body ? body->halfExtents : math::FVector3{0.5f};
			const float side = std::max(half.x, half.z) + b->halfExtents.x + 0.15f, rise = b->halfExtents.y - half.y + 0.05f;
			const voxel::VehiclePose around = voxel::VehiclePose::Upright(*on, body ? *body : voxel::Body{.halfExtents = half});
			const auto beside = [&](const math::FVector3 &offset) { return around.Point(offset + math::FVector3{0.f, half.y, 0.f}); };
			t->position = beside({0.f, half.y + b->halfExtents.y + 0.05f, 0.f});
			for (const math::FVector3 &offset : {math::FVector3{-side, rise, 0.f}, {side, rise, 0.f}, {0.f, rise, side}, {0.f, rise, -side}})
				if (const math::FVector3 p = beside(offset); !m_world->BoxIntersectsSolid({p - b->halfExtents, p + b->halfExtents})) {
					t->position = p;
					break;
				}
		}
		m_fallStartY = t->position.y;
	}
	Emit("player_dismounted", Value(Map{{"player", Value(double(m_player.Bits()))}, {"vehicle", Value(double(was.vehicle.Bits()))}}));
}

void Game::SetRiding(std::optional<Riding> r) {
	if (r && m_riding && r->vehicle == m_riding->vehicle) {
		m_riding->seat = r->seat;
		return;
	}
	if (r)
		if (const auto *on = m_ecs.Get<voxel::Transform>(r->vehicle))
			m_yaw = r->yaw = on->yaw;
	m_riding = std::move(r);
	if (const auto *t = m_ecs.Get<voxel::Transform>(m_player))
		m_fallStartY = t->position.y;
}

void Game::FollowVehicle() {
	if (!m_riding)
		return;
	const auto *on = m_ecs.Get<voxel::Transform>(m_riding->vehicle);
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	if (!on || !t) { // véhicule disparu : le joueur reste où il est
		if (Remote())
			m_riding.reset();
		else
			Dismount();
		return;
	}
	// Le regard tourne avec le véhicule ; ce qui est déjà calculé pour cette image suit aussi.
	const math::FVector3 at = SeatIn(m_riding->vehicle, m_riding->seat), step = at - t->position;
	const float turn = std::remainder(on->yaw - m_riding->yaw, math::TAU);
	const voxel::VehiclePose pose = PoseOf(m_riding->vehicle);
	const float facing = m_yaw - m_riding->yaw; // regard par rapport à l'avant du véhicule
	const float nod = (pose.pitch - m_riding->pitch) * std::cos(facing) + (pose.roll - m_riding->roll) * std::sin(facing);
	m_riding->yaw = on->yaw;
	m_riding->pitch = pose.pitch;
	m_riding->roll = pose.roll;
	t->position = m_restAnchor = at;
	m_yaw += turn;
	m_fallStartY = at.y;
	m_bodyOrigin += step;
	m_eye += step;
	m_camera.position += step;
	if (Headless()) // sur un serveur, le regard vient du client
		return;
	m_pitch = std::clamp(m_pitch + nod, -1.55f, 1.55f);
	m_camera.yaw += turn;
	if (m_cameraMode == CameraMode::FirstPerson && !m_cameraOverride) {
		m_camera.pitch = m_pitch;
		m_camera.roll = pose.roll * std::cos(facing) - pose.pitch * std::sin(facing); // la vue penche avec l'habitacle
	}
}

void Game::SetGrowth(ecs::Entity e, float scale) {
	auto *b = m_ecs.Get<voxel::Body>(e);
	auto *t = m_ecs.Get<voxel::Transform>(e);
	const auto *k = m_ecs.Get<voxel::Kind>(e);
	const auto half = b && t && k ? HalfExtentsOf(k->id) : std::nullopt;
	if (!half || IsPlayer(e))
		return;
	scale = std::clamp(scale, 0.05f, 20.f);
	const float before = b->halfExtents.y;
	b->halfExtents = *half * scale;
	t->position.y += b->halfExtents.y - before;
	m_ecs.Add(e, voxel::Growth{scale});
}

void Game::PlayClip(ecs::Entity e, std::string_view clip, bool loop) {
	if (!m_ecs.IsAlive(e))
		return;
	const auto *now = m_ecs.Get<voxel::PlayedClip>(e);
	if (now ? now->name == clip && (loop || clip.empty()) : clip.empty())
		return; // déjà en cours : sans à-coup
	// Un geste (coup, envol) se termine avant l'animation de fond, redemandée à chaque pas de jeu.
	if (now && !now->loop && !now->name.empty() && (loop || clip.empty()))
		if (const auto *k = m_ecs.Get<voxel::Kind>(e))
			if (const EntityRig *rig = m_content.FindEntityRig(k->id))
				if (const auto model = m_content.rigModels.find(rig->model); model != m_content.rigModels.end() && PlayedClipOf(e, model->second, m_entityAnimTime))
					return;
	const uint32_t serial = now ? now->serial + 1 : 1;
	m_ecs.Add(e, voxel::PlayedClip{std::string(clip), m_entityAnimTime, loop, serial});
}

const voxel::Animation *Game::PlayedClipOf(ecs::Entity e, const voxel::Model &model, float now) const {
	const auto *played = m_ecs.Get<voxel::PlayedClip>(e);
	if (!played || played->name.empty())
		return nullptr;
	const auto it = std::ranges::find(model.animations, played->name, &voxel::Animation::name);
	if (it == model.animations.end() || (!played->loop && now - played->start > it->length))
		return nullptr;
	return &*it;
}

void Game::SetSpin(ecs::Entity e, float radiansPerSecond) {
	if (radiansPerSecond == 0.f)
		m_spins.erase(e.Bits());
	else if (m_ecs.IsAlive(e) && !IsPlayer(e))
		m_spins[e.Bits()] = std::clamp(radiansPerSecond, -20.f, 20.f);
}

void Game::TurnEntities(float dt) {
	std::erase_if(m_spins, [&](const auto &spin) {
		auto *t = m_ecs.Get<voxel::Transform>(ecs::Entity::FromBits(spin.first));
		if (t)
			t->yaw += spin.second * dt;
		return !t;
	});
}

std::vector<Game::VehicleControl> Game::ControlsOf(std::string_view kind) const {
	std::vector<VehicleControl> out;
	const auto def = m_content.contentDefs.find("entity:" + std::string(kind));
	const EntityRig *rig = m_content.FindEntityRig(kind);
	const auto model = rig ? m_content.rigModels.find(rig->model) : m_content.rigModels.end();
	if (def == m_content.contentDefs.end() || !def->second || model == m_content.rigModels.end())
		return out;
	const dataio::NodePtr list = def->second->Get("controls");
	if (!list || !list->IsArray())
		return out;
	for (const dataio::NodePtr &c : list->AsArray())
		if (const auto box = voxel::VehiclePartBounds(model->second, (*c)["part"]->AsString(), rig->scale))
			out.push_back({std::string((*c)["id"]->AsString()), std::string((*c)["label"]->AsString()), box->min, box->max});
	return out;
}

std::optional<Game::VehicleControl> Game::AimedControl(const math::FVector3 &eye, const math::FVector3 &dir) const {
	const auto *on = m_riding ? m_ecs.Get<voxel::Transform>(m_riding->vehicle) : nullptr;
	const auto *kind = on ? m_ecs.Get<voxel::Kind>(m_riding->vehicle) : nullptr;
	if (!kind)
		return std::nullopt;
	// Le regard dans le repère du véhicule : les boîtes y sont droites.
	const voxel::VehiclePose pose = PoseOf(m_riding->vehicle);
	const math::FVector3 o = pose.LocalPoint(eye), d = pose.LocalDirection(dir);
	std::optional<VehicleControl> best;
	float nearest = 3.f; // à portée de main
	for (VehicleControl &control : ControlsOf(kind->id)) {
		constexpr float kMargin = 0.05f; // une pièce mince reste facile à viser
		float from = 0.f, to = nearest;
		for (int a = 0; a < 3 && from <= to; ++a) {
			const float lo = control.min[a] - kMargin - o[a], hi = control.max[a] + kMargin - o[a];
			if (std::fabs(d[a]) < 1e-6f) {
				if (lo > 0.f || hi < 0.f)
					to = -1.f;
				continue;
			}
			from = std::max(from, std::min(lo / d[a], hi / d[a]));
			to = std::min(to, std::max(lo / d[a], hi / d[a]));
		}
		if (from <= to) {
			nearest = from;
			best = std::move(control);
		}
	}
	return best;
}

math::FVector3 Game::RideDirection(const math::FVector3 &v) const {
	if (!m_riding)
		return voxel::VehiclePose{.yaw = m_yaw}.Direction(v);
	return voxel::VehiclePose{.yaw = m_riding->yaw, .pitch = m_riding->pitch, .roll = m_riding->roll}.Direction(v);
}

math::FVector3 Game::RiderEye() const {
	voxel::AvatarInput in;
	in.state = voxel::AvatarState::Ride;
	in.lookPitch = m_pitch;
	const math::FVector3 eye = voxel::AvatarEye(voxel::ComputeAvatarPose(in));
	return m_restAnchor + RideDirection(eye);
}

/// Contour de la commande visée.
void Game::DrawAimedControl(sdl3::Canvas &c, const sdl3::FRect &area) const {
	const auto *on = m_aimedControl && m_riding ? m_ecs.Get<voxel::Transform>(m_riding->vehicle) : nullptr;
	if (!on)
		return;
	const math::FMatrix4 vp = m_camera.ViewProjection(area.h > 0.f ? area.w / area.h : 1.f);
	const voxel::VehiclePose pose = PoseOf(m_riding->vehicle);
	std::array<math::FVector2, 8> at;
	for (size_t i = 0; i < at.size(); ++i) {
		const math::FVector3 p = pose.Point({(i & 1 ? m_aimedControl->max : m_aimedControl->min).x, (i & 2 ? m_aimedControl->max : m_aimedControl->min).y, (i & 4 ? m_aimedControl->max : m_aimedControl->min).z});
		const math::FVector4 q = vp * math::FVector4{p.x, p.y, p.z, 1.f};
		if (q.w <= 0.05f)
			return;
		at[i] = {area.x + (q.x / q.w * 0.5f + 0.5f) * area.w, area.y + (0.5f - q.y / q.w * 0.5f) * area.h};
	}
	for (size_t i = 0; i < at.size(); ++i)
		for (const size_t axis : {1u, 2u, 4u})
			if (!(i & axis))
				c.Line(at[i].x, at[i].y, at[i | axis].x, at[i | axis].y, m_ui.Style().accent, 2.f);
}

std::vector<ecs::Entity> Game::Riders(ecs::Entity vehicle) {
	std::vector<ecs::Entity> out;
	for (const ecs::Entity e : PlayerEntities())
		WithPlayer(e, [&] {
			if (m_riding && m_riding->vehicle == vehicle)
				out.push_back(e);
		});
	return out;
}

} // namespace voxelia
