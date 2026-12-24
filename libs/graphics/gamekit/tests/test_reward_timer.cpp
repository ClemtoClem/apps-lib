// Timer de récompense : compte à rebours et consommation.
#include <cpp-maker/test.hpp>

#include <gamekit/reward.hpp>

using namespace gamekit;

TEST(RewardTimer_ReadyAndClaim) {
	RewardTimer timer;
	CHECK_FALSE(timer.Started());
	CHECK(timer.Ready(100)); // aucun timer : disponible
	CHECK_EQ(timer.Remaining(100), int64_t(0));
	CHECK_FALSE(timer.Claim(100)); // rien à consommer

	timer.Start(100, 30);
	CHECK(timer.Started());
	CHECK_EQ(timer.StartTime(), int64_t(100));
	CHECK_EQ(timer.Duration(), int64_t(30));
	CHECK_EQ(timer.ReadyAt(), int64_t(130));
	CHECK_FALSE(timer.Ready(101));
	CHECK_EQ(timer.Remaining(101), int64_t(29));
	CHECK_EQ(timer.Remaining(99), int64_t(30)); // horloge antérieure : durée pleine
	CHECK_FALSE(timer.Ready(129));
	CHECK_EQ(timer.Remaining(129), int64_t(1));
	CHECK(timer.Ready(130));
	CHECK_EQ(timer.Remaining(130), int64_t(0));

	CHECK(timer.Claim(130));
	CHECK_FALSE(timer.Started());
	CHECK_FALSE(timer.Claim(131)); // déjà consommé

	timer.Start(200, 5);
	CHECK_FALSE(timer.Claim(204));
	CHECK(timer.Claim(205));
}
