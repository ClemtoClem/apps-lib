// Portefeuille : ajout, dépense atomique et aller-retour JSON.
#include <cpp-maker/test.hpp>

#include <gamekit/wallet.hpp>

using namespace gamekit;

TEST(Wallet_AddSpendAndSnapshot) {
	Wallet wallet;
	wallet.Reserve(8);
	wallet.RegisterCurrency("blood");
	wallet.RegisterCurrency("gold");

	CHECK_EQ(wallet.Get("blood"), int64_t(0));
	CHECK_EQ(wallet.Get("inconnue"), int64_t(0));
	CHECK(wallet.Add("blood", 25));
	CHECK(wallet.Add("gold", 4));
	CHECK_EQ(wallet.Get("blood"), int64_t(25));
	CHECK_EQ(wallet.Get("gold"), int64_t(4));

	// Dépense refusée : aucun débit partiel.
	CHECK_FALSE(wallet.Spend("blood", 30));
	CHECK_EQ(wallet.Get("blood"), int64_t(25));
	CHECK(wallet.Spend("blood", 10));
	CHECK_EQ(wallet.Get("blood"), int64_t(15));
	CHECK(wallet.Spend("blood", 15));
	CHECK_EQ(wallet.Get("blood"), int64_t(0));
	CHECK_FALSE(wallet.Spend("blood", 1));

	// Set rend l'ancienne valeur ; Add négatif refusé.
	CHECK_EQ(wallet.Set("gold", 12), int64_t(4));
	CHECK_EQ(wallet.Get("gold"), int64_t(12));
	CHECK_FALSE(wallet.Add("gold", -1));

	const dataio::NodePtr snapshot = wallet.Snapshot();
	REQUIRE(snapshot->IsObject());
	CHECK_EQ(snapshot->Get("blood")->AsInt(), int64_t(0));
	CHECK_EQ(snapshot->Get("gold")->AsInt(), int64_t(12));

	Wallet restored;
	CHECK(restored.Restore(snapshot));
	CHECK_EQ(restored.Get("blood"), int64_t(0));
	CHECK_EQ(restored.Get("gold"), int64_t(12));
	CHECK_FALSE(restored.Restore(dataio::Node::MakeArray()));
}
