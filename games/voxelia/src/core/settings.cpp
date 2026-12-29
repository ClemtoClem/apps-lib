// Voxelia — persistance des réglages globaux, des réglages de monde et des paramètres de plugins.
#include <algorithm>
#include <chrono>
#include <format>

#include <core/text_break.hpp>
#include <core/string.hpp>

#include "voxelia/core/settings.hpp"

namespace voxelia {

namespace {
/// Lecture/écriture symétriques d'un champ (évite de dupliquer la liste des clés) ; un nombre vient avec son réglage.
template <typename Fn> void VisitSettings(Settings &s, Fn &&f) {
	f("viewDistance", s.viewDistance, parameters::graphics::kViewDistance);
	f("verticalDistance", s.verticalDistance, parameters::graphics::kVerticalDistance);
	f("fov", s.fov, parameters::graphics::kFov);
	f("vsync", s.vsync);
	f("fogStart", s.fogStart, parameters::graphics::kFogStart);
	f("brightness", s.brightness, parameters::graphics::kBrightness);
	f("showEntities", s.showEntities);
	f("entityRenderRadius", s.entityRenderRadius, parameters::graphics::kEntityRenderRadius);
	f("maxEntities", s.maxEntities, parameters::graphics::kMaxEntities);
	f("textureLodInterval", s.textureLodInterval, parameters::graphics::kTextureLodInterval);
	f("reflectionBounces", s.reflectionBounces, parameters::graphics::kReflectionBounces);
	f("connectedGlass", s.connectedGlass);
	f("sunShadows", s.sunShadows);
	f("sensitivityMilli", s.sensitivity, parameters::controls::kSensitivity);
	f("invertY", s.invertY);
	f("flySpeed", s.flySpeed, parameters::controls::kFlySpeed);
	f("sprintFlySpeed", s.sprintFlySpeed, parameters::controls::kSprintFlySpeed);
	f("masterVolume", s.masterVolume, parameters::audio::kMasterVolume);
	f("musicVolume", s.musicVolume, parameters::audio::kMusicVolume);
	f("effectsVolume", s.effectsVolume, parameters::audio::kEffectsVolume);
	f("menuMusic", s.menuMusic);
	f("shuffleMusic", s.shuffleMusic);
	f("uiScale", s.uiScale, parameters::graphics::kUiScale);
	f("showDebug", s.showDebug);
	f("showTips", s.showTips);
	f("language", s.language);
	f("menuBackground", s.menuBackground);
	f("simulationDistance", s.simulationDistance, parameters::performance::kSimulationDistance);
	f("entityQueryRadius", s.entityQueryRadius, parameters::performance::kEntityQueryRadius);
	f("maxPendingLoads", s.maxPendingLoads, parameters::performance::kMaxPendingLoads);
	f("maxPendingMeshes", s.maxPendingMeshes, parameters::performance::kMaxPendingMeshes);
	f("uploadBudgetMB", s.uploadBudgetMB, parameters::performance::kUploadBudget);
}

template <typename T> void ReadField(const dataio::NodePtr &j, const char *key, T &v) {
	const dataio::NodePtr f = j->Get(key);
	if (!f)
		return;
	if constexpr (std::is_same_v<T, bool>)
		v = f->AsBool(v);
	else if constexpr (std::is_same_v<T, int>)
		v = int(f->AsInt(v));
	else if constexpr (std::is_same_v<T, float>)
		v = f->AsFloat(v);
	else if constexpr (std::is_same_v<T, double>)
		v = f->AsNumber(v);
	else
		v = std::string(f->AsString(v));
}

/// Nombre borné : une valeur hors des bornes du réglage y est ramenée.
template <typename T> void ReadField(const dataio::NodePtr &j, const char *key, T &v, const math::Parameter<T> &p) {
	const dataio::NodePtr f = j->Get(key);
	if (!f)
		return;
	if constexpr (std::is_integral_v<T>)
		v = T(std::clamp<int64_t>(f->AsInt(v), p.min, p.max));
	else
		v = p.Clamp(f->AsFloat(v));
}
} // namespace

Settings Settings::Load(const fs::path &file) {
	Settings s;
	auto r = dataio::LoadJsonFile(file.string());
	if (!r)
		return s;
	const dataio::NodePtr &j = r.Value();
	VisitSettings(s, [&](const char *key, auto &v, const auto &...p) { ReadField(j, key, v, p...); });
	if (const dataio::NodePtr old = j->Get("sensitivity"); old && !j->Get("sensitivityMilli")) // ancien format (radians/pixel)
		s.sensitivity = parameters::controls::kSensitivity.Clamp(old->AsFloat(0.0025f) * 1000.f);
	s.lastWorld = std::string((*j)["lastWorld"]->AsString(s.lastWorld));
	s.playerName = std::string((*j)["playerName"]->AsString(s.playerName));
	s.playerSkin = std::string((*j)["playerSkin"]->AsString(s.playerSkin));
	for (const dataio::NodePtr &m : (*j)["disabledPlugins"]->AsArray())
		s.disabledPlugins.emplace(m->AsString());
	s.game = std::string((*j)["game"]->AsString());
	return s;
}

bool Settings::Save(const fs::path &file) const {
	dataio::NodePtr j = dataio::Node::MakeObject();
	Settings copy = *this;
	VisitSettings(copy, [&](const char *key, auto &v, const auto &...) {
		using T = std::decay_t<decltype(v)>;
		if constexpr (std::is_same_v<T, bool>)
			j->Set(key, dataio::Node::MakeBool(v));
		else if constexpr (std::is_same_v<T, int>)
			j->Set(key, dataio::Node::MakeInt(int64_t(v)));
		else if constexpr (std::is_same_v<T, std::string>)
			j->Set(key, dataio::Node::MakeString(v));
		else
			j->Set(key, dataio::Node::MakeFloat(v));
	});
	j->Set("lastWorld", dataio::Node::MakeString(lastWorld));
	j->Set("playerName", dataio::Node::MakeString(playerName));
	j->Set("playerSkin", dataio::Node::MakeString(playerSkin));
	dataio::NodePtr plugins = dataio::Node::MakeArray();
	for (const auto &m : disabledPlugins)
		plugins->Push(dataio::Node::MakeString(m));
	j->Set("disabledPlugins", std::move(plugins));
	j->Set("game", dataio::Node::MakeString(game));
	std::error_code ec;
	fs::create_directories(file.parent_path(), ec);
	return dataio::SaveJsonFile(file.string(), j);
}

std::optional<WorldSettings> WorldSettings::Load(const fs::path &dir) {
	auto r = dataio::LoadJsonFile((dir / "world.json").string());
	if (!r)
		return std::nullopt;
	const dataio::NodePtr &j = r.Value();
	WorldSettings w;
	ReadField(j, "name", w.name);
	ReadField(j, "description", w.description);
	ReadField(j, "gameMode", w.gameMode, parameters::world::kGameMode);
	ReadField(j, "cheats", w.cheats);
	ReadField(j, "difficulty", w.difficulty, parameters::world::kDifficulty);
	ReadField(j, "generator", w.generator, parameters::world::kGenerator);
	ReadField(j, "scriptGenerator", w.scriptGenerator);
	ReadField(j, "relief", w.relief, parameters::world::kRelief);
	if (const dataio::NodePtr tj = j->Get("terrain"); tj && tj->IsObject())
		w.terrain = dataio::WriteJson(tj, -1);
	w.seed = static_cast<uint64_t>((*j)["seed"]->AsNumber(0));
	ReadField(j, "creatures", w.creatures);
	ReadField(j, "trees", w.trees);
	ReadField(j, "dayCycle", w.dayCycle);
	ReadField(j, "dayLengthMinutes", w.dayLengthMinutes, parameters::world::kDayLength);
	ReadField(j, "startTime", w.startTime, parameters::world::kStartTime);
	ReadField(j, "created", w.created);
	ReadField(j, "lastPlayed", w.lastPlayed);
	ReadField(j, "playSeconds", w.playSeconds);
	ReadField(j, "dimension", w.dimension);
	return w;
}

bool WorldSettings::Save(const fs::path &dir) const {
	dataio::NodePtr j = dataio::Node::MakeObject();
	j->Set("name", dataio::Node::MakeString(name));
	j->Set("description", dataio::Node::MakeString(description));
	j->Set("gameMode", dataio::Node::MakeInt(int64_t(gameMode)));
	j->Set("cheats", dataio::Node::MakeBool(cheats));
	j->Set("difficulty", dataio::Node::MakeInt(int64_t(difficulty)));
	j->Set("generator", dataio::Node::MakeInt(int64_t(generator)));
	if (!scriptGenerator.empty())
		j->Set("scriptGenerator", dataio::Node::MakeString(scriptGenerator));
	j->Set("relief", dataio::Node::MakeFloat(relief));
	if (!terrain.empty())
		if (auto tj = dataio::ParseJson(terrain))
			j->Set("terrain", tj.Value());
	j->Set("seed", dataio::Node::MakeFloat(double(seed)));
	j->Set("creatures", dataio::Node::MakeBool(creatures));
	j->Set("trees", dataio::Node::MakeBool(trees));
	j->Set("dayCycle", dataio::Node::MakeBool(dayCycle));
	j->Set("dayLengthMinutes", dataio::Node::MakeInt(int64_t(dayLengthMinutes)));
	j->Set("startTime", dataio::Node::MakeFloat(startTime));
	j->Set("created", dataio::Node::MakeString(created));
	j->Set("lastPlayed", dataio::Node::MakeString(lastPlayed));
	j->Set("playSeconds", dataio::Node::MakeFloat(playSeconds));
	if (!dimension.empty())
		j->Set("dimension", dataio::Node::MakeString(dimension));
	std::error_code ec;
	fs::create_directories(dir, ec);
	return dataio::SaveJsonFile((dir / "world.json").string(), j);
}

voxel::TerrainSettings WorldSettings::Terrain() const {
	if (!terrain.empty())
		if (auto tj = dataio::ParseJson(terrain)) { // réglages de l'outil de génération
			voxel::TerrainSettings t = voxel::TerrainFromJson(tj.Value());
			t.creatures = creatures;
			t.trees = trees;
			if (t.script.empty())
				t.script = scriptGenerator;
			return t;
		}
	voxel::TerrainSettings t;
	t.type = static_cast<voxel::GeneratorType>(parameters::world::kGenerator.Clamp(generator));
	t.relief = relief;
	t.creatures = creatures;
	t.trees = trees;
	t.script = scriptGenerator;
	return t;
}

void UsePluginGenerator(WorldSettings &w, const voxel::PluginGenerator &g) {
	static constexpr std::pair<std::string_view, voxel::GeneratorType> kBases[] = {
		{"normal", voxel::GeneratorType::Normal},		  {"flat", voxel::GeneratorType::Flat}, {"amplified", voxel::GeneratorType::Amplified},
		{"archipelago", voxel::GeneratorType::Archipelago}, {"empty", voxel::GeneratorType::Empty},
	};
	w.scriptGenerator = g.id;
	w.generator = int(voxel::GeneratorType::Empty);
	for (const auto &[name, type] : kBases)
		if (name == g.base)
			w.generator = int(type);
}

const voxel::PluginGenerator *FindPluginGenerator(const voxel::PluginManager &plugins, std::string_view id) {
	for (const voxel::PluginInfo &m : plugins.Plugins())
		if (m.enabled)
			for (const voxel::PluginGenerator &g : m.generators)
				if (g.id == id)
					return &g;
	return nullptr;
}

std::string WorldFolderName(std::string_view name) {
	std::string out;
	for (const char c : unicode::FoldForSearch(name)) {
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
			out.push_back(c);
		else if (!out.empty() && out.back() != '-')
			out.push_back('-');
	}
	while (!out.empty() && out.back() == '-')
		out.pop_back();
	return out.empty() ? "monde" : out;
}

std::string NowText() {
	const auto now = std::chrono::zoned_time(std::chrono::current_zone(), std::chrono::system_clock::now());
	return std::format("{:%d/%m/%Y %H:%M}", now.get_local_time());
}

// ── Paramètres des plugins ───────────────────────────────────────────────────
void PluginSettingsStore::Load(const fs::path &file) {
	auto r = dataio::LoadJsonFile(file.string());
	m_values = r && r.Value()->IsObject() ? r.Value() : dataio::Node::MakeObject();
}

bool PluginSettingsStore::Save(const fs::path &file) const {
	std::error_code ec;
	fs::create_directories(file.parent_path(), ec);
	return dataio::SaveJsonFile(file.string(), m_values);
}

dataio::NodePtr PluginSettingsStore::Get(const voxel::PluginInfo &plugin, const voxel::PluginSetting &s) const {
	if (const dataio::NodePtr m = m_values->Get(plugin.id))
		if (const dataio::NodePtr v = m->Get(s.id))
			return v;
	return s.defaultValue;
}

void PluginSettingsStore::Set(const std::string &plugin, const std::string &id, dataio::NodePtr value) {
	dataio::NodePtr m = m_values->Get(plugin);
	if (!m) {
		m = dataio::Node::MakeObject();
		m_values->Set(plugin, m);
	}
	m->Set(id, std::move(value));
}

void PluginSettingsStore::Reset(const std::string &plugin, const std::string &id) {
	if (const dataio::NodePtr m = m_values->Get(plugin))
		m->Remove(id);
}

void PluginSettingsStore::ResetPlugin(const std::string &plugin) { m_values->Remove(plugin); }

bool PluginSettingsStore::IsOverridden(const std::string &plugin, const std::string &id) const {
	const dataio::NodePtr m = m_values->Get(plugin);
	return m && m->Get(id);
}

} // namespace voxelia
