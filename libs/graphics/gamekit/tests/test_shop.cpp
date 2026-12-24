// Boutique : chargement, achat, limite quotidienne, fonds insuffisants.
#include <cpp-maker/test.hpp>

#include <dataio/json.hpp>
#include <gamekit/shop.hpp>

using namespace gamekit;

TEST(Shop_PurchaseAndDailyLimit) {
	const char *json = R"([
		{ "id": "crystal_small", "currency": "gold", "price": 10,
		  "grants": [{ "currency": "crystal", "amount": 50 }],
		  "category": "demo", "dailyLimit": 1 },
		{ "id": "free_gift", "price": 0,
		  "grants": [{ "currency": "blood", "amount": 3 }], "category": "demo" },
		{ "id": "trop_cher", "currency": "gold", "price": 999,
		  "grants": [{ "currency": "crystal", "amount": 1 }] }
	])";
	auto parsed = dataio::ParseJson(json);
	REQUIRE(parsed.IsOk());

	ShopCatalog catalog;
	CHECK_EQ(catalog.Load(parsed.Value()), 3u);
	REQUIRE(catalog.Find("crystal_small") != nullptr);
	CHECK_EQ(std::string(catalog.Find("crystal_small")->category), std::string("demo"));

	Wallet wallet({{"gold", 20}, {"crystal", 0}, {"blood", 0}});
	DailyCounters counters;
	constexpr const char *day = "2026-12-05";

	CHECK(catalog.Available("crystal_small", counters, day));
	CHECK_EQ(catalog.Purchase("crystal_small", wallet, counters, 100, day), PurchaseStatus::Ok);
	CHECK_EQ(wallet.Get("gold"), int64_t(10));
	CHECK_EQ(wallet.Get("crystal"), int64_t(50));
	CHECK_EQ(counters.Get("crystal_small"), 1);

	// Limite quotidienne atteinte.
	CHECK_FALSE(catalog.Available("crystal_small", counters, day));
	CHECK_EQ(catalog.Purchase("crystal_small", wallet, counters, 200, day), PurchaseStatus::DailyLimit);
	CHECK_EQ(wallet.Get("gold"), int64_t(10)); // aucun débit en cas d'échec

	// Nouveau jour : la limite repart, mais il faut assez de monnaie.
	constexpr const char *day2 = "2026-12-06";
	CHECK(catalog.Available("crystal_small", counters, day2));
	CHECK(catalog.Available("crystal_small", wallet, counters, day2));
	CHECK_EQ(catalog.Purchase("crystal_small", wallet, counters, 300, day2), PurchaseStatus::Ok);
	CHECK_EQ(wallet.Get("gold"), int64_t(0));
	CHECK(catalog.Available("trop_cher", counters, day2)); // pas de limite : seul le solde manque
	CHECK_FALSE(catalog.Available("trop_cher", wallet, counters, day2));
	CHECK_EQ(catalog.Purchase("trop_cher", wallet, counters, 400, day2), PurchaseStatus::InsufficientFunds);

	// Produit gratuit (même jour que le dernier achat).
	CHECK_EQ(catalog.Purchase("free_gift", wallet, counters, 500, day2), PurchaseStatus::Ok);
	CHECK_EQ(wallet.Get("blood"), int64_t(3));

	CHECK_EQ(catalog.Purchase("absent", wallet, counters, 600, day2), PurchaseStatus::UnknownProduct);

	// Aller-retour JSON des compteurs quotidiens.
	DailyCounters restored;
	restored.Restore(counters.Snapshot());
	CHECK_EQ(std::string(restored.Day()), std::string(day2));
	CHECK_EQ(restored.Get("crystal_small"), 1);
	CHECK_EQ(restored.Get("free_gift"), 1);
}
