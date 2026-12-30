#pragma once
/**
 * @file driver.hpp
 * @brief Méthodes `ui.*` d'une API : lire l'interface d'une application, la manipuler, la capturer.
 *
 * Les gestes passent par la file d'évènements de SDL, comme ceux de l'utilisateur : ce qui marche à la
 * souris marche ici, et ce qui est grisé ou caché derrière une boîte est refusé. Un geste occupe
 * quelques images ; la souris réelle est ignorée pendant ce temps et retrouve sa place ensuite.
 *
 * Chaque élément a une référence, à redonner telle quelle comme `target` :
 *
 * | Référence            | Désigne                                                     |
 * |----------------------|-------------------------------------------------------------|
 * | `transport.play`     | widget dont c'est l'identifiant                             |
 * | `mixer>2>0`          | 1ᵉʳ enfant du 3ᵉ enfant du widget `mixer`                   |
 * | `dock.tabs#tab2`     | partie d'un widget : `tab`, `title`, `row`, `header`, `close` |
 * | `popup#item3`        | élément du menu ouvert ; `popup#item3.1` dans son sous-menu |
 * | `titlebar#language`  | bouton de la barre de titre                                 |
 *
 * À défaut de référence, un `target` peut être le texte affiché, s'il désigne un seul élément.
 */
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <SDL3/SDL_events.h>

#include <app/application.hpp>
#include <remote/api.hpp>
#include <ui/retained.hpp>

namespace remote {

class UiDriver {
public:
	explicit UiDriver(app::Application &app) : m_app(app) {}

	/// Interface retenue de l'application ; `get` peut rendre nul (interface absente pour le moment).
	/// La dernière ajoutée est devant.
	void AddLayer(std::string name, std::function<ui::Ui *()> get) { m_layers.push_back({std::move(name), std::move(get)}); }
	/// Ajoute les méthodes `ui.*` à `api`.
	void Register(Api &api);

	/// À appeler avant la lecture des évènements (`Application::OnBeforeEvents`), après l'avance de l'API.
	void BeforeEvents();
	/// À appeler image dessinée (`Application::OnFrameDrawn`) : capture demandée.
	void FrameDrawn();
	/// Un geste est en cours.
	[[nodiscard]] bool Busy() const noexcept { return m_gestures > 0; }

	/// Texte pour le guide de l'application : comment se servir des méthodes `ui.*`.
	[[nodiscard]] static std::string_view Guide() noexcept;

	/// Attend que l'interface ait traité une modification faite par une autre méthode.
	[[nodiscard]] static Task Settle(int frames, Json result);

private:
	struct Layer {
		std::string name;
		std::function<ui::Ui *()> get;
	};
	/// Un élément visible ou non : widget, partie de widget ou bouton de la barre de titre.
	struct Element {
		std::string ref;
		ui::Ui *ui = nullptr;
		ui::Node *node = nullptr;
		std::optional<ui::WidgetPart> part;
		std::optional<app::Application::TitleButtonPlace> title;
		std::string label;		///< texte affiché, le sien ou celui de ses enfants
		sdl3::FRect visible{};	///< vide : caché ou hors de la zone visible
		bool enabled = true;
	};
	struct Walk {
		bool hidden = false;	 ///< éléments cachés aussi
		bool containers = false; ///< boîtes sans contenu propre aussi
		size_t rows = 60;		 ///< lignes au plus par liste
	};
	struct Pointer {
		uint8_t button = SDL_BUTTON_LEFT;
		SDL_Keymod mods = SDL_KMOD_NONE;
		int clicks = 1;
	};

	[[nodiscard]] std::vector<Element> Collect(const Walk &walk, const ui::Node *root = nullptr);
	void CollectNode(const Walk &walk, ui::Ui &ui, ui::Node &node, const std::string &ref, bool enabled, bool labelled, std::vector<Element> &out);
	void CollectParts(ui::Ui &ui, ui::Node &node, const std::string &ref, bool enabled, const Walk &walk, std::vector<Element> &out);
	[[nodiscard]] Result<Element, Error> Resolve(const std::string &target);
	[[nodiscard]] Json Describe(const Element &e);
	[[nodiscard]] static bool Seen(const Element &e) noexcept;
	/// Ce qui a changé d'important après un geste : menu, boîte de dialogue, messages, focus.
	[[nodiscard]] Json State();
	[[nodiscard]] Json WindowInfo();
	/// Point visé dans un élément, et refus s'il est caché, grisé ou recouvert.
	[[nodiscard]] Result<sdl3::FPoint, Error> Aim(const Element &e, const Json &at);
	[[nodiscard]] ui::Ui *PopupLayer();

	// Évènements simulés
	void Push(SDL_Event e);
	void PushMotion(sdl3::FPoint at, SDL_MouseButtonFlags held = 0);
	void PushButton(sdl3::FPoint at, uint8_t button, bool down, int clicks);
	void PushWheel(sdl3::FPoint at, float dx, float dy);
	void PushKey(SDL_Keycode key, SDL_Keymod mods, bool down);
	void PushModifiers(SDL_Keymod mods, bool down);
	void PushText(std::string text);

	// Gestes : coroutines d'une étape par image. `out` reçoit l'erreur ou reste vide.
	using Problem = std::optional<Error>;
	Task Ready();
	Task Approach(std::string target, Json at, std::shared_ptr<Element> element, std::shared_ptr<sdl3::FPoint> point, std::shared_ptr<Problem> problem);
	Task Press(sdl3::FPoint at, Pointer pointer);
	Task Click(std::string target, Json at, Pointer pointer);
	Task Drag(std::string from, Json fromAt, std::string to, Json toAt, std::vector<sdl3::FPoint> path, Pointer pointer, int frames);
	Task Scroll(std::string target, float dx, float dy, SDL_Keymod mods);
	Task Type(std::string target, std::string text, bool clear, bool submit);
	Task Keys(std::vector<std::pair<SDL_Keycode, SDL_Keymod>> chords, int repeat);
	Task Set(std::string target, Json value);
	Task Choose(std::string target, std::vector<std::string> path, bool open);
	Task WaitFor(double seconds, std::string target, std::string text, bool gone);
	Task Screenshot(std::string target, std::filesystem::path path, bool overwrite, int maxSize);
	[[nodiscard]] bool MouseHeld() const;

	app::Application &m_app;
	std::vector<Layer> m_layers;
	int m_gestures = 0;				   ///< gestes en cours : la souris réelle est ignorée
	std::deque<std::string> m_texts;   ///< textes des évènements déposés, vivants jusqu'à leur lecture
	bool m_capture = false;			   ///< capture demandée pour l'image en cours
	std::optional<sdl3::Surface> m_captured;
	double m_time = 0.0, m_lastPress = -1.0; ///< temps de l'interface : deux clics séparés ne font pas un double-clic
};

/// Couleurs, rectangles et points en JSON : `[x, y, w, h]` arrondis au pixel.
[[nodiscard]] Json RectJson(const sdl3::FRect &r);

/// Touche et modificateurs d'un raccourci écrit « Ctrl+Shift+Z », « F5 », « Enter ».
[[nodiscard]] std::optional<std::pair<SDL_Keycode, SDL_Keymod>> ParseKeys(std::string_view text);

/// Refuse un chemin de fichier inutilisable : relatif, dossier absent, ou fichier existant sans
/// `overwrite`.
[[nodiscard]] std::optional<Error> CheckOutputPath(const std::filesystem::path &path, bool overwrite);

} // namespace remote
