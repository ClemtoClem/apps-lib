// Îles : attribution à l'arrivée, équipe, protection, retour quand on tombe, /island.
#include "skyblock.hpp"

namespace skyblock {

namespace {

constexpr std::string_view kData = "skyblock:islands", kPanel = "skyblock";

List Names(const std::vector<std::string> &v) { return voxelia::sdk::ToList(v); }

void GoHome(Entity p, const Island &i) {
	State<Islands>().rescued[entity::PlayerName(p)] = game::Tick() + 60;
	entity::SetVelocity(p, {});
	entity::SetPos(p, HomeOf(i));
}

Island &Claim(Entity p) {
	std::vector<Island> &all = All();
	int index = 0;
	while (std::ranges::contains(all, index, &Island::index))
		++index;
	all.push_back({.index = index, .owner = entity::PlayerName(p)});
	SaveIslands();
	const Value kit = content::Config("skyblock.starter");
	for (const Value &s : kit.Items())
		(void)entity::Give(p, s.Str("item"), s.Int("count", 1));
	return all.back();
}

void Arrive(Entity p) {
	if (!Active())
		return;
	const std::string name = entity::PlayerName(p);
	Island *mine = Of(name);
	if (mine) {
		player::SetSpawn(HomeOf(*mine));
		return;
	}
	mine = &Claim(p);
	player::SetSpawn(HomeOf(*mine));
	GoHome(p, *mine);
	game::Title(p, i18n::Msg("plugin.skyblock.msg.welcome"), i18n::Msg("plugin.skyblock.msg.welcome.detail"), 5);
	game::Say(p, i18n::Msg("plugin.skyblock.msg.help"));
}

/// Un joueur ne change que son île ; un administrateur va partout.
bool Allowed(Entity p, Cell at) {
	if (!Active() || !p || entity::Role(p) == "admin" || entity::Role(p) == "developer")
		return true;
	const std::string name = entity::PlayerName(p);
	if (name.empty()) // pas un joueur
		return true;
	const Island *here = At(at.x, at.z);
	return here && here->Has(name);
}

bool Refuse(const Event &ev) {
	const Entity p = ev.Ent("actor");
	if (Allowed(p, ev.At()))
		return true;
	game::Say(p, i18n::Msg("plugin.skyblock.msg.protected"));
	return false;
}

void Rescue(double) {
	if (!Active())
		return;
	for (const Entity p : entity::Players()) {
		if (entity::Pos(p).y > kGround - 50 || player::Dead())
			continue;
		if (const Island *mine = Of(entity::PlayerName(p)); mine && voxel::Setting("rescue").Truthy()) {
			GoHome(p, *mine);
			game::Sound("teleport", HomeOf(*mine));
			game::Say(p, i18n::Msg("plugin.skyblock.msg.rescued"));
		}
	}
}

void ShowPanels() {
	if (!Active())
		return;
	const Value all = content::Config("skyblock.challenges");
	const auto total = std::ranges::count_if(all.Items(), Offered);
	for (const Entity p : entity::Players()) {
		const Island *mine = Of(entity::PlayerName(p));
		if (!mine)
			continue;
		const auto next = NextTier(*mine);
		game::Board(p, kPanel, i18n::Msg("plugin.skyblock.board.title", mine->owner),
					{{i18n::Msg("plugin.skyblock.board.tier"), i18n::Text(TierOf(*mine).name)},
					 {i18n::Msg("plugin.skyblock.board.mined"), next ? std::format("{}/{}", mine->mined, next->from) : std::to_string(mine->mined)},
					 {i18n::Msg("plugin.skyblock.board.challenges"), std::format("{}/{}", mine->done.size(), total)}});
	}
}

Entity Online(std::string_view name) {
	for (const Entity e : entity::Players())
		if (entity::PlayerName(e) == name)
			return e;
	return {};
}

std::string Command(Entity p, const Args &args) {
	if (!Active())
		return i18n::Msg("plugin.skyblock.msg.other_world");
	const std::string action = args.empty() ? "home" : args[0], who = args.size() > 1 ? args[1] : "", me = entity::PlayerName(p);
	Islands &s = State<Islands>();
	Island *mine = Of(me);
	if (action == "accept") {
		const auto it = s.invites.find(me);
		if (it == s.invites.end())
			return i18n::Msg("plugin.skyblock.msg.no_invite");
		const int index = it->second;
		s.invites.erase(it);
		const auto target = std::ranges::find(All(), index, &Island::index);
		if (target == All().end())
			return i18n::Msg("plugin.skyblock.msg.no_invite");
		if (mine && mine->owner == me && !mine->members.empty())
			return i18n::Msg("plugin.skyblock.msg.has_members");
		if (mine && mine->owner != me)
			std::erase(mine->members, me);
		target->members.push_back(me); // son ancienne île, s'il en avait une, l'attend
		SaveIslands();
		player::SetSpawn(HomeOf(*target));
		GoHome(p, *target);
		if (const Entity owner = Online(target->owner))
			game::Say(owner, i18n::Msg("plugin.skyblock.msg.joined", me));
		return i18n::Msg("plugin.skyblock.msg.now_member", target->owner);
	}
	if (!mine)
		return i18n::Msg("plugin.skyblock.msg.no_island");
	if (action == "home") {
		GoHome(p, *mine);
		return {};
	}
	if (action == "leave") {
		if (mine->owner == me)
			return i18n::Msg("plugin.skyblock.msg.owner_stays");
		std::erase(mine->members, me);
		SaveIslands();
		Arrive(p); // retrouve son île, ou en reçoit une
		if (const Island *own = Of(me))
			GoHome(p, *own);
		return i18n::Msg("plugin.skyblock.msg.left");
	}
	if (action != "invite" && action != "remove")
		return i18n::Msg("plugin.skyblock.command.island.usage");
	if (mine->owner != me)
		return i18n::Msg("plugin.skyblock.msg.owner_only");
	if (action == "remove") {
		if (std::erase(mine->members, who) == 0)
			return i18n::Msg("plugin.skyblock.msg.not_member", who);
		SaveIslands();
		return i18n::Msg("plugin.skyblock.msg.removed", who);
	}
	const Entity guest = Online(who);
	if (!guest || who == me)
		return i18n::Msg("plugin.skyblock.msg.not_online", who);
	s.invites[who] = mine->index;
	game::Say(guest, i18n::Msg("plugin.skyblock.msg.invited", me));
	return i18n::Msg("plugin.skyblock.msg.invite_sent", who);
}

} // namespace

bool Active() { return world::Generator() == "skyblock:archipelago" && world::Dimension() == world::DefaultDimension(); }

std::vector<Island> &All() {
	Islands &s = State<Islands>();
	if (!std::exchange(s.loaded, true)) {
		const Value saved = world::Data(kData);
		for (const Value &v : saved.Items())
			s.all.push_back({v.Int("index"), v.Str("owner"), Strings(v["members"]), v.Int("mined"), Strings(v["done"])});
	}
	return s.all;
}

void SaveIslands() {
	List list;
	for (const Island &i : All())
		list.emplace_back(Map{{"index", i.index}, {"owner", i.owner}, {"members", Names(i.members)}, {"mined", i.mined}, {"done", Names(i.done)}});
	world::SetData(kData, std::move(list));
}

Island *Of(std::string_view player) {
	std::vector<Island> &all = All();
	// Membre d'une équipe : son ancienne île ne compte plus tant qu'il y reste.
	if (const auto it = std::ranges::find_if(all, [&](const Island &i) { return std::ranges::contains(i.members, player); }); it != all.end())
		return &*it;
	const auto it = std::ranges::find(all, player, &Island::owner);
	if (it != all.end())
		return &*it;
	// Partie solo : l'île reste la sienne même s'il a changé de pseudo.
	return server::Dedicated() || all.empty() ? nullptr : &all.front();
}

Island *At(int x, int z) {
	const auto it = std::ranges::find_if(All(), [&](const Island &i) {
		const Cell c = CenterOf(i.index);
		return std::max(std::abs(x - c.x), std::abs(z - c.z)) < kSpacing / 2;
	});
	return it == All().end() ? nullptr : &*it;
}

void RegisterIslands() {
	voxel::On("player_join", [](const Event &ev) { Arrive(ev.Ent("player")); });
	voxel::On("block_place", Refuse);
	voxel::On("block_break", Refuse);
	voxel::On("block_use", Refuse);
	voxel::On("entity_damage", [](const Event &ev) { // le retour au bercail ne casse pas les jambes
		if (ev.Str("cause") != "fall")
			return true;
		const auto &rescued = State<Islands>().rescued;
		const auto it = rescued.find(entity::PlayerName(ev.Ent("entity")));
		return it == rescued.end() || it->second < game::Tick();
	});
	voxel::System("skyblock", Rescue, {.perPlayer = true});
	(void)voxel::Every(0.5, ShowPanels);
	voxel::Command("island", i18n::Msg("plugin.skyblock.command.island.usage"), i18n::Msg("plugin.skyblock.command.island.description"), {}, Command);
}

} // namespace skyblock
