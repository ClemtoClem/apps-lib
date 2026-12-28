// Voxelia — HUD du jeu et menus d'inventaire (survie, créatif avec recherche).
//
// Tout est placé dynamiquement (ui/layout.hpp) à partir de la taille de la fenêtre :
// échelle d'interface `FitScale` (1 à 1280×720), barre d'outils ancrée en bas, statut
// empilé au-dessus, indications sous le viseur, boîtes de dialogue centrées et bornées.
#include <voxelia/plugins/value.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>

#include <core/log.hpp>
#include <diagnostics/trace.hpp>
#include <ui/layout.hpp>

#include "voxelia/game/game.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia {

namespace {

constexpr int kAtlasCell = 32;

/// Projection isométrique d'un point du bloc (−0,5..0,5) dans une icône 32×32.
struct IsoPoint {
	float x, y;
};
IsoPoint Iso(float x, float y, float z) noexcept { return {16.f + (x - z) * 15.f, 16.f + (x + z) * 7.5f - y * 16.f}; }

/// Rastérise un parallélogramme O + u·A + v·B (u, v ∈ [0, 1]) avec `shade(u, v)` → RGBA.
template <typename Fn> void FillFace(uint8_t *dst, int pitch, IsoPoint o, IsoPoint a, IsoPoint b, Fn &&sample) {
	const float det = a.x * b.y - a.y * b.x;
	if (std::fabs(det) < 1e-4f)
		return;
	const float minX = std::min({o.x, o.x + a.x, o.x + b.x, o.x + a.x + b.x}), maxX = std::max({o.x, o.x + a.x, o.x + b.x, o.x + a.x + b.x});
	const float minY = std::min({o.y, o.y + a.y, o.y + b.y, o.y + a.y + b.y}), maxY = std::max({o.y, o.y + a.y, o.y + b.y, o.y + a.y + b.y});
	for (int py = std::max(0, int(std::floor(minY))); py < std::min(kAtlasCell, int(std::ceil(maxY)) + 1); ++py)
		for (int px = std::max(0, int(std::floor(minX))); px < std::min(kAtlasCell, int(std::ceil(maxX)) + 1); ++px) {
			const float dx = float(px) + 0.5f - o.x, dy = float(py) + 0.5f - o.y;
			const float u = (dx * b.y - dy * b.x) / det, v = (a.x * dy - a.y * dx) / det;
			if (u < 0.f || u > 1.f || v < 0.f || v > 1.f)
				continue;
			uint8_t rgba[4];
			sample(u, v, rgba);
			if (rgba[3] < 40)
				continue;
			uint8_t *d = dst + size_t(py) * size_t(pitch) + size_t(px) * 4;
			std::memcpy(d, rgba, 4);
		}
}

const uint8_t *LayerPixels(const Content &ct, uint16_t layer) {
	return ct.textureLayers.data() + size_t(layer) * voxel::kTextureSize * voxel::kTextureSize * 4;
}

void SampleLayer(const uint8_t *px, float u, float v, float shade, uint8_t out[4]) {
	const int x = std::clamp(int(u * float(voxel::kTextureSize)), 0, voxel::kTextureSize - 1);
	const int y = std::clamp(int(v * float(voxel::kTextureSize)), 0, voxel::kTextureSize - 1);
	const uint8_t *p = px + (size_t(y) * voxel::kTextureSize + size_t(x)) * 4;
	out[0] = uint8_t(float(p[0]) * shade);
	out[1] = uint8_t(float(p[1]) * shade);
	out[2] = uint8_t(float(p[2]) * shade);
	out[3] = p[3];
}

/// Icône 32×32 d'un bloc : image d'objet déclarée, plante en croix (à plat), sinon pavé
/// isométrique aux dimensions de sa forme (dalle, lit, bouton…).
void RenderBlockIcon(const Content &ct, const voxel::BlockDef &def, uint8_t *dst, int pitch) {
	if (!def.icon.empty())
		if (auto src = ct.plugins.ResolveTexture(def.icon); src && !src->path.empty())
			if (auto img = sdl3::LoadImageRgba(src->path)) {
				const sdl3::Surface t = sdl3::SquareThumbnail(img.Value(), kAtlasCell).UnwrapOr(sdl3::Surface{});
				for (int y = 0; y < kAtlasCell; ++y)
					std::memcpy(dst + size_t(y) * size_t(pitch), &t.Pixels()[size_t(y) * kAtlasCell * 4], kAtlasCell * 4);
				return;
			}
	const uint8_t *side = LayerPixels(ct, def.layers[size_t(voxel::Face::PosZ)]);
	if (def.cross || (def.material == voxel::Material::Cutout && def.boxes.empty() && def.mesh.empty() && !def.HasTag("leaves") &&
					  def.name.find("leaves") == std::string::npos)) {
		for (int y = 0; y < kAtlasCell; ++y)
			for (int x = 0; x < kAtlasCell; ++x) {
				uint8_t c[4];
				SampleLayer(side, (float(x) + 0.5f) / kAtlasCell, (float(y) + 0.5f) / kAtlasCell, 1.f, c);
				if (c[3] >= 40)
					std::memcpy(dst + size_t(y) * size_t(pitch) + size_t(x) * 4, c, 4);
			}
		return;
	}
	// Emprise de la forme (boîtes) ; cube plein sinon.
	float x0 = -0.5f, y0 = -0.5f, z0 = -0.5f, x1 = 0.5f, y1 = 0.5f, z1 = 0.5f;
	if (!def.boxes.empty()) {
		x0 = y0 = z0 = 1.f;
		x1 = y1 = z1 = -1.f;
		for (const voxel::BlockBox &b : def.boxes) {
			x0 = std::min(x0, b[0]), y0 = std::min(y0, b[1]), z0 = std::min(z0, b[2]);
			x1 = std::max(x1, b[3]), y1 = std::max(y1, b[4]), z1 = std::max(z1, b[5]);
		}
		// Formes très fines (boutons) : centrées verticalement pour rester lisibles.
		if (y1 - y0 < 0.3f) {
			const float c = (y1 + y0) * 0.5f;
			y0 -= c;
			y1 -= c;
		}
	}
	const uint8_t *top = LayerPixels(ct, def.layers[size_t(voxel::Face::PosY)]);
	const uint8_t *right = LayerPixels(ct, def.layers[size_t(voxel::Face::PosX)]);
	auto sub = [](IsoPoint p, IsoPoint q) { return IsoPoint{p.x - q.x, p.y - q.y}; };
	{ // dessus
		const IsoPoint o = Iso(x0, y1, z0);
		FillFace(dst, pitch, o, sub(Iso(x1, y1, z0), o), sub(Iso(x0, y1, z1), o), [&](float u, float v, uint8_t c[4]) {
			SampleLayer(top, x0 + 0.5f + u * (x1 - x0), z0 + 0.5f + v * (z1 - z0), 1.f, c);
		});
	}
	{ // face +Z (gauche de l'icône)
		const IsoPoint o = Iso(x0, y1, z1);
		FillFace(dst, pitch, o, sub(Iso(x1, y1, z1), o), sub(Iso(x0, y0, z1), o), [&](float u, float v, uint8_t c[4]) {
			SampleLayer(side, x0 + 0.5f + u * (x1 - x0), 0.5f - y1 + v * (y1 - y0), 0.8f, c);
		});
	}
	{ // face +X (droite de l'icône)
		const IsoPoint o = Iso(x1, y1, z1);
		FillFace(dst, pitch, o, sub(Iso(x1, y1, z0), o), sub(Iso(x1, y0, z1), o), [&](float u, float v, uint8_t c[4]) {
			SampleLayer(right, 0.5f - z1 + u * (z1 - z0), 0.5f - y1 + v * (y1 - y0), 0.62f, c);
		});
	}
}

std::string Lower(std::string_view s) {
	std::string out(s);
	for (char &ch : out)
		ch = char(std::tolower(static_cast<unsigned char>(ch)));
	return out;
}

/// Catégories de l'inventaire créatif.
constexpr std::string_view kCreativeTabs[] = {"ui.inventory.tab.all", "ui.inventory.tab.building", "ui.inventory.tab.nature", "ui.inventory.tab.furniture",
											   "ui.inventory.tab.mechanisms", "ui.inventory.tab.liquids", "ui.inventory.tab.items", "ui.inventory.tab.armor"};

int CategoryOf(const Content &ct, ItemId id) {
	if (!IsBlockItem(id)) {
		const ItemDef *d = ct.Item(id);
		return d && !d->armorSlot.empty() ? 7 : 6;
	}
	const voxel::BlockDef &def = ct.blocks.Get(voxel::BlockId(id));
	auto tag = [&](std::initializer_list<const char *> tags) {
		for (const char *t : tags)
			if (def.HasTag(t))
				return true;
		return false;
	};
	if (def.IsLiquid())
		return 5;
	if (tag({"mechanism", "button", "lever", "light", "lamp", "elevator", "rail"}) || !def.interact.call.empty() ||
		def.name.find("lamp") != std::string::npos)
		return 4;
	if (tag({"furniture", "door", "bed", "fence", "stairs", "slab", "container", "seat"}) || def.HasShape())
		return 3;
	if (tag({"natural", "plant", "flower", "leaves", "log", "ore", "soil", "sand", "crop", "tree"}) || def.cross ||
		def.material == voxel::Material::Cutout)
		return 2;
	return 1;
}

} // namespace

// ── Atlas d'icônes ──────────────────────────────────────────────────────────

void Game::EnsureIconAtlas(sdl3::Canvas &c) {
	const size_t blocks = m_content.blocks.Count(), items = m_content.items.size();
	if (m_iconAtlas && blocks == m_iconAtlasBlocks && items == m_iconAtlasItems)
		return;
	DIAG_ZONE("Game::EnsureIconAtlas");
	const size_t total = blocks + items;
	const int rows = int((total + kIconColumns - 1) / kIconColumns);
	const int w = kIconColumns * kIconSize, h = std::max(1, rows) * kIconSize;
	std::vector<uint8_t> px(size_t(w) * size_t(h) * 4, 0);
	const int pitch = w * 4;
	for (size_t i = 1; i < total; ++i) {
		uint8_t *cell = px.data() + (size_t(i / kIconColumns) * kIconSize * size_t(w) + size_t(i % kIconColumns) * kIconSize) * 4;
		if (i < blocks) {
			const voxel::BlockDef &def = m_content.blocks.Get(voxel::BlockId(i));
			if (def.IsVisible())
				RenderBlockIcon(m_content, def, cell, pitch);
		} else if (const ItemDef *d = m_content.Item(ItemId(kItemBase + (i - blocks))); d && d->icon.size() == 16 * 16 * 4) {
			for (int y = 0; y < kIconSize; ++y)
				for (int x = 0; x < kIconSize; ++x)
					std::memcpy(cell + size_t(y) * size_t(pitch) + size_t(x) * 4, &d->icon[(size_t(y / 2) * 16 + size_t(x / 2)) * 4], 4);
		}
	}
	m_iconAtlas.reset();
	if (auto t = sdl3::Texture::Create(c.Renderer(), w, h, sdl3::PixelFormat::RGBA32)) {
		m_iconAtlas.emplace(std::move(t.Value()));
		m_iconAtlas->SetScaleMode(sdl3::ScaleMode::NEAREST);
		m_iconAtlas->SetBlendMode(sdl3::BlendMode::BLEND);
		m_iconAtlas->Update(px.data(), pitch);
	}
	m_iconAtlasBlocks = blocks;
	m_iconAtlasItems = items;
}

void Game::DrawItemIcon(sdl3::Canvas &c, const sdl3::FRect &r, ItemId item, uint8_t alpha) {
	if (item == 0 || !m_iconAtlas)
		return;
	const size_t index = IsBlockItem(item) ? size_t(item) : m_iconAtlasBlocks + size_t(item - kItemBase);
	const sdl3::FRect src{float(index % kIconColumns * kIconSize), float(index / kIconColumns * kIconSize), float(kIconSize), float(kIconSize)};
	c.ImageRegion(*m_iconAtlas, float(kIconColumns * kIconSize), float(m_iconAtlas->GetHeight()), src, r, false, sdl3::Rgba(255, 255, 255, alpha));
}

// ── HUD ─────────────────────────────────────────────────────────────────────

// ── Objet visé : nom et description, en haut de l'écran ────────────────────
TargetInfo Game::DescribeTarget() const {
	TargetInfo out;
	auto definition = [this](std::string_view category, std::string_view id) -> dataio::NodePtr {
		const auto it = m_content.contentDefs.find(std::string(category) + ":" + std::string(id));
		return it == m_content.contentDefs.end() ? nullptr : it->second;
	};
	auto pluginName = [this](std::string_view id) -> std::string {
		const voxel::PluginInfo *plugin = m_content.plugins.Find(id.substr(0, id.find(':')));
		return plugin ? plugin->name : std::string();
	};
	auto fact = [&out](std::string text) {
		if (!text.empty())
			out.facts += (out.facts.empty() ? "" : "  ·  ") + text;
	};
	if (m_targetEntity) {
		const ecs::Entity e = m_targetEntity->first;
		const auto *k = m_ecs.Get<voxel::Kind>(e);
		if (!k)
			return out;
		for (const auto &[id, p] : m_puppets)
			if (p.entity == e && p.player) { // autre joueur
				out.name = p.name;
				out.facts = std::string(ui::Tr(RoleLabel(p.role)));
				if (const auto *h = m_ecs.Get<voxel::Health>(e))
					fact(std::format("{} {:.0f}/{:.0f}", ui::Tr("ui.health.2"), h->current, h->max));
				return out;
			}
		if (k->id == "voxel:item") { // objet au sol
			const auto it = m_droppedItems.find(e.Bits());
			if (it == m_droppedItems.end() || !it->second.item)
				return out;
			out.item = it->second.item;
			out.name = m_content.ItemLabel(out.item);
			if (it->second.count > 1)
				out.name += std::format("  ×{}", it->second.count);
			const std::string id = m_content.ItemName(out.item);
			if (const auto def = definition(IsBlockItem(out.item) ? "block" : "item", id))
				out.description = std::string((*def)["description"]->AsString());
			fact(pluginName(id));
			return out;
		}
		out.name = k->id;
		if (const auto def = definition("entity", k->id)) {
			out.name = std::string((*def)["displayName"]->AsString(k->id));
			out.description = std::string((*def)["description"]->AsString());
		}
		if (const auto *h = m_ecs.Get<voxel::Health>(e))
			fact(std::format("{} {:.0f}/{:.0f}", ui::Tr("ui.health.2"), std::ceil(std::max(0.f, h->current)), h->max));
		fact(pluginName(k->id));
		return out;
	}
	if (!m_target)
		return out;
	// Porte, lit : la partie visée renvoie à l'objet entier.
	const math::IVec3 root = RootOf(m_target->block, m_target->id);
	voxel::BlockId id = m_world->GetBlock(root.x, root.y, root.z);
	if (id == voxel::kAir)
		id = m_target->id;
	const voxel::BlockDef &b = m_content.blocks.Get(id);
	out.item = ItemId(id);
	out.name = b.displayName;
	if (const auto def = definition("block", b.name))
		out.description = std::string((*def)["description"]->AsString());
	static constexpr std::pair<std::string_view, const char *> kTools[] = {
		{"pickaxe", "ui.pickaxe"}, {"axe", "ui.axe"}, {"shovel", "ui.shovel"}, {"shears", "ui.shears"}, {"sword", "ui.sword"}, {"hoe", "ui.hoe"}};
	if (b.hardness < 0.f) {
		fact(std::string(ui::Tr("ui.unbreakable")));
	} else {
		for (const auto &[tool, label] : kTools)
			if (b.bestTool == tool)
				fact(std::string(ui::Tr(label)));
		fact(std::format("{} {:g}", ui::Tr("ui.hardness"), b.hardness));
	}
	if (b.light > 0)
		fact(std::format("{} {}/15", ui::Tr("ui.light"), int(b.light)));
	if (b.IsLiquid())
		fact(std::string(ui::Tr("ui.liquid")));
	if (b.falling)
		fact(std::string(ui::Tr("ui.falls")));
	fact(pluginName(b.name));
	return out;
}

void Game::DrawHud(sdl3::Canvas &c, float dt, const sdl3::FRect &area) {
	DIAG_ZONE("Game::DrawHud");
	EnsureIconAtlas(c);
	const float s = ui::FitScale(area.w, area.h, 1280.f, 720.f, 0.75f, 2.2f);
	const sdl3::FRect screen = area; // ancrages (haut, coins) sous la barre de titre

	// Sommeil (la nuit) : l'écran s'assombrit.
	if (m_bed && (m_timeOfDay < 0.23f || m_timeOfDay > 0.77f)) {
		const float k = std::clamp(m_sleepTime / 3.f, 0.f, 0.88f);
		c.FillRect(screen, sdl3::Rgba(4, 6, 14, uint8_t(255.f * k)));
		if (k > 0.5f)
			c.TextCentered(ui::Place(screen, 400 * s, 40 * s, ui::Anchor::Center, 0, -30 * s), "Z z z…", sdl3::Rgba(200, 210, 240, uint8_t(255.f * k)),
						   26 * s, sdl3::CanvasFont::Bold);
	}

	// Le monde est rendu dans toute la fenêtre, barre de titre comprise : ses repères aussi.
	const sdl3::FRect scene{area.x, 0.f, area.w, area.Bottom()};
	if (Remote())
		DrawNameTags(c, scene);
	DrawAimedControl(c, scene);
	// Surbrillances des plugins, effets, coups reçus, écran de mort.
	DrawSurvivalOverlay(c, s);
	if (Dead())
		return;
	if (m_form) { // formulaire d'un plugin : au premier plan
		DrawForm(area, s, dt);
		return;
	}

	if (m_slotsWindow) {
		DrawSlotsWindow(c, dt);
		return;
	}
	if (m_inventoryOpen) {
		DrawInventoryMenu(c, dt);
		return;
	}

	if (!m_hud)
		m_hud = std::make_unique<HudView>(m_ui, MakeHudPainters());
	m_hud->Present(DescribeHud(dt), screen, s, dt);
}

HudModel Game::DescribeHud(float dt) {
	HudModel m;
	const bool survival = !Creative();
	m.crosshair = m_cameraMode == CameraMode::FirstPerson || m_cameraMode == CameraMode::ThirdBack; // vues qui visent
	m.hint = m_actionHint;
	m.showHint = !m.hint.empty();
	if (FeatureOn("vanilla:target_info")) {
		TargetInfo target = DescribeTarget();
		m_hudTargetItem = target.item;
		m.showTarget = !target.name.empty();
		m.showTargetIcon = target.item != 0;
		m.showTargetText = !target.description.empty();
		m.showTargetFacts = !target.facts.empty();
		m.targetName = std::move(target.name);
		m.targetText = std::string(ui::Tr(target.description));
		m.targetFacts = std::move(target.facts);
	}
	m.showOffhand = !m_offhand.Empty();
	m.showXp = survival && FeatureOn("vanilla:experience");
	m.showVitals = survival;
	m.showArmorAir = ArmorPoints() > 0 || m_air < 10.f - 0.01f;

	// Nom de l'objet en main (s'efface après 2,5 s).
	const ItemStack &held = Held(true);
	if (m_hotbarIndex != m_lastShownSlot || held.id != m_lastShownItem) {
		m_lastShownSlot = m_hotbarIndex;
		m_lastShownItem = held.id;
		m_itemNameTimer = 2.5f;
	}
	m_itemNameTimer = std::max(0.f, m_itemNameTimer - dt);
	m.showItemName = m_itemNameTimer > 0.f && !held.Empty();
	if (m.showItemName)
		m.itemName = m_content.ItemLabel(held.id);
	m.itemNameAlpha = m_itemNameTimer / 0.6f;

	switch (m_avatarState) {
	case voxel::AvatarState::Crouch: m.state = ui::Tr("hud.state.crouch"); break;
	case voxel::AvatarState::Ride:
	case voxel::AvatarState::Sit: m.state = ui::Tr("hud.state.sit"); break;
	case voxel::AvatarState::Sleep: m.state = ui::Tr("hud.state.sleep"); break;
	case voxel::AvatarState::Swim: {
		const char *style = m_swimStyle == voxel::SwimStyle::Breaststroke ? "hud.swim.breaststroke"
							: m_swimStyle == voxel::SwimStyle::Backstroke   ? "hud.swim.backstroke"
																			: "hud.swim.crawl";
		m.state = i18n::Fmt("hud.state.swim", ui::Tr(style));
		break;
	}
	case voxel::AvatarState::FreeFall: m.state = ui::Tr("hud.state.freefall"); break;
	case voxel::AvatarState::Climb: m.state = ui::Tr("hud.state.climb"); break;
	default: break;
	}
	if (m_gesture != voxel::AvatarGesture::None) {
		const char *key = m_gesture == voxel::AvatarGesture::Wave		 ? "hud.gesture.wave"
						  : m_gesture == voxel::AvatarGesture::WaveBoth ? "hud.gesture.wave_both"
						  : m_gesture == voxel::AvatarGesture::WaveSmall ? "hud.gesture.wave_small"
																		  : "hud.gesture.equip_armor";
		m.state = ui::Tr(key);
	}
	if (m_cameraMode != CameraMode::FirstPerson) {
		if (!m.state.empty())
			m.state += "  ·  ";
		m.state += ui::Tr(m_cameraMode == CameraMode::ThirdBack ? "hud.camera.third_back" : m_cameraMode == CameraMode::ThirdFront ? "hud.camera.third_front"
																																		: "hud.camera.third_side");
	}
	m.showState = !m.state.empty();

	// Encart d'informations : heure, biome, mode, position.
	const auto *t = m_ecs.Get<voxel::Transform>(m_player);
	m.showInfo = t && FeatureOn("vanilla:hud_info") && !m_settings.showDebug;
	if (m.showInfo) {
		const int minutes = int(m_timeOfDay * 24.f * 60.f) % 1440;
		const math::IVec3 at = math::FloorToInt(t->position);
		const std::string season = SeasonsOn() ? std::format(" · {}", ui::Tr(std::format("game.season.{}", SeasonId(Season())))) : std::string();
		m.info = std::format("{} {:02}:{:02}{}\n{} · {}\nX {}  Y {}  Z {}", ui::Tr(m_timeOfDay > 0.23f && m_timeOfDay < 0.77f ? "hud.time.day" : "hud.time.night"), minutes / 60, minutes % 60, season,
							 ui::Tr(m_content.biomes.Label(BiomeAt(at.x, at.z))),
							 m_playerMode == 2 ? ui::Tr("net.role.visitor") : ui::Tr(kGameModes[size_t(std::clamp(m_playerMode, 0, 1))]), at.x, at.y, at.z);
	}
	m.showHelp = m_animTime < 14.f; // aide des commandes pendant les premières secondes
	m.helpAlpha = (14.f - m_animTime) / 2.f;
	for (const auto &[id, board] : m_boards) { // plusieurs plugins : l'un sous l'autre
		m.showBoard = true;
		if (m.boardTitle.empty() && m.boardLeft.empty()) {
			m.boardTitle = board.title;
		} else {
			m.boardLeft += "\n\n" + board.title + (board.title.empty() ? "" : "\n");
			m.boardRight += board.title.empty() ? "\n\n" : "\n\n\n";
		}
		m.boardLeft += board.left;
		m.boardRight += board.right;
	}
	m.showBoardTitle = !m.boardTitle.empty();
	m.showGauges = !m_gauges.empty();
	for (auto &[id, gauge] : m_gauges)
		gauge.shown += (gauge.value - gauge.shown) * std::min(1.f, dt * 9.f);
	m_titleTime = std::max(0.f, m_titleTime - dt);
	m.showTitle = m_titleTime > 0.f;
	m.showSubtitle = !m_subtitle.empty();
	m.title = m_title;
	m.subtitle = m_subtitle;
	m.titleAlpha = std::min(m_titleTime / 0.5f, (m_titleLength - m_titleTime) / 0.15f + 0.2f);
	m.showDebug = m_settings.showDebug && t;
	if (m.showDebug)
		m.debug = DebugText(dt);
	return m;
}

bool Game::SendPanel(std::string_view kind, std::string_view id, const Value &spec) {
	if (!m_options.sink)
		return false;
	std::string json = spec.IsMap() ? std::string(dataio::WriteJson(ValueToJson(spec), -1)) : std::string();
	std::string &sent = m_sentPanels[{m_player.Bits(), std::string(kind), std::string(id)}];
	if (sent != json) { // un plugin peut redonner son panneau à chaque pas : seul un changement part
		sent = std::move(json);
		m_options.sink->OpenUi(m_player, kind, Value(Map{{"id", Value(std::string(id))}, {"spec", spec}}));
	}
	return true;
}

void Game::SetGauge(std::string_view id, const Value &spec) {
	if (SendPanel("gauge", id, spec))
		return;
	const auto it = m_gauges.find(id);
	if (!spec.IsMap()) {
		if (it != m_gauges.end())
			m_gauges.erase(it);
		return;
	}
	Gauge &g = it != m_gauges.end() ? it->second : m_gauges[std::string(id)];
	const auto text = [&](std::string_view key) { return spec.Get(key).IsNil() ? std::string() : i18n::Localize(spec.Get(key).ToString()); };
	g.label = text("label");
	g.unit = text("unit");
	g.value = float(spec.Get("value").AsNumber());
	g.max = std::max(1e-3f, float(spec.Get("max").AsNumber(100.0)));
}

void Game::SetBoard(std::string_view id, const Value &spec) {
	if (SendPanel("board", id, spec))
		return;
	if (!spec.IsMap()) {
		if (const auto it = m_boards.find(id); it != m_boards.end())
			m_boards.erase(it);
		return;
	}
	Board b;
	b.title = i18n::Localize(spec.Get("title").ToString());
	if (const Value lines = spec.Get("lines"); lines.IsList())
		for (const Value &line : *lines.AsList()) {
			const List *pair = line.AsList();
			const std::string left = pair ? pair->empty() ? "" : (*pair)[0].ToString() : line.ToString(), right = pair && pair->size() > 1 ? (*pair)[1].ToString() : "";
			b.left += (&line == &lines.AsList()->front() ? "" : "\n") + i18n::Localize(left);
			b.right += (&line == &lines.AsList()->front() ? "" : "\n") + i18n::Localize(right);
		}
	m_boards.insert_or_assign(std::string(id), std::move(b));
}

void Game::ShowTitle(const Value &spec) {
	if (m_options.sink) {
		m_options.sink->OpenUi(m_player, "title", spec);
		return;
	}
	const auto text = [&](std::string_view key) { return spec.Get(key).IsNil() ? std::string() : i18n::Localize(spec.Get(key).ToString()); };
	m_title = text("text");
	m_subtitle = text("subtitle");
	m_titleTime = m_titleLength = m_title.empty() ? 0.f : std::clamp(float(spec.Get("seconds").AsNumber(2.0)), 0.3f, 20.f);
}

HudPainters Game::MakeHudPainters() {
	HudPainters p;
	p.crosshair = [this](sdl3::Canvas &c, const sdl3::FRect &r) {
		const bool interactive = !m_actionHint.empty() || m_targetEntity;
		const sdl3::Color color = interactive ? m_ui.Style().accent : sdl3::Rgba(255, 255, 255, 220);
		const float thick = std::max(2.f, r.w * 0.1f), cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
		c.FillRect({r.x + r.w * 0.05f, cy - thick * 0.5f, r.w * 0.9f, thick}, color);
		c.FillRect({cx - thick * 0.5f, r.y + r.h * 0.05f, thick, r.h * 0.9f}, color);
	};
	p.targetIcon = [this](sdl3::Canvas &c, const sdl3::FRect &r) { DrawItemIcon(c, r, m_hudTargetItem); };
	p.hotbar = [this](sdl3::Canvas &c, const sdl3::FRect &bar) {
		const ui::Theme &th = m_ui.Style();
		const float s = bar.h / 54.f, slot = 44.f * s, gap = 4.f * s;
		const std::vector<ItemStack> &slots = m_slots;
		c.FillRoundRect(bar, 8.f * s, sdl3::Rgba(10, 12, 18, 190));
		const ui::GridLayout cells = ui::Grid(bar.Inset(5.f * s), int(kHotbarSlots), slot, gap, int(kHotbarSlots), ui::Align::Start);
		for (size_t i = 0; i < kHotbarSlots && i < slots.size(); ++i) {
			const bool selected = int(i) == m_hotbarIndex;
			sdl3::FRect r = cells.Cell(int(i));
			if (selected)
				r.y -= 3.f * s;
			c.FillRoundRect(r, 5.f * s, selected ? sdl3::Rgba(40, 46, 60, 235) : sdl3::Rgba(22, 25, 33, 220));
			DrawItemIcon(c, r.Inset(6.f * s), slots[i].id);
			DrawStackCount(c, r, slots[i], s);
			c.Text(r.x + 4.f * s, r.y + 2.f * s, std::to_string(i + 1), sdl3::WithAlpha(th.textDim, 170), 10.f * s);
			c.StrokeRoundRect(r, 5.f * s, selected ? th.accent : sdl3::Rgba(64, 70, 86), selected ? 2.5f * s : 1.f);
		}
	};
	p.offhand = [this](sdl3::Canvas &c, const sdl3::FRect &r) { // main gauche
		const float s = r.h / 54.f;
		c.FillRoundRect(r, 8.f * s, sdl3::Rgba(10, 12, 18, 190));
		DrawItemIcon(c, r.Inset(11.f * s), m_offhand.id);
		DrawStackCount(c, r, m_offhand, s);
		c.Text(r.x + 4.f * s, r.y + 2.f * s, ui::Tr("hud.offhand.badge"), m_ui.Style().textDim, 10.f * s);
	};
	p.gauges = [this](sdl3::Canvas &c, const sdl3::FRect &r) { // cadrans côte à côte : arc, aiguille, valeur
		const ui::Theme &th = m_ui.Style();
		const float s = r.h / 132.f, radius = 50.f * s;
		constexpr int kSteps = 48;
		constexpr float kStart = math::PI * 0.75f, kSweep = math::PI * 1.5f; // ouvert vers le bas
		float left = r.x;
		for (const auto &[id, g] : m_gauges) {
			const sdl3::FRect box{left, r.y, 132.f * s, r.h};
			left += box.w + 8.f * s;
			if (box.Right() > r.Right() + 1.f)
				break;
			const float cx = box.x + box.w * 0.5f, cy = box.y + 60.f * s, k = std::clamp(g.shown / g.max, 0.f, 1.f);
			const auto arc = [&](float to, sdl3::Color color, float thickness) {
				std::array<float, size_t(kSteps + 1) * 2> xy{};
				const int n = std::max(1, int(std::ceil(to * float(kSteps))));
				for (int i = 0; i <= n; ++i) {
					const float a = kStart + kSweep * to * float(i) / float(n);
					xy[size_t(i) * 2] = cx + std::cos(a) * radius;
					xy[size_t(i) * 2 + 1] = cy + std::sin(a) * radius;
				}
				c.Polyline(xy.data(), size_t(n + 1), color, thickness);
			};
			c.FillRoundRect(box, 8.f * s, sdl3::Rgba(10, 12, 18, 180));
			arc(1.f, sdl3::Rgba(64, 70, 86), 5.f * s);
			if (k > 0.004f)
				arc(k, k > 0.8f ? sdl3::Rgba(236, 92, 64) : th.accent, 5.f * s);
			for (int i = 0; i <= 6; ++i) { // graduations
				const float a = kStart + kSweep * float(i) / 6.f, x = std::cos(a), y = std::sin(a);
				c.Line(cx + x * (radius - 9.f * s), cy + y * (radius - 9.f * s), cx + x * (radius - 5.f * s), cy + y * (radius - 5.f * s), th.textDim, 1.5f * s);
			}
			const float a = kStart + kSweep * k;
			c.Line(cx + std::cos(a) * 24.f * s, cy + std::sin(a) * 24.f * s, cx + std::cos(a) * (radius - 11.f * s), cy + std::sin(a) * (radius - 11.f * s), th.text, 2.5f * s);
			c.TextCentered({box.x, cy - 17.f * s, box.w, 28.f * s}, std::to_string(int(std::lround(g.shown))), th.text, 26.f * s, sdl3::CanvasFont::Bold);
			c.TextCentered({box.x, cy + 13.f * s, box.w, 14.f * s}, g.unit, th.textDim, 11.f * s);
			c.TextCentered({box.x, box.Bottom() - 24.f * s, box.w, 18.f * s}, g.label, th.text, 12.f * s);
		}
	};
	p.xp = [this](sdl3::Canvas &c, const sdl3::FRect &r) { // niveau, puis barre d'expérience
		const float s = r.h / 18.f;
		const sdl3::FRect bar{r.x, r.Bottom() - 6.f * s, r.w, 6.f * s};
		c.FillRoundRect(bar, 3.f * s, sdl3::Rgba(20, 22, 28, 210));
		c.FillRoundRect({bar.x, bar.y, bar.w * std::clamp(XpProgress(), 0.f, 1.f), bar.h}, 3.f * s, sdl3::Rgba(126, 220, 72, 240));
		if (const int level = XpLevel(); level > 0)
			c.TextCentered({r.x, r.y - 3.f * s, r.w, 16.f * s}, std::to_string(level), sdl3::Rgba(160, 255, 96, 255), 13.f * s, sdl3::CanvasFont::Bold);
	};
	p.vitals = [this](sdl3::Canvas &c, const sdl3::FRect &r) { // cœurs à gauche, faim à droite
		const float s = r.h / 11.f, icon = 9.f * s, step = 11.f * s;
		const auto *h = m_ecs.Get<voxel::Health>(m_player);
		const float hp = h ? h->current : 0.f;
		const int hearts = int(std::max(1.f, (h ? h->max : 20.f) * 0.5f));
		for (int i = 0; i < hearts; ++i) {
			const float x = r.x + float(i) * step + icon * 0.5f, y = r.y + icon * 0.5f;
			const float fill = std::clamp(hp - float(i) * 2.f, 0.f, 2.f) * 0.5f;
			c.FillCircle(x, y, icon * 0.55f, sdl3::Rgba(24, 24, 28, 230));
			if (fill >= 0.75f)
				c.FillCircle(x, y, icon * 0.45f, sdl3::Rgba(232, 48, 48, 240));
			else if (fill > 0.f)
				c.FillCircle(x - icon * 0.18f, y, icon * 0.3f, sdl3::Rgba(232, 48, 48, 220));
		}
		for (int i = 0; i < 10; ++i) {
			const float x = r.Right() - float(i + 1) * step;
			const bool full = m_hunger >= float(i + 1) * 2.f, half = !full && m_hunger >= float(i) * 2.f + 1.f;
			c.FillRoundRect({x, r.y, icon, icon}, 2.f * s, sdl3::Rgba(24, 24, 28, 220));
			if (full || half)
				c.FillRoundRect({x + 1.f, r.y + 1.f, half ? icon * 0.5f : icon - 2.f, icon - 2.f}, 2.f * s, sdl3::Rgba(204, 128, 52, 240));
		}
	};
	p.armorAir = [this](sdl3::Canvas &c, const sdl3::FRect &r) { // armure à gauche, air à droite
		const float s = r.h / 11.f, icon = 9.f * s, step = 11.f * s;
		const int armor = ArmorPoints();
		for (int i = 0; i < std::min(armor, 20) / 2 + armor % 2; ++i) {
			const bool half = armor % 2 == 1 && i == armor / 2;
			c.FillRoundRect({r.x + float(i) * step, r.y, half ? icon * 0.5f : icon, icon}, 2.f * s, sdl3::Rgba(176, 186, 204, 235));
		}
		if (m_air < 10.f - 0.01f)
			for (int i = 0; i < int(std::ceil(std::clamp(m_air, 0.f, 10.f))); ++i)
				c.FillCircle(r.Right() - float(i) * step - icon * 0.5f, r.y + icon * 0.5f, icon * 0.45f, sdl3::Rgba(96, 176, 244, 235));
	};
	return p;
}

void Game::DrawStackCount(sdl3::Canvas &c, const sdl3::FRect &r, const ItemStack &stack, float s) const {
	if (Creative() || stack.count <= 1)
		return;
	const std::string n = std::to_string(stack.count);
	c.Text(r.Right() - c.MeasureText(n, 12.f * s, sdl3::CanvasFont::Bold) - 4.f * s, r.Bottom() - c.LineHeight(12.f * s) - 1.f * s, n, m_ui.Style().text, 12.f * s,
		   sdl3::CanvasFont::Bold);
}

std::string Game::DebugText(float dt) const {
	const voxel::WorldStats ws = m_world->Stats();
	const voxel::RenderStats &rs = m_renderer->Stats();
	const auto *t = m_ecs.Get<voxel::Transform>(m_player);
	const math::IVec3 chunk = voxel::ChunkOfPosition(t->position);
	const voxel::ChunkKey key = voxel::MakeChunkKey(chunk);
	std::vector<std::string> lines = {
		i18n::Fmt("hud.debug.frame", 1.f / std::max(dt, 1e-4f), dt * 1000.f, m_lastUpdateMs),
		i18n::Fmt("hud.debug.position", t->position.x, t->position.y, t->position.z, ui::Tr(m_flying ? "hud.debug.flying" : "hud.debug.walking"),
					ui::Tr(std::format("hud.avatar_state.{}", voxel::AvatarStateId(m_avatarState)))),
		i18n::Fmt("hud.debug.chunk", chunk.x, chunk.y, chunk.z, key, m_world->Storage().Regions().RegionOf(key)),
		i18n::Fmt("hud.debug.chunks", ws.loadedChunks, ws.materializedChunks,
					double(ws.memoryBytes) / 1048576.0, ws.pendingLoads, ws.pendingMeshes),
		i18n::Fmt("hud.debug.storage", ws.chunksLoadedFromDisk, ws.chunksGenerated, ws.chunksSaved, ws.chunksUnloaded),
		i18n::Fmt("hud.debug.entities", ws.entities, ws.gridMoves,
					m_world->GetChunk(key) ? m_world->GetChunk(key)->entities.size() : 0),
		i18n::Fmt("hud.debug.render", rs.chunksDrawn, rs.chunksResident, rs.drawCalls,
					double(rs.verticesDrawn) / 1e6, double(rs.gpuBytes + rs.textureBytes + rs.bufferBytes) / 1048576.0),
		i18n::Fmt("hud.debug.scripts", m_pluginHost ? m_pluginHost->HookCount() : 0,
					m_pluginHost ? m_pluginHost->InteractionCount() : 0, m_pluginHost ? m_pluginHost->SystemCount() : 0, m_pluginHost ? m_pluginHost->CommandCount() : 0,
					m_timeOfDay),
	};
	for (const auto &st : m_schedule.Stats())
		lines.push_back(i18n::Fmt("hud.debug.system", st.name, st.avgMs));
	std::string text;
	for (const std::string &l : lines)
		text += (text.empty() ? "" : "\n") + l;
	return text;
}

// ════════════════════════════════════════════════════════════════════════════
// Inventaire : cases, info-bulles, survie (armure, fabrication, four), créatif
// ════════════════════════════════════════════════════════════════════════════

namespace {
constexpr std::string_view kArmorKeys[] = {"ui.inventory.armor.head", "ui.inventory.armor.chest", "ui.inventory.armor.legs", "ui.inventory.armor.feet"};

bool ShiftHeld(uint16_t mods) noexcept { return (mods & (SDL_KMOD_LSHIFT | SDL_KMOD_RSHIFT)) != 0; }
} // namespace

void Game::DrawTooltip(sdl3::Canvas &c, float x, float y, ItemId item, float s) {
	if (item == 0)
		return;
	const ui::Theme &th = m_ui.Style();
	std::vector<std::pair<std::string, sdl3::Color>> lines = {{m_content.ItemLabel(item), th.text},
															  {m_content.ItemName(item), th.textDim}};
	if (const ItemDef *d = m_content.Item(item)) {
		if (!d->armorSlot.empty())
			lines.push_back({ui::TrF("hud.tooltip.armor", d->armorPoints), th.info});
		if (d->tool) {
			lines.push_back({ui::TrF("hud.tooltip.attack", d->tool->damage), th.warning});
			lines.push_back({ui::TrF("hud.tooltip.mining", d->tool->speed), th.textDim});
			if (d->tool->level > 0)
				lines.push_back({ui::TrF("hud.tooltip.level", d->tool->level), th.textDim});
		}
		if (d->maxStack != 64 && d->maxStack > 1)
			lines.push_back({ui::TrF("hud.tooltip.maxstack", d->maxStack), th.textDim});
		if (!d->tags.empty()) {
			std::string tags;
			for (const auto &t : d->tags)
				tags += (tags.empty() ? "#" : "  #") + t;
			lines.push_back({tags, th.textDim});
		}
	} else if (IsBlockItem(item)) {
		const voxel::BlockDef &def = m_content.blocks.Get(voxel::BlockId(item));
		if (!def.interact.Empty())
			lines.push_back({def.interact.action == "sit"	  ? std::string(ui::Tr("hud.tooltip.sit"))
							 : def.interact.action == "sleep" ? std::string(ui::Tr("hud.tooltip.sleep"))
							 : !def.interact.call.empty()	  ? ui::TrF("hud.tooltip.call", def.interact.call)
															  : std::string(ui::Tr("hud.tooltip.toggle")),
							 th.info});
		if (def.light > 0)
			lines.push_back({ui::TrF("hud.tooltip.light", int(def.light)), th.warning});
	}
	const float fs = 13.f * s, lh = c.LineHeight(fs) + 2.f * s;
	float w = 0.f;
	for (const auto &[t, col] : lines)
		w = std::max(w, c.MeasureText(t, fs));
	const sdl3::FRect screen{0, 0, c.Width(), c.Height()};
	const sdl3::FRect r = ui::KeepInside({x + 16.f * s, y + 12.f * s, w + 16.f * s, lh * float(lines.size()) + 10.f * s}, screen);
	c.FillRoundRect(r, 5.f * s, sdl3::Rgba(14, 10, 26, 245));
	c.StrokeRoundRect(r, 5.f * s, sdl3::Rgba(90, 60, 160), 1.5f);
	float ly = r.y + 5.f * s;
	for (const auto &[t, col] : lines) {
		c.Text(r.x + 8.f * s, ly, t, col, fs);
		ly += lh;
	}
}

void Game::PaintSlot(sdl3::Canvas &c, const sdl3::FRect &r, const ItemStack &slot, bool hovered, float s, bool creativeSource,
					 std::optional<ArmorSlot> armor, std::string_view placeholder) {
	const ui::Theme &th = m_ui.Style();
	c.FillRoundRect(r, 4.f * s, hovered ? sdl3::Rgba(58, 64, 82, 240) : sdl3::Rgba(26, 29, 38, 240));
	c.StrokeRoundRect(r, 4.f * s, hovered ? th.accent : sdl3::Rgba(60, 66, 82), hovered ? 1.5f : 1.f);
	(void)armor;
	if (slot.Empty() && !placeholder.empty()) { // étiquette d'un emplacement vide
		const float fs = 10.f * s;
		if (c.MeasureText(placeholder, fs) <= r.w - 4.f * s) {
			c.TextCentered(r, placeholder, sdl3::WithAlpha(th.textDim, 150), fs);
		} else { // deux lignes au premier espace
			const size_t at = placeholder.find(' ');
			const std::string_view first = placeholder.substr(0, at), second = at == std::string_view::npos ? std::string_view{} : placeholder.substr(at + 1);
			c.TextCentered({r.x, r.y + r.h * 0.5f - c.LineHeight(fs), r.w, c.LineHeight(fs)}, first, sdl3::WithAlpha(th.textDim, 150), 9.f * s);
			c.TextCentered({r.x, r.y + r.h * 0.5f, r.w, c.LineHeight(fs)}, second, sdl3::WithAlpha(th.textDim, 150), 9.f * s);
		}
	}
	DrawItemIcon(c, r.Inset(5.f * s), slot.id);
	if (!creativeSource && slot.count > 1) {
		const std::string n = std::to_string(slot.count);
		c.Text(r.Right() - c.MeasureText(n, 12.f * s) - 3.f * s, r.Bottom() - c.LineHeight(12.f * s), n, th.text, 12.f * s, sdl3::CanvasFont::Bold);
	}
}

void Game::ApplySlotClick(ItemStack &slot, bool leftClick, bool rightClick, bool shift, bool creativeSource, std::optional<ArmorSlot> armor) {
	if (!leftClick && !rightClick)
		return;
	if (creativeSource) { // réserve infinie du mode créatif
		if (!m_cursor.Empty() && leftClick) {
			m_cursor = {}; // reposer la pile dans la réserve : elle disparaît
			return;
		}
		if (shift) { // directement dans la case active de la barre
			m_slots[size_t(m_hotbarIndex) % kHotbarSlots] = {slot.id, m_content.MaxStack(slot.id)};
			return;
		}
		m_cursor = {slot.id, rightClick ? 1 : m_content.MaxStack(slot.id)};
		return;
	}
	if (armor) { // n'accepte que la pièce de cet emplacement
		if (!m_cursor.Empty()) {
			const ItemDef *d = m_content.Item(m_cursor.id);
			if (!d || ParseArmorSlot(d->armorSlot) != armor)
				return;
			const ItemStack piece{m_cursor.id, 1};
			if (--m_cursor.count <= 0)
				m_cursor = {};
			if (!slot.Empty())
				Give(slot.id, slot.count);
			slot = piece;
			PlayGesture(voxel::AvatarGesture::EquipArmor);
			PlaySound(m_content.SoundFor("equip"), m_camera.position, 0.8f);
		} else if (!slot.Empty()) {
			m_cursor = std::exchange(slot, ItemStack{});
		}
		return;
	}
	if (shift && leftClick && !slot.Empty()) { // transfert rapide barre ↔ inventaire
		const bool inHotbar = &slot >= m_slots.data() && &slot < m_slots.data() + kHotbarSlots;
		const size_t from = inHotbar ? kHotbarSlots : 0, to = inHotbar ? m_slots.size() : kHotbarSlots;
		const int maxStack = m_content.MaxStack(slot.id);
		for (size_t i = from; i < to && slot.count > 0; ++i)
			if (m_slots[i].id == slot.id && m_slots[i].count < maxStack) {
				const int n = std::min(slot.count, maxStack - m_slots[i].count);
				m_slots[i].count += n;
				slot.count -= n;
			}
		for (size_t i = from; i < to && slot.count > 0; ++i)
			if (m_slots[i].Empty()) {
				m_slots[i] = slot;
				slot.count = 0;
			}
		if (slot.count <= 0)
			slot = {};
		return;
	}
	const int maxStack = m_content.MaxStack(m_cursor.Empty() ? slot.id : m_cursor.id);
	if (leftClick) {
		if (m_cursor.Empty())
			m_cursor = std::exchange(slot, ItemStack{});
		else if (slot.Empty() || slot.id != m_cursor.id)
			std::swap(slot, m_cursor);
		else { // même objet : on complète la pile
			const int n = std::min(m_cursor.count, maxStack - slot.count);
			slot.count += n;
			m_cursor.count -= n;
			if (m_cursor.count <= 0)
				m_cursor = {};
		}
	} else { // clic droit : prendre la moitié / poser un seul objet
		if (m_cursor.Empty() && !slot.Empty()) {
			const int half = (slot.count + 1) / 2;
			m_cursor = {slot.id, half};
			slot.count -= half;
			if (slot.count <= 0)
				slot = {};
		} else if (!m_cursor.Empty() && (slot.Empty() || (slot.id == m_cursor.id && slot.count < maxStack))) {
			if (slot.Empty())
				slot = {m_cursor.id, 0};
			++slot.count;
			if (--m_cursor.count <= 0)
				m_cursor = {};
		}
	}
}

std::map<std::string, int> Game::RecipeNeeds(const Recipe &rec) const {
	std::map<std::string, int> needs;
	for (const std::string &line : rec.pattern)
		for (char ch : line)
			if (ch != ' ')
				if (auto it = rec.key.find(ch); it != rec.key.end())
					++needs[it->second];
	for (const std::string &ing : rec.ingredients)
		++needs[ing];
	return needs;
}

int Game::CountMatching(std::string_view ingredient) const {
	if (!ingredient.starts_with('#'))
		return CountOf(m_content.FindItem(ingredient));
	const std::string_view tag = ingredient.substr(1);
	int n = 0;
	for (const ItemStack &st : m_slots) {
		if (st.Empty())
			continue;
		const bool match = IsBlockItem(st.id) ? m_content.blocks.Get(voxel::BlockId(st.id)).HasTag(tag)
											  : (m_content.Item(st.id) && m_content.Item(st.id)->HasTag(tag));
		if (match)
			n += st.count;
	}
	return n;
}

bool Game::CanCraft(const Recipe &rec) const {
	for (const auto &[name, n] : RecipeNeeds(rec))
		if (CountMatching(name) < n)
			return false;
	return true;
}

void Game::Craft(const Recipe &rec) {
	if (Remote()) {
		m_options.link->Craft(rec.id);
		return;
	}
	if (!Creative()) {
		if (!CanCraft(rec))
			return;
		for (const auto &[name, n] : RecipeNeeds(rec)) {
			int left = n;
			if (!name.starts_with('#')) {
				Take(m_content.FindItem(name), left);
				continue;
			}
			const std::string_view tag = std::string_view(name).substr(1);
			for (ItemStack &st : m_slots) {
				if (left <= 0)
					break;
				if (st.Empty())
					continue;
				const bool match = IsBlockItem(st.id) ? m_content.blocks.Get(voxel::BlockId(st.id)).HasTag(tag)
													  : (m_content.Item(st.id) && m_content.Item(st.id)->HasTag(tag));
				if (!match)
					continue;
				const int k = std::min(left, st.count);
				st.count -= k;
				left -= k;
				if (st.count <= 0)
					st = {};
			}
		}
	}
	const ItemId result = m_content.FindItem(rec.result);
	const int rest = Give(result, rec.count);
	if (rest > 0) {
		if (m_cursor.Empty()) // pas de place dans l'inventaire : la pile reste sur le curseur
			m_cursor = {result, rest};
		else if (const auto *t = m_ecs.Get<voxel::Transform>(m_player)) // sinon elle tombe au sol (jamais perdue)
			(void)DropItem(result, rest, t->position);
	}
	PlaySound(m_content.SoundFor("ui_click"), m_camera.position, 0.6f);
}

const std::vector<std::pair<const Recipe *, bool>> &Game::SortedRecipes() {
	uint64_t sig = 1469598103934665603ull;
	auto mix = [&sig](uint64_t v) {
		sig ^= v;
		sig *= 1099511628211ull;
	};
	mix(m_content.revision);
	mix(m_content.recipes.size());
	for (const ItemStack &s : m_slots) {
		mix(s.id);
		mix(uint64_t(uint32_t(s.count)));
	}
	mix(m_offhand.id);
	mix(uint64_t(uint32_t(m_offhand.count)));
	if (sig != m_craftSignature || m_craftRecipeCount != m_content.recipes.size() || m_craftContentRevision != m_content.revision) {
		m_craftSignature = sig;
		m_craftRecipeCount = m_content.recipes.size();
		m_craftContentRevision = m_content.revision;
		m_craftCache.clear();
		for (const Recipe &rec : m_content.recipes)
			if (m_content.FindItem(rec.result))
				m_craftCache.push_back({&rec, CanCraft(rec)});
		std::ranges::stable_sort(m_craftCache, [](const auto &a, const auto &b) { return a.second > b.second; });
	}
	return m_craftCache;
}

void Game::DrawPaperDoll(sdl3::Canvas &c, const sdl3::FRect &r) {
	// Aperçu de face de la skin (régions avant de la texture 64×64) avec l'armure portée.
	const auto *skin = m_ecs.Get<voxel::Skin>(m_player);
	const std::string key = skin ? skin->id : std::string();
	if (key != m_skinPreviewKey) {
		m_skinPreviewKey = key;
		m_skinPreview.reset();
		if (auto path = m_content.PlayerSkinPath(key))
			if (auto img = sdl3::LoadImageRgba(*path)) {
				const sdl3::Surface &image = img.Value();
				if (image.GetWidth() == 64)
					if (auto t = sdl3::Texture::Create(c.Renderer(), image.GetWidth(), image.GetHeight(), sdl3::PixelFormat::RGBA32)) {
						m_skinPreview.emplace(std::move(t.Value()));
						m_skinPreview->SetScaleMode(sdl3::ScaleMode::NEAREST);
						m_skinPreview->SetBlendMode(sdl3::BlendMode::BLEND);
						m_skinPreview->Update(image.Pixels(), image.GetWidth() * 4);
					}
			}
	}
	const float px = std::floor(std::min(r.w / 16.f, r.h / 32.f)); // 16×32 texels de face
	const sdl3::FRect doll = ui::Place(r, 16.f * px, 32.f * px, ui::Anchor::Center);
	auto part = [&](float sx, float sy, float sw, float sh, float dx, float dy, std::optional<ArmorSlot> slot) {
		const sdl3::FRect dst{doll.x + dx * px, doll.y + dy * px, sw * px, sh * px};
		if (m_skinPreview)
			c.ImageRegion(*m_skinPreview, 64.f, float(m_skinPreview->GetHeight()), {sx, sy, sw, sh}, dst);
		else
			c.FillRect(dst, sdl3::Rgba(120, 130, 150));
		if (slot && !m_armor[size_t(*slot)].Empty())
			if (const ItemDef *d = m_content.Item(m_armor[size_t(*slot)].id))
				c.FillRect(dst.Inset(-px * 0.4f), sdl3::WithAlpha(d->color, 200));
	};
	const bool tall = !m_skinPreview || m_skinPreview->GetHeight() >= 64;
	part(8, 8, 8, 8, 4, 0, ArmorSlot::Head);   // tête
	part(20, 20, 8, 12, 4, 8, ArmorSlot::Chest); // torse
	part(44, 20, 4, 12, 0, 8, ArmorSlot::Chest); // bras droit (à gauche de l'image)
	part(tall ? 36.f : 44.f, tall ? 52.f : 20.f, 4, 12, 12, 8, ArmorSlot::Chest);
	part(4, 20, 4, 12, 4, 20, ArmorSlot::Legs);
	part(tall ? 20.f : 4.f, tall ? 52.f : 20.f, 4, 12, 8, 20, ArmorSlot::Legs);
	if (!m_armor[size_t(ArmorSlot::Feet)].Empty())
		if (const ItemDef *d = m_content.Item(m_armor[size_t(ArmorSlot::Feet)].id))
			c.FillRect({doll.x + 4.f * px - px * 0.4f, doll.y + 28.f * px, 8.f * px + px * 0.8f, 4.f * px + px * 0.4f}, sdl3::WithAlpha(d->color, 220));
}

namespace {
ui::CellGridOptions Grid(size_t count, int columns, float cellW, float cellH, float gap) {
	ui::CellGridOptions o;
	o.count = count;
	o.columns = columns;
	o.cellWidth = cellW;
	o.cellHeight = cellH;
	o.gap = gap;
	return o;
}
} // namespace

ui::WidgetBuilder Game::InventoryOverlay(float s) {
	const float w = m_ui.Canvas().Width(), h = m_ui.Canvas().Height();
	return ui::Custom([this, s](sdl3::Canvas &c, const sdl3::FRect &) {
			   if (m_cursor.Empty() && !m_invHoverItem)
				   return;
			   const float scale = c.Scale() > 0.f ? c.Scale() : 1.f;
			   const float mx = m_ui.Events().MouseX() / scale, my = m_ui.Events().MouseY() / scale;
			   const ui::Theme &th = m_ui.Style();
			   if (!m_cursor.Empty()) {
				   const float sz = 36.f * s;
				   DrawItemIcon(c, {mx - sz * 0.5f, my - sz * 0.5f, sz, sz}, m_cursor.id);
				   if (m_cursor.count > 1 && !Creative())
					   c.Text(mx + sz * 0.2f, my + sz * 0.1f, std::to_string(m_cursor.count), th.text, 12.f * s, sdl3::CanvasFont::Bold);
			   } else {
				   DrawTooltip(c, mx, my, m_invHoverItem, s);
			   }
		   })
		.Position(ui::Position::Absolute)
		.Left(0.f)
		.Top(0.f)
		.Width(w)
		.Height(h)
		.PassThrough();
}

void Game::UpdateCreativeResults() {
	CreativeCache &cache = m_creativeCache;
	if (cache.contentRevision != m_content.revision || cache.blocks != m_content.blocks.Count() || cache.items != m_content.items.size()) {
		cache.contentRevision = m_content.revision;
		cache.blocks = m_content.blocks.Count();
		cache.items = m_content.items.size();
		cache.entries.clear();
		auto add = [&](ItemId id) {
			CreativeEntry entry;
			entry.id = id;
			entry.category = CategoryOf(m_content, id);
			entry.haystack = Lower(m_content.ItemLabel(id)) + " " + Lower(m_content.ItemName(id));
			cache.entries.push_back(std::move(entry));
		};
		for (size_t id = 1; id < m_content.blocks.Count(); ++id) {
			const voxel::BlockDef &def = m_content.blocks.Get(voxel::BlockId(id));
			if (def.IsVisible() && def.item && !def.isPart)
				add(ItemId(id));
		}
		for (size_t i = 0; i < m_content.items.size(); ++i)
			add(ItemId(kItemBase + i));
		cache.tab = -1;
		cache.results.clear();
	}
	const std::string needle = Lower(m_creativeSearch);
	if (cache.tab != m_creativeTab || cache.query != needle) {
		cache.tab = m_creativeTab;
		cache.query = needle;
		cache.results.clear();
		for (const CreativeEntry &entry : cache.entries) {
			if (m_creativeTab != 0 && entry.category != m_creativeTab)
				continue;
			if (!needle.empty() && entry.haystack.find(needle) == std::string::npos)
				continue;
			cache.results.push_back(entry.id);
		}
	}
	m_creativeResults = std::make_shared<const std::vector<ItemId>>(cache.results);
}

ui::WidgetBuilder Game::BuildSurvivalInventory(float s, float width) {
	const ui::Theme &th = m_ui.Style();
	const float gap = 4.f * s, slot = std::floor(std::min(40.f * s, (width * 0.58f - 8.f * gap) / 9.f));
	const float gridW = 9.f * slot + 8.f * gap;
	const auto click = [this](ItemStack &st, const ui::PointerEvent &e, bool creativeSource = false, std::optional<ArmorSlot> armor = std::nullopt) {
		const bool right = e.button == sdl3::MouseButton::Right;
		ApplySlotClick(st, e.button == sdl3::MouseButton::Left, right, ShiftHeld(e.mods), creativeSource, armor);
	};
	ui::WidgetBuilder top = ui::Row().Grow().Gap(12.f * s).AlignItems(ui::Align::Stretch);

	// Gauche : armure, aperçu du personnage, main gauche, statistiques.
	ui::WidgetBuilder left = ui::Column().Width(232.f * s).Shrink(0.f).Gap(6.f * s).Padding(8.f * s)
		.Background(sdl3::Rgba(11, 13, 19, 230)).BorderRadius(math::Corners{8.f * s, 8.f * s, 8.f * s, 8.f * s});
	ui::WidgetBuilder armorCol = ui::Column().Gap(gap).AlignItems(ui::Align::Center);
	{
		ui::CellGridOptions o = Grid(4, 1, slot, slot, gap);
		o.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			const ArmorSlot as = ArmorSlot(i);
			PaintSlot(c, r, m_armor[i], hovered, s, false, as, ui::Tr(kArmorKeys[i]));
			if (hovered && !m_armor[i].Empty())
				m_invHoverItem = m_armor[i].id;
		};
		o.onClick = [this, click](size_t i, const ui::PointerEvent &e) {
			click(m_armor[i], e, false, ArmorSlot(i));
			m_invAction = [this] { PlaySound(m_content.SoundFor("ui_click"), m_camera.position, 0.4f); };
		};
		armorCol.Child(ui::CellGrid(std::move(o)));
	}
	{
		ui::CellGridOptions o = Grid(1, 1, slot, slot, gap);
		o.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t, bool hovered) {
			PaintSlot(c, r, m_offhand, hovered, s, false, std::nullopt, ui::Tr("ui.inventory.offhand"));
			if (hovered && !m_offhand.Empty())
				m_invHoverItem = m_offhand.id;
		};
		o.onClick = [this, click](size_t, const ui::PointerEvent &e) { click(m_offhand, e); };
		armorCol.Child(ui::CellGrid(std::move(o)));
	}
	ui::WidgetBuilder leftRow = ui::Row().Gap(10.f * s).AlignItems(ui::Align::Center).Children({
		std::move(armorCol),
		ui::Custom([this](sdl3::Canvas &c, const sdl3::FRect &r) { DrawPaperDoll(c, r); }).Height(170.f * s).Grow(),
	});
	left.Child(std::move(leftRow));
	const auto *h = m_ecs.Get<voxel::Health>(m_player);
	left.Child(ui::Label(i18n::Fmt("ui.inventory.stats", h ? h->current : 0.f, h ? h->max : 20.f, ArmorPoints(), m_hunger)).FontSize(12.f * s).Color(th.textDim).WordWrap());
	top.Child(std::move(left));

	// Droite : fabrication (liste dessinée en cases, réalisables d'abord).
	ui::WidgetBuilder craft = ui::Column().Grow().Gap(4.f * s);
	craft.Child(ui::Label(ui::Tr("ui.inventory.crafting")).FontSize(13.f * s).Color(th.textDim));
	const auto &recipes = SortedRecipes();
	const size_t shown = std::min<size_t>(recipes.size(), 120);
	{
		ui::CellGridOptions o = Grid(shown, 1, 0.f, 34.f * s, 4.f * s);
		o.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t idx, bool hovered) {
			if (idx >= m_craftCache.size())
				return;
			const auto &[rec, ok] = m_craftCache[idx];
			const ui::Theme &style = m_ui.Style();
			const ItemId result = m_content.FindItem(rec->result);
			c.FillRoundRect(r, 4.f * s, hovered && ok ? style.widgetHover : (ok ? style.widget : sdl3::Rgba(24, 27, 35, 200)));
			DrawItemIcon(c, {r.x + 4.f * s, r.y + 3.f * s, 28.f * s, 28.f * s}, result, ok ? 255 : 120);
			const std::string label = std::format("{}×{}", m_content.ItemLabel(result), rec->count);
			c.Text(r.x + 40.f * s, r.y + 3.f * s, c.Ellipsize(label, r.w * 0.45f, 13.f * s), ok ? style.text : style.textDim, 13.f * s);
			float ix = r.x + 40.f * s;
			for (const auto &[name, n] : RecipeNeeds(*rec)) {
				const ItemId ing = name.starts_with('#') ? 0 : m_content.FindItem(name);
				const int have = CountMatching(name);
				const sdl3::Color col = have >= n ? style.success : style.danger;
				if (ing)
					DrawItemIcon(c, {ix, r.y + 18.f * s, 13.f * s, 13.f * s}, ing);
				else
					c.Text(ix, r.y + 18.f * s, name, style.textDim, 10.f * s);
				ix += (ing ? 15.f * s : c.MeasureText(name, 10.f * s) + 3.f * s);
				const std::string cnt = std::format("{}/{}", have, n);
				c.Text(ix, r.y + 18.f * s, cnt, col, 10.f * s);
				ix += c.MeasureText(cnt, 10.f * s) + 8.f * s;
			}
			if (hovered)
				m_invHoverItem = result;
		};
		o.onClick = [this, s](size_t idx, const ui::PointerEvent &e) {
			if (idx >= m_craftCache.size() || !m_craftCache[idx].second || e.button != sdl3::MouseButton::Left)
				return;
			const Recipe *rec = m_craftCache[idx].first;
			m_invAction = [this, rec, shift = ShiftHeld(e.mods)] {
				if (shift && !Remote() && !Creative()) {
					for (int n = 0; n < 64 && CanCraft(*rec); ++n)
						Craft(*rec);
				} else {
					Craft(*rec);
				}
			};
		};
		craft.Child(ui::Scroll().Grow().Child(ui::CellGrid(std::move(o))));
	}
	if (recipes.empty())
		craft.Child(ui::Label(ui::Tr("ui.inventory.no_recipes")).FontSize(12.f * s).Color(th.textDim));
	top.Child(std::move(craft));

	ui::WidgetBuilder col = ui::Column().Grow().Gap(8.f * s).Child(std::move(top));

	// Bas : inventaire (3 × 9), barre d'outils (1 × 9) et four.
	ui::WidgetBuilder bottom = ui::Row().Gap(16.f * s).Shrink(0.f);
	ui::WidgetBuilder bagCol = ui::Column().Width(gridW).Shrink(0.f).Gap(6.f * s);
	bagCol.Child(ui::Row().AlignItems(ui::Align::Center).Children({
		ui::Label(ui::Tr("ui.inventory.bag")).FontSize(13.f * s).Color(th.textDim).Grow(),
		ui::Button(ui::Tr("ui.inventory.sort")).Class("small").OnClick([this] { m_invAction = [this] { SortInventory(); }; }),
	}));
	{
		ui::CellGridOptions o = Grid(27, 9, slot, slot, gap);
		o.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			ItemStack &st = m_slots[kHotbarSlots + i];
			PaintSlot(c, r, st, hovered, s);
			if (hovered && !st.Empty())
				m_invHoverItem = st.id;
		};
		o.onClick = [this, click](size_t i, const ui::PointerEvent &e) { click(m_slots[kHotbarSlots + i], e); };
		bagCol.Child(ui::CellGrid(std::move(o)));
	}
	{
		ui::CellGridOptions o = Grid(9, 9, slot, slot, gap);
		o.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			ItemStack &st = m_slots[i];
			PaintSlot(c, r, st, hovered, s);
			if (int(i) == m_hotbarIndex)
				c.StrokeRoundRect(r.Inset(-2.f * s), 5.f * s, m_ui.Style().accent, 2.f);
			if (hovered && !st.Empty())
				m_invHoverItem = st.id;
		};
		o.onClick = [this, click](size_t i, const ui::PointerEvent &e) { click(m_slots[i], e); };
		bagCol.Child(ui::CellGrid(std::move(o)));
	}
	bottom.Child(std::move(bagCol));

	if (FeatureOn("vanilla:inventory_smelting")) {
		ui::WidgetBuilder furnace = ui::Column().Grow().Gap(4.f * s);
		furnace.Child(ui::Label(ui::Tr("ui.inventory.furnace")).FontSize(13.f * s).Color(th.textDim));
		ui::CellGridOptions o = Grid(m_smeltRows.size(), 1, 0.f, slot * 0.8f, 4.f * s);
		o.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t idx, bool hovered) {
			if (idx >= m_smeltRows.size())
				return;
			const auto [src, dst] = m_smeltRows[idx];
			const ui::Theme &style = m_ui.Style();
			const bool have = CountOf(src) > 0;
			c.FillRoundRect(r, 4.f * s, hovered && have ? style.widgetHover : style.widget);
			DrawItemIcon(c, {r.x + 4.f * s, r.y + 2.f * s, r.h - 4.f * s, r.h - 4.f * s}, src, have ? 255 : 110);
			c.Text(r.x + r.h + 6.f * s, r.y + (r.h - c.LineHeight(13.f * s)) * 0.5f, "→", style.textDim, 13.f * s);
			DrawItemIcon(c, {r.x + r.h + 24.f * s, r.y + 2.f * s, r.h - 4.f * s, r.h - 4.f * s}, dst, have ? 255 : 110);
			c.Text(r.x + r.h * 2.f + 30.f * s, r.y + (r.h - c.LineHeight(12.f * s)) * 0.5f,
				   c.Ellipsize(std::format("{} ({})", m_content.ItemLabel(dst), CountOf(src)), r.w - r.h * 2.f - 34.f * s, 12.f * s),
				   have ? style.text : style.textDim, 12.f * s);
		};
		o.onClick = [this](size_t idx, const ui::PointerEvent &e) {
			if (idx >= m_smeltRows.size() || e.button != sdl3::MouseButton::Left)
				return;
			const auto [src, dst] = m_smeltRows[idx];
			m_invAction = [this, src, dst] {
				if (CountOf(src) <= 0)
					return;
				Take(src, 1);
				if (Give(dst, 1) > 0)
					Give(src, 1);
			};
		};
		furnace.Child(ui::Scroll().Grow().Child(ui::CellGrid(std::move(o))));
		bottom.Child(std::move(furnace));
	}
	col.Child(std::move(bottom));
	return col;
}

ui::WidgetBuilder Game::BuildCreativeInventory(float s, float width) {
	const ui::Theme &th = m_ui.Style();
	const float gap = 4.f * s, slot = std::floor(std::min(40.f * s, (width - 60.f * s) / 10.f));
	ui::WidgetBuilder col = ui::Column().Grow().Gap(8.f * s);
	// Catégories.
	ui::WidgetBuilder tabs = ui::Flow().Gap(4.f * s).AlignItems(ui::Align::Center);
	for (size_t i = 0; i < std::size(kCreativeTabs); ++i)
		tabs.Child(ui::Button(ui::Tr(kCreativeTabs[i])).Class(m_creativeTab == int(i) ? "primary" : "small").OnClick([this, i] {
			m_invAction = [this, i] { m_creativeTab = int(i); };
		}));
	col.Child(std::move(tabs));
	// Recherche.
	col.Child(ui::Row().Gap(8.f * s).AlignItems(ui::Align::Center).Children({
		ui::LineEdit().Id("inventory.search").Bind(m_creativeSearch).Placeholder(std::string(ui::Tr("ui.inventory.search"))).Grow(),
		ui::Label(ui::TrF("ui.inventory.results", m_creativeResults ? m_creativeResults->size() : 0)).FontSize(12.f * s).Color(th.textDim),
	}));
	// Grille filtrée.
	const std::shared_ptr<const std::vector<ItemId>> results = m_creativeResults;
	const size_t count = results ? results->size() : 0;
	const int cols = std::max(1, int((width - 14.f * s + gap) / (slot + gap)));
	ui::CellGridOptions grid = Grid(count, cols, slot, slot, gap);
	grid.paint = [this, results, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t idx, bool hovered) {
		if (!results || idx >= results->size())
			return;
		const ItemId id = (*results)[idx];
		ItemStack src{id, 1};
		PaintSlot(c, r, src, hovered, s, true);
		if (hovered)
			m_invHoverItem = id;
	};
	grid.onClick = [this, results, s](size_t idx, const ui::PointerEvent &e) {
		if (!results || idx >= results->size())
			return;
		ItemStack src{(*results)[idx], 1};
		ApplySlotClick(src, e.button == sdl3::MouseButton::Left, e.button == sdl3::MouseButton::Right, ShiftHeld(e.mods), true);
	};
	ui::WidgetBuilder body = ui::Scroll().Grow().Child(ui::CellGrid(std::move(grid)));
	if (count == 0)
		body.Child(ui::Label(ui::Tr("ui.inventory.no_results")).FontSize(12.f * s).Color(th.textDim));
	col.Child(std::move(body));
	// Barre d'outils (cible) et corbeille.
	col.Child(ui::Label(ui::Tr("ui.inventory.hotbar")).FontSize(12.f * s).Color(th.textDim));
	ui::WidgetBuilder bottom = ui::Row().Gap(12.f * s).AlignItems(ui::Align::Center);
	ui::CellGridOptions hot = Grid(9, 9, slot, slot, gap);
	hot.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
		ItemStack &st = m_slots[i];
		PaintSlot(c, r, st, hovered, s);
		if (int(i) == m_hotbarIndex)
			c.StrokeRoundRect(r.Inset(-2.f * s), 5.f * s, m_ui.Style().accent, 2.f);
		if (hovered && !st.Empty())
			m_invHoverItem = st.id;
	};
	hot.onClick = [this](size_t i, const ui::PointerEvent &e) {
		ApplySlotClick(m_slots[i], e.button == sdl3::MouseButton::Left, e.button == sdl3::MouseButton::Right, ShiftHeld(e.mods));
	};
	bottom.Child(ui::CellGrid(std::move(hot)));
	bottom.Child(ui::Button(ui::Tr("ui.inventory.trash")).Class("small").Tooltip(std::string(ui::Tr("ui.inventory.trash.tooltip"))).OnClick([this] {
		m_invAction = [this] { m_cursor = {}; };
	}));
	col.Child(std::move(bottom));
	return col;
}

ui::WidgetBuilder Game::BuildInventory(float s, float w, float h) {
	const ui::Theme &th = m_ui.Style();
	const bool creative = Creative();
	const float modalW = std::min(w - 24.f, (creative ? 940.f : 900.f) * s);
	const float modalH = std::min(h - 24.f, (creative ? 640.f : 620.f) * s);
	const float bodyW = modalW - 36.f * s;
	ui::WidgetBuilder body = ui::Column().Grow().Gap(8.f * s).Padding(2.f * s);
	body.Child(ui::Label(ui::Tr(creative ? "ui.inventory.hint.creative" : "ui.inventory.hint.survival")).FontSize(12.f * s).Color(th.textDim).Ellipsis());
	body.Child(creative ? BuildCreativeInventory(s, bodyW) : BuildSurvivalInventory(s, bodyW));
	return ui::Modal()
		.Id("inventory.modal")
		.Title(std::string(ui::Tr(creative ? "ui.inventory.title.creative" : "ui.inventory.title")))
		.OnClose([this] { m_invAction = [this] { ToggleInventory(); }; })
		.Width(modalW)
		.Height(modalH)
		.Child(std::move(body));
}

void Game::DrawInventoryMenu(sdl3::Canvas &c, float dt) {
	EnsureIconAtlas(c);
	if (!m_invUi)
		m_invUi = style::MakeUi(m_ui);
	m_invHoverItem = 0;
	const float w = c.Width(), h = c.Height();
	const float s = ui::FitScale(w, h, 1280.f, 720.f, 0.7f, 2.f);
	const bool creative = Creative();
	(void)SortedRecipes();
	if (m_content.revision != m_smeltRevision) {
		m_smeltRevision = m_content.revision;
		m_smeltRows.clear();
		for (const auto &[inName, outName] : m_content.smelting)
			if (const ItemId src = m_content.FindItem(inName), dst = m_content.FindItem(outName); src && dst)
				m_smeltRows.emplace_back(src, dst);
	}
	if (creative)
		UpdateCreativeResults();
	const uint64_t key = ui::Signature{}
							 .Add(s)
							 .Add(w)
							 .Add(h)
							 .Add(creative)
							 .Add(ui::I18n().Version())
							 .Add(m_content.revision)
							 .Add(m_content.recipes.size())
							 .Add(FeatureOn("vanilla:inventory_smelting"))
							 .Add(m_smeltRows.size())
							 .Add(creative ? m_creativeTab : 0)
							 .Add(creative ? m_creativeSearch : std::string())
							 .value;
	m_invUi->Rebuild(key, [&] {
		ui::WidgetBuilder root = ui::Box().Id("inventory.root").Display(ui::Display::Stack).Width(w).Height(h);
		root.Child(BuildInventory(s, w, h));
		root.Child(InventoryOverlay(s));
		return root;
	});
	m_invUi->Present(dt, {0, 0, w, h});
	if (const std::function<void()> action = std::exchange(m_invAction, {}))
		action();
}

ui::WidgetBuilder Game::BuildSlotsWindow(float s, float screenW, float screenH) {
	const ui::Theme &th = m_ui.Style();
	SlotsWindow &win = *m_slotsWindow;
	const int cols = std::max(1, win.columns);
	const int rows = (int(win.slots.size()) + cols - 1) / cols;
	const float gap = 4.f * s;
	const int widest = std::max(cols, 9);
	const float slot = std::floor(std::max(16.f * s, std::min({42.f * s, (screenW - 80.f * s - gap * float(widest - 1)) / float(widest),
																  (screenH - 200.f * s) / float(rows + 8)})));
	const float gridW = float(widest) * (slot + gap) - gap;
	const float modalW = std::min(screenW - 24.f, gridW + 40.f * s);
	const float modalH = std::min(screenH - 24.f, 118.f * s + float(rows) * (slot + gap) + 4.f * (slot + gap) + 58.f * s);
	const std::shared_ptr<const std::vector<std::string>> labels = [&win] {
		std::vector<std::string> out;
		for (const std::string &l : win.labels)
			out.push_back(i18n::Localize(l));
		return std::make_shared<const std::vector<std::string>>(std::move(out));
	}();
	const auto move = [this](ItemStack &from, std::span<ItemStack> to) {
		const int maxStack = m_content.MaxStack(from.id);
		for (int pass = 0; pass < 2; ++pass)
			for (ItemStack &t : to) {
				if (from.Empty() || (pass == 0 ? t.Empty() || t.id != from.id : !t.Empty()))
					continue;
				const int n = std::min(from.count, maxStack - (t.Empty() ? 0 : t.count));
				if (n <= 0)
					continue;
				t = {from.id, (t.Empty() ? 0 : t.count) + n};
				from.count -= n;
			}
		if (from.count <= 0)
			from = {};
	};
	ui::WidgetBuilder col = ui::Column().Grow().Gap(6.f * s).Padding(2.f * s);
	// Cases du plugin.
	{
		ui::CellGridOptions o = Grid(win.slots.size(), cols, slot, slot, gap);
		o.paint = [this, labels, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			if (!m_slotsWindow || i >= m_slotsWindow->slots.size())
				return;
			ItemStack &st = m_slotsWindow->slots[i];
			PaintSlot(c, r, st, hovered, s);
			if (st.Empty() && labels && i < labels->size())
				c.TextCentered(r, (*labels)[i], sdl3::WithAlpha(m_ui.Style().textDim, 150), 10.f * s);
			if (hovered && !st.Empty())
				m_invHoverItem = st.id;
		};
		o.onClick = [this, move](size_t i, const ui::PointerEvent &e) {
			if (!m_slotsWindow || i >= m_slotsWindow->slots.size())
				return;
			ItemStack &st = m_slotsWindow->slots[i];
			const bool left = e.button == sdl3::MouseButton::Left, right = e.button == sdl3::MouseButton::Right;
			if (ShiftHeld(e.mods) && left && !st.Empty()) {
				move(st, m_slots);
				return;
			}
			ApplySlotClick(st, left, right, ShiftHeld(e.mods));
		};
		col.Child(ui::CellGrid(std::move(o)));
	}
	col.Child(ui::Label(ui::Tr("ui.inventory.bag")).FontSize(13.f * s).Color(th.textDim));
	// Sac puis barre d'outils (les cases du joueur).
	{
		ui::CellGridOptions o = Grid(27, 9, slot, slot, gap);
		o.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			ItemStack &st = m_slots[kHotbarSlots + i];
			PaintSlot(c, r, st, hovered, s);
			if (hovered && !st.Empty())
				m_invHoverItem = st.id;
		};
		o.onClick = [this, move](size_t i, const ui::PointerEvent &e) {
			ItemStack &st = m_slots[kHotbarSlots + i];
			const bool left = e.button == sdl3::MouseButton::Left;
			if (ShiftHeld(e.mods) && left && !st.Empty() && m_slotsWindow) {
				move(st, m_slotsWindow->slots);
				return;
			}
			ApplySlotClick(st, left, e.button == sdl3::MouseButton::Right, ShiftHeld(e.mods));
		};
		col.Child(ui::CellGrid(std::move(o)));
	}
	{
		ui::CellGridOptions o = Grid(9, 9, slot, slot, gap);
		o.paint = [this, s](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			ItemStack &st = m_slots[i];
			PaintSlot(c, r, st, hovered, s);
			if (int(i) == m_hotbarIndex)
				c.StrokeRoundRect(r.Inset(-2.f * s), 5.f * s, m_ui.Style().accent, 2.f);
			if (hovered && !st.Empty())
				m_invHoverItem = st.id;
		};
		o.onClick = [this, move](size_t i, const ui::PointerEvent &e) {
			ItemStack &st = m_slots[i];
			const bool left = e.button == sdl3::MouseButton::Left;
			if (ShiftHeld(e.mods) && left && !st.Empty() && m_slotsWindow) {
				move(st, m_slotsWindow->slots);
				return;
			}
			ApplySlotClick(st, left, e.button == sdl3::MouseButton::Right, ShiftHeld(e.mods));
		};
		col.Child(ui::CellGrid(std::move(o)));
	}
	ui::WidgetBuilder root = ui::Box().Id("slots.root").Display(ui::Display::Stack).Width(screenW).Height(screenH);
	root.Child(ui::Modal()
				   .Id("slots.modal")
				   .Title(i18n::Localize(win.title))
				   .OnClose([this] { m_invAction = [this] { CloseSlots(); }; })
				   .Width(modalW)
				   .Height(modalH)
				   .Child(std::move(col)));
	root.Child(InventoryOverlay(s));
	return root;
}

void Game::DrawSlotsWindow(sdl3::Canvas &c, float dt) {
	if (!m_slotsWindow)
		return;
	EnsureIconAtlas(c);
	if (!m_invUi)
		m_invUi = style::MakeUi(m_ui);
	m_invHoverItem = 0;
	SlotsWindow &win = *m_slotsWindow;
	const float w = c.Width(), h = c.Height();
	const float s = ui::FitScale(w, h, 1280.f, 720.f, 0.7f, 2.f);
	uint64_t key = ui::Signature{}
					   .Add(s)
					   .Add(w)
					   .Add(h)
					   .Add(ui::I18n().Version())
					   .Add(win.revision)
					   .Add(win.id)
					   .Add(win.title)
					   .Add(win.columns)
					   .Add(win.slots.size())
					   .Add(win.labels.size())
					   .value;
	for (const std::string &l : win.labels)
		key = ui::Signature{key}.Add(l).value;
	m_invUi->Rebuild(key, [&] { return BuildSlotsWindow(s, w, h); });
	m_invUi->Present(dt, {0, 0, w, h});
	if (const std::function<void()> action = std::exchange(m_invAction, {}))
		action();
	if (!m_slotsWindow)
		return;
	// Contenu modifié : le plugin l'enregistre tout de suite.
	const Value items = SlotsValue();
	if (std::string now = items.ToString(); now != m_slotsWindow->saved) {
		SlotsWindow &cur = *m_slotsWindow;
		cur.saved = std::move(now);
		if (Remote())
			m_options.link->SlotsChanged(items);
		Emit("slots_changed", Value(Map{{"player", Value(double(m_player.Bits()))}, {"id", Value(cur.id)}, {"items", items}}));
	}
}

} // namespace voxelia
