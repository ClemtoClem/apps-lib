// Commandes de développement : données, évènements, mesures.
#include "helpers.hpp"

#include <algorithm>

#include "voxelia/content/content.hpp"

namespace voxelia::commands {

namespace {

std::string Sql(Ctx &c) {
	auto r = c.game.World().Storage().Db().Execute(c.rest);
	if (!r)
		return r.Error();
	std::string out = std::format("[{}] {}{}", r.Value().plan.empty() ? "-" : r.Value().plan, i18n::Msg("command.sql.rows", r.Value().rows.size()),
								  r.Value().affected ? ", " + i18n::Msg("command.sql.affected", r.Value().affected) : "");
	for (size_t i = 0; i < r.Value().rows.size() && i < 20; ++i) {
		out += "\n  ";
		for (size_t k = 0; k < r.Value().rows[i].size(); ++k)
			out += std::format("{}={}  ", r.Value().columns[k], r.Value().rows[i][k].ToString());
	}
	return out;
}

std::string Stats(Ctx &c) {
	const auto s = c.game.World().Stats();
	const auto r = c.game.World().Storage().Regions().GetStats();
	return i18n::Msg("command.stats.world", s.loadedChunks, s.entities, i18n::Msg("command.stats.players", c.game.Players().size()), c.game.LastUpdateMs()) + "\n" +
		   i18n::Msg("command.stats.storage", r.regionsOpen, r.records, double(r.liveBytes) / 1048576.0, double(r.deadBytes) / 1048576.0);
}

std::string Events(Ctx &c) {
	auto r = c.game.World().Storage().Db().Execute(std::format("SELECT tick, type, plugin, data FROM events ORDER BY tick DESC LIMIT {}", std::clamp(int(c.Number(0, 10)), 1, 200)));
	if (!r)
		return r.Error();
	std::string out = i18n::Msg("command.events.header");
	for (const auto &row : r.Value().rows)
		out += std::format("\n  #{} {} [{}] {}", row[0].AsInt(), row[1].AsText(), row[2].AsText(), row[3].AsText());
	return out;
}

std::string Near(Ctx &c) {
	std::vector<ecs::Entity> found;
	c.game.World().QueryEntities(c.Position(), std::clamp(float(c.Number(0, 32)), 1.f, 512.f), found, c.Arg(1));
	std::map<std::string, int> kinds;
	for (const ecs::Entity e : found)
		if (const auto *k = c.game.Ecs().Get<voxel::Kind>(e))
			++kinds[k->id];
	std::string out = i18n::Msg("command.near.header", found.size());
	for (const auto &[kind, n] : kinds)
		out += std::format("\n  {:>4}   {}", n, kind);
	return out;
}

std::string Data(Ctx &c) {
	const std::string op = c.Arg(0), key = c.Arg(1);
	if (key.empty())
		return Usage(c);
	auto &storage = c.game.World().Storage();
	if (op == "get")
		return std::format("{} = {}", key, storage.GetMeta("data:" + key, i18n::Msg("command.data.empty")));
	if (op == "set") {
		auto parsed = dataio::ParseJson(c.From(2));
		if (!parsed)
			return i18n::Msg("command.data.json_expected");
		storage.SetMeta("data:" + key, dataio::WriteJson(parsed.Value(), -1));
		return i18n::Msg("command.data.saved", key);
	}
	if (op == "remove") {
		storage.SetMeta("data:" + key, "");
		return i18n::Msg("command.data.removed", key);
	}
	return Usage(c);
}

std::string Emit(Ctx &c) {
	if (c.args.empty())
		return Usage(c);
	const size_t space = c.rest.find(' '); // texte brut : les guillemets du JSON sont gardés
	auto r = dataio::ParseJson(space == std::string::npos ? std::string("{}") : c.rest.substr(space + 1));
	if (!r)
		return i18n::Msg("command.emit.json_expected");
	if (!c.game.PluginsHost())
		return i18n::Msg("command.plugins_stopped");
	Value payload = ValueFromJson(r.Value());
	if (Map *m = payload.AsMap(); m && c.sender) // auteur de l'évènement, sauf s'il est donné
		for (const char *key : {"player", "actor"})
			m->try_emplace(key, double(c.sender.Bits()));
	const auto emit = [&] { c.game.Emit(c.Arg(0), payload); };
	if (!c.game.WithPlayer(c.sender, emit))
		emit();
	return i18n::Msg("command.emit.done", c.Arg(0));
}

std::string Find(Ctx &c) {
	const std::string cat = c.Arg(0), word = c.Arg(1);
	if (cat.empty())
		return Usage(c);
	std::string out;
	size_t n = 0;
	for (const auto &[key, def] : c.game.GetContent().contentDefs) {
		if (!key.starts_with(cat + ":") || (!word.empty() && key.find(word) == std::string::npos))
			continue;
		if (++n <= 60)
			out += "\n  " + key.substr(cat.size() + 1);
	}
	return i18n::Msg("command.find.header", n) + out + (n > 60 ? "\n  " + i18n::Msg("command.find.more", n - 60) : "");
}

std::string EntityInfo(Ctx &c) {
	const auto list = c.Entities(c.Arg(0, "@e[r=6]"));
	if (list.empty())
		return i18n::Msg("command.entityinfo.none");
	std::string out;
	for (size_t i = 0; i < std::min<size_t>(list.size(), 10); ++i) {
		const auto *k = c.game.Ecs().Get<voxel::Kind>(list[i]);
		const auto *t = c.game.Ecs().Get<voxel::Transform>(list[i]);
		const auto *h = c.game.Ecs().Get<voxel::Health>(list[i]);
		out += (out.empty() ? "" : "\n") + i18n::Msg("command.entityinfo.entry", k ? k->id : "?", t ? Coords(t->position) : "?", h ? h->current : 0.f);
	}
	return out;
}

std::string Dump(Ctx &c) {
	const CommandDef *d = FindCommand(c.Arg(0));
	std::string out = i18n::Msg("command.commandinfo.count", AllCommands().size(), Abilities().size());
	if (d)
		out += "\n" + i18n::Msg("command.commandinfo.details", d->id, CommandCategoryLabel(d->category), i18n::Msg(d->cheat ? "ui.yes" : "ui.no"), i18n::Msg(d->server ? "ui.yes" : "ui.no"));
	return out;
}

} // namespace

void AddDeveloper(std::vector<CommandDef> &out) {
	const std::string_view D = "development";
	out.insert(out.end(), {
		{"sql", "", D, kDevelopers, false, false, Sql},
		{"stats", "", D, kDevelopers, false, false, Stats},
		{"events", "", D, kDevelopers, false, false, Events},
		{"near", "entities", D, kDevelopers, false, false, Near},
		{"entityinfo", "", D, kDevelopers, false, false, EntityInfo},
		{"data", "", D, kDevelopers, false, false, Data},
		{"emit", "", D, kDevelopers, false, false, Emit},
		{"find", "search", D, kBuilders, false, false, Find},
		{"reload", "hotreload", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 c.game.RequestReloadPlugins();
			 return i18n::Msg("command.reload.done");
		 }},
		{"tick", "", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 const std::string op = c.Arg(0);
			 if (op == "pause" || op == "freeze")
				 c.game.SetPaused(true);
			 else if (op == "reprendre" || op == "unfreeze" || op == "resume")
				 c.game.SetPaused(false);
			 else if (op == "pas" || op == "step") {
				 c.game.SetPaused(true);
				 c.game.Step(std::clamp(int(c.Number(1, 1)), 1, 1200));
			 } else
				 return i18n::Msg(c.game.Paused() ? "command.tick.status_paused" : "command.tick.status_running", c.game.Tick());
			 return i18n::Msg(c.game.Paused() ? "command.tick.paused" : "command.tick.running");
		 }},
		{"chunks", "", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 const math::IVec3 at = voxel::ChunkOfPosition(c.Position());
			 const int r = std::clamp(int(c.Number(0, 8)), 1, 64);
			 const auto keys = c.game.World().Storage().SavedChunksInBox(at - math::IVec3{r, r, r}, at + math::IVec3{r, r, r});
			 return i18n::Msg("command.chunks.saved", keys.size(), r);
		 }},
		{"checkplugins", "", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 const auto problems = c.game.GetContent().Check();
			 std::string s = i18n::Msg("command.checkplugins.count", problems.size());
			 for (size_t i = 0; i < std::min<size_t>(problems.size(), 30); ++i)
				 s += "\n  " + problems[i];
			 return s;
		 }},
		{"commandinfo", "", D, kDevelopers, false, false, Dump},
		{"log", "", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 c.game.Log(std::format("[{}] {}", c.name, c.rest));
			 return std::string();
		 }},
	});
}

} // namespace voxelia::commands
