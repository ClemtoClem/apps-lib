// Outils communs : records enregistrés dans la base du monde, partagés par les services
// « toolkit:submit », « toolkit:top » et « toolkit:best » (voir include/toolkit/toolkit.hpp).
#include "toolkit/toolkit.hpp"

using namespace voxelia::sdk;

namespace {

/// La table est créée à la première utilisation : un monde sans record n'en porte pas la trace.
void Prepare() {
	(void)sql::Query("CREATE TABLE IF NOT EXISTS toolkit_records (id TEXT PRIMARY KEY, board TEXT INDEX, name TEXT, value REAL, ascending INT)");
}

std::string RowId(std::string_view board, std::string_view name) { return std::format("{}|{}", board, name); }

Value Best(std::string_view board, std::string_view name) {
	Prepare();
	const Value rows = sql::Query("SELECT value FROM toolkit_records WHERE id = ?", RowId(board, name));
	return rows.Items().empty() ? Value() : rows.Items()[0]["value"];
}

/// (tableau, nom, valeur, croissant) → vrai si le résultat est meilleur que le précédent de ce nom.
Value Submit(std::span<const Value> a) {
	if (a.size() < 4 || a[0].AsString().empty() || a[1].AsString().empty() || !a[2].IsNumber())
		return Value(false);
	const bool ascending = a[3].Truthy();
	const double value = a[2].AsNumber();
	if (const Value before = Best(a[0].AsString(), a[1].AsString()); before.IsNumber() && (ascending ? value >= before.AsNumber() : value <= before.AsNumber()))
		return Value(false);
	(void)sql::Query("INSERT OR REPLACE INTO toolkit_records (id, board, name, value, ascending) VALUES (?, ?, ?, ?, ?)", RowId(a[0].AsString(), a[1].AsString()), a[0], a[1], value, ascending ? 1 : 0);
	return Value(true);
}

Value Top(std::string_view board, int count) {
	Prepare();
	const Value sample = sql::Query("SELECT ascending FROM toolkit_records WHERE board = ? LIMIT 1", board);
	const bool ascending = sample[0]["ascending"].AsInt() != 0;
	return sql::Query(std::format("SELECT name, value, ascending FROM toolkit_records WHERE board = ? ORDER BY value {} LIMIT {}", ascending ? "ASC" : "DESC", std::clamp(count, 1, 100)), board);
}

std::string ShowRecords(Entity, const Args &args) {
	Prepare();
	if (args.empty()) {
		const Value rows = sql::Query("SELECT board FROM toolkit_records ORDER BY board");
		std::vector<std::string> boards;
		for (const Value &r : rows.Items())
			if (std::string board = r.Str("board"); boards.empty() || boards.back() != board)
				boards.push_back(std::move(board));
		return boards.empty() ? i18n::Msg("plugin.toolkit.msg.none") : i18n::Msg("plugin.toolkit.msg.boards", Join(boards, ", "));
	}
	const Value rows = Top(args[0], 10);
	if (rows.Items().empty())
		return i18n::Msg("plugin.toolkit.msg.unknown", args[0]);
	std::string out = args[0];
	for (int rank = 1; const Value &r : rows.Items())
		out += std::format("\n{}. {} : {}", rank++, r.Str("name"), r.Int("ascending") ? toolkit::Time(r.Num("value")) : NumberToString(r.Num("value")));
	return out;
}

void Init() {
	voxel::Service("toolkit:submit", Submit);
	voxel::Service("toolkit:top", [](std::span<const Value> a) { return a.empty() ? Value() : Top(a[0].AsString(), a.size() > 1 ? a[1].AsInt(5) : 5); });
	voxel::Service("toolkit:best", [](std::span<const Value> a) { return a.size() < 2 ? Value() : Best(a[0].AsString(), a[1].AsString()); });
	voxel::Command("records", i18n::Msg("plugin.toolkit.command.records.usage"), i18n::Msg("plugin.toolkit.command.records.description"), {}, ShowRecords);
}

} // namespace

VOXELIA_PLUGIN(Init)
