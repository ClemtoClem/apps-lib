// Voxelia — véhicules à roues (JSON « vehicle » d'une entité) : châssis suspendu et conduite.
//
// Le calcul est dans la bibliothèque (`voxel/vehicle.hpp`) ; un plugin ne donne que les commandes
// (`entity.drive`). Un client refait seulement le châssis, d'après le terrain et le mouvement reçu.
#include <algorithm>
#include <cmath>

#include "voxelia/game/game.hpp"

namespace voxelia {

const voxel::VehicleDef *Game::VehicleOf(std::string_view kind) {
	if (const auto it = m_vehicleDefs.find(kind); it != m_vehicleDefs.end())
		return it->second ? &*it->second : nullptr;
	std::optional<voxel::VehicleDef> def;
	if (const auto json = m_content.contentDefs.find("entity:" + std::string(kind)); json != m_content.contentDefs.end() && json->second) {
		const EntityRig *rig = m_content.FindEntityRig(kind);
		const auto model = rig ? m_content.rigModels.find(rig->model) : m_content.rigModels.end();
		def = voxel::ParseVehicle(json->second->Get("vehicle"), model == m_content.rigModels.end() ? nullptr : &model->second, rig ? rig->scale : 1.f);
	}
	const auto &kept = m_vehicleDefs.emplace(std::string(kind), std::move(def)).first->second;
	return kept ? &*kept : nullptr;
}

void Game::UpdateVehicles(float dt) {
	if (dt <= 0.f)
		return;
	std::erase_if(m_vehicles, [&](const auto &v) { return !m_ecs.IsAlive(ecs::Entity::FromBits(v.first)); });
	m_ecs.MakeQuery<const voxel::Kind, voxel::Transform, voxel::Velocity, voxel::Body>().Each([&](ecs::Entity e, const voxel::Kind &kind, voxel::Transform &t, voxel::Velocity &v, voxel::Body &b) {
		const voxel::VehicleDef *def = VehicleOf(kind.id);
		if (!def)
			return;
		voxel::VehicleState &state = m_vehicles[e.Bits()];
		voxel::SuspendVehicle(*m_world, *def, state, t, b, dt, Remote());
		if (!Remote())
			voxel::DriveVehicle(*def, state, t, v, b, std::min(dt, 0.05f));
	});
}

voxel::VehicleState *Game::VehicleStateOf(ecs::Entity e) {
	const auto *kind = m_ecs.Get<voxel::Kind>(e);
	return kind && VehicleOf(kind->id) ? &m_vehicles[e.Bits()] : nullptr;
}

voxel::VehiclePose Game::PoseOf(ecs::Entity e) const {
	const auto *t = m_ecs.Get<voxel::Transform>(e);
	const auto *b = m_ecs.Get<voxel::Body>(e);
	const auto *kind = m_ecs.Get<voxel::Kind>(e);
	if (!t)
		return {};
	if (const auto state = m_vehicles.find(e.Bits()); kind && state != m_vehicles.end() && state->second.ready)
		if (const auto def = m_vehicleDefs.find(kind->id); def != m_vehicleDefs.end() && def->second)
			return state->second.Pose(*def->second, *t);
	return voxel::VehiclePose::Upright(*t, b ? *b : voxel::Body{.halfExtents = {}});
}

math::FVector3 Game::SeatIn(ecs::Entity vehicle, const math::FVector3 &seat) const {
	const auto *b = m_ecs.Get<voxel::Body>(vehicle);
	return PoseOf(vehicle).Point(seat + math::FVector3{0.f, b ? b->halfExtents.y : 0.f, 0.f});
}

float Game::SlopeSink(const math::FVector3 &position, const math::FVector3 &half) const {
	// Une boîte droite s'appuie sur une pente par son bord le plus haut : dessinés là, les pieds flotteraient.
	const float feet = position.y - half.y;
	float top = 0.f;
	bool sloped = false;
	const math::FAABB below{{position.x - half.x, feet - 0.05f, position.z - half.z}, {position.x + half.x, feet + 0.05f, position.z + half.z}};
	if (!m_world->Collide(below, 1, -1.f, top, nullptr, &sloped) || !sloped)
		return 0.f;
	const auto ground = m_world->GroundHeight({position.x, feet + 0.05f, position.z}, 1.f + 2.f * half.x);
	return ground ? std::clamp(*ground - feet, -2.f * half.x, 0.f) : 0.f;
}

} // namespace voxelia
