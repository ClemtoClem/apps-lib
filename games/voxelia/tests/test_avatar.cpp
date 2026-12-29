// Personnage du joueur : données, limites, partage, géométrie, sculpture et expressions.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>

#include <sdl3/render/canvas.hpp>

#include "voxelia/avatar/appearance.hpp"
#include "voxelia/avatar/geometry.hpp"
#include "voxelia/avatar/mesh.hpp"
#include "voxelia/avatar/voxel_io.hpp"

using namespace voxelia::avatar;
namespace fs = std::filesystem;

namespace {

/// Une apparence qui remplit toutes les rubriques.
Appearance Rich() {
	Appearance a = DefaultAppearance();
	ApplySpecies(a, Species::Tiger, Gender::Feminine);
	a.name = "Essai « é »";
	a.rig.proportions.headScale = 1.1f;
	TogglePart(a, "helmet_knight");
	TogglePart(a, "cape");
	ToggleSocket(a, "back_sword");
	ShapePiece s;
	s.kind = ShapeKind::Cone;
	s.size = {0.3f, 0.4f, 0.3f};
	a.shapes.push_back(s);
	CustomVoxelLayer l;
	l.name = "relief";
	SetVoxel(l.grid, 2, 3, 4, Voxel{200, 40, 30, 255});
	SetVoxel(l.grid, 5, 5, 5, Voxel{10, 240, 30, 255});
	a.customLayers.push_back(l);
	Sanitize(a);
	return a;
}

fs::path Temp(const char *name) {
	const fs::path dir = fs::temp_directory_path() / "voxelia_test_avatar";
	fs::create_directories(dir);
	return dir / name;
}

/// Grille asymétrique, pour qu'un axe retourné se voie.
CustomVoxelGrid Corner() {
	CustomVoxelGrid g;
	const Voxel red{250, 0, 0, 255}, blue{0, 0, 250, 255};
	for (int x = 0; x < 4; ++x)
		SetVoxel(g, x, 0, 0, red);
	for (int y = 1; y < 3; ++y)
		SetVoxel(g, 0, y, 0, blue);
	SetVoxel(g, 0, 0, 1, blue);
	return g;
}

/// Voxels occupés, ramenés à l'origine : la position absolue dépend du cadrage de l'import.
std::set<std::array<int, 6>> Cells(const CustomVoxelGrid &g) {
	std::set<std::array<int, 6>> out;
	int lx = 999, ly = 999, lz = 999;
	for (int pass = 0; pass < 2; ++pass)
		for (int z = 0; z < 64; ++z)
			for (int y = 0; y < 64; ++y)
				for (int x = 0; x < 64; ++x) {
					if (!g.InBounds(x, y, z) || g.At(x, y, z).Empty())
						continue;
					const Voxel &v = g.At(x, y, z);
					if (pass == 0)
						lx = std::min(lx, x), ly = std::min(ly, y), lz = std::min(lz, z);
					else
						out.insert({x - lx, y - ly, z - lz, v.r, v.g, v.b});
				}
	return out;
}

} // namespace

TEST(Avatar, JsonAndShareCodeKeepTheWholeLook) {
	const Appearance a = Rich();
	const auto json = FromJsonText(ToJsonText(a, true));
	EXPECT_TRUE(json.has_value());
	EXPECT_EQ(AppearanceHash(*json), AppearanceHash(a));
	EXPECT_EQ(json->name, a.name);
	const std::string code = EncodeShareCode(a);
	EXPECT_LT(code.size(), size_t(8000));
	const auto shared = DecodeShareCode(code);
	EXPECT_TRUE(shared.has_value());
	EXPECT_EQ(AppearanceHash(*shared), AppearanceHash(a));
}

TEST(Avatar, HashFollowsEveryVisibleChange) {
	const Appearance a = Rich();
	Appearance b = a;
	b.rig.proportions.waist += 0.05f;
	EXPECT_NE(AppearanceHash(a), AppearanceHash(b));
	b = a, b.palette[0].color.r ^= 0x40;
	EXPECT_NE(AppearanceHash(a), AppearanceHash(b));
	b = a, SetVoxel(b.customLayers[0].grid, 1, 1, 1, Voxel{1, 2, 3, 255});
	EXPECT_NE(AppearanceHash(a), AppearanceHash(b));
}

TEST(Avatar, DamagedCodesAreRefusedWithoutCrashing) {
	EXPECT_FALSE(DecodeShareCode("").has_value());
	EXPECT_FALSE(DecodeShareCode("VXA1:").has_value());
	EXPECT_FALSE(DecodeShareCode("autre chose").has_value());
	EXPECT_FALSE(FromJsonText("{\"rig\": ").has_value());
	const std::string code = EncodeShareCode(Rich());
	for (size_t i = 5; i < code.size(); i += 7) { // tronqué, puis abîmé : jamais de plantage, jamais hors limites
		(void)DecodeShareCode(code.substr(0, i));
		std::string bad = code;
		bad[i] = bad[i] == 'A' ? 'B' : 'A';
		if (const auto got = DecodeShareCode(bad))
			EXPECT_TRUE(std::isfinite(got->rig.proportions.globalScale));
	}
}

TEST(Avatar, SanitizeBringsAnyLookBackWithinLimits) {
	Appearance a = Rich();
	a.rig.proportions.globalScale = 40.f;
	a.rig.proportions.legLength = std::nanf("");
	for (int i = 0; i < 200; ++i) {
		a.shapes.push_back(ShapePiece{});
		a.appendices.push_back(Appendix{});
		a.customLayers.push_back(CustomVoxelLayer{});
	}
	a.layers.push_back(AvatarLayer{.partId = "does_not_exist"});
	EXPECT_FALSE(Validate(a).errors.empty());
	Sanitize(a);
	const Validation v = Validate(a);
	for (const std::string &e : v.errors)
		std::printf("reste : %s\n", e.c_str());
	EXPECT_TRUE(v.errors.empty());
	EXPECT_TRUE(std::isfinite(a.rig.proportions.legLength));
}

TEST(Avatar, PngPortraitCarriesTheLook) {
	const Appearance a = Rich();
	const std::vector<uint8_t> px(32 * 32 * 4, 128);
	const std::string path = Temp("portrait.png").string();
	EXPECT_TRUE(SaveSharePng(path, px, 32, 32, a));
	const auto b = LoadSharePng(path);
	EXPECT_TRUE(b.has_value());
	EXPECT_EQ(AppearanceHash(*b), AppearanceHash(a));
	EXPECT_FALSE(LoadSharePng(Temp("absent.png").string()).has_value());
}

TEST(Avatar, EverySpeciesAndGenderBuildsAValidBody) {
	for (int s = 0; s < int(Species::Count); ++s)
		for (int g = 0; g < 3; ++g) {
			Appearance a = DefaultAppearance();
			ApplySpecies(a, Species(s), Gender(g));
			EXPECT_TRUE(Validate(a).errors.empty());
			const Geometry geo = BuildGeometry(a);
			EXPECT_GT(geo.quads.size(), size_t(40));
			for (const Quad &q : geo.quads) {
				EXPECT_LT(size_t(q.bone), geo.bones.size());
				for (const auto &p : q.p)
					EXPECT_TRUE(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
			}
		}
}

TEST(Avatar, EveryPartSocketAppendageAndShapeDrawsSomething) {
	const Appearance base = DefaultAppearance();
	for (const PartDef &p : PartCatalog()) {
		GeometryOptions o;
		o.onlyPart = p.id;
		EXPECT_FALSE(BuildGeometry(base, o).quads.empty());
	}
	for (const SocketDef &d : SocketCatalog()) {
		GeometryOptions o;
		o.onlySocket = d.id;
		EXPECT_FALSE(BuildGeometry(base, o).quads.empty());
	}
	const size_t bare = BuildGeometry(base).quads.size();
	for (int t = 0; t < int(AppendixType::Count); ++t)
		for (const std::string &variant : AppendixVariants(AppendixType(t))) {
			Appearance a = base;
			a.appendices.clear();
			const size_t without = BuildGeometry(a).quads.size();
			Appendix piece;
			piece.type = AppendixType(t), piece.variant = variant;
			a.appendices.push_back(piece);
			EXPECT_GT(BuildGeometry(a).quads.size(), without);
		}
	for (int k = 0; k < int(ShapeKind::Count); ++k) {
		Appearance a = base;
		ShapePiece p;
		p.kind = ShapeKind(k);
		a.shapes.push_back(p);
		EXPECT_GT(BuildGeometry(a).quads.size(), bare - 60);
		GeometryOptions o;
		o.onlyPart = kOnlyShapes;
		EXPECT_FALSE(BuildGeometry(a, o).quads.empty());
	}
}

namespace {
using Outline = std::array<std::array<float, 2>, 4>;
Outline Flat2D(const Quad &q, int normal) {
	Outline o;
	for (size_t i = 0; i < 4; ++i) {
		const std::array<float, 3> c{q.p[i].x, q.p[i].y, q.p[i].z};
		o[i] = {c[size_t(normal + 1) % 3], c[size_t(normal + 2) % 3]};
	}
	return o;
}
/// Vrai recouvrement de deux faces convexes d'un même plan (axes séparateurs), à 2 mm près : les secteurs
/// d'un même disque se touchent sans se recouvrir.
bool Overlap(const Outline &a, const Outline &b) {
	for (const Outline *o : {&a, &b})
		for (size_t i = 0; i < 4; ++i) {
			const auto &p = (*o)[i], &q = (*o)[(i + 1) % 4];
			float nx = q[1] - p[1], ny = p[0] - q[0];
			const float len = std::hypot(nx, ny);
			if (len < 1e-5f)
				continue; // coin replié d'un triangle
			nx /= len, ny /= len;
			std::array<float, 4> range{1e9f, -1e9f, 1e9f, -1e9f};
			for (size_t k = 0; k < 4; ++k) {
				const float u = a[k][0] * nx + a[k][1] * ny, v = b[k][0] * nx + b[k][1] * ny;
				range = {std::min(range[0], u), std::max(range[1], u), std::min(range[2], v), std::max(range[3], v)};
			}
			if (range[1] < range[2] + 0.002f || range[3] < range[0] + 0.002f)
				return false;
		}
	return true;
}
/// Paires de faces posées dans le même plan et qui se recouvrent : elles scintilleraient à l'écran.
int Coplanar(const Geometry &g) {
	struct Flat {
		math::FVector3 n;
		std::array<float, 3> at; // premier sommet
		const Quad *quad;
	};
	const auto axis = [](const math::FVector3 &p, int k) { return k == 0 ? p.x : k == 1 ? p.y : p.z; };
	int found = 0;
	for (int k = 0; k < 3; ++k) {
		// Deux normales dont le produit dépasse 0,9998 sur un axe le dépassent chacune : les autres faces sont écartées d'emblée.
		std::map<std::pair<int, bool>, std::vector<Flat>> groups; // os et sens
		for (const Quad &q : g.quads) {
			if (q.face)
				continue;
			const auto n = (q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]).Normalized();
			if (std::fabs(axis(n, k)) >= 0.9997f)
				groups[{int(q.bone), axis(n, k) > 0.f}].push_back({n, {q.p[0].x, q.p[0].y, q.p[0].z}, &q});
		}
		for (auto &[key, flats] : groups) {
			std::ranges::sort(flats, {}, [k](const Flat &f) { return f.at[size_t(k)]; });
			for (size_t i = 0; i < flats.size(); ++i)
				for (size_t j = i + 1; j < flats.size() && flats[j].at[size_t(k)] - flats[i].at[size_t(k)] <= 0.001f; ++j)
					if (axis(flats[i].n, k) * axis(flats[j].n, k) >= 0.9998f && Overlap(Flat2D(*flats[i].quad, k), Flat2D(*flats[j].quad, k))) {
						if (std::getenv("VOXELIA_FLAT"))
							for (const Flat *f : {&flats[i], &flats[j]})
								std::printf("axe %d groupe %d lisse %d no %zu n %.5f : %.4f %.4f %.4f | %.4f %.4f %.4f | %.4f %.4f %.4f | %.4f %.4f %.4f\n", k, int(f->quad->group), int(f->quad->smooth), size_t(f->quad - g.quads.data()), double(axis(f->n, k)), double(f->quad->p[0].x), double(f->quad->p[0].y), double(f->quad->p[0].z), double(f->quad->p[1].x), double(f->quad->p[1].y), double(f->quad->p[1].z), double(f->quad->p[2].x), double(f->quad->p[2].y), double(f->quad->p[2].z), double(f->quad->p[3].x), double(f->quad->p[3].y), double(f->quad->p[3].z));
						++found;
					}
		}
	}
	return found;
}
} // namespace

TEST(Avatar, NoFaceFlickersAgainstAnother) {
	for (const PartDef &p : PartCatalog()) {
		Appearance a = DefaultAppearance();
		if (!FindLayer(a, p.id))
			TogglePart(a, p.id);
		const int n = Coplanar(BuildGeometry(a));
		if (n)
			std::printf("%s : %d face(s) confondue(s)\n", p.id.c_str(), n);
		EXPECT_EQ(n, 0);
	}
	for (uint64_t seed = 1; seed <= 24; ++seed)
		EXPECT_EQ(Coplanar(BuildGeometry(RandomizeAppearance(DefaultAppearance(), seed, "random"))), 0);
}

TEST(Avatar, RandomLooksRespectTheBudgets) {
	for (const char *theme : {"random", "hybrid", "cyber", "medieval", "pastel", "mono", "creature"})
		for (uint64_t seed = 1; seed <= 12; ++seed) {
			const Appearance a = RandomizeAppearance(DefaultAppearance(), seed, theme);
			EXPECT_TRUE(Validate(a).errors.empty());
			EXPECT_EQ(AppearanceHash(a), AppearanceHash(RandomizeAppearance(DefaultAppearance(), seed, theme)));
		}
}

TEST(Avatar, ExpressionsFollowTheirPriorities) {
	Face f;
	f.defaultExpression = Expression::Neutral;
	ExpressionInputs in;
	EXPECT_TRUE(ResolveExpression(f, in).expression == Expression::Neutral);
	in.sprinting = true;
	EXPECT_TRUE(ResolveExpression(f, in).expression == Expression::Focused);
	in.manualOverride = true, in.manual = Expression::Happy;
	EXPECT_TRUE(ResolveExpression(f, in).expression == Expression::Happy);
	in.damage = 1.f;
	const Expression hurt = ResolveExpression(f, in).expression;
	EXPECT_TRUE(hurt != Expression::Happy && hurt != Expression::Focused);
	in.dead = true;
	EXPECT_TRUE(ResolveExpression(f, in).expression == Expression::Ko);
}

TEST(Avatar, GridTextSurvivesARoundTrip) {
	const CustomVoxelGrid g = Corner();
	CustomVoxelGrid h;
	EXPECT_TRUE(DecodeGridRle(EncodeGridRle(g), h));
	EXPECT_EQ(h.Count(), g.Count());
	EXPECT_TRUE(Cells(h) == Cells(g));
	EXPECT_FALSE(DecodeGridRle("pas une grille", h));
}

TEST(Avatar, VoxAndQubicleFilesKeepOrientationAndColours) {
	const CustomVoxelGrid g = Corner();
	for (const char *name : {"corner.vox", "corner.qb"}) {
		const std::string path = Temp(name).string();
		EXPECT_EQ(ExportVoxelFile(path, g), std::string());
		CustomVoxelGrid h;
		EXPECT_EQ(ImportVoxelFile(path, h, sdl3::Color{255, 255, 255, 255}), std::string());
		EXPECT_TRUE(Cells(h) == Cells(g));
	}
	CustomVoxelGrid h;
	EXPECT_EQ(ImportVoxelFile(Temp("absent.vox").string(), h, sdl3::Color{255, 255, 255, 255}), std::string("ui.avatar.voxel.error.missing"));
}

TEST(Avatar, SculptingToolsMirrorFillAndExtrude) {
	CustomVoxelGrid g;
	const Voxel v{100, 100, 100, 255}, w{200, 0, 0, 255};
	SetVoxel(g, 1, 2, 3, v, true);
	EXPECT_EQ(g.Count(), 2);
	EXPECT_FALSE(g.At(kVoxelDim - 2, 2, 3).Empty());
	g = {};
	DrawLine(g, {0, 0, 0}, {5, 0, 0}, v);
	EXPECT_EQ(g.Count(), 6);
	FloodFill(g, 0, 0, 0, w);
	EXPECT_EQ(int(g.At(5, 0, 0).r), 200);
	ExtrudeFace(g, {2, 0, 0}, {0, 1, 0});
	EXPECT_EQ(g.Count(), 12);
	ExtrudeFace(g, {2, 1, 0}, {0, 1, 0}, true);
	EXPECT_EQ(g.Count(), 6);
}

TEST(Avatar, SkinReliefReplacesTheWholeBody) {
	Appearance a = SkinAppearance("");
	const std::vector<uint8_t> skin(64 * 64 * 4, 200); // opaque partout
	a.customLayers = SkinRelief(skin, 64, 64, true);
	EXPECT_EQ(a.customLayers.size(), size_t(6));
	Appearance alone = a; // les mêmes calques, sans corps à cacher
	GeometryOptions o;
	o.hideBody = true;
	const auto custom = [](const Geometry &g) { return std::ranges::count_if(g.quads, [](const Quad &q) { return q.group == QuadGroup::Custom; }); };
	EXPECT_EQ(custom(BuildGeometry(a)), custom(BuildGeometry(alone, o)));
}

TEST(Avatar, TrousersNeverHideAnimalLegs) {
	for (const Species sp : {Species::Centaur, Species::Lizard, Species::Bird, Species::Lamia}) {
		Appearance a = DefaultAppearance();
		ApplySpecies(a, sp, Gender::Feminine);
		a.layers.clear();
		const auto legs = [](const Geometry &g) {
			return std::ranges::count_if(g.quads, [](const Quad &q) { return q.group == QuadGroup::Body && (q.bone == uint8_t(voxel::AvatarPart::LegRight) || q.bone == uint8_t(voxel::AvatarPart::LegLeft)); });
		};
		const auto bare = legs(BuildGeometry(a));
		TogglePart(a, "pants"), TogglePart(a, "boots");
		EXPECT_EQ(legs(BuildGeometry(a)), bare);
	}
}

TEST(Avatar, HiddenBodyAndMasksReduceTheMesh) {
	Appearance a = DefaultAppearance();
	a.layers.clear();
	const size_t bare = BuildGeometry(a).quads.size();
	TogglePart(a, "chestplate");
	FindLayer(a, "chestplate")->mode = LayerMode::Mask;
	EXPECT_LE(BuildGeometry(a).quads.size(), bare); // un masque cache le corps et ne se dessine pas
}

// ── Corps sculpté ────────────────────────────────────────────────────────────

namespace {
/// Maillage sain : normales unitaires et finies, tournées du côté de leur face, chaînes communes aux niveaux de détail.
bool Sound(const Appearance &a) {
	const AvatarModel m(a, {}, 1);
	size_t inverted = 0, count = 0;
	for (int lod = 0; lod < AvatarModel::kLods; ++lod) {
		if (m.Mesh(lod).chains.size() != m.Mesh(0).chains.size())
			return false;
		for (const BakedQuad &q : m.Mesh(lod).quads) {
			float facing = 0.f;
			for (size_t k = 0; k < 4; ++k) {
				const float len = q.vn[k].Length();
				if (!std::isfinite(len) || std::fabs(len - 1.f) > 0.02f || !(q.ao[k] >= 0.f && q.ao[k] <= 1.f))
					return false;
				facing += q.vn[k].Dot(q.n);
			}
			inverted += facing < 0.f, ++count;
		}
	}
	return count > 0 && inverted * 200 < count;
}
} // namespace

TEST(Avatar, SculptedBodiesAndPiecesHaveSoundSurfaces) {
	Appearance bare = DefaultAppearance();
	EXPECT_EQ(bare.rig.jointStyle, JointStyle::Sculpted);
	EXPECT_TRUE(Sound(bare));
	bare.layers.clear();
	bare.face.hair = HairStyle::None;
	for (const PartDef &p : PartCatalog())
		for (const JointStyle style : {JointStyle::Sculpted, JointStyle::Cubes}) {
			Appearance a = bare;
			a.rig.jointStyle = style;
			TogglePart(a, p.id);
			EXPECT_TRUE(Sound(a));
		}
	for (const SocketDef &s : SocketCatalog()) {
		Appearance a = bare;
		ToggleSocket(a, s.id);
		EXPECT_TRUE(Sound(a));
	}
	for (int h = 0; h < int(HairStyle::Count); ++h) {
		Appearance a = bare;
		a.face.hair = HairStyle(h);
		EXPECT_TRUE(Sound(a));
	}
	for (int h = 0; h < int(HeadShape::Count); ++h) {
		Appearance a = bare;
		a.face.headShape = HeadShape(h);
		EXPECT_TRUE(Sound(a));
	}
}

TEST(Avatar, DistanceSimplifiesSculptedBodies) {
	const AvatarModel m(DefaultAppearance(), {}, 1);
	EXPECT_LT(m.Mesh(0).triangles, BudgetLimits{}.maxTriangles / 2);
	EXPECT_LT(m.Mesh(1).triangles * 2, m.Mesh(0).triangles + 1);
	EXPECT_LT(m.Mesh(2).triangles, m.Mesh(1).triangles);
}

TEST(Avatar, EveryExpressionFindsItsColours) {
	const Appearance a = DefaultAppearance();
	const AvatarModel m(a, {}, 1);
	for (int e = 0; e < int(Expression::Count); ++e)
		for (const float blink : {0.f, 0.5f, 1.f}) {
			GeometryOptions o;
			o.faceOnly = true;
			o.expression = {.expression = Expression(e), .blink = blink};
			const auto drawn = std::ranges::count_if(BuildGeometry(a, o).quads, [](const Quad &q) {
				return ((q.p[1] - q.p[0]).Cross(q.p[2] - q.p[0]) + (q.p[2] - q.p[0]).Cross(q.p[3] - q.p[0])).Length() > 1e-11f;
			});
			EXPECT_EQ(m.Face(o.expression).size(), size_t(drawn));
		}
}

TEST(Avatar, SurfacePackingKeepsMaterialAndShade) {
	for (int c = 0; c < int(SurfaceCode::Count); ++c)
		for (const float ao : {0.f, 0.3f, 1.f}) { // même décodage que `model.vert`
			const float coded = PackSurface(SurfaceCode(c), ao) - 0.5f, whole = std::floor(coded);
			EXPECT_EQ(int(whole), c);
			EXPECT_NEAR((coded - whole - 0.05f) / 0.9f, ao, 1e-3f);
		}
}

TEST(Avatar, OlderLooksBecomeSculptedOnce) {
	Appearance a = DefaultAppearance();
	a.rig.jointStyle = JointStyle::Cubes;
	const auto current = FromNode(ToNode(a));
	ASSERT_TRUE(current.has_value());
	EXPECT_EQ(current->rig.jointStyle, JointStyle::Cubes); // choisi dans le Studio d'aujourd'hui : respecté
	auto old = ToNode(a);
	old->Set("schemaVersion", dataio::Node::MakeInt(1));
	const auto migrated = FromNode(old);
	ASSERT_TRUE(migrated.has_value());
	EXPECT_EQ(migrated->rig.jointStyle, JointStyle::Sculpted);
	EXPECT_EQ(migrated->schemaVersion, Appearance::kSchemaVersion);
}

TEST(Avatar, GameArmourReplacesClothesOfItsSlot) {
	Appearance a = DefaultAppearance();
	const uint64_t before = AppearanceHash(a);
	TogglePart(a, "glasses_round");
	for (size_t i = 0; i < 4; ++i)
		WearArmor(a, i, sdl3::Rgba(200, uint8_t(40 * i), 60));
	EXPECT_EQ(FindLayer(a, "glasses_round"), nullptr);
	EXPECT_NE(AppearanceHash(a), before);
	Appearance other = a;
	WearArmor(other, 1, sdl3::Rgba(10, 20, 30));
	EXPECT_NE(AppearanceHash(other), AppearanceHash(a)); // la couleur du métal fait un autre maillage
	EXPECT_EQ(PaletteAt(a, "gear2").color.g, 80);
	EXPECT_TRUE(Sound(a));
}

TEST(Avatar, HeadFollowsTheTorsoFromTheFirstPose) {
	const Geometry g = BuildGeometry(DefaultAppearance());
	const RigGeom rg = MakeRigGeom(DefaultAppearance());
	voxel::AvatarPose pose;
	pose.rotation[size_t(voxel::AvatarPart::Body)] = {0.4f, 0.2f, 0.f};
	std::vector<BoneMatrix> once, twice;
	PoseBones(rg, g.bones, {&pose}, once);
	PoseBones(rg, g.bones, {&pose}, twice);
	PoseBones(rg, g.bones, {&pose}, twice);
	const auto head = size_t(voxel::AvatarPart::Head), torso = size_t(voxel::AvatarPart::Body);
	EXPECT_NEAR((once[head].t - twice[head].t).Length(), 0.f, 1e-6f);
	EXPECT_NEAR((once[head].t - once[torso].Point({0.f, rg.bodyTop, 0.f})).Length(), 0.f, 1e-4f);
}
