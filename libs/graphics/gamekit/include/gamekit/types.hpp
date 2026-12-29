#pragma once
/**
 * @file types.hpp
 * @brief Types partagés du socle de jeu : montant de devise, hachage transparent et
 *        compteurs quotidiens (limites de récompenses et de boutique).
 */
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <core/string.hpp>
#include <dataio/node.hpp>

namespace gamekit {

/// Montant d'une devise, utilisé par les coûts et les récompenses.
struct CurrencyAmount {
	String currency;
	int64_t amount = 0;
};

/// Liste `grants` d'un nœud ; les entrées sans devise sont ignorées.
[[nodiscard]] std::vector<CurrencyAmount> ReadGrants(const dataio::NodePtr &node);

/// Hachage transparent : permet de chercher une clé `String` avec une `StringView`
/// sans allouer de chaîne temporaire.
struct TransparentHash {
	using is_transparent = void;
	[[nodiscard]] size_t operator()(std::string_view value) const noexcept {
		return std::hash<std::string_view>{}(value);
	}
};

/// Égalité transparente associée à `TransparentHash`.
struct TransparentEqual {
	using is_transparent = void;
	[[nodiscard]] bool operator()(std::string_view a, std::string_view b) const noexcept { return a == b; }
};

/// Compteurs réinitialisés au changement de jour (`"2026-12-05"`).
///
/// Le jour est fourni par l'appelant (les jeux choisissent leur fuseau) ; `EnsureDay`
/// remet les compteurs à zéro quand le jour change. Les compteurs sont sérialisables
/// dans la section `daily` de la sauvegarde.
class DailyCounters {
public:
	static constexpr size_t kInitialCapacity = 16;

	DailyCounters();

	/// Change de jour et efface les compteurs si `day` diffère du jour courant.
	/// Un jour vide est ignoré (les compteurs restent ceux du jour courant).
	void EnsureDay(StringView day);
	/// Change de jour sans condition et efface les compteurs.
	void Reset(StringView day);

	[[nodiscard]] StringView Day() const noexcept { return m_day; }
	/// Compteur du jour courant (0 si absent).
	[[nodiscard]] int Get(StringView key) const noexcept;
	/// Limite atteinte ? `limit <= 0` signifie « illimité ».
	[[nodiscard]] bool Reached(StringView key, int limit) const noexcept;

	void Set(StringView key, int value);
	int Increment(StringView key, int by = 1);

	/// Section `{ "date": "...", "counters": { ... } }`.
	[[nodiscard]] dataio::NodePtr Snapshot() const;
	/// Restaure la section produite par `Snapshot`.
	void Restore(const dataio::NodePtr &node);

private:
	String m_day;
	std::unordered_map<String, int, TransparentHash, TransparentEqual> m_counts;
};

} // namespace gamekit
