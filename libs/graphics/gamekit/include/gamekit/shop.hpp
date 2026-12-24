#pragma once
/**
 * @file shop.hpp
 * @brief Boutique interne : produits payés en monnaie virtuelle, sans Play Billing.
 *
 * Les prix sont des entiers de monnaie du jeu (jamais des euros). Chaque produit peut
 * porter une limite d'achats par jour, suivie par `DailyCounters` avec la clé du
 * produit.
 */
#include <cstdint>
#include <string_view>
#include <vector>

#include <dataio/node.hpp>

#include "gamekit/types.hpp"
#include "gamekit/wallet.hpp"

namespace gamekit {

struct ShopProduct {
	String id;
	String category;
	/// Devise de paiement (vide pour un produit gratuit).
	String currency;
	int64_t price = 0;
	std::vector<CurrencyAmount> grants;
	/// 0 : achats illimités.
	int dailyLimit = 0;
};

enum class PurchaseStatus : uint8_t {
	Ok,
	UnknownProduct,
	InsufficientFunds,
	DailyLimit,
};

class ShopCatalog {
public:
	void Add(ShopProduct product);
	/// Charge la section `shop` d'un data pack ; rend le nombre de produits ajoutés.
	size_t Load(const dataio::NodePtr &shopSection);

	[[nodiscard]] const ShopProduct *Find(StringView id) const noexcept;
	/// Produit connu et limite quotidienne non atteinte. `day` vide conserve le jour courant.
	[[nodiscard]] bool Available(StringView id, const DailyCounters &counters, StringView day = {}) const noexcept;
	/// Variante complète : vérifie aussi que le portefeuille peut payer le prix.
	[[nodiscard]] bool Available(StringView id, const Wallet &wallet, const DailyCounters &counters,
								 StringView day = {}) const noexcept;

	/// Débite la monnaie, crédite les grants et incrémente le compteur quotidien.
	/// En cas d'échec, ni le portefeuille ni les compteurs ne changent.
	PurchaseStatus Purchase(StringView id, Wallet &wallet, DailyCounters &counters, int64_t nowSeconds = 0,
							StringView day = {});

	[[nodiscard]] const std::vector<ShopProduct> &Products() const noexcept { return m_products; }

	/// Analyse un produit de la section `shop` (`id`, `category`, `currency`, `price`,
	/// `grants`, `dailyLimit`).
	[[nodiscard]] static Option<ShopProduct> ProductFromNode(const dataio::NodePtr &node);

private:
	std::vector<ShopProduct> m_products;
};

} // namespace gamekit
