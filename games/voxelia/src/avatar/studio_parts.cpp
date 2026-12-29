// Menus des parties ajoutées au corps : oreilles, cornes, ailes, queue, poitrine, bas du corps, et leurs accessoires.
//
// Chaque menu propose aussi les pièces de la bibliothèque qui le concernent (`Suits`) : elles deviennent des
// `MeshPiece` ordinaires, réglables ici et modifiables sommet par sommet dans la vue 3D.
#include "inspector.hpp"

#include "voxelia/avatar/piece.hpp"

namespace voxelia::avatar::inspector {

namespace {

/// Accès à une liste d'accessoires : le brouillon peut avoir changé entre le clic et l'action.
using OrnamentList = std::function<std::vector<Ornament> *()>;

/// Rôle de palette, ou couleur propre quand `role` est vide.
W RoleOrColor(App &app, Studio *s, const std::string &id, std::string label, std::string &role, sdl3::Color &color) {
	std::vector<std::string> names = Names("ui.avatar.role.", PaletteRole::Count, PaletteRoleId);
	names.insert(names.begin(), L("ui.avatar.own_color"));
	int index = 0;
	for (int i = 0; i < int(kPaletteRoles); ++i)
		if (role == PaletteRoleId(PaletteRole(i)))
			index = i + 1;
	W pick = Field(std::move(label), Choice(std::move(names), index, [s, target = &role](int i) { *target = i <= 0 ? "" : PaletteRoleId(PaletteRole(i - 1)), s->Touch(); }));
	if (index > 0)
		return pick;
	return ui::Column().Gap(5).Children({std::move(pick), ColorRow(app, s, "ui.avatar.color", id, color)});
}

/// Deux couleurs : celles de la palette, ou des couleurs à soi.
W TwoColors(App &app, Studio *s, const std::string &id, bool &own, std::string &main, std::string &accent, sdl3::Color &mainColor, sdl3::Color &accentColor, bool optional) {
	W col = ui::Column().Gap(6).Children({Check(s, "ui.avatar.own_colors", own)});
	if (own) {
		col.Child(ColorRow(app, s, "ui.avatar.layer.mainRole", id + "/main", mainColor));
		col.Child(ColorRow(app, s, "ui.avatar.layer.accentRole", id + "/accent", accentColor));
	} else {
		col.Child(Role(s, L("ui.avatar.layer.mainRole"), main, optional));
		col.Child(Role(s, L("ui.avatar.layer.accentRole"), accent, optional));
	}
	return col;
}

W Counter(Studio *s, std::string_view key, int value, int least, int most, int step, std::function<void(int)> set) {
	const auto change = [s, set = std::move(set)](int to) { return [s, set, to] { set(to), s->Touch(); }; };
	return Field(L(key), ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
							 RowTool(REMOVE, "ui.avatar.less", change(std::max(least, value - step)), value <= least),
							 ui::Label(std::to_string(value)).Width(28).TextAlign(ui::TextAlign::Center).Bold(),
							 RowTool(ADD, "ui.avatar.more", change(std::min(most, value + step)), value >= most),
						 }));
}

// ── Accessoires ─────────────────────────────────────────────────────────────

W OrnamentCard(App &app, Studio *s, const std::string &id, const OrnamentList &list, bool sided) {
	std::vector<Ornament> &all = *list();
	W add = ui::Row().Wrap().Gap(4);
	for (int i = 0; i < int(OrnamentShape::Count); ++i)
		add.Child(ui::Button("+ " + Name("ui.avatar.ornament.", OrnamentShapeId(OrnamentShape(i)))).Class("avatar-chip").Disabled(all.size() >= kMaxOrnaments).OnClick([s, id, list, i] {
			s->Do([s, id, list, i] {
				std::vector<Ornament> *to = list();
				if (!to || to->size() >= kMaxOrnaments)
					return;
				Ornament o;
				o.shape = OrnamentShape(i);
				o.at = std::min(0.9f, 0.35f + 0.15f * float(to->size())); // à côté des précédents
				if (o.shape == OrnamentShape::Flower || o.shape == OrnamentShape::Feather || o.shape == OrnamentShape::Bow)
					o.role = "accent";
				else if (o.shape == OrnamentShape::Light)
					o.role = "glow";
				else if (o.shape == OrnamentShape::Bandage)
					o.role = "cloth";
				to->push_back(std::move(o));
				s->selectedOrnament[id] = int(to->size()) - 1;
			});
		}));
	W body = ui::Column().Gap(7).Children({std::move(add)});
	if (all.empty()) {
		body.Child(Note("ui.avatar.ornament.empty"));
		return Card("ui.avatar.section.ornaments", DIAMOND, std::move(body));
	}
	int &selected = s->selectedOrnament[id];
	selected = std::clamp(selected, 0, int(all.size()) - 1);
	for (int i = 0; i < int(all.size()); ++i) {
		std::string title = Name("ui.avatar.ornament.", OrnamentShapeId(all[size_t(i)].shape));
		if (sided)
			title += " · " + Name("ui.avatar.ornament.side.", OrnamentSideId(all[size_t(i)].side));
		body.Child(ListRow(std::move(title), i == selected, [s, id, i] { s->selectedOrnament[id] = i, s->Touch(); }, {RowTool(DELETE, "ui.avatar.ornament.remove", [s, list, i] {
							   s->Do([list, i] {
								   if (std::vector<Ornament> *from = list(); from && i < int(from->size()))
									   from->erase(from->begin() + i);
							   });
						   })}));
	}
	Ornament *o = &all[size_t(selected)];
	body.Child(Field(L("ui.avatar.ornament.shape"), Choice(Names("ui.avatar.ornament.", OrnamentShape::Count, OrnamentShapeId), int(o->shape), [s, o](int i) { o->shape = OrnamentShape(i), s->Touch(); })));
	if (sided)
		body.Child(Field(L("ui.avatar.ornament.side"), Choice(Names("ui.avatar.ornament.side.", OrnamentSide::Count, OrnamentSideId), int(o->side), [s, o](int i) { o->side = OrnamentSide(i), s->Touch(); })));
	body.Child(Slide(s, "ui.avatar.ornament.at", o->at, parameters::ornament::kAt));
	body.Child(Slide(s, "ui.avatar.ornament.size", o->size, parameters::ornament::kSize));
	body.Child(Check(s, "ui.avatar.own_color", o->ownColor));
	body.Child(o->ownColor ? ColorRow(app, s, "ui.avatar.color", id + "/ornament", o->color) : Role(s, L("ui.avatar.layer.mainRole"), o->role));
	return Card("ui.avatar.section.ornaments", DIAMOND, std::move(body));
}

// ── Appendices ──────────────────────────────────────────────────────────────

/// Rang de l'appendice réglé : celui qui est choisi s'il convient, sinon le premier du genre ; −1 : aucun.
int CurrentAppendix(Studio *s, const std::function<bool(AppendixType)> &keep) {
	const std::vector<Appendix> &all = s->draft.appendices;
	if (s->selectedAppendix >= 0 && s->selectedAppendix < int(all.size()) && keep(all[size_t(s->selectedAppendix)].type))
		return s->selectedAppendix;
	const auto it = std::ranges::find_if(all, [&](const Appendix &ap) { return keep(ap.type); });
	return it == all.end() ? -1 : int(it - all.begin());
}

void AddAppendix(Studio *s, AppendixType type, std::string_view variant = {}) {
	if (int(s->draft.appendices.size()) >= s->draft.budgets.maxAppendices)
		return s->SetStatus(L("ui.avatar.error.appendices"));
	s->draft.appendices.push_back(MakeAppendix(type, variant));
	s->selectedAppendix = int(s->draft.appendices.size()) - 1;
}

/// Change de modèle : ce que le joueur a réglé reste, le reste suit le nouveau modèle.
void SetVariant(Appendix &ap, std::string_view variant) {
	const Appendix was = MakeAppendix(ap.type, ap.variant), next = MakeAppendix(ap.type, variant);
	if (ap.count == was.count)
		ap.count = next.count;
	if (ap.colorRole == was.colorRole)
		ap.colorRole = next.colorRole;
	if (ap.accentRole == was.accentRole)
		ap.accentRole = next.accentRole;
	if (ap.physics == was.physics)
		ap.physics = next.physics;
	ap.variant = variant;
}

W AppendixRows(Studio *s, int current, const std::function<bool(AppendixType)> &keep) {
	W list = ui::Column().Gap(4);
	for (int i = 0; i < int(s->draft.appendices.size()); ++i)
		if (const Appendix &ap = s->draft.appendices[size_t(i)]; keep(ap.type))
			list.Child(ListRow(std::format("{} · {}", Name("ui.avatar.appendix.", AppendixId(ap.type)), Name("ui.avatar.variant.", ap.variant)), i == current,
							   [s, i] { s->selectedAppendix = i, s->Touch(); }, {RowTool(DELETE, "ui.avatar.appendix.remove", [s, i] {
								   s->Do([s, i] {
									   if (i < int(s->draft.appendices.size()))
										   s->draft.appendices.erase(s->draft.appendices.begin() + i);
								   });
							   })}));
	return list;
}

/// Forme, place et inclinaison, couleurs et accessoires d'un appendice.
W AppendixCards(App &app, Studio *s, int index) {
	Appendix &ap = s->draft.appendices[size_t(index)];
	Appendix *t = &ap;
	const std::string id = std::format("appendix/{}", index);
	W shape = ui::Column().Gap(6);
	if (const auto [least, most] = AppendixCounts(ap.type); most > least)
		shape.Child(Counter(s, ap.type == AppendixType::Wings ? "ui.avatar.appendix.pairs" : "ui.avatar.appendix.count", ap.count, least, most, 1, [t](int n) { t->count = n; }));
	shape.Child(Slide(s, "ui.avatar.appendix.size", ap.size, parameters::appendix::kSize));
	shape.Child(Slide(s, "ui.avatar.appendix.length", ap.length, parameters::appendix::kLength));
	shape.Child(Slide(s, ap.type == AppendixType::Wings ? "ui.avatar.appendix.spread" : "ui.avatar.appendix.gap", ap.spread, parameters::appendix::kSpread));
	if (ap.type == AppendixType::Wings)
		shape.Child(Check(s, "ui.avatar.appendix.deployable", ap.deployable));
	if (ap.type != AppendixType::Wheels && ap.type != AppendixType::Tracks && (ap.type != AppendixType::Horns || ap.variant == "antennae"))
		shape.Child(Check(s, "ui.avatar.appendix.physics", ap.physics));
	return Stack({
		Card("ui.avatar.section.shape_size", TUNE, std::move(shape)),
		Card("ui.avatar.section.place_tilt", OPEN_WITH,
			 ui::Column().Gap(8).Children({
				 Axes(s, "ui.avatar.shape.position", ap.offset, parameters::appendix::kOffset),
				 Axes(s, "ui.avatar.tilt", ap.rotation, parameters::kTilt),
			 })),
		Card("ui.avatar.face.colors", PALETTE, TwoColors(app, s, id, ap.ownColors, ap.colorRole, ap.accentRole, ap.color, ap.accentColor, false)),
		OrnamentCard(app, s, id, [s, index] { return index < int(s->draft.appendices.size()) ? &s->draft.appendices[size_t(index)].ornaments : nullptr; }, ap.type != AppendixType::Tail),
	});
}

struct PartMenu {
	AppendixType type;
	PieceTopic topic;
	const char *title;
	Icon icon;
	PreviewFocus focus;
	float yaw, height;
};

/// Menu d'un genre d'appendice : modèles en vignettes, réglages, puis pièces de la bibliothèque.
W PartPanel(App &app, Studio *s, const PartMenu &menu) {
	const AppendixType type = menu.type;
	const auto keep = [type](AppendixType t) { return t == type; };
	const int current = CurrentAppendix(s, keep);
	const std::string worn = current < 0 ? std::string() : s->draft.appendices[size_t(current)].variant;
	const auto base = PlainLook(*s);
	const uint64_t key = AppearanceHash(*base);
	std::vector<Tile> tiles;
	const auto tile = [&](const std::string &variant) {
		tiles.push_back({.id = std::format("part/{}/{}", AppendixId(type), variant.empty() ? "none" : variant),
						 .label = variant.empty() ? L("ui.avatar.none") : Name("ui.avatar.variant.", variant),
						 .selected = worn == variant,
						 .pick = [s, type, keep, variant] {
							 s->Do([s, type, keep, variant] {
								 if (variant.empty())
									 std::erase_if(s->draft.appendices, [&](const Appendix &ap) { return ap.type == type; });
								 else if (const int i = CurrentAppendix(s, keep); i >= 0)
									 SetVariant(s->draft.appendices[size_t(i)], variant);
								 else
									 AddAppendix(s, type, variant);
							 });
						 },
						 .look = [base, type, variant] {
							 Appearance a = *base;
							 if (!variant.empty())
								 a.appendices.push_back(MakeAppendix(type, variant));
							 return a;
						 },
						 .key = key,
						 .focus = menu.focus,
						 .onlyPart = {},
						 .onlySocket = {},
						 .yaw = menu.yaw,
						 .tooltip = {}});
	};
	tile({});
	for (const std::string &v : AppendixVariants(type))
		tile(v);
	W models = ui::Column().Gap(8).Children({Tiles(s, std::move(tiles), menu.focus == PreviewFocus::Head ? 5 : 4, menu.height)});
	if (std::ranges::count(s->draft.appendices, type, &Appendix::type) > 1)
		models.Child(AppendixRows(s, current, keep));
	if (current >= 0)
		models.Child(ui::Button(L("ui.avatar.appendix.another")).Icon(Ico(ADD)).Class("small").AlignSelf(ui::Align::Start).Disabled(int(s->draft.appendices.size()) >= s->draft.budgets.maxAppendices).OnClick([s, type, worn] {
			s->Do([s, type, worn] { AddAppendix(s, type, worn); });
		}));
	W out = Stack({Card(menu.title, menu.icon, std::move(models))});
	if (current >= 0)
		out.Child(AppendixCards(app, s, current));
	out.Child(LibraryCard(app, s, menu.topic, menu.yaw));
	return out;
}

bool HasOwnMenu(AppendixType t) { return t == AppendixType::Ears || t == AppendixType::Horns || t == AppendixType::Wings || t == AppendixType::Tail; }

PieceTemplate TemplateOf(const MeshPiece &p) {
	const PieceTemplate *t = FindPieceTemplate(p.source);
	return t ? *t : PieceTemplate{p.source.empty() ? p.id : p.source, GroupOf(p), p.kind};
}
std::string PieceName(const MeshPiece &p) {
	if (!p.name.empty() && p.name != p.source)
		return p.name; // renommée par le joueur
	if (p.source.starts_with("body_"))
		return Name("ui.avatar.anchor.", p.source.substr(5));
	if (FindPart(p.source))
		return Name("ui.avatar.part.", p.source);
	if (FindSocket(p.source))
		return Name("ui.avatar.socket.", p.source);
	return FindPieceTemplate(p.source) ? Name("ui.avatar.piece.", p.source) : p.source.empty() ? p.id : p.source;
}

bool RoomForPiece(Studio *s) {
	if (s->draft.pieces.size() < PieceLimits{}.pieces)
		return true;
	s->SetStatus(L("studio.avatar.full"));
	return false;
}

} // namespace

// ── Bibliothèque ────────────────────────────────────────────────────────────

std::optional<W> WornPieces(App &app, Studio *s, const PieceFilter &keep) {
	std::vector<size_t> worn;
	for (size_t i = 0; i < s->draft.pieces.size(); ++i)
		if (keep(TemplateOf(s->draft.pieces[i])))
			worn.push_back(i);
	if (worn.empty())
		return std::nullopt;
	size_t current = worn.back();
	for (const size_t i : worn)
		if (s->draft.pieces[i].id == s->selectedPiece)
			current = i;
	W body = ui::Column().Gap(5);
	for (const size_t i : worn) {
		MeshPiece *p = &s->draft.pieces[i];
		body.Child(ListRow(PieceName(*p), i == current, [s, id = p->id] { s->selectedPiece = id, s->Touch(); },
						   {
							   RowTool(p->visible ? VISIBILITY : VISIBILITY_OFF, "ui.avatar.layer.visible", [s, p] { p->visible = !p->visible, s->Touch(); }),
							   RowTool(EDIT, "ui.avatar.piece_edit.open", [s, id = p->id] { if (s->editPiece) s->Do([s, id] { s->editPiece(id); }); }, !s->editPiece),
							   RowTool(DELETE, "ui.avatar.piece_edit.remove", [s, id = p->id] { s->Do([s, id] { std::erase_if(s->draft.pieces, [&](const MeshPiece &q) { return q.id == id; }); }); }),
						   }));
	}
	MeshPiece &p = s->draft.pieces[current];
	const std::optional<MeshPiece> fresh = FindPieceTemplate(p.source) ? MakePiece(s->draft, p.source) : std::nullopt; // valeurs de départ
	const std::array<float, 3> none{0.f, 0.f, 0.f}, one{1.f, 1.f, 1.f};
	body.Child(Axes(s, "ui.avatar.shape.size", p.scale, parameters::piece::kMenuScale, fresh ? fresh->scale : one));
	body.Child(Axes(s, "ui.avatar.shape.position", p.offset, parameters::piece::kMenuOffset, fresh ? fresh->offset : none));
	body.Child(Axes(s, "ui.avatar.tilt", p.rotation, parameters::kTilt, fresh ? fresh->rotation : none));
	body.Child(Check(s, "ui.avatar.shape.mirror", p.mirror));
	for (size_t i = 0; i < p.materials.size(); ++i)
		body.Child(RoleOrColor(app, s, std::format("piece/{}/{}", p.id, i), p.materials.size() > 1 ? ui::TrF("ui.avatar.piece_edit.color", i + 1) : L("ui.avatar.color"), p.materials[i].role, p.materials[i].color));
	return body;
}

W LibraryCard(App &app, Studio *s, const PieceFilter &keep, float yaw) {
	const auto base = BareLook(*s);
	const uint64_t key = AppearanceHash(*base);
	std::vector<Tile> tiles;
	const auto tile = [&](std::string id, std::string label, bool selected, std::function<void()> pick, std::function<void(Appearance &)> add, float turn, uint64_t version) {
		tiles.push_back({.id = std::move(id),
						 .label = std::move(label),
						 .selected = selected,
						 .pick = std::move(pick),
						 .look = [base, add = std::move(add)] {
							 Appearance a = *base;
							 add(a);
							 return a;
						 },
						 .key = version,
						 .focus = PreviewFocus::Body,
						 .onlyPart = {},
						 .onlySocket = {},
						 .yaw = turn,
						 .tooltip = {},
						 .onlyPiece = 0});
	};
	for (const PieceTemplate &t : PieceTemplates())
		if (keep(t))
			tile("piece/" + t.id, t.id.starts_with("body_") ? Name("ui.avatar.anchor.", t.id.substr(5)) : Name("ui.avatar.piece.", t.id), std::ranges::contains(s->draft.pieces, t.id, &MeshPiece::source),
				 [s, id = t.id, kind = t.kind] {
					 s->Do([s, id, kind] {
						 std::vector<MeshPiece> &pieces = s->draft.pieces;
						 if (std::erase_if(pieces, [&](const MeshPiece &p) { return p.source == id; }) || !RoomForPiece(s))
							 return;
						 std::optional<MeshPiece> p = MakePiece(s->draft, id);
						 if (!p)
							 return;
						 if (kind == PieceKind::Hair) { // une seule coiffure à la fois
							 std::erase_if(pieces, [](const MeshPiece &o) { return GroupOf(o) == PieceGroup::Hair; });
							 s->draft.face.hair = HairStyle::None;
						 }
						 s->selectedPiece = p->id;
						 pieces.push_back(std::move(*p));
					 });
				 },
				 [id = t.id](Appearance &a) {
					 if (auto p = MakePiece(a, id))
						 a.pieces.push_back(std::move(*p));
				 },
				 t.group == PieceGroup::Back ? 2.6f : yaw, key);
	for (const OwnPiece &own : s->ownPieces) {
		const PieceTemplate about{own.source, own.group, PieceKind::Accessory};
		if (!keep(about))
			continue;
		const auto same = [hash = own.meshHash, source = own.source](const MeshPiece &p) { return p.meshHash == hash && p.source == source; };
		tile("own/" + own.id, own.label, std::ranges::any_of(s->draft.pieces, same),
			 [s, same, add = own.add] {
				 s->Do([s, same, add] {
					 if (std::erase_if(s->draft.pieces, same) || !RoomForPiece(s))
						 return;
					 s->selectedPiece = add(s->draft);
				 });
			 },
			 [add = own.add](Appearance &a) { (void)add(a); }, own.group == PieceGroup::Back ? 2.6f : yaw, key ^ own.meshHash);
	}
	W body = ui::Column().Gap(8);
	if (tiles.empty())
		body.Child(Note("ui.avatar.library.none"));
	else
		body.Child(Tiles(s, std::move(tiles), 5, 84.f));
	if (auto worn = WornPieces(app, s, keep))
		body.Child(std::move(*worn));
	return Card("ui.avatar.section.library", INVENTORY2, std::move(body));
}

W LibraryCard(App &app, Studio *s, PieceTopic topic, float yaw) {
	return LibraryCard(app, s, [topic](const PieceTemplate &t) { return Suits(topic, t.id, t.group); }, yaw);
}

// ── Tête ────────────────────────────────────────────────────────────────────

W EarsMenu(App &app, Studio *s) {
	Face &f = s->draft.face;
	W out = Stack({Card("ui.avatar.section.human_ears", HEARING,
						ui::Column().Gap(8).Children({
							FaceTiles(s, BareLook(*s), "ear", &Face::ears, EarShapeId, 4, 0.8f),
							Slide(s, "ui.avatar.appendix.size", f.earScale, parameters::face::kEarScale),
						}))});
	if (f.ears != EarShape::None) {
		W color = ui::Column().Gap(6).Children({Check(s, "ui.avatar.own_color", f.earOwnColor)});
		if (f.earOwnColor)
			color.Child(ColorRow(app, s, "ui.avatar.color", "ears", f.earColor));
		out.Child(Card("ui.avatar.section.place_tilt", OPEN_WITH,
					   ui::Column().Gap(8).Children({
						   Axes(s, "ui.avatar.shape.position", f.earOffset, parameters::face::kEarOffset),
						   Axes(s, "ui.avatar.tilt", f.earRotation, parameters::kTilt),
						   std::move(color),
					   })));
		out.Child(OrnamentCard(app, s, "ears", [s] { return &s->draft.face.earOrnaments; }, true));
	}
	out.Child(PartPanel(app, s, {AppendixType::Ears, PieceTopic::Ears, "ui.avatar.section.animal_ears", PETS, PreviewFocus::Head, 0.5f, 78.f}));
	return out;
}

W HornsMenu(App &app, Studio *s) { return PartPanel(app, s, {AppendixType::Horns, PieceTopic::Horns, "ui.avatar.section.horns", CHANGE_HISTORY, PreviewFocus::Head, 0.6f, 78.f}); }

// ── Corps ───────────────────────────────────────────────────────────────────

W WingsMenu(App &app, Studio *s) { return PartPanel(app, s, {AppendixType::Wings, PieceTopic::Wings, "ui.avatar.section.wings", FLIGHT, PreviewFocus::Body, 2.6f, 108.f}); }
W TailMenu(App &app, Studio *s) { return PartPanel(app, s, {AppendixType::Tail, PieceTopic::Tail, "ui.avatar.section.tail", PETS, PreviewFocus::Body, 2.3f, 108.f}); }

W ChestMenu(App &app, Studio *s) {
	static constexpr std::array<std::pair<const char *, float>, 5> kSizes{{{"flat", 0.f}, {"small", 0.5f}, {"medium", 1.f}, {"large", 1.5f}, {"extra", 2.f}}};
	Rig &rig = s->draft.rig;
	const auto base = [&] {
		auto look = std::make_shared<Appearance>(*PlainLook(*s));
		look->rig.jointStyle = JointStyle::Sculpted;
		return std::shared_ptr<const Appearance>(std::move(look));
	}();
	std::vector<Tile> tiles;
	for (const auto &[id, bust] : kSizes)
		tiles.push_back({.id = std::format("bust/{}", id),
						 .label = Name("ui.avatar.bust.", id),
						 .selected = std::fabs(rig.proportions.bust - bust) < 0.05f,
						 .pick = [s, bust = bust] { s->draft.rig.proportions.bust = bust, s->Touch(); },
						 .look = [base, bust = bust] {
							 Appearance a = *base;
							 a.rig.proportions.bust = bust;
							 return a;
						 },
						 .key = AppearanceHash(*base),
						 .focus = PreviewFocus::Torso,
						 .onlyPart = {},
						 .onlySocket = {},
						 .yaw = 0.9f,
						 .tooltip = {}});
	W body = ui::Column().Gap(8).Children({Tiles(s, std::move(tiles), 5, 92.f), Slide(s, "ui.avatar.slider.bust", rig.proportions.bust, parameters::body::kBust), Slide(s, "ui.avatar.slider.torsoDepth", rig.proportions.torsoDepth, parameters::body::kTorsoDepth)});
	if (rig.jointStyle != JointStyle::Sculpted)
		body.Child(Note("ui.avatar.bust.note"));
	return Stack({Card("ui.avatar.section.chest", PERSON, std::move(body)), LibraryCard(app, s, PieceTopic::Chest)});
}

W LowerMenu(App &app, Studio *s) {
	Rig &rig = s->draft.rig;
	LowerBody &lower = rig.lower;
	const BodyPlan plan = rig.bodyPlan;
	auto look = std::make_shared<Appearance>(*PlainLook(*s));
	look->rig.lower = {}, look->rig.bodyPlan = BodyPlan::Humanoid; // le modèle tel qu'il est au départ
	const std::shared_ptr<const Appearance> base = look;
	const uint64_t key = AppearanceHash(*base);
	std::vector<Tile> tiles;
	for (int i = 0; i < int(BodyPlan::Count); ++i)
		tiles.push_back({.id = std::format("lower/{}", i),
						 .label = Name("ui.avatar.body.", BodyPlanId(BodyPlan(i))),
						 .selected = int(plan) == i,
						 .pick = [s, i] {
							 s->Do([s, i] {
								 s->draft.rig.bodyPlan = BodyPlan(i);
								 s->draft.rig.lower.limbs = 0; // le nombre de pattes du nouveau modèle
							 });
						 },
						 .look = [base, i] {
							 Appearance a = *base;
							 a.rig.bodyPlan = BodyPlan(i);
							 return a;
						 },
						 .key = key,
						 .focus = PreviewFocus::Body,
						 .onlyPart = {},
						 .onlySocket = {},
						 .yaw = 0.8f,
						 .tooltip = {}});
	const LowerTraits traits = LowerTraitsOf(plan);
	W shape = ui::Column().Gap(6).Children({Slide(s, "ui.avatar.lower.height", rig.proportions.legLength, parameters::body::kLegLength)});
	if (traits.most > traits.least)
		shape.Child(Counter(s, "ui.avatar.lower.limbs", LowerLimbs(plan, lower), traits.least, traits.most, traits.step, [s](int n) { s->draft.rig.lower.limbs = n; }));
	if (traits.width)
		shape.Child(Slide(s, "ui.avatar.lower.width", lower.width, parameters::body::kLowerWidth));
	if (traits.length)
		shape.Child(Slide(s, "ui.avatar.lower.length", lower.length, parameters::body::kLowerLength));
	if (traits.spread)
		shape.Child(Slide(s, "ui.avatar.lower.spread", lower.spread, parameters::body::kLowerSpread));
	W out = Stack({
		Card("ui.avatar.section.body_plan", ACCESSIBILITY, Tiles(s, std::move(tiles), 4, 108.f)),
		Card("ui.avatar.section.shape_size", TUNE, std::move(shape)),
	});
	if (plan != BodyPlan::Humanoid) // les jambes humaines prennent la couleur de la peau ou de « Corps »
		out.Child(Card("ui.avatar.face.colors", PALETTE, TwoColors(app, s, "lower", lower.ownColors, lower.colorRole, lower.accentRole, lower.color, lower.accentColor, true)));
	out.Child(OrnamentCard(app, s, "lower", [s] { return &s->draft.rig.lower.ornaments; }, true));
	out.Child(LibraryCard(app, s, PieceTopic::Lower));
	return out;
}

W AppendixMenu(App &app, Studio *s) {
	const auto keep = [](AppendixType t) { return !HasOwnMenu(t); };
	W add = ui::Row().Wrap().Gap(5);
	for (int i = 0; i < int(AppendixType::Count); ++i)
		if (const AppendixType type = AppendixType(i); keep(type))
			add.Child(ui::Button("+ " + Name("ui.avatar.appendix.", AppendixId(type))).Class("avatar-chip").Disabled(int(s->draft.appendices.size()) >= s->draft.budgets.maxAppendices).OnClick([s, type] {
				s->Do([s, type] { AddAppendix(s, type); });
			}));
	const int current = CurrentAppendix(s, keep);
	W out = Stack({
		Card("ui.avatar.section.appendix_add", ADD, ui::Column().Gap(8).Children({std::move(add), Note("ui.avatar.appendix.note")})),
		Card("ui.avatar.section.appendices", EXTENSION, current < 0 ? Note("ui.avatar.appendix.empty") : AppendixRows(s, current, keep)),
	});
	if (current >= 0) {
		const std::vector<std::string> variants = AppendixVariants(s->draft.appendices[size_t(current)].type);
		if (variants.size() > 1) {
			std::vector<std::string> labels;
			for (const std::string &v : variants)
				labels.push_back(Name("ui.avatar.variant.", v));
			const auto at = std::ranges::find(variants, s->draft.appendices[size_t(current)].variant);
			out.Child(Card("ui.avatar.section.appendix_edit", STYLE, Field(L("ui.avatar.appendix.variant"), Choice(std::move(labels), at == variants.end() ? 0 : int(at - variants.begin()), [s, variants, t = &s->draft.appendices[size_t(current)]](int i) {
																			   if (i >= 0 && i < int(variants.size()))
																				   SetVariant(*t, variants[size_t(i)]), s->Touch();
																		   }))));
		}
		out.Child(AppendixCards(app, s, current));
	}
	out.Child(LibraryCard(app, s, PieceTopic::Extras, 2.6f));
	return out;
}

} // namespace voxelia::avatar::inspector
