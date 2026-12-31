// Définitions de ui/retained.hpp — hôte de l'interface retenue.
#include "ui/retained.hpp"
#include "ui/paint.hpp"
#include "ui/layout.hpp"

#include <algorithm>
#include <utility>
#include <cstring>
#include <bit>
#include <charconv>
#include <tuple>
#include <cmath>
#include <format>
#include <functional>
#include <unordered_set>

#include <sdl3/core/events_manager.hpp>
#include <core/string.hpp>
#include <core/text_break.hpp>
#include <ui/icons.hpp>
#include <ui/ui.hpp> // ui::Context (feuilles `Custom`)

namespace ui {

namespace {

/// Fonte gfx correspondant au style calculé. La chasse fixe n'existe qu'en une graisse.
sdl3::CanvasFont FontOf(const ComputedStyle &c) {
	if (c.fontFamily == FontFamily::Mono) return sdl3::CanvasFont::Mono;
	return c.IsBold() ? sdl3::CanvasFont::Bold : sdl3::CanvasFont::Regular;
}

/// Famille de widget (dispatch du rendu et de la saisie).
enum class WidgetKind : uint8_t {
	Box, Text, Label, RichText, Image, Separator,
	Button, Toggle, Radio, ToolButton, Checkbox, Badge,
	LineEdit, TextArea, CodeEditor, Slider, SpinBox, Knob, Progress, Joystick,
	ComboBox, Panel, Expander, Scroll, Splitter, Modal, Custom,
	ListView, TreeView, TableView, TabBar, TabWidget, MenuBar, SubWindow, Popup, Plot, Pie, Heatmap,
	Selectable, Switch, MenuButton, SettingRow, ToolGroup, Section, Spinner
};

WidgetKind KindOf(const Node &n) {
	if (n.customPaint) return WidgetKind::Custom;
	if (n.type == wt::text) return WidgetKind::Text;
	if (n.type == wt::label) return WidgetKind::Label;
	if (n.type == wt::richtext) return WidgetKind::RichText;
	if (n.type == wt::image) return WidgetKind::Image;
	if (n.type == wt::separator) return WidgetKind::Separator;
	if (n.type == wt::button) return WidgetKind::Button;
	if (n.type == wt::toggle) return WidgetKind::Toggle;
	if (n.type == wt::radio) return WidgetKind::Radio;
	if (n.type == wt::toolbutton) return WidgetKind::ToolButton;
	if (n.type == wt::checkbox) return WidgetKind::Checkbox;
	if (n.type == wt::badge) return WidgetKind::Badge;
	if (n.type == wt::lineedit) return WidgetKind::LineEdit;
	if (n.type == wt::textarea) return WidgetKind::TextArea;
	if (n.type == wt::codeeditor) return WidgetKind::CodeEditor;
	if (n.type == wt::slider) return WidgetKind::Slider;
	if (n.type == wt::spinbox) return WidgetKind::SpinBox;
	if (n.type == wt::knob) return WidgetKind::Knob;
	if (n.type == wt::joystick) return WidgetKind::Joystick;
	if (n.type == wt::spinner) return WidgetKind::Spinner;
	if (n.type == wt::progress) return WidgetKind::Progress;
	if (n.type == wt::combobox) return WidgetKind::ComboBox;
	if (n.type == wt::panel) return WidgetKind::Panel;
	if (n.type == wt::expander) return WidgetKind::Expander;
	if (n.type == wt::scroll) return WidgetKind::Scroll;
	if (n.type == wt::splitter) return WidgetKind::Splitter;
	if (n.type == wt::modal) return WidgetKind::Modal;
	if (n.type == wt::listview) return WidgetKind::ListView;
	if (n.type == wt::treeview) return WidgetKind::TreeView;
	if (n.type == wt::tableview) return WidgetKind::TableView;
	if (n.type == wt::tabbar) return WidgetKind::TabBar;
	if (n.type == wt::tabwidget) return WidgetKind::TabWidget;
	if (n.type == wt::menubar) return WidgetKind::MenuBar;
	if (n.type == wt::subwindow) return WidgetKind::SubWindow;
	if (n.type == wt::popup) return WidgetKind::Popup;
	if (n.type == wt::plot) return WidgetKind::Plot;
	if (n.type == wt::pie) return WidgetKind::Pie;
	if (n.type == wt::heatmap) return WidgetKind::Heatmap;
	if (n.type == wt::selectable) return WidgetKind::Selectable;
	if (n.type == wt::switchbox) return WidgetKind::Switch;
	if (n.type == wt::menubutton) return WidgetKind::MenuButton;
	if (n.type == wt::settingrow) return WidgetKind::SettingRow;
	if (n.type == wt::toolgroup) return WidgetKind::ToolGroup;
	if (n.type == wt::section) return WidgetKind::Section;
	return WidgetKind::Box;
}

/// Intersection de deux rectangles (vide si disjoints).
[[nodiscard]] sdl3::FRect IntersectRect(const sdl3::FRect &a, const sdl3::FRect &b) noexcept {
	const float x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
	const float x1 = std::min(a.Right(), b.Right()), y1 = std::min(a.Bottom(), b.Bottom());
	return {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
}

[[nodiscard]] bool RectsIntersect(const sdl3::FRect &a, const sdl3::FRect &b) noexcept {
	return a.x < b.Right() && a.Right() > b.x && a.y < b.Bottom() && a.Bottom() > b.y;
}

/// Un widget peut recevoir le focus clavier (et participer au cycle Tab).
[[nodiscard]] bool IsFocusable(const Node &n) noexcept {
	if (n.disabled || !n.IsVisible())
		return false;
	if (KindOf(n) == WidgetKind::Box && (n.onClick || n.onKeyEnter))
		return true;
	switch (KindOf(n)) {
	case WidgetKind::LineEdit:
	case WidgetKind::TextArea:
	case WidgetKind::CodeEditor:
	case WidgetKind::SpinBox:
	case WidgetKind::Button:
	case WidgetKind::Toggle:
	case WidgetKind::Radio:
	case WidgetKind::ToolButton:
	case WidgetKind::ComboBox:
	case WidgetKind::Knob:
	case WidgetKind::Joystick:
	case WidgetKind::Selectable:
	case WidgetKind::Switch:
	case WidgetKind::MenuButton:
		return true;
	default:
		return false;
	}
}

/// Cible de dépôt la plus proche de `n` (lui-même ou un ancêtre).
[[nodiscard]] Node *DropTargetOf(Node *n) noexcept {
	while (n && !(n->dragDrop.dropTarget && (n->dragDrop.onDrop || n->dragDrop.onDropAt)))
		n = n->parent;
	return n;
}

/// Un modal visible (dans ce sous-arbre) gèle l'arrière-plan.
[[nodiscard]] bool HasVisibleModal(const Node &n) {
	if (KindOf(n) == WidgetKind::Modal && n.IsVisible())
		return true;
	for (const NodePtr &c : n.children)
		if (HasVisibleModal(*c))
			return true;
	return false;
}

/// Nombre de lignes d'un texte multi-lignes (`\n`).
[[nodiscard]] int LineCount(std::string_view s) noexcept {
	int n = 1;
	for (char c : s)
		if (c == '\n')
			++n;
	return n;
}

/// Découpe `text` en lignes tenant dans `maxWidth` : les retours `\n` sont
/// respectés, et un retour à la ligne est inséré aux espaces ou entre deux caractères
/// chinois / japonais (`unicode::SegmentEnd`). Un segment plus large que `maxWidth` reste
/// sur sa propre ligne (pas de coupure au milieu d'un mot).
[[nodiscard]] std::vector<std::string> WrapText(sdl3::Canvas &canvas, std::string_view text, float maxWidth, float size,
												sdl3::CanvasFont font) {
	std::vector<std::string> out;
	size_t i = 0;
	const size_t n = text.size();
	size_t lineStart = 0, lineEnd = 0; // ligne en cours : une tranche de `text`
	while (i < n) {
		if (text[i] == '\n') {
			out.emplace_back(text.substr(lineStart, lineEnd - lineStart));
			lineStart = lineEnd = ++i;
			continue;
		}
		if (text[i] == ' ') {
			++i;
			if (lineStart == lineEnd) // pas d'espace en début de ligne
				lineStart = lineEnd = i;
			continue;
		}
		const size_t end = unicode::SegmentEnd(text, i);
		if (lineEnd > lineStart && canvas.MeasureText(text.substr(lineStart, end - lineStart), size, font) > maxWidth) {
			out.emplace_back(text.substr(lineStart, lineEnd - lineStart));
			lineStart = i;
		}
		lineEnd = i = end;
	}
	out.emplace_back(text.substr(lineStart, lineEnd - lineStart));
	return out;
}

/// Tronque `text` en « … » pour tenir dans `maxWidth` (sinon le texte entier).
[[nodiscard]] std::string EllipsizeText(sdl3::Canvas &canvas, std::string_view text, float maxWidth, float size,
										sdl3::CanvasFont font) {
	if (canvas.MeasureText(text, size, font) <= maxWidth)
		return std::string(text);
	const std::string ellipsis = "\xE2\x80\xA6"; // « … »
	const float budget = std::max(0.f, maxWidth - canvas.MeasureText(ellipsis, size, font));
	size_t lo = 0, hi = text.size();
	while (lo < hi) {
		const size_t mid = (lo + hi + 1) / 2;
		if (canvas.MeasureText(text.substr(0, mid), size, font) <= budget)
			lo = mid;
		else
			hi = mid - 1;
	}
	return std::string(text.substr(0, unicode::CharBoundary(text, lo))) + ellipsis;
}

/// Place prise à gauche du texte d'un `Selectable` de hauteur `height` (icône comprise).
[[nodiscard]] float SelectableTextInset(const Node &n, float height) noexcept { return n.icon || n.iconImage ? 16.f + std::min(height, 20.f) : 10.f; }

[[nodiscard]] float ContentSize(sdl3::Canvas &canvas, const Node &n, const LengthBasis &b, bool horizontal);
[[nodiscard]] float NaturalSize(sdl3::Canvas &canvas, const Node &n, const LengthBasis &b, bool horizontal);
[[nodiscard]] float NaturalHeightForWidth(sdl3::Canvas &canvas, const Node &n, float width, const LengthBasis &b);

/// Taille bornée par `min-…` et `max-…` (les pourcentages dépendent du parent : ignorés ici).
[[nodiscard]] float Bounded(const ComputedStyle &c, float size, const LengthBasis &b, bool horizontal) {
	const Length &lo = horizontal ? c.minWidth : c.minHeight, &hi = horizontal ? c.maxWidth : c.maxHeight;
	const auto fixed = [](const Length &l) { return !l.IsAuto() && !l.IsFr() && !l.IsContent() && !l.IsRelative(); };
	if (fixed(hi))
		size = std::min(size, hi.Resolve(b));
	return fixed(lo) ? std::max(size, lo.Resolve(b)) : size;
}
/// Taille du contenu, bornes comprises : un parent réserve toute la place de ses enfants.
[[nodiscard]] float ContentSize(sdl3::Canvas &canvas, const Node &n, const LengthBasis &b, bool horizontal) {
	return Bounded(n.computed, NaturalSize(canvas, n, b, horizontal), b, horizontal);
}
/// Largeur qu'une colonne donne à un enfant : la sienne si elle est fixée, sinon toute la place, sans dépasser `max-width`.
[[nodiscard]] float GivenWidth(const ComputedStyle &c, float room, const LengthBasis &b) {
	const float w = c.width.IsAuto() || c.width.IsFr() || c.width.IsContent() ? room : c.width.Resolve(b);
	return c.maxWidth.IsAuto() ? w : std::min(w, c.maxWidth.Resolve(b));
}
/// Hauteur à une largeur donnée (textes enroulés), bornes comprises.
[[nodiscard]] float HeightForWidth(sdl3::Canvas &canvas, const Node &n, float width, const LengthBasis &b) {
	return Bounded(n.computed, NaturalHeightForWidth(canvas, n, width, b), b, false);
}


/// Valeur affichée d'un Slider ou d'un SpinBox (`ShowValue` : décimales + suffixe).
[[nodiscard]] std::string FormattedValue(const Node &n, float v) { return std::format("{:.{}f}{}", v, std::max(0, n.valueDecimals), n.placeholder); }
/// Largeur réservée à droite d'un Slider pour sa valeur (0 si masquée) : la plus large des bornes.
[[nodiscard]] float SliderValueWidth(sdl3::Canvas &canvas, const Node &n) {
	if (n.valueDecimals < 0)
		return 0.f;
	const float fs = n.computed.fontSize;
	// Minimum commun (~4 caractères) : les pistes de sliders empilés restent alignées.
	return std::max({canvas.MeasureText(FormattedValue(n, n.valueMin), fs), canvas.MeasureText(FormattedValue(n, n.valueMax), fs), fs * 4.f}) + 8.f;
}
/// Géométrie d'une ligne de réglage (`SettingRow`) pour une largeur de contenu donnée :
/// en ligne (titre et description à gauche, contrôle à droite) quand la place le permet,
/// sinon empilée (contrôle sous l'en-tête). La description revient à la ligne. Calcul
/// unique partagé par la mesure, la mise en page et le rendu.
struct SettingRowGeometry {
	bool inlineControl = false;
	sdl3::CanvasFont titleFont = sdl3::CanvasFont::Bold, descFont = sdl3::CanvasFont::Regular;
	float headerW = 0.f, titleH = 0.f, descLineH = 0.f, headH = 0.f;
	std::vector<std::string> desc; ///< lignes de la description
	float ctrlW = 0.f, ctrlH = 0.f, height = 0.f;
};
[[nodiscard]] SettingRowGeometry MeasureSettingRow(sdl3::Canvas &canvas, const Node &n, float width, const LengthBasis &b) {
	const ComputedStyle &c = n.computed;
	SettingRowGeometry g;
	const Node *ctrl = nullptr;
	for (const NodePtr &ch : n.children)
		if (ch->IsVisible() && !ch->floating.active && ch->computed.position == Position::Relative) {
			ctrl = ch.get();
			break;
		}
	if (ctrl) {
		const ComputedStyle &cc = ctrl->computed;
		g.ctrlW = (!cc.width.IsAuto() && !cc.width.IsFr() && !cc.width.IsRelative() && !cc.width.IsContent() ? cc.width.Resolve(b) : ContentSize(canvas, *ctrl, b, true)) + cc.marginLeft + cc.marginRight;
		g.ctrlH = (!cc.height.IsAuto() && !cc.height.IsFr() && !cc.height.IsContent() ? cc.height.Resolve(b) : ContentSize(canvas, *ctrl, b, false)) + cc.marginTop + cc.marginBottom;
	}
	constexpr float kGap = 20.f;
	const float minHeader = std::max(160.f, width * 0.38f);
	g.inlineControl = ctrl && width - g.ctrlW - kGap >= minHeader;
	g.headerW = std::max(1.f, g.inlineControl ? width - g.ctrlW - kGap : width);
	const bool mono = FontOf(c) == sdl3::CanvasFont::Mono;
	g.titleFont = mono ? sdl3::CanvasFont::Mono : sdl3::CanvasFont::Bold;
	g.descFont = mono ? sdl3::CanvasFont::Mono : sdl3::CanvasFont::Regular;
	g.titleH = canvas.LineHeight(c.fontSize, g.titleFont) + 2.f;
	g.descLineH = canvas.LineHeight(c.fontSize - 2.f, g.descFont);
	if (!n.placeholder.empty())
		g.desc = WrapText(canvas, n.placeholder, g.headerW, c.fontSize - 2.f, g.descFont);
	g.headH = g.titleH + g.descLineH * float(g.desc.size());
	g.height = !ctrl ? g.headH : g.inlineControl ? std::max(g.headH, g.ctrlH) : g.headH + 6.f + g.ctrlH;
	return g;
}

/// Hauteur d'un nœud (boîte de bordure, marges exclues) quand il reçoit la largeur `width` :
/// textes enroulés et lignes de réglage dépendent de la largeur ; une colonne additionne ses
/// enfants mesurés à sa largeur intérieure. Ailleurs : `ContentSize` (indépendant de la largeur).
[[nodiscard]] float NaturalHeightForWidth(sdl3::Canvas &canvas, const Node &n, float width, const LengthBasis &b) {
	const ComputedStyle &c = n.computed;
	if (!c.height.IsAuto() && !c.height.IsFr() && !c.height.IsRelative() && !c.height.IsContent())
		return c.height.Resolve(b);
	const math::Sides pad = c.Padding(), bord = c.BorderBox();
	const float inner = std::max(1.f, width - pad.H() - bord.H());
	const float frame = pad.V() + bord.V();
	if (n.wordWrap && (n.type == wt::text || n.type == wt::label || n.type == wt::richtext))
		return canvas.LineHeight(c.fontSize, FontOf(c)) * float(std::max<size_t>(1, WrapText(canvas, n.text, inner, c.fontSize, FontOf(c)).size())) + frame;
	if (n.type == wt::settingrow)
		return MeasureSettingRow(canvas, n, inner, b).height + frame;
	const bool section = n.type == wt::expander; // en-tête, puis une colonne
	if (section && !n.open)
		return c.fontSize + 12.f + frame;
	if ((n.type == wt::box || section) && !c.IsRow() && c.display == Display::Flex && !n.customPaint) {
		float h = section ? c.fontSize + 12.f : 0.f;
		int count = 0;
		for (const NodePtr &ch : n.children) {
			if (!ch->IsVisible() || ch->floating.active || ch->computed.position != Position::Relative)
				continue;
			const ComputedStyle &cc = ch->computed;
			const float w = cc.width.IsContent() ? std::min(inner, ContentSize(canvas, *ch, b, true))
							: cc.width.IsAuto() ? inner - cc.marginLeft - cc.marginRight
											   : std::min(inner, cc.width.Resolve(b));
			h += HeightForWidth(canvas, *ch, w, b) + cc.marginTop + cc.marginBottom;
			++count;
		}
		if (count == 0 && frame <= 0.f && !section)
			return 0.f;
		return h + c.gap * float(std::max(0, count - 1)) + frame;
	}
	if (n.type == wt::box && c.IsRow() && c.flexWrap == FlexWrap::NoWrap && c.display == Display::Flex && !n.customPaint) {
		// Rangée simple : largeurs des enfants (explicites ou intrinsèques, le reste partagé entre
		// ceux qui grandissent), puis la plus haute des hauteurs à ces largeurs.
		std::vector<std::pair<const Node *, float>> kids;
		float fixed = 0.f, growSum = 0.f;
		for (const NodePtr &ch : n.children) {
			if (!ch->IsVisible() || ch->floating.active || ch->computed.position != Position::Relative)
				continue;
			const ComputedStyle &cc = ch->computed;
			const float w = (!cc.width.IsAuto() && !cc.width.IsFr() && !cc.width.IsRelative() && !cc.width.IsContent() ? cc.width.Resolve(b) : ContentSize(canvas, *ch, b, true)) +
							cc.marginLeft + cc.marginRight;
			kids.emplace_back(ch.get(), w);
			fixed += w;
			growSum += std::max(0.f, cc.flexGrow);
		}
		const float spare = inner - fixed - c.gap * float(kids.empty() ? 0 : kids.size() - 1);
		float h = 0.f;
		for (auto &[ch, w] : kids) {
			const ComputedStyle &cc = ch->computed;
			float childW = w;
			if (spare > 0.f && growSum > 0.f && cc.flexGrow > 0.f)
				childW += spare * cc.flexGrow / growSum;
			else if (spare < 0.f && w > 0.f) // manque de place : rétrécissement proportionnel
				childW = std::max(1.f, w + spare * (w / std::max(1.f, fixed)));
			h = std::max(h, HeightForWidth(canvas, *ch, std::max(1.f, childW - cc.marginLeft - cc.marginRight), b) + cc.marginTop + cc.marginBottom);
		}
		return h + frame;
	}
	if (n.type == wt::box && c.IsRow() && c.flexWrap != FlexWrap::NoWrap && c.display == Display::Flex) {
		// Rangée à retour à la ligne : lignes successives à la largeur intérieure.
		float total = 0.f, used = 0.f, lineH = 0.f;
		int lines = 0;
		for (const NodePtr &ch : n.children) {
			if (!ch->IsVisible() || ch->floating.active || ch->computed.position != Position::Relative)
				continue;
			const ComputedStyle &cc = ch->computed;
			const float w = ContentSize(canvas, *ch, b, true) + cc.marginLeft + cc.marginRight;
			const float h = ContentSize(canvas, *ch, b, false) + cc.marginTop + cc.marginBottom;
			if (used > 0.f && used + c.gap + w > inner) {
				total += lineH;
				++lines;
				used = 0.f;
				lineH = 0.f;
			}
			used += (used > 0.f ? c.gap : 0.f) + w;
			lineH = std::max(lineH, h);
		}
		if (used > 0.f) {
			total += lineH;
			++lines;
		}
		return total + c.gap * float(std::max(0, lines - 1)) + frame;
	}
	return ContentSize(canvas, n, b, false);
}

/// Largeurs des colonnes d'un TableView (pixels) : redimensionnées par l'utilisateur, sinon
/// réparties selon `columnWeights`, sinon égales.
std::vector<float> ColumnPixels(const ModelView &mv, size_t cols, float width) {
	if (mv.columnWidths.size() == cols)
		return mv.columnWidths;
	std::vector<float> cw(cols, width / float(std::max<size_t>(1, cols)));
	if (mv.columnWeights.size() == cols) {
		float sum = 0.f;
		for (float w : mv.columnWeights)
			sum += std::max(0.f, w);
		if (sum > 0.f)
			for (size_t j = 0; j < cols; ++j)
				cw[j] = width * std::max(0.f, mv.columnWeights[j]) / sum;
	}
	return cw;
}

/// Ordre d'affichage d'un TableView trié (clic sur un en-tête) : comparaison numérique quand
/// les deux cellules commencent par un nombre (« 12.5 m » < « 100 m »), sinon textuelle.
const std::vector<size_t> &TableOrder(ModelView &mv) {
	const size_t rows = mv.model.rowCount();
	if (mv.order.size() == rows && mv.orderColumn == mv.sortColumn && mv.orderDescending == mv.sortDescending)
		return mv.order;
	mv.order.resize(rows);
	for (size_t i = 0; i < rows; ++i)
		mv.order[i] = i;
	mv.orderColumn = mv.sortColumn;
	mv.orderDescending = mv.sortDescending;
	if (mv.sortColumn < 0)
		return mv.order;
	struct Key {
		std::string text;
		double number = 0.0;
		bool numeric = false;
	};
	std::vector<Key> keys(rows);
	for (size_t i = 0; i < rows; ++i) {
		keys[i].text = mv.model.text(i, size_t(mv.sortColumn));
		const char *first = keys[i].text.c_str(), *last = first + keys[i].text.size();
		const core::DoubleParse parsed = core::ParseDouble(first, last);
		keys[i].number = parsed.value;
		keys[i].numeric = parsed.ok && parsed.end != first;
	}
	const bool desc = mv.sortDescending;
	std::ranges::stable_sort(mv.order, [&](size_t a, size_t b) {
		const Key &ka = keys[a], &kb = keys[b];
		const bool less = ka.numeric && kb.numeric ? ka.number < kb.number : ka.text < kb.text;
		const bool greater = ka.numeric && kb.numeric ? kb.number < ka.number : kb.text < ka.text;
		return desc ? greater : less;
	});
	return mv.order;
}

/// Course d'un Slider : identique pour le dessin et la saisie (bouton de rayon ≤ 8 px).
[[nodiscard]] SliderTrack NodeSliderTrack(sdl3::Canvas &canvas, const Node &n) {
	sdl3::FRect area = n.content;
	area.w = std::max(1.f, area.w - SliderValueWidth(canvas, n));
	return MakeSliderTrack(area, std::min(area.h * 0.5f, 8.f));
}

/// Hauteur intrinsèque d'un nœud (panneau d'une modale, infobulle) : hauteur
/// explicite, sinon la hauteur calculée par `ContentSize` (point unique du
/// dimensionnement) ; un conteneur vide garde une hauteur minimale lisible.
[[nodiscard]] float IntrinsicHeight(sdl3::Canvas &canvas, const Node &n, const LengthBasis &b) {
	const ComputedStyle &c = n.computed;
	if (!c.height.IsAuto() && !c.height.IsFr() && !c.height.IsContent())
		return c.height.Resolve(b);
	const float h = ContentSize(canvas, n, b, false);
	return h > 0.f ? h : 28.f;
}

/// Enfant positionné hors du flux (`position: absolute` / `fixed`).
[[nodiscard]] bool OutOfFlow(const Node &n) noexcept { return n.computed.position != Position::Relative; }

constexpr float kToolGroupCaption = 11.f; ///< corps de la légende d'un groupe d'outils

/// Taille du contenu d'un nœud pour la mise en page flex, sur l'axe horizontal
/// (`horizontal`) ou vertical : taille explicite, sinon contenu propre du widget
/// (texte, bouton, curseur…), sinon somme (axe du conteneur) ou maximum (axe
/// transversal) des enfants dans le flux, avec écarts, marges, padding et bordures.
/// Un conteneur vide mesure 0 (un espaceur `Box().Grow()` ne prend que le reste).
[[nodiscard]] float NaturalSize(sdl3::Canvas &canvas, const Node &n, const LengthBasis &b, bool horizontal) {
	const ComputedStyle &c = n.computed;
	const Length &len = horizontal ? c.width : c.height;
	if (!len.IsAuto() && !len.IsFr() && !len.IsRelative() && !len.IsContent())
		return len.Resolve(b);
	const sdl3::CanvasFont font = FontOf(c);
	const float line = canvas.LineHeight(c.fontSize, font);
	const float padH = c.paddingLeft + c.paddingRight, padV = c.paddingTop + c.paddingBottom;
	if (n.type == wt::text || n.type == wt::label || n.type == wt::richtext) {
		if (!horizontal) {
			// Retour à la ligne automatique : la hauteur dépend de la largeur (explicite
			// ou calculée par le parent) ; sans `wordWrap`, une ligne par `\n`.
			if (n.wordWrap && !c.width.IsAuto() && !c.width.IsFr() && !c.width.IsContent()) {
				const float w = std::max(1.f, c.width.Resolve(b) - padH);
				return line * float(WrapText(canvas, n.text, w, c.fontSize, font).size()) + padV;
			}
			return line * float(LineCount(n.text)) + padV;
		}
		float w = 0.f;
		size_t start = 0;
		while (true) {
			const size_t nl = n.text.find('\n', start);
			w = std::max(w, canvas.MeasureText(std::string_view(n.text).substr(start, nl == std::string::npos ? std::string::npos : nl - start),
											   c.fontSize, font));
			if (nl == std::string::npos)
				break;
			start = nl + 1;
		}
		// Texte enroulé : il s'adapte à la largeur reçue ; sa longueur sur une ligne n'impose
		// pas sa largeur au conteneur (pas de défilement horizontal pour un paragraphe).
		if (n.wordWrap) { // largeur minimale d'un paragraphe : son mot le plus long (min-content)
			float word = 0.f;
			for (size_t i = 0; i < n.text.size();) {
				const size_t end = unicode::SegmentEnd(n.text, i);
				if (end > i)
					word = std::max(word, canvas.MeasureText(std::string_view(n.text).substr(i, end - i), c.fontSize, font));
				i = end > i ? end : end + 1;
			}
			return std::min(w, word) + padH;
		}
		return (n.ellipsis ? std::min(w, 48.f) : w) + padH; // « … » : peut rétrécir jusqu'à quelques lettres
	}
	if (n.type == wt::combobox) { // largeur : la plus longue option (ou le texte / le placeholder)
		float w = canvas.MeasureText(n.text, c.fontSize, font);
		if (!n.placeholder.empty())
			w = std::max(w, canvas.MeasureText(n.placeholder, c.fontSize, font));
		for (const std::string &opt : n.options)
			w = std::max(w, canvas.MeasureText(opt, c.fontSize, font));
		return horizontal ? w + padH + line + 12.f : line + padV; // + flèche du menu déroulant
	}
	if (n.type == wt::button || n.type == wt::toggle || n.type == wt::radio || n.type == wt::checkbox) {
		const float icon = (n.type == wt::button || n.type == wt::toggle) && (n.icon || n.iconImage) ? 28.f : 0.f; // icône devant le texte
		return horizontal ? canvas.MeasureText(n.text, c.fontSize, font) + padH + icon + ((n.type == wt::checkbox || n.type == wt::radio) ? 28.f : 20.f) : line + padV;
	}
	if (n.type == wt::spinbox)
		return horizontal ? 100.f + padH : line + padV;
	if (n.type == wt::lineedit || n.type == wt::textarea)
		return horizontal ? 140.f + padH : line + padV;
	if (n.type == wt::toolbutton || n.type == wt::image)
		return line + padV;
	if (n.type == wt::badge) // pilule : texte + padding, un peu plus large que le texte
		return horizontal ? canvas.MeasureText(n.text, c.fontSize, font) + padH : line + padV;
	if (n.type == wt::selectable || n.type == wt::switchbox) { // ligne de liste / interrupteur
		const float w = horizontal ? canvas.MeasureText(n.text, c.fontSize, font) : 0.f;
		return horizontal ? (n.ellipsis && n.type == wt::selectable ? std::min(w, 48.f) : w) + padH + (n.type == wt::switchbox ? paint::kSwitchW + 10.f + 1.f : SelectableTextInset(n, 20.f) + 8.f) : line + padV;
	}
	if (n.type == wt::menubutton) { // icône + titre + sous-titre
		const float sub = n.placeholder.empty() ? 0.f : canvas.LineHeight(c.fontSize - 2.f, font);
		return horizontal ? canvas.MeasureText(n.text, c.fontSize, font) + padH + (n.icon ? 40.f : 24.f) : line + sub + padV;
	}
	if (n.type == wt::knob)
		return 40.f;
	if (n.type == wt::joystick)
		return 120.f;
	if (n.type == wt::section) // en-tête de section : 4 px d'air au-dessus + ligne de 24 px
		return horizontal ? canvas.MeasureText(n.text, 13.f, sdl3::CanvasFont::Bold) + (n.icon ? 24.f : 0.f) + 20.f : 28.f;
	if (n.type == wt::separator) // filet horizontal (en ligne) ou vertical (`.Vertical()`)
		return (horizontal == c.IsRow()) ? 0.f : 12.f;
	if (n.type == wt::slider)
		return horizontal ? 120.f + SliderValueWidth(canvas, n) : 24.f;
	if (n.type == wt::progress)
		return horizontal ? 120.f : 10.f;
	if (n.type == wt::tabbar || n.type == wt::menubar) {
		if (!horizontal)
			return line + padV;
		if (n.type == wt::menubar) {
			float w = 0.f;
			for (const Menu &m : n.menus)
				w += canvas.MeasureText(m.title, c.fontSize, font) + 20.f;
			return w;
		}
		float total = 0.f;
		for (const std::string &t : n.tabs)
			total += std::max(64.f, canvas.MeasureText(t, c.fontSize, font) + 28.f) + c.gap;
		return total > 0.f ? total - c.gap : 0.f;
	}
	if (n.type == wt::listview || n.type == wt::treeview || n.type == wt::tableview)
		return horizontal ? 160.f : 200.f;
	if (n.type == wt::plot || n.type == wt::pie || n.type == wt::heatmap)
		return horizontal ? 220.f : 220.f;
	// Défilement : la taille vient du parent (ou d'une taille explicite), pas du contenu.
	if (n.type == wt::scroll)
		return 0.f;
	// Section dépliante : en-tête, puis le corps seulement si elle est ouverte.
	if (n.type == wt::expander && !horizontal) {
		float body = 0.f;
		int shown = 0;
		if (n.open)
			for (const NodePtr &ch : n.children)
				if (ch->IsVisible() && !ch->floating.active && !OutOfFlow(*ch)) {
					body += ContentSize(canvas, *ch, b, false) + ch->computed.marginTop + ch->computed.marginBottom;
					++shown;
				}
		if (shown > 1)
			body += c.gap * float(shown - 1);
		return c.fontSize + 12.f + body + padV + c.BorderBox().V();
	}
	// Onglets : une seule page visible → barre + plus grande page.
	if (n.type == wt::tabwidget) {
		float page = 0.f;
		for (const NodePtr &ch : n.children)
			if (ch->IsVisible())
				page = std::max(page, ContentSize(canvas, *ch, b, horizontal));
		return horizontal ? page : page + c.fontSize + 12.f;
	}
	// Conteneur : enfants dans le flux. Une rangée à retour à la ligne n'exige que la largeur
	// de son plus large enfant (elle passe à la ligne plutôt que d'élargir son parent).
	const bool alongMain = c.IsRow() == horizontal && !(horizontal && c.flexWrap != FlexWrap::NoWrap);
	float size = 0.f;
	int count = 0;
	for (const NodePtr &ch : n.children) {
		if (!ch->IsVisible() || ch->floating.active || OutOfFlow(*ch))
			continue;
		const ComputedStyle &cc = ch->computed;
		const float margin = horizontal ? cc.marginLeft + cc.marginRight : cc.marginTop + cc.marginBottom;
		const float s = ContentSize(canvas, *ch, b, horizontal) + margin;
		size = alongMain ? size + s : std::max(size, s);
		++count;
	}
	if (alongMain && count > 1 && c.display == Display::Flex)
		size += c.gap * float(count - 1);
	if (c.display == Display::Grid && !horizontal && count > 0) {
		// Grille : lignes de `gridColumns` cellules, chacune aussi haute que sa plus haute cellule.
		const int cols = std::max(1, c.gridColumns);
		float total = 0.f, rowMax = 0.f;
		int index = 0;
		for (const NodePtr &ch : n.children) {
			if (!ch->IsVisible() || ch->floating.active || OutOfFlow(*ch))
				continue;
			rowMax = std::max(rowMax, ContentSize(canvas, *ch, b, false));
			if (++index % cols == 0) {
				total += rowMax + c.gap;
				rowMax = 0.f;
			}
		}
		size = total + rowMax - (index % cols == 0 ? c.gap : 0.f);
	}
	// Un conteneur vide (espaceur) mesure 0 ; sinon padding, bordure et titre éventuel.
	if (count == 0 && padH + padV <= 0.f && n.type != wt::panel && n.type != wt::settingrow)
		return 0.f;
	const math::Sides border = c.BorderBox();
	size += horizontal ? padH + border.H() : padV + border.V();
	if (n.type == wt::panel && !horizontal)
		size += c.fontSize + 10.f; // en-tête du panneau
	if (n.type == wt::settingrow) { // en-tête (titre + description) au-dessus du contrôle, comme dans LayoutNode
		if (horizontal) // titre + contrôle côte à côte ; la description s'enroule, elle n'élargit pas la ligne
			size = std::max(size, std::min(220.f, canvas.MeasureText(n.text, c.fontSize, sdl3::CanvasFont::Bold)) + 20.f + (size - padH - border.H()) + padH + border.H());
		else
			size += c.fontSize + 4.f + (n.placeholder.empty() ? 0.f : c.fontSize - 1.f);
	}
	if (n.type == wt::toolgroup && horizontal) // légende sous les outils
		size = std::max(size, canvas.MeasureText(n.text, kToolGroupCaption, font) + padH + border.H());
	return size;
}

/// Collecte les widgets focusables dans l'ordre du document (cycle Tab).
void CollectFocusable(Node &n, std::vector<Node *> &out) {
	if (IsFocusable(n))
		out.push_back(&n);
	if (KindOf(n) == WidgetKind::TabWidget) { // seul l'onglet actif participe au cycle de focus
		if (n.selectedIndex >= 0 && size_t(n.selectedIndex) < n.children.size())
			CollectFocusable(*n.children[size_t(n.selectedIndex)], out);
		return;
	}
	for (NodePtr &ch : n.children)
		CollectFocusable(*ch, out);
}

/// Texte masqué d'un champ « mot de passe » (un « • » par caractère).
[[nodiscard]] std::string MaskedText(std::string_view text) {
	std::string out;
	out.reserve(text.size() * 3);
	for (size_t i = 0; i < text.size(); ++i)
		out += "\xE2\x80\xA2"; // « • »
	return out;
}


/// Segment d'un texte enrichi (Markdown léger).
struct RichSegment {
	std::string text;
	sdl3::CanvasFont font = sdl3::CanvasFont::Regular;
	bool underline = false;
	std::string url; ///< non vide = lien
};

/// Découpe un Markdown léger en segments stylés : `**gras**`, `*italique*`,
/// `_souligné_`, `` `code` ``, `[libellé](url)`.
[[nodiscard]] std::vector<RichSegment> ParseRichText(std::string_view text) {
	std::vector<RichSegment> out;
	sdl3::CanvasFont font = sdl3::CanvasFont::Regular;
	bool underline = false;
	size_t i = 0;
	const size_t n = text.size();
	auto pushPlain = [&](std::string_view s) {
		if (!s.empty())
			out.push_back({std::string(s), font, underline, {}});
	};
	while (i < n) {
		const char ch = text[i];
		if (ch == '*' && i + 1 < n && text[i + 1] == '*') {
			font = font == sdl3::CanvasFont::Bold ? sdl3::CanvasFont::Regular : sdl3::CanvasFont::Bold;
			i += 2;
		} else if (ch == '*') {
			++i; // italique (pas de fonte italique disponible : neutre)
		} else if (ch == '_') {
			underline = !underline;
			++i;
		} else if (ch == '`') {
			font = font == sdl3::CanvasFont::Mono ? sdl3::CanvasFont::Regular : sdl3::CanvasFont::Mono;
			++i;
		} else if (ch == '[') {
			const size_t close = text.find(']', i + 1);
			if (close != std::string_view::npos && close + 1 < n && text[close + 1] == '(') {
				const size_t closeP = text.find(')', close + 2);
				if (closeP != std::string_view::npos) {
					out.push_back({std::string(text.substr(i + 1, close - i - 1)), font, true,
								   std::string(text.substr(close + 2, closeP - close - 2))});
					i = closeP + 1;
					continue;
				}
			}
			pushPlain(text.substr(i, 1));
			++i;
		} else {
			size_t j = i;
			while (j < n && text[j] != '*' && text[j] != '_' && text[j] != '`' && text[j] != '[')
				++j;
			pushPlain(text.substr(i, j - i));
			i = j;
		}
	}
	return out;
}

/// Hauteur d'une ligne d'un ListView / TreeView / TableView.
[[nodiscard]] float RowHeight(const Node &n) noexcept {
	return std::max(22.f, n.computed.fontSize + 8.f);
}

/// Ligne aplatie d'une arborescence (TreeView).
struct FlatRow {
	const TreeItem *item;
	int depth;
};

/// Aplatit récursivement une arborescence en lignes visibles (nœuds dépliés).
void Flatten(const std::vector<TreeItem> &roots, const std::set<std::string> &expanded, std::vector<FlatRow> &out, int depth = 0) {
	for (const TreeItem &it : roots) {
		out.push_back({&it, depth});
		if (it.isDir && expanded.count(it.id))
			Flatten(it.children, expanded, out, depth + 1);
	}
}

/// Entrée validée (Retour ou pavé numérique).
[[nodiscard]] bool EnterPressed(const sdl3::EventsManager &ev) {
	return ev.KeycodePressed(SDLK_RETURN) || ev.KeycodePressed(SDLK_KP_ENTER);
}

/// Bord/corner d'une fenêtre flottante sous (mx, my) : 0=HG,1=HD,2=BD,3=BG,
/// 4=Haut,5=Bas,6=Gauche,7=Droite ; -1 = aucun.
[[nodiscard]] int ResizeEdgeAt(const Node &w, float mx, float my) {
	const float m = 6.f;
	const float L = w.floating.x, T = w.floating.y, R = w.floating.x + w.floating.w, B = w.floating.y + w.floating.h;
	const bool l = std::fabs(mx - L) < m, r = std::fabs(mx - R) < m, t = std::fabs(my - T) < m, b = std::fabs(my - B) < m;
	if (t && l) return 0;
	if (t && r) return 1;
	if (b && r) return 2;
	if (b && l) return 3;
	if (t) return 4;
	if (b) return 5;
	if (l) return 6;
	if (r) return 7;
	return -1;
}

/// Pas « rond » pour ~`target` graduations sur l'intervalle `range`.
[[nodiscard]] float NiceStep(float range, int target) {
	if (range <= 0.f)
		return 1.f;
	const float rough = range / float(target);
	const float mag = std::pow(10.f, std::floor(std::log10(rough)));
	const float norm = rough / mag;
	const float step = norm < 1.5f ? 1.f : (norm < 3.f ? 2.f : (norm < 7.f ? 5.f : 10.f));
	return step * mag;
}

/// Couleur d'une palette (Jet) pour `t` (0..1).
[[nodiscard]] sdl3::Color Colormap(float t) {
	t = std::clamp(t, 0.f, 1.f);
	const auto c = [](float v) { return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f); };
	const float r = std::clamp(std::min(4.f * t - 1.5f, -4.f * t + 4.5f), 0.f, 1.f);
	const float g = std::clamp(std::min(4.f * t - 0.5f, -4.f * t + 3.5f), 0.f, 1.f);
	const float b = std::clamp(std::min(4.f * t + 0.5f, -4.f * t + 2.5f), 0.f, 1.f);
	return sdl3::Rgba(c(r), c(g), c(b));
}

constexpr float kScrollbarW = 12.f; // épaisseur d'une barre de défilement

/// Un nœud défile-t-il son contenu (barres de défilement visibles) ?
[[nodiscard]] bool Scrollable(const Node &n) {
	return n.type == wt::scroll || n.type == wt::listview || n.type == wt::treeview || n.type == wt::tableview || n.type == wt::codeeditor;
}

/// Espace réservé à une barre (épaisseur + marges) : le contenu n'y est jamais mis en page.
constexpr float kScrollbarSpace = kScrollbarW + 4.f;

/// En-tête fixe d'un tableau : seules les lignes de données défilent.
[[nodiscard]] float ScrollHeader(const Node &n) { return n.type == wt::tableview ? RowHeight(n) : 0.f; }

/// Barres visibles d'un conteneur défilant (le contenu déborde de la zone visible).
struct ScrollBars {
	bool vertical = false, horizontal = false;
	/// Emplacements TOUJOURS réservés (liste, tableau) : le contenu ne touche jamais la barre.
	bool reserveV = false, reserveH = false;
};
[[nodiscard]] ScrollBars BarsOf(const Node &n) {
	ScrollBars b;
	if (!Scrollable(n))
		return b;
	// Une liste / un arbre / un tableau réserve en permanence l'emplacement de la barre
	// verticale (et la barre horizontale pour le tableau) : le contenu ne passe jamais
	// dessous et la mise en page ne saute pas quand la barre apparaît.
	b.reserveV = n.type == wt::listview || n.type == wt::treeview || n.type == wt::tableview;
	b.reserveH = n.type == wt::tableview;
	const float viewW = n.content.w - (b.reserveV ? kScrollbarSpace : 0.f);
	const float viewH = n.content.h - ScrollHeader(n) - (b.reserveH ? kScrollbarSpace : 0.f);
	b.vertical = n.scroll.contentH > viewH + 0.5f;
	b.horizontal = n.scroll.contentW > viewW + 0.5f;
	if (b.horizontal && !b.vertical && !b.reserveH) // la barre horizontale réduit la hauteur visible
		b.vertical = n.scroll.contentH > viewH - kScrollbarSpace + 0.5f;
	return b;
}

/// Zone visible du contenu d'un conteneur défilant : sa boîte de contenu moins l'espace des barres.
[[nodiscard]] sdl3::FRect ViewportOf(const Node &n) {
	const ScrollBars b = BarsOf(n);
	const bool reserveV = b.vertical || b.reserveV;
	const bool reserveH = b.horizontal || b.reserveH;
	return {n.content.x, n.content.y, std::max(0.f, n.content.w - (reserveV ? kScrollbarSpace : 0.f)),
			std::max(0.f, n.content.h - (reserveH ? kScrollbarSpace : 0.f))};
}

/// Défilement maximal sur un axe (zone visible déduite des barres et de l'en-tête fixe).
[[nodiscard]] float MaxScroll(const Node &n, bool vertical) {
	const sdl3::FRect view = ViewportOf(n);
	return vertical ? std::max(0.f, n.scroll.contentH - (view.h - ScrollHeader(n))) : std::max(0.f, n.scroll.contentW - view.w);
}

/// Piste de la barre verticale (ou horizontale) d'un conteneur défilant, dans l'espace réservé.
[[nodiscard]] sdl3::FRect ScrollTrack(const Node &n, bool vertical) {
	const float pad = 2.f;
	const ScrollBars b = BarsOf(n);
	if (vertical) {
		const float top = n.content.y + ScrollHeader(n);
		return {n.content.Right() - kScrollbarW - pad, top + pad, kScrollbarW,
				std::max(0.f, n.content.Bottom() - top - 2.f * pad - (b.horizontal || b.reserveH ? kScrollbarSpace : 0.f))};
	}
	return {n.content.x + pad, n.content.Bottom() - kScrollbarW - pad, std::max(0.f, n.content.w - 2.f * pad - (b.vertical || b.reserveV ? kScrollbarSpace : 0.f)),
			kScrollbarW};
}

/// Le point est-il sur une barre visible ?
[[nodiscard]] bool OnScrollbar(const Node &n, float x, float y) {
	const ScrollBars bars = BarsOf(n);
	return (bars.vertical && ScrollTrack(n, true).Contains(x, y)) || (bars.horizontal && ScrollTrack(n, false).Contains(x, y));
}

/// Barre d'onglets (TabBar, bandeau d'un TabWidget) : onglets de largeur égale s'ils tiennent,
/// sinon à leur largeur naturelle, défilants entre deux flèches.
struct TabStrip {
	std::vector<sdl3::FRect> tabs; ///< défilement compris
	sdl3::FRect area{};			   ///< zone visible des onglets (hors flèches)
	sdl3::FRect back{}, forward{}; ///< flèches (débordement seulement)
	bool overflow = false;
	float total = 0.f; ///< largeur naturelle de tous les onglets
	[[nodiscard]] float MaxScroll() const noexcept { return overflow ? std::max(0.f, total - area.w) : 0.f; }
};

[[nodiscard]] TabStrip TabStripOf(sdl3::Canvas &canvas, const Node &n, const sdl3::FRect &strip) {
	TabStrip t;
	t.area = strip;
	const size_t count = n.tabs.size();
	if (count == 0)
		return t;
	const sdl3::CanvasFont font = FontOf(n.computed);
	std::vector<float> widths(count);
	for (size_t i = 0; i < count; ++i) {
		const bool hasIcon = i < n.tabIcons.size() && n.tabIcons[i];
		widths[i] = std::max(64.f, canvas.MeasureText(n.tabs[i], n.computed.fontSize, font) + (hasIcon ? 22.f : 0.f) + 28.f);
		t.total += widths[i];
	}
	if (t.total <= strip.w) { // tout tient : largeurs égales sur toute la barre
		const float w = strip.w / float(count);
		for (size_t i = 0; i < count; ++i)
			t.tabs.push_back({strip.x + float(i) * w, strip.y, w, strip.h});
		return t;
	}
	t.overflow = true;
	const float arrow = std::min(24.f, strip.h);
	t.back = {strip.x, strip.y, arrow, strip.h};
	t.forward = {strip.Right() - arrow, strip.y, arrow, strip.h};
	t.area = {strip.x + arrow, strip.y, std::max(0.f, strip.w - 2.f * arrow), strip.h};
	float x = t.area.x - std::clamp(n.scroll.x, 0.f, t.MaxScroll());
	for (size_t i = 0; i < count; ++i) {
		t.tabs.push_back({x, strip.y, widths[i], strip.h});
		x += widths[i];
	}
	return t;
}

/// Bande des onglets d'une barre (son contenu) ou d'un TabWidget (bandeau du haut).
[[nodiscard]] sdl3::FRect TabStripRect(const Node &n, bool tabWidget) {
	return tabWidget ? sdl3::FRect{n.content.x, n.content.y, n.content.w, n.computed.fontSize + 12.f} : n.content;
}

/// Onglets qui débordent : défilement borné ; onglet actif amené dans la zone visible quand il
/// change (une fois : on peut ensuite faire défiler ailleurs).
TabStrip UpdateTabScroll(sdl3::Canvas &canvas, Node &n, const sdl3::FRect &strip) {
	TabStrip t = TabStripOf(canvas, n, strip);
	if (!t.overflow) {
		n.scroll.x = 0.f;
		n.scroll.revealed = n.selectedIndex;
		return t;
	}
	if (n.selectedIndex != n.scroll.revealed && n.selectedIndex >= 0 && size_t(n.selectedIndex) < t.tabs.size()) {
		const sdl3::FRect &tab = t.tabs[size_t(n.selectedIndex)];
		if (tab.x < t.area.x)
			n.scroll.x -= t.area.x - tab.x;
		else if (tab.Right() > t.area.Right())
			n.scroll.x += tab.Right() - t.area.Right();
		n.scroll.revealed = n.selectedIndex;
	}
	n.scroll.x = std::clamp(n.scroll.x, 0.f, t.MaxScroll());
	return TabStripOf(canvas, n, strip);
}

/// Dessine les onglets (`tabWidget` : onglet actif sur le fond, souligné d'accent) et les flèches.
void DrawTabStrip(sdl3::Canvas &canvas, const Theme &theme, const Node &n, const TabStrip &t, bool tabWidget, sdl3::Color text, sdl3::Color hover,
				  float mouseX, float mouseY) {
	const sdl3::CanvasFont font = FontOf(n.computed);
	canvas.PushClip(t.area);
	for (size_t i = 0; i < t.tabs.size(); ++i) {
		const sdl3::FRect &tab = t.tabs[i];
		const bool active = int(i) == n.selectedIndex;
		const bool hovered = tab.Contains(mouseX, mouseY) && t.area.Contains(mouseX, mouseY);
		if (active) {
			if (tabWidget)
				canvas.FillRoundRect(tab, 4.f, theme.background);
			else
				canvas.FillRect(tab, theme.background);
		} else if (hovered) {
			canvas.FillRect(tab, sdl3::WithAlpha(hover, 120));
		}
		const sdl3::Color labelColor = active && tabWidget ? theme.text : text;
		const bool hasIcon = i < n.tabIcons.size() && n.tabIcons[i];
		if (hasIcon) {
			const float iconW = std::min(16.f, n.computed.fontSize + 2.f);
			const float textW = canvas.MeasureText(n.tabs[i], n.computed.fontSize, font);
			const float totalW = iconW + 6.f + textW;
			float x = tab.x + (tab.w - totalW) * 0.5f;
			canvas.Icon({x, tab.y + (tab.h - iconW) * 0.5f, iconW, iconW}, n.tabIcons[i], labelColor, iconW);
			x += iconW + 6.f;
			const float ty = tab.y + (tab.h - canvas.LineHeight(n.computed.fontSize, font)) * 0.5f;
			canvas.Text(x, ty, n.tabs[i], labelColor, n.computed.fontSize, font);
		} else {
			canvas.TextCentered(tab, n.tabs[i], labelColor, n.computed.fontSize, font);
		}
		if (active && tabWidget) // onglet ouvert : bordure basse à la couleur d'accent
			canvas.FillRect({tab.x + 8.f, tab.y + tab.h - 3.f, tab.w - 16.f, 3.f}, theme.accent);
	}
	canvas.PopClip();
	if (!t.overflow)
		return;
	const float scroll = std::clamp(n.scroll.x, 0.f, t.MaxScroll());
	const auto arrow = [&](const sdl3::FRect &r, icons::MaterialIcons icon, bool enabled) {
		if (enabled && r.Contains(mouseX, mouseY))
			canvas.FillRect(r, sdl3::WithAlpha(hover, 160));
		canvas.Icon(r, icons::Codepoint(icon), enabled ? text : sdl3::WithAlpha(text, 70), 18.f);
	};
	arrow(t.back, icons::MaterialIcons::CHEVRON_LEFT, scroll > 0.f);
	arrow(t.forward, icons::MaterialIcons::CHEVRON_RIGHT, scroll < t.MaxScroll());
}

/// Parties d'une barre de défilement : boutons fléchés (début / fin) et piste restante.
void ScrollStep(Node &s, bool vertical, float delta) {
	if (vertical)
		s.scroll.y = std::clamp(s.scroll.y + delta, 0.f, MaxScroll(s, true));
	else
		s.scroll.x = std::clamp(s.scroll.x + delta, 0.f, MaxScroll(s, false));
}

/// Géométrie d'une barre (flèches, piste, curseur) : la même que celle du mode immédiat
/// (`paint::ScrollbarGeometry`), pour le dessin comme pour la saisie.
[[nodiscard]] paint::ScrollbarLayout BarGeometry(const Node &n, bool vertical) {
	const sdl3::FRect view = ViewportOf(n);
	return paint::ScrollbarGeometry(ScrollTrack(n, vertical), vertical, vertical ? n.scroll.y : n.scroll.x, vertical ? n.scroll.contentH : n.scroll.contentW,
									vertical ? view.h - ScrollHeader(n) : view.w);
}

/// Dessine les barres visibles d'un conteneur défilant (dessin commun, dans l'espace réservé).
void DrawScrollbars(sdl3::Canvas &c, const paint::Palette &palette, const Node &n, float mouseX, float mouseY, const Node *dragged, bool draggedVertical) {
	const ScrollBars bars = BarsOf(n);
	const int held = std::abs(n.scroll.arrowDir) == 1 ? n.scroll.arrowDir : 0; // flèche maintenue (±2 : piste)
	for (const bool v : {true, false})
		if (v ? bars.vertical : bars.horizontal)
			paint::Scrollbar(c, palette, BarGeometry(n, v), v, mouseX, mouseY, held, dragged == &n && draggedVertical == v);
}

} // namespace

// ============================================================================
// Montage
// ============================================================================

namespace {

/// Reporte l'état d'interaction d'un nœud de l'ancien arbre sur son homologue du nouveau
/// (même type) : défilement, saisie en cours, section dépliée, fenêtre déplacée, partage
/// d'un séparateur, animation déjà jouée. Les valeurs voulues par l'application (texte,
/// coches, liaisons…) restent celles du nouvel arbre.
void CarryState(Node &now, const Node &old) {
	now.scroll.x = old.scroll.x;
	now.scroll.y = old.scroll.y;
	now.scroll.contentW = old.scroll.contentW;
	now.scroll.contentH = old.scroll.contentH;
	now.scroll.revealed = old.scroll.revealed;
	now.prevBounds = old.prevBounds;
	now.hasPrevBounds = old.hasPrevBounds;
	// Géométrie de la dernière mise en page : la saisie (survol, clic) précède la mise en page
	// de l'image et s'appuie sur elle — sans quoi un arbre reconstruit à chaque image ne
	// recevrait aucun clic.
	now.bounds = old.bounds;
	now.content = old.content;
	now.panel = old.panel;
	now.closeRect = old.closeRect;
	now.textView = old.textView;
	if (old.animTime < 0.f || old.animTime >= old.animDuration)
		now.animTime = old.animTime; // ne rejoue pas l'apparition à chaque reconstruction
	if (now.text == old.text && (now.type == wt::lineedit || now.type == wt::textarea || now.type == wt::codeeditor))
		now.textEdit = old.textEdit;
	if (now.type == wt::expander || now.type == wt::combobox)
		now.open = old.open;
	if (now.type == wt::menubar)
		now.openMenu = old.openMenu;
	if (now.type == wt::tableview || now.type == wt::listview) { // tri et largeurs choisis par l'utilisateur
		now.modelView.sortColumn = old.modelView.sortColumn;
		now.modelView.sortDescending = old.modelView.sortDescending;
		if (now.modelView.columnWidths.empty())
			now.modelView.columnWidths = old.modelView.columnWidths;
	}
	if (now.type == wt::treeview) { // nœuds dépliés et sélection conservés entre deux reconstructions
		now.modelView.expanded = old.modelView.expanded;
		now.modelView.selectedId = old.modelView.selectedId;
	}
	if ((now.type == wt::tabbar || now.type == wt::tabwidget) && !now.indexRef && now.tabs == old.tabs)
		now.selectedIndex = old.selectedIndex;
	if (now.type == wt::spinbox) { // saisie au clavier en cours : texte et curseur conservés
		now.text = old.text;
		now.textEdit = old.textEdit;
	}
	if (now.type == wt::splitter && !now.valueRef)
		now.value = old.value;
	if (now.type == wt::joystick) { // axe et base flottante conservés entre deux reconstructions
		now.joystick.value = old.joystick.value;
		now.joystick.displayX = old.joystick.displayX;
		now.joystick.displayY = old.joystick.displayY;
		now.joystick.active = old.joystick.active;
		now.joystick.hasBase = old.joystick.hasBase;
		now.joystick.base = old.joystick.base;
	}
	if (now.floating.active && old.floating.active && (old.floating.x != 0.f || old.floating.y != 0.f)) {
		now.floating.x = old.floating.x;
		now.floating.y = old.floating.y;
		if (now.floating.resizable) {
			now.floating.w = old.floating.w;
			now.floating.h = old.floating.h;
		}
	}
}

/// Apparie le nouvel arbre à l'ancien : par identifiant, sinon par rang parmi les enfants
/// d'un parent apparié (nœuds sans identifiant, de même type). Remplit `moved` (ancien → nouveau).
/// Mêmes sources de style : le calcul précédent reste valable (à parent inchangé).
[[nodiscard]] bool SameStyleSources(const Node &a, const Node &b) {
	return a.id == b.id && a.classes == b.classes && a.style == b.style && a.localSheets == b.localSheets && !b.dirty;
}
/// Mêmes données de mise en page, hors celles que `Ui::Refresh` compare à chaque image.
[[nodiscard]] bool SameLayoutSources(const Node &now, const Node &old) {
	const Node::I18nSource &src = old.i18n; // textes d'origine si l'ancien nœud est traduit
	const ModelView &a = now.modelView, &b = old.modelView;
	return now.children.size() == old.children.size() && now.options == (src.captured ? src.options : old.options) &&
		   now.tabs == (src.captured ? src.tabs : old.tabs) && now.wordWrap == old.wordWrap && now.ellipsis == old.ellipsis && now.password == old.password &&
		   now.valueDecimals == old.valueDecimals && now.valueMin == old.valueMin && now.valueMax == old.valueMax && now.showClose == old.showClose &&
		   now.menus.empty() && old.menus.empty() && a.columnWidths == b.columnWidths && a.columnWeights == b.columnWeights && a.tree.empty() && b.tree.empty();
}

/// Reporte l'état de l'ancien arbre sur le nouveau, et son style quand ses sources n'ont pas
/// changé (`styled` : celui du parent a été repris). Vrai si la mise en page reste valable.
bool Reconcile(Node &now, const Node *old, const std::unordered_map<std::string, NodePtr> &oldIndex, std::unordered_map<const Node *, Node *> &moved,
			   bool styled = true) {
	bool same = false;
	if (old && old->type == now.type) {
		CarryState(now, *old);
		moved[old] = &now;
		styled = styled && SameStyleSources(now, *old);
		if (styled) {
			now.computed = old->computed;
			now.state = old->state;
			now.styledState = old->styledState;
			now.textCache = old->textCache;
			now.floatingInside = old->floatingInside;
			now.dirty = false;
		}
		same = styled && SameLayoutSources(now, *old);
	} else {
		old = nullptr;
		styled = false;
	}
	for (size_t i = 0; i < now.children.size(); ++i) {
		Node &child = *now.children[i];
		const Node *match = nullptr;
		if (!child.id.empty()) {
			if (const auto it = oldIndex.find(child.id); it != oldIndex.end())
				match = it->second.get();
		} else if (old && i < old->children.size() && old->children[i]->id.empty()) {
			match = old->children[i].get();
		}
		same = Reconcile(child, match, oldIndex, moved, styled) && same;
	}
	return same;
}

/// Une règle dépend-elle de l'état d'un ancêtre (« .carte:hover .titre ») ?
[[nodiscard]] bool HasAncestorState(const StyleSheet &sheet) {
	return std::ranges::any_of(sheet.Rules(), [](const StyleRule &rule) {
		return std::ranges::any_of(rule.selectors, [](const Selector &sel) {
			return std::any_of(sel.parts.begin(), sel.parts.end() - 1, [](const CompoundSelector &part) { return part.states != State::None; });
		});
	});
}

} // namespace

/// Sélectionne la ligne `row` (liste ou tableau) ; un double clic l'active.
void Ui::SelectRow(Node &n, int row) {
	if (n.modelView.multiSelect) {
		std::set<int> &rows = n.modelView.selectedRows;
		if (!m_events->Shift())
			rows = {row};
		else if (rows.erase(row) == 0)
			rows.insert(row);
	}
	n.selectedIndex = row;
	if (n.modelView.onSelect)
		n.modelView.onSelect(row);
	const bool twice = m_lastClickNode == &n && m_time - m_lastClickTime < 0.4;
	m_lastClickNode = &n;
	m_lastClickTime = m_time;
	if (twice && n.modelView.onActivate)
		n.modelView.onActivate(row);
}

void Ui::FollowNodes(const std::unordered_map<const Node *, Node *> &moved) {
	const auto remap = [&](Node *n) -> Node * {
		const auto it = n ? moved.find(n) : moved.end();
		return it != moved.end() ? it->second : nullptr;
	};
	m_pressed = remap(m_pressed);
	m_hovered = remap(m_hovered);
	m_focus = remap(m_focus);
	m_prevHovered = remap(m_prevHovered);
	m_prevFocus = remap(m_prevFocus);
	m_openCombo = remap(m_openCombo); // liste déroulante ouverte : reste ouverte
	m_openMenuBar = remap(m_openMenuBar);
	m_bringToFront = nullptr;
	m_clicked = remap(m_clicked);
	m_joystick = remap(m_joystick);
	m_capture = remap(m_capture);
	m_dragSource = remap(m_dragSource);
	m_dragActive = m_dragActive && m_dragSource;
	m_scrollDrag = remap(m_scrollDrag);
	m_numberEdit = remap(m_numberEdit);
	m_lastClickNode = remap(m_lastClickNode); // double-clic à cheval sur une reconstruction
	m_selNode = remap(m_selNode);
	m_textClickNode = remap(m_textClickNode);
	m_selDragging = m_selDragging && (m_selNode || m_pressed);
}

void Ui::IndexActiveNodes() {
	m_bound.clear();
	m_watched.clear();
	m_ancestorStates = std::ranges::any_of(m_sheets, [](const StyleSheetPtr &sheet) { return HasAncestorState(*sheet); });
	const std::function<void(Node &)> visit = [&](Node &n) {
		if (n.valueRef || n.checkedRef || n.indexRef || n.textRef || n.visibleRef || n.enabledRef || n.tooltipRef || (n.joyXRef && n.joyYRef) || n.valueGet ||
			n.checkedGet || n.indexGet || n.textGet || n.visibleGet || n.enabledGet)
			m_bound.push_back({.node = &n, .text = {}});
		if (n.onHidden || n.onVisible || n.onEnable || n.onDisable || n.onResize)
			m_watched.push_back(&n);
		for (const StyleSheetPtr &sheet : n.localSheets)
			m_ancestorStates = m_ancestorStates || HasAncestorState(*sheet);
		for (NodePtr &child : n.children)
			visit(*child);
	};
	if (m_root)
		visit(*m_root);
	m_indexStale = false;
}

void Ui::Root(WidgetBuilder builder) {
	const NodePtr previous = std::move(m_root); // gardé vivant le temps de l'appariement
	const std::unordered_map<std::string, NodePtr> previousIndex = std::move(m_index);
	m_root = builder.Build();
	m_i18nVersion = 0; // nouvel arbre : traductions à poser
	m_indexStale = true;
	// État conservé d'une reconstruction à l'autre (panneaux reconstruits quand leurs données
	// changent) : défilement, saisie, glissé en cours… ; le reste de l'ancien arbre disparaît.
	std::unordered_map<const Node *, Node *> moved;
	if (!m_root || !Reconcile(*m_root, previous.get(), previousIndex, moved))
		m_layoutDirty = true;
	FollowNodes(moved);
	// Index identifiant → nœud (Find en O(1)) et chaînage des parents.
	m_index.clear();
	Node *autoFocus = nullptr;
	bool appeared = false; // `autoFocus` vient d'apparaître (palette, dialogue…) : il prend le clavier au bouton qui l'a ouvert
	std::unordered_set<const Node *> kept;
	for (const auto &[_, now] : moved)
		kept.insert(now);
	std::function<void(NodePtr &)> link = [&](NodePtr &n) {
		if (!n->id.empty())
			m_index[n->id] = n;
		if (n->autoFocus && !appeared && n->IsVisible())
			if (const bool isNew = !kept.contains(n.get()); isNew || !autoFocus) {
				autoFocus = n.get();
				appeared = isNew;
			}
		// États de transition : initialisés pour ne pas déclencher OnHidden/…
		// dès la première image d'un widget construit masqué/désactivé.
		n->prevHidden = n->hidden;
		n->prevDisabled = n->disabled;
		for (NodePtr &c : n->children) {
			c->parent = n.get();
			link(c);
		}
	};
	if (m_root)
		link(m_root);
	if (autoFocus && (appeared || !m_focus)) // champ marqué `.AutoFocus()` : la frappe y va directement
		m_focus = autoFocus;
}

bool Ui::Patch(std::string_view id, WidgetBuilder replacement) {
	if (!m_root || id.empty())
		return false;
	if (m_root->id == id) { // remplacement de la racine : réconciliation complète
		Root(std::move(replacement));
		return true;
	}
	const auto found = m_index.find(std::string(id));
	if (found == m_index.end() || !found->second || !found->second->parent)
		return false;
	Node *target = found->second.get();
	Node *parent = target->parent;
	auto &siblings = parent->children;
	const auto slotIt = std::find_if(siblings.begin(), siblings.end(), [target](const NodePtr &c) { return c.get() == target; });
	if (slotIt == siblings.end())
		return false;
	NodePtr oldRoot = *slotIt;
	NodePtr fresh = replacement.Build();
	if (!fresh)
		return false;
	if (fresh->id.empty())
		fresh->id = std::string(id);
	// Index de l'ancien sous-arbre et états à reporter (défilement, ouverture, sélection…).
	std::unordered_map<std::string, NodePtr> oldIds;
	std::function<void(const NodePtr &)> collect = [&](const NodePtr &n) {
		if (!n->id.empty())
			oldIds[n->id] = n;
		for (const NodePtr &c : n->children)
			collect(c);
	};
	collect(oldRoot);
	std::unordered_map<const Node *, Node *> moved;
	if (!Reconcile(*fresh, oldRoot.get(), oldIds, moved))
		m_layoutDirty = true;
	FollowNodes(moved);
	// Retrait des anciens identifiants, remplacement dans le parent, réindexation locale.
	std::function<void(const NodePtr &)> forget = [&](const NodePtr &n) {
		if (!n->id.empty())
			m_index.erase(n->id);
		for (const NodePtr &c : n->children)
			forget(c);
	};
	forget(oldRoot);
	fresh->parent = parent;
	*slotIt = fresh;
	std::function<void(const NodePtr &)> link = [&](const NodePtr &n) {
		if (!n->id.empty())
			m_index[n->id] = n;
		n->prevHidden = n->hidden;
		n->prevDisabled = n->disabled;
		for (const NodePtr &c : n->children) {
			c->parent = n.get();
			link(c);
		}
	};
	link(fresh);
	m_i18nVersion = 0; // traductions à reposer sur le sous-arbre remplacé
	m_indexStale = true;
	return true;
}

bool Ui::Focus(std::string_view id) {
	const auto it = m_index.find(std::string(id));
	if (it == m_index.end() || !it->second || !it->second->IsVisible() || !IsFocusable(*it->second))
		return false;
	m_focus = it->second.get();
	return true;
}

void Ui::CollectVisibleFocusable(Node &node, std::vector<Node *> &out) {
	if (!node.IsVisible())
		return;
	if (IsFocusable(node))
		out.push_back(&node);
	if (KindOf(node) == WidgetKind::TabWidget) {
		if (node.selectedIndex >= 0 && size_t(node.selectedIndex) < node.children.size())
			CollectVisibleFocusable(*node.children[size_t(node.selectedIndex)], out);
		return;
	}
	for (NodePtr &ch : node.children)
		CollectVisibleFocusable(*ch, out);
}

bool Ui::ActivateFocused() {
	if (!m_focus)
		return false;
	Node &n = *m_focus;
	if (n.disabled || !n.IsVisible())
		return false;
	const WidgetKind kind = KindOf(n);
	if (kind == WidgetKind::LineEdit || kind == WidgetKind::TextArea || kind == WidgetKind::CodeEditor)
		return false;
	if (n.onClick) {
		if (kind == WidgetKind::Toggle || kind == WidgetKind::Switch || kind == WidgetKind::Checkbox)
			n.checked = !n.checked;
		else if (kind == WidgetKind::Radio)
			n.checked = true;
		else if (kind == WidgetKind::ComboBox) {
			n.open = !n.open;
			m_openCombo = n.open ? &n : nullptr;
		}
		n.onClick();
		return true;
	}
	if (n.onKeyEnter) {
		n.onKeyEnter();
		return true;
	}
	return false;
}

bool Ui::GamepadNavigate(float dt) {
	if (!m_events || !m_root)
		return false;
	// Un champ de saisie garde le clavier pour lui : la manette n'y déplace pas le focus.
	if (Typing())
		return false;
	const auto btn = [&](SDL_GamepadButton b) { return m_events->GamepadButton(b).IsPressed(); };
	float sx = float(m_events->GamepadAxis(SDL_GAMEPAD_AXIS_LEFTX)) / 32767.f;
	float sy = float(m_events->GamepadAxis(SDL_GAMEPAD_AXIS_LEFTY)) / 32767.f;
	int dx = (btn(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || sx > 0.55f ? 1 : 0) - (btn(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || sx < -0.55f ? 1 : 0);
	int dy = (btn(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || sy > 0.55f ? 1 : 0) - (btn(SDL_GAMEPAD_BUTTON_DPAD_UP) || sy < -0.55f ? 1 : 0);
	if (dx != 0 && dy != 0) {
		if (std::abs(sx) > std::abs(sy))
			dy = 0;
		else
			dx = 0;
	}
	if (m_padResync) { // une direction maintenue pendant une capture ne doit pas naviguer
		m_padDirX = dx;
		m_padDirY = dy;
		m_padRepeat = 0.f;
		if (dx == 0 && dy == 0)
			m_padResync = false;
		return false;
	}
	const bool changedDir = dx != m_padDirX || dy != m_padDirY;
	m_padDirX = dx;
	m_padDirY = dy;
	if (dx == 0 && dy == 0)
		m_padRepeat = 0.f;
	const bool move = (dx != 0 || dy != 0) && (changedDir || (m_padRepeat -= dt) <= 0.f);
	if (move) {
		if (changedDir)
			m_padRepeat = 0.32f;
		else
			m_padRepeat = 0.12f;
		// Un curseur ou une liste au focus se règle horizontalement avant de déplacer le focus.
		if (m_focus && dy == 0 && dx != 0) {
			const WidgetKind kind = KindOf(*m_focus);
			if (kind == WidgetKind::Slider || kind == WidgetKind::Knob || kind == WidgetKind::SpinBox) {
				Node &f = *m_focus;
				const float span = f.valueMax - f.valueMin;
				const float step = f.step > 0.f ? f.step : std::max(0.01f, span / 20.f);
				const float value = std::clamp(f.value + float(dx) * step, f.valueMin, f.valueMax);
				if (value != f.value) {
					f.value = value;
					if (f.onChanged)
						f.onChanged(value);
				}
				return true;
			}
			if (kind == WidgetKind::ComboBox && !m_focus->options.empty()) {
				Node &f = *m_focus;
				const int next = std::clamp(f.selectedIndex + dx, 0, int(f.options.size()) - 1);
				if (next != f.selectedIndex) {
					f.selectedIndex = next;
					if (f.onIndexChanged)
						f.onIndexChanged(next);
				}
				return true;
			}
		}
		std::vector<Node *> order;
		CollectVisibleFocusable(*m_root, order);
		if (!order.empty()) {
			const auto centerOf = [](Node *n) { return sdl3::FPoint{n->bounds.x + n->bounds.w * 0.5f, n->bounds.y + n->bounds.h * 0.5f}; };
			if (!m_focus || std::find(order.begin(), order.end(), m_focus) == order.end()) {
				m_focus = order.front();
			} else {
				const sdl3::FPoint from = centerOf(m_focus);
				Node *best = nullptr;
				float bestScore = 1e30f;
				for (Node *candidate : order) {
					if (candidate == m_focus)
						continue;
					const sdl3::FPoint to = centerOf(candidate);
					const float vx = to.x - from.x, vy = to.y - from.y;
					const float along = vx * float(dx) + vy * float(dy);
					if (along <= 1.f)
						continue;
					const float aside = std::abs(vx * float(dy) - vy * float(dx));
					const float score = along + aside * 2.5f;
					if (score < bestScore) {
						bestScore = score;
						best = candidate;
					}
				}
				if (best)
					m_focus = best;
			}
			if (m_focus)
				(void)Reveal(*m_focus);
		}
	}
	// A / Croix : valider le widget au focus ; B / Cercle est laissé à l'écran (retour).
	if (m_events->GamepadButton(SDL_GAMEPAD_BUTTON_SOUTH).IsJustPressed() && !m_blocked) {
		if (!m_focus || !m_focus->IsVisible()) {
			std::vector<Node *> order;
			CollectVisibleFocusable(*m_root, order);
			if (!order.empty()) {
				m_focus = order.front();
				return true;
			}
		}
		(void)ActivateFocused();
	}
	return false;
}

bool Ui::OpenMenu(std::string_view id, sdl3::FPoint at) {
	const auto it = m_index.find(std::string(id));
	if (m_blocked || it == m_index.end() || !it->second || !it->second->contextMenu || it->second->menus.empty())
		return false;
	if (m_openMenuBar)
		m_openMenuBar->openMenu = m_openMenuBar->openSubMenu = -1;
	Node &owner = *it->second;
	owner.openMenu = 0;
	owner.openSubMenu = -1;
	owner.menuX = at.x;
	owner.menuY = at.y;
	m_openMenuBar = &owner;
	return true;
}

sdl3::FRect Ui::MenuOwnerBounds() const noexcept { return m_openMenuBar ? m_openMenuBar->bounds : sdl3::FRect{m_mouseX, m_mouseY, 0.f, 0.f}; }

float Ui::ContentHeight() const {
	if (!m_root)
		return 0.f;
	const Node &r = *m_root;
	if (r.type == wt::scroll) // un défilement mesure 0 : hauteur du contenu défilé
		return r.scroll.contentH > 0.f ? r.scroll.contentH + r.computed.paddingTop + r.computed.paddingBottom : 0.f;
	const LengthBasis basis{m_viewport.w, r.computed.fontSize, m_rootFontSize, m_viewport.w, m_viewport.h, 1.f};
	return ContentSize(*m_canvas, r, basis, false);
}

void Ui::PresentInline(Context &ctx) {
	const float h = ContentHeight();
	Present(ctx.Dt(), ctx.Next(h > 0.f ? h : 1.f));
}

void Ui::EndNumberEdit(bool commit) {
	Node *n = m_numberEdit;
	m_numberEdit = nullptr;
	if (!n)
		return;
	if (m_focus == n)
		m_focus = nullptr;
	if (!commit)
		return;
	// Virgule acceptée comme séparateur décimal ; texte invalide : valeur inchangée.
	std::string text = n->text;
	std::ranges::replace(text, ',', '.');
	const char *first = text.data(), *last = text.data() + text.size();
	while (first < last && *first == ' ')
		++first;
	if (first < last && *first == '+')
		++first;
	float parsed = 0.f;
	const core::FloatParse number = core::ParseFloat(first, last);
	if (!number.ok || number.end == first)
		return;
	parsed = number.value;
	const float v = std::clamp(parsed, n->valueMin, n->valueMax);
	if (v != n->value) {
		n->value = v;
		if (n->onChanged)
			n->onChanged(v);
	}
}

Widget Ui::Find(std::string_view id) const {
	const auto it = m_index.find(std::string(id));
	return it != m_index.end() ? Widget(it->second) : Widget();
}

bool Ui::IsBlocking() const {
	if (m_blocked || m_openCombo || m_openMenuBar)
		return true;
	return m_root && HasVisibleModal(*m_root);
}

// ============================================================================
// Résolution des styles (cascade)
// ============================================================================

namespace {

bool MatchSelector(const Node &node, const std::vector<const Node *> &ancestors, bool isRoot, bool scopeOwner,
				   const Selector &sel) {
	// Vérifie le sujet (dernier composé) contre le nœud.
	const CompoundSelector &subject = sel.Subject();
	{
		ElementData e;
		e.type = node.type;
		e.id = node.id;
		e.classes = &node.classes;
		e.state = node.state;
		e.isRoot = isRoot;
		e.isScopeOwner = scopeOwner;
		if (!MatchCompound(subject, e))
			return false;
	}
	// Remonte les combinateurs (descendant / enfant) sur la chaîne des ancêtres.
	// ancestors[i] est l'ancêtre au rang i (ancestors.back() = parent direct).
	size_t idx = ancestors.size();
	for (size_t k = sel.parts.size() - 1; k > 0; --k) {
		const Combinator comb = sel.combinators[k - 1];
		const CompoundSelector &part = sel.parts[k - 1];
		if (comb == Combinator::Child) {
			if (idx == 0)
				return false;
			const Node *anc = ancestors[--idx];
			ElementData e;
			e.type = anc->type;
			e.id = anc->id;
			e.classes = &anc->classes;
			e.state = anc->state;
			e.isRoot = false;
			e.isScopeOwner = scopeOwner;
			if (!MatchCompound(part, e))
				return false;
		} else { // Descendant
			bool found = false;
			while (idx > 0) {
				const Node *anc = ancestors[--idx];
				ElementData e;
				e.type = anc->type;
				e.id = anc->id;
				e.classes = &anc->classes;
				e.state = anc->state;
				e.isRoot = false;
				e.isScopeOwner = scopeOwner;
				if (MatchCompound(part, e)) {
					found = true;
					break;
				}
			}
			if (!found)
				return false;
		}
	}
	return true;
}

void ApplySheet(ComputedStyle &style, const StyleSheet &sheet, const Node &node,
				const std::vector<const Node *> &ancestors, bool isRoot, bool scopeOwner) {
	struct Match {
		const StyleProps *props;
		uint32_t spec;
		size_t order;
	};
	std::vector<Match> matches;
	for (const StyleRule &rule : sheet.Rules())
		for (const Selector &sel : rule.selectors)
			if (MatchSelector(node, ancestors, isRoot, scopeOwner, sel))
				matches.push_back({&rule.props, sel.specificity, rule.order});
	// Ordre croissant de (spécificité, ordre) : le plus spécifique l'emporte.
	std::stable_sort(matches.begin(), matches.end(), [](const Match &a, const Match &b) {
		if (a.spec != b.spec)
			return a.spec < b.spec;
		return a.order < b.order;
	});
	for (const Match &m : matches)
		style.Apply(*m.props);
}

} // namespace

namespace {

/// Apparence par défaut des contrôles, tirée du thème : un bouton ou un champ reste lisible
/// et réagit au survol sans aucune feuille CSS. Les feuilles et le style inline, appliqués
/// ensuite, priment ; les boutons d'outil, entrées de liste et de menu restent plats.
void SeedWidgetDefaults(ComputedStyle &c, const Node &n, const Theme &th) {
	const bool button = n.type == wt::button || n.type == wt::toggle;
	const bool field = n.type == wt::lineedit || n.type == wt::textarea || n.type == wt::spinbox || n.type == wt::combobox;
	if (!button && !field)
		return;
	const auto has = [&](std::string_view cls) { return std::ranges::find(n.classes, cls) != n.classes.end(); };
	const bool hover = HasState(n.state, State::Hover), active = HasState(n.state, State::Active) || (n.type == wt::toggle && n.checked);
	sdl3::Color bg = active ? th.widgetActive : hover ? th.widgetHover : th.widget;
	if (button) {
		const bool primary = has("primary"), danger = has("danger"), success = has("success");
		if (primary || danger || success) {
			const sdl3::Color base = primary ? th.accent : danger ? th.danger : th.success;
			bg = active ? sdl3::MixColor(base, sdl3::Rgba(0, 0, 0), 0.15f) : hover ? sdl3::MixColor(base, sdl3::Rgba(255, 255, 255), 0.12f) : base;
			c.color = primary ? th.accentText : sdl3::Rgba(255, 255, 255);
		}
	} else {
		// Champ : filet discret, couleur d'accent au focus.
		c.borderColor = HasState(n.state, State::Focus) ? th.accent : hover ? sdl3::MixColor(th.panelBorder, th.text, 0.2f) : th.panelBorder;
		c.borderTopWidth = c.borderRightWidth = c.borderBottomWidth = c.borderLeftWidth = 1.f;
	}
	c.backgroundColor = bg;
	c.borderTopLeftRadius = c.borderTopRightRadius = c.borderBottomRightRadius = c.borderBottomLeftRadius = std::max(0.f, th.radius - 1.f);
}

} // namespace

bool ComputedStyle::SameLayout(const ComputedStyle &other) const {
	if (HasBorder() != other.HasBorder())
		return false;
	ComputedStyle a = *this;
	a.borderColor = other.borderColor;
	a.backgroundColor = other.backgroundColor;
	a.color = other.color;
	a.accentColor = other.accentColor;
	a.widgetColor = other.widgetColor;
	a.widgetHoverColor = other.widgetHoverColor;
	a.widgetActiveColor = other.widgetActiveColor;
	a.titleColor = other.titleColor;
	a.opacity = other.opacity;
	a.underline = other.underline;
	a.cursor = other.cursor;
	a.borderTopLeftRadius = other.borderTopLeftRadius;
	a.borderTopRightRadius = other.borderTopRightRadius;
	a.borderBottomRightRadius = other.borderBottomRightRadius;
	a.borderBottomLeftRadius = other.borderBottomLeftRadius;
	return a == other;
}

namespace {
/// Valeurs transmises aux enfants (voir l'héritage de `ResolveStyle`).
[[nodiscard]] bool SameInherited(const ComputedStyle &a, const ComputedStyle &b) {
	return a.color == b.color && a.fontSize == b.fontSize && a.fontWeight == b.fontWeight && a.fontStyle == b.fontStyle && a.fontFamily == b.fontFamily && a.underline == b.underline &&
		   a.textAlign == b.textAlign && a.accentColor == b.accentColor && a.widgetColor == b.widgetColor && a.widgetHoverColor == b.widgetHoverColor &&
		   a.widgetActiveColor == b.widgetActiveColor && a.titleColor == b.titleColor;
}
// Fond aux coins arrondis. Un côté dont les deux coins sont droits (un onglet posé
// sur son panneau) est obtenu en prolongeant la forme hors de la boîte, qui rogne.
void FillCorners(sdl3::Canvas &canvas, const sdl3::FRect &box, const ComputedStyle &c, float radius) {
	if (radius <= 0.f) {
		canvas.FillRect(box, c.backgroundColor);
		return;
	}
	const bool tl = c.borderTopLeftRadius > 0.f, tr = c.borderTopRightRadius > 0.f;
	const bool br = c.borderBottomRightRadius > 0.f, bl = c.borderBottomLeftRadius > 0.f;
	sdl3::FRect shape = box;
	if (!bl && !br)
		shape.h += radius;
	if (!tl && !tr) {
		shape.y -= radius;
		shape.h += radius;
	}
	if (!tr && !br)
		shape.w += radius;
	if (!tl && !bl) {
		shape.x -= radius;
		shape.w += radius;
	}
	const bool extended = shape.w != box.w || shape.h != box.h;
	if (extended)
		canvas.PushClip(box);
	canvas.FillRoundRect(shape, radius, c.backgroundColor);
	if (extended)
		canvas.PopClip();
}

} // namespace

void Ui::UpdateStyles(Node &node, const Node *parent, bool force) {
	if (force || node.restyle) {
		const ComputedStyle before = node.computed;
		const bool structure = node.dirty;
		ResolveStyle(node, parent, parent ? &parent->computed : nullptr, parent == nullptr);
		if (!before.SameLayout(node.computed))
			m_layoutDirty = true;
		// Les enfants suivent si une valeur héritée change, ou si un sélecteur peut viser ce nœud.
		force = force || structure || m_ancestorStates || !SameInherited(before, node.computed);
	}
	if (!node.IsVisible() && !force) // sous-arbre caché : traité quand il réapparaît
		return;
	for (NodePtr &child : node.children)
		UpdateStyles(*child, &node, force);
}

void Ui::ResolveStyle(Node &node, const Node *parent, const ComputedStyle *parentStyle, bool isRoot) {
	ComputedStyle c{};
	// Héritage (couleur, police, couleurs sémantiques).
	if (parentStyle) {
		c.color = parentStyle->color;
		c.fontSize = parentStyle->fontSize;
		c.fontWeight = parentStyle->fontWeight;
		c.fontStyle = parentStyle->fontStyle;
		c.fontFamily = parentStyle->fontFamily;
		c.underline = parentStyle->underline;
		c.textAlign = parentStyle->textAlign;
		c.accentColor = parentStyle->accentColor;
		c.widgetColor = parentStyle->widgetColor;
		c.widgetHoverColor = parentStyle->widgetHoverColor;
		c.widgetActiveColor = parentStyle->widgetActiveColor;
		c.titleColor = parentStyle->titleColor;
	}
	// Chaîne des ancêtres pour les sélecteurs combinés.
	std::vector<const Node *> ancestors;
	for (const Node *p = parent; p; p = p->parent)
		ancestors.push_back(p);
	std::reverse(ancestors.begin(), ancestors.end());
	// Ancêtre immédiat en dernier (pour les combinateurs enfant).

	SeedWidgetDefaults(c, node, m_theme);
	// Feuilles globales.
	for (const StyleSheetPtr &sheet : m_sheets)
		ApplySheet(c, *sheet, node, ancestors, isRoot, /*scopeOwner=*/false);
	// Feuilles locales (portée : ce widget → `this` le désigne).
	for (const StyleSheetPtr &sheet : node.localSheets)
		ApplySheet(c, *sheet, node, ancestors, isRoot, /*scopeOwner=*/true);
	// Style inline (le plus fort).
	c.Apply(node.style);
	// Widget désactivé : couleurs estompées (le grisé est visuel, l'interaction
	// est déjà coupée par HitTest / IsFocusable).
	if (node.disabled) {
		const auto dim = [](sdl3::Color col) { return sdl3::WithAlpha(col, uint8_t(std::max(0, int(col.a) * 45 / 100))); };
		c.color = dim(c.color);
		c.backgroundColor = dim(c.backgroundColor);
	}
	node.computed = c;
	node.dirty = node.restyle = false;
	node.styledState = node.state;
	++m_renderStats.restyled;
}

bool Ui::Refresh(Node &n, uint64_t &layoutKey) {
	const auto mix = [&layoutKey](auto value) {
		uint64_t bits = 0;
		static_assert(sizeof value <= sizeof bits);
		std::memcpy(&bits, &value, sizeof value);
		layoutKey = (layoutKey ^ bits) * 0x9E3779B97F4A7C15ull;
		layoutKey ^= layoutKey >> 32;
	};
	// Pseudo-classes CSS : le pointeur a posé Hover / Active, le reste découle du nœud.
	State state = n.state & (State::Hover | State::Active | State::Selected);
	if (n.checked) state = state | State::Checked;
	if (n.disabled) state = state | State::Disabled;
	if (&n == m_focus) state = state | State::Focus;
	if (n.open) state = state | State::Open;
	n.state = state;
	n.restyle = n.dirty || state != n.styledState;
	if (n.animTime >= 0.f && n.animTime < n.animDuration) {
		n.animTime = std::min(n.animDuration, n.animTime + m_dt);
		mix(n.animTime);
	}
	mix(n.IsVisible());
	if (n.hidden)
		return false;
	// Données lues par la mise en page (le style est comparé à part, dans `UpdateStyles`).
	mix(std::hash<std::string_view>{}(n.text));
	if (!n.placeholder.empty())
		mix(std::hash<std::string_view>{}(n.placeholder));
	mix(n.children.size());
	mix((uint32_t(n.open) << 1 | uint32_t(n.icon != 0 || n.iconImage)) ^ uint32_t(n.selectedIndex) << 2);
	if (n.type == wt::splitter || n.valueDecimals >= 0)
		mix(n.value);
	mix(n.scroll.x);
	mix(n.scroll.y);
	mix(n.scroll.contentW);
	mix(n.scroll.contentH);
	if (n.floating.active)
		for (const float v : {n.floating.x, n.floating.y, n.floating.w, n.floating.h})
			mix(v);
	if (n.modelView.model.rowCount)
		mix(n.modelView.model.rowCount());
	if (n.type == wt::treeview) {
		mix(n.modelView.tree.size());
		for (const std::string &id : n.modelView.expanded)
			mix(std::hash<std::string_view>{}(id));
	}
	bool floating = false;
	for (NodePtr &child : n.children) {
		const bool inside = Refresh(*child, layoutKey);
		floating = floating || inside || (child->floating.active && child->IsVisible());
	}
	n.floatingInside = floating;
	return floating;
}

const std::vector<std::string> &Ui::DisplayLines(Node &node, float width, float size, sdl3::CanvasFont font) {
	uint64_t key = std::hash<std::string_view>{}(node.text);
	for (const uint64_t part : {uint64_t(std::bit_cast<uint32_t>(width)), uint64_t(std::bit_cast<uint32_t>(size)), uint64_t(font) + 1, m_canvas->MetricsVersion(),
								uint64_t(node.wordWrap)})
		key = (key ^ part) * 0x9E3779B97F4A7C15ull + (key >> 29);
	if (node.textCache.key != key || node.textCache.lines.empty()) {
		node.textCache.key = key;
		if (node.wordWrap)
			node.textCache.lines = WrapText(*m_canvas, node.text, width, size, font);
		else
			node.textCache.lines = {EllipsizeText(*m_canvas, node.text, width, size, font)};
	}
	return node.textCache.lines;
}

// ============================================================================
// Mise en page (flex / grid)
// ============================================================================

void Ui::LayoutNode(Node &node, const sdl3::FRect &available, const LayoutContext &given) {
	if (!node.IsVisible())
		return;
	const ComputedStyle &c = node.computed;
	LayoutContext ctx = given; // les enfants repartent de zéro
	ctx.sizedW = ctx.sizedH = false;
	const math::Sides margin = c.Margin();
	const math::Sides border = c.BorderBox();
	const math::Sides padding = c.Padding();

	// Boîte de bordure : disponible moins marge.
	sdl3::FRect box = {available.x + margin.left, available.y + margin.top,
					 std::max(0.f, available.w - margin.H()), std::max(0.f, available.h - margin.V())};

	const LengthBasis b{available.w, c.fontSize, ctx.rootFontSize, ctx.viewportW, ctx.viewportH, 1.f};
	LengthBasis bh = b; // les pourcentages de hauteur se rapportent à la hauteur du parent
	bh.parent = available.h;

	// Modal : le fond (scrim) recouvre TOUTE la zone disponible ; un panneau
	// centré (largeur/hauteur explicites, sinon par défaut) porte le titre, le
	// bouton croix et les enfants. Nœud à part entière : placé dans l'arbre, il
	// masque au hit-test tous les widgets déclarés avant lui (à la racine, tout).
	if (node.type == wt::modal) {
		node.bounds = box;
		const float pad = 12.f;
		const float titleH = c.fontSize + 16.f;
		const bool hasW = !c.width.IsAuto() && !c.width.IsFr() && !c.width.IsContent();
		const bool hasH = !c.height.IsAuto() && !c.height.IsFr() && !c.height.IsContent();
		float panelW = hasW ? c.width.Resolve(b) : 420.f;
		if (!c.minWidth.IsAuto())
			panelW = std::max(panelW, c.minWidth.Resolve(b));
		if (!c.maxWidth.IsAuto())
			panelW = std::min(panelW, c.maxWidth.Resolve(b));
		// La croix est un widget à part, hors du flux vertical du corps.
		Node *closeNode = nullptr;
		for (NodePtr &child : node.children)
			if (child->modalCloseButton) {
				closeNode = child.get();
				break;
			}
		float bodyH = 0.f;
		for (NodePtr &child : node.children) {
			if (!child->IsVisible() || child->modalCloseButton)
				continue;
			bodyH += IntrinsicHeight(*m_canvas, *child, b) + c.gap;
		}
		if (bodyH > 0.f)
			bodyH -= c.gap;
		float panelH = hasH ? c.height.Resolve(bh) : (titleH + bodyH + 2.f * pad);
		if (!c.minHeight.IsAuto())
			panelH = std::max(panelH, c.minHeight.Resolve(bh));
		if (!c.maxHeight.IsAuto())
			panelH = std::min(panelH, c.maxHeight.Resolve(bh));
		panelW = std::max(0.f, std::min(panelW, box.w - 2.f * pad));
		panelH = std::max(0.f, std::min(panelH, box.h - 2.f * pad));
		sdl3::FRect panel{box.x + (box.w - panelW) * 0.5f, box.y + (box.h - panelH) * 0.5f, panelW, panelH};
		node.panel = panel;
		node.closeRect = {panel.Right() - titleH, panel.y, titleH, titleH};
		sdl3::FRect body{panel.x + pad, panel.y + titleH, std::max(0.f, panel.w - 2.f * pad),
					   std::max(0.f, panel.h - titleH - pad)};
		node.content = body;
		// Hauteur restante du panneau : partagée entre les enfants `Grow()` (un enfant unique
		// remplit le corps) — une liste défilante ou un pied de boutons trouvent leur place.
		int shown = 0;
		float growSum = 0.f, fixedH = 0.f;
		for (NodePtr &child : node.children)
			if (child->IsVisible() && !child->modalCloseButton) {
				++shown;
				growSum += child->computed.flexGrow;
			}
		const bool fillSingle = shown == 1 && growSum <= 0.f;
		for (NodePtr &child : node.children)
			if (child->IsVisible() && !child->modalCloseButton && child->computed.flexGrow <= 0.f && !fillSingle)
				fixedH += IntrinsicHeight(*m_canvas, *child, b);
		const float spare = std::max(0.f, body.h - fixedH - c.gap * float(std::max(0, shown - 1)));
		float y = body.y;
		for (NodePtr &child : node.children) {
			if (!child->IsVisible() || child->modalCloseButton)
				continue;
			const float grow = child->computed.flexGrow;
			const float h = fillSingle ? body.h : grow > 0.f ? spare * grow / growSum : IntrinsicHeight(*m_canvas, *child, b);
			LayoutNode(*child, sdl3::FRect{body.x, y, body.w, h}, ctx);
			y += h + c.gap;
		}
		// Croix : bouton réel, placé dans le coin supérieur droit du panneau.
		if (closeNode) {
			closeNode->hidden = !node.showClose;
			if (closeNode->IsVisible()) {
				const float inset = 4.f;
				LayoutNode(*closeNode, sdl3::FRect{node.closeRect.x + inset, node.closeRect.y + inset,
												  std::max(0.f, titleH - 2.f * inset), std::max(0.f, titleH - 2.f * inset)}, ctx);
			}
		}
		return;
	}

	const bool fitW = c.width.IsContent(), fitH = c.height.IsContent();
	const bool hasW = !given.sizedW && !c.width.IsAuto() && !c.width.IsFr() && !fitW;
	const bool hasH = !given.sizedH && !c.height.IsAuto() && !c.height.IsFr() && !fitH;
	if (hasW)
		box.w = c.width.Resolve(b);
	if (hasH)
		box.h = c.height.Resolve(bh);
	if (fitW)
		box.w = ContentSize(*m_canvas, node, b, true); // largeur de la plus grande chaîne
	if (fitH)
		box.h = ContentSize(*m_canvas, node, b, false);
	// min/max.
	if (!c.minWidth.IsAuto())
		box.w = std::max(box.w, c.minWidth.Resolve(b));
	if (!c.maxWidth.IsAuto())
		box.w = std::min(box.w, c.maxWidth.Resolve(b));
	if (!c.minHeight.IsAuto())
		box.h = std::max(box.h, c.minHeight.Resolve(bh));
	if (!c.maxHeight.IsAuto())
		box.h = std::min(box.h, c.maxHeight.Resolve(bh));

	// Animation de glissé : décalage vertical pendant l'animation.
	if (node.animTime >= 0.f && node.animTime < node.animDuration) {
		const float t = Ease(node.animTime / node.animDuration, node.animEasing);
		box.y += (1.f - t) * node.animOffset;
	}

	node.bounds = box;

	// Boîte de contenu (intérieur padding + bordure).
	sdl3::FRect content = {box.x + border.left + padding.left, box.y + border.top + padding.top,
						 std::max(0.f, box.w - border.H() - padding.H()), std::max(0.f, box.h - border.V() - padding.V())};
	node.content = content;

	// Fenêtre flottante (SubWindow / Popup) : position et taille absolues,
	// hors du flux flex/grid ; les enfants s'empilent verticalement dans le corps.
	if (node.floating.active) {
		Floating &f = node.floating;
		const auto heightOf = [&](const Node &child) { return ContentSize(*m_canvas, child, b, false) + child.computed.marginTop + child.computed.marginBottom; };
		float height = f.h;
		if (height <= 0.f && node.type == wt::popup) { // à la hauteur du contenu
			height = border.V() + padding.V();
			int shown = 0;
			for (const NodePtr &child : node.children)
				if (child->IsVisible())
					height += heightOf(*child) + (shown++ > 0 ? c.gap : 0.f);
		}
		if (f.anchored && m_root) {
			constexpr float kMargin = 6.f;
			const sdl3::FRect &view = m_root->bounds;
			f.x = std::max(view.x + kMargin, std::min(f.anchor.x + (f.anchor.w - f.w) * 0.5f, view.Right() - f.w - kMargin));
			f.y = f.anchor.Bottom() + kMargin;
			if (f.y + height > view.Bottom() - kMargin && f.anchor.y - kMargin - height >= view.y)
				f.y = f.anchor.y - kMargin - height;
			f.y = std::max(view.y, std::min(f.y, view.Bottom() - height - kMargin));
		}
		node.bounds = {f.x, f.y, f.w, height};
		sdl3::FRect body = node.bounds;
		if (node.type == wt::subwindow) {
			const float titleH = c.fontSize + 12.f;
			body.y += titleH;
			body.h = std::max(0.f, body.h - titleH);
		}
		body.x += border.left + padding.left;
		body.y += border.top + padding.top;
		body.w = std::max(0.f, body.w - border.H() - padding.H());
		body.h = std::max(0.f, body.h - border.V() - padding.V());
		node.content = body;
		float y = body.y;
		for (NodePtr &child : node.children) {
			if (!child->IsVisible())
				continue;
			const ComputedStyle &cc = child->computed;
			LayoutNode(*child, sdl3::FRect{body.x, y, body.w, heightOf(*child)}, ctx);
			y = child->bounds.Bottom() + cc.marginBottom + c.gap;
		}
		return;
	}

	// Expander : en-tête cliquable puis corps (enfants). Fermé → pas d'enfants.
	if (node.type == wt::expander) {
		const float titleH = c.fontSize + 12.f;
		content.y += titleH;
		content.h = std::max(0.f, content.h - titleH);
		node.content = content;
		if (!node.open)
			return;
	}

	// TabWidget : barre d'onglets puis corps de l'onglet actif.
	if (node.type == wt::tabwidget) {
		const float barH = c.fontSize + 12.f;
		sdl3::FRect body = content;
		body.y += barH;
		body.h = std::max(0.f, body.h - barH);
		if (node.selectedIndex >= 0 && size_t(node.selectedIndex) < node.children.size())
			LayoutNode(*node.children[size_t(node.selectedIndex)], body, ctx);
		return;
	}

	// ListView / TreeView / TableView : hauteur du contenu (défilement virtuel).
	// Ces widgets n'ont pas d'enfants : leurs lignes viennent d'un modèle.
	if (node.type == wt::listview || node.type == wt::treeview || node.type == wt::tableview) {
		const float rowH = RowHeight(node);
		size_t n = 0;
		if (node.type == wt::listview)
			n = node.modelView.model.rowCount();
		else if (node.type == wt::tableview)
			n = node.modelView.model.rowCount(); // l'en-tête est fixe, seules les données défilent
		else {
			std::vector<FlatRow> rows;
			Flatten(node.modelView.tree, node.modelView.expanded, rows);
			n = rows.size();
		}
		node.scroll.contentH = float(n) * rowH;
		return;
	}

	// Enfants flottants : position absolue, hors du flux flex/grid.
	for (NodePtr &child : node.children)
		if (child->IsVisible() && child->floating.active)
			LayoutNode(*child, available, ctx);

	if (node.type == wt::panel) {
		// Corps sous le titre : le rendu dessine le titre juste au-dessus de `content`.
		const float titleH = c.fontSize + 10.f;
		content.y += titleH;
		content.h = std::max(0.f, content.h - titleH);
		node.content = content;
	}

	if (node.type == wt::settingrow) {
		// Contrôle à droite, centré (en ligne), ou sous l'en-tête (empilé) : même géométrie qu'au rendu.
		const SettingRowGeometry g = MeasureSettingRow(*m_canvas, node, content.w, b);
		if (g.inlineControl) {
			const float h = std::min(content.h, g.ctrlH);
			content = {content.Right() - g.ctrlW, content.y + std::max(0.f, (content.h - h) * 0.5f), g.ctrlW, h};
		} else {
			content.y += g.headH + 6.f;
			content.h = std::max(0.f, content.h - g.headH - 6.f);
		}
		node.content = content;
	}

	// Enfants positionnés (`position: absolute`) : hors du flux, placés dans la boîte
	// de remplissage du parent par left/top/right/bottom, sinon par leur ancre.
	for (NodePtr &child : node.children)
		if (child->IsVisible() && !child->floating.active && OutOfFlow(*child))
			LayoutPositioned(*child, sdl3::FRect{content.x - padding.left, content.y - padding.top, content.w + padding.H(), content.h + padding.V()},
							 ctx);

	// Enfants.
	std::vector<Node *> kids;
	for (NodePtr &child : node.children)
		if (child->IsVisible() && !child->floating.active && !OutOfFlow(*child))
			kids.push_back(child.get());
	if (kids.empty())
		return;

	// Splitter : deux panneaux séparés par une poignée redimensionnable
	// (le ratio courant est stocké dans `value`, 0..1).
	if (node.type == wt::splitter && kids.size() >= 2) {
		const float ratio = std::clamp(node.value, 0.f, 1.f);
		const float grip = 6.f;
		if (c.IsRow()) {
			const float w0 = std::max(0.f, content.w * ratio - grip * 0.5f);
			LayoutNode(*kids[0], sdl3::FRect{content.x, content.y, w0, content.h}, ctx);
			LayoutNode(*kids[1], sdl3::FRect{content.x + w0 + grip, content.y, std::max(0.f, content.w - w0 - grip), content.h}, ctx);
		} else {
			const float h0 = std::max(0.f, content.h * ratio - grip * 0.5f);
			LayoutNode(*kids[0], sdl3::FRect{content.x, content.y, content.w, h0}, ctx);
			LayoutNode(*kids[1], sdl3::FRect{content.x, content.y + h0 + grip, content.w, std::max(0.f, content.h - h0 - grip)}, ctx);
		}
		return;
	}

	// Conteneur défilant : les enfants s'empilent verticalement sans bornes de
	// hauteur (chacun fixe la sienne), décalés du défilement courant ; le rendu
	// rogne via le clip (overflow hidden).
	if (node.type == wt::scroll) {
		// Mise en page à la largeur visible : si le contenu déborde en hauteur, l'espace de la
		// barre verticale est retiré et le contenu remis en page (les barres sont des widgets,
		// elles ne recouvrent jamais le contenu).
		const auto pass = [&](float viewW) {
			float y = content.y - node.scroll.y, maxW = 0.f;
			for (Node *child : kids) {
				const ComputedStyle &cc = child->computed;
				// `OverflowX(Hidden)` : le contenu se plie à la largeur visible, sans barre horizontale.
				const float w = c.overflowX == Overflow::Hidden ? 0.f : ContentSize(*m_canvas, *child, b, true) + cc.marginLeft + cc.marginRight;
				maxW = std::max(maxW, w); // contenu plus large que la zone : barre horizontale
				const float boxW = std::max(viewW, w);
				// Hauteur à la largeur réellement donnée (textes enroulés, lignes de réglage…).
				const float h = (cc.height.IsAuto() && !child->customPaint ? HeightForWidth(*m_canvas, *child, boxW - cc.marginLeft - cc.marginRight, b)
																			 : ContentSize(*m_canvas, *child, b, false)) +
								cc.marginTop + cc.marginBottom;
				LayoutNode(*child, sdl3::FRect{content.x - node.scroll.x, y, boxW, h}, ctx);
				y = child->bounds.Bottom() + cc.marginBottom + c.gap;
			}
			return std::pair{kids.back()->bounds.Bottom() + node.scroll.y - content.y, maxW};
		};
		auto [contentH, contentW] = pass(content.w);
		bool vbar = contentH > content.h + 0.5f;
		const bool hbar = contentW > content.w - (vbar ? kScrollbarSpace : 0.f) + 0.5f;
		if (!vbar && hbar && contentH > content.h - kScrollbarSpace + 0.5f)
			vbar = true; // la barre horizontale réduit la hauteur visible
		if (vbar)
			std::tie(contentH, contentW) = pass(content.w - kScrollbarSpace);
		node.scroll.contentH = contentH;
		node.scroll.contentW = contentW;
		// Défilement borné (contenu raccourci, zone agrandie) : remise en page si besoin.
		const float maxY = MaxScroll(node, true), maxX = MaxScroll(node, false);
		if (node.scroll.y > maxY || node.scroll.x > maxX) {
			node.scroll.y = std::min(node.scroll.y, maxY);
			node.scroll.x = std::min(node.scroll.x, maxX);
			(void)pass(content.w - (vbar ? kScrollbarSpace : 0.f));
		}
		return;
	}

	if (c.display == Display::Stack) {
		for (Node *child : kids)
			LayoutNode(*child, content, ctx);
		return;
	}
	if (c.display == Display::Grid) {
		const int cols = std::max(1, c.gridColumns);
		const float cellW = (content.w - c.gap * float(cols - 1)) / float(cols);
		float y = content.y;
		for (size_t start = 0; start < kids.size(); start += size_t(cols)) {
			// Hauteur de la ligne : la plus haute cellule (taille du contenu).
			const size_t end = std::min(kids.size(), start + size_t(cols));
			float rowH = 0.f;
			for (size_t i = start; i < end; ++i)
				rowH = std::max(rowH, ContentSize(*m_canvas, *kids[i], b, false));
			for (size_t i = start; i < end; ++i)
				LayoutNode(*kids[i], sdl3::FRect{content.x + float(i - start) * (cellW + c.gap), y, cellW, rowH}, ctx);
			y += rowH + c.gap;
		}
		return;
	}

	// Flex (row / column).
	const bool row = c.IsRow();
	const bool reverse = c.flexDirection == FlexDirection::RowReverse || c.flexDirection == FlexDirection::ColumnReverse;
	const bool wrap = c.flexWrap == FlexWrap::Wrap;
	const float mainSpace = row ? content.w : content.h;
	const float crossSpace = row ? content.h : content.w;

	// Taille principale / transversale de chaque enfant (explicite sinon contenu).
	struct Kid {
		Node *node;
		float main = 0.f, cross = 0.f; // sans marge
		float marginMain = 0.f, marginCross = 0.f;
		float grow = 0.f, shrink = 1.f;
		float floor = 0.f; // taille minimale au rétrécissement
		bool ellipsis = false; // texte qui se termine par « … » : rétrécit avant les autres
	};
	LengthBasis kidW = b, kidH = b; // pourcentages des enfants : la boîte de contenu
	kidW.parent = content.w;
	kidH.parent = content.h;
	const LengthBasis &mainBasis = row ? kidW : kidH, &crossBasis = row ? kidH : kidW;
	std::vector<Kid> items;
	items.reserve(kids.size());
	for (Node *child : kids) {
		const ComputedStyle &cc = child->computed;
		const math::Sides m = cc.Margin();
		// Taille intrinsèque (point unique : ContentSize).
		float iw = ContentSize(*m_canvas, *child, kidW, true);
		// Texte tronquable : toute sa largeur s'il y a la place, quelques lettres au minimum.
		const bool ellipsis = child->ellipsis && !child->wordWrap && cc.width.IsAuto() && (child->type == wt::label || child->type == wt::text || child->type == wt::selectable);
		const float least = iw;
		if (ellipsis) {
			const float around = child->type == wt::selectable ? SelectableTextInset(*child, 20.f) + 8.f : 0.f; // icône et retrait
			iw = std::max(iw, std::ceil(m_canvas->MeasureText(child->text, cc.fontSize, FontOf(cc))) + 1.f + cc.paddingLeft + cc.paddingRight + around);
			if (!row && crossSpace > 0.f)
				iw = std::min(iw, std::max(least, crossSpace - m.left - m.right));
		}
		float ih = ContentSize(*m_canvas, *child, kidW, false);
		// Dans une colonne, la hauteur des textes enroulés, des lignes de réglage et des colonnes
		// qui en contiennent dépend de la largeur que la colonne leur donnera (toute sa largeur).
		if (!row && cc.height.IsAuto() && crossSpace > 0.f && !child->customPaint &&
			(child->wordWrap || child->type == wt::settingrow || child->type == wt::box || child->type == wt::expander))
			ih = HeightForWidth(*m_canvas, *child, std::max(1.f, GivenWidth(cc, crossSpace - m.left - m.right, kidW)), kidW);
		Kid k;
		k.node = child;
		k.ellipsis = ellipsis && row;
		k.grow = cc.flexGrow;
		k.shrink = cc.flexShrink;
		{
			const Length &minLen = row ? cc.minWidth : cc.minHeight;
			const Length &mainLen = row ? cc.width : cc.height;
			if (!mainLen.IsAuto() && !mainLen.IsFr() && !mainLen.IsContent())
				k.floor = mainLen.Resolve(mainBasis); // taille explicite : jamais rétrécie
			else if (!minLen.IsAuto())
				k.floor = minLen.Resolve(mainBasis);
			else if (k.ellipsis)
				k.floor = least;
			else if (!child->text.empty() && child->children.empty())
				k.floor = row ? m_canvas->MeasureText(child->text, cc.fontSize, FontOf(cc)) + 8.f : m_canvas->LineHeight(cc.fontSize, FontOf(cc));
		}
		const Length &mlen = row ? cc.width : cc.height;
		const Length &clen = row ? cc.height : cc.width;
		k.main = (mlen.IsAuto() || mlen.IsFr() || mlen.IsContent()) ? (row ? iw : ih) : mlen.Resolve(mainBasis);
		if (const Length &minMain = row ? cc.minWidth : cc.minHeight; !minMain.IsAuto())
			k.main = std::max(k.main, minMain.Resolve(mainBasis)); // base flex bornée par min-width / min-height
		k.cross = (clen.IsAuto() || clen.IsContent()) ? (row ? ih : iw) : clen.Resolve(crossBasis);
		// Paragraphe non étiré (centré…) : sa longueur sur une ligne, dans la limite de la colonne.
		if (!row && child->wordWrap && clen.IsAuto() && crossSpace > 0.f && (child->type == wt::text || child->type == wt::label)) {
			float longest = 0.f;
			for (const std::string &line : WrapText(*m_canvas, child->text, 1e9f, cc.fontSize, FontOf(cc)))
				longest = std::max(longest, m_canvas->MeasureText(line, cc.fontSize, FontOf(cc)));
			k.cross = std::max(k.cross, std::min(std::ceil(longest) + 1.f + cc.Padding().H() + cc.BorderBox().H(), crossSpace - m.left - m.right));
		}
		if (const Length &most = row ? cc.maxHeight : cc.maxWidth; !most.IsAuto()) // l'alignement porte sur la taille bornée
			k.cross = std::min(k.cross, most.Resolve(crossBasis));
		if (row) {
			k.marginMain = m.left + m.right;
			k.marginCross = m.top + m.bottom;
		} else {
			k.marginMain = m.top + m.bottom;
			k.marginCross = m.left + m.right;
		}
		items.push_back(k);
	}

	// Répartit l'espace restant (grow) ou le manque (shrink) sur une ligne ; rend
	// l'espace libre restant (pour la justification).
	const auto settle = [&](std::vector<size_t> &idx, float space) -> float {
		float total = 0.f;
		for (size_t i : idx)
			total += items[i].main + items[i].marginMain;
		if (idx.size() > 1)
			total += c.gap * float(idx.size() - 1);
		float free = space - total;
		if (free > 0.f) {
			float growSum = 0.f;
			for (size_t i : idx)
				growSum += items[i].grow;
			if (growSum > 0.f)
				for (size_t i : idx)
					if (items[i].grow > 0.f)
						items[i].main += free * (items[i].grow / growSum);
		} else if (free < 0.f) {
			float deficit = -free;
			const bool yielding = std::ranges::any_of(idx, [&](size_t i) { return items[i].ellipsis; });
			for (int pass = yielding ? -1 : 0; pass < 4 && deficit > 0.01f; ++pass) {
				const auto fixed = [&](const Kid &k) { return k.shrink <= 0.f || k.main <= k.floor || (pass < 0 && !k.ellipsis); };
				float weighted = 0.f;
				for (size_t i : idx)
					if (!fixed(items[i]))
						weighted += items[i].shrink * items[i].main;
				if (weighted <= 0.f) {
					if (pass < 0)
						continue;
					break;
				}
				float taken = 0.f;
				for (size_t i : idx) {
					Kid &k = items[i];
					if (fixed(k))
						continue;
					const float cut = std::min(k.main - k.floor, deficit * (k.shrink * k.main / weighted));
					k.main -= cut;
					taken += cut;
				}
				deficit -= taken;
			}
			free = -deficit;
		}
		return free;
	};

	// Justification d'une ligne : rend (écart entre enfants, retrait du premier). `free` est compté
	// l'écart minimal (`c.gap`) déjà retiré : la répartition s'y ajoute.
	const auto justifyLine = [&](size_t n, float free) -> std::pair<float, float> {
		float gap = c.gap, lead = 0.f;
		switch (c.justifyContent) {
		case Justify::Center: lead = std::max(0.f, free) * 0.5f; break;
		case Justify::End: lead = std::max(0.f, free); break;
		case Justify::SpaceBetween: if (n > 1) gap += std::max(0.f, free) / float(n - 1); break;
		case Justify::SpaceAround: if (n) { const float share = std::max(0.f, free) / float(n); gap += share; lead = share * 0.5f; } break;
		case Justify::SpaceEvenly: if (n) { const float share = std::max(0.f, free) / float(n + 1); gap += share; lead = share; } break;
		default: break;
		}
		return {gap, lead};
	};

	// Lignes : une seule sans retour à la ligne, sinon découpées à la largeur/hauteur.
	struct Line {
		std::vector<size_t> idx;
		float free = 0.f;   // espace libre après grow/shrink
		float cross = 0.f;  // taille transversale de la ligne
	};
	std::vector<Line> lines;
	if (!wrap) {
		Line l;
		l.idx.resize(items.size());
		for (size_t i = 0; i < items.size(); ++i)
			l.idx[i] = i;
		lines.push_back(std::move(l));
	} else {
		Line cur;
		float used = 0.f;
		for (size_t i = 0; i < items.size(); ++i) {
			const float add = items[i].main + items[i].marginMain + (cur.idx.empty() ? 0.f : c.gap);
			if (!cur.idx.empty() && used + add > mainSpace) {
				lines.push_back(std::move(cur));
				cur = Line{};
				used = 0.f;
			}
			cur.idx.push_back(i);
			used += add;
		}
		if (!cur.idx.empty())
			lines.push_back(std::move(cur));
	}

	// Répartition par ligne et taille transversale de chacune. Dans une rangée, la hauteur d'un
	// enfant dont le contenu s'enroule dépend de la largeur qu'il vient de recevoir.
	for (Line &line : lines) {
		line.free = settle(line.idx, mainSpace);
		if (row)
			for (size_t i : line.idx) {
				Kid &k = items[i];
				const ComputedStyle &kc = k.node->computed;
				if (kc.height.IsAuto() && !k.node->customPaint && (k.node->wordWrap || k.node->type == wt::settingrow || k.node->type == wt::box || k.node->type == wt::expander))
					k.cross = std::max(k.cross, HeightForWidth(*m_canvas, *k.node, std::max(1.f, k.main), kidW));
			}
		float crossMax = 0.f;
		for (size_t i : line.idx)
			crossMax = std::max(crossMax, items[i].cross + items[i].marginCross);
		line.cross = crossMax;
	}
	if (!wrap && !lines.empty()) // ligne unique : elle occupe tout l'axe transversal (comme avant)
		lines[0].cross = std::max(lines[0].cross, crossSpace);

	// Placement : lignes empilées sur l'axe transversal, enfants sur l'axe principal.
	float linePos = row ? content.y : content.x;
	for (Line &line : lines) {
		const auto [gap, lead] = justifyLine(line.idx.size(), line.free);
		float pos = (row ? content.x : content.y) + lead;
		if (reverse) {
			std::reverse(line.idx.begin(), line.idx.end());
			pos = (row ? content.Right() : content.Bottom()) - lead;
		}
		for (size_t i : line.idx) {
			Kid &k = items[i];
			// Boîte marge comprise sur les deux axes : `k.main` et `k.cross` excluent la marge,
			// que LayoutNode retranche lui-même (une seule fois).
			const float mainBox = k.main + k.marginMain;
			// Taille transversale : étirée à la ligne (pas à tout le conteneur).
			const Align self = k.node->computed.alignSelf.value_or(c.alignItems);
			const bool stretch = k.cross <= 0.f || self == Align::Stretch;
			// Ligne unique : un enfant étiré prend la taille du conteneur, sans la dépasser parce
			// qu'un frère est plus large (un long texte ne pousse pas les contrôles hors du panneau).
			const float crossBox = !stretch ? k.cross + k.marginCross : (!wrap && crossSpace > 0.f ? crossSpace : line.cross);
			float crossPos = linePos;
			switch (self) {
			case Align::Start: break;
			case Align::Center: crossPos += (line.cross - crossBox) * 0.5f; break;
			case Align::End: crossPos += line.cross - crossBox; break;
			default: break;
			}
			sdl3::FRect childBox;
			if (row) {
				const float x = reverse ? pos - mainBox : pos;
				childBox = {x, crossPos, mainBox, crossBox};
			} else {
				const float y = reverse ? pos - mainBox : pos;
				childBox = {crossPos, y, crossBox, mainBox};
			}
			LayoutContext sized = ctx;
			sized.sizedW = row || !stretch;
			sized.sizedH = !row || !stretch;
			LayoutNode(*k.node, childBox, sized);
			if (reverse)
				pos -= mainBox + gap;
			else
				pos += mainBox + gap;
		}
		linePos += line.cross + c.gap;
	}
}

void Ui::ApplyTranslations(Node &node, const Translator *tr) {
	if (!node.id.empty() || m_textKeys) {
		Node::I18nSource &src = node.i18n;
		if (!src.captured) { // textes des sources, avant toute traduction
			src.captured = true;
			src.text = node.text;
			src.placeholder = node.placeholder;
			src.tooltip = node.tooltip ? node.tooltip->text : std::string();
			src.tabs = node.tabs;
			src.options = node.options;
			src.headers = node.modelView.headers;
			src.menus = node.menus;
		}
		const auto pick = [this, tr, &node](const std::string &key, const std::string &fallback) -> std::string {
			const std::string *found = tr && !node.id.empty() ? tr->Find(key) : nullptr;
			if (!found && tr && m_textKeys && !fallback.empty())
				found = tr->Find(fallback);
			return found ? *found : fallback;
		};
		node.text = pick(node.id, src.text);
		if (node.type == wt::section) // en-tête de section : capitales, traduction comprise
			node.text = UpperUtf8(node.text);
		node.placeholder = pick(node.id + ".placeholder", src.placeholder);
		if (node.tooltip)
			node.tooltip->text = pick(node.id + ".tooltip", src.tooltip);
		for (size_t i = 0; i < node.tabs.size() && i < src.tabs.size(); ++i)
			node.tabs[i] = pick(std::format("{}.{}", node.id, i), src.tabs[i]);
		for (size_t i = 0; i < node.options.size() && i < src.options.size(); ++i)
			node.options[i] = pick(std::format("{}.{}", node.id, i), src.options[i]);
		for (size_t i = 0; i < node.modelView.headers.size() && i < src.headers.size(); ++i)
			node.modelView.headers[i] = pick(std::format("{}.{}", node.id, i), src.headers[i]);
		for (size_t m = 0; m < node.menus.size() && m < src.menus.size(); ++m) {
			Menu &menu = node.menus[m];
			// Menu contextuel : un seul menu sans titre, items en `clé.N`.
			const std::string base = node.contextMenu ? node.id : std::format("{}.{}", node.id, m);
			if (!node.contextMenu)
				menu.title = pick(base, src.menus[m].title);
			for (size_t i = 0; i < menu.items.size() && i < src.menus[m].items.size(); ++i)
				if (!menu.items[i].separator)
					menu.items[i].label = pick(std::format("{}.{}", base, i), src.menus[m].items[i].label);
		}
	}
	for (NodePtr &child : node.children)
		ApplyTranslations(*child, tr);
}

Theme DefaultRetainedTheme() {
	// Couleurs historiques de l'interface retenue (avant les thèmes) : aucun changement
	// visuel pour les applications qui n'appellent pas Ui::SetTheme.
	Theme t;
	t.background = sdl3::Rgba(14, 16, 21);
	t.panel = sdl3::Rgba(24, 30, 46, 250);
	t.panelBorder = sdl3::Rgba(48, 58, 84);
	t.title = sdl3::Rgba(30, 34, 43);
	t.textDim = sdl3::Rgba(146, 154, 170);
	t.widget = sdl3::Rgba(40, 46, 66);
	t.widgetHover = sdl3::Rgba(48, 58, 86);
	t.widgetActive = sdl3::Rgba(62, 74, 108);
	t.info = sdl3::Rgba(86, 156, 255);
	return t;
}

void Ui::LayoutPositioned(Node &node, const sdl3::FRect &container, const LayoutContext &ctx) {
	const ComputedStyle &c = node.computed;
	const LengthBasis bw{container.w, c.fontSize, ctx.rootFontSize, ctx.viewportW, ctx.viewportH, 1.f};
	const LengthBasis bh{container.h, c.fontSize, ctx.rootFontSize, ctx.viewportW, ctx.viewportH, 1.f};
	const math::Sides margin = c.Margin();
	// Taille : explicite (pourcentages de la boîte du parent), sinon celle du contenu ;
	// étirée entre left et right (top et bottom) quand les deux sont donnés.
	float w = c.width.IsAuto() ? ContentSize(*m_canvas, node, bw, true) : c.width.Resolve(bw);
	if (c.width.IsAuto() && !c.left.IsAuto() && !c.right.IsAuto())
		w = container.w - c.left.Resolve(bw) - c.right.Resolve(bw) - margin.H();
	// Les textes enroulés dépendent de la largeur retenue.
	float h = !c.height.IsAuto()							 ? c.height.Resolve(bh)
			  : node.type == wt::box && !node.customPaint ? HeightForWidth(*m_canvas, node, w, bh)
														  : ContentSize(*m_canvas, node, bh, false);
	if (c.height.IsAuto() && !c.top.IsAuto() && !c.bottom.IsAuto())
		h = container.h - c.top.Resolve(bh) - c.bottom.Resolve(bh) - margin.V();
	if (!c.minWidth.IsAuto())
		w = std::max(w, c.minWidth.Resolve(bw));
	if (!c.maxWidth.IsAuto())
		w = std::min(w, c.maxWidth.Resolve(bw));
	if (!c.minHeight.IsAuto())
		h = std::max(h, c.minHeight.Resolve(bh));
	if (!c.maxHeight.IsAuto())
		h = std::min(h, c.maxHeight.Resolve(bh));
	w = std::max(0.f, w);
	h = std::max(0.f, h);
	const sdl3::FRect anchored = Place(container, w + margin.H(), h + margin.V(), c.anchor);
	float x = anchored.x, y = anchored.y;
	if (!c.left.IsAuto())
		x = container.x + c.left.Resolve(bw);
	else if (!c.right.IsAuto())
		x = container.Right() - c.right.Resolve(bw) - w - margin.H();
	if (!c.top.IsAuto())
		y = container.y + c.top.Resolve(bh);
	else if (!c.bottom.IsAuto())
		y = container.Bottom() - c.bottom.Resolve(bh) - h - margin.V();
	// La marge est retranchée par LayoutNode : on lui passe la boîte marge comprise,
	// avec la taille calculée imposée.
	Node &n = node;
	const Length savedW = n.computed.width, savedH = n.computed.height;
	n.computed.width = Length::Px(w);
	n.computed.height = Length::Px(h);
	LayoutNode(n, sdl3::FRect{x, y, w + margin.H(), h + margin.V()}, ctx);
	n.computed.width = savedW;
	n.computed.height = savedH;
}

// ============================================================================
// Rendu
// ============================================================================

size_t Ui::CodeHitOf(const Node &node, float x, float y) const {
	CodeEditorOptions options;
	options.syntax = node.syntax.get();
	return CodeHit(*m_canvas, LayoutCode(*m_canvas, ViewportOf(node), node.text, node.textEdit, options, node.computed.fontSize), node.text, x, y);
}

size_t Ui::TextHit(const Node &node, std::string_view shown, float x, float y) const {
	const Node::TextView &v = node.textView;
	const auto measure = [&](std::string_view s) { return m_canvas->MeasureText(s, v.size, v.font); };
	// Ligne sous le point, puis position dans la ligne (abscisse propre à la ligne si alignée).
	size_t line = 0, index = 0;
	const int target = v.lineHeight > 0.f ? int(std::max(0.f, y - v.y) / v.lineHeight) : 0;
	for (int i = 0; i < target; ++i) {
		const size_t end = TextEdit::LineEnd(shown, line);
		if (end >= shown.size())
			break;
		line = end + 1;
		++index;
	}
	const float lx = index < v.lineX.size() ? v.lineX[index] : v.x;
	const std::string_view row = shown.substr(line, TextEdit::LineEnd(shown, line) - line);
	return line + TextEdit::HitTest(row, x - lx, 0.f, v.lineHeight, measure);
}

void Ui::DrawEditableText(Node &node, const ComputedStyle &c, float size, sdl3::CanvasFont font, bool multiline) {
	TextEdit &ed = node.textEdit;
	ed.multiline = multiline;
	ed.Clamp(node.text);
	const float lh = m_canvas->LineHeight(size, font);
	constexpr float pad = 4.f; // le retrait de la feuille de style est déjà dans `content`
	const float top = multiline ? node.content.y : node.content.y + (node.content.h - lh) * 0.5f;
	const bool focused = &node == m_focus;
	const float lead = !multiline && node.icon ? size + 9.f : 0.f; // icône de tête (loupe d'une recherche)
	if (lead > 0.f)
		(void)m_canvas->Icon({node.content.x, node.content.y, size + 6.f, node.content.h}, node.icon, m_theme.textDim, size + 3.f);
	// Mot de passe : affichage masqué, positions converties en caractères.
	const std::string shown = node.password ? MaskedText(node.text) : node.text;
	TextEdit view = ed;
	if (node.password) {
		view.cursor = TextEdit::ByteOfChar(shown, TextEdit::CharCount(node.text, ed.cursor));
		view.anchor = TextEdit::ByteOfChar(shown, TextEdit::CharCount(node.text, ed.anchor));
	}
	const auto measure = [&](std::string_view s) { return m_canvas->MeasureText(s, size, font); };
	if (focused) { // le curseur reste visible
		const auto [cx, cy] = view.CaretPosition(shown, lh, measure);
		const float viewW = node.content.w - lead - 2.f * pad, viewH = node.content.h;
		ed.scrollX = std::clamp(ed.scrollX, std::max(0.f, cx - viewW + 2.f), cx);
		if (multiline)
			ed.scrollY = std::clamp(ed.scrollY, std::max(0.f, cy + lh - viewH), cy);
	} else if (!multiline) {
		ed.scrollX = 0.f;
	}
	const float x = node.content.x + lead + pad - ed.scrollX, y = top - ed.scrollY;
	node.textView = {x, y, size, lh, font, {}};
	if (node.text.empty() && !node.placeholder.empty() && !focused) {
		m_canvas->Text(node.content.x + lead + pad, top, node.placeholder, sdl3::WithAlpha(m_theme.textDim, 180), size, font);
		return;
	}
	view.Draw(*m_canvas, shown, x, y, size, font, c.color, sdl3::WithAlpha(c.accentColor.a > 0 ? c.accentColor : m_theme.accent, focused ? 110 : 60));
	if (focused) {
		const auto [cx, cy] = view.CaretPosition(shown, lh, measure);
		DrawCaret(*m_canvas, x + cx, y + cy, size, font, c.color, c.color, 1.5f, std::fmod(m_time, 1.0) < 0.6);
	}
}

sdl3::Texture *Ui::TextureFor(const std::shared_ptr<Image> &image) {
	auto it = m_textures.find(image.get());
	if (it != m_textures.end() && it->second.image.lock() != image)
		it = m_textures.end();
	if (it == m_textures.end()) {
		std::erase_if(m_textures, [](const auto &entry) { return entry.second.image.expired(); });
		auto tex = sdl3::Texture::CreateFromSurface(m_canvas->Renderer(), *image->Surface());
		if (tex.IsError()) {
			core::log::Warn("ui: {}", tex.Error());
			return nullptr;
		}
		it = m_textures.insert_or_assign(image.get(), ImageTexture{image, std::move(tex.Value())}).first;
	}
	return &it->second.texture;
}

void Ui::DrawWidgetIcon(const Node &node, const sdl3::FRect &r, Color color, float size) {
	// Icône image : mise à l'échelle dans `r` (rapport d'aspect conservé).
	if (node.iconImage && *node.iconImage && node.iconImage->Width() > 0 && node.iconImage->Height() > 0) {
		sdl3::Texture *tex = TextureFor(node.iconImage);
		if (!tex)
			return;
		const int iw = node.iconImage->Width(), ih = node.iconImage->Height();
		const float scale = std::min(r.w / float(iw), r.h / float(ih));
		const float w = float(iw) * scale, h = float(ih) * scale;
		// Icône monochrome (SVG blanc) : teintée comme un glyphe.
		m_canvas->Image(*tex, {r.x + (r.w - w) * 0.5f, r.y + (r.h - h) * 0.5f, w, h}, node.tintIcon ? color : sdl3::Color{255, 255, 255, 255});
		return;
	}
	// Glyphe de la police d'icônes.
	if (node.icon)
		m_canvas->Icon(r, node.icon, color, size);
}

void Ui::RenderNode(Node &node) {
	if (!node.IsVisible())
		return;
	++m_renderStats.visited;
	// Culling : un sous-arbre dont la boîte ne recoupe pas la zone visible (fenêtre, panneau,
	// zone de défilement) n'est ni dessiné ni parcouru — seuls les widgets visibles sont rendus.
	if (!RectsIntersect(node.bounds, m_renderClip) && !node.floatingInside) {
		++m_renderStats.culled;
		return;
	}
	++m_renderStats.rendered;
	const sdl3::FRect parentClip = m_renderClip;
	const ComputedStyle &c = node.computed;
	const sdl3::FRect &box = node.bounds;
	const sdl3::CanvasFont font = FontOf(c);
	const float size = c.fontSize;

	// Couleurs sémantiques résolues : CSS (`accent-color`, `widget-color`…) sinon thème.
	const sdl3::Color accentCol = c.accentColor.a > 0 ? c.accentColor : m_theme.accent;
	const sdl3::Color widgetCol = c.widgetColor.a > 0 ? c.widgetColor : m_theme.widget;
	const sdl3::Color widgetHoverCol = c.widgetHoverColor.a > 0 ? c.widgetHoverColor : m_theme.widgetHover;
	const sdl3::Color widgetActiveCol = c.widgetActiveColor.a > 0 ? c.widgetActiveColor : m_theme.widgetActive;
	const sdl3::Color titleCol = c.titleColor.a > 0 ? c.titleColor : m_theme.title;
	// Couleurs et état passés au dessin commun des widgets (ui/paint.hpp, partagé avec `Context`).
	paint::Palette palette = paint::Palette::FromTheme(m_theme);
	palette.text = c.color;
	palette.accent = accentCol;
	palette.widget = widgetCol;
	palette.widgetHover = widgetHoverCol;
	palette.widgetActive = widgetActiveCol;
	const paint::State widgetState{HasState(node.state, State::Hover), HasState(node.state, State::Active), node.disabled};

	// Fond + bordure.
	const float corner = std::max({c.borderTopLeftRadius, c.borderTopRightRadius, c.borderBottomRightRadius, c.borderBottomLeftRadius});
	if (c.backgroundColor.a > 0)
		FillCorners(*m_canvas, box, c, corner);
	if (c.HasBorder()) {
		const bool even = c.borderTopWidth == c.borderRightWidth && c.borderTopWidth == c.borderBottomWidth && c.borderTopWidth == c.borderLeftWidth;
		if (!even) {
			// Côtés réglés séparément : des filets droits, dans la boîte.
			if (c.borderTopWidth > 0.f)
				m_canvas->FillRect({box.x, box.y, box.w, c.borderTopWidth}, c.borderColor);
			if (c.borderBottomWidth > 0.f)
				m_canvas->FillRect({box.x, box.y + box.h - c.borderBottomWidth, box.w, c.borderBottomWidth}, c.borderColor);
			if (c.borderLeftWidth > 0.f)
				m_canvas->FillRect({box.x, box.y, c.borderLeftWidth, box.h}, c.borderColor);
			if (c.borderRightWidth > 0.f)
				m_canvas->FillRect({box.x + box.w - c.borderRightWidth, box.y, c.borderRightWidth, box.h}, c.borderColor);
		} else if (corner > 0.f)
			m_canvas->StrokeRoundRect(box, corner, c.borderColor, c.borderTopWidth);
		else
			m_canvas->StrokeRect(box, c.borderColor, c.borderTopWidth);
	}

	// Le contenu propre du widget (texte, icônes, titre) ne déborde pas de sa boîte ;
	// un conteneur en overflow hidden / scroll / auto rogne en plus à sa boîte de contenu.
	const bool clips = c.Clips();
	m_canvas->PushClip(box);
	m_renderClip = IntersectRect(parentClip, box);
	if (clips) {
		m_canvas->PushClip(node.content);
		m_renderClip = IntersectRect(m_renderClip, node.content);
	}

	// Retour à la ligne automatique : une ligne par fragment enroulé (sans sélection).
	const auto paragraph = [&] {
		const float lh = m_canvas->LineHeight(size, font);
		float y = node.content.y;
		node.textView = {node.content.x, node.content.y, size, lh, font, {}};
		for (const std::string &line : DisplayLines(node, node.content.w, size, font)) {
			const float w = c.underline || c.textAlign != TextAlign::Left ? m_canvas->MeasureText(line, size, font) : 0.f;
			float x = node.content.x;
			if (c.textAlign == TextAlign::Center)
				x += (node.content.w - w) * 0.5f;
			else if (c.textAlign == TextAlign::Right)
				x = node.content.Right() - w;
			node.textView.lineX.push_back(x);
			m_canvas->Text(x, y, line, c.color, size, font);
			if (c.underline)
				m_canvas->Line(x, y + lh - 1.f, x + w, y + lh - 1.f, c.color, 1.f);
			y += lh;
		}
	};
	switch (KindOf(node)) {
	case WidgetKind::Text: {
		if (node.wordWrap) {
			paragraph();
			break;
		}
		const float y = node.content.y + (node.content.h - m_canvas->LineHeight(size, font)) * 0.5f;
		const std::string &shown = node.ellipsis ? DisplayLines(node, node.content.w, size, font).front() : node.text;
		float x = node.content.x;
		switch (c.textAlign) {
		case TextAlign::Center: x = node.content.x + (node.content.w - m_canvas->MeasureText(shown, size, font)) * 0.5f; break;
		case TextAlign::Right: x = node.content.Right() - m_canvas->MeasureText(shown, size, font); break;
		default: break;
		}
		m_canvas->Text(x, y, shown, c.color, size, font);
		break;
	}
	case WidgetKind::Label: {
		const float lh = m_canvas->LineHeight(size, font);
		float y = node.content.y;
		node.textView = {node.content.x, node.content.y, size, lh, font, {}};
		if (node.wordWrap) {
			paragraph();
			break;
		}
		if (node.ellipsis && &node != m_selNode && !node.text.contains('\n') && m_canvas->MeasureText(node.text, size, font) > node.content.w) {
			m_canvas->Text(node.content.x, y, DisplayLines(node, node.content.w, size, font).front(), c.color, size, font);
			break;
		}
		// Libellé multi-lignes (retours `\n`) : couleurs, gras, italique, souligné, sélection.
		size_t start = 0;
		const bool selected = &node == m_selNode;
		if (selected)
			node.textEdit.Clamp(node.text);
		const auto [selA, selB] = node.textEdit.Range();
		while (true) {
			const size_t nl = node.text.find('\n', start);
			const std::string_view line = std::string_view(node.text).substr(start, nl == std::string::npos ? std::string::npos : nl - start);
			float x = node.content.x;
			if (c.textAlign == TextAlign::Center)
				x += (node.content.w - m_canvas->MeasureText(line, size, font)) * 0.5f;
			else if (c.textAlign == TextAlign::Right)
				x = node.content.Right() - m_canvas->MeasureText(line, size, font);
			node.textView.lineX.push_back(x);
			if (selected && selA < selB) { // fond de la sélection sur cette ligne
				const size_t s = std::max(selA, start), e = std::min(selB, start + line.size());
				if (s < e) {
					const float xa = m_canvas->MeasureText(line.substr(0, s - start), size, font), xb = m_canvas->MeasureText(line.substr(0, e - start), size, font);
					m_canvas->FillRect({x + xa, y, xb - xa, lh}, sdl3::WithAlpha(accentCol, 110));
				}
			}
			m_canvas->Text(x, y, line, c.color, size, font);
			if (c.underline) {
				const float w = m_canvas->MeasureText(line, size, font);
				m_canvas->Line(x, y + lh - 1.f, x + w, y + lh - 1.f, c.color, 1.f);
			}
			y += lh;
			if (nl == std::string::npos)
				break;
			start = nl + 1;
		}
		break;
	}
	case WidgetKind::Toggle: // même rendu que le bouton (icône facultative + texte) ; l'état coché vient du style
	case WidgetKind::Button: {
		// Taille de l'icône d'après la hauteur du bouton (boîte de bordure) : un padding vertical
		// généreux sur un bouton de hauteur fixe ne doit pas la réduire à quelques pixels.
		const float s = std::clamp(std::max(node.content.h - 4.f, node.bounds.h - 12.f), 10.f, 22.f);
		if (node.iconImage || node.icon) {
			// Icône et texte forment un seul groupe, centré.
			const float gap = node.text.empty() ? 0.f : 7.f, textW = node.text.empty() ? 0.f : m_canvas->MeasureText(node.text, size, font);
			const float x = node.content.x + std::max(0.f, (node.content.w - s - gap - textW) * 0.5f);
			DrawWidgetIcon(node, {x, node.content.y + (node.content.h - s) * 0.5f, s, s}, c.color, s);
			if (!node.text.empty())
				m_canvas->Text(x + s + gap, node.content.y + (node.content.h - m_canvas->LineHeight(size, font)) * 0.5f, node.text, c.color, size, font);
		} else {
			m_canvas->TextCentered(node.content, node.text, c.color, size, font);
		}
		break;
	}
	case WidgetKind::Slider: {
		// Dessin commun (ui/paint.hpp) ; la valeur affichée (`ShowValue`) occupe la droite.
		if (node.valueDecimals >= 0) {
			const std::string text = FormattedValue(node, node.value);
			const float tw = m_canvas->MeasureText(text, size, font);
			m_canvas->Text(node.content.Right() - tw, node.content.y + (node.content.h - m_canvas->LineHeight(size, font)) * 0.5f, text,
						   sdl3::WithAlpha(c.color, 220), size, font);
		}
		sdl3::FRect area = node.content;
		area.w = std::max(1.f, area.w - SliderValueWidth(*m_canvas, node));
		const float t = std::clamp((node.value - node.valueMin) / std::max(1e-6f, node.valueMax - node.valueMin), 0.f, 1.f);
		paint::Slider(*m_canvas, palette, area, t, widgetState);
		break;
	}
	case WidgetKind::Checkbox: {
		const sdl3::FRect checkBox = paint::CheckboxBox(node.content);
		paint::Checkbox(*m_canvas, palette, checkBox, node.checked, widgetState);
		if (!node.text.empty())
			m_canvas->Text(checkBox.Right() + 8.f, node.content.y + (node.content.h - m_canvas->LineHeight(size, font)) * 0.5f, node.text, c.color, size, font);
		break;
	}
	case WidgetKind::Badge:
		// Pastille (dessin commun) : fond teinté, contour et texte de la couleur du widget.
		paint::Badge(*m_canvas, box, node.text, c.color, size);
		break;
	case WidgetKind::Selectable: {
		// Ligne d'une liste : pleine largeur, surlignée si sélectionnée ou survolée.
		if (node.checked)
			m_canvas->FillRect(node.content, c.backgroundColor.a > 0 ? c.backgroundColor : sdl3::WithAlpha(accentCol, 40));
		else if (HasState(node.state, State::Hover))
			m_canvas->FillRect(node.content, sdl3::WithAlpha(widgetHoverCol, 120));
		const float textX = node.content.x + SelectableTextInset(node, node.content.h);
		if (node.icon || node.iconImage) {
			const float s = std::min(node.content.h, 20.f);
			const sdl3::FRect iconRect{node.content.x + 8.f, node.content.y + (node.content.h - s) * 0.5f, s, s};
			DrawWidgetIcon(node, iconRect, c.color, s);
		}
		const std::string shown = node.ellipsis ? m_canvas->Ellipsize(node.text, std::max(0.f, node.content.Right() - textX - 4.f), size, font) : node.text;
		m_canvas->Text(textX, node.content.y + (node.content.h - m_canvas->LineHeight(size, font)) * 0.5f, shown, c.color, size, font);
		break;
	}
	case WidgetKind::Switch: {
		// Interrupteur (dessin commun), libellé facultatif à droite.
		const sdl3::FRect track = paint::SwitchTrack(node.content);
		paint::Switch(*m_canvas, palette, track, node.checked, widgetState);
		if (!node.text.empty())
			m_canvas->Text(track.Right() + 10.f, node.content.y + (node.content.h - m_canvas->LineHeight(size, font)) * 0.5f, node.text, c.color, size, font);
		break;
	}
	case WidgetKind::MenuButton: {
		// Grande entrée de menu : icône à gauche, titre puis sous-titre (grisé).
		const bool hasIcon = node.icon || (node.iconImage && *node.iconImage);
		const float padX = hasIcon ? 10.f : 14.f;
		const float iconW = hasIcon ? std::min(node.content.h, 26.f) + 10.f : 0.f;
		const float lh = m_canvas->LineHeight(size, font);
		const float subH = node.placeholder.empty() ? 0.f : m_canvas->LineHeight(size - 2.f);
		const float total = lh + subH;
		float ty = node.content.y + (node.content.h - total) * 0.5f;
		if (hasIcon)
			DrawWidgetIcon(node, {node.content.x + 10.f, node.content.y + (node.content.h - std::min(node.content.h, 26.f)) * 0.5f,
								  std::min(node.content.h, 26.f), std::min(node.content.h, 26.f)},
						   c.color, std::min(node.content.h, 26.f));
		m_canvas->Text(node.content.x + padX + iconW, ty, node.text, c.color, size, font);
		ty += lh;
		if (!node.placeholder.empty()) // sous-titre : couleur du texte atténuée (lisible sur un fond d'accent)
			m_canvas->Text(node.content.x + padX + iconW, ty, node.placeholder, sdl3::WithAlpha(c.color, 165), size - 2.f);
		break;
	}
	case WidgetKind::Section:
		paint::Section(*m_canvas, palette, {node.content.x, node.content.Bottom() - 24.f, node.content.w, 24.f}, node.icon, node.text);
		break;
	case WidgetKind::SettingRow: {
		// En-tête : titre (gras) puis description (grisée, sur plusieurs lignes) ; le contrôle
		// est un enfant, placé à droite ou dessous par la mise en page (même géométrie).
		const math::Sides pad = c.Padding(), bord = c.BorderBox();
		const sdl3::FRect inner{box.x + pad.left + bord.left, box.y + pad.top + bord.top, std::max(0.f, box.w - pad.H() - bord.H()),
								std::max(0.f, box.h - pad.V() - bord.V())};
		const LengthBasis basis{box.w, size, m_rootFontSize, m_viewport.w, m_viewport.h, 1.f};
		const SettingRowGeometry g = MeasureSettingRow(*m_canvas, node, inner.w, basis);
		float y = g.inlineControl ? inner.y + std::max(0.f, (inner.h - g.headH) * 0.5f) : inner.y;
		m_canvas->Text(inner.x, y, m_canvas->Ellipsize(node.text, g.headerW, size, g.titleFont), c.color, size, g.titleFont);
		y += g.titleH;
		for (const std::string &line : g.desc) {
			m_canvas->Text(inner.x, y, line, sdl3::WithAlpha(m_theme.textDim, 220), size - 2.f, g.descFont);
			y += g.descLineH;
		}
		break;
	}
	case WidgetKind::Progress: {
		const float barH = std::min(10.f, node.content.h);
		const sdl3::FRect bar{node.content.x, node.content.y + (node.content.h - barH) * 0.5f, node.content.w, barH};
		paint::ProgressBar(*m_canvas, palette, bar, (node.value - node.valueMin) / std::max(1e-6f, node.valueMax - node.valueMin), {}, size - 2.f);
		break;
	}
	case WidgetKind::Panel: {
		const float titleH = size + 10.f;
		const sdl3::FRect titleBar{node.content.x, node.content.y - titleH, node.content.w, titleH};
		if (!node.text.empty())
			m_canvas->Text(titleBar.x, titleBar.y + (titleBar.h - m_canvas->LineHeight(size, sdl3::CanvasFont::Bold)) * 0.5f,
						   node.text, c.color, size, sdl3::CanvasFont::Bold);
		break;
	}
	case WidgetKind::Modal: {
		// Fond sombre semi-transparent (scrim) : par défaut si aucun fond posé.
		if (c.backgroundColor.a == 0)
			m_canvas->FillRect(node.bounds, sdl3::Rgba(0, 0, 0, 128));
		// Panneau centré (titre + croix).
		const sdl3::FRect &panel = node.panel;
		m_canvas->FillRoundRect(panel, 10.f, sdl3::WithAlpha(m_theme.panel, 255));
		m_canvas->StrokeRoundRect(panel, 10.f, m_theme.panelBorder);
		const float titleH = size + 16.f;
		if (!node.text.empty())
			m_canvas->Text(panel.x + 12.f, panel.y + (titleH - m_canvas->LineHeight(size, sdl3::CanvasFont::Bold)) * 0.5f,
						   node.text, c.color, size, sdl3::CanvasFont::Bold);
		// La croix est un widget enfant (`toolbutton`) rendu après, avec son info-bulle.
		break;
	}
	case WidgetKind::RichText: {
		const std::vector<RichSegment> segs = ParseRichText(node.text);
		const float lh = m_canvas->LineHeight(size, font);
		float x = node.content.x;
		const float y = node.content.y + (node.content.h - lh) * 0.5f;
		node.links.clear();
		for (const RichSegment &s : segs) {
			const sdl3::Color col = s.url.empty() ? c.color : m_theme.info;
			const float w = m_canvas->Text(x, y, s.text, col, size, s.font);
			if (s.underline || !s.url.empty())
				m_canvas->Line(x, y + lh - 1.f, x + w, y + lh - 1.f, col, 1.f);
			if (!s.url.empty())
				node.links.emplace_back(sdl3::FRect{x, y, w, lh}, s.url);
			x += w;
		}
		break;
	}
	case WidgetKind::Image:
		if (node.icon || node.iconImage)
			DrawWidgetIcon(node, node.content, c.color, c.height.IsAuto() ? std::min(node.content.h, 24.f) : std::min(node.content.w, node.content.h));
		if (!node.text.empty())
			m_canvas->TextCentered(node.content, node.text, c.color, size, font);
		break;
	case WidgetKind::Separator: {
		// `Separator()` est en ligne (filet horizontal) ; `.Vertical()` le passe en colonne.
		if (!c.IsRow()) { // ligne verticale
			const float cx = node.content.x + node.content.w * 0.5f;
			m_canvas->Line(cx, node.content.y, cx, node.content.Bottom(), c.borderColor.a > 0 ? c.borderColor : m_theme.panelBorder, 1.f);
		} else { // ligne horizontale
			const float cy = node.content.y + node.content.h * 0.5f;
			m_canvas->Line(node.content.x, cy, node.content.Right(), cy, c.borderColor.a > 0 ? c.borderColor : m_theme.panelBorder, 1.f);
		}
		break;
	}
	case WidgetKind::Radio: {
		const float s = std::min(node.content.h, 18.f);
		const sdl3::FRect circle{node.content.x, node.content.y + (node.content.h - s) * 0.5f, s, s};
		m_canvas->FillCircle(circle.x + s * 0.5f, circle.y + s * 0.5f, s * 0.5f, widgetCol);
		m_canvas->FillCircle(circle.x + s * 0.5f, circle.y + s * 0.5f, s * 0.35f, m_theme.background);
		if (node.checked)
			m_canvas->FillCircle(circle.x + s * 0.5f, circle.y + s * 0.5f, s * 0.22f, c.color);
		if (!node.text.empty())
			m_canvas->Text(circle.Right() + 8.f, node.content.y + (node.content.h - m_canvas->LineHeight(size, font)) * 0.5f, node.text, c.color, size, font);
		break;
	}
	case WidgetKind::ToolButton: {
		// Fond : actif (bascule enfoncée), survolé, pressé — si le CSS n'en donne pas.
		if (c.backgroundColor.a == 0) {
			if (node.checked)
				m_canvas->FillRoundRect(box, 6.f, sdl3::WithAlpha(accentCol, 70));
			if (HasState(node.state, State::Active))
				m_canvas->FillRoundRect(box, 6.f, widgetActiveCol);
			else if (HasState(node.state, State::Hover))
				m_canvas->FillRoundRect(box, 6.f, sdl3::WithAlpha(widgetHoverCol, 200));
		}
		sdl3::FRect iconBox = node.content;
		if (node.swatch.a > 0) { // couleur courante sous l'icône
			iconBox.h = std::max(0.f, iconBox.h - 5.f);
			m_canvas->FillRect({node.content.x + 5.f, node.content.Bottom() - 4.f, std::max(0.f, node.content.w - 10.f), 4.f}, node.swatch);
		}
		if (node.icon || node.iconImage)
			DrawWidgetIcon(node, iconBox, node.checked ? accentCol : c.color, std::min(iconBox.h, 20.f));
		break;
	}
	case WidgetKind::ToolGroup: {
		// Légende dans le rembourrage du bas, filet vertical dans celui de droite.
		const sdl3::FRect caption{box.x, box.Bottom() - c.paddingBottom, box.w - c.paddingRight * 0.5f, c.paddingBottom};
		m_canvas->TextCentered(caption, node.text, sdl3::WithAlpha(c.color, 170), kToolGroupCaption, sdl3::CanvasFont::Regular);
		m_canvas->FillRect({box.Right() - 1.f, box.y + 6.f, 1.f, std::max(0.f, box.h - 12.f)}, m_theme.panelBorder);
		break;
	}
	case WidgetKind::LineEdit: {
		DrawEditableText(node, c, size, font, false);
		break;
	}
	case WidgetKind::TextArea: {
		DrawEditableText(node, c, size, font, true);
		break;
	}
	case WidgetKind::CodeEditor: {
		TextEdit &ed = node.textEdit;
		ed.multiline = ed.code = true;
		ed.Clamp(node.text);
		CodeEditorOptions options;
		options.syntax = node.syntax.get();
		options.readOnly = !node.editable;
		options.errorLine = node.errorLine;
		options.placeholder = node.placeholder;
		const bool focused = &node == m_focus;
		// Étendue du texte : les barres en dépendent, et la zone visible des barres.
		const sdl3::FRect extent = CodeExtent(*m_canvas, node.text, options, size);
		node.scroll.contentW = extent.w;
		node.scroll.contentH = extent.h;
		ed.scrollX = std::min(node.scroll.x, MaxScroll(node, false));
		ed.scrollY = std::min(node.scroll.y, MaxScroll(node, true));
		const sdl3::FRect view = ViewportOf(node);
		if (focused && ed.shown != ed.cursor) // le curseur a bougé : la vue le suit ; sinon elle reste où on l'a mise
			ScrollCodeToCaret(*m_canvas, LayoutCode(*m_canvas, view, node.text, ed, options, size), node.text, ed);
		ed.shown = ed.cursor;
		node.scroll.x = ed.scrollX;
		node.scroll.y = ed.scrollY;
		const CodeLayout layout = LayoutCode(*m_canvas, view, node.text, ed, options, size);
		node.textView = {layout.originX, layout.originY, size, layout.lineHeight, sdl3::CanvasFont::Mono, {}}; // mesure du clavier (↑ ↓, pages)
		CodePalette codeColors;
		codeColors.selection = sdl3::WithAlpha(accentCol, 90);
		codeColors.error = m_theme.danger;
		m_canvas->FillRect(node.content, codeColors.background); // sous les barres
		DrawCode(*m_canvas, layout, node.text, ed, options, codeColors, focused, focused && std::fmod(m_time, 1.0) < 0.6);
		break;
	}
	case WidgetKind::SpinBox: {
		if (node.swatch.a > 0) // repère de couleur (axe X/Y/Z…) sur le bord gauche
			m_canvas->FillRoundRect({node.bounds.x, node.bounds.y + 3.f, 3.f, std::max(0.f, node.bounds.h - 6.f)}, 1.5f, node.swatch);
		if (&node == m_numberEdit) { // saisie au clavier : champ texte sur toute la largeur
			DrawEditableText(node, c, size, font, false);
			break;
		}
		const float bw = std::min(22.f, node.content.w * 0.25f);
		const sdl3::FRect minus{node.content.x, node.content.y, bw, node.content.h};
		const sdl3::FRect plus{node.content.Right() - bw, node.content.y, bw, node.content.h};
		const bool hover = HasState(node.state, State::Hover);
		const sdl3::Color arrows = hover ? c.color : sdl3::WithAlpha(c.color, 110);
		m_canvas->TextCentered(minus, "\xE2\x80\xB9", arrows, size + 2.f, font); // ‹
		m_canvas->TextCentered(plus, "\xE2\x80\xBA", arrows, size + 2.f, font);  // ›
		const std::string shown = node.valueDecimals >= 0 ? FormattedValue(node, node.value) : String::From(node.value).c_str();
		m_canvas->TextCentered(node.content, m_canvas->Ellipsize(shown, std::max(0.f, node.content.w - 2.f * bw), size), c.color, size, font);
		break;
	}
	case WidgetKind::Knob: {
		const float cx = node.content.x + node.content.w * 0.5f;
		const float cy = node.content.y + node.content.h * 0.5f;
		const float r = std::min(node.content.w, node.content.h) * 0.5f - 2.f;
		const auto turn = [&](float v) { // −135° à +135°, zéro en haut
			return -3.9269908f + std::clamp((v - node.valueMin) / std::max(1e-6f, node.valueMax - node.valueMin), 0.f, 1.f) * 4.712389f;
		};
		const auto arc = [&](float from, float to, sdl3::Color color, float width) {
			if (from > to)
				std::swap(from, to);
			const size_t steps = std::max<size_t>(2, size_t((to - from) * r * 0.35f) + 2);
			std::vector<float> xy(steps * 2);
			for (size_t i = 0; i < steps; ++i) {
				const float angle = from + (to - from) * float(i) / float(steps - 1);
				xy[i * 2] = cx + std::cos(angle) * r;
				xy[i * 2 + 1] = cy + std::sin(angle) * r;
			}
			m_canvas->Polyline(xy.data(), steps, color, width);
		};
		const bool live = HasState(node.state, State::Hover) || HasState(node.state, State::Active);
		const float angle = turn(node.value), width = std::max(2.f, r * 0.16f);
		arc(turn(node.valueMin), turn(node.valueMax), sdl3::WithAlpha(c.color, 50), width);
		if (!node.disabled)
			arc(turn(std::max(node.valueOrigin, node.valueMin)), angle, accentCol, width);
		m_canvas->FillCircle(cx, cy, r * 0.74f, live ? widgetHoverCol : widgetCol);
		m_canvas->Line(cx + std::cos(angle) * r * 0.25f, cy + std::sin(angle) * r * 0.25f, cx + std::cos(angle) * r * 0.66f, cy + std::sin(angle) * r * 0.66f, c.color, 2.f);
		break;
	}
	case WidgetKind::Joystick: {
		const JoystickState &js = node.joystick;
		const JoystickGeometry g = (js.floating && js.hasBase)
									   ? MakeJoystickGeometryAt(node.content, js.base, js.displayX, js.displayY)
									   : MakeJoystickGeometry(node.content, js.displayX, js.displayY);
		if (g.radius <= 0.f)
			break;
		const bool held = js.active || HasState(node.state, State::Active);
		const sdl3::Color ring = held ? accentCol : (HasState(node.state, State::Hover) ? widgetHoverCol : widgetCol);
		const uint8_t ringA = node.disabled ? 120 : 235;
		// Disque de base : bord, intérieur translucide, quatre repères cardinaux discrets.
		m_canvas->FillCircle(g.base.x, g.base.y, g.radius, sdl3::WithAlpha(ring, ringA));
		m_canvas->FillCircle(g.base.x, g.base.y, std::max(0.f, g.radius - 2.5f), sdl3::WithAlpha(widgetCol, node.disabled ? 60 : 150));
		const sdl3::Color tick = sdl3::WithAlpha(c.color, node.disabled ? 70.f : 110.f);
		for (int i = 0; i < 4; ++i) {
			const float angle = float(i) * 1.5707963f;
			const float ca = std::cos(angle), sa = std::sin(angle);
			m_canvas->Line(g.base.x + ca * g.radius * 0.62f, g.base.y + sa * g.radius * 0.62f,
						   g.base.x + ca * g.radius * 0.86f, g.base.y + sa * g.radius * 0.86f, tick, 2.f);
		}
		// Bouton : ombre, couronne d'accent, reflet central.
		m_canvas->FillCircle(g.knob.x, g.knob.y + 2.f, g.knobRadius, sdl3::Rgba(0, 0, 0, 70));
		m_canvas->FillCircle(g.knob.x, g.knob.y, g.knobRadius, sdl3::WithAlpha(accentCol, node.disabled ? 130.f : 255.f));
		m_canvas->FillCircle(g.knob.x, g.knob.y, g.knobRadius * 0.72f,
							 sdl3::WithAlpha(sdl3::MixColor(accentCol, sdl3::Rgba(255, 255, 255), 0.28f), node.disabled ? 120.f : 230.f));
		m_canvas->FillCircle(g.knob.x, g.knob.y, g.knobRadius * 0.28f, sdl3::Rgba(255, 255, 255, node.disabled ? 70 : 130));
		break;
	}
	case WidgetKind::ComboBox: {
		constexpr float pad = 4.f;
		const float room = std::max(0.f, node.content.w - node.content.h - pad); // avant la flèche
		const std::string current = node.selectedIndex >= 0 && size_t(node.selectedIndex) < node.options.size()
									   ? node.options[size_t(node.selectedIndex)]
									   : std::string{};
		const float y = node.content.y + (node.content.h - m_canvas->LineHeight(size, font)) * 0.5f;
		if (current.empty() && !node.placeholder.empty())
			m_canvas->Text(node.content.x + pad, y, EllipsizeText(*m_canvas, node.placeholder, room, size, font), sdl3::WithAlpha(m_theme.textDim, 180), size, font);
		else
			m_canvas->Text(node.content.x + pad, y, EllipsizeText(*m_canvas, current, room, size, font), c.color, size, font);
		m_canvas->Icon({node.content.Right() - node.content.h, node.content.y, node.content.h, node.content.h}, 0xE098, c.color, size + 2.f);
		break;
	}
	case WidgetKind::Expander: {
		const float titleH = size + 12.f;
		// La mise en page place le corps sous l'en-tête : l'en-tête est juste au-dessus de `content`.
		const sdl3::FRect head{node.content.x, node.content.y - titleH, node.content.w, titleH};
		m_canvas->Icon({head.x, head.y, titleH, titleH}, node.open ? 0xE246 : 0xE15F, c.color, size);
		float textX = head.x + titleH;
		if (node.icon) {
			(void)m_canvas->Icon({textX, head.y, titleH, titleH}, node.icon, m_theme.accent, size + 1.f);
			textX += titleH;
		}
		m_canvas->Text(textX, head.y + (titleH - m_canvas->LineHeight(size, sdl3::CanvasFont::Bold)) * 0.5f, node.text, c.color, size, sdl3::CanvasFont::Bold);
		break;
	}
	case WidgetKind::Splitter: {
		const float grip = 6.f;
		const float ratio = std::clamp(node.value, 0.f, 1.f);
		// Filet d'un pixel ; épaissi et teinté quand la poignée est survolée ou tenue.
		const bool row = c.IsRow();
		const sdl3::FRect zone = row ? sdl3::FRect{node.content.x + node.content.w * ratio - grip * 0.5f, node.content.y, grip, node.content.h}
									 : sdl3::FRect{node.content.x, node.content.y + node.content.h * ratio - grip * 0.5f, node.content.w, grip};
		const bool lit = &node == m_pressed || (&node == m_hovered && zone.Contains(m_mouseX, m_mouseY));
		const float t = lit ? 3.f : 1.f;
		m_canvas->FillRect(row ? sdl3::FRect{zone.x + (grip - t) * 0.5f, zone.y, t, zone.h} : sdl3::FRect{zone.x, zone.y + (grip - t) * 0.5f, zone.w, t},
						   lit ? m_theme.accent : c.borderColor.a > 0 ? c.borderColor : m_theme.panelBorder);
		break;
	}
	case WidgetKind::ListView: {
		const float rowH = RowHeight(node);
		const size_t total = node.modelView.model.rowCount();
		const size_t first = size_t(std::max(0.f, node.scroll.y / rowH));
		const size_t visible = size_t(node.content.h / rowH) + 1;
		float y = node.content.y - (node.scroll.y - float(first) * rowH);
		const float rowW = ViewportOf(node).w; // la barre verticale a sa propre place
		for (size_t i = first; i < first + visible && i < total; ++i) {
			const sdl3::FRect row{node.content.x, y, rowW, rowH};
			const bool selected = node.modelView.multiSelect ? node.modelView.selectedRows.count(int(i)) > 0 : (int(i) == node.selectedIndex);
			const bool hovered = row.Contains(m_mouseX, m_mouseY);
			if (selected)
				m_canvas->FillRect(row, sdl3::WithAlpha(widgetActiveCol, 220));
			else if (hovered)
				m_canvas->FillRect(row, sdl3::WithAlpha(widgetHoverCol, 120));
			float x = row.x + 6.f;
			if (node.modelView.model.icon(i)) {
				m_canvas->Icon({x, row.y, rowH, rowH}, node.modelView.model.icon(i), c.color, size);
				x += rowH;
			}
			const float avail = std::max(0.f, rowW - (x - row.x) - 6.f);
			m_canvas->Text(x, row.y + (rowH - m_canvas->LineHeight(size, font)) * 0.5f,
						   m_canvas->Ellipsize(node.modelView.model.text(i, 0), avail, size, font), c.color, size, font);
			y += rowH;
		}
		break;
	}
	case WidgetKind::TreeView: {
		std::vector<FlatRow> rows;
		Flatten(node.modelView.tree, node.modelView.expanded, rows);
		const float rowH = RowHeight(node);
		const float indent = rowH;
		const size_t first = size_t(std::max(0.f, node.scroll.y / rowH));
		const size_t visible = size_t(node.content.h / rowH) + 1;
		float y = node.content.y - (node.scroll.y - float(first) * rowH);
		for (size_t i = first; i < first + visible && i < rows.size(); ++i) {
			const FlatRow &fr = rows[i];
			const sdl3::FRect row{node.content.x, y, ViewportOf(node).w, rowH};
			const bool selected = node.modelView.selectedId == fr.item->id;
			const bool hovered = row.Contains(m_mouseX, m_mouseY);
			if (selected)
				m_canvas->FillRect(row, sdl3::WithAlpha(widgetActiveCol, 220));
			else if (hovered)
				m_canvas->FillRect(row, sdl3::WithAlpha(widgetHoverCol, 120));
			float x = row.x + float(fr.depth) * indent;
			if (fr.item->isDir)
				m_canvas->Icon({x, row.y, rowH, rowH}, node.modelView.expanded.count(fr.item->id) ? 0xE246 : 0xE15F, c.color, size - 2);
			x += rowH;
			const char32_t icon = fr.item->icon ? fr.item->icon : (fr.item->isDir ? 0xE2A3 : 0xE1BF);
			m_canvas->Icon({x, row.y, rowH, rowH}, icon, fr.item->iconColor.a ? fr.item->iconColor : c.color, size);
			x += rowH;
			const float avail = std::max(0.f, row.w - (x - row.x) - 6.f);
			m_canvas->Text(x, row.y + (rowH - m_canvas->LineHeight(size, font)) * 0.5f,
						   m_canvas->Ellipsize(fr.item->label, avail, size, font), c.color, size, font);
			y += rowH;
		}
		break;
	}
	case WidgetKind::TableView: {
		const float rowH = RowHeight(node);
		const size_t total = node.modelView.model.rowCount();
		const size_t cols = std::max<size_t>(1, node.modelView.model.columnCount());
		// Largeurs de colonnes (ajustables via le glissé des en-têtes).
		const float tableW = ViewportOf(node).w; // colonnes hors de l'espace de la barre verticale
		const std::vector<float> cw = ColumnPixels(node.modelView, cols, tableW);
		// En-tête (fixe).
		const sdl3::FRect head{node.content.x, node.content.y, ViewportOf(node).w, rowH};
		m_canvas->FillRect(head, titleCol);
		const float lh = m_canvas->LineHeight(size, sdl3::CanvasFont::Bold);
		float hx = head.x;
		for (size_t j = 0; j < cols; ++j) {
			const std::string hdr = j < node.modelView.headers.size() ? node.modelView.headers[j] : std::string{};
			std::string label = hdr;
			if (int(j) == node.modelView.sortColumn)
				label += node.modelView.sortDescending ? " ▼" : " ▲";
			m_canvas->Text(hx + 6.f, head.y + (rowH - lh) * 0.5f, m_canvas->Ellipsize(label, std::max(0.f, cw[j] - 12.f), size, sdl3::CanvasFont::Bold), c.color, size,
						   sdl3::CanvasFont::Bold);
			hx += cw[j];
		}
		// Lignes de données (défilement virtuel).
		const float dataTop = head.Bottom();
		const size_t first = size_t(std::max(0.f, node.scroll.y / rowH));
		const size_t visible = size_t(std::max(0.f, node.content.h - rowH) / rowH) + 1;
		float y = dataTop - (node.scroll.y - float(first) * rowH);
		const std::vector<size_t> &order = TableOrder(node.modelView);
		for (size_t i = first; i < first + visible && i < total && i < order.size(); ++i) {
			const size_t r = order[i]; // ligne du modèle (tri éventuel)
			const sdl3::FRect row{node.content.x, y, tableW, rowH};
			const bool selected = node.modelView.multiSelect ? node.modelView.selectedRows.count(int(r)) > 0 : (int(r) == node.selectedIndex);
			const bool hovered = row.Contains(m_mouseX, m_mouseY);
			if (selected)
				m_canvas->FillRoundRect(row, 4.f, sdl3::WithAlpha(accentCol, 70));
			else if (hovered)
				m_canvas->FillRoundRect(row, 4.f, sdl3::WithAlpha(widgetHoverCol, 140));
			float x = row.x + 6.f;
			const float ty = row.y + (rowH - m_canvas->LineHeight(size, font)) * 0.5f;
			for (size_t j = 0; j < cols; ++j) {
				float tx = x;
				if (j == 0) // icône de la ligne (facultative) devant la première cellule
					if (const char32_t glyph = node.modelView.model.icon(r)) {
						m_canvas->Icon({x, row.y, rowH - 4.f, rowH}, glyph, sdl3::WithAlpha(c.color, 200), size);
						tx += rowH;
					}
				const float avail = std::max(0.f, x + cw[j] - tx - 8.f);
				m_canvas->Text(tx, ty, m_canvas->Ellipsize(node.modelView.model.text(r, j), avail, size, font), j == 0 ? c.color : sdl3::WithAlpha(c.color, 190), size,
							   font);
				x += cw[j];
			}
			y += rowH;
		}
		break;
	}
	case WidgetKind::Spinner: {
		const float side = std::min(node.content.w, node.content.h);
		if (side > 2.f) {
			const float cx = node.content.x + node.content.w * 0.5f, cy = node.content.y + node.content.h * 0.5f;
			const float radius = side * 0.5f - 2.f;
			const float thickness = std::max(1.5f, side * 0.11f);
			const sdl3::Color track = sdl3::WithAlpha(c.color, 50);
			std::vector<float> ring;
			for (int i = 0; i <= 24; ++i) {
				const float a = float(i) / 24.f * 2.f * 3.14159265f;
				ring.push_back(cx + std::cos(a) * radius);
				ring.push_back(cy + std::sin(a) * radius);
			}
			m_canvas->Polyline(ring.data(), 25, track, thickness);
			const float phase = float(std::fmod(m_time * 1.6, 1.0));
			const float start = phase * 2.f * 3.14159265f;
			const float sweep = 1.4f * 3.14159265f;
			std::vector<float> arc;
			for (int i = 0; i <= 18; ++i) {
				const float a = start + sweep * float(i) / 18.f;
				arc.push_back(cx + std::cos(a) * radius);
				arc.push_back(cy + std::sin(a) * radius);
			}
			m_canvas->Polyline(arc.data(), 19, accentCol, thickness);
		}
		break;
	}
	case WidgetKind::TabBar:
	case WidgetKind::TabWidget: {
		// Onglets trop nombreux pour la largeur : largeur naturelle, défilement et flèches.
		const bool tabWidget = KindOf(node) == WidgetKind::TabWidget;
		const TabStrip strip = UpdateTabScroll(*m_canvas, node, TabStripRect(node, tabWidget));
		DrawTabStrip(*m_canvas, m_theme, node, strip, tabWidget, c.color, widgetHoverCol, m_mouseX, m_mouseY);
		break;
	}
	case WidgetKind::MenuBar: {
		float x = node.content.x;
		const float barH = node.content.h;
		for (size_t i = 0; i < node.menus.size(); ++i) {
			const std::string &title = node.menus[i].title;
			const float w = m_canvas->MeasureText(title, size, font) + 20.f;
			const sdl3::FRect item{x, node.content.y, w, barH};
			const bool open = int(i) == node.openMenu;
			const bool hovered = item.Contains(m_mouseX, m_mouseY);
			if (open || hovered)
				m_canvas->FillRect(item, sdl3::WithAlpha(open ? accentCol : widgetHoverCol, open ? 200 : 120));
			m_canvas->Text(x + 10.f, node.content.y + (barH - m_canvas->LineHeight(size, font)) * 0.5f, title, c.color, size, font);
			x += w;
		}
		break;
	}
	case WidgetKind::SubWindow:
	case WidgetKind::Popup: {
		// Cadre par défaut (si aucun fond / bordure CSS posés).
		if (c.backgroundColor.a == 0)
			m_canvas->FillRect(node.bounds, sdl3::WithAlpha(m_theme.panel, 250));
		if (!c.HasBorder())
			m_canvas->StrokeRect(node.bounds, m_theme.panelBorder);
		if (KindOf(node) == WidgetKind::SubWindow) {
			const float titleH = size + 12.f;
			const sdl3::FRect titleBar{node.bounds.x, node.bounds.y, node.bounds.w, titleH};
			m_canvas->FillRect(titleBar, titleCol);
			if (!node.text.empty())
				m_canvas->Text(titleBar.x + 10.f, titleBar.y + (titleH - m_canvas->LineHeight(size, sdl3::CanvasFont::Bold)) * 0.5f, node.text, c.color,
							   size, sdl3::CanvasFont::Bold);
			const sdl3::FRect close{titleBar.Right() - titleH, titleBar.y, titleH, titleH};
			m_canvas->TextCentered(close, "\xC3\x97", c.color, size + 2.f, sdl3::CanvasFont::Bold);
		}
		break;
	}
	case WidgetKind::Plot: {
		const PlotData &p = node.plot;
		const float leftM = 44.f, rightM = 12.f, topM = p.title.empty() ? 8.f : 24.f, bottomM = 26.f;
		const sdl3::FRect area{node.content.x + leftM, node.content.y + topM,
							 std::max(0.f, node.content.w - leftM - rightM), std::max(0.f, node.content.h - topM - bottomM)};
		float xMin = p.xMin, xMax = p.xMax, yMin = p.yMin, yMax = p.yMax;
		if (p.autoFit && !p.series.empty()) {
			bool first = true;
			for (const PlotSeries &s : p.series)
				for (const auto &[x, y] : s.points) {
					if (first) {
						xMin = xMax = x;
						yMin = yMax = y;
						first = false;
					} else {
						xMin = std::min(xMin, x);
						xMax = std::max(xMax, x);
						yMin = std::min(yMin, y);
						yMax = std::max(yMax, y);
					}
				}
			if (xMax <= xMin)
				xMax = xMin + 1.f;
			if (yMax <= yMin)
				yMax = yMin + 1.f;
		}
		if (!p.title.empty())
			m_canvas->TextCentered({node.content.x, node.content.y, node.content.w, topM}, p.title, c.color, size, sdl3::CanvasFont::Bold);
		if (!p.xLabel.empty())
			m_canvas->TextCentered({area.x, area.Bottom(), area.w, bottomM}, p.xLabel, c.color, size - 2);
		if (!p.yLabel.empty())
			m_canvas->TextCentered({node.content.x, area.y, leftM, area.h}, p.yLabel, c.color, size - 2);
		const auto sx = [&](float x) { return area.x + (x - xMin) / (xMax - xMin) * area.w; };
		const auto sy = [&](float y) { return area.Bottom() - (y - yMin) / (yMax - yMin) * area.h; };
		// Grille + graduations.
		const float xStep = NiceStep(xMax - xMin, 6);
		const float yStep = NiceStep(yMax - yMin, 6);
		const float lh = m_canvas->LineHeight(size - 3);
		for (float x = std::ceil(xMin / xStep) * xStep; x <= xMax + 1e-6f; x += xStep) {
			const float px = sx(x);
			m_canvas->Line(px, area.y, px, area.Bottom(), sdl3::WithAlpha(m_theme.panelBorder, 90), 1.f);
			m_canvas->Text(px - 12.f, area.Bottom() + 4.f, std::format("{:g}", x), m_theme.textDim, size - 3);
		}
		for (float y = std::ceil(yMin / yStep) * yStep; y <= yMax + 1e-6f; y += yStep) {
			const float py = sy(y);
			m_canvas->Line(area.x, py, area.Right(), py, sdl3::WithAlpha(m_theme.panelBorder, 90), 1.f);
			m_canvas->Text(area.x - 38.f, py - lh * 0.5f, std::format("{:g}", y), m_theme.textDim, size - 3);
		}
		// Axes.
		m_canvas->Line(area.x, area.y, area.x, area.Bottom(), sdl3::WithAlpha(m_theme.textDim, 150), 1.f);
		m_canvas->Line(area.x, area.Bottom(), area.Right(), area.Bottom(), sdl3::WithAlpha(m_theme.textDim, 150), 1.f);
		// Séries.
		for (const PlotSeries &s : p.series) {
			if (s.points.empty())
				continue;
			switch (s.kind) {
			case PlotKind::Line: {
				std::vector<float> xy;
				xy.reserve(s.points.size() * 2);
				for (const auto &[x, y] : s.points) {
					xy.push_back(sx(x));
					xy.push_back(sy(y));
				}
				m_canvas->Polyline(xy.data(), s.points.size(), s.color, s.width);
				break;
			}
			case PlotKind::Area: {
				const float baseY = sy(yMin);
				for (size_t i = 0; i + 1 < s.points.size(); ++i) {
					const float x0 = sx(s.points[i].first), y0 = sy(s.points[i].second);
					const float x1 = sx(s.points[i + 1].first), y1 = sy(s.points[i + 1].second);
					m_canvas->FillTriangle(x0, y0, x1, y1, x0, baseY, s.color);
					m_canvas->FillTriangle(x1, y1, x1, baseY, x0, baseY, s.color);
				}
				break;
			}
			case PlotKind::Scatter:
				for (const auto &[x, y] : s.points)
					m_canvas->FillCircle(sx(x), sy(y), std::max(1.5f, s.width), s.color);
				break;
			case PlotKind::Bar: {
				const float bw = area.w / float(s.points.size()) * 0.7f;
				for (const auto &[x, y] : s.points) {
					const float cx = sx(x);
					const float top = sy(std::max(0.f, y));
					const float bottom = sy(std::min(0.f, y));
					m_canvas->FillRect({cx - bw * 0.5f, top, bw, std::max(1.f, bottom - top)}, s.color);
				}
				break;
			}
			}
		}
		break;
	}
	case WidgetKind::Pie: {
		const float cx = node.content.x + node.content.w * 0.5f;
		const float cy = node.content.y + node.content.h * 0.5f;
		const float r = std::max(4.f, std::min(node.content.w, node.content.h) * 0.5f - 6.f);
		float total = 0.f;
		for (const PieSlice &s : node.pie)
			total += std::max(0.f, s.value);
		if (total <= 0.f)
			break;
		float angle = -1.5707963f;
		for (const PieSlice &s : node.pie) {
			const float a = std::max(0.f, s.value) / total * 6.2831853f;
			const int segs = std::max(2, int(a / 0.12f));
			for (int i = 0; i < segs; ++i) {
				const float t0 = angle + a * float(i) / float(segs);
				const float t1 = angle + a * float(i + 1) / float(segs);
				m_canvas->FillTriangle(cx, cy, cx + std::cos(t0) * r, cy + std::sin(t0) * r, cx + std::cos(t1) * r, cy + std::sin(t1) * r, s.color);
			}
			angle += a;
		}
		break;
	}
	case WidgetKind::Heatmap: {
		const size_t cols = std::max<size_t>(1, node.heatCols);
		const size_t rows = node.heat.empty() ? 0 : (node.heat.size() + cols - 1) / cols;
		if (rows == 0)
			break;
		const float cw = node.content.w / float(cols);
		const float ch = node.content.h / float(rows);
		const float range = std::max(1e-6f, node.heatMax - node.heatMin);
		for (size_t i = 0; i < node.heat.size(); ++i) {
			const size_t r = i / cols, col = i % cols;
			m_canvas->FillRect({node.content.x + float(col) * cw, node.content.y + float(r) * ch, cw + 1.f, ch + 1.f},
							   Colormap((node.heat[i] - node.heatMin) / range));
		}
		break;
	}
	default:
		break;
	}

	// Contenu personnalisé : le clip rect (boîte de contenu) est déjà posé.
	if (node.customPaint) {
		m_canvas->PushClip(node.content);
		node.customPaint(*m_canvas, node.content);
		m_canvas->PopClip();
	}
	// Feuille dessinée par le contexte immédiat (catalogue de widgets existant).
	if (node.customImmediate && m_immediate) {
		// Les widgets immédiats (placés par Next()) s'empilent dans la boîte de contenu.
		m_canvas->PushClip(node.content);
		m_immediate->BeginColumn(node.content);
		node.customImmediate(*m_immediate);
		m_immediate->EndColumn();
		m_canvas->PopClip();
	}

	// Enfants (rognés à la boîte du parent) : un Expander fermé cache son corps ; un
	// TabWidget n'affiche que l'onglet actif. Les fenêtres flottantes (SubWindow, Popup)
	// sont dessinées ensuite, sans hériter du clip du parent.
	if (KindOf(node) == WidgetKind::TabWidget) {
		if (node.selectedIndex >= 0 && size_t(node.selectedIndex) < node.children.size())
			RenderNode(*node.children[size_t(node.selectedIndex)]);
	} else if (!(KindOf(node) == WidgetKind::Expander && !node.open)) {
		const bool scrollable = Scrollable(node);
		sdl3::FRect innerClip = m_renderClip;
		if (scrollable) { // contenu défilé : rogné à la zone visible, hors de l'espace des barres
			m_canvas->PushClip(ViewportOf(node));
			innerClip = m_renderClip;
			m_renderClip = IntersectRect(m_renderClip, ViewportOf(node));
		}
		for (NodePtr &child : node.children)
			if (!child->floating.active)
				RenderNode(*child);
		if (scrollable) {
			m_renderClip = innerClip;
			m_canvas->PopClip();
		}
	}

	// Barres de défilement : des widgets à part entière, dans l'espace réservé par la mise en page.
	if (Scrollable(node))
		DrawScrollbars(*m_canvas, palette, node, m_mouseX, m_mouseY, m_scrollDrag, m_scrollDragVertical);

	if (clips)
		m_canvas->PopClip();
	m_canvas->PopClip();
	m_renderClip = parentClip;

	for (NodePtr &child : node.children)
		if (child->floating.active && child->IsVisible()) {
			m_canvas->PushClip(m_viewport, false);
			const sdl3::FRect saved = m_renderClip;
			m_renderClip = IntersectRect(saved, m_viewport);
			RenderNode(*child);
			m_renderClip = saved;
			m_canvas->PopClip();
		}
}

// ============================================================================
// Hit-test
// ============================================================================

void Ui::HitTest(Node &node, float x, float y, Node *&hit, bool inactive) {
	// Un widget désactivé n'est pas interactif : ni lui ni sa descendance.
	if (!node.IsVisible() || (node.disabled && !inactive))
		return;
	const bool inside = node.bounds.Contains(x, y);
	if (!inside && !node.floatingInside) // hors de la boîte : ses enfants y sont rognés, donc invisibles ici
		return;
	if (inside && !node.passThrough) // calque transparent au pointeur : ses enfants seulement
		hit = &node;
	// Barres de défilement : elles appartiennent au conteneur, pas au contenu qu'elles bordent.
	if (Scrollable(node) && node.bounds.Contains(x, y) && OnScrollbar(node, x, y)) {
		hit = &node;
		return;
	}
	// Un TabWidget n'expose que son onglet actif : les widgets des onglets masqués ne
	// reçoivent pas le pointeur (leurs bornes peuvent chevaucher celles de l'onglet actif).
	if (KindOf(node) == WidgetKind::TabWidget) {
		if (node.selectedIndex >= 0 && size_t(node.selectedIndex) < node.children.size())
			HitTest(*node.children[size_t(node.selectedIndex)], x, y, hit, inactive);
		return;
	}
	for (NodePtr &child : node.children)
		HitTest(*child, x, y, hit, inactive);
}

// ============================================================================
// Saisie des widgets
// ============================================================================

void Ui::HandleWidgetInput(Node &node, Node *hit, Node *pressed) {
	const float wheelY = m_events && MouseActive() ? m_events->WheelY() : 0.f;
	// Joystick virtuel : appui → axe, glissé → direction, relâchement → retour au centre.
	if (pressed && KindOf(*pressed) == WidgetKind::Joystick) {
		Node &j = *pressed;
		JoystickState &js = j.joystick;
		const bool just = !m_events || (*m_events)[sdl3::MouseButton::Left].IsJustPressed();
		if (just || !js.active) {
			js.active = true;
			m_joystick = &j;
			if (js.floating) {
				js.base = {m_mouseX, m_mouseY};
				js.hasBase = true;
			}
		}
		JoystickGeometry g = (js.floating && js.hasBase)
								 ? MakeJoystickGeometryAt(j.content, js.base, js.displayX, js.displayY)
								 : MakeJoystickGeometry(j.content, js.displayX, js.displayY);
		if (js.floating && js.hasBase)
			js.base = g.base; // conserve la base recentrée/bornée par la géométrie
		const float dx = m_mouseX - g.base.x, dy = m_mouseY - g.base.y;
		const float travel = std::max(1.f, g.travel);
		float rx = dx / travel, ry = -dy / travel;
		const float rawMag = std::hypot(rx, ry);
		if (rawMag > 1.f) {
			rx /= rawMag;
			ry /= rawMag;
		}
		js.displayX = std::clamp(rx, -1.f, 1.f);
		js.displayY = std::clamp(ry, -1.f, 1.f);
		const JoystickValue v = JoystickAxis(dx, dy, travel, js.deadzone);
		js.value = v;
		if (j.joyXRef)
			*j.joyXRef = v.x;
		if (j.joyYRef)
			*j.joyYRef = v.y;
		if (j.onMove)
			j.onMove(v);
		if (j.onMove3D)
			j.onMove3D(JoystickTo3D(v, js.vertical));
	} else if (m_root && (!m_events || !(*m_events)[sdl3::MouseButton::Left].IsPressed())) {
		// Relâchement (même hors du widget) : un joystick actif revient au centre une seule fois.
		if (Node *n = std::exchange(m_joystick, nullptr); n && n->joystick.active) {
			n->joystick.active = false;
			n->joystick.hasBase = false;
			n->joystick.displayX = n->joystick.displayY = 0.f;
			n->joystick.value = {};
			if (n->joyXRef)
				*n->joyXRef = 0.f;
			if (n->joyYRef)
				*n->joyYRef = 0.f;
			if (n->onMove)
				n->onMove(n->joystick.value);
			if (n->onMove3D)
				n->onMove3D(JoystickTo3D(n->joystick.value, n->joystick.vertical));
		}
	}
	// Curseur : glisser (appui maintenu sur un slider).
	if (pressed && KindOf(*pressed) == WidgetKind::Slider) {
		const float t = NodeSliderTrack(*m_canvas, *pressed).Fraction(m_mouseX); // même course que le dessin
		float v = pressed->valueMin + t * (pressed->valueMax - pressed->valueMin);
		if (pressed->step > 0.f && t > 0.f && t < 1.f) // au pas ; les deux bouts restent accessibles
			v = std::clamp(pressed->stepOrigin + std::round((v - pressed->stepOrigin) / pressed->step) * pressed->step, pressed->valueMin, pressed->valueMax);
		if (v != pressed->value) {
			pressed->value = v;
			if (pressed->onChanged)
				pressed->onChanged(v);
		}
	}
	// Champ numérique : glisser horizontalement (Maj : précision ×10).
	if (pressed && KindOf(*pressed) == WidgetKind::SpinBox && pressed != m_numberEdit) {
		const float dx = m_mouseX - m_numberDragX;
		if (std::fabs(dx) > 3.f)
			m_numberDragMoved = true;
		if (m_numberDragMoved) {
			const float v = std::clamp(m_numberDragValue + dx * pressed->step * (m_events->Shift() ? 0.1f : 1.f), pressed->valueMin, pressed->valueMax);
			if (v != pressed->value) {
				pressed->value = v;
				if (pressed->onChanged)
					pressed->onChanged(v);
			}
		}
	}
	// Cadran : glissé vertical relatif (200 px pour toute la course, Maj : dix fois plus fin).
	if (pressed && KindOf(*pressed) == WidgetKind::Knob) {
		const float range = pressed->valueMax - pressed->valueMin;
		if (m_events && (*m_events)[sdl3::MouseButton::Left].IsJustPressed()) {
			m_knobY = m_mouseY;
			m_knobValue = pressed->value;
		}
		m_knobValue = std::clamp(m_knobValue + (m_knobY - m_mouseY) / 200.f * range * (m_events && m_events->Shift() ? 0.1f : 1.f), pressed->valueMin, pressed->valueMax);
		const bool moved = m_knobY != m_mouseY;
		m_knobY = m_mouseY;
		float v = m_knobValue;
		if (pressed->step > 0.f && pressed->step != 1.f)
			v = std::clamp(pressed->valueMin + std::round((v - pressed->valueMin) / pressed->step) * pressed->step, pressed->valueMin, pressed->valueMax);
		if (moved && v != pressed->value) {
			pressed->value = v;
			if (pressed->onChanged)
				pressed->onChanged(v);
		}
	}
	// Double-clic : valeur par défaut d'un curseur ou d'un cadran.
	if (pressed && pressed->hasDefault && m_clickCount == 2 && m_events && (*m_events)[sdl3::MouseButton::Left].IsJustPressed() &&
		(KindOf(*pressed) == WidgetKind::Knob || KindOf(*pressed) == WidgetKind::Slider)) {
		m_knobValue = pressed->defaultValue;
		if (pressed->value != pressed->defaultValue) {
			pressed->value = pressed->defaultValue;
			if (pressed->onChanged)
				pressed->onChanged(pressed->defaultValue);
		}
	}
	// Séparateur redimensionnable : glisser la poignée (ratio stocké dans `value`).
	if (pressed && KindOf(*pressed) == WidgetKind::Splitter && pressed->children.size() >= 2) {
		const sdl3::FRect &b = pressed->bounds;
		if (pressed->computed.IsRow())
			pressed->value = std::clamp((m_mouseX - b.x) / std::max(1.f, b.w), 0.1f, 0.9f);
		else
			pressed->value = std::clamp((m_mouseY - b.y) / std::max(1.f, b.h), 0.1f, 0.9f);
	}
	// TableView : redimensionnement d'une colonne (glissé de l'en-tête).
	if (pressed && KindOf(*pressed) == WidgetKind::TableView) {
		Node &t = *pressed;
		const float rowH = RowHeight(t);
		const size_t cols = std::max<size_t>(1, t.modelView.model.columnCount());
		const bool onHeader = m_mouseY >= t.content.y && m_mouseY < t.content.y + rowH;
		// Appui sur une bordure d'en-tête : les largeurs affichées (proportionnelles) sont figées
		// en pixels, puis la colonne suit la souris.
		if ((*m_events)[sdl3::MouseButton::Left].IsJustPressed() && onHeader) {
			const std::vector<float> current = ColumnPixels(t.modelView, cols, ViewportOf(t).w);
			float x = t.content.x;
			for (size_t j = 0; j < cols; ++j) {
				x += current[j];
				if (std::fabs(m_mouseX - x) < 5.f) {
					t.modelView.columnWidths = current;
					t.modelView.resizeColumn = int(j);
					t.modelView.resizeStartX = m_mouseX;
					t.modelView.resizeStartWidth = current[j];
					break;
				}
			}
		}
		if (t.modelView.resizeColumn >= 0 && size_t(t.modelView.resizeColumn) < t.modelView.columnWidths.size()) {
			if ((*m_events)[sdl3::MouseButton::Left].IsPressed())
				t.modelView.columnWidths[size_t(t.modelView.resizeColumn)] = std::max(20.f, t.modelView.resizeStartWidth + (m_mouseX - t.modelView.resizeStartX));
			else
				t.modelView.resizeColumn = -1;
		}
	}
	// SubWindow : glissé de la barre de titre + redimensionnement.
	if (pressed && KindOf(*pressed) == WidgetKind::SubWindow) {
		Node &w = *pressed;
		const float titleH = w.computed.fontSize + 12.f;
		const bool inTitle = m_mouseY >= w.bounds.y && m_mouseY < w.bounds.y + titleH;
		if ((*m_events)[sdl3::MouseButton::Left].IsJustPressed()) {
			if (inTitle) {
				w.floating.dragging = true;
				w.floating.dragOffsetX = m_mouseX - w.floating.x;
				w.floating.dragOffsetY = m_mouseY - w.floating.y;
			} else if (w.floating.resizable) {
				w.floating.resizeEdge = ResizeEdgeAt(w, m_mouseX, m_mouseY);
				if (w.floating.resizeEdge >= 0) {
					w.floating.resizeStartX = m_mouseX;
					w.floating.resizeStartY = m_mouseY;
					w.floating.resizeStartW = w.floating.w;
					w.floating.resizeStartH = w.floating.h;
				}
			}
		}
		if (w.floating.dragging && (*m_events)[sdl3::MouseButton::Left].IsPressed()) {
			w.floating.x = m_mouseX - w.floating.dragOffsetX;
			w.floating.y = m_mouseY - w.floating.dragOffsetY;
		}
		if (w.floating.resizeEdge >= 0) {
			if ((*m_events)[sdl3::MouseButton::Left].IsPressed()) {
				const float dx = m_mouseX - w.floating.resizeStartX, dy = m_mouseY - w.floating.resizeStartY;
				if (w.floating.resizeEdge == 0 || w.floating.resizeEdge == 3 || w.floating.resizeEdge == 6) {
					w.floating.x = std::min(w.floating.resizeStartX + dx, w.floating.resizeStartX + w.floating.resizeStartW - 80.f);
					w.floating.w = std::max(80.f, w.floating.resizeStartW - dx);
				}
				if (w.floating.resizeEdge == 1 || w.floating.resizeEdge == 2 || w.floating.resizeEdge == 7)
					w.floating.w = std::max(80.f, w.floating.resizeStartW + dx);
				if (w.floating.resizeEdge == 0 || w.floating.resizeEdge == 1 || w.floating.resizeEdge == 4) {
					w.floating.y = std::min(w.floating.resizeStartY + dy, w.floating.resizeStartY + w.floating.resizeStartH - 60.f);
					w.floating.h = std::max(60.f, w.floating.resizeStartH - dy);
				}
				if (w.floating.resizeEdge == 2 || w.floating.resizeEdge == 3 || w.floating.resizeEdge == 5)
					w.floating.h = std::max(60.f, w.floating.resizeStartH + dy);
			} else {
				w.floating.resizeEdge = -1;
			}
		}
	}
	// Barres de défilement : boutons fléchés (pas + répétition), clic sur la piste (une page
	// vers le clic, répétée tant que le bouton reste appuyé), glissé du curseur.
	if (m_scrollDrag && !(*m_events)[sdl3::MouseButton::Left].IsPressed())
		m_scrollDrag = nullptr; // relâché
	if (pressed && Scrollable(*pressed) && !m_scrollDrag) {
		Node &s = *pressed;
		const sdl3::Trigger left = (*m_events)[sdl3::MouseButton::Left];
		const bool just = left.IsJustPressed(), down = left.IsPressed();
		const ScrollBars bars = BarsOf(s);
		// Partie de barre sous la souris : flèche (±1), piste avant / après le curseur (±2), curseur (3).
		int part = 0;
		bool vertical = false;
		for (const bool v : {true, false}) {
			if (!(v ? bars.vertical : bars.horizontal))
				continue;
			const sdl3::FRect track = ScrollTrack(s, v);
			if (!track.Contains(m_mouseX, m_mouseY))
				continue;
			vertical = v;
			const paint::ScrollbarLayout p = BarGeometry(s, v);
			const sdl3::FRect thumb = p.thumb;
			const float at = v ? m_mouseY : m_mouseX;
			if (p.back.Contains(m_mouseX, m_mouseY))
				part = -1;
			else if (p.forward.Contains(m_mouseX, m_mouseY))
				part = +1;
			else if (thumb.Contains(m_mouseX, m_mouseY))
				part = 3;
			else
				part = at < (v ? thumb.y : thumb.x) ? -2 : +2;
			break;
		}
		const sdl3::FRect view = ViewportOf(s);
		const float page = std::max(20.f, (vertical ? view.h - ScrollHeader(s) : view.w) * 0.9f);
		const auto step = [&](int dir) { ScrollStep(s, vertical, std::abs(dir) == 1 ? float(dir) * s.scroll.arrowStep : float(dir / 2) * page); };
		if (part == 3) {
			if (just) { // prise du curseur : il suit la souris à partir du point saisi
				m_scrollDrag = &s;
				m_scrollDragVertical = vertical;
				const sdl3::FRect thumb = BarGeometry(s, vertical).thumb;
				m_scrollGrab = vertical ? m_mouseY - thumb.y : m_mouseX - thumb.x;
			}
			s.scroll.arrowDir = 0;
		} else if (part != 0) {
			if (just) { // premier appui : un pas immédiat, puis répétition cadencée
				s.scroll.arrowDir = part;
				s.scroll.arrowRepeat = 0.35f;
				step(part);
			} else if (down && s.scroll.arrowDir == part) {
				s.scroll.arrowRepeat -= m_dt;
				if (s.scroll.arrowRepeat <= 0.f) {
					s.scroll.arrowRepeat = std::abs(part) == 1 ? 0.04f : 0.08f;
					step(part);
				}
			}
		} else {
			s.scroll.arrowDir = 0; // souris hors de la barre : répétition arrêtée
		}
	} else if (!pressed) {
		// Relâché : plus de répétition en cours.
		std::function<void(Node &)> stop = [&](Node &n) {
			n.scroll.arrowDir = 0;
			for (NodePtr &ch : n.children)
				stop(*ch);
		};
		if (m_root && (*m_events)[sdl3::MouseButton::Left].IsJustReleased())
			stop(*m_root);
	}
	if (m_scrollDrag) {
		Node &s = *m_scrollDrag;
		const bool v = m_scrollDragVertical;
		const paint::ScrollbarLayout g = BarGeometry(s, v);
		const sdl3::FRect t = g.track, thumb = g.thumb;
		const float travel = v ? t.h - thumb.h : t.w - thumb.w;
		const float f = travel > 0.f ? std::clamp(((v ? m_mouseY - t.y : m_mouseX - t.x) - m_scrollGrab) / travel, 0.f, 1.f) : 0.f;
		(v ? s.scroll.y : s.scroll.x) = f * MaxScroll(s, v);
	}
	// Défilement : molette sur une zone de défilement, une liste ou un tableau.
	const float wheelX = m_events && MouseActive() ? m_events->WheelX() : 0.f;
	const bool reserved = hit && hit->capturePointer && m_events && (m_events->Ctrl() || m_events->Shift()); // zoom, défilement propre au widget
	if ((wheelY != 0.f || wheelX != 0.f) && !reserved) {
		for (Node *p = hit; p; p = p->parent) {
			const float along = wheelX != 0.f ? wheelX : wheelY; // molette verticale : en largeur s'il n'y a rien d'autre
			if (KindOf(*p) == WidgetKind::TabBar || KindOf(*p) == WidgetKind::TabWidget) {
				const TabStrip strip = TabStripOf(*m_canvas, *p, TabStripRect(*p, KindOf(*p) == WidgetKind::TabWidget));
				if (strip.overflow && strip.area.Contains(m_mouseX, m_mouseY)) {
					p->scroll.x = std::clamp(p->scroll.x - along * 48.f, 0.f, strip.MaxScroll());
					break; // la molette sert aux onglets, pas à la page en dessous
				}
			} else if (KindOf(*p) == WidgetKind::Scroll) {
				const float maxScroll = MaxScroll(*p, true);
				const float maxScrollX = MaxScroll(*p, false);
				if (wheelY != 0.f && maxScroll > 0.f)
					p->scroll.y = std::clamp(p->scroll.y - wheelY * 48.f, 0.f, maxScroll);
				else if (maxScrollX > 0.f) // seulement trop large (ruban…) : défilement en largeur
					p->scroll.x = std::clamp(p->scroll.x - along * 48.f, 0.f, maxScrollX);
			} else if (KindOf(*p) == WidgetKind::CodeEditor) {
				const bool sideways = wheelX != 0.f || m_events->Shift();
				float &at = sideways ? p->scroll.x : p->scroll.y;
				const float to = std::clamp(at - (sideways ? along : wheelY) * 48.f, 0.f, MaxScroll(*p, !sideways));
				if (to != at) {
					at = to;
					break; // au bout du texte, la molette revient à la page
				}
			} else if (wheelY != 0.f && (KindOf(*p) == WidgetKind::ListView || KindOf(*p) == WidgetKind::TreeView || KindOf(*p) == WidgetKind::TableView)) {
				const float rowH = RowHeight(*p);
				p->scroll.y = std::clamp(p->scroll.y - wheelY * rowH, 0.f, MaxScroll(*p, true));
			}
		}
	}
	// Clics : boutons, cases, radios, champs…
	const auto dispatch = [&](Node &n) {
		if (n.clicked) {
			if (n.disabled)
				return; // défense en profondeur (HitTest l'exclut déjà)
			switch (KindOf(n)) {
			case WidgetKind::Box: // conteneur cliquable (carte, pastille)
			case WidgetKind::Button:
			case WidgetKind::ToolButton:
				if (n.onClick)
					n.onClick();
				break;
			case WidgetKind::Toggle:
				n.checked = !n.checked;
				if (n.onClick)
					n.onClick();
				break;
			case WidgetKind::Switch:
				n.checked = !n.checked;
				if (n.onClick)
					n.onClick();
				break;
			case WidgetKind::Selectable:
				// Sélection pilotée par l'application (comme `Context::Selectable`) :
				// le clic notifie (`onClick` / `Bind(bool)`) sans basculer `checked`.
				if (n.onClick)
					n.onClick();
				break;
			case WidgetKind::MenuButton:
				if (n.onClick)
					n.onClick();
				break;
			case WidgetKind::Radio: {
				// Les radios d'un même groupe s'excluent mutuellement.
				if (!n.group.empty()) {
					std::function<void(Node &)> uncheck = [&](Node &x) {
						if (KindOf(x) == WidgetKind::Radio && x.group == n.group && &x != &n)
							x.checked = false;
						for (NodePtr &c : x.children)
							uncheck(*c);
					};
					uncheck(node);
				}
				n.checked = true;
				if (n.onClick)
					n.onClick();
				break;
			}
			case WidgetKind::Checkbox:
				n.checked = !n.checked;
				if (n.onClick)
					n.onClick();
				break;
			case WidgetKind::ComboBox:
				n.open = !n.open;
				m_openCombo = n.open ? &n : nullptr;
				break;
			case WidgetKind::Expander:
				n.open = !n.open;
				break;
			case WidgetKind::SpinBox: {
				if (&n == m_numberEdit || m_numberDragMoved)
					break; // saisie en cours, ou fin d'un glissé (valeur déjà posée)
				const float bw = std::min(22.f, n.content.w * 0.25f);
				const bool inc = m_mouseX >= n.content.Right() - bw;
				const bool dec = m_mouseX <= n.content.x + bw;
				if (inc || dec) {
					const float v = std::clamp(n.value + (inc ? n.step : -n.step), n.valueMin, n.valueMax);
					if (v != n.value) {
						n.value = v;
						if (n.onChanged)
							n.onChanged(v);
					}
				} else if (n.editable) { // clic au centre : la frappe remplace la valeur
					m_numberEdit = &n;
					n.text = n.valueDecimals >= 0 ? std::format("{:.{}f}", n.value, n.valueDecimals) : std::string(String::From(n.value).c_str());
					n.textEdit = TextEdit{};
					n.textEdit.SelectAll(n.text);
					m_focus = &n;
				}
				break;
			}
			case WidgetKind::RichText:
				if (n.onLink)
					for (const auto &[rect, url] : n.links)
						if (rect.Contains(m_mouseX, m_mouseY)) {
							n.onLink(url);
							break;
						}
				break;
			case WidgetKind::ListView: {
				const float rowH = RowHeight(n);
				const size_t total = n.modelView.model.rowCount();
				const int idx = int((m_mouseY - n.content.y + n.scroll.y) / rowH);
				if (idx < 0 || size_t(idx) >= total)
					break;
				SelectRow(n, idx);
				break;
			}
			case WidgetKind::TreeView: {
				std::vector<FlatRow> rows;
				Flatten(n.modelView.tree, n.modelView.expanded, rows);
				const float rowH = RowHeight(n);
				const int idx = int((m_mouseY - n.content.y + n.scroll.y) / rowH);
				if (idx < 0 || size_t(idx) >= rows.size())
					break;
				const FlatRow &fr = rows[size_t(idx)];
				const float arrowX = n.content.x + float(fr.depth) * rowH;
				const bool onArrow = fr.item->isDir && m_mouseX >= arrowX && m_mouseX < arrowX + rowH;
				if (onArrow) {
					if (n.modelView.expanded.count(fr.item->id)) n.modelView.expanded.erase(fr.item->id);
					else n.modelView.expanded.insert(fr.item->id);
				} else {
					n.modelView.selectedId = fr.item->id;
					if (n.modelView.onSelectId)
						n.modelView.onSelectId(fr.item->id);
					const bool dbl = (m_lastClickNode == &n) && (m_time - m_lastClickTime < 0.4);
					m_lastClickNode = &n;
					m_lastClickTime = m_time;
					if (dbl) {
						if (fr.item->isDir) {
							if (n.modelView.expanded.count(fr.item->id)) n.modelView.expanded.erase(fr.item->id);
							else n.modelView.expanded.insert(fr.item->id);
						} else if (n.modelView.onActivate) {
							n.modelView.onActivate(idx);
						}
					}
				}
				break;
			}
			case WidgetKind::TableView: {
				const float rowH = RowHeight(n);
				const size_t cols = std::max<size_t>(1, n.modelView.model.columnCount());
				const bool inHeader = m_mouseY < n.content.y + rowH;
				if (inHeader) {
					// Tri : clic au milieu d'une cellule d'en-tête.
					const std::vector<float> cw = ColumnPixels(n.modelView, cols, ViewportOf(n).w);
					float x = n.content.x;
					for (size_t j = 0; j < cols; ++j) {
						if (m_mouseX >= x && m_mouseX < x + cw[j]) {
							if (n.modelView.sortColumn == int(j))
								n.modelView.sortDescending = !n.modelView.sortDescending;
							else {
								n.modelView.sortColumn = int(j);
								n.modelView.sortDescending = false;
							}
							break;
						}
						x += cw[j];
					}
				} else {
					const size_t total = n.modelView.model.rowCount();
					const int shown = int((m_mouseY - (n.content.y + rowH) + n.scroll.y) / rowH);
					if (shown < 0 || size_t(shown) >= total)
						break;
					const std::vector<size_t> &order = TableOrder(n.modelView);
					const int idx = size_t(shown) < order.size() ? int(order[size_t(shown)]) : shown; // ligne du modèle
					SelectRow(n, idx);
				}
				break;
			}
			case WidgetKind::TabBar:
			case WidgetKind::TabWidget: {
				const TabStrip strip = TabStripOf(*m_canvas, n, TabStripRect(n, KindOf(n) == WidgetKind::TabWidget));
				if (strip.overflow && (strip.back.Contains(m_mouseX, m_mouseY) || strip.forward.Contains(m_mouseX, m_mouseY))) {
					const float step = strip.area.w * 0.6f * (strip.back.Contains(m_mouseX, m_mouseY) ? -1.f : 1.f);
					n.scroll.x = std::clamp(n.scroll.x + step, 0.f, strip.MaxScroll());
					break;
				}
				if (!strip.area.Contains(m_mouseX, m_mouseY))
					break;
				for (size_t i = 0; i < strip.tabs.size(); ++i)
					if (strip.tabs[i].Contains(m_mouseX, m_mouseY)) {
						n.selectedIndex = int(i);
						n.scroll.revealed = int(i); // déjà visible : pas de défilement
					}
				break;
			}
			case WidgetKind::MenuBar: {
				const float barH = n.content.h;
				const sdl3::CanvasFont f = FontOf(n.computed);
				float x = n.content.x;
				int clicked = -1;
				for (size_t i = 0; i < n.menus.size(); ++i) {
					const float w = m_canvas->MeasureText(n.menus[i].title, n.computed.fontSize, f) + 20.f;
					if (m_mouseY >= n.content.y && m_mouseY < n.content.y + barH && m_mouseX >= x && m_mouseX < x + w) {
						clicked = int(i);
						break;
					}
					x += w;
				}
				if (clicked >= 0) {
					n.openMenu = (n.openMenu == clicked) ? -1 : clicked;
					n.openSubMenu = -1;
					m_openMenuBar = n.openMenu >= 0 ? &n : nullptr;
				} else {
					n.openMenu = -1;
					n.openSubMenu = -1;
					m_openMenuBar = nullptr;
				}
				m_menuHover = m_menuItemHover = -1;
				m_menuHoverTime = m_menuItemTime = 0.f;
				m_subMenuPopup = {};
				break;
			}
			case WidgetKind::SubWindow: {
				const float titleH = n.computed.fontSize + 12.f;
				const sdl3::FRect close{n.bounds.Right() - titleH, n.bounds.y, titleH, titleH};
				if (close.Contains(m_mouseX, m_mouseY)) {
					n.hidden = true;
					if (n.onClose)
						n.onClose();
				} else {
					m_bringToFront = &n; // amenée au premier plan
				}
				break;
			}
			default: break;
			}
		}
	};
	if (m_clicked) // au plus un widget par image (le survol a déjà écarté les onglets masqués)
		dispatch(*m_clicked);

	// Amener la fenêtre flottante cliquée au premier plan (fin de la liste des
	// enfants de son parent) — le hit-test et le rendu la traitent alors comme
	// la plus en avant.
	if (m_bringToFront && m_bringToFront->parent) {
		Node *p = m_bringToFront->parent;
		auto &vec = p->children;
		auto it = std::find_if(vec.begin(), vec.end(), [&](const NodePtr &c) { return c.get() == m_bringToFront; });
		if (it != vec.end()) {
			NodePtr moved = *it;
			vec.erase(it);
			vec.push_back(std::move(moved));
		}
	}
	m_bringToFront = nullptr;

	// Popup : un clic en dehors de ses bornes la ferme.
	if (m_events && (*m_events)[sdl3::MouseButton::Left].IsJustPressed()) {
		std::function<void(Node &)> closePopups = [&](Node &x) {
			if (KindOf(x) == WidgetKind::Popup && !x.bounds.Contains(m_mouseX, m_mouseY))
				x.hidden = true;
			for (NodePtr &c : x.children)
				closePopups(*c);
		};
		closePopups(node);
	}
}

// ============================================================================
// Curseur de la souris
// ============================================================================

sdl3::SystemCursor Ui::CursorOf(Node &n, bool held) const {
	using sdl3::SystemCursor;
	const auto click = [](bool on) { return on ? SystemCursor::POINTER : SystemCursor::DEFAULT; };
	// Barre de défilement : la flèche, comme partout, y compris au-dessus d'un texte.
	if (m_scrollDrag == &n || (!held && Scrollable(n) && OnScrollbar(n, m_mouseX, m_mouseY)))
		return SystemCursor::DEFAULT;
	if ((n.menuOnClick && !n.menus.empty()) || n.onButtonLeft)
		return SystemCursor::POINTER;
	const float x = m_mouseX, y = m_mouseY;
	SystemCursor cursor = SystemCursor::DEFAULT;
	switch (KindOf(n)) {
	case WidgetKind::Button:
	case WidgetKind::Toggle:
	case WidgetKind::Radio:
	case WidgetKind::ToolButton:
	case WidgetKind::Checkbox:
	case WidgetKind::Switch:
	case WidgetKind::Selectable:
	case WidgetKind::MenuButton:
	case WidgetKind::ComboBox:
	case WidgetKind::Expander: return SystemCursor::POINTER;
	case WidgetKind::LineEdit:
	case WidgetKind::TextArea:
	case WidgetKind::CodeEditor: return SystemCursor::TEXT;
	case WidgetKind::Slider: return SystemCursor::SIZE_EW;
	case WidgetKind::Knob: return SystemCursor::SIZE_NS;
	case WidgetKind::Joystick: return SystemCursor::MOVE;
	case WidgetKind::Splitter: return n.children.size() < 2 ? SystemCursor::DEFAULT : n.computed.IsRow() ? SystemCursor::SIZE_EW : SystemCursor::SIZE_NS;
	case WidgetKind::Box: cursor = click(bool(n.onClick)); break;
	case WidgetKind::Label: // son texte se sélectionne, sauf s'il se glisse ailleurs
		if (!n.dragDrop.draggable && !n.text.empty())
			return SystemCursor::TEXT;
		break;
	case WidgetKind::RichText: cursor = click(n.onLink && std::ranges::any_of(n.links, [&](const auto &link) { return link.first.Contains(x, y); })); break;
	case WidgetKind::SpinBox: {
		if (&n == m_numberEdit)
			return SystemCursor::TEXT;
		const float bw = std::min(22.f, n.content.w * 0.25f); // boutons − et +
		const bool button = x >= n.content.Right() - bw || x <= n.content.x + bw;
		return button && !(held && m_numberDragMoved) ? SystemCursor::POINTER : SystemCursor::SIZE_EW;
	}
	case WidgetKind::ListView: {
		const float row = (y - n.content.y + n.scroll.y) / RowHeight(n);
		return click(row >= 0.f && size_t(row) < n.modelView.model.rowCount());
	}
	case WidgetKind::TreeView: {
		std::vector<FlatRow> rows;
		Flatten(n.modelView.tree, n.modelView.expanded, rows);
		const float row = (y - n.content.y + n.scroll.y) / RowHeight(n);
		return click(row >= 0.f && size_t(row) < rows.size());
	}
	case WidgetKind::TableView: {
		if (n.modelView.resizeColumn >= 0)
			return SystemCursor::SIZE_EW;
		const float rowH = RowHeight(n);
		if (y >= n.content.y && y < n.content.y + rowH) { // en-tête : bord d'une colonne, ou tri
			float edge = n.content.x;
			for (const float w : ColumnPixels(n.modelView, std::max<size_t>(1, n.modelView.model.columnCount()), ViewportOf(n).w))
				if (std::fabs(x - (edge += w)) < 5.f)
					return SystemCursor::SIZE_EW;
			return click(x < edge);
		}
		const float row = (y - n.content.y - rowH + n.scroll.y) / rowH;
		return click(row >= 0.f && size_t(row) < n.modelView.model.rowCount());
	}
	case WidgetKind::TabBar:
	case WidgetKind::TabWidget: {
		const TabStrip strip = TabStripOf(*m_canvas, n, TabStripRect(n, KindOf(n) == WidgetKind::TabWidget));
		const auto over = [&](const sdl3::FRect &r) { return r.Contains(x, y); };
		return click((strip.overflow && (over(strip.back) || over(strip.forward))) || (over(strip.area) && std::ranges::any_of(strip.tabs, over)));
	}
	case WidgetKind::MenuBar: {
		float right = n.content.x;
		for (const Menu &menu : n.menus)
			right += m_canvas->MeasureText(menu.title, n.computed.fontSize, FontOf(n.computed)) + 20.f;
		return click(n.content.Contains(x, y) && x < right);
	}
	case WidgetKind::SubWindow: {
		if (n.floating.dragging && held)
			return SystemCursor::MOVE;
		const float titleH = n.computed.fontSize + 12.f;
		const bool title = y >= n.bounds.y && y < n.bounds.y + titleH; // elle déplace : ses bords ne redimensionnent pas
		const bool resizing = n.floating.resizeEdge >= 0;
		if (!resizing && title)
			return click(x >= n.bounds.Right() - titleH); // croix
		switch (resizing ? n.floating.resizeEdge : n.floating.resizable && !held ? ResizeEdgeAt(n, x, y) : -1) {
		case 0:
		case 2: return SystemCursor::SIZE_NWSE;
		case 1:
		case 3: return SystemCursor::SIZE_NESW;
		case 4:
		case 5: return SystemCursor::SIZE_NS;
		case 6:
		case 7: return SystemCursor::SIZE_EW;
		default: return SystemCursor::DEFAULT;
		}
	}
	default: break;
	}
	if (cursor == SystemCursor::DEFAULT && n.dragDrop.draggable && !n.dragDrop.payload.empty())
		return SystemCursor::MOVE;
	return cursor;
}

sdl3::SystemCursor Ui::PopupCursor() const {
	using sdl3::SystemCursor;
	constexpr float itemH = 26.f;
	if (m_openCombo) {
		const float item = (m_mouseY - m_comboPopup.y + m_openCombo->scroll.y) / itemH;
		return m_comboPopup.Contains(m_mouseX, m_mouseY) && item >= 0.f && size_t(item) < m_openCombo->options.size() ? SystemCursor::POINTER : SystemCursor::DEFAULT;
	}
	Node &bar = *m_openMenuBar;
	if (bar.openMenu < 0 || size_t(bar.openMenu) >= bar.menus.size())
		return SystemCursor::DEFAULT;
	const std::vector<MenuItem> &items = bar.menus[size_t(bar.openMenu)].items;
	const auto on = [&](const std::vector<MenuItem> &list, const sdl3::FRect &popup) {
		const int item = MenuItemAt(list, popup, m_mouseY, itemH);
		if (item < 0 || list[size_t(item)].separator)
			return SystemCursor::DEFAULT;
		return list[size_t(item)].enabled ? SystemCursor::POINTER : SystemCursor::NOT_ALLOWED;
	};
	if (bar.openSubMenu >= 0 && size_t(bar.openSubMenu) < items.size() && m_subMenuPopup.Contains(m_mouseX, m_mouseY))
		return on(items[size_t(bar.openSubMenu)].children, m_subMenuPopup);
	if (m_menuPopup.Contains(m_mouseX, m_mouseY))
		return on(items, m_menuPopup);
	return KindOf(bar) == WidgetKind::MenuBar ? CursorOf(bar, false) : SystemCursor::DEFAULT; // titre d'un menu voisin
}

void Ui::UpdateCursor(bool down) {
	using sdl3::SystemCursor;
	m_imageCursor = false;
	if (m_cursorOverride.IsSome()) {
		m_cursor.Request(*m_cursorOverride, CursorPriority::Forced);
		return;
	}
	if (m_blocked) {
		m_cursor.Release();
		return;
	}
	if (m_dragActive && m_dragMoved) { // glisser-déposer : peut-on lâcher ici ?
		const Node *drop = m_hovered ? DropTargetOf(m_hovered) : nullptr;
		m_cursor.Request(drop && drop != m_dragSource ? SystemCursor::MOVE : SystemCursor::NOT_ALLOWED, CursorPriority::Held);
		return;
	}
	if (m_openCombo || m_openMenuBar) {
		m_cursor.Request(PopupCursor());
		return;
	}
	// Widget tenu : il garde son curseur, même si la souris en est sortie.
	Node *held = m_capture ? m_capture : down ? m_pressed : nullptr;
	Node *n = held ? held : m_hovered;
	const CursorPriority priority = held ? CursorPriority::Held : CursorPriority::Hover;
	// Style (`cursor`, `.Cursor(…)`), puis point survolé (`.CursorAt(…)`), puis type de widget.
	const auto cursorOf = [&](Node &w) {
		const bool window = KindOf(w) == WidgetKind::SubWindow; // ses bords et sa barre de titre passent avant le style
		if (const SystemCursor own = window ? CursorOf(w, held != nullptr) : SystemCursor::DEFAULT; own != SystemCursor::DEFAULT)
			return own;
		if (w.computed.cursor)
			return *w.computed.cursor;
		if (w.cursorAt)
			if (const auto here = w.cursorAt({m_mouseX, m_mouseY}))
				return *here;
		return window ? SystemCursor::DEFAULT : CursorOf(w, held != nullptr);
	};
	if (!held && m_root) { // un widget désactivé ne reçoit pas la souris, mais il le dit
		Node *top = nullptr;
		HitTest(n ? *n : *m_root, m_mouseX, m_mouseY, top, true);
		for (Node *w = top; w && w != n; w = w->parent)
			if (KindOf(*w) != WidgetKind::Label && cursorOf(*w) != SystemCursor::DEFAULT) {
				m_cursor.Request(SystemCursor::NOT_ALLOWED);
				return;
			}
	}
	if (!n) {
		m_cursor.Release();
		return;
	}
	if (n->cursorImage && *n->cursorImage) { // curseur image, créé au premier survol
		const SDL_Surface *surface = n->cursorImage->Surface()->Get();
		auto it = m_cursors.find(surface);
		if (it == m_cursors.end())
			if (auto created = sdl3::Cursor::FromSurface(MakeRef(*n->cursorImage->Surface()), n->cursorHotX, n->cursorHotY); created.IsOk())
				it = m_cursors.emplace(surface, std::move(created.Value())).first;
		if (it != m_cursors.end()) {
			m_imageCursor = true;
			m_cursor.Request(it->second, priority);
			return;
		}
	}
	m_cursor.Request(cursorOf(*n), priority);
}

// ============================================================================
// Present — affichage automatique
// ============================================================================

bool Ui::Typing() const noexcept {
	if (m_numberEdit)
		return true;
	const WidgetKind kind = m_focus ? KindOf(*m_focus) : WidgetKind::Box;
	return kind == WidgetKind::LineEdit || kind == WidgetKind::TextArea || kind == WidgetKind::CodeEditor;
}

void Ui::Present(float dt) {
	Present(dt, sdl3::FRect{0, 0, m_canvas->Width(), m_canvas->Height()});
}

void Ui::Begin(float dt) {
	m_pendingDt = dt;
	// Le contexte immédiat (feuilles `Custom`) doit être « commencé » avant que
	// les feuilles ne dessinent ; il est clôturé dans End().
	if (m_immediate)
		m_immediate->Begin(dt);
}

void Ui::Render() {
	Present(m_pendingDt, sdl3::FRect{0, 0, m_canvas->Width(), m_canvas->Height()});
}

void Ui::End() {
	if (m_immediate)
		m_immediate->End();
}

void Ui::Present(float dt, const sdl3::FRect &viewport) {
	if (!m_root)
		return;
	// Traductions : posées quand le traducteur (ou l'arbre) a changé.
	if (m_translator && m_translator->Version() != m_i18nVersion) {
		m_layoutDirty = m_layoutDirty || m_i18nVersion != 0; // langue changée (0 : arbre neuf, comparé par `Reconcile`)
		ApplyTranslations(*m_root, m_translator);
		m_i18nVersion = m_translator->Version();
		m_i18nApplied = true;
	} else if (!m_translator && m_i18nApplied) {
		ApplyTranslations(*m_root, nullptr);
		m_layoutDirty = true;
		m_i18nApplied = false;
	}
	m_time += double(dt);
	m_dt = dt;
	TickToasts(dt);
	const float scale = m_canvas->Scale() > 0.f ? m_canvas->Scale() : 1.f;
	m_mouseX = MouseActive() ? m_events->MouseX() / scale : -1e9f;
	m_mouseY = MouseActive() ? m_events->MouseY() / scale : -1e9f;
	const sdl3::Trigger left = MouseActive() ? (*m_events)[sdl3::MouseButton::Left] : sdl3::Trigger{};
	const bool pressed = left.IsJustPressed();
	const bool released = left.IsJustReleased();
	const bool down = left.IsPressed();
	const bool shift = KeyboardActive() && m_events->Shift();

	// 0. Synchronise les liaisons (variables de l'application → état des widgets).
	if (m_indexStale)
		IndexActiveNodes();
	for (Bound &bound : m_bound) {
		Node &n = *bound.node;
		if (n.valueRef)
			n.value = bound.value = *n.valueRef;
		if (n.checkedRef)
			n.checked = bound.checked = *n.checkedRef;
		if (n.indexRef)
			n.selectedIndex = bound.index = *n.indexRef;
		if (n.textRef) { // copies seulement si le texte a changé (éditeurs de code)
			if (bound.text != *n.textRef)
				bound.text = *n.textRef;
			if (n.text != bound.text)
				n.text = bound.text;
		}
		if (n.valueGet)
			n.value = bound.value = n.valueGet();
		if (n.checkedGet)
			n.checked = bound.checked = n.checkedGet();
		if (n.indexGet)
			n.selectedIndex = bound.index = n.indexGet();
		if (n.textGet)
			n.text = n.textGet();
		if (n.visibleGet)
			n.hidden = !n.visibleGet();
		if (n.enabledGet)
			n.disabled = !n.enabledGet();
		if (n.visibleRef)
			n.hidden = !*n.visibleRef;
		if (n.enabledRef)
			n.disabled = !*n.enabledRef;
		if (n.tooltipRef) {
			if (!n.tooltip || (n.tooltip->type != wt::label && n.tooltip->type != wt::text)) {
				n.tooltip = std::make_shared<Node>();
				n.tooltip->type = wt::label;
			}
			n.tooltip->text = *n.tooltipRef;
		}
		if (n.joyXRef && n.joyYRef) {
			n.joystick.value.x = *n.joyXRef;
			n.joystick.value.y = *n.joyYRef;
			n.joystick.displayX = n.joystick.value.x;
			n.joystick.displayY = n.joystick.value.y;
		}
	}

	// 0a. Transitions d'état (masqué/visible, activé/désactivé) → callbacks.
	//     `prevHidden`/`prevDisabled` sont initialisés au montage (Root) : seuls
	//     les changements faits par l'application déclenchent les callbacks.
	const auto transitions = [](Node &n) {
		if (n.hidden != n.prevHidden) {
			n.prevHidden = n.hidden;
			if (n.hidden) { if (n.onHidden) n.onHidden(); }
			else if (n.onVisible) n.onVisible();
		}
		if (n.disabled != n.prevDisabled) {
			n.prevDisabled = n.disabled;
			if (n.disabled) { if (n.onDisable) n.onDisable(); }
			else if (n.onEnable) n.onEnable();
		}
	};
	for (size_t i = 0; i < m_watched.size() && !m_indexStale; ++i) // un callback peut remplacer l'arbre
		transitions(*m_watched[i]);

	// 0ter. Menu déroulant d'un ComboBox ouvert : il est traité en premier, pour
	// consommer les clics (choisir un item ou fermer en cliquant ailleurs).
	const bool comboOpen = m_openCombo != nullptr;
	if (comboOpen && !m_blocked) {
		constexpr float itemH = 26.f;
		m_comboPopup = ComboPopupRect(*m_openCombo);
		const float hidden = std::max(0.f, float(m_openCombo->options.size()) * itemH - m_comboPopup.h);
		m_openCombo->scroll.y = std::clamp(m_openCombo->scroll.y - m_events->WheelY() * itemH * 2.f, 0.f, hidden);
		if (pressed) {
			if (m_comboPopup.Contains(m_mouseX, m_mouseY)) {
				const int idx = int((m_mouseY - m_comboPopup.y + m_openCombo->scroll.y) / itemH);
				if (idx >= 0 && idx < int(m_openCombo->options.size())) {
					m_openCombo->selectedIndex = idx;
					if (m_openCombo->onIndexChanged)
						m_openCombo->onIndexChanged(idx);
				}
			}
			m_openCombo->open = false;
			m_openCombo = nullptr;
		} else if (!m_openCombo->options.empty()) {
			// Échap ferme, flèches changent l'item, Entrée valide.
			if (m_events->KeycodePressed(SDLK_ESCAPE)) {
				m_openCombo->open = false;
				m_openCombo = nullptr;
			} else if (m_events->KeycodePressed(SDLK_DOWN)) {
				m_openCombo->selectedIndex = std::min(int(m_openCombo->options.size()) - 1, m_openCombo->selectedIndex + 1);
			} else if (m_events->KeycodePressed(SDLK_UP)) {
				m_openCombo->selectedIndex = std::max(0, m_openCombo->selectedIndex - 1);
			} else if (EnterPressed(*m_events) && m_openCombo->selectedIndex >= 0) {
				m_openCombo->open = false;
				m_openCombo = nullptr;
			}
		}
	}

	// 0ter. Menu déroulant d'une MenuBar ouverte : choisir un item, naviguer dans
	//      les sous-menus (délais d'intention + triangle de sécurité), ou fermer.
	const bool menuOpen = m_openMenuBar != nullptr;
	if (menuOpen && !m_blocked) {
		Node &bar = *m_openMenuBar;
		if (bar.openMenu >= 0 && size_t(bar.openMenu) < bar.menus.size()) {
			const float itemH = 26.f;
			Menu &menu = bar.menus[size_t(bar.openMenu)];
			m_menuPopup = MenuPopupRect(bar);
			const int hoverItem = m_menuPopup.Contains(m_mouseX, m_mouseY) ? MenuItemAt(menu.items, m_menuPopup, m_mouseY, itemH) : -1;

			// Point dans un triangle (a,b,c) — cf. triangle de sécurité du sous-menu.
			const auto inTriangle = [](float px, float py, float ax, float ay, float bx, float by, float cx, float cy) {
				const auto side = [](float x1, float y1, float x2, float y2, float x3, float y3) {
					return (x1 - x3) * (y2 - y3) - (x2 - x3) * (y1 - y3);
				};
				const float d1 = side(px, py, ax, ay, bx, by);
				const float d2 = side(px, py, bx, by, cx, cy);
				const float d3 = side(px, py, cx, cy, ax, ay);
				const bool neg = d1 < 0.f || d2 < 0.f || d3 < 0.f;
				const bool pos = d1 > 0.f || d2 > 0.f || d3 > 0.f;
				return !(neg && pos);
			};
			// Sous-menu ouvert : boîte, et « triangle de sécurité » entre la position
			// précédente de la souris et les coins supérieur/inférieur gauche du
			// sous-menu. Tant que la souris reste dans ce triangle (elle se dirige vers
			// le sous-menu), on gèle le changement d'état : le sous-menu reste ouvert.
			bool frozen = false;
			bool inSub = false;
			if (bar.openSubMenu >= 0 && size_t(bar.openSubMenu) < menu.items.size() && !menu.items[size_t(bar.openSubMenu)].children.empty()) {
				const MenuItem &parent = menu.items[size_t(bar.openSubMenu)];
				const float py = m_menuPopup.y + MenuItemY(menu.items, bar.openSubMenu, itemH);
				m_subMenuPopup = SubMenuRect(bar, parent, py);
				inSub = m_subMenuPopup.Contains(m_mouseX, m_mouseY);
				frozen = inTriangle(m_mouseX, m_mouseY, m_menuPrevX, m_menuPrevY, m_subMenuPopup.x, m_subMenuPopup.y,
									m_subMenuPopup.x, m_subMenuPopup.Bottom());
			} else if (bar.openSubMenu < 0) {
				m_subMenuPopup = {};
			}

			const auto applyItem = [&](MenuItem &mi, std::vector<MenuItem> &siblings) {
				if (mi.checkable) {
					if (mi.radioGroup.empty())
						mi.checked = !mi.checked;
					else
						for (MenuItem &o : siblings)
							if (o.radioGroup == mi.radioGroup)
								o.checked = (&o == &mi);
				}
				if (mi.action)
					mi.action();
			};
			const auto closeMenu = [&] {
				bar.openMenu = -1;
				bar.openSubMenu = -1;
				m_openMenuBar = nullptr;
				m_menuHover = m_menuItemHover = -1;
				m_menuHoverTime = m_menuItemTime = 0.f;
				m_subMenuPopup = {};
			};

			if (pressed) {
				if (inSub) { // clic dans le sous-menu ouvert
					MenuItem &pmi = menu.items[size_t(bar.openSubMenu)];
					const int si = MenuItemAt(pmi.children, m_subMenuPopup, m_mouseY, itemH);
					if (si >= 0 && !pmi.children[size_t(si)].separator && pmi.children[size_t(si)].enabled)
						applyItem(pmi.children[size_t(si)], pmi.children);
					closeMenu();
				} else if (hoverItem >= 0) { // clic sur un item du menu parent
					MenuItem &mi = menu.items[size_t(hoverItem)];
					if (!mi.separator && mi.enabled) {
						if (!mi.children.empty())
							bar.openSubMenu = (bar.openSubMenu == hoverItem) ? -1 : hoverItem; // bascule le sous-menu
						else {
							applyItem(mi, menu.items);
							closeMenu();
						}
					}
				} else {
					closeMenu(); // clic hors du menu
				}
			} else if (m_events->KeycodePressed(SDLK_ESCAPE)) {
				if (bar.openSubMenu >= 0) { // Échap ferme d'abord le sous-menu
					bar.openSubMenu = -1;
					m_subMenuPopup = {};
					m_menuItemHover = -1;
					m_menuItemTime = 0.f;
				} else {
					closeMenu();
				}
			} else if (!frozen) {
				// ── Survole : bascule de menu et ouverture de sous-menu, avec un délai
				//    d'intention pour ne pas changer d'état pendant un balayage rapide.
				float tx = bar.content.x;
				const sdl3::CanvasFont bf = FontOf(bar.computed);
				int hoverTitle = -1;
				for (size_t i = 0; i < bar.menus.size(); ++i) {
					const float w = m_canvas->MeasureText(bar.menus[i].title, bar.computed.fontSize, bf) + 20.f;
					if (m_mouseY >= bar.content.y && m_mouseY < bar.content.y + bar.content.h && m_mouseX >= tx && m_mouseX < tx + w) {
						hoverTitle = int(i);
						break;
					}
					tx += w;
				}
				if (hoverTitle >= 0 && hoverTitle != bar.openMenu) {
					m_menuHoverTime = (m_menuHover == hoverTitle) ? m_menuHoverTime + float(dt) : 0.f;
					if (m_menuHoverTime >= m_menuHoverDelay) {
						bar.openMenu = hoverTitle;
						bar.openSubMenu = -1;
						m_subMenuPopup = {};
					}
				} else if (m_menuHover != hoverTitle) {
					m_menuHoverTime = 0.f;
				}
				m_menuHover = hoverTitle;

				// Ouverture du sous-menu au survol d'un item à enfants ; fermeture
				// quand on survole un autre item (hors du sous-menu et du triangle).
				if (hoverItem >= 0 && !menu.items[size_t(hoverItem)].separator && menu.items[size_t(hoverItem)].enabled &&
					!menu.items[size_t(hoverItem)].children.empty()) {
					m_menuItemTime = (m_menuItemHover == hoverItem) ? m_menuItemTime + float(dt) : 0.f;
					if (m_menuItemTime >= m_submenuDelay)
						bar.openSubMenu = hoverItem;
				} else if (bar.openSubMenu >= 0 && hoverItem != bar.openSubMenu && !inSub) {
					bar.openSubMenu = -1;
					m_subMenuPopup = {};
				}
				m_menuItemHover = hoverItem;
			}
		}
	}

	// Appuis rapprochés : double-clic, triple-clic.
	if (!m_blocked && m_events)
		for (const sdl3::MouseButton button : {sdl3::MouseButton::Left, sdl3::MouseButton::Right, sdl3::MouseButton::Middle})
			if ((*m_events)[button].IsJustPressed() && MouseActive()) {
				const bool again = button == m_pressButton && m_time - m_pressTime < 0.4 && std::hypot(m_mouseX - m_pressX, m_mouseY - m_pressY) < 5.f;
				m_clickCount = again ? m_clickCount + 1 : 1;
				m_pressButton = button;
				m_pressTime = m_time;
				m_pressX = m_mouseX;
				m_pressY = m_mouseY;
			}

	// 1. Hit-test avec les bornes de l'image précédente.
	for (Node *n : {m_hovered, m_pressed, m_clicked})
		if (n) {
			n->clicked = false;
			n->state = n->state & ~(State::Hover | State::Active);
		}
	m_clicked = nullptr;
	Node *hit = nullptr;
	if (!m_blocked && !comboOpen && !menuOpen) {
		HitTest(*m_root, m_mouseX, m_mouseY, hit);
		// Clic droit : menu contextuel du widget survolé ou de son plus proche ancêtre.
		if (hit && m_events->MouseButton(3).IsJustPressed())
			for (Node *n = hit; n; n = n->parent)
				if (n->contextMenu && !n->menus.empty()) {
					n->openMenu = 0;
					n->menuX = m_mouseX;
					n->menuY = m_mouseY;
					m_openMenuBar = n;
					break;
				}
		if (hit && pressed && hit->menuOnClick && !hit->disabled && !hit->menus.empty()) { // bouton à menu
			hit->openMenu = 0;
			hit->menuX = hit->bounds.x;
			hit->menuY = hit->bounds.Bottom() + 2.f;
			m_openMenuBar = hit;
		}
		if (hit) {
			hit->state = hit->state | State::Hover;
			m_hovered = hit;
		} else {
			m_hovered = nullptr;
		}
		// Clic : relâchement sur le même widget que l'appui.
		if (pressed) {
			m_pressed = hit;
			m_focus = (hit && IsFocusable(*hit)) ? hit : nullptr; // clic → focus
			// Texte : curseur sous la souris (champs) ou début d'une sélection (libellés).
			if (hit && KindOf(*hit) == WidgetKind::SpinBox) {
				m_numberDragX = m_mouseX;
				m_numberDragValue = hit->value;
				m_numberDragMoved = false;
			}
			const bool field = hit && (KindOf(*hit) == WidgetKind::LineEdit || KindOf(*hit) == WidgetKind::TextArea || KindOf(*hit) == WidgetKind::CodeEditor ||
									   (hit == m_numberEdit));
			const bool label = hit && KindOf(*hit) == WidgetKind::Label && !hit->text.empty();
			if (hit && Scrollable(*hit) && OnScrollbar(*hit, m_mouseX, m_mouseY)) {
				m_selNode = nullptr; // la barre, pas le texte
			} else if (field || label) {
				const bool doubleClick = m_textClickNode == hit && m_time - m_textClickTime < 0.35;
				m_textClickNode = hit;
				m_textClickTime = doubleClick ? -1.0 : m_time;
				TextEdit &ed = hit->textEdit;
				const std::string shown = hit->password ? MaskedText(hit->text) : hit->text;
				size_t at = KindOf(*hit) == WidgetKind::CodeEditor ? CodeHitOf(*hit, m_mouseX, m_mouseY) : TextHit(*hit, shown, m_mouseX, m_mouseY);
				if (hit->password)
					at = TextEdit::ByteOfChar(hit->text, TextEdit::CharCount(shown, at));
				ed.readOnly = label || !hit->editable;
				ed.MousePress(hit->text, at, shift, doubleClick);
				m_selNode = label ? hit : nullptr;
				m_selDragging = true;
			} else {
				m_selNode = nullptr;
			}
			// Début d'un glisser-déposer (source draggable).
			if (hit && hit->dragDrop.draggable && !hit->dragDrop.payload.empty()) {
				m_dragActive = true;
				m_dragMoved = false;
				m_dragSource = hit;
			}
		}
		if (released) {
			if (m_pressed && hit == m_pressed) {
				m_pressed->clicked = true;
				m_clicked = m_pressed;
				// (La croix d'un modal est un vrai bouton : il gère lui-même son clic.)
			}
			// Fin d'un glisser-déposer : dépôt sur la cible survolée (ou l'un de ses ancêtres).
			std::function<void()> deliver;
			if (m_dragActive && m_dragMoved && hit && m_dragSource)
				if (Node *drop = DropTargetOf(hit); drop && drop != m_dragSource) {
					const std::string payload = m_dragSource->dragDrop.payload;
					if (drop->dragDrop.onDropAt)
						deliver = [fn = drop->dragDrop.onDropAt, payload, at = sdl3::FPoint{m_mouseX, m_mouseY}] { fn(payload, at); };
					else
						deliver = [fn = drop->dragDrop.onDrop, payload] { fn(payload); };
				}
			m_dragActive = m_dragMoved = false;
			m_dragSource = nullptr;
			if (deliver) // l'état est déjà rétabli : le rappel peut reconstruire l'arbre
				deliver();
			m_pressed = nullptr;
		}
		if (m_dragActive && std::hypot(m_mouseX - m_pressX, m_mouseY - m_pressY) > 5.f)
			m_dragMoved = true;
		if (m_pressed && down)
			m_pressed->state = m_pressed->state | State::Active;
	} else if (!m_blocked) {
		// Menu déroulant ouvert : le fond n'est pas interactif.
		m_hovered = nullptr;
		m_pressed = nullptr;
	} else {
		m_hovered = nullptr;
		m_pressed = nullptr;
	}

	// 1bis. Transitions de survol (souris entrée/sortie du widget).
	if (m_hovered != m_prevHovered) {
		if (m_prevHovered && m_prevHovered->onMouseLeave)
			m_prevHovered->onMouseLeave();
		if (m_hovered && m_hovered->onMouseEnter)
			m_hovered->onMouseEnter();
		m_prevHovered = m_hovered;
	}

	// 1a. Manette : la croix ou le stick gauche déplace le focus, A valide.
	if (!m_blocked && !m_gamepadBlocked && m_events)
		(void)GamepadNavigate(dt);

	// 1bis. Cycle de focus clavier (Tab / Maj+Tab) puis saisie de texte. Un widget au focus
	// qui écoute les touches (`OnKeyEvent`) reçoit Tab lui-même (complétion de console, éditeur…).
	if (!m_blocked && m_events->KeycodePressed(SDLK_TAB) && !(m_focus && m_focus->onKeyEvent)) {
		std::vector<Node *> order;
		Node *scope = m_focus; // dans une bulle, le cycle y reste
		while (scope && KindOf(*scope) != WidgetKind::Popup)
			scope = scope->parent;
		CollectFocusable(scope ? *scope : *m_root, order);
		if (!order.empty()) {
			auto it = std::find(order.begin(), order.end(), m_focus);
			int idx = it == order.end() ? -1 : int(it - order.begin());
			idx += shift ? -1 : +1;
			const int n = int(order.size());
			if (idx < 0)
				idx = n - 1;
			if (idx >= n)
				idx = 0;
			m_focus = order[size_t(idx)];
		}
	}

	// 1ter. Transitions de focus (gain / perte du focus clavier).
	if (m_focus != m_prevFocus) {
		if (m_prevFocus && m_prevFocus->onLoseFocus)
			m_prevFocus->onLoseFocus();
		if (m_focus && m_focus->onGainFocus)
			m_focus->onGainFocus();
		if (m_focus && m_focus->selectOnFocus && !pressed) // au clic, le curseur va sous la souris
			m_focus->textEdit.SelectAll(m_focus->text);
		m_prevFocus = m_focus;
	}

	// 1quater. Évènements de pointeur (boutons, molette) et gestes multi-doigts,
	//          délivrés au widget survolé (ou appuyé).
	if (!m_blocked && m_events) {
		Node *evt = m_capture ? m_capture : m_hovered ? m_hovered : m_pressed;
		if (evt) {
			const uint16_t mods = m_events->Mods();
			const bool touch = !m_events->TouchFingers().empty() || !m_events->TouchpadFingers().empty();
			const auto emit = [&](PointerEvent pe) {
				pe.position = {m_mouseX, m_mouseY};
				pe.mods = mods;
				pe.touch = touch;
				if (touch) { if (evt->onTouchEvent) evt->onTouchEvent(pe); }
				else if (evt->onMouseEvent) evt->onMouseEvent(pe);
			};
			if (m_mouseX != m_menuPrevX || m_mouseY != m_menuPrevY)
				emit(PointerEvent{PointerEvent::Kind::Move});
			// Boutons : enfoncement (Press) / relâchement sur le widget (Click) + raccourcis.
			const struct {
				sdl3::MouseButton btn;
				std::function<void()> Node::*fn;
			} buttons[] = {
				{sdl3::MouseButton::Left, &Node::onButtonLeft},
				{sdl3::MouseButton::Right, &Node::onButtonRight},
				{sdl3::MouseButton::Middle, &Node::onButtonMiddle},
				{sdl3::MouseButton::X1, &Node::onButtonX1},
				{sdl3::MouseButton::X2, &Node::onButtonX2},
			};
			for (const auto &entry : buttons) {
				const sdl3::Trigger t = (*m_events)[entry.btn];
				if (t.IsJustPressed()) {
					if (evt->capturePointer && !m_capture) {
						m_capture = evt;
						m_captureButton = entry.btn;
					}
					PointerEvent press{PointerEvent::Kind::Press, entry.btn};
					press.clicks = m_clickCount;
					emit(press);
				}
				if (t.IsJustReleased()) {
					if (m_capture && m_captureButton == entry.btn)
						m_capture = nullptr;
					emit(PointerEvent{PointerEvent::Kind::Release, entry.btn});
					// « Clic » : relâché sur le widget — le bouton gauche exige en
					// plus que l'appui ait commencé dessus (`clicked`, cf. plus haut).
					const bool clicked = entry.btn == sdl3::MouseButton::Left ? evt->clicked : true;
					if (clicked) {
						emit(PointerEvent{PointerEvent::Kind::Click, entry.btn});
						if ((evt->*entry.fn))
							(evt->*entry.fn)();
					}
				}
			}
			// Molette horizontale / verticale.
			const float wheelX = m_events->WheelX(), wheelY = m_events->WheelY();
			if (wheelX != 0.f) {
				emit(PointerEvent{PointerEvent::Kind::Wheel, sdl3::MouseButton::Left, {}, wheelX, 0.f, 0.f});
				if (evt->onWheelX)
					evt->onWheelX(wheelX);
			}
			if (wheelY != 0.f) {
				emit(PointerEvent{PointerEvent::Kind::Wheel, sdl3::MouseButton::Left, {}, 0.f, wheelY, 0.f});
				if (evt->onWheelY)
					evt->onWheelY(wheelY);
			}
		}
	}

	// 1quinquies. Gestes multi-doigts (pincement → zoom, rotation, balayage).
	if (!m_blocked && m_events) {
		const sdl3::Gesture &g = m_events->GestureState();
		Node *evt = m_hovered ? m_hovered : m_pressed;
		if (evt) {
			const float cw = m_canvas->Width(), ch = m_canvas->Height();
			const sdl3::FPoint center{g.center.x * cw, g.center.y * ch};
			if (evt->gestureRotate && g.active && g.rotate != 0.f) {
				if (evt->onRotate)
					evt->onRotate(g.rotate);
				if (evt->onGesture)
					evt->onGesture(GestureEvent{GestureEvent::Kind::Rotate, 1.f, g.rotate, 0.f, 0.f, center});
			}
			if (evt->gestureZoom && g.active && g.pinch != 1.f) {
				if (evt->onZoom)
					evt->onZoom(g.pinch);
				if (evt->onGesture)
					evt->onGesture(GestureEvent{GestureEvent::Kind::Pinch, g.pinch, 0.f, 0.f, 0.f, center});
			}
			// Balayage horizontal (précédent/suivant) : geste à deux doigts OU molette X.
			float swipe = 0.f;
			if (g.active && std::fabs(g.dx) > 1e-3f && std::fabs(g.dx) > std::fabs(g.dy))
				swipe = g.dx;
			else if (m_events->WheelX() != 0.f)
				swipe = m_events->WheelX();
			if (evt->gesturePrevNext && swipe != 0.f) {
				const int dir = swipe < 0.f ? +1 : -1; // glisser à gauche → suivant
				if (evt->onSwipe)
					evt->onSwipe(dir);
				if (evt->onGesture)
					evt->onGesture(GestureEvent{GestureEvent::Kind::Swipe, 1.f, 0.f, swipe, 0.f, center});
			}
		}
	}

	// 1sexies. Évènements clavier → widget au focus (sinon survolé).
	if (!m_blocked && m_events) {
		Node *k = m_focus ? m_focus : m_hovered;
		if (k) {
			const uint16_t mods = m_events->Mods();
			if (k->onKeyEvent) {
				for (sdl3::Keycode kc : m_events->PressedKeycodes()) {
					const KeyEvent ke{m_events->KeycodeJustPressed(kc) ? KeyEvent::Kind::Down : KeyEvent::Kind::Repeat, kc,
									  SDL_GetScancodeFromKey(kc, nullptr), mods};
					k->onKeyEvent(ke);
				}
				for (sdl3::Keycode kc : m_events->ReleasedKeycodes()) {
					const KeyEvent ke{KeyEvent::Kind::Up, kc, SDL_GetScancodeFromKey(kc, nullptr), mods};
					k->onKeyEvent(ke);
				}
			}
			if (k->onKeyEnter && (m_events->KeycodeJustPressed(SDLK_RETURN) || m_events->KeycodeJustPressed(SDLK_KP_ENTER)))
				k->onKeyEnter();
		}
	}
	// Glissé : la sélection suit la souris (champ pressé ou libellé sélectionné).
	if (!down)
		m_selDragging = false;
	if (m_selDragging && down) {
		Node *target = m_selNode ? m_selNode : (m_pressed && m_pressed == m_focus ? m_pressed : nullptr);
		if (target) {
			const std::string shown = target->password ? MaskedText(target->text) : target->text;
			size_t at = KindOf(*target) == WidgetKind::CodeEditor ? CodeHitOf(*target, m_mouseX, m_mouseY) : TextHit(*target, shown, m_mouseX, m_mouseY);
			if (target->password)
				at = TextEdit::ByteOfChar(target->text, TextEdit::CharCount(shown, at));
			target->textEdit.MouseDrag(at);
		}
	}
	if (m_numberEdit && m_focus != m_numberEdit)
		EndNumberEdit(true); // clic ailleurs : la saisie est validée
	if (!m_blocked && m_focus && m_focus == m_numberEdit) {
		Node &f = *m_focus;
		TextEdit &ed = f.textEdit;
		ed.multiline = ed.code = ed.readOnly = ed.secret = false;
		const auto measure = [&](std::string_view s) { return m_canvas->MeasureText(s, f.textView.size, f.textView.font); };
		const TextEditResult res = ed.HandleKeys(f.text, *m_events, dt, measure, 1);
		if (res.submitted || res.cancelled)
			EndNumberEdit(res.submitted);
	} else if (!m_blocked && m_focus) {
		Node &f = *m_focus;
		if (KindOf(f) == WidgetKind::LineEdit || KindOf(f) == WidgetKind::TextArea || KindOf(f) == WidgetKind::CodeEditor) {
			TextEdit &ed = f.textEdit;
			ed.multiline = KindOf(f) != WidgetKind::LineEdit;
			ed.code = KindOf(f) == WidgetKind::CodeEditor;
			ed.readOnly = !f.editable;
			ed.secret = f.password;
			const Node::TextView &v = f.textView;
			const auto measure = [&](std::string_view s) { return m_canvas->MeasureText(s, v.size, v.font); };
			const int pageLines = std::max(1, int(f.content.h / std::max(1.f, v.lineHeight)));
			const TextEditResult res = ed.HandleKeys(f.text, *m_events, dt, measure, pageLines);
			if (res.changed && f.textRef)
				*f.textRef = f.text; // la variable liée est à jour dans les rappels ci-dessous
			if (res.changed && f.onEdited)
				f.onEdited();
			if (res.submitted && KindOf(f) == WidgetKind::LineEdit && f.onSubmit)
				f.onSubmit();
			if (res.cancelled) {
				m_focus = nullptr;
				if (f.onCancel)
					f.onCancel();
			}
		}
	} else if (!m_blocked && m_selNode && m_events->Ctrl()) {
		// Libellé sélectionné : Ctrl+C copie, Ctrl+A sélectionne tout.
		if (m_events->KeycodePressed(SDLK_C) || m_events->KeycodePressed(SDLK_INSERT))
			(void)m_selNode->textEdit.Copy(m_selNode->text);
		else if (m_events->KeycodePressed(SDLK_A))
			m_selNode->textEdit.SelectAll(m_selNode->text);
	}

	// 2. Entrée des widgets (curseur, cases, défilement) — utilise les bornes de
	//    l'image précédente, avant la mise en page qui applique le défilement.
	if (!m_blocked)
		HandleWidgetInput(*m_root, hit, m_pressed);

	// 2bis. États des widgets (pseudo-classes CSS) : Checked, Disabled, Focus, Open.
	//       Le même parcours relève ce qui influence la mise en page : un widget inerte ne
	//       coûte que cette comparaison.
	m_renderStats = {};
	uint64_t layoutKey = m_canvas->MetricsVersion();
	(void)Refresh(*m_root, layoutKey);

	// 3. Résolution des styles des seuls widgets modifiés.
	UpdateStyles(*m_root, nullptr, m_styleDirty);
	m_styleDirty = false;

	// 3a. Curseur de la souris — après les styles : il peut venir du CSS
	//     (`button:hover { cursor: pointer }`).
	UpdateCursor(down);

	// 4. Mise en page, seulement si une boîte peut changer. Une image de plus ensuite : les
	//    barres de défilement dépendent de la taille du contenu mesurée à l'image précédente.
	const bool moved = m_layoutDirty || layoutKey != m_layoutKey || viewport != m_viewport;
	m_layoutKey = layoutKey;
	if (moved || m_layoutSettling) {
		m_layoutDirty = false;
		m_layoutSettling = moved;
		m_renderStats.laidOut = true;
		LayoutNode(*m_root, viewport, LayoutContext{viewport.w, viewport.h, m_rootFontSize});
		// 4bis. Redimensionnement : notifie les widgets dont la taille a changé.
		for (size_t i = 0; i < m_watched.size() && !m_indexStale; ++i) {
			Node &n = *m_watched[i];
			const bool resized = n.hasPrevBounds && (n.bounds.w != n.prevBounds.w || n.bounds.h != n.prevBounds.h);
			n.prevBounds = n.bounds;
			n.hasPrevBounds = true;
			if (resized && n.onResize)
				n.onResize();
		}
	}

	// 5. Rendu, rogné à la zone de l'interface.
	m_viewport = viewport;
	m_renderClip = viewport;
	// Un modal / menu ouvert gèle aussi le contexte immédiat lié (`SetImmediateContext`) :
	// les feuilles `Custom(immediate)` ne répondent plus pendant ce rendu. L'état
	// préexistant est restauré ensuite (la barre de titre, dessinée hors de Present,
	// n'est pas affectée).
	const bool imBlocked = m_immediate ? m_immediate->Blocked() : false;
	if (m_immediate && IsBlocking())
		m_immediate->SetBlocked(true);
	m_canvas->PushClip(viewport);
	RenderNode(*m_root);
	m_canvas->PopClip();
	if (m_immediate)
		m_immediate->SetBlocked(imBlocked);

	// 5bis. Menu déroulant du ComboBox ouvert (au premier plan).
	if (m_openCombo)
		RenderComboPopup(*m_openCombo, m_mouseX, m_mouseY);

	// 5bis2. Menu déroulant d'une MenuBar ouverte (au premier plan).
	if (m_openMenuBar)
		RenderMenuPopup(*m_openMenuBar, m_mouseX, m_mouseY);

	// 5ter. Tooltip du widget survolé (au premier plan, à la position de la souris).
	if (m_claimsKeyboard && m_immediate && Typing())
		m_immediate->ClaimKeyboard();
	if (!m_blocked && m_hovered && m_hovered->tooltip && !(m_hovered->tooltipRef && m_hovered->tooltipRef->empty())) {
		const sdl3::FRect savedClip = m_renderClip;
		m_renderClip = sdl3::FRect{0, 0, m_canvas->Width(), m_canvas->Height()};
		RenderTooltip(*m_hovered->tooltip, m_mouseX, m_mouseY);
		m_renderClip = savedClip;
	}

	RenderDrag();

	// 5quater. Toasts (notifications non-modales) au tout premier plan.
	RenderToasts();

	// 6. Repousse vers l'application les valeurs que les widgets ont changées pendant l'image.
	//    Une variable écrite entre-temps par un rappel (« valeur par défaut », « effacer »…)
	//    garde ce qu'il y a mis : le widget la relira au début de l'image suivante.
	const auto push = [](auto *variable, const auto &before, const auto &now) {
		if (variable && *variable == before && !(now == before))
			*variable = now;
	};
	if (!m_indexStale)
		for (const Bound &bound : m_bound) {
			const Node &n = *bound.node;
			push(n.valueRef, bound.value, n.value);
			push(n.checkedRef, bound.checked, n.checked);
			push(n.indexRef, bound.index, n.selectedIndex);
			push(n.textRef, bound.text, n.text);
		}
	for (size_t i = 0; i < m_bound.size() && !m_indexStale; ++i) { // un accesseur peut remplacer l'arbre
		const Bound &bound = m_bound[i];
		if (const auto set = bound.node->valueSet; set && bound.node->value != bound.value)
			set(bound.node->value);
		else if (const auto check = bound.node->checkedSet; check && bound.node->checked != bound.checked)
			check(bound.node->checked);
		else if (const auto pick = bound.node->indexSet; pick && bound.node->selectedIndex != bound.index)
			pick(bound.node->selectedIndex);
	}

	// Position de la souris de l'image précédente (triangle de sécurité des menus).
	m_menuPrevX = m_mouseX;
	m_menuPrevY = m_mouseY;
}

void Ui::RenderDrag() {
	if (!m_dragActive || !m_dragMoved || !m_dragSource)
		return;
	if (Node *drop = m_hovered ? DropTargetOf(m_hovered) : nullptr; drop && drop != m_dragSource)
		m_canvas->StrokeRoundRect(drop->bounds, 4.f, m_theme.accent, 2.f);
	const std::string &label = m_dragSource->dragDrop.label.empty() ? m_dragSource->text : m_dragSource->dragDrop.label;
	if (label.empty())
		return;
	const float size = 13.f, w = m_canvas->MeasureText(label, size) + 20.f;
	const sdl3::FRect pill{std::min(m_mouseX + 14.f, m_canvas->Width() - w - 2.f), m_mouseY + 10.f, w, 24.f};
	m_canvas->FillRoundRect(pill, 6.f, sdl3::WithAlpha(m_theme.title, 240));
	m_canvas->StrokeRoundRect(pill, 6.f, m_theme.accent);
	m_canvas->TextCentered(pill, label, m_theme.text, size);
}

void Ui::Notify(std::string text, Color color, float seconds) {
	Toast t;
	t.text = std::move(text);
	t.color = color;
	t.duration = std::max(0.1f, seconds);
	t.remaining = t.duration;
	m_toasts.push_back(std::move(t));
	if (m_toasts.size() > 5) // borne : on ne garde que les plus récentes
		m_toasts.erase(m_toasts.begin(), m_toasts.end() - 5);
}

void Ui::TickToasts(float dt) {
	if (m_toasts.empty())
		return;
	for (Toast &t : m_toasts)
		t.remaining -= dt;
	std::erase_if(m_toasts, [](const Toast &t) { return t.remaining <= 0.f; });
}

void Ui::RenderToasts() {
	if (m_toasts.empty())
		return;
	const float padH = 14.f, padV = 9.f;
	const float gap = 8.f;
	const float fontSize = 14.f;
	const sdl3::CanvasFont font = sdl3::CanvasFont::Regular;
	const float lh = m_canvas->LineHeight(fontSize, font);
	const auto a8 = [](float a) { return uint8_t(std::clamp(int(a * 255.f), 0, 255)); };
	// Empilement depuis le bas, la plus récente en bas.
	float y = m_viewport.Bottom() - 16.f;
	for (auto it = m_toasts.rbegin(); it != m_toasts.rend(); ++it) {
		const Toast &t = *it;
		const float elapsed = t.duration - t.remaining;
		const float alpha = std::min(std::clamp(elapsed / 0.2f, 0.f, 1.f), std::clamp(t.remaining / 0.4f, 0.f, 1.f));
		const Color accent = t.color.a ? t.color : m_theme.accent;
		const float w = m_canvas->MeasureText(t.text, fontSize, font) + 2.f * padH + 8.f;
		const float h = lh + 2.f * padV;
		const float slide = (1.f - std::clamp(elapsed / 0.2f, 0.f, 1.f)) * 16.f; // glissé d'entrée
		const sdl3::FRect box{m_viewport.x + (m_viewport.w - w) * 0.5f, y - h + slide, w, h};
		if (alpha <= 0.f) {
			y -= h + gap;
			continue;
		}
		m_canvas->FillRoundRect(box, 8.f, sdl3::WithAlpha(m_theme.panel, a8(alpha)));
		m_canvas->StrokeRoundRect(box, 8.f, sdl3::WithAlpha(accent, a8(alpha)), 1.f);
		m_canvas->FillRect({box.x, box.y + 6.f, 3.f, box.h - 12.f}, sdl3::WithAlpha(accent, a8(alpha)));
		m_canvas->Text(box.x + padH + 4.f, box.y + (box.h - lh) * 0.5f, t.text, sdl3::WithAlpha(m_theme.text, a8(alpha)), fontSize, font);
		y -= h + gap;
	}
}

sdl3::FRect Ui::ComboPopupRect(const Node &combo) const {
	const ComputedStyle &c = combo.computed;
	const sdl3::CanvasFont font = FontOf(c);
	const sdl3::FRect &b = combo.bounds;
	// Élargie à la plus longue option, sans sortir de la fenêtre.
	float w = b.w;
	for (const std::string &o : combo.options)
		w = std::max(w, m_canvas->MeasureText(o, c.fontSize, font) + 24.f);
	w = std::min(w, m_canvas->Width());
	const float below = m_canvas->Height() - b.Bottom() - 4.f, above = b.y - 4.f;
	const float wanted = std::min(float(combo.options.size()) * 26.f, 286.f);
	const bool up = wanted > below && above > below;
	const float h = std::min(wanted, std::max(26.f, up ? above : below));
	return {std::clamp(b.x, 0.f, m_canvas->Width() - w), up ? b.y - 2.f - h : b.Bottom() + 2.f, w, h};
}

void Ui::RenderComboPopup(Node &combo, float mouseX, float mouseY) {
	const float itemH = 26.f;
	const ComputedStyle &c = combo.computed;
	const sdl3::CanvasFont font = FontOf(c);
	m_comboPopup = ComboPopupRect(combo);
	const sdl3::FRect &popup = m_comboPopup;
	m_canvas->FillRoundRect(popup, 6.f, sdl3::WithAlpha(m_theme.panel, 250));
	m_canvas->StrokeRoundRect(popup, 6.f, m_theme.panelBorder);
	m_canvas->PushClip(popup); // le texte des options ne sort jamais du menu
	const float x0 = popup.x + 10.f;
	const float textW = std::max(0.f, popup.w - 20.f);
	float y = popup.y - combo.scroll.y;
	for (size_t i = 0; i < combo.options.size(); ++i) {
		const sdl3::FRect row{popup.x, y, popup.w, itemH};
		const bool selected = int(i) == combo.selectedIndex;
		const bool hovered = row.Contains(mouseX, mouseY);
		if (selected || hovered)
			m_canvas->FillRect(row.Inset(2), sdl3::Rgba(48, 58, 86, selected ? 220 : 120));
		m_canvas->Text(x0, y + (itemH - m_canvas->LineHeight(c.fontSize, font)) * 0.5f, m_canvas->Ellipsize(combo.options[i], textW, c.fontSize, font),
					   c.color, c.fontSize, font);
		y += itemH;
	}
	if (const float total = float(combo.options.size()) * itemH; total > popup.h + 1.f) // repère de défilement
		m_canvas->FillRoundRect({popup.Right() - 5.f, popup.y + popup.h * combo.scroll.y / total + 2.f, 3.f, popup.h * popup.h / total - 4.f}, 1.5f, sdl3::WithAlpha(m_theme.text, 90));
	m_canvas->PopClip();
}

sdl3::FRect Ui::MenuPopupRect(const Node &owner) {
	const float itemH = 26.f;
	const ComputedStyle &c = owner.computed;
	const Menu &menu = owner.menus[size_t(owner.openMenu)];
	const sdl3::CanvasFont mf = FontOf(c);
	float maxW = 120.f;
	for (const MenuItem &mi : menu.items)
		if (!mi.separator) {
			float w = m_canvas->MeasureText(mi.label, c.fontSize, mf) + (mi.checkable ? 42.f : 24.f);
			if (!mi.shortcut.empty())
				w += m_canvas->MeasureText(mi.shortcut, c.fontSize, mf) + 24.f;
			maxW = std::max(maxW, w);
		}
	float totalH = 0.f;
	for (const MenuItem &mi : menu.items)
		totalH += mi.separator ? 8.f : itemH;
	if (owner.contextMenu) {
		// Menu contextuel : au point du clic droit, gardé dans la fenêtre.
		const float x = std::clamp(owner.menuX, 0.f, std::max(0.f, m_canvas->Width() - maxW));
		const float y = owner.menuY + totalH > m_canvas->Height() ? std::max(0.f, owner.menuY - totalH) : owner.menuY;
		return {x, y, maxW, totalH};
	}
	float titleX = owner.content.x; // barre de menus : sous le titre du menu ouvert
	for (int i = 0; i < owner.openMenu; ++i)
		titleX += m_canvas->MeasureText(owner.menus[size_t(i)].title, c.fontSize, mf) + 20.f;
	return {titleX, owner.content.Bottom(), maxW, totalH};
}

int Ui::MenuItemAt(const std::vector<MenuItem> &items, const sdl3::FRect &popup, float my, float itemH) {
	float y = popup.y;
	for (size_t i = 0; i < items.size(); ++i) {
		const float h = items[i].separator ? 8.f : itemH;
		if (my >= y && my < y + h)
			return int(i);
		y += h;
	}
	return -1;
}

float Ui::MenuItemY(const std::vector<MenuItem> &items, int index, float itemH) {
	if (index < 0 || size_t(index) >= items.size())
		return 0.f;
	float y = 0.f;
	for (int i = 0; i < index; ++i)
		y += items[size_t(i)].separator ? 8.f : itemH;
	return y;
}

sdl3::FRect Ui::SubMenuRect(const Node &owner, const MenuItem &item, float itemY) {
	const float itemH = 26.f;
	const sdl3::CanvasFont mf = FontOf(owner.computed);
	const float fs = owner.computed.fontSize;
	float w = 40.f;
	for (const MenuItem &c : item.children) {
		if (c.separator)
			continue;
		float cw = m_canvas->MeasureText(c.label, fs, mf) + (c.checkable ? 42.f : 24.f);
		if (!c.shortcut.empty())
			cw += m_canvas->MeasureText(c.shortcut, fs, mf) + 24.f;
		w = std::max(w, cw);
	}
	float h = 0.f;
	for (const MenuItem &c : item.children)
		h += c.separator ? 8.f : itemH;
	sdl3::FRect r{m_menuPopup.Right() - 4.f, itemY, w, h};
	if (r.Right() > m_canvas->Width()) // déborde : bascule à gauche du menu parent
		r.x = m_menuPopup.x - r.w + 4.f;
	r.y = std::clamp(r.y, 0.f, std::max(0.f, m_canvas->Height() - r.h));
	return r;
}

void Ui::RenderMenuPopup(Node &bar, float mouseX, float mouseY) {
	if (bar.openMenu < 0 || size_t(bar.openMenu) >= bar.menus.size())
		return;
	const float itemH = 26.f;
	const ComputedStyle &c = bar.computed;
	const Menu &menu = bar.menus[size_t(bar.openMenu)];
	const sdl3::CanvasFont mf = FontOf(c);
	// Recalcule la boîte du menu (premier affichage, bornes à jour).
	m_menuPopup = MenuPopupRect(bar);
	const sdl3::FRect &popup = m_menuPopup;
	m_canvas->FillRoundRect(popup, 6.f, sdl3::WithAlpha(m_theme.panel, 250));
	m_canvas->StrokeRoundRect(popup, 6.f, m_theme.panelBorder);
	m_canvas->PushClip(popup); // aucun libellé ne déborde du menu
	float y = popup.y;
	for (size_t i = 0; i < menu.items.size(); ++i) {
		const MenuItem &mi = menu.items[i];
		if (mi.separator) {
			m_canvas->Line(popup.x + 8.f, y + 4.f, popup.Right() - 8.f, y + 4.f, m_theme.panelBorder, 1.f);
			y += 8.f;
			continue;
		}
		const sdl3::FRect row{popup.x, y, popup.w, itemH};
		const bool hovered = row.Contains(mouseX, mouseY) && mi.enabled;
		if (hovered)
			m_canvas->FillRect(row.Inset(2), sdl3::WithAlpha(m_theme.widgetHover, 120));
		const sdl3::Color color = mi.enabled ? c.color : sdl3::WithAlpha(m_theme.textDim, 150);
		if (mi.checkable)
			m_canvas->Text(popup.x + 10.f, y + (itemH - m_canvas->LineHeight(c.fontSize, mf)) * 0.5f,
						   mi.checked ? "\xE2\x9C\x93" : "  ", color, c.fontSize, mf);
		m_canvas->Text(popup.x + (mi.checkable ? 28.f : 10.f), y + (itemH - m_canvas->LineHeight(c.fontSize, mf)) * 0.5f,
					   mi.label, color, c.fontSize, mf);
		if (!mi.children.empty()) // chevron signalant un sous-menu
			m_canvas->Text(popup.Right() - 14.f, y + (itemH - m_canvas->LineHeight(c.fontSize, mf)) * 0.5f, "\xE2\x80\xBA", color, c.fontSize, mf);
		else if (!mi.shortcut.empty())
			m_canvas->Text(popup.Right() - 10.f - m_canvas->MeasureText(mi.shortcut, c.fontSize, mf),
						   y + (itemH - m_canvas->LineHeight(c.fontSize, mf)) * 0.5f, mi.shortcut, color, c.fontSize, mf);
		y += itemH;
	}
	m_canvas->PopClip();

	// Sous-menu ouvert : panneau à droite de l'item parent.
	if (bar.openSubMenu >= 0 && size_t(bar.openSubMenu) < menu.items.size() && !menu.items[size_t(bar.openSubMenu)].children.empty()) {
		const MenuItem &parent = menu.items[size_t(bar.openSubMenu)];
		const float py = popup.y + MenuItemY(menu.items, bar.openSubMenu, itemH);
		m_subMenuPopup = SubMenuRect(bar, parent, py);
		const sdl3::FRect &sub = m_subMenuPopup;
		m_canvas->FillRoundRect(sub, 6.f, sdl3::WithAlpha(m_theme.panel, 250));
		m_canvas->StrokeRoundRect(sub, 6.f, m_theme.panelBorder);
		m_canvas->PushClip(sub);
		float sy = sub.y;
		for (const MenuItem &ci : parent.children) {
			if (ci.separator) {
				m_canvas->Line(sub.x + 8.f, sy + 4.f, sub.Right() - 8.f, sy + 4.f, m_theme.panelBorder, 1.f);
				sy += 8.f;
				continue;
			}
			const sdl3::FRect row{sub.x, sy, sub.w, itemH};
			const bool hovered = row.Contains(mouseX, mouseY) && ci.enabled;
			if (hovered)
				m_canvas->FillRect(row.Inset(2), sdl3::WithAlpha(m_theme.widgetHover, 120));
			const sdl3::Color color = ci.enabled ? c.color : sdl3::WithAlpha(m_theme.textDim, 150);
			if (ci.checkable)
				m_canvas->Text(sub.x + 10.f, sy + (itemH - m_canvas->LineHeight(c.fontSize, mf)) * 0.5f,
							   ci.checked ? "\xE2\x9C\x93" : "  ", color, c.fontSize, mf);
			m_canvas->Text(sub.x + (ci.checkable ? 28.f : 10.f), sy + (itemH - m_canvas->LineHeight(c.fontSize, mf)) * 0.5f,
						   ci.label, color, c.fontSize, mf);
			if (!ci.shortcut.empty())
				m_canvas->Text(sub.Right() - 10.f - m_canvas->MeasureText(ci.shortcut, c.fontSize, mf),
							   sy + (itemH - m_canvas->LineHeight(c.fontSize, mf)) * 0.5f, ci.shortcut, color, c.fontSize, mf);
			sy += itemH;
		}
		m_canvas->PopClip();
	}
}

void Ui::RenderTooltip(Node &tip, float mouseX, float mouseY) {
	const std::function<void(Node &, const Node *)> style = [&](Node &n, const Node *parent) {
		ResolveStyle(n, parent, parent ? &parent->computed : nullptr, parent == nullptr);
		for (NodePtr &child : n.children)
			style(*child, &n);
	};
	style(tip, nullptr);
	const sdl3::CanvasFont font = FontOf(tip.computed);
	const LengthBasis b{0.f, tip.computed.fontSize, m_rootFontSize, m_canvas->Width(), m_canvas->Height(), 1.f};

	// Taille naturelle du CONTENU (texte multi-lignes, sinon hauteur intrinsèque
	// du sous-arbre et largeur explicite).
	float w = 0.f, h = IntrinsicHeight(*m_canvas, tip, b);
	if (tip.type == wt::label || tip.type == wt::text) {
		float maxW = 0.f;
		size_t start = 0;
		while (true) {
			const size_t nl = tip.text.find('\n', start);
			const std::string_view line =
				std::string_view(tip.text).substr(start, nl == std::string::npos ? std::string::npos : nl - start);
			maxW = std::max(maxW, m_canvas->MeasureText(line, tip.computed.fontSize, font));
			if (nl == std::string::npos)
				break;
			start = nl + 1;
		}
		w = maxW;
	} else if (tip.type == wt::button) {
		w = m_canvas->MeasureText(tip.text, tip.computed.fontSize, font) + tip.computed.paddingLeft + tip.computed.paddingRight;
	} else if (!tip.computed.width.IsAuto() && !tip.computed.width.IsFr() && !tip.computed.width.IsContent()) {
		w = tip.computed.width.Resolve(b);
	}

	// Panneau (fond + bordure), décalé de la souris, borné à la fenêtre.
	const float pad = 8.f;
	sdl3::FRect panel{mouseX + 12.f, mouseY + 16.f, w + 2.f * pad, h + 2.f * pad};
	if (panel.Right() > m_canvas->Width())
		panel.x = mouseX - 12.f - panel.w;
	if (panel.Bottom() > m_canvas->Height())
		panel.y = mouseY - 16.f - panel.h;
	panel.x = std::max(0.f, panel.x);
	panel.y = std::max(0.f, panel.y);

	m_canvas->FillRoundRect(panel, 6.f, sdl3::WithAlpha(m_theme.background, 245));
	m_canvas->StrokeRoundRect(panel, 6.f, m_theme.panelBorder);

	// Injecte le padding interne, puis met en page le sous-arbre (une feuille
	// comme un Label, ou n'importe quel conteneur passé via `.Tooltip(...)`).
	tip.computed.paddingTop = tip.computed.paddingRight = tip.computed.paddingBottom = tip.computed.paddingLeft = pad;
	LayoutContext ctx{m_canvas->Width(), m_canvas->Height(), m_rootFontSize};
	LayoutNode(tip, panel, ctx);
	RenderNode(tip);
}

// ============================================================================
// Inspection
// ============================================================================

std::vector<std::string> Ui::Notifications() const {
	std::vector<std::string> out;
	for (const Toast &t : m_toasts)
		out.push_back(t.text);
	return out;
}

std::vector<WidgetPart> Ui::Parts(Node &n, size_t first, size_t limit) {
	std::vector<WidgetPart> out;
	const WidgetKind kind = KindOf(n);
	const auto overlaps = [](const sdl3::FRect &r, const sdl3::FRect &zone) { return RectsIntersect(r, zone); };
	const auto range = [&](size_t count) {
		const size_t from = std::min(first, count);
		return std::pair(from, from + std::min(limit, count - from));
	};
	switch (kind) {
	case WidgetKind::TabBar:
	case WidgetKind::TabWidget: {
		const TabStrip strip = TabStripOf(*m_canvas, n, TabStripRect(n, kind == WidgetKind::TabWidget));
		for (size_t i = 0; i < strip.tabs.size(); ++i) {
			WidgetPart &p = out.emplace_back();
			p.kind = WidgetPart::Kind::Tab;
			p.index = int(i);
			p.text = n.tabs[i];
			p.bounds = strip.tabs[i];
			p.shown = overlaps(p.bounds, strip.area);
			p.selected = int(i) == n.selectedIndex;
		}
		break;
	}
	case WidgetKind::MenuBar: {
		float x = n.content.x;
		for (size_t i = 0; i < n.menus.size(); ++i) {
			const float w = m_canvas->MeasureText(n.menus[i].title, n.computed.fontSize, FontOf(n.computed)) + 20.f;
			WidgetPart &p = out.emplace_back();
			p.kind = WidgetPart::Kind::Title;
			p.index = int(i);
			p.text = n.menus[i].title;
			p.bounds = {x, n.content.y, w, n.content.h};
			p.expandable = true;
			p.expanded = int(i) == n.openMenu;
			x += w;
		}
		break;
	}
	case WidgetKind::ListView: {
		const float rowH = RowHeight(n);
		const sdl3::FRect view = ViewportOf(n);
		const auto [from, to] = range(n.modelView.model.rowCount ? n.modelView.model.rowCount() : 0);
		for (size_t i = from; i < to; ++i) {
			WidgetPart &p = out.emplace_back();
			p.index = int(i);
			p.text = n.modelView.model.text(i, 0);
			p.bounds = {view.x, view.y + float(i) * rowH - n.scroll.y, view.w, rowH};
			p.shown = overlaps(p.bounds, view);
			p.selected = int(i) == n.selectedIndex || n.modelView.selectedRows.contains(int(i));
		}
		break;
	}
	case WidgetKind::TreeView: {
		std::vector<FlatRow> rows;
		Flatten(n.modelView.tree, n.modelView.expanded, rows);
		const float rowH = RowHeight(n);
		const sdl3::FRect view = ViewportOf(n);
		const auto [from, to] = range(rows.size());
		for (size_t i = from; i < to; ++i) {
			const TreeItem &item = *rows[i].item;
			WidgetPart &p = out.emplace_back();
			p.index = int(i);
			p.depth = rows[i].depth;
			p.id = item.id;
			p.text = item.label;
			p.bounds = {view.x, view.y + float(i) * rowH - n.scroll.y, view.w, rowH};
			p.shown = overlaps(p.bounds, view);
			p.selected = item.id == n.modelView.selectedId;
			p.expandable = item.isDir;
			p.expanded = item.isDir && n.modelView.expanded.contains(item.id);
		}
		break;
	}
	case WidgetKind::TableView: {
		ModelView &mv = n.modelView;
		const float rowH = RowHeight(n);
		const sdl3::FRect view = ViewportOf(n);
		const size_t cols = std::max<size_t>(1, mv.model.columnCount ? mv.model.columnCount() : 1);
		const std::vector<float> widths = ColumnPixels(mv, cols, view.w);
		float x = view.x;
		for (size_t j = 0; j < cols; ++j) {
			WidgetPart &p = out.emplace_back();
			p.kind = WidgetPart::Kind::Header;
			p.index = int(j);
			p.text = j < mv.headers.size() ? mv.headers[j] : std::string();
			p.bounds = {x, view.y, widths[j], rowH};
			p.shown = overlaps(p.bounds, view);
			p.selected = int(j) == mv.sortColumn;
			x += widths[j];
		}
		if (!mv.model.rowCount)
			break;
		const std::vector<size_t> &order = TableOrder(mv);
		const sdl3::FRect body{view.x, view.y + rowH, view.w, std::max(0.f, view.h - rowH)};
		const auto [from, to] = range(order.size());
		for (size_t i = from; i < to; ++i) {
			WidgetPart &p = out.emplace_back();
			p.index = int(i);
			for (size_t j = 0; j < cols; ++j)
				p.text += (j ? " | " : "") + mv.model.text(order[i], j);
			p.bounds = {body.x, body.y + float(i) * rowH - n.scroll.y, body.w, rowH};
			p.shown = overlaps(p.bounds, body);
			p.selected = int(order[i]) == n.selectedIndex || mv.selectedRows.contains(int(order[i]));
		}
		break;
	}
	case WidgetKind::SubWindow: {
		const float side = n.computed.fontSize + 12.f;
		WidgetPart &p = out.emplace_back();
		p.kind = WidgetPart::Kind::Close;
		p.bounds = {n.bounds.Right() - side, n.bounds.y, side, side};
		break;
	}
	default: break;
	}
	return out;
}

std::vector<WidgetPart> Ui::PopupParts() {
	constexpr float itemH = 26.f;
	std::vector<WidgetPart> out;
	if (m_openCombo) {
		const sdl3::FRect popup = ComboPopupRect(*m_openCombo);
		for (size_t i = 0; i < m_openCombo->options.size(); ++i) {
			WidgetPart &p = out.emplace_back();
			p.kind = WidgetPart::Kind::Option;
			p.index = int(i);
			p.text = m_openCombo->options[i];
			p.bounds = {popup.x, popup.y - m_openCombo->scroll.y + float(i) * itemH, popup.w, itemH};
			p.shown = RectsIntersect(p.bounds, popup);
			p.selected = int(i) == m_openCombo->selectedIndex;
		}
		return out;
	}
	if (!m_openMenuBar || m_openMenuBar->openMenu < 0 || size_t(m_openMenuBar->openMenu) >= m_openMenuBar->menus.size())
		return out;
	Node &owner = *m_openMenuBar;
	const std::vector<MenuItem> &items = owner.menus[size_t(owner.openMenu)].items;
	const auto append = [&](const std::vector<MenuItem> &list, const sdl3::FRect &box, int parent) {
		for (size_t i = 0; i < list.size(); ++i) {
			const MenuItem &item = list[i];
			if (item.separator)
				continue;
			WidgetPart &p = out.emplace_back();
			p.kind = WidgetPart::Kind::Item;
			p.index = int(i);
			p.parent = parent;
			p.text = item.label;
			p.shortcut = item.shortcut;
			p.bounds = {box.x, box.y + MenuItemY(list, int(i), itemH), box.w, itemH};
			p.enabled = item.enabled;
			p.checkable = item.checkable;
			p.checked = item.checked;
			p.expandable = !item.children.empty();
			p.expanded = parent < 0 && int(i) == owner.openSubMenu;
		}
	};
	m_menuPopup = MenuPopupRect(owner);
	append(items, m_menuPopup, -1);
	if (const int sub = owner.openSubMenu; sub >= 0 && size_t(sub) < items.size() && !items[size_t(sub)].children.empty())
		append(items[size_t(sub)].children, SubMenuRect(owner, items[size_t(sub)], m_menuPopup.y + MenuItemY(items, sub, itemH)), sub);
	return out;
}

sdl3::FRect Ui::VisibleBounds(const Node &node) const {
	if (!node.IsVisible())
		return {};
	sdl3::FRect r = node.bounds;
	const Node *child = &node;
	for (const Node *p = node.parent; p; child = p, p = p->parent) {
		if (!p->IsVisible() || (p->type == wt::expander && !p->open))
			return {};
		if (p->type == wt::tabwidget && (p->selectedIndex < 0 || size_t(p->selectedIndex) >= p->children.size() || p->children[size_t(p->selectedIndex)].get() != child))
			return {};
		if (child->floating.active) // dessinée par-dessus le reste, bornée par la seule fenêtre
			r = IntersectRect(r, m_viewport);
		else
			r = IntersectRect(r, Scrollable(*p) ? ViewportOf(*p) : p->bounds);
	}
	return IntersectRect(r, m_viewport);
}

Node *Ui::NodeAt(float x, float y, bool inactive) {
	Node *hit = nullptr;
	if (m_root)
		HitTest(*m_root, x, y, hit, inactive);
	return hit;
}

bool Ui::Reveal(Node &node, const WidgetPart *part) {
	bool moved = false;
	sdl3::FRect target = part ? part->bounds : node.bounds;
	// Déplacement qui amène [low, high] dans [start, end] ; le début l'emporte s'il n'y tient pas.
	const auto shift = [](float low, float high, float start, float end) { return low < start || high - low > end - start ? low - start : high > end ? high - end : 0.f; };
	const auto scrollTo = [&](float &at, float by, float limit) {
		const float before = at;
		at = std::clamp(at + by, 0.f, limit);
		moved = moved || at != before;
		return at - before;
	};
	if (part && part->kind == WidgetPart::Kind::Option) {
		const sdl3::FRect popup = ComboPopupRect(node);
		scrollTo(node.scroll.y, shift(target.y, target.Bottom(), popup.y, popup.Bottom()), std::max(0.f, float(node.options.size()) * 26.f - popup.h));
		return moved;
	}
	if (part && (part->kind == WidgetPart::Kind::Item || part->kind == WidgetPart::Kind::Close))
		return false; // toujours entiers à l'écran
	if (part && part->kind == WidgetPart::Kind::Tab) {
		const TabStrip strip = TabStripOf(*m_canvas, node, TabStripRect(node, node.type == wt::tabwidget));
		if (strip.overflow)
			target.x -= scrollTo(node.scroll.x, shift(target.x, target.Right(), strip.area.x, strip.area.Right()), strip.MaxScroll());
	}
	for (Node *p = part && part->kind == WidgetPart::Kind::Row ? &node : node.parent; p; p = p->parent) {
		if (!Scrollable(*p))
			continue;
		const sdl3::FRect view = ViewportOf(*p);
		const float header = ScrollHeader(*p);
		target.y -= scrollTo(p->scroll.y, shift(target.y, target.Bottom(), view.y + header, view.Bottom()), MaxScroll(*p, true));
		if (p != &node) // une ligne occupe toute la largeur
			target.x -= scrollTo(p->scroll.x, shift(target.x, target.Right(), view.x, view.Right()), MaxScroll(*p, false));
	}
	return moved;
}

} // namespace ui
