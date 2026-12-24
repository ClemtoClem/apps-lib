// Commandes de développement : scripts, données, mesures.
#include "helpers.hpp"

#include <algorithm>

#include "voxelia/content/content.hpp"

namespace voxelia::commands {

namespace {

std::string Script(Ctx &c) {
	if (c.rest.empty())
		return Usage(c);
	if (!c.game.Scripts())
		return "les scripts sont arrêtés";
	std::string out;
	auto run = [&] { out = c.game.Scripts()->RunSource(c.rest, "commande"); };
	if (!c.game.WithPlayer(c.sender, run))
		run();
	return out;
}

std::string Sql(Ctx &c) {
	auto r = c.game.World().Storage().Db().Execute(c.rest);
	if (!r)
		return r.Error();
	std::string out = std::format("[{}] {} ligne(s){}", r.Value().plan.empty() ? "-" : r.Value().plan, r.Value().rows.size(),
								  r.Value().affected ? std::format(", {} modifiée(s)", r.Value().affected) : "");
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
	return std::format("{} zones chargées, {} entités, {} joueur(s), {:.2f} ms par image\nrégions ouvertes {}, enregistrements {}, {:.1f} Mo utiles, {:.1f} Mo perdus", s.loadedChunks, s.entities,
					   c.game.Players().size(), c.game.LastUpdateMs(), r.regionsOpen, r.records, double(r.liveBytes) / 1048576.0, double(r.deadBytes) / 1048576.0);
}

std::string Events(Ctx &c) {
	auto r = c.game.World().Storage().Db().Execute(std::format("SELECT tick, type, mod, data FROM events ORDER BY tick DESC LIMIT {}", std::clamp(int(c.Number(0, 10)), 1, 200)));
	if (!r)
		return r.Error();
	std::string out = "derniers événements :";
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
	std::string out = std::format("{} entité(s) proches :", found.size());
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
		return std::format("{} = {}", key, storage.GetMeta("data:" + key, "(rien)"));
	if (op == "set") {
		auto parsed = dataio::ParseJson(c.From(2));
		if (!parsed)
			return "valeur JSON attendue";
		storage.SetMeta("data:" + key, dataio::WriteJson(parsed.Value(), -1));
		return std::format("{} enregistré", key);
	}
	if (op == "remove") {
		storage.SetMeta("data:" + key, "");
		return std::format("{} retiré", key);
	}
	return Usage(c);
}

std::string Emit(Ctx &c) {
	if (c.args.empty())
		return Usage(c);
	auto r = c.args.size() > 1 ? dataio::ParseJson(c.From(1)) : dataio::ParseJson("{}");
	if (!r)
		return "données JSON attendues";
	if (!c.game.Scripts())
		return "les scripts sont arrêtés";
	return c.game.Scripts()->RunSource(std::format("voxel.emit(\"{}\", import \"json\".parse(\"{{}}\"))", c.Arg(0)), "commande");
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
	return std::format("{} résultat(s) :{}{}", n, out, n > 60 ? std::format("\n  … {} de plus", n - 60) : "");
}

std::string EntityInfo(Ctx &c) {
	const auto list = c.Entities(c.Arg(0, "@e[r=6]"));
	if (list.empty())
		return "aucune entité";
	std::string out;
	for (size_t i = 0; i < std::min<size_t>(list.size(), 10); ++i) {
		const auto *k = c.game.Ecs().Get<voxel::Kind>(list[i]);
		const auto *t = c.game.Ecs().Get<voxel::Transform>(list[i]);
		const auto *h = c.game.Ecs().Get<voxel::Health>(list[i]);
		out += std::format("{}{}   en {}   vie {:.0f}", out.empty() ? "" : "\n", k ? k->id : "?", t ? Coords(t->position) : "?", h ? h->current : 0.f);
	}
	return out;
}

std::string Dump(Ctx &c) {
	const CommandDef *d = FindCommand(c.Arg(0));
	std::string out = std::format("{} commandes, {} actions", AllCommands().size(), Abilities().size());
	if (d)
		out += std::format("\n{}   catégorie {}   triche {}   serveur {}", d->id, d->category, d->cheat, d->server);
	return out;
}

} // namespace

void AddDeveloper(std::vector<CommandDef> &out) {
	const std::string_view D = "Développement";
	out.insert(out.end(), {
		{"script", "run eval", "/script code", "Lance du code script.", D, kDevelopers, false, false, Script},
		{"sql", "", "/sql requête", "Interroge la base de données du monde.", D, kDevelopers, false, false, Sql},
		{"stats", "", "/stats", "Montre les mesures du monde.", D, kDevelopers, false, false, Stats},
		{"events", "", "/events [nombre]", "Montre les derniers événements du monde.", D, kDevelopers, false, false, Events},
		{"near", "entities", "/near [rayon] [type]", "Compte les créatures et objets proches.", D, kDevelopers, false, false, Near},
		{"entityinfo", "", "/entityinfo [@e[type=…,r=…]]", "Décrit les entités proches.", D, kDevelopers, false, false, EntityInfo},
		{"data", "", "/data get|set|remove clé [json]", "Lit ou change les données des mods.", D, kDevelopers, false, false, Data},
		{"emit", "", "/emit événement", "Déclenche un événement de mod.", D, kDevelopers, false, false, Emit},
		{"find", "search", "/find block|item|entity|recipe|dimension [mot]", "Cherche dans le contenu des mods.", D, kBuilders, false, false, Find},
		{"reload", "hotreload", "/reload", "Recharge les scripts des mods.", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 c.game.RequestReloadScripts();
			 return std::string("scripts rechargés à la prochaine image");
		 }},
		{"tick", "", "/tick pause|reprendre|pas [nombre]", "Met le monde en pause, ou l'avance pas à pas.", D, kDevelopers, false, false,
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
				 return std::format("tick {}   {}", c.game.Tick(), c.game.Paused() ? "en pause" : "en marche");
			 return std::string(c.game.Paused() ? "monde en pause" : "monde en marche");
		 }},
		{"chunks", "", "/chunks [rayon]", "Compte les zones enregistrées autour de toi.", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 const math::IVec3 at = voxel::ChunkOfPosition(c.Position());
			 const int r = std::clamp(int(c.Number(0, 8)), 1, 64);
			 const auto keys = c.game.World().Storage().SavedChunksInBox(at - math::IVec3{r, r, r}, at + math::IVec3{r, r, r});
			 return std::format("{} zone(s) enregistrée(s) à moins de {}", keys.size(), r);
		 }},
		{"checkmods", "", "/checkmods", "Cherche les erreurs des mods.", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 const auto problems = c.game.GetContent().Check();
			 std::string s = std::format("{} problème(s)", problems.size());
			 for (size_t i = 0; i < std::min<size_t>(problems.size(), 30); ++i)
				 s += "\n  " + problems[i];
			 return s;
		 }},
		{"commandinfo", "", "/commandinfo [commande]", "Montre les détails d'une commande.", D, kDevelopers, false, false, Dump},
		{"log", "", "/log message", "Écrit un message dans le journal.", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 c.game.Log(std::format("[{}] {}", c.name, c.rest));
			 return std::string();
		 }},
	});
}

} // namespace voxelia::commands
