// Portefeuille : soldes entiers par devise.
#include "gamekit/wallet.hpp"

#include <utility>

namespace gamekit {

Wallet::Wallet() { m_amounts.reserve(kInitialCapacity); }

Wallet::Wallet(std::initializer_list<std::pair<std::string_view, Amount>> initial) {
	m_amounts.reserve(initial.size() + kInitialCapacity);
	for (const auto &[id, amount] : initial)
		m_amounts.emplace(String(id), amount);
}

void Wallet::Reserve(size_t capacity) { m_amounts.reserve(capacity); }

void Wallet::RegisterCurrency(StringView id) {
	if (id.empty())
		return;
	m_amounts.try_emplace(String(id), Amount{0});
}

bool Wallet::Contains(StringView id) const noexcept { return m_amounts.find(id) != m_amounts.end(); }

Wallet::Amount Wallet::Get(StringView id) const noexcept {
	const auto it = m_amounts.find(id);
	return it == m_amounts.end() ? 0 : it->second;
}

bool Wallet::CanAfford(StringView id, Amount amount) const noexcept {
	if (amount <= 0)
		return true;
	return Get(id) >= amount;
}

Wallet::Amount Wallet::Set(StringView id, Amount amount) {
	const auto it = m_amounts.find(id);
	if (it == m_amounts.end()) {
		m_amounts.emplace(String(id), amount);
		return 0;
	}
	const Amount previous = it->second;
	it->second = amount;
	return previous;
}

bool Wallet::Add(StringView id, Amount amount) {
	if (id.empty() || amount < 0)
		return false;
	auto it = m_amounts.find(id);
	if (it == m_amounts.end())
		m_amounts.emplace(String(id), amount);
	else
		it->second += amount;
	return true;
}

bool Wallet::Spend(StringView id, Amount amount) {
	if (amount < 0)
		return false;
	if (amount == 0)
		return true;
	const auto it = m_amounts.find(id);
	if (it == m_amounts.end() || it->second < amount)
		return false;
	it->second -= amount;
	return true;
}

dataio::NodePtr Wallet::Snapshot() const {
	dataio::NodePtr node = dataio::Node::MakeObject();
	for (const auto &[id, amount] : m_amounts)
		node->Set(id, dataio::Node::MakeInt(amount));
	return node;
}

bool Wallet::Restore(const dataio::NodePtr &node) {
	if (!node || !node->IsObject())
		return false;
	m_amounts.clear();
	m_amounts.reserve(node->Size() + kInitialCapacity);
	for (const auto &[id, value] : node->AsObject())
		m_amounts.emplace(id, value->AsInt());
	return true;
}

} // namespace gamekit
