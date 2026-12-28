// Cœur de l'île : un bloc au milieu de l'herbe qui revient sitôt miné. Plus on en tire, plus il est généreux.
//
//   "heart": [{"from": 0, "name": clé i18n, "blocks": {"vanilla:dirt": 4, …}, "extras": [{"item": …, "count": 1, "chance": 0.1}]}]
#include "skyblock.hpp"

namespace skyblock {

namespace {

Value Tiers() { return content::Config("skyblock.heart"); }

Tier Read(const Value &v, size_t index) { return {v.Int("from"), v.Str("name"), index}; }

/// Bloc tiré au sort dans le palier, selon les poids.
std::string Draw(const Value &tier) {
	double total = 0;
	const Map &blocks = tier["blocks"].Entries();
	for (const auto &[block, weight] : blocks)
		total += weight.AsNumber();
	double at = Random() * total;
	for (const auto &[block, weight] : blocks)
		if ((at -= weight.AsNumber()) < 0)
			return std::string(block);
	return "vanilla:cobble";
}

void Refill(const Island &i) {
	const Cell c = HeartOf(i);
	if (world::Loaded(c) && world::At(c.x, c.y, c.z) == kAir)
		(void)world::Set(c, Draw(Tiers()[TierOf(i).index]));
}

void Mined(const Event &ev) {
	if (!Active())
		return;
	const Cell c = ev.At();
	Island *i = At(c.x, c.z);
	if (!i || c != HeartOf(*i))
		return;
	const size_t before = TierOf(*i).index;
	++i->mined;
	const Tier now = TierOf(*i);
	const Entity actor = ev.Ent("actor");
	const Value extras = Tiers()[now.index]["extras"];
	for (const Value &x : extras.Items())
		if (Random() < x.Num("chance", 1))
			(void)world::Drop(x.Str("item"), x.Int("count", 1), c.Center() + Vec3{0, 0.8, 0});
	if (now.index > before) {
		game::Title(actor, i18n::Text(now.name), i18n::Msg("plugin.skyblock.msg.tier"), 4);
		game::Sound("level_up", c.Center());
	}
	SaveIslands();
	// Le temps que le butin saute hors du trou ; une minuterie de fond rattrape une explosion ou un arrêt du jeu.
	(void)voxel::After(0.35, [index = i->index] {
		if (const auto it = std::ranges::find(All(), index, &Island::index); it != All().end())
			Refill(*it);
	});
}

} // namespace

Tier TierOf(const Island &i) {
	const Value tiers = Tiers();
	Tier best;
	for (size_t k = 0; k < tiers.Items().size(); ++k)
		if (const Tier t = Read(tiers[k], k); t.from <= i.mined)
			best = t;
	return best;
}

std::optional<Tier> NextTier(const Island &i) {
	const Value tiers = Tiers();
	for (size_t k = 0; k < tiers.Items().size(); ++k)
		if (const Tier t = Read(tiers[k], k); t.from > i.mined)
			return t;
	return std::nullopt;
}

void RegisterHeart() {
	voxel::On("block_broken", Mined);
	(void)voxel::Every(3, [] {
		if (Active())
			for (const Island &i : All())
				Refill(i);
	});
}

} // namespace skyblock
