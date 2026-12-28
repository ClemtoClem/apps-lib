#include "voxel/plugins.hpp"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <format>
#include <tuple>

#include <core/log.hpp>

#include "voxel/orientation.hpp"
#include "voxel/storage.hpp"

namespace voxel {
namespace fs = std::filesystem;

namespace {

PluginInfo *FindIn(std::vector<PluginInfo> &plugins, std::string_view id) {
	const auto it = std::ranges::find(plugins, id, &PluginInfo::id);
	return it == plugins.end() ? nullptr : &*it;
}

} // namespace

std::string_view PluginKindId(PluginKind kind, bool serverOnly) noexcept {
	for (const PluginKindName &k : kPluginKinds)
		if (k.kind == kind && k.serverOnly == serverOnly)
			return k.name;
	return "normal";
}

void ResolvePlugins(std::vector<PluginInfo> &plugins, const PluginSelection &selection) {
	const auto rank = [](const PluginInfo &p) { return p.kind == PluginKind::Library ? 0 : p.kind == PluginKind::Game ? 1 : 2; };
	std::ranges::sort(plugins, [&](const PluginInfo &a, const PluginInfo &b) {
		return std::tuple(rank(a), a.priority, std::string_view(a.id)) < std::tuple(rank(b), b.priority, std::string_view(b.id));
	});
	// Ordre : à chaque tour, le premier plugin dont les dépendances sont placées. Une dépendance
	// facultative cède devant un cycle ; une obligatoire le rend impossible à charger.
	std::vector<PluginInfo> ordered;
	ordered.reserve(plugins.size());
	const auto placed = [&](const std::vector<std::string> &ids) {
		return std::ranges::all_of(ids, [&](const std::string &id) { return !FindIn(plugins, id) || FindIn(ordered, id); });
	};
	while (!plugins.empty()) {
		auto next = std::ranges::find_if(plugins, [&](const PluginInfo &p) { return placed(p.dependencies) && placed(p.optionalDependencies); });
		if (next == plugins.end())
			next = std::ranges::find_if(plugins, [&](const PluginInfo &p) { return placed(p.dependencies); });
		const bool stuck = next == plugins.end();
		if (stuck) { // remonte les attentes jusqu'à retomber sur un plugin déjà vu : il est dans la boucle
			const auto waited = [&](const PluginInfo &p) {
				return *std::ranges::find_if(p.dependencies, [&](const std::string &d) { return FindIn(plugins, d) != nullptr; });
			};
			std::set<std::string> seen;
			std::string at = plugins.front().id;
			while (seen.insert(at).second)
				at = waited(*FindIn(plugins, at));
			next = std::ranges::find(plugins, at, &PluginInfo::id);
			next->blockedBy = waited(*next);
		}
		if (!stuck)
			next->blockedBy.clear();
		next->state = stuck ? PluginState::Cycle : PluginState::Active;
		PluginInfo taken = std::move(*next);
		plugins.erase(next);
		ordered.push_back(std::move(taken));
	}
	plugins = std::move(ordered);

	// Disponibles : dans l'ordre, une dépendance est jugée avant ceux qui en dépendent.
	for (PluginInfo &p : plugins) {
		if (p.serverOnly && !selection.server)
			p.state = PluginState::ServerOnly;
		else if (p.kind == PluginKind::Game && p.id != selection.game)
			p.state = PluginState::NotChosen;
		else if (p.kind == PluginKind::Normal && selection.disabled.contains(p.id) && !selection.required.contains(p.id))
			p.state = PluginState::Disabled;
		else if (p.state == PluginState::Active)
			for (const std::string &d : p.dependencies) {
				const PluginInfo *dep = FindIn(plugins, d);
				if (dep && dep->state == PluginState::Active)
					continue;
				p.state = dep ? PluginState::InactiveDependency : PluginState::MissingDependency;
				p.blockedBy = d;
				break;
			}
		if (p.state == PluginState::ServerOnly || p.state == PluginState::NotChosen || p.state == PluginState::Disabled)
			p.blockedBy.clear();
	}
	// Bibliothèques : gardées si un plugin actif les demande, directement ou non.
	std::vector<PluginInfo *> queue;
	std::set<const PluginInfo *> used;
	for (PluginInfo &p : plugins)
		if (p.state == PluginState::Active && (p.kind != PluginKind::Library || selection.required.contains(p.id)) && used.insert(&p).second)
			queue.push_back(&p);
	while (!queue.empty()) {
		const PluginInfo *p = queue.back();
		queue.pop_back();
		for (const auto *list : {&p->dependencies, &p->optionalDependencies})
			for (const std::string &d : *list)
				if (PluginInfo *dep = FindIn(plugins, d); dep && dep->state == PluginState::Active && used.insert(dep).second)
					queue.push_back(dep);
	}
	for (PluginInfo &p : plugins) {
		if (p.state == PluginState::Active && !used.contains(&p))
			p.state = PluginState::Unused;
		p.enabled = p.state == PluginState::Active;
	}
}

void SelectPlugin(const std::vector<PluginInfo> &plugins, PluginSelection &selection, std::string_view id, bool on) {
	if (!on) {
		if (selection.game == id)
			selection.game.clear();
		else
			selection.disabled.emplace(id);
		return;
	}
	std::set<std::string> seen;
	std::vector<std::string> queue{std::string(id)};
	while (!queue.empty()) {
		const std::string current = std::move(queue.back());
		queue.pop_back();
		if (!seen.insert(current).second)
			continue;
		selection.disabled.erase(current);
		const auto it = std::ranges::find(plugins, current, &PluginInfo::id);
		if (it == plugins.end())
			continue;
		if (it->kind == PluginKind::Game && (current == id || !seen.contains(selection.game)))
			selection.game = current;
		queue.insert(queue.end(), it->dependencies.begin(), it->dependencies.end());
	}
}

size_t PluginManager::Discover(const fs::path &pluginsDir, const PluginSelection &selection) {
	m_plugins.clear();
	std::error_code ec;
	if (!fs::is_directory(pluginsDir, ec)) {
		core::log::Warn("plugins : dossier introuvable {}", pluginsDir.string());
		return 0;
	}
	for (const auto &entry : fs::directory_iterator(pluginsDir, ec)) {
		if (!entry.is_directory())
			continue;
		PluginInfo plugin;
		plugin.directory = entry.path();
		plugin.id = entry.path().filename().string();
		if (auto meta = dataio::LoadJsonFile((entry.path() / "plugin.json").string())) {
			const dataio::NodePtr &j = meta.Value();
			plugin.id = std::string((*j)["id"]->AsString(plugin.id));
			plugin.name = std::string((*j)["name"]->AsString(plugin.id));
			plugin.version = std::string((*j)["version"]->AsString("0.0.0"));
			plugin.description = std::string((*j)["description"]->AsString());
			plugin.priority = static_cast<int>((*j)["priority"]->AsInt(0));
			const std::string_view kind = (*j)["kind"]->AsString("normal");
			if (const auto it = std::ranges::find(kPluginKinds, kind, &PluginKindName::name); it != kPluginKinds.end()) {
				plugin.kind = it->kind;
				plugin.serverOnly = it->serverOnly;
			} else {
				core::log::Warn("plugin {} : genre inconnu « {} », traité comme normal", plugin.id, kind);
			}
			plugin.author = std::string((*j)["author"]->AsString("inconnu"));
			plugin.category = std::string((*j)["category"]->AsString());
			for (const dataio::NodePtr &d : (*j)["dependencies"]->AsArray())
				plugin.dependencies.emplace_back(d->AsString());
			for (const dataio::NodePtr &d : (*j)["optionalDependencies"]->AsArray())
				plugin.optionalDependencies.emplace_back(d->AsString());
			for (const dataio::NodePtr &b : (*j)["addedBlocks"]->AsArray())
				plugin.addedBlocks.push_back(BlockRegistry::Qualify(b->AsString(), plugin.id));
			for (const dataio::NodePtr &t : (*j)["tags"]->AsArray())
				plugin.tags.emplace_back(t->AsString());
			for (const dataio::NodePtr &g : (*j)["generators"]->AsArray()) {
				PluginGenerator gen;
				gen.id = std::string((*g)["id"]->AsString());
				if (gen.id.empty())
					continue;
				if (gen.id.find(':') == std::string::npos)
					gen.id = plugin.id + ":" + gen.id;
				gen.name = std::string((*g)["name"]->AsString(gen.id));
				gen.description = std::string((*g)["description"]->AsString());
				gen.base = std::string((*g)["base"]->AsString("empty"));
				gen.hidden = (*g)["hidden"]->AsBool(false);
				plugin.generators.push_back(std::move(gen));
			}
			for (const dataio::NodePtr &st : (*j)["settings"]->AsArray()) {
				PluginSetting ms;
				ms.id = std::string((*st)["id"]->AsString());
				ms.type = std::string((*st)["type"]->AsString("float"));
				ms.label = std::string((*st)["label"]->AsString(ms.id));
				ms.description = std::string((*st)["description"]->AsString());
				ms.group = std::string((*st)["group"]->AsString("general"));
				ms.unit = std::string((*st)["unit"]->AsString());
				ms.defaultValue = (*st)["default"];
				ms.min = (*st)["min"]->AsNumber(0);
				ms.max = (*st)["max"]->AsNumber(ms.type == "int" ? 100 : 1);
				ms.advanced = (*st)["advanced"]->AsBool(false);
				if (!ms.id.empty())
					plugin.settings.push_back(std::move(ms));
			}
		} else {
			plugin.name = plugin.id;
		}
		plugin.hasConfig = fs::exists(entry.path() / "config.json");
		// Code du plugin : src/, récursivement.
		for (fs::recursive_directory_iterator it(entry.path() / "src", fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
			const auto ext = it->path().extension();
			if (it->is_regular_file(ec) && (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c"))
				plugin.sources.push_back(it->path());
		}
		std::ranges::sort(plugin.sources);
		m_plugins.push_back(std::move(plugin));
	}
	ResolvePlugins(m_plugins, selection);
	return m_plugins.size();
}

const PluginInfo *PluginManager::Find(std::string_view id) const noexcept {
	for (const PluginInfo &m : m_plugins)
		if (m.id == id)
			return &m;
	return nullptr;
}

const Structure *PluginManager::FindStructure(std::string_view id) const noexcept {
	for (const Structure &s : m_structures)
		if (s.id == id)
			return &s;
	return nullptr;
}

std::vector<fs::path> DefinitionFiles(const fs::path &plugin, std::string_view folder, bool recursive) {
	std::error_code ec;
	std::vector<fs::path> files;
	const auto add = [&](const fs::directory_entry &e) {
		if (e.path().extension() == ".json" && !e.path().filename().string().ends_with(".anim.json"))
			files.push_back(e.path());
	};
	if (recursive)
		for (fs::recursive_directory_iterator it(plugin / folder, ec), end; !ec && it != end; it.increment(ec))
			add(*it);
	else
		for (const auto &e : fs::directory_iterator(plugin / folder, ec))
			add(e);
	std::ranges::sort(files);
	if (fs::path single = plugin / (std::string(folder) + ".json"); fs::exists(single, ec))
		files.insert(files.begin(), std::move(single));
	return files;
}

std::vector<dataio::NodePtr> LoadDefinitions(const fs::path &file) {
	auto parsed = dataio::LoadJsonFile(file.string());
	if (!parsed) {
		core::log::Warn("définitions : {}", parsed.Error().message);
		return {};
	}
	if (parsed.Value()->IsObject())
		return {parsed.Value()};
	return parsed.Value()->AsArray();
}

size_t PluginManager::LoadContent(BlockRegistry &blocks) {
	size_t total = 0;
	m_config = dataio::Node::MakeObject();
	m_textureAliases.Clear();
	for (PluginInfo &plugin : m_plugins) {
		if (!plugin.enabled)
			continue;
		plugin.blockCount = 0;
		auto loadBlocks = [&](const fs::path &file) {
			auto r = dataio::LoadJsonFile(file.string());
			if (!r) {
				core::log::Warn("plugin {} : {}", plugin.id, r.Error().message);
				return;
			}
			plugin.blockCount += blocks.LoadDefinitions(r.Value(), plugin.id, plugin.directory);
		};
		for (const fs::path &f : DefinitionFiles(plugin.directory, "blocks"))
			loadBlocks(f);
		total += plugin.blockCount;

		if (auto cfg = dataio::LoadJsonFile((plugin.directory / "config.json").string())) {
			const dataio::NodePtr values = (*cfg.Value())["values"]->IsObject() ? (*cfg.Value())["values"] : cfg.Value();
			for (const auto &[key, value] : values->AsObject())
				m_config->Set(key, value); // remplacement par clé de premier niveau
		}
		for (const fs::path &file : DefinitionFiles(plugin.directory, "textures", false)) {
			for (const dataio::NodePtr &a : LoadDefinitions(file)) {
				if ((*a)["type"]->AsString() != "texture")
					continue;
				TextureSource src;
				src.id = BlockRegistry::Qualify((*a)["id"]->AsString(), plugin.id);
				src.baseDir = plugin.directory;
				if (const std::string_view p = (*a)["path"]->AsString(); !p.empty())
					src.path = plugin.directory / p;
				src.compose = std::string((*a)["compose"]->AsString());
				src.biomeTint = std::string((*a)["biomeTint"]->AsString());
				src.reflectivity = std::clamp((*a)["reflectivity"]->AsFloat(0.f), 0.f, 1.f);
				if (const dataio::NodePtr an = a->Get("animation"); an && an->IsObject()) {
					src.animFps = (*an)["fps"]->AsFloat(0.f);
					src.animFrames = int((*an)["frames"]->AsInt(0));
				}
				if (const dataio::NodePtr proc = a->Get("procedural")) {
					src.procedural = true;
					const auto &c = (*proc)["color"]->AsArray();
					for (size_t i = 0; i < 3 && i < c.size(); ++i)
						src.color[i] = static_cast<uint8_t>(c[i]->AsInt());
					src.color[3] = 255;
				}
				m_textureAliases.InsertOrAssign(src.id, std::move(src));
			}
		}
		// Structures préfabriquées.
		for (const fs::path &file : DefinitionFiles(plugin.directory, "world")) {
			for (const dataio::NodePtr &s : LoadDefinitions(file)) {
				if ((*s)["type"]->AsString() != "structure")
					continue;
				Structure st;
				st.id = BlockRegistry::Qualify((*s)["id"]->AsString(), plugin.id);
				const auto &a = (*s)["anchor"]->AsArray();
				for (size_t i = 0; i < 3 && i < a.size(); ++i)
					st.anchor[i] = int(a[i]->AsInt());
				st.replaceSolid = (*s)["replaceSolid"]->AsBool(false);
				for (const auto &[ch, name] : (*s)["palette"]->AsObject()) {
					if (ch.empty())
						continue;
					// Valeur « bloc » ou « bloc@orientation » (nom ou angles « x,y,z »).
					const std::string_view raw = name->AsString();
					const size_t at = raw.find('@');
					st.palette[ch[0]] = BlockRegistry::Qualify(raw.substr(0, at), plugin.id);
					if (at != std::string_view::npos) {
						const std::string_view spec = raw.substr(at + 1);
						if (auto o = OrientFromName(spec)) {
							st.orient[ch[0]] = *o;
						} else {
							const auto first = spec.find(','), last = spec.rfind(',');
							if (first != std::string_view::npos && last != first) {
								const auto num = [](std::string_view t) { return std::strtof(std::string(t).c_str(), nullptr); };
								st.orient[ch[0]] = OrientFromAngles({num(spec.substr(0, first)), num(spec.substr(first + 1, last - first - 1)),
																	 num(spec.substr(last + 1))});
							}
						}
					}
				}
				for (const dataio::NodePtr &layer : (*s)["layers"]->AsArray()) {
					std::vector<std::string> rows;
					for (const dataio::NodePtr &row : layer->AsArray())
						rows.emplace_back(row->AsString());
					st.layers.push_back(std::move(rows));
				}
				m_structures.push_back(std::move(st));
			}
		}
		core::log::Info("plugin {} ({}) : {} bloc(s), {} source(s) C++", plugin.id, plugin.version, plugin.blockCount, plugin.sources.size());
	}
	return total;
}

TextureAnimation DetectAnimation(int width, int height, std::string_view stem, int frames, float fps) {
	TextureAnimation a{1, height, fps > 0.f ? fps : 8.f};
	if (width <= 0 || height <= 0 || fps < 0.f)
		return a;
	const bool named = stem.find("animated") != std::string_view::npos;
	int n = frames;
	if (n <= 0) {
		const float ratio = float(height) / float(width);
		if (const int r = int(std::lround(ratio)); r >= 2 && std::fabs(ratio - float(r)) < 0.1f)
			n = r;
		else if (named && width % 2 == 0 && height % (width / 2) == 0 && height / (width / 2) >= 2)
			n = height / (width / 2); // images deux fois plus larges que hautes
	}
	if (n >= 2 && height / n >= 1) {
		a.frames = n;
		a.frameHeight = height / n;
	}
	return a;
}

fs::path AnimationFile(const fs::path &image) { return fs::path(image.string() + ".anim.json"); }

bool SaveTextureAnimation(const fs::path &image, float fps, int frames) {
	dataio::NodePtr j = dataio::Node::MakeObject();
	j->Set("fps", dataio::Node::MakeFloat(double(fps)));
	j->Set("frames", dataio::Node::MakeInt(int64_t(frames)));
	return dataio::SaveJsonFile(AnimationFile(image).string(), j);
}

namespace {
void ReadAnimation(TextureSource &src) {
	std::error_code ec;
	if (src.path.empty() || !fs::exists(AnimationFile(src.path), ec))
		return;
	if (auto j = dataio::LoadJsonFile(AnimationFile(src.path).string())) {
		src.animFps = (*j.Value())["fps"]->AsFloat(src.animFps);
		src.animFrames = int((*j.Value())["frames"]->AsInt(src.animFrames));
	}
}
} // namespace

std::optional<TextureSource> PluginManager::ResolveTexture(std::string_view qualified) const {
	if (const TextureSource *alias = m_textureAliases.Find(qualified)) {
		TextureSource src = *alias;
		ReadAnimation(src);
		return src;
	}
	const size_t colon = qualified.find(':');
	const std::string_view pluginId = colon == std::string_view::npos ? std::string_view("vanilla") : qualified.substr(0, colon);
	const std::string name(colon == std::string_view::npos ? qualified : qualified.substr(colon + 1));
	auto search = [&](const PluginInfo &plugin) -> std::optional<TextureSource> {
		// Un nom portant déjà son extension (« crystal_dirt.png ») est un chemin
		// relatif : ne pas y recoller un second « .png ».
		const bool hasExt = name.ends_with(".png");
		for (const char *sub : {"textures/blocks", "textures", "textures/items", "textures/environment"}) {
			const fs::path p = hasExt ? plugin.directory / sub / name : plugin.directory / sub / (name + ".png");
			std::error_code ec;
			if (fs::exists(p, ec)) {
				TextureSource src;
				src.id = std::string(qualified);
				src.path = p;
				src.baseDir = plugin.directory;
				ReadAnimation(src);
				return src;
			}
		}
		return std::nullopt;
	};
	if (const PluginInfo *plugin = Find(pluginId))
		if (auto r = search(*plugin))
			return r;
	for (const PluginInfo &plugin : m_plugins) // un plugin peut référencer les textures d'un autre
		if (auto r = search(plugin))
			return r;
	return std::nullopt;
}

void PluginManager::SyncToDatabase(WorldStorage &storage) const {
	sql::Database &db = storage.Db();
	auto put = db.Prepare("INSERT OR REPLACE INTO plugins VALUES (?, ?, ?, ?, ?)");
	if (put) {
		for (const PluginInfo &m : m_plugins) {
			const sql::Value row[] = {m.id, m.name, m.version, m.enabled, m.priority};
			(void)db.Execute(put.Value(), row);
		}
	}
	// Configuration aplatie : « player.speed » → « 4.3 » (texte JSON).
	auto flatten = [&](auto &self, const dataio::NodePtr &node, const std::string &prefix) -> void {
		if (node->IsObject()) {
			for (const auto &[k, v] : node->AsObject())
				self(self, v, prefix.empty() ? std::string(k) : prefix + "." + k);
			return;
		}
		storage.SetConfig(prefix, node->IsString() ? std::string(node->AsString()) : dataio::WriteJson(node, -1), "plugins");
	};
	flatten(flatten, m_config, "");
}

} // namespace voxel
