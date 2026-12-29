#pragma once
/**
 * @file inspector.hpp
 * @brief Briques de l'inspecteur du personnage (cartes, curseurs, couleurs, vignettes) et menus des parties ajoutées.
 *
 * Interne à `src/avatar` : `studio_panels.cpp` monte les panneaux, `studio_parts.cpp` les menus des oreilles, cornes,
 * ailes, queue, poitrine et bas du corps, et les pièces de la bibliothèque que chaque menu propose.
 *
 * Un widget peut pointer dans `s->draft` : toute action qui ajoute, retire ou remplace des données passe par `s->Do`,
 * exécuté avant la reconstruction de l'arbre.
 */
#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <sdl3/sdl3.hpp>
#include <ui/i18n.hpp>
#include <ui/icons.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/avatar/studio.hpp"

namespace voxelia::avatar::inspector {

using sdl3::Rgba;
using enum ui::icons::MaterialIcons;
using Icon = ui::icons::MaterialIcons;
using W = ui::WidgetBuilder;
using Studio = AvatarStudio;

inline constexpr float kLabel = parameters::layout::kAvatarLabel, kReset = parameters::layout::kResetButton;

inline std::string L(std::string_view key) { return std::string(ui::Tr(key)); }
inline std::string Name(std::string_view prefix, std::string_view id) { return L(std::string(prefix) + std::string(id)); }
inline char32_t Ico(Icon i) { return ui::icons::Codepoint(i); }

template <typename E, typename F> std::vector<std::string> Names(std::string_view prefix, E count, F idOf) {
	std::vector<std::string> out;
	for (int i = 0; i < int(count); ++i)
		out.push_back(Name(prefix, idOf(E(i))));
	return out;
}

// ── Briques de l'inspecteur ─────────────────────────────────────────────────

inline W Card(std::string_view titleKey, Icon icon, W body) {
	return ui::Column().Gap(6).Children({ui::Section(L(titleKey), Ico(icon)), std::move(body.Class("avatar-panel"))});
}
inline W Field(std::string label, W control) {
	return ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
		ui::Label(std::move(label)).Width(kLabel).FontSize(12.f).Class("muted").WordWrap(),
		std::move(control.Grow()),
	});
}
inline W Note(std::string_view key) { return ui::Label(L(key)).Class("muted").FontSize(11.5f).WordWrap(); }

/// Curseur compact : valeur affichée, double-clic ou flèche pour revenir à la valeur par défaut.
inline W Slide(Studio *s, std::string_view key, float &value, const math::F32Parameter &p) {
	float *v = &value;
	const auto restore = [s, v, reset = p.value] { *v = reset, s->Touch(); };
	return ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
		ui::Label(L(key)).Width(kLabel).FontSize(12.f).Class("muted").WordWrap(),
		ui::Slider(p).Bind(value).Grow().Tooltip(L("ui.avatar.slider.hint")).OnMouseEvent([v, restore](const ui::PointerEvent &e) {
			if (e.kind != ui::PointerEvent::Kind::Click || e.button != sdl3::MouseButton::Left)
				return;
			static const float *last = nullptr;
			static uint64_t at = 0;
			const uint64_t now = sdl3::GetTicksMS();
			if (last == v && now - at < 350)
				restore();
			last = v;
			at = now;
		}),
		ui::ToolButton(Ico(RESTART_ALT)).Tooltip(L("ui.avatar.reset_value")).Width(kReset).Height(kReset).Disabled(p.IsDefault(value)).OnClick(restore),
	});
}

inline W Check(Studio *s, std::string_view key, bool &value) {
	return ui::Checkbox(L(key)).Bind(value).OnClick([s] { s->Touch(); });
}

inline W Chip(std::string label, bool selected, std::function<void()> pick) {
	return ui::Button(label).Class(selected ? "avatar-chip selected" : "avatar-chip").OnClick(std::move(pick));
}

inline W Choice(std::vector<std::string> options, int selected, std::function<void(int)> pick) {
	return ui::ComboBox().Options(std::move(options)).SelectedIndex(selected).OnIndexChanged(std::move(pick));
}

inline W Role(Studio *s, std::string label, std::string &role, bool optional = false) {
	std::string *target = &role;
	std::vector<std::string> names = Names("ui.avatar.role.", PaletteRole::Count, PaletteRoleId);
	int index = -1;
	for (int i = 0; i < int(kPaletteRoles); ++i)
		if (role == PaletteRoleId(PaletteRole(i)))
			index = i;
	if (optional) {
		names.insert(names.begin(), L("ui.avatar.role.default"));
		++index;
	}
	return Field(std::move(label), Choice(std::move(names), index, [s, target, optional](int i) {
		i -= optional;
		*target = i < 0 ? "" : PaletteRoleId(PaletteRole(i));
		s->Touch();
	}));
}

inline W Swatch(sdl3::Color color, bool selected, std::string tooltip, std::function<void()> pick, float size = 26.f) {
	return ui::Custom([color, selected](sdl3::Canvas &c, const sdl3::FRect &r) { DrawOptionSwatch(c, r, color, selected, false); })
		.Width(size)
		.Height(size)
		.Tooltip(std::move(tooltip))
		.OnButtonLeft(std::move(pick));
}

inline void AddFavorite(App &app, Studio *s, sdl3::Color color) {
	const std::string hex = ColorToHex(color);
	auto &list = s->library.favoriteColors;
	std::erase(list, hex);
	list.insert(list.begin(), hex);
	if (list.size() > 18)
		list.resize(18);
	s->SaveLibraryFile(app);
	s->Touch();
}

/// Palette épinglée : clic pour appliquer, clic droit pour retirer.
inline W Favorites(App &app, Studio *s, std::function<void(sdl3::Color)> apply) {
	W row = ui::Row().Wrap().Gap(4);
	for (const std::string &hex : s->library.favoriteColors)
		if (const auto c = ParseHexColor(hex))
			row.Child(Swatch(*c, false, hex + "\n" + L("ui.avatar.color.favorite_hint"), [apply, c, s] { apply(*c), s->Touch(); }, 22.f).OnButtonRight([&app, s, hex] {
				s->Do([&app, s, hex] {
					std::erase(s->library.favoriteColors, hex);
					s->SaveLibraryFile(app);
				});
			}));
	return row;
}

/// Roue chromatique (HEX / RGB / HSV) et favoris.
inline W ColorEditor(App &app, Studio *s, const std::string &id, sdl3::Color &color) {
	sdl3::Color *c = &color;
	return ui::Column().Gap(6).Children({
		ui::ColorPicker("avatar_" + id, color, 150.f),
		ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
			ui::LineEdit().Id("avatar_hex_" + id).Bind(s->hexEdit).Placeholder("#RRGGBB").Width(104).OnSubmit([s, c] {
				if (const auto parsed = ParseHexColor(s->hexEdit)) {
					*c = *parsed;
					s->Touch();
				} else
					s->SetStatus(L("ui.avatar.hex.invalid"));
			}),
			ui::ToolButton(Ico(CONTENT_COPY)).Tooltip(L("ui.avatar.color.copy")).OnClick([s, c] {
				s->hexEdit = ColorToHex(*c);
				SDL_SetClipboardText(s->hexEdit.c_str());
				s->Touch();
			}),
			ui::Spacer(),
			ui::Button(L("ui.avatar.color.add_favorite")).Class("small").OnClick([&app, s, c] { s->Do([&app, s, c = *c] { AddFavorite(app, s, c); }); }),
		}),
		Favorites(app, s, [c](sdl3::Color picked) { *c = picked; }),
	});
}

/// Ligne de couleur : pastille et code ; le sélecteur se déplie dessous.
inline W ColorRow(App &app, Studio *s, std::string_view key, const std::string &id, sdl3::Color &color) {
	const bool open = s->openColor == id;
	const auto toggle = [s, id, c = &color] {
		s->openColor = s->openColor == id ? "" : id;
		s->hexEdit = ColorToHex(*c);
		s->Touch();
	};
	W row = Field(L(key), ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
							  Swatch(color, open, L("ui.avatar.color.edit"), toggle),
							  ui::Label(ColorToHex(color)).FontSize(12.f).Grow(),
							  ui::ToolButton(Ico(open ? EXPAND_LESS : EXPAND_MORE)).Width(24).Height(24).OnClick(toggle),
						  }));
	if (!open)
		return row;
	return ui::Column().Gap(6).Children({std::move(row), ColorEditor(app, s, id, color)});
}

// ── Vignettes ───────────────────────────────────────────────────────────────

/// Légende d'une vignette : réduite, puis abrégée si elle dépasse (l'infobulle garde le nom entier).
inline void Caption(sdl3::Canvas &c, const sdl3::FRect &r, const std::string &label) {
	float size = 11.f;
	while (size > 9.f && c.MeasureText(label, size) > r.w)
		size -= 0.5f;
	std::string shown = label;
	for (size_t end = label.size(); end > 0 && c.MeasureText(shown, size) > r.w;) {
		do
			--end;
		while (end > 0 && (uint8_t(label[end]) & 0xC0) == 0x80); // jamais au milieu d'un caractère
		shown = label.substr(0, end) + "…";
	}
	c.TextCentered({r.x, r.Bottom() - 15.f, r.w, 15.f}, shown, Rgba(222, 228, 240), size);
}

struct Tile {
	std::string id, label;
	bool selected = false;
	std::function<void()> pick;
	std::function<Appearance()> look;
	uint64_t key = 0;
	PreviewFocus focus = PreviewFocus::Body;
	std::string onlyPart, onlySocket;
	float yaw = 0.45f;
	std::string tooltip;
	int onlyPiece = -1;
};

/// Colonnes d'une grille pensée pour `atFull` colonnes dans un panneau de 460 pixels.
inline int Columns(const Studio *s, int atFull) { return std::clamp(int(float(atFull) * (s->panelWidth - 40.f) / 410.f + 0.35f), 2, atFull * 3); }

inline W Tiles(Studio *s, std::vector<Tile> tiles, int columns = 4, float height = 84.f) {
	W grid = ui::Box().Display(ui::Display::Grid).GridColumns(Columns(s, columns)).Gap(6);
	for (Tile &t : tiles) {
		ThumbnailCache::Request request{.id = t.id, .key = t.key, .look = std::move(t.look), .focus = t.focus, .onlyPart = t.onlyPart, .onlySocket = t.onlySocket, .yaw = t.yaw, .onlyPiece = t.onlyPiece};
		grid.Child(ui::Custom([s, request = std::move(request), label = t.label](sdl3::Canvas &c, const sdl3::FRect &r) {
			s->thumbnails.Draw(c, {r.x, r.y, r.w, r.h - 15.f}, request);
			Caption(c, r, label);
		})
					   .Class(t.selected ? "avatar-thumb selected" : "avatar-thumb")
					   .Height(height)
					   .Padding(3)
					   .Tooltip(t.tooltip.empty() ? t.label : t.tooltip)
					   .OnButtonLeft(std::move(t.pick)));
	}
	return grid;
}

/// Quitter le skin pour un corps modulaire : ses vêtements disparaissent avec l'image, une tenue simple les remplace.
inline void DressBare(Appearance &a) {
	if (!a.layers.empty())
		return;
	for (const char *part : {"under_tshirt", "tunic", "pants", "boots"})
		TogglePart(a, part);
}

/// Corps nu aux couleurs du brouillon : fond commun des vignettes de choix.
inline std::shared_ptr<const Appearance> BareLook(const Studio &s) {
	auto base = std::make_shared<Appearance>();
	base->species = s.draft.species;
	base->rig = s.draft.rig;
	base->palette = s.draft.palette;
	base->face = s.draft.face;
	return base;
}

/// Le même corps en tenue simple : fond des vignettes qui le montrent en entier.
inline std::shared_ptr<const Appearance> PlainLook(const Studio &s) {
	auto base = std::make_shared<Appearance>(*BareLook(s));
	for (const char *part : {"under_tshirt", "pants"})
		TogglePart(*base, part);
	return base;
}

/// Une rangée de vignettes par valeur d'une énumération du visage.
template <typename E, typename F>
inline W FaceTiles(Studio *s, const std::shared_ptr<const Appearance> &base, std::string_view group, E Face::*field, F idOf, int columns = 5, float yaw = 0.3f) {
	std::vector<Tile> tiles;
	const uint64_t key = AppearanceHash(*base);
	for (int i = 0; i < int(E::Count); ++i) {
		const E value = E(i);
		tiles.push_back({.id = std::format("{}/{}", group, i),
						 .label = Name(std::format("ui.avatar.{}.", group), idOf(value)),
						 .selected = s->draft.face.*field == value,
						 .pick = [s, field, value] { s->draft.face.*field = value; s->Touch(); },
						 .look = [base, field, value] {
							 Appearance a = *base;
							 a.face.*field = value;
							 return a;
						 },
						 .key = key,
						 .focus = PreviewFocus::Head,
						 .onlyPart = {},
						 .onlySocket = {},
						 .yaw = yaw,
						 .tooltip = {}});
	}
	return Tiles(s, std::move(tiles), columns, 74.f);
}

/// Onglets du menu ouvert ; un numéro négatif cache le sien.
inline W Tabs(Studio *s, const std::vector<std::pair<const char *, int>> &tabs) {
	W row = ui::Row().Class("avatar-tabs").Wrap().Gap(4);
	for (const auto &[key, index] : tabs)
		if (index >= 0)
			row.Child(ui::Button(L(key)).Class(s->Tab() == index ? "avatar-tab selected" : "avatar-tab").Grow().OnClick([s, index = index] {
				s->Do([s, index] { s->Select(s->category, index); });
			}));
	return row;
}
inline W Tabs(Studio *s, std::initializer_list<const char *> keys) {
	std::vector<std::pair<const char *, int>> tabs;
	for (const char *key : keys)
		tabs.emplace_back(key, int(tabs.size()));
	return Tabs(s, tabs);
}

inline W Stack(std::initializer_list<W> children) { return ui::Column().Gap(12).Children(children); }

inline W ListRow(std::string title, bool selected, std::function<void()> select, std::initializer_list<W> tools) {
	W row = ui::Row().Gap(4).AlignItems(ui::Align::Center).Children({ui::Selectable(std::move(title)).Selected(selected).Grow().OnClick(std::move(select))});
	for (const W &t : tools)
		row.Child(t);
	return row;
}
inline W RowTool(Icon icon, std::string_view tooltip, std::function<void()> action, bool disabled = false) {
	return ui::ToolButton(Ico(icon)).Width(26).Height(26).Tooltip(L(tooltip)).Disabled(disabled).OnClick(std::move(action));
}

/// Trois curseurs X, Y et Z, chacun avec sa valeur de départ.
inline W Axes(Studio *s, std::string_view key, std::array<float, 3> &v, const math::F32Parameter &p, const std::array<float, 3> &reset) {
	static constexpr const char *axis[] = {"X", "Y", "Z"};
	W col = ui::Column().Gap(4).Children({ui::Label(L(key)).FontSize(12.f).Bold()});
	for (size_t i = 0; i < 3; ++i) {
		float *value = &v[i];
		const math::F32Parameter one = p.WithDefault(reset[i]);
		col.Child(ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
			ui::Label(axis[i]).Width(16).Class("muted").FontSize(12.f),
			ui::Slider(one).Bind(v[i]).Grow(),
			ui::ToolButton(Ico(RESTART_ALT)).Tooltip(L("ui.avatar.reset_value")).Width(kReset).Height(kReset).Disabled(one.IsDefault(v[i])).OnClick([s, value, to = one.value] { *value = to, s->Touch(); }),
		}));
	}
	return col;
}
inline W Axes(Studio *s, std::string_view key, std::array<float, 3> &v, const math::F32Parameter &p) {
	return Axes(s, key, v, p, std::array{p.value, p.value, p.value});
}

// ── Menus des parties ajoutées (studio_parts.cpp) ───────────────────────────

using PieceFilter = std::function<bool(const PieceTemplate &)>;
/// Pièces de la bibliothèque et de « Mes modèles » retenues par `keep` : un clic les met ou les retire.
[[nodiscard]] W LibraryCard(App &app, Studio *s, const PieceFilter &keep, float yaw = 0.45f);
[[nodiscard]] W LibraryCard(App &app, Studio *s, PieceTopic topic, float yaw = 0.45f);
/// Pièces portées retenues par `keep`, et réglages de celle qui est choisie ; vide si aucune.
[[nodiscard]] std::optional<W> WornPieces(App &app, Studio *s, const PieceFilter &keep);
[[nodiscard]] W EarsMenu(App &app, Studio *s);
[[nodiscard]] W HornsMenu(App &app, Studio *s);
[[nodiscard]] W WingsMenu(App &app, Studio *s);
[[nodiscard]] W TailMenu(App &app, Studio *s);
[[nodiscard]] W ChestMenu(App &app, Studio *s);
[[nodiscard]] W LowerMenu(App &app, Studio *s);
/// Nageoires, tentacules, roues, chenilles, queue de robot et épines.
[[nodiscard]] W AppendixMenu(App &app, Studio *s);

} // namespace voxelia::avatar::inspector
