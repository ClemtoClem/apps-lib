// Voxelia — session de jeu : joueur, interactions, systèmes ECS, streaming, rendu.
#include <voxelia/plugins/value.hpp>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <charconv>
#include <cmath>
#include <format>

#include <core/clock.hpp>
#include <core/hash.hpp>
#include <core/log.hpp>
#include <core/string.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/commands/commands.hpp"
#include "voxelia/game/game.hpp"

namespace voxelia {

namespace {
constexpr float kTickRate = 20.f;

sdl3::Color KindColor(std::string_view kind) {
	const uint64_t h = core::HashString(kind);
	return sdl3::Rgba(uint8_t(90 + (h & 0x7f)), uint8_t(90 + ((h >> 8) & 0x7f)), uint8_t(90 + ((h >> 16) & 0x7f)), 255);
}

/// Vecteur local (repère du corps, avant = −Z) tourné par le cap `yaw` (même convention
/// que `RotationY` : +X → droite, −Z → avant du joueur).
math::FVector3 YawRotate(const math::FVector3 &v, float yaw) noexcept {
	const float c = std::cos(yaw), s = std::sin(yaw);
	return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

/// Entité la plus proche touchée par le rayon (boîtes englobantes), à moins de `maxDist`.
std::optional<std::pair<ecs::Entity, float>> PickEntityRay(ecs::World &ecs, const math::FVector3 &o, const math::FVector3 &d, float maxDist,
														   ecs::Entity skip) {
	std::optional<std::pair<ecs::Entity, float>> best;
	ecs.MakeQuery<const voxel::Transform, const voxel::Body>().Each([&](ecs::Entity e, const voxel::Transform &t, const voxel::Body &b) {
		if (e == skip || (t.position - o).LengthSq() > (maxDist + 4.f) * (maxDist + 4.f))
			return;
		const math::FVector3 mn = t.position - b.halfExtents, mx = t.position + b.halfExtents;
		float tmin = 0.f, tmax = maxDist;
		for (int a = 0; a < 3; ++a) {
			if (std::fabs(d[a]) < 1e-8f) {
				if (o[a] < mn[a] || o[a] > mx[a])
					return;
				continue;
			}
			float t1 = (mn[a] - o[a]) / d[a], t2 = (mx[a] - o[a]) / d[a];
			if (t1 > t2)
				std::swap(t1, t2);
			tmin = std::max(tmin, t1);
			tmax = std::min(tmax, t2);
			if (tmin > tmax)
				return;
		}
		if (!best || tmin < best->second)
			best = std::pair{e, tmin};
	});
	return best;
}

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

/// Matrice de rotation autour de Y (colonne-majeure).
math::FMatrix4 RotationY(float yaw) {
	math::FMatrix4 m = math::FMatrix4::Identity();
	m.m[0][0] = std::cos(yaw);
	m.m[0][2] = std::sin(yaw);
	m.m[2][0] = -std::sin(yaw);
	m.m[2][2] = std::cos(yaw);
	return m;
}

/// Rotation d'Euler (radians, X puis Y puis Z — convention de `voxel::RotateEulerXYZ`).
math::FMatrix4 RotationXYZ(const math::FVector3 &r) {
	const float cx = std::cos(r.x), sx = std::sin(r.x);
	const float cy = std::cos(r.y), sy = std::sin(r.y);
	const float cz = std::cos(r.z), sz = std::sin(r.z);
	math::FMatrix4 m = math::FMatrix4::Identity();
	// Rz · Ry · Rx (colonne-majeure ; Rx appliquée en premier).
	m.m[0][0] = cy * cz;
	m.m[0][1] = cy * sz;
	m.m[0][2] = -sy;
	m.m[1][0] = sx * sy * cz - cx * sz;
	m.m[1][1] = sx * sy * sz + cx * cz;
	m.m[1][2] = sx * cy;
	m.m[2][0] = cx * sy * cz + sx * sz;
	m.m[2][1] = cx * sy * sz - sx * cz;
	m.m[2][2] = cx * cy;
	return m;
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
} // namespace

const char *WeatherId(WeatherKind w) noexcept {
	switch (w) {
	case WeatherKind::Clear: return "clear";
	case WeatherKind::Rain: return "rain";
	case WeatherKind::Snow: return "snow";
	default: return "clear";
	}
}

std::optional<WeatherKind> ParseWeather(std::string_view id) noexcept {
	if (id == "clear" || id == "soleil" || id == "sunny" || id == "beau")
		return WeatherKind::Clear;
	if (id == "rain" || id == "pluie" || id == "rainy")
		return WeatherKind::Rain;
	if (id == "snow" || id == "neige" || id == "snowy")
		return WeatherKind::Snow;
	return std::nullopt;
}

Game::Game(Content &content, Settings &settings, const PluginSettingsStore &pluginSettings, jobs::ThreadPool &pool, voxel::Renderer *renderer,
		   ui::Context &ui)
	: m_content(content), m_settings(settings), m_pluginSettings(pluginSettings), m_pool(pool), m_renderer(renderer), m_ui(ui) {
	m_ecs.SetPool(pool);
}

Game::~Game() {
	if (m_world && m_options.persistent)
		Save();
	m_pluginHost.reset();
	m_world.reset();
	if (m_renderer)
		m_renderer->Clear();
}

bool Game::Open(const fs::path &worldDir, const WorldSettings &world, GameOptions options) {
	m_options = options;
	m_worldSettings = world;
	m_worldDir = worldDir;
	if (!OpenDimension(world.dimension.empty() || !FindDimension(world.dimension) ? MainDimension() : world.dimension))
		return false;
	// Inventaire : barre d'outils (9) + 3 rangées ; départ avec les blocs courants.
	m_slots.assign(kInventorySlots, ItemStack{});
	for (size_t i = 0; i < m_content.hotbarCandidates.size() && i < kHotbarSlots; ++i)
		m_slots[i] = ItemStack{ItemId(m_content.hotbarCandidates[i]), world.gameMode == 1 ? 1 : 32};
	// Systèmes ECS, dans l'ordre d'exécution de chaque image.
	m_schedule.Add("world.streaming", [this](ecs::World &, float dt) {
		if (m_cameraOverride) // caméra libre de l'éditeur : le monde se charge autour d'elle
			m_world->Update(m_cameraOverride->position, dt);
		else
			m_world->Update(FocusPoints(), dt);
	});
	m_schedule.Add("entities.simulate", [this](ecs::World &, float dt) {
		if (!Remote()) // client d'un serveur : les créatures sont simulées là-bas
			m_world->SimulateEntities(FocusPoints(), dt);
	});
	m_schedule.Add("entities.assemblies", [this](ecs::World &, float dt) { UpdateAssemblies(dt); });
	m_schedule.Add("blocks.swing", [this](ecs::World &, float dt) { UpdateSwingingBlocks(dt); });
	// Joints (attaches, charnières, glissières, poulies, cordes) après l'intégration physique.
	m_schedule.Add("mechanics.joints", [this](ecs::World &ecs, float dt) { m_mechanics = voxel::SolveJoints(ecs, dt); });
	m_schedule.Add("entities.grid", [this](ecs::World &, float) { m_world->UpdateEntityGrid(); });

	m_playerMode = std::clamp(world.gameMode, 0, 1);
	DeclareCommands(m_permissions);
	m_permissions.cheats = world.cheats;
	m_permissions.Load(m_worldDir / "permissions.json");
	if (!m_options.headless)
		CreatePlayer();
	LoadVitals();
	m_creaturePlans.clear();
	m_featureRevision = UINT64_MAX;
	// Inventaire et réglages de l'avatar sauvegardés avec le monde.
	{
		const std::string saved = m_world->Storage().GetMeta("inventory");
		for (const auto &entry : String(saved).Split(';')) {
			const auto kv = String(entry).Split('=');
			if (kv.size() != 2)
				continue;
			const auto item = String(kv[1]).Split('*');
			const ItemId id = m_content.FindItem(item[0]);
			const ItemStack st{id, id && item.size() > 1 ? std::max(1, std::atoi(item[1].c_str())) : 0};
			const std::string &slot = kv[0];
			if (slot.starts_with('a') && slot.size() == 2 && slot[1] >= '0' && slot[1] < '4')
				m_armor[size_t(slot[1] - '0')] = st;
			else if (slot == "o")
				m_offhand = st;
			else if (const int i = std::atoi(slot.c_str()); i >= 0 && size_t(i) < m_slots.size() && !slot.empty() && std::isdigit(slot[0]))
				m_slots[size_t(i)] = st;
		}
		const auto avatar = String(m_world->Storage().GetMeta("avatar")).Split(',');
		if (!avatar.empty())
			if (auto style = voxel::ParseSwimStyle(avatar[0]))
				m_swimStyle = *style;
		if (avatar.size() > 1)
			m_cameraMode = CameraMode(std::clamp(std::atoi(avatar[1].c_str()), 0, int(CameraMode::Count) - 1));
	}
	// Avatar du joueur (skin + objets tenus + armure) : maillage posé à chaque image.
	if (!m_options.headless)
		RefreshAvatarTexture();
	m_timeOfDay = std::strtof(m_world->Storage().GetMeta("time", std::to_string(world.startTime)).c_str(), nullptr);
	m_weather = ParseWeather(m_world->Storage().GetMeta("weather", "clear")).value_or(WeatherKind::Clear);
	m_weatherTimer = std::max(5.f, std::strtof(m_world->Storage().GetMeta("weatherTimer", "120").c_str(), nullptr));
	m_weatherIntensity = m_weather == WeatherKind::Clear ? 0.f : 1.f;
	SyncSeason(std::strtof(m_world->Storage().GetMeta("season", "0.4").c_str(), nullptr), std::strtof(m_world->Storage().GetMeta("snowPack", "0").c_str(), nullptr));
	if (m_options.cinematic) {
		m_flying = true;
		m_pitch = -0.32f;
	}
	if (!CanFly())
		m_flying = false;
	m_worldSettings.lastPlayed = NowText();
	if (m_options.persistent && !m_options.headless)
		m_worldSettings.Save(worldDir);
	if (m_options.plugins) {
		m_pluginHost = std::make_unique<PluginHost>(*this, m_pluginSettings);
		m_pluginHost->LoadPlugins(m_content.plugins);
		SetupScriptGenerator(m_world->Storage().GetMeta("player").empty());
		Say(i18n::Msg("game.world.opened", m_worldSettings.name, m_world->Config().seed), m_ui.Style().accent);
	}
	return true;
}

void Game::SetWeather(WeatherKind kind, float seconds) {
	if (kind == WeatherKind::Count)
		kind = WeatherKind::Clear;
	if (seconds <= 0.f)
		seconds = kind == WeatherKind::Clear ? std::max(30.f, float(m_content.features.Number("vanilla:weather", "interval", 240)) * 0.6f)
											 : std::max(15.f, float(m_content.features.Number("vanilla:weather", "duration", 120)));
	const bool changed = kind != m_weather;
	m_weather = kind;
	m_weatherTimer = seconds;
	++m_weatherRevision;
	if (changed && m_world) {
		if (m_players.empty())
			Emit("weather_changed", Value(Map{{"weather", Value(WeatherId(kind))}, {"duration", Value(double(seconds))}}));
		Log(i18n::Msg("game.weather.changed", i18n::Msg(std::format("game.weather.{}", WeatherId(kind))), int(seconds)));
	}
}

void Game::UpdateWeather(float dt) {
	if (!m_world)
		return;
	if (!FeatureOn("vanilla:weather", true)) {
		if (m_weather != WeatherKind::Clear || m_weatherIntensity > 0.01f) {
			m_weather = WeatherKind::Clear;
			m_weatherTimer = 60.f;
			++m_weatherRevision;
			if (m_players.empty())
				Emit("weather_changed", Value(Map{{"weather", Value("clear")}, {"duration", Value(0.0)}}));
		}
		return;
	}
	if (m_dimension.id != MainDimension()) { // les autres dimensions ont leur propre ambiance
		if (m_weather != WeatherKind::Clear) {
			m_weather = WeatherKind::Clear;
			++m_weatherRevision;
		}
		return;
	}
	m_weatherTimer -= dt;
	if (m_weatherTimer > 0.f)
		return;
	// Choix automatique d'après la saison et le climat : neige l'hiver (et dès l'automne au froid), pluie le
	// reste de l'année, presque rien dans les déserts.
	const math::FVector3 focus = m_ecs.Get<voxel::Transform>(m_player) ? m_ecs.Get<voxel::Transform>(m_player)->position : m_camera.position;
	const voxel::ColumnSample climate = m_world->Terrain().Sample(math::FastFloor(focus.x), math::FastFloor(focus.z));
	const bool seasons = SeasonsOn();
	const float chill = seasons ? SeasonChill(m_season) : -0.2f;
	const bool hot = climate.temperature > 0.35f, dry = hot && climate.humidity < -0.05f;
	const bool cold = !hot && chill - climate.temperature * 0.8f > 0.32f;
	const uint64_t seed = m_world->Config().seed ^ (uint64_t(m_tickCount) * 0x9E3779B97F4A7C15ull);
	const float r = math::Hash01(int32_t(seed), int32_t(seed >> 32), 0, 0x51A7u);
	static constexpr float kRain[4] = {1.15f, 0.6f, 1.35f, 0.9f}; // printemps et automne pluvieux, été sec
	const float rainChance = std::clamp(float(m_content.features.Number("vanilla:weather", "rainChance", 0.45)), 0.f, 1.f) * (seasons ? kRain[Season()] : 1.f) * (dry ? 0.1f : 1.f);
	const float snowChance = std::clamp(float(m_content.features.Number("vanilla:weather", "snowChance", 0.55)), 0.f, 1.f);
	WeatherKind next = WeatherKind::Clear;
	if (r < (cold ? snowChance : rainChance))
		next = cold ? WeatherKind::Snow : WeatherKind::Rain;
	const float base = next == WeatherKind::Clear ? std::max(30.f, float(m_content.features.Number("vanilla:weather", "interval", 240)) * 0.6f)
												  : std::max(15.f, float(m_content.features.Number("vanilla:weather", "duration", 120)));
	const float duration = base * (0.75f + 0.5f * math::Hash01(int32_t(seed >> 17), 7, 3, 0xBEEFu));
	SetWeather(next, duration);
}

void Game::ApplySettings() {
	if (!m_world)
		return;
	voxel::WorldConfig &c = m_world->Config();
	if (m_options.preview) { // aperçu du menu : un petit volume autour de la surface, rien de plus
		c.viewDistance = 5;
		c.verticalDistance = 2;
		c.simulationDistance = 1;
		c.entityQueryRadius = 0;
	} else {
		c.viewDistance = std::clamp(m_settings.viewDistance, 2, 32);
		c.verticalDistance = std::clamp(m_settings.verticalDistance, 1, 8);
		c.simulationDistance = std::clamp(m_settings.simulationDistance, 1, 16);
		c.entityQueryRadius = std::clamp(m_settings.entityQueryRadius, 0, 8);
	}
	if (m_options.maxViewDistance > 0) { // le serveur n'envoie pas plus loin
		c.viewDistance = std::min(c.viewDistance, m_options.maxViewDistance);
		c.verticalDistance = std::min(c.verticalDistance, 3);
	}
	c.maxPendingLoads = std::clamp(m_settings.maxPendingLoads, 4, 256);
	c.maxPendingMeshes = std::clamp(m_settings.maxPendingMeshes, 2, 128);
	if (m_renderer)
		m_renderer->SetUploadBudget(size_t(std::clamp(m_settings.uploadBudgetMB, 1, 256)) << 20);
	m_camera.fovY = m_settings.fov * math::DEG2RAD;
	m_camera.zFar = float(c.viewDistance + 2) * voxel::kChunkSize * 1.5f;
}

void Game::CreatePlayer() {
	math::FVector3 pos{0.5f, 0, 0.5f};
	const std::string saved = m_world->Storage().GetMeta("player");
	bool restored = false;
	if (!saved.empty()) {
		const auto parts = String(saved).Split(',');
		if (parts.size() >= 5) {
			pos = {std::strtof(parts[0].c_str(), nullptr), std::strtof(parts[1].c_str(), nullptr), std::strtof(parts[2].c_str(), nullptr)};
			m_yaw = std::strtof(parts[3].c_str(), nullptr);
			m_pitch = std::strtof(parts[4].c_str(), nullptr);
			m_flying = parts.size() < 6 || parts[5] == "1";
			restored = true;
		}
	}
	if (!restored)
		pos.y = float(m_world->Terrain().SurfaceHeight(0, 0)) + 2.5f;
	m_player = m_ecs.Spawn(voxel::Transform{pos, m_yaw}, voxel::Velocity{}, voxel::Body{{0.3f, 0.9f, 0.3f}}, voxel::Health{20, 20},
						   voxel::Kind{"vanilla:player"}, voxel::Skin{m_settings.playerSkin}, voxel::Transient{}, voxel::GridCell{});
	if (auto *b = m_ecs.Get<voxel::Body>(m_player))
		b->stepHeight = 1.02f;
}

/// Point de départ fixé par /setworldspawn.
void Game::LoadWorldSpawn() {
	const auto p = String(m_world->Storage().GetMeta("worldspawn")).Split(',');
	if (p.size() == 3)
		m_generatorSpawn = math::FVector3{std::strtof(p[0].c_str(), nullptr), std::strtof(p[1].c_str(), nullptr), std::strtof(p[2].c_str(), nullptr)};
}

void Game::SetupScriptGenerator(bool newPlayer) {
	const std::string &id = m_world->Terrain().Settings().script;
	m_generatorSpawn.reset();
	LoadWorldSpawn();
	if (id.empty() || !m_pluginHost) {
		m_world->SetGenerationHook({});
		return;
	}
	if (!m_pluginHost->HasGenerator(id)) {
		m_world->SetGenerationHook({});
		Log(i18n::Msg("game.generator.missing", id));
		return;
	}
	const uint64_t seed = m_world->Config().seed;
	m_world->SetGenerationHook([this, id, seed](const voxel::IVec3 &coord, std::span<voxel::BlockId> voxels) {
		if (m_pluginHost)
			(void)m_pluginHost->RunGenerator(id, coord, voxels, seed);
	});
	m_generatorSpawn = m_pluginHost->GeneratorSpawn(id, seed);
	LoadWorldSpawn();
	if (newPlayer && m_generatorSpawn)
		Teleport(*m_generatorSpawn);
}

void Game::SetPlayerSkin(std::string_view id) {
	if (m_player)
		m_ecs.Add(m_player, voxel::Skin{std::string(id)});
	UploadPlayerSkin();
}

void Game::UploadPlayerSkin() {
	m_avatarTextureKey.clear(); // force la reconstruction de la texture de l'avatar
	RefreshAvatarTexture();
}

void Game::ReloadPlugins() {
	if (!m_options.plugins)
		return;
	DIAG_ZONE("Game::ReloadPlugins");
	m_boards.clear();
	m_gauges.clear();
	for (const auto &[to, json] : m_sentPanels)
		if (m_options.sink)
			m_options.sink->OpenUi(ecs::Entity::FromBits(std::get<0>(to)), std::get<1>(to), Value(Map{{"id", Value(std::get<2>(to))}}));
	m_sentPanels.clear();
	m_pluginHost = std::make_unique<PluginHost>(*this, m_pluginSettings);
	m_pluginHost->LoadPlugins(m_content.plugins);
	SetupScriptGenerator(false);
	Log(i18n::Msg("game.scripts.reloaded"));
}

void Game::ApplyWorldSettings(const WorldSettings &w) {
	const bool modeChanged = w.gameMode != m_worldSettings.gameMode;
	m_worldSettings.name = w.name;
	m_worldSettings.description = w.description;
	m_worldSettings.gameMode = w.gameMode;
	m_worldSettings.cheats = w.cheats;
	m_worldSettings.difficulty = w.difficulty;
	m_worldSettings.dayCycle = w.dayCycle;
	m_worldSettings.dayLengthMinutes = w.dayLengthMinutes;
	m_permissions.cheats = w.cheats;
	if (modeChanged)
		m_playerMode = std::clamp(w.gameMode, 0, 1);
	if (modeChanged || !CanFly())
		m_flying = CanFly() && w.gameMode == 1;
}

void Game::Teleport(const math::FVector3 &p) {
	if (auto *t = m_ecs.Get<voxel::Transform>(m_player)) {
		t->position = p;
		m_ecs.Get<voxel::Velocity>(m_player)->value = {};
	}
}

voxel::BlockId Game::SelectedBlock() const noexcept {
	const ItemStack &s = Held(true);
	return !s.Empty() && IsBlockItem(s.id) ? voxel::BlockId(s.id) : voxel::kAir;
}

void Game::Say(std::string text, sdl3::Color c) {
	if (m_options.sink) { // serveur : au joueur concerné, sinon à tous
		m_options.sink->Say(m_player, text, c);
		if (!m_player)
			Log(std::move(text));
		return;
	}
	m_ui.Notify(i18n::Localize(text), c);
	Log(std::move(text));
}

void Game::Tell(ecs::Entity to, std::string text, sdl3::Color c) {
	if (m_options.sink)
		m_options.sink->Say(to, text, c);
	else if (!to || to == m_player)
		Say(std::move(text), c);
}

void Game::Notify(std::string text, sdl3::Color c) {
	if (m_options.sink)
		m_options.sink->Say(m_player, text, c);
	else
		m_ui.Notify(i18n::Localize(text), c);
}

void Game::Log(std::string text) {
	core::log::Info("{}", i18n::Localize(text));
	m_console.push_back(std::move(text));
	while (m_console.size() > 2000)
		m_console.pop_front();
	++m_consoleRevision;
}

void Game::ClearConsole() noexcept {
	m_console.clear();
	++m_consoleRevision;
}

bool Game::Emit(std::string_view type, const Value &payload, std::string_view plugin) {
	DIAG_ZONE("Game::Emit");
	voxel::ChunkKey chunk = 0;
	if (const auto *t = m_ecs.Get<voxel::Transform>(m_player))
		chunk = voxel::ChunkKeyOfPosition(t->position);
	if (Remote())
		return false; // les plugins tournent sur le serveur
	m_world->Storage().LogEvent(m_tickCount, chunk, type, plugin, payload.ToString());
	return m_pluginHost && m_pluginHost->Emit(type, payload);
}

std::string Game::ExecuteConsole(const std::string &line) {
	if (Remote()) { // le serveur répond
		Log("> " + HidePassword(line));
		m_options.link->Command(line);
		return {};
	}
	Log("> " + HidePassword(line));
	std::string out = m_pluginHost ? m_pluginHost->RunConsole(line) : "";
	if (!out.empty())
		Log(out);
	return out;
}

size_t Game::SpawnCrowd(std::string_view kind, size_t count, float radius) {
	const auto *t = m_ecs.Get<voxel::Transform>(m_player);
	if (!t)
		return 0;
	// Plafond d'entités vivantes autour du joueur (réglage « maxEntities »).
	if (m_settings.maxEntities > 0) {
		const size_t total = m_ecs.EntityCount();
		const size_t room = total >= size_t(m_settings.maxEntities) ? 0 : size_t(m_settings.maxEntities) - total;
		count = std::min(count, room);
	}
	math::Rng rng(static_cast<uint64_t>(m_tickCount) * 7919u + count);
	size_t spawned = 0;
	for (size_t i = 0; i < count; ++i) {
		const float a = rng.NextFloat() * math::TAU, d = std::sqrt(rng.NextFloat()) * radius;
		const int x = math::FastFloor(t->position.x + std::cos(a) * d), z = math::FastFloor(t->position.z + std::sin(a) * d);
		const math::FVector3 at{float(x) + 0.5f, float(m_world->SurfaceHeight(x, z)) + 1.05f, float(z) + 0.5f};
		const ecs::Entity e = SpawnCreature(kind, at);
		if (auto *et = m_ecs.Get<voxel::Transform>(e))
			et->yaw = std::atan2(t->position.x - at.x, -(t->position.z - at.z)); // face au joueur
		++spawned;
	}
	return spawned;
}

// ── Mise à jour ───────────────────────────────────────────────────────────
void Game::Update(const PlayerInput &in, float dt) {
	DIAG_ZONE("Game::Update");
	dt = std::min(dt, 0.25f); // long chargement : le monde ralentit plutôt que de sauter (cinq pas fixes au plus par image)
	core::Stopwatch sw;
	if (m_reloadPending) {
		m_reloadPending = false;
		ReloadPlugins();
	}
	if (m_travel)
		DoTravel(*std::exchange(m_travel, std::nullopt));
	if (m_content.features.Revision() != m_featureRevision)
		ApplyEngineFeatures();
	m_input = Dead() || ModalOpen() || m_frozen ? PlayerInput{} : in;
	// Mort (ou immobilisé par un administrateur) : plus de commandes.
	if (!m_options.headless) {
		PlayerInput none{};
		if (m_frozen && !Dead()) {
			none.lookDX = in.lookDX;
			none.lookDY = in.lookDY;
		}
		const bool stopped = Dead() || m_frozen;
		UpdatePlayer(stopped ? none : in, dt);
		Interact(stopped ? none : in, dt);
	}
	if (m_options.headless)
		m_entityAnimTime += dt; // horloge des coups (sinon avancée avec l'avatar)
	if (Remote())
		UpdatePuppets(dt);
	UpdateAmbients(dt);
	UpdateGroundCover();
	UpdateFallingLeaves(dt);
	std::erase_if(m_corpseAnims, [&](const CorpseAnim &c) { return m_entityAnimTime - c.start > 2.5f; });
	m_weatherIntensity += ((m_weather == WeatherKind::Clear ? 0.f : 1.f) - m_weatherIntensity) * std::min(1.f, dt * 1.4f);
	// Pause (Studio) : aucun tick sauf les pas demandés ; le streaming continue.
	const bool stepping = m_paused && m_stepRequests > 0;
	float simDt = dt;
	if (m_paused) {
		m_tickAccumulator = 0;
		simDt = stepping ? 1.f / kTickRate : 0.f;
		if (stepping) {
			FixedTick(1.f / kTickRate);
			--m_stepRequests;
		}
	} else {
		m_stepRequests = 0;
		m_tickAccumulator += dt;
		int ticks = 0;
		while (m_tickAccumulator >= 1.f / kTickRate && ticks < 5) {
			FixedTick(1.f / kTickRate);
			m_tickAccumulator -= 1.f / kTickRate;
			++ticks;
		}
	}
	m_schedule.SetEnabled("entities.simulate", (!m_paused || stepping) && FeatureOn("vanilla:creature_physics"));
	m_schedule.SetEnabled("mechanics.joints", !m_paused || stepping);
	if (m_content.blocks.Count() != m_content.syncedBlocks) { // blocs créés par un plugin
		if (m_content.SyncNewBlocks())
			if (m_renderer)
				m_content.UploadTextures(*m_renderer);
		m_world->SetMeshContext(m_content.meshContext);
	}
	m_schedule.Run(m_ecs, simDt);
	TurnEntities(simDt);
	UpdateVehicles(simDt);
	if (!m_options.headless)
		FollowVehicle();
	m_particles.Update(simDt, [this](int x, int y, int z) { return m_content.blocks.IsSolid(m_world->GetBlock(x, y, z)); });
	PumpMeshes();
	if (!m_worldLoadEmitted && m_world->Stats().pendingLoads == 0 && m_world->LoadedChunkCount() > 0) {
		m_worldLoadEmitted = true;
		if (!m_arrivedFrom.empty()) {
			const std::string from = std::exchange(m_arrivedFrom, {});
			Emit("dimension_changed", Value(Map{{"player", Value(double(m_player.Bits()))}, {"to", Value(m_dimension.id)},
																{"from", Value(from)}}));
			return;
		}
		if (!m_options.headless)
			Emit("player_join", Value(Map{{"player", Value(double(m_player.Bits()))}}));
		Emit("world_load", Value());
	}
	m_lastUpdateMs = sw.Millis();
}

void Game::FixedTick(float dt) {
	DIAG_ZONE("Game::FixedTick");
	++m_tickCount;
	if (m_dimension.fixedTime) {
		m_timeOfDay = *m_dimension.fixedTime;
	} else if (m_worldSettings.dayCycle) {
		m_timeOfDay += dt / (float(std::max(1, m_worldSettings.dayLengthMinutes)) * 60.f);
		m_timeOfDay -= std::floor(m_timeOfDay);
	}
	UpdateSeasons(dt);
	if (Remote()) // le serveur fait vivre le monde ; ici, seulement l'heure entre deux messages
		return;
	UpdateWeather(dt);
	// Survie : seulement le décompte des effets et la mort — la faim, l'air, la régénération
	// et les dégâts de l'environnement sont des règles des plugins (vanilla/src/survival.cpp).
	UpdateVitals(dt);
	if (!m_players.empty())
		for (const ecs::Entity e : PlayerEntities())
			WithPlayer(e, [&] { UpdateVitals(dt); });
	if (m_pluginHost && (m_worldLoadEmitted || m_options.headless)) {
		m_pluginHost->Tick(dt);
		TickCreatures(dt);
		RandomBlockTicks();
		RunScheduledTicks();
	}
	if (m_tickCount % (static_cast<int64_t>(kTickRate) * 60) == 0)
		m_world->Storage().TrimEvents(50'000);
}

void Game::UpdatePlayer(const PlayerInput &in, float dt) {
	DIAG_ZONE("Game::UpdatePlayer");
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	auto *v = m_ecs.Get<voxel::Velocity>(m_player);
	auto *b = m_ecs.Get<voxel::Body>(m_player);
	if (!t || !v || !b)
		return;
	const float sens = m_settings.sensitivity / 1000.f;
	// Tête en bas, l'image est retournée : souris et pas de côté suivent ce que voit le joueur.
	const float turned = m_flip > 0.5f ? -1.f : 1.f;
	m_yaw += in.lookDX * sens * turned;
	m_pitch = std::clamp(m_pitch - in.lookDY * sens * turned * (m_settings.invertY ? -1.f : 1.f), -1.55f, 1.55f);
	if (m_options.cinematic)
		m_yaw += dt * 0.035f; // panoramique lent derrière les menus
	t->yaw = m_yaw;
	if (in.cycleSwimStyle) {
		m_swimStyle = voxel::SwimStyle((uint8_t(m_swimStyle) + 1) % uint8_t(voxel::SwimStyle::Count));
		Say(i18n::Fmt("hud.state.swim_short", std::string_view(ui::Tr(m_swimStyle == voxel::SwimStyle::Breaststroke ? "hud.swim.breaststroke" : m_swimStyle == voxel::SwimStyle::Backstroke ? "hud.swim.backstroke" : "hud.swim.crawl"))));
	}
	if (in.cycleCamera)
		m_cameraMode = CameraMode((uint8_t(m_cameraMode) + 1) % uint8_t(CameraMode::Count));
	if (in.gesture > 0 && in.gesture < int(voxel::AvatarGesture::Count))
		PlayGesture(voxel::AvatarGesture(in.gesture));
	if (in.swapHands)
		std::swap(m_slots[size_t(m_hotbarIndex) % kHotbarSlots], m_offhand);

	const math::FVector3 forward{std::sin(m_yaw), 0, -std::cos(m_yaw)};
	const math::FVector3 right{std::cos(m_yaw), 0, std::sin(m_yaw)};
	math::FVector3 wish = forward * in.moveZ + right * (in.moveX * turned);
	if (wish.LengthSq() > 1.f)
		wish = wish.Normalized();
	const bool loaded = m_world->IsLoaded(math::FastFloor(t->position.x), math::FastFloor(t->position.y - 1.f), math::FastFloor(t->position.z));
	auto liquidAt = [&](const math::FVector3 &p) {
		const int x = math::FastFloor(p.x), y = math::FastFloor(p.y), z = math::FastFloor(p.z);
		return m_world->IsLoaded(x, y, z) && m_content.blocks.Get(m_world->GetBlock(x, y, z)).IsLiquid();
	};
	const bool seated = m_seat || m_bed || m_riding;
	const bool swimming = !m_flying && !seated && liquidAt(t->position);

	if (seated) {
		// Assis / couché : immobile ; sauter ou s'accroupir pour se relever.
		v->value = {};
		b->gravity = 0.f;
		b->stepHeight = 0.f;
		m_climbing = false;
		if (m_riding) { // les autres touches conduisent ; sur un serveur, c'est lui qui fait descendre
			if (in.crouch && !Remote())
				Dismount();
		} else if (in.jump || in.crouch || in.moveZ != 0.f || in.moveX != 0.f)
			StandUp();
		m_crouchLock = false;
	} else if (m_flying) {
		(void)SetCrouch(false);
		const float speed = (in.sprint ? m_settings.sprintFlySpeed : m_settings.flySpeed) * m_speedScale;
		v->value = wish * speed;
		v->value.y = (in.jump ? speed : 0.f) - (in.descend ? speed : 0.f);
		b->gravity = 0.f;
		b->stepHeight = 0.f;
		b->jumpSpeed = 0.f;
		m_climbing = false;
	} else if (swimming) {
		(void)SetCrouch(false);
		b->stepHeight = 2.6f; // remonte sur la berge (même 1 bloc au-dessus de l'eau) sans sauter
		b->jumpSpeed = 0.f;
		m_climbing = false;
		UpdateSwimming(in, dt, v->value, *b);
		// Ambiance de nage (éclaboussures) tant qu'on avance sous l'eau.
		m_swimSoundTimer -= dt;
		if (m_swimSoundTimer <= 0.f && m_horizontalSpeed > 0.5f) {
			m_swimSoundTimer = 1.1f;
			PlaySound(m_content.SoundFor("swim"), m_camera.position, 0.4f);
		}
	} else {
		(void)SetCrouch(in.crouch || m_crouchLock);
		b->stepHeight = 1.02f; // gravit une marche d'un bloc sans sauter
		b->jumpSpeed = 0.f;
		const bool pushing = std::fabs(wish.x) + std::fabs(wish.z) > 0.01f;
		// Escalade : en poussant vers un mur de 2 à 3 blocs avec Saut, on grimpe jusqu'au sommet.
		if (m_climbing && (!pushing || !in.jump))
			m_climbing = false;
		auto tryStartClimb = [&]() -> bool {
			if (m_playerGravity <= 0.f || !pushing || !in.jump)
				return false;
			const float feet = t->position.y - b->halfExtents.y;
			const math::FVector3 dir = wish.Normalized();
			const math::FVector3 origin{t->position.x, feet + 0.35f, t->position.z};
			const auto hit = m_world->Raycast(origin, dir, 0.95f);
			if (!hit || !m_content.blocks.IsSolid(hit->id))
				return false;
			const float top = float(hit->block.y + 1), rise = top - feet;
			if (rise <= 1.05f || rise > 3.05f)
				return false;
			const math::FVector3 ahead = t->position + dir * 0.62f;
			const math::FVector3 dest{ahead.x, top + b->halfExtents.y + 0.05f, ahead.z};
			if (m_world->BoxIntersectsSolid({dest - b->halfExtents, dest + b->halfExtents}))
				return false;
			m_climbing = true;
			m_climbDir = dir;
			m_climbTop = top;
			m_climbTime = 0.f;
			return true;
		};
		if (!m_climbing)
			(void)tryStartClimb();
		if (m_climbing) {
			m_climbTime += dt;
			b->gravity = m_playerGravity;
			b->stepHeight = 0.f;
			const float climbSpeed = 3.3f * std::max(0.5f, m_movement.speed);
			v->value = {m_climbDir.x * 1.25f, climbSpeed, m_climbDir.z * 1.25f};
			const float feet = t->position.y - b->halfExtents.y;
			if (feet >= m_climbTop - 0.08f) { // sommet atteint : on se hisse sur le rebord
				const math::FVector3 ahead = t->position + m_climbDir * 0.62f;
				const math::FVector3 dest{ahead.x, m_climbTop + b->halfExtents.y + 0.03f, ahead.z};
				if (!m_world->BoxIntersectsSolid({dest - b->halfExtents, dest + b->halfExtents}))
					t->position = dest;
				else
					t->position.y = m_climbTop + b->halfExtents.y + 0.03f;
				v->value = {m_climbDir.x * 2.2f, 0.f, m_climbDir.z * 2.2f};
				m_climbing = false;
			}
		} else {
			// Bloc sous les pieds : glace (glisse, freine moins) et multiplicateur de vitesse.
			float slip = 0.f, speedFactor = 1.f;
			const int fx = math::FastFloor(t->position.x), fy = math::FastFloor(t->position.y - b->halfExtents.y - 0.12f), fz = math::FastFloor(t->position.z);
			if (b->onGround && m_world->IsLoaded(fx, fy, fz)) {
				const voxel::BlockDef &under = m_content.blocks.Get(m_world->GetBlock(fx, fy, fz));
				slip = under.surfaceSlipperiness;
				speedFactor = under.surfaceSpeed;
				// Neige : on s'enfonce, d'autant plus lentement qu'elle est épaisse.
				if (const voxel::BlockDef &in2 = m_content.blocks.Get(m_world->GetBlock(fx, fy + 1, fz)); in2.season == voxel::BlockDef::SeasonLook::Snow)
					speedFactor *= 1.f - 0.45f * float(in2.thickness) / 16.f;
			}
			const float speed = (m_crouching ? 1.6f : (in.sprint ? 7.f : 4.3f)) * m_movement.speed * m_speedScale * speedFactor;
			// Sur la glace on garde son élan (freinage très faible) mais l'accélération reste contrôlée.
			const float accel = b->onGround ? (pushing ? math::Lerp(12.f, 3.2f, slip) : math::Lerp(12.f, 0.8f, slip)) : 3.f;
			v->value.x += (wish.x * speed - v->value.x) * std::min(1.f, accel * dt);
			v->value.z += (wish.z * speed - v->value.z) * std::min(1.f, accel * dt);
			// Gravité : effets × dimension × sens (−1 : le joueur marche au plafond).
			v->value.y = std::clamp(v->value.y - 28.f * m_movement.gravity * m_dimension.gravity * m_playerGravity * dt, -60.f, 60.f);
			// Saut : 2 blocs debout (≈ 2,24), 1 bloc accroupi. v = sqrt(2·g·h) pour g = 28.
			if (in.jump && b->onGround)
				v->value.y = (m_crouching ? 8.1f : 11.2f) * m_movement.jump * (m_playerGravity < 0.f ? -1.f : 1.f);
			b->gravity = m_playerGravity;
			// Accroupi : on ne tombe pas du bord d'un bloc.
			if (m_crouching && b->onGround && m_playerGravity > 0.f) {
				auto supported = [&](float px, float pz) {
					const float feet = t->position.y - b->halfExtents.y - 0.08f;
					for (const float ox : {-b->halfExtents.x + 0.02f, b->halfExtents.x - 0.02f})
						for (const float oz : {-b->halfExtents.z + 0.02f, b->halfExtents.z - 0.02f}) {
							const int x = math::FastFloor(px + ox), y = math::FastFloor(feet), z = math::FastFloor(pz + oz);
							if (m_content.blocks.IsSolid(m_world->GetBlock(x, y, z)))
								return true;
						}
					return false;
				};
				if (!supported(t->position.x + v->value.x * dt, t->position.z))
					v->value.x = 0;
				if (!supported(t->position.x, t->position.z + v->value.z * dt))
					v->value.z = 0;
			}
		}
	}
	if (Visitor())
		b->collide = false;
	else if (!b->collide)
		b->collide = true;
	if (!seated && (loaded || m_flying))
		m_world->MoveBody(t->position, v->value, *b, dt);
	// Auto-accroupissement : la tête est dans un sous-bloc (porte, dalle) mais la position
	// accroupie est libre → on s'accroupit pour passer (sinon, on reste « piégé »).
	if (!m_crouching && !m_flying && !swimming && !seated && !m_climbing) {
		const float headY = t->position.y + b->halfExtents.y - 0.02f;
		if (m_world->PointInSolid({t->position.x, headY, t->position.z}) && !m_world->PointInSolid({t->position.x, t->position.y + 0.72f, t->position.z}))
			(void)SetCrouch(true);
	}
	m_horizontalSpeed = swimming ? v->value.Length() : std::sqrt(v->value.x * v->value.x + v->value.z * v->value.z);
	TrackLanding(swimming, seated);
	TouchBlocks(loaded);
	EndGroundTracking(swimming, seated);

	if (in.hotbarSelect >= 0)
		m_hotbarIndex = in.hotbarSelect % int(kHotbarSlots);
	if (in.hotbarDelta != 0)
		m_hotbarIndex = (m_hotbarIndex + in.hotbarDelta + int(kHotbarSlots) * 4) % int(kHotbarSlots);
	UpdateAvatar(in, dt);
}

/// Atterrissage : évènement pour les plugins (dégâts de chute : règle du plugin vanilla).
void Game::TrackLanding(bool swimming, bool seated) {
	const auto *t = m_ecs.Get<voxel::Transform>(m_player);
	const auto *b = m_ecs.Get<voxel::Body>(m_player);
	if (!t || !b)
		return;
	if (b->onGround && !m_wasOnGround && !m_flying && !swimming && !seated) {
		const float fall = m_playerGravity < 0.f ? 0.f : m_fallStartY - t->position.y;
		if (fall > 0.6f) {
			const int fx = math::FastFloor(t->position.x), fy = math::FastFloor(t->position.y - b->halfExtents.y - 0.1f), fz = math::FastFloor(t->position.z);
			const Value self(double(m_player.Bits()));
			Emit("player_landed", Value(Map{{"player", self}, {"actor", self},
															{"fall", Value(fall)},
															{"block", Value(m_content.blocks.Get(m_world->GetBlock(fx, fy, fz)).name)},
															{"x", Value(t->position.x)}, {"y", Value(t->position.y)}, {"z", Value(t->position.z)}}));
		}
	}
}

/// Contact : le bloc traversé et le bloc sous les pieds, quand ils changent ou à l'atterrissage.
void Game::TouchBlocks(bool loaded) {
	const auto *t = m_ecs.Get<voxel::Transform>(m_player);
	const auto *b = m_ecs.Get<voxel::Body>(m_player);
	if (!t || !b)
		return;
	if (loaded && !m_options.cinematic && (m_worldLoadEmitted || m_options.headless)) {
		const bool landed = b->onGround && !m_wasOnGround;
		const float feet = t->position.y - b->halfExtents.y;
		const math::IVec3 in0 = math::FloorToInt({t->position.x, feet + 0.1f, t->position.z}), under = math::FloorToInt({t->position.x, feet - 0.1f, t->position.z});
		const math::IVec3 cells[2] = {in0, under};
		for (size_t k = 0; k < 2; ++k) {
			const bool changed = cells[k] != m_touched[k];
			m_touched[k] = cells[k];
			if (!changed && !(landed && k == 1))
				continue;
			const voxel::BlockId id = m_world->GetBlock(cells[k].x, cells[k].y, cells[k].z);
			if (id == voxel::kAir || (k == 1 && !b->onGround))
				continue;
			const Value self(double(m_player.Bits()));
			Emit("entity_touch_block", Value(Map{{"e", self}, {"x", Value(cells[k].x)}, {"y", Value(cells[k].y)},
																 {"z", Value(cells[k].z)}, {"block", Value(m_content.blocks.Get(id).name)},
																 {"landed", Value(k == 1)}}));
		}
	}
}

/// Chute libre : départ mémorisé tant qu'on est au sol, dans l'eau ou en vol.
void Game::EndGroundTracking(bool swimming, bool seated) {
	const auto *t = m_ecs.Get<voxel::Transform>(m_player);
	const auto *b = m_ecs.Get<voxel::Body>(m_player);
	if (!t || !b)
		return;
	m_wasOnGround = b->onGround;
	if (b->onGround || swimming || m_flying || seated)
		m_fallStartY = t->position.y;
	if (m_playerGravity < 0.f)
		m_fallStartY = t->position.y; // tomber vers le haut ne compte pas comme une chute
	m_fallStartY = std::max(m_fallStartY, t->position.y);
}

void Game::UpdateSwimming(const PlayerInput &in, float dt, math::FVector3 &v, voxel::Body &b) {
	b.gravity = 0.f;
	const float cp = std::cos(m_pitch);
	const math::FVector3 look{std::sin(m_yaw) * cp, std::sin(m_pitch), -std::cos(m_yaw) * cp};
	const math::FVector3 right{std::cos(m_yaw), 0, std::sin(m_yaw)};
	math::FVector3 dir;
	if (m_swimStyle == voxel::SwimStyle::Backstroke) {
		// Dos crawlé : la tête mène la nage à l'horizontale, même si la caméra regarde le ciel.
		dir = math::FVector3{std::sin(m_yaw), 0.f, -std::cos(m_yaw)} * in.moveZ + right * in.moveX;
	} else {
		dir = look * in.moveZ + right * in.moveX;
	}
	if (dir.LengthSq() > 1.f)
		dir = dir.Normalized();
	float speed = 2.8f;
	switch (m_swimStyle) {
	case voxel::SwimStyle::Crawl: speed = 3.6f; break;
	case voxel::SwimStyle::Backstroke: speed = 2.9f; break;
	default: { // brasse : poussée au moment du coup de jambes (cycle de 1,4 s)
		const float c = m_animTime / 1.4f - std::floor(m_animTime / 1.4f);
		speed = 1.6f + 2.4f * std::max(0.f, std::sin((c - 0.6f) * 6.2832f * 1.5f));
		break;
	}
	}
	if (in.sprint)
		speed *= 1.3f;
	math::FVector3 target = dir * speed;
	const auto *t = m_ecs.Get<voxel::Transform>(m_player);
	const int hx = math::FastFloor(t->position.x), hz = math::FastFloor(t->position.z);
	const int eyeY = math::FastFloor(t->position.y + b.halfExtents.y * 0.55f);
	const bool headUnder = m_world->IsLoaded(hx, eyeY, hz) && m_content.blocks.Get(m_world->GetBlock(hx, eyeY, hz)).IsLiquid();
	if (in.jump) {
		if (!headUnder) { // tête déjà hors de l'eau : sortir d'un saut (facultatif, la berge se gravit seule)
			v.y = 6.5f;
			return;
		}
		target.y = 3.2f;
	} else if (in.crouch)
		target.y = -3.f;
	else if (std::fabs(in.moveZ) + std::fabs(in.moveX) < 0.01f || !headUnder)
		target.y = headUnder ? 1.4f : std::min(target.y, 0.f) - 0.15f; // flottaison : la tête reste hors de l'eau
	v += (target - v) * std::min(1.f, 3.5f * dt);
}

void Game::Interact(const PlayerInput &input, float dt) {
	DIAG_ZONE("Game::Interact");
	PlayerInput in = input;
	if (m_pendingClick) { // clic simulé (player.click)
		(m_pendingClick == 2 ? in.secondary : in.primary) = true;
		(m_pendingClick == 2 ? m_prevSecondary : m_prevPrimary) = false;
		m_pendingClick = 0;
	}
	const bool pressedL = in.primary && !m_prevPrimary, pressedR = in.secondary && !m_prevSecondary, pressedUse = in.use && !m_prevUse;
	m_prevPrimary = in.primary;
	m_prevSecondary = in.secondary;
	m_prevUse = in.use;
	if (!in.primary)
		m_leftCancelled = false;
	const float reach = Creative() ? 8.f : 5.f;
	const math::FVector3 eye = m_eye;
	const math::FVector3 dir = math::DirectionFromYawPitch(m_yaw, m_pitch);
	m_target = m_world->Raycast(eye, dir, reach);
	m_targetEntity = PickEntityRay(m_ecs, eye, dir, reach, m_player);
	if (m_targetEntity && m_riding && m_targetEntity->first == m_riding->vehicle)
		m_targetEntity.reset();
	if (m_targetEntity && m_target && m_target->distance < m_targetEntity->second)
		m_targetEntity.reset(); // un bloc cache l'entité
	// À bord : une commande du véhicule (volant, levier…) passe devant ce qu'il y a derrière elle.
	m_aimedControl = AimedControl(eye, dir);
	if (m_targetEntity || m_aimedControl)
		m_target.reset();
	if (m_aimedControl)
		m_targetEntity.reset();
	m_breakCooldown = std::max(0.f, m_breakCooldown - dt);
	if (Visitor() || (!Remote() && !AllowedAction("action.build"))) // regarde sans toucher
		if (Visitor() || !AllowedAction("action.interact")) {
			m_actionHint.clear();
			m_target.reset();
			m_targetEntity.reset();
			m_aimedControl.reset();
			StopMining();
			return;
		}

	// Indication sous le viseur : action du clic droit sur l'objet visé.
	m_actionHint.clear();
	if (m_aimedControl) {
		m_actionHint = ui::Tr(m_aimedControl->label);
	} else if (m_targetEntity) {
		m_actionHint = ui::Tr("hud.hint.creature");
	} else if (m_target) {
		const voxel::BlockDef &def = m_content.blocks.Get(m_target->id);
		if (!def.interact.toggle.empty())
			m_actionHint = def.HasTag("door") ? ui::Tr("hud.hint.door")
											 : (def.light > 0 || def.name.find("lamp") != std::string::npos ? ui::Tr("hud.hint.lamp")
																											: ui::Tr("hud.tooltip.toggle"));
		else if (def.interact.action == "sit")
			m_actionHint = ui::Tr("hud.tooltip.sit");
		else if (def.interact.action == "sleep")
			m_actionHint = ui::Tr("hud.hint.lie_down");
		else if (!def.interact.call.empty())
			m_actionHint = ui::Tr("hud.hint.use");
	}
	if (m_seat || m_bed)
		m_actionHint = m_bed ? ui::Tr("hud.hint.get_up") : ui::Tr("hud.hint.stand_up");
	else if (m_riding && !m_targetEntity && !m_target && !m_aimedControl)
		m_actionHint = ui::Tr("hud.hint.dismount");

	if (pressedL)
		m_swing = 0.f;
	// Clic du milieu : prélever le bloc visé dans la barre d'outils (avant le retour réseau :
	// le client modifie son inventaire local, synchronisé ensuite comme un rangement).
	if (in.pickBlock && !Visitor())
		(void)PickBlock();
	// Q / Ctrl+Q : jeter l'objet tenu (le serveur reçoit ToServer::DropItem par ClientLink).
	if ((in.drop || in.dropStack) && !Visitor())
		(void)DropHeld(in.dropStack);
	if (Remote())
		return; // le serveur applique les clics envoyés (game/remote.cpp)
	const bool build = AllowedAction("action.build"), use = AllowedAction("action.interact");
	if (m_aimedControl) { // l'un ou l'autre clic, ou E
		StopMining();
		if (use && (pressedL || pressedR || pressedUse)) {
			m_breakCooldown = 0.4f;
			ClickEntity(m_riding->vehicle, !pressedL, m_aimedControl->id);
		}
		return;
	}
	// ── Clic gauche : frapper une entité, fonction du plugin, ou casser le bloc ──
	if (pressedL && m_targetEntity) {
		ClickEntity(m_targetEntity->first, false);
		return;
	}
	if (in.primary && m_target) {
		if (pressedL)
			m_leftCancelled = use && ClickBlock(*m_target, false);
		if (m_leftCancelled || !build) {
			StopMining();
		} else if (Creative()) {
			if (m_breakCooldown <= 0.f) { // cadence de casse (évite un bloc par image)
				const voxel::BlockId old = BreakBlock(m_target->block);
				if (old != voxel::kAir && m_swing >= 1.f)
					m_swing = 0.f;
				m_breakCooldown = 0.12f;
			}
		} else {
			MineBlock(m_target->block, dt);
		}
		return;
	}
	StopMining();
	// ── Clic droit : interaction (porte, lampe, chaise, lit, bouton, entité), armure, pose ──
	const bool useKey = in.use && m_breakCooldown <= 0.f;
	if (pressedR && m_targetEntity && use) {
		ClickEntity(m_targetEntity->first, true);
		m_breakCooldown = 0.25f;
		return;
	}
	// Accroupi, le clic droit pose le bloc au lieu d'interagir (E interagit toujours).
	if (use && (pressedR || useKey) && m_target && (!m_crouching || useKey)) {
		if (ClickBlock(*m_target, true) || useKey) {
			m_breakCooldown = 0.25f;
			return;
		}
	}
	if (pressedR) {
		const ItemStack &held = Held(true);
		if (const ItemDef *item = m_content.Item(held.id); item && !item->armorSlot.empty()) {
			EquipArmor(held.id);
			return;
		}
		// Objet ordinaire (pas un bloc) : les plugins décident (manger, boire, lancer…).
		if (!held.Empty() && SelectedBlock() == voxel::kAir && UseItem(held.id)) {
			m_breakCooldown = 0.25f;
			return;
		}
	}
	if (build && in.secondary && m_target && m_breakCooldown <= 0.f && SelectedBlock() != voxel::kAir) {
		const math::IVec3 q = m_target->block + m_target->normal;
		const voxel::Body *body = m_ecs.Get<voxel::Body>(m_player);
		const voxel::Transform *t = m_ecs.Get<voxel::Transform>(m_player);
		const math::FAABB player{t->position - body->halfExtents, t->position + body->halfExtents};
		const math::FAABB cell{q.ToFloat(), q.ToFloat() + math::FVector3(1.f)};
		m_breakCooldown = 0.18f;
		if (m_content.blocks.IsSolid(SelectedBlock()) && player.Intersects(cell))
			return;
		const voxel::BlockId id = SelectedBlock();
		if (PlaceBlock(q, id)) {
			m_swing = 0.f;
			if (!Creative())
				Take(ItemId(id), 1);
		}
	}
}

Value Game::ClickPayload(bool right) const {
	Map m{{"button", Value(right ? "right" : "left")},
				  {"player", Value(double(m_player.Bits()))},
				  {"actor", Value(double(m_player.Bits()))},
				  {"sneaking", Value(m_crouching)}};
	const ItemStack &held = Held(true);
	m["held"] = held.Empty() ? Value() : Value(m_content.ItemName(held.id));
	return Value(std::move(m));
}

bool Game::ClickBlock(const voxel::RayHit &hit, bool right) {
	const voxel::BlockDef &def = m_content.blocks.Get(hit.id);
	const math::IVec3 root = RootOf(hit.block, hit.id);
	Value ev = ClickPayload(right);
	Map &m = *ev.AsMap();
	m["x"] = Value(hit.block.x);
	m["y"] = Value(hit.block.y);
	m["z"] = Value(hit.block.z);
	m["root_x"] = Value(root.x);
	m["root_y"] = Value(root.y);
	m["root_z"] = Value(root.z);
	m["nx"] = Value(hit.normal.x);
	m["ny"] = Value(hit.normal.y);
	m["nz"] = Value(hit.normal.z);
	m["block"] = Value(def.name);
	// Fonctions des plugins : évènement générique, puis gestionnaires ciblés et fonction du bloc.
	bool cancelled = Emit("block_click", ev);
	if (m_pluginHost) {
		std::vector<std::string> targets = {def.name, "block", "*"};
		for (const std::string &tag : def.tags)
			targets.push_back("#" + tag);
		cancelled = m_pluginHost->Interact(targets, ev, right ? std::string_view(def.interact.call) : std::string_view()) || cancelled;
	}
	if (!right)
		return cancelled;
	// Compatibilité : « block_use » (TNT, aiguillages…) ; `return false` = utilisation prise en charge.
	if (!cancelled)
		cancelled = Emit("block_use", ev);
	if (cancelled)
		return true;
	// Actions par défaut déclarées par le bloc.
	if (!def.interact.toggle.empty()) {
		(void)ToggleBlock(root);
		m_swing = 0.f;
		return true;
	}
	if (def.interact.action == "sit") {
		SitOn(hit.block);
		return true;
	}
	if (def.interact.action == "sleep") {
		SleepIn(hit.block);
		return true;
	}
	return !def.interact.Empty();
}

bool Game::ClickEntity(ecs::Entity e, bool right, std::string_view control) {
	const auto *kind = m_ecs.Get<voxel::Kind>(e);
	const auto *t = m_ecs.Get<voxel::Transform>(e);
	const std::string kindId = kind ? kind->id : std::string();
	Value ev = ClickPayload(right);
	Map &m = *ev.AsMap();
	const Value entity(double(e.Bits()));
	m["entity"] = entity;
	m["e"] = entity;
	m["kind"] = Value(kindId);
	if (!control.empty())
		m["control"] = Value(control);
	if (t) {
		m["x"] = Value(t->position.x);
		m["y"] = Value(t->position.y);
		m["z"] = Value(t->position.z);
	}
	m_swing = 0.f;
	bool cancelled = Emit("entity_click", ev);
	if (m_pluginHost) {
		const std::string targets[] = {kindId.empty() ? std::string("?") : kindId, "entity", "*"};
		// Clic droit : la fonction « onInteract » de la définition (commerce, dialogue…).
		std::string call;
		if (const auto it = m_content.contentDefs.find("entity:" + kindId); right && it != m_content.contentDefs.end() && it->second)
			if (const auto on = it->second->Get("onInteract"); on && on->IsString())
				call = std::string_view(on->AsString());
		cancelled = m_pluginHost->Interact(targets, ev, call) || cancelled;
	}
	if (cancelled || right || !control.empty() || !m_ecs.IsAlive(e))
		return cancelled;
	// Clic gauche par défaut : coup (dégâts et recul). L'arme tenue fixe les dégâts.
	if (!AllowedAction(IsPlayer(e) ? "action.pvp" : "action.attack"))
		return cancelled;
	if (m_ecs.Get<voxel::Health>(e)) {
		const ItemStack &held = Held(true);
		const ItemDef *item = m_content.Item(held.id);
		const float damage = item && item->IsTool() ? float(item->tool->damage) : 1.f;
		DamageEntity(e, damage, m_player, "melee");
	}
	return true;
}

static math::IVec3 TurnOffset(const std::array<int, 3> &o, uint8_t orient) {
	const math::FVector3 r = voxel::RotateOrient({float(o[0]), float(o[1]), float(o[2])}, orient);
	return {int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.z))};
}

math::IVec3 Game::RootOf(const math::IVec3 &p, voxel::BlockId id) const {
	const voxel::BlockDef &def = m_content.blocks.Get(id);
	if (!def.isPart)
		return p;
	const math::IVec3 turned = p + TurnOffset(def.partOf, m_world->GetOrient(p.x, p.y, p.z));
	const math::IVec3 plain{p.x + def.partOf[0], p.y + def.partOf[1], p.z + def.partOf[2]};
	// Blocs posés sans tourner leurs parties (anciens mondes, plugins) : décalage brut.
	for (const math::IVec3 &root : {turned, plain})
		for (const voxel::BlockPart &part : m_content.blocks.Get(m_world->GetBlock(root.x, root.y, root.z)).parts)
			if (part.block == def.name && PartCell(root, part) == p)
				return root;
	return turned;
}

math::IVec3 Game::PartCell(const math::IVec3 &root, const voxel::BlockPart &part) const {
	const math::IVec3 turned = root + TurnOffset(part.offset, m_world->GetOrient(root.x, root.y, root.z));
	const math::IVec3 plain{root.x + part.offset[0], root.y + part.offset[1], root.z + part.offset[2]};
	auto holds = [&](const math::IVec3 &c) { return m_content.blocks.Get(m_world->GetBlock(c.x, c.y, c.z)).name == part.block; };
	return !holds(turned) && holds(plain) ? plain : turned;
}

bool Game::ToggleBlock(const math::IVec3 &root) {
	const voxel::BlockDef from = m_content.blocks.Get(m_world->GetBlock(root.x, root.y, root.z));
	const voxel::BlockId to = m_content.blocks.Find(from.interact.toggle);
	if (from.interact.toggle.empty() || to == voxel::kAir)
		return false;
	const voxel::BlockDef &toDef = m_content.blocks.Get(to);
	const uint8_t orient = m_world->GetOrient(root.x, root.y, root.z);
	const auto turned = uint8_t((orient & ~3) | ((orient + from.interact.turn) & 3));
	// Battants : l'ancien bloc pivote, l'arrivée n'apparaît qu'à la fin.
	std::erase_if(m_swingingBlocks, [&](const SwingingBlock &w) { return w.root == root; });
	SwingingBlock w;
	w.root = root;
	w.orient = orient;
	w.swing = from.interact.swing;
	w.duration = from.interact.swingTime;
	w.pieces.push_back({root, {}, m_world->GetBlock(root.x, root.y, root.z)});
	std::vector<math::IVec3> oldCells;
	for (const voxel::BlockPart &part : from.parts) {
		const math::IVec3 q = PartCell(root, part);
		oldCells.push_back(q);
		w.pieces.push_back({q, {part.offset[0], part.offset[1], part.offset[2]}, m_content.blocks.Find(part.block)});
	}
	for (const math::IVec3 &q : oldCells) // anciennes parties (remplacées ci-dessous)
		m_world->SetBlock(q.x, q.y, q.z, voxel::kAir);
	m_world->SetBlock(root.x, root.y, root.z, to, turned);
	for (const voxel::BlockPart &part : toDef.parts)
		if (const voxel::BlockId pid = m_content.blocks.Find(part.block); pid != voxel::kAir) {
			const math::IVec3 q = root + TurnOffset(part.offset, turned);
			m_world->SetBlock(q.x, q.y, q.z, pid, turned);
		}
	const bool moves = !w.swing.empty() && FeatureOn("vanilla:block_swing");
	if (m_options.sink) {
		if (moves)
			m_options.sink->Swing(root, w.pieces.front().from, orient);
	} else {
		for (const SwingingBlock::Piece &piece : w.pieces)
			m_world->SetHidden(piece.cell, moves);
		if (moves)
			m_swingingBlocks.push_back(std::move(w));
	}
	if (!from.interact.sound.empty())
		PlaySound(from.interact.sound, root.ToFloat() + math::FVector3(0.5f));
	Emit("block_toggled", Value(Map{{"x", Value(root.x)}, {"y", Value(root.y)}, {"z", Value(root.z)},
													{"from", Value(from.name)}, {"to", Value(toDef.name)}}));
	return true;
}

void Game::StartSwing(const math::IVec3 &root, voxel::BlockId fromId, uint8_t orient) {
	const voxel::BlockDef &from = m_content.blocks.Get(fromId);
	if (from.interact.swing.empty())
		return;
	std::erase_if(m_swingingBlocks, [&](const SwingingBlock &w) { return w.root == root; });
	SwingingBlock w;
	w.root = root;
	w.orient = orient;
	w.swing = from.interact.swing;
	w.duration = from.interact.swingTime;
	w.pieces.push_back({root, {}, fromId});
	for (const voxel::BlockPart &part : from.parts)
		w.pieces.push_back({root + TurnOffset(part.offset, orient), {part.offset[0], part.offset[1], part.offset[2]}, m_content.blocks.Find(part.block)});
	for (const SwingingBlock::Piece &piece : w.pieces)
		m_world->SetHidden(piece.cell, true);
	m_swingingBlocks.push_back(std::move(w));
}

void Game::UpdateSwingingBlocks(float dt) {
	constexpr float kOverlap = 0.15f; // le temps que le maillage de l'arrivée soit prêt
	std::erase_if(m_swingingBlocks, [&](SwingingBlock &w) {
		w.time += dt;
		const bool gone = m_world->GetBlock(w.root.x, w.root.y, w.root.z) == voxel::kAir; // cassé entre-temps
		if ((gone || w.time >= w.duration) && !w.shown) {
			w.shown = true;
			for (const SwingingBlock::Piece &piece : w.pieces)
				m_world->SetHidden(piece.cell, false);
		}
		return gone || w.time >= w.duration + kOverlap;
	});
}

void Game::DrawSwingingBlocks() {
	for (const SwingingBlock &w : m_swingingBlocks) {
		const float t = std::clamp(w.time / w.duration, 0.f, 1.f), k = t * t * (3.f - 2.f * t);
		const math::FVector3 center = w.root.ToFloat() + math::FVector3(0.5f);
		for (const SwingingBlock::Piece &piece : w.pieces) {
			const auto sky = uint8_t(std::lround(SkyLightNear(piece.cell.ToFloat() + math::FVector3(0.5f)) * 15.f));
			voxel::AppendSwingingBlock(*m_content.meshContext, piece.from, center, piece.offset.ToFloat(), w.orient, w.swing, k, m_sceneDetail, sky);
		}
	}
}

// Son d'un matériau de bloc : « vanilla:stone_hit », « vanilla:wood_footstep »… (vide si aucun).
// Son d'une matière : « vanilla:wood » + « place » → « vanilla:wood_place » (déclaré par le plugin).
static std::string MaterialSound(std::string_view group, std::string_view event) {
	return group.empty() ? std::string() : std::format("{}_{}", group, event);
}

bool Game::PlaceBlock(const math::IVec3 &p, voxel::BlockId id) {
	const voxel::BlockDef &def = m_content.blocks.Get(id);
	// ── Orientation de placement ──────────────────────────────────────────
	uint8_t orient = def.orientDefault;
	if (def.orientAuto && !m_crouching) { // accroupi : pose verticale (pas de face au joueur)
		// Face avant tournée vers le joueur, d'après son regard.
		orient = voxel::OrientFromYaw(voxel::YawFromDirection(-std::sin(m_yaw), std::cos(m_yaw)));
	}
	if (def.IsLiquid())
		orient = 0; // source (l'octet d'orientation d'un liquide est son niveau)
	auto contains = [](const std::vector<uint8_t> &v, uint8_t o) { return std::find(v.begin(), v.end(), o) != v.end(); };
	if (!def.orientAllowed.empty() && !contains(def.orientAllowed, orient))
		orient = def.orientAllowed.front(); // orientation hors liste : première autorisée
	if (contains(def.orientForbidden, orient))
		orient = def.orientDefault; // orientation interdite : repli sur le défaut
	// ──────────────────────────────────────────────────────────────────────
	auto replaceable = [&](int x, int y, int z) {
		const voxel::BlockId b = m_world->GetBlock(x, y, z);
		if (b == voxel::kAir)
			return true;
		// Même règle que World::Replaceable : liquides, plantes en croix, blocs non solides.
		const voxel::BlockDef &bd = m_content.blocks.Get(b);
		return bd.IsLiquid() || bd.cross || !bd.solid;
	};
	for (const voxel::BlockPart &part : def.parts)
		if (const math::IVec3 q = p + TurnOffset(part.offset, orient); !replaceable(q.x, q.y, q.z)) {
			Notify(i18n::Msg("game.place.no_room"));
			return false;
		}
	const Value placer(double(m_player.Bits()));
	if (Emit("block_place", Value(Map{{"x", Value(p.x)}, {"y", Value(p.y)}, {"z", Value(p.z)}, {"block", Value(def.name)}, {"player", placer}, {"actor", placer}})))
		return false; // refusé par un plugin (zone protégée, attente d'une manche…)
	if (!m_world->SetBlock(p.x, p.y, p.z, id, orient))
		return false;
	for (const voxel::BlockPart &part : def.parts)
		if (const voxel::BlockId pid = m_content.blocks.Find(part.block); pid != voxel::kAir) {
			const math::IVec3 q = p + TurnOffset(part.offset, orient);
			m_world->SetBlock(q.x, q.y, q.z, pid, orient);
		}
	Emit("block_placed", Value(Map{{"x", Value(p.x)}, {"y", Value(p.y)}, {"z", Value(p.z)},
												   {"block", Value(def.name)}, {"player", Value(double(m_player.Bits()))},
												   {"actor", Value(double(m_player.Bits()))}}));
	// Son de pose selon le matériau du bloc.
	const std::string place = MaterialSound(def.soundGroup, "place");
	PlaySound(place.empty() ? m_content.SoundFor("place") : place, m_camera.position, 0.7f);
	return true;
}

voxel::BlockId Game::BreakBlock(const math::IVec3 &p) {
	const voxel::BlockId hitId = m_world->GetBlock(p.x, p.y, p.z);
	if (hitId == voxel::kAir)
		return voxel::kAir;
	const math::IVec3 root = RootOf(p, hitId);
	voxel::BlockId rootId = m_world->GetBlock(root.x, root.y, root.z);
	if (rootId == voxel::kAir)
		rootId = hitId;
	const voxel::BlockDef rootDef = m_content.blocks.Get(rootId);
	const Value breaker(double(m_player.Bits()));
	if (Emit("block_break", Value(Map{{"x", Value(root.x)}, {"y", Value(root.y)}, {"z", Value(root.z)}, {"block", Value(rootDef.name)}, {"player", breaker}, {"actor", breaker}})))
		return voxel::kAir; // refusé par un plugin
	std::vector<math::IVec3> partCells; // avant d'enlever la racine : son orientation les place
	for (const voxel::BlockPart &part : rootDef.parts)
		partCells.push_back(PartCell(root, part));
	if (!m_world->SetBlock(root.x, root.y, root.z, voxel::kAir) && rootId == hitId && root.x == p.x && root.y == p.y && root.z == p.z)
		return voxel::kAir;
	for (const math::IVec3 &q : partCells) {
		if (m_content.blocks.Get(m_world->GetBlock(q.x, q.y, q.z)).isPart)
			m_world->SetBlock(q.x, q.y, q.z, voxel::kAir);
	}
	if (root.x != p.x || root.y != p.y || root.z != p.z) // la partie visée elle-même
		m_world->SetBlock(p.x, p.y, p.z, voxel::kAir);
	if (m_seat && root.x == m_seat->x && root.y == m_seat->y && root.z == m_seat->z)
		StandUp();
	// Objet récupéré : la racine (porte entière) ; un état non ramassable (porte ouverte,
	// lampe éteinte) rend sa forme de base. Le butin lui-même est une règle des plugins.
	voxel::BlockId itemId = rootId;
	if (!rootDef.item && !rootDef.interact.toggle.empty())
		if (const voxel::BlockId base = m_content.blocks.Find(rootDef.interact.toggle); base != voxel::kAir && m_content.blocks.Get(base).item)
			itemId = base;
	Emit("block_broken", Value(Map{{"x", Value(root.x)}, {"y", Value(root.y)}, {"z", Value(root.z)},
												   {"block", Value(rootDef.name)}, {"item", Value(m_content.blocks.Get(itemId).name)},
												   {"player", Value(double(m_player.Bits()))},
												   {"actor", Value(double(m_player.Bits()))}}));
	return itemId;
}

void Game::MineBlock(const math::IVec3 &p, float dt) {
	const voxel::BlockId hitId = m_world->GetBlock(p.x, p.y, p.z);
	if (hitId == voxel::kAir) {
		StopMining();
		return;
	}
	if (m_miningBlock != p) { // nouvelle cible : on repart de zéro
		m_miningBlock = p;
		m_miningProgress = 0.f;
		m_hitSoundTimer = 0.f;
	}
	const voxel::BlockDef &def = m_content.blocks.Get(hitId);
	const ItemStack &held = Held(true);
	const ItemDef *item = m_content.Item(held.id);
	const float speed = item ? item->MiningSpeed(def.bestTool) : 1.f;
	const float breakSeconds = std::max(0.12f, def.hardness * 0.7f / (speed * std::max(0.05f, m_movement.mining)));
	m_miningProgress += dt / breakSeconds;
	// Son « hit » périodique selon le matériau.
	m_hitSoundTimer -= dt;
	if (m_hitSoundTimer <= 0.f) {
		m_hitSoundTimer = 0.22f;
		const std::string hit = MaterialSound(def.soundGroup, "hit");
		PlaySound(hit.empty() ? m_content.SoundFor("step") : hit, m_camera.position, 0.7f);
		Emit("block_hit", Value(Map{{"x", Value(p.x)}, {"y", Value(p.y)}, {"z", Value(p.z)},
													{"block", Value(def.name)}, {"progress", Value(double(m_miningProgress))}}));
	}
	if (m_miningProgress >= 1.f) { // bloc cassé
		const std::string group = def.soundGroup;
		StopMining();
		if (BreakBlock(p) == voxel::kAir) // éclats et butin : évènement « block_broken » (vanilla/src/blocks.cpp)
			return;
		if (m_swing >= 1.f)
			m_swing = 0.f;
		const std::string dug = MaterialSound(group, "dug");
		PlaySound(dug.empty() ? m_content.SoundFor("break") : dug, m_camera.position, 0.9f);
	}
}

void Game::StopMining() noexcept {
	m_miningBlock = math::IVec3{};
	m_miningProgress = 0.f;
	m_hitSoundTimer = 0.f;
}

bool Game::SetCrouch(bool crouch) {
	if (crouch == m_crouching)
		return true;
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	auto *b = m_ecs.Get<voxel::Body>(m_player);
	if (!t || !b)
		return false;
	constexpr float kStand = 0.9f, kCrouch = 0.75f, kDelta = kStand - kCrouch;
	if (!crouch) {
		// Se relever : il faut de la place au-dessus de la tête.
		const float top = t->position.y + kCrouch + kDelta * 2.f;
		for (const float ox : {-b->halfExtents.x + 0.02f, b->halfExtents.x - 0.02f})
			for (const float oz : {-b->halfExtents.z + 0.02f, b->halfExtents.z - 0.02f})
				if (m_content.blocks.IsSolid(m_world->GetBlock(math::FastFloor(t->position.x + ox), math::FastFloor(top), math::FastFloor(t->position.z + oz))))
					return false;
		b->halfExtents.y = kStand;
		t->position.y += kDelta;
	} else {
		b->halfExtents.y = kCrouch;
		t->position.y -= kDelta;
	}
	m_crouching = crouch;
	return true;
}

bool Game::SitOn(const math::IVec3 &block) {
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	if (!t)
		return false;
	StandUp();
	(void)SetCrouch(false);
	const voxel::BlockDef &def = m_content.blocks.Get(m_world->GetBlock(block.x, block.y, block.z));
	float seatTop = 0.f; // haut de l'assise, relatif au centre de la cellule
	if (!def.collision.empty()) {
		seatTop = -0.5f;
		for (const voxel::SolidBox &box : def.collision)
			seatTop = std::max(seatTop, box.max.y);
	} else if (!def.boxes.empty()) {
		seatTop = -0.5f;
		for (const voxel::BlockBox &box : def.boxes)
			seatTop = std::max(seatTop, box[4]);
	}
	// Orientation : dos au dossier (géométrie au-dessus de l'assise), sinon dans l'axe du regard.
	{
		float sx = 0.f, sz = 0.f, n = 0.f;
		for (const voxel::BlockTriangle &tri : def.mesh)
			for (int k = 0; k < 3; ++k)
				if (tri.position[size_t(k * 3 + 1)] > seatTop + 0.15f) {
					sx += tri.position[size_t(k * 3)];
					sz += tri.position[size_t(k * 3 + 2)];
					n += 1.f;
				}
		for (const voxel::BlockBox &box : def.boxes)
			if (box[4] > seatTop + 0.15f) {
				sx += (box[0] + box[3]) * 0.5f;
				sz += (box[2] + box[5]) * 0.5f;
				n += 1.f;
			}
		if (n > 0.f && sx * sx + sz * sz > 0.0025f * n * n) {
			const math::FVector3 front = voxel::RotateOrient({-sx / n, 0.f, -sz / n}, m_world->GetOrient(block.x, block.y, block.z)); // face opposée au dossier
			m_yaw = std::atan2(front.x, -front.z);
		}
	}
	m_seat = block;
	m_restAnchor = {float(block.x) + 0.5f, float(block.y) + 0.5f + seatTop + 0.27f, float(block.z) + 0.5f};
	t->position = m_restAnchor;
	if (auto *v = m_ecs.Get<voxel::Velocity>(m_player))
		v->value = {};
	Notify(i18n::Msg("game.sit.seated", m_content.ItemMessage(m_content.FindItem(def.name))));
	Emit("player_sit", Value(Map{{"x", Value(block.x)}, {"y", Value(block.y)}, {"z", Value(block.z)},
												 {"block", Value(def.name)}}));
	return true;
}

bool Game::SleepIn(const math::IVec3 &block) {
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	if (!t)
		return false;
	const voxel::BlockId id = m_world->GetBlock(block.x, block.y, block.z);
	const math::IVec3 root = RootOf(block, id);
	const voxel::BlockDef &rootDef = m_content.blocks.Get(m_world->GetBlock(root.x, root.y, root.z));
	math::IVec3 head{root.x, root.y, root.z + 1};
	if (!rootDef.parts.empty())
		head = PartCell(root, rootDef.parts[0]);
	StandUp();
	(void)SetCrouch(false);
	float top = 0.f;
	for (const voxel::BlockBox &box : rootDef.boxes)
		top = std::max(top, box[4]);
	if (rootDef.boxes.empty())
		top = 0.5f;
	m_bed = root;
	m_sleepTime = 0.f;
	math::FVector3 d{float(head.x - root.x), 0.f, float(head.z - root.z)};
	if (d.LengthSq() < 0.5f)
		d = {0.f, 0.f, 1.f};
	m_lieDirection = d.Normalized();
	m_restAnchor = {(float(root.x + head.x) + 1.f) * 0.5f, float(root.y) + 0.5f + top + 0.14f, (float(root.z + head.z) + 1.f) * 0.5f};
	t->position = m_restAnchor;
	if (auto *v = m_ecs.Get<voxel::Velocity>(m_player))
		v->value = {};
	// Regard vers les pieds, un peu relevé.
	m_yaw = std::atan2(-m_lieDirection.x, m_lieDirection.z);
	m_pitch = 0.35f;
	const bool night = m_timeOfDay < 0.23f || m_timeOfDay > 0.77f;
	Notify(i18n::Msg(night ? "game.sleep.good_night" : "game.sleep.not_night"));
	Emit("player_sleep", Value(Map{{"player", Value(double(m_player.Bits()))}, {"x", Value(root.x)}, {"y", Value(root.y)}, {"z", Value(root.z)},
												   {"night", Value(night)}}));
	return true;
}

void Game::StandUp() {
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	auto *b = m_ecs.Get<voxel::Body>(m_player);
	if (!t || !b || (!m_seat && !m_bed))
		return;
	if (m_bed) {
		const math::IVec3 r = *m_bed;
		t->position = {float(r.x) + 0.5f, m_restAnchor.y + b->halfExtents.y + 0.05f, float(r.z) + 0.5f};
	} else {
		t->position = {m_restAnchor.x, m_restAnchor.y - 0.27f + b->halfExtents.y + 0.05f, m_restAnchor.z};
	}
	m_seat.reset();
	m_bed.reset();
	m_fallStartY = t->position.y;
}

void Game::PlayGesture(voxel::AvatarGesture g) {
	if (g == voxel::AvatarGesture::None || g >= voxel::AvatarGesture::Count)
		return;
	m_gesture = g;
	m_gestureTime = 0.f;
	if (m_options.sink)
		m_options.sink->Gesture(m_player, int(g));
	Emit("player_gesture", Value(Map{{"gesture", Value(voxel::AvatarGestureId(g))}}));
}

void Game::UpdateAvatar(const PlayerInput &in, float dt) {
	(void)in;
	auto *t = m_ecs.Get<voxel::Transform>(m_player);
	auto *v = m_ecs.Get<voxel::Velocity>(m_player);
	auto *b = m_ecs.Get<voxel::Body>(m_player);
	if (!t || !v || !b)
		return;
	using S = voxel::AvatarState;
	const int cx = math::FastFloor(t->position.x), cy = math::FastFloor(t->position.y), cz = math::FastFloor(t->position.z);
	const bool inLiquid = m_world->IsLoaded(cx, cy, cz) && m_content.blocks.Get(m_world->GetBlock(cx, cy, cz)).IsLiquid();
	S state = S::Stand;
	if (m_bed)
		state = S::Sleep;
	else if (m_riding)
		state = S::Ride;
	else if (m_seat)
		state = S::Sit;
	else if (m_flying)
		state = S::Fly;
	else if (m_climbing)
		state = S::Climb;
	else if (inLiquid)
		state = S::Swim;
	else if (!b->onGround && (m_fallStartY - t->position.y > 4.f || m_avatarState == S::FreeFall) && v->value.y < -10.f)
		state = S::FreeFall;
	else if (m_crouching)
		state = S::Crouch;
	else if (m_horizontalSpeed > 0.3f)
		state = S::Walk;
	m_avatarState = state;
	m_animTime += dt;
	m_entityAnimTime += dt;
	m_walkPhase += m_horizontalSpeed * dt * (state == S::Crouch ? 3.4f : 2.3f);
	// Pas : son de marche selon le matériau sous les pieds.
	if (state == S::Walk || state == S::Crouch) {
		m_stepDistance += m_horizontalSpeed * dt;
		if (m_stepDistance >= (state == S::Crouch ? 1.6f : 1.35f)) {
			m_stepDistance = 0.f;
			const int fx = math::FastFloor(m_bodyOrigin.x), fz = math::FastFloor(m_bodyOrigin.z);
			const int fy = math::FastFloor(m_bodyOrigin.y + (m_playerGravity < 0.f ? 0.95f : -0.95f));
			const std::string group = m_content.blocks.Get(m_world->GetBlock(fx, fy, fz)).soundGroup;
			const std::string step = MaterialSound(group, "footstep");
			PlaySound(step.empty() ? m_content.SoundFor("step") : step, m_camera.position, 0.5f);
		}
	} else {
		m_stepDistance = 0.f;
	}
	if (m_gesture != voxel::AvatarGesture::None) {
		m_gestureTime += dt;
		if (m_gestureTime >= voxel::AvatarGestureDuration(m_gesture))
			m_gesture = voxel::AvatarGesture::None;
	}
	m_swing = std::min(1.f, m_swing + dt * 3.2f);

	voxel::AvatarInput ai;
	ai.state = state;
	ai.swim = m_swimStyle;
	ai.time = m_animTime;
	ai.walkPhase = m_walkPhase;
	ai.speed = m_horizontalSpeed;
	ai.lookPitch = m_pitch;
	ai.firstPerson = m_cameraMode == CameraMode::FirstPerson && !m_cameraOverride;
	ai.gesture = m_gesture;
	ai.gestureTime = m_gestureTime;
	ai.swing = m_swing;
	ai.holdingRight = !Held(true).Empty();
	ai.holdingLeft = !m_offhand.Empty();
	m_pose = voxel::BlendPose(m_pose, voxel::ComputeAvatarPose(ai), 1.f - std::exp(-dt * 14.f));

	// Sommeil : la nuit passe après quelques secondes au lit.
	if (m_bed) {
		m_sleepTime += dt;
		const bool night = m_timeOfDay < 0.23f || m_timeOfDay > 0.77f;
		if (night && m_sleepTime > 4.f) {
			m_timeOfDay = 0.26f;
			Say(i18n::Msg("game.sleep.good_morning"), m_ui.Style().accent);
			Emit("player_wake", Value());
			StandUp();
		} else if (!night && m_sleepTime > 6.f) {
			StandUp();
		}
	}

	// Position du corps et de l'œil (caméra « sur le visage », au niveau des yeux).
	const bool upsideDown = m_playerGravity < 0.f && !m_flying && state != S::Sit && state != S::Ride && state != S::Sleep && FeatureOn("vanilla:inverted_view");
	m_flip += std::clamp((upsideDown ? 1.f : 0.f) - m_flip, -dt * 4.f, dt * 4.f);
	const float roll = m_flip * m_flip * (3.f - 2.f * m_flip) * math::PI, side = std::cos(roll);
	math::FVector3 eyeLocal = voxel::AvatarEye(m_pose);
	eyeLocal = {eyeLocal.x * std::cos(roll) - eyeLocal.y * std::sin(roll), eyeLocal.x * std::sin(roll) + eyeLocal.y * std::cos(roll), eyeLocal.z};
	math::FVector3 eye;
	if (state == S::Sleep) {
		m_bodyYaw = std::atan2(-m_lieDirection.x, m_lieDirection.z);
		m_bodyOrigin = m_restAnchor;
		eye = m_bodyOrigin + YawRotate(eyeLocal, m_bodyYaw);
	} else if (state == S::Sit || state == S::Ride) {
		m_bodyYaw = m_riding ? m_riding->yaw : m_yaw;
		m_bodyOrigin = m_restAnchor;
		eye = m_bodyOrigin + RideDirection(eyeLocal);
	} else if (state == S::Swim || state == S::FreeFall) {
		// L'œil reste dans la boîte de collision ; le corps (allongé) s'étend derrière lui.
		m_bodyYaw = m_yaw;
		eye = t->position + math::FVector3{0.f, b->halfExtents.y * 0.55f * side, 0.f};
		m_bodyOrigin = eye - YawRotate(eyeLocal, m_bodyYaw);
	} else {
		m_bodyYaw = m_yaw;
		m_bodyOrigin = t->position + math::FVector3{0.f, (0.9f - b->halfExtents.y) * side, 0.f};
		// L'œil reste dans la boîte de collision (pas de caméra dans un mur quand on se penche).
		math::FVector3 off = YawRotate(eyeLocal, m_bodyYaw);
		const float horizontal = std::sqrt(off.x * off.x + off.z * off.z), limit = b->halfExtents.x * 0.85f;
		if (horizontal > limit) {
			off.x *= limit / horizontal;
			off.z *= limit / horizontal;
		}
		eye = m_bodyOrigin + off; // œil à l'avant du visage : en baissant les yeux, on voit torse, jambes et pieds
	}
	m_eye = eye;
	m_camera.yaw = m_yaw;
	const bool backstroke = state == S::Swim && m_swimStyle == voxel::SwimStyle::Backstroke;
	m_backstrokeBlend += ((backstroke ? 1.f : 0.f) - m_backstrokeBlend) * std::min(1.f, dt * 6.f);
	// Dos crawlé à la première personne : le visage est tourné vers le ciel.
	const float viewPitch = m_cameraMode == CameraMode::FirstPerson ? math::Lerp(m_pitch, 1.16f, m_backstrokeBlend) : m_pitch;
	m_camera.pitch = viewPitch;
	m_camera.roll = roll;
	m_camera.position = eye;
	if (m_cameraMode != CameraMode::FirstPerson) {
		const math::FVector3 look = math::DirectionFromYawPitch(m_yaw, viewPitch);
		math::FVector3 away = look;
		float dist = 3.f;
		if (m_cameraMode == CameraMode::ThirdBack) {
			away = look * -1.f;
			dist = 4.f;
		} else if (m_cameraMode == CameraMode::ThirdSide) { // à droite du personnage, regard vers lui
			away = math::FVector3{std::cos(m_yaw), 0.f, std::sin(m_yaw)};
			dist = 3.5f;
		}
		// Recul de la caméra jusqu'au premier bloc plein (les blocs à forme — lit, chaise,
		// porte — et la cellule de l'œil ne l'arrêtent pas).
		float travelled = 0.f;
		for (int tries = 0; tries < 6; ++tries) {
			const auto hit = m_world->Raycast(eye + away * travelled, away, dist + 0.3f - travelled);
			if (!hit)
				break;
			if (m_content.blocks.Get(hit->id).HasShape() || hit->distance < 0.02f) {
				travelled += hit->distance + 0.05f;
				continue;
			}
			dist = std::max(0.3f, travelled + hit->distance - 0.3f);
			break;
		}
		m_camera.position = eye + away * dist;
		if (m_cameraMode == CameraMode::ThirdFront) {
			m_camera.yaw = m_yaw + math::PI;
			m_camera.pitch = -viewPitch;
		} else if (m_cameraMode == CameraMode::ThirdSide) {
			m_camera.yaw = m_yaw - math::PI * 0.5f;
			m_camera.pitch = -0.12f;
		}
	}
	if (m_cameraOverride) {
		m_camera.position = m_cameraOverride->position;
		m_camera.yaw = m_cameraOverride->yaw;
		m_camera.pitch = m_cameraOverride->pitch;
		m_camera.roll = 0.f;
	}
	for (OneShot &o : m_oneShots)
		o.remaining -= dt;
	std::erase_if(m_oneShots, [](const OneShot &o) { return o.remaining <= 0.f; });
}

// ── Inventaire ────────────────────────────────────────────────────────────

void Game::ToggleInventory() noexcept {
	if (m_options.headless) { // le menu est chez le joueur
		if (m_options.sink)
			m_options.sink->OpenUi(m_player, "inventory", Value());
		return;
	}
	m_inventoryOpen = !m_inventoryOpen;
	if (!m_inventoryOpen && !m_cursor.Empty()) { // la pile du curseur retourne dans l'inventaire
		const int rest = Give(m_cursor.id, m_cursor.count);
		m_cursor = rest > 0 ? ItemStack{m_cursor.id, rest} : ItemStack{};
	}
}

int Game::Give(ItemId item, int count) {
	if (item == 0 || count <= 0 || m_slots.empty())
		return count;
	const int maxStack = m_content.MaxStack(item);
	for (int pass = 0; pass < 2 && count > 0; ++pass) // piles existantes, puis cases vides
		for (ItemStack &s : m_slots) {
			if (count <= 0)
				break;
			if (pass == 0 && s.id == item && !s.Empty() && s.count < maxStack) {
				const int n = std::min(count, maxStack - s.count);
				s.count += n;
				count -= n;
			} else if (pass == 1 && s.Empty()) {
				const int n = std::min(count, maxStack);
				s = {item, n};
				count -= n;
			}
		}
	if (count > 0)
		Notify(i18n::Msg("game.inventory.full"));
	return count;
}

int Game::Take(ItemId item, int count) {
	int taken = 0;
	auto from = [&](ItemStack &s) {
		if (s.id != item || s.Empty() || taken >= count)
			return;
		const int n = std::min(count - taken, s.count);
		s.count -= n;
		taken += n;
		if (s.count <= 0)
			s = {};
	};
	if (m_slots.empty())
		return 0;
	from(m_slots[size_t(m_hotbarIndex) % kHotbarSlots]); // d'abord la main
	for (ItemStack &s : m_slots)
		from(s);
	from(m_offhand);
	return taken;
}

int Game::CountOf(ItemId item) const noexcept {
	int n = 0;
	for (const ItemStack &s : m_slots)
		if (s.id == item && !s.Empty())
			n += s.count;
	if (m_offhand.id == item && !m_offhand.Empty())
		n += m_offhand.count;
	return n;
}

bool Game::PickBlock() {
	if (Dead() || Visitor() || m_slots.empty())
		return false;
	ItemId item = 0;
	if (m_target) {
		const math::IVec3 root = RootOf(m_target->block, m_target->id);
		voxel::BlockId id = m_world->GetBlock(root.x, root.y, root.z);
		if (id == voxel::kAir)
			id = m_target->id;
		const voxel::BlockDef &def = m_content.blocks.Get(id);
		// Porte ouverte, lampe éteinte : on prélève l'objet de base.
		if (!def.item && !def.interact.toggle.empty())
			if (const voxel::BlockId base = m_content.blocks.Find(def.interact.toggle); base != voxel::kAir && m_content.blocks.Get(base).item)
				id = base;
		if (id != voxel::kAir && m_content.blocks.Get(id).item && m_content.blocks.Get(id).IsVisible())
			item = ItemId(id);
	} else if (m_targetEntity) {
		const auto *k = m_ecs.Get<voxel::Kind>(m_targetEntity->first);
		const auto *p = m_ecs.Get<voxel::Props>(m_targetEntity->first);
		if (k && k->id == "voxel:item" && p)
			item = DroppedOf(m_targetEntity->first, p->json).item;
	}
	if (item == 0)
		return false;
	const size_t active = size_t(m_hotbarIndex) % kHotbarSlots;
	if (Creative()) {
		if (m_slots[active].id != item)
			m_slots[active] = ItemStack{item, 1};
		else
			m_slots[active].count = 1;
		m_swing = 0.f;
		PlaySound(m_content.SoundFor("ui_click"), m_camera.position, 0.6f);
		return true;
	}
	// Survie : barre d'outils d'abord, puis le sac (échange avec la case active).
	for (size_t i = 0; i < kHotbarSlots; ++i)
		if (m_slots[i].id == item && !m_slots[i].Empty()) {
			m_hotbarIndex = int(i);
			m_swing = 0.f;
			return true;
		}
	for (size_t i = kHotbarSlots; i < m_slots.size(); ++i)
		if (m_slots[i].id == item && !m_slots[i].Empty()) {
			std::swap(m_slots[i], m_slots[active]);
			m_swing = 0.f;
			return true;
		}
	Notify(std::string(ui::Tr("ui.pick.not.in.inventory")));
	return false;
}

bool Game::DropFromInventory(ItemId item, int count) {
	if (item == 0 || count <= 0 || Dead() || Visitor() || !AllowedAction("action.drop"))
		return false;
	const int taken = Take(item, count);
	if (taken <= 0)
		return false;
	const math::FVector3 dir = math::DirectionFromYawPitch(m_yaw, m_pitch);
	math::FVector3 at = m_eye;
	if (const auto *t = m_ecs.Get<voxel::Transform>(m_player))
		at = t->position + math::FVector3{0.f, 0.35f, 0.f};
	at += dir * 0.75f;
	const ecs::Entity e = DropItem(item, taken, at);
	if (e)
		if (auto *v = m_ecs.Get<voxel::Velocity>(e))
			v->value = dir * 5.5f + math::FVector3{0.f, 1.4f, 0.f};
	m_swing = 0.f;
	Emit("item_dropped", Value(Map{{"player", Value(double(m_player.Bits()))},
												   {"item", Value(m_content.ItemName(item))},
												   {"count", Value(double(taken))}}));
	return true;
}

bool Game::DropHeld(bool wholeStack) {
	if (Dead() || Visitor() || !AllowedAction("action.drop"))
		return false;
	const ItemStack &held = Held(true);
	if (held.Empty())
		return false;
	const int count = wholeStack ? held.count : 1;
	if (Remote()) {
		if (m_options.link)
			m_options.link->DropItem(held.id, count);
		m_swing = 0.f;
		return true;
	}
	return DropFromInventory(held.id, count);
}

void Game::SortInventory() {
	if (m_slots.size() < kInventorySlots)
		return;
	std::vector<ItemStack> sorted;
	sorted.reserve(kInventorySlots - kHotbarSlots);
	for (size_t i = kHotbarSlots; i < kInventorySlots; ++i) {
		ItemStack st = m_slots[i];
		if (st.Empty())
			continue;
		const int maxStack = std::max(1, m_content.MaxStack(st.id));
		for (ItemStack &dst : sorted)
			if (dst.id == st.id && dst.count < maxStack) {
				const int n = std::min(st.count, maxStack - dst.count);
				dst.count += n;
				st.count -= n;
				if (st.count <= 0)
					break;
			}
		while (st.count > 0) {
			const int n = std::min(st.count, maxStack);
			sorted.push_back({st.id, n});
			st.count -= n;
		}
	}
	std::ranges::stable_sort(sorted, [this](const ItemStack &a, const ItemStack &b) {
		const std::string la = m_content.ItemLabel(a.id), lb = m_content.ItemLabel(b.id);
		if (la != lb) {
			const auto lower = [](std::string_view s) {
				std::string out(s);
				for (char &c : out)
					c = char(std::tolower(static_cast<unsigned char>(c)));
				return out;
			};
			return lower(la) < lower(lb);
		}
		return a.id < b.id;
	});
	for (size_t i = kHotbarSlots; i < kInventorySlots; ++i) {
		const size_t k = i - kHotbarSlots;
		m_slots[i] = k < sorted.size() ? sorted[k] : ItemStack{};
	}
}

const ItemStack &Game::Held(bool rightHand) const noexcept {
	if (!rightHand)
		return m_offhand;
	if (m_slots.empty())
		return m_noItem;
	return m_slots[size_t(m_hotbarIndex) % kHotbarSlots];
}

bool Game::EquipArmor(ItemId item) {
	const ItemDef *def = m_content.Item(item);
	if (!def)
		return false;
	const auto slot = ParseArmorSlot(def->armorSlot);
	if (!slot)
		return false;
	// La pièce vient du curseur (inventaire ouvert), sinon de l'inventaire ; en créatif, elle est offerte.
	if (m_cursor.id == item && !m_cursor.Empty()) {
		if (--m_cursor.count <= 0)
			m_cursor = {};
	} else if (Take(item, 1) == 0 && !Creative()) {
		return false;
	}
	ItemStack old = std::exchange(m_armor[size_t(*slot)], ItemStack{item, 1});
	if (!old.Empty())
		Give(old.id, old.count);
	PlayGesture(voxel::AvatarGesture::EquipArmor);
	PlaySound(m_content.SoundFor("equip"), m_camera.position, 0.8f);
	const int points = ArmorPoints();
	Notify(i18n::Msg("game.armor.equipped", points, m_content.ItemMessage(item)));
	Emit("armor_equipped", Value(Map{{"item", Value(def->name)}, {"slot", Value(def->armorSlot)}}));
	return true;
}

int Game::ArmorPoints() const noexcept {
	int n = 0;
	for (const ItemStack &s : m_armor)
		if (const ItemDef *d = m_content.Item(s.id); d && !s.Empty())
			n += d->armorPoints;
	return n;
}

void Game::PlaySound(std::string sound, const math::FVector3 &at, float volume) {
	if (sound.empty())
		return;
	if (m_options.sink) {
		m_options.sink->Sound(sound, at, volume);
		return;
	}
	m_oneShots.push_back({(uint64_t(1) << 62) | m_nextSoundKey++, std::move(sound), at, volume, 3.f});
}

// ── Avatar : texture (skin + objets tenus + armure) et maillage posé ─────────

void Game::RefreshAvatarTexture() {
	const auto *skin = m_ecs.Get<voxel::Skin>(m_player);
	const ItemStack &right = Held(true), &left = m_offhand;
	std::string key = std::format("{}|{}|{}", skin ? skin->id : std::string(), right.Empty() ? 0u : right.id, left.Empty() ? 0u : left.id);
	for (const ItemStack &a : m_armor)
		key += std::format("|{}", a.Empty() ? 0u : a.id);
	if (key == m_avatarTextureKey)
		return;
	m_avatarTextureKey = key;
	// Atlas 128×64 : skin (64×64) à gauche ; objets tenus et couleurs d'armure à droite.
	constexpr int kW = 128, kH = 64;
	std::vector<uint8_t> px(size_t(kW) * kH * 4, 0);
	auto put = [&](int x, int y, const uint8_t *rgba) { std::memcpy(&px[(size_t(y) * kW + size_t(x)) * 4], rgba, 4); };
	if (auto path = m_content.PlayerSkinPath(skin ? std::string_view(skin->id) : std::string_view{}))
			if (auto img = sdl3::LoadImageRgba(*path)) {
				const sdl3::Surface &skinImg = img.Value();
				if (skinImg.GetWidth() == 64 && (skinImg.GetHeight() == 64 || skinImg.GetHeight() == 32)) {
					for (int y = 0; y < skinImg.GetHeight(); ++y)
						for (int x = 0; x < 64; ++x)
							put(x, y, &skinImg.Pixels()[(size_t(y) * 64 + size_t(x)) * 4]);
					if (skinImg.GetHeight() == 32) // ancien format : bras et jambe gauches = droits
						for (int y = 0; y < 16; ++y)
							for (int x = 0; x < 16; ++x) {
								uint8_t leg[4], arm[4];
								std::memcpy(leg, &px[(size_t(16 + y) * kW + size_t(x)) * 4], 4);
								std::memcpy(arm, &px[(size_t(16 + y) * kW + size_t(40 + x)) * 4], 4);
								put(16 + x, 48 + y, leg);
								put(32 + x, 48 + y, arm);
							}
				}
			}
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
	item(right, 0);
	item(left, 16);
	for (size_t a = 0; a < m_armor.size(); ++a) {
		const ItemDef *d = m_content.Item(m_armor[a].id);
		if (!d || m_armor[a].Empty())
			continue;
		for (int y = 0; y < 8; ++y)
			for (int x = 0; x < 8; ++x) {
				const float shade = 0.82f + 0.18f * float((x * 7 + y * 13) % 5) / 4.f; // grain discret
				const uint8_t c[4] = {uint8_t(float(d->color.r) * shade), uint8_t(float(d->color.g) * shade), uint8_t(float(d->color.b) * shade), 255};
				put(96 + int(a) * 8 + x, y, c);
			}
	}
	m_avatarAtlas = std::move(px);
	if (m_avatarModelHandle) // nouvelle image : re-téléversée à la prochaine image
		m_renderer->ReleaseModel(m_avatarModelHandle);
	m_avatarModelHandle = 0;
}

void Game::EnsureAvatarRig() {
	const voxel::PluginInfo *core = m_content.plugins.Find("vanilla");
	fs::path path = core ? core->directory / "models" / "player_avatar.json" : fs::path{};
	if (path != m_avatarRigPath) {
		m_avatarRigPath = path;
		m_avatarRig.reset();
		m_avatarRigMtime = {};
		m_avatarModelHandle = 0;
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
	// Nouveau contenu : le rig (s'il existe) sera re-téléversé à la prochaine image.
	m_avatarModelHandle = 0;
}

std::vector<voxel::PartOffset> Game::AvatarRigPose() const {
	const voxel::Model &m = *m_avatarRig;
	// Animation nommée selon l'état, puis « idle », puis « stand ».
	const char *primary = AvatarAnimName(m_avatarState);
	for (const char *candidate : {primary, "idle", "stand"}) {
		for (const voxel::Animation &a : m.animations)
			if (a.name == candidate)
				return voxel::SamplePose(m, &a, m_animTime);
	}
	return voxel::AvatarPoseForRig(m_pose, m);
}

const Game::EntityVisual &Game::VisualOf(std::string_view kind, std::string_view skinId) {
	const std::string key = skinId.empty() ? std::string(kind) : std::format("{}|{}", kind, skinId);
	if (const auto it = m_entityVisuals.find(key); it != m_entityVisuals.end())
		return it->second;
	EntityVisual v;
	if (const EntityRig *known = m_content.FindEntityRig(kind)) {
		EntityRig chosen = *known;
		if (!skinId.empty())
			chosen.skin = skinId;
		const EntityRig *rig = &chosen;
		if (const auto mit = m_content.rigModels.find(rig->model); mit != m_content.rigModels.end())
			if (auto skin = m_content.EntitySkinImage(*rig); skin && skin->GetWidth() > 0) {
				v.model = mit->second;
				v.scale = rig->scale;
				v.yaw = rig->yaw * math::DEG2RAD;
				v.shader = {rig->rim, rig->emissive, rig->opacity, rig->pulse};
				if (v.model.boxUv)
					voxel::FitToTexture(v.model, skin->GetWidth(), skin->GetHeight());
				else if (v.model.unitHeight) // maillage de hauteur 1 : taille de la créature
					v.scale *= std::max(rig->height, 0.05f);
				v.handle = m_renderer->UploadModel(std::format("entity:{}", key), skin->ToRgba8(), skin->GetWidth(), skin->GetHeight());
				v.offset = rig->offset;
				v.center = v.model.Bounds().Center() * (1.f / std::max(v.model.unitsPerBlock, 1.f));
				for (int i = 1; i < v.model.Materials(); ++i) { // une image de moins que de matières : la dernière sert encore
					EntityRig other = *rig;
					if (!rig->materials.empty())
						other.skin = rig->materials[std::min(size_t(i) - 1, rig->materials.size() - 1)];
					const auto image = m_content.EntitySkinImage(other);
					v.materials.push_back(image && image->GetWidth() > 0 ? m_renderer->UploadModel(std::format("entity:{}#{}", key, i), image->ToRgba8(), image->GetWidth(), image->GetHeight()) : v.handle);
				}
			}
	}
	if (!v.handle && !kind.empty() && kind != "voxel:item")
		core::log::Warn("créature {} : modèle ou image introuvable", kind);
	return m_entityVisuals.emplace(key, std::move(v)).first->second;
}

voxel::MotionState Game::CreatureMotionState(ecs::Entity e) const {
	const auto *k = m_ecs.Get<voxel::Kind>(e);
	const auto *t = m_ecs.Get<voxel::Transform>(e);
	const auto *b = m_ecs.Get<voxel::Body>(e);
	if (!k || !t || !b)
		return voxel::MotionState::Idle;
	const CreaturePlan &plan = PlanOf(k->id);
	const auto *v = m_ecs.Get<voxel::Velocity>(e);
	const float speed = v ? std::sqrt(v->value.x * v->value.x + v->value.z * v->value.z) : 0.f;
	const int cx = math::FastFloor(t->position.x), cy = math::FastFloor(t->position.y), cz = math::FastFloor(t->position.z);
	const bool inLiquid = m_world && m_world->IsLoaded(cx, cy, cz) && m_content.blocks.Get(m_world->GetBlock(cx, cy, cz)).IsLiquid();
	if (inLiquid)
		return voxel::MotionState::Swim;
	if (plan.flies || (plan.bird && !b->onGround))
		return voxel::MotionState::Fly;
	if (!b->onGround) {
		const float vy = v ? v->value.y : 0.f;
		return vy > 0.55f ? voxel::MotionState::Jump : voxel::MotionState::Fall;
	}
	if (speed > std::max(0.25f, plan.speed * 1.12f))
		return voxel::MotionState::Sprint;
	if (speed > 0.25f)
		return voxel::MotionState::Walk;
	const auto hasTag = [&](std::string_view tag) { return std::ranges::find(plan.tags, tag) != plan.tags.end(); };
	const bool animal = hasTag("animal") || hasTag("passive");
	const bool unavailable = hasTag("hostile") || hasTag("undead") || hasTag("boss") || hasTag("aquatic") || plan.flies || plan.swims || plan.bird;
	const bool night = m_timeOfDay > 0.78f || m_timeOfDay < 0.22f;
	if (animal && !unavailable && night)
		return voxel::MotionState::Sleep;
	if (animal && !unavailable) { // broute / mange par moments quand il reste tranquille
		const float seed = float((e.Bits() * 2654435761u) & 0xFFFFu) / 65535.f;
		const float cycle = std::fmod(m_entityAnimTime * 0.085f + seed, 1.f);
		if (cycle < 0.22f)
			return voxel::MotionState::Eat;
	}
	return voxel::MotionState::Idle;
}

void Game::ReloadEntityModels() {
	for (const auto &[kind, v] : m_entityVisuals)
		if (v.handle) {
			for (const uint64_t other : v.materials)
				if (other != v.handle)
					m_renderer->ReleaseModel(other);
			m_renderer->ReleaseModel(v.handle);
		}
	m_entityVisuals.clear();
}

void Game::BuildAvatar(std::vector<voxel::ModelVertex> &out) {
	RefreshAvatarTexture();
	EnsureAvatarRig();
	const bool firstPerson = !m_avatarThirdPerson && m_cameraMode == CameraMode::FirstPerson && !m_cameraOverride;
	// Boîtes attachées (objets tenus, armure) : mêmes pour l'avatar procédural et le rig.
	std::vector<voxel::AvatarBox> extras;
	auto heldBox = [&](const ItemStack &s, bool rightHand, float row) {
		if (s.Empty() || m_avatarState == voxel::AvatarState::Ride) // les mains tiennent le volant
			return;
		const std::array<float, 4> side{64.f, row, 80.f, row + 16.f}, top{80.f, row, 96.f, row + 16.f};
		// En vue subjective, l'objet est un peu plus petit et avancé pour ne pas masquer l'écran.
		extras.push_back(voxel::AvatarHeldBox(rightHand, !IsBlockItem(s.id), side, top, firstPerson ? 0.56f : 1.f, firstPerson ? -0.14f : 0.f));
	};
	heldBox(Held(true), true, 0.f);
	heldBox(m_offhand, false, 16.f);
	using P = voxel::AvatarPart;
	auto armor = [&](ArmorSlot slot, std::initializer_list<P> parts, float inflate) {
		if (m_armor[size_t(slot)].Empty())
			return;
		const float u = 96.f + float(slot) * 8.f;
		for (P part : parts) {
			voxel::AvatarBox box = voxel::AvatarPartBox(part, inflate);
			for (auto &f : box.uv)
				f = {u + 1.f, 1.f, u + 7.f, 7.f};
			if (slot == ArmorSlot::Feet) // bottes : bas des jambes
				box.max.y = box.min.y + 0.24f;
			extras.push_back(box);
		}
	};
	armor(ArmorSlot::Head, {P::Head}, 0.05f);
	armor(ArmorSlot::Chest, {P::Body, P::ArmRight, P::ArmLeft}, 0.045f);
	armor(ArmorSlot::Legs, {P::LegRight, P::LegLeft}, 0.035f);
	armor(ArmorSlot::Feet, {P::LegRight, P::LegLeft}, 0.055f);
	if (firstPerson) // la tête (et ce qui s'y attache) est masquée en vue subjective
		std::erase_if(extras, [](const voxel::AvatarBox &b) { return b.part == P::Head; });

	// Avatar édité (rig) : forme + animations ; le maillage suit la pose à chaque image.
	if (m_avatarRig && !m_avatarRig->parts.empty()) {
		const std::vector<voxel::PartOffset> pose = AvatarRigPose();
		// Tête masquée en vue subjective.
		int headPart = -1;
		if (firstPerson)
			for (size_t i = 0; i < m_avatarRig->parts.size(); ++i)
				if (m_avatarRig->parts[i].name == "head") {
					headPart = int(i);
					break;
				}
		const bool headWasVisible = headPart >= 0 && m_avatarRig->parts[size_t(headPart)].visible;
		if (headPart >= 0)
			m_avatarRig->parts[size_t(headPart)].visible = false;
		std::vector<voxel::ModelVertex> verts;
		voxel::BuildModelMesh(*m_avatarRig, pose, verts);
		if (headPart >= 0)
			m_avatarRig->parts[size_t(headPart)].visible = headWasVisible;
		// Le rig (textureWidth 64) est posé sur l'atlas 128×64 : peau dans la moitié gauche.
		const float su = float(m_avatarRig->textureWidth) / 128.f;
		const float sv = float(m_avatarRig->textureHeight) / 64.f;
		for (voxel::ModelVertex &v : verts) {
			v.u *= su;
			v.v *= sv;
		}
		// Objets tenus et armure (UV déjà normalisés sur l'atlas 128×64).
		voxel::BuildAvatarExtrasMesh(*m_avatarRig, pose, extras, 128.f, 64.f, verts);
		out.insert(out.end(), verts.begin(), verts.end());
		return;
	}

	voxel::AvatarMeshOptions opt;
	opt.head = !firstPerson;
	opt.textureWidth = 128.f;
	opt.textureHeight = 64.f;
	if (!opt.head)
		opt.armThickness = 0.72f; // première personne : bras moins envahissants
	opt.extras = std::move(extras);
	std::vector<voxel::AvatarVertex> verts;
	verts.reserve(600);
	voxel::BuildAvatarMesh(m_pose, opt, verts);
	static_assert(sizeof(voxel::AvatarVertex) == sizeof(voxel::ModelVertex));
	const size_t first = out.size();
	out.resize(first + verts.size());
	std::memcpy(out.data() + first, verts.data(), verts.size() * sizeof(voxel::ModelVertex));
}

void Game::CollectLights(const math::FVector3 &eye, std::vector<voxel::PointLight> &out) {
	out.clear();
	std::vector<std::pair<float, voxel::PointLight>> all;
	m_ecs.MakeQuery<const voxel::LightEmitter, const voxel::Transform>().Each([&](const voxel::LightEmitter &l, const voxel::Transform &t) {
		if (!l.enabled || l.intensity <= 0)
			return;
		const math::FVector3 p = t.position + voxel::RotateYaw(l.offset, t.yaw);
		const float d = (p - eye).Length() - l.range;
		voxel::PointLight light;
		light.position = p;
		light.range = l.range;
		light.color = l.color;
		light.intensity = l.intensity;
		light.type = static_cast<voxel::PointLight::Type>(std::min<uint8_t>(l.type, 2));
		light.direction = voxel::RotateYaw(l.direction, t.yaw).Normalized();
		const float inner = std::cos(l.coneAngle * 0.7f * math::DEG2RAD);
		const float outer = std::cos(l.coneAngle * math::DEG2RAD);
		light.innerCos = inner;
		light.outerCos = outer;
		light.radius = 0.5f;
		all.push_back({d, light});
	});
	const size_t n = std::min(all.size(), voxel::kMaxPointLights);
	std::ranges::partial_sort(all, all.begin() + std::ptrdiff_t(n), {}, &std::pair<float, voxel::PointLight>::first);
	for (size_t i = 0; i < n; ++i)
		out.push_back(all[i].second);
}

void Game::CollectSounds(const math::FVector3 &listener, std::vector<SoundSource> &out) {
	out.clear();
	m_ecs.MakeQuery<const voxel::SoundEmitter, const voxel::Transform>().Each(
		[&](ecs::Entity e, const voxel::SoundEmitter &s, const voxel::Transform &t) {
			if (!s.enabled || s.sound.empty() || (t.position - listener).Length() > s.range * 1.1f)
				return;
			out.push_back({e.Bits(), s.sound, t.position, s.volume, s.range, s.loop});
		});
	for (const OneShot &o : m_oneShots) // sons ponctuels (portes, lampes, armure…)
		out.push_back({o.key, o.sound, o.position, o.volume, 24.f, false});
	for (const Ambient &a : m_ambients) // ambiances des plugins : sur l'auditeur, en fondu
		if (a.gain > 0.001f)
			out.push_back({a.key, a.sound, listener, a.volume * a.gain, 1000.f, a.loop, a.music});
}

void Game::SetPostEffect(std::string_view name, float strength) {
	if (m_options.sink) {
		m_options.sink->PostEffect(m_player, name, strength);
		return;
	}
	m_postEffects[std::string(name)] = std::clamp(strength, 0.f, 1.f);
}

void Game::PumpMeshes() {
	DIAG_ZONE("Game::PumpMeshes");
	m_world->DrainUnloaded(m_unloadScratch);
	m_world->DrainMeshes(m_meshScratch);
	if (!m_renderer)
		return; // serveur : rien à dessiner
	for (voxel::ChunkKey k : m_unloadScratch)
		m_renderer->RemoveChunk(k);
	for (voxel::MeshResult &r : m_meshScratch) {
		std::vector<voxel::ChunkVertex> opaque(r.mesh.opaque.size()), translucent(r.mesh.translucent.size());
		static_assert(sizeof(voxel::ChunkVertex) == sizeof(voxel::ChunkVertex));
		std::memcpy(opaque.data(), r.mesh.opaque.data(), opaque.size() * sizeof(voxel::ChunkVertex));
		std::memcpy(translucent.data(), r.mesh.translucent.data(), translucent.size() * sizeof(voxel::ChunkVertex));
		std::vector<voxel::DetailVertex> detail(r.mesh.detail.size());
		static_assert(sizeof(voxel::DetailVertex) == sizeof(voxel::DetailVertex));
		std::memcpy(detail.data(), r.mesh.detail.data(), detail.size() * sizeof(voxel::DetailVertex));
		m_renderer->QueueChunkMesh(r.key, r.coord * voxel::kChunkSize, std::move(opaque), std::move(translucent), std::move(detail));
	}
}

void Game::Save() {
	DIAG_ZONE("Game::Save");
	if (Remote())
		return; // le serveur enregistre
	Emit("world_save", Value()); // un plugin écrit ce qu'il gardait en mémoire
	(void)m_permissions.Save();
	if (const auto *t = m_ecs.Get<voxel::Transform>(m_player))
		m_world->Storage().SetMeta("player", std::format("{},{},{},{},{},{}", t->position.x, t->position.y, t->position.z, m_yaw, m_pitch,
														 m_flying ? 1 : 0));
	m_world->Storage().SetMeta("time", std::to_string(m_timeOfDay));
	m_world->Storage().SetMeta("weather", WeatherId(m_weather));
	m_world->Storage().SetMeta("season", std::to_string(m_season));
	m_world->Storage().SetMeta("snowPack", std::to_string(m_snowPack));
	m_world->Storage().SetMeta("weatherTimer", std::to_string(m_weatherTimer));
	SaveVitals();
	if (!m_options.headless) {
		std::string inv;
		auto put = [&](std::string_view slot, const ItemStack &st) {
			if (!st.Empty())
				inv += std::format("{}={}*{};", slot, m_content.ItemName(st.id), st.count);
		};
		for (size_t i = 0; i < m_slots.size(); ++i)
			put(std::to_string(i), m_slots[i]);
		for (size_t i = 0; i < m_armor.size(); ++i)
			put(std::format("a{}", i), m_armor[i]);
		put("o", m_offhand);
		m_world->Storage().SetMeta("inventory", inv);
		m_world->Storage().SetMeta("avatar", std::format("{},{}", voxel::SwimStyleId(m_swimStyle), int(m_cameraMode)));
	}
	m_worldSettings.playSeconds += double(m_tickCount - m_savedTick) / double(kTickRate);
	m_savedTick = m_tickCount;
	m_worldSettings.lastPlayed = NowText();
	if (!m_options.headless)
		m_worldSettings.Save(m_worldDir);
	m_world->SaveAll();
}

// ── Rendu ─────────────────────────────────────────────────────────────────
// Grille 3D autour de la caméra : opacité (ombres portées : les blocs opaques arrêtent la
// lumière, le feuillage/verre/eau la filtrent) et lumière des blocs propagée (feu, lave,
// lampes : niveau −1 par bloc, arrêtée par les blocs opaques — fonctionnalité vanilla:block_light).
// Refaite quand la caméra change de cellule (par pas de 4) ou quand le monde change, au plus
// dix fois par seconde.
void Game::UpdateLightVolume() {
	constexpr int kSize = kLightVolume;
	constexpr size_t kCells = size_t(kSize) * kSize * kSize;
	const math::IVec3 cell = math::FloorToInt(m_camera.position);
	const math::IVec3 center{(cell.x >> 2) * 4 + 2, (cell.y >> 2) * 4 + 2, (cell.z >> 2) * 4 + 2};
	const size_t chunks = m_world->LoadedChunkCount();
	const bool moved = center != m_lightCenter;
	if (!moved && (m_lightRevision == m_blockRevision && m_lightChunks == chunks))
		return;
	if (!moved && m_entityAnimTime - m_lightTime < 0.1f)
		return;
	DIAG_ZONE("Game::UpdateLightVolume");
	m_lightCenter = center;
	m_lightRevision = m_blockRevision;
	m_lightChunks = chunks;
	m_lightTime = m_entityAnimTime;
	m_lightOpacity.resize(kCells);
	m_lightLevel.assign(kCells, 0);
	static std::vector<uint32_t> queue;
	queue.clear();
	const bool blockLight = FeatureOn("vanilla:block_light");
	const math::IVec3 o = center - math::IVec3{kSize / 2, kSize / 2, kSize / 2};
	auto index = [](int x, int y, int z) { return size_t(y) * kSize * kSize + size_t(z) * kSize + size_t(x); };
	for (int y = 0; y < kSize; ++y)
		for (int z = 0; z < kSize; ++z)
			for (int x = 0; x < kSize; ++x) {
				const voxel::BlockId b = m_world->GetBlock(o.x + x, o.y + y, o.z + z);
				uint8_t op = 0, emit = 0;
				if (b != voxel::kAir) {
					switch (m_content.blocks.MaterialOf(b)) {
					case voxel::Material::Opaque: op = m_content.blocks.IsOpaque(b) ? 255 : m_content.blocks.Get(b).thickness < 16 ? 0 : 120; break;
					case voxel::Material::Cutout: op = m_content.blocks.Get(b).thickness < 16 || m_content.blocks.Get(b).cross ? 0 : 140; break; // feuillage : filtre
					case voxel::Material::Translucent: op = 90; break; // verre
					case voxel::Material::Liquid: op = 40; break;	   // eau / lave
					default: break;
					}
					emit = blockLight ? m_content.blocks.Get(b).light : uint8_t{0};
				}
				const size_t i = index(x, y, z);
				m_lightOpacity[i] = op;
				m_lightLevel[i] = emit;
				if (emit > 1)
					queue.push_back(uint32_t(i));
			}
	// Propagation en largeur : chaque cellule garde le plus fort niveau reçu.
	for (size_t head = 0; head < queue.size(); ++head) {
		const size_t i = queue[head];
		const uint8_t l = m_lightLevel[i];
		if (l <= 1)
			continue;
		const int x = int(i % kSize), z = int((i / kSize) % kSize), y = int(i / (size_t(kSize) * kSize));
		static constexpr int kN[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
		for (const auto &d : kN) {
			const int nx = x + d[0], ny = y + d[1], nz = z + d[2];
			if (nx < 0 || ny < 0 || nz < 0 || nx >= kSize || ny >= kSize || nz >= kSize)
				continue;
			const size_t j = index(nx, ny, nz);
			if (m_lightOpacity[j] == 255 || m_lightLevel[j] >= l - 1)
				continue;
			m_lightLevel[j] = uint8_t(l - 1);
			queue.push_back(uint32_t(j));
		}
	}
	// Lumière du ciel (créatures, objets, apparition des monstres).
	static std::vector<uint8_t> cost, open;
	cost.resize(kCells);
	open.resize(size_t(kSize) * kSize);
	const std::vector<uint8_t> &lc = m_content.meshContext->lightCost;
	for (int y = 0; y < kSize; ++y)
		for (int z = 0; z < kSize; ++z)
			for (int x = 0; x < kSize; ++x) {
				const size_t i = index(x, y, z);
				cost[i] = 0;
				if (m_lightOpacity[i]) {
					const voxel::BlockId b = m_world->GetBlock(o.x + x, o.y + y, o.z + z);
					cost[i] = b < lc.size() ? lc[b] : uint8_t{0};
				}
			}
	m_world->SkyColumns(o.x, o.z, kSize, o.y + kSize, open);
	m_lightSky.resize(kCells);
	voxel::SpreadSkyLight(cost, kSize, open, m_lightSky);
	static std::vector<uint8_t> light;
	light.resize(kCells);
	for (size_t i = 0; i < kCells; ++i)
		light[i] = uint8_t(std::min(255, int(m_lightLevel[i]) * 17));
	m_renderer->SetShadowVolume(m_lightOpacity, kSize, center.ToFloat(), blockLight ? std::span<const uint8_t>(light) : std::span<const uint8_t>{});
}

float Game::SkyLightNear(const math::FVector3 &p) const {
	const math::IVec3 q = math::FloorToInt(p) - m_lightCenter + math::IVec3{kLightVolume / 2, kLightVolume / 2, kLightVolume / 2};
	if (m_lightSky.empty() || q.x < 0 || q.y < 0 || q.z < 0 || q.x >= kLightVolume || q.y >= kLightVolume || q.z >= kLightVolume)
		return p.y >= float(m_world->SurfaceHeight(math::FastFloor(p.x), math::FastFloor(p.z))) - 1.f ? 1.f : 0.f;
	return float(m_lightSky[size_t(q.y) * kLightVolume * kLightVolume + size_t(q.z) * kLightVolume + size_t(q.x)]) / 15.f;
}

float Game::BlockLightNear(const math::FVector3 &p) const {
	if (m_lightLevel.empty())
		return 0.f;
	const math::IVec3 q = math::FloorToInt(p) - m_lightCenter + math::IVec3{kLightVolume / 2, kLightVolume / 2, kLightVolume / 2};
	if (q.x < 0 || q.y < 0 || q.z < 0 || q.x >= kLightVolume || q.y >= kLightVolume || q.z >= kLightVolume)
		return 0.f;
	return float(m_lightLevel[size_t(q.y) * kLightVolume * kLightVolume + size_t(q.z) * kLightVolume + size_t(q.x)]) / 15.f;
}

const Game::DroppedItem &Game::DroppedOf(ecs::Entity e, std::string_view props) {
	DroppedItem &d = m_droppedItems[e.Bits()];
	if (d.props != props) {
		d = {std::string(props), 0, 0};
		if (auto j = dataio::ParseJson(props)) {
			d.item = m_content.FindItem((*j.Value())["item"]->AsString());
			d.count = int((*j.Value())["count"]->AsInt(1));
		}
	}
	return d;
}

void Game::BlockExtent(voxel::BlockId id, math::FVector3 &lo, math::FVector3 &hi, uint8_t orient) const {
	const voxel::BlockDef &def = m_content.blocks.Get(id);
	if (def.thickness < 16)
		hi.y = float(def.thickness) / 16.f - 0.5f;
	if (def.boxes.empty())
		return;
	lo = {0.5f, 0.5f, 0.5f};
	hi = {-0.5f, -0.5f, -0.5f};
	for (const voxel::BlockBox &local : def.boxes) {
		const voxel::BlockBox b = voxel::RotateBox(local, orient);
		lo = {std::min(lo.x, b[0]), std::min(lo.y, b[1]), std::min(lo.z, b[2])};
		hi = {std::max(hi.x, b[3]), std::max(hi.y, b[4]), std::max(hi.z, b[5])};
	}
}

void Game::BlockParticles(const math::IVec3 &p, voxel::BlockId id, int count, float speed, float size, float life) {
	if (id == voxel::kAir || id >= m_content.blocks.Count())
		return;
	if (m_options.sink) {
		m_options.sink->Particles(p, id, count, speed, size, life);
		return;
	}
	const voxel::BlockDef &def = m_content.blocks.Get(id);
	math::FVector3 lo{-0.5f, -0.5f, -0.5f}, hi{0.5f, 0.5f, 0.5f};
	BlockExtent(id, lo, hi, m_world->GetOrient(p.x, p.y, p.z));
	const math::FVector3 c = p.ToFloat() + math::FVector3(0.5f);
	m_particles.Burst(c + lo, c + hi, def.layers, count, speed, size, life, def.light,
					  uint8_t(std::lround(std::max(SkyLightNear(c), SkyLightNear(c + math::FVector3{0.f, 1.f, 0.f})) * 15.f)));
}

voxel::SceneContent Game::BuildSceneContent(const math::FVector3 &eye, float daylight, float minLight, bool thirdPersonAvatar) {
	DIAG_ZONE("Game::BuildSceneContent");
	m_boxes.clear();
	m_sceneVertices.clear();
	m_sceneDraws.clear();
	m_sceneDetail.clear();
	const float now = m_entityAnimTime; // secondes d'affichage
	// Lumière reçue par un modèle : jour (ou bloc lumineux proche), comme les faces du terrain.
	auto tintAt = [&](const math::FVector3 &p) {
		const float block = BlockLightNear(p), sky = SkyLightNear(p);
		const float day = std::max(daylight * std::pow(sky, 1.4f), minLight);
		const float warm = std::pow(block, 1.7f) * 1.4f * (1.f - 0.75f * std::min(daylight, 1.f) * sky);
		return math::FVector4{day + warm, day + warm * 0.72f, day + warm * 0.42f, 1.f};
	};
	auto emitModel = [&](uint64_t handle, const math::FMatrix4 &world, const math::FVector4 &tint, size_t first,
						 const math::FVector4 &shader = {0.18f, 0.f, 1.f, 0.f}) {
		if (m_sceneVertices.size() > first)
			m_sceneDraws.push_back({handle, world, tint, shader, uint32_t(first), uint32_t(m_sceneVertices.size() - first)});
	};
	const auto &ctx3 = *m_content.meshContext;
	if (m_settings.showEntities && !m_options.preview) {
		std::vector<voxel::ModelVertex> verts;
		// Un modèle à plusieurs matières demande un dessin par image.
		const auto emitVisual = [&](const EntityVisual &v, std::span<const voxel::PartOffset> pose, const math::FMatrix4 &world, const math::FVector4 &tint) {
			for (size_t i = 0; i <= v.materials.size(); ++i) {
				voxel::BuildModelMesh(v.model, pose, verts, v.materials.empty() ? -1 : int(i));
				const size_t first = m_sceneVertices.size();
				m_sceneVertices.insert(m_sceneVertices.end(), verts.begin(), verts.end());
				emitModel(i == 0 ? v.handle : v.materials[i - 1], world, tint, first, v.shader);
			}
		};
		m_world->ForEachEntityNear(eye, std::clamp(m_settings.entityRenderRadius, 0, 6), [&](ecs::Entity e) {
			if (e == m_player || std::ranges::any_of(m_puppets, [&](const auto &p) { return p.second.player && p.second.entity == e; }))
				return;
			const auto *t = m_ecs.Get<voxel::Transform>(e);
			const auto *b = m_ecs.Get<voxel::Body>(e);
			const auto *k = m_ecs.Get<voxel::Kind>(e);
			if (!t || !b)
				return;
			const std::string_view kindId = k ? std::string_view(k->id) : std::string_view{};
			if (kindId == "voxel:item") { // objet au sol : petit bloc (ou image) qui tourne et flotte
				const auto *p = m_ecs.Get<voxel::Props>(e);
				const DroppedItem &d = DroppedOf(e, p ? std::string_view(p->json) : std::string_view{});
				if (!d.item)
					return;
				const float seed = float(e.Bits() % 97) * 0.4f;
				const float scale = float(m_content.features.Number("vanilla:block_drops", "itemScale", 0.28));
				const math::FVector3 at = t->position + math::FVector3{0.f, 0.06f + std::sin(now * 2.4f + seed) * 0.05f, 0.f};
				const auto sky = uint8_t(std::lround(SkyLightNear(t->position) * 15.f));
				const int copies = d.count >= 16 ? 3 : d.count >= 2 ? 2 : 1; // une pile se voit
				for (int c = 0; c < copies; ++c) {
					const math::FVector3 q = at + math::FVector3{float(c) * 0.06f, float(c) * 0.05f, float(c) * -0.05f};
					if (IsBlockItem(d.item))
						voxel::AppendBlockModel(ctx3, voxel::BlockId(d.item), q, scale, now * 1.6f + seed, m_sceneDetail, sky);
					else if (const ItemDef *def = m_content.Item(d.item); def && def->layer)
						voxel::AppendFlat(def->layer, q + math::FVector3{0.f, 0.08f, 0.f}, scale * 1.35f, now * 1.6f + seed, m_sceneDetail, sky);
				}
				return;
			}
			const auto *look = m_ecs.Get<voxel::Skin>(e);
			const EntityVisual &v = VisualOf(kindId, look ? std::string_view(look->id) : std::string_view{});
			if (!v.handle) { // aucun modèle : boîte de couleur
				const sdl3::Color c = KindColor(kindId);
				m_boxes.push_back({t->position, b->halfExtents, c.r, c.g, c.b, 255});
				return;
			}
			const auto *vel = m_ecs.Get<voxel::Velocity>(e);
			const float speed = vel ? std::sqrt(vel->value.x * vel->value.x + vel->value.z * vel->value.z) : 0.f;
			EntityMotion &mo = m_entityMotion[e.Bits()];
			const float dt = std::clamp(now - mo.last, 0.f, 0.1f);
			mo.last = now;
			const float target = std::clamp(speed / 1.4f, 0.f, 1.f);
			mo.amount += (target - mo.amount) * std::min(1.f, dt * 8.f);
			mo.phase += speed * dt * (speed > 2.4f ? 4.2f : 3.2f); // l'allure suit la distance parcourue
			const auto *growth = m_ecs.Get<voxel::Growth>(e);
			const float grown = growth ? growth->scale : 1.f;
			const voxel::MotionState state = CreatureMotionState(e);
			const voxel::Animation *asked = PlayedClipOf(e, v.model, now);
			const voxel::Animation *clip = asked ? asked : voxel::ClipFor(v.model, state);
			// Une animation demandée part de son début.
			const float clock = asked ? now - m_ecs.Get<voxel::PlayedClip>(e)->start : now;
			std::vector<voxel::PartOffset> pose = clip ? voxel::SamplePose(v.model, clip, clock) : std::vector<voxel::PartOffset>{};
			voxel::MotionInput in;
			in.walkPhase = mo.phase;
			in.walkAmount = clip ? 0.f : mo.amount;
			in.time = now;
			// La tête suit le joueur proche (sauf pendant le sommeil, le repos, le repas ou le vol).
			if (state != voxel::MotionState::Sleep && state != voxel::MotionState::Death &&
				state != voxel::MotionState::Eat && state != voxel::MotionState::Fly) {
				if (const math::FVector3 d = eye - (t->position + math::FVector3{0.f, b->halfExtents.y * 0.6f, 0.f}); d.LengthSq() < 64.f) {
					const float flat = std::sqrt(d.x * d.x + d.z * d.z);
					in.lookPitch = std::clamp(std::atan2(d.y, std::max(flat, 0.1f)) * math::RAD2DEG, -35.f, 35.f);
					// Lacet : le visage du rig est +Z, tourné par RotationY(yaw + PI + v.yaw).
					const float body = -v.yaw - math::PI - t->yaw; // inverse de la rotation du corps
					const math::FVector3 local = YawRotate(d, body);
					in.lookYaw = std::clamp(std::atan2(local.x, local.z) * math::RAD2DEG, -65.f, 65.f);
				}
			}
			if (clip)
				voxel::ApplyLook(v.model, in.lookPitch, in.lookYaw, pose);
			else
				voxel::ApplyMotion(v.model, in, pose);
			const voxel::VehicleDef *vehicle = VehicleOf(kindId);
			const auto chassis = vehicle ? m_vehicles.find(e.Bits()) : m_vehicles.end();
			const bool sprung = chassis != m_vehicles.end() && chassis->second.ready;
			if (sprung)
				voxel::PoseVehicleParts(*vehicle, chassis->second, v.model, v.scale, pose);
			// Rigs des plugins : face +Z ; le jeu fait face −Z → demi-tour.
			const math::FVector3 feet = t->position - math::FVector3{0, b->halfExtents.y - (sprung || !b->onGround ? 0.f : SlopeSink(t->position, b->halfExtents)), 0};
			const float units = std::max(v.model.unitsPerBlock, 1.f);
			const math::FVector3 &center = v.center;
			const voxel::PartOffset root = clip ? voxel::SampleRoot(*clip, clock) : voxel::PartOffset{};
			const math::FMatrix4 rootM = math::FMatrix4::Translation(root.position * (1.f / units)) * math::FMatrix4::Translation(center) *
										 RotationXYZ(root.rotation * math::DEG2RAD) * math::FMatrix4::Translation(-center);
			const math::FMatrix4 stand = sprung ? chassis->second.Pose(*vehicle, *t).Matrix() : math::FMatrix4::Translation(feet) * RotationY(t->yaw);
			const math::FMatrix4 world = stand * RotationY(math::PI + v.yaw) *
										 math::FMatrix4::Translation(v.offset * grown) * math::FMatrix4::Scale({v.scale * grown, v.scale * grown, v.scale * grown}) * rootM;
			math::FVector4 tint = tintAt(t->position);
			if (const auto hit = m_hurtTimes.find(e.Bits()); hit != m_hurtTimes.end() && now - hit->second < 0.25f) { // coup reçu : rouge
				tint.y *= 0.4f;
				tint.z *= 0.4f;
			}
			emitVisual(v, pose, world, tint);
		});
		// Cadavres : animation de mort (effondrement sur le flanc) puis disparition.
		for (const CorpseAnim &c : m_corpseAnims) {
			const float elapsed = now - c.start;
			if (elapsed < 0.f || elapsed > 2.5f)
				continue;
			const EntityVisual &v = VisualOf(c.kind, c.skin);
			if (!v.handle)
				continue;
			const voxel::Animation *clip = nullptr;
			for (const voxel::Animation &a : v.model.animations)
				if (a.name == "death")
					clip = &a;
			std::vector<voxel::PartOffset> pose = clip ? voxel::SamplePose(v.model, clip, elapsed) : std::vector<voxel::PartOffset>{};
			if (!clip) {
				voxel::MotionInput in;
				in.time = elapsed;
				voxel::ApplyMotion(v.model, in, pose);
			}
			const float units = std::max(v.model.unitsPerBlock, 1.f);
			const math::FVector3 &center = v.center;
			const math::FVector3 feet = c.center - math::FVector3{0.f, c.half.y, 0.f};
			const voxel::PartOffset root = clip ? voxel::SampleRoot(*clip, elapsed) : voxel::PartOffset{};
			const math::FMatrix4 rootM = math::FMatrix4::Translation(root.position * (1.f / units)) * math::FMatrix4::Translation(center) *
										 RotationXYZ(root.rotation * math::DEG2RAD) * math::FMatrix4::Translation(-center);
			const math::FMatrix4 world = math::FMatrix4::Translation(feet) * RotationY(c.yaw + math::PI + v.yaw) *
										 math::FMatrix4::Translation(v.offset) * math::FMatrix4::Scale({v.scale, v.scale, v.scale}) * rootM;
			emitVisual(v, pose, world, tintAt(c.center + math::FVector3{0.f, c.half.y * 0.5f, 0.f}));
		}
	}
	DrawAssemblies();
	DrawSwingingBlocks();
	// Fosses marines : un fond sombre remplace le ciel que l'eau laisserait voir, là où le vrai
	// fond n'est pas chargé ou se perd dans la brume. À 24 blocs sous la mer, la lumière du jour
	// n'arrive plus ; sous l'eau, le joueur voit le vrai fond.
	if (const voxel::BlockId ground = m_world->Terrain().Palette().stone; ground != voxel::kAir) {
		const uint16_t layer = m_content.blocks.Get(ground).layers[0];
		const int sea = m_world->Terrain().SeaLevel(), deep = sea - 24;
		const bool above = eye.y > float(sea) + 1.f;
		const int deepChunk = voxel::ChunkOfVoxel(0, deep, 0).y, size = voxel::kChunkSize, end = size - 1;
		m_world->ForEachChunk([&](const voxel::Chunk &chunk) {
			const math::IVec3 k = chunk.Coord();
			if (chunk.state != voxel::ChunkState::Ready)
				return;
			int y = k.y * size; // bas du chunk : dernière couche chargée
			if (above && k.y == deepChunk)
				y = deep;
			else if ((above && k.y < deepChunk) || float(y) > eye.y - 2.f * float(size) || m_world->IsLoaded(k.x * size, y - 1, k.z * size))
				return;
			const int ly = y - k.y * size;
			const std::array<voxel::BlockId, 5> probes{chunk.Get(8, ly, 8), chunk.Get(0, ly, 0), chunk.Get(end, ly, 0), chunk.Get(0, ly, end), chunk.Get(end, ly, end)};
			if (!std::ranges::any_of(probes, [&](voxel::BlockId b) { return b != voxel::kAir && m_content.blocks.Get(b).IsLiquid(); }))
				return;
			const math::FVector3 lo{float(k.x * size), float(y), float(k.z * size)};
			voxel::AppendShell(layer, lo, lo + math::FVector3{float(size), 0.1f, float(size)}, 0.f, m_sceneDetail, 2);
		});
	}
	// Météo : gouttes de pluie / flocons en quads texturés autour de la caméra (culling sous toit).
	{
		const float skyVis = std::clamp(SkyLightNear(eye) * 1.4f, 0.f, 1.f);
		const float strength = m_weatherIntensity * skyVis;
		if (strength > 0.02f && !m_options.preview && m_weather != WeatherKind::Clear && m_content.weatherRainLayer != 0xFFFF &&
			m_content.weatherSnowLayer != 0xFFFF) {
			const bool rain = m_weather == WeatherKind::Rain;
			const uint16_t layer = rain ? m_content.weatherRainLayer : m_content.weatherSnowLayer;
			const float density = std::clamp(float(m_content.features.Number("vanilla:weather", "density", 1)), 0.2f, 3.f);
			const int count = std::clamp(int((rain ? 760.f : 420.f) * strength * density), 1, 1100);
			const float radius = rain ? 12.f : 10.f;
			const float fall = rain ? 22.f : 3.2f;
			const float span = rain ? 18.f : 12.f;
			const math::FVector3 forward = m_camera.Forward();
			const math::FVector3 right{std::cos(m_camera.yaw), 0.f, std::sin(m_camera.yaw)};
			const math::FVector3 camUp = right.Cross(forward).Normalized();
			const math::FVector3 worldUp{0.f, 1.f, 0.f};
			const uint16_t faceLight = uint16_t(2 | ((0 | (15 << 4)) << 8)); // face +, ciel plein, sans lumière de bloc
			const float clock = m_entityAnimTime;
			const int seed = int((m_world->Config().seed >> 7) & 0x7fffffff);
			for (int i = 0; i < count; ++i) {
				const float hx = math::Hash01(i, 17, seed, 0x12345u);
				const float hz = math::Hash01(i, 31, seed, 0x6789Au);
				const float hy = math::Hash01(i, 47, seed, 0xBCDEFu);
				float x = eye.x + (hx * 2.f - 1.f) * radius, z = eye.z + (hz * 2.f - 1.f) * radius;
				const int gx = math::FastFloor(x), gz = math::FastFloor(z);
				float ground = eye.y - 10.f;
				if (m_world->IsLoaded(gx, math::FastFloor(eye.y), gz))
					ground = float(m_world->SurfaceHeight(gx, gz)) + 0.05f;
				const float t = std::fmod(hy * span - clock * fall, span);
				float y = ground + (t < 0.f ? t + span : t);
				if (y > eye.y + 10.f)
					continue;
				if (!rain) {
					x += std::sin(clock * 0.9f + hy * 21.f) * 0.22f;
					z += std::cos(clock * 0.7f + hx * 19.f) * 0.22f;
				}
				if ((math::FVector3{x, y, z} - eye).LengthSq() > radius * radius * 2.2f)
					continue;
				const float hw = rain ? 0.44f : 0.22f, hh = rain ? 0.52f : 0.22f;
				const math::FVector3 rv = right * hw, uv = (rain ? worldUp : camUp) * hh;
				auto push = [&](const math::FVector3 &p, float u, float v2) {
					m_sceneDetail.push_back({p.x, p.y, p.z, u, v2, layer, faceLight});
				};
				push({x - rv.x - uv.x, y - rv.y - uv.y, z - rv.z - uv.z}, 0.f, 1.f);
				push({x + rv.x - uv.x, y + rv.y - uv.y, z + rv.z - uv.z}, 1.f, 1.f);
				push({x + rv.x + uv.x, y + rv.y + uv.y, z + rv.z + uv.z}, 1.f, 0.f);
				push({x - rv.x + uv.x, y - rv.y + uv.y, z - rv.z + uv.z}, 0.f, 0.f);
			}
		}
	}
	// Particules et fissures du bloc en cours de minage.
	{
		const math::FVector3 forward = m_camera.Forward();
		const math::FVector3 right = forward.Cross({0.f, 1.f, 0.f}).Normalized();
		m_particles.BuildMesh(right, right.Cross(forward), m_sceneDetail);
		if (m_miningProgress > 0.02f && m_target && m_target->block == m_miningBlock && FeatureOn("vanilla:break_particles")) {
			const size_t stage = std::min(size_t(m_miningProgress * 10.f), m_content.crackLayers.size() - 1);
			math::FVector3 lo{-0.5f, -0.5f, -0.5f}, hi{0.5f, 0.5f, 0.5f};
			BlockExtent(m_world->GetBlock(m_miningBlock.x, m_miningBlock.y, m_miningBlock.z), lo, hi,
						m_world->GetOrient(m_miningBlock.x, m_miningBlock.y, m_miningBlock.z));
			const math::FVector3 c = m_miningBlock.ToFloat() + math::FVector3(0.5f);
			voxel::AppendShell(m_content.crackLayers[stage], c + lo, c + hi, 0.004f, m_sceneDetail);
		}
	}
	// Avatar du joueur (skin animée) — à la première personne, la caméra est sur le visage :
	// corps, bras, jambes et objets tenus visibles, sans la tête. L'aperçu du menu n'en a pas.
	if (const auto *t = m_ecs.Get<voxel::Transform>(m_player); t && !m_options.preview) {
		const size_t first = m_sceneVertices.size();
		const bool wasThird = m_avatarThirdPerson;
		m_avatarThirdPerson = thirdPersonAvatar;
		BuildAvatar(m_sceneVertices);
		m_avatarThirdPerson = wasThird;
		if (!m_avatarModelHandle && !m_avatarAtlas.empty())
			m_avatarModelHandle = m_renderer->UploadModel(std::format("avatar:{}", ++m_avatarAtlasRevision), m_avatarAtlas, 128, 64);
		const bool rig = m_avatarRig && !m_avatarRig->parts.empty();
		// Rig édité (comme ceux des plugins) : modélisé face à +Z, le joueur regarde vers −Z. Le demi-tour
		// est fait en premier : l'inclinaison du corps (nage, vol) reste dans le sens du joueur.
		const auto *standing = m_ecs.Get<voxel::Body>(m_player);
		const float sink = thirdPersonAvatar && standing && standing->onGround && !m_riding && !m_seat && !m_bed && m_playerGravity > 0.f ? SlopeSink(t->position, standing->halfExtents) : 0.f;
		const float flip = m_flip * m_flip * (3.f - 2.f * m_flip) * math::PI; // gravité inversée : tête en bas
		const math::FMatrix4 body = math::FMatrix4::Translation(m_bodyOrigin + math::FVector3{0.f, sink, 0.f}) * RotationY(m_bodyYaw) *
									(m_riding ? RotationXYZ({m_riding->pitch, 0.f, 0.f}) * RotationXYZ({0.f, 0.f, m_riding->roll}) : RotationXYZ({0.f, 0.f, flip}));
		const math::FMatrix4 model = rig ? body * math::FMatrix4::Translation(m_pose.rootOffset) * RotationXYZ(m_pose.rootRotation) * RotationY(math::PI) : body;
		emitModel(m_avatarModelHandle, model, tintAt(t->position), first);
	}
	// Autres joueurs : même dessin que le joueur local, avec leur apparence, leur posture et leurs objets.
	for (auto &[id, p] : m_puppets) {
		const auto *t = m_ecs.Get<voxel::Transform>(p.entity);
		if (!p.player || !t || (t->position - eye).Length() > 96.f)
			continue;
		ItemStack heldNow = p.held ? ItemStack{p.held, 1} : ItemStack{}, offNow = p.offhand ? ItemStack{p.offhand, 1} : ItemStack{};
		std::array<ItemStack, size_t(ArmorSlot::Count)> armorNow{};
		for (size_t a = 0; a < armorNow.size() && a < p.armor.size(); ++a)
			armorNow[a] = p.armor[a] ? ItemStack{p.armor[a], 1} : ItemStack{};
		CameraMode view = CameraMode::ThirdBack;
		auto exchange = [&] { // les champs de l'avatar, le temps du dessin
			std::swap(m_player, p.entity);
			std::swap(m_slots[size_t(m_hotbarIndex) % kHotbarSlots], heldNow);
			std::swap(m_offhand, offNow);
			std::swap(m_armor, armorNow);
			std::swap(m_pose, p.pose);
			std::swap(m_avatarState, p.state);
			std::swap(m_animTime, p.animTime);
			std::swap(m_avatarTextureKey, p.textureKey);
			std::swap(m_avatarAtlas, p.atlas);
			std::swap(m_avatarModelHandle, p.model);
			std::swap(m_cameraMode, view);
		};
		const size_t first = m_sceneVertices.size();
		exchange();
		BuildAvatar(m_sceneVertices);
		if (!m_avatarModelHandle && !m_avatarAtlas.empty())
			m_avatarModelHandle = m_renderer->UploadModel(std::format("avatar:{}", ++m_avatarAtlasRevision), m_avatarAtlas, 128, 64);
		const uint64_t handle = m_avatarModelHandle;
		const voxel::AvatarPose pose = m_pose;
		exchange();
		const bool rig = m_avatarRig && !m_avatarRig->parts.empty();
		// Assis dans un véhicule : le corps penche avec lui.
		math::FMatrix4 lean = RotationXYZ({0.f, 0.f, p.flipped ? math::PI : 0.f});
		float facing = t->yaw;
		if (p.state == voxel::AvatarState::Ride) {
			float nearest = 4.f;
			for (const auto &[bits, state] : m_vehicles)
				if (const auto *on = m_ecs.Get<voxel::Transform>(ecs::Entity::FromBits(bits)); on && (on->position - t->position).LengthSq() < nearest) {
					nearest = (on->position - t->position).LengthSq();
					facing = on->yaw;
					lean = RotationXYZ({state.pitch, 0.f, 0.f}) * RotationXYZ({0.f, 0.f, state.roll});
				}
		}
		const auto *puppetBody = m_ecs.Get<voxel::Body>(p.entity);
		const float sink = puppetBody && p.speed < 12.f && (p.state == voxel::AvatarState::Stand || p.state == voxel::AvatarState::Walk) ? SlopeSink(t->position, puppetBody->halfExtents) : 0.f;
		const math::FMatrix4 body = math::FMatrix4::Translation(t->position + math::FVector3{0.f, sink + (p.crouching ? (p.flipped ? -0.15f : 0.15f) : 0.f), 0.f}) * RotationY(facing) * lean;
		const math::FMatrix4 model = rig ? body * math::FMatrix4::Translation(pose.rootOffset) * RotationXYZ(pose.rootRotation) * RotationY(math::PI) : body;
		emitModel(handle, model, tintAt(t->position), first);
	}
	return {m_sceneVertices, m_sceneDraws, m_sceneDetail};
}

void Game::Render(app::Application &ctx) {
	DIAG_ZONE("Game::Render");
	const float sunAngle = (m_timeOfDay - 0.25f) * math::TAU;
	const float sunH = std::sin(sunAngle); // −1 minuit, 1 midi
	const float sun = sunH * 0.5f + 0.5f;
	const float daylight = std::clamp(0.18f + sun * 1.1f, 0.18f, 1.f);
	const float weatherI = m_weatherIntensity;
	const bool raining = m_weather == WeatherKind::Rain, snowing = m_weather == WeatherKind::Snow;
	const float overcast = weatherI * (raining ? 1.f : snowing ? 0.9f : 0.f);
	const float weatherDay = 1.f - (raining ? 0.26f : snowing ? 0.12f : 0.f) * weatherI;
	const auto mix4 = [](math::FVector4 a, math::FVector4 b, float t) {
		return math::FVector4{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.f};
	};
	const auto sstep = [](float a, float b, float x) {
		const float t = std::clamp((x - a) / std::max(b - a, 1e-5f), 0.f, 1.f);
		return t * t * (3.f - 2.f * t);
	};
	voxel::SceneParams params;
	params.daylight = std::clamp(daylight * weatherDay * m_settings.brightness, 0.05f, 1.6f);
	// Ciel : nuit → jour, teinte chaude à l'aube/au crépuscule, gris sous la météo.
	const float day = sstep(-0.12f, 0.28f, sunH);
	const float twilight = (1.f - sstep(0.f, 0.34f, std::fabs(sunH))) * std::clamp(day * 1.2f, 0.f, 1.f);
	math::FVector4 horizon = mix4({0.035f, 0.045f, 0.095f, 1.f}, {0.58f, 0.76f, 0.97f, 1.f}, day);
	math::FVector4 zenith = mix4({0.008f, 0.012f, 0.035f, 1.f}, {0.20f, 0.44f, 0.88f, 1.f}, day);
	horizon = mix4(horizon, {0.98f, 0.55f, 0.34f, 1.f}, twilight * 0.55f);
	zenith = mix4(zenith, {0.34f, 0.30f, 0.58f, 1.f}, twilight * 0.28f);
	math::FVector4 ground = mix4({0.05f, 0.07f, 0.12f, 1.f}, {0.34f, 0.43f, 0.58f, 1.f}, day);
	if (overcast > 0.001f) {
		const math::FVector4 oh = mix4({0.08f, 0.10f, 0.14f, 1.f}, snowing ? math::FVector4{0.64f, 0.69f, 0.77f, 1.f} : math::FVector4{0.50f, 0.54f, 0.60f, 1.f}, day);
		const math::FVector4 oz = mix4({0.04f, 0.05f, 0.08f, 1.f}, snowing ? math::FVector4{0.40f, 0.46f, 0.56f, 1.f} : math::FVector4{0.28f, 0.32f, 0.40f, 1.f}, day);
		horizon = mix4(horizon, oh, overcast * 0.80f);
		zenith = mix4(zenith, oz, overcast * 0.85f);
		ground = mix4(ground, {0.20f, 0.23f, 0.28f, 1.f}, overcast * 0.6f);
	}
	params.skyHorizonColor = horizon;
	params.skyZenithColor = zenith;
	params.skyGroundColor = ground;
	params.skyColor = horizon;
	math::FVector3 sunDir{std::cos(sunAngle) * 0.78f, sunH, 0.32f};
	if (sunDir.LengthSq() > 1e-6f)
		sunDir = sunDir.Normalized();
	params.sunDirection = {sunDir.x, sunDir.y, sunDir.z, 0.f};
	const float sunVisible = std::clamp((sunH + 0.06f) / 0.24f, 0.f, 1.f) * (1.f - 0.85f * overcast);
	params.sunColor = mix4({1.f, 0.60f, 0.32f, 1.f}, {1.f, 0.95f, 0.82f, 1.f}, sstep(0.05f, 0.35f, sunH));
	params.sunColor.w = sunVisible;
	const float night = 1.f - day;
	params.moonColor = {0.78f, 0.85f, 1.f, std::clamp(night * 1.2f, 0.f, 1.f) * (1.f - 0.75f * overcast)};
	params.starIntensity = sstep(0.35f, 0.9f, night) * (1.f - 0.85f * overcast);
	const float cloudLayer = m_content.skyCloudLayer == 0xFFFF ? -1.f : float(m_content.skyCloudLayer);
	params.cloudParams = {cloudLayer, std::clamp(0.50f + 0.50f * overcast, 0.f, 1.f), 2.2f, 0.015f};
	if (m_dimension.sky) {
		const math::FVector3 c = m_dimension.fog.value_or(*m_dimension.sky);
		params.skyHorizonColor = {c.x, c.y, c.z, 1.f};
		params.skyZenithColor = {m_dimension.sky->x, m_dimension.sky->y, m_dimension.sky->z, 1.f};
		params.skyGroundColor = {c.x * 0.55f, c.y * 0.55f, c.z * 0.55f, 1.f};
		params.skyColor = {c.x, c.y, c.z, 1.f};
	}
	if (!m_dimension.sun)
		params.sunColor.w = params.moonColor.w = 0.f;
	if (!m_dimension.clouds)
		params.cloudParams.x = -1.f;
	if (!m_dimension.stars)
		params.starIntensity = 0.f;
	if (!m_dimension.skyLight)
		params.daylight = 0.f;
	params.minLight = std::max(m_dimension.minLight, 0.045f);
	params.fogEnd = float(m_world->Config().viewDistance) * voxel::kChunkSize * (1.f - (raining ? 0.30f : snowing ? 0.12f : 0.f) * weatherI);
	if (m_dimension.fogDistance > 0.f)
		params.fogEnd = std::min(params.fogEnd, m_dimension.fogDistance);
	params.fogStart = params.fogEnd * std::clamp(m_settings.fogStart * (1.f - 0.15f * weatherI), 0.05f, 0.98f);
	params.lodInterval = std::max(m_settings.textureLodInterval, 1.f);
	params.reflectionBounces = std::max(m_settings.reflectionBounces, 0.f);
	// Le personnage ne voit pas à travers les blocs opaques : la tête dans un bloc
	// plein n'affiche que du noir.
	{
		const int ex = math::FastFloor(m_camera.position.x), ey = math::FastFloor(m_camera.position.y), ez = math::FastFloor(m_camera.position.z);
		if (m_world->IsLoaded(ex, ey, ez)) {
			const voxel::BlockId head = m_world->GetBlock(ex, ey, ez);
			params.blackout = head != voxel::kAir && m_content.blocks.IsOpaque(head);
			const auto water = [&](int y) {
				const voxel::BlockDef &d = m_content.blocks.Get(m_world->GetBlock(ex, y, ez));
				return d.IsLiquid() && !d.HasTag("hot");
			};
			if (water(ey)) {
				int top = ey;
				while (top < ey + 64 && water(top + 1))
					++top;
				params.underwater = true;
				params.waterSurface = float(top + 1);
			}
		}
	}
	CollectLights(m_camera.position, params.lights);
	UpdateLightVolume();
	params.time = m_entityAnimTime;
	params.sunShadowSteps = m_settings.sunShadows ? 20 : 0;
	if (SeasonsOn())
		params.season = {m_season, m_snowNear, SeasonFoliage(m_season)};
	const voxel::SceneContent content = BuildSceneContent(m_camera.position, params.daylight, params.minLight, false);
	std::optional<voxel::BoxInstance> outline;
	if (m_target) {
		math::FVector3 lo{-0.5f, -0.5f, -0.5f}, hi{0.5f, 0.5f, 0.5f};
		BlockExtent(m_world->GetBlock(m_target->block.x, m_target->block.y, m_target->block.z), lo, hi,
					m_world->GetOrient(m_target->block.x, m_target->block.y, m_target->block.z));
		const math::FVector3 center = m_target->block.ToFloat() + math::FVector3(0.5f) + (lo + hi) * 0.5f;
		outline = voxel::BoxInstance{center, (hi - lo) * 0.5f + math::FVector3(0.002f), 20, 20, 20, 230};
	}
	m_renderer->Render(ctx.Commands(), ctx.SceneColor(), ctx.SceneDepth(), ctx.Aspect(), m_camera, params, m_boxes, outline ? &*outline : nullptr,
					  content);

	// ── Post-traitement plein écran ──────────────────────────────────────
	voxel::PostParams post;
	post.effects2.y = float(m_tickCount) / 60.f; // temps (ondulations)
	post.effects2.z = float(ctx.Width());
	post.effects2.w = float(ctx.Height());
	{
		const int ex = math::FastFloor(m_camera.position.x), ey = math::FastFloor(m_camera.position.y), ez = math::FastFloor(m_camera.position.z);
		if (m_world->IsLoaded(ex, ey, ez)) {
			const voxel::BlockId hb = m_world->GetBlock(ex, ey, ez);
			const voxel::BlockDef &hd = m_content.blocks.Get(hb);
			if (hd.IsLiquid()) {
				if (hd.HasTag("hot")) {
					post.effects.y = 1.f; // lave : chaleur
					post.effects2.x = 1.f;
				} else {
					post.effects.x = 1.f;								   // eau : sous-marin
					post.effects2.x = std::clamp(1.f - m_air / 4.f, 0.f, 1.f); // l'air manque : asphyxie
				}
			} else if (m_world->PointInSolid(m_camera.position)) {
				post.effects2.x = 1.f;			  // tête dans une boîte de collision (porte, dalle…)
			} else if (hd.HasTag("hot")) {
				post.effects.y = 1.f;			  // magma : chaleur
			}
		}
		// Éblouissement : source forte dans le champ de vision.
		const math::FVector3 fwd = m_camera.Forward();
		for (const voxel::PointLight &l : params.lights) {
			const math::FVector3 dir = (l.position - m_camera.position).Normalized();
			const float cosAng = dir.x * fwd.x + dir.y * fwd.y + dir.z * fwd.z;
			if (cosAng > 0.6f) {
				post.effects.z = std::clamp((cosAng - 0.6f) / 0.4f * std::min(l.intensity * 0.5f, 1.f), 0.f, 1.f);
				break;
			}
		}
	}
	// Effets définis par les plugins (ils peuvent amplifier les effets).
	auto scriptEffect = [&](const char *name) -> float {
		const auto it = m_postEffects.find(name);
		return it == m_postEffects.end() ? 0.f : it->second;
	};
	post.effects.x = std::max(post.effects.x, scriptEffect("underwater"));
	post.effects.y = std::max(post.effects.y, scriptEffect("heat"));
	post.effects.z = std::max(post.effects.z, scriptEffect("glare"));
	post.effects.w = std::max(post.effects.w, scriptEffect("stun"));
	post.effects2.x = std::max(post.effects2.x, scriptEffect("suffocate"));
	m_renderer->PostProcess(ctx.Commands(), ctx.SceneColor().Get(), ctx.PostColor().Get(), post);
}

} // namespace voxelia
