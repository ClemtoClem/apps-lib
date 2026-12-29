// PNJ et créatures à deux jambes : le corps, les vêtements et les animations des personnages.
//
// La fiche d'une entité (`appearance`) donne quelques individus différents ; ceux qui se ressemblent
// partagent maillage et texture. Chacun garde sa posture, son visage et ses tissus tant qu'il est en vue.
#include <algorithm>
#include <cmath>
#include <format>

#include <diagnostics/trace.hpp>
#include <jobs/jobs.hpp>

#include "voxelia/avatar/npc.hpp"
#include "voxelia/game/game.hpp"
#include "voxelia/game/rotation.hpp"

namespace voxelia {

using S = voxel::AvatarState;

namespace {

constexpr float kNpcForget = 4.f;	// secondes hors de vue avant de libérer ses tampons
constexpr float kFallTime = 0.55f;	// chute d'un corps
// Une foule reste fluide : au-delà des plus proches, un niveau de détail en moins, puis deux.
constexpr size_t kFullDetail = 4, kMediumDetail = 14;

S StateOf(voxel::MotionState m) noexcept {
	switch (m) {
	case voxel::MotionState::Walk:
	case voxel::MotionState::Sprint: return S::Walk;
	case voxel::MotionState::Swim: return S::Swim;
	case voxel::MotionState::Fly: return S::Fly;
	case voxel::MotionState::Sleep: return S::Sleep;
	default: return S::Stand;
	}
}

} // namespace

const Game::NpcOutfit &Game::NpcOutfitOf(std::string_view kind, std::string_view lookId) {
	const std::string key = std::format("{}|{}", kind, lookId);
	if (const auto it = m_npcOutfits.find(key); it != m_npcOutfits.end())
		return it->second;
	NpcOutfit out;
	const auto [skin, variant] = avatar::SplitLook(lookId);
	if (const EntityRig *rig = m_content.FindEntityRig(kind); rig && rig->appearance) {
		const bool wearsSkin = avatar::NpcWearsSkin(rig->appearance);
		// Une image imposée par un plugin garde son modèle d'origine, sauf si le personnage la porte.
		if (wearsSkin || variant || skin.empty() || std::ranges::find(rig->skins, skin) != rig->skins.end()) {
			const auto files = [this](std::string_view id) -> std::filesystem::path {
				const size_t colon = id.find(':');
				const voxel::PluginInfo *plugin = colon == std::string_view::npos ? nullptr : m_content.plugins.Find(id.substr(0, colon));
				const std::filesystem::path inside = colon == std::string_view::npos ? std::filesystem::path{} : std::filesystem::path(id.substr(colon + 1)).lexically_normal();
				return plugin && !inside.empty() && !inside.is_absolute() && *inside.begin() != ".." ? plugin->directory / inside : std::filesystem::path{};
			};
			const std::string image(skin.empty() && !rig->skins.empty() ? std::string_view(rig->skins.front()) : skin);
			avatar::NpcLook made = avatar::MakeNpcLook(rig->appearance, kind, variant.value_or(0), image, files);
			out.look = std::move(made.look);
			const auto item = [&](const std::string &id) {
				const ItemId found = id.empty() ? ItemId{} : m_content.FindItem(id);
				return found ? ItemStack{found, 1} : ItemStack{};
			};
			out.gear.right = item(made.right);
			out.gear.left = item(made.left);
			for (size_t i = 0; i < std::min(made.armor.size(), out.gear.armor.size()); ++i)
				out.gear.armor[i] = item(made.armor[i]);
			out.scale = rig->scale;
		}
	}
	return m_npcOutfits.emplace(key, std::move(out)).first->second;
}

bool Game::DrawNpc(const NpcDraw &d) {
	DIAG_ZONE("Game::DrawNpc");
	const EntityRig *rig = m_content.FindEntityRig(d.kind);
	if (!rig || !rig->appearance || !FeatureOn("vanilla:npc_bodies"))
		return false;
	const NpcOutfit &outfit = NpcOutfitOf(d.kind, d.look);
	if (!outfit.look)
		return false;
	const float now = m_entityAnimTime;
	Npc &n = m_npcs[d.key];
	const bool fresh = n.lastSeen < 0.f || n.view.look != outfit.look;
	const float dt = fresh ? 0.f : std::clamp(now - n.lastSeen, 0.f, 0.1f);
	if (fresh) {
		ReleaseAvatar(n.view);
		n.view.look = outfit.look;
		n.animTime = float(d.key % 97) * 0.37f; // deux voisins ne respirent pas ensemble
	}
	n.lastSeen = now;
	const float scale = outfit.scale * d.grown, distance = (d.feet - m_npcEye).Length();
	const math::FVector3 origin = d.feet + math::FVector3{0.f, 0.9f * scale, 0.f};
	n.view.drawn = false;
	if (const float reach = 1.7f * std::max(scale, 0.5f); m_npcFrustum && !m_npcFrustum->Intersects({origin - math::FVector3{reach, reach, reach}, origin + math::FVector3{reach, reach, reach}}))
		return true; // hors du champ de vision
	n.animTime += dt;
	n.speed += (d.speed / std::max(scale, 0.1f) - n.speed) * std::min(1.f, dt * 10.f);
	n.walkPhase += n.speed * dt * 2.3f;
	n.swing = std::min(1.f, n.swing + dt * 3.2f);
	// Animation demandée par un plugin : l'une des siennes, ou le coup porté.
	if (d.played && d.played->serial != n.clipSerial) {
		n.clipSerial = d.played->serial;
		const auto &clips = outfit.look->clips;
		const auto own = std::ranges::find_if(clips, [&](const avatar::AvatarClip &c) { return c.id == d.played->name || c.source == d.played->name; });
		if (d.played->name.empty())
			n.view.clips.Stop();
		else if (own != clips.end() && own->use == avatar::ClipUse::Emote)
			n.view.clips.Play(size_t(own - clips.begin()));
		else if (d.played->name == "attack" && !fresh)
			n.swing = 0.f;
	}
	const bool dead = d.deadFor >= 0.f, falling = !d.onGround && d.state == voxel::MotionState::Fall;
	voxel::AvatarInput in;
	in.state = dead ? S::Stand : StateOf(d.state);
	if (in.state == S::Stand && n.speed > 0.35f && d.onGround)
		in.state = S::Walk; // encore en élan
	in.time = n.animTime;
	in.walkPhase = n.walkPhase;
	in.speed = n.speed;
	in.swing = n.swing;
	in.holdingRight = !outfit.gear.right.Empty();
	in.holdingLeft = !outfit.gear.left.Empty();
	// La tête suit le joueur proche.
	float turn = 0.f;
	if (!dead && in.state != S::Sleep && in.state != S::Fly) {
		const math::FVector3 to = m_camera.position - (origin + math::FVector3{0.f, 0.72f * scale, 0.f});
		if (const float flat = std::sqrt(to.x * to.x + to.z * to.z); to.LengthSq() < 64.f && flat > 0.3f) {
			const float c = std::cos(d.yaw), s = std::sin(d.yaw), a = std::atan2(to.x * c + to.z * s, to.x * s - to.z * c);
			if (std::fabs(a) < 1.9f) { // rien de naturel à regarder derrière soi
				turn = std::clamp(a, -1.1f, 1.1f);
				in.lookPitch = std::clamp(std::atan2(to.y, flat), -0.6f, 0.6f);
			}
		}
	}
	n.turn += (turn - n.turn) * std::min(1.f, dt * 6.f);
	const voxel::AvatarPose target = AnimateAvatar(n.view, in, origin, dt);
	n.pose = fresh ? target : avatar::BlendShortest(n.pose, target, std::min(1.f, dt * (n.view.clips.Playing() ? 26.f : 12.f)));
	voxel::AvatarPose pose = n.pose;
	pose.rotation[size_t(voxel::AvatarPart::Head)].y -= n.turn;
	math::FMatrix4 lean = math::FMatrix4::Identity();
	if (dead) { // tombe à la renverse, puis reste étendu
		const float t = std::clamp(d.deadFor / kFallTime, 0.f, 1.f), eased = t * t;
		lean = math::FMatrix4::Translation({0.f, 0.14f * eased - 0.9f, 0.f}) * RotationXYZ({eased * math::PI * 0.5f, 0.f, 0.f}) * math::FMatrix4::Translation({0.f, 0.9f, 0.f});
		for (const auto part : {voxel::AvatarPart::ArmRight, voxel::AvatarPart::ArmLeft})
			pose.rotation[size_t(part)].z += (part == voxel::AvatarPart::ArmRight ? 0.7f : -0.7f) * eased;
	}
	if (distance < 24.f) {
		avatar::ExpressionInputs face;
		face.dead = dead || in.state == S::Sleep;
		face.fall = falling ? 1.f : 0.f;
		face.attack = n.swing < 1.f ? 1.f : 0.f;
		n.view.hurtTime = std::max(n.view.hurtTime, d.hurt ? 0.4f : 0.f);
		UpdateExpression(n.view, face, origin + math::FVector3{0.f, 0.75f * scale, 0.f}, d.yaw, dt);
	}
	const math::FMatrix4 body = math::FMatrix4::Translation(origin) * RotationY(d.yaw) * math::FMatrix4::Scale({scale, scale, scale}) * lean;
	m_npcQueue.push_back({&n, &outfit, pose, in.state, origin, d.yaw, distance, body, d.tint});
	return true;
}

/// Pose tous les PNJ de l'image en parallèle : les plus proches de la caméra gardent le plein détail.
void Game::FlushNpcs() {
	DIAG_ZONE("Game::FlushNpcs");
	std::ranges::sort(m_npcQueue, {}, &NpcQueued::distance);
	struct Job {
		AvatarDraw draw;
		avatar::AvatarFrame frame;
		bool build = true;
	};
	std::vector<Job> jobs;
	jobs.reserve(m_npcQueue.size());
	for (size_t i = 0; i < m_npcQueue.size(); ++i) {
		NpcQueued &q = m_npcQueue[i];
		AvatarView &v = q.npc->view;
		const int lod = std::max(avatar::AvatarLod(q.distance), i < kFullDetail ? 0 : i < kMediumDetail ? 1 : 2);
		const AvatarDraw draw{.view = v, .gear = q.outfit->gear, .skin = {}, .pose = q.pose, .state = q.state, .animTime = q.npc->animTime, .walkPhase = q.npc->walkPhase,
							  .origin = q.origin, .yaw = q.yaw, .body = q.body, .tint = q.tint, .distance = q.distance, .firstPerson = false, .animate = lod < 2};
		if (!DressAvatar(v, {}, draw.gear.armor, false) || !v.instance.Model())
			continue;
		const bool still = q.npc->builtLod == lod && q.npc->builtModel == v.key && m_npcFrame - q.npc->builtFrame == 1;
		if (still && (lod == 2 || (lod == 1 && q.distance > 10.f))) {
			v.origin = q.origin, v.yaw = q.yaw, v.drawn = true;
			jobs.push_back({draw, {}, false});
		} else if (const auto frame = PrepareAvatar(draw, lod)) {
			q.npc->builtLod = lod, q.npc->builtModel = v.key, q.npc->builtFrame = m_npcFrame;
			jobs.push_back({draw, *frame, true});
		}
	}
	++m_npcFrame;
	jobs::ParallelFor(0, jobs.size(), 1, [&](size_t i) {
		if (!jobs[i].build)
			return;
		DIAG_ZONE("AvatarInstance::Build");
		AvatarView &v = jobs[i].draw.view;
		v.vertices.clear();
		v.ranges = v.instance.Build(jobs[i].frame, v.vertices);
	});
	DIAG_ZONE("Game::EmitNpcs");
	uint32_t first = kNpcRange;
	for (const Job &j : jobs) {
		avatar::AvatarRanges r = j.draw.view.ranges;
		r.opaqueFirst += first, r.glassFirst += first;
		first += uint32_t(j.draw.view.vertices.size());
		m_npcVertices.push_back(j.draw.view.vertices);
		EmitAvatar(j.draw, r);
	}
	m_npcQueue.clear();
}

void Game::ForgetNpcs(bool all) {
	std::erase_if(m_npcs, [&](auto &entry) {
		if (!all && m_entityAnimTime - entry.second.lastSeen < kNpcForget)
			return false;
		ReleaseAvatar(entry.second.view);
		return true;
	});
	if (all)
		m_npcOutfits.clear();
}

} // namespace voxelia
