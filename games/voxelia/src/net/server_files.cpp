// Fichiers d'un serveur (voir server_files.hpp).
#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <iterator>

#include <core/string.hpp>
#include <dataio/json.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/net/protocol.hpp"
#include "voxelia/net/server_files.hpp"

namespace voxelia::net {

namespace fs = std::filesystem;
using N = dataio::Node;

namespace {

std::string ReadAll(const fs::path &file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// Écrit à côté puis remplace : jamais de fichier à moitié écrit. `secret` : lisible par l'utilisateur seul.
bool WriteAll(const fs::path &file, std::string_view text, bool secret = false) {
	std::error_code ec;
	fs::create_directories(file.parent_path(), ec);
	const fs::path tmp = file.string() + ".tmp";
	{
		std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
		if (secret)
			fs::permissions(tmp, fs::perms::owner_read | fs::perms::owner_write, ec);
		out << text;
		if (!out)
			return false;
	}
	fs::rename(tmp, file, ec);
	return !ec;
}

std::string Lower(std::string_view s) { return std::string(String(std::string(s)).ToLower()); }

std::tm LocalTime() {
	const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
	std::tm tm{};
#if defined(_WIN32)
	localtime_s(&tm, &t);
#else
	localtime_r(&t, &tm);
#endif
	return tm;
}

std::string DateText(bool seconds) {
	const std::tm t = LocalTime();
	const std::string s = std::format("{:02}/{:02}/{:04} {:02}:{:02}", t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, t.tm_hour, t.tm_min);
	return seconds ? s + std::format(":{:02}", t.tm_sec) : s;
}

std::string DateId() {
	const std::tm t = LocalTime();
	return std::format("{:04}{:02}{:02}-{:02}{:02}{:02}", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
}

/// Nom de dossier sûr : lettres, chiffres, tirets.
std::string Slug(std::string_view s) {
	std::string out;
	for (const char c : s)
		if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')
			out += c;
		else if (c == ' ' && !out.empty())
			out += '-';
	return out.substr(0, 40);
}

bool SafeId(std::string_view id) {
	return !id.empty() && id.find("..") == std::string_view::npos && std::ranges::all_of(id, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.'; });
}

/// Nombres bornés de server.json : `f(clé, champ, réglage)`.
template <typename Config, typename Fn> void VisitNumbers(Config &c, Fn &&f) {
	f("port", c.port, parameters::server::kPort);
	f("maxPlayers", c.maxPlayers, parameters::server::kMaxPlayers);
	f("viewDistance", c.viewDistance, parameters::server::kViewDistance);
	f("difficulty", c.difficulty, parameters::world::kDifficulty);
	f("autoSaveMinutes", c.autoSaveMinutes, parameters::server::kAutoSaveMinutes);
	f("backupHours", c.backupHours, parameters::server::kBackupHours);
	f("keepBackups", c.keepBackups, parameters::server::kKeepBackups);
	f("idleStopMinutes", c.idleStopMinutes, parameters::server::kIdleStopMinutes);
}

/// Interrupteurs de server.json modifiables par /property : `f(clé, champ)`.
template <typename Config, typename Fn> void VisitFlags(Config &c, Fn &&f) {
	f("cheats", c.cheats);
	f("pvp", c.pvp);
	f("whitelist", c.whitelist);
	f("announce", c.announce);
	f("requirePassword", c.requirePassword);
}

} // namespace

int64_t UnixNow() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

ServerConfig::ServerConfig() : name(i18n::Tr("server.default.name")), motd(i18n::Tr("server.default.motd")), rules(i18n::Tr("server.default.rules")) {
	roles[size_t(Role::Visitor)].open = true;
	roles[size_t(Role::Survival)].open = true;
}

std::optional<ServerConfig> ServerConfig::Load(const fs::path &dir) {
	const std::string text = ReadAll(dir / "server.json");
	if (text.empty())
		return std::nullopt;
	auto parsed = dataio::ParseJson(text);
	if (!parsed || !parsed.Value()->IsObject())
		return std::nullopt;
	const N &j = *parsed.Value();
	ServerConfig c;
	c.name = std::string(j["name"]->AsString(c.name));
	c.motd = std::string(j["motd"]->AsString(c.motd));
	c.rules = std::string(j["rules"]->AsString(c.rules));
	VisitNumbers(c, [&](std::string_view key, auto &field, const math::I32Parameter &p) {
		field = std::decay_t<decltype(field)>(std::clamp<int64_t>(j[key]->AsInt(field), p.min, p.max));
	});
	VisitFlags(c, [&](std::string_view key, bool &field) { field = j[key]->AsBool(field); });
	c.autoStart = j["autoStart"]->AsBool(c.autoStart);
	for (const dataio::NodePtr &m : j["disabledPlugins"]->AsArray())
		c.disabledPlugins.emplace_back(m->AsString());
	c.game = std::string(j["game"]->AsString());
	for (size_t i = 0; i < kRoleCount; ++i) {
		const N &r = *(*j["roles"])[RoleId(Role(i))];
		if (!r.IsObject())
			continue;
		c.roles[i].open = r["open"]->AsBool(c.roles[i].open);
		c.roles[i].salt = std::string(r["salt"]->AsString());
		c.roles[i].verifier = std::string(r["verifier"]->AsString());
	}
	return c;
}

bool ServerConfig::Save(const fs::path &dir) const {
	dataio::NodePtr o = N::MakeObject();
	o->Set("name", N::MakeString(name));
	o->Set("motd", N::MakeString(motd));
	o->Set("rules", N::MakeString(rules));
	VisitNumbers(*this, [&](std::string_view key, const auto &field, const math::I32Parameter &) { o->Set(key, N::MakeInt(field)); });
	VisitFlags(*this, [&](std::string_view key, const bool &field) { o->Set(key, N::MakeBool(field)); });
	o->Set("autoStart", N::MakeBool(autoStart));
	dataio::NodePtr plugins = N::MakeArray();
	for (const std::string &m : disabledPlugins)
		plugins->Push(N::MakeString(m));
	o->Set("disabledPlugins", std::move(plugins));
	o->Set("game", N::MakeString(game));
	dataio::NodePtr list = N::MakeObject();
	for (size_t i = 0; i < kRoleCount; ++i) {
		dataio::NodePtr r = N::MakeObject();
		r->Set("open", N::MakeBool(roles[i].open));
		if (roles[i].HasPassword()) {
			r->Set("salt", N::MakeString(roles[i].salt));
			r->Set("verifier", N::MakeString(roles[i].verifier));
		}
		list->Set(RoleId(Role(i)), std::move(r));
	}
	o->Set("roles", std::move(list));
	return WriteAll(dir / "server.json", dataio::WriteJson(o, 2).CStr(), true);
}

void ServerConfig::SetRolePassword(Role role, std::string_view password) {
	RoleAccess &r = roles[size_t(role)];
	if (password.empty()) {
		r.salt.clear();
		r.verifier.clear();
		return;
	}
	const auto salt = RandomBytes(16);
	r.salt = ToHex(salt);
	r.verifier = ToHex(PasswordVerifier(password, salt));
}

std::vector<std::pair<std::string_view, std::string_view>> ServerConfig::Keys() {
	return {{"name", "server.property.name"}, {"motd", "server.property.motd"}, {"rules", "server.property.rules"}, {"port", "server.property.port"},
			{"maxPlayers", "server.property.max_players"}, {"viewDistance", "server.property.view_distance"}, {"difficulty", "world.difficulty.order"},
			{"cheats", "server.property.cheats"}, {"pvp", "server.property.pvp"}, {"whitelist", "server.property.whitelist"}, {"announce", "server.property.announce"},
			{"requirePassword", "server.property.require_password"}, {"autoSaveMinutes", "server.property.auto_save_minutes"},
			{"backupHours", "server.property.backup_hours"}, {"keepBackups", "server.property.keep_backups"}, {"idleStopMinutes", "server.property.idle_stop_minutes"},
			{"open.visitor", "server.property.open_visitor"}, {"open.survival", "server.property.open_survival"}, {"open.creative", "server.property.open_creative"},
			{"open.developer", "server.property.open_developer"}, {"open.admin", "server.property.open_admin"}};
}

bool ServerConfig::Set(std::string_view key, std::string_view value) {
	auto flag = [&](bool &field) {
		if (value != "true" && value != "false" && value != "on" && value != "off")
			return false;
		field = value == "true" || value == "on";
		return true;
	};
	if (key == "name" || key == "motd" || key == "rules") {
		if (value.size() > 400)
			return false;
		(key == "name" ? name : key == "motd" ? motd : rules) = std::string(value);
		return true;
	}
	if (key.starts_with("open.")) { // open.creative = true : rôle ouvert à tous
		const auto role = ParseRole(key.substr(5));
		return role && flag(roles[size_t(*role)].open);
	}
	bool done = false;
	VisitNumbers(*this, [&](std::string_view name, auto &field, const math::I32Parameter &p) {
		if (name != key)
			return;
		char *end = nullptr;
		const std::string text(value);
		const long n = std::strtol(text.c_str(), &end, 10);
		if (end == text.c_str() || *end != '\0')
			return;
		field = std::decay_t<decltype(field)>(std::clamp<long>(n, p.min, p.max));
		done = true;
	});
	VisitFlags(*this, [&](std::string_view name, bool &field) {
		if (name == key)
			done = flag(field);
	});
	return done;
}

std::optional<std::string> ServerConfig::Get(std::string_view key) const {
	auto flag = [](bool v) { return std::string(v ? "true" : "false"); };
	if (key.starts_with("open.")) {
		const auto role = ParseRole(key.substr(5));
		return role ? std::optional(flag(roles[size_t(*role)].open)) : std::nullopt;
	}
	if (key == "name") return name;
	if (key == "motd") return motd;
	if (key == "rules") return rules;
	std::optional<std::string> out;
	VisitNumbers(*this, [&](std::string_view name, const auto &field, const math::I32Parameter &) {
		if (name == key)
			out = std::to_string(field);
	});
	VisitFlags(*this, [&](std::string_view name, const bool &field) {
		if (name == key)
			out = flag(field);
	});
	return out;
}

// ── Comptes ─────────────────────────────────────────────────────────────────
void Accounts::Load(const fs::path &dir) {
	m_file = dir / "accounts.json";
	m_accounts.clear();
	bannedAddresses.clear();
	auto parsed = dataio::ParseJson(ReadAll(m_file));
	if (!parsed || !parsed.Value()->IsObject())
		return;
	for (const dataio::NodePtr &p : (*parsed.Value())["accounts"]->AsArray()) {
		const N &a = *p;
		Account x;
		x.name = std::string(a["name"]->AsString());
		if (x.name.empty())
			continue;
		x.salt = std::string(a["salt"]->AsString());
		x.verifier = std::string(a["verifier"]->AsString());
		x.firstSeen = std::string(a["firstSeen"]->AsString());
		x.lastSeen = std::string(a["lastSeen"]->AsString());
		x.lastAddress = std::string(a["lastAddress"]->AsString());
		x.role = ParseRole(a["role"]->AsString()).value_or(Role::Survival);
		x.named = a["named"]->AsBool(false);
		x.banned = a["banned"]->AsBool(false);
		x.banReason = std::string(a["banReason"]->AsString());
		x.bannedBy = std::string(a["bannedBy"]->AsString());
		x.banUntil = a["banUntil"]->AsInt(0);
		x.mutedUntil = a["mutedUntil"]->AsInt(0);
		x.whitelisted = a["whitelisted"]->AsBool(false);
		x.playSeconds = a["playSeconds"]->AsNumber();
		const std::string key = Lower(x.name);
		m_accounts[key] = std::move(x);
	}
	for (const auto &[address, reason] : (*parsed.Value())["bannedAddresses"]->AsObject())
		bannedAddresses[std::string(std::string_view(address))] = std::string(reason->AsString());
}

bool Accounts::Save() const {
	if (m_file.empty())
		return false;
	dataio::NodePtr root = N::MakeObject(), list = N::MakeArray(), addresses = N::MakeObject();
	for (const auto &[key, x] : m_accounts) {
		dataio::NodePtr a = N::MakeObject();
		a->Set("name", N::MakeString(x.name));
		if (!x.verifier.empty()) {
			a->Set("salt", N::MakeString(x.salt));
			a->Set("verifier", N::MakeString(x.verifier));
		}
		a->Set("role", N::MakeString(RoleId(x.role)));
		a->Set("named", N::MakeBool(x.named));
		a->Set("firstSeen", N::MakeString(x.firstSeen));
		a->Set("lastSeen", N::MakeString(x.lastSeen));
		a->Set("lastAddress", N::MakeString(x.lastAddress));
		a->Set("playSeconds", N::MakeFloat(x.playSeconds));
		a->Set("whitelisted", N::MakeBool(x.whitelisted));
		if (x.banned) {
			a->Set("banned", N::MakeBool(true));
			a->Set("banReason", N::MakeString(x.banReason));
			a->Set("bannedBy", N::MakeString(x.bannedBy));
			a->Set("banUntil", N::MakeInt(x.banUntil));
		}
		if (x.mutedUntil)
			a->Set("mutedUntil", N::MakeInt(x.mutedUntil));
		list->Push(std::move(a));
	}
	for (const auto &[address, reason] : bannedAddresses)
		addresses->Set(address, N::MakeString(reason));
	root->Set("accounts", std::move(list));
	root->Set("bannedAddresses", std::move(addresses));
	return WriteAll(m_file, dataio::WriteJson(root, 2).CStr(), true);
}

Account *Accounts::Find(std::string_view name) {
	const auto it = m_accounts.find(Lower(name));
	return it == m_accounts.end() ? nullptr : &it->second;
}

Account &Accounts::Get(std::string_view name) {
	Account &a = m_accounts[Lower(name)];
	if (a.name.empty()) {
		a.name = std::string(name);
		a.firstSeen = NowText();
	}
	return a;
}

// ── Activité ────────────────────────────────────────────────────────────────
void AppendActivity(const fs::path &dir, std::string_view by, std::string_view action, std::string_view detail) {
	dataio::NodePtr o = N::MakeObject();
	o->Set("time", N::MakeString(DateText(true)));
	o->Set("by", N::MakeString(by));
	o->Set("action", N::MakeString(action));
	o->Set("detail", N::MakeString(detail));
	std::error_code ec;
	fs::create_directories(dir / "logs", ec);
	std::ofstream out(dir / "logs" / "activity.jsonl", std::ios::binary | std::ios::app);
	out << dataio::WriteJson(o, -1).CStr() << '\n';
}

std::vector<ActivityEntry> ReadActivity(const fs::path &dir, size_t count) {
	std::ifstream in(dir / "logs" / "activity.jsonl", std::ios::binary);
	std::vector<ActivityEntry> out;
	for (std::string line; std::getline(in, line);) {
		auto parsed = dataio::ParseJson(line);
		if (!parsed)
			continue;
		const N &j = *parsed.Value();
		out.push_back({std::string(j["time"]->AsString()), std::string(j["by"]->AsString()), std::string(j["action"]->AsString()), std::string(j["detail"]->AsString())});
	}
	std::ranges::reverse(out); // plus récents d'abord
	if (out.size() > count)
		out.resize(count);
	return out;
}

// ── Sauvegardes ─────────────────────────────────────────────────────────────
uint64_t FolderSize(const fs::path &dir) {
	uint64_t total = 0;
	std::error_code ec;
	for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
		if (it->is_regular_file(ec))
			total += it->file_size(ec);
	return total;
}

std::vector<BackupInfo> ListBackups(const fs::path &dir) {
	std::vector<BackupInfo> out;
	std::error_code ec;
	for (const auto &e : fs::directory_iterator(dir / "backups", ec)) {
		if (!e.is_directory(ec))
			continue;
		BackupInfo b;
		b.id = e.path().filename().string();
		if (b.id.ends_with(".tmp"))
			continue;
		auto parsed = dataio::ParseJson(ReadAll(e.path() / "backup.json"));
		if (parsed) {
			b.name = std::string((*parsed.Value())["name"]->AsString());
			b.date = std::string((*parsed.Value())["date"]->AsString());
		}
		b.bytes = FolderSize(e.path());
		out.push_back(std::move(b));
	}
	std::ranges::sort(out, std::ranges::greater{}, &BackupInfo::id);
	return out;
}

Result<std::string, std::string> MakeBackup(const fs::path &dir, std::string_view name, int keep) {
	std::error_code ec;
	if (!fs::exists(dir / "world", ec))
		return Err(i18n::Msg("server.backup.error.no_world"));
	std::string id = DateId();
	if (const std::string s = Slug(name); !s.empty())
		id += "-" + s;
	const fs::path tmp = dir / "backups" / (id + ".tmp"), dest = dir / "backups" / id;
	fs::create_directories(tmp, ec);
	fs::copy(dir / "world", tmp / "world", fs::copy_options::recursive, ec);
	if (ec) {
		const std::string why = ec.message();
		fs::remove_all(tmp, ec);
		return Err(i18n::Msg("server.backup.error.copy", why));
	}
	dataio::NodePtr o = N::MakeObject();
	o->Set("name", N::MakeString(name));
	o->Set("date", N::MakeString(DateText(false)));
	(void)WriteAll(tmp / "backup.json", dataio::WriteJson(o, 2).CStr());
	fs::rename(tmp, dest, ec);
	if (ec)
		return Err(i18n::Msg("server.backup.error.save", ec.message()));
	const std::vector<BackupInfo> all = ListBackups(dir);
	for (size_t i = size_t(std::max(1, keep)); i < all.size(); ++i)
		(void)DeleteBackup(dir, all[i].id);
	return Ok(id);
}

Result<bool, std::string> RestoreBackup(const fs::path &dir, std::string_view id) {
	std::error_code ec;
	const fs::path from = dir / "backups" / std::string(id) / "world";
	if (!SafeId(id) || !fs::exists(from, ec))
		return Err(i18n::Msg("server.backup.error.not_found"));
	// L'ancien monde est gardé à côté jusqu'à la fin de la copie.
	const fs::path world = dir / "world", old = dir / "world.avant_restauration";
	fs::remove_all(old, ec);
	if (fs::exists(world, ec))
		fs::rename(world, old, ec);
	fs::copy(from, world, fs::copy_options::recursive, ec);
	if (ec) {
		const std::string why = ec.message();
		fs::remove_all(world, ec);
		if (fs::exists(old, ec))
			fs::rename(old, world, ec);
		return Err(i18n::Msg("server.backup.error.restore", why));
	}
	return Ok(true);
}

Result<bool, std::string> DeleteBackup(const fs::path &dir, std::string_view id) {
	std::error_code ec;
	if (!SafeId(id) || !fs::exists(dir / "backups" / std::string(id), ec))
		return Err(i18n::Msg("server.backup.error.not_found"));
	fs::remove_all(dir / "backups" / std::string(id), ec);
	return ec ? Result<bool, std::string>(Err(ec.message())) : Result<bool, std::string>(Ok(true));
}

// ── Serveur en marche ───────────────────────────────────────────────────────
std::optional<RuntimeInfo> RuntimeInfo::Load(const fs::path &dir) {
	auto parsed = dataio::ParseJson(ReadAll(dir / "runtime.json"));
	if (!parsed || !parsed.Value()->IsObject())
		return std::nullopt;
	RuntimeInfo r;
	r.pid = (*parsed.Value())["pid"]->AsInt(0);
	r.port = uint16_t(std::clamp<int64_t>((*parsed.Value())["port"]->AsInt(0), 0, 65535));
	r.token = std::string((*parsed.Value())["token"]->AsString());
	if (r.port == 0 || r.token.empty())
		return std::nullopt;
	return r;
}

bool RuntimeInfo::Save(const fs::path &dir) const {
	dataio::NodePtr o = N::MakeObject();
	o->Set("pid", N::MakeInt(pid));
	o->Set("port", N::MakeInt(port));
	o->Set("token", N::MakeString(token));
	return WriteAll(dir / "runtime.json", dataio::WriteJson(o, 2).CStr(), true);
}

} // namespace voxelia::net
