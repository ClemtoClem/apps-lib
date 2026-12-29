// Pile de scènes : push/pop/replace, capacité, appels enter/exit et propriété.
#include <cpp-maker/test.hpp>

#include <memory>

#include <gamekit/scene.hpp>

using namespace gamekit;

namespace {

/// Appels reçus par un écran, tenus hors de lui : la pile détruit l'écran avant que le test ne les lise.
struct Calls {
	int alive = 0;
	int enters = 0;
	int exits = 0;
	int updates = 0;
	double lastDt = 0.0;
};

struct FakeScreen : Screen {
	explicit FakeScreen(Calls &calls) : m_calls(calls) { ++m_calls.alive; }
	~FakeScreen() override { --m_calls.alive; }

	void OnEnter() override { ++m_calls.enters; }
	void OnExit() override { ++m_calls.exits; }
	void Update(double dt) override {
		++m_calls.updates;
		m_calls.lastDt = dt;
	}
	[[nodiscard]] bool WantsExit() const override { return m_exit; }

	Calls &m_calls;
	bool m_exit = false;
};

} // namespace

TEST(SceneStack_PushPopReplace) {
	Calls first, second, third, refused;
	{
		SceneStack stack(2);
		CHECK(stack.Empty());
		CHECK_EQ(stack.Size(), 0u);
		CHECK_EQ(stack.Capacity(), 2u);
		CHECK(stack.Top() == nullptr);
		CHECK_FALSE(stack.Pop());
		CHECK_FALSE(stack.Replace(nullptr));

		REQUIRE(stack.Push(std::make_unique<FakeScreen>(first)));
		const Screen *const firstScreen = stack.Top();
		CHECK_EQ(first.enters, 1);
		CHECK_EQ(stack.Size(), 1u);
		CHECK_EQ(first.alive, 1);

		// Seul l'écran du dessus est mis à jour.
		auto screen = std::make_unique<FakeScreen>(second);
		FakeScreen *const secondScreen = screen.get();
		REQUIRE(stack.Push(std::move(screen)));
		CHECK(stack.Top() == secondScreen);
		stack.Update(0.25);
		CHECK_EQ(second.updates, 1);
		CHECK_NEAR(second.lastDt, 0.25, 1e-9);
		CHECK_EQ(first.updates, 0);
		CHECK_FALSE(stack.WantsExit());
		secondScreen->m_exit = true;
		CHECK(stack.WantsExit());

		// Capacité atteinte : refus, l'écran refusé n'est pas conservé.
		CHECK_FALSE(stack.Push(std::make_unique<FakeScreen>(refused)));
		CHECK_EQ(refused.alive, 0);
		CHECK_EQ(refused.enters, 0);
		CHECK_EQ(stack.Size(), 2u);

		// Pop : OnExit puis destruction de l'écran du dessus.
		REQUIRE(stack.Pop());
		CHECK_EQ(second.exits, 1);
		CHECK_EQ(second.alive, 0);
		CHECK_EQ(first.alive, 1);
		CHECK(stack.Top() == firstScreen);

		// Replace : sortie de l'ancien, entrée du nouveau.
		REQUIRE(stack.Replace(std::make_unique<FakeScreen>(third)));
		CHECK_EQ(first.exits, 1);
		CHECK_EQ(first.alive, 0);
		CHECK_EQ(third.enters, 1);
		CHECK_EQ(third.alive, 1);
		CHECK_EQ(stack.Size(), 1u);

		stack.Clear();
		CHECK_EQ(third.exits, 1);
		CHECK_EQ(third.alive, 0);
		CHECK(stack.Empty());
	}

	// Une pile détruite avec des écrans appelle OnExit et libère tout.
	Calls last;
	{
		SceneStack stack;
		CHECK_EQ(stack.Capacity(), SceneStack::kDefaultCapacity);
		REQUIRE(stack.Push(std::make_unique<FakeScreen>(last)));
		CHECK_EQ(last.alive, 1);
	}
	CHECK_EQ(last.alive, 0);
	CHECK_EQ(last.exits, 1);
}
