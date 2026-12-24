// Pile de scènes : propriété exclusive, transitions enter/exit.
#include "gamekit/scene.hpp"

namespace gamekit {

SceneStack::SceneStack(size_t capacity) : m_capacity(capacity == 0 ? 1 : capacity) { m_screens.reserve(m_capacity); }

SceneStack::~SceneStack() { Clear(); }

bool SceneStack::Push(std::unique_ptr<Screen> screen) {
	if (!screen || m_screens.size() >= m_capacity)
		return false;
	screen->OnEnter();
	m_screens.push_back(std::move(screen));
	return true;
}

bool SceneStack::Pop() {
	if (m_screens.empty())
		return false;
	m_screens.back()->OnExit();
	m_screens.pop_back();
	return true;
}

bool SceneStack::Replace(std::unique_ptr<Screen> screen) {
	if (!screen)
		return false;
	if (m_screens.empty())
		return Push(std::move(screen));
	m_screens.back()->OnExit();
	m_screens.back() = std::move(screen);
	m_screens.back()->OnEnter();
	return true;
}

void SceneStack::Clear() {
	while (!m_screens.empty()) {
		m_screens.back()->OnExit();
		m_screens.pop_back();
	}
}

void SceneStack::Update(double dt) {
	if (!m_screens.empty())
		m_screens.back()->Update(dt);
}

void SceneStack::Render(ui::Ui &ui, const sdl3::FRect &area) {
	if (!m_screens.empty())
		m_screens.back()->Render(ui, area);
}

bool SceneStack::WantsExit() const { return !m_screens.empty() && m_screens.back()->WantsExit(); }

} // namespace gamekit
