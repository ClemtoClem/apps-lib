// Pile de scènes : push/pop/replace, capacité, appels enter/exit et propriété.
#include <cpp-maker/test.hpp>

#include <memory>

#include <gamekit/scene.hpp>

using namespace gamekit;

namespace {

struct FakeScreen : Screen {
	explicit FakeScreen(int *alive, bool exit = false, int *exitsOut = nullptr)
		: m_alive(alive), m_exit(exit), m_exitsOut(exitsOut) {
		++*m_alive;
	}
	~FakeScreen() override { --*m_alive; }

	void OnEnter() override { ++enters; }
	void OnExit() override {
		++exits;
		if (m_exitsOut)
			++*m_exitsOut;
	}
	void Update(double dt) override {
		++updates;
		lastDt = dt;
	}
	[[nodiscard]] bool WantsExit() const override { return m_exit; }

	int *m_alive;
	bool m_exit;
	int *m_exitsOut;
	int enters = 0;
	int exits = 0;
	int updates = 0;
	double lastDt = 0.0;
};

} // namespace

TEST(SceneStack_PushPopReplace) {
	int alive = 0;
	{
		SceneStack stack(2);
		CHECK(stack.Empty());
		CHECK_EQ(stack.Size(), 0u);
		CHECK_EQ(stack.Capacity(), 2u);
		CHECK(stack.Top() == nullptr);
		CHECK_FALSE(stack.Pop());
		CHECK_FALSE(stack.Replace(nullptr));

		auto first = std::make_unique<FakeScreen>(&alive);
		FakeScreen *firstRaw = first.get();
		REQUIRE(stack.Push(std::move(first)));
		CHECK_EQ(firstRaw->enters, 1);
		CHECK_EQ(stack.Size(), 1u);
		CHECK(stack.Top() == firstRaw);
		CHECK_EQ(alive, 1);

		// Seul l'écran du dessus est mis à jour.
		auto second = std::make_unique<FakeScreen>(&alive);
		FakeScreen *secondRaw = second.get();
		REQUIRE(stack.Push(std::move(second)));
		stack.Update(0.25);
		CHECK_EQ(secondRaw->updates, 1);
		CHECK_NEAR(secondRaw->lastDt, 0.25, 1e-9);
		CHECK_EQ(firstRaw->updates, 0);
		CHECK_FALSE(stack.WantsExit());
		secondRaw->m_exit = true;
		CHECK(stack.WantsExit());

		// Capacité atteinte : refus, l'écran refusé n'est pas conservé.
		CHECK_FALSE(stack.Push(std::make_unique<FakeScreen>(&alive)));
		CHECK_EQ(alive, 2);
		CHECK_EQ(stack.Size(), 2u);

		// Pop : OnExit puis destruction de l'écran du dessus.
		REQUIRE(stack.Pop());
		CHECK_EQ(secondRaw->exits, 1);
		CHECK_EQ(alive, 1);
		CHECK(stack.Top() == firstRaw);

		// Replace : sortie de l'ancien, entrée du nouveau.
		FakeScreen *thirdRaw = nullptr;
		{
			auto third = std::make_unique<FakeScreen>(&alive);
			thirdRaw = third.get();
			REQUIRE(stack.Replace(std::move(third)));
		}
		CHECK_EQ(firstRaw->exits, 1);
		CHECK_EQ(thirdRaw->enters, 1);
		CHECK_EQ(alive, 1);
		CHECK(stack.Top() == thirdRaw);

		stack.Clear();
		CHECK_EQ(thirdRaw->exits, 1);
		CHECK(stack.Empty());
		CHECK_EQ(alive, 0);
	}
	CHECK_EQ(alive, 0);

	// Une pile détruite avec des écrans appelle OnExit et libère tout.
	alive = 0;
	int totalExits = 0;
	{
		SceneStack stack;
		CHECK_EQ(stack.Capacity(), SceneStack::kDefaultCapacity);
		REQUIRE(stack.Push(std::make_unique<FakeScreen>(&alive, false, &totalExits)));
		CHECK_EQ(alive, 1);
	}
	CHECK_EQ(alive, 0);
	CHECK_EQ(totalExits, 1);
}
