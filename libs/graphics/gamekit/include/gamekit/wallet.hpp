#pragma once
/**
 * @file wallet.hpp
 * @brief Portefeuille de monnaies virtuelles (`int64_t` par devise).
 *
 * Les devises connues sont pré-enregistrées (`RegisterCurrency`) ou créées au premier
 * `Add`/`Set` ; ensuite `Add`, `Spend` et `Get` ne font aucune allocation : la table
 * est réservée et les recherches sont transparentes (pas de `String` temporaire).
 * Aucune exception, aucun prix réel : uniquement des entiers de monnaie virtuelle.
 */
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <unordered_map>
#include <utility>

#include <dataio/node.hpp>

#include "gamekit/types.hpp"

namespace gamekit {

class Wallet {
public:
	using Amount = int64_t;
	static constexpr size_t kInitialCapacity = 8;

	Wallet();
	/// Portefeuille initial : `{{"blood", 10}, {"gold", 5}}`.
	explicit Wallet(std::initializer_list<std::pair<std::string_view, Amount>> initial);

	/// Réserve la table pour `capacity` devises (aucune allocation ensuite).
	void Reserve(size_t capacity);
	/// Pré-enregistre une devise à zéro (idempotent).
	void RegisterCurrency(StringView id);

	[[nodiscard]] bool Contains(StringView id) const noexcept;
	/// Solde de `id` (0 si la devise est inconnue).
	[[nodiscard]] Amount Get(StringView id) const noexcept;
	[[nodiscard]] bool CanAfford(StringView id, Amount amount) const noexcept;

	/// Fixe le solde ; rend l'ancienne valeur (0 si inconnue).
	Amount Set(StringView id, Amount amount);
	/// Crédite `amount` (crée la devise au besoin). Faux si `amount < 0`.
	bool Add(StringView id, Amount amount);
	/// Débite `amount` si le solde suffit ; sinon rien ne change. Faux si insuffisant.
	bool Spend(StringView id, Amount amount);

	/// Objet JSON `{ "blood": 10, "gold": 5 }`.
	[[nodiscard]] dataio::NodePtr Snapshot() const;
	/// Remplace le contenu par l'objet JSON `node` (les devises absentes passent à zéro).
	bool Restore(const dataio::NodePtr &node);

	[[nodiscard]] size_t Size() const noexcept { return m_amounts.size(); }
	[[nodiscard]] const std::unordered_map<String, Amount, TransparentHash, TransparentEqual> &All() const noexcept {
		return m_amounts;
	}

private:
	std::unordered_map<String, Amount, TransparentHash, TransparentEqual> m_amounts;
};

} // namespace gamekit
