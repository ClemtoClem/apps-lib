// Journal et avertissements : deux tables de la base du monde, ouvertes aux autres plugins par des services
// (voir include/warden/warden.hpp).
#include <chrono>

#include "warden/warden.hpp"

using namespace voxelia::sdk;

namespace {

constexpr int kKept = 20000; ///< lignes gardées dans le journal

struct Line {
	std::string who, action, detail, when;
	Cell at;
};
struct Journal {
	bool ready = false;
	int64_t next = 1;			   ///< numéro de la prochaine ligne
	std::vector<Line> pending = {}; ///< écrites ensemble : un chantier ne ralentit pas le serveur
};

std::string Now() {
	const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
	return std::format("{:%F %T}", std::chrono::zoned_time{std::chrono::current_zone(), now});
}

void Prepare() {
	Journal &j = State<Journal>();
	if (std::exchange(j.ready, true))
		return;
	(void)sql::Query("CREATE TABLE IF NOT EXISTS warden_log (id INT PRIMARY KEY, who TEXT INDEX, action TEXT, detail TEXT, spot TEXT INDEX, at TEXT)");
	(void)sql::Query("CREATE TABLE IF NOT EXISTS warden_warnings (who TEXT PRIMARY KEY, count INT)");
	j.next = sql::Query("SELECT id FROM warden_log ORDER BY id DESC LIMIT 1")[0].Int("id") + 1;
}

std::string Spot(Cell c) { return std::format("{} {} {}", c.x, c.y, c.z); }

void Flush() {
	Journal &j = State<Journal>();
	if (j.pending.empty())
		return;
	Prepare();
	for (const Line &l : std::exchange(j.pending, {}))
		(void)sql::Query("INSERT INTO warden_log (id, who, action, detail, spot, at) VALUES (?, ?, ?, ?, ?, ?)", j.next++, l.who, l.action, l.detail, Spot(l.at), l.when);
	if (j.next > kKept)
		(void)sql::Query("DELETE FROM warden_log WHERE id < ?", j.next - kKept);
}

Value Log(std::span<const Value> a) {
	if (a.size() >= 6)
		State<Journal>().pending.push_back({a[0].ToString(), a[1].ToString(), a[2].ToString(), Now(), {a[3].AsInt(), a[4].AsInt(), a[5].AsInt()}});
	return {};
}

int Warnings(std::string_view who) {
	Prepare();
	return sql::Query("SELECT count FROM warden_warnings WHERE who = ?", who)[0].Int("count");
}

Value Warn(std::span<const Value> a) {
	if (a.size() < 2)
		return Value(0);
	const std::string who = a[0].ToString(), reason = a[1].ToString();
	const int count = Warnings(who) + 1;
	(void)sql::Query("INSERT OR REPLACE INTO warden_warnings (who, count) VALUES (?, ?)", who, count);
	State<Journal>().pending.push_back({who, "warn", reason, Now(), {}});
	(void)voxel::Emit("player_warned", {{"name", who}, {"reason", reason}, {"count", count}});
	return Value(count);
}

void Init() {
	(void)voxel::Every(2, Flush);
	voxel::Service("warden_lib:log", Log);
	voxel::Service("warden_lib:history", [](std::span<const Value> a) {
		Prepare();
		Flush();
		const std::string who = a.empty() ? std::string() : a[0].ToString();
		const int count = std::clamp(a.size() > 1 ? a[1].AsInt(10) : 10, 1, 100);
		return who.empty() ? sql::Query(std::format("SELECT who, action, detail, at FROM warden_log ORDER BY id DESC LIMIT {}", count))
						   : sql::Query(std::format("SELECT who, action, detail, at FROM warden_log WHERE who = ? ORDER BY id DESC LIMIT {}", count), who);
	});
	voxel::Service("warden_lib:block", [](std::span<const Value> a) {
		if (a.size() < 3)
			return Value();
		Prepare();
		Flush();
		return sql::Query(std::format("SELECT who, action, detail, at FROM warden_log WHERE spot = ? ORDER BY id DESC LIMIT {}", std::clamp(a.size() > 3 ? a[3].AsInt(5) : 5, 1, 100)),
						  Spot({a[0].AsInt(), a[1].AsInt(), a[2].AsInt()}));
	});
	voxel::Service("warden_lib:warn", Warn);
	voxel::Service("warden_lib:warnings", [](std::span<const Value> a) { return Value(a.empty() ? 0 : Warnings(a[0].AsString())); });
	voxel::Service("warden_lib:forgive", [](std::span<const Value> a) {
		Prepare();
		return a.empty() ? Value() : sql::Query("DELETE FROM warden_warnings WHERE who = ?", a[0]);
	});
	voxel::On("world_save", [](const Event &) { Flush(); });
}

} // namespace

VOXELIA_PLUGIN(Init)
