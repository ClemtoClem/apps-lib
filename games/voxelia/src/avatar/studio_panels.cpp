// Studio du personnage : interface retenue (barre supérieure, rail, vue 3D, inspecteur).
//
// Un widget peut pointer dans `s->draft` : toute action qui ajoute, retire ou remplace des données
// passe par `s->Do`, exécuté avant la reconstruction de l'arbre.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <memory>

#include <core/hash.hpp>
#include <sdl3/sdl3.hpp>
#include <ui/i18n.hpp>
#include <ui/icons.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/avatar/studio.hpp"
#include "voxelia/avatar/voxel_io.hpp"

namespace voxelia::avatar {

using sdl3::Rgba;
using enum ui::icons::MaterialIcons;
using Icon = ui::icons::MaterialIcons;
using W = ui::WidgetBuilder;
using Studio = AvatarStudio;

namespace {

constexpr float kLabel = 126.f;

std::string L(std::string_view key) { return std::string(ui::Tr(key)); }
std::string Name(std::string_view prefix, std::string_view id) { return L(std::string(prefix) + std::string(id)); }
char32_t Ico(Icon i) { return ui::icons::Codepoint(i); }

template <typename E, typename F> std::vector<std::string> Names(std::string_view prefix, E count, F idOf) {
	std::vector<std::string> out;
	for (int i = 0; i < int(count); ++i)
		out.push_back(Name(prefix, idOf(E(i))));
	return out;
}

// ── Briques de l'inspecteur ─────────────────────────────────────────────────

W Card(std::string_view titleKey, Icon icon, W body) {
	return ui::Column().Gap(6).Children({ui::Section(L(titleKey), Ico(icon)), std::move(body.Class("avatar-panel"))});
}
W Field(std::string label, W control) {
	return ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
		ui::Label(std::move(label)).Width(kLabel).FontSize(12.f).Class("muted").WordWrap(),
		std::move(control.Grow()),
	});
}
W Note(std::string_view key) { return ui::Label(L(key)).Class("muted").FontSize(11.5f).WordWrap(); }

/// Curseur compact : valeur affichée, double-clic ou flèche pour revenir à la valeur par défaut.
W Slide(Studio *s, std::string_view key, float &value, float lo, float hi, float reset, int decimals = 2, std::string_view suffix = {}) {
	float *v = &value;
	const auto restore = [s, v, reset] { *v = reset, s->Touch(); };
	return ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
		ui::Label(L(key)).Width(kLabel).FontSize(12.f).Class("muted").WordWrap(),
		ui::Slider(lo, hi).Bind(value).ShowValue(decimals, suffix).Grow().Tooltip(L("ui.avatar.slider.hint")).OnMouseEvent([v, restore](const ui::PointerEvent &e) {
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
		ui::ToolButton(Ico(RESTART_ALT)).Tooltip(L("ui.avatar.reset_value")).Width(22).Height(22).Disabled(std::fabs(value - reset) < 0.0005f).OnClick(restore),
	});
}

W Check(Studio *s, std::string_view key, bool &value) {
	return ui::Checkbox(L(key)).Bind(value).OnClick([s] { s->Touch(); });
}

W Chip(std::string label, bool selected, std::function<void()> pick) {
	return ui::Button(label).Class(selected ? "avatar-chip selected" : "avatar-chip").OnClick(std::move(pick));
}

W Choice(std::vector<std::string> options, int selected, std::function<void(int)> pick) {
	return ui::ComboBox().Options(std::move(options)).SelectedIndex(selected).OnIndexChanged(std::move(pick));
}

W Role(Studio *s, std::string label, std::string &role, bool optional = false) {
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

W Swatch(sdl3::Color color, bool selected, std::string tooltip, std::function<void()> pick, float size = 26.f) {
	return ui::Custom([color, selected](sdl3::Canvas &c, const sdl3::FRect &r) { DrawOptionSwatch(c, r, color, selected, false); })
		.Width(size)
		.Height(size)
		.Tooltip(std::move(tooltip))
		.OnButtonLeft(std::move(pick));
}

void AddFavorite(App &app, Studio *s, sdl3::Color color) {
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
W Favorites(App &app, Studio *s, std::function<void(sdl3::Color)> apply) {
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
W ColorEditor(App &app, Studio *s, const std::string &id, sdl3::Color &color) {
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
W ColorRow(App &app, Studio *s, std::string_view key, const std::string &id, sdl3::Color &color) {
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
void Caption(sdl3::Canvas &c, const sdl3::FRect &r, const std::string &label) {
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
};

W Tiles(Studio *s, std::vector<Tile> tiles, int columns = 4, float height = 84.f) {
	W grid = ui::Box().Display(ui::Display::Grid).GridColumns(columns).Gap(6);
	for (Tile &t : tiles) {
		ThumbnailCache::Request request{t.id, t.key, std::move(t.look), t.focus, t.onlyPart, t.onlySocket, t.yaw};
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
void DressBare(Appearance &a) {
	if (!a.layers.empty())
		return;
	for (const char *part : {"under_tshirt", "tunic", "pants", "boots"})
		TogglePart(a, part);
}

/// Corps nu aux couleurs du brouillon : fond commun des vignettes de choix.
std::shared_ptr<const Appearance> BareLook(const Studio &s) {
	auto base = std::make_shared<Appearance>();
	base->species = s.draft.species;
	base->rig = s.draft.rig;
	base->palette = s.draft.palette;
	base->face = s.draft.face;
	return base;
}

/// Une rangée de vignettes par valeur d'une énumération du visage.
template <typename E, typename F>
W FaceTiles(Studio *s, const std::shared_ptr<const Appearance> &base, std::string_view group, E Face::*field, F idOf, int columns = 5, float yaw = 0.3f) {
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

W Tabs(Studio *s, std::initializer_list<const char *> keys) {
	W row = ui::Row().Class("avatar-tabs").Gap(4);
	int i = 0;
	for (const char *key : keys) {
		row.Child(ui::Button(L(key)).Class(s->Tab() == i ? "avatar-tab selected" : "avatar-tab").Grow().OnClick([s, i] {
			s->Do([s, i] { s->Select(s->category, i); });
		}));
		++i;
	}
	return row;
}

W Stack(std::initializer_list<W> children) { return ui::Column().Gap(12).Children(children); }

// ── Morphologie ─────────────────────────────────────────────────────────────

W SpeciesTab(Studio *s) {
	W genders = ui::Row().Gap(6);
	for (int i = 0; i < int(Gender::Count); ++i)
		genders.Child(Chip(Name("ui.avatar.gender.", GenderId(Gender(i))), s->draft.rig.gender == Gender(i), [s, i] {
			s->draft.rig.gender = Gender(i);
			s->Touch();
		}).Grow());
	std::vector<Tile> species, bodies;
	const Gender gender = s->draft.rig.gender;
	for (int i = 0; i < int(Species::Count); ++i) {
		const Species sp = Species(i);
		species.push_back({.id = std::format("species/{}", i),
						   .label = Name("ui.avatar.species.", SpeciesId(sp)),
						   .selected = s->draft.species == sp,
						   .pick = [s, sp] { s->Do([s, sp] { if (s->draft.wearSkin) DressBare(s->draft); ApplySpecies(s->draft, sp, s->draft.rig.gender); }); },
						   .look = [sp, gender] {
							   Appearance a = DefaultAppearance();
							   TogglePart(a, "jacket_tech"); // la vignette montre l'espèce, pas la tenue néon de départ
							   TogglePart(a, "tunic");
							   ApplySpecies(a, sp, gender);
							   return a;
						   },
						   .key = uint64_t(gender) + 1,
						   .focus = PreviewFocus::Body,
						   .onlyPart = {},
						   .onlySocket = {},
						   .tooltip = {}});
	}
	for (int i = 0; i < int(RigTemplate::Count); ++i) {
		const RigTemplate t = RigTemplate(i);
		bodies.push_back({.id = std::format("template/{}", i),
						  .label = Name("ui.avatar.template.", TemplateId(t)),
						  .selected = s->draft.rig.baseTemplate == t,
						  .pick = [s, t] { s->Do([s, t] { if (s->draft.wearSkin) DressBare(s->draft); ApplyTemplate(s->draft, t); }); },
						  .look = [t] {
							  Appearance a = DefaultAppearance();
							  ApplyTemplate(a, t);
							  return a;
						  },
						  .key = 1,
						  .focus = PreviewFocus::Body,
						  .onlyPart = {},
						  .onlySocket = {},
						  .tooltip = {}});
	}
	return Stack({
		Card("ui.avatar.section.gender", PERSON, std::move(genders)),
		Card("ui.avatar.section.species", PETS, ui::Column().Gap(8).Children({Tiles(s, std::move(species), 4, 104.f), Note("ui.avatar.species.note")})),
		Card("ui.avatar.section.template", ACCESSIBILITY, Tiles(s, std::move(bodies), 4, 104.f)),
	});
}

W BodyTab(Studio *s) {
	Rig &rig = s->draft.rig;
	Proportions &p = rig.proportions;
	W joints = ui::Row().Gap(6).Wrap();
	for (JointStyle j : {JointStyle::Sculpted, JointStyle::Chamfer, JointStyle::Spherical, JointStyle::Cubes})
		joints.Child(Chip(Name("ui.avatar.joints.", JointStyleId(j)), rig.jointStyle == j, [s, j] { s->draft.rig.jointStyle = j, s->Touch(); }));
	W symmetry = ui::Column().Gap(7).Children({
		std::move(joints),
		Check(s, "ui.avatar.joints.floatingLimbs", rig.floatingLimbs),
		Check(s, "ui.avatar.sym.asymmetric", rig.symmetry.asymmetric),
	});
	if (rig.symmetry.asymmetric) {
		static constexpr const char *keys[] = {"ui.avatar.anchor.arm_right", "ui.avatar.anchor.arm_left", "ui.avatar.anchor.leg_right", "ui.avatar.anchor.leg_left"};
		symmetry.Child(Note("ui.avatar.limbs.note"));
		for (size_t i = 0; i < 4; ++i)
			symmetry.Child(Role(s, L(keys[i]), rig.limbRoles[i], true));
	}
	return Stack({
		Card("ui.avatar.section.proportions", STRAIGHTEN,
			 ui::Column().Gap(5).Children({
				 Slide(s, "ui.avatar.slider.globalScale", p.globalScale, 0.55f, 1.65f, 1.f),
				 Slide(s, "ui.avatar.slider.headScale", p.headScale, 0.75f, 1.55f, 1.f),
				 Slide(s, "ui.avatar.slider.shoulderWidth", p.shoulderWidth, 0.7f, 1.6f, 1.f),
				 Slide(s, "ui.avatar.slider.waist", p.waist, 0.65f, 1.6f, 1.f),
				 Slide(s, "ui.avatar.slider.torsoDepth", p.torsoDepth, 0.65f, 1.6f, 1.f),
				 Slide(s, "ui.avatar.slider.torsoLength", p.torsoLength, 0.75f, 1.35f, 1.f),
				 Slide(s, "ui.avatar.slider.armLength", p.armLength, 0.65f, 1.45f, 1.f),
				 Slide(s, "ui.avatar.slider.armThickness", p.armThickness, 0.65f, 1.6f, 1.f),
				 Slide(s, "ui.avatar.slider.legLength", p.legLength, 0.65f, 1.45f, 1.f),
				 Note("ui.avatar.hitbox.note"),
			 })),
		Card("ui.avatar.section.body_plan", ACCESSIBILITY,
			 Field(L("ui.avatar.body_plan"), Choice(Names("ui.avatar.body.", BodyPlan::Count, BodyPlanId), int(rig.bodyPlan), [s](int i) {
					   s->draft.rig.bodyPlan = BodyPlan(std::clamp(i, 0, int(BodyPlan::Count) - 1)), s->Touch();
				   }))),
		Card("ui.avatar.section.symmetry_joints", FLIP, std::move(symmetry)),
	});
}

W ListRow(std::string title, bool selected, std::function<void()> select, std::initializer_list<W> tools) {
	W row = ui::Row().Gap(4).AlignItems(ui::Align::Center).Children({ui::Selectable(std::move(title)).Selected(selected).Grow().OnClick(std::move(select))});
	for (const W &t : tools)
		row.Child(t);
	return row;
}
W RowTool(Icon icon, std::string_view tooltip, std::function<void()> action, bool disabled = false) {
	return ui::ToolButton(Ico(icon)).Width(26).Height(26).Tooltip(L(tooltip)).Disabled(disabled).OnClick(std::move(action));
}

W AppendixTab(Studio *s) {
	std::vector<Appendix> &all = s->draft.appendices;
	const int maxCount = s->draft.budgets.maxAppendices;
	W add = ui::Row().Wrap().Gap(5);
	for (int i = 0; i < int(AppendixType::Count); ++i)
		add.Child(ui::Button("+ " + Name("ui.avatar.appendix.", AppendixId(AppendixType(i)))).Class("avatar-chip").Disabled(int(all.size()) >= maxCount).OnClick([s, i] {
			s->Do([s, i] {
				Appendix ap;
				ap.type = AppendixType(i);
				ap.variant = DefaultAppendixVariant(ap.type);
				ap.deployable = ap.type == AppendixType::Wings;
				s->draft.appendices.push_back(std::move(ap));
				s->selectedAppendix = int(s->draft.appendices.size()) - 1;
			});
		}));
	W list = ui::Column().Gap(4);
	if (all.empty())
		list.Child(Note("ui.avatar.appendix.empty"));
	s->selectedAppendix = std::clamp(s->selectedAppendix, 0, std::max(0, int(all.size()) - 1));
	for (int i = 0; i < int(all.size()); ++i)
		list.Child(ListRow(std::format("{} · {}", Name("ui.avatar.appendix.", AppendixId(all[size_t(i)].type)), Name("ui.avatar.variant.", all[size_t(i)].variant)),
						   i == s->selectedAppendix, [s, i] { s->selectedAppendix = i, s->Touch(); },
						   {RowTool(DELETE, "ui.avatar.appendix.remove", [s, i] {
							   s->Do([s, i] {
								   if (i < int(s->draft.appendices.size()))
									   s->draft.appendices.erase(s->draft.appendices.begin() + i);
							   });
						   })}));
	W out = Stack({
		Card("ui.avatar.section.appendix_add", ADD, std::move(add)),
		Card("ui.avatar.section.appendices", EXTENSION, std::move(list)),
	});
	if (all.empty())
		return out;
	Appendix &ap = all[size_t(s->selectedAppendix)];
	Appendix *target = &ap;
	const std::vector<std::string> variants = AppendixVariants(ap.type);
	std::vector<std::string> labels;
	int current = 0;
	for (size_t i = 0; i < variants.size(); ++i) {
		labels.push_back(Name("ui.avatar.variant.", variants[i]));
		if (variants[i] == ap.variant)
			current = int(i);
	}
	const bool several = ap.type == AppendixType::Tail || ap.type == AppendixType::Tentacles || ap.type == AppendixType::Spines || ap.type == AppendixType::RobotTail;
	W edit = ui::Column().Gap(6).Children({Field(L("ui.avatar.appendix.variant"), Choice(std::move(labels), current, [s, target, variants](int i) {
													 if (i >= 0 && i < int(variants.size()))
														 target->variant = variants[size_t(i)], s->Touch();
												 }))});
	if (several)
		edit.Child(Field(L("ui.avatar.appendix.count"), ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
															 RowTool(REMOVE, "ui.avatar.less", [s, target] { --target->count, s->Touch(); }, ap.count <= 1),
															 ui::Label(std::to_string(ap.count)).Width(28).TextAlign(ui::TextAlign::Center).Bold(),
															 RowTool(ADD, "ui.avatar.more", [s, target] { ++target->count, s->Touch(); }, ap.count >= 9),
														 })));
	edit.Child(Slide(s, "ui.avatar.appendix.size", ap.size, 0.3f, 2.f, 1.f));
	edit.Child(Slide(s, "ui.avatar.appendix.length", ap.length, 0.3f, 2.f, 1.f));
	edit.Child(Slide(s, "ui.avatar.appendix.spread", ap.spread, 0.f, 2.f, 1.f));
	edit.Child(Role(s, L("ui.avatar.layer.mainRole"), ap.colorRole));
	edit.Child(Role(s, L("ui.avatar.layer.accentRole"), ap.accentRole));
	if (ap.type == AppendixType::Wings)
		edit.Child(Check(s, "ui.avatar.appendix.deployable", ap.deployable));
	edit.Child(Check(s, "ui.avatar.appendix.physics", ap.physics));
	out.Child(Card("ui.avatar.section.appendix_edit", TUNE, std::move(edit)));
	return out;
}

W Axes(Studio *s, std::string_view key, std::array<float, 3> &v, float lo, float hi, float reset, int decimals, std::string_view suffix = {}) {
	static constexpr const char *axis[] = {"X", "Y", "Z"};
	W col = ui::Column().Gap(4).Children({ui::Label(L(key)).FontSize(12.f).Bold()});
	for (size_t i = 0; i < 3; ++i) {
		float *value = &v[i];
		col.Child(ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
			ui::Label(axis[i]).Width(16).Class("muted").FontSize(12.f),
			ui::Slider(lo, hi).Bind(v[i]).ShowValue(decimals, suffix).Grow(),
			ui::ToolButton(Ico(RESTART_ALT)).Tooltip(L("ui.avatar.reset_value")).Width(22).Height(22).OnClick([s, value, reset] { *value = reset, s->Touch(); }),
		}));
	}
	return col;
}

W ShapesTab(Studio *s) {
	std::vector<ShapePiece> &all = s->draft.shapes;
	std::vector<Tile> kinds;
	for (int i = 0; i < int(ShapeKind::Count); ++i) {
		const ShapeKind kind = ShapeKind(i);
		kinds.push_back({.id = std::format("shape/{}", i),
						 .label = Name("ui.avatar.shape.", ShapeKindId(kind)),
						 .pick = [s, kind] {
							 s->Do([s, kind] {
								 if (int(s->draft.shapes.size()) >= s->draft.budgets.maxShapes)
									 return s->SetStatus(L("ui.avatar.error.shapes"));
								 ShapePiece p;
								 p.kind = kind;
								 s->draft.shapes.push_back(p);
								 s->selectedShape = int(s->draft.shapes.size()) - 1;
							 });
						 },
						 .look = [kind] {
							 Appearance a;
							 a.palette[size_t(PaletteRole::Accent)].color = Rgba(90, 170, 240);
							 ShapePiece p;
							 p.kind = kind;
							 p.offset = {0.f, 0.f, 0.f};
							 p.size = {0.6f, 0.6f, 0.6f};
							 a.face = {};
							 a.shapes.push_back(p);
							 return a;
						 },
						 .key = 1,
						 .focus = PreviewFocus::Head,
						 .onlyPart = std::string(kOnlyShapes),
						 .onlySocket = {},
						 .tooltip = {}});
	}
	W list = ui::Column().Gap(4);
	if (all.empty())
		list.Child(Note("ui.avatar.shape.empty"));
	s->selectedShape = std::clamp(s->selectedShape, 0, std::max(0, int(all.size()) - 1));
	for (int i = 0; i < int(all.size()); ++i) {
		ShapePiece &p = all[size_t(i)];
		ShapePiece *t = &p;
		list.Child(ListRow(std::format("{} · {}", Name("ui.avatar.shape.", ShapeKindId(p.kind)), Name("ui.avatar.anchor.", BodyAnchorId(p.anchor))), i == s->selectedShape,
						   [s, i] { s->selectedShape = i, s->Touch(); },
						   {
							   RowTool(p.visible ? VISIBILITY : VISIBILITY_OFF, "ui.avatar.layer.visible", [s, t] { t->visible = !t->visible, s->Touch(); }),
							   RowTool(CONTENT_COPY, "ui.avatar.shape.duplicate", [s, i] {
								   s->Do([s, i] {
									   if (int(s->draft.shapes.size()) >= s->draft.budgets.maxShapes)
										   return;
									   ShapePiece copy = s->draft.shapes[size_t(i)];
									   s->draft.shapes.insert(s->draft.shapes.begin() + i + 1, copy);
									   s->selectedShape = i + 1;
								   });
							   }),
							   RowTool(DELETE, "ui.avatar.shape.remove", [s, i] { s->Do([s, i] { s->draft.shapes.erase(s->draft.shapes.begin() + i); }); }),
						   }));
	}
	W out = Stack({
		Card("ui.avatar.section.shapes", CATEGORY, ui::Column().Gap(8).Children({Tiles(s, std::move(kinds), 5, 68.f), Note("ui.avatar.shape.note")})),
		Card("ui.avatar.section.shape_list", LAYERS, std::move(list)),
	});
	if (all.empty())
		return out;
	ShapePiece &p = all[size_t(s->selectedShape)];
	ShapePiece *t = &p;
	out.Child(Card("ui.avatar.section.shape_edit", TUNE,
				   ui::Column().Gap(8).Children({
					   Field(L("ui.avatar.shape.kind"), Choice(Names("ui.avatar.shape.", ShapeKind::Count, ShapeKindId), int(p.kind), [s, t](int i) { t->kind = ShapeKind(i), s->Touch(); })),
					   Field(L("ui.avatar.voxel.anchor"), Choice(Names("ui.avatar.anchor.", BodyAnchor::Count, BodyAnchorId), int(p.anchor), [s, t](int i) { t->anchor = BodyAnchor(i), s->Touch(); })),
					   Role(s, L("ui.avatar.layer.mainRole"), p.role),
					   Check(s, "ui.avatar.shape.mirror", p.mirror),
					   Axes(s, "ui.avatar.shape.position", p.offset, -1.f, 1.f, 0.f, 2),
					   Axes(s, "ui.avatar.shape.size", p.size, 0.02f, 1.f, 0.2f, 2),
					   Axes(s, "ui.avatar.shape.rotation", p.rotation, -180.f, 180.f, 0.f, 0, "°"),
				   })));
	return out;
}

W MorphologyPanel(Studio *s) {
	W tabs = Tabs(s, {"ui.avatar.tab.species", "ui.avatar.tab.body", "ui.avatar.tab.appendices", "ui.avatar.tab.shapes"});
	W body = s->Tab() == 1 ? BodyTab(s) : s->Tab() == 2 ? AppendixTab(s) : s->Tab() == 3 ? ShapesTab(s) : SpeciesTab(s);
	return Stack({std::move(tabs), std::move(body)});
}

// ── Visage ──────────────────────────────────────────────────────────────────

struct Timed {
	const char *key;
	float ExpressionTriggers::*field;
	float seconds;
};

W ExpressionTab(Studio *s) {
	Face &f = s->draft.face;
	ExpressionTriggers &t = s->trig;
	const auto force = [s](Expression e) {
		return [s, e] {
			s->trig.manualOverride = true;
			s->trig.manual = e;
			s->trig.manualTime = 2.5f;
			s->Touch();
		};
	};
	W pad = ui::Row().Gap(6).Children({
		ui::Button(L("ui.avatar.expression.angry")).Icon(Ico(SENTIMENT_VERY_DISSATISFIED)).Class("avatar-pad").Grow().OnClick(force(Expression::Angry)),
		ui::Button(L("ui.avatar.trigger.blink")).Icon(Ico(VISIBILITY_OFF)).Class("avatar-pad").Grow().OnClick([s] { s->trig.forcedBlink = 0.4f, s->Touch(); }),
		ui::Button(L("ui.avatar.trigger.shout")).Icon(Ico(CAMPAIGN)).Class("avatar-pad").Grow().OnClick(force(Expression::Surprised)),
	});
	W base = ui::Row().Wrap().Gap(5), live = ui::Row().Wrap().Gap(5), micro = ui::Row().Wrap().Gap(5);
	for (int i = 0; i < int(Expression::Count); ++i)
		base.Child(Chip(Name("ui.avatar.expression.", ExpressionId(Expression(i))), f.defaultExpression == Expression(i), [s, i] {
			s->draft.face.defaultExpression = Expression(i), s->Touch();
		}));
	for (int i = 1; i < int(MicroExpression::Count); ++i)
		micro.Child(Chip(Name("ui.avatar.micro.", MicroExpressionId(MicroExpression(i))), t.micro > 0.f && t.microKind == MicroExpression(i), [s, i] {
			s->trig.microKind = MicroExpression(i), s->trig.micro = 1.6f, s->Touch();
		}));
	static constexpr Timed kTimed[] = {
		{"ui.avatar.trigger.damage", &ExpressionTriggers::damage, 1.2f}, {"ui.avatar.trigger.jump", &ExpressionTriggers::jump, 1.f},
		{"ui.avatar.trigger.fall", &ExpressionTriggers::fall, 1.5f},	  {"ui.avatar.trigger.attack", &ExpressionTriggers::attack, 1.f},
		{"ui.avatar.trigger.cold", &ExpressionTriggers::cold, 3.f},	  {"ui.avatar.trigger.rain", &ExpressionTriggers::rain, 3.f},
		{"ui.avatar.trigger.heal", &ExpressionTriggers::heal, 1.5f},	  {"ui.avatar.trigger.emote", &ExpressionTriggers::emote, 1.5f},
	};
	for (const Timed &x : kTimed)
		live.Child(Chip(L(x.key), t.*x.field > 0.f, [s, x] { s->trig.*x.field = x.seconds, s->Touch(); }));
	const auto toggle = [&](const char *key, bool ExpressionTriggers::*field) {
		live.Child(Chip(L(key), t.*field, [s, field] { s->trig.*field = !(s->trig.*field), s->Touch(); }));
	};
	toggle("ui.avatar.trigger.sprint", &ExpressionTriggers::sprinting);
	toggle("ui.avatar.trigger.inventoryFull", &ExpressionTriggers::inventoryFull);
	toggle("ui.avatar.trigger.dead", &ExpressionTriggers::dead);
	W life = ui::Column().Gap(6).Children({
		Check(s, "ui.avatar.face.eyeTracking", f.eyeTracking),
		Check(s, "ui.avatar.face.pupilDilation", f.pupilDilation),
		Check(s, "ui.avatar.face.autoBlink", f.autoBlink),
	});
	if (f.autoBlink) {
		life.Child(Slide(s, "ui.avatar.face.blinkMin", f.blinkMin, 0.5f, 12.f, 2.5f, 1, " s"));
		life.Child(Slide(s, "ui.avatar.face.blinkMax", f.blinkMax, 0.5f, 12.f, 6.f, 1, " s"));
	}
	return Stack({
		Card("ui.avatar.section.test_pad", PLAY_ARROW, std::move(pad)),
		Card("ui.avatar.section.base_expression", SENTIMENT_SATISFIED, std::move(base)),
		Card("ui.avatar.section.micro", MOOD, std::move(micro)),
		Card("ui.avatar.section.triggers", BOLT, ui::Column().Gap(6).Children({std::move(live), Note("ui.avatar.trigger.note")})),
		Card("ui.avatar.section.eye_life", VISIBILITY, std::move(life)),
	});
}

W FacePanel(App &app, Studio *s) {
	Face &f = s->draft.face;
	const auto base = BareLook(*s);
	W body;
	switch (s->Tab()) {
	default:
		body = Stack({
			Card("ui.avatar.face.head_shape", FACE,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "head", &Face::headShape, HeadShapeId, 5, 0.6f),
					 Slide(s, "ui.avatar.slider.headScale", s->draft.rig.proportions.headScale, 0.75f, 1.55f, 1.f),
				 })),
		});
		break;
	case 1: {
		W colors = ui::Column().Gap(6).Children({ColorRow(app, s, f.heterochromia ? "ui.avatar.face.color.iris_right" : "ui.avatar.face.color.iris", "iris", f.irisColor)});
		if (f.heterochromia)
			colors.Child(ColorRow(app, s, "ui.avatar.face.color.iris_left", "iris_left", f.irisLeftColor));
		colors.Child(ColorRow(app, s, "ui.avatar.face.color.sclera", "sclera", f.scleraColor));
		colors.Child(Check(s, "ui.avatar.face.heterochromia", f.heterochromia));
		colors.Child(Slide(s, "ui.avatar.face.eyeEmission", f.eyeEmission, 0.f, 4.f, 0.f));
		body = Stack({
			Card("ui.avatar.face.eye_shape", VISIBILITY,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "eye", &Face::eyeShape, EyeShapeId, 4),
					 Slide(s, "ui.avatar.face.eyeSize", f.eyeSize, 0.5f, 1.6f, 1.f),
					 Slide(s, "ui.avatar.face.eyeSpacing", f.eyeSpacing, 0.5f, 1.6f, 1.f),
					 Slide(s, "ui.avatar.face.eyeHeight", f.eyeHeight, -0.4f, 0.4f, 0.f),
					 Slide(s, "ui.avatar.face.eyeTilt", f.eyeTilt, -1.f, 1.f, 0.f),
				 })),
			Card("ui.avatar.face.colors", PALETTE, std::move(colors)),
		});
		break;
	}
	case 2:
		body = Stack({
			Card("ui.avatar.face.mouth", MOOD,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "mouth", &Face::mouth, MouthShapeId, 4),
					 Slide(s, "ui.avatar.face.mouthScale", f.mouthScale, 0.5f, 1.6f, 1.f),
					 Slide(s, "ui.avatar.face.mouthOffsetX", f.mouthOffsetX, -0.5f, 0.5f, 0.f),
					 Slide(s, "ui.avatar.face.mouthOffsetY", f.mouthOffsetY, -0.4f, 0.4f, 0.f),
					 Slide(s, "ui.avatar.face.mouthTilt", f.mouthTilt, -1.f, 1.f, 0.f),
					 ColorRow(app, s, "ui.avatar.face.color.mouth", "mouth", f.mouthColor),
				 })),
			Card("ui.avatar.face.nose", FACE,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "nose", &Face::nose, NoseShapeId, 5, 0.7f),
					 Slide(s, "ui.avatar.face.noseScale", f.noseScale, 0.5f, 1.6f, 1.f),
					 Slide(s, "ui.avatar.face.noseOffsetY", f.noseOffsetY, -0.4f, 0.4f, 0.f),
				 })),
			Card("ui.avatar.face.brow", FACE,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "brow", &Face::brow, BrowShapeId, 5),
					 Slide(s, "ui.avatar.face.browTilt", f.browTilt, -1.f, 1.f, 0.f),
				 })),
			Card("ui.avatar.face.ears", HEARING,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "ear", &Face::ears, EarShapeId, 4, 0.8f),
					 Slide(s, "ui.avatar.face.earScale", f.earScale, 0.5f, 1.8f, 1.f),
					 Note("ui.avatar.ear.note"),
				 })),
		});
		break;
	case 3: {
		W marks = ui::Column().Gap(7);
		const auto mark = [&](const char *key, const char *colorKey, const char *id, bool &on, sdl3::Color &color) {
			marks.Child(Check(s, key, on));
			if (on)
				marks.Child(ColorRow(app, s, colorKey, id, color));
		};
		mark("ui.avatar.face.scar", "ui.avatar.face.color.scar", "scar", f.scar, f.scarColor);
		mark("ui.avatar.face.makeup", "ui.avatar.face.color.makeup", "makeup", f.makeup, f.makeupColor);
		mark("ui.avatar.face.warPaint", "ui.avatar.face.color.warPaint", "war", f.warPaint, f.warPaintColor);
		mark("ui.avatar.face.blush", "ui.avatar.face.color.blush", "blush", f.blush, f.blushColor);
		marks.Child(Check(s, "ui.avatar.face.whiskers", f.whiskers));
		body = Stack({
			Card("ui.avatar.face.hair", CONTENT_CUT,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "hair", &Face::hair, HairStyleId, 5, 0.8f),
					 Slide(s, "ui.avatar.face.hairLength", f.hairLength, 0.f, 1.6f, 0.f),
					 ColorRow(app, s, "ui.avatar.face.color.hair", "hair", f.hairColor),
					 Check(s, "ui.avatar.face.hairPhysics", f.hairPhysics),
				 })),
			Card("ui.avatar.face.beard", FACE, FaceTiles(s, base, "beard", &Face::beard, BeardStyleId, 6)),
			Card("ui.avatar.face.mustache", FACE, FaceTiles(s, base, "mustache", &Face::mustache, MustacheStyleId, 5)),
			Card("ui.avatar.section.marks", BRUSH, std::move(marks)),
		});
		break;
	}
	case 4: body = ExpressionTab(s); break;
	}
	return Stack({Tabs(s, {"ui.avatar.tab.head", "ui.avatar.tab.eyes", "ui.avatar.tab.features", "ui.avatar.tab.hair", "ui.avatar.tab.expressions"}), std::move(body)});
}

// ── Tenue ───────────────────────────────────────────────────────────────────

/// Vrai si `query` apparaît dans le nom traduit, l'identifiant ou une étiquette.
bool Matches(const std::string &query, const std::string &label, const std::string &id, const std::vector<std::string> &tags) {
	if (query.empty())
		return true;
	const std::string q = String(query).ToLower();
	const auto has = [&](const std::string &text) { return String(text).ToLower().find(q) != std::string::npos; };
	return has(label) || has(id) || std::ranges::any_of(tags, [&](const std::string &t) { return has(t) || has(Name("ui.avatar.tag.", t)); });
}

W CatalogTab(Studio *s) {
	W slots = ui::Row().Wrap().Gap(4);
	const auto slot = [&](std::string label, int index) {
		slots.Child(Chip(std::move(label), s->slotFilter == index, [s, index] {
			s->slotFilter = index;
			s->FocusCamera();
			s->Touch();
		}));
	};
	slot(L("ui.avatar.slot.all"), -1);
	for (int i = 0; i < int(Slot::Count); ++i)
		slot(Name("ui.avatar.slot.", SlotId(Slot(i))), i);
	const auto base = BareLook(*s);
	const uint64_t key = AppearanceHash(*base);
	std::vector<Tile> tiles;
	std::vector<std::string> tags;
	for (const PartDef &p : PartCatalog()) {
		if (s->slotFilter >= 0 && int(p.slot) != s->slotFilter)
			continue;
		for (const std::string &t : p.tags)
			if (std::ranges::find(tags, t) == tags.end())
				tags.push_back(t);
		const std::string label = Name("ui.avatar.part.", p.id);
		if (!Matches(s->search, label, p.id, p.tags))
			continue;
		PreviewFocus focus = PreviewFocus::Torso;
		switch (p.slot) {
		case Slot::Head:
		case Slot::Face: focus = PreviewFocus::Head; break;
		case Slot::Legs: focus = PreviewFocus::Legs; break;
		case Slot::Feet: focus = PreviewFocus::Feet; break;
		case Slot::Hands:
		case Slot::Back:
		case Slot::Underlay: focus = PreviewFocus::Body; break;
		default: break;
		}
		tiles.push_back({.id = "part/" + p.id,
						 .label = label,
						 .selected = FindLayer(s->draft, p.id) != nullptr,
						 .pick = [s, id = p.id] {
							 s->Do([s, id] { s->selectedLayerId = TogglePart(s->draft, id) ? id : std::string(); });
						 },
						 .look = [base, id = p.id] {
							 Appearance a = *base;
							 TogglePart(a, id);
							 return a;
						 },
						 .key = key,
						 .focus = focus,
						 .onlyPart = p.id,
						 .onlySocket = {},
						 .yaw = p.slot == Slot::Back ? 2.6f : 0.45f,
						 .tooltip = std::format("{}\n{}", label, Name("ui.avatar.slot.", SlotId(p.slot)))});
	}
	W tagRow = ui::Row().Wrap().Gap(4);
	std::ranges::sort(tags);
	for (const std::string &t : tags)
		tagRow.Child(Chip("#" + Name("ui.avatar.tag.", t), s->search == t, [s, t] { s->Do([s, t] { s->search = s->search == t ? "" : t; }); }));
	W found = tiles.empty() ? ui::EmptyState(Ico(SEARCH), L("ui.avatar.no_part"), L("ui.avatar.no_part.hint")) : Tiles(s, std::move(tiles), 4, 88.f);
	return ui::Column().Gap(8).Children({
		ui::LineEdit().Id("avatar_part_search").Bind(s->search).Placeholder(L("ui.avatar.search_parts")).OnEdited([s] { s->Touch(); }),
		std::move(slots),
		std::move(found),
		ui::Expander(L("ui.avatar.section.tags")).Child(std::move(tagRow)),
	});
}

W LayersTab(Studio *s) {
	std::vector<AvatarLayer> &layers = s->draft.layers;
	std::vector<int> order(layers.size());
	for (size_t i = 0; i < order.size(); ++i)
		order[i] = int(i);
	std::ranges::stable_sort(order, [&](int a, int b) { return layers[size_t(a)].priority > layers[size_t(b)].priority; });
	W list = ui::Column().Gap(4);
	if (layers.empty())
		list.Child(Note("ui.avatar.layers.empty"));
	if (!FindLayer(s->draft, s->selectedLayerId) && !layers.empty())
		s->selectedLayerId = layers[size_t(order[0])].partId;
	for (int i : order) {
		AvatarLayer *l = &layers[size_t(i)];
		list.Child(ListRow(std::format("{} · {} · {}", Name("ui.avatar.part.", l->partId), Name("ui.avatar.slot.", SlotId(l->slot)), l->priority), l->partId == s->selectedLayerId,
						   [s, id = l->partId] { s->selectedLayerId = id, s->FocusCamera(), s->Touch(); },
						   {
							   RowTool(l->visible ? VISIBILITY : VISIBILITY_OFF, "ui.avatar.layer.visible", [s, l] { l->visible = !l->visible, s->Touch(); }),
							   RowTool(DELETE, "ui.avatar.layer.remove", [s, id = l->partId] { s->Do([s, id] { TogglePart(s->draft, id); }); }),
						   }));
	}
	W out = Stack({Card("ui.avatar.section.layers", LAYERS, std::move(list))});
	AvatarLayer *l = FindLayer(s->draft, s->selectedLayerId);
	if (!l)
		return out;
	const PartDef *def = FindPart(l->partId);
	W edit = ui::Column().Gap(6).Children({
		ui::Label(Name("ui.avatar.part.", l->partId)).Bold(),
		Role(s, L("ui.avatar.layer.mainRole"), l->mainRole),
		Role(s, L("ui.avatar.layer.accentRole"), l->accentRole),
		Field(L("ui.avatar.layer.mode"), Choice(Names("ui.avatar.mode.", LayerMode::Count, LayerModeId), int(l->mode), [s, l](int i) { l->mode = LayerMode(i), s->Touch(); })),
		Field(L("ui.avatar.layer.priority"), ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
												  RowTool(ARROW_DOWNWARD, "ui.avatar.layer.lower", [s, l] { l->priority = std::max(0, l->priority - 5), s->Touch(); }, l->priority <= 0),
												  ui::Label(std::to_string(l->priority)).Width(36).TextAlign(ui::TextAlign::Center).Bold(),
												  RowTool(ARROW_UPWARD, "ui.avatar.layer.raise", [s, l] { l->priority = std::min(999, l->priority + 5), s->Touch(); }, l->priority >= 999),
											  })),
		Slide(s, "ui.avatar.layer.shellOffset", l->shellOffset, 0.f, 0.25f, def ? def->shellOffset : 0.04f, 3),
		Check(s, "ui.avatar.layer.hideBody", l->hideBodyVoxels),
		Check(s, "ui.avatar.layer.physics", l->physics),
	});
	if (l->physics) {
		edit.Child(Slide(s, "ui.avatar.layer.stiffness", l->stiffness, 0.f, 1.f, 0.6f));
		edit.Child(Slide(s, "ui.avatar.layer.damping", l->damping, 0.f, 1.f, 0.85f));
	}
	edit.Child(Note("ui.avatar.layer.note"));
	out.Child(Card("ui.avatar.layer.controls", TUNE, std::move(edit)));
	return out;
}

W SocketsTab(Studio *s) {
	const auto base = BareLook(*s);
	const uint64_t key = AppearanceHash(*base);
	std::vector<Tile> tiles;
	for (const SocketDef &d : SocketCatalog()) {
		const std::string label = Name("ui.avatar.socket.", d.id);
		tiles.push_back({.id = "socket/" + d.id,
						 .label = label,
						 .selected = std::ranges::any_of(s->draft.sockets, [&](const SocketAttachment &a) { return a.id == d.id; }),
						 .pick = [s, id = d.id] { s->Do([s, id] { ToggleSocket(s->draft, id); }); },
						 .look = [base, id = d.id] {
							 Appearance a = *base;
							 ToggleSocket(a, id);
							 return a;
						 },
						 .key = key,
						 .focus = PreviewFocus::Torso,
						 .onlyPart = {},
						 .onlySocket = d.id,
						 .yaw = d.socket == "spine_upper" ? 2.6f : 0.45f,
						 .tooltip = {}});
	}
	W out = Stack({Card("ui.avatar.section.sockets", BACKPACK, ui::Column().Gap(8).Children({Tiles(s, std::move(tiles), 4, 88.f), Note("ui.avatar.socket.note")}))});
	if (!s->draft.sockets.empty()) {
		W worn = ui::Column().Gap(6);
		for (SocketAttachment &a : s->draft.sockets)
			worn.Child(Role(s, Name("ui.avatar.socket.", a.id), a.role));
		out.Child(Card("ui.avatar.section.socket_colors", PALETTE, std::move(worn)));
	}
	return out;
}

W SkinTab(App &app, Studio *s) {
	const std::string id = s->draft.baseSkin;
	W preview = ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({
		ui::Custom([&app, id](sdl3::Canvas &, const sdl3::FRect &r) {
			if (const SkinDef *sk = app.content.FindSkin(id))
				DrawSkinFrontPreview(app, *sk, r);
		}).Width(84).Height(110).Class("avatar-thumb"),
		ui::Column().Gap(6).Grow().Children({
			ui::Label(id.empty() ? L("ui.avatar.skin.none") : id.substr(id.find(':') + 1)).Bold().WordWrap(),
			ui::Button(L("ui.avatar.skin.gallery")).Icon(Ico(IMAGE)).OnClick([s] { s->skinPickerOpen = true, s->selectedSkin = s->draft.baseSkin, s->Touch(); }),
		}),
	});
	W wear = ui::Column().Gap(7).Children({std::move(preview), ui::Checkbox(L("ui.avatar.skin.wear")).Bind(s->draft.wearSkin).OnClick([s] {
		s->Do([s] { // après la bascule de la case
			if (!s->draft.wearSkin)
				DressBare(s->draft);
		});
	})});
	if (s->draft.wearSkin)
		wear.Child(Check(s, "ui.avatar.skin.face", s->draft.skinFace));
	wear.Child(Note("ui.avatar.skin.note"));
	const auto relief = [&app, s](bool solid) {
		return [&app, s, solid] {
			s->Do([&app, s, solid] {
				std::vector<CustomVoxelLayer> layers = SkinRelief(s->SkinPixels(app), 64, 64, solid);
				if (layers.empty())
					return s->SetStatus(L("ui.avatar.voxel.error.read"));
				layers.resize(std::min(layers.size(), size_t(8)));
				s->draft.customLayers = std::move(layers);
				s->activeCustomLayer = 0;
				s->SetStatus(L("ui.avatar.skin.relief.done"));
			});
		};
	};
	return Stack({
		Card("ui.avatar.section.skin", IMAGE, std::move(wear)),
		Card("ui.avatar.section.relief", VIEW_IN_AR,
			 ui::Column().Gap(7).Children({
				 Note("ui.avatar.skin.relief.note"),
				 ui::Row().Gap(6).Children({
					 ui::Button(L("ui.avatar.skin.relief.overlay")).Grow().OnClick(relief(false)),
					 ui::Button(L("ui.avatar.skin.relief.full")).Grow().OnClick(relief(true)),
				 }),
			 })),
	});
}

W OutfitPanel(App &app, Studio *s) {
	W body = s->Tab() == 1 ? LayersTab(s) : s->Tab() == 2 ? SocketsTab(s) : s->Tab() == 3 ? SkinTab(app, s) : CatalogTab(s);
	return Stack({Tabs(s, {"ui.avatar.tab.catalog", "ui.avatar.tab.layers", "ui.avatar.tab.sockets", "ui.avatar.tab.skin"}), std::move(body)});
}

// ── Couleurs & effets ───────────────────────────────────────────────────────

W PaletteTab(App &app, Studio *s) {
	W presets = ui::Box().Display(ui::Display::Grid).GridColumns(4).Gap(6);
	for (const PalettePreset &p : PalettePresets())
		presets.Child(ui::Custom([p, label = Name("ui.avatar.preset.", p.id)](sdl3::Canvas &c, const sdl3::FRect &r) {
			const float w = r.w / 5.f;
			for (int i = 0; i < 5; ++i)
				c.FillRect({r.x + w * float(i), r.y, w + 0.5f, r.h - 17.f}, p.colors[size_t(i)]);
			Caption(c, r, label);
		}).Class("avatar-thumb").Height(48).Padding(4).OnButtonLeft([s, id = p.id] { s->Do([s, id] { ApplyPalettePreset(s->draft, id); }); }));
	W roles = ui::Box().Display(ui::Display::Grid).GridColumns(5).Gap(6);
	for (int i = 0; i < int(kPaletteRoles); ++i) {
		const sdl3::Color color = s->draft.palette[size_t(i)].color;
		roles.Child(ui::Custom([color, label = Name("ui.avatar.role.", PaletteRoleId(PaletteRole(i)))](sdl3::Canvas &c, const sdl3::FRect &r) {
			c.FillRoundRect({r.x, r.y, r.w, r.h - 17.f}, 5.f, color);
			Caption(c, r, label);
		}).Class(s->paletteRole == i ? "avatar-thumb selected" : "avatar-thumb").Height(50).Padding(4).OnButtonLeft([s, i] {
			s->paletteRole = i;
			s->hexEdit = ColorToHex(s->draft.palette[size_t(i)].color);
			s->Touch();
		}));
	}
	PaletteEntry &e = s->draft.palette[size_t(s->paletteRole)];
	PaletteEntry *t = &e;
	W edit = ui::Column().Gap(8).Children({
		std::move(roles),
		ColorEditor(app, s, std::format("role{}", s->paletteRole), e.color),
		Field(L("ui.avatar.color.material"), Choice(Names("ui.avatar.mat.", MaterialType::Count, MaterialId), int(e.material), [s, t](int i) {
				  t->material = MaterialType(i);
				  if (t->material == MaterialType::Emissive && t->emission <= 0.f)
					  t->emission = 1.f;
				  s->Touch();
			  })),
		Field(L("ui.avatar.color.pattern"), Choice(Names("ui.avatar.pat.", PatternType::Count, PatternId), int(e.pattern), [s, t](int i) { t->pattern = PatternType(i), s->Touch(); })),
		Slide(s, "ui.avatar.color.roughness", e.roughness, 0.f, 1.f, 0.65f),
	});
	if (e.material == MaterialType::Emissive)
		edit.Child(Slide(s, "ui.avatar.color.emission", e.emission, 0.f, 8.f, 1.f));
	return Stack({
		Card("ui.avatar.section.palettes", STYLE, std::move(presets)),
		Card("ui.avatar.section.palette_role", PALETTE, std::move(edit)),
	});
}

W ColorsPanel(App &app, Studio *s) {
	W body;
	if (s->Tab() == 1) {
		SurfaceFx &fx = s->draft.fx;
		body = Stack({
			Card("ui.avatar.section.style", AUTO_AWESOME,
				 ui::Column().Gap(7).Children({
					 Check(s, "ui.avatar.fx.outline", fx.outline),
					 Check(s, "ui.avatar.fx.celShading", fx.celShading),
					 Check(s, "ui.avatar.fx.dithering", fx.dithering),
				 })),
			Card("ui.avatar.section.dirt", WATER_DROP,
				 ui::Column().Gap(7).Children({
					 Slide(s, "ui.avatar.fx.wear", fx.wear, 0.f, 1.f, 0.f),
					 Check(s, "ui.avatar.fx.mud", fx.mud),
					 Check(s, "ui.avatar.fx.dust", fx.dust),
					 Check(s, "ui.avatar.fx.snow", fx.snow),
					 Check(s, "ui.avatar.fx.dynamic", fx.dynamicDirt),
					 Note("ui.avatar.fx.dynamic.note"),
				 })),
		});
	} else
		body = PaletteTab(app, s);
	return Stack({Tabs(s, {"ui.avatar.tab.palette", "ui.avatar.tab.effects"}), std::move(body)});
}

// ── Sculpteur voxel ─────────────────────────────────────────────────────────

Voxel BrushVoxel(const Studio &s) {
	return {s.voxelColor.r, s.voxelColor.g, s.voxelColor.b, 255, uint8_t(std::clamp(s.voxelMaterial, 0, int(MaterialType::Count) - 1))};
}

void PickVoxelColor(Studio *s, const Voxel &v) {
	if (v.Empty())
		return;
	s->voxelColor = Rgba(v.r, v.g, v.b);
	s->voxelMaterial = v.material;
	s->Touch();
}

/// Sculpture directe dans la vue 3D : clic gauche, l'outil ; clic du milieu, la pipette.
void SculptView(Studio *s, ui::Context &u, bool hovered) {
	CustomVoxelLayer *layer = s->ActiveVoxelLayer();
	s->cursor.reset();
	if (!layer)
		return;
	CustomVoxelGrid &g = layer->grid;
	const float mx = u.MouseX(), my = u.MouseY();
	const bool down = u.MouseDown(sdl3::MouseButton::Left);
	Studio::Stroke &st = s->stroke;
	const bool mirrorX = s->voxelMirrorX, mirrorY = s->voxelMirrorY, mirrorZ = s->voxelMirrorZ;
	if (st.active && st.view3d && !down) {
		if (s->voxelTool == VoxelTool::Line)
			DrawLine(g, st.first, st.last, BrushVoxel(*s), mirrorX, mirrorY, mirrorZ);
		st = {};
		return;
	}
	if (!hovered)
		return;
	const auto solid = s->preview.PickCell(g, mx, my, false), open = s->preview.PickCell(g, mx, my, true);
	const bool inside = s->voxelTool == VoxelTool::Eraser || s->voxelTool == VoxelTool::Fill || s->voxelTool == VoxelTool::Extrude;
	s->cursor = inside ? solid : open;
	if (u.MousePressed(sdl3::MouseButton::Middle) && solid)
		PickVoxelColor(s, g.At((*solid)[0], (*solid)[1], (*solid)[2]));
	const bool pressed = u.MousePressed(sdl3::MouseButton::Left);
	if (!s->cursor || !down || (!pressed && !st.active))
		return;
	const auto [x, y, z] = *s->cursor;
	const Voxel brush = BrushVoxel(*s);
	if (pressed) {
		st = {.active = true, .view3d = true, .first = *s->cursor, .last = *s->cursor, .placed = {}};
		switch (s->voxelTool) {
		case VoxelTool::Fill: FloodFill(g, x, y, z, brush, mirrorX, mirrorY, mirrorZ); return;
		case VoxelTool::Sphere: DrawSphere(g, x, y, z, s->voxelRadius, brush, mirrorX, mirrorY, mirrorZ); return;
		case VoxelTool::Cylinder: DrawCylinder(g, x, y, z, s->voxelRadius, s->voxelRadius * 2 + 1, s->voxelAxis, brush, mirrorX, mirrorY, mirrorZ); return;
		case VoxelTool::Extrude:
			if (open)
				ExtrudeFace(g, *s->cursor, {(*open)[0] - x, (*open)[1] - y, (*open)[2] - z}, u.Shift());
			return;
		default: break;
		}
	}
	const bool moved = std::hypot(mx - s->dragX, my - s->dragY) > 4.f;
	if (s->voxelTool == VoxelTool::Line)
		st.last = *s->cursor;
	else if (s->voxelTool == VoxelTool::Eraser && (pressed || moved))
		SetVoxel(g, x, y, z, {}, mirrorX, mirrorY, mirrorZ);
	else if (s->voxelTool == VoxelTool::Pencil && !(solid && std::ranges::find(st.placed, *solid) != st.placed.end())) {
		SetVoxel(g, x, y, z, brush, mirrorX, mirrorY, mirrorZ);
		st.placed.push_back(*s->cursor);
	}
	if (pressed || moved)
		s->dragX = mx, s->dragY = my;
}

int SliceCount(const CustomVoxelGrid &g, int axis) { return axis == 0 ? g.sx : axis == 1 ? g.sy : g.sz; }

/// Tranche 2D : mêmes outils que la vue 3D, plus précis pour les détails internes.
void SliceEditor(Studio *s, ui::Context &u) {
	CustomVoxelLayer *layer = s->ActiveVoxelLayer();
	const sdl3::FRect area = u.Remaining();
	if (!layer || area.w < 8.f)
		return;
	sdl3::Canvas &c = u.Canvas();
	CustomVoxelGrid &g = layer->grid;
	g.EnsureSize();
	const int axis = s->voxelAxis, dim = SliceCount(g, axis);
	const int nu = axis == 0 ? g.sy : g.sx, nv = axis == 2 ? g.sy : g.sz;
	s->voxelSlice = std::clamp(s->voxelSlice, 0, dim - 1);
	const int slice = s->voxelSlice;
	const float cell = std::min(area.w / float(nu), area.h / float(nv));
	const sdl3::FRect grid{area.x + (area.w - cell * float(nu)) * 0.5f, area.y + (area.h - cell * float(nv)) * 0.5f, cell * float(nu), cell * float(nv)};
	const auto rect = [&](int uu, int vv) { return sdl3::FRect{grid.x + float(uu) * cell, grid.y + float(vv) * cell, cell, cell}; };
	c.FillRect(grid, Rgba(12, 16, 24));
	int x = 0, y = 0, z = 0;
	for (int v = 0; v < nv; ++v)
		for (int w = 0; w < nu; ++w)
			if (SliceToCell(g, axis, slice, w, v, x, y, z))
				if (const Voxel &vx = g.At(x, y, z); !vx.Empty())
					c.FillRect(rect(w, v), Rgba(vx.r, vx.g, vx.b));
	if (s->showVoxelGrid && cell > 5.f) {
		for (int i = 0; i <= nu; ++i)
			c.Line(grid.x + float(i) * cell, grid.y, grid.x + float(i) * cell, grid.Bottom(), Rgba(255, 255, 255, 26), 1.f);
		for (int i = 0; i <= nv; ++i)
			c.Line(grid.x, grid.y + float(i) * cell, grid.Right(), grid.y + float(i) * cell, Rgba(255, 255, 255, 26), 1.f);
	}
	const ui::Context::Interaction it = u.Interact(u.MakeId("##voxel_slice"), grid);
	const bool over = it.hovered && grid.Contains(u.MouseX(), u.MouseY());
	const int hu = std::clamp(int((u.MouseX() - grid.x) / cell), 0, nu - 1), hv = std::clamp(int((u.MouseY() - grid.y) / cell), 0, nv - 1);
	const bool cellOk = SliceToCell(g, axis, slice, hu, hv, x, y, z);
	const bool mirrorX = s->voxelMirrorX, mirrorY = s->voxelMirrorY, mirrorZ = s->voxelMirrorZ;
	Studio::Stroke &st = s->stroke;
	const Voxel brush = BrushVoxel(*s);
	const bool line = s->voxelTool == VoxelTool::Line;
	if (over && cellOk) {
		c.StrokeRect(rect(hu, hv), Rgba(255, 255, 255, 200), 1.5f);
		if (u.WheelY() != 0.f) {
			s->voxelSlice = std::clamp(slice + (u.WheelY() > 0.f ? 1 : -1), 0, dim - 1);
			s->Touch();
		}
		if (u.MousePressed(sdl3::MouseButton::Middle))
			PickVoxelColor(s, g.At(x, y, z));
	}
	if (st.active && !st.view3d && line)
		c.Line(rect(st.first[0], st.first[1]).x + cell * 0.5f, rect(st.first[0], st.first[1]).y + cell * 0.5f, rect(hu, hv).x + cell * 0.5f, rect(hu, hv).y + cell * 0.5f, s->voxelColor,
			   std::max(2.f, cell * 0.4f));
	const bool left = u.MouseDown(sdl3::MouseButton::Left), right = u.MouseDown(sdl3::MouseButton::Right);
	const bool pressed = u.MousePressed(sdl3::MouseButton::Left) || u.MousePressed(sdl3::MouseButton::Right);
	if (st.active && !st.view3d) {
		if (!left && !right) {
			if (line)
				DrawLineSlice(g, axis, slice, st.first[0], st.first[1], hu, hv, brush, mirrorX, mirrorY, mirrorZ);
			st = {};
			return;
		}
		if (s->voxelTool == VoxelTool::Pencil || s->voxelTool == VoxelTool::Eraser || right)
			DrawLineSlice(g, axis, slice, st.last[0], st.last[1], hu, hv, right || s->voxelTool == VoxelTool::Eraser ? Voxel{} : brush, mirrorX, mirrorY, mirrorZ);
		st.last = {hu, hv, slice};
	} else if (over && cellOk && pressed) {
		st = {.active = !(line && right), .view3d = false, .first = {hu, hv, slice}, .last = {hu, hv, slice}, .placed = {}};
		if (right)
			return;
		switch (s->voxelTool) {
		case VoxelTool::Fill: FloodFillSlice(g, axis, slice, hu, hv, brush, mirrorX, mirrorY, mirrorZ); break;
		case VoxelTool::Sphere: DrawSphere(g, x, y, z, s->voxelRadius, brush, mirrorX, mirrorY, mirrorZ); break;
		case VoxelTool::Cylinder: DrawCylinder(g, x, y, z, s->voxelRadius, 3, axis, brush, mirrorX, mirrorY, mirrorZ); break;
		case VoxelTool::Extrude: // recopie la tranche dans la suivante, puis s'y place
			if (slice + 1 < dim) {
				ExtrudeSlice(g, axis, slice, slice + 1, {}, mirrorX, mirrorY, mirrorZ);
				s->voxelSlice = slice + 1;
			}
			break;
		default: break;
		}
	}
}

W SculptTab(Studio *s) {
	static constexpr struct {
		const char *key;
		Icon icon;
	} kTools[] = {{"ui.avatar.voxel.tool.pencil", EDIT},	{"ui.avatar.voxel.tool.eraser", BACKSPACE},	  {"ui.avatar.voxel.tool.fill", FORMAT_COLOR_FILL},
				  {"ui.avatar.voxel.tool.line", SHOW_CHART}, {"ui.avatar.voxel.tool.sphere", CIRCLE},	  {"ui.avatar.voxel.tool.cylinder", VIEW_IN_AR},
				  {"ui.avatar.voxel.tool.extrude", OPEN_IN_FULL}};
	CustomVoxelLayer *layer = s->ActiveVoxelLayer();
	if (!layer)
		return ui::Column().Gap(10).Children({
			ui::EmptyState(Ico(VIEW_IN_AR), L("ui.avatar.voxel.no_layer"), L("ui.avatar.voxel.no_layer.hint")),
			ui::PrimaryButton(L("ui.avatar.voxel.new")).AlignSelf(ui::Align::Center).OnClick([s] { s->Do([s] { s->AddVoxelLayer(); }); }),
		});
	W tools = ui::Row().Gap(4).Wrap();
	for (int i = 0; i < int(VoxelTool::Count); ++i)
		tools.Child(ui::ToolButton(Ico(kTools[i].icon)).Width(46).Height(36).Tooltip(L(kTools[i].key)).Selected(s->voxelTool == VoxelTool(i)).OnClick([s, i] { s->voxelTool = VoxelTool(i), s->Touch(); }));
	W brush = ui::Column().Gap(8).Children({
		std::move(tools),
		ui::Label(L(kTools[int(s->voxelTool)].key)).Bold().FontSize(12.f),
		ui::Row().Gap(10).Children({Check(s, "ui.avatar.voxel.mirror_x", s->voxelMirrorX), Check(s, "ui.avatar.voxel.mirror_y", s->voxelMirrorY), Check(s, "ui.avatar.voxel.mirror_z", s->voxelMirrorZ)}),
	});
	if (s->voxelTool == VoxelTool::Sphere || s->voxelTool == VoxelTool::Cylinder) {
		W radius = ui::Row().Gap(4);
		for (int r = 0; r <= 6; ++r)
			radius.Child(Chip(std::to_string(r * 2 + 1), s->voxelRadius == r, [s, r] { s->voxelRadius = r, s->Touch(); }));
		brush.Child(Field(L("ui.avatar.voxel.diameter"), std::move(radius)));
	}
	W color = ui::Column().Gap(8).Children({
		ui::ColorPicker("avatar_voxel_color", s->voxelColor, 130.f),
		Field(L("ui.avatar.voxel.material"), Choice(Names("ui.avatar.mat.", MaterialType::Count, MaterialId), s->voxelMaterial, [s](int i) { s->voxelMaterial = i, s->Touch(); })),
	});
	W axes = ui::Row().Gap(5).AlignItems(ui::Align::Center);
	static constexpr const char *kAxes[] = {"ui.avatar.voxel.axis_x", "ui.avatar.voxel.axis_y", "ui.avatar.voxel.axis_z"};
	for (int i = 0; i < 3; ++i)
		axes.Child(Chip(L(kAxes[i]), s->voxelAxis == i, [s, i] {
			s->voxelAxis = i;
			if (CustomVoxelLayer *l = s->ActiveVoxelLayer())
				s->voxelSlice = SliceCount(l->grid, i) / 2;
			s->Touch();
		}));
	const int dim = SliceCount(layer->grid, s->voxelAxis);
	const auto step = [s, dim](int d) { return [s, dim, d] { s->voxelSlice = std::clamp(s->voxelSlice + d, 0, dim - 1), s->Touch(); }; };
	axes.Child(ui::Spacer());
	axes.Child(RowTool(CHEVRON_LEFT, "ui.avatar.voxel.previous_slice", step(-1), s->voxelSlice <= 0));
	axes.Child(ui::Label(std::format("{} / {}", std::min(s->voxelSlice, dim - 1) + 1, dim)).Width(58).TextAlign(ui::TextAlign::Center));
	axes.Child(RowTool(CHEVRON_RIGHT, "ui.avatar.voxel.next_slice", step(1), s->voxelSlice >= dim - 1));
	return Stack({
		Card("ui.avatar.section.voxel_tools", BRUSH, std::move(brush)),
		Card("ui.avatar.voxel.color", PALETTE, std::move(color)),
		Card("ui.avatar.section.voxel_grid", GRID_ON,
			 ui::Column().Gap(8).Children({
				 std::move(axes),
				 ui::Custom([s](ui::Context &u) { SliceEditor(s, u); }).Height(300),
				 ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({
					 Check(s, "ui.avatar.voxel.show_grid", s->showVoxelGrid),
					 ui::Spacer(),
					 ui::Button(L("ui.avatar.voxel.clear")).Class("small").OnClick([s] {
						 s->Do([s] {
							 if (CustomVoxelLayer *l = s->ActiveVoxelLayer())
								 l->grid.Clear();
						 });
					 }),
				 }),
				 Note("ui.avatar.voxel.ready"),
			 })),
	});
}

W VoxelLayersTab(Studio *s) {
	std::vector<CustomVoxelLayer> &all = s->draft.customLayers;
	W list = ui::Column().Gap(4);
	for (int i = 0; i < int(all.size()); ++i) {
		CustomVoxelLayer *l = &all[size_t(i)];
		list.Child(ListRow(ui::TrF("ui.avatar.voxel.layer_row", l->name, l->grid.Count()), i == s->activeCustomLayer, [s, i] { s->activeCustomLayer = i, s->FocusCamera(), s->Touch(); },
						   {
							   RowTool(l->visible ? VISIBILITY : VISIBILITY_OFF, "ui.avatar.voxel.visible", [s, l] { l->visible = !l->visible, s->Touch(); }),
							   RowTool(CONTENT_COPY, "ui.avatar.voxel.duplicate", [s, i] {
								   s->Do([s, i] {
									   if (s->draft.customLayers.size() < 8) {
										   CustomVoxelLayer copy = s->draft.customLayers[size_t(i)];
										   s->draft.customLayers.insert(s->draft.customLayers.begin() + i + 1, std::move(copy));
									   }
								   });
							   }, all.size() >= 8),
							   RowTool(DELETE, "ui.avatar.voxel.delete", [s, i] { s->Do([s, i] { s->draft.customLayers.erase(s->draft.customLayers.begin() + i); }); }),
						   }));
	}
	list.Child(ui::Button(L("ui.avatar.voxel.new")).Icon(Ico(ADD)).Disabled(all.size() >= 8).OnClick([s] { s->Do([s] { s->AddVoxelLayer(); }); }));
	W out = Stack({Card("ui.avatar.section.voxel_layers", LAYERS, std::move(list))});
	CustomVoxelLayer *l = s->ActiveVoxelLayer();
	if (!l)
		return out;
	CustomVoxelGrid &g = l->grid;
	W sizes = ui::Row().Wrap().Gap(4), details = ui::Row().Gap(4);
	for (int n : {8, 12, 16, 24, 32})
		sizes.Child(Chip(std::to_string(n), g.sx == n && g.sy == n && g.sz == n, [s, n] {
			s->Do([s, n] {
				if (CustomVoxelLayer *a = s->ActiveVoxelLayer())
					a->grid.Resize(n, n, n);
				s->voxelSlice = n / 2;
			});
		}));
	for (int n : {1, 2, 4})
		details.Child(Chip(std::format("{}×", n), g.subVoxel == n, [s, n] {
			s->Do([s, n] {
				if (CustomVoxelLayer *a = s->ActiveVoxelLayer())
					a->grid.subVoxel = n;
			});
		}));
	out.Child(Card("ui.avatar.section.voxel_layer", TUNE,
				   ui::Column().Gap(7).Children({
					   Field(L("ui.avatar.voxel.name"), ui::LineEdit().Id("avatar_voxel_name").Bind(l->name)),
					   Field(L("ui.avatar.voxel.anchor"), Choice(Names("ui.avatar.anchor.", BodyAnchor::Count, BodyAnchorId), int(g.anchor), [s](int i) {
								 if (CustomVoxelLayer *a = s->ActiveVoxelLayer())
									 a->grid.anchor = BodyAnchor(i), s->FocusCamera(), s->Touch();
							 })),
					   Field(L("ui.avatar.voxel.grid_size"), std::move(sizes)),
					   Field(L("ui.avatar.voxel.detail"), std::move(details)),
					   Slide(s, "ui.avatar.voxel.offset_x", g.offset[0], -1.f, 1.f, 0.f),
					   Slide(s, "ui.avatar.voxel.offset_y", g.offset[1], -1.f, 1.f, 0.f),
					   Slide(s, "ui.avatar.voxel.offset_z", g.offset[2], -1.f, 1.f, 0.f),
					   Check(s, "ui.avatar.layer.hideBody", l->hideBody),
					   Check(s, "ui.avatar.voxel.hide_body", s->voxelHideBody),
					   Note("ui.avatar.voxel.hide_body.note"),
				   })));
	return out;
}

/// Boutons de fichier : boîte de dialogue du système, ou chemin écrit à la main.
W FileRow(Studio *s, std::string &path, std::string_view placeholder, std::initializer_list<std::pair<const char *, FileTask>> tasks) {
	W row = ui::Row().Gap(6);
	for (const auto &[key, task] : tasks)
		row.Child(ui::Button(L(key)).Grow().OnClick([s, task, p = &path] { s->RunFile(task, *p); }));
	return ui::Column().Gap(6).Children({std::move(row), ui::LineEdit().Bind(path).Placeholder(L(placeholder)), Note("ui.avatar.file.note")});
}

W VoxelFilesTab(Studio *s) {
	W sizes = ui::Row().Wrap().Gap(4);
	for (int n : {8, 12, 16, 24, 32})
		sizes.Child(Chip(std::to_string(n), s->importSize == n, [s, n] { s->importSize = n, s->Touch(); }));
	return Stack({Card("ui.avatar.section.import_export", FOLDER_OPEN,
					   ui::Column().Gap(8).Children({
						   FileRow(s, s->voxelPath, "ui.avatar.voxel.path.placeholder", {{"ui.avatar.voxel.import", FileTask::ImportVoxels}, {"ui.avatar.voxel.export", FileTask::ExportVoxels}}),
						   Field(L("ui.avatar.voxel.import_size"), std::move(sizes)),
						   Note("ui.avatar.voxel.formats"),
					   }))});
}

W VoxelsPanel(Studio *s) {
	W body = s->Tab() == 1 ? VoxelLayersTab(s) : s->Tab() == 2 ? VoxelFilesTab(s) : SculptTab(s);
	return Stack({Tabs(s, {"ui.avatar.tab.sculpt", "ui.avatar.tab.voxel_layers", "ui.avatar.tab.files"}), std::move(body)});
}

// ── Garde-robe ──────────────────────────────────────────────────────────────

W OutfitsTab(App &app, Studio *s) {
	std::vector<Tile> tiles;
	for (size_t i = 0; i < s->library.outfits.size(); ++i) {
		const OutfitData &o = s->library.outfits[i];
		tiles.push_back({.id = std::format("outfit/{}", i),
						 .label = OutfitLabel(o.name),
						 .selected = s->outfitName == o.name,
						 .pick = [s, name = o.name] { s->outfitName = name, s->Touch(); },
						 .look = [s, i] { return i < s->library.outfits.size() ? s->library.outfits[i].appearance : Appearance{}; },
						 .key = AppearanceHash(o.appearance),
						 .focus = PreviewFocus::Body,
						 .onlyPart = {},
						 .onlySocket = {},
						 .tooltip = {}});
	}
	const auto find = [s] { return std::ranges::find(s->library.outfits, s->outfitName, &OutfitData::name); };
	const bool known = find() != s->library.outfits.end();
	const auto load = [s, find](bool clothesOnly) {
		return [s, find, clothesOnly] {
			s->Do([s, find, clothesOnly] {
				const auto it = find();
				if (it == s->library.outfits.end())
					return;
				Appearance next = it->appearance;
				if (clothesOnly) { // le corps, le visage et la peau restent ceux du joueur
					Appearance keep = s->draft;
					keep.layers = std::move(next.layers);
					keep.sockets = std::move(next.sockets);
					for (PaletteRole r : {PaletteRole::Primary, PaletteRole::Secondary, PaletteRole::Accent, PaletteRole::Metal, PaletteRole::Cloth, PaletteRole::Leather, PaletteRole::Glow})
						keep.palette[size_t(r)] = next.palette[size_t(r)];
					next = std::move(keep);
				}
				next.name = s->draft.name;
				s->draft = std::move(next);
				s->selectedLayerId.clear();
				s->SetStatus(ui::TrArg(L("ui.avatar.outfit.loaded"), OutfitLabel(s->outfitName)));
			});
		};
	};
	return Stack({Card("ui.avatar.section.outfits", CHECKROOM,
					   ui::Column().Gap(8).Children({
						   Tiles(s, std::move(tiles), 4, 112.f),
						   ui::Row().Gap(6).Children({
							   ui::PrimaryButton(L("ui.avatar.outfit.load")).Grow().Disabled(!known).OnClick(load(false)),
							   ui::Button(L("ui.avatar.outfit.load_clothes")).Grow().Disabled(!known).OnClick(load(true)),
							   RowTool(DELETE, "ui.avatar.outfit.delete", [&app, s, find] {
								   s->Do([&app, s, find] {
									   if (const auto it = find(); it != s->library.outfits.end())
										   s->library.outfits.erase(it);
									   s->SaveLibraryFile(app);
								   });
							   }, !known),
						   }),
						   ui::Row().Gap(6).Children({
							   ui::LineEdit().Id("avatar_outfit_name").Bind(s->outfitName).Placeholder(L("ui.avatar.outfit.name.placeholder")).Grow().OnEdited([s] { s->Touch(); }),
							   ui::Button(L("ui.avatar.outfit.save")).OnClick([&app, s, find] {
								   s->Do([&app, s, find] {
									   if (s->outfitName.empty())
										   s->outfitName = L("ui.avatar.outfit.unnamed");
									   if (const auto it = find(); it != s->library.outfits.end())
										   it->appearance = s->draft;
									   else
										   s->library.outfits.push_back({s->outfitName, s->draft});
									   s->SaveLibraryFile(app);
									   s->SetStatus(ui::TrArg(L("ui.avatar.outfit.saved"), OutfitLabel(s->outfitName)));
								   });
							   }),
						   }),
					   }))});
}

uint64_t NextSeed(const Studio &s) {
	if (!s.randomSeedText.empty())
		return core::HashString(s.randomSeedText);
	return sdl3::GetTicksMS() * 0x9e3779b97f4a7c15ull ^ AppearanceHash(s.draft);
}

W RandomTab(Studio *s) {
	W themes = ui::Row().Wrap().Gap(5);
	for (int i = 0; i < int(kRandomThemes.size()); ++i)
		themes.Child(Chip(Name("ui.avatar.theme.", kRandomThemes[size_t(i)]), s->randomTheme == i, [s, i] { s->randomTheme = i, s->Touch(); }));
	return Stack({Card("ui.avatar.section.randomizer", CASINO,
					   ui::Column().Gap(8).Children({
						   std::move(themes),
						   ui::LineEdit().Id("avatar_seed").Bind(s->randomSeedText).Placeholder(L("ui.avatar.random.seed.placeholder")),
						   ui::PrimaryButton(L("ui.avatar.random.generate")).OnClick([s] { s->Do([s] { s->Randomize(NextSeed(*s), kRandomThemes[size_t(s->randomTheme)]); }); }),
						   Note("ui.avatar.random.note"),
					   }))});
}

W ShareTab(Studio *s) {
	return Stack({
		Card("ui.avatar.section.share", SHARE,
			 ui::Column().Gap(8).Children({
				 ui::Row().Gap(6).Children({
					 ui::PrimaryButton(L("ui.avatar.share.copy")).Grow().OnClick([s] {
						 s->Do([s] {
							 s->shareText = EncodeShareCode(s->draft);
							 SDL_SetClipboardText(s->shareText.c_str());
							 s->SetStatus(L("ui.avatar.share.copied"));
						 });
					 }),
					 ui::Button(L("ui.avatar.share.paste")).Grow().OnClick([s] {
						 s->Do([s] {
							 char *text = SDL_GetClipboardText();
							 s->shareText = text ? text : "";
							 SDL_free(text);
							 s->Import(DecodeShareCode(s->shareText));
						 });
					 }),
				 }),
				 ui::LineEdit().Id("avatar_share").Bind(s->shareText).Placeholder(L("ui.avatar.share.code.placeholder")).OnSubmit([s] { s->Do([s] { s->Import(DecodeShareCode(s->shareText)); }); }),
				 Note("ui.avatar.share.note"),
			 })),
		Card("ui.avatar.section.look_files", FOLDER_OPEN,
			 FileRow(s, s->filePath, "ui.avatar.share.file.placeholder",
					 {{"ui.avatar.share.import_file", FileTask::ImportLook}, {"ui.avatar.share.export_json", FileTask::ExportJson}, {"ui.avatar.share.export_png", FileTask::ExportPng}})),
	});
}

W BudgetTab(App &app, Studio *s) {
	const ui::Theme &th = app.Ui().Style();
	const Validation &v = s->CurrentValidation();
	const BudgetLimits limits;
	W bars = ui::Column().Gap(8);
	const auto bar = [&](const char *key, int value, int max) {
		const float k = float(value) / float(max);
		bars.Child(ui::Column().Gap(3).Children({
			ui::Row().Children({ui::Label(L(key)).FontSize(12.f).Grow(), ui::Label(std::format("{} / {}", value, max)).FontSize(12.f).Color(k > 1.f ? th.danger : k > 0.75f ? th.warning : th.text)}),
			ui::ProgressBar(std::min(k, 1.f)).Height(6),
		}));
	};
	bar("ui.avatar.stat.voxels", v.stats.activeVoxels, limits.maxActiveVoxels);
	bar("ui.avatar.stat.triangles", v.stats.triangles, limits.maxTriangles);
	bar("ui.avatar.stat.layers", v.stats.layers, limits.maxLayers);
	bar("ui.avatar.stat.appendices", v.stats.appendices, limits.maxAppendices);
	bar("ui.avatar.stat.shapes", v.stats.shapes, limits.maxShapes);
	bar("ui.avatar.stat.emitters", v.stats.emitters, limits.maxEmitters);
	W report = ui::Column().Gap(5);
	if (v.errors.empty() && v.warnings.empty())
		report.Child(ui::Label(L("ui.avatar.validation.ok")).Color(th.success));
	for (const std::string &e : v.errors)
		report.Child(ui::Label("✕ " + Name("ui.", e)).Color(th.danger).WordWrap());
	for (const std::string &w : v.warnings)
		report.Child(ui::Label("! " + Name("ui.", w)).Color(th.warning).WordWrap());
	report.Child(Note("ui.avatar.validation.note"));
	return Stack({Card("ui.avatar.section.budget", SPEED, std::move(bars)), Card("ui.avatar.section.validation", CHECK_CIRCLE, std::move(report))});
}

W WardrobePanel(App &app, Studio *s) {
	W body = s->Tab() == 1 ? RandomTab(s) : s->Tab() == 2 ? ShareTab(s) : s->Tab() == 3 ? BudgetTab(app, s) : OutfitsTab(app, s);
	return Stack({Tabs(s, {"ui.avatar.tab.outfits", "ui.avatar.tab.random", "ui.avatar.tab.share", "ui.avatar.tab.budget"}), std::move(body)});
}

// ── Barre supérieure, rail, vue et barre de vue ─────────────────────────────

W TopBar(App &app, Studio *s) {
	const ui::Theme &th = app.Ui().Style();
	const Validation &v = s->CurrentValidation();
	const BudgetLimits limits;
	const float load = std::max({float(v.stats.activeVoxels) / float(limits.maxActiveVoxels), float(v.stats.triangles) / float(limits.maxTriangles), float(v.stats.layers) / float(limits.maxLayers)});
	const sdl3::Color tone = !v.errors.empty() ? th.danger : load > 0.75f ? th.warning : th.accent;
	const auto reset = [s](std::function<Appearance()> make) {
		return [s, make] {
			s->Do([s, make] {
				Appearance next = make();
				next.name = s->draft.name;
				if (next.baseSkin.empty())
					next.baseSkin = s->draft.baseSkin;
				s->draft = std::move(next);
				s->selectedLayerId.clear();
			});
		};
	};
	std::vector<ui::MenuItem> imports{{.label = L("ui.avatar.menu.paste_code"), .shortcut = {}, .radioGroup = {}, .action = [s] {
										   s->Do([s] {
											   char *text = SDL_GetClipboardText();
											   s->shareText = text ? text : "";
											   SDL_free(text);
											   s->Import(DecodeShareCode(s->shareText));
										   });
									   }},
									  {.label = L("ui.avatar.menu.import_file"), .shortcut = {}, .radioGroup = {}, .action = [s] { s->RunFile(FileTask::ImportLook, {}); }},
									  {.label = L("ui.avatar.menu.import_voxels"), .shortcut = {}, .radioGroup = {}, .action = [s] { s->Do([s] {
										   s->Select(StudioCategory::Voxels, 2);
										   s->RunFile(FileTask::ImportVoxels, {});
									   }); }}};
	std::vector<ui::MenuItem> exports{{.label = L("ui.avatar.menu.copy_code"), .shortcut = {}, .radioGroup = {}, .action = [&app, s] {
										   s->shareText = EncodeShareCode(s->draft);
										   SDL_SetClipboardText(s->shareText.c_str());
										   app.Ui().Notify(L("ui.avatar.share.copied"));
									   }},
									  {.label = L("ui.avatar.menu.export_json"), .shortcut = {}, .radioGroup = {}, .action = [s] { s->RunFile(FileTask::ExportJson, {}); }},
									  {.label = L("ui.avatar.menu.export_png"), .shortcut = {}, .radioGroup = {}, .action = [s] { s->RunFile(FileTask::ExportPng, {}); }}};
	std::vector<ui::MenuItem> resets{{.label = L("ui.avatar.menu.reset_applied"), .shortcut = {}, .radioGroup = {}, .action = reset([s] { return s->applied; })},
									 {.label = L("ui.avatar.menu.reset_default"), .shortcut = {}, .radioGroup = {}, .action = reset([] { return DefaultAppearance(); })},
									 {.label = L("ui.avatar.menu.reset_skin"), .shortcut = {}, .radioGroup = {}, .action = reset([s] { return SkinAppearance(s->draft.baseSkin); })}};
	return ui::Row().Class("avatar-topbar").Height(54).Padding(8).Gap(8).AlignItems(ui::Align::Center).Children({
		ui::ToolButton(Ico(ARROW_BACK)).Tooltip(L("ui.avatar.back")).OnClick([&app, s] {
			s->Cancel(app);
			app.screen = app.skinReturn;
		}),
		ui::Label(L("ui.avatar.studio.title")).Bold().FontSize(15.f).Color(th.accent),
		ui::LineEdit().Id("avatar_name").Bind(s->draft.name).Placeholder(L("ui.avatar.name.placeholder")).Width(180),
		ui::Spacer(),
		ui::Badge(ui::TrF("ui.avatar.budget.badge", v.stats.activeVoxels, v.stats.triangles, v.stats.emitters), tone).Tooltip(L("ui.avatar.budget.tooltip")),
		ui::Button(L("ui.avatar.randomize")).Icon(Ico(CASINO)).Tooltip(L("ui.avatar.randomize.tooltip")).OnClick([s] {
			s->Do([s] { s->Randomize(NextSeed(*s), kRandomThemes[size_t(s->randomTheme)]); });
		}),
		ui::Button(L("ui.avatar.import")).Icon(Ico(FILE_DOWNLOAD)).DropMenu(std::move(imports)),
		ui::Button(L("ui.avatar.export")).Icon(Ico(FILE_UPLOAD)).DropMenu(std::move(exports)),
		ui::Button(L("ui.avatar.reset")).Icon(Ico(RESTART_ALT)).DropMenu(std::move(resets)),
		ui::PrimaryButton(L("ui.avatar.apply")).Icon(Ico(CHECK)).OnClick([&app, s] {
			if (s->Apply(app))
				app.screen = app.skinReturn;
		}),
	});
}

W Rail(Studio *s) {
	static constexpr struct {
		Icon icon;
		const char *shortKey, *key;
	} kItems[] = {{STRAIGHTEN, "ui.avatar.rail.morphology", "ui.avatar.cat.morphology"}, {FACE, "ui.avatar.rail.face", "ui.avatar.cat.face"},
				  {CHECKROOM, "ui.avatar.rail.outfit", "ui.avatar.cat.outfit"},			 {PALETTE, "ui.avatar.rail.colors", "ui.avatar.cat.colors"},
				  {VIEW_IN_AR, "ui.avatar.rail.voxels", "ui.avatar.cat.voxels"},			 {STYLE, "ui.avatar.rail.wardrobe", "ui.avatar.cat.wardrobe"}};
	W rail = ui::Column().Class("avatar-rail").Width(92).Gap(4).Padding(6);
	for (int i = 0; i < int(StudioCategory::Count); ++i)
		rail.Child(ui::Column()
					   .Class(s->category == StudioCategory(i) ? "avatar-rail-item selected" : "avatar-rail-item")
					   .Height(62)
					   .Gap(3)
					   .Justify(ui::Justify::Center)
					   .AlignItems(ui::Align::Center)
					   .Tooltip(L(kItems[i].key))
					   .OnButtonLeft([s, i] { s->Do([s, i] { s->Select(StudioCategory(i)); }); })
					   .Children({
						   ui::ImageView(Ico(kItems[i].icon)).Width(24).Height(24).PassThrough(),
						   ui::Label(L(kItems[i].shortKey)).FontSize(11.f).TextAlign(ui::TextAlign::Center).PassThrough(),
					   }));
	return rail;
}

W Viewport(App &app, Studio *s) {
	return ui::Custom([&app, s](ui::Context &u) {
		const sdl3::FRect area = u.Remaining();
		if (area.w < 16.f || area.h < 16.f)
			return;
		const ui::Context::Interaction it = u.Interact(u.MakeId("##avatar_view"), area);
		const float mx = u.MouseX(), my = u.MouseY();
		const bool sculpt = s->category == StudioCategory::Voxels && s->Tab() == 0;
		// Rotation : clic gauche (droit pendant la sculpture) ; déplacement : clic droit ou Maj.
		const bool left = u.MouseDown(sdl3::MouseButton::Left), right = u.MouseDown(sdl3::MouseButton::Right), middle = u.MouseDown(sdl3::MouseButton::Middle);
		const bool starts = it.hovered && (u.MousePressed(sdl3::MouseButton::Right) || (!sculpt && (u.MousePressed(sdl3::MouseButton::Left) || u.MousePressed(sdl3::MouseButton::Middle))));
		static float lastX = 0.f, lastY = 0.f;
		if (starts) {
			s->dragging = true;
			s->spin = 0.f;
			lastX = mx, lastY = my;
		} else if (s->dragging && !(right || (!sculpt && (left || middle))))
			s->dragging = false;
		if (s->dragging) {
			const float dx = mx - lastX, dy = my - lastY;
			lastX = mx, lastY = my;
			if (u.Shift() || middle || (right && !sculpt)) {
				s->camera.panX += dx;
				s->camera.panY += dy;
				s->spin = 0.f;
			} else {
				s->camera.yaw += dx * 0.012f;
				s->camera.pitch = std::clamp(s->camera.pitch + dy * 0.008f, -0.9f, 1.2f);
				s->spin = u.Dt() > 0.f ? std::clamp(dx * 0.012f / u.Dt(), -8.f, 8.f) : 0.f;
			}
		}
		if (it.doubleClicked && !sculpt)
			s->FocusCamera();
		if (it.hovered && u.WheelY() != 0.f)
			s->camera.zoom = std::clamp(s->camera.zoom * std::pow(1.1f, u.WheelY()), 0.4f, 5.f);
		const bool over = area.Contains(mx, my);
		s->lookX = over ? std::clamp((mx - area.Center().x) / (area.w * 0.5f), -1.f, 1.f) : 0.f;
		s->lookY = over ? std::clamp((area.Center().y - my) / (area.h * 0.5f), -1.f, 1.f) : 0.f;
		if (sculpt)
			SculptView(s, u, it.hovered || (s->stroke.active && over));

		PreviewSettings ps;
		ps.pose = sculpt ? PreviewPose::Idle : s->pose;
		ps.light = s->light;
		ps.gridBackground = s->gridBackground;
		ps.gameplayPreview = s->gameplayPreview;
		ps.time = sculpt ? 0.f : s->animTime; // la sculpture vise un corps immobile
		ps.expression = s->CurrentExpression();
		ps.skin = s->SkinPixels(app);
		ps.hideBody = s->category == StudioCategory::Voxels && s->voxelHideBody;
		ps.deploy = s->pose == PreviewPose::Fly ? 1.f : 0.25f;
		if (const CustomVoxelLayer *layer = sculpt ? s->ActiveVoxelLayer() : nullptr) {
			ps.gridBox = &layer->grid;
			ps.cursor = s->cursor;
		}
		s->preview.Draw(u.Canvas(), s->draft, area, s->camera, ps);
		sdl3::Canvas &c = u.Canvas();
		const std::string expression = ui::TrArg(L("ui.avatar.expression.current"), Name("ui.avatar.expression.", ExpressionId(ps.expression.expression)));
		const auto pill = [&](float x, float y, const std::string &text, sdl3::Color ink) { // lisible aussi sur le personnage
			c.FillRoundRect({x - 6.f, y - 3.f, c.MeasureText(text, 12.f) + 12.f, 21.f}, 6.f, Rgba(12, 15, 22, 170));
			c.Text(x, y, text, ink, 12.f);
		};
		pill(area.x + 14.f, area.y + 12.f, expression, Rgba(228, 234, 245, 220));
		if (!s->statusMessage.empty())
			pill(area.Right() - 16.f - c.MeasureText(s->statusMessage, 12.f), area.y + 12.f, s->statusMessage, Rgba(170, 205, 255));
		if (s->gameplayPreview)
			pill(area.x + 14.f, area.y + 38.f, L("ui.avatar.gameplay_label"), Rgba(255, 202, 130));
		pill(area.x + 14.f, area.Bottom() - 26.f, L(sculpt ? "ui.avatar.viewport.sculpt_hint" : "ui.avatar.viewport.hint"), Rgba(210, 218, 232, 190));
	}).Grow();
}

W ViewBar(Studio *s) {
	W bar = ui::Row().Class("avatar-viewbar").Wrap().Justify(ui::Justify::Center).Padding(6).Gap(5).AlignItems(ui::Align::Center);
	static constexpr const char *kPoses[] = {"ui.avatar.pose.idle", "ui.avatar.pose.run", "ui.avatar.pose.attack", "ui.avatar.pose.sit", "ui.avatar.pose.wave", "ui.avatar.pose.fly"};
	static constexpr const char *kLights[] = {"ui.avatar.light.neutral", "ui.avatar.light.night", "ui.avatar.light.neon", "ui.avatar.light.biome"};
	const auto divider = [&] { bar.Child(ui::Separator().Vertical().Height(22)); };
	for (int i = 0; i < int(PreviewPose::Count); ++i)
		bar.Child(Chip(L(kPoses[i]), s->pose == PreviewPose(i), [s, i] { s->pose = PreviewPose(i), s->Touch(); }));
	divider();
	bar.Child(ui::ComboBox().Options({L(kLights[0]), L(kLights[1]), L(kLights[2]), L(kLights[3])}).SelectedIndex(int(s->light)).Width(108).Tooltip(L("ui.avatar.light")).OnIndexChanged([s](int i) {
		s->light = StudioLight(i), s->Touch();
	}));
	bar.Child(ui::ToolButton(Ico(GRID_ON)).Class(s->gridBackground ? "selected" : "").Tooltip(L("ui.avatar.toggle.grid")).OnClick([s] { s->gridBackground = !s->gridBackground, s->Touch(); }));
	bar.Child(Chip(L("ui.avatar.toggle.gameplay"), s->gameplayPreview, [s] { s->gameplayPreview = !s->gameplayPreview, s->Touch(); }));
	const bool sculpt = s->category == StudioCategory::Voxels;
	const bool symmetric = sculpt ? s->voxelMirrorX : !s->draft.rig.symmetry.asymmetric;
	bar.Child(Chip(L("ui.avatar.toggle.symmetry"), symmetric, [s, sculpt, symmetric] {
		if (sculpt)
			s->voxelMirrorX = !symmetric;
		else
			s->draft.rig.symmetry.asymmetric = symmetric;
		s->Touch();
	}));
	divider();
	bar.Child(ui::ToolButton(Ico(UNDO)).Tooltip(L("ui.avatar.undo")).Disabled(!s->CanUndo()).OnClick([s] { s->Do([s] { s->Undo(); }); }));
	bar.Child(ui::ToolButton(Ico(REDO)).Tooltip(L("ui.avatar.redo")).Disabled(!s->CanRedo()).OnClick([s] { s->Do([s] { s->Redo(); }); }));
	bar.Child(ui::ToolButton(Ico(RESTORE)).Tooltip(L("ui.avatar.reset_camera")).OnClick([s] { s->FocusCamera(); }));
	return bar;
}

// ── Galerie de skins ────────────────────────────────────────────────────────

W SkinGallery(App &app, Studio *s) {
	const ui::Theme &th = app.Ui().Style();
	if (!app.content.FindSkin(s->selectedSkin) && !app.content.skins.empty())
		s->selectedSkin = app.content.skins.front().id;
	std::vector<std::string> shown;
	const std::string q = String(s->skinQuery).ToLower();
	for (const SkinDef &sk : app.content.skins)
		if (q.empty() || String(sk.name).ToLower().find(q) != std::string::npos || String(sk.id).ToLower().find(q) != std::string::npos)
			shown.push_back(sk.id);
	constexpr int kCols = 8, kPerPage = kCols * 4;
	const int pages = std::max(1, (int(shown.size()) + kPerPage - 1) / kPerPage);
	s->skinPage = std::clamp(s->skinPage, 0, pages - 1);
	const auto turn = [s, pages](int d) { return [s, pages, d] { s->skinPage = std::clamp(s->skinPage + d, 0, pages - 1), s->Touch(); }; };
	W top = ui::Row().Class("avatar-topbar").Height(54).Padding(8).Gap(10).AlignItems(ui::Align::Center).Children({
		ui::ToolButton(Ico(ARROW_BACK)).Tooltip(L("ui.avatar.skin.gallery.back")).OnClick([s] { s->skinPickerOpen = false, s->Touch(); }),
		ui::Label(L("ui.avatar.skin.gallery.title")).Bold().FontSize(15.f).Color(th.accent),
		ui::Spacer(),
		ui::LineEdit().Id("avatar_skin_search").Bind(s->skinQuery).Placeholder(L("ui.skin_search.placeholder")).Width(280).OnEdited([s] { s->skinPage = 0, s->Touch(); }),
		ui::ToolButton(Ico(CHEVRON_LEFT)).Tooltip(L("ui.avatar.previous_page")).Disabled(s->skinPage == 0).OnClick(turn(-1)),
		ui::Label(ui::TrF("ui.page", s->skinPage + 1, pages)).Width(110).TextAlign(ui::TextAlign::Center),
		ui::ToolButton(Ico(CHEVRON_RIGHT)).Tooltip(L("ui.avatar.next_page")).Disabled(s->skinPage + 1 >= pages).OnClick(turn(1)),
	});
	W side = ui::Column().Class("avatar-panel").Width(280).Gap(8).Padding(12);
	if (const std::string id = s->selectedSkin; app.content.FindSkin(id)) {
		const std::string label = id.substr(id.find(':') + 1);
		side.Child(ui::Custom([&app, id](ui::Context &u) {
			if (const SkinDef *sk = app.content.FindSkin(id))
				DrawSkin3DPreview(app, *sk, u.Remaining(), u.Dt(), true);
		}).Grow().Tooltip(L("ui.drag.to.rotate.the.character")));
		side.Child(ui::Label(label).Bold().TextAlign(ui::TextAlign::Center).Ellipsis());
		if (s->draft.baseSkin == id)
			side.Child(ui::Badge(L("ui.avatar.skin.current"), th.success).AlignSelf(ui::Align::Center));
		side.Child(ui::PrimaryButton(L("ui.avatar.skin.use")).OnClick([s, id, label] {
			s->Do([s, id, label] {
				s->draft.baseSkin = id;
				s->draft.wearSkin = true;
				s->skinPickerOpen = false;
				s->SetStatus(ui::TrArg(L("ui.skin.applied"), label));
			});
		}));
	}
	W grid = ui::Box().Display(ui::Display::Grid).GridColumns(kCols).Gap(8).Grow().OnWheelY([turn](float dy) { turn(dy > 0 ? -1 : 1)(); });
	for (int i = s->skinPage * kPerPage; i < std::min(int(shown.size()), (s->skinPage + 1) * kPerPage); ++i) {
		const std::string id = shown[size_t(i)];
		grid.Child(ui::Custom([&app, id](sdl3::Canvas &, const sdl3::FRect &r) {
			if (const SkinDef *sk = app.content.FindSkin(id))
				DrawSkinFrontPreview(app, *sk, r);
		}).Class(id == s->selectedSkin ? "skin-cell selected" : "skin-cell").Height(104).Tooltip(id).OnButtonLeft([s, id] { s->selectedSkin = id, s->Touch(); }));
	}
	W right = shown.empty() ? ui::EmptyState(Ico(SEARCH), L("ui.no.skin.matches.the.search")) : std::move(grid);
	return ui::Column().Class("avatar-studio").Grow().Children({std::move(top), ui::Row().Gap(12).Grow().Padding(10).Children({std::move(side), std::move(right.Grow())})});
}

} // namespace

W BuildAvatarStudio(App &app) {
	Studio *s = app.avatarStudio.get();
	if (s->skinPickerOpen)
		return SkinGallery(app, s);
	static constexpr const char *kTitles[] = {"ui.avatar.cat.morphology", "ui.avatar.cat.face",	"ui.avatar.cat.outfit",
											  "ui.avatar.cat.colors",	  "ui.avatar.cat.voxels", "ui.avatar.cat.wardrobe"};
	W panel;
	switch (s->category) {
	case StudioCategory::Face: panel = FacePanel(app, s); break;
	case StudioCategory::Outfit: panel = OutfitPanel(app, s); break;
	case StudioCategory::Colors: panel = ColorsPanel(app, s); break;
	case StudioCategory::Voxels: panel = VoxelsPanel(s); break;
	case StudioCategory::Wardrobe: panel = WardrobePanel(app, s); break;
	default: panel = MorphologyPanel(s); break;
	}
	return ui::Column().Class("avatar-studio").Grow().Children({
		TopBar(app, s),
		ui::Row().Grow().Children({
			Rail(s),
			ui::Column().Class("avatar-center").Grow().Padding(8).Gap(6).Children({Viewport(app, s), ViewBar(s)}),
			ui::Column().Class("avatar-inspector").Width(408).Children({
				ui::Label(L(kTitles[int(s->category)])).Bold().FontSize(15.f).Padding(math::Sides{10, 12, 4, 12}),
				ui::Scroll().Id(std::format("avatar_panel_{}_{}", int(s->category), s->Tab())).Grow().OverflowX(ui::Overflow::Hidden).Child(ui::Column().Padding(10).Child(std::move(panel))),
			}),
		}),
	});
}

} // namespace voxelia::avatar
