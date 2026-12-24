// Récompenses : timer sans horloge interne et service avec limites quotidiennes.
#include "gamekit/reward.hpp"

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

// ── RewardTimer ──────────────────────────────────────────────────────────────

void RewardTimer::Start(int64_t nowSeconds, int64_t durationSeconds) {
	m_start = nowSeconds;
	m_duration = durationSeconds > 0 ? durationSeconds : 0;
	m_started = true;
}

void RewardTimer::Stop() {
	m_start = 0;
	m_duration = 0;
	m_started = false;
}

bool RewardTimer::Ready(int64_t nowSeconds) const noexcept {
	if (!m_started)
		return true;
	return nowSeconds - m_start >= m_duration;
}

int64_t RewardTimer::Remaining(int64_t nowSeconds) const noexcept {
	if (!m_started)
		return 0;
	const int64_t elapsed = nowSeconds - m_start;
	if (elapsed <= 0)
		return m_duration;
	const int64_t remaining = m_duration - elapsed;
	return remaining > 0 ? remaining : 0;
}

bool RewardTimer::Claim(int64_t nowSeconds) noexcept {
	if (!Ready(nowSeconds) || !m_started)
		return false;
	Stop();
	return true;
}

// ── RewardService ────────────────────────────────────────────────────────────

RewardService::RewardService() { m_timers.reserve(16); }

void RewardService::AddRule(RewardRule rule) {
	if (rule.place.empty())
		return;
	m_timers.try_emplace(rule.place, RewardTimer{});
	m_rules.push_back(std::move(rule));
}

size_t RewardService::Load(const dataio::NodePtr &ads) {
	size_t added = 0;
	for (const dataio::NodePtr &node : ads->AsArray()) {
		if (auto rule = RuleFromNode(node)) {
			AddRule(std::move(*rule));
			++added;
		}
	}
	return added;
}

const RewardRule *RewardService::Find(StringView place) const noexcept {
	for (const RewardRule &rule : m_rules)
		if (StringView(rule.place) == place)
			return &rule;
	return nullptr;
}

RewardTimer *RewardService::TimerFor(StringView place) noexcept {
	const auto it = m_timers.find(place);
	return it == m_timers.end() ? nullptr : &it->second;
}

const RewardTimer *RewardService::TimerFor(StringView place) const noexcept {
	const auto it = m_timers.find(place);
	return it == m_timers.end() ? nullptr : &it->second;
}

int RewardService::CountFor(StringView place, StringView day) const noexcept {
	if (!day.empty() && StringView(m_counters.Day()) != day)
		return 0;
	return m_counters.Get(place);
}

bool RewardService::Available(StringView place, const Wallet &wallet, int64_t nowSeconds, StringView day) const noexcept {
	const RewardRule *rule = Find(place);
	if (!rule)
		return false;
	if (CountFor(place, day) >= rule->dailyLimit && rule->dailyLimit > 0)
		return false;
	if (rule->mode == RewardMode::Timer) {
		const RewardTimer *timer = TimerFor(place);
		return !timer || timer->Ready(nowSeconds);
	}
	return wallet.CanAfford(rule->cost.currency, rule->cost.amount);
}

RewardStatus RewardService::Claim(StringView place, Wallet &wallet, int64_t nowSeconds, StringView day) {
	const RewardRule *rule = Find(place);
	if (!rule)
		return RewardStatus::UnknownPlace;

	m_counters.EnsureDay(day);
	if (rule->dailyLimit > 0 && m_counters.Get(place) >= rule->dailyLimit)
		return RewardStatus::DailyLimit;

	if (rule->mode == RewardMode::Timer) {
		RewardTimer *timer = TimerFor(place);
		if (timer && timer->Started() && !timer->Ready(nowSeconds))
			return RewardStatus::NotReady;
		for (const CurrencyAmount &grant : rule->grants)
			wallet.Add(grant.currency, grant.amount);
		if (timer)
			timer->Start(nowSeconds, rule->durationSeconds);
	} else {
		if (!wallet.CanAfford(rule->cost.currency, rule->cost.amount))
			return RewardStatus::InsufficientFunds;
		if (rule->cost.amount > 0 && !wallet.Spend(rule->cost.currency, rule->cost.amount))
			return RewardStatus::InsufficientFunds;
		for (const CurrencyAmount &grant : rule->grants)
			wallet.Add(grant.currency, grant.amount);
	}

	m_counters.Increment(place);
	return RewardStatus::Ok;
}

Option<RewardRule> RewardService::RuleFromNode(const dataio::NodePtr &node) {
	if (!node || !node->IsObject())
		return NONE;
	const String place = String((*node)["place"]->AsString());
	if (place.empty())
		return NONE;

	RewardRule rule;
	rule.place = place;
	rule.mode = (*node)["mode"]->AsString() == "currency" ? RewardMode::Currency : RewardMode::Timer;

	int64_t duration = (*node)["duration"]->AsInt(-1);
	if (duration < 0)
		duration = (*node)["durationSeconds"]->AsInt(0);
	rule.durationSeconds = duration > 0 ? duration : 0;

	const dataio::NodePtr cost = (*node)["cost"];
	rule.cost.currency = String((*cost)["currency"]->AsString());
	rule.cost.amount = (*cost)["amount"]->AsInt(0);
	rule.grants = ReadGrants(node);

	int64_t limit = (*node)["dailyLimit"]->AsInt(-1);
	if (limit < 0)
		limit = (*node)["limit"]->AsInt(0);
	rule.dailyLimit = limit > 0 ? static_cast<int>(limit) : 0;
	return Some(std::move(rule));
}

} // namespace gamekit
