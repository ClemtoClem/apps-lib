// Règles communes aux dimensions : message d'arrivée, autels des gardiens, blocs disparus pour un temps.
#include <utility>

#include "dimensions.hpp"

namespace vanilla {

namespace {

struct Restoration {
	Cell at;
	std::string block, now, dimension;
	double left = 0;
};
struct Restorations {
	std::vector<Restoration> pending;
};

constexpr std::string_view kArmorSlots[] = {"head", "chest", "legs", "feet"};

/// Autel : la clé en main réveille le gardien.
void Awaken(Entity actor, Cell at, const Value &altar) {
	const std::string key = altar.Str("key"), boss = altar.Str("boss");
	if (entity::Held(actor) != key && !Untouchable())
		return game::Say(i18n::Msg("plugin.vanilla.msg.altar.waiting", ItemMessage(key)));
	if (!world::Near(at.Center(), 64, boss).empty())
		return game::Say(i18n::Msg("plugin.vanilla.msg.altar.already"));
	if (!Untouchable())
		entity::Take(actor, key);
	world::Spawn(boss, {at.x + 0.5, at.y + 2.0, at.z + 3.5});
	game::Sound("explosion", at.Center());
	game::Say(i18n::Msg("plugin.vanilla.msg.altar.awakens", NameMessage("entity", boss)));
}

} // namespace

void RestoreLater(Cell at, std::string_view block, std::string_view now, double seconds) {
	State<Restorations>().pending.push_back({at, std::string(block), std::string(now), world::Dimension(), seconds});
}

bool Vanish(Cell at, double seconds, std::string_view replacement) {
	const std::string block = world::Get(at);
	if (block == "vanilla:air" || block == "vanilla:bedrock")
		return false;
	RestoreLater(at, block, replacement, seconds);
	world::Set(at, replacement);
	return true;
}

void Notice(Entity player, std::string_view key, double seconds, std::string_view text) {
	const std::string prop = "notice_" + std::string(key);
	const Value last = entity::Prop(player, prop);
	const double now = world::TimeHere();
	if (last && now >= last.AsNumber() && now - last.AsNumber() < seconds)
		return;
	entity::SetProp(player, prop, now);
	game::Say(player, text);
}

bool Wears(Entity player, std::string_view item) {
	return std::ranges::any_of(kArmorSlots, [&](std::string_view slot) { return entity::Armor(player, slot) == item; });
}
int ArmorWithTag(Entity player, std::string_view tag) {
	return static_cast<int>(std::ranges::count_if(kArmorSlots, [&](std::string_view slot) {
		const std::string piece = entity::Armor(player, slot);
		return !piece.empty() && content::Get("item", piece)["tags"].Contains(tag);
	}));
}

bool PowerReady(Entity boss, std::string_view key, double every, double dt) {
	if (Timer(boss, key, dt) > 0)
		return false;
	entity::SetProp(boss, key, every);
	return true;
}

void OnBossDeath(std::string kind, std::string message, std::function<void()> then) {
	voxel::On("entity_died", [kind = std::move(kind), message = std::move(message), then = std::move(then)](const Event &ev) {
		if (ev.Str("kind") != kind)
			return;
		game::Say(message);
		if (then)
			then();
	});
}

void RegisterDimensions() {
	voxel::On("dimension_changed", [](const Event &ev) {
		const std::string to = ev.Str("to");
		const std::string lore = "plugin.vanilla.msg.lore." + to.substr(to.find(':') + 1);
		if (to.starts_with("vanilla:") && i18n::Has(lore))
			game::Say(i18n::Msg(lore));
	});

	voxel::On("block_use", [](const Event &ev) {
		const Value altar = BlockDef(ev.Str("block"))["altar"];
		if (altar)
			Awaken(ev.Ent("actor"), ev.At(), altar);
		return !altar;
	});

	voxel::System("dimension_restorations", [](double dt) {
		auto &pending = State<Restorations>().pending;
		if (pending.empty())
			return;
		const std::string here = world::Dimension();
		for (Restoration r : std::exchange(pending, {})) {
			r.left -= dt;
			if (r.left > 0 || r.dimension != here || !world::Loaded(r.at))
				pending.push_back(std::move(r));
			else if (world::Get(r.at) == r.now) // seulement si personne n'y a touché entre-temps
				world::Set(r.at, r.block);
		}
	});
}

} // namespace vanilla
