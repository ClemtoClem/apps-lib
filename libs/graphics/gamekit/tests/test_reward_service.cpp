// Service de récompenses : modes timer et currency, limite quotidienne.
#include <cpp-maker/test.hpp>

#include <gamekit/reward.hpp>

using namespace gamekit;

namespace {

RewardRule TimerRule() {
	RewardRule rule;
	rule.place = "ad_rewarded_GOLD";
	rule.mode = RewardMode::Timer;
	rule.durationSeconds = 30;
	rule.grants = {{"gold", 18}};
	rule.dailyLimit = 2;
	return rule;
}

RewardRule CurrencyRule() {
	RewardRule rule;
	rule.place = "ad_rewarded_BLOOD";
	rule.mode = RewardMode::Currency;
	rule.cost = {"crystal", 5};
	rule.grants = {{"blood", 6}};
	rule.dailyLimit = 1;
	return rule;
}

} // namespace

TEST(RewardService_TimerAndCurrencyModes) {
	RewardService service;
	service.AddRule(TimerRule());
	service.AddRule(CurrencyRule());

	Wallet wallet({{"gold", 0}, {"blood", 0}, {"crystal", 5}});
	constexpr const char *day = "2026-12-05";

	// Mode timer : premier claim immédiat, puis attente de la durée.
	CHECK(service.Available("ad_rewarded_GOLD", wallet, 100, day));
	CHECK_EQ(service.Claim("ad_rewarded_GOLD", wallet, 100, day), RewardStatus::Ok);
	CHECK_EQ(wallet.Get("gold"), int64_t(18));
	CHECK_FALSE(service.Available("ad_rewarded_GOLD", wallet, 101, day));
	CHECK_EQ(service.Claim("ad_rewarded_GOLD", wallet, 101, day), RewardStatus::NotReady);
	CHECK_EQ(wallet.Get("gold"), int64_t(18));
	CHECK(service.Available("ad_rewarded_GOLD", wallet, 130, day));
	CHECK_EQ(service.Claim("ad_rewarded_GOLD", wallet, 130, day), RewardStatus::Ok);
	CHECK_EQ(wallet.Get("gold"), int64_t(36));
	// Limite quotidienne atteinte (2).
	CHECK_EQ(service.Claim("ad_rewarded_GOLD", wallet, 160, day), RewardStatus::DailyLimit);

	// Mode currency : dépense la monnaie virtuelle puis crédite les grants.
	CHECK(service.Available("ad_rewarded_BLOOD", wallet, 100, day));
	CHECK_EQ(service.Claim("ad_rewarded_BLOOD", wallet, 100, day), RewardStatus::Ok);
	CHECK_EQ(wallet.Get("crystal"), int64_t(0));
	CHECK_EQ(wallet.Get("blood"), int64_t(6));
	// Plus assez de cristaux, même après changement de jour.
	CHECK_FALSE(service.Available("ad_rewarded_BLOOD", wallet, 200, "2026-12-06"));
	CHECK_EQ(service.Claim("ad_rewarded_BLOOD", wallet, 200, "2026-12-06"), RewardStatus::InsufficientFunds);

	// Place inconnue.
	CHECK_EQ(service.Claim("inconnue", wallet, 200, day), RewardStatus::UnknownPlace);
}
