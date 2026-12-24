// Assemblages mobiles : un groupe de blocs (presse-papiers) devenu une entité. Il se déplace à sa
// vitesse, arrête les corps comme de vrais blocs et emporte le joueur qui s'y tient. Ce qu'il fait
// (ascenseur, pont, plateforme…) est une règle des mods.
#include <cmath>
#include <numbers>

#include <diagnostics/trace.hpp>

#include "voxelia/game/game.hpp"

namespace voxelia {

ecs::Entity Game::SpawnAssembly(const Clip &clip, const math::FVector3 &corner, bool carry) {
	if (clip.Empty() || clip.cells.size() > 16'384)
		return {};
	const ecs::Entity e = m_ecs.Spawn(voxel::Transform{corner, 0.f}, voxel::Velocity{}, voxel::Kind{"voxel:assembly"}, voxel::Transient{}, voxel::GridCell{});
	// Éclairage : la lampe la plus forte de l'assemblage.
	float best = 0.f;
	voxel::LightEmitter light;
	for (int y = 0; y < clip.size.y; ++y)
		for (int z = 0; z < clip.size.z; ++z)
			for (int x = 0; x < clip.size.x; ++x)
				if (const voxel::BlockId id = clip.At(x, y, z); id != kVoidBlock && id != voxel::kAir)
					if (const float l = float(m_content.blocks.Get(id).light); l > best) {
						best = l;
						light.offset = {float(x) + 0.5f, float(y) - 0.2f, float(z) + 0.5f};
					}
	if (best > 0.f) {
		light.intensity = best / 10.f;
		light.range = best * 0.8f;
		m_ecs.Add(e, light);
	}
	m_assemblies.insert_or_assign(e.Bits(), Assembly{e, clip, carry});
	return e;
}

bool Game::SetAssemblyBlock(ecs::Entity e, const math::IVec3 &cell, voxel::BlockId id) {
	const auto it = m_assemblies.find(e.Bits());
	if (it == m_assemblies.end() || !it->second.clip.Contains(cell.x, cell.y, cell.z))
		return false;
	Clip &c = it->second.clip;
	c.Set(cell.x, cell.y, cell.z, id, c.orient.empty() ? uint8_t{0} : c.orient[c.Index(cell.x, cell.y, cell.z)]);
	return true;
}

void Game::UpdateAssemblies(float dt) {
	DIAG_ZONE("Game::UpdateAssemblies");
	m_world->obstacles.clear();
	std::erase_if(m_assemblies, [this](const auto &a) { return !m_ecs.IsAlive(a.second.entity); });
	auto *player = m_ecs.Get<voxel::Transform>(m_player);
	const auto *body = m_ecs.Get<voxel::Body>(m_player);
	for (auto &[bits, a] : m_assemblies) {
		auto *t = m_ecs.Get<voxel::Transform>(a.entity);
		const auto *v = m_ecs.Get<voxel::Velocity>(a.entity);
		if (!t || !v)
			continue;
		const math::FVector3 size = a.clip.size.ToFloat();
		const math::FVector3 delta = v->value * dt;
		// Passager : déplacé avec le plancher, avant que celui-ci ne le rattrape.
		if (a.carry && player && body) {
			const math::FVector3 q = player->position - t->position;
			const float feet = q.y - body->halfExtents.y;
			if (q.x > 0.f && q.x < size.x && q.z > 0.f && q.z < size.z && feet > -0.2f && feet < size.y + 0.3f) {
				player->position += delta;
				m_fallStartY = player->position.y;
			}
		}
		t->position += delta;
		if (!player || (player->position - (t->position + size * 0.5f)).Length() > size.Length() + 4.f)
			continue;
		for (int y = 0; y < a.clip.size.y; ++y)
			for (int z = 0; z < a.clip.size.z; ++z)
				for (int x = 0; x < a.clip.size.x; ++x) {
					const voxel::BlockId id = a.clip.At(x, y, z);
					if (id == kVoidBlock || !m_content.blocks.IsSolid(id))
						continue;
					const math::FVector3 c = t->position + math::FVector3{float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f};
					const uint8_t o = a.clip.orient.empty() ? uint8_t{0} : a.clip.orient[a.clip.Index(x, y, z)];
					const std::vector<voxel::BlockBox> &col = m_content.blocks.Get(id).collision;
					if (col.empty()) {
						m_world->obstacles.push_back({c - math::FVector3(0.5f), c + math::FVector3(0.5f)});
						continue;
					}
					for (const voxel::BlockBox &local : col) {
						const voxel::BlockBox b = voxel::RotateBox(local, o);
						m_world->obstacles.push_back({c + math::FVector3{b[0], b[1], b[2]}, c + math::FVector3{b[3], b[4], b[5]}});
					}
				}
	}
}

void Game::DrawAssemblies() {
	for (const auto &[bits, a] : m_assemblies) {
		const auto *t = m_ecs.Get<voxel::Transform>(a.entity);
		if (!t || (t->position - m_camera.position).Length() > float(m_world->Config().viewDistance * voxel::kChunkSize))
			continue;
		auto hidden = [&](int x, int y, int z) {
			const voxel::BlockId id = a.clip.At(x, y, z);
			return id != kVoidBlock && m_content.blocks.IsOpaque(id);
		};
		for (int y = 0; y < a.clip.size.y; ++y)
			for (int z = 0; z < a.clip.size.z; ++z)
				for (int x = 0; x < a.clip.size.x; ++x) {
					const voxel::BlockId id = a.clip.At(x, y, z);
					if (id == kVoidBlock || id == voxel::kAir || (hidden(x + 1, y, z) && hidden(x - 1, y, z) && hidden(x, y + 1, z) && hidden(x, y - 1, z) &&
																  hidden(x, y, z + 1) && hidden(x, y, z - 1)))
						continue;
					const math::FVector3 c = t->position + math::FVector3{float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f};
					const uint8_t o = a.clip.orient.empty() ? uint8_t{0} : a.clip.orient[a.clip.Index(x, y, z)];
					const auto sky = uint8_t(std::lround(SkyLightNear(c) * 15.f));
					voxel::AppendBlockModel(*m_content.meshContext, id, c, 1.f, -float(o & 3) * std::numbers::pi_v<float> * 0.5f, m_sceneDetail, sky);
				}
	}
}

} // namespace voxelia
