// Commandes sur le monde : blocs, formes, créatures, règles.
#include "helpers.hpp"

#include <cmath>

namespace voxelia::commands {

namespace {

constexpr int64_t kMaxBlocks = 262'144; // une construction à la fois
constexpr size_t kMaxUndo = 10;

/// Pose des blocs en retenant les anciens (/undo).
class Edit {
public:
	explicit Edit(Ctx &c) : m_ctx(c) {}
	~Edit() {
		if (m_changes.empty())
			return;
		auto &stack = m_ctx.game.CommandMemory().undo[m_ctx.sender.Bits()];
		stack.push_back(std::move(m_changes));
		while (stack.size() > kMaxUndo)
			stack.pop_front();
	}
	void Set(const math::IVec3 &p, voxel::BlockId id, uint8_t orient = 0) {
		voxel::World &w = m_ctx.game.World();
		if (!w.IsLoaded(p.x, p.y, p.z)) {
			++missing;
			return;
		}
		const voxel::BlockId old = w.GetBlock(p.x, p.y, p.z);
		const uint8_t oldOrient = w.GetOrient(p.x, p.y, p.z);
		if (old == id && oldOrient == orient)
			return;
		m_changes.push_back({p, old, oldOrient});
		if (w.SetBlock(p.x, p.y, p.z, id, orient))
			++count;
	}
	[[nodiscard]] std::string Report() const {
		return missing ? i18n::Msg("command.edit.report_partial", count, missing) : i18n::Msg("command.edit.report", count);
	}
	size_t count = 0, missing = 0;

private:
	Ctx &m_ctx;
	std::vector<Memory::Change> m_changes;
};

bool Box(Ctx &c, size_t i, math::IVec3 &lo, math::IVec3 &hi, std::string &error) {
	math::IVec3 a, b;
	if (!c.Cell(i, a) || !c.Cell(i + 3, b)) {
		error = Usage(c);
		return false;
	}
	lo = {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
	hi = {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
	const int64_t n = int64_t(hi.x - lo.x + 1) * (hi.y - lo.y + 1) * (hi.z - lo.z + 1);
	if (n > kMaxBlocks) {
		error = i18n::Msg("command.edit.too_large", n, kMaxBlocks);
		return false;
	}
	return true;
}

template <typename Fn> void Each(const math::IVec3 &lo, const math::IVec3 &hi, Fn &&fn) {
	for (int y = lo.y; y <= hi.y; ++y)
		for (int z = lo.z; z <= hi.z; ++z)
			for (int x = lo.x; x <= hi.x; ++x)
				fn(math::IVec3{x, y, z});
}

std::string SetBlock(Ctx &c) {
	math::IVec3 p;
	bool ok = false;
	if (c.args.size() < 4 || !c.Cell(0, p))
		return Usage(c);
	const voxel::BlockId id = BlockNamed(c.game, c.Arg(3), ok);
	if (!ok)
		return i18n::Msg("command.common.unknown_block", c.Arg(3));
	Edit e(c);
	e.Set(p, id, uint8_t(std::clamp(int(c.Number(4, 0)), 0, 23)));
	return e.Report();
}

// fill, walls, hollow, outline : une boîte remplie de façons différentes.
std::string Fill(Ctx &c) {
	math::IVec3 lo, hi;
	std::string error;
	if (c.args.size() < 7 || !Box(c, 0, lo, hi, error))
		return error.empty() ? Usage(c) : error;
	bool ok = false;
	const voxel::BlockId id = BlockNamed(c.game, c.Arg(6), ok);
	if (!ok)
		return i18n::Msg("command.common.unknown_block", c.Arg(6));
	const std::string mode = c.label == "fill" ? c.Arg(7, "replace") : c.label;
	const voxel::BlockId only = mode == "replace" && !c.Arg(8).empty() ? BlockNamed(c.game, c.Arg(8), ok) : voxel::kAir;
	const bool filter = mode == "replace" && !c.Arg(8).empty();
	Edit e(c);
	Each(lo, hi, [&](const math::IVec3 &p) {
		const bool side = p.x == lo.x || p.x == hi.x || p.z == lo.z || p.z == hi.z, cap = p.y == lo.y || p.y == hi.y;
		if (mode == "walls" && !side)
			return;
		if (mode == "outline" && !side && !cap)
			return;
		if (mode == "keep" && c.game.World().GetBlock(p.x, p.y, p.z) != voxel::kAir)
			return;
		if (filter && c.game.World().GetBlock(p.x, p.y, p.z) != only)
			return;
		e.Set(p, mode == "hollow" && !side && !cap ? voxel::kAir : id);
	});
	return e.Report();
}

std::string Replace(Ctx &c) {
	const int r = std::clamp(int(c.Number(2, 10)), 1, 32);
	bool ok = false, ok2 = false;
	const voxel::BlockId from = BlockNamed(c.game, c.Arg(0), ok), to = BlockNamed(c.game, c.Arg(1), ok2);
	if (c.args.size() < 2)
		return Usage(c);
	if (!ok || !ok2)
		return i18n::Msg("command.common.unknown_block", ok ? c.Arg(1) : c.Arg(0));
	const math::IVec3 at = math::FloorToInt(c.Position());
	Edit e(c);
	Each(at - math::IVec3{r, r, r}, at + math::IVec3{r, r, r}, [&](const math::IVec3 &p) {
		if (c.game.World().GetBlock(p.x, p.y, p.z) == from)
			e.Set(p, to, c.game.World().GetOrient(p.x, p.y, p.z));
	});
	return e.Report();
}

std::string Clone(Ctx &c) {
	math::IVec3 lo, hi, to;
	std::string error;
	if (c.args.size() < 9 || !Box(c, 0, lo, hi, error) || !c.Cell(6, to))
		return error.empty() ? Usage(c) : error;
	std::vector<Memory::Change> copy;
	Each(lo, hi, [&](const math::IVec3 &p) { copy.push_back({to + (p - lo), c.game.World().GetBlock(p.x, p.y, p.z), c.game.World().GetOrient(p.x, p.y, p.z)}); });
	Edit e(c);
	for (const auto &x : copy)
		e.Set(x.cell, x.id, x.orient);
	return e.Report();
}

// sphere, hsphere, cylinder, pyramid : formes autour du joueur.
std::string Shape(Ctx &c) {
	bool ok = false;
	const voxel::BlockId id = BlockNamed(c.game, c.Arg(0), ok);
	if (!ok || c.args.empty())
		return c.args.empty() ? Usage(c) : i18n::Msg("command.common.unknown_block", c.Arg(0));
	const int r = std::clamp(int(c.Number(1, 5)), 1, 32), h = std::clamp(int(c.Number(2, 5)), 1, 64);
	const bool hollow = c.label == "hsphere" || c.Arg(c.args.size() - 1) == "hollow";
	const math::IVec3 at = math::FloorToInt(c.Position());
	Edit e(c);
	const float rr = (float(r) + 0.5f) * (float(r) + 0.5f), inner = (float(r) - 0.5f) * (float(r) - 0.5f);
	if (c.label == "pyramid") {
		for (int y = 0; y < r; ++y)
			Each(at + math::IVec3{y - r, y, y - r}, at + math::IVec3{r - y, y, r - y}, [&](const math::IVec3 &p) { e.Set(p, id); });
		return e.Report();
	}
	const bool tube = c.label == "cylinder" || c.label == "cyl";
	Each(at - math::IVec3{r, tube ? 0 : r, r}, at + math::IVec3{r, tube ? h - 1 : r, r}, [&](const math::IVec3 &p) {
		const math::FVector3 d = (p - at).ToFloat();
		const float len = d.x * d.x + d.z * d.z + (tube ? 0.f : d.y * d.y);
		if (len <= rr && (!hollow || len >= inner))
			e.Set(p, id);
	});
	return e.Report();
}

std::string Undo(Ctx &c) {
	auto &stack = c.game.CommandMemory().undo[c.sender.Bits()];
	const int n = std::clamp(int(c.Number(0, 1)), 1, int(kMaxUndo));
	size_t blocks = 0;
	for (int i = 0; i < n && !stack.empty(); ++i) {
		for (auto it = stack.back().rbegin(); it != stack.back().rend(); ++it)
			blocks += c.game.World().SetBlock(it->cell.x, it->cell.y, it->cell.z, it->id, it->orient);
		stack.pop_back();
	}
	return blocks ? i18n::Msg("command.undo.done", blocks) : i18n::Msg("command.undo.none");
}

// drain, extinguish, snow… : remplace certains blocs autour du joueur.
std::string Around(Ctx &c, int radius, auto &&pick) {
	const int r = std::clamp(int(c.Number(0, radius)), 1, 48);
	const math::IVec3 at = math::FloorToInt(c.Position());
	Edit e(c);
	Each(at - math::IVec3{r, std::min(r, 24), r}, at + math::IVec3{r, std::min(r, 24), r}, [&](const math::IVec3 &p) {
		const voxel::BlockId id = c.game.World().GetBlock(p.x, p.y, p.z);
		if (id != voxel::kAir && pick(c.game.GetContent().blocks.Get(id)))
			e.Set(p, voxel::kAir);
	});
	return e.Report();
}

std::string Summon(Ctx &c) {
	if (c.args.empty())
		return Usage(c);
	const std::string kind = voxel::BlockRegistry::Qualify(c.Arg(0), "core");
	if (!c.game.GetContent().contentDefs.contains("entity:" + kind))
		return i18n::Msg("command.summon.unknown", c.Arg(0));
	math::FVector3 at;
	if (c.args.size() >= 4 && c.Coordinates(1, at)) {
		c.game.SpawnCreature(kind, at);
		return i18n::Msg("command.summon.at", kind, Coords(at));
	}
	const size_t n = size_t(std::clamp(c.Number(1, 1), 1.0, c.role >= Role::Developer ? 100'000.0 : 50.0));
	size_t made = 0;
	if (c.Console())
		return i18n::Msg("command.summon.console");
	c.game.WithPlayer(c.sender, [&] { made = c.game.SpawnCrowd(kind, n, std::min(6.f + std::sqrt(float(n)), 200.f)); });
	return i18n::Msg("command.summon.crowd", made, kind);
}

std::string KillAll(Ctx &c) {
	const std::string what = c.Arg(0, "#hostile");
	size_t n = 0;
	for (const ecs::Entity e : c.Entities(what.starts_with("@e") ? what : what == "all" || what == "tout" ? "creature" : what)) {
		c.game.World().DespawnEntity(e);
		++n;
	}
	return i18n::Msg("command.killall.done", n);
}

std::string Difficulty(Ctx &c) {
	static constexpr std::string_view kNames[] = {"peaceful", "normal", "hard"}, kFr[] = {"paisible", "normale", "difficile"};
	static constexpr std::string_view kTexts[] = {"command.difficulty.peaceful", "command.difficulty.normal", "command.difficulty.hard"};
	WorldSettings w = c.game.WorldInfo();
	if (!c.args.empty()) {
		for (int i = 0; i < 3; ++i)
			if (c.Arg(0) == kNames[i] || c.Arg(0) == kFr[i] || c.Arg(0) == std::to_string(i))
				w.difficulty = i;
		c.game.ApplyWorldSettings(w);
		if (c.game.Control())
			(void)c.game.Control()->Run(ServerControl::Op::SetProperty, {"difficulty", std::to_string(w.difficulty)}, c.name);
	}
	return i18n::Msg("command.difficulty.reply", i18n::Msg(kTexts[std::clamp(w.difficulty, 0, 2)]));
}

/// Texte d'une règle (« name », « description »…), traduit par le lecteur.
std::string RuleText(const Feature &f, const std::string &field, const std::string &text) {
	std::string id = f.id;
	std::ranges::replace(id, ':', '.');
	return ModText("feature." + id + "." + field, text);
}

std::string GameRule(Ctx &c) {
	FeatureRegistry &reg = c.game.Features();
	if (c.args.empty()) {
		std::string s = i18n::Msg("command.gamerule.header");
		for (const Feature &f : reg.All())
			if (!f.hidden)
				s += std::format("\n  {}   {}   {}", f.id, i18n::Msg(f.enabled ? "command.gamerule.on" : "command.gamerule.off"), RuleText(f, "name", f.name));
		return s;
	}
	Feature *f = reg.Find(c.Arg(0));
	if (!f)
		return i18n::Msg("command.gamerule.unknown", c.Arg(0));
	const std::string id = f->id;
	for (size_t i = 1; i < c.args.size(); ++i) {
		const std::string &a = c.args[i];
		const script::Value sid(id);
		if (a == "on" || a == "off" || a == "true" || a == "false") {
			const bool on = a == "on" || a == "true";
			reg.SetEnabled(id, on);
			c.game.Emit("feature_changed", script::Value(script::Map{{"id", sid}, {"enabled", script::Value(on)}, {"active", script::Value(reg.Enabled(id))}}));
		} else if (a == "reset") {
			reg.Reset(id);
			c.game.Emit("feature_changed", script::Value(script::Map{{"id", sid}, {"reset", script::Value(true)}}));
		} else if (const size_t eq = a.find('='); eq != std::string::npos) {
			auto r = reg.SetParam(id, a.substr(0, eq), dataio::Node::MakeString(a.substr(eq + 1)));
			if (!r)
				return r.Error();
			c.game.Emit("feature_changed", script::Value(script::Map{{"id", sid}, {"key", script::Value(a.substr(0, eq))}}));
		} else {
			return Usage(c);
		}
	}
	f = reg.Find(id);
	std::string s = std::format("{}   {}   {}\n      {}", id,
								i18n::Msg(!f->enabled ? "command.gamerule.off" : reg.Enabled(id) ? "command.gamerule.on" : "command.gamerule.blocked"), RuleText(*f, "name", f->name),
								RuleText(*f, "description", f->description));
	for (const FeatureParam &p : f->params)
		s += std::format("\n      {} = {}   {}", p.key, dataio::WriteJson(p.value, -1), RuleText(*f, "param." + p.key + ".label", p.label));
	return s;
}

std::string LocateBiome(Ctx &c) {
	if (c.args.empty())
		return Usage(c);
	const std::string want = voxel::BlockRegistry::Qualify(c.Arg(0), "core");
	const math::FVector3 at = c.Position();
	for (int r = 0; r <= 6400; r += 64)
		for (int i = 0; i < std::max(1, r / 16); ++i) {
			const float a = float(i) * math::TAU / float(std::max(1, r / 16));
			const int x = int(at.x + std::cos(a) * float(r)), z = int(at.z + std::sin(a) * float(r));
			if (c.game.BiomeAt(x, z) == want)
				return i18n::Msg("command.locate.found", want, x, z, r);
		}
	return i18n::Msg("command.locate.none", want, 6400);
}

std::string BlockInfo(Ctx &c) {
	std::string s = i18n::Msg("command.common.no_target_block");
	c.game.WithPlayer(c.sender, [&] {
		if (const auto hit = c.game.World().Raycast(c.game.PlayerEye(), c.game.Camera().Forward(), 64.f)) {
			const voxel::BlockDef &d = c.game.GetContent().blocks.Get(hit->id);
			s = i18n::Msg("command.blockinfo.reply", c.game.GetContent().ItemMessage(ItemId(hit->id)), d.name, hit->block.x, hit->block.y, hit->block.z,
							c.game.World().GetOrient(hit->block.x, hit->block.y, hit->block.z), d.hardness, int(d.light));
		}
	});
	return s;
}

std::string PlaceStructure(Ctx &c) {
	if (c.args.empty())
		return Usage(c);
	const voxel::Structure *st = c.game.GetContent().mods.FindStructure(voxel::BlockRegistry::Qualify(c.Arg(0), "core"));
	if (!st)
		return i18n::Msg("command.structure.unknown", c.Arg(0));
	math::IVec3 at = math::FloorToInt(c.Position());
	if (c.args.size() >= 4) {
		if (!c.Cell(1, at))
			return Usage(c);
	} else {
		at.y = c.game.World().SurfaceHeight(at.x, at.z) + 1;
	}
	return i18n::Msg("command.structure.placed", c.Arg(0), c.game.World().PlaceStructure(*st, at.x, at.y, at.z));
}

} // namespace

void AddWorld(std::vector<CommandDef> &out) {
	const std::string_view W = "world", B = "construction";
	out.insert(out.end(), {
		{"setblock", "", B, kBuilders, true, false, SetBlock},
		{"fill", "walls hollow outline", B, kBuilders, true, false, Fill},
		{"replace", "replacenear", B, kBuilders, true, false, Replace},
		{"clone", "copyarea", B, kBuilders, true, false, Clone},
		{"sphere", "hsphere cylinder cyl pyramid", B, kBuilders, true, false, Shape},
		{"undo", "annuler", B, kBuilders, false, false, Undo},
		{"drain", "", B, kBuilders, true, false,
		 [](Ctx &c) { return Around(c, 10, [](const voxel::BlockDef &d) { return d.IsLiquid(); }); }},
		{"extinguish", "ext", B, kPlayers, false, false,
		 [](Ctx &c) { return Around(c, 16, [](const voxel::BlockDef &d) { return d.name == "core:fire"; }); }},
		{"clearplants", "debroussailler", B, kBuilders, true, false,
		 [](Ctx &c) { return Around(c, 12, [](const voxel::BlockDef &d) { return d.cross; }); }},
		{"count", "", B, kBuilders, false, false,
		 [](Ctx &c) {
			 bool ok = false;
			 const voxel::BlockId id = BlockNamed(c.game, c.Arg(0), ok);
			 if (!ok || c.args.empty())
				 return Usage(c);
			 const int r = std::clamp(int(c.Number(1, 16)), 1, 48);
			 const math::IVec3 at = math::FloorToInt(c.Position());
			 size_t n = 0;
			 Each(at - math::IVec3{r, r, r}, at + math::IVec3{r, r, r}, [&](const math::IVec3 &p) { n += c.game.World().GetBlock(p.x, p.y, p.z) == id; });
			 return i18n::Msg("command.count.result", n);
		 }},
		{"blockinfo", "bi", B, kEveryone, false, false, BlockInfo},
		{"structure", "place", B, kBuilders, true, false, PlaceStructure},
		{"structures", "", B, kBuilders, false, false,
		 [](Ctx &c) {
			 std::string s = i18n::Msg("command.structures.header");
			 for (const auto &st : c.game.GetContent().mods.Structures())
				 s += " " + st.id;
			 return s;
		 }},
		{"summon", "spawnmob mob", W, kBuilders, true, false, Summon},
		{"killall", "butcher", W, kBuilders, true, false, KillAll},
		{"explode", "tnt", W, kDevelopers, true, false,
		 [](Ctx &c) {
			 std::string s = i18n::Msg("command.common.no_target_block");
			 c.game.WithPlayer(c.sender, [&] {
				 if (const auto hit = c.game.World().Raycast(c.game.PlayerEye(), c.game.Camera().Forward(), 64.f)) {
					 const float p = std::clamp(float(c.Number(0, 4)), 0.5f, 12.f);
					 (void)c.game.World().Explode(hit->block.ToFloat() + math::FVector3(0.5f), p, p * 2.f);
					 s = i18n::Msg("command.explode.done");
				 }
			 });
			 return s;
		 }},
		{"day", "", W, kBuilders, true, false,
		 [](Ctx &c) {
			 c.game.SetTimeOfDay(0.3f);
			 return i18n::Msg("command.day.done");
		 }},
		{"night", "", W, kBuilders, true, false,
		 [](Ctx &c) {
			 c.game.SetTimeOfDay(0.85f);
			 return i18n::Msg("command.night.done");
		 }},
		{"difficulty", "difficulte", W, kAdmins, false, false, Difficulty},
		{"gamerule", "rule regle feature", W, kAdmins, false, false, GameRule},
		{"daycycle", "", W, kAdmins, true, false,
		 [](Ctx &c) {
			 WorldSettings w = c.game.WorldInfo();
			 w.dayCycle = c.Arg(0).empty() ? !w.dayCycle : c.Arg(0) == "on";
			 c.game.ApplyWorldSettings(w);
			 return i18n::Msg(w.dayCycle ? "command.daycycle.running" : "command.daycycle.frozen");
		 }},
		{"setworldspawn", "", W, kAdmins, false, false,
		 [](Ctx &c) {
			 math::FVector3 at = c.Position();
			 if (c.args.size() >= 3 && !c.Coordinates(0, at))
				 return Usage(c);
			 c.game.SetWorldSpawn(at);
			 return i18n::Msg("command.setworldspawn.done", Coords(at));
		 }},
		{"biome", "", W, kEveryone, false, false,
		 [](Ctx &c) {
			 const math::FVector3 p = c.Position();
			 return c.game.BiomeAt(math::FastFloor(p.x), math::FastFloor(p.z));
		 }},
		{"locate", "", W, kBuilders, true, false, LocateBiome},
		{"playsound", "son", W, kBuilders, false, false,
		 [](Ctx &c) {
			 if (c.args.empty())
				 return Usage(c);
			 c.game.PlaySound(voxel::BlockRegistry::Qualify(c.Arg(0), "core"), c.Position(), std::clamp(float(c.Number(1, 1)), 0.f, 2.f));
			 return i18n::Msg("command.playsound.done");
		 }},
		{"particle", "", W, kBuilders, false, false,
		 [](Ctx &c) {
			 bool ok = false;
			 const voxel::BlockId id = BlockNamed(c.game, c.Arg(0), ok);
			 if (!ok || c.args.empty())
				 return Usage(c);
			 c.game.BlockParticles(math::FloorToInt(c.Position()), id, std::clamp(int(c.Number(1, 40)), 1, 400), 2.f, 0.11f, 1.f);
			 return std::string();
		 }},
	});
}

} // namespace voxelia::commands
