// Voxelia — hôte des plugins C++ (.so) : API native, évènements et chargement.
#include <algorithm>
#include <cmath>
#include <dlfcn.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <unistd.h>

#include <core/hash.hpp>
#include <core/log.hpp>
#include <core/string.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/avatar/npc.hpp"
#include "voxelia/game/game.hpp"
#include "voxelia/plugins/plugin_host.hpp"
#include "voxelia/plugins/plugin_toolchain.hpp"

namespace voxelia {

using Args = std::span<const Value>;
using R = PluginHost::ApiResult;

namespace {

const Value &Arg(Args a, size_t i) {
	static const Value nil;
	return i < a.size() ? a[i] : nil;
}
int IntArg(Args a, size_t i, int def = 0) { return i < a.size() ? int(std::floor(a[i].AsNumber(def))) : def; }

Value Vec(const math::FVector3 &v) { return Value(Map{{"x", Value(v.x)}, {"y", Value(v.y)}, {"z", Value(v.z)}}); }

dataio::NodePtr ToJson(const Value &v) {
	switch (v.Type()) {
	case ValueType::Bool: return dataio::Node::MakeBool(v.AsBool());
	case ValueType::Number: return dataio::Node::MakeFloat(v.AsNumber());
	case ValueType::Text: return dataio::Node::MakeString(std::string(v.AsString()));
	case ValueType::Array: {
		dataio::NodePtr a = dataio::Node::MakeArray();
		for (const Value &x : *v.AsList())
			a->Push(ToJson(x));
		return a;
	}
	case ValueType::Table: {
		dataio::NodePtr o = dataio::Node::MakeObject();
		for (const auto &[k, x] : *v.AsMap())
			o->Set(k, ToJson(x));
		return o;
	}
	default: return nullptr;
	}
}
Value FromJson(const dataio::NodePtr &j) {
	if (!j || j->IsNone())
		return Value();
	switch (j->type) {
	case dataio::NodeType::BOOL: return Value(j->AsBool());
	case dataio::NodeType::INT: return Value(double(j->AsInt()));
	case dataio::NodeType::FLOAT: return Value(j->AsNumber());
	case dataio::NodeType::STRING: return Value(std::string(j->AsString()));
	case dataio::NodeType::ARRAY: {
		List l;
		for (const dataio::NodePtr &x : j->AsArray())
			l.push_back(FromJson(x));
		return Value(std::move(l));
	}
	case dataio::NodeType::OBJECT: {
		Map m;
		for (const auto &[k, x] : j->AsObject())
			m.emplace(k, FromJson(x));
		return Value(std::move(m));
	}
	default: return Value();
	}
}
sql::Value ToSql(const Value &v) {
	switch (v.Type()) {
	case ValueType::Bool: return sql::Value(v.AsBool());
	case ValueType::Number: {
		const double d = v.AsNumber();
		return d == std::floor(d) && std::fabs(d) < 9e15 ? sql::Value(int64_t(d)) : sql::Value(d);
	}
	case ValueType::Text: return sql::Value(std::string(v.AsString()));
	case ValueType::Nil: return sql::Value();
	default: return sql::Value(dataio::WriteJson(ToJson(v), -1));
	}
}
Value FromSql(const sql::Value &v) {
	switch (v.Type()) {
	case sql::ColumnType::Int: return Value(double(v.AsInt()));
	case sql::ColumnType::Real: return Value(v.AsReal());
	case sql::ColumnType::Text: return Value(std::string(v.AsText()));
	case sql::ColumnType::Blob: return Value(std::format("<blob {} o>", v.AsBlob().size()));
	default: return Value();
	}
}

sdl3::Color ColorArg(const Value &v, sdl3::Color fallback) {
	if (v.IsString()) {
		const std::string_view t = v.AsString();
		if (t.size() >= 7 && t[0] == '#') {
			auto hex = [&](size_t i) { return uint8_t(std::strtoul(std::string(t.substr(i, 2)).c_str(), nullptr, 16)); };
			return sdl3::Rgba(hex(1), hex(3), hex(5), t.size() >= 9 ? hex(7) : 255);
		}
		if (auto named = sdl3::Color::FromName(std::string(t)))
			return *named;
	}
	if (v.IsList() && v.AsList()->size() >= 3) {
		const auto &l = *v.AsList();
		return sdl3::Rgba(uint8_t(l[0].AsNumber()), uint8_t(l[1].AsNumber()), uint8_t(l[2].AsNumber()), uint8_t(l.size() > 3 ? l[3].AsNumber(255) : 255));
	}
	if (v.IsMap())
		return sdl3::Rgba(uint8_t(v.Get("r").AsNumber(fallback.r)), uint8_t(v.Get("g").AsNumber(fallback.g)), uint8_t(v.Get("b").AsNumber(fallback.b)),
						  uint8_t(v.Get("a").AsNumber(255)));
	return fallback;
}

dataio::NodePtr JsonPath(const dataio::NodePtr &root, std::string_view path) {
	dataio::NodePtr cur = root;
	while (cur && !path.empty()) {
		const size_t dot = path.find('.');
		const std::string key(path.substr(0, dot));
		if (!cur->IsObject())
			return nullptr;
		cur = cur->Get(key);
		path = dot == std::string_view::npos ? std::string_view{} : path.substr(dot + 1);
	}
	return cur;
}

std::string Message(Args a) {
	std::string out = "\x1E" + Arg(a, 0).ToString();
	for (size_t i = 1; i < a.size(); ++i)
		out += '\x1F' + a[i].ToString();
	return out + '\x1D';
}

} // namespace

Value ValueFromJson(const dataio::NodePtr &j) { return FromJson(j); }
dataio::NodePtr ValueToJson(const Value &v) {
	dataio::NodePtr n = ToJson(v);
	return n ? n : dataio::Node::MakeNone();
}


static_assert(std::is_same_v<BlockId, voxel::BlockId> && kChunkSize == voxel::kChunkSize, "contrat des plugins (host.hpp) différent du moteur");
static_assert(voxel::VoxelIndex(1, 0, 0) == 1 && voxel::VoxelIndex(0, 0, 1) == kChunkSize && voxel::VoxelIndex(0, 1, 0) == kChunkSize * kChunkSize,
			  "GenChunk::voxels : ordre des blocs différent du moteur"); // i18n: erreur du compilateur

PluginHost::PluginHost(Game &game, const PluginSettingsStore &pluginSettings) : m_game(game), m_pluginSettings(pluginSettings) {
	BindHostApi();
	BindApi();
}

void PluginHost::BindHostApi() {
	static constexpr auto self = [](void *h) -> PluginHost & { return *static_cast<PluginHost *>(h); };
	static constexpr auto write = [](const math::FVector3 &v, double out[3]) {
		out[0] = double(v.x);
		out[1] = double(v.y);
		out[2] = double(v.z);
	};
	m_hostApi.host = this;
	m_hostApi.resolve = [](void *h, const char *name) { return self(h).ResolveApi(name); };
	m_hostApi.call = [](void *h, int id, const Value *a, size_t n) { return self(h).CallApi(id, std::span<const Value>(a, n)); };
	m_hostApi.blockAt = [](void *h, int x, int y, int z) -> BlockId { return self(h).m_game.World().GetBlock(x, y, z); };
	m_hostApi.orientAt = [](void *h, int x, int y, int z) -> uint8_t { return self(h).m_game.World().GetOrient(x, y, z); };
	m_hostApi.setBlock = [](void *h, int x, int y, int z, BlockId id, uint8_t orient) { return self(h).m_game.World().SetBlock(x, y, z, id, orient); };
	m_hostApi.isLoaded = [](void *h, int x, int y, int z) { return self(h).m_game.World().IsLoaded(x, y, z); };
	m_hostApi.findBlock = [](void *h, std::string_view name) {
		const voxel::BlockId id = self(h).m_game.GetContent().blocks.Find(name);
		return id == voxel::kAir && name != "vanilla:air" && name != "air" ? -1 : int(id);
	};
	m_hostApi.blockName = [](void *h, BlockId id) { return std::string_view(self(h).m_game.GetContent().blocks.Get(id).name); };
	m_hostApi.entityPos = [](void *h, uint64_t entity, double out[3]) {
		const auto *t = self(h).m_game.Ecs().Get<voxel::Transform>(ecs::Entity::FromBits(entity));
		if (t)
			write(t->position, out);
		return t != nullptr;
	};
	m_hostApi.entityVelocity = [](void *h, uint64_t entity, double out[3]) {
		const auto *v = self(h).m_game.Ecs().Get<voxel::Velocity>(ecs::Entity::FromBits(entity));
		if (v)
			write(v->value, out);
		return v != nullptr;
	};
	m_hostApi.setVelocity = [](void *h, uint64_t entity, double x, double y, double z) {
		if (auto *v = self(h).m_game.Ecs().Get<voxel::Velocity>(ecs::Entity::FromBits(entity)))
			v->value = {float(x), float(y), float(z)};
	};
	m_hostApi.chunk = [](void *h) -> const GenChunk * { return &self(h).m_gen; };
	m_hostApi.noise2 = [](void *h, double seed, float x, float z, int octaves) {
		const math::SimplexNoise &n = self(h).Noise(seed);
		return double(octaves <= 0 ? n.Noise2(x, z) : n.Fbm2(x, z, std::min(octaves, 8)));
	};
	m_hostApi.noise3 = [](void *h, double seed, float x, float y, float z) { return double(self(h).Noise(seed).Noise3(x, y, z)); };
}

PluginHost::~PluginHost() {
	ClearRegistrations();
	DestroyPlugins();
}

const PluginHost::Plugin *PluginHost::FindPlugin(std::string_view plugin) const {
	for (const Plugin &p : m_plugins)
		if (p.id == plugin)
			return &p;
	return nullptr;
}

void PluginHost::ActivatePlugin(const Plugin &p) {
	if (p.setState && p.state)
		p.setState(p.state);
}

void PluginHost::SetActivePlugin(std::string_view plugin) { m_currentPlugin = std::string(plugin); }

Result<Value, std::string> PluginHost::CallFunction(std::string_view plugin, const Value &fn, std::span<const Value> args) {
	const auto f = fn.FnPtr();
	if (!f)
		return Err(i18n::Msg("plugin.log.not_callable", fn.TypeName()));
	const std::string saved = m_currentPlugin;
	if (const Plugin *p = FindPlugin(plugin)) {
		ActivatePlugin(*p);
		m_currentPlugin = std::string(plugin);
	}
	try {
		Result<Value, std::string> r = Ok(f->fn(args));
		m_currentPlugin = saved;
		return r;
	} catch (const std::exception &e) {
		m_currentPlugin = saved;
		return Err(std::string(e.what()));
	}
}

Result<Value, std::string> PluginHost::CallEvent(std::string_view plugin, const Value &fn, const Value &payload) {
	const Value args[] = {payload};
	return CallFunction(plugin, fn, args);
}

void PluginHost::RunBlockTick(size_t index, int x, int y, int z, const std::string &block) {
	if (index >= m_blockTicks.size() || m_blockTicks[index].failed)
		return;
	const Value payload(Map{{"x", Value(x)}, {"y", Value(y)}, {"z", Value(z)}, {"block", Value(block)}});
	if (auto r = CallEvent(m_blockTicks[index].plugin, m_blockTicks[index].fn, payload); !r) {
		m_blockTicks[index].failed = true;
		m_game.Log(i18n::Msg("script.log.block_tick_disabled", m_blockTicks[index].target, r.Error()));
	}
}

bool PluginHost::CallItemFunction(std::string_view name, const Value &payload) {
	const auto it = m_functions.find(name);
	if (it == m_functions.end() || !it->second.fn.IsCallable()) {
		m_game.Log(i18n::Msg("script.log.on_use_missing", name));
		return false;
	}
	if (auto r = CallEvent(it->second.plugin, it->second.fn, payload); !r)
		m_game.Log(std::format("[onUse {}] {}", name, r.Error()));
	return true;
}

std::optional<bool> PluginHost::RunBehavior(std::string_view id, ecs::Entity e, const Value &params, float dt) {
	const auto it = m_behaviors.find(id);
	if (it == m_behaviors.end())
		return std::nullopt;
	if (it->second.failed)
		return false;
	const Value args[] = {EntityValue(e), params, Value(dt)};
	auto r = CallFunction(it->second.plugin, it->second.fn, args);
	if (!r) {
		it->second.failed = true;
		m_game.Log(i18n::Msg("script.log.behavior_disabled", it->first, r.Error()));
		return false;
	}
	return r.Value().Truthy();
}

Value PluginHost::SettingValue(std::string_view id) const {
	if (!m_manager)
		return Value();
	auto lookup = [&](const voxel::PluginInfo &plugin) -> std::optional<Value> {
		for (const voxel::PluginSetting &st : plugin.settings)
			if (st.id == id)
				return FromJson(m_pluginSettings.Get(plugin, st));
		return std::nullopt;
	};
	if (const voxel::PluginInfo *cur = m_manager->Find(m_currentPlugin))
		if (auto v = lookup(*cur))
			return *v;
	for (const voxel::PluginInfo &plugin : m_manager->Plugins())
		if (plugin.enabled)
			if (auto v = lookup(plugin))
				return *v;
	return Value();
}

Value PluginHost::EntityValue(ecs::Entity e) const { return e ? Value(double(e.Bits())) : Value(); }

ecs::Entity PluginHost::ToEntity(const Value &v) const {
	if (v.IsNumber())
		return ecs::Entity::FromBits(static_cast<uint64_t>(v.AsNumber()));
	if (v.IsMap())
		return ToEntity(v.Get("id"));
	if (v.IsBool()) // Entity nulle du SDK
		return {};
	return m_game.Player();
}

size_t PluginHost::HookCount() const {
	size_t n = 0;
	for (const auto &[name, hooks] : m_hooks)
		n += hooks.size();
	return n;
}

void PluginHost::RegisterApi(std::string_view key, ApiFn fn) {
	if (auto it = m_apiIds.find(key); it != m_apiIds.end()) {
		m_api[size_t(it->second)] = std::move(fn);
		return;
	}
	const int id = int(m_api.size());
	m_apiIds.emplace(std::string(key), id);
	m_api.push_back(std::move(fn));
}

void PluginHost::RegisterModule(std::string_view module, std::vector<std::pair<std::string, ApiFn>> fns) {
	for (auto &[name, fn] : fns)
		RegisterApi(std::format("{}.{}", module, name), std::move(fn));
}

int PluginHost::ResolveApi(std::string_view key) {
	const auto it = m_apiIds.find(key);
	if (it == m_apiIds.end())
		Fail(std::format("fonction API inconnue : {}", key));
	return it->second;
}

Value PluginHost::CallApi(int id, std::span<const Value> args) {
	if (id < 0 || size_t(id) >= m_api.size())
		Fail(std::format("fonction API invalide : {}", id));
	auto r = m_api[size_t(id)](args);
	if (!r)
		Fail(r.Error());
	return r.Value();
}

void PluginHost::BindApi() {
	Game &g = m_game;
	auto blockName = [&g](voxel::BlockId id) { return Value(g.GetContent().blocks.Get(id).name); };
	auto blockOf = [&g](const Value &v) { return g.GetContent().blocks.FindOrCreate(v.AsString()); };
	const auto fill = [&g, blockOf](Args a) -> R {
		const int x0 = IntArg(a, 0), y0 = IntArg(a, 1), z0 = IntArg(a, 2), x1 = IntArg(a, 3), y1 = IntArg(a, 4), z1 = IntArg(a, 5);
		const voxel::BlockId b = blockOf(Arg(a, 6));
		const int64_t volume = int64_t(std::abs(x1 - x0) + 1) * (std::abs(y1 - y0) + 1) * (std::abs(z1 - z0) + 1);
		if (volume > 2'000'000)
			return Err(i18n::Msg("script.error.volume_too_big", volume));
		const std::string_view mode = Arg(a, 7).IsString() ? Arg(a, 7).AsString() : std::string_view("all");
		if (mode != "all" && mode != "hollow" && mode != "walls" && mode != "outline" && mode != "keep")
			return Err(i18n::Msg("script.error.unknown_fill_mode", mode));
		const int lx = std::min(x0, x1), hx = std::max(x0, x1), ly = std::min(y0, y1), hy = std::max(y0, y1), lz = std::min(z0, z1), hz = std::max(z0, z1);
		int64_t n = 0;
		for (int y = ly; y <= hy; ++y)
			for (int z = lz; z <= hz; ++z)
				for (int x = lx; x <= hx; ++x) {
					const int faces = (x == lx || x == hx) + (y == ly || y == hy) + (z == lz || z == hz);
					const bool side = x == lx || x == hx || z == lz || z == hz;
					if ((mode == "hollow" && faces == 0) || (mode == "walls" && !side) || (mode == "outline" && faces < 2) ||
						(mode == "keep" && g.World().GetBlock(x, y, z) != voxel::kAir))
						continue;
					n += g.World().SetBlock(x, y, z, b);
				}
		return Ok(Value(double(n)));
	};
	// ── voxel.* : enregistrement des plugins ───────────────────────────────
	RegisterModule("voxel", {
		{"tr", [](Args a) -> R { return Ok(Value(i18n::Localize(Message(a)))); }},
		{"on", [this](Args a) -> R {
			 if (!Arg(a, 1).IsCallable())
				 return Err(i18n::Msg("script.usage.on"));
			 m_hooks[std::string(Arg(a, 0).AsString())].push_back({m_currentPlugin, Arg(a, 1)});
			 return Ok(Value());
		 }},
		// voxel.interact(cible, fn(ev)) : clic gauche/droit sur un bloc ou une entité.
		// cible : « vanilla:lamp », « #door » (étiquette), « vanilla:pig » (genre d'entité),
		// « block », « entity » ou « * ». ev : button ("left"/"right"), x, y, z, block,
		// entity, kind, player, sneaking. `return false` annule l'action par défaut.
		{"interact", [this](Args a) -> R {
			 if (!Arg(a, 1).IsCallable())
				 return Err(i18n::Msg("script.usage.interact"));
			 m_interactions.push_back({std::string(Arg(a, 0).AsString()), m_currentPlugin, Arg(a, 1)});
			 return Ok(Value());
		 }},
		{"system", [this](Args a) -> R {
			 const Value fn = a.size() > 1 ? Arg(a, 1) : Arg(a, 0);
			 if (!fn.IsCallable())
				 return Err(i18n::Msg("script.usage.system"));
			 // voxel.system(nom, fn, {each: "player"}) : sur un serveur, une fois par joueur, qui est alors
			 // le joueur courant (player.*) et le seul de entity.players().
			 m_systems.push_back({std::string(Arg(a, 0).AsString()), m_currentPlugin, fn, false, Arg(a, 2).Get("each").AsString() == "player"});
			 return Ok(Value());
		 }},
		{"command", [this](Args a) -> R {
			 const Value fn = a.empty() ? Value() : a.back();
			 if (!fn.IsCallable())
				 return Err(std::string("voxel.command(id, usage, description, fn)"));
			 // Options : {roles: "survival" (et plus) ou ["admin", …], cheat: vrai}.
			 const Value opts = a.size() > 4 ? Arg(a, 3) : Value();
			 RoleMask roles = kPlayers;
			 if (const Value r = opts.IsMap() ? opts.Get("roles") : Value(); r.IsString()) {
				 if (const auto role = ParseRole(r.AsString()))
					 roles = RoleMask(kEveryone & ~(MaskOf(*role) - 1));
			 } else if (r.IsList()) {
				 roles = 0;
				 for (const Value &x : *r.AsList())
					 if (const auto role = ParseRole(x.AsString()))
						 roles = RoleMask(roles | MaskOf(*role));
			 }
			 Command c{std::string(Arg(a, 0).AsString()), std::string(Arg(a, 1).AsString()), std::string(Arg(a, 2).AsString()), m_currentPlugin, fn};
			 m_game.Rights().Declare(c.id, roles, opts.IsMap() && opts.Get("cheat").Truthy());
			 m_commands.push_back(std::move(c));
			 return Ok(Value());
		 }},
		// voxel.plugin(id) : version d'un plugin actif, rien sinon (dépendances facultatives).
		{"plugin", [this](Args a) -> R {
			 const voxel::PluginInfo *p = m_manager ? m_manager->Find(Arg(a, 0).AsString()) : nullptr;
			 return Ok(p && p->enabled ? Value(p->version) : Value());
		 }},
		{"setting", [this](Args a) -> R {
			 Value v = SettingValue(Arg(a, 0).AsString());
			 return Ok(v.IsNil() && a.size() > 1 ? Arg(a, 1) : v);
		 }},
		// voxel.emit(nom, données) : vrai si aucun gestionnaire n'a rendu `false`.
		{"emit", [&g, this](Args a) -> R {
			 return Ok(Value(!g.Emit(Arg(a, 0).AsString(), Arg(a, 1), m_currentPlugin.empty() ? "plugin" : m_currentPlugin)));
		 }},
		// voxel.after(secondes, fn [, répéter]) → numéro ; voxel.cancel(numéro). En temps de jeu.
		{"after", [this](Args a) -> R {
			 if (!Arg(a, 1).IsCallable())
				 return Err(std::string("voxel.after(secondes, fn)"));
			 const double seconds = std::max(0.0, Arg(a, 0).AsNumber(0));
			 m_timers.emplace(m_nextTimer, Timer{m_currentPlugin, Arg(a, 1), m_clock + seconds, Arg(a, 2).Truthy() ? std::max(0.05, seconds) : 0.0});
			 return Ok(Value(double(m_nextTimer++)));
		 }},
		{"cancel", [this](Args a) -> R { return Ok(Value(m_timers.erase(uint64_t(std::max(0.0, Arg(a, 0).AsNumber(0)))) > 0)); }},
		// voxel.function(nom, fn(...)) : fonction globale appelable par nom (« onUse » des objets,
		// « call » des blocs et interactions).
		{"function", [this](Args a) -> R {
			 if (Arg(a, 0).AsString().empty() || !Arg(a, 1).IsCallable())
				 return Err(std::string("voxel.function(nom, fn)"));
			 m_functions[std::string(Arg(a, 0).AsString())] = {m_currentPlugin, Arg(a, 1)};
			 return Ok(Arg(a, 0));
		 }},
		// Points d'extension entre plugins : voxel.service(nom, fn) enregistre un fournisseur,
		// voxel.service_call(nom, args…) appelle le premier résultat non nil.
		{"service", [this](Args a) -> R {
			 if (Arg(a, 0).AsString().empty() || !Arg(a, 1).IsCallable())
				 return Err(std::string("voxel.service(nom, fn)"));
			 m_services[std::string(Arg(a, 0).AsString())].push_back({m_currentPlugin, Arg(a, 1)});
			 return Ok(Value());
		 }},
		{"service_call", [this](Args a) -> R {
			 const auto it = m_services.find(std::string(Arg(a, 0).AsString()));
			 if (it == m_services.end())
				 return Ok(Value());
			 const auto args = a.size() > 1 ? a.subspan(1) : std::span<const Value>{};
			 for (const Service &s : it->second) {
				 auto r = CallFunction(s.plugin, s.fn, args);
				 if (!r) {
					 m_game.Log(std::format("[service {}] {}", Arg(a, 0).AsString(), r.Error()));
					 continue;
				 }
				 if (!r.Value().IsNil())
					 return Ok(std::move(r.Value()));
			 }
			 return Ok(Value());
		 }},
		{"skin", [&g, this](Args a) -> R {
			 if (Arg(a, 0).IsNil())
				 return Err(std::string("voxel.skin(id, texture?)"));
			 const std::string plugin = m_currentPlugin.empty() ? "vanilla" : m_currentPlugin;
			 const std::string id = voxel::BlockRegistry::Qualify(std::string(Arg(a, 0).AsString()), plugin);
			 std::string texture = Arg(a, 1).IsNil() ? id : voxel::BlockRegistry::Qualify(std::string(Arg(a, 1).AsString()), plugin);
			 g.GetContent().RegisterSkin({id, SkinName(id), std::move(texture), plugin});
			 return Ok(Value(id));
		 }},
		// voxel.block_tick(cible, fn(x, y, z, block)) : appelé quand un tick aléatoire (moteur,
		// fonctionnalité vanilla:block_ticks) tombe sur un bloc de la cible — « vanilla:fire » ou
		// « #flammable ». Feu, croissance des plantes, propagation de l'herbe…
		{"block_tick", [this](Args a) -> R {
			 if (!Arg(a, 1).IsCallable() || Arg(a, 0).AsString().empty())
				 return Err(i18n::Msg("script.usage.block_tick"));
			 std::string target(Arg(a, 0).AsString());
			 if (!target.starts_with('#'))
				 target = voxel::BlockRegistry::Qualify(target, m_currentPlugin.empty() ? "vanilla" : m_currentPlugin);
			 m_blockTicks.push_back({std::move(target), m_currentPlugin, Arg(a, 1), false});
			 return Ok(Value(double(m_blockTicks.size())));
		 }},
		// voxel.behavior(nom, fn(e, params, dt)) : comportement de créature, appelé à 20 Hz pour
		// chaque créature dont la définition le cite (« behaviors »), avec ses paramètres.
		// `return true` : le comportement prend la main (les suivants attendent).
		{"behavior", [this](Args a) -> R {
			 if (!Arg(a, 1).IsCallable() || Arg(a, 0).AsString().empty())
				 return Err(i18n::Msg("script.usage.behavior"));
			 const std::string plugin = m_currentPlugin.empty() ? "vanilla" : m_currentPlugin;
			 const std::string id = voxel::BlockRegistry::Qualify(std::string(Arg(a, 0).AsString()), plugin);
			 m_behaviors[id] = Behavior{m_currentPlugin, Arg(a, 1), false};
			 return Ok(Value(id));
		 }},
		{"post_effect", [&g](Args a) -> R {
			 // voxel.post_effect(nom, force) : définit un effet de post-traitement
			 // (« underwater », « heat », « glare », « stun », « suffocate »).
			 if (a.size() < 2)
				 return Err(i18n::Msg("script.usage.post_effect"));
			 g.SetPostEffect(Arg(a, 0).AsString(), float(Arg(a, 1).AsNumber()));
			 return Ok(Value());
		 }},
	});

	// ── world.* : voxels, recherche d'entités par grille spatiale, données ──
	RegisterModule("world", {
		{"get", [&g, blockName](Args a) -> R { return Ok(blockName(g.World().GetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)))); }},
		{"set", [&g, blockOf](Args a) -> R {
			 const uint8_t orient = a.size() > 4 ? uint8_t(IntArg(a, 4) & 0xFF) : uint8_t{0};
			 return Ok(Value(g.World().SetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2), blockOf(Arg(a, 3)), orient)));
		 }},
		// world.toggle(x, y, z) : bascule le bloc (porte, lampe) comme un clic droit ; faux s'il ne bascule pas.
		{"toggle", [&g](Args a) -> R { return Ok(Value(g.ToggleBlock({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}))); }},
		{"param", [&g](Args a) -> R { return Ok(Value(int(g.World().GetOrient(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2))))); }},
		{"fill", [fill](Args a) -> R { return fill(a); }},
		{"replace", [&g, blockOf](Args a) -> R {
			 const voxel::BlockId from = blockOf(Arg(a, 6)), to = blockOf(Arg(a, 7));
			 int64_t n = 0;
			 for (int y = std::min(IntArg(a, 1), IntArg(a, 4)); y <= std::max(IntArg(a, 1), IntArg(a, 4)); ++y)
				 for (int z = std::min(IntArg(a, 2), IntArg(a, 5)); z <= std::max(IntArg(a, 2), IntArg(a, 5)); ++z)
					 for (int x = std::min(IntArg(a, 0), IntArg(a, 3)); x <= std::max(IntArg(a, 0), IntArg(a, 3)); ++x)
						 if (g.World().GetBlock(x, y, z) == from)
							 n += g.World().SetBlock(x, y, z, to);
			 return Ok(Value(double(n)));
		 }},
		{"count", [&g](Args a) -> R {
			 core::RobinMap<voxel::BlockId, int> counts;
			 for (int y = std::min(IntArg(a, 1), IntArg(a, 4)); y <= std::max(IntArg(a, 1), IntArg(a, 4)); ++y)
				 for (int z = std::min(IntArg(a, 2), IntArg(a, 5)); z <= std::max(IntArg(a, 2), IntArg(a, 5)); ++z)
					 for (int x = std::min(IntArg(a, 0), IntArg(a, 3)); x <= std::max(IntArg(a, 0), IntArg(a, 3)); ++x)
						 ++counts[g.World().GetBlock(x, y, z)];
			 Map m;
			 for (const auto &e : counts)
				 m.emplace(g.GetContent().blocks.Get(e.key).name, Value(e.value));
			 return Ok(Value(std::move(m)));
		 }},
		{"surface", [&g](Args a) -> R { return Ok(Value(g.World().SurfaceHeight(IntArg(a, 0), IntArg(a, 1)))); }},
		{"ground", [&g](Args a) -> R { return Ok(Value(g.World().SurfaceHeight(IntArg(a, 0), IntArg(a, 1)))); }},
		{"structure", [&g](Args a) -> R {
			 const std::string name = voxel::BlockRegistry::Qualify(std::string(Arg(a, 0).AsString()), "vanilla");
			 const voxel::Structure *st = g.GetContent().plugins.FindStructure(name);
			 if (!st)
				 return Err(i18n::Msg("script.error.unknown_structure", name));
			 const size_t n = g.World().PlaceStructure(*st, IntArg(a, 1), IntArg(a, 2), IntArg(a, 3));
			 return Ok(Value(double(n)));
		 }},
		{"dimension", [&g](Args) -> R { return Ok(Value(g.CurrentDimension().id)); }},
		{"default_dimension", [&g](Args) -> R { return Ok(Value(g.MainDimension())); }},
		// world.schedule_tick(x, y, z, secondes) : tick programmé du bloc (voxel.block_tick).
		{"schedule_tick", [&g](Args a) -> R {
			 g.ScheduleBlockTick({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}, float(Arg(a, 3).AsNumber(1)));
			 return Ok(Value());
		 }},
		// world.biome(x, z) → « vanilla:plains », « vanilla:swamp »… (climat du générateur).
		{"biome", [&g](Args a) -> R { return Ok(Value(g.BiomeAt(IntArg(a, 0), IntArg(a, 1)))); }},
		// world.climate(x, z) → {height, temperature, humidity, biome}.
		{"climate", [&g](Args a) -> R {
			 const voxel::ColumnSample c = g.World().Terrain().Sample(IntArg(a, 0), IntArg(a, 1));
			 return Ok(Value(Map{{"height", Value(c.height)}, {"temperature", Value(c.temperature)}, {"humidity", Value(c.humidity)},
										 {"biome", Value(g.BiomeAt(IntArg(a, 0), IntArg(a, 1)))}}));
		 }},
		// world.drop(objet, n, x, y, z) : objet au sol (ramassé au contact).
		{"drop", [&g, this](Args a) -> R {
			 const ItemId id = g.GetContent().FindItem(Arg(a, 0).AsString());
			 if (id == 0)
				 return Err(i18n::Msg("script.error.unknown_item", Arg(a, 0).AsString()));
			 return Ok(EntityValue(g.DropItem(id, std::max(1, Arg(a, 1).AsInt(1)),
											  {float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber()), float(Arg(a, 4).AsNumber())})));
		 }},
		// world.sky_light(x, y, z) : lumière du ciel 0..15 (0 : grotte).
		{"sky_light", [&g](Args a) -> R {
			 return Ok(Value(std::round(double(g.SkyLightNear({float(IntArg(a, 0)) + 0.5f, float(IntArg(a, 1)) + 0.5f, float(IntArg(a, 2)) + 0.5f})) * 15.0)));
		 }},
		// world.light(x, y, z) : lumière des blocs (torches, lave…) 0..15 autour du joueur.
		{"light", [&g](Args a) -> R {
			 return Ok(Value(std::round(double(g.BlockLightNear({float(IntArg(a, 0)) + 0.5f, float(IntArg(a, 1)) + 0.5f, float(IntArg(a, 2)) + 0.5f})) * 15.0)));
		 }},
		// world.particles(x, y, z, bloc, {count, speed, size, life}) : éclats des textures du bloc.
		{"particles", [&g](Args a) -> R {
			 const Value &o = Arg(a, 4);
			 const voxel::BlockId id = g.GetContent().blocks.Find(Arg(a, 3).AsString());
			 g.BlockParticles({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}, id, o.Get("count").AsInt(24), float(o.Get("speed").AsNumber(1.6)),
							  float(o.Get("size").AsNumber(0.11)), float(o.Get("life").AsNumber(0.8)));
			 return Ok(Value());
		 }},
		// world.weather() : météo en cours (« clear », « rain », « snow »).
		{"weather", [&g](Args) -> R { return Ok(Value(WeatherId(g.CurrentWeather()))); }},
		// world.weather_intensity() : intensité lissée 0..1 (fondu pluie/neige).
		{"weather_intensity", [&g](Args) -> R { return Ok(Value(double(g.WeatherIntensity()))); }},
		// world.set_weather("clear"|"rain"|"snow" [, secondes]) : change la météo (0 : durée automatique).
		{"set_weather", [&g](Args a) -> R {
			 const auto kind = ParseWeather(Arg(a, 0).AsString());
			 if (!kind)
				 return Err(i18n::Msg("script.error.unknown_weather", Arg(a, 0).AsString()));
			 g.SetWeather(*kind, float(Arg(a, 1).AsNumber(0.0)));
			 return Ok(Value());
		 }},
		// world.season() : saison en cours (« spring », « summer », « autumn », « winter »).
		{"season", [&g](Args) -> R { return Ok(Value(SeasonId(g.Season()))); }},
		// world.season_date() : date dans l'année, de 0 (début du printemps) à 4.
		{"season_date", [&g](Args) -> R { return Ok(Value(double(g.SeasonDate()))); }},
		// world.set_season(saison | date) : change la saison ; la neige s'adapte.
		{"set_season", [&g](Args a) -> R {
			 if (Arg(a, 0).IsNumber()) {
				 g.SetSeason(float(Arg(a, 0).AsNumber()));
				 return Ok(Value());
			 }
			 const auto season = ParseSeason(Arg(a, 0).AsString());
			 if (!season)
				 return Err(i18n::Msg("script.error.unknown_season", Arg(a, 0).AsString()));
			 g.SetSeason(float(*season) + 0.5f);
			 return Ok(Value());
		 }},
		// world.snow_depth() : manteau neigeux général, en couches (0 à 8).
		{"snow_depth", [&g](Args) -> R { return Ok(Value(double(g.SnowPack()))); }},
		// world.load(x0, y0, z0, x1, y1, z1) : vrai si la zone est chargée (le streaming suit le joueur).
		{"load", [&g](Args a) -> R {
			 return Ok(Value(g.World().IsLoaded(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)) && g.World().IsLoaded(IntArg(a, 3), IntArg(a, 4), IntArg(a, 5))));
		 }},
		{"loaded", [&g](Args a) -> R { return Ok(Value(g.World().IsLoaded(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)))); }},
		// world.block_info(x, y, z) → {name, solid, liquid, light, tags, hardness} (règles des plugins).
		{"block_info", [&g](Args a) -> R {
			 const voxel::BlockDef &d = g.GetContent().blocks.Get(g.World().GetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)));
			 List tags;
			 for (const std::string &t : d.tags)
				 tags.emplace_back(t);
			 return Ok(Value(Map{{"name", Value(d.name)}, {"solid", Value(d.solid)}, {"liquid", Value(d.IsLiquid())},
										 {"light", Value(double(d.light))}, {"hardness", Value(d.hardness)},
										 {"slipperiness", Value(double(d.surfaceSlipperiness))}, {"speed", Value(double(d.surfaceSpeed))},
										 {"tags", Value(std::move(tags))}}));
		 }},
		// world.opaque(x, y, z) : bloc plein qui cache la vue.
		{"opaque", [&g](Args a) -> R { return Ok(Value(g.GetContent().blocks.IsOpaque(g.World().GetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2))))); }},
		{"time_here", [&g](Args) -> R { return Ok(Value(g.TimeOfDay())); }},
		{"entities", [&g, this](Args a) -> R {
			 // Recherche de voisinage par la grille spatiale des chunks (O(1) par chunk voisin).
			 std::vector<ecs::Entity> found;
			 const math::FVector3 p{float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())};
			 // Filtre : genre exact (« vanilla:pig »), catégorie (« creature », « player », « item »)
			 // ou étiquette (« #hostile »).
			 const std::string_view filter = Arg(a, 4).AsString();
			 const bool exact = filter.find(':') != std::string_view::npos;
			 g.World().QueryEntities(p, float(Arg(a, 3).AsNumber(16)), found, exact ? filter : std::string_view{});
			 List l;
			 for (ecs::Entity e : found)
				 if (exact || g.EntityMatches(e, filter))
					 l.push_back(EntityValue(e));
			 return Ok(Value(std::move(l)));
		 }},
		{"spawn", [&g, this](Args a) -> R {
			 // world.spawn(genre, x, y, z [, errance]) : d'après la définition du genre (taille, vie…).
			 const std::string kind = Arg(a, 0).IsString() ? voxel::BlockRegistry::Qualify(std::string(Arg(a, 0).AsString()), "vanilla") : std::string("vanilla:creature");
			 const math::FVector3 at{float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(EntityValue(g.SpawnCreature(kind, at, Arg(a, 4).IsNil() ? true : Arg(a, 4).Truthy())));
		 }},
		{"raycast", [&g](Args a) -> R {
			 const math::FVector3 o{float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())};
			 const math::FVector3 d{float(Arg(a, 3).AsNumber()), float(Arg(a, 4).AsNumber()), float(Arg(a, 5).AsNumber())};
			 auto hit = g.World().Raycast(o, d, float(Arg(a, 6).AsNumber(64)));
			 if (!hit)
				 return Ok(Value());
			 const math::IVec3 adj = hit->block + hit->normal; // cellule devant la face touchée
			 return Ok(Value(Map{{"x", Value(hit->block.x)}, {"y", Value(hit->block.y)}, {"z", Value(hit->block.z)},
										 {"ax", Value(adj.x)}, {"ay", Value(adj.y)}, {"az", Value(adj.z)},
										 {"block", Value(g.GetContent().blocks.Get(hit->id).name)}, {"distance", Value(hit->distance)}}));
		 }},
		// world.generator() : générateur de plugin de ce monde (« vanilla:islands »), vide pour le terrain du jeu.
		{"generator", [&g](Args) -> R { return Ok(Value(g.World().Terrain().Settings().script)); }},
		{"data", [&g](Args a) -> R {
			 const std::string v = g.World().Storage().GetMeta(std::format("data:{}", Arg(a, 0).AsString()));
			 if (v.empty())
				 return Ok(Value());
			 auto j = dataio::ParseJson(v);
			 return Ok(j ? FromJson(j.Value()) : Value());
		 }},
		{"set_data", [&g](Args a) -> R {
			 g.World().Storage().SetMeta(std::format("data:{}", Arg(a, 0).AsString()), dataio::WriteJson(ToJson(Arg(a, 1)), -1));
			 return Ok(Value());
		 }},
	});

	// ── entity.* ──────────────────────────────────────────────────────────
	auto transform = [&g, this](const Value &v) { return g.Ecs().Get<voxel::Transform>(ToEntity(v)); };
	// ── Inventaire et état du joueur (entity.give/take/held/sneaking/armor) ──
	RegisterModule("entity", {
		{"give", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(0.0));
			 const ItemId item = g.GetContent().FindItem(Arg(a, 1).AsString());
			 if (item == 0)
				 return Err(i18n::Msg("script.error.unknown_item", Arg(a, 1).AsString()));
			 const int n = std::max(1, Arg(a, 2).AsInt(1));
			 return Ok(Value(double(n - g.Give(item, n))));
		 }},
		{"take", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(0.0));
			 const ItemId item = g.GetContent().FindItem(Arg(a, 1).AsString());
			 return Ok(Value(double(item ? g.Take(item, std::max(1, Arg(a, 2).AsInt(1))) : 0)));
		 }},
		{"count", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(0.0));
			 return Ok(Value(double(g.CountOf(g.GetContent().FindItem(Arg(a, 1).AsString())))));
		 }},
		{"held", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value());
			 const bool left = Arg(a, 1).AsString() == "left";
			 const ItemStack &s = g.Held(!left);
			 return Ok(s.Empty() ? Value() : Value(g.GetContent().ItemName(s.id)));
		 }},
		{"sneaking", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 return Ok(Value(ToEntity(Arg(a, 0)) == g.Player() && g.Crouching()));
		 }},
		{"armor", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(0.0));
			 if (const auto slot = ParseArmorSlot(Arg(a, 1).AsString())) {
				 const ItemStack &s = g.ArmorPiece(*slot);
				 return Ok(s.Empty() ? Value() : Value(g.GetContent().ItemName(s.id)));
			 }
			 return Ok(Value(double(g.ArmorPoints())));
		 }},
		{"equip", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(false));
			 return Ok(Value(g.EquipArmor(g.GetContent().FindItem(Arg(a, 1).AsString()))));
		 }},
	});
	RegisterModule("player", {
		// player.emote("wave" | "wave_both" | "wave_small" | "equip_armor")
		{"emote", [&g](Args a) -> R {
			 const auto gesture = voxel::ParseAvatarGesture(Arg(a, 0).AsString());
			 if (!gesture)
				 return Err(i18n::Msg("script.usage.emote"));
			 g.PlayGesture(*gesture);
			 return Ok(Value());
		 }},
		// player.swim_style() → nage courante ; player.swim_style("brasse") la change.
		{"swim_style", [&g](Args a) -> R {
			 if (!a.empty()) {
				 const auto style = voxel::ParseSwimStyle(Arg(a, 0).AsString());
				 if (!style)
					 return Err(i18n::Msg("script.usage.swim_style"));
				 g.SetSwimStyle(*style);
			 }
			 return Ok(Value(voxel::SwimStyleId(g.SwimStyle())));
		 }},
		{"state", [&g](Args) -> R { return Ok(Value(voxel::AvatarStateId(g.PlayerState()))); }},
		{"sit", [&g](Args a) -> R { return Ok(Value(g.SitOn({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}))); }},
		{"sleep", [&g](Args a) -> R { return Ok(Value(g.SleepIn({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}))); }},
		{"stand", [&g](Args) -> R {
			 g.StandUp();
			 return Ok(Value());
		 }},
		// player.crouch(vrai/faux) : s'accroupir sans maintenir Maj.
		{"crouch", [&g](Args a) -> R {
			 g.SetCrouchLock(a.empty() || Arg(a, 0).Truthy());
			 return Ok(Value());
		 }},
		// player.eye() : œil du joueur {x, y, z}, départ de sa visée (debout, accroupi, tête en bas).
		{"eye", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, a.empty() ? ecs::Entity{} : ToEntity(Arg(a, 0)));
			 const math::FVector3 p = g.PlayerEye();
			 return Ok(Value(Map{{"x", Value(p.x)}, {"y", Value(p.y)}, {"z", Value(p.z)}}));
		 }},
		// player.click("left" | "right") : clic sur l'objet visé (automatisation, tests).
		{"click", [&g](Args a) -> R {
			 g.QueueClick(Arg(a, 0).AsString() == "right");
			 return Ok(Value());
		 }},
		// player.look(cap°, tangage°) : oriente le regard.
		{"look", [&g](Args a) -> R {
			 g.SetLook(float(Arg(a, 0).AsNumber()) * math::DEG2RAD, float(Arg(a, 1).AsNumber()) * math::DEG2RAD);
			 return Ok(Value());
		 }},
		// player.inventory() : ouvre/ferme le menu d'inventaire.
		{"inventory", [&g](Args a) -> R {
			 if (!a.empty()) // player.inventory("porte") : ouvre avec une recherche (créatif)
				 g.SetCreativeSearch(std::string(Arg(a, 0).AsString()));
			 g.ToggleInventory();
			 return Ok(Value(g.InventoryOpen()));
		 }},
		// player.gamemode("survival" | "creative")
		{"gamemode", [&g](Args a) -> R {
			 if (g.Headless()) { // serveur : le mode du joueur courant, pas celui du monde
				 if (!a.empty())
					 g.SetPlayerMode(Arg(a, 0).AsString() == "creative" ? 1 : 0);
				 return Ok(Value(g.Creative() ? "creative" : "survival"));
			 }
			 WorldSettings w = g.WorldInfo();
			 if (!a.empty())
				 w.gameMode = Arg(a, 0).AsString() == "creative" ? 1 : 0;
			 g.ApplyWorldSettings(w);
			 return Ok(Value(g.Creative() ? "creative" : "survival"));
		 }},
		// ── Vitaux (mécanismes) : les règles qui les font évoluer sont dans les plugins ──
		{"hunger", [&g](Args) -> R { return Ok(Value(g.Hunger())); }},
		{"set_hunger", [&g](Args a) -> R {
			 g.SetHunger(float(Arg(a, 0).AsNumber(g.Hunger())));
			 return Ok(Value(g.Hunger()));
		 }},
		{"saturation", [&g](Args) -> R { return Ok(Value(g.Saturation())); }},
		{"set_saturation", [&g](Args a) -> R {
			 g.SetSaturation(float(Arg(a, 0).AsNumber(g.Saturation())));
			 return Ok(Value(g.Saturation()));
		 }},
		{"air", [&g](Args) -> R { return Ok(Value(g.Air())); }},
		{"set_air", [&g](Args a) -> R {
			 g.SetAir(float(Arg(a, 0).AsNumber(g.Air())));
			 return Ok(Value(g.Air()));
		 }},
		{"xp", [&g](Args) -> R { return Ok(Value(double(g.Xp()))); }},
		{"level", [&g](Args) -> R { return Ok(Value(double(g.XpLevel()))); }},
		{"add_xp", [&g](Args a) -> R {
			 g.AddXp(Arg(a, 0).AsInt(1));
			 return Ok(Value(double(g.Xp())));
		 }},
		{"set_xp", [&g](Args a) -> R {
			 g.SetXp(Arg(a, 0).AsInt(0));
			 return Ok(Value());
		 }},
		{"health", [&g](Args) -> R {
			 const auto *h = g.Ecs().Get<voxel::Health>(g.Player());
			 return Ok(h ? Value(h->current) : Value());
		 }},
		{"heal", [&g](Args a) -> R {
			 g.HealPlayer(float(Arg(a, 0).AsNumber(1)));
			 return Ok(Value());
		 }},
		// player.damage(montant, cause) : « fall », « lava », « drown », « starve », « magic »…
		{"damage", [&g](Args a) -> R {
			 g.DamagePlayer(float(Arg(a, 0).AsNumber(1)), Arg(a, 1).IsString() ? Arg(a, 1).AsString() : std::string_view("generic"));
			 return Ok(Value());
		 }},
		{"dead", [&g](Args) -> R { return Ok(Value(g.Dead())); }},
		// player.input() → {forward, right, jump, sneak, sprint} : commandes du moment (−1..1 ou vrai/faux).
		{"input", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, a.empty() ? ecs::Entity{} : ToEntity(Arg(a, 0)));
			 const PlayerInput &in = g.Input();
			 return Ok(Value(Map{{"forward", Value(double(in.moveZ))}, {"right", Value(double(in.moveX))}, {"jump", Value(in.jump)},
										 {"sneak", Value(in.crouch)}, {"sprint", Value(in.sprint)}}));
		 }},
		// player.travel(dimension [, x, y, z]) : change de dimension (image suivante) ; faux si inconnue.
		{"travel", [&g](Args a) -> R {
			 std::optional<math::FVector3> at;
			 if (a.size() >= 4)
				 at = math::FVector3{float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(Value(g.Travel(Arg(a, 0).AsString(), at)));
		 }},
		{"creative", [&g](Args) -> R { return Ok(Value(g.Creative())); }},
		{"flying", [&g](Args) -> R { return Ok(Value(g.Flying())); }},
		{"set_spawn", [&g](Args a) -> R {
			 if (a.empty())
				 g.SetSpawnPoint(std::nullopt);
			 else
				 g.SetSpawnPoint(math::FVector3{float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())});
			 return Ok(Value());
		 }},
		{"spawn", [&g](Args) -> R { return Ok(Vec(g.SpawnPoint())); }},
		// player.set_modifiers({speed, jump, mining, gravity}) : multiplicateurs (effets de statut).
		{"set_modifiers", [&g](Args a) -> R {
			 const Value &m = Arg(a, 0);
			 Game::MovementScale s;
			 if (m.IsMap()) {
				 s.speed = std::clamp(float(m.Get("speed").AsNumber(1)), 0.f, 10.f);
				 s.jump = std::clamp(float(m.Get("jump").AsNumber(1)), 0.f, 5.f);
				 s.mining = std::clamp(float(m.Get("mining").AsNumber(1)), 0.01f, 20.f);
				 s.gravity = std::clamp(float(m.Get("gravity").AsNumber(1)), -2.f, 5.f);
			 }
			 g.SetMovementScale(s);
			 return Ok(Value());
		 }},
		{"modifiers", [&g](Args) -> R {
			 const Game::MovementScale &s = g.Movement();
			 return Ok(Value(Map{{"speed", Value(s.speed)}, {"jump", Value(s.jump)}, {"mining", Value(s.mining)}, {"gravity", Value(s.gravity)}}));
		 }},
		// player.camera("first" | "back" | "front" | "side")
		{"camera", [&g](Args a) -> R {
			 const std::string_view m = Arg(a, 0).AsString();
			 if (m == "first")
				 g.SetCameraMode(CameraMode::FirstPerson);
			 else if (m == "back")
				 g.SetCameraMode(CameraMode::ThirdBack);
			 else if (m == "front")
				 g.SetCameraMode(CameraMode::ThirdFront);
			 else if (m == "side")
				 g.SetCameraMode(CameraMode::ThirdSide);
			 return Ok(Value());
		 }},
	});
	RegisterModule("entity", {
		{"pos", [transform](Args a) -> R {
			 const auto *t = transform(Arg(a, 0));
			 return Ok(t ? Vec(t->position) : Value());
		 }},
		{"set_pos", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 const math::FVector3 p{float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 if (e == g.Player())
				 g.Teleport(p);
			 else if (auto *t = g.Ecs().Get<voxel::Transform>(e))
				 t->position = p;
			 return Ok(Value());
		 }},
		// entity.travel(e, dimension [, x, y, z]) : le joueur seulement (les autres restent dans leur monde).
		{"travel", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(false));
			 std::optional<math::FVector3> at;
			 if (a.size() >= 5)
				 at = math::FVector3{float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber()), float(Arg(a, 4).AsNumber())};
			 return Ok(Value(g.Travel(Arg(a, 1).AsString(), at)));
		 }},
		{"players", [this](Args) -> R {
			 List l;
			 if (m_playerScope) // système « par joueur » : seulement celui pour qui il tourne
				 l.push_back(EntityValue(m_game.Player()));
			 else
				 for (const ecs::Entity e : m_game.PlayerEntities())
					 l.push_back(EntityValue(e));
			 return Ok(Value(std::move(l)));
		 }},
		// entity.player_name(e) : pseudo du joueur ; entity.role(e) : « admin », « developer », « creative », « survival », « visitor ».
		{"player_name", [this](Args a) -> R { return Ok(Value(m_game.PlayerName(ToEntity(Arg(a, 0))))); }},
		{"role", [this](Args a) -> R { return Ok(Value(std::string(RoleId(m_game.PlayerRole(ToEntity(Arg(a, 0))))))); }},
		// entity.mount(joueur, véhicule, x, y, z) : porté par l'entité, siège dans son repère (avant = −z).
		{"mount", [&g, this](Args a) -> R {
			 const ecs::Entity rider = ToEntity(Arg(a, 0));
			 const PlayerScope scope(g, rider);
			 return Ok(Value(rider == g.Player() && g.Mount(ToEntity(Arg(a, 1)), {float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber()), float(Arg(a, 4).AsNumber())})));
		 }},
		{"dismount", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 g.Dismount();
			 return Ok(Value());
		 }},
		{"vehicle", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 return Ok(ToEntity(Arg(a, 0)) == g.Player() && g.Ridden() ? EntityValue(g.Ridden()->vehicle) : Value());
		 }},
		{"riders", [&g, this](Args a) -> R {
			 List l;
			 for (const ecs::Entity e : g.Riders(ToEntity(Arg(a, 0))))
				 l.push_back(EntityValue(e));
			 return Ok(Value(std::move(l)));
		 }},
		// entity.set_body(e, {step, friction, jump, collide}) : réglages physiques d'une créature ou d'un véhicule.
		{"set_body", [&g, this](Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 const Value &o = Arg(a, 1);
			 if (auto *b = g.IsPlayer(e) ? nullptr : g.Ecs().Get<voxel::Body>(e); b && o.IsMap()) {
				 b->stepHeight = std::clamp(float(o.Get("step").AsNumber(double(b->stepHeight))), 0.f, 4.f);
				 b->friction = std::max(0.f, float(o.Get("friction").AsNumber(double(b->friction))));
				 b->jumpSpeed = std::max(0.f, float(o.Get("jump").AsNumber(double(b->jumpSpeed))));
				 if (!o.Get("collide").IsNil())
					 b->collide = o.Get("collide").Truthy();
			 }
			 return Ok(Value());
		 }},
		// entity.yaw(e) : cap (0 : vers −z) ; entity.set_yaw(e, cap).
		{"yaw", [&g, this](Args a) -> R {
			 const auto *t = g.Ecs().Get<voxel::Transform>(ToEntity(Arg(a, 0)));
			 return Ok(t ? Value(t->yaw) : Value());
		 }},
		{"set_yaw", [&g, this](Args a) -> R {
			 if (auto *t = g.Ecs().Get<voxel::Transform>(ToEntity(Arg(a, 0))))
				 t->yaw = float(Arg(a, 1).AsNumber());
			 return Ok(Value());
		 }},
		// entity.scale(e) ; entity.set_scale(e, taille) : taille d'un individu par rapport à son genre.
		{"scale", [&g, this](Args a) -> R {
			 const auto *s = g.Ecs().Get<voxel::Growth>(ToEntity(Arg(a, 0)));
			 return Ok(Value(s ? s->scale : 1.f));
		 }},
		{"set_scale", [&g, this](Args a) -> R {
			 g.SetGrowth(ToEntity(Arg(a, 0)), float(Arg(a, 1).AsNumber(1)));
			 return Ok(Value());
		 }},
		// entity.animate(e, animation, boucle) : animation du modèle ; vide : revient à l'allure.
		{"animate", [&g, this](Args a) -> R {
			 g.PlayClip(ToEntity(Arg(a, 0)), Arg(a, 1).AsString(), Arg(a, 2).Truthy());
			 return Ok(Value());
		 }},
		// entity.spin(e, rad/s) : rotation continue, sans à-coup entre deux pas de jeu.
		{"spin", [&g, this](Args a) -> R {
			 g.SetSpin(ToEntity(Arg(a, 0)), float(Arg(a, 1).AsNumber()));
			 return Ok(Value());
		 }},
		// entity.drive(e, {throttle, steer, brake, handbrake, power, grip}) : commandes d'un véhicule (JSON « vehicle »).
		{"drive", [&g, this](Args a) -> R {
			 voxel::VehicleState *s = g.VehicleStateOf(ToEntity(Arg(a, 0)));
			 const Value &o = Arg(a, 1);
			 if (!s || !o.IsMap())
				 return Ok(Value(false));
			 s->input = {.throttle = float(o.Get("throttle").AsNumber()), .steer = float(o.Get("steer").AsNumber()), .brake = o.Get("brake").Truthy(), .handbrake = o.Get("handbrake").Truthy(),
						 .power = std::clamp(float(o.Get("power").AsNumber(1)), 0.f, 10.f), .grip = std::clamp(float(o.Get("grip").AsNumber(1)), 0.f, 10.f)};
			 return Ok(Value(true));
		 }},
		// entity.driving(e) → {speed, slide, impact, pitch, roll, contacts, wheels, tipping, top_speed}
		{"driving", [&g, this](Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 const voxel::VehicleState *s = g.VehicleStateOf(e);
			 if (!s)
				 return Ok(Value());
			 const voxel::VehicleDef *def = g.VehicleOf(g.Ecs().Get<voxel::Kind>(e)->id);
			 return Ok(Value(Map{{"speed", Value(double(s->speed))}, {"slide", Value(double(s->slide))}, {"impact", Value(double(s->impact))}, {"pitch", Value(double(s->pitch))},
								 {"roll", Value(double(s->roll))}, {"contacts", Value(double(s->Contacts()))}, {"wheels", Value(double(def->wheels.size()))}, {"tipping", Value(s->tipping)},
								 {"top_speed", Value(double(def->topSpeed))}}));
		 }},
		// entity.inventory(joueur) → [[case, objet, nombre], …] : 36 cases, armure (36 à 39), main gauche (40).
		{"inventory", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 List l;
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 for (size_t i = 0; const ItemStack &s : g.InventorySnapshot()) {
					 if (!s.Empty())
						 l.emplace_back(List{Value(double(i)), Value(g.GetContent().ItemName(s.id)), Value(double(s.count))});
					 ++i;
				 }
			 return Ok(Value(std::move(l)));
		 }},
		// entity.set_inventory(joueur, liste) : remplace tout (liste vide : vide tout).
		{"set_inventory", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(false));
			 std::array<ItemStack, 41> next{};
			 if (const List *l = Arg(a, 1).AsList())
				 for (const Value &it : *l)
					 if (const List *s = it.AsList(); s && s->size() >= 3)
						 if (const int at = (*s)[0].AsInt(-1), n = (*s)[2].AsInt(0); at >= 0 && size_t(at) < next.size() && n > 0)
							 if (const ItemId id = g.GetContent().FindItem((*s)[1].AsString()))
								 next[size_t(at)] = {id, n};
			 g.SetInventory(next);
			 g.SetCursor({});
			 return Ok(Value(true));
		 }},
		// entity.nearest_player(e [, portée]) : le joueur s'il est à portée (et vivant), sinon nil.
		{"nearest_player", [&g, this](Args a) -> R {
			 const auto *from = g.Ecs().Get<voxel::Transform>(ToEntity(Arg(a, 0)));
			 const float range = a.size() >= 2 && !Arg(a, 1).IsNil() ? float(Arg(a, 1).AsNumber(16)) : 1e9f;
			 ecs::Entity best;
			 float bestD = range * range;
			 for (const ecs::Entity e : g.PlayerEntities()) {
				 const auto *pt = g.Ecs().Get<voxel::Transform>(e);
				 bool away = !pt;
				 g.WithPlayer(e, [&] { away = away || g.Dead() || g.Visitor(); });
				 if (away)
					 continue;
				 const float d = from ? (from->position - pt->position).LengthSq() : range >= 1e9f ? 0.f : 1e30f;
				 if (d <= bestD) {
					 bestD = d;
					 best = e;
				 }
			 }
			 return Ok(best ? EntityValue(best) : Value());
		 }},
		{"tags", [&g, this](Args a) -> R {
			 List l;
			 for (std::string &t : g.EntityTags(ToEntity(Arg(a, 0))))
				 l.emplace_back(std::move(t));
			 return Ok(Value(std::move(l)));
		 }},
		{"has_tag", [&g, this](Args a) -> R {
			 const auto tags = g.EntityTags(ToEntity(Arg(a, 0)));
			 return Ok(Value(std::ranges::find(tags, std::string(Arg(a, 1).AsString())) != tags.end()));
		 }},
		{"health", [&g, this](Args a) -> R {
			 const auto *h = g.Ecs().Get<voxel::Health>(ToEntity(Arg(a, 0)));
			 return Ok(h ? Value(h->current) : Value());
		 }},
		{"max_health", [&g, this](Args a) -> R {
			 const auto *h = g.Ecs().Get<voxel::Health>(ToEntity(Arg(a, 0)));
			 return Ok(h ? Value(h->max) : Value());
		 }},
		{"set_health", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (auto *h = g.Ecs().Get<voxel::Health>(e)) {
				 if (a.size() > 2)
					 h->max = std::max(1.f, float(Arg(a, 2).AsNumber(h->max)));
				 h->current = std::clamp(float(Arg(a, 1).AsNumber(h->current)), 0.f, h->max);
				 if (h->current <= 0.f && !g.IsPlayer(e))
					 g.KillEntity(e);
			 }
			 return Ok(Value());
		 }},
		{"heal", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (e == g.Player())
				 g.HealPlayer(float(Arg(a, 1).AsNumber(1)));
			 else if (auto *h = g.Ecs().Get<voxel::Health>(e))
				 h->current = std::min(h->max, h->current + float(Arg(a, 1).AsNumber(1)));
			 return Ok(Value());
		 }},
		// entity.effect(e, id, secondes, niveau) : effet de statut (décompte par le moteur ; l'action
		// est donnée par les plugins, voir plugins/vanilla/src/survival.cpp).
		{"effect", [&g, this](Args a) -> R {
			 g.AddEffect(ToEntity(Arg(a, 0)), Arg(a, 1).AsString(), float(Arg(a, 2).AsNumber(10)), Arg(a, 3).AsInt(1));
			 return Ok(Value());
		 }},
		{"has_effect", [&g, this](Args a) -> R { return Ok(Value(double(g.EffectLevel(ToEntity(Arg(a, 0)), Arg(a, 1).AsString())))); }},
		{"clear_effect", [&g, this](Args a) -> R {
			 g.RemoveEffect(ToEntity(Arg(a, 0)), Arg(a, 1).AsString());
			 return Ok(Value());
		 }},
		{"effects", [&g, this](Args a) -> R {
			 List l;
			 for (const Game::StatusEffect &x : g.Effects(ToEntity(Arg(a, 0))))
				 l.emplace_back(Map{{"id", Value(x.id)}, {"remaining", Value(x.remaining)}, {"level", Value(double(x.level))}});
			 return Ok(Value(std::move(l)));
		 }},
		{"add_xp", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 g.AddXp(Arg(a, 1).AsInt(1));
			 return Ok(Value());
		 }},
		// entity.body(e) → {half, on_ground, gravity (1 / 0), collide, sneaking, jumping, flying,
		// in_liquid, head_in_liquid} : l'état physique (règles de survie, bottes…).
		{"body", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 const auto *b = g.Ecs().Get<voxel::Body>(e);
			 const auto *t = g.Ecs().Get<voxel::Transform>(e);
			 const auto *v = g.Ecs().Get<voxel::Velocity>(e);
			 if (!b || !t)
				 return Ok(Value());
			 auto liquid = [&](float dy) {
				 const int x = math::FastFloor(t->position.x), y = math::FastFloor(t->position.y + dy), z = math::FastFloor(t->position.z);
				 return g.World().IsLoaded(x, y, z) && g.GetContent().blocks.Get(g.World().GetBlock(x, y, z)).IsLiquid();
			 };
			 const bool player = e == g.Player();
			 return Ok(Value(Map{{"half", Vec(b->halfExtents)},
										 {"on_ground", Value(b->onGround)},
										 {"gravity", Value(double(player ? g.PlayerGravity() : b->gravity))},
										 {"collide", Value(b->collide)},
										 {"sneaking", Value(player && g.Crouching())},
										 {"jumping", Value(!b->onGround && v && v->value.y > 0.1f)},
										 {"flying", Value(player && g.Flying())},
										 {"in_liquid", Value(liquid(-b->halfExtents.y * 0.5f))},
										 {"head_in_liquid", Value(liquid(b->halfExtents.y * 0.55f))}}));
		 }},
		{"exists", [&g, this](Args a) -> R { return Ok(Value(g.Ecs().IsAlive(ToEntity(Arg(a, 0))))); }},
		{"kind", [&g, this](Args a) -> R {
			 const auto *k = g.Ecs().Get<voxel::Kind>(ToEntity(Arg(a, 0)));
			 return Ok(k ? Value(k->id) : Value());
		 }},
		{"skin", [&g, this](Args a) -> R {
			 const auto *s = g.Ecs().Get<voxel::Skin>(ToEntity(Arg(a, 0)));
			 return Ok(s ? Value(std::string(avatar::SplitLook(s->id).skin)) : Value());
		 }},
		{"set_skin", [&g, this](Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (!g.Ecs().IsAlive(e))
				 return Ok(Value(false));
			 const std::string plugin = m_currentPlugin.empty() ? "vanilla" : m_currentPlugin;
			 const std::string qualified = voxel::BlockRegistry::Qualify(std::string(Arg(a, 1).AsString()), plugin);
			 g.Ecs().Add(e, voxel::Skin{qualified});
			 return Ok(Value(true));
		 }},
		{"forward", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, a.empty() ? ecs::Entity{} : ToEntity(Arg(a, 0)));
			 return Ok(Vec(g.Camera().Forward()));
		 }},
		// entity.look(e, angle) : oriente l'entité (angle = atan2(dx, dz), convention des plugins) ;
		// entity.look() : regard de la caméra {yaw, pitch}.
		{"look", [&g, this](Args a) -> R {
			 if (a.size() >= 2) {
				 if (auto *t = g.Ecs().Get<voxel::Transform>(ToEntity(Arg(a, 0))))
					 t->yaw = math::PI - float(Arg(a, 1).AsNumber());
				 return Ok(Value());
			 }
			 return Ok(Value(Map{{"yaw", Value(g.Camera().yaw)}, {"pitch", Value(g.Camera().pitch)}}));
		 }},
		{"velocity", [&g, this](Args a) -> R {
			 const auto *v = g.Ecs().Get<voxel::Velocity>(ToEntity(Arg(a, 0)));
			 return Ok(v ? Vec(v->value) : Value());
		 }},
		{"set_velocity", [&g, this](Args a) -> R {
			 if (auto *v = g.Ecs().Get<voxel::Velocity>(ToEntity(Arg(a, 0))))
				 v->value = {float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(Value());
		 }},
		{"impulse", [&g, this](Args a) -> R {
			 if (auto *v = g.Ecs().Get<voxel::Velocity>(ToEntity(Arg(a, 0))))
				 v->value += {float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(Value());
		 }},
		// entity.move(e, dx, dz [, vitesse]) : marche dans la direction (dx, dz) — (0, 0) arrête ;
		// la vitesse vaut par défaut celle de l'errance du genre.
		{"move", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 auto *v = g.Ecs().Get<voxel::Velocity>(e);
			 if (!v || e == g.Player())
				 return Ok(Value());
			 float dx = float(Arg(a, 1).AsNumber()), dz = float(Arg(a, 2).AsNumber());
			 const float len = std::sqrt(dx * dx + dz * dz);
			 const auto *w = g.Ecs().Get<voxel::Wander>(e);
			 const float speed = float(Arg(a, 3).AsNumber(w ? double(w->speed) : 1.5));
			 if (len > 1e-4f) {
				 dx /= len;
				 dz /= len;
			 }
			 v->value.x = dx * speed;
			 v->value.z = dz * speed;
			 return Ok(Value());
		 }},
		// entity.translate(e, x, y, z) : décale la position (téléportation relative).
		{"translate", [&g, this](Args a) -> R {
			 if (auto *t = g.Ecs().Get<voxel::Transform>(ToEntity(Arg(a, 0))))
				 t->position += {float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(Value());
		 }},
		{"gravity", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 // entity.gravity(e) : 1 normale, 0 aucune, −1 inversée.
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 return Ok(Value(double(g.PlayerGravity())));
			 const auto *b = g.Ecs().Get<voxel::Body>(ToEntity(Arg(a, 0)));
			 return Ok(Value(b ? double(b->gravity) : 0.0));
		 }},
		{"set_gravity", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const float value = Arg(a, 1).IsNumber() ? float(Arg(a, 1).AsNumber()) : Arg(a, 1).Truthy() ? 1.f : 0.f;
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 g.SetPlayerGravity(value);
			 else if (auto *b = g.Ecs().Get<voxel::Body>(ToEntity(Arg(a, 0))))
				 b->gravity = std::clamp(value, -1.f, 1.f);
			 return Ok(Value());
		 }},
		// entity.damage(e, montant [, source [, cause]]) : pipeline du moteur (armure, recul,
		// sons, mort, butin, expérience) ; la source est une entité, la cause un texte (« fall »…).
		{"damage", [&g, this](Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 const Value &src = Arg(a, 2);
			 const ecs::Entity source = src.IsNumber() || src.IsMap() ? ToEntity(src) : ecs::Entity{};
			 std::string cause(Arg(a, 3).AsString());
			 if (cause.empty() && src.IsString())
				 cause = std::string(src.AsString());
			 g.DamageEntity(e, float(Arg(a, 1).AsNumber(1)), source, cause);
			 return Ok(Value());
		 }},
		{"kill", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (e == g.Player())
				 g.DamagePlayer(1e9f, "void");
			 else
				 g.KillEntity(e, a.size() > 1 ? ToEntity(Arg(a, 1)) : ecs::Entity{});
			 return Ok(Value());
		 }},
		{"remove", [&g, this](Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (!g.IsPlayer(e))
				 g.World().DespawnEntity(e);
			 return Ok(Value());
		 }},
		{"prop", [&g, this](Args a) -> R {
			 const auto *p = g.Ecs().Get<voxel::Props>(ToEntity(Arg(a, 0)));
			 if (!p)
				 return Ok(Value());
			 auto j = dataio::ParseJson(p->json);
			 return Ok(j ? FromJson((*j.Value())[Arg(a, 1).AsString()]) : Value());
		 }},
		{"set_prop", [&g, this](Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (!g.Ecs().IsAlive(e))
				 return Ok(Value());
			 dataio::NodePtr j = dataio::Node::MakeObject();
			 if (const auto *p = g.Ecs().Get<voxel::Props>(e))
				 if (auto parsed = dataio::ParseJson(p->json))
					 j = parsed.Value();
			 j->Set(Arg(a, 1).AsString(), ToJson(Arg(a, 2)));
			 g.Ecs().Add(e, voxel::Props{dataio::WriteJson(j, -1)});
			 return Ok(Value());
		 }},
		{"count", [&g](Args a) -> R {
			 const std::string_view kind = Arg(a, 0).AsString();
			 size_t n = 0;
			 g.Ecs().MakeQuery<const voxel::Kind>().Each([&](const voxel::Kind &k) { n += kind.empty() || k.id == kind; });
			 return Ok(Value(double(n)));
		 }},
		{"target", [&g](Args) -> R {
			 // entity.target(e) → bloc visé {x, y, z, block} et cellule devant sa face {ax, ay, az}.
			 auto hit = g.World().Raycast(g.Camera().position, g.Camera().Forward(), 8.f);
			 if (!hit)
				 return Ok(Value());
			 const math::IVec3 adj = hit->block + hit->normal;
			 return Ok(Value(Map{{"x", Value(hit->block.x)}, {"y", Value(hit->block.y)}, {"z", Value(hit->block.z)},
										 {"ax", Value(adj.x)}, {"ay", Value(adj.y)}, {"az", Value(adj.z)},
										 {"block", Value(g.GetContent().blocks.Get(hit->id).name)}, {"distance", Value(hit->distance)}}));
		 }},
	});

	// ── game.* ────────────────────────────────────────────────────────────
	RegisterModule("game", {
		// game.sound(id, x, y, z [, volume]) : son ponctuel spatialisé.
		{"sound", [&g](Args a) -> R {
			 std::string id(Arg(a, 0).AsString());
			 if (!id.empty() && id.find(':') == std::string::npos)
				 id = "vanilla:" + id;
			 math::FVector3 at{float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 if (a.size() < 4)
				 at = g.Camera().position;
			 g.PlaySound(std::move(id), at, float(Arg(a, 4).AsNumber(1.0)));
			 return Ok(Value());
		 }},
		// game.say(texte) | game.say(joueur, texte)
		{"say", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, a.size() > 1 && a[0].IsNumber() ? ToEntity(a[0]) : ecs::Entity{});
			 g.Say(Arg(a, a.size() > 1 ? 1 : 0).ToString());
			 return Ok(Value());
		 }},
		{"notify", [&g](Args a) -> R {
			 g.Say(Arg(a, 0).ToString());
			 return Ok(Value());
		 }},
		{"log", [&g](Args a) -> R {
			 g.Log(Arg(a, 0).ToString());
			 return Ok(Value());
		 }},
		{"time", [&g](Args) -> R { return Ok(Value(g.TimeOfDay())); }},
		// game.difficulty() → « normal » | « hard » (game.difficulty_level() : 0 | 1).
		{"difficulty", [&g](Args) -> R { return Ok(Value(g.Peaceful() ? "peaceful" : g.Difficulty() >= 1 ? "hard" : "normal")); }},
		{"difficulty_level", [&g](Args) -> R { return Ok(Value(double(g.Difficulty()))); }},
		{"set_time", [&g](Args a) -> R {
			 g.SetTimeOfDay(float(Arg(a, 0).AsNumber()));
			 return Ok(Value());
		 }},
		{"mode", [&g](Args) -> R { return Ok(Value(g.Creative() ? "creative" : g.Visitor() ? "spectator" : "survival")); }},
		// game.rule(nom) : règle du monde (configuration des plugins « rules.nom », sinon défaut :
		// mobSpawning = créatures du monde, mobGriefing / announceDeaths = vrai).
		{"rule", [&g](Args a) -> R {
			 const std::string_view name = Arg(a, 0).AsString();
			 if (auto v = g.World().Storage().GetConfig(std::format("rules.{}", name))) {
				 if (auto j = dataio::ParseJson(*v); j && !j.Value()->IsString())
					 return Ok(FromJson(j.Value()));
				 return Ok(Value(*v));
			 }
			 if (name == "mobSpawning")
				 return Ok(Value(g.WorldInfo().creatures && g.FeatureOn("vanilla:natural_spawning")));
			 if (name == "mobGriefing" || name == "announceDeaths")
				 return Ok(Value(true));
			 if (name == "commands" || name == "cheats")
				 return Ok(Value(g.WorldInfo().cheats));
			 return Ok(Value());
		 }},
		// game.highlight(id, x0, y0, z0, x1, y1, z1 [, couleur]) : boîte filaire autour des
		// cellules (x0..x1, bornes incluses) — sélection, aperçu ; couleur « #rrggbb » ou [r, g, b, a].
		{"highlight", [&g](Args a) -> R {
			 const float x0 = float(std::floor(Arg(a, 1).AsNumber())), y0 = float(std::floor(Arg(a, 2).AsNumber())), z0 = float(std::floor(Arg(a, 3).AsNumber()));
			 const float x1 = float(std::floor(Arg(a, 4).AsNumber())), y1 = float(std::floor(Arg(a, 5).AsNumber())), z1 = float(std::floor(Arg(a, 6).AsNumber()));
			 constexpr float e = 0.01f; // léger débord : pas de scintillement avec les faces
			 g.SetHighlight(std::string(Arg(a, 0).ToString()), {std::min(x0, x1) - e, std::min(y0, y1) - e, std::min(z0, z1) - e},
							{std::max(x0, x1) + 1.f + e, std::max(y0, y1) + 1.f + e, std::max(z0, z1) + 1.f + e}, ColorArg(Arg(a, 7), sdl3::Rgba(255, 220, 64, 255)));
			 return Ok(Value());
		 }},
		{"clear_highlight", [&g](Args a) -> R {
			 g.ClearHighlight(a.empty() ? std::string() : Arg(a, 0).ToString());
			 return Ok(Value());
		 }},
		// game.ambient(son, volume [, {channel, loop, fade_in, fade_out}]) : son d'ambiance non
		// spatialisé ; un canal ne joue qu'un son (le suivant le remplace en fondu enchaîné).
		{"ambient", [&g](Args a) -> R {
			 const Value &o = Arg(a, 2).IsMap() ? Arg(a, 2) : Arg(a, 1);
			 const float volume = float(Arg(a, 1).IsNumber() ? Arg(a, 1).AsNumber() : 1.0);
			 const Value loop = o.IsMap() ? o.Get("loop") : Value();
			 g.PlayAmbient(std::string(Arg(a, 0).AsString()), volume, o.IsMap() ? std::string(o.Get("channel").AsString()) : std::string(),
						   loop.IsNil() ? false : loop.Truthy(), float(o.IsMap() ? o.Get("fade_in").AsNumber(1) : 1),
						   float(o.IsMap() ? o.Get("fade_out").AsNumber(1) : 1), o.IsMap() && o.Get("music").Truthy());
			 return Ok(Value());
		 }},
		// game.open_ui(p, "form", {id, title, description, fields, buttons, submit, cancel, width}) :
		// formulaire modal ; réponse par l'évènement form_submit(p, form, v).
		{"open_ui", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 // « slots » : cases à remplir ({id, title, columns, slots, items: [[case, objet, nombre], …],
			 // labels: [texte des cases vides]}).
			 if (Arg(a, 1).AsString() == "slots") {
				 g.OpenSlots(Arg(a, 2));
				 return Ok(Value(g.SlotsOpen()));
			 }
			 if (Arg(a, 1).AsString() != "form")
				 return Err(i18n::Msg("script.error.unknown_ui", Arg(a, 1).AsString()));
			 g.OpenForm(Arg(a, 2));
			 return Ok(Value(g.FormOpen()));
		 }},
		// game.board(joueur, id, {title, lines: [[gauche, droite] | texte]}) : panneau au bord de l'écran ;
		// sans contenu, il disparaît. game.title(joueur, {text, subtitle, seconds}).
		{"board", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 g.SetBoard(m_currentPlugin + ":" + std::string(Arg(a, 1).AsString()), Arg(a, 2));
			 return Ok(Value());
		 }},
		// game.gauge(joueur, id, {value, max, unit, label}) : cadran en bas à gauche ; sans contenu, il disparaît.
		{"gauge", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 g.SetGauge(m_currentPlugin + ":" + std::string(Arg(a, 1).AsString()), Arg(a, 2));
			 return Ok(Value());
		 }},
		{"title", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 g.ShowTitle(Arg(a, 1));
			 return Ok(Value());
		 }},
		// game.close_ui([joueur])
		{"close_ui", [&g, this](Args a) -> R {
			 const PlayerScope scope(g, a.empty() ? ecs::Entity{} : ToEntity(Arg(a, 0)));
			 g.CloseForm(false);
			 g.CloseSlots();
			 return Ok(Value());
		 }},
		{"stop_ambient", [&g](Args a) -> R {
			 g.StopAmbient(Arg(a, 0).AsString(), float(Arg(a, 1).AsNumber(1)));
			 return Ok(Value());
		 }},
		{"tick", [&g](Args) -> R { return Ok(Value(double(g.Tick()))); }},
		// game.explode(x, y, z, radius [, damage [, grief]]) : explosion physique (rayons,
		// résistance des blocs, dégâts et recul). Retourne la liste des TNT enchaînées.
		{"explode", [&g](Args a) -> R {
			 const math::FVector3 c{float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())};
			 const float radius = float(Arg(a, 3).AsNumber(3));
			 const float damage = float(Arg(a, 4).AsNumber(8));
			 // « explosion » : refusée (zone protégée), elle blesse mais ne casse rien.
			 const bool grief = (Arg(a, 5).IsNil() || Arg(a, 5).AsBool()) &&
								!g.Emit("explosion", Value(Map{{"x", Value(c.x)}, {"y", Value(c.y)}, {"z", Value(c.z)}, {"radius", Value(radius)}}));
			 std::vector<math::IVec3> chain = g.World().Explode(c, radius, damage, grief);
			 List l;
			 for (const math::IVec3 &p : chain) {
				 Map m;
				 m.emplace("x", Value(p.x));
				 m.emplace("y", Value(p.y));
				 m.emplace("z", Value(p.z));
				 l.push_back(Value(std::move(m)));
			 }
			 return Ok(Value(std::move(l)));
		 }},
	});

	// ── server.* : modération depuis un plugin (sans effet hors d'un serveur dédié) ──
	const auto moderate = [&g, this](ServerControl::Op op, std::vector<std::string> args) -> R {
		if (!g.Control())
			return Ok(Value(false));
		(void)g.Control()->Run(op, args, m_currentPlugin);
		return Ok(Value(true));
	};
	RegisterModule("server", {
		{"dedicated", [&g](Args) -> R { return Ok(Value(g.Control() != nullptr)); }},
		// server.kick(pseudo, motif) ; server.mute(pseudo, minutes) ; server.unmute(pseudo).
		{"kick", [moderate](Args a) -> R { return moderate(ServerControl::Op::Kick, {std::string(Arg(a, 0).AsString()), std::string(Arg(a, 1).AsString())}); }},
		{"mute", [moderate](Args a) -> R { return moderate(ServerControl::Op::Mute, {std::string(Arg(a, 0).AsString()), std::format("{}", Arg(a, 1).AsNumber(5))}); }},
		{"unmute", [moderate](Args a) -> R { return moderate(ServerControl::Op::Unmute, {std::string(Arg(a, 0).AsString())}); }},
	});

	// ── content.* : configuration fusionnée des plugins (table SQL `config`) ──
	RegisterModule("content", {
		// content.config(chemin [, défaut]) : configuration fusionnée des plugins, par chemin pointé
		// (« ambience », « ambience.interval ») ; un objet entier est rendu en table.
		{"config", [&g](Args a) -> R {
			 if (const dataio::NodePtr node = JsonPath(g.GetContent().plugins.Config(), Arg(a, 0).AsString()); node && !node->IsNone())
				 return Ok(FromJson(node));
			 auto v = g.World().Storage().GetConfig(Arg(a, 0).AsString());
			 if (!v)
				 return Ok(a.size() > 1 ? Arg(a, 1) : Value());
			 if (auto j = dataio::ParseJson(*v); j && !j.Value()->IsString())
				 return Ok(FromJson(j.Value()));
			 return Ok(Value(*v));
		 }},
		{"get", [&g, this](Args a) -> R {
			 // content.get("block" | "item" | "entity" | "recipe", id) → définition JSON brute.
			 if (a.size() < 2)
				 return Ok(Value());
			 const std::string_view cat = Arg(a, 0).AsString();
			 const std::string key = std::string(cat) + ":" + voxel::BlockRegistry::Qualify(Arg(a, 1).AsString(), "vanilla");
			 if (const auto it = g.GetContent().contentDefs.find(key); it != g.GetContent().contentDefs.end()) {
				 auto &[node, value] = m_defCache[key]; // convertie une fois tant que la définition ne change pas
				 if (node != it->second)
					 node = it->second, value = FromJson(node);
				 return Ok(value);
			 }
			 return Ok(Value());
		 }},
		{"list", [&g](Args a) -> R {
			 // content.list("entity" | "block" | "item" | "recipe" [, tag]) → identifiants qualifiés.
			 const std::string_view cat = Arg(a, 0).AsString();
			 const std::string_view tag = Arg(a, 1).AsString();
			 const std::string prefix = std::string(cat) + ":";
			 List l;
			 for (const auto &[key, def] : g.GetContent().contentDefs) {
				 if (!key.starts_with(prefix))
					 continue;
				 if (!tag.empty()) {
					 bool has = false;
					 if (const dataio::NodePtr t = def->Get("tags"); t && t->IsArray())
						 for (const dataio::NodePtr &x : t->AsArray())
							 if (x->AsString() == tag) {
								 has = true;
								 break;
							 }
					 if (!has)
						 continue;
				 }
				 l.emplace_back(key.substr(prefix.size()));
			 }
			 return Ok(Value(std::move(l)));
		 }},
	});

	// ── sql.* : requêtes sur la base du monde (tables des plugins, journal…) ──
	RegisterModule("sql", {
		{"query", [&g](Args a) -> R {
			 std::vector<sql::Value> params;
			 for (size_t i = 1; i < a.size(); ++i)
				 params.push_back(ToSql(a[i]));
			 auto r = g.World().Storage().Db().Execute(Arg(a, 0).AsString(), params);
			 if (!r)
				 return Err(r.Error());
			 List rows;
			 for (const sql::Row &row : r.Value().rows) {
				 Map m;
				 for (size_t c = 0; c < row.size(); ++c)
					 m.emplace(r.Value().columns[c], FromSql(row[c]));
				 rows.emplace_back(std::move(m));
			 }
			 if (r.Value().columns.empty())
				 return Ok(Value(double(r.Value().affected)));
			 return Ok(Value(std::move(rows)));
		 }},
	});

	// ── features.* : fonctionnalités du jeu déclarées par les plugins (features/*.json) ──
	// Chaque règle de jeu (faim, chute, IA…) se teste avec features.enabled(id) et lit ses
	// réglages avec features.param(id, clé) : le joueur les change par monde (/feature,
	// Studio), sans toucher au code. Changement → évènement « feature_changed ».
	auto featureInfo = [](const Feature &f, const FeatureRegistry &reg) {
		Map params;
		for (const FeatureParam &p : f.params) {
			Map m{{"value", FromJson(p.value)}, {"default", FromJson(p.defaultValue)}, {"label", Value(p.label)}};
			if (p.min > -1e299)
				m.emplace("min", Value(p.min));
			if (p.max < 1e299)
				m.emplace("max", Value(p.max));
			if (p.step > 0)
				m.emplace("step", Value(p.step));
			if (!p.options.empty()) {
				List o;
				for (const std::string &x : p.options)
					o.emplace_back(x);
				m.emplace("options", Value(std::move(o)));
			}
			params.emplace(p.key, Value(std::move(m)));
		}
		List deps;
		for (const std::string &d : f.dependencies)
			deps.emplace_back(d);
		return Value(Map{{"id", Value(f.id)}, {"plugin", Value(f.plugin)}, {"name", Value(f.name)}, {"description", Value(f.description)},
								 {"category", Value(f.category)}, {"enabled", Value(f.enabled)}, {"active", Value(reg.Enabled(f.id))},
								 {"default", Value(f.defaultEnabled)}, {"requires", Value(std::move(deps))}, {"params", Value(std::move(params))}});
	};
	// ── i18n.* / voxel.tr : résolution de clés (le client traduit dans sa langue) ──
	RegisterModule("i18n", {
		// tr(clé, args…) : texte dans la langue de cette machine. msg(clé, args…) : message traduit
		// par chaque lecteur (discussion, commandes, formulaires), même sur un serveur.
		{"tr", [](Args a) -> R { return Ok(Value(i18n::Localize(Message(a)))); }},
		{"msg", [](Args a) -> R { return Ok(Value(Message(a))); }},
		{"has", [](Args a) -> R {
			 return Ok(Value(i18n::I18n().Contains(Arg(a, 0).AsString())));
		 }},
		{"locale", [](Args) -> R { return Ok(Value(std::string(i18n::CurrentLanguage()))); }},
	});
	RegisterModule("features", {
		{"enabled", [&g, this](Args a) -> R {
			 return Ok(Value(g.Features().Enabled(Arg(a, 0).AsString(), Arg(a, 1).IsNil() ? false : Arg(a, 1).Truthy(), m_currentPlugin)));
		 }},
		{"set", [&g, this](Args a) -> R {
			 FeatureRegistry &reg = g.Features();
			 const Feature *f = reg.Find(Arg(a, 0).AsString(), m_currentPlugin);
			 if (!f)
				 return Err(i18n::Msg("game.feature.error.unknown", Arg(a, 0).AsString()));
			 const std::string id = f->id;
			 reg.SetEnabled(id, Arg(a, 1).Truthy());
			 g.Emit("feature_changed", Value(Map{{"id", Value(id)}, {"enabled", Value(Arg(a, 1).Truthy())}, {"active", Value(reg.Enabled(id))}}));
			 return Ok(Value(reg.Enabled(id)));
		 }},
		{"param", [&g, this](Args a) -> R {
			 const dataio::NodePtr v = g.Features().Param(Arg(a, 0).AsString(), Arg(a, 1).AsString(), m_currentPlugin);
			 return Ok(v ? FromJson(v) : Arg(a, 2));
		 }},
		{"params", [&g, this](Args a) -> R {
			 const Feature *f = g.Features().Find(Arg(a, 0).AsString(), m_currentPlugin);
			 Map m;
			 if (f)
				 for (const FeatureParam &p : f->params)
					 m.emplace(p.key, FromJson(p.value));
			 return Ok(Value(std::move(m)));
		 }},
		{"set_param", [&g, this](Args a) -> R {
			 FeatureRegistry &reg = g.Features();
			 auto r = reg.SetParam(Arg(a, 0).AsString(), Arg(a, 1).AsString(), ToJson(Arg(a, 2)), m_currentPlugin);
			 if (!r)
				 return Err(r.Error());
			 const Feature *f = reg.Find(Arg(a, 0).AsString(), m_currentPlugin);
			 g.Emit("feature_changed", Value(Map{{"id", Value(f ? f->id : std::string())}, {"key", Value(std::string(Arg(a, 1).AsString()))},
														 {"value", FromJson(r.Value())}}));
			 return Ok(FromJson(r.Value()));
		 }},
		{"info", [&g, this, featureInfo](Args a) -> R {
			 const Feature *f = g.Features().Find(Arg(a, 0).AsString(), m_currentPlugin);
			 return Ok(f ? featureInfo(*f, g.Features()) : Value());
		 }},
		{"list", [&g](Args a) -> R {
			 const std::string_view category = Arg(a, 0).AsString();
			 List l;
			 for (const Feature &f : g.Features().All())
				 if (category.empty() || f.category == category)
					 l.emplace_back(f.id);
			 return Ok(Value(std::move(l)));
		 }},
		{"categories", [&g](Args) -> R {
			 List l;
			 for (std::string &c : g.Features().Categories())
				 l.emplace_back(std::move(c));
			 return Ok(Value(std::move(l)));
		 }},
		// features.declare(id, {name, description, category, enabled, requires, params}) : une
		// fonctionnalité déclarée par script (même schéma que features/*.json).
		{"declare", [&g, this](Args a) -> R {
			 dataio::NodePtr def = Arg(a, 1).IsMap() ? ToJson(Arg(a, 1)) : dataio::Node::MakeObject();
			 def->Set("id", dataio::Node::MakeString(std::string(Arg(a, 0).AsString())));
			 auto r = g.Features().Declare(def, m_currentPlugin.empty() ? "vanilla" : m_currentPlugin);
			 if (!r)
				 return Err(r.Error());
			 return Ok(Value(r.Value()));
		 }},
		{"reset", [&g, this](Args a) -> R {
			 const Feature *f = a.empty() ? nullptr : g.Features().Find(Arg(a, 0).AsString(), m_currentPlugin);
			 g.Features().Reset(f ? std::string_view(f->id) : std::string_view{});
			 g.Emit("feature_changed", Value(Map{{"id", Value(f ? f->id : std::string("*"))}, {"reset", Value(true)}}));
			 return Ok(Value());
		 }},
	});

	BindStructures();
	BindGenerators();

}

#include "plugin_host_impl.inc"

} // namespace voxelia
