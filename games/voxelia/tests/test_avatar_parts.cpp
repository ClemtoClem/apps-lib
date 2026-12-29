// Personnage : oreilles, cornes, ailes, queue, bas du corps, poitrine, accessoires et marques du visage.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include <i18n/i18n.hpp>
#include <sdl3/render/canvas.hpp>

#include "voxelia/avatar/geometry.hpp"
#include "voxelia/avatar/library.hpp"
#include "voxelia/avatar/marks.hpp"
#include "voxelia/avatar/mesh.hpp"
#include "voxelia/avatar/piece.hpp"

using namespace voxelia::avatar;
using voxel::AvatarPart;

namespace {

constexpr AppendixType kMenus[] = {AppendixType::Ears, AppendixType::Horns, AppendixType::Wings, AppendixType::Tail};

Ornament Jewel(OrnamentShape shape = OrnamentShape::Ring) {
	Ornament o;
	o.shape = shape, o.side = OrnamentSide::Left, o.at = 0.25f, o.size = 1.5f, o.role = "accent", o.ownColor = true, o.color = {12, 34, 56, 255};
	return o;
}
LowerBody Lower(float size, int limbs) {
	LowerBody l;
	l.width = l.length = l.spread = size, l.limbs = limbs;
	return l;
}
Appearance Bare(Gender gender = Gender::Feminine) {
	Appearance a = DefaultAppearance();
	a.layers.clear(), a.sockets.clear(), a.appendices.clear();
	a.rig.gender = gender;
	a.face.hair = HairStyle::None;
	return a;
}
/// Toutes les nouveautés réglées sur autre chose que leur valeur de départ.
Appearance Dressed() {
	Appearance a = Bare();
	a.rig.proportions.bust = 1.5f;
	a.rig.bodyPlan = BodyPlan::Scorpion;
	a.rig.lower = {.width = 1.2f, .length = 0.8f, .spread = 1.3f, .limbs = 6, .colorRole = "metal", .accentRole = "glow", .ownColors = true, .color = {1, 2, 3, 255}, .accentColor = {4, 5, 6, 255}, .ornaments = {Jewel(OrnamentShape::Cuff)}};
	a.face.ears = EarShape::Drooping;
	a.face.earOffset = {0.1f, -0.1f, 0.05f}, a.face.earRotation = {10.f, -20.f, 30.f};
	a.face.earOwnColor = true, a.face.earColor = {7, 8, 9, 255};
	a.face.earOrnaments = {Jewel(), Jewel(OrnamentShape::Bell)};
	Appendix horns = MakeAppendix(AppendixType::Horns, "ibex");
	horns.count = 4, horns.offset = {0.1f, 0.2f, -0.1f}, horns.rotation = {5.f, 6.f, 7.f};
	horns.ownColors = true, horns.color = {10, 11, 12, 255}, horns.accentColor = {13, 14, 15, 255}, horns.ornaments = {Jewel(OrnamentShape::Gem)};
	a.appendices.push_back(horns);
	return a;
}

/// Ce que voit le joueur : positions, normales et couleurs mises à part.
std::vector<math::FVector3> Points(const Geometry &g) {
	std::vector<math::FVector3> out;
	for (const Quad &q : g.quads)
		out.insert(out.end(), q.p.begin(), q.p.end());
	return out;
}
bool Same(const std::vector<math::FVector3> &a, const std::vector<math::FVector3> &b) {
	if (a.size() != b.size())
		return false;
	for (size_t i = 0; i < a.size(); ++i)
		if ((a[i] - b[i]).Length() > 1e-6f)
			return false;
	return true;
}
/// Point le plus en avant du buste (−Z devant), à hauteur de poitrine.
float Front(const Appearance &a, QuadGroup group) {
	const RigGeom rg = MakeRigGeom(a);
	float front = 0.f;
	for (const Quad &q : BuildGeometry(a).quads)
		if (q.group == group && q.bone == uint8_t(AvatarPart::Body))
			for (const math::FVector3 &p : q.p)
				if (p.y > rg.bodyTop * 0.55f && p.y < rg.bodyTop * 0.85f)
					front = std::min(front, p.z);
	return front;
}
/// Dans les budgets, dans les trois mètres et sans sommet perdu, à chaque niveau de détail.
void ExpectWearable(Appearance a, const std::string &what) {
	Sanitize(a);
	const Validation v = Validate(a);
	const bool ok = v.errors.empty() && FitsWorld(AvatarBounds(a)) && v.stats.triangles <= BudgetLimits{}.maxTriangles;
	if (!ok)
		std::printf("%s : %d triangles, %zu erreur(s)\n", what.c_str(), v.stats.triangles, v.errors.size());
	EXPECT_TRUE(ok);
	const AvatarModel m(a, {}, 1);
	int last = std::numeric_limits<int>::max();
	for (int lod = 0; lod < AvatarModel::kLods; ++lod) {
		EXPECT_EQ(m.Mesh(lod).chains.size(), m.Mesh(0).chains.size());
		EXPECT_LE(m.Mesh(lod).triangles, last);
		last = m.Mesh(lod).triangles;
		for (const BakedQuad &q : m.Mesh(lod).quads)
			for (const auto &n : q.vn)
				if (!std::isfinite(n.Length()) || std::fabs(n.Length() - 1.f) > 0.02f) {
					std::printf("%s : normale fausse au niveau %d\n", what.c_str(), lod);
					EXPECT_TRUE(false);
					return;
				}
	}
}

} // namespace

TEST(AvatarParts, EverySettingSurvivesJsonAndShareCode) {
	Appearance a = Dressed();
	Sanitize(a);
	for (const auto &back : {FromJsonText(ToJsonText(a, true)), DecodeShareCode(EncodeShareCode(a))}) {
		REQUIRE(back.has_value());
		EXPECT_EQ(AppearanceHash(*back), AppearanceHash(a));
		EXPECT_EQ(back->rig.lower.limbs, 6);
		EXPECT_EQ(back->rig.lower.ornaments.size(), size_t(1));
		EXPECT_EQ(back->face.earOrnaments.size(), size_t(2));
		EXPECT_TRUE(back->face.earOrnaments[1].shape == OrnamentShape::Bell && back->face.earOrnaments[1].side == OrnamentSide::Left);
		REQUIRE(back->appendices.size() == 1);
		EXPECT_TRUE(back->appendices[0].ownColors && back->appendices[0].accentColor.b == 15);
		EXPECT_EQ(back->appendices[0].rotation, a.appendices[0].rotation);
	}
	// Chaque réglage compte : sans cela, le modèle affiché ne serait pas refait.
	const std::vector<std::function<void(Appearance &)>> changes{
		[](Appearance &b) { b.rig.proportions.bust = 0.4f; },	[](Appearance &b) { b.rig.lower.width = 0.9f; },
		[](Appearance &b) { b.rig.lower.limbs = 8; },			[](Appearance &b) { b.rig.lower.color.r = 99; },
		[](Appearance &b) { b.rig.lower.ornaments.clear(); },	[](Appearance &b) { b.face.earOffset[1] = 0.2f; },
		[](Appearance &b) { b.face.earRotation[2] = 1.f; },		[](Appearance &b) { b.face.earColor.g = 99; },
		[](Appearance &b) { b.face.earOrnaments[0].at = 0.9f; }, [](Appearance &b) { b.appendices[0].offset[0] = 0.f; },
		[](Appearance &b) { b.appendices[0].rotation[0] = 0.f; }, [](Appearance &b) { b.appendices[0].color.b = 99; },
		[](Appearance &b) { b.appendices[0].ornaments[0].size = 1.f; }};
	for (const auto &change : changes) {
		Appearance b = a;
		change(b);
		EXPECT_NE(AppearanceHash(b), AppearanceHash(a));
	}
}

TEST(AvatarParts, OutOfRangeSettingsAreBroughtBack) {
	Appearance a = Dressed();
	a.rig.proportions.bust = 80.f;
	a.rig.lower.width = std::nanf(""), a.rig.lower.limbs = 900;
	a.face.earOffset = {9.f, std::nanf(""), -9.f};
	a.face.earOrnaments.assign(50, Jewel());
	a.face.earOrnaments[0].at = -4.f, a.face.earOrnaments[0].size = 1e9f;
	a.appendices[0].count = 5000, a.appendices[0].offset = {-9.f, 9.f, std::nanf("")};
	Sanitize(a);
	EXPECT_TRUE(Validate(a).errors.empty());
	EXPECT_LE(a.rig.proportions.bust, 2.f);
	EXPECT_TRUE(std::isfinite(a.rig.lower.width));
	EXPECT_LE(LowerLimbs(a.rig.bodyPlan, a.rig.lower), LowerTraitsOf(a.rig.bodyPlan).most);
	EXPECT_LE(a.face.earOrnaments.size(), kMaxOrnaments);
	EXPECT_TRUE(a.face.earOrnaments[0].at >= 0.f && a.face.earOrnaments[0].size <= 2.5f);
	for (const std::array<float, 3> &v : {a.face.earOffset, a.appendices[0].offset})
		for (const float x : v)
			EXPECT_TRUE(std::isfinite(x) && std::fabs(x) <= 0.4001f);
	EXPECT_LE(a.appendices[0].count, AppendixCounts(AppendixType::Horns).second);
	// Des pattes par paires restent par paires.
	for (int plan = 0; plan < int(BodyPlan::Count); ++plan)
		for (int limbs = 0; limbs < 16; ++limbs) {
			const LowerTraits t = LowerTraitsOf(BodyPlan(plan));
			const int n = LowerLimbs(BodyPlan(plan), Lower(1.f, limbs));
			EXPECT_TRUE(t.most == 0 || (n >= t.least && n <= t.most && n % t.step == 0));
		}
}

TEST(AvatarParts, EveryAppendixModelIsWearable) {
	for (const AppendixType type : kMenus)
		for (const std::string &variant : AppendixVariants(type))
			for (const bool most : {false, true}) {
				Appearance a = Bare();
				Appendix ap = MakeAppendix(type, variant);
				if (most) // le plus grand nombre, au plus large
					ap.count = AppendixCounts(type).second, ap.size = 2.f, ap.length = 2.f;
				a.appendices.push_back(ap);
				ExpectWearable(a, std::string(AppendixId(type)) + "/" + variant + (most ? " au plus grand" : ""));
			}
}

TEST(AvatarParts, EveryLowerBodyIsWearable) {
	for (int plan = 0; plan < int(BodyPlan::Count); ++plan)
		for (const float size : {0.f, 1.f, 9.f}) {
			Appearance a = Bare();
			a.rig.bodyPlan = BodyPlan(plan);
			if (size != 1.f)
				a.rig.lower = Lower(size, size > 1.f ? 12 : 1);
			ExpectWearable(a, std::string(BodyPlanId(BodyPlan(plan))) + " × " + std::to_string(size));
		}
}

TEST(AvatarParts, EveryOrnamentHangsOnEveryPart) {
	const auto count = [](const Appearance &a) { return BuildGeometry(a).quads.size(); };
	for (int s = 0; s < int(OrnamentShape::Count); ++s) {
		Ornament o = Jewel(OrnamentShape(s));
		o.side = OrnamentSide::Both;
		Appearance ears = Bare();
		ears.face.ears = EarShape::Pointed;
		const size_t bare = count(ears);
		ears.face.earOrnaments = {o};
		const size_t both = count(ears);
		EXPECT_GT(both, bare);
		ears.face.earOrnaments[0].side = OrnamentSide::Right;
		EXPECT_EQ((count(ears) - bare) * 2, both - bare); // une oreille sur deux
		for (const AppendixType type : kMenus) {
			Appearance a = Bare();
			a.appendices = {MakeAppendix(type)};
			const size_t before = count(a);
			a.appendices[0].ornaments = {o};
			EXPECT_GT(count(a), before);
		}
	}
	for (int plan = 0; plan < int(BodyPlan::Count); ++plan) {
		Appearance a = Bare();
		a.rig.bodyPlan = BodyPlan(plan);
		const size_t before = count(a);
		Ornament o = Jewel(OrnamentShape::Cuff);
		o.side = OrnamentSide::Both;
		a.rig.lower.ornaments = {o};
		if (count(a) <= before)
			std::printf("aucun accessoire sur %s\n", BodyPlanId(BodyPlan(plan)));
		EXPECT_GT(count(a), before);
	}
}

TEST(AvatarParts, PlaceTiltAndColourMoveOnlyThePart) {
	Appearance a = Bare();
	a.appendices = {MakeAppendix(AppendixType::Horns, "curved")};
	const auto body = [](const Appearance &x) {
		Geometry g = BuildGeometry(x);
		std::erase_if(g.quads, [](const Quad &q) { return q.group == QuadGroup::Appendix; });
		return Points(g);
	};
	const auto all = Points(BuildGeometry(a)), rest = body(a);
	for (const auto &change : std::vector<std::function<void(Appendix &)>>{[](Appendix &x) { x.offset = {0.05f, 0.1f, 0.f}; }, [](Appendix &x) { x.rotation = {30.f, 0.f, 0.f}; }, [](Appendix &x) { x.rotation = {0.f, 30.f, 0.f}; }, [](Appendix &x) { x.rotation = {0.f, 0.f, 30.f}; }}) {
		Appearance b = a;
		change(b.appendices[0]);
		EXPECT_FALSE(Same(Points(BuildGeometry(b)), all));
		EXPECT_TRUE(Same(body(b), rest));
	}
	Appearance painted = a;
	painted.appendices[0].ownColors = true, painted.appendices[0].color = {1, 200, 3, 255};
	const Geometry g = BuildGeometry(painted);
	EXPECT_TRUE(Same(Points(g), all));
	EXPECT_TRUE(std::ranges::any_of(g.quads, [](const Quad &q) { return q.group == QuadGroup::Appendix && q.paint.color.g == 200; }));
}

TEST(AvatarParts, CheekMarksAreColourOnly) {
	for (const JointStyle style : {JointStyle::Sculpted, JointStyle::Chamfer, JointStyle::Cubes})
		for (int h = 0; h < int(HeadShape::Count); ++h) {
			Appearance plain = Bare();
			plain.rig.jointStyle = style, plain.face.headShape = HeadShape(h);
			plain.face.blush = plain.face.warPaint = plain.face.scar = plain.face.makeup = plain.face.whiskers = false;
			Appearance marked = plain;
			marked.face.blush = marked.face.warPaint = marked.face.scar = marked.face.whiskers = true; // le fard suit les paupières mobiles
			const Geometry a = BuildGeometry(plain), b = BuildGeometry(marked);
			EXPECT_TRUE(Same(Points(a), Points(b))); // aucun relief ajouté
			const auto painted = [](const Geometry &g) { return std::ranges::count_if(g.quads, [](const Quad &q) { return q.canvas; }); };
			EXPECT_EQ(painted(a), 0);
			if (!painted(b))
				std::printf("marques invisibles : tête %s\n", HeadShapeId(HeadShape(h)));
			EXPECT_GT(painted(b), 0);
		}
	// Les marques changent la peau à leur place, et seulement là.
	Face f;
	f.blush = true;
	const RigGeom rg = MakeRigGeom(Bare());
	const sdl3::Color skin{200, 160, 130, 255};
	const auto moved = [&](float x, float y) {
		const sdl3::Color c = PaintMarks(f, rg, x, y, 0.004f, skin);
		return std::abs(int(c.r) - int(skin.r)) + std::abs(int(c.g) - int(skin.g)) + std::abs(int(c.b) - int(skin.b));
	};
	EXPECT_GT(moved(0.15f, rg.headH * 0.335f), 10);
	EXPECT_GT(moved(-0.15f, rg.headH * 0.335f), 10);
	EXPECT_EQ(moved(0.f, rg.headH * 0.9f), 0);
	EXPECT_FALSE(HasMarks(Face{}));
}

TEST(AvatarParts, ChestVolumeIsForWomenAndClothesFollow) {
	Appearance a = Bare(Gender::Feminine);
	const auto at = [&a](float bust) {
		a.rig.proportions.bust = bust;
		return Front(a, QuadGroup::Body);
	};
	const float flat = at(0.f), medium = at(1.f), large = at(2.f);
	EXPECT_LT(medium, flat); // vers l'avant : −Z
	EXPECT_LT(large, medium - 0.01f);
	TogglePart(a, "tunic");
	const float shirt = Front(a, QuadGroup::Layer);
	EXPECT_LT(shirt, large); // le vêtement reste devant
	for (const Gender other : {Gender::Neutral, Gender::Masculine}) {
		Appearance b = Bare(other);
		b.rig.proportions.bust = 0.f;
		const auto none = Points(BuildGeometry(b));
		b.rig.proportions.bust = 2.f;
		EXPECT_TRUE(Same(Points(BuildGeometry(b)), none));
	}
}

TEST(AvatarParts, HumanLegsTakeTheirThickness) {
	Appearance a = Bare();
	const float normal = MakeRigGeom(a).legHalf;
	a.rig.lower.width = 1.4f;
	EXPECT_GT(MakeRigGeom(a).legHalf, normal * 1.3f);
	a.rig.bodyPlan = BodyPlan::Lamia;
	EXPECT_NEAR(MakeRigGeom(a).legHalf, normal, 1e-5f);
	// Une pièce de la bibliothèque suit la jambe plus épaisse.
	a.rig.bodyPlan = BodyPlan::Humanoid;
	a.pieces.push_back(*MakePiece(Bare(), "jeans"));
	Sanitize(a);
	const BodyShape body(a);
	EXPECT_TRUE(FindOverlaps(a, body, PlacePieces(a, body)).empty());
}

TEST(AvatarParts, EveryLibraryPieceHasItsMenu) {
	std::map<PieceTopic, int> filled;
	for (const PieceTemplate &t : PieceTemplates()) {
		int menus = 0;
		for (int i = 0; i < int(PieceTopic::Count); ++i)
			if (Suits(PieceTopic(i), t.id, t.group))
				++menus, ++filled[PieceTopic(i)];
		if (t.group != PieceGroup::Hair && t.group != PieceGroup::Body)
			++menus; // le catalogue des tenues montre tous les autres groupes
		if (!menus)
			std::printf("sans menu : %s\n", t.id.c_str());
		EXPECT_GT(menus, 0);
		const auto piece = MakePiece(Bare(), t.id);
		REQUIRE(piece.has_value());
		EXPECT_TRUE(GroupOf(*piece) == t.group); // une pièce portée revient dans le menu de son modèle
	}
	for (int i = 0; i < int(PieceTopic::Count); ++i)
		EXPECT_GT(filled[PieceTopic(i)], 0);
}

TEST(AvatarParts, EveryChoiceHasANameInEveryLanguage) {
	std::vector<std::string> needed;
	const auto need = [&](const std::string &prefix, const char *id) { needed.push_back("ui.avatar." + prefix + id); };
	for (int i = 0; i < int(BodyPlan::Count); ++i)
		need("body.", BodyPlanId(BodyPlan(i)));
	for (int i = 0; i < int(EarShape::Count); ++i)
		need("ear.", EarShapeId(EarShape(i)));
	for (int i = 0; i < int(OrnamentShape::Count); ++i)
		need("ornament.", OrnamentShapeId(OrnamentShape(i)));
	for (int i = 0; i < int(OrnamentSide::Count); ++i)
		need("ornament.side.", OrnamentSideId(OrnamentSide(i)));
	for (int t = 0; t < int(AppendixType::Count); ++t) {
		need("appendix.", AppendixId(AppendixType(t)));
		for (const std::string &v : AppendixVariants(AppendixType(t)))
			need("variant.", v.c_str());
	}
	for (const char *id : {"flat", "small", "medium", "large", "extra"})
		need("bust.", id);
	for (const char *code : {"fr", "en", "ja", "zh-CN"}) {
		i18n::Translator tr;
		REQUIRE(tr.LoadFile(std::filesystem::path("games/voxelia/i18n") / (std::string(code) + ".json")).IsOk());
		std::map<std::string, bool> known;
		for (const auto &[key, value] : tr.Table())
			known[std::string(key)] = !value.empty();
		for (const std::string &key : needed) {
			if (!known[key])
				std::printf("%s : %s\n", code, key.c_str());
			EXPECT_TRUE(known[key]);
		}
	}
}
