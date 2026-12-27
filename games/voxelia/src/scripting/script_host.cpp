// Voxelia — liaisons entre le langage Script des mods et le jeu.
#include <i18n/i18n.hpp>
#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <fstream>
#include <iterator>

#include <core/log.hpp>
#include <core/string.hpp>
#include <diagnostics/trace.hpp>

#include "voxelia/game/game.hpp"

namespace voxelia {

using script::Value;
using Args = std::span<const Value>;
using R = Result<Value, std::string>;

namespace {

const Value &Arg(Args a, size_t i) {
	static const Value nil;
	return i < a.size() ? a[i] : nil;
}
int IntArg(Args a, size_t i, int def = 0) { return i < a.size() ? int(std::floor(a[i].AsNumber(def))) : def; }

Value Vec(const math::FVector3 &v) { return Value(script::Map{{"x", Value(v.x)}, {"y", Value(v.y)}, {"z", Value(v.z)}}); }

// Conversions Script ↔ JSON (données persistantes des mods) et Script ↔ SQL.
dataio::NodePtr ToJson(const Value &v) {
	switch (v.Type()) {
	case script::ValueType::Bool: return dataio::Node::MakeBool(v.AsBool());
	case script::ValueType::Number: return dataio::Node::MakeFloat(v.AsNumber());
	case script::ValueType::Text: return dataio::Node::MakeString(std::string(v.AsString()));
	case script::ValueType::Array: {
		dataio::NodePtr a = dataio::Node::MakeArray();
		for (const Value &x : *v.AsList())
			a->Push(ToJson(x));
		return a;
	}
	case script::ValueType::Table: {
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
		script::List l;
		for (const dataio::NodePtr &x : j->AsArray())
			l.push_back(FromJson(x));
		return Value(std::move(l));
	}
	case dataio::NodeType::OBJECT: {
		script::Map m;
		for (const auto &[k, x] : j->AsObject())
			m.emplace(k, FromJson(x));
		return Value(std::move(m));
	}
	default: return Value();
	}
}
sql::Value ToSql(const Value &v) {
	switch (v.Type()) {
	case script::ValueType::Bool: return sql::Value(v.AsBool());
	case script::ValueType::Number: {
		const double d = v.AsNumber();
		return d == std::floor(d) && std::fabs(d) < 9e15 ? sql::Value(int64_t(d)) : sql::Value(d);
	}
	case script::ValueType::Text: return sql::Value(std::string(v.AsString()));
	case script::ValueType::Nil: return sql::Value();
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

/// Couleur d'un script : « #rrggbb[aa] », nom, ou {r, g, b, a} (0..255).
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
	if (v.IsList() && v.AsList()->size() >= 3) { // [r, g, b(, a)]
		const auto &l = *v.AsList();
		return sdl3::Rgba(uint8_t(l[0].AsNumber()), uint8_t(l[1].AsNumber()), uint8_t(l[2].AsNumber()), uint8_t(l.size() > 3 ? l[3].AsNumber(255) : 255));
	}
	if (v.IsMap())
		return sdl3::Rgba(uint8_t(v.Get("r").AsNumber(fallback.r)), uint8_t(v.Get("g").AsNumber(fallback.g)), uint8_t(v.Get("b").AsNumber(fallback.b)),
						  uint8_t(v.Get("a").AsNumber(255)));
	return fallback;
}

/// Nœud au chemin pointé (« ambience.interval ») d'un arbre JSON.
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

} // namespace

Value ScriptValueFromJson(const dataio::NodePtr &j) { return FromJson(j); }
dataio::NodePtr ScriptValueToJson(const Value &v) {
	dataio::NodePtr n = ToJson(v);
	return n ? n : dataio::Node::MakeNone();
}

void ScriptHost::RunBlockTick(size_t index, int x, int y, int z, const std::string &block) {
	if (index >= m_blockTicks.size() || m_blockTicks[index].failed)
		return;
	const Value payload(script::Map{{"x", Value(x)}, {"y", Value(y)}, {"z", Value(z)}, {"block", Value(block)}});
	if (auto r = m_vm.CallNamed(m_blockTicks[index].fn, payload); !r) {
		m_blockTicks[index].failed = true;
		m_game.Log(i18n::Msg("script.log.block_tick_disabled", m_blockTicks[index].target, r.Error().Format()));
	}
}

bool ScriptHost::CallItemFunction(std::string_view name, const Value &payload) {
	const Value fn = m_vm.GetGlobal(name);
	if (!fn.IsCallable()) {
		m_game.Log(i18n::Msg("script.log.on_use_missing", name));
		return false;
	}
	if (auto r = m_vm.CallNamed(fn, payload); !r)
		m_game.Log(std::format("[onUse {}] {}", name, r.Error().Format()));
	return true;
}

std::optional<bool> ScriptHost::RunBehavior(std::string_view id, ecs::Entity e, const Value &params, float dt) {
	const auto it = m_behaviors.find(id);
	if (it == m_behaviors.end())
		return std::nullopt;
	if (it->second.failed)
		return false;
	const Value args[] = {EntityValue(e), params, Value(dt)};
	auto r = m_vm.Call(it->second.fn, args);
	if (!r) {
		it->second.failed = true; // désactivé : pas un flot d'erreurs à 20 Hz par créature
		m_game.Log(i18n::Msg("script.log.behavior_disabled", it->first, r.Error().Format()));
		return false;
	}
	return r.Value().Truthy();
}

ScriptHost::ScriptHost(Game &game, const ModSettingsStore &modSettings) : m_game(game), m_modSettings(modSettings) {
	// Bibliothèque standard confinée : calcul, texte, données, bruit, signal ; `storage` écrit
	// dans le dossier du monde (données persistantes des mods), jamais ailleurs.
	stdlib::Options options;
	options.profile = stdlib::Profile::Sandboxed;
	if (!game.WorldDir().empty())
		options.storage = game.WorldDir() / "script_data";
	m_stdlib = stdlib::Install(m_vm, std::move(options));
	m_vm.SetPrint([this](std::string_view s) { m_game.Log(std::string(s)); });
	m_vm.SetStepLimit(5'000'000);
	m_vm.SetModuleLoader([this](std::string_view name) { return LoadModModule(name); });
	BindApi();
}

Result<std::string, std::string> ScriptHost::LoadModModule(std::string_view name) const {
	if (!m_mods)
		return Err(i18n::Msg("script.error.no_mod"));
	return voxelia::LoadModModule(*m_mods, m_currentMod, name);
}

Result<std::string, std::string> LoadModModule(const voxel::ModManager &mods, std::string_view currentMod, std::string_view name) {
	std::string_view modId = currentMod, module = name;
	if (const size_t colon = name.find(':'); colon != std::string_view::npos) {
		modId = name.substr(0, colon);
		module = name.substr(colon + 1);
	}
	if (modId.empty())
		return Err(i18n::Msg("script.error.import_without_mod", name));
	const voxel::ModInfo *target = mods.Find(modId);
	if (!target || !target->enabled)
		return Err(i18n::Msg("script.error.mod_unavailable", modId));
	if (!currentMod.empty() && modId != currentMod)
		if (const voxel::ModInfo *current = mods.Find(currentMod);
			current && std::ranges::find(current->dependencies, modId) == current->dependencies.end())
			return Err(i18n::Msg("script.error.undeclared_dependency", currentMod, modId));
	return stdlib::ProjectLoader({target->directory / "lib"})(module);
}

Value ScriptHost::SettingValue(std::string_view id) const {
	// Paramètre déclaré dans mod.json : valeur choisie par le joueur, sinon défaut.
	// Pendant le chargement, le mod courant est prioritaire ; ensuite, recherche par id.
	if (!m_mods)
		return Value();
	auto lookup = [&](const voxel::ModInfo &mod) -> std::optional<Value> {
		for (const voxel::ModSetting &st : mod.settings)
			if (st.id == id)
				return FromJson(m_modSettings.Get(mod, st));
		return std::nullopt;
	};
	if (const voxel::ModInfo *cur = m_mods->Find(m_currentMod))
		if (auto v = lookup(*cur))
			return *v;
	for (const voxel::ModInfo &mod : m_mods->Mods())
		if (mod.enabled)
			if (auto v = lookup(mod))
				return *v;
	return Value();
}

Value ScriptHost::EntityValue(ecs::Entity e) const { return e ? Value(double(e.Bits())) : Value(); }

ecs::Entity ScriptHost::ToEntity(const Value &v) const {
	if (v.IsNumber())
		return ecs::Entity::FromBits(static_cast<uint64_t>(v.AsNumber()));
	if (v.IsMap())
		return ToEntity(v.Get("id"));
	return m_game.Player();
}

size_t ScriptHost::HookCount() const {
	size_t n = 0;
	for (const auto &name : m_hooks.Names())
		n += m_hooks.Listeners(name);
	return n;
}

/// `i18n.msg(clé, args…)` en `i18n::Msg`.
static std::string Message(Args a) {
	std::string out = "\x1E" + Arg(a, 0).ToString();
	for (size_t i = 1; i < a.size(); ++i)
		out += '\x1F' + a[i].ToString();
	return out + '\x1D';
}

void ScriptHost::BindApi() {
	Game &g = m_game;
	auto blockName = [&g](voxel::BlockId id) { return Value(g.GetContent().blocks.Get(id).name); };
	auto blockOf = [&g](const Value &v) { return g.GetContent().blocks.FindOrCreate(v.AsString()); };
	const auto fill = [&g, blockOf](Args a) -> R {
		const int x0 = IntArg(a, 0), y0 = IntArg(a, 1), z0 = IntArg(a, 2), x1 = IntArg(a, 3), y1 = IntArg(a, 4), z1 = IntArg(a, 5);
		const voxel::BlockId b = blockOf(Arg(a, 6));
		const int64_t volume = int64_t(std::abs(x1 - x0) + 1) * (std::abs(y1 - y0) + 1) * (std::abs(z1 - z0) + 1);
		if (volume > 2'000'000)
			return Err(i18n::Msg("script.error.volume_too_big", volume));
		// Mode : « all » (plein), « hollow » (enveloppe), « walls » (murs, sans sol ni plafond),
		// « outline » (arêtes), « keep » (seulement les cellules d'air).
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
	const auto sphere = [&g, blockOf](Args a) -> R {
		const int cx = IntArg(a, 0), cy = IntArg(a, 1), cz = IntArg(a, 2), r = std::min(IntArg(a, 3), 64);
		const voxel::BlockId b = blockOf(Arg(a, 4));
		for (int y = -r; y <= r; ++y)
			for (int z = -r; z <= r; ++z)
				for (int x = -r; x <= r; ++x)
					if (x * x + y * y + z * z <= r * r)
						g.World().SetBlock(cx + x, cy + y, cz + z, b);
		return Ok(Value());
	};
	const auto playerPos = [&g](Args a) -> R {
		(void)a;
		const auto *t = g.Ecs().Get<voxel::Transform>(g.Player());
		return Ok(t ? Vec(t->position) : Value());
	};

	// ── voxel.* : enregistrement des mods ───────────────────────────────
	m_vm.RegisterModule("voxel", {
		{"tr", [](script::Interpreter &, Args a) -> R { return Ok(Value(i18n::Localize(Message(a)))); }},
		{"on", [this](script::Interpreter &, Args a) -> R {
			 if (!Arg(a, 1).IsCallable())
				 return Err(i18n::Msg("script.usage.on"));
			 const Value fn = Arg(a, 1);
			 const std::string event(Arg(a, 0).AsString());
			 m_connections.push_back(m_hooks.On(event, [this, fn, event](const Value &payload) {
				 // Paramètres liés par nom : fn(x, y, z, block, actor) reçoit payload.x…
				 if (auto r = m_vm.CallNamed(fn, payload); !r)
					 m_game.Log(std::format("[{}] {}", event, r.Error().Format()));
				 else if (r.Value().Type() == script::ValueType::Bool && !r.Value().Truthy())
					 m_cancelled = true; // `return false` : action par défaut annulée
				 return false;
			 }));
			 return Ok(Value());
		 }},
		// voxel.interact(cible, fn(ev)) : clic gauche/droit sur un bloc ou une entité.
		// cible : « core:lamp », « #door » (étiquette), « core:pig » (genre d'entité),
		// « block », « entity » ou « * ». ev : button ("left"/"right"), x, y, z, block,
		// entity, kind, player, sneaking. `return false` annule l'action par défaut.
		{"interact", [this](script::Interpreter &, Args a) -> R {
			 if (!Arg(a, 1).IsCallable())
				 return Err(i18n::Msg("script.usage.interact"));
			 m_interactions.push_back({std::string(Arg(a, 0).AsString()), m_currentMod, Arg(a, 1)});
			 return Ok(Value());
		 }},
		{"system", [this](script::Interpreter &, Args a) -> R {
			 const Value fn = a.size() > 1 ? Arg(a, 1) : Arg(a, 0);
			 if (!fn.IsCallable())
				 return Err(i18n::Msg("script.usage.system"));
			 // voxel.system(nom, fn, {each: "player"}) : sur un serveur, une fois par joueur, qui est alors
			 // le joueur courant (player.*) et le seul de entity.players().
			 m_systems.push_back({std::string(Arg(a, 0).AsString()), fn, false, Arg(a, 2).Get("each").AsString() == "player"});
			 return Ok(Value());
		 }},
		{"command", [this](script::Interpreter &, Args a) -> R {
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
			 Command c{std::string(Arg(a, 0).AsString()), std::string(Arg(a, 1).AsString()), std::string(Arg(a, 2).AsString()), m_currentMod, fn};
			 m_game.Rights().Declare(c.id, roles, opts.IsMap() && opts.Get("cheat").Truthy());
			 m_commands.push_back(std::move(c));
			 return Ok(Value());
		 }},
		{"setting", [this](script::Interpreter &, Args a) -> R {
			 Value v = SettingValue(Arg(a, 0).AsString());
			 return Ok(v.IsNil() && a.size() > 1 ? Arg(a, 1) : v);
		 }},
		{"emit", [&g, this](script::Interpreter &, Args a) -> R {
			 g.Emit(Arg(a, 0).AsString(), Arg(a, 1), m_currentMod.empty() ? "mod" : m_currentMod);
			 return Ok(Value());
		 }},
		{"skin", [&g, this](script::Interpreter &, Args a) -> R {
			 if (Arg(a, 0).IsNil())
				 return Err(std::string("voxel.skin(id, texture?)"));
			 const std::string mod = m_currentMod.empty() ? "core" : m_currentMod;
			 const std::string id = voxel::BlockRegistry::Qualify(std::string(Arg(a, 0).AsString()), mod);
			 std::string texture = Arg(a, 1).IsNil() ? id : voxel::BlockRegistry::Qualify(std::string(Arg(a, 1).AsString()), mod);
			 g.GetContent().RegisterSkin({id, SkinName(id), std::move(texture), mod});
			 return Ok(Value(id));
		 }},
		// voxel.block_tick(cible, fn(x, y, z, block)) : appelé quand un tick aléatoire (moteur,
		// fonctionnalité core:block_ticks) tombe sur un bloc de la cible — « core:fire » ou
		// « #flammable ». Feu, croissance des plantes, propagation de l'herbe…
		{"block_tick", [this](script::Interpreter &, Args a) -> R {
			 if (!Arg(a, 1).IsCallable() || Arg(a, 0).AsString().empty())
				 return Err(i18n::Msg("script.usage.block_tick"));
			 std::string target(Arg(a, 0).AsString());
			 if (!target.starts_with('#'))
				 target = voxel::BlockRegistry::Qualify(target, m_currentMod.empty() ? "core" : m_currentMod);
			 m_blockTicks.push_back({std::move(target), Arg(a, 1), false});
			 return Ok(Value(double(m_blockTicks.size())));
		 }},
		// voxel.behavior(nom, fn(e, params, dt)) : comportement de créature, appelé à 20 Hz pour
		// chaque créature dont la définition le cite (« behaviors »), avec ses paramètres.
		// `return true` : le comportement prend la main (les suivants attendent).
		{"behavior", [this](script::Interpreter &, Args a) -> R {
			 if (!Arg(a, 1).IsCallable() || Arg(a, 0).AsString().empty())
				 return Err(i18n::Msg("script.usage.behavior"));
			 const std::string mod = m_currentMod.empty() ? "core" : m_currentMod;
			 const std::string id = voxel::BlockRegistry::Qualify(std::string(Arg(a, 0).AsString()), mod);
			 m_behaviors[id] = Behavior{Arg(a, 1), false};
			 return Ok(Value(id));
		 }},
		{"post_effect", [&g](script::Interpreter &, Args a) -> R {
			 // voxel.post_effect(nom, force) : définit un effet de post-traitement
			 // (« underwater », « heat », « glare », « stun », « suffocate »).
			 if (a.size() < 2)
				 return Err(i18n::Msg("script.usage.post_effect"));
			 g.SetPostEffect(Arg(a, 0).AsString(), float(Arg(a, 1).AsNumber()));
			 return Ok(Value());
		 }},
	});

	// ── world.* : voxels, recherche d'entités par grille spatiale, données ──
	m_vm.RegisterModule("world", {
		{"get", [&g, blockName](script::Interpreter &, Args a) -> R { return Ok(blockName(g.World().GetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)))); }},
		{"set", [&g, blockOf](script::Interpreter &, Args a) -> R {
			 const uint8_t orient = a.size() > 4 ? uint8_t(IntArg(a, 4) & 0xFF) : uint8_t{0};
			 return Ok(Value(g.World().SetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2), blockOf(Arg(a, 3)), orient)));
		 }},
		// world.toggle(x, y, z) : bascule le bloc (porte, lampe) comme un clic droit ; faux s'il ne bascule pas.
		{"toggle", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.ToggleBlock({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}))); }},
		{"param", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(int(g.World().GetOrient(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2))))); }},
		{"fill", [fill](script::Interpreter &, Args a) -> R { return fill(a); }},
		{"replace", [&g, blockOf](script::Interpreter &, Args a) -> R {
			 const voxel::BlockId from = blockOf(Arg(a, 6)), to = blockOf(Arg(a, 7));
			 int64_t n = 0;
			 for (int y = std::min(IntArg(a, 1), IntArg(a, 4)); y <= std::max(IntArg(a, 1), IntArg(a, 4)); ++y)
				 for (int z = std::min(IntArg(a, 2), IntArg(a, 5)); z <= std::max(IntArg(a, 2), IntArg(a, 5)); ++z)
					 for (int x = std::min(IntArg(a, 0), IntArg(a, 3)); x <= std::max(IntArg(a, 0), IntArg(a, 3)); ++x)
						 if (g.World().GetBlock(x, y, z) == from)
							 n += g.World().SetBlock(x, y, z, to);
			 return Ok(Value(double(n)));
		 }},
		{"count", [&g](script::Interpreter &, Args a) -> R {
			 core::RobinMap<voxel::BlockId, int> counts;
			 for (int y = std::min(IntArg(a, 1), IntArg(a, 4)); y <= std::max(IntArg(a, 1), IntArg(a, 4)); ++y)
				 for (int z = std::min(IntArg(a, 2), IntArg(a, 5)); z <= std::max(IntArg(a, 2), IntArg(a, 5)); ++z)
					 for (int x = std::min(IntArg(a, 0), IntArg(a, 3)); x <= std::max(IntArg(a, 0), IntArg(a, 3)); ++x)
						 ++counts[g.World().GetBlock(x, y, z)];
			 script::Map m;
			 for (const auto &e : counts)
				 m.emplace(g.GetContent().blocks.Get(e.key).name, Value(e.value));
			 return Ok(Value(std::move(m)));
		 }},
		{"surface", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.World().SurfaceHeight(IntArg(a, 0), IntArg(a, 1)))); }},
		{"ground", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.World().SurfaceHeight(IntArg(a, 0), IntArg(a, 1)))); }},
		{"structure", [&g](script::Interpreter &, Args a) -> R {
			 const std::string name = voxel::BlockRegistry::Qualify(std::string(Arg(a, 0).AsString()), "core");
			 const voxel::Structure *st = g.GetContent().mods.FindStructure(name);
			 if (!st)
				 return Err(i18n::Msg("script.error.unknown_structure", name));
			 const size_t n = g.World().PlaceStructure(*st, IntArg(a, 1), IntArg(a, 2), IntArg(a, 3));
			 return Ok(Value(double(n)));
		 }},
		{"dimension", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.CurrentDimension().id)); }},
		{"default_dimension", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.MainDimension())); }},
		// world.schedule_tick(x, y, z, secondes) : tick programmé du bloc (voxel.block_tick).
		{"schedule_tick", [&g](script::Interpreter &, Args a) -> R {
			 g.ScheduleBlockTick({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}, float(Arg(a, 3).AsNumber(1)));
			 return Ok(Value());
		 }},
		// world.biome(x, z) → « core:plains », « core:swamp »… (climat du générateur).
		{"biome", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.BiomeAt(IntArg(a, 0), IntArg(a, 1)))); }},
		// world.climate(x, z) → {height, temperature, humidity, biome}.
		{"climate", [&g](script::Interpreter &, Args a) -> R {
			 const voxel::ColumnSample c = g.World().Terrain().Sample(IntArg(a, 0), IntArg(a, 1));
			 return Ok(Value(script::Map{{"height", Value(c.height)}, {"temperature", Value(c.temperature)}, {"humidity", Value(c.humidity)},
										 {"biome", Value(g.BiomeAt(IntArg(a, 0), IntArg(a, 1)))}}));
		 }},
		// world.drop(objet, n, x, y, z) : objet au sol (ramassé au contact).
		{"drop", [&g, this](script::Interpreter &, Args a) -> R {
			 const ItemId id = g.GetContent().FindItem(Arg(a, 0).AsString());
			 if (id == 0)
				 return Err(i18n::Msg("script.error.unknown_item", Arg(a, 0).AsString()));
			 return Ok(EntityValue(g.DropItem(id, std::max(1, Arg(a, 1).AsInt(1)),
											  {float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber()), float(Arg(a, 4).AsNumber())})));
		 }},
		// world.sky_light(x, y, z) : lumière du ciel 0..15 (0 : grotte).
		{"sky_light", [&g](script::Interpreter &, Args a) -> R {
			 return Ok(Value(std::round(double(g.SkyLightNear({float(IntArg(a, 0)) + 0.5f, float(IntArg(a, 1)) + 0.5f, float(IntArg(a, 2)) + 0.5f})) * 15.0)));
		 }},
		// world.light(x, y, z) : lumière des blocs (torches, lave…) 0..15 autour du joueur.
		{"light", [&g](script::Interpreter &, Args a) -> R {
			 return Ok(Value(std::round(double(g.BlockLightNear({float(IntArg(a, 0)) + 0.5f, float(IntArg(a, 1)) + 0.5f, float(IntArg(a, 2)) + 0.5f})) * 15.0)));
		 }},
		// world.particles(x, y, z, bloc, {count, speed, size, life}) : éclats des textures du bloc.
		{"particles", [&g](script::Interpreter &, Args a) -> R {
			 const Value &o = Arg(a, 4);
			 const voxel::BlockId id = g.GetContent().blocks.Find(Arg(a, 3).AsString());
			 g.BlockParticles({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}, id, o.Get("count").AsInt(24), float(o.Get("speed").AsNumber(1.6)),
							  float(o.Get("size").AsNumber(0.11)), float(o.Get("life").AsNumber(0.8)));
			 return Ok(Value());
		 }},
		// world.weather() : météo en cours (« clear », « rain », « snow »).
		{"weather", [&g](script::Interpreter &, Args) -> R { return Ok(Value(WeatherId(g.CurrentWeather()))); }},
		// world.weather_intensity() : intensité lissée 0..1 (fondu pluie/neige).
		{"weather_intensity", [&g](script::Interpreter &, Args) -> R { return Ok(Value(double(g.WeatherIntensity()))); }},
		// world.set_weather("clear"|"rain"|"snow" [, secondes]) : change la météo (0 : durée automatique).
		{"set_weather", [&g](script::Interpreter &, Args a) -> R {
			 const auto kind = ParseWeather(Arg(a, 0).AsString());
			 if (!kind)
				 return Err(i18n::Msg("script.error.unknown_weather", Arg(a, 0).AsString()));
			 g.SetWeather(*kind, float(Arg(a, 1).AsNumber(0.0)));
			 return Ok(Value());
		 }},
		// world.load(x0, y0, z0, x1, y1, z1) : vrai si la zone est chargée (le streaming suit le joueur).
		{"load", [&g](script::Interpreter &, Args a) -> R {
			 return Ok(Value(g.World().IsLoaded(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)) && g.World().IsLoaded(IntArg(a, 3), IntArg(a, 4), IntArg(a, 5))));
		 }},
		{"loaded", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.World().IsLoaded(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)))); }},
		// world.block_info(x, y, z) → {name, solid, liquid, light, tags, hardness} (règles des mods).
		{"block_info", [&g](script::Interpreter &, Args a) -> R {
			 const voxel::BlockDef &d = g.GetContent().blocks.Get(g.World().GetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)));
			 script::List tags;
			 for (const std::string &t : d.tags)
				 tags.emplace_back(t);
			 return Ok(Value(script::Map{{"name", Value(d.name)}, {"solid", Value(d.solid)}, {"liquid", Value(d.IsLiquid())},
										 {"light", Value(double(d.light))}, {"hardness", Value(d.hardness)},
										 {"slipperiness", Value(double(d.surfaceSlipperiness))}, {"speed", Value(double(d.surfaceSpeed))},
										 {"tags", Value(std::move(tags))}}));
		 }},
		// world.opaque(x, y, z) : bloc plein qui cache la vue.
		{"opaque", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.GetContent().blocks.IsOpaque(g.World().GetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2))))); }},
		{"time_here", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.TimeOfDay())); }},
		{"entities", [&g, this](script::Interpreter &, Args a) -> R {
			 // Recherche de voisinage par la grille spatiale des chunks (O(1) par chunk voisin).
			 std::vector<ecs::Entity> found;
			 const math::FVector3 p{float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())};
			 // Filtre : genre exact (« core:pig »), catégorie (« creature », « player », « item »)
			 // ou étiquette (« #hostile »).
			 const std::string_view filter = Arg(a, 4).AsString();
			 const bool exact = filter.find(':') != std::string_view::npos;
			 g.World().QueryEntities(p, float(Arg(a, 3).AsNumber(16)), found, exact ? filter : std::string_view{});
			 script::List l;
			 for (ecs::Entity e : found)
				 if (exact || g.EntityMatches(e, filter))
					 l.push_back(EntityValue(e));
			 return Ok(Value(std::move(l)));
		 }},
		{"spawn", [&g, this](script::Interpreter &, Args a) -> R {
			 // world.spawn(genre, x, y, z [, errance]) : d'après la définition du genre (taille, vie…).
			 const std::string kind = Arg(a, 0).IsString() ? voxel::BlockRegistry::Qualify(std::string(Arg(a, 0).AsString()), "core") : std::string("core:creature");
			 const math::FVector3 at{float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(EntityValue(g.SpawnCreature(kind, at, Arg(a, 4).IsNil() ? true : Arg(a, 4).Truthy())));
		 }},
		{"raycast", [&g](script::Interpreter &, Args a) -> R {
			 const math::FVector3 o{float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())};
			 const math::FVector3 d{float(Arg(a, 3).AsNumber()), float(Arg(a, 4).AsNumber()), float(Arg(a, 5).AsNumber())};
			 auto hit = g.World().Raycast(o, d, float(Arg(a, 6).AsNumber(64)));
			 if (!hit)
				 return Ok(Value());
			 const math::IVec3 adj = hit->block + hit->normal; // cellule devant la face touchée
			 return Ok(Value(script::Map{{"x", Value(hit->block.x)}, {"y", Value(hit->block.y)}, {"z", Value(hit->block.z)},
										 {"ax", Value(adj.x)}, {"ay", Value(adj.y)}, {"az", Value(adj.z)},
										 {"block", Value(g.GetContent().blocks.Get(hit->id).name)}, {"distance", Value(hit->distance)}}));
		 }},
		{"data", [&g](script::Interpreter &, Args a) -> R {
			 const std::string v = g.World().Storage().GetMeta(std::format("data:{}", Arg(a, 0).AsString()));
			 if (v.empty())
				 return Ok(Value());
			 auto j = dataio::ParseJson(v);
			 return Ok(j ? FromJson(j.Value()) : Value());
		 }},
		{"set_data", [&g](script::Interpreter &, Args a) -> R {
			 g.World().Storage().SetMeta(std::format("data:{}", Arg(a, 0).AsString()), dataio::WriteJson(ToJson(Arg(a, 1)), -1));
			 return Ok(Value());
		 }},
	});

	// ── entity.* ──────────────────────────────────────────────────────────
	auto transform = [&g, this](const Value &v) { return g.Ecs().Get<voxel::Transform>(ToEntity(v)); };
	// ── Inventaire et état du joueur (entity.give/take/held/sneaking/armor) ──
	m_vm.RegisterModule("entity", {
		{"give", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(0.0));
			 const ItemId item = g.GetContent().FindItem(Arg(a, 1).AsString());
			 if (item == 0)
				 return Err(i18n::Msg("script.error.unknown_item", Arg(a, 1).AsString()));
			 const int n = std::max(1, Arg(a, 2).AsInt(1));
			 return Ok(Value(double(n - g.Give(item, n))));
		 }},
		{"take", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(0.0));
			 const ItemId item = g.GetContent().FindItem(Arg(a, 1).AsString());
			 return Ok(Value(double(item ? g.Take(item, std::max(1, Arg(a, 2).AsInt(1))) : 0)));
		 }},
		{"count", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(0.0));
			 return Ok(Value(double(g.CountOf(g.GetContent().FindItem(Arg(a, 1).AsString())))));
		 }},
		{"held", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value());
			 const bool left = Arg(a, 1).AsString() == "left";
			 const ItemStack &s = g.Held(!left);
			 return Ok(s.Empty() ? Value() : Value(g.GetContent().ItemName(s.id)));
		 }},
		{"sneaking", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 return Ok(Value(ToEntity(Arg(a, 0)) == g.Player() && g.Crouching()));
		 }},
		{"armor", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(0.0));
			 if (const auto slot = ParseArmorSlot(Arg(a, 1).AsString())) {
				 const ItemStack &s = g.ArmorPiece(*slot);
				 return Ok(s.Empty() ? Value() : Value(g.GetContent().ItemName(s.id)));
			 }
			 return Ok(Value(double(g.ArmorPoints())));
		 }},
		{"equip", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(false));
			 return Ok(Value(g.EquipArmor(g.GetContent().FindItem(Arg(a, 1).AsString()))));
		 }},
	});
	m_vm.RegisterModule("player", {
		// player.emote("wave" | "wave_both" | "wave_small" | "equip_armor")
		{"emote", [&g](script::Interpreter &, Args a) -> R {
			 const auto gesture = voxel::ParseAvatarGesture(Arg(a, 0).AsString());
			 if (!gesture)
				 return Err(i18n::Msg("script.usage.emote"));
			 g.PlayGesture(*gesture);
			 return Ok(Value());
		 }},
		// player.swim_style() → nage courante ; player.swim_style("brasse") la change.
		{"swim_style", [&g](script::Interpreter &, Args a) -> R {
			 if (!a.empty()) {
				 const auto style = voxel::ParseSwimStyle(Arg(a, 0).AsString());
				 if (!style)
					 return Err(i18n::Msg("script.usage.swim_style"));
				 g.SetSwimStyle(*style);
			 }
			 return Ok(Value(voxel::SwimStyleId(g.SwimStyle())));
		 }},
		{"state", [&g](script::Interpreter &, Args) -> R { return Ok(Value(voxel::AvatarStateId(g.PlayerState()))); }},
		{"sit", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.SitOn({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}))); }},
		{"sleep", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.SleepIn({IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)}))); }},
		{"stand", [&g](script::Interpreter &, Args) -> R {
			 g.StandUp();
			 return Ok(Value());
		 }},
		// player.crouch(vrai/faux) : s'accroupir sans maintenir Maj.
		{"crouch", [&g](script::Interpreter &, Args a) -> R {
			 g.SetCrouchLock(a.empty() || Arg(a, 0).Truthy());
			 return Ok(Value());
		 }},
		// player.eye() : œil du joueur {x, y, z}, départ de sa visée (debout, accroupi, tête en bas).
		{"eye", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, a.empty() ? ecs::Entity{} : ToEntity(Arg(a, 0)));
			 const math::FVector3 p = g.PlayerEye();
			 return Ok(Value(script::Map{{"x", Value(p.x)}, {"y", Value(p.y)}, {"z", Value(p.z)}}));
		 }},
		// player.click("left" | "right") : clic sur l'objet visé (automatisation, tests).
		{"click", [&g](script::Interpreter &, Args a) -> R {
			 g.QueueClick(Arg(a, 0).AsString() == "right");
			 return Ok(Value());
		 }},
		// player.look(cap°, tangage°) : oriente le regard.
		{"look", [&g](script::Interpreter &, Args a) -> R {
			 g.SetLook(float(Arg(a, 0).AsNumber()) * math::DEG2RAD, float(Arg(a, 1).AsNumber()) * math::DEG2RAD);
			 return Ok(Value());
		 }},
		// player.inventory() : ouvre/ferme le menu d'inventaire.
		{"inventory", [&g](script::Interpreter &, Args a) -> R {
			 if (!a.empty()) // player.inventory("porte") : ouvre avec une recherche (créatif)
				 g.SetCreativeSearch(std::string(Arg(a, 0).AsString()));
			 g.ToggleInventory();
			 return Ok(Value(g.InventoryOpen()));
		 }},
		// player.gamemode("survival" | "creative")
		{"gamemode", [&g](script::Interpreter &, Args a) -> R {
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
		// ── Vitaux (mécanismes) : les règles qui les font évoluer sont dans les mods ──
		{"hunger", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.Hunger())); }},
		{"set_hunger", [&g](script::Interpreter &, Args a) -> R {
			 g.SetHunger(float(Arg(a, 0).AsNumber(g.Hunger())));
			 return Ok(Value(g.Hunger()));
		 }},
		{"saturation", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.Saturation())); }},
		{"set_saturation", [&g](script::Interpreter &, Args a) -> R {
			 g.SetSaturation(float(Arg(a, 0).AsNumber(g.Saturation())));
			 return Ok(Value(g.Saturation()));
		 }},
		{"air", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.Air())); }},
		{"set_air", [&g](script::Interpreter &, Args a) -> R {
			 g.SetAir(float(Arg(a, 0).AsNumber(g.Air())));
			 return Ok(Value(g.Air()));
		 }},
		{"xp", [&g](script::Interpreter &, Args) -> R { return Ok(Value(double(g.Xp()))); }},
		{"level", [&g](script::Interpreter &, Args) -> R { return Ok(Value(double(g.XpLevel()))); }},
		{"add_xp", [&g](script::Interpreter &, Args a) -> R {
			 g.AddXp(Arg(a, 0).AsInt(1));
			 return Ok(Value(double(g.Xp())));
		 }},
		{"set_xp", [&g](script::Interpreter &, Args a) -> R {
			 g.SetXp(Arg(a, 0).AsInt(0));
			 return Ok(Value());
		 }},
		{"health", [&g](script::Interpreter &, Args) -> R {
			 const auto *h = g.Ecs().Get<voxel::Health>(g.Player());
			 return Ok(h ? Value(h->current) : Value());
		 }},
		{"heal", [&g](script::Interpreter &, Args a) -> R {
			 g.HealPlayer(float(Arg(a, 0).AsNumber(1)));
			 return Ok(Value());
		 }},
		// player.damage(montant, cause) : « fall », « lava », « drown », « starve », « magic »…
		{"damage", [&g](script::Interpreter &, Args a) -> R {
			 g.DamagePlayer(float(Arg(a, 0).AsNumber(1)), Arg(a, 1).IsString() ? Arg(a, 1).AsString() : std::string_view("generic"));
			 return Ok(Value());
		 }},
		{"dead", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.Dead())); }},
		// player.input() → {forward, right, jump, sneak, sprint} : commandes du moment (−1..1 ou vrai/faux).
		{"input", [&g](script::Interpreter &, Args) -> R {
			 const PlayerInput &in = g.Input();
			 return Ok(Value(script::Map{{"forward", Value(double(in.moveZ))}, {"right", Value(double(in.moveX))}, {"jump", Value(in.jump)},
										 {"sneak", Value(in.crouch)}, {"sprint", Value(in.sprint)}}));
		 }},
		// player.travel(dimension [, x, y, z]) : change de dimension (image suivante) ; faux si inconnue.
		{"travel", [&g](script::Interpreter &, Args a) -> R {
			 std::optional<math::FVector3> at;
			 if (a.size() >= 4)
				 at = math::FVector3{float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(Value(g.Travel(Arg(a, 0).AsString(), at)));
		 }},
		{"creative", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.Creative())); }},
		{"flying", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.Flying())); }},
		{"set_spawn", [&g](script::Interpreter &, Args a) -> R {
			 if (a.empty())
				 g.SetSpawnPoint(std::nullopt);
			 else
				 g.SetSpawnPoint(math::FVector3{float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())});
			 return Ok(Value());
		 }},
		{"spawn", [&g](script::Interpreter &, Args) -> R { return Ok(Vec(g.SpawnPoint())); }},
		// player.set_modifiers({speed, jump, mining, gravity}) : multiplicateurs (effets de statut).
		{"set_modifiers", [&g](script::Interpreter &, Args a) -> R {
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
		{"modifiers", [&g](script::Interpreter &, Args) -> R {
			 const Game::MovementScale &s = g.Movement();
			 return Ok(Value(script::Map{{"speed", Value(s.speed)}, {"jump", Value(s.jump)}, {"mining", Value(s.mining)}, {"gravity", Value(s.gravity)}}));
		 }},
		// player.camera("first" | "back" | "front" | "side")
		{"camera", [&g](script::Interpreter &, Args a) -> R {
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
	m_vm.RegisterModule("entity", {
		{"pos", [transform](script::Interpreter &, Args a) -> R {
			 const auto *t = transform(Arg(a, 0));
			 return Ok(t ? Vec(t->position) : Value());
		 }},
		{"set_pos", [&g, this](script::Interpreter &, Args a) -> R {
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
		{"travel", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) != g.Player())
				 return Ok(Value(false));
			 std::optional<math::FVector3> at;
			 if (a.size() >= 5)
				 at = math::FVector3{float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber()), float(Arg(a, 4).AsNumber())};
			 return Ok(Value(g.Travel(Arg(a, 1).AsString(), at)));
		 }},
		{"players", [this](script::Interpreter &, Args) -> R {
			 script::List l;
			 if (m_playerScope) // système « par joueur » : seulement celui pour qui il tourne
				 l.push_back(EntityValue(m_game.Player()));
			 else
				 for (const ecs::Entity e : m_game.PlayerEntities())
					 l.push_back(EntityValue(e));
			 return Ok(Value(std::move(l)));
		 }},
		// entity.player_name(e) : pseudo du joueur ; entity.role(e) : « admin », « developer », « creative », « survival », « visitor ».
		{"player_name", [this](script::Interpreter &, Args a) -> R { return Ok(Value(m_game.PlayerName(ToEntity(Arg(a, 0))))); }},
		{"role", [this](script::Interpreter &, Args a) -> R { return Ok(Value(std::string(RoleId(m_game.PlayerRole(ToEntity(Arg(a, 0))))))); }},
		// entity.nearest_player(e [, portée]) : le joueur s'il est à portée (et vivant), sinon nil.
		{"nearest_player", [&g, this](script::Interpreter &, Args a) -> R {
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
		{"tags", [&g, this](script::Interpreter &, Args a) -> R {
			 script::List l;
			 for (std::string &t : g.EntityTags(ToEntity(Arg(a, 0))))
				 l.emplace_back(std::move(t));
			 return Ok(Value(std::move(l)));
		 }},
		{"has_tag", [&g, this](script::Interpreter &, Args a) -> R {
			 const auto tags = g.EntityTags(ToEntity(Arg(a, 0)));
			 return Ok(Value(std::ranges::find(tags, std::string(Arg(a, 1).AsString())) != tags.end()));
		 }},
		{"health", [&g, this](script::Interpreter &, Args a) -> R {
			 const auto *h = g.Ecs().Get<voxel::Health>(ToEntity(Arg(a, 0)));
			 return Ok(h ? Value(h->current) : Value());
		 }},
		{"max_health", [&g, this](script::Interpreter &, Args a) -> R {
			 const auto *h = g.Ecs().Get<voxel::Health>(ToEntity(Arg(a, 0)));
			 return Ok(h ? Value(h->max) : Value());
		 }},
		{"set_health", [&g, this](script::Interpreter &, Args a) -> R {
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
		{"heal", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (e == g.Player())
				 g.HealPlayer(float(Arg(a, 1).AsNumber(1)));
			 else if (auto *h = g.Ecs().Get<voxel::Health>(e))
				 h->current = std::min(h->max, h->current + float(Arg(a, 1).AsNumber(1)));
			 return Ok(Value());
		 }},
		// entity.effect(e, id, secondes, niveau) : effet de statut (décompte par le moteur ; l'action
		// est donnée par les scripts, voir core/scripts/survival.script).
		{"effect", [&g, this](script::Interpreter &, Args a) -> R {
			 g.AddEffect(ToEntity(Arg(a, 0)), Arg(a, 1).AsString(), float(Arg(a, 2).AsNumber(10)), Arg(a, 3).AsInt(1));
			 return Ok(Value());
		 }},
		{"has_effect", [&g, this](script::Interpreter &, Args a) -> R { return Ok(Value(double(g.EffectLevel(ToEntity(Arg(a, 0)), Arg(a, 1).AsString())))); }},
		{"clear_effect", [&g, this](script::Interpreter &, Args a) -> R {
			 g.RemoveEffect(ToEntity(Arg(a, 0)), Arg(a, 1).AsString());
			 return Ok(Value());
		 }},
		{"effects", [&g, this](script::Interpreter &, Args a) -> R {
			 script::List l;
			 for (const Game::StatusEffect &x : g.Effects(ToEntity(Arg(a, 0))))
				 l.emplace_back(script::Map{{"id", Value(x.id)}, {"remaining", Value(x.remaining)}, {"level", Value(double(x.level))}});
			 return Ok(Value(std::move(l)));
		 }},
		{"add_xp", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 g.AddXp(Arg(a, 1).AsInt(1));
			 return Ok(Value());
		 }},
		// entity.body(e) → {half, on_ground, gravity (1 / 0), collide, sneaking, jumping, flying,
		// in_liquid, head_in_liquid} : l'état physique (règles de survie, bottes…).
		{"body", [&g, this](script::Interpreter &, Args a) -> R {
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
			 return Ok(Value(script::Map{{"half", Vec(b->halfExtents)},
										 {"on_ground", Value(b->onGround)},
										 {"gravity", Value(double(player ? g.PlayerGravity() : b->gravity))},
										 {"collide", Value(b->collide)},
										 {"sneaking", Value(player && g.Crouching())},
										 {"jumping", Value(!b->onGround && v && v->value.y > 0.1f)},
										 {"flying", Value(player && g.Flying())},
										 {"in_liquid", Value(liquid(-b->halfExtents.y * 0.5f))},
										 {"head_in_liquid", Value(liquid(b->halfExtents.y * 0.55f))}}));
		 }},
		{"exists", [&g, this](script::Interpreter &, Args a) -> R { return Ok(Value(g.Ecs().IsAlive(ToEntity(Arg(a, 0))))); }},
		{"kind", [&g, this](script::Interpreter &, Args a) -> R {
			 const auto *k = g.Ecs().Get<voxel::Kind>(ToEntity(Arg(a, 0)));
			 return Ok(k ? Value(k->id) : Value());
		 }},
		{"skin", [&g, this](script::Interpreter &, Args a) -> R {
			 const auto *s = g.Ecs().Get<voxel::Skin>(ToEntity(Arg(a, 0)));
			 return Ok(s ? Value(s->id) : Value());
		 }},
		{"set_skin", [&g, this](script::Interpreter &, Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (!g.Ecs().IsAlive(e))
				 return Ok(Value(false));
			 const std::string mod = m_currentMod.empty() ? "core" : m_currentMod;
			 const std::string qualified = voxel::BlockRegistry::Qualify(std::string(Arg(a, 1).AsString()), mod);
			 g.Ecs().Add(e, voxel::Skin{qualified});
			 return Ok(Value(true));
		 }},
		{"forward", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, a.empty() ? ecs::Entity{} : ToEntity(Arg(a, 0)));
			 return Ok(Vec(g.Camera().Forward()));
		 }},
		// entity.look(e, angle) : oriente l'entité (angle = atan2(dx, dz), convention des mods) ;
		// entity.look() : regard de la caméra {yaw, pitch}.
		{"look", [&g, this](script::Interpreter &, Args a) -> R {
			 if (a.size() >= 2) {
				 if (auto *t = g.Ecs().Get<voxel::Transform>(ToEntity(Arg(a, 0))))
					 t->yaw = math::PI - float(Arg(a, 1).AsNumber());
				 return Ok(Value());
			 }
			 return Ok(Value(script::Map{{"yaw", Value(g.Camera().yaw)}, {"pitch", Value(g.Camera().pitch)}}));
		 }},
		{"velocity", [&g, this](script::Interpreter &, Args a) -> R {
			 const auto *v = g.Ecs().Get<voxel::Velocity>(ToEntity(Arg(a, 0)));
			 return Ok(v ? Vec(v->value) : Value());
		 }},
		{"set_velocity", [&g, this](script::Interpreter &, Args a) -> R {
			 if (auto *v = g.Ecs().Get<voxel::Velocity>(ToEntity(Arg(a, 0))))
				 v->value = {float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(Value());
		 }},
		{"impulse", [&g, this](script::Interpreter &, Args a) -> R {
			 if (auto *v = g.Ecs().Get<voxel::Velocity>(ToEntity(Arg(a, 0))))
				 v->value += {float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(Value());
		 }},
		// entity.move(e, dx, dz [, vitesse]) : marche dans la direction (dx, dz) — (0, 0) arrête ;
		// la vitesse vaut par défaut celle de l'errance du genre.
		{"move", [&g, this](script::Interpreter &, Args a) -> R {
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
		{"translate", [&g, this](script::Interpreter &, Args a) -> R {
			 if (auto *t = g.Ecs().Get<voxel::Transform>(ToEntity(Arg(a, 0))))
				 t->position += {float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 return Ok(Value());
		 }},
		{"gravity", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 // entity.gravity(e) : 1 normale, 0 aucune, −1 inversée.
			 if (ToEntity(Arg(a, 0)) == g.Player())
				 return Ok(Value(double(g.PlayerGravity())));
			 const auto *b = g.Ecs().Get<voxel::Body>(ToEntity(Arg(a, 0)));
			 return Ok(Value(b ? double(b->gravity) : 0.0));
		 }},
		{"set_gravity", [&g, this](script::Interpreter &, Args a) -> R {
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
		{"damage", [&g, this](script::Interpreter &, Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 const Value &src = Arg(a, 2);
			 const ecs::Entity source = src.IsNumber() || src.IsMap() ? ToEntity(src) : ecs::Entity{};
			 std::string cause(Arg(a, 3).AsString());
			 if (cause.empty() && src.IsString())
				 cause = std::string(src.AsString());
			 g.DamageEntity(e, float(Arg(a, 1).AsNumber(1)), source, cause);
			 return Ok(Value());
		 }},
		{"kill", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, ToEntity(Arg(a, 0)));
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (e == g.Player())
				 g.DamagePlayer(1e9f, "void");
			 else
				 g.KillEntity(e, a.size() > 1 ? ToEntity(Arg(a, 1)) : ecs::Entity{});
			 return Ok(Value());
		 }},
		{"remove", [&g, this](script::Interpreter &, Args a) -> R {
			 const ecs::Entity e = ToEntity(Arg(a, 0));
			 if (!g.IsPlayer(e))
				 g.World().DespawnEntity(e);
			 return Ok(Value());
		 }},
		{"prop", [&g, this](script::Interpreter &, Args a) -> R {
			 const auto *p = g.Ecs().Get<voxel::Props>(ToEntity(Arg(a, 0)));
			 if (!p)
				 return Ok(Value());
			 auto j = dataio::ParseJson(p->json);
			 return Ok(j ? FromJson((*j.Value())[Arg(a, 1).AsString()]) : Value());
		 }},
		{"set_prop", [&g, this](script::Interpreter &, Args a) -> R {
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
		{"count", [&g](script::Interpreter &, Args a) -> R {
			 const std::string_view kind = Arg(a, 0).AsString();
			 size_t n = 0;
			 g.Ecs().MakeQuery<const voxel::Kind>().Each([&](const voxel::Kind &k) { n += kind.empty() || k.id == kind; });
			 return Ok(Value(double(n)));
		 }},
		{"target", [&g](script::Interpreter &, Args) -> R {
			 // entity.target(e) → bloc visé {x, y, z, block} et cellule devant sa face {ax, ay, az}.
			 auto hit = g.World().Raycast(g.Camera().position, g.Camera().Forward(), 8.f);
			 if (!hit)
				 return Ok(Value());
			 const math::IVec3 adj = hit->block + hit->normal;
			 return Ok(Value(script::Map{{"x", Value(hit->block.x)}, {"y", Value(hit->block.y)}, {"z", Value(hit->block.z)},
										 {"ax", Value(adj.x)}, {"ay", Value(adj.y)}, {"az", Value(adj.z)},
										 {"block", Value(g.GetContent().blocks.Get(hit->id).name)}, {"distance", Value(hit->distance)}}));
		 }},
	});

	// ── game.* ────────────────────────────────────────────────────────────
	m_vm.RegisterModule("game", {
		// game.sound(id, x, y, z [, volume]) : son ponctuel spatialisé.
		{"sound", [&g](script::Interpreter &, Args a) -> R {
			 std::string id(Arg(a, 0).AsString());
			 if (!id.empty() && id.find(':') == std::string::npos)
				 id = "core:" + id;
			 math::FVector3 at{float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber()), float(Arg(a, 3).AsNumber())};
			 if (a.size() < 4)
				 at = g.Camera().position;
			 g.PlaySound(std::move(id), at, float(Arg(a, 4).AsNumber(1.0)));
			 return Ok(Value());
		 }},
		// game.say(texte) | game.say(joueur, texte)
		{"say", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, a.size() > 1 && a[0].IsNumber() ? ToEntity(a[0]) : ecs::Entity{});
			 g.Say(a.size() > 1 && a[0].IsNumber() ? a[1].ToString() : Arg(a, 0).ToString());
			 return Ok(Value());
		 }},
		{"notify", [&g](script::Interpreter &, Args a) -> R {
			 g.Say(Arg(a, 0).ToString());
			 return Ok(Value());
		 }},
		{"log", [&g](script::Interpreter &, Args a) -> R {
			 g.Log(Arg(a, 0).ToString());
			 return Ok(Value());
		 }},
		{"time", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.TimeOfDay())); }},
		// game.difficulty() → « normal » | « hard » (game.difficulty_level() : 0 | 1).
		{"difficulty", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.Peaceful() ? "peaceful" : g.Difficulty() >= 1 ? "hard" : "normal")); }},
		{"difficulty_level", [&g](script::Interpreter &, Args) -> R { return Ok(Value(double(g.Difficulty()))); }},
		{"set_time", [&g](script::Interpreter &, Args a) -> R {
			 g.SetTimeOfDay(float(Arg(a, 0).AsNumber()));
			 return Ok(Value());
		 }},
		{"mode", [&g](script::Interpreter &, Args) -> R { return Ok(Value(g.Creative() ? "creative" : "survival")); }},
		// game.rule(nom) : règle du monde (configuration des mods « rules.nom », sinon défaut :
		// mobSpawning = créatures du monde, mobGriefing / announceDeaths = vrai).
		{"rule", [&g](script::Interpreter &, Args a) -> R {
			 const std::string_view name = Arg(a, 0).AsString();
			 if (auto v = g.World().Storage().GetConfig(std::format("rules.{}", name))) {
				 if (auto j = dataio::ParseJson(*v); j && !j.Value()->IsString())
					 return Ok(FromJson(j.Value()));
				 return Ok(Value(*v));
			 }
			 if (name == "mobSpawning")
				 return Ok(Value(g.WorldInfo().creatures && g.FeatureOn("core:natural_spawning")));
			 if (name == "mobGriefing" || name == "announceDeaths")
				 return Ok(Value(true));
			 if (name == "commands" || name == "cheats")
				 return Ok(Value(g.WorldInfo().cheats));
			 return Ok(Value());
		 }},
		// game.highlight(id, x0, y0, z0, x1, y1, z1 [, couleur]) : boîte filaire autour des
		// cellules (x0..x1, bornes incluses) — sélection, aperçu ; couleur « #rrggbb » ou [r, g, b, a].
		{"highlight", [&g](script::Interpreter &, Args a) -> R {
			 const float x0 = float(std::floor(Arg(a, 1).AsNumber())), y0 = float(std::floor(Arg(a, 2).AsNumber())), z0 = float(std::floor(Arg(a, 3).AsNumber()));
			 const float x1 = float(std::floor(Arg(a, 4).AsNumber())), y1 = float(std::floor(Arg(a, 5).AsNumber())), z1 = float(std::floor(Arg(a, 6).AsNumber()));
			 constexpr float e = 0.01f; // léger débord : pas de scintillement avec les faces
			 g.SetHighlight(std::string(Arg(a, 0).ToString()), {std::min(x0, x1) - e, std::min(y0, y1) - e, std::min(z0, z1) - e},
							{std::max(x0, x1) + 1.f + e, std::max(y0, y1) + 1.f + e, std::max(z0, z1) + 1.f + e}, ColorArg(Arg(a, 7), sdl3::Rgba(255, 220, 64, 255)));
			 return Ok(Value());
		 }},
		{"clear_highlight", [&g](script::Interpreter &, Args a) -> R {
			 g.ClearHighlight(a.empty() ? std::string() : Arg(a, 0).ToString());
			 return Ok(Value());
		 }},
		// game.ambient(son, volume [, {channel, loop, fade_in, fade_out}]) : son d'ambiance non
		// spatialisé ; un canal ne joue qu'un son (le suivant le remplace en fondu enchaîné).
		{"ambient", [&g](script::Interpreter &, Args a) -> R {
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
		{"open_ui", [&g, this](script::Interpreter &, Args a) -> R {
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
		// game.close_ui([joueur])
		{"close_ui", [&g, this](script::Interpreter &, Args a) -> R {
			 const PlayerScope scope(g, a.empty() ? ecs::Entity{} : ToEntity(Arg(a, 0)));
			 g.CloseForm(false);
			 g.CloseSlots();
			 return Ok(Value());
		 }},
		{"stop_ambient", [&g](script::Interpreter &, Args a) -> R {
			 g.StopAmbient(Arg(a, 0).AsString(), float(Arg(a, 1).AsNumber(1)));
			 return Ok(Value());
		 }},
		{"tick", [&g](script::Interpreter &, Args) -> R { return Ok(Value(double(g.Tick()))); }},
		// game.explode(x, y, z, radius [, damage [, grief]]) : explosion physique (rayons,
		// résistance des blocs, dégâts et recul). Retourne la liste des TNT enchaînées.
		{"explode", [&g](script::Interpreter &, Args a) -> R {
			 const math::FVector3 c{float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())};
			 const float radius = float(Arg(a, 3).AsNumber(3));
			 const float damage = float(Arg(a, 4).AsNumber(8));
			 const bool grief = Arg(a, 5).IsNil() || Arg(a, 5).AsBool();
			 std::vector<math::IVec3> chain = g.World().Explode(c, radius, damage, grief);
			 script::List l;
			 for (const math::IVec3 &p : chain) {
				 script::Map m;
				 m.emplace("x", Value(p.x));
				 m.emplace("y", Value(p.y));
				 m.emplace("z", Value(p.z));
				 l.push_back(Value(std::move(m)));
			 }
			 return Ok(Value(std::move(l)));
		 }},
	});

	// ── content.* : configuration fusionnée des mods (table SQL `config`) ──
	m_vm.RegisterModule("content", {
		// content.config(chemin [, défaut]) : configuration fusionnée des mods, par chemin pointé
		// (« ambience », « ambience.interval ») ; un objet entier est rendu en table.
		{"config", [&g](script::Interpreter &, Args a) -> R {
			 if (const dataio::NodePtr node = JsonPath(g.GetContent().mods.Config(), Arg(a, 0).AsString()); node && !node->IsNone())
				 return Ok(FromJson(node));
			 auto v = g.World().Storage().GetConfig(Arg(a, 0).AsString());
			 if (!v)
				 return Ok(a.size() > 1 ? Arg(a, 1) : Value());
			 if (auto j = dataio::ParseJson(*v); j && !j.Value()->IsString())
				 return Ok(FromJson(j.Value()));
			 return Ok(Value(*v));
		 }},
		{"get", [&g](script::Interpreter &, Args a) -> R {
			 // content.get("block" | "item" | "entity" | "recipe", id) → définition JSON brute.
			 if (a.size() < 2)
				 return Ok(Value());
			 const std::string_view cat = Arg(a, 0).AsString();
			 const std::string key = std::string(cat) + ":" + voxel::BlockRegistry::Qualify(Arg(a, 1).AsString(), "core");
			 if (const auto it = g.GetContent().contentDefs.find(key); it != g.GetContent().contentDefs.end())
				 return Ok(FromJson(it->second));
			 return Ok(Value());
		 }},
		{"list", [&g](script::Interpreter &, Args a) -> R {
			 // content.list("entity" | "block" | "item" | "recipe" [, tag]) → identifiants qualifiés.
			 const std::string_view cat = Arg(a, 0).AsString();
			 const std::string_view tag = Arg(a, 1).AsString();
			 const std::string prefix = std::string(cat) + ":";
			 script::List l;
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

	// ── sql.* : requêtes sur la base du monde (tables des mods, journal…) ──
	m_vm.RegisterModule("sql", {
		{"query", [&g](script::Interpreter &, Args a) -> R {
			 std::vector<sql::Value> params;
			 for (size_t i = 1; i < a.size(); ++i)
				 params.push_back(ToSql(a[i]));
			 auto r = g.World().Storage().Db().Execute(Arg(a, 0).AsString(), params);
			 if (!r)
				 return Err(r.Error());
			 script::List rows;
			 for (const sql::Row &row : r.Value().rows) {
				 script::Map m;
				 for (size_t c = 0; c < row.size(); ++c)
					 m.emplace(r.Value().columns[c], FromSql(row[c]));
				 rows.emplace_back(std::move(m));
			 }
			 if (r.Value().columns.empty())
				 return Ok(Value(double(r.Value().affected)));
			 return Ok(Value(std::move(rows)));
		 }},
	});

	// ── features.* : fonctionnalités du jeu déclarées par les mods (features/*.json) ──
	// Chaque règle de jeu (faim, chute, IA…) se teste avec features.enabled(id) et lit ses
	// réglages avec features.param(id, clé) : le joueur les change par monde (/feature,
	// Studio), sans toucher au code. Changement → évènement « feature_changed ».
	auto featureInfo = [](const Feature &f, const FeatureRegistry &reg) {
		script::Map params;
		for (const FeatureParam &p : f.params) {
			script::Map m{{"value", FromJson(p.value)}, {"default", FromJson(p.defaultValue)}, {"label", Value(p.label)}};
			if (p.min > -1e299)
				m.emplace("min", Value(p.min));
			if (p.max < 1e299)
				m.emplace("max", Value(p.max));
			if (p.step > 0)
				m.emplace("step", Value(p.step));
			if (!p.options.empty()) {
				script::List o;
				for (const std::string &x : p.options)
					o.emplace_back(x);
				m.emplace("options", Value(std::move(o)));
			}
			params.emplace(p.key, Value(std::move(m)));
		}
		script::List deps;
		for (const std::string &d : f.dependencies)
			deps.emplace_back(d);
		return Value(script::Map{{"id", Value(f.id)}, {"mod", Value(f.mod)}, {"name", Value(f.name)}, {"description", Value(f.description)},
								 {"category", Value(f.category)}, {"enabled", Value(f.enabled)}, {"active", Value(reg.Enabled(f.id))},
								 {"default", Value(f.defaultEnabled)}, {"requires", Value(std::move(deps))}, {"params", Value(std::move(params))}});
	};
	// ── i18n.* / voxel.tr : résolution de clés (le client traduit dans sa langue) ──
	m_vm.RegisterModule("i18n", {
		// tr(clé, args…) : texte dans la langue de cette machine. msg(clé, args…) : message traduit
		// par chaque lecteur (discussion, commandes, formulaires), même sur un serveur.
		{"tr", [](script::Interpreter &, Args a) -> R { return Ok(Value(i18n::Localize(Message(a)))); }},
		{"msg", [](script::Interpreter &, Args a) -> R { return Ok(Value(Message(a))); }},
		{"has", [](script::Interpreter &, Args a) -> R {
			 return Ok(Value(i18n::I18n().Contains(Arg(a, 0).AsString())));
		 }},
		{"locale", [](script::Interpreter &, Args) -> R { return Ok(Value(std::string(i18n::CurrentLanguage()))); }},
	});
	m_vm.RegisterModule("features", {
		{"enabled", [&g, this](script::Interpreter &, Args a) -> R {
			 return Ok(Value(g.Features().Enabled(Arg(a, 0).AsString(), Arg(a, 1).IsNil() ? false : Arg(a, 1).Truthy(), m_currentMod)));
		 }},
		{"set", [&g, this](script::Interpreter &, Args a) -> R {
			 FeatureRegistry &reg = g.Features();
			 const Feature *f = reg.Find(Arg(a, 0).AsString(), m_currentMod);
			 if (!f)
				 return Err(i18n::Msg("game.feature.error.unknown", Arg(a, 0).AsString()));
			 const std::string id = f->id;
			 reg.SetEnabled(id, Arg(a, 1).Truthy());
			 g.Emit("feature_changed", Value(script::Map{{"id", Value(id)}, {"enabled", Value(Arg(a, 1).Truthy())}, {"active", Value(reg.Enabled(id))}}));
			 return Ok(Value(reg.Enabled(id)));
		 }},
		{"param", [&g, this](script::Interpreter &, Args a) -> R {
			 const dataio::NodePtr v = g.Features().Param(Arg(a, 0).AsString(), Arg(a, 1).AsString(), m_currentMod);
			 return Ok(v ? FromJson(v) : Arg(a, 2));
		 }},
		{"params", [&g, this](script::Interpreter &, Args a) -> R {
			 const Feature *f = g.Features().Find(Arg(a, 0).AsString(), m_currentMod);
			 script::Map m;
			 if (f)
				 for (const FeatureParam &p : f->params)
					 m.emplace(p.key, FromJson(p.value));
			 return Ok(Value(std::move(m)));
		 }},
		{"set_param", [&g, this](script::Interpreter &, Args a) -> R {
			 FeatureRegistry &reg = g.Features();
			 auto r = reg.SetParam(Arg(a, 0).AsString(), Arg(a, 1).AsString(), ToJson(Arg(a, 2)), m_currentMod);
			 if (!r)
				 return Err(r.Error());
			 const Feature *f = reg.Find(Arg(a, 0).AsString(), m_currentMod);
			 g.Emit("feature_changed", Value(script::Map{{"id", Value(f ? f->id : std::string())}, {"key", Value(std::string(Arg(a, 1).AsString()))},
														 {"value", FromJson(r.Value())}}));
			 return Ok(FromJson(r.Value()));
		 }},
		{"info", [&g, this, featureInfo](script::Interpreter &, Args a) -> R {
			 const Feature *f = g.Features().Find(Arg(a, 0).AsString(), m_currentMod);
			 return Ok(f ? featureInfo(*f, g.Features()) : Value());
		 }},
		{"list", [&g](script::Interpreter &, Args a) -> R {
			 const std::string_view category = Arg(a, 0).AsString();
			 script::List l;
			 for (const Feature &f : g.Features().All())
				 if (category.empty() || f.category == category)
					 l.emplace_back(f.id);
			 return Ok(Value(std::move(l)));
		 }},
		{"categories", [&g](script::Interpreter &, Args) -> R {
			 script::List l;
			 for (std::string &c : g.Features().Categories())
				 l.emplace_back(std::move(c));
			 return Ok(Value(std::move(l)));
		 }},
		// features.declare(id, {name, description, category, enabled, requires, params}) : une
		// fonctionnalité déclarée par script (même schéma que features/*.json).
		{"declare", [&g, this](script::Interpreter &, Args a) -> R {
			 dataio::NodePtr def = Arg(a, 1).IsMap() ? ToJson(Arg(a, 1)) : dataio::Node::MakeObject();
			 def->Set("id", dataio::Node::MakeString(std::string(Arg(a, 0).AsString())));
			 auto r = g.Features().Declare(def, m_currentMod.empty() ? "core" : m_currentMod);
			 if (!r)
				 return Err(r.Error());
			 return Ok(Value(r.Value()));
		 }},
		{"reset", [&g, this](script::Interpreter &, Args a) -> R {
			 const Feature *f = a.empty() ? nullptr : g.Features().Find(Arg(a, 0).AsString(), m_currentMod);
			 g.Features().Reset(f ? std::string_view(f->id) : std::string_view{});
			 g.Emit("feature_changed", Value(script::Map{{"id", Value(f ? f->id : std::string("*"))}, {"reset", Value(true)}}));
			 return Ok(Value());
		 }},
	});

	BindStructures();
	BindGenerators();

	// ── Fonctions de chaînes globales de l'API d'origine (ends_with(s, suffixe)…) ──
	m_vm.RegisterFunction("starts_with", [](script::Interpreter &, Args a) -> R { return Ok(Value(Arg(a, 0).AsString().starts_with(Arg(a, 1).AsString()))); });
	m_vm.RegisterFunction("ends_with", [](script::Interpreter &, Args a) -> R { return Ok(Value(Arg(a, 0).AsString().ends_with(Arg(a, 1).AsString()))); });
	m_vm.RegisterFunction("contains", [](script::Interpreter &, Args a) -> R {
		return Ok(Value(Arg(a, 0).AsString().find(Arg(a, 1).AsString()) != std::string_view::npos));
	});

	// ── Fonctions globales historiques (mod « welcome ») ─────────────────
	m_vm.RegisterFunction("pos", [playerPos](script::Interpreter &, Args a) -> R { return playerPos(a); });
	m_vm.RegisterFunction("get", [&g, blockName](script::Interpreter &, Args a) -> R { return Ok(blockName(g.World().GetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2)))); });
	m_vm.RegisterFunction("set", [&g, blockOf](script::Interpreter &, Args a) -> R {
		return Ok(Value(g.World().SetBlock(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2), blockOf(Arg(a, 3)))));
	});
	m_vm.RegisterFunction("fill", [fill](script::Interpreter &, Args a) -> R { return fill(a); });
	m_vm.RegisterFunction("sphere", [sphere](script::Interpreter &, Args a) -> R { return sphere(a); });
	m_vm.RegisterFunction("surface_height", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(g.World().SurfaceHeight(IntArg(a, 0), IntArg(a, 1)))); });
	m_vm.RegisterFunction("notify", [&g](script::Interpreter &, Args a) -> R {
		g.Say(Arg(a, 0).ToString());
		return Ok(Value());
	});
	m_vm.RegisterFunction("log", [&g](script::Interpreter &, Args a) -> R {
		g.Log(Arg(a, 0).ToString());
		return Ok(Value());
	});
	m_vm.RegisterFunction("tp", [&g](script::Interpreter &, Args a) -> R {
		g.Teleport({float(Arg(a, 0).AsNumber()), float(Arg(a, 1).AsNumber()), float(Arg(a, 2).AsNumber())});
		return Ok(Value());
	});
	m_vm.RegisterFunction("block_id", [&g](script::Interpreter &, Args a) -> R { return Ok(Value(int(g.GetContent().blocks.Find(Arg(a, 0).AsString())))); });
	m_vm.RegisterFunction("block_name", [&g](script::Interpreter &, Args a) -> R {
		return Ok(Value(g.GetContent().blocks.Get(voxel::BlockId(IntArg(a, 0))).name));
	});
}

void ScriptHost::LoadMods(const voxel::ModManager &mods) {
	DIAG_ZONE("ScriptHost::LoadMods");
	m_mods = &mods;
	for (const voxel::ModInfo &mod : mods.Mods()) {
		if (!mod.enabled)
			continue;
		m_currentMod = mod.id;
		for (const fs::path &file : mod.scripts) {
			std::ifstream f(file, std::ios::binary);
			const std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			if (auto r = m_vm.Run(src, (fs::path(mod.id) / file.filename()).string()); !r)
				m_game.Log(std::format("[mod {}] {}", mod.id, r.Error().Format()));
		}
	}
	m_currentMod.clear();
	m_game.Log(i18n::Msg("script.log.loaded", HookCount(), m_systems.size(), m_commands.size()));
}

bool ScriptHost::Emit(std::string_view name, const Value &payload) {
	DIAG_ZONE("ScriptHost::Emit");
	const bool outer = m_cancelled;
	m_cancelled = false;
	m_hooks.Emit(name, payload);
	const bool cancelled = m_cancelled;
	m_cancelled = outer;
	return cancelled;
}

bool ScriptHost::Interact(std::span<const std::string> targets, const Value &event, std::string_view call) {
	DIAG_ZONE("ScriptHost::Interact");
	bool cancelled = false;
	auto run = [&](const Value &fn, std::string_view what) {
		auto r = m_vm.CallNamed(fn, event);
		if (!r)
			m_game.Log(std::format("[interact {}] {}", what, r.Error().Format()));
		else if (r.Value().Type() == script::ValueType::Bool && !r.Value().Truthy())
			cancelled = true;
	};
	// Copie : un gestionnaire peut en enregistrer d'autres.
	const std::vector<Interaction> handlers = m_interactions;
	for (const Interaction &h : handlers)
		if (std::ranges::find(targets, h.target) != targets.end())
			run(h.fn, h.target);
	if (!call.empty()) {
		const Value fn = m_vm.GetGlobal(call);
		if (fn.IsCallable()) {
			run(fn, call);
			cancelled = true; // la fonction du bloc remplace l'action par défaut
		} else {
			m_game.Log(i18n::Msg("script.log.interact_missing", call));
		}
	}
	return cancelled;
}

void ScriptHost::Tick(float dt) {
	DIAG_ZONE("ScriptHost::Tick");
	for (System &s : m_systems) {
		if (s.failed)
			continue;
		auto call = [&] {
			const Value args[] = {Value(dt)};
			if (auto r = m_vm.Call(s.fn, args); !r) {
				s.failed = true; // un système en erreur est désactivé (évite un flot d'erreurs à 20 Hz)
				m_game.Log(i18n::Msg("script.log.system_disabled", s.name, r.Error().Format()));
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
		} else if (!m_game.PlayerEntities().empty()) { // serveur vide : le monde attend
			call();
		}
	}
}

std::string ScriptHost::RunSource(const std::string &source, const std::string &name) {
	auto r = m_vm.Run(source, name);
	if (!r)
		return r.Error().Format();
	return r.Value().IsNil() ? i18n::Msg("script.executed") : r.Value().ToString();
}

std::string ScriptHost::RunConsole(const std::string &line) {
	DIAG_ZONE("ScriptHost::RunConsole");
	const std::string trimmed(StringView(line).Trim());
	if (trimmed.empty())
		return {};
	if (trimmed[0] == '/')
		return m_game.RunCommand(m_game.Player(), m_game.Players().empty() ? std::string("joueur") : m_game.Players().front().name, Role::Admin, trimmed);
	auto r = m_vm.Run(trimmed, "console");
	if (!r)
		return r.Error().Format();
	return r.Value().IsNil() ? std::string() : r.Value().ToString();
}

std::string ScriptHost::RunModCommand(const Command &c, const std::vector<std::string> &words) {
	script::List argList;
	for (const std::string &word : words)
		argList.emplace_back(word);
	const Value args[] = {EntityValue(m_game.Player()), Value(std::move(argList))};
	auto r = m_vm.Call(c.fn, args);
	if (!r)
		return r.Error().Format();
	return r.Value().IsNil() ? std::string() : r.Value().ToString();
}

} // namespace voxelia
