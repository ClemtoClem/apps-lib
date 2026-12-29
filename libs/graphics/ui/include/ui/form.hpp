#pragma once
/**
 * @file form.hpp
 * @brief Formulaire retenu décrit à chaque image : l'application énonce ses champs dans l'ordre et lit
 *        aussitôt leurs changements ; les widgets, eux, viennent de la fabrique (`WidgetBuilder`) et ne
 *        sont reconstruits que lorsque la structure change. Pour les inspecteurs et les barres d'outils
 *        dont le contenu dépend de l'état d'un document.
 *
 * @code
 * ui::Form f(ui);
 * // … à chaque image :
 * f.Begin();
 * f.BeginScroll("body");
 * f.Section(icon, "Matière");
 * if (f.SliderFloat("Dureté", hardness, 0.f, 50.f)) document.Changed();
 * f.Row({1, 1});
 * if (f.Button("Enregistrer", document.dirty)) document.Save();
 * if (f.Button("Annuler")) document.Undo();
 * f.EndScroll();
 * f.End(dt, area);
 * @endcode
 *
 * Un libellé peut porter un identifiant (« Taille##corps ») quand il se répète ou qu'il change.
 */
#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "retained.hpp"

namespace ui {

class Form {
public:
	explicit Form(Ui &ui) : m_ui(&ui) {}

	void Begin();
	/// Met les widgets à jour et les présente dans `area` (les surfaces `Canvas` y sont dessinées).
	void End(float dt, const sdl3::FRect &area);
	[[nodiscard]] Ui &Host() const noexcept { return *m_ui; }

	// ── Identité ──
	void PushId(std::string_view id);
	void PushId(uint64_t id);
	void PopId();

	// ── Disposition ──
	/// Corps défilant ; les champs qui suivent y entrent jusqu'à `EndScroll`.
	void BeginScroll(std::string_view id);
	void EndScroll();
	/// Corps à la hauteur de ses champs, sans défilement (réglages sous une surface).
	void BeginBody();
	void EndBody();
	/// Barre d'outils : champs côte à côte, à leur largeur, retour à la ligne si elle est trop étroite.
	void BeginBar();
	void EndBar();
	/// Colonnes côte à côte, à remplir par `BeginColumn(largeur)` (0 : la place restante).
	void BeginColumns();
	void BeginColumn(float width = 0.f);
	void EndColumn();
	void EndColumns();
	/// Section repliable : contient les champs suivants, jusqu'à la prochaine ou la fin du conteneur.
	void Section(char32_t icon, std::string_view title, bool open = true);
	/// Champs en retrait, reliés par un filet (contenu d'un objet, d'un élément de liste).
	void BeginGroup();
	void EndGroup();
	/// Les prochains champs se partagent une ligne, selon ces poids ; 0 : largeur naturelle ;
	/// négatif : largeur fixe, en pixels (colonne d'intitulés alignés).
	void Row(std::span<const float> weights);
	void Row(std::initializer_list<float> weights) { Row(std::span(weights.begin(), weights.size())); }
	void Space(float height = 6.f);
	void Separator();
	/// Pousse la suite d'une barre à droite.
	void Fill();

	// ── Textes ──
	void Label(std::string_view text, Color color = {0, 0, 0, 0}, float size = 13.f, std::string_view tooltip = {});
	void Wrapped(std::string_view text, Color color = {0, 0, 0, 0}, float size = 13.f);
	/// Panneau sans contenu : icône, titre, explication.
	void Empty(char32_t icon, std::string_view title, std::string_view text = {});

	// ── Champs : vrai si l'utilisateur vient de changer la valeur ──
	bool Button(std::string_view label, bool enabled = true, bool primary = false, std::string_view tooltip = {});
	bool ToolButton(char32_t icon, std::string_view tooltip, bool enabled = true, bool active = false);
	bool Checkbox(std::string_view label, bool &value, std::string_view tooltip = {});
	bool SliderFloat(std::string_view label, float &value, float min, float max, int decimals = 2, std::string_view suffix = {});
	bool SliderInt(std::string_view label, int &value, int min, int max);
	bool Number(std::string_view label, float &value, float step, int decimals, float min = -1e9f, float max = 1e9f, std::string_view suffix = {});
	bool DragFloats(std::string_view label, std::span<float> values, float step, int decimals, float min = -1e9f, float max = 1e9f);
	/// Mêmes champs, décrits par un réglage : bornes, pas, décimales et unité.
	bool Slider(std::string_view label, float &value, const math::F32Parameter &p);
	bool Slider(std::string_view label, int &value, const math::I32Parameter &p);
	bool Number(std::string_view label, float &value, const math::F32Parameter &p);
	bool Number(std::string_view label, int &value, const math::I32Parameter &p);
	bool DragFloats(std::string_view label, std::span<float> values, const math::F32Parameter &p);
	bool Choice(std::string_view label, int &index, std::span<const std::string_view> options);
	bool TextInput(std::string_view id, std::string &text, bool *submitted = nullptr, std::string_view placeholder = {}, char32_t icon = 0);

	/// Texte sur plusieurs lignes.
	bool TextBox(std::string_view label, std::string &text, float height = 72.f);
	/// Éditeur de code : coloration, numéros de ligne, barres de défilement. `height` 0 : toute la place restante.
	bool CodeBox(std::string_view label, std::string &text, std::shared_ptr<const SyntaxRules> syntax, int errorLine = 0, float height = 0.f);
	/// Couleur : pastille (ouvre un nuancier), code ou nom.
	bool ColorEdit(std::string_view label, Color &value);
	/// Le prochain champ de texte prend le clavier.
	void FocusNext() noexcept { m_focusNext = true; }

	struct MenuEntry {
		std::string_view label;
		bool enabled = true;
	};
	/// Bouton à menu ; rang de l'entrée choisie, -1 sinon. `label` vide : icône seule.
	int Menu(char32_t icon, std::string_view tooltip, std::span<const MenuEntry> entries, std::string_view label = {});

	struct ItemOptions {
		char32_t icon = 0;
		Color iconColor{0, 0, 0, 0};
		int indent = 0;
		bool selected = false, dim = false;
		char32_t action = 0; ///< petit bouton à droite (afficher, retirer…)
		std::string_view actionTooltip{};
		std::string_view tooltip{};
	};
	struct ItemEvent {
		bool clicked = false, action = false, shift = false, ctrl = false;
	};
	/// Ligne d'une liste ou d'une arborescence.
	ItemEvent Item(std::string_view label, const ItemOptions &options);
	/// Pastille de couleur : 1 clic gauche, 2 clic droit, 0 sinon.
	int Swatch(std::string_view id, Color color, bool selected, std::string_view tooltip = {}, float size = 22.f);
	/// Surface dessinée par l'application (vue 3D, image, courbe) ; `height` 0 : la place restante.
	void Canvas(std::string_view id, float height, std::function<void(Context &)> draw);
	/// Widget quelconque de la fabrique ; `key` : signature de son contenu.
	void Widget(std::string_view id, uint64_t key, std::function<WidgetBuilder()> build);

private:
	/// Valeurs liées d'un champ : celles que montrent les widgets et celles qu'a données l'application.
	struct State {
		uint64_t frame = 0;
		float values[4]{}, pushed[4]{};
		bool flag = false, pushedFlag = false;
		int index = 0, pushedIndex = 0;
		std::string text, pushedText;
		bool clicked = false, submitted = false, action = false;
		int picked = -1;
		Color color{0, 0, 0, 255}, pushedColor{0, 0, 0, 255};
		bool open = false;
		uint16_t mods = 0;
		std::function<void(Context &)> draw;
	};
	enum class Kind : uint8_t { Cell, Open, OpenSection, OpenRow, Close };
	struct Op {
		Kind kind = Kind::Cell;
		uint64_t key = 0;
		int count = 0; // OpenRow : champs de la ligne
		std::vector<float> weights;
		std::function<WidgetBuilder()> make;
	};
	[[nodiscard]] uint64_t IdOf(std::string_view label) const;
	State &StateOf(uint64_t id);
	std::shared_ptr<State> Share(uint64_t id);
	void Add(uint64_t key, std::function<WidgetBuilder()> make);
	void Open(uint64_t key, std::function<WidgetBuilder()> make);
	void Close();
	void CloseSection();
	[[nodiscard]] WidgetBuilder Build() const;

	Ui *m_ui;
	uint64_t m_frame = 0;
	bool m_focusNext = false;
	uint64_t m_focus = 0; // champ à activer une fois monté
	std::vector<uint64_t> m_ids;
	std::vector<Op> m_ops;
	std::vector<bool> m_open; // conteneurs ouverts ; vrai : section
	std::unordered_map<uint64_t, std::shared_ptr<State>> m_states;
};

} // namespace ui
