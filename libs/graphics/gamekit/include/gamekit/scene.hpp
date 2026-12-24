#pragma once
/**
 * @file scene.hpp
 * @brief Écrans et pile de scènes bornée.
 *
 * `Screen` ne dépend pas de `graphics.ui` dans son en-tête (déclarations anticipées) :
 * les tests de la pile restent purement logiques, sans fenêtre ni SDL initialisé.
 * `SceneStack` possède ses écrans (`unique_ptr`) et appelle `OnEnter`/`OnExit` à chaque
 * transition ; la capacité est réservée à la construction (pas d'allocation au push).
 */
#include <cstddef>
#include <memory>
#include <vector>

namespace sdl3 {
struct FRect;
}
namespace ui {
class Ui;
}

namespace gamekit {

class Screen {
public:
	virtual ~Screen() = default;

	virtual void OnEnter() {}
	virtual void OnExit() {}
	virtual void Update(double /*dt*/) {}
	virtual void Render(ui::Ui & /*ui*/, const sdl3::FRect & /*area*/) {}
	/// L'écran demande sa fermeture (la pile ne la fait pas automatiquement).
	[[nodiscard]] virtual bool WantsExit() const { return false; }
};

class SceneStack {
public:
	static constexpr size_t kDefaultCapacity = 8;

	explicit SceneStack(size_t capacity = kDefaultCapacity);
	~SceneStack();

	SceneStack(const SceneStack &) = delete;
	SceneStack &operator=(const SceneStack &) = delete;

	/// Empile `screen` (appelé `OnEnter`) ; faux si la capacité est atteinte.
	bool Push(std::unique_ptr<Screen> screen);
	/// Dépile l'écran du dessus (`OnExit`) ; faux si la pile est vide.
	bool Pop();
	/// Remplace l'écran du dessus (`OnExit` puis `OnEnter`) ; empile si la pile est vide.
	bool Replace(std::unique_ptr<Screen> screen);
	/// Dépile tous les écrans (`OnExit` pour chacun).
	void Clear();

	/// Met à jour uniquement l'écran du dessus.
	void Update(double dt);
	/// Dessine uniquement l'écran du dessus.
	void Render(ui::Ui &ui, const sdl3::FRect &area);

	[[nodiscard]] Screen *Top() noexcept { return m_screens.empty() ? nullptr : m_screens.back().get(); }
	[[nodiscard]] const Screen *Top() const noexcept { return m_screens.empty() ? nullptr : m_screens.back().get(); }
	[[nodiscard]] bool WantsExit() const;
	[[nodiscard]] bool Empty() const noexcept { return m_screens.empty(); }
	[[nodiscard]] size_t Size() const noexcept { return m_screens.size(); }
	[[nodiscard]] size_t Capacity() const noexcept { return m_capacity; }

private:
	std::vector<std::unique_ptr<Screen>> m_screens;
	size_t m_capacity;
};

} // namespace gamekit
