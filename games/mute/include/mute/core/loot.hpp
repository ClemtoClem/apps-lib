#pragma once
/**
 * @file loot.hpp
 * @brief Butin contextuel : chaque meuble (tiroir, armoire, étagère, meuble TV, table de réunion)
 *        tire ses objets dans une table propre à son usage. Les probabilités viennent d'un fichier
 *        JSON par niveau (`assets/world/loot/<map>.json`), avec des bonus par zone (entrepôt,
 *        laboratoire, archives).
 */
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "mute/core/items.hpp"
#include "mute/core/level.hpp"

namespace mute {

enum class LootContext : uint8_t { DeskDrawer, OfficeCabinet, Bookshelf, TVStand, MeetingTable, Nightstand, General, Count };

[[nodiscard]] const char *LootContextName(LootContext context) noexcept;
/// Contexte de butin d'un meuble ; `General` pour ce qui n'a pas de table dédiée.
[[nodiscard]] LootContext LootContextOf(PropKind kind) noexcept;

struct LootEntry {
	ItemKind kind = ItemKind::Vase;
	float weight = 1.f;
};

struct LootTable {
	float pristineBookChance = 0.30f;
	std::array<std::vector<LootEntry>, size_t(LootContext::Count)> contexts{};
	/// Bonus multiplicatifs par zone (`room.kind`) et contexte : `zones[room][context]`.
	std::array<std::array<std::vector<LootEntry>, size_t(LootContext::Count)>, size_t(RoomKind::Count)> zones{};
};

/// Table chargée une fois pour un niveau (configuration JSON ou valeurs de repli).
[[nodiscard]] const LootTable &LootTableOf(MapId map);
/// Table effective pour un contexte et une pièce, bonus de zone compris.
[[nodiscard]] std::vector<LootEntry> LootEntries(MapId map, LootContext context, RoomKind room = RoomKind::Count);
/// Tire un objet selon les poids ; les livres suivent `pristineBookChance`.
[[nodiscard]] ItemKind SampleLoot(MapId map, LootContext context, Dice &dice, RoomKind room = RoomKind::Count);
/// Vrai si l'objet appartient au contexte demandé (utile aux tests statistiques).
[[nodiscard]] bool LootContextAccepts(LootContext context, ItemKind kind) noexcept;

} // namespace mute
