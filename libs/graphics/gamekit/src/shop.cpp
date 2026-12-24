// Boutique interne : catalogue, limites quotidiennes et achat atomique.
#include "gamekit/shop.hpp"

#include <utility>

namespace gamekit {

namespace {

std::vector<CurrencyAmount> ReadGrants(const dataio::NodePtr &node) {
	std::vector<CurrencyAmount> grants;
	for (const dataio::NodePtr &grant : (*node)["grants"]->AsArray()) {
		const String currency = String((*grant)["currency"]->AsString());
		if (currency.empty())
			continue;
		grants.push_back({currency, (*grant)["amount"]->AsInt()});
	}
	return grants;
}

} // namespace

void ShopCatalog::Add(ShopProduct product) {
	if (product.id.empty())
		return;
	m_products.push_back(std::move(product));
}

size_t ShopCatalog::Load(const dataio::NodePtr &shopSection) {
	size_t added = 0;
	for (const dataio::NodePtr &node : shopSection->AsArray()) {
		if (auto product = ProductFromNode(node)) {
			Add(std::move(*product));
			++added;
		}
	}
	return added;
}

const ShopProduct *ShopCatalog::Find(StringView id) const noexcept {
	for (const ShopProduct &product : m_products)
		if (StringView(product.id) == id)
			return &product;
	return nullptr;
}

bool ShopCatalog::Available(StringView id, const DailyCounters &counters, StringView day) const noexcept {
	const ShopProduct *product = Find(id);
	if (!product)
		return false;
	if (product->dailyLimit <= 0)
		return true;
	const int count = day.empty() || StringView(counters.Day()) == day ? counters.Get(id) : 0;
	return count < product->dailyLimit;
}

bool ShopCatalog::Available(StringView id, const Wallet &wallet, const DailyCounters &counters,
							StringView day) const noexcept {
	const ShopProduct *product = Find(id);
	if (!product || !Available(id, counters, day))
		return false;
	return product->price <= 0 || wallet.CanAfford(product->currency, product->price);
}

PurchaseStatus ShopCatalog::Purchase(StringView id, Wallet &wallet, DailyCounters &counters, int64_t /*nowSeconds*/,
									 StringView day) {
	const ShopProduct *product = Find(id);
	if (!product)
		return PurchaseStatus::UnknownProduct;

	counters.EnsureDay(day);
	if (product->dailyLimit > 0 && counters.Get(id) >= product->dailyLimit)
		return PurchaseStatus::DailyLimit;

	if (product->price > 0) {
		if (!wallet.CanAfford(product->currency, product->price))
			return PurchaseStatus::InsufficientFunds;
		if (!wallet.Spend(product->currency, product->price))
			return PurchaseStatus::InsufficientFunds;
	}

	for (const CurrencyAmount &grant : product->grants)
		wallet.Add(grant.currency, grant.amount);
	counters.Increment(id);
	return PurchaseStatus::Ok;
}

Option<ShopProduct> ShopCatalog::ProductFromNode(const dataio::NodePtr &node) {
	if (!node || !node->IsObject())
		return NONE;
	const String id = String((*node)["id"]->AsString());
	if (id.empty())
		return NONE;

	ShopProduct product;
	product.id = id;
	product.category = String((*node)["category"]->AsString());
	product.currency = String((*node)["currency"]->AsString());
	product.price = (*node)["price"]->AsInt(0);
	if (product.price < 0)
		product.price = 0;
	product.grants = ReadGrants(node);

	int64_t limit = (*node)["dailyLimit"]->AsInt(-1);
	if (limit < 0)
		limit = (*node)["limit"]->AsInt(0);
	product.dailyLimit = limit > 0 ? static_cast<int>(limit) : 0;
	return Some(std::move(product));
}

} // namespace gamekit
