// Voxelia — chargement des plugins et boucle évènements/systèmes/commandes (inclus dans plugin_host.cpp).

namespace {

/// Ouvre une copie privée de la bibliothèque : une partie recharge ainsi une version recompilée, et deux
/// parties (jeu et serveur local) ne partagent pas l'état d'un plugin.
Result<void *, std::string> OpenLibrary(const std::filesystem::path &library, std::string_view id) {
	std::error_code ec;
	std::string copy = (std::filesystem::temp_directory_path(ec) / std::format("voxelia-{}-XXXXXX", id)).string();
	const int fd = mkstemp(copy.data());
	if (fd < 0)
		return Err(i18n::Msg("plugin.log.copy_failed", library.string()));
	close(fd);
	std::filesystem::copy_file(library, copy, std::filesystem::copy_options::overwrite_existing, ec);
	void *handle = ec ? nullptr : dlopen(copy.c_str(), RTLD_NOW | RTLD_LOCAL);
	const char *error = handle || ec ? nullptr : dlerror();
	std::string message = ec ? ec.message() : error ? error : "?";
	std::filesystem::remove(copy, ec); // la bibliothèque ouverte reste en mémoire
	if (!handle)
		return Err(std::move(message));
	return Ok(handle);
}

template <typename F> F Symbol(void *handle, const char *name) { return reinterpret_cast<F>(dlsym(handle, name)); }

} // namespace

void PluginHost::LoadError(std::string message) {
	m_game.Log(message);
	m_errors.push_back(std::move(message));
}

bool PluginHost::LoadPlugin(const voxel::PluginInfo &plugin) {
	if (plugin.sources.empty()) // contenu JSON seulement
		return true;
	const PluginBuildResult built = BuildPluginLibrary(plugin.directory);
	if (!built.ok) {
		LoadError(i18n::Msg("plugin.log.build_failed", plugin.id, built.log));
		return false;
	}
	auto handle = OpenLibrary(built.library, plugin.id);
	if (!handle) {
		LoadError(i18n::Msg("plugin.log.load_failed", plugin.id, handle.Error()));
		return false;
	}
	const auto abi = Symbol<uint32_t (*)()>(handle.Value(), "vx_plugin_abi");
	const auto create = Symbol<void *(*)(const HostApi *)>(handle.Value(), "vx_plugin_create");
	Plugin p;
	p.id = plugin.id;
	p.setState = Symbol<void (*)(void *)>(handle.Value(), "vx_plugin_set_state");
	p.init = Symbol<void (*)(void *)>(handle.Value(), "vx_plugin_init");
	p.destroy = Symbol<void (*)(void *)>(handle.Value(), "vx_plugin_destroy");
	if (!abi || !create || !p.setState || !p.init || !p.destroy) {
		LoadError(i18n::Msg("plugin.log.missing_entry", plugin.id));
		return false;
	}
	if (abi() != kPluginAbi) {
		LoadError(i18n::Msg("plugin.log.invalid_abi", plugin.id, abi(), kPluginAbi));
		return false;
	}
	m_currentPlugin = plugin.id;
	p.state = create(&m_hostApi);
	p.setState(p.state);
	m_plugins.push_back(p); // avant init : ses rappels peuvent servir aussitôt (évènement émis, service)
	try {
		p.init(p.state);
	} catch (const std::exception &e) {
		// Ce qui est enregistré avant l'erreur reste valide : l'état du plugin vit jusqu'au rechargement.
		LoadError(i18n::Msg("plugin.log.init_failed", plugin.id, e.what()));
		m_currentPlugin.clear();
		return false;
	}
	m_currentPlugin.clear();
	m_loadedPlugins.push_back(plugin.id);
	return true;
}

void PluginHost::LoadPlugins(const voxel::PluginManager &plugins) {
	DIAG_ZONE("PluginHost::LoadPlugins");
	m_manager = &plugins;
	m_errors.clear();
	m_loadedPlugins.clear();
	for (const voxel::PluginInfo &plugin : plugins.Plugins())
		if (plugin.enabled)
			(void)LoadPlugin(plugin);
	m_game.Log(i18n::Msg("script.log.loaded", HookCount(), m_systems.size(), m_commands.size()));
}

void PluginHost::ClearRegistrations() {
	m_hooks.clear();
	m_systems.clear();
	m_commands.clear();
	m_interactions.clear();
	m_behaviors.clear();
	m_functions.clear();
	m_blockTicks.clear();
	m_generators.clear();
	m_services.clear();
	m_timers.clear();
	m_genNoise.clear();
	m_defCache.clear();
}

void PluginHost::DestroyPlugins() noexcept {
	// Les bibliothèques ne sont pas fermées : une valeur gardée par le jeu peut encore citer leur code.
	for (const Plugin &p : m_plugins) {
		p.setState(p.state);
		p.destroy(p.state);
	}
	m_plugins.clear();
}

void PluginHost::ReloadPlugins(const voxel::PluginManager &plugins) {
	DIAG_ZONE("PluginHost::ReloadPlugins");
	ClearRegistrations(); // les fonctions des plugins disparaissent avant leurs états
	DestroyPlugins();
	LoadPlugins(plugins);
}

bool PluginHost::Emit(std::string_view name, const Value &payload) {
	DIAG_ZONE("PluginHost::Emit");
	bool cancelled = false;
	const auto it = m_hooks.find(name);
	if (it == m_hooks.end())
		return false;
	const std::vector<Hook> hooks = it->second; // un gestionnaire peut en enregistrer d'autres
	for (const Hook &h : hooks) {
		auto r = CallEvent(h.plugin, h.fn, payload);
		if (!r)
			m_game.Log(std::format("[{}] {}", name, r.Error()));
		else if (r.Value().Type() == ValueType::Bool && !r.Value().Truthy())
			cancelled = true;
	}
	return cancelled;
}

bool PluginHost::Interact(std::span<const std::string> targets, const Value &event, std::string_view call) {
	DIAG_ZONE("PluginHost::Interact");
	bool cancelled = false;
	auto run = [&](std::string_view plugin, const Value &fn, std::string_view what) {
		auto r = CallEvent(plugin, fn, event);
		if (!r)
			m_game.Log(std::format("[interact {}] {}", what, r.Error()));
		else if (r.Value().Type() == ValueType::Bool && !r.Value().Truthy())
			cancelled = true;
	};
	const std::vector<Interaction> handlers = m_interactions;
	for (const Interaction &h : handlers)
		if (std::ranges::find(targets, h.target) != targets.end())
			run(h.plugin, h.fn, h.target);
	if (!call.empty()) {
		const auto it = m_functions.find(call);
		if (it != m_functions.end() && it->second.fn.IsCallable()) {
			run(it->second.plugin, it->second.fn, call);
			cancelled = true; // la fonction du bloc remplace l'action par défaut
		} else {
			m_game.Log(i18n::Msg("script.log.interact_missing", call));
		}
	}
	return cancelled;
}

void PluginHost::RunTimers(float dt) {
	m_clock += double(dt);
	std::vector<uint64_t> due; // un rappel peut en programmer ou en annuler d'autres
	for (const auto &[id, timer] : m_timers)
		if (timer.due <= m_clock)
			due.push_back(id);
	std::ranges::stable_sort(due, {}, [&](uint64_t id) { return m_timers.at(id).due; });
	for (const uint64_t id : due) {
		const auto it = m_timers.find(id);
		if (it == m_timers.end())
			continue;
		const Timer timer = it->second;
		if (timer.every > 0)
			it->second.due = std::max(m_clock, timer.due + timer.every);
		else
			m_timers.erase(it);
		if (auto r = CallFunction(timer.plugin, timer.fn, {}); !r) {
			m_timers.erase(id);
			m_game.Log(std::format("[timer {}] {}", timer.plugin, r.Error()));
		}
	}
}

void PluginHost::Tick(float dt) {
	DIAG_ZONE("PluginHost::Tick");
	RunTimers(dt);
	for (System &s : m_systems) {
		if (s.failed)
			continue;
		const Value args[] = {Value(dt)};
		auto call = [&] {
			if (auto r = CallFunction(s.plugin, s.fn, args); !r) {
				s.failed = true;
				m_game.Log(i18n::Msg("script.log.system_disabled", s.name, r.Error()));
			}
		};
		if (!m_game.Headless()) {
			call();
		} else if (s.perPlayer) {
			m_playerScope = true;
			for (const ecs::Entity e : m_game.PlayerEntities())
				if (!s.failed)
					m_game.WithPlayer(e, call);
			m_playerScope = false;
		} else if (!m_game.PlayerEntities().empty()) {
			call();
		}
	}
}

std::string PluginHost::RunConsole(const std::string &line) {
	DIAG_ZONE("PluginHost::RunConsole");
	const std::string trimmed(StringView(line).Trim());
	if (trimmed.empty())
		return {};
	if (trimmed[0] == '/')
		return m_game.RunCommand(m_game.Player(), m_game.Players().empty() ? std::string("Player") : m_game.Players().front().name, Role::Admin, trimmed);
	return i18n::Msg("game.console.slash_only");
}

std::string PluginHost::RunPluginCommand(const Command &c, const std::vector<std::string> &words) {
	List argList;
	for (const std::string &word : words)
		argList.emplace_back(word);
	const Value args[] = {EntityValue(m_game.Player()), Value(std::move(argList))};
	auto r = CallFunction(c.plugin, c.fn, args);
	if (!r)
		return r.Error();
	const Value &v = r.Value();
	return v.IsNil() ? std::string() : v.ToString();
}
