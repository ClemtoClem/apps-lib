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

#include "inspector.hpp"
#include "voxelia/avatar/voxel_io.hpp"

namespace voxelia::avatar {

using namespace inspector;

namespace {

// ── Morphologie ─────────────────────────────────────────────────────────────

W SpeciesTab(Studio *s) {
	W genders = ui::Row().Wrap().Gap(6);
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

W BodyTab(App &app, Studio *s) {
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
				 Slide(s, "ui.avatar.slider.globalScale", p.globalScale, parameters::body::kGlobalScale),
				 Slide(s, "ui.avatar.slider.headScale", p.headScale, parameters::body::kHeadScale),
				 Slide(s, "ui.avatar.slider.shoulderWidth", p.shoulderWidth, parameters::body::kShoulderWidth),
				 Slide(s, "ui.avatar.slider.waist", p.waist, parameters::body::kWaist),
				 Slide(s, "ui.avatar.slider.torsoDepth", p.torsoDepth, parameters::body::kTorsoDepth),
				 Slide(s, "ui.avatar.slider.torsoLength", p.torsoLength, parameters::body::kTorsoLength),
				 Slide(s, "ui.avatar.slider.armLength", p.armLength, parameters::body::kArmLength),
				 Slide(s, "ui.avatar.slider.armThickness", p.armThickness, parameters::body::kArmThickness),
				 Slide(s, "ui.avatar.slider.legLength", p.legLength, parameters::body::kLegLength),
				 Note("ui.avatar.hitbox.note"),
			 })),
		Card("ui.avatar.section.symmetry_joints", FLIP, std::move(symmetry)),
		LibraryCard(app, s, PieceTopic::Body),
	});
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
					   Axes(s, "ui.avatar.shape.position", p.offset, parameters::shape::kOffset, ShapePiece{}.offset),
					   Axes(s, "ui.avatar.shape.size", p.size, parameters::shape::kSize),
					   Axes(s, "ui.avatar.shape.rotation", p.rotation, parameters::kTilt),
				   })));
	return out;
}

W MorphologyPanel(App &app, Studio *s) {
	const bool chest = s->draft.rig.gender == Gender::Feminine;
	if (!chest && MorphologyMenu(s->Tab()) == MorphologyMenu::Chest) // le genre vient de changer
		s->Tab() = int(MorphologyMenu::Body);
	const auto at = [](MorphologyMenu m) { return int(m); };
	W tabs = Tabs(s, {{"ui.avatar.tab.species", at(MorphologyMenu::Species)}, {"ui.avatar.tab.body", at(MorphologyMenu::Body)}, {"ui.avatar.tab.chest", chest ? at(MorphologyMenu::Chest) : -1},
					  {"ui.avatar.tab.lower", at(MorphologyMenu::Lower)}, {"ui.avatar.tab.wings", at(MorphologyMenu::Wings)}, {"ui.avatar.tab.tail", at(MorphologyMenu::Tail)},
					  {"ui.avatar.tab.appendices", at(MorphologyMenu::Appendices)}, {"ui.avatar.tab.shapes", at(MorphologyMenu::Shapes)}});
	W body;
	switch (MorphologyMenu(s->Tab())) {
	case MorphologyMenu::Body: body = BodyTab(app, s); break;
	case MorphologyMenu::Chest: body = ChestMenu(app, s); break;
	case MorphologyMenu::Lower: body = LowerMenu(app, s); break;
	case MorphologyMenu::Wings: body = WingsMenu(app, s); break;
	case MorphologyMenu::Tail: body = TailMenu(app, s); break;
	case MorphologyMenu::Appendices: body = AppendixMenu(app, s); break;
	case MorphologyMenu::Shapes: body = ShapesTab(s); break;
	default: body = SpeciesTab(s); break;
	}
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
		life.Child(Slide(s, "ui.avatar.face.blinkMin", f.blinkMin, parameters::face::kBlinkMin));
		life.Child(Slide(s, "ui.avatar.face.blinkMax", f.blinkMax, parameters::face::kBlinkMax));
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
	switch (FaceMenu(s->Tab())) {
	default:
		body = Stack({
			Card("ui.avatar.face.head_shape", FACE,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "head", &Face::headShape, HeadShapeId, 5, 0.6f),
					 Slide(s, "ui.avatar.slider.headScale", s->draft.rig.proportions.headScale, parameters::body::kHeadScale),
				 })),
			LibraryCard(app, s, PieceTopic::Head),
		});
		break;
	case FaceMenu::Eyes: {
		W colors = ui::Column().Gap(6).Children({ColorRow(app, s, f.heterochromia ? "ui.avatar.face.color.iris_right" : "ui.avatar.face.color.iris", "iris", f.irisColor)});
		if (f.heterochromia)
			colors.Child(ColorRow(app, s, "ui.avatar.face.color.iris_left", "iris_left", f.irisLeftColor));
		colors.Child(ColorRow(app, s, "ui.avatar.face.color.sclera", "sclera", f.scleraColor));
		colors.Child(Check(s, "ui.avatar.face.heterochromia", f.heterochromia));
		colors.Child(Slide(s, "ui.avatar.face.eyeEmission", f.eyeEmission, parameters::face::kEyeEmission));
		body = Stack({
			Card("ui.avatar.face.eye_shape", VISIBILITY,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "eye", &Face::eyeShape, EyeShapeId, 4),
					 Slide(s, "ui.avatar.face.eyeSize", f.eyeSize, parameters::face::kEyeSize),
					 Slide(s, "ui.avatar.face.eyeSpacing", f.eyeSpacing, parameters::face::kEyeSpacing),
					 Slide(s, "ui.avatar.face.eyeHeight", f.eyeHeight, parameters::face::kEyeHeight),
					 Slide(s, "ui.avatar.face.eyeTilt", f.eyeTilt, parameters::face::kEyeTilt),
				 })),
			Card("ui.avatar.face.colors", PALETTE, std::move(colors)),
			LibraryCard(app, s, PieceTopic::Eyes),
		});
		break;
	}
	case FaceMenu::Features:
		body = Stack({
			Card("ui.avatar.face.mouth", MOOD,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "mouth", &Face::mouth, MouthShapeId, 4),
					 Slide(s, "ui.avatar.face.mouthScale", f.mouthScale, parameters::face::kMouthScale),
					 Slide(s, "ui.avatar.face.mouthOffsetX", f.mouthOffsetX, parameters::face::kMouthOffsetX),
					 Slide(s, "ui.avatar.face.mouthOffsetY", f.mouthOffsetY, parameters::face::kMouthOffsetY),
					 Slide(s, "ui.avatar.face.mouthTilt", f.mouthTilt, parameters::face::kMouthTilt),
					 ColorRow(app, s, "ui.avatar.face.color.mouth", "mouth", f.mouthColor),
				 })),
			Card("ui.avatar.face.nose", FACE,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "nose", &Face::nose, NoseShapeId, 5, 0.7f),
					 Slide(s, "ui.avatar.face.noseScale", f.noseScale, parameters::face::kNoseScale),
					 Slide(s, "ui.avatar.face.noseOffsetY", f.noseOffsetY, parameters::face::kNoseOffsetY),
				 })),
			Card("ui.avatar.face.brow", FACE,
				 ui::Column().Gap(8).Children({
					 FaceTiles(s, base, "brow", &Face::brow, BrowShapeId, 5),
					 Slide(s, "ui.avatar.face.browTilt", f.browTilt, parameters::face::kBrowTilt),
				 })),
			LibraryCard(app, s, PieceTopic::Features),
		});
		break;
	case FaceMenu::Ears: body = EarsMenu(app, s); break;
	case FaceMenu::Horns: body = HornsMenu(app, s); break;
	case FaceMenu::Hair: {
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
					 Slide(s, "ui.avatar.face.hairLength", f.hairLength, parameters::face::kHairLength),
					 ColorRow(app, s, "ui.avatar.face.color.hair", "hair", f.hairColor),
					 Check(s, "ui.avatar.face.hairPhysics", f.hairPhysics),
				 })),
			Card("ui.avatar.face.beard", FACE, FaceTiles(s, base, "beard", &Face::beard, BeardStyleId, 6)),
			Card("ui.avatar.face.mustache", FACE, FaceTiles(s, base, "mustache", &Face::mustache, MustacheStyleId, 5)),
			Card("ui.avatar.section.marks", BRUSH, std::move(marks)),
			LibraryCard(app, s, PieceTopic::Hair, 0.8f),
		});
		break;
	}
	case FaceMenu::Expressions: body = ExpressionTab(s); break;
	}
	return Stack({Tabs(s, {"ui.avatar.tab.head", "ui.avatar.tab.eyes", "ui.avatar.tab.features", "ui.avatar.tab.ears", "ui.avatar.tab.horns", "ui.avatar.tab.hair", "ui.avatar.tab.expressions"}), std::move(body)});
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

/// Groupes de la bibliothèque rangés sous un emplacement de vêtement (−1 : tous).
bool InSlot(PieceGroup group, int slot) {
	if (group == PieceGroup::Hair || group == PieceGroup::Body)
		return false; // menus « Visage » et « Morphologie »
	switch (slot < 0 ? Slot::Count : Slot(slot)) {
	case Slot::Head: return group == PieceGroup::Head;
	case Slot::Face: return group == PieceGroup::Face;
	case Slot::Neck: return group == PieceGroup::Neck;
	case Slot::Torso: return group == PieceGroup::Torso;
	case Slot::Back: return group == PieceGroup::Back;
	case Slot::Hands: return group == PieceGroup::Arms || group == PieceGroup::Held;
	case Slot::Belt: return group == PieceGroup::Waist;
	case Slot::Legs: return group == PieceGroup::Legs;
	case Slot::Feet: return group == PieceGroup::Feet;
	case Slot::Underlay: return false;
	default: return true;
	}
}

W CatalogTab(App &app, Studio *s) {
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
		LibraryCard(app, s, [s](const PieceTemplate &t) { return InSlot(t.group, s->slotFilter) && Matches(s->search, Name("ui.avatar.piece.", t.id), t.id, {}); }, s->slotFilter == int(Slot::Back) ? 2.6f : 0.45f),
	});
}

W LayersTab(App &app, Studio *s) {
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
	if (auto worn = WornPieces(app, s, [](const PieceTemplate &) { return true; }))
		out.Child(Card("ui.avatar.section.worn_pieces", CHECKROOM, std::move(*worn)));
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
												  RowTool(ARROW_DOWNWARD, "ui.avatar.layer.lower", [s, l] { l->priority = parameters::layer::kPriority.Clamp(l->priority - 5), s->Touch(); }, l->priority <= parameters::layer::kPriority.min),
												  ui::Label(std::to_string(l->priority)).Width(36).TextAlign(ui::TextAlign::Center).Bold(),
												  RowTool(ARROW_UPWARD, "ui.avatar.layer.raise", [s, l] { l->priority = parameters::layer::kPriority.Clamp(l->priority + 5), s->Touch(); }, l->priority >= parameters::layer::kPriority.max),
											  })),
		Slide(s, "ui.avatar.layer.shellOffset", l->shellOffset, def ? parameters::layer::kShellOffset.WithDefault(def->shellOffset) : parameters::layer::kShellOffset),
		Check(s, "ui.avatar.layer.hideBody", l->hideBodyVoxels),
		Check(s, "ui.avatar.layer.physics", l->physics),
	});
	if (l->physics) {
		edit.Child(Slide(s, "ui.avatar.layer.stiffness", l->stiffness, parameters::layer::kStiffness));
		edit.Child(Slide(s, "ui.avatar.layer.damping", l->damping, parameters::layer::kDamping));
	}
	edit.Child(Note("ui.avatar.layer.note"));
	out.Child(Card("ui.avatar.layer.controls", TUNE, std::move(edit)));
	return out;
}

W SocketsTab(App &app, Studio *s) {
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
	out.Child(LibraryCard(app, s, [](const PieceTemplate &t) { return t.kind == PieceKind::Accessory && t.group != PieceGroup::Head && t.group != PieceGroup::Face && t.group != PieceGroup::Body; }));
	return out;
}

/// Le personnage d'origine, vêtu de ce skin.
W SkinThumb(App &app, Studio *s, const std::string &id) {
	ThumbnailCache::Request r;
	r.id = "skin/" + id, r.key = 1, r.yaw = 0.35f;
	r.look = [id] { return SkinAppearance(id); };
	r.skin = [&app, id] { return app.content.PlayerSkinPixels(id); };
	return ui::Custom([s, r = std::move(r)](sdl3::Canvas &c, const sdl3::FRect &area) { s->thumbnails.Draw(c, area, r); });
}

W SkinTab(App &app, Studio *s) {
	const std::string id = s->draft.baseSkin;
	W preview = ui::Row().Gap(10).AlignItems(ui::Align::Center).Children({
		SkinThumb(app, s, id).Width(84).Height(110).Class("avatar-thumb"),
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
	W body = s->Tab() == 1 ? LayersTab(app, s) : s->Tab() == 2 ? SocketsTab(app, s) : s->Tab() == 3 ? SkinTab(app, s) : CatalogTab(app, s);
	return Stack({Tabs(s, {"ui.avatar.tab.catalog", "ui.avatar.tab.layers", "ui.avatar.tab.sockets", "ui.avatar.tab.skin"}), std::move(body)});
}

// ── Couleurs & effets ───────────────────────────────────────────────────────

W PaletteTab(App &app, Studio *s) {
	W presets = ui::Box().Display(ui::Display::Grid).GridColumns(Columns(s, 4)).Gap(6);
	for (const PalettePreset &p : PalettePresets())
		presets.Child(ui::Custom([p, label = Name("ui.avatar.preset.", p.id)](sdl3::Canvas &c, const sdl3::FRect &r) {
			const float w = r.w / 5.f;
			for (int i = 0; i < 5; ++i)
				c.FillRect({r.x + w * float(i), r.y, w + 0.5f, r.h - 17.f}, p.colors[size_t(i)]);
			Caption(c, r, label);
		}).Class("avatar-thumb").Height(48).Padding(4).OnButtonLeft([s, id = p.id] { s->Do([s, id] { ApplyPalettePreset(s->draft, id); }); }));
	W roles = ui::Box().Display(ui::Display::Grid).GridColumns(Columns(s, 5)).Gap(6);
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
					  t->emission = parameters::surface::kStartEmission;
				  s->Touch();
			  })),
		Field(L("ui.avatar.color.pattern"), Choice(Names("ui.avatar.pat.", PatternType::Count, PatternId), int(e.pattern), [s, t](int i) { t->pattern = PatternType(i), s->Touch(); })),
		Slide(s, "ui.avatar.color.roughness", e.roughness, parameters::surface::kRoughness),
	});
	if (e.material == MaterialType::Emissive)
		edit.Child(Slide(s, "ui.avatar.color.emission", e.emission, parameters::surface::kEmission.WithDefault(parameters::surface::kStartEmission)));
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
					 Slide(s, "ui.avatar.fx.wear", fx.wear, parameters::surface::kWear),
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
	const ui::Context::Interaction it = u.Interact(u.MakeId("##voxel_slice"), grid, sdl3::SystemCursor::CROSSHAIR);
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
					   Slide(s, "ui.avatar.voxel.offset_x", g.offset[0], parameters::voxels::kOffset),
					   Slide(s, "ui.avatar.voxel.offset_y", g.offset[1], parameters::voxels::kOffset),
					   Slide(s, "ui.avatar.voxel.offset_z", g.offset[2], parameters::voxels::kOffset),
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
	const ui::Theme &th = s->Ui(app).Style();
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

// ── Rail ────────────────────────────────────────────────────────────────────

W Rail(Studio *s) {
	static constexpr struct {
		Icon icon;
		const char *shortKey, *key;
	} kItems[] = {{STRAIGHTEN, "ui.avatar.rail.morphology", "ui.avatar.cat.morphology"}, {FACE, "ui.avatar.rail.face", "ui.avatar.cat.face"},
				  {CHECKROOM, "ui.avatar.rail.outfit", "ui.avatar.cat.outfit"},			 {PALETTE, "ui.avatar.rail.colors", "ui.avatar.cat.colors"},
				  {VIEW_IN_AR, "ui.avatar.rail.voxels", "ui.avatar.cat.voxels"},			 {STYLE, "ui.avatar.rail.wardrobe", "ui.avatar.cat.wardrobe"}};
	W rail = ui::Row().Class("avatar-rail").Gap(2).Padding(4);
	for (int i = 0; i < int(StudioCategory::Count); ++i)
		rail.Child(ui::Column()
					   .Class(s->category == StudioCategory(i) ? "avatar-rail-item selected" : "avatar-rail-item")
					   .Grow()
					   .Height(46)
					   .Gap(2)
					   .Justify(ui::Justify::Center)
					   .AlignItems(ui::Align::Center)
					   .Tooltip(L(kItems[i].key))
					   .OnButtonLeft([s, i] { s->Do([s, i] { s->Select(StudioCategory(i)); }); })
					   .Children({
						   ui::ImageView(Ico(kItems[i].icon)).Width(20).Height(20).PassThrough(),
						   ui::Label(L(kItems[i].shortKey)).FontSize(10.5f).TextAlign(ui::TextAlign::Center).PassThrough(),
					   }));
	return rail;
}

// ── Galerie de skins ────────────────────────────────────────────────────────

W SkinGallery(App &app, Studio *s) {
	const ui::Theme &th = s->Ui(app).Style();
	if (!app.content.FindSkin(s->selectedSkin) && !app.content.skins.empty())
		s->selectedSkin = app.content.skins.front().id;
	std::vector<std::string> shown;
	const std::string q = String(s->skinQuery).ToLower();
	for (const SkinDef &sk : app.content.skins)
		if (q.empty() || String(sk.name).ToLower().find(q) != std::string::npos || String(sk.id).ToLower().find(q) != std::string::npos)
			shown.push_back(sk.id);
	const int cols = Columns(s, 4), perPage = cols * 6;
	const int pages = std::max(1, (int(shown.size()) + perPage - 1) / perPage);
	s->skinPage = std::clamp(s->skinPage, 0, pages - 1);
	const auto turn = [s, pages](int d) { return [s, pages, d] { s->skinPage = std::clamp(s->skinPage + d, 0, pages - 1), s->Touch(); }; };
	W top = ui::Column().Gap(6).Children({
		ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
			ui::ToolButton(Ico(ARROW_BACK)).Tooltip(L("ui.avatar.skin.gallery.back")).OnClick([s] { s->skinPickerOpen = false, s->Touch(); }),
			ui::Label(L("ui.avatar.skin.gallery.title")).Bold().Color(th.accent).Grow(),
			ui::ToolButton(Ico(CHEVRON_LEFT)).Tooltip(L("ui.avatar.previous_page")).Disabled(s->skinPage == 0).OnClick(turn(-1)),
			ui::Label(ui::TrF("ui.page", s->skinPage + 1, pages)).TextAlign(ui::TextAlign::Center),
			ui::ToolButton(Ico(CHEVRON_RIGHT)).Tooltip(L("ui.avatar.next_page")).Disabled(s->skinPage + 1 >= pages).OnClick(turn(1)),
		}),
		ui::LineEdit().Id("avatar_skin_search").Bind(s->skinQuery).Placeholder(L("ui.skin_search.placeholder")).OnEdited([s] { s->skinPage = 0, s->Touch(); }),
	});
	const auto tile = [&app, s](const std::string &id, bool selected, float height, std::function<void()> pick) {
		return SkinThumb(app, s, id).Class(selected ? "avatar-thumb selected" : "avatar-thumb").Height(height).Tooltip(id).OnButtonLeft(std::move(pick));
	};
	W side = ui::Column().Class("avatar-panel").Gap(8).Padding(10);
	if (const std::string id = s->selectedSkin; app.content.FindSkin(id)) {
		const std::string label = id.substr(id.find(':') + 1);
		side.Child(tile(id, false, 170.f, [] {}));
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
	W grid = ui::Box().Display(ui::Display::Grid).GridColumns(cols).Gap(6).OnWheelY([turn](float dy) { turn(dy > 0 ? -1 : 1)(); });
	for (int i = s->skinPage * perPage; i < std::min(int(shown.size()), (s->skinPage + 1) * perPage); ++i) {
		const std::string id = shown[size_t(i)];
		grid.Child(tile(id, id == s->selectedSkin, 86.f, [s, id] { s->selectedSkin = id, s->Touch(); }));
	}
	W list = shown.empty() ? ui::EmptyState(Ico(SEARCH), L("ui.no.skin.matches.the.search")) : std::move(grid);
	return ui::Column().Class("avatar-inspector").Grow().Gap(8).Padding(8).Children({std::move(top), std::move(side), std::move(list)});
}

} // namespace

void SculptVoxels(AvatarStudio &studio, ui::Context &view, bool hovered) { SculptView(&studio, view, hovered); }

W BuildAvatarInspector(App &app, float width) {
	Studio *s = app.avatarStudio.get();
	s->panelWidth = width;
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
	default: panel = MorphologyPanel(app, s); break;
	}
	return ui::Column().Class("avatar-inspector").Grow().Children({
		Rail(s),
		ui::Label(L(kTitles[int(s->category)])).Bold().FontSize(14.f).Padding(math::Sides{8, 12, 2, 12}),
		ui::Scroll().Id(std::format("avatar_panel_{}_{}", int(s->category), s->Tab())).Grow().MinHeight(0.f).OverflowX(ui::Overflow::Hidden).Child(ui::Column().Padding(10).Child(std::move(panel))),
	});
}

} // namespace voxelia::avatar
