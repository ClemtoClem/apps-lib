// Personnages dans le monde : apparence, expressions, salissures, équipement, lueurs et émotes.
//
// Le maillage du corps vient de `avatar::AvatarModel`, partagé entre joueurs identiques et cuit sur le
// pool ; ce fichier choisit lequel montrer et ajoute ce que le jeu impose (objets tenus, armure). La
// boîte de collision et le point de vue ne dépendent jamais de l'apparence.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

#include <dataio/json.hpp>
#include <diagnostics/trace.hpp>
#include <sdl3/sdl3.hpp>
#include <ui/i18n.hpp>

#include "voxelia/game/game.hpp"
#include "voxelia/game/rotation.hpp"

namespace voxelia {

using voxel::AvatarPart;
using S = voxel::AvatarState;

namespace {

/// Pixels 16×16 (moyenne par blocs) d'une couche de texture de bloc.
void LayerThumbnail(const std::vector<uint8_t> &layers, uint16_t layer, uint8_t *out16, int outPitch) {
	constexpr int kStep = voxel::kTextureSize / 16;
	const uint8_t *px = layers.data() + size_t(layer) * voxel::kTextureSize * voxel::kTextureSize * 4;
	for (int y = 0; y < 16; ++y)
		for (int x = 0; x < 16; ++x) {
			uint32_t acc[4] = {};
			for (int sy = 0; sy < kStep; ++sy)
				for (int sx = 0; sx < kStep; ++sx) {
					const uint8_t *q = px + (size_t(y * kStep + sy) * voxel::kTextureSize + size_t(x * kStep + sx)) * 4;
					for (int k = 0; k < 4; ++k)
						acc[k] += q[k];
				}
			uint8_t *o = out16 + size_t(y) * size_t(outPitch) + size_t(x) * 4;
			for (int k = 0; k < 4; ++k)
				o[k] = uint8_t(acc[k] / uint32_t(kStep * kStep));
		}
}

/// Nom d'animation d'un état de l'avatar (cherché dans les animations du rig édité).
const char *AvatarAnimName(voxel::AvatarState s) {
	switch (s) {
	case voxel::AvatarState::Walk: return "walk";
	case voxel::AvatarState::Crouch: return "crouch";
	case voxel::AvatarState::Sit: return "sit";
	case voxel::AvatarState::Sleep: return "sleep";
	case voxel::AvatarState::Swim: return "swim";
	case voxel::AvatarState::FreeFall: return "freefall";
	case voxel::AvatarState::Fly: return "fly";
	case voxel::AvatarState::Climb: return "climb";
	case voxel::AvatarState::Ride: return "ride";
	default: return "idle";
	}
}

/// Un skin porté tel quel, sans aucune pièce : seul cas où un rig retouché dans l'atelier s'affiche.
bool PlainSkin(const avatar::Appearance &a) {
	return a.wearSkin && a.layers.empty() && a.appendices.empty() && a.shapes.empty() && a.customLayers.empty() && a.sockets.empty() &&
		   a.face.hair == avatar::HairStyle::None && a.rig.bodyPlan == avatar::BodyPlan::Humanoid;
}

/// Le rig a une autre forme que celui d'origine, ou ses propres animations.
bool RigEdited(const voxel::Model &m) {
	if (!m.animations.empty())
		return true;
	const voxel::Model standard = voxel::BuildAvatarRig();
	if (m.parts.size() != standard.parts.size())
		return true;
	for (size_t i = 0; i < m.parts.size(); ++i) {
		if (m.parts[i].boxes.size() != 1 || m.parts[i].name != standard.parts[i].name)
			return true;
		const math::FVector3 d = m.parts[i].boxes[0].size - standard.parts[i].boxes[0].size;
		if (std::max({std::fabs(d.x), std::fabs(d.y), std::fabs(d.z)}) > 1.5f)
			return true;
	}
	return false;
}

/// Texte raccourci de « … » pour tenir dans la largeur (coupé entre deux caractères UTF-8).
std::string FitText(sdl3::Canvas &c, const std::string &text, float width, float size) {
	if (c.MeasureText(text, size) <= width)
		return text;
	std::string cut = text;
	while (!cut.empty()) {
		while (!cut.empty() && (uint8_t(cut.back()) & 0xC0) == 0x80)
			cut.pop_back();
		if (!cut.empty())
			cut.pop_back();
		if (c.MeasureText(cut + "…", size) <= width)
			break;
	}
	return cut + "…";
}

} // namespace

// ── Apparence portée ─────────────────────────────────────────────────────────

bool Game::DressAvatar(AvatarView &v, std::string_view skin, std::span<const ItemStack> armor, bool wait) {
	bool changed = !v.worn;
	if (!v.base || v.source != v.look || v.skin != skin) {
		v.source = v.look;
		v.skin = skin;
		if (!v.look)
			v.base = std::make_shared<const avatar::Appearance>(avatar::SkinAppearance(skin));
		else if (!skin.empty() && v.look->baseSkin != skin) { // skin imposé par une commande ou un plugin
			auto other = std::make_shared<avatar::Appearance>(*v.look);
			other->baseSkin = skin;
			other->wearSkin = true;
			v.base = std::move(other);
		} else
			v.base = v.look;
		changed = true;
	}
	std::array<uint8_t, 3> level{};
	if (v.base->fx.dynamicDirt)
		for (size_t i = 0; i < 3; ++i) // hystérésis : le niveau ne change pas à la moindre goutte
			level[i] = std::fabs(v.dirt[i] - float(v.dirtLevel[i])) > 0.7f ? uint8_t(std::lround(v.dirt[i])) : v.dirtLevel[i];
	decltype(v.armor) metal{};
	for (size_t i = 0; i < std::min(armor.size(), metal.size()); ++i)
		if (const ItemDef *d = armor[i].Empty() ? nullptr : m_content.Item(armor[i].id))
			metal[i] = d->color;
	const auto same = [](const std::optional<sdl3::Color> &a, const std::optional<sdl3::Color> &b) {
		return a.has_value() == b.has_value() && (!a || (a->r == b->r && a->g == b->g && a->b == b->b));
	};
	if (changed || level != v.dirtLevel || !std::ranges::equal(metal, v.armor, same)) {
		v.dirtLevel = level;
		v.armor = metal;
		const bool armored = std::ranges::any_of(metal, [](const auto &c) { return c.has_value(); }) && !(m_avatarRigEdited && PlainSkin(*v.base));
		if (level != std::array<uint8_t, 3>{} || armored) {
			auto dressed = std::make_shared<avatar::Appearance>(*v.base);
			dressed->fx.liveMud = level[0], dressed->fx.liveDust = level[1], dressed->fx.liveSnow = level[2];
			for (size_t i = 0; armored && i < metal.size(); ++i)
				if (metal[i])
					avatar::WearArmor(*dressed, i, *metal[i]);
			v.worn = std::move(dressed);
		} else
			v.worn = v.base;
		v.wornHash = avatar::AppearanceHash(*v.worn);
	}
	if (v.key == v.wornHash)
		return v.instance.Model() != nullptr;
	const auto pixels = [&] { return v.worn->wearSkin ? m_content.PlayerSkinPixels(v.worn->baseSkin) : std::vector<uint8_t>{}; };
	// L'ancien maillage reste affiché pendant la cuisson du nouveau.
	auto model = wait && !v.instance.Model() ? m_avatarCache.Acquire(*v.worn, pixels()) : m_avatarCache.Request(v.wornHash, v.worn, pixels);
	if (model) {
		v.instance.SetModel(std::move(model));
		v.key = v.wornHash;
	}
	return v.instance.Model() != nullptr;
}

uint64_t Game::AvatarImage(const std::shared_ptr<const avatar::AvatarModel> &model) {
	if (const auto it = m_avatarTextures.find(model->Hash()); it != m_avatarTextures.end() && !it->second.model.expired())
		return it->second.handle;
	std::erase_if(m_avatarTextures, [&](const auto &e) {
		if (!e.second.model.expired())
			return false;
		m_renderer->ReleaseModel(e.second.handle);
		return true;
	});
	const uint64_t handle = m_renderer->UploadModel(std::format("avatar:{:016x}:{}", model->Hash(), ++m_avatarAtlasRevision), model->Atlas(), avatar::AvatarModel::kAtlas, model->AtlasHeight());
	m_avatarTextures[model->Hash()] = {model, handle};
	return handle;
}

void Game::ReleaseAvatar(AvatarView &v) {
	if (v.gearModel && m_renderer)
		m_renderer->ReleaseModel(v.gearModel);
	v = {};
}

// ── Expressions et salissures ────────────────────────────────────────────────

void Game::ApplyEmote(AvatarView &v, int code) {
	if (code == kEmoteClear) {
		v.manual.reset();
		v.microTime = 0.f;
		v.clips.Stop();
	} else if (code >= kEmoteClip) {
		v.clips.Play(size_t(code - kEmoteClip));
	} else if (code >= kEmoteMicro && code < kEmoteMicro + int(avatar::MicroExpression::Count)) {
		v.micro = avatar::MicroExpression(code - kEmoteMicro);
		v.microTime = 2.f;
	} else if (code >= kEmoteExpression && code < kEmoteExpression + int(avatar::Expression::Count)) {
		v.manual = avatar::Expression(code - kEmoteExpression);
		v.manualTime = 8.f;
	}
}

voxel::AvatarPose Game::AnimateAvatar(AvatarView &v, const voxel::AvatarInput &in, const math::FVector3 &at, float dt) {
	const voxel::AvatarPose base = voxel::ComputeAvatarPose(in);
	if (!v.look || v.look->clips.empty())
		return base;
	std::vector<std::string> cues;
	const voxel::AvatarPose pose = v.clips.Update(v.look.get(), in, base, dt, m_options.headless ? nullptr : &cues);
	for (std::string &cue : cues) { // chacun joue chez soi les sons des personnages qu'il voit
		if (m_oneShots.size() > 64)
			break;
		const auto own = std::ranges::find(v.look->sounds, cue, &avatar::AvatarSound::name);
		OneShot shot{(uint64_t(1) << 62) | m_nextSoundKey++, std::move(cue), at, 0.8f, 6.f};
		if (own != v.look->sounds.end())
			shot.sound = std::format("avatar_{:016x}", own->hash), shot.data = own->data;
		m_oneShots.push_back(std::move(shot));
	}
	return pose;
}

void Game::UpdateExpression(AvatarView &v, avatar::ExpressionInputs in, const math::FVector3 &head, float yaw, float dt) {
	for (float *t : {&v.hurtTime, &v.healTime, &v.microTime})
		*t = std::max(0.f, *t - dt);
	if (v.manual && (v.manualTime -= dt) <= 0.f)
		v.manual.reset();
	in.damage = v.hurtTime;
	in.heal = v.healTime;
	in.manualOverride = v.manual.has_value();
	in.manual = v.manual.value_or(avatar::Expression::Neutral);
	in.micro = v.microTime > 0.f ? v.micro : avatar::MicroExpression::None;
	in.time = m_entityAnimTime;
	if (m_weather != WeatherKind::Clear && m_weatherIntensity > 0.4f && SkyLightNear(head) > 0.95f)
		(m_weather == WeatherKind::Rain ? in.rain : in.cold) = 1.f;
	// Le regard suit la caméra quand elle est devant le visage.
	const math::FVector3 to = m_camera.position - head;
	const float distance = to.Length(), c = std::cos(yaw), s = std::sin(yaw);
	const float ahead = to.x * s - to.z * c, aside = to.x * c + to.z * s;
	if (distance > 0.6f && distance < 12.f && ahead > 0.35f * distance) {
		in.lookX = std::clamp(aside / ahead, -1.f, 1.f);
		in.lookY = std::clamp(to.y / ahead, -1.f, 1.f);
	}
	const avatar::Face &face = v.look ? v.look->face : avatar::Face{};
	v.expression = avatar::ResolveExpression(face, in);
}

void Game::SoilAvatar(AvatarView &v, const math::FVector3 &feet, bool swimming, bool walking, float dt) {
	std::array<float, 3> rate{-0.01f, -0.006f, -0.05f}; // par seconde : tout finit par tomber
	if (!FeatureOn("vanilla:avatar_dirt")) {
		rate = {-1.f, -1.f, -1.f};
	} else {
		const math::IVec3 at = math::FloorToInt(feet - math::FVector3{0.f, 0.05f, 0.f});
		const bool raining = m_weather == WeatherKind::Rain && m_weatherIntensity > 0.4f, snowing = m_weather == WeatherKind::Snow && m_weatherIntensity > 0.4f;
		const bool open = (raining || snowing) && SkyLightNear(feet + math::FVector3{0.f, 1.5f, 0.f}) > 0.95f;
		if (swimming)
			rate = {-1.5f, -2.f, -2.f};
		else if (open)
			rate = raining ? std::array{-0.04f, -0.3f, -0.4f} : std::array{0.f, 0.f, 0.05f};
		if (walking && m_world->IsLoaded(at.x, at.y, at.z)) {
			const std::string &ground = m_content.blocks.Get(m_world->GetBlock(at.x, at.y, at.z)).name;
			const auto is = [&](std::initializer_list<const char *> names) { return std::ranges::any_of(names, [&](const char *n) { return ground.find(n) != std::string::npos; }); };
			if (is({"mud", "clay", "swamp"}) || (raining && open && is({"dirt", "grass", "farmland", "podzol"})))
				rate[0] = 0.08f;
			else if (is({"sand", "gravel", "dust", "ash", "path", "dirt"}))
				rate[1] = 0.05f;
			if (is({"snow"}))
				rate[2] = 0.08f;
		}
	}
	for (size_t i = 0; i < 3; ++i)
		v.dirt[i] = std::clamp(v.dirt[i] + rate[i] * dt, 0.f, 3.f);
}

// ── Objets tenus et armure ───────────────────────────────────────────────────

void Game::RefreshAvatarGear(AvatarView &v, const AvatarGear &gear, std::string_view skin) {
	std::string key = std::format("{}|{}|{}", skin, gear.right.Empty() ? 0u : gear.right.id, gear.left.Empty() ? 0u : gear.left.id);
	for (const ItemStack &a : gear.armor)
		key += std::format("|{}", a.Empty() ? 0u : a.id);
	if (key == v.gearKey)
		return;
	v.gearKey = std::move(key);
	// Atlas 128×64 : skin (64×64) à gauche, pour un rig retouché ; objets tenus et couleurs d'armure à droite.
	constexpr int kW = 128, kH = 64;
	std::vector<uint8_t> px(size_t(kW) * kH * 4, 0);
	auto put = [&](int x, int y, const uint8_t *rgba) { std::memcpy(&px[(size_t(y) * kW + size_t(x)) * 4], rgba, 4); };
	if (!skin.empty())
		if (const std::vector<uint8_t> image = m_content.PlayerSkinPixels(skin); !image.empty())
			for (int y = 0; y < 64; ++y)
				std::memcpy(&px[size_t(y) * kW * 4], &image[size_t(y) * 64 * 4], 64 * 4);
	auto item = [&](const ItemStack &s, int row) {
		if (s.Empty())
			return;
		uint8_t *side = &px[(size_t(row) * kW + 64) * 4];
		uint8_t *top = &px[(size_t(row) * kW + 80) * 4];
		if (IsBlockItem(s.id)) {
			const voxel::BlockDef &def = m_content.blocks.Get(voxel::BlockId(s.id));
			LayerThumbnail(m_content.textureLayers, def.layers[size_t(voxel::Face::NegZ)], side, kW * 4);
			LayerThumbnail(m_content.textureLayers, def.layers[size_t(voxel::Face::PosY)], top, kW * 4);
		} else if (const ItemDef *d = m_content.Item(s.id); d && d->icon.size() == 16 * 16 * 4) {
			for (int y = 0; y < 16; ++y)
				std::memcpy(side + size_t(y) * kW * 4, &d->icon[size_t(y) * 16 * 4], 16 * 4);
		}
	};
	item(gear.right, 0);
	item(gear.left, 16);
	for (size_t a = 0; a < gear.armor.size(); ++a) {
		const ItemDef *d = m_content.Item(gear.armor[a].id);
		if (!d || gear.armor[a].Empty())
			continue;
		for (int y = 0; y < 8; ++y)
			for (int x = 0; x < 8; ++x) {
				const float shade = 0.82f + 0.18f * float((x * 7 + y * 13) % 5) / 4.f; // grain discret
				const uint8_t c[4] = {uint8_t(float(d->color.r) * shade), uint8_t(float(d->color.g) * shade), uint8_t(float(d->color.b) * shade), 255};
				put(96 + int(a) * 8 + x, y, c);
			}
	}
	v.gearAtlas = std::move(px);
	if (v.gearModel) // nouvelle image : re-téléversée au prochain dessin
		m_renderer->ReleaseModel(v.gearModel);
	v.gearModel = 0;
}

std::vector<voxel::AvatarBox> Game::GearBoxes(const AvatarGear &gear, const avatar::RigGeom *rig, bool firstPerson, bool hands) const {
	std::vector<voxel::AvatarBox> out;
	const float reach = rig ? rig->armBottom + 0.60f : 0.f; // bras plus longs ou plus courts : la main suit
	const auto held = [&](const ItemStack &s, bool right, float row) {
		if (s.Empty() || !hands)
			return;
		const std::array<float, 4> side{64.f, row, 80.f, row + 16.f}, top{80.f, row, 96.f, row + 16.f};
		// En vue subjective, l'objet est un peu plus petit et avancé pour ne pas masquer l'écran.
		out.push_back(voxel::AvatarHeldBox(right, !IsBlockItem(s.id), side, top, firstPerson ? 0.56f : 1.f, (firstPerson ? -0.05f : 0.f) + reach));
	};
	held(gear.right, true, 0.f);
	held(gear.left, false, 16.f);
	if (rig) // le corps modulaire porte son armure en calques (`DressAvatar`)
		return out;
	const auto armor = [&](ArmorSlot slot, std::initializer_list<AvatarPart> parts, float inflate) {
		if (gear.armor[size_t(slot)].Empty())
			return;
		const float u = 96.f + float(slot) * 8.f;
		for (AvatarPart part : parts) {
			if (firstPerson && part == AvatarPart::Head)
				continue;
			voxel::AvatarBox box = voxel::AvatarPartBox(part, inflate);
			for (auto &f : box.uv)
				f = {u + 1.f, 1.f, u + 7.f, 7.f};
			if (slot == ArmorSlot::Feet) // bottes : bas des jambes
				box.max.y = box.min.y + 0.24f;
			out.push_back(box);
		}
	};
	armor(ArmorSlot::Head, {AvatarPart::Head}, 0.05f);
	armor(ArmorSlot::Chest, {AvatarPart::Body, AvatarPart::ArmRight, AvatarPart::ArmLeft}, 0.045f);
	armor(ArmorSlot::Legs, {AvatarPart::LegRight, AvatarPart::LegLeft}, 0.035f);
	armor(ArmorSlot::Feet, {AvatarPart::LegRight, AvatarPart::LegLeft}, 0.055f);
	return out;
}

// ── Rig retouché dans l'atelier ──────────────────────────────────────────────

void Game::EnsureAvatarRig() {
	const voxel::PluginInfo *core = m_content.plugins.Find("vanilla");
	fs::path path = core ? core->directory / "models" / "player_avatar.json" : fs::path{};
	if (path != m_avatarRigPath) {
		m_avatarRigPath = path;
		m_avatarRig.reset();
		m_avatarRigMtime = {};
	}
	if (path.empty())
		return;
	std::error_code ec;
	const auto mtime = fs::last_write_time(path, ec);
	if (ec || mtime == m_avatarRigMtime)
		return;
	m_avatarRigMtime = mtime;
	m_avatarRig.reset();
	if (auto parsed = dataio::LoadJsonFile(path.string()))
		if (auto rig = voxel::ParseRig(parsed.Value()))
			m_avatarRig = std::move(rig.Value());
	m_avatarRigEdited = m_avatarRig && !m_avatarRig->parts.empty() && RigEdited(*m_avatarRig);
}

std::vector<voxel::PartOffset> Game::AvatarRigPose(const voxel::AvatarPose &pose, S state, float time) const {
	const voxel::Model &m = *m_avatarRig;
	// Animation nommée selon l'état, puis « idle », puis « stand ».
	for (const char *candidate : {AvatarAnimName(state), "idle", "stand"})
		for (const voxel::Animation &a : m.animations)
			if (a.name == candidate)
				return voxel::SamplePose(m, &a, time);
	return voxel::AvatarPoseForRig(pose, m);
}

// ── Dessin ───────────────────────────────────────────────────────────────────

void Game::DrawAvatar(const AvatarDraw &d) {
	DIAG_ZONE("Game::DrawAvatar");
	AvatarView &v = d.view;
	EnsureAvatarRig();
	const bool local = &v == &m_avatar;
	const bool dressed = DressAvatar(v, d.skin, d.gear.armor, local);
	const bool rig = m_avatarRigEdited && v.base && PlainSkin(*v.base);
	if (!rig) {
		if (!dressed)
			v.drawn = false;
		else if (const auto frame = PrepareAvatar(d, d.firstPerson ? 0 : avatar::AvatarLod(d.distance)))
			EmitAvatar(d, v.instance.Build(*frame, m_sceneVertices));
		return;
	}
	const bool hands = d.state != S::Ride; // au volant, les mains sont prises
	v.lastTime = m_entityAnimTime;
	v.drawn = false;
	const auto emit = [&](uint64_t handle, const math::FMatrix4 &world, size_t first, size_t count, float style, float opacity) {
		if (count && handle)
			m_sceneDraws.push_back({handle, world, {d.tint.x, d.tint.y, d.tint.z, style}, {0.18f, 0.f, opacity, 0.f}, uint32_t(first), uint32_t(count)});
	};
	const auto gearImage = [&] {
		if (!v.gearModel && !v.gearAtlas.empty())
			v.gearModel = m_renderer->UploadModel(std::format("avatar_gear:{}", ++m_avatarAtlasRevision), v.gearAtlas, 128, 64);
		return v.gearModel;
	};
	const size_t first = m_sceneVertices.size();

	{ // modélisé face à +Z ; le demi-tour est fait en premier, l'inclinaison reste celle du joueur
		RefreshAvatarGear(v, d.gear, v.base->baseSkin);
		const std::vector<voxel::PartOffset> pose = AvatarRigPose(d.pose, d.state, d.animTime);
		voxel::Model &m = *m_avatarRig;
		const auto head = std::ranges::find(m.parts, "head", &voxel::ModelPart::name);
		const bool hide = d.firstPerson && head != m.parts.end() && head->visible;
		if (hide)
			head->visible = false;
		std::vector<voxel::ModelVertex> verts;
		voxel::BuildModelMesh(m, pose, verts);
		if (hide)
			head->visible = true;
		for (voxel::ModelVertex &x : verts) { // la peau occupe la moitié gauche de l'atlas
			x.u *= float(m.textureWidth) / 128.f;
			x.v *= float(m.textureHeight) / 64.f;
		}
		voxel::BuildAvatarExtrasMesh(m, pose, GearBoxes(d.gear, nullptr, d.firstPerson, hands), 128.f, 64.f, verts);
		m_sceneVertices.insert(m_sceneVertices.end(), verts.begin(), verts.end());
		const math::FMatrix4 world = d.body * math::FMatrix4::Translation(d.pose.rootOffset) * RotationXYZ(d.pose.rootRotation) * RotationY(math::PI);
		return emit(gearImage(), world, first, m_sceneVertices.size() - first, 1.f, 1.f);
	}
}

std::optional<avatar::AvatarFrame> Game::PrepareAvatar(const AvatarDraw &d, int lod) {
	AvatarView &v = d.view;
	if (!v.instance.Model())
		return std::nullopt;
	const float dt = v.lastTime < 0.f ? 0.f : std::clamp(m_entityAnimTime - v.lastTime, 0.f, 0.1f);
	v.lastTime = m_entityAnimTime;
	v.origin = d.origin;
	v.yaw = d.yaw;
	v.drawn = true;
	const float open = d.state == S::Fly || d.state == S::FreeFall ? 1.f : 0.f, beat = d.state == S::Fly ? 1.f : d.state == S::FreeFall ? 0.25f : 0.f;
	v.deploy += (open - v.deploy) * std::min(1.f, dt * 5.f);
	v.flap += (beat - v.flap) * std::min(1.f, dt * 5.f);
	avatar::AvatarFrame frame;
	frame.pose = &d.pose;
	frame.origin = d.origin;
	frame.yaw = d.yaw;
	frame.dt = dt;
	frame.time = m_entityAnimTime;
	frame.walkPhase = d.walkPhase;
	frame.deploy = v.deploy;
	frame.flap = v.flap;
	frame.expression = v.expression;
	frame.lod = lod;
	frame.firstPerson = d.firstPerson;
	frame.simulate = d.animate;
	return frame;
}

void Game::EmitAvatar(const AvatarDraw &d, const avatar::AvatarRanges &r) {
	AvatarView &v = d.view;
	const bool hands = d.state != S::Ride; // au volant, les mains sont prises
	const auto emit = [&](uint64_t handle, const math::FMatrix4 &world, size_t first, size_t count, float style, float opacity) {
		if (count && handle)
			m_sceneDraws.push_back({handle, world, {d.tint.x, d.tint.y, d.tint.z, style}, {0.18f, 0.f, opacity, 0.f}, uint32_t(first), uint32_t(count)});
	};
	const std::shared_ptr<const avatar::AvatarModel> &model = v.instance.Model();
	// Vue subjective : le point de vue est celui de tous les joueurs, le corps s'y ajuste.
	math::FMatrix4 world = d.body;
	if (d.firstPerson) {
		// Épaules et mains retrouvent la place qu'elles ont sur un corps standard, quelle que soit la carrure.
		static const avatar::RigGeom kStandard = avatar::MakeRigGeom(avatar::Appearance{});
		const avatar::RigGeom &rg = model->Rig();
		const auto shoulder = [](const avatar::RigGeom &g) {
			const math::FVector3 at = g.Pivot(AvatarPart::ArmRight);
			return math::FVector3{at.x * g.gs, (at.y + 0.9f + g.groundLift) * g.gs - 0.9f, 0.f};
		};
		const math::FVector3 want = shoulder(kStandard), have = shoulder(rg);
		const float width = std::clamp(want.x / std::max(have.x, 0.05f), 0.4f, 2.5f);
		const float reach = std::clamp(kStandard.armBottom * kStandard.gs / std::min(rg.armBottom * rg.gs, -0.05f), 0.4f, 2.5f);
		math::FMatrix4 scale = math::FMatrix4::Identity();
		scale.m[0][0] = width, scale.m[1][1] = scale.m[2][2] = reach;
		world = d.body * math::FMatrix4::Translation({0.f, want.y, 0.f}) * scale * math::FMatrix4::Translation({0.f, -have.y, 0.f});
	}
	const uint64_t image = AvatarImage(model);
	const float style = avatar::StyleTint(model->Look().fx);
	emit(image, world, r.opaqueFirst, r.opaqueCount, style, 1.f);

	RefreshAvatarGear(v, d.gear, {});
	if (const std::vector<voxel::AvatarBox> boxes = GearBoxes(d.gear, &model->Rig(), d.firstPerson, hands); !boxes.empty()) {
		const size_t at = m_sceneVertices.size();
		std::array<avatar::BoneMatrix, voxel::kAvatarParts> bones; // l'objet suit la main, coude plié compris
		for (size_t i = 0; i < bones.size(); ++i)
			bones[i] = v.instance.Tip(i);
		voxel::BuildAvatarBoxes(boxes, 128.f, 64.f, [&](AvatarPart part, const math::FVector3 &p) { return bones[size_t(part)].Point(p); }, m_sceneVertices);
		if (!v.gearModel && !v.gearAtlas.empty())
			v.gearModel = m_renderer->UploadModel(std::format("avatar_gear:{}", ++m_avatarAtlasRevision), v.gearAtlas, 128, 64);
		emit(v.gearModel, world, at, m_sceneVertices.size() - at, 1.f, 1.f);
	}
	emit(image, world, r.glassFirst, r.glassCount, style, 0.5f); // le verre en dernier
}

void Game::AvatarLights(const AvatarView &v, std::vector<std::pair<float, voxel::PointLight>> &out, const math::FVector3 &eye) const {
	if (!v.drawn || !v.instance.Model())
		return;
	const float c = std::cos(v.yaw), s = std::sin(v.yaw);
	for (const avatar::AvatarLight &l : v.instance.Model()->Lights()) {
		if (l.bone >= v.instance.Bones().size())
			continue;
		const math::FVector3 p = v.instance.At(l.bone, l.at);
		voxel::PointLight light;
		light.position = v.origin + math::FVector3{p.x * c - p.z * s, p.y, p.x * s + p.z * c};
		light.range = 3.f + 2.f * std::min(l.strength, 3.f);
		light.color = l.color;
		light.intensity = 0.35f * std::min(l.strength, 3.f);
		light.radius = 0.3f;
		out.push_back({(light.position - eye).Length() - light.range, light});
	}
}

// ── Roue des émotes ──────────────────────────────────────────────────────────

void Game::DrawEmoteWheel(sdl3::Canvas &c, const sdl3::FRect &area) {
	if (!m_emoteWheel)
		return;
	m_emoteFaces.BeginFrame(2);
	struct Item {
		std::string label;
		int code;
		std::optional<avatar::Expression> face;
	};
	std::vector<Item> outer, inner;
	for (int i = 0; i < int(avatar::Expression::Count); ++i)
		outer.push_back({std::string(ui::Tr(std::string("ui.avatar.expression.") + avatar::ExpressionId(avatar::Expression(i)))), kEmoteExpression + i, avatar::Expression(i)});
	for (const auto &[key, gesture] : {std::pair{"hud.gesture.wave", voxel::AvatarGesture::Wave}, {"hud.gesture.wave_both", voxel::AvatarGesture::WaveBoth}, {"hud.gesture.wave_small", voxel::AvatarGesture::WaveSmall}})
		inner.push_back({std::string(ui::Tr(key)), int(gesture), std::nullopt});
	for (int i = 1; i < int(avatar::MicroExpression::Count); ++i)
		inner.push_back({std::string(ui::Tr(std::string("ui.avatar.micro.") + avatar::MicroExpressionId(avatar::MicroExpression(i)))), kEmoteMicro + i, std::nullopt});
	// Animations du personnage : en colonnes à droite de la roue, qui leur laisse la place.
	struct Named {
		std::string label;
		size_t index;
	};
	std::vector<Named> clips;
	if (m_avatar.base)
		for (size_t i = 0; i < m_avatar.base->clips.size(); ++i)
			if (const avatar::AvatarClip &clip = m_avatar.base->clips[i]; clip.use == avatar::ClipUse::Emote) {
				const bool own = clip.source.empty() || clip.name != clip.source;
				clips.push_back({own ? clip.name : std::string(ui::Tr("ui.avatar.clip." + clip.source)), i});
			}
	constexpr size_t kPerColumn = 12;
	const size_t columns = (clips.size() + kPerColumn - 1) / kPerColumn;
	const float beside = columns ? float(columns) * 168.f + 12.f : 0.f;
	const float k = std::min({1.f, area.w / (640.f + beside), area.h / 560.f});
	const math::FVector2 center{area.x + (area.w - beside * k) * 0.5f, area.y + area.h * 0.5f};
	const float scale = c.Scale() > 0.f ? c.Scale() : 1.f;
	const float mx = m_ui.Events().MouseX() / scale - center.x, my = m_ui.Events().MouseY() / scale - center.y;
	const float reach = std::hypot(mx, my), angle = std::atan2(mx, -my);
	const auto pickIn = [&](size_t count) { return int(std::lround((angle < 0.f ? angle + math::TAU : angle) / math::TAU * float(count))) % int(count); };
	const int hoverOuter = reach > 172.f * k && reach < 300.f * k ? pickIn(outer.size()) : -1;
	const int hoverInner = reach > 58.f * k && reach <= 172.f * k ? pickIn(inner.size()) : -1;
	const bool hoverCenter = reach <= 58.f * k;
	c.FillRect(area, sdl3::Rgba(6, 9, 15, 120));
	const auto place = [&](size_t i, size_t count, float radius) {
		const float a = math::TAU * float(i) / float(count);
		return math::FVector2{center.x + std::sin(a) * radius, center.y - std::cos(a) * radius};
	};
	const auto plate = [&](const sdl3::FRect &r, bool hot, float radius) {
		c.FillRoundRect(r, radius, hot ? sdl3::Rgba(58, 104, 172, 240) : sdl3::Rgba(18, 23, 34, 225));
		c.StrokeRoundRect(r, radius, hot ? sdl3::Rgba(170, 206, 255) : sdl3::Rgba(255, 255, 255, 40), 1.5f);
	};
	const std::shared_ptr<const avatar::Appearance> &worn = m_avatar.base; // sans le casque : on choisit un visage
	const uint64_t key = worn ? avatar::AppearanceHash(*worn) : 0;
	for (size_t i = 0; i < outer.size(); ++i) {
		const math::FVector2 p = place(i, outer.size(), 232.f * k);
		const float side = 104.f * k;
		const sdl3::FRect r{p.x - side * 0.5f, p.y - side * 0.5f, side, side};
		plate(r, int(i) == hoverOuter, 14.f);
		if (worn)
			m_emoteFaces.Draw(c, {r.x + 6.f, r.y + 4.f, r.w - 12.f, r.h - 24.f},
							  {.id = std::format("emote/{}", i), .key = key, .look = [worn, face = *outer[i].face] {
								   avatar::Appearance a = *worn;
								   a.face.defaultExpression = face;
								   return a;
							   }, .focus = avatar::PreviewFocus::Head, .onlyPart = {}, .onlySocket = {}, .yaw = 0.25f});
		c.TextCentered({r.x, r.Bottom() - 21.f, r.w, 17.f}, outer[i].label, sdl3::Rgba(236, 241, 250), 12.f);
	}
	for (size_t i = 0; i < inner.size(); ++i) {
		const math::FVector2 p = place(i, inner.size(), 118.f * k);
		const float w = std::max(74.f, c.MeasureText(inner[i].label, 11.5f) + 16.f);
		const sdl3::FRect r{p.x - w * 0.5f, p.y - 15.f, w, 30.f};
		plate(r, int(i) == hoverInner, 9.f);
		c.TextCentered(r, inner[i].label, sdl3::Rgba(236, 241, 250), 11.5f);
	}
	const sdl3::FRect middle{center.x - 42.f, center.y - 18.f, 84.f, 36.f};
	plate(middle, hoverCenter, 12.f);
	c.TextCentered(middle, ui::Tr("hud.emote.auto"), sdl3::Rgba(236, 241, 250), 12.f);
	int hoverClip = -1;
	for (size_t i = 0; i < clips.size(); ++i) {
		const size_t column = i / kPerColumn, inColumn = std::min(kPerColumn, clips.size() - column * kPerColumn);
		const sdl3::FRect r{center.x + (320.f + float(column) * 168.f) * k, center.y + (float(i % kPerColumn) - float(inColumn) * 0.5f) * 42.f * k, 160.f * k, 36.f * k};
		const bool hot = r.Contains(mx + center.x, my + center.y);
		if (hot)
			hoverClip = int(clips[i].index);
		plate(r, hot, 10.f * k);
		c.TextCentered(r, FitText(c, clips[i].label, r.w - 14.f, 12.f), sdl3::Rgba(236, 241, 250), 12.f);
	}
	if (!m_ui.MousePressed(sdl3::MouseButton::Left))
		return;
	m_queuedEmote = hoverClip >= 0 ? kEmoteClip + hoverClip : hoverOuter >= 0 ? outer[size_t(hoverOuter)].code : hoverInner >= 0 ? inner[size_t(hoverInner)].code : hoverCenter ? kEmoteClear : 0;
	m_emoteWheel = false;
}

} // namespace voxelia
