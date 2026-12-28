// Voxelia — survie : MÉCANISMES seulement (stockage des effets, de la faim et de
// l'expérience, pipeline des dégâts, mort et réapparition, évènements). Les RÈGLES —
// baisse de la faim, régénération, dégâts de chute et de lave, alimentation, action des
// effets — sont écrites par le plugin vanilla (src/survival.cpp), chacune
// activable et réglable dans le registre des fonctionnalités (features/*.json).
#include <voxelia/plugins/value.hpp>
#include <algorithm>
#include <cmath>
#include <format>

#include <core/string.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>
#include <ui/layout.hpp>

#include "voxelia/game/game.hpp"
#include "voxelia/editor/world_editor.hpp"

namespace voxelia {

namespace {

/// Effet déclaré par un plugin (« effects » de config.json : nom, couleur, sens) ; vide s'il ne l'est pas.
dataio::NodePtr EffectInfo(const Content &content, std::string_view id) {
	const dataio::NodePtr config = content.plugins.Config();
	const dataio::NodePtr all = config ? config->Get("effects") : nullptr;
	return all && all->IsObject() ? all->Get(id) : nullptr;
}

/// Nom affiché d'un effet : clé i18n du plugin qui le déclare, sinon `effect.<id>.name`.
std::string EffectLabel(const dataio::NodePtr &info, std::string_view id) {
	if (info)
		if (const std::string_view name = (*info)["name"]->AsString(); !name.empty())
			return std::string(ui::Tr(name));
	const std::string key = std::format("effect.{}.name", id);
	return ui::I18n().Contains(key) ? std::string(ui::Tr(key)) : std::string(id);
}

/// Effet néfaste (affiché en rouge) ; un effet que rien ne déclare est supposé bénéfique.
bool Harmful(const dataio::NodePtr &info) { return info && !(*info)["good"]->AsBool(true); }

std::string Roman(int n) {
	static constexpr const char *kRoman[] = {"", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X"};
	return n >= 0 && n <= 10 ? std::string(kRoman[n]) : std::to_string(n);
}

/// Expérience nécessaire pour passer du niveau `level` au suivant.
int XpForLevel(int level) noexcept { return level < 16 ? 2 * level + 7 : (level < 31 ? 5 * level - 38 : 9 * level - 158); }

const std::vector<Game::StatusEffect> kNoEffects;

} // namespace

// ── Effets de statut (stockage et décompte) ───────────────────────────────
void Game::AddEffect(ecs::Entity e, std::string_view id, float seconds, int level) {
	if (id.empty() || seconds <= 0.f || !m_ecs.IsAlive(e))
		return;
	level = std::clamp(level, 1, 10);
	PlayerScope scope(*this, e);
	std::vector<StatusEffect> &list = e == m_player ? m_effects : m_entityEffects[e.Bits()];
	for (StatusEffect &x : list)
		if (x.id == id) { // même effet : le plus fort et le plus long l'emportent
			x.level = std::max(x.level, level);
			x.remaining = std::max(x.remaining, seconds);
			return;
		}
	list.push_back({std::string(id), seconds, level});
	Emit("effect_added", Value(Map{{"entity", Value(double(e.Bits()))},
												   {"effect", Value(std::string(id))},
												   {"seconds", Value(seconds)},
												   {"level", Value(double(level))}}));
}

void Game::RemoveEffect(ecs::Entity e, std::string_view id) {
	PlayerScope scope(*this, e);
	std::vector<StatusEffect> *list = e == m_player ? &m_effects : nullptr;
	if (!list)
		if (const auto it = m_entityEffects.find(e.Bits()); it != m_entityEffects.end())
			list = &it->second;
	if (list)
		std::erase_if(*list, [&](const StatusEffect &x) { return id.empty() || x.id == id; });
}

int Game::EffectLevel(ecs::Entity e, std::string_view id) const noexcept {
	for (const StatusEffect &x : Effects(e))
		if (x.id == id && x.remaining > 0.f)
			return x.level;
	return 0;
}

const std::vector<Game::StatusEffect> &Game::Effects(ecs::Entity e) const {
	if (e == m_player)
		return m_effects;
	if (const std::vector<StatusEffect> *other = OtherEffects(e))
		return *other;
	const auto it = m_entityEffects.find(e.Bits());
	return it != m_entityEffects.end() ? it->second : kNoEffects;
}

// ── Santé ─────────────────────────────────────────────────────────────────
void Game::HealPlayer(float amount) {
	if (auto *h = m_ecs.Get<voxel::Health>(m_player); h && !Dead())
		h->current = std::min(h->max, h->current + amount);
}

bool Game::DamageRefused(ecs::Entity target, float amount, ecs::Entity source, std::string_view cause) {
	return Emit("entity_damage", Value(Map{{"entity", Value(double(target.Bits()))}, {"amount", Value(amount)}, {"cause", Value(std::string(cause))},
										   {"source", source ? Value(double(source.Bits())) : Value()}}));
}

bool Game::DamagePlayer(float amount, std::string_view cause) {
	auto *h = m_ecs.Get<voxel::Health>(m_player);
	if (!h || amount <= 0.f || Dead() || m_options.cinematic)
		return false;
	if (((Creative() || m_god) && cause != "void") || Visitor())
		return false;
	// Coups des créatures (cause « plugin:genre ») : force, répit entre deux coups, protection
	// après une réapparition (fonctionnalité vanilla:combat).
	if (cause.find(':') != std::string_view::npos && FeatureOn("vanilla:combat")) {
		const FeatureRegistry &f = m_content.features;
		if (m_entityAnimTime < m_invulnerableUntil)
			return false;
		m_invulnerableUntil = m_entityAnimTime + float(f.Number("vanilla:combat", "invulnerability", 0.6));
		amount *= float(f.Number("vanilla:combat", "creatureDamage", 0.75));
	}
	// Armure et effet « resistance » (fonctionnalité vanilla:armor, paramètres réglables).
	if (FeatureOn("vanilla:armor") && cause != "starve" && cause != "drown" && cause != "magic" && cause != "void") {
		const FeatureRegistry &f = m_content.features;
		const float perPoint = float(f.Number("vanilla:armor", "perPoint", 0.04));
		const float cap = float(f.Number("vanilla:armor", "maxReduction", 0.8));
		amount *= 1.f - std::min(cap, float(ArmorPoints()) * perPoint);
		amount *= std::max(0.f, 1.f - float(f.Number("vanilla:armor", "resistancePerLevel", 0.2)) * float(EffectLevel(m_player, "resistance")));
	}
	if (amount <= 0.f || (cause != "void" && DamageRefused(m_player, amount, m_damageSource, cause)))
		return false;
	h = m_ecs.Get<voxel::Health>(m_player); // un gestionnaire a pu créer des entités
	if (!h)
		return false;
	h->current -= amount;
	m_hurtFlash = 0.55f;
	PlaySound(m_content.SoundFor("hurt"), m_camera.position, 0.8f);
	const Value player(double(m_player.Bits()));
	Emit("player_damaged", Value(Map{{"player", player}, {"amount", Value(amount)}, {"cause", Value(std::string(cause))},
													 {"health", Value(h->current)},
													 {"source", m_damageSource ? Value(double(m_damageSource.Bits())) : Value()}}));
	if (h->current > 0.f)
		return true;
	if (!FeatureOn("vanilla:death")) { // mort désactivée : la vie reste au minimum
		h->current = 0.5f;
		return true;
	}
	// Mort : écran rouge, puis réapparition (délai et inventaire selon vanilla:death).
	h->current = 0.f;
	m_deathTimer = std::max(0.2f, float(m_content.features.Number("vanilla:death", "respawnDelay", 3.5)));
	m_deathCause = std::string(cause);
	PlaySound(m_content.SoundFor("death"), m_camera.position, 1.f);
	CloseSlots();
	StopMining();
	Dismount();
	StandUp();
	if (!m_content.features.Flag("vanilla:death", "keepInventory", true)) {
		const auto *t = m_ecs.Get<voxel::Transform>(m_player);
		const math::FVector3 at = t ? t->position : m_camera.position;
		auto spill = [&](ItemStack &s) {
			if (!s.Empty())
				DropItem(s.id, s.count, at);
			s = {};
		};
		for (ItemStack &s : m_slots)
			spill(s);
		for (ItemStack &s : m_armor)
			spill(s);
		spill(m_offhand);
	}
	Emit("entity_died", Value(Map{{"entity", player}, {"e", player}, {"kind", Value("voxel:player")},
												  {"cause", Value(std::string(cause))},
												  {"killer", m_damageSource ? Value(double(m_damageSource.Bits())) : Value()}}));
	return true;
}

math::FVector3 Game::SpawnPoint() const {
	if (m_spawnPoint)
		return *m_spawnPoint;
	if (m_generatorSpawn)
		return *m_generatorSpawn;
	return {0.5f, float(m_world->Terrain().SurfaceHeight(0, 0)) + 2.5f, 0.5f};
}

void Game::Respawn() {
	m_deathTimer = 0.f;
	m_invulnerableUntil = m_entityAnimTime + float(m_content.features.Number("vanilla:combat", "respawnProtection", 6));
	m_playerGravity = 1.f;
	const math::FVector3 at = SpawnPoint();
	Teleport(at);
	if (auto *h = m_ecs.Get<voxel::Health>(m_player))
		h->current = h->max;
	m_hunger = 20.f;
	m_saturation = 5.f;
	m_air = 10.f;
	m_effects.clear();
	m_fallStartY = at.y;
	Say(i18n::Msg("game.respawned"));
	Emit("player_respawn", Value(Map{{"player", Value(double(m_player.Bits()))}}));
}

// ── Objets utilisés ───────────────────────────────────────────────────────
bool Game::UseItem(ItemId item) {
	if (item == 0 || Dead())
		return false;
	const std::string name = m_content.ItemName(item);
	const Value player(double(m_player.Bits()));
	Map ev{{"player", player}, {"actor", player}, {"item", Value(name)}};
	if (m_target) {
		ev.emplace("x", Value(m_target->block.x));
		ev.emplace("y", Value(m_target->block.y));
		ev.emplace("z", Value(m_target->block.z));
	}
	// `return false` d'un gestionnaire = objet consommé / action prise en charge.
	const Value payload(std::move(ev));
	bool handled = Emit("item_use", payload);
	// Puis la fonction « onUse » de la définition de l'objet (briquet, arc, canne à pêche…).
	if (!handled && m_pluginHost)
		if (const auto it = m_content.contentDefs.find("item:" + name); it != m_content.contentDefs.end() && it->second)
			if (const auto on = it->second->Get("onUse"); on && on->IsString() && !std::string_view(on->AsString()).empty())
				handled = m_pluginHost->CallItemFunction(std::string_view(on->AsString()), payload);
	if (handled)
		m_swing = 0.f;
	return handled;
}

// ── Expérience ────────────────────────────────────────────────────────────
int Game::XpLevel() const noexcept {
	int level = 0, left = m_xp;
	while (left >= XpForLevel(level) && level < 1000) {
		left -= XpForLevel(level);
		++level;
	}
	return level;
}

float Game::XpProgress() const noexcept {
	int level = 0, left = m_xp;
	while (left >= XpForLevel(level) && level < 1000) {
		left -= XpForLevel(level);
		++level;
	}
	return float(left) / float(XpForLevel(level));
}

void Game::AddXp(int amount) {
	if (amount <= 0)
		return;
	const int before = XpLevel();
	m_xp += amount;
	PlaySound(m_content.SoundFor("xp"), m_camera.position, 0.5f);
	if (const int after = XpLevel(); after > before) {
		PlaySound(m_content.SoundFor("level_up"), m_camera.position, 0.8f);
		Emit("player_level_up", Value(Map{{"player", Value(double(m_player.Bits()))}, {"level", Value(double(after))}}));
	}
}

// ── Mise à jour (20 Hz) : décompte des effets, mort ───────────────────────
void Game::UpdateVitals(float dt) {
	DIAG_ZONE("Game::UpdateVitals");
	if (m_options.cinematic || !m_player)
		return;
	if (Dead()) {
		m_deathTimer -= dt;
		if (m_deathTimer <= 0.f)
			Respawn();
		return;
	}
	auto tick = [dt](std::vector<StatusEffect> &list) {
		for (StatusEffect &x : list)
			x.remaining -= dt;
		std::erase_if(list, [](const StatusEffect &x) { return x.remaining <= 0.f; });
	};
	tick(m_effects);
	const bool entities = std::exchange(m_effectsTick, m_tickCount) != m_tickCount; // une fois par tick, même à plusieurs
	for (auto it = m_entityEffects.begin(); entities && it != m_entityEffects.end();) {
		tick(it->second);
		if (it->second.empty() || !m_ecs.IsAlive(ecs::Entity::FromBits(it->first)))
			it = m_entityEffects.erase(it);
		else
			++it;
	}
	if (Creative())
		if (auto *h = m_ecs.Get<voxel::Health>(m_player))
			h->current = h->max;
}

// ── Ambiances sonores par canal ───────────────────────────────────────────
void Game::PlayAmbient(std::string sound, float volume, std::string channel, bool loop, float fadeIn, float fadeOut, bool music) {
	if (sound.empty())
		return;
	if (sound.find(':') == std::string::npos)
		sound = "vanilla:" + sound;
	if (channel.empty())
		channel = sound;
	if (m_options.sink) {
		m_options.sink->Ambient(m_player, sound, volume, channel, loop, fadeIn, fadeOut, music);
		return;
	}
	// Même son déjà en cours sur ce canal : on ajuste seulement le volume.
	for (Ambient &a : m_ambients)
		if (a.channel == channel && !a.stopping && a.sound == sound) {
			a.volume = volume;
			return;
		}
	StopAmbient(channel, fadeOut); // fondu enchaîné : l'ancien s'éteint, le nouveau monte
	Ambient a;
	a.key = (m_nextSoundKey++) | (1ULL << 63); // bit haut : jamais une entité de l'ECS
	a.sound = std::move(sound);
	a.volume = std::clamp(volume, 0.f, 2.f);
	a.fadeIn = std::max(0.01f, fadeIn);
	a.fadeOut = std::max(0.01f, fadeOut);
	a.loop = loop;
	a.channel = std::move(channel);
	a.music = music;
	m_ambients.push_back(std::move(a));
}

bool Game::MusicTaken() const noexcept {
	return std::ranges::any_of(m_ambients, [](const Ambient &a) { return a.music && !a.stopping; });
}

void Game::DropFinishedSounds(std::span<const uint64_t> keys) {
	std::erase_if(m_ambients, [&](const Ambient &a) { return !a.loop && a.age > 1.f && std::ranges::find(keys, a.key) != keys.end(); });
}

void Game::StopAmbient(std::string_view channel, float fadeOut) {
	if (m_options.sink) {
		m_options.sink->StopAmbient(m_player, channel, fadeOut);
		return;
	}
	for (Ambient &a : m_ambients)
		if ((channel.empty() || a.channel == channel) && !a.stopping) {
			a.stopping = true;
			a.fadeOut = std::max(0.01f, fadeOut);
		}
}

void Game::UpdateAmbients(float dt) {
	for (Ambient &a : m_ambients) {
		a.age += dt;
		const float target = a.stopping ? 0.f : 1.f;
		const float rate = dt / (a.stopping ? a.fadeOut : a.fadeIn);
		a.gain = a.gain < target ? std::min(target, a.gain + rate) : std::max(target, a.gain - rate);
	}
	// Éteints, ou ponctuels trop vieux (garde-fou : leur fin est signalée par DropFinishedSounds).
	std::erase_if(m_ambients, [](const Ambient &a) { return (a.stopping && a.gain <= 0.f) || (!a.loop && a.age > 900.f); });
}

// ── Fonctionnalités natives : réglages appliqués au moteur ───────────────
void Game::ApplyEngineFeatures() {
	m_featureRevision = m_content.features.Revision();
	if (!m_world)
		return;
	voxel::WorldConfig &c = m_world->Config();
	c.fallingBlocks = FeatureOn("vanilla:falling_blocks");
	c.liquidFlow = FeatureOn("vanilla:liquid_flow");
	m_vehicleDefs.clear();
	m_creaturePlans.clear(); // définitions éventuellement rechargées
}

// ── Surbrillances ─────────────────────────────────────────────────────────
void Game::SetHighlight(std::string id, const math::FVector3 &min, const math::FVector3 &max, sdl3::Color color) {
	if (m_options.sink) {
		m_options.sink->Highlight(m_player, id, min, max, color);
		return;
	}
	m_highlights[std::move(id)] = Highlight{{std::min(min.x, max.x), std::min(min.y, max.y), std::min(min.z, max.z)},
											 {std::max(min.x, max.x), std::max(min.y, max.y), std::max(min.z, max.z)},
											 color};
}

void Game::ClearHighlight(std::string_view id) {
	if (m_options.sink) {
		m_options.sink->Highlight(m_player, id, {}, {}, {0, 0, 0, 0});
		return;
	}
	if (id.empty())
		m_highlights.clear();
	else if (const auto it = m_highlights.find(id); it != m_highlights.end())
		m_highlights.erase(it);
}

// ── Sauvegarde ────────────────────────────────────────────────────────────
void Game::SaveVitals() {
	const auto *h = m_ecs.Get<voxel::Health>(m_player);
	std::string s = std::format("{:.2f},{:.2f},{:.2f},{},{:.2f}", h ? h->current : 20.f, m_hunger, m_saturation, m_xp, m_air);
	if (m_spawnPoint)
		s += std::format(",{:.2f},{:.2f},{:.2f}", m_spawnPoint->x, m_spawnPoint->y, m_spawnPoint->z);
	m_world->Storage().SetMeta("vitals", s);
	std::string fx;
	for (const StatusEffect &e : m_effects)
		fx += std::format("{}:{:.1f}:{};", e.id, e.remaining, e.level);
	m_world->Storage().SetMeta("effects", fx);
	m_world->Storage().SetMeta("features", dataio::WriteJson(m_content.features.OverridesJson(), -1));
}

void Game::LoadVitals() {
	const auto parts = String(m_world->Storage().GetMeta("vitals")).Split(',');
	if (parts.size() >= 5) {
		if (auto *h = m_ecs.Get<voxel::Health>(m_player))
			h->current = std::clamp(std::strtof(parts[0].c_str(), nullptr), 1.f, h->max);
		m_hunger = std::clamp(std::strtof(parts[1].c_str(), nullptr), 0.f, 20.f);
		m_saturation = std::clamp(std::strtof(parts[2].c_str(), nullptr), 0.f, 20.f);
		m_xp = std::max(0, int(std::strtol(parts[3].c_str(), nullptr, 10)));
		m_air = std::clamp(std::strtof(parts[4].c_str(), nullptr), 0.f, 10.f);
		if (parts.size() >= 8)
			m_spawnPoint = math::FVector3{std::strtof(parts[5].c_str(), nullptr), std::strtof(parts[6].c_str(), nullptr),
										  std::strtof(parts[7].c_str(), nullptr)};
	}
	m_effects.clear();
	for (const String &e : String(m_world->Storage().GetMeta("effects")).Split(';')) {
		const auto f = e.Split(':');
		if (f.size() == 3)
			m_effects.push_back({std::string(f[0]), std::strtof(f[1].c_str(), nullptr), std::max(1, int(std::strtol(f[2].c_str(), nullptr, 10)))});
	}
	// Réglages des fonctionnalités propres à ce monde (défauts des plugins sinon).
	m_content.features.Reset();
	if (const std::string fx = m_world->Storage().GetMeta("features"); !fx.empty())
		if (auto j = dataio::ParseJson(fx))
			m_content.features.ApplyOverrides(j.Value());
}

// ── HUD ───────────────────────────────────────────────────────────────────
void Game::DrawSurvivalOverlay(sdl3::Canvas &c, float s) {
	const sdl3::FRect screen{0, 0, c.Width(), c.Height()};
	const float dt = 1.f / 60.f;
	// Surbrillances des plugins (sélections, aperçus) : boîtes filaires par-dessus la vue.
	if (!m_highlights.empty()) {
		const Projector proj = Projector::From(m_camera, screen);
		std::vector<DebugLine> lines;
		lines.reserve(m_highlights.size() * 12);
		for (const auto &[id, hl] : m_highlights) {
			const math::FVector3 a = hl.min, b = hl.max;
			const math::FVector3 p[8] = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z},
										 {a.x, b.y, a.z}, {b.x, b.y, a.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}};
			static constexpr int kEdges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
			for (const auto &e : kEdges)
				lines.push_back({p[e[0]], p[e[1]], hl.color, 2.f * s});
		}
		DrawDebugLines(c, proj, lines);
	}
	// Coup reçu : liseré rouge dégradé vers l'intérieur.
	if (m_hurtFlash > 0.f) {
		const float k = std::clamp(m_hurtFlash, 0.f, 1.f);
		constexpr int kSteps = 6;
		const float band = 14.f * s;
		for (int i = 0; i < kSteps; ++i) {
			const uint8_t a = uint8_t(k * 70.f * float(kSteps - i) / float(kSteps));
			const sdl3::Color red = sdl3::Rgba(190, 20, 20, a);
			const float o = float(i) * band;
			c.FillRect({o, o, screen.w - 2 * o, band}, red);
			c.FillRect({o, screen.h - o - band, screen.w - 2 * o, band}, red);
			c.FillRect({o, o + band, band, screen.h - 2 * o - 2 * band}, red);
			c.FillRect({screen.w - o - band, o + band, band, screen.h - 2 * o - 2 * band}, red);
		}
		m_hurtFlash = std::max(0.f, m_hurtFlash - dt);
	}
	// Effets actifs (en bas à droite, loin des notifications) : nom, niveau, temps restant.
	if (!m_effects.empty() && FeatureOn("vanilla:effects_hud")) {
		const float w = 190.f * s, rowH = 24.f * s, pad = 12.f * s;
		float y = screen.h - pad - float(m_effects.size()) * (rowH + 4.f * s);
		for (const StatusEffect &e : m_effects) {
			const sdl3::FRect r{screen.w - w - pad, y, w, rowH};
			c.FillRoundRect(r, 6.f * s, sdl3::Rgba(16, 18, 24, 190));
			const dataio::NodePtr info = EffectInfo(m_content, e.id);
			const sdl3::Color tone = Harmful(info) ? sdl3::Rgba(236, 96, 96, 255) : sdl3::Rgba(120, 210, 140, 255);
			c.FillRoundRect({r.x + 4.f * s, r.y + 4.f * s, 4.f * s, rowH - 8.f * s}, 2.f * s, tone);
			const int secs = int(std::ceil(e.remaining));
			c.Text(r.x + 14.f * s, r.y + 5.f * s, std::format("{} {}", EffectLabel(info, e.id), e.level > 1 ? Roman(e.level) : ""), sdl3::Rgba(235, 238, 245, 255),
				   13.f * s);
			const std::string left = std::format("{}:{:02}", secs / 60, secs % 60);
			c.Text(r.Right() - 8.f * s - c.MeasureText(left, 13.f * s), r.y + 5.f * s, left, sdl3::Rgba(180, 186, 200, 255), 13.f * s);
			y += rowH + 4.f * s;
		}
	}
	// Écran de mort.
	if (Dead()) {
		const float total = std::max(0.2f, float(m_content.features.Number("vanilla:death", "respawnDelay", 3.5)));
		const float k = std::clamp((total - m_deathTimer) / 1.f, 0.f, 1.f);
		c.FillRect(screen, sdl3::Rgba(90, 8, 8, uint8_t(150.f * k)));
		const sdl3::FRect title = ui::Place(screen, 600 * s, 60 * s, ui::Anchor::Center, 0, -40 * s);
		c.TextCentered(title, ui::Tr("hud.death.title"), sdl3::Rgba(255, 236, 236, uint8_t(255.f * k)), 40 * s, sdl3::CanvasFont::Bold);
		const std::string cause = m_deathCause == "fall"		? std::string(ui::Tr("hud.death.cause.fall"))
								  : m_deathCause == "lava"		? std::string(ui::Tr("hud.death.cause.lava"))
								  : m_deathCause == "drown"		? std::string(ui::Tr("hud.death.cause.drown"))
								  : m_deathCause == "starve"	? std::string(ui::Tr("hud.death.cause.starve"))
								  : m_deathCause == "magic"		? std::string(ui::Tr("hud.death.cause.magic"))
								  : m_deathCause == "explosion" ? std::string(ui::Tr("hud.death.cause.explosion"))
																: std::string(ui::Tr("hud.death.cause.generic"));
		std::string killedBy;
		if (const auto it = m_content.contentDefs.find("entity:" + m_deathCause); it != m_content.contentDefs.end() && it->second)
			killedBy = i18n::Fmt("hud.death.killed_by", std::string_view((*it->second)["displayName"]->AsString(m_deathCause)));
		const bool keep = m_content.features.Flag("vanilla:death", "keepInventory", true);
		const std::string line = i18n::Fmt("hud.death.respawn", !killedBy.empty() ? killedBy : cause, std::ceil(std::max(0.f, m_deathTimer)),
										   keep ? std::string(ui::Tr("hud.death.keep_inventory")) : std::string());
		c.TextCentered({title.x, title.y + 58 * s, title.w, 28 * s}, line, sdl3::Rgba(250, 210, 210, uint8_t(230.f * k)), 17 * s);
	}
}

} // namespace voxelia
