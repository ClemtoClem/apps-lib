// Types partagés : compteurs quotidiens sérialisables.
#include "gamekit/types.hpp"

#include <utility>

namespace gamekit {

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

DailyCounters::DailyCounters() { m_counts.reserve(kInitialCapacity); }

void DailyCounters::EnsureDay(StringView day) {
	if (day.empty() || m_day == day)
		return;
	Reset(day);
}

void DailyCounters::Reset(StringView day) {
	m_day = String(day);
	m_counts.clear();
}

int DailyCounters::Get(StringView key) const noexcept {
	const auto it = m_counts.find(key);
	return it == m_counts.end() ? 0 : it->second;
}

bool DailyCounters::Reached(StringView key, int limit) const noexcept {
	return limit > 0 && Get(key) >= limit;
}

void DailyCounters::Set(StringView key, int value) {
	m_counts.insert_or_assign(String(key), value);
}

int DailyCounters::Increment(StringView key, int by) {
	auto it = m_counts.find(key);
	if (it == m_counts.end()) {
		m_counts.emplace(String(key), by);
		return by;
	}
	it->second += by;
	return it->second;
}

dataio::NodePtr DailyCounters::Snapshot() const {
	dataio::NodePtr node = dataio::Node::MakeObject();
	node->Set("date", dataio::Node::MakeString(m_day));
	dataio::NodePtr counters = dataio::Node::MakeObject();
	for (const auto &[key, value] : m_counts)
		counters->Set(key, dataio::Node::MakeInt(value));
	node->Set("counters", std::move(counters));
	return node;
}

void DailyCounters::Restore(const dataio::NodePtr &node) {
	m_counts.clear();
	if (!node || !node->IsObject())
		return;
	m_day = String((*node)["date"]->AsString());
	for (const auto &[key, value] : (*node)["counters"]->AsObject())
		m_counts.emplace(key, static_cast<int>(value->AsInt()));
}

} // namespace gamekit
