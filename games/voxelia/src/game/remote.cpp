// Client d'un serveur : joueurs et créatures envoyés par le serveur (« fantômes » animés ici).
#include <algorithm>
#include <cmath>
#include <format>

#include <diagnostics/trace.hpp>

#include "voxelia/game/game.hpp"

namespace voxelia {

ecs::Entity Game::EnsurePuppet(uint64_t id, std::string_view kind, std::string_view skin, std::string_view props, bool player, float scale) {
	Puppet &p = m_puppets[id];
	if (!m_ecs.IsAlive(p.entity)) {
		p.player = player;
		p.entity = m_ecs.Spawn(voxel::Transform{}, voxel::Velocity{}, voxel::Body{{0.3f, 0.9f, 0.3f}}, voxel::Health{20, 20}, voxel::Kind{std::string(kind)},
							   voxel::Skin{std::string(skin)}, voxel::Transient{}, voxel::GridCell{});
		if (auto *b = m_ecs.Get<voxel::Body>(p.entity)) {
			b->collide = false;
			b->gravity = 0.f;
			if (const auto half = player ? std::nullopt : HalfExtentsOf(kind)) // dessinée les pieds au sol
				b->halfExtents = *half;
		}
	}
	if (const auto *s = m_ecs.Get<voxel::Skin>(p.entity); s && s->id != skin)
		m_ecs.Add(p.entity, voxel::Skin{std::string(skin)});
	if (!player && scale != 1.f)
		SetGrowth(p.entity, scale);
	if (!props.empty())
		m_ecs.Add(p.entity, voxel::Props{std::string(props)});
	return p.entity;
}

void Game::RemovePuppet(uint64_t id) {
	const auto it = m_puppets.find(id);
	if (it == m_puppets.end())
		return;
	ReleaseAvatar(it->second.view);
	if (m_ecs.IsAlive(it->second.entity))
		m_world->DespawnEntity(it->second.entity);
	m_puppets.erase(it);
}

void Game::ClearPuppets() {
	while (!m_puppets.empty())
		RemovePuppet(m_puppets.begin()->first);
}

void Game::UpdatePuppets(float dt) {
	DIAG_ZONE("Game::UpdatePuppets");
	constexpr float kStep = 0.1f; // deux envois du serveur : le mouvement reste fluide
	for (auto &[id, p] : m_puppets) {
		auto *t = m_ecs.Get<voxel::Transform>(p.entity);
		if (!t)
			continue;
		p.time += dt;
		const float k = std::min(1.f, p.time / kStep);
		const math::FVector3 before = t->position;
		t->position = p.from + (p.to - p.from) * k;
		float turn = std::remainder(p.yawTo - p.yawFrom, math::TAU);
		t->yaw = p.yawFrom + turn * k;
		if (auto *v = m_ecs.Get<voxel::Velocity>(p.entity))
			v->value = dt > 0.f ? (t->position - before) / dt : math::FVector3{};
		if (auto *b = m_ecs.Get<voxel::Body>(p.entity)) { // l'appui n'est pas envoyé : il se voit d'ici
			const math::FVector3 feet = t->position - math::FVector3{0.f, b->halfExtents.y, 0.f};
			b->onGround = m_world->BoxIntersectsSolid({feet - math::FVector3{b->halfExtents.x, 0.06f, b->halfExtents.z}, feet + math::FVector3{b->halfExtents.x, 0.02f, b->halfExtents.z}});
		}
		if (!p.player)
			continue;
		const math::FVector3 d = t->position - before;
		const float speed = dt > 0.f ? std::sqrt(d.x * d.x + d.z * d.z) / dt : 0.f;
		p.speed += (speed - p.speed) * std::min(1.f, dt * 10.f);
		p.animTime += dt;
		p.walkPhase += p.speed * dt * (p.state == voxel::AvatarState::Crouch ? 3.4f : 2.3f);
		p.swing = std::min(1.f, p.swing + dt * 3.2f);
		if (p.gesture != voxel::AvatarGesture::None) {
			p.gestureTime += dt;
			if (p.gestureTime >= voxel::AvatarGestureDuration(p.gesture))
				p.gesture = voxel::AvatarGesture::None;
		}
		voxel::AvatarInput in;
		in.state = p.state;
		in.swim = p.swim;
		in.time = p.animTime;
		in.walkPhase = p.walkPhase;
		in.speed = p.speed;
		in.lookPitch = p.pitch;
		in.gesture = p.gesture;
		in.gestureTime = p.gestureTime;
		in.swing = p.swing;
		in.holdingRight = p.held != 0;
		in.holdingLeft = p.offhand != 0;
		p.pose = avatar::BlendShortest(p.pose, AnimateAvatar(p.view, in, t->position, dt), std::min(1.f, dt * (p.view.clips.Playing() ? 26.f : 14.f)));
		if ((t->position - m_camera.position).LengthSq() > 48.f * 48.f)
			continue; // trop loin pour lire un visage
		// Les déclencheurs se lisent sur l'état reçu : l'expression n'est pas envoyée.
		using S = voxel::AvatarState;
		const auto *b = m_ecs.Get<voxel::Body>(p.entity);
		const bool ground = b && b->onGround;
		avatar::ExpressionInputs face;
		face.dead = p.state == S::Sleep;
		face.emote = p.gesture != voxel::AvatarGesture::None && p.gesture != voxel::AvatarGesture::EquipArmor ? 1.f : 0.f;
		face.sprinting = p.state == S::Walk && p.speed > 5.2f;
		face.jump = !ground && p.state != S::Fly && d.y > 0.5f * dt ? 1.f : 0.f;
		face.fall = p.state == S::FreeFall ? 1.f : 0.f;
		face.attack = p.swing < 1.f ? 1.f : 0.f;
		UpdateExpression(p.view, face, t->position + math::FVector3{0.f, 0.75f, 0.f}, t->yaw, dt);
		SoilAvatar(p.view, t->position - math::FVector3{0.f, 0.9f, 0.f}, p.state == S::Swim, ground && p.speed > 0.5f, dt);
	}
}

void Game::ReceiveSay(std::string_view text, sdl3::Color color) {
	m_ui.Notify(i18n::Localize(text), color);
	Log(std::string(text));
}

void Game::SetVitals(float health, float maxHealth) {
	if (auto *h = m_ecs.Get<voxel::Health>(m_player)) {
		if (health < h->current - 0.01f)
			m_hurtFlash = 0.55f;
		h->current = health;
		h->max = std::max(1.f, maxHealth);
	}
}

/// Noms au-dessus des autres joueurs.
void Game::DrawNameTags(sdl3::Canvas &c, const sdl3::FRect &area) {
	const math::FMatrix4 vp = m_camera.ViewProjection(area.h > 0.f ? area.w / area.h : 1.f);
	for (const auto &[id, p] : m_puppets) {
		if (!p.player || p.name.empty())
			continue;
		const auto *t = m_ecs.Get<voxel::Transform>(p.entity);
		if (!t || p.crouching)
			continue;
		const math::FVector3 at = t->position + math::FVector3{0.f, p.flipped ? -1.25f : 1.25f, 0.f};
		const float distance = (at - m_camera.position).Length();
		if (distance > 48.f)
			continue;
		const math::FVector4 q = vp * math::FVector4{at.x, at.y, at.z, 1.f};
		if (q.w <= 0.05f)
			continue;
		const float x = area.x + (q.x / q.w * 0.5f + 0.5f) * area.w, y = area.y + (0.5f - q.y / q.w * 0.5f) * area.h;
		const float size = std::clamp(17.f - distance * 0.18f, 10.f, 16.f), w = c.MeasureText(p.name, size, sdl3::CanvasFont::Bold);
		const sdl3::Color color = p.role == Role::Admin		  ? sdl3::Rgba(255, 120, 110)
								  : p.role == Role::Developer ? sdl3::Rgba(120, 190, 255)
								  : p.role == Role::Creative  ? sdl3::Rgba(140, 230, 140)
								  : p.role == Role::Visitor	  ? sdl3::Rgba(170, 176, 188)
															  : sdl3::Rgba(240, 242, 246);
		c.FillRoundRect({x - w * 0.5f - 5.f, y - size, w + 10.f, size + 5.f}, 4.f, sdl3::Rgba(0, 0, 0, 120));
		c.Text(x - w * 0.5f, y - size + 1.f, p.name, color, size, sdl3::CanvasFont::Bold);
	}
}

} // namespace voxelia
