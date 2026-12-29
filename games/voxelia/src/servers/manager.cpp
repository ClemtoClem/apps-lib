// Serveurs de cette machine (voir manager.hpp).
#include <algorithm>
#include <charconv>
#include <csignal>
#include <format>
#include <fstream>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include <core/hash.hpp>
#include <core/log.hpp>
#include <core/string.hpp>
#include <dataio/json.hpp>
#include <i18n/i18n.hpp>
#include <sdl3/sdl3.hpp>

#include "voxelia/commands/commands.hpp"
#include "voxelia/core/worlds.hpp"
#include "voxelia/servers/manager.hpp"

namespace voxelia::servers {

namespace fs = std::filesystem;
using N = dataio::Node;

namespace {

/// Le programme qui tourne (lancé une seconde fois, en serveur).
std::string SelfPath() {
#if defined(__linux__)
	std::error_code ec;
	const fs::path p = fs::read_symlink("/proc/self/exe", ec);
	if (!ec)
		return p.string();
#endif
	return "voxelia";
}

/// Vrai si ce numéro de processus est bien un serveur Voxelia de ce dossier.
bool IsOurServer(int64_t pid, const fs::path &dir) {
	if (pid <= 1)
		return false;
#if defined(__linux__)
	std::ifstream in(std::format("/proc/{}/cmdline", pid), std::ios::binary);
	const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	return text.find("--server") != std::string::npos && text.find(dir.filename().string()) != std::string::npos;
#else
	(void)dir;
	return false;
#endif
}

fs::file_time_type TimeOf(const fs::path &f) {
	std::error_code ec;
	const auto t = fs::last_write_time(f, ec);
	return ec ? fs::file_time_type{} : t;
}

/// Dernières lignes du journal d'un serveur qui n'a pas démarré.
std::string LogTail(const fs::path &dir, size_t count) {
	std::ifstream in(dir / "logs" / "latest.log");
	std::deque<std::string> lines;
	for (std::string l; std::getline(in, l);) {
		lines.push_back(std::move(l));
		if (lines.size() > count)
			lines.pop_front();
	}
	std::string out;
	for (const std::string &l : lines)
		out += (out.empty() ? "" : "\n") + l;
	return out;
}

/// Mot entre guillemets : espaces gardés par la console du serveur.
std::string Quoted(std::string_view v) {
	std::string out = "\"";
	for (const char c : v)
		if (c != '"' && c != '\n' && c != '\r')
			out += c;
	return out + "\"";
}

} // namespace

// ── Commandes et règles ─────────────────────────────────────────────────────
std::vector<CommandRow> CommandRows(const Permissions &p) {
	std::vector<CommandRow> out;
	auto add = [&](std::string id, std::string usage, std::string description, std::string category) {
		CommandRow r;
		r.roles = p.Roles(id);
		r.defaults = p.DefaultRoles(id);
		r.enabled = p.Enabled(id);
		r.cheat = p.IsCheat(id);
		r.modified = p.Modified(id);
		r.blocked = p.BlockedByCheats(id);
		r.id = std::move(id);
		r.usage = std::move(usage);
		r.description = std::move(description);
		r.category = std::move(category);
		out.push_back(std::move(r));
	};
	for (const AbilityInfo &a : Abilities())
		add(std::string(a.id), i18n::Msg(a.label), i18n::Msg(a.description), i18n::Msg("server.category.player_actions"));
	for (const CommandDef &d : AllCommands())
		add(std::string(d.id), CommandUsage(d), CommandDescription(d), CommandCategoryLabel(d.category));
	return out;
}

std::string EncodeInfo(const std::vector<CommandRow> &commands, const FeatureRegistry &features) {
	dataio::NodePtr root = N::MakeObject(), list = N::MakeArray(), rules = N::MakeArray();
	for (const CommandRow &c : commands) {
		dataio::NodePtr o = N::MakeObject();
		o->Set("id", N::MakeString(c.id));
		o->Set("usage", N::MakeString(c.usage));
		o->Set("description", N::MakeString(c.description));
		o->Set("category", N::MakeString(c.category));
		o->Set("roles", N::MakeInt(c.roles));
		o->Set("defaults", N::MakeInt(c.defaults));
		o->Set("enabled", N::MakeBool(c.enabled));
		o->Set("cheat", N::MakeBool(c.cheat));
		o->Set("modified", N::MakeBool(c.modified));
		o->Set("blocked", N::MakeBool(c.blocked));
		list->Push(std::move(o));
	}
	for (const Feature &f : features.All()) {
		if (f.hidden)
			continue;
		dataio::NodePtr o = N::MakeObject(), params = N::MakeArray();
		o->Set("id", N::MakeString(f.id));
		o->Set("name", N::MakeString(f.name));
		o->Set("description", N::MakeString(f.description));
		o->Set("category", N::MakeString(f.category));
		o->Set("enabled", N::MakeBool(f.enabled));
		o->Set("modified", N::MakeBool(f.Modified()));
		for (const FeatureParam &p : f.params) {
			dataio::NodePtr q = N::MakeObject(), options = N::MakeArray();
			q->Set("key", N::MakeString(p.key));
			q->Set("label", N::MakeString(p.label.empty() ? p.key : p.label));
			q->Set("value", p.value);
			for (const std::string &v : p.options)
				options->Push(N::MakeString(v));
			q->Set("options", std::move(options));
			params->Push(std::move(q));
		}
		o->Set("params", std::move(params));
		rules->Push(std::move(o));
	}
	root->Set("commands", std::move(list));
	root->Set("rules", std::move(rules));
	return dataio::WriteJson(root, -1).CStr();
}

bool DecodeInfo(std::string_view json, std::vector<CommandRow> &commands, std::vector<Rule> &rules) {
	auto parsed = dataio::ParseJson(json);
	if (!parsed || !parsed.Value()->IsObject())
		return false;
	commands.clear();
	rules.clear();
	for (const dataio::NodePtr &n : (*parsed.Value())["commands"]->AsArray()) {
		const N &o = *n;
		CommandRow c;
		c.id = std::string(o["id"]->AsString());
		c.usage = std::string(o["usage"]->AsString());
		c.description = std::string(o["description"]->AsString());
		c.category = std::string(o["category"]->AsString());
		c.roles = RoleMask(o["roles"]->AsInt() & kEveryone);
		c.defaults = RoleMask(o["defaults"]->AsInt() & kEveryone);
		c.enabled = o["enabled"]->AsBool(true);
		c.cheat = o["cheat"]->AsBool(false);
		c.modified = o["modified"]->AsBool(false);
		c.blocked = o["blocked"]->AsBool(false);
		commands.push_back(std::move(c));
	}
	for (const dataio::NodePtr &n : (*parsed.Value())["rules"]->AsArray()) {
		const N &o = *n;
		Rule r;
		r.id = std::string(o["id"]->AsString());
		r.name = std::string(o["name"]->AsString());
		r.description = std::string(o["description"]->AsString());
		r.category = std::string(o["category"]->AsString());
		r.enabled = o["enabled"]->AsBool(true);
		r.modified = o["modified"]->AsBool(false);
		for (const dataio::NodePtr &m : o["params"]->AsArray()) {
			const N &q = *m;
			RuleParam p;
			p.key = std::string(q["key"]->AsString());
			p.label = std::string(q["label"]->AsString());
			const N &v = *q["value"];
			p.isBool = v.IsBool();
			p.isNumber = v.IsNumber();
			p.value = p.isBool ? (v.AsBool() ? "true" : "false") : p.isNumber ? std::format("{:g}", v.AsNumber()) : std::string(v.AsString());
			for (const dataio::NodePtr &x : q["options"]->AsArray())
				p.options.emplace_back(x->AsString());
			r.params.push_back(std::move(p));
		}
		rules.push_back(std::move(r));
	}
	return true;
}

// ── Gestionnaire ────────────────────────────────────────────────────────────
Manager::Manager(fs::path root, fs::path plugins) : m_root(std::move(root)), m_plugins(std::move(plugins)) {
	std::error_code ec;
	fs::create_directories(m_root, ec);
	m_plugins = fs::absolute(m_plugins, ec);
	if (auto n = sdl3::NetContext::Create())
		m_net = std::move(n.Value());
}

Server *Manager::Find(std::string_view id) {
	for (auto &s : m_servers)
		if (s->id == id)
			return s.get();
	return nullptr;
}

void Manager::Update(double now) {
	if (now >= m_nextScan) {
		m_nextScan = now + 2.0;
		Scan(now);
	}
	const bool files = now >= m_nextFiles;
	if (files)
		m_nextFiles = now + 1.0;
	for (auto &s : m_servers) {
		if (files)
			ReadFiles(*s);
		UpdateLink(*s, now);
	}
	if (std::exchange(m_first, false)) // serveurs à démarrer avec la fenêtre
		for (auto &s : m_servers)
			if (s->config.autoStart && s->state == State::Stopped && !net::RuntimeInfo::Load(s->dir))
				Start(*s);
}

void Manager::Scan(double now) {
	std::error_code ec;
	std::vector<std::string> found;
	for (const auto &e : fs::directory_iterator(m_root, ec))
		if (e.is_directory(ec) && fs::exists(e.path() / "server.json", ec))
			found.push_back(e.path().filename().string());
	std::ranges::sort(found);
	const size_t before = m_servers.size();
	std::erase_if(m_servers, [&](const auto &s) { return !std::ranges::binary_search(found, s->id); });
	bool changed = m_servers.size() != before;
	for (const std::string &id : found)
		if (!Find(id)) {
			auto s = std::make_unique<Server>();
			s->id = id;
			s->dir = m_root / id;
			s->since = now;
			ReadFiles(*s);
			m_servers.push_back(std::move(s));
			changed = true;
		}
	if (changed) {
		std::ranges::sort(m_servers, {}, [](const auto &s) { return s->id; });
		++m_revision;
	}
}

void Manager::ReadFiles(Server &s) {
	if (const auto t = TimeOf(s.dir / "server.json"); t != s.configTime) {
		s.configTime = t;
		if (const auto c = net::ServerConfig::Load(s.dir))
			s.config = *c;
		Changed(s);
	}
	if (const auto t = TimeOf(s.dir / "accounts.json"); t != s.accountsTime) {
		s.accountsTime = t;
		s.accounts.Load(s.dir);
		Changed(s);
	} else if (t == fs::file_time_type{} && s.accounts.All().empty()) {
		s.accounts.Load(s.dir); // dossier connu : un premier compte pourra être enregistré
	}
	if (!s.Online())
		if (const auto t = TimeOf(s.dir / "world" / "permissions.json"); t != s.permissionsTime || s.commands.empty()) {
			s.permissionsTime = t;
			s.commands = CommandRows(LoadPermissions(s));
			Changed(s);
		}
}

Permissions Manager::LoadPermissions(const Server &s) const {
	Permissions p;
	DeclareCommands(p);
	p.Load(s.dir / "world" / "permissions.json");
	p.cheats = s.config.cheats;
	return p;
}

void Manager::Closed(Server &s, double now) {
	s.link.reset();
	s.socket.reset();
	s.nextTry = now + 0.5;
	s.stats = {};
	s.rules.clear();
	s.tps.clear();
	s.memory.clear();
	s.players.clear();
	Changed(s);
}

void Manager::UpdateLink(Server &s, double now) {
	// ── Pas de console : cherche un serveur en marche dans ce dossier. ──
	if (!s.link && !s.socket && now >= s.nextTry) {
		s.nextTry = now + 1.0;
		const auto runtime = net::RuntimeInfo::Load(s.dir);
		if (runtime && IsOurServer(runtime->pid, s.dir)) {
			s.runtime = *runtime;
			if (auto a = sdl3::IpAddress::Resolve("127.0.0.1")) {
				(void)a.Value().Wait(1000);
				if (auto socket = sdl3::TcpSocket::Connect(a.Value(), s.runtime.port))
					s.socket.emplace(std::move(socket.Value()));
			}
		} else {
			if (s.process && s.state == State::Starting)
				if (const auto code = s.process->Wait(false); code.IsSome() && !runtime) { // terminé avant d'être prêt
					s.state = State::Failed;
					s.problem = LogTail(s.dir, 4);
					s.process.reset();
					Changed(s);
				}
			if (s.state == State::Starting && now - s.since > 60.0) {
				s.state = State::Failed;
				s.problem = i18n::Msg("server.problem.no_response", LogTail(s.dir, 4));
				Changed(s);
			}
			if (s.state == State::Running || (s.state == State::Stopping && !IsOurServer(s.runtime.pid, s.dir))) {
				// Arrêté : proprement (plus de runtime.json) ou brutalement.
				s.state = runtime ? State::Failed : State::Stopped;
				if (runtime) {
					s.problem = i18n::Msg("server.problem.crashed", LogTail(s.dir, 3));
					std::error_code ec;
					fs::remove(s.dir / "runtime.json", ec);
				}
				s.process.reset();
				s.permissionsTime = {};
				s.commands.clear();
				Changed(s);
			}
		}
	}
	if (s.socket) {
		const NET_Status status = s.socket->Status();
		if (status == NET_FAILURE) {
			s.socket.reset();
			s.nextTry = now + 1.0;
		} else if (status == NET_SUCCESS) {
			s.link = std::make_unique<net::Connection>(std::move(*s.socket), net::kMaxToClient);
			s.socket.reset();
			net::Writer w;
			w.Text(s.runtime.token);
			s.link->Send(net::ToServer::ConsoleHello, w);
			s.console.clear();
			if (s.state != State::Stopping)
				s.state = State::Running;
			s.problem.clear();
			Changed(s);
		}
	}
	if (!s.link)
		return;
	const bool alive = s.link->Poll();
	while (auto f = s.link->Next()) {
		net::Reader r(f->data);
		switch (net::ToClient(f->type)) {
		case net::ToClient::ConsoleLine: {
			for (const String &line : String(i18n::Localize(r.Text())).Split('\n'))
				s.console.emplace_back(line);
			while (s.console.size() > 1500)
				s.console.pop_front();
			Changed(s);
			break;
		}
		case net::ToClient::Stats: {
			auto parsed = dataio::ParseJson(r.Text());
			if (!parsed)
				break;
			const N &o = *parsed.Value();
			LiveStats l;
			l.tps = float(o["tps"]->AsNumber());
			l.ms = float(o["ms"]->AsNumber());
			l.time = float(o["time"]->AsNumber());
			l.memory = o["memory"]->AsInt();
			l.chunks = o["chunks"]->AsInt();
			l.entities = o["entities"]->AsInt();
			l.uptime = o["uptime"]->AsInt();
			l.maxPlayers = int(o["maxPlayers"]->AsInt());
			for (const dataio::NodePtr &n : o["players"]->AsArray()) {
				const N &p = *n;
				PlayerStat x;
				x.name = std::string(p["name"]->AsString());
				x.address = std::string(p["address"]->AsString());
				x.position = std::string(p["position"]->AsString());
				x.role = ParseRole(p["role"]->AsString()).value_or(Role::Survival);
				x.ping = float(p["ping"]->AsNumber());
				x.health = float(p["health"]->AsNumber());
				x.hunger = float(p["hunger"]->AsNumber());
				x.level = int(p["level"]->AsInt());
				x.mode = int(p["mode"]->AsInt());
				x.seconds = p["seconds"]->AsInt();
				l.players.push_back(std::move(x));
			}
			s.stats = std::move(l);
			auto push = [](std::deque<float> &d, float v) {
				d.push_back(v);
				while (d.size() > 120)
					d.pop_front();
			};
			push(s.tps, s.stats.tps);
			push(s.memory, float(double(s.stats.memory) / 1048576.0));
			push(s.players, float(s.stats.players.size()));
			Changed(s);
			break;
		}
		case net::ToClient::Commands:
			if (DecodeInfo(r.Text(net::kMaxToClient), s.commands, s.rules))
				Changed(s);
			break;
		case net::ToClient::Refused: s.link->Close(); break;
		default: break;
		}
	}
	if (!alive || !s.link->Alive())
		Closed(s, now);
}

// ── Vie d'un serveur ────────────────────────────────────────────────────────
uint16_t Manager::FreePort() const {
	for (uint16_t p = net::kDefaultPort; p < net::kDefaultPort + 500; ++p)
		if (p != net::kDiscoveryPort && !PortUser(p, {}))
			return p;
	return net::kDefaultPort;
}

const Server *Manager::PortUser(uint16_t port, std::string_view except) const {
	for (const auto &s : m_servers)
		if (s->id != except && s->config.port == port)
			return s.get();
	return nullptr;
}

Result<std::string, std::string> Manager::Create(const NewServer &spec) {
	if (spec.name.empty())
		return Err(i18n::Msg("server.create.error.no_name"));
	if (!spec.adminPassword.empty() && spec.adminPassword.size() < 4)
		return Err(i18n::Msg("server.create.error.password_short"));
	std::error_code ec;
	const std::string id = FreeWorldFolder(m_root, spec.name);
	const fs::path dir = m_root / id, world = dir / "world";
	fs::create_directories(dir, ec);
	if (ec)
		return Err(i18n::Msg("server.create.error.folder", ec.message()));
	if (!spec.copyWorld.empty()) {
		fs::copy(spec.copyWorld, world, fs::copy_options::recursive, ec);
		if (ec) {
			const std::string why = ec.message();
			fs::remove_all(dir, ec);
			return Err(i18n::Msg("server.create.error.copy_world", why));
		}
	} else {
		fs::create_directories(world, ec);
	}
	WorldSettings w = WorldSettings::Load(world).value_or(WorldSettings{});
	if (spec.copyWorld.empty()) {
		w.seed = core::Mix64(sdl3::GetTicksMS() * 7919) % 1000000000;
		if (!spec.seed.empty() && std::from_chars(spec.seed.data(), spec.seed.data() + spec.seed.size(), w.seed).ec != std::errc{})
			w.seed = core::HashString(spec.seed) % 1000000000;
		w.generator = spec.generator;
		w.scriptGenerator = spec.scriptGenerator;
		w.terrain = spec.terrain;
		w.creatures = spec.creatures;
		w.trees = spec.trees;
		w.created = NowText();
	}
	w.name = spec.name;
	w.dimension.clear();
	w.gameMode = 0;
	w.cheats = spec.cheats;
	w.difficulty = parameters::world::kDifficulty.Clamp(spec.difficulty);
	net::ServerConfig c;
	c.name = spec.name;
	c.motd = spec.motd;
	c.port = spec.port > 0 ? uint16_t(parameters::server::kPort.Clamp(spec.port)) : FreePort();
	c.maxPlayers = parameters::server::kMaxPlayers.Clamp(spec.maxPlayers);
	c.difficulty = w.difficulty;
	c.cheats = spec.cheats;
	c.announce = spec.announce;
	for (size_t i = 0; i < kRoleCount; ++i)
		c.roles[i].open = spec.open[i];
	if (!spec.adminPassword.empty())
		c.SetRolePassword(Role::Admin, spec.adminPassword);
	if (!w.Save(world) || !c.Save(dir))
		return Err(i18n::Msg("server.create.error.write"));
	net::AppendActivity(dir, i18n::Msg("server.by.window"), i18n::Msg("server.activity.create"), spec.name);
	m_nextScan = 0;
	Scan(0);
	return Ok(id);
}

void Manager::Start(Server &s) {
	if (s.state == State::Starting || s.Online())
		return;
	s.problem.clear();
	for (const auto &o : m_servers)
		if (o->id != s.id && o->Online() && o->runtime.port == s.config.port) {
			s.state = State::Failed;
			s.problem = i18n::Msg("server.problem.port_in_use", s.config.port, o->config.name);
			Changed(s);
			return;
		}
	std::error_code ec;
	if (const auto old = net::RuntimeInfo::Load(s.dir); old && !IsOurServer(old->pid, s.dir))
		fs::remove(s.dir / "runtime.json", ec);
	sdl3::ProcessOptions o;
	o.args = {String(SelfPath()), "--server", String(s.dir.string()), "--plugins", String(m_plugins.string()), String(std::format("--lang={}", i18n::CurrentLanguage()))};
	o.stdinMode = sdl3::ProcessIO::Null;
	o.stdoutMode = sdl3::ProcessIO::Null;
	o.background = true; // continue si le jeu se ferme
	auto p = sdl3::Process::Create(o);
	if (!p) {
		s.state = State::Failed;
		s.problem = i18n::Msg("server.problem.launch_failed", std::string_view(p.Error()));
	} else {
		s.process.emplace(std::move(p.Value()));
		s.state = State::Starting;
		s.console.clear();
		s.since = double(sdl3::GetTicksMS()) / 1000.0;
		s.nextTry = 0;
	}
	Changed(s);
}

void Manager::Stop(Server &s) {
	if (Command(s, "/stop")) {
		s.state = State::Stopping;
		s.since = double(sdl3::GetTicksMS()) / 1000.0;
		Changed(s);
	}
}

void Manager::Restart(Server &s) {
	if (s.Online()) {
		(void)Command(s, "/restart");
		s.state = State::Starting;
		s.since = double(sdl3::GetTicksMS()) / 1000.0;
		Changed(s);
	} else {
		Start(s);
	}
}

void Manager::Kill(Server &s) {
#if !defined(_WIN32)
	const auto runtime = net::RuntimeInfo::Load(s.dir);
	const int64_t pid = runtime ? runtime->pid : s.runtime.pid;
	if (IsOurServer(pid, s.dir))
		::kill(pid_t(pid), SIGKILL);
#endif
	if (s.process)
		(void)s.process->Kill(true);
	std::error_code ec;
	fs::remove(s.dir / "runtime.json", ec);
	s.process.reset();
	s.state = State::Stopped;
	net::AppendActivity(s.dir, i18n::Msg("server.by.window"), i18n::Msg("server.activity.force_stop"), "");
	Closed(s, double(sdl3::GetTicksMS()) / 1000.0);
}

Result<bool, std::string> Manager::Trash(Server &s) {
	if (s.state == State::Starting || s.Online())
		return Err(i18n::Msg("server.trash.error.running"));
	std::error_code ec;
	const fs::path bin = m_root.parent_path() / "servers_trash";
	fs::create_directories(bin, ec);
	const fs::path dest = bin / FreeWorldFolder(bin, s.id);
	fs::rename(s.dir, dest, ec);
	if (ec)
		return Err(i18n::Msg("server.trash.error.failed", ec.message()));
	m_nextScan = 0; // la liste est relue à la prochaine image
	return Ok(true);
}

bool Manager::Command(Server &s, std::string_view line) {
	if (!s.link || !s.link->Alive())
		return false;
	net::Writer w;
	w.Text(line.substr(0, 8000));
	s.link->Send(net::ToServer::Command, w);
	return true;
}

// ── Réglages ────────────────────────────────────────────────────────────────
void Manager::SetProperty(Server &s, std::string_view key, std::string_view value) {
	if (!s.config.Set(key, value)) // refusé : la fenêtre revient à la valeur d'avant
		return Changed(s);
	if (!Command(s, std::format("/property {} {}", key, Quoted(value)))) {
		(void)s.config.Save(s.dir);
		net::AppendActivity(s.dir, i18n::Msg("server.by.window"), i18n::Msg("server.activity.setting"), std::format("{} = {}", key, value));
		if (key == "cheats")
			s.commands = CommandRows(LoadPermissions(s));
	}
	Changed(s);
}

void Manager::SetRolePassword(Server &s, Role role, std::string_view password) {
	if (!Command(s, std::format("/rolepassword {} {}", RoleId(role), password.empty() ? std::string() : Quoted(password)))) {
		s.config.SetRolePassword(role, password);
		(void)s.config.Save(s.dir);
		net::AppendActivity(s.dir, i18n::Msg("server.by.window"), i18n::Msg("server.activity.role_password"), RoleText(role));
	}
	Changed(s);
}

void Manager::SetCommandRoles(Server &s, std::string_view id, RoleMask roles) {
	const auto row = std::ranges::find(s.commands, id, &CommandRow::id);
	if (row == s.commands.end())
		return;
	if (s.link) {
		for (size_t i = 0; i < kRoleCount; ++i)
			if (const RoleMask bit = MaskOf(Role(i)); (row->roles & bit) != (roles & bit))
				(void)Command(s, std::format("/perm {} {} {}", roles & bit ? "allow" : "deny", id, RoleId(Role(i))));
	} else {
		Permissions p = LoadPermissions(s);
		p.SetRoles(id, roles);
		(void)p.Save();
		s.commands = CommandRows(p);
	}
	Changed(s);
}

void Manager::SetCommandEnabled(Server &s, std::string_view id, bool on) {
	if (!Command(s, std::format("/perm {} {}", on ? "enable" : "disable", id))) {
		Permissions p = LoadPermissions(s);
		p.SetEnabled(id, on);
		(void)p.Save();
		s.commands = CommandRows(p);
	}
	Changed(s);
}

void Manager::ResetCommand(Server &s, std::string_view id) {
	if (!Command(s, std::format("/perm reset {}", id))) {
		Permissions p = LoadPermissions(s);
		if (id == "all")
			p.ResetAll();
		else
			p.Reset(id);
		(void)p.Save();
		s.commands = CommandRows(p);
	}
	Changed(s);
}

voxel::PluginSelection Manager::PluginChoice(const Server &s) {
	return Content::Selection({s.config.disabledPlugins.begin(), s.config.disabledPlugins.end()}, s.config.game, true);
}

void Manager::SetPlugin(Server &s, const std::vector<voxel::PluginInfo> &plugins, std::string_view plugin, bool on) {
	voxel::PluginSelection choice = PluginChoice(s);
	voxel::SelectPlugin(plugins, choice, plugin, on);
	s.config.disabledPlugins.assign(choice.disabled.begin(), choice.disabled.end());
	s.config.game = std::move(choice.game);
	// Le serveur en marche ne relit pas ce champ : il garde le sien jusqu'au redémarrage.
	(void)s.config.Save(s.dir);
	net::AppendActivity(s.dir, i18n::Msg("server.by.window"), i18n::Msg(on ? "server.activity.mod_enabled" : "server.activity.mod_disabled"), plugin);
	Changed(s);
}

void Manager::SetAutoStart(Server &s, bool on) {
	s.config.autoStart = on;
	(void)s.config.Save(s.dir);
	Changed(s);
}

void Manager::SaveAccounts(Server &s) {
	(void)s.accounts.Save();
	Changed(s);
}

} // namespace voxelia::servers
