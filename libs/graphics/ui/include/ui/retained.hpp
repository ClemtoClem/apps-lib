#pragma once
/**
 * @file retained.hpp
 * @brief Hôte d'une interface retenue : montage de l'arbre, feuilles CSS,
 *        affichage automatique (style → mise en page → rendu → hit-test).
 *
 * L'application construit son arbre avec `ui::WidgetBuilder` (builder.hpp),
 * le monte une fois via `Root(...)`, charge ses feuilles avec `Sheet(...)`,
 * puis appelle simplement `Present(input, dt)` chaque image : le style est
 * résolu (CSS + inline), la mise en page flex/grid est calculée, et chaque
 * widget est dessiné automatiquement — y compris les widgets au contenu
 * personnalisé (`ui::Custom`), dont le callback reçoit la boîte de contenu du
 * parent déjà bornée par le clip rect.
 */
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <sdl3/render/canvas.hpp>

#include "builder.hpp"
#include "css.hpp"
#include "cursor.hpp"
#include "i18n.hpp"
#include "inspect.hpp"
#include "ui.hpp"

namespace sdl3 { class EventsManager; }

namespace ui {

/// Couleurs par défaut du rendu retenu (identiques à celles d'avant les thèmes).
[[nodiscard]] Theme DefaultRetainedTheme();

/// Hachage FNV-1a incrémental : clé de `Ui::Rebuild` à partir des données qui changent la structure.
struct Signature {
	uint64_t value = 1469598103934665603ull;
	template <typename T> Signature &Add(const T &v) {
		value = (value ^ uint64_t(std::hash<T>{}(v))) * 1099511628211ull;
		return *this;
	}
};

class Ui {
public:
	explicit Ui(sdl3::Canvas &canvas, sdl3::EventsManager &events) : m_canvas(&canvas), m_events(&events) {}

	/// Ajoute une feuille de style globale (portée : la racine).
	void Sheet(StyleSheetPtr sheet) {
		m_sheets.push_back(std::move(sheet));
		m_styleDirty = m_indexStale = true;
	}
	/// Retire toutes les feuilles globales (changement de thème : puis `Sheet(...)`).
	void ClearSheets() noexcept {
		m_sheets.clear();
		m_styleDirty = m_indexStale = true;
	}
	/// Couleurs du rendu des widgets que le CSS ne décrit pas (pistes, sélections,
	/// menus, popups, en-têtes de tableau…) : celles du thème de l'interface.
	void SetTheme(const Theme &theme) {
		m_theme = theme;
		m_styleDirty = true;
	}
	[[nodiscard]] const Theme &GetTheme() const noexcept { return m_theme; }
	/// Traduit les widgets par leur identifiant (`.Id("clé")`) : texte, `clé.placeholder`,
	/// `clé.tooltip`, `clé.N` (onglets, options, en-têtes de tableau, titres de menus), `clé.N.M` (items de menus),
	/// réappliqués quand le traducteur change (`Translator::Version`). nullptr : textes des sources.
	/// `textKeys` : un texte, une infobulle ou une option qui est lui-même une clé du catalogue
	/// (`Text("jeu.titre")`) est traduit aussi, sans identifiant.
	void SetTranslator(const Translator *translator, bool textKeys = false) noexcept {
		m_translator = translator;
		m_textKeys = textKeys;
		m_i18nVersion = 0;
		m_layoutDirty = true;
	}

	/// Associe l'interface à une fenêtre SDL : les entrées (souris, clavier, molette)
	/// sont alors filtrées pour ne provenir que de cette fenêtre — les évènements des
	/// autres fenêtres (multi-fenêtres) sont ignorés. 0 (défaut) : toutes les fenêtres.
	void SetWindow(sdl3::WindowID window) noexcept { m_window = window; }
	[[nodiscard]] sdl3::WindowID Window() const noexcept { return m_window; }
	/// Vrai si le clavier s'adresse à cette fenêtre.
	[[nodiscard]] bool KeyboardActive() const noexcept { return m_window == 0 || (m_events && m_events->WindowFocused(m_window)); }
	/// Vrai si la souris est au-dessus de cette fenêtre.
	[[nodiscard]] bool MouseActive() const noexcept { return m_window == 0 || (m_events && m_events->MouseOverWindow(m_window)); }

	/// Remplace l'arbre de widgets (à appeler une fois, ou quand la structure
	/// change ; les feuilles et l'état sont conservés).
	void Root(WidgetBuilder builder);
	/// Reconstruit l'arbre avec `build()` seulement quand `key` (signature des données
	/// affichées : révision, sélection…) change ou qu'il n'y a pas encore d'arbre. L'état
	/// d'interaction est conservé comme pour `Root`, ainsi que le style et la mise en page des
	/// widgets restés identiques (seules leurs valeurs ont changé). Vrai si l'arbre a été reconstruit.
	template <typename Build> bool Rebuild(uint64_t key, Build &&build) {
		if (!NeedsRebuild(key))
			return false;
		m_rootKey = key;
		m_stale = false;
		Root(std::forward<Build>(build)());
		return true;
	}
	/// Vrai si `Rebuild(key, …)` reconstruirait : évite de préparer des données pour rien.
	[[nodiscard]] bool NeedsRebuild(uint64_t key) const noexcept { return !m_root || m_stale || key != m_rootKey; }
	/// Oublie la signature : le prochain `Rebuild` reconstruit (thème, langue changés…).
	void Invalidate() noexcept { m_stale = true; }
	/// Hauteur du contenu de la racine (dernière mise en page) ; 0 avant le premier affichage.
	[[nodiscard]] float ContentHeight() const;
	/// Affiche l'interface dans le flux d'un contexte immédiat : zone de la largeur de sa
	/// colonne et de la hauteur du contenu, le curseur du contexte avançant d'autant.
	void PresentInline(Context &ctx);

	/// Affiche l'interface : résout les styles, calcule la mise en page,
	/// dessine, met à jour le survol et les clics. L'entrée vient de
	/// `sdl3::EventsManager` (déjà alimenté par `Poll()`).
	void Present(float dt);

	/// Comme Present, mais borne la racine à `viewport` (utile pour intégrer un
	/// sous-arbre retenu dans une zone de l'interface existante).
	void Present(float dt, const sdl3::FRect &viewport);

	// ── Interface Begin / Render / End (intégration en trois temps) ──────────
	/// Prépare l'image : mémorise l'entrée (à appeler avant `Render`).
	void Begin(float dt);
	/// Affiche l'interface retenue (à appeler entre `Begin` et `End`).
	void Render();
	/// Clôt l'image.
	void End();

	/// Retrouve un widget par son identifiant (`Id("...")` dans le builder).
	[[nodiscard]] Widget Find(std::string_view id) const;
	/// Donne le focus clavier au widget `id` (s'il est visible et focusable). Vrai si trouvé.
	bool Focus(std::string_view id);
	/// Vrai si un widget retenu a le focus clavier (champ de saisie, bouton…).
	[[nodiscard]] bool HasKeyboardFocus() const noexcept { return m_focus != nullptr || m_selNode != nullptr; }
	/// Vrai si le widget `id` a le focus clavier.
	[[nodiscard]] bool HasFocus(std::string_view id) const noexcept { return m_focus && m_focus->id == id; }
	/// Vrai si une saisie de texte est en cours (champ, éditeur, nombre tapé) — pas un simple bouton focalisé.
	[[nodiscard]] bool Typing() const noexcept;
	/// Pendant une saisie, réserve le clavier auprès du contexte immédiat (`Context::WantsKeyboard`) :
	/// les raccourcis des panneaux immédiats voisins ne se déclenchent pas.
	void SetClaimsKeyboard(bool on) noexcept { m_claimsKeyboard = on; }
	/// Retire le focus clavier (avant une capture de raccourci par exemple).
	void ClearFocus() noexcept { m_focus = nullptr; }
	/// Remplace ciblé : reconstruit uniquement le sous-arbre du widget `id` avec `replacement`
	/// (sans toucher au reste de l'arbre). L'état d'interaction (défilement, saisie, section
	/// ouverte, sélection d'arbre…) est reporté par identifiant. Vrai si `id` a été trouvé.
	bool Patch(std::string_view id, WidgetBuilder replacement);

	/// Statistiques du dernier rendu : nœuds visités, rendus et écartés (hors zone visible).
	struct RenderStats {
		size_t visited = 0;  ///< nœuds visibles examinés
		size_t rendered = 0; ///< nœuds effectivement dessinés
		size_t culled = 0;   ///< sous-arbres écartés car hors de la zone visible
		size_t restyled = 0; ///< styles recalculés (0 : rien n'a changé)
		bool laidOut = false; ///< la mise en page a été refaite
	};
	[[nodiscard]] RenderStats LastRenderStats() const noexcept { return m_renderStats; }

	/// Taille de police de référence de la racine (unité `rem`).
	void SetRootFontSize(float px) noexcept {
		m_layoutDirty = m_layoutDirty || px != m_rootFontSize;
		m_rootFontSize = px;
	}
	/// Contexte immédiat utilisé par les feuilles `Custom(std::function<void(Context&)>)`.
	void SetImmediateContext(Context *ctx) noexcept { m_immediate = ctx; }
	[[nodiscard]] sdl3::Canvas &Canvas() const noexcept { return *m_canvas; }
	[[nodiscard]] float Width() const noexcept { return m_canvas->Width(); }
	/// Souris dans le repère de l'interface (dernière image présentée).
	[[nodiscard]] bool ShiftHeld() const noexcept { return KeyboardActive() && m_events && m_events->Shift(); }
	[[nodiscard]] sdl3::FPoint PointerPosition() const noexcept { return {m_mouseX, m_mouseY}; }
	[[nodiscard]] float Height() const noexcept { return m_canvas->Height(); }

	/// Vrai si le pointeur est au-dessus d'un widget (et non du fond).
	[[nodiscard]] bool OverWidget() const noexcept { return m_hovered != nullptr; }

	/// Donnée transportée par le glisser-déposer en cours ; vide si aucun.
	[[nodiscard]] std::string_view DragPayload() const noexcept { return m_dragActive && m_dragMoved && m_dragSource ? std::string_view(m_dragSource->dragDrop.payload) : std::string_view{}; }
	/// Vrai tant qu'un widget garde le pointeur (`CapturePointer`) ou qu'un curseur est tenu.
	[[nodiscard]] bool Dragging() const noexcept { return m_capture != nullptr || m_pressed != nullptr; }

	/// Force le curseur système (par ex. `SystemCursor::WAIT` pendant un
	/// chargement) ; il remplace la sélection automatique jusqu'au prochain appel.
	void SetCursor(sdl3::SystemCursor cursor) noexcept { m_cursorOverride = Some(cursor); }
	/// Rétablit la sélection automatique du curseur (survol, redimensionnement…).
	void ClearCursor() noexcept { m_cursorOverride = NONE; }
	/// Curseur système que cette interface a demandé à la dernière image ; `DEFAULT` si rien n'est
	/// survolé ni tenu, vide pour un curseur image.
	[[nodiscard]] std::optional<sdl3::SystemCursor> Cursor() const noexcept {
		return m_imageCursor ? std::nullopt : std::optional(m_cursor.Requested().value_or(sdl3::SystemCursor::DEFAULT));
	}

	/// Désactive toute interaction (survol, clic, défilement) tout en conservant
	/// le dessin — utilisé par un modal pour « geler » l'interface en arrière-plan.
	void SetBlocked(bool on) noexcept { m_blocked = on; }
	/// Ignore la navigation/validation à la manette (souris et clavier restent actifs),
	/// par exemple pendant la capture d'un bouton de manette dans les réglages.
	void SetGamepadBlocked(bool on) noexcept {
		if (m_gamepadBlocked && !on)
			m_padResync = true; // ignore une direction encore maintenue à la fin de la capture
		m_gamepadBlocked = on;
	}
	[[nodiscard]] bool Blocked() const noexcept { return m_blocked; }
	/// Une liste déroulante ou un menu est ouvert : quand plusieurs `Ui` se partagent la fenêtre,
	/// présenter celle-ci en dernier et bloquer les autres.
	[[nodiscard]] bool PopupOpen() const noexcept { return m_openCombo || m_openMenuBar; }

	/// Ouvre en `at` le menu contextuel (`ContextMenu`) du widget `id`, sans clic droit : bouton dessiné
	/// ailleurs, touche… Faux si le widget est absent ou n'a pas de menu.
	bool OpenMenu(std::string_view id, sdl3::FPoint at);
	/// Boîte du widget dont le menu est ouvert ; encore valable dans l'action de l'élément choisi, qui
	/// peut y accrocher une bulle (`.Anchor`). À défaut, la position de la souris.
	[[nodiscard]] sdl3::FRect MenuOwnerBounds() const noexcept;
	/// Vrai si le menu du widget `id` est ouvert.
	[[nodiscard]] bool MenuOpen(std::string_view id) const noexcept { return m_openMenuBar && m_openMenuBar->id == id; }

	/// Affiche une notification non-modale (toast) en bas de l'interface, qui
	/// disparaît après `seconds` (3 s par défaut). `color` teinte la barre et la
	/// bordure ; vide → couleur d'accent du thème.
	void Notify(std::string text, Color color = {}, float seconds = 3.f);

	/// Textes des notifications affichées, de la plus ancienne à la plus récente.
	[[nodiscard]] std::vector<std::string> Notifications() const;

	// ── Inspection (lecteur d'écran, essais, pilotage : `ui/inspect.hpp`) ─────
	/// Racine de l'arbre monté ; nul avant `Root`.
	[[nodiscard]] Node *RootNode() const noexcept { return m_root.get(); }
	/// Parties d'un widget composé, `first` et `limit` bornant les lignes d'une liste ou d'un tableau.
	[[nodiscard]] std::vector<WidgetPart> Parts(Node &node, size_t first = 0, size_t limit = SIZE_MAX);
	/// Options de la liste déroulante ouverte, ou éléments du menu ouvert et de son sous-menu.
	[[nodiscard]] std::vector<WidgetPart> PopupParts();
	/// Widget dont la liste déroulante ou le menu est ouvert ; nul sinon.
	[[nodiscard]] Node *PopupOwner() const noexcept { return m_openCombo ? m_openCombo : m_openMenuBar; }
	/// Partie de `node` réellement visible : rognée par ses ancêtres, vide s'il est masqué, replié ou
	/// hors de l'onglet actif.
	[[nodiscard]] sdl3::FRect VisibleBounds(const Node &node) const;
	/// Widget qui recevrait un clic en (x, y), menus ouverts mis à part ; nul s'il n'y en a pas.
	/// `inactive` : les widgets désactivés comptent aussi.
	[[nodiscard]] Node *NodeAt(float x, float y, bool inactive = false);
	/// Fait défiler les conteneurs pour montrer `node`, ou sa partie `part`. Vrai si quelque chose a
	/// bougé : les places sont à relire après l'image suivante.
	bool Reveal(Node &node, const WidgetPart *part = nullptr);

private:
	bool m_claimsKeyboard = false;
	struct Toast {
		std::string text;
		Color color{0, 0, 0, 0}; ///< teinte (vide → accent du thème)
		float remaining = 0.f;    ///< secondes restantes
		float duration = 0.f;     ///< durée totale (fondu)
	};
	void TickToasts(float dt);
	void RenderToasts();
	struct LayoutContext {
		float viewportW = 0.f, viewportH = 0.f;
		float rootFontSize = 14.f;
		/// La boîte reçue a déjà la taille du nœud (répartition flex : base, pourcentage,
		/// agrandissement et rétrécissement compris) : `width` / `height` ne s'y appliquent plus.
		bool sizedW = false, sizedH = false;
	};

	/// Relève l'état des widgets visibles : pseudo-classes, animations, et empreinte de tout ce
	/// que lit la mise en page. Vrai si le sous-arbre contient une fenêtre flottante visible.
	bool Refresh(Node &node, uint64_t &layoutKey);
	/// Recalcule le style des nœuds modifiés, et de leurs enfants s'ils en dépendent.
	void UpdateStyles(Node &node, const Node *parent, bool force);
	/// Lignes affichées d'un texte enroulé ou tronqué, gardées d'une image à l'autre.
	[[nodiscard]] const std::vector<std::string> &DisplayLines(Node &node, float width, float size, sdl3::CanvasFont font);
	/// Reporte les nœuds suivis (survol, focus, glissé…) sur l'arbre qui les remplace.
	void FollowNodes(const std::unordered_map<const Node *, Node *> &moved);
	/// Relève les nœuds liés à des variables et ceux qui écoutent un changement d'état.
	void IndexActiveNodes();
	void ResolveStyle(Node &node, const Node *parent, const ComputedStyle *parentStyle, bool isRoot);
	/// L'interface retenue bloque-t-elle l'entrée ? (modal visible, menu/ComboBox
	/// ouvert, ou `SetBlocked`) — propagé au contexte immédiat lié.
	[[nodiscard]] bool IsBlocking() const;
	void LayoutNode(Node &node, const sdl3::FRect &content, const LayoutContext &ctx);
	/// Nœud `position: absolute` : taille et place dans `container` (boîte de remplissage du parent).
	void LayoutPositioned(Node &node, const sdl3::FRect &container, const LayoutContext &ctx);
	void RenderNode(Node &node);
	/// Champ de saisie (LineEdit, TextArea) : sélection, texte, curseur, défilement.
	void DrawEditableText(Node &node, const ComputedStyle &c, float size, sdl3::CanvasFont font, bool multiline);
	void HandleWidgetInput(Node &node, Node *hit, Node *pressed);
	/// Navigation à la manette : croix/stick gauche déplace le focus, Sud valide.
	bool GamepadNavigate(float dt);
	/// Active le widget au focus (bouton, ligne cliquable, interrupteur, etc.).
	bool ActivateFocused();
	/// Liste des widgets focusables visibles dans l'ordre de l'arbre.
	void CollectVisibleFocusable(Node &node, std::vector<Node *> &out);
	/// Widget visible le plus en avant ; `inactive` : les widgets désactivés comptent aussi.
	void HitTest(Node &node, float x, float y, Node *&hit, bool inactive = false);
	/// Pose (ou retire, `tr` nul) les traductions sur `node` et sa descendance.
	void ApplyTranslations(Node &node, const Translator *tr);
	/// Affiche la tooltip du widget survolé (au premier plan, à la souris).
	void RenderTooltip(Node &tip, float mouseX, float mouseY);
	/// Affiche le menu déroulant d'un ComboBox ouvert (au premier plan).
	void RenderComboPopup(Node &combo, float mouseX, float mouseY);
	/// Boîte de la liste déroulante : sous le champ, ou au-dessus s'il manque de place.
	[[nodiscard]] sdl3::FRect ComboPopupRect(const Node &combo) const;
	/// Affiche le menu déroulant d'une MenuBar ouverte (au premier plan).
	void RenderMenuPopup(Node &bar, float mouseX, float mouseY);
	/// Boîte du menu déroulant ouvert d'une MenuBar, ou d'un menu contextuel (au point du clic).
	[[nodiscard]] sdl3::FRect MenuPopupRect(const Node &owner);
	/// Boîte du sous-menu d'un item (`item.children` non vide), alignée sur sa ligne.
	[[nodiscard]] sdl3::FRect SubMenuRect(const Node &owner, const MenuItem &item, float itemY);
	/// Item de la liste `items` sous l'ordonnée `my` dans la boîte `popup`, ou -1.
	[[nodiscard]] static int MenuItemAt(const std::vector<MenuItem> &items, const sdl3::FRect &popup, float my, float itemH);
	/// Ordonnée (top, relative à `popup.y`) de l'item `index` de la liste `items`.
	[[nodiscard]] static float MenuItemY(const std::vector<MenuItem> &items, int index, float itemH);

	sdl3::Canvas *m_canvas;
	sdl3::EventsManager *m_events = nullptr; ///< entrée mémorisée (Begin / Present)
	Context *m_immediate = nullptr; ///< contexte immédiat (feuilles Custom)
	sdl3::WindowID m_window = 0; ///< fenêtre associée (0 : toutes) — filtre les entrées
	NodePtr m_root;
	uint64_t m_rootKey = 0; ///< signature du dernier `Rebuild`
	bool m_stale = false;   ///< `Invalidate` : reconstruction forcée au prochain `Rebuild`
	std::unordered_map<std::string, NodePtr> m_index; ///< identifiant → nœud (Find O(1))
	std::vector<StyleSheetPtr> m_sheets;
	Theme m_theme = DefaultRetainedTheme();
	sdl3::FRect m_viewport{}; ///< zone de l'interface (clip des fenêtres flottantes)
	const Translator *m_translator = nullptr;
	bool m_textKeys = false;	///< les textes des sources peuvent être des clés
	uint64_t m_i18nVersion = 0; ///< version du traducteur appliquée (0 : à refaire)
	bool m_i18nApplied = false; ///< des traductions ont été posées (à retirer sans traducteur)
	float m_rootFontSize = 14.f;
	Node *m_hovered = nullptr;
	Node *m_pressed = nullptr;
	Node *m_clicked = nullptr;	///< widget cliqué cette image
	Node *m_joystick = nullptr; ///< joystick tenu
	Node *m_capture = nullptr;	///< widget qui garde le pointeur (`capturePointer`)
	sdl3::MouseButton m_captureButton = sdl3::MouseButton::Left;
	// Appuis rapprochés au même endroit : double et triple clics (`PointerEvent::clicks`).
	int m_clickCount = 0;
	double m_pressTime = -1.0;
	float m_pressX = 0.f, m_pressY = 0.f;
	sdl3::MouseButton m_pressButton = sdl3::MouseButton::Left;
	float m_knobY = 0.f, m_knobValue = 0.f; ///< cadran : ordonnée précédente, valeur non arrondie
	/// Pastille du glisser-déposer et cadre de la cible survolée.
	void RenderDrag();
	/// Widget lié à des variables de l'application, et leurs valeurs lues au début de l'image :
	/// elles disent à la fin qui, du widget ou d'un rappel de l'application, les a changées.
	struct Bound {
		Node *node = nullptr;
		float value = 0.f;
		bool checked = false;
		int index = 0;
		std::string text;
	};
	std::vector<Bound> m_bound;
	std::vector<Node *> m_watched; ///< widgets avec un callback de visibilité, d'activation ou de taille
	bool m_indexStale = true;	   ///< arbre changé : listes ci-dessus à refaire
	bool m_ancestorStates = false; ///< une règle CSS dépend de l'état d'un ancêtre
	bool m_styleDirty = true;	   ///< thème ou feuilles changés : tous les styles à refaire
	bool m_layoutDirty = true;
	bool m_layoutSettling = false; ///< une mise en page de plus après un changement
	uint64_t m_layoutKey = 0;	   ///< empreinte de la dernière mise en page
	bool m_blocked = false;
	bool m_gamepadBlocked = false;
	Node *m_focus = nullptr;      ///< widget au focus clavier (champ de saisie…)
	float m_padRepeat = 0.f;      ///< délai avant répétition de la navigation manette
	int m_padDirX = 0, m_padDirY = 0; ///< direction manette de l'image précédente
	bool m_padResync = false;     ///< attend le relâchement après une capture bloquée
	// Widgets survolé / au focus à l'image précédente (callbacks OnMouseEnter/Leave,
	// OnGainFocus/OnLoseFocus) — remis à zéro au remontage de l'arbre.
	Node *m_prevHovered = nullptr;
	Node *m_prevFocus = nullptr;
	Option<sdl3::SystemCursor> m_cursorOverride; ///< curseur forcé (NONE : automatique)
	/// Texture d'une icône image. L'image est suivie sans être retenue : une fois libérée, son adresse
	/// peut servir à une autre, que l'on ne doit pas dessiner avec l'ancienne texture.
	struct ImageTexture {
		std::weak_ptr<const Image> image;
		sdl3::Texture texture;
	};
	std::unordered_map<const Image *, ImageTexture> m_textures;
	std::unordered_map<const SDL_Surface *, sdl3::Cursor> m_cursors;   ///< cache Surface → Cursor
	bool m_imageCursor = false; ///< la demande en cours est une image de `m_cursors`
	CursorClaim m_cursor;		///< demande auprès des autres interfaces (détruite avant `m_cursors`)
	/// Choisit et demande le curseur de l'image : widget tenu, sinon survolé, sinon rien.
	void UpdateCursor(bool down);
	/// Curseur du geste que commencerait (ou que poursuit, `held`) un appui sur le widget ;
	/// `DEFAULT` s'il n'y répond pas à cet endroit.
	[[nodiscard]] sdl3::SystemCursor CursorOf(Node &n, bool held) const;
	/// Idem sur la liste déroulante ou le menu ouvert.
	[[nodiscard]] sdl3::SystemCursor PopupCursor() const;
	/// Texture GPU d'une surface (créée et mise en cache à la demande).
	[[nodiscard]] sdl3::Texture *TextureFor(const std::shared_ptr<Image> &image);
	/// Dessine l'icône du nœud (image custom sinon glyphe de police), centrée dans `r`.
	void DrawWidgetIcon(const Node &node, const sdl3::FRect &r, Color color, float size);
	Node *m_openCombo = nullptr;  ///< ComboBox ouvert (menu déroulant)
	sdl3::FRect m_comboPopup{};     ///< boîte du menu déroulant ouvert
	Node *m_openMenuBar = nullptr; ///< MenuBar avec un menu déroulant ouvert
	sdl3::FRect m_menuPopup{};      ///< boîte du menu déroulant ouvert
	sdl3::FRect m_subMenuPopup{};   ///< boîte du sous-menu ouvert (le cas échéant)
	// Menu : délais d'intention au survol (transition) + triangle de sécurité.
	int m_menuHover = -1;          ///< titre de menu survolé (bascule en attente)
	float m_menuHoverTime = 0.f;   ///< durée de survol continu du titre
	int m_menuItemHover = -1;      ///< item survolé dans le menu ouvert
	float m_menuItemTime = 0.f;    ///< durée de survol continu de l'item
	float m_menuPrevX = 0.f, m_menuPrevY = 0.f; ///< position souris de l'image précédente
	float m_menuHoverDelay = 0.25f;  ///< délai avant bascule de menu au survol
	float m_submenuDelay = 0.20f;    ///< délai avant ouverture d'un sous-menu au survol
	Node *m_bringToFront = nullptr; ///< fenêtre flottante à amener au premier plan
	Node *m_dragSource = nullptr;   ///< source du glisser-déposer en cours
	bool m_dragActive = false;      ///< glisser-déposer en cours
	bool m_dragMoved = false;		///< la souris a quitté le point d'appui (sinon : simple clic)
	Node *m_scrollDrag = nullptr;   ///< barre de défilement glissée (nœud conteneur)
	// Champ numérique (SpinBox) : glissé horizontal pour ajuster, clic pour taper la valeur.
	Node *m_numberEdit = nullptr;   ///< champ numérique en saisie clavier (texte dans `node.text`)
	float m_numberDragX = 0.f, m_numberDragValue = 0.f; ///< début du glissé (souris, valeur)
	bool m_numberDragMoved = false; ///< le glissé a dépassé le seuil (pas de saisie au relâchement)
	/// Valide (`commit`) ou abandonne la saisie du champ numérique en cours.
	void EndNumberEdit(bool commit);
	float m_scrollGrab = 0.f;       ///< position de la souris dans le curseur au début du glissé
	bool m_scrollDragVertical = true; ///< barre glissée : verticale ou horizontale
	float m_mouseX = 0.f, m_mouseY = 0.f; ///< position de la souris (logique, image courante)
	float m_pendingDt = 0.f;
	float m_dt = 0.f;                  ///< durée de l'image courante (répétition des flèches)
	double m_time = 0;               ///< temps accumulé (double-clic)
	void SelectRow(Node &n, int row);
	Node *m_lastClickNode = nullptr; ///< dernier nœud cliqué (double-clic)
	Node *m_selNode = nullptr;		 ///< texte statique sélectionné (copie)
	bool m_selDragging = false;		 ///< sélection à la souris en cours
	Node *m_textClickNode = nullptr; ///< double-clic dans un texte (mot)
	double m_textClickTime = -1.0;
	/// Position dans le texte (affiché) du point (x, y), d'après la géométrie du dernier rendu.
	[[nodiscard]] size_t TextHit(const Node &node, std::string_view shown, float x, float y) const;
	/// Idem pour un éditeur de code (géométrie de `LayoutCode`).
	[[nodiscard]] size_t CodeHitOf(const Node &node, float x, float y) const;
	double m_lastClickTime = 0;      ///< instant du dernier clic

	std::vector<Toast> m_toasts;    ///< notifications non-modales actives
	RenderStats m_renderStats{};    ///< statistiques du dernier rendu
	sdl3::FRect m_renderClip{};     ///< clip courant du rendu (culling des widgets hors zone)
};

} // namespace ui
