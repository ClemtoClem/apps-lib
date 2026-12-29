// Dimensions : plusieurs mondes dans une même sauvegarde. Le moteur ouvre, enregistre et
// remplace les mondes ; ce qu'ils contiennent et la façon d'y entrer sont des règles des plugins
// (world/dimensions/, voxel.generator, player.travel).
#include <format>

#include <core/hash.hpp>
#include <core/log.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/game/game.hpp"

namespace voxelia {

namespace {

std::optional<math::FVector3> ColorOf(const dataio::NodePtr &j) {
	if (!j || !j->IsArray() || j->Size() < 3)
		return std::nullopt;
	return math::FVector3{(*j)[size_t(0)]->AsFloat() / 255.f, (*j)[size_t(1)]->AsFloat() / 255.f, (*j)[size_t(2)]->AsFloat() / 255.f};
}

} // namespace

std::string Game::MainDimension() const {
	const std::string_view id = m_content.plugins.Config()->At("world.dimension")->AsString();
	return id.empty() ? std::string("world") : std::string(id);
}

std::optional<Dimension> Game::FindDimension(std::string_view id) const {
	Dimension d;
	d.id = d.label = std::string(id);
	const auto it = m_content.contentDefs.find("dimension:" + d.id);
	if (it == m_content.contentDefs.end())
		return d.id == MainDimension() ? std::optional(d) : std::nullopt;
	const dataio::Node &j = *it->second;
	const std::string plugin = d.id.substr(0, d.id.find(':'));
	d.label = std::string(j["displayName"]->AsString(d.id));
	if (const std::string_view g = j["generator"]->AsString(); !g.empty())
		d.generator = voxel::BlockRegistry::Qualify(g, plugin);
	d.sky = ColorOf((*j["sky"])["color"]);
	d.fog = ColorOf((*j["sky"])["fog"]);
	d.sun = (*j["sky"])["sun"]->AsBool(true);
	d.clouds = (*j["sky"])["clouds"]->AsBool(true);
	d.stars = (*j["sky"])["stars"]->AsBool(true);
	d.fogDistance = (*j["sky"])["fogDistance"]->AsFloat(0.f);
	if (const dataio::NodePtr t = (*j["time"])["fixed"]; t->IsNumber())
		d.fixedTime = t->AsFloat();
	d.skyLight = (*j["light"])["sky"]->AsBool(true);
	d.minLight = (*j["light"])["ambient"]->AsFloat(d.minLight);
	d.gravity = (*j["physics"])["gravity"]->AsFloat(1.f);
	return d;
}

bool Game::OpenDimension(const std::string &id) {
	DIAG_ZONE("Game::OpenDimension");
	const auto found = FindDimension(id);
	if (!found)
		return false;
	const bool main = id == MainDimension();
	voxel::WorldConfig cfg;
	cfg.directory = m_worldDir;
	cfg.seed = m_worldSettings.seed;
	cfg.terrain = m_worldSettings.Terrain();
	if (!main) {
		std::string folder = id;
		std::ranges::replace(folder, ':', '_');
		cfg.directory = m_worldDir / "dimensions" / folder;
		cfg.seed = core::Mix64(m_worldSettings.seed ^ core::HashString(id)) % 1'000'000'000;
		cfg.terrain = {};
		cfg.terrain.type = voxel::GeneratorType::Empty;
		cfg.terrain.creatures = cfg.terrain.trees = false;
		cfg.terrain.script = found->generator;
	}
	cfg.remote = Remote();
	cfg.terrainContent = m_content.plugins.Config()->Get("terrain");
	cfg.structures = [this](std::string_view name) { return m_content.plugins.FindStructure(name); };
	for (const voxel::PluginInfo &m : m_content.plugins.Plugins())
		cfg.lateBlocks.insert(cfg.lateBlocks.end(), m.addedBlocks.begin(), m.addedBlocks.end());
	auto world = std::make_unique<voxel::World>(m_content.blocks, m_ecs, m_pool, cfg);
	if (!world->Open())
		return false;
	m_world = std::move(world);
	m_dimension = *found;
	m_worldSettings.dimension = main ? std::string() : id;
	if (m_content.SyncNewBlocks()) // blocs d'un plugin absent, recréés pour ne pas être perdus
		if (m_renderer)
			m_content.UploadTextures(*m_renderer);
	ApplySettings();
	m_world->SetMeshContext(m_content.meshContext);
	m_content.plugins.SyncToDatabase(m_world->Storage());
	// Paramètres effectifs des plugins → table `config` (lus par voxel.setting et content.config).
	for (const voxel::PluginInfo &plugin : m_content.plugins.Plugins())
		for (const voxel::PluginSetting &st : plugin.settings) {
			const dataio::NodePtr v = m_pluginSettings.Get(plugin, st);
			m_world->Storage().SetConfig(std::format("{}.{}", plugin.id, st.id), v->IsString() ? std::string(v->AsString()) : dataio::WriteJson(v, -1), plugin.id);
		}
	m_world->onBlockChanged = [this](const math::IVec3 &p, voxel::BlockId oldId, voxel::BlockId newId) {
		++m_blockRevision; // lumière à recalculer
		if (Remote())
			return;
		if (onBlock)
			onBlock(p, newId);
		// Une couche de neige ou de feuilles ne tient pas dans le vide.
		if (!m_content.blocks.IsOpaque(newId))
			if (const voxel::BlockId above = m_world->GetBlock(p.x, p.y + 1, p.z); above != voxel::kAir && m_content.blocks.Get(above).thickness < 16)
				m_world->SetBlock(p.x, p.y + 1, p.z, voxel::kAir);
		// Les liquides changent sans arrêt : pas de ligne au journal pour chaque goutte.
		if (m_content.blocks.Get(oldId).IsLiquid() || m_content.blocks.Get(newId).IsLiquid())
			return;
		m_world->Storage().LogEvent(m_tickCount, voxel::MakeChunkKey(voxel::ChunkOfVoxel(p.x, p.y, p.z)),
									newId == voxel::kAir ? "block_broken" : "block_placed", "game",
									std::format("{},{},{} {} -> {}", p.x, p.y, p.z, m_content.blocks.Get(oldId).name, m_content.blocks.Get(newId).name));
	};
	return true;
}

bool Game::Travel(std::string_view id, std::optional<math::FVector3> at) {
	if (m_options.preview || !FindDimension(id))
		return false;
	if (m_options.headless && id != m_dimension.id) { // un serveur n'ouvre qu'un monde à la fois
		Notify(i18n::Msg("game.travel.server_closed"), m_ui.Style().warning);
		return false;
	}
	if (id == m_dimension.id) { // déjà là : simple déplacement
		if (at)
			Teleport(*at);
		return true;
	}
	m_travel = TravelRequest{std::string(id), at};
	return true;
}

void Game::DoTravel(const TravelRequest &request) {
	DIAG_ZONE("Game::DoTravel");
	const std::string from = m_dimension.id;
	CloseSlots();
	Dismount();
	StandUp();
	StopMining();
	if (m_options.persistent)
		Save();
	m_world->CloseAll();
	// Ce qui ne suit pas le joueur : objets lancés, projectiles, effets visuels.
	std::vector<ecs::Entity> strays;
	m_ecs.MakeQuery<voxel::Transform>().Each([&](ecs::Entity e, voxel::Transform &) {
		if (e != m_player)
			strays.push_back(e);
	});
	for (const ecs::Entity e : strays)
		m_ecs.Despawn(e);
	if (auto *cell = m_ecs.Get<voxel::GridCell>(m_player))
		*cell = {};
	m_particles.Clear();
	m_scheduledTicks.clear();
	m_droppedItems.clear();
	m_assemblies.clear();
	m_swingingBlocks.clear();
	m_entityMotion.clear();
	ForgetNpcs(true);
	m_entityEffects.clear();
	m_spins.clear();
	m_highlights.clear();
	m_target.reset();
	if (m_renderer)
		m_renderer->Clear();
	if (!OpenDimension(request.id)) {
		core::log::Error("dimension « {} » impossible à ouvrir", request.id);
		Say(i18n::Msg("game.travel.closed"), m_ui.Style().danger);
		if (!OpenDimension(from))
			return;
	}
	++m_blockRevision;
	m_lightCenter = {INT32_MIN, 0, 0};
	m_lightLevel.clear(); // la lumière de l'ancienne dimension ne vaut plus rien ici
	m_lightSky.clear();
	m_featureRevision = UINT64_MAX;
	const std::string saved = m_world->Storage().GetMeta("player");
	SetupScriptGenerator(false);
	math::FVector3 at = SpawnPoint();
	if (request.at) {
		at = *request.at;
	} else if (const auto parts = String(saved).Split(','); !saved.empty() && parts.size() >= 3) {
		at = {std::strtof(parts[0].c_str(), nullptr), std::strtof(parts[1].c_str(), nullptr), std::strtof(parts[2].c_str(), nullptr)};
	}
	if (m_dimension.id != request.id)
		return;
	Teleport(at);
	m_fallStartY = at.y;
	m_playerGravity = 1.f;
	if (m_dimension.fixedTime)
		m_timeOfDay = *m_dimension.fixedTime;
	m_worldLoadEmitted = false;
	m_arrivedFrom = from;
	Say(m_dimension.label, m_ui.Style().accent);
	if (m_options.persistent)
		m_worldSettings.Save(m_worldDir);
}

} // namespace voxelia
