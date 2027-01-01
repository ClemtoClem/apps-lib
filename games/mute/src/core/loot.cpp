// Définitions de mute/core/loot.hpp
#include "mute/core/loot.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <string>

#include <dataio/json.hpp>

namespace mute {

namespace {

using K = ItemKind;
using C = LootContext;

struct Builtin {
	C context;
	std::initializer_list<std::pair<K, float>> entries;
};

constexpr std::array<Builtin, size_t(C::Count)> kDefaults = {{
	{C::DeskDrawer, {{K::Cassette, 4.f}, {K::DVDBundle, 3.f}, {K::StorageDisk, 2.f}, {K::Screwdriver, 2.f}, {K::Wrench, 1.2f}, {K::Wire, 2.f}, {K::Fuse, 1.2f}, {K::Paper, 4.f}, {K::BookDamaged, 1.f}, {K::AntiqueKey, 0.35f}}},
	{C::OfficeCabinet, {{K::StorageDisk, 4.f}, {K::DVDPlayer, 3.f}, {K::TVBox, 4.f}, {K::DVDBundle, 2.f}, {K::Cassette, 2.f}, {K::BookDamaged, 4.f}, {K::BookPristine, 2.f}, {K::Screwdriver, 0.8f}, {K::Trophy, 0.3f}}},
	{C::Bookshelf, {{K::BookDamaged, 9.f}, {K::BookPristine, 3.f}, {K::Cassette, 0.8f}, {K::StorageDisk, 0.5f}}},
	{C::TVStand, {{K::TVBox, 4.f}, {K::DVDPlayer, 3.f}, {K::Cassette, 4.f}, {K::DVDBundle, 5.f}, {K::Paper, 0.5f}}},
	{C::MeetingTable, {{K::CordedPhone, 1.f}, {K::Paper, 5.f}, {K::Cassette, 1.f}, {K::DVDBundle, 1.f}}},
	{C::Nightstand, {{K::BookPristine, 2.f}, {K::BookDamaged, 2.f}, {K::Cassette, 2.f}, {K::DVDBundle, 1.f}, {K::Clock, 1.f}, {K::Jewels, 0.4f}, {K::AntiqueKey, 0.25f}}},
	{C::General, {{K::Cassette, 2.f}, {K::DVDBundle, 2.f}, {K::Paper, 2.f}, {K::BookDamaged, 2.f}, {K::RubberDuck, 1.f}, {K::Clock, 1.f}, {K::Lantern, 0.4f}, {K::WineBottle, 0.4f}, {K::Teapot, 0.35f}, {K::Fossil, 0.2f}}},
}};

ItemKind KindFromId(std::string_view id) {
	for (size_t i = 0; i < size_t(ItemKind::Count); ++i)
		if (id == ItemDef(ItemKind(i)).id)
			return ItemKind(i);
	return ItemKindFromName(id);
}

void ReadEntries(const dataio::NodePtr &node, std::vector<LootEntry> &out) {
	if (!node || !node->IsObject())
		return;
	for (const auto &[key, value] : node->AsObject()) {
		const float weight = value ? value->AsFloat() : 0.f;
		if (weight <= 0.f)
			continue;
		out.push_back({KindFromId(std::string_view(key.data(), key.size())), weight});
	}
}

LootTable Defaults() {
	LootTable table;
	for (const Builtin &b : kDefaults)
		for (const auto &[kind, weight] : b.entries)
			table.contexts[size_t(b.context)].push_back({kind, weight});
	return table;
}

LootTable Load(MapId map) {
	LootTable table = Defaults();
	const std::filesystem::path path = ResolveAsset("world/loot/" + std::string(MapName(map)) + ".json");
	const auto parsed = dataio::LoadJsonFile(path.string());
	if (!parsed || !parsed.Value() || !parsed.Value()->IsObject())
		return table;
	const dataio::NodePtr root = parsed.Value();
	if (const auto chance = root->Get("pristine_book_chance"); chance && chance->IsNumber())
		table.pristineBookChance = std::clamp(chance->AsFloat(), 0.f, 1.f);
	if (const dataio::NodePtr contexts = root->Get("contexts"); contexts && contexts->IsObject())
		for (size_t c = 0; c < size_t(C::Count); ++c) {
			const auto node = contexts->Get(LootContextName(C(c)));
			if (!node || !node->IsObject())
				continue;
			std::vector<LootEntry> entries;
			ReadEntries(node, entries);
			if (!entries.empty())
				table.contexts[c] = std::move(entries);
		}
	if (const dataio::NodePtr zones = root->Get("zones"); zones && zones->IsObject())
		for (size_t r = 0; r < size_t(RoomKind::Count); ++r) {
			const auto room = zones->Get(RoomName(RoomKind(r)));
			if (!room || !room->IsObject())
				continue;
			for (size_t c = 0; c < size_t(C::Count); ++c) {
				const auto node = room->Get(LootContextName(C(c)));
				if (!node || !node->IsObject())
					continue;
				std::vector<LootEntry> bonus;
				ReadEntries(node, bonus);
				if (!bonus.empty())
					table.zones[r][c] = std::move(bonus);
			}
		}
	return table;
}

} // namespace

const char *LootContextName(LootContext context) noexcept {
	switch (context) {
	case C::DeskDrawer: return "desk_drawer";
	case C::OfficeCabinet: return "office_cabinet";
	case C::Bookshelf: return "bookshelf";
	case C::TVStand: return "tv_stand";
	case C::MeetingTable: return "meeting_table";
	case C::Nightstand: return "nightstand";
	case C::General: return "general";
	default: return "general";
	}
}

LootContext LootContextOf(PropKind kind) noexcept {
	switch (kind) {
	case PropKind::Desk:
	case PropKind::Workbench:
	case PropKind::LabBench:
	case PropKind::FilingCabinet: return C::DeskDrawer;
	case PropKind::Wardrobe:
	case PropKind::ToolCabinet:
	case PropKind::ToolLocker: return C::OfficeCabinet;
	case PropKind::Bookshelf:
	case PropKind::ShopShelf: return C::Bookshelf;
	case PropKind::TVStand:
	case PropKind::Television: return C::TVStand;
	case PropKind::MeetingTable:
	case PropKind::ConferenceTable: return C::MeetingTable;
	case PropKind::Nightstand:
	case PropKind::Dresser: return C::Nightstand;
	default: return C::General;
	}
}

const LootTable &LootTableOf(MapId map) {
	static std::array<LootTable, size_t(MapId::Count)> cache;
	static std::array<bool, size_t(MapId::Count)> ready{};
	const size_t index = std::min(size_t(map), cache.size() - 1);
	if (!ready[index]) {
		cache[index] = Load(map);
		ready[index] = true;
	}
	return cache[index];
}

std::vector<LootEntry> LootEntries(MapId map, LootContext context, RoomKind room) {
	const LootTable &table = LootTableOf(map);
	std::vector<LootEntry> entries = table.contexts[size_t(context)];
	if (room != RoomKind::Count && size_t(room) < size_t(RoomKind::Count))
		for (const LootEntry &bonus : table.zones[size_t(room)][size_t(context)]) {
			bool found = false;
			for (LootEntry &e : entries)
				if (e.kind == bonus.kind) {
					e.weight *= bonus.weight; // dans une zone, le poids est un multiplicateur
					found = true;
				}
			if (!found)
				entries.push_back({bonus.kind, bonus.weight});
		}
	return entries;
}

ItemKind SampleLoot(MapId map, LootContext context, Dice &dice, RoomKind room) {
	const std::vector<LootEntry> entries = LootEntries(map, context, room);
	if (entries.empty())
		return ItemKind::Paper;
	float total = 0.f;
	for (const LootEntry &e : entries)
		total += std::max(0.f, e.weight);
	float pick = dice.Range(0.f, total);
	ItemKind chosen = entries.back().kind;
	for (const LootEntry &e : entries) {
		pick -= std::max(0.f, e.weight);
		if (pick <= 0.f) {
			chosen = e.kind;
			break;
		}
	}
	if (IsBook(chosen) && context != C::General)
		return dice.Chance(LootTableOf(map).pristineBookChance) ? ItemKind::BookPristine : ItemKind::BookDamaged;
	return chosen;
}

bool LootContextAccepts(LootContext context, ItemKind kind) noexcept {
	if (context == C::General)
		return !IsTool(kind);
	const bool curio = int(kind) >= int(ItemKind::MarbleBust) && int(kind) <= int(ItemKind::Spyglass);
	if (curio)
		return context != C::Bookshelf || kind == ItemKind::Typewriter || kind == ItemKind::VintageCamera || kind == ItemKind::ShipModel;
	switch (context) {
	case C::DeskDrawer:
		return kind == ItemKind::Cassette || kind == ItemKind::DVDBundle || kind == ItemKind::StorageDisk || kind == ItemKind::Paper || kind == ItemKind::Screwdriver || kind == ItemKind::Wrench ||
			   kind == ItemKind::Wire || kind == ItemKind::Fuse || kind == ItemKind::AntiqueKey || IsBook(kind);
	case C::OfficeCabinet:
		return kind == ItemKind::StorageDisk || kind == ItemKind::DVDPlayer || kind == ItemKind::TVBox || kind == ItemKind::DVDBundle || kind == ItemKind::Cassette || kind == ItemKind::Screwdriver || kind == ItemKind::Trophy ||
			   kind == ItemKind::Fossil || kind == ItemKind::Lantern || kind == ItemKind::WineBottle || kind == ItemKind::Teapot || kind == ItemKind::AntiqueKey || IsBook(kind);
	case C::Bookshelf: return IsBook(kind) || kind == ItemKind::Cassette || kind == ItemKind::StorageDisk;
	case C::TVStand: return kind == ItemKind::TVBox || kind == ItemKind::DVDPlayer || kind == ItemKind::Cassette || kind == ItemKind::DVDBundle || kind == ItemKind::Paper || kind == ItemKind::Television;
	case C::MeetingTable: return kind == ItemKind::CordedPhone || kind == ItemKind::Paper || kind == ItemKind::Cassette || kind == ItemKind::DVDBundle || kind == ItemKind::Teapot;
	case C::Nightstand: return IsBook(kind) || kind == ItemKind::Cassette || kind == ItemKind::DVDBundle || kind == ItemKind::Clock || kind == ItemKind::Jewels || kind == ItemKind::AntiqueKey || kind == ItemKind::Teapot;
	default: return true;
	}
}

} // namespace mute
