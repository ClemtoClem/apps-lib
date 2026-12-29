// Pièces modelées d'un personnage : ajustement au corps, collisions, aimant, taille, données et dessin.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <set>

#include "voxelia/avatar/library.hpp"
#include "voxelia/avatar/preview.hpp"
#include "voxelia/avatar/mesh.hpp"
#include "voxelia/avatar/piece.hpp"

using namespace voxelia::avatar;
using voxel::AvatarPart;

namespace {

MeshPiece Ball(const Appearance &look, float size, std::array<float, 3> offset, BodyAnchor anchor = BodyAnchor::Head) {
	MeshPiece p;
	p.id = p.name = "ball";
	p.anchor = anchor;
	p.offset = offset;
	p.scale = {size, size, size};
	p.SetMesh(polymesh::MakePrimitive(polymesh::Primitive::Sphere));
	ShapeFor(p, look);
	return p;
}

/// Tube fermé et épais autour du buste, volontairement trop étroit.
MeshPiece Tunic(const Appearance &look, float half) {
	std::vector<polymesh::Section> s;
	for (int i = 0; i <= 8; ++i)
		s.push_back({{0.f, -0.30f + 0.07f * float(i), 0.f}, half, half * 0.6f, 3.f});
	polymesh::Mesh m = polymesh::MakeLoft(s, 24, false, false);
	polymesh::Solidify(m, 0.012f);
	MeshPiece p;
	p.id = p.name = "tunic";
	p.kind = PieceKind::Clothing;
	p.fit = PieceFit::Fitted;
	p.anchor = BodyAnchor::Torso;
	p.SetMesh(std::move(m));
	ShapeFor(p, look);
	return p;
}

PieceImage Checks(const char *name, int side, uint8_t alpha = 255) {
	PieceImage i;
	i.name = name;
	std::vector<uint8_t> px;
	for (int k = 0; k < side * side; ++k)
		px.insert(px.end(), {uint8_t(k * 7), uint8_t(k * 13), uint8_t(k * 29), alpha});
	i.SetPixels(side, side, std::move(px));
	return i;
}

} // namespace

TEST(AvatarPieces, JsonAndShareCodeKeepEveryPiece) {
	Appearance a = DefaultAppearance();
	a.images.push_back(Checks("plaid", 32));
	a.pieces.push_back(Tunic(a, 0.27f));
	a.pieces.push_back(Ball(a, 0.1f, {0.31f, 0.1f, 0.f}));
	a.pieces[0].materials[0].image = "plaid";
	a.pieces[0].materials[0].role.clear();
	a.pieces[1].mirror = true;
	Sanitize(a);
	const auto back = FromJsonText(ToJsonText(a));
	ASSERT_TRUE(back.has_value());
	EXPECT_EQ(AppearanceHash(*back), AppearanceHash(a));
	ASSERT_EQ(back->pieces.size(), size_t(2));
	EXPECT_TRUE(back->pieces[0].Mesh() == a.pieces[0].Mesh());
	EXPECT_EQ(back->pieces[0].materials[0].image, std::string("plaid"));
	const auto shared = DecodeShareCode(EncodeShareCode(a));
	ASSERT_TRUE(shared.has_value());
	EXPECT_EQ(AppearanceHash(*shared), AppearanceHash(a));
	Appearance moved = a;
	moved.pieces[1].offset[0] += 0.01f;
	EXPECT_NE(AppearanceHash(moved), AppearanceHash(a));
}

TEST(AvatarPieces, DamagedMeshesAreRefused) {
	const std::string good = EncodeMesh(polymesh::MakePrimitive(polymesh::Primitive::Torus));
	ASSERT_TRUE(DecodeMesh(good).has_value());
	for (size_t i = 0; i < good.size(); i += 5) {
		std::string bad = good;
		bad[i] = bad[i] == 'A' ? 'B' : 'A';
		if (const auto m = DecodeMesh(bad))
			for (const polymesh::Face &f : m->faces)
				for (const polymesh::Index p : f.points)
					EXPECT_TRUE(p < m->points.size());
	}
	PieceLimits tiny;
	tiny.points = 10;
	EXPECT_FALSE(DecodeMesh(good, tiny).has_value());
}

TEST(AvatarPieces, FittedClothesLeaveTheBodyWhateverItsShape) {
	for (const float build : {0.7f, 1.f, 1.5f}) {
		Appearance a = DefaultAppearance();
		a.layers.clear();
		a.pieces.push_back(Tunic(a, 0.24f)); // modelée sur le corps d'origine, puis portée par un autre
		a.rig.proportions.waist = a.rig.proportions.shoulderWidth = build;
		a.rig.proportions.torsoDepth = build;
		const BodyShape body(a);
		const auto placed = PlacePieces(a, body);
		ASSERT_EQ(placed.size(), size_t(1));
		int inside = 0;
		for (size_t i = 0; i < placed[0].rest.size(); ++i)
			inside += body.Limb(placed[0].points[i].bone).SignedDistance(placed[0].rest[i]) < 0.f;
		EXPECT_EQ(inside, 0);
		const math::FAABB box = placed[0].Surface().Bounds();
		float wide = 0.f; // elle épouse le buste et les hanches au lieu de flotter
		for (const AvatarPart part : {AvatarPart::Body, AvatarPart::LegRight, AvatarPart::LegLeft})
			wide = std::max(wide, body.Limb(uint8_t(part)).Bounds().max.x);
		EXPECT_LT(box.max.x, wide + 0.05f);
	}
}

TEST(AvatarPieces, ClothesStackWithoutCrossing) {
	Appearance a = DefaultAppearance();
	a.layers.clear();
	a.pieces.push_back(Tunic(a, 0.27f));
	a.pieces.push_back(Tunic(a, 0.265f));
	a.pieces[1].id = "coat";
	const BodyShape body(a);
	const auto placed = PlacePieces(a, body);
	ASSERT_EQ(placed.size(), size_t(2));
	EXPECT_TRUE(FindOverlaps(a, body, placed).empty());
	const math::FAABB in = placed[0].Surface().Bounds(), out = placed[1].Surface().Bounds();
	EXPECT_GT(out.max.x, in.max.x);
	EXPECT_LT(out.min.z, in.min.z);
}

TEST(AvatarPieces, BuriedPiecesAreReportedThenFreed) {
	Appearance a = DefaultAppearance();
	a.layers.clear();
	a.pieces.push_back(Ball(a, 0.12f, {0.18f, 0.f, 0.f}));
	const BodyShape body(a);
	const auto found = FindOverlaps(a, body, PlacePieces(a, body));
	ASSERT_FALSE(found.empty());
	EXPECT_EQ(found[0].other, PieceOverlap::kBody);
	EXPECT_FALSE(found[0].faces.empty());
	EXPECT_TRUE(FreePiece(a, 0, body));
	EXPECT_TRUE(FindOverlaps(a, body, PlacePieces(a, body)).empty());
	// Deux accessoires l'un dans l'autre.
	a.pieces.push_back(a.pieces[0]);
	a.pieces[1].id = "twin";
	a.pieces[1].offset[1] += 0.02f;
	EXPECT_FALSE(FindOverlaps(a, body, PlacePieces(a, body)).empty());
	EXPECT_TRUE(FreePiece(a, 1, body));
	EXPECT_TRUE(FindOverlaps(a, body, PlacePieces(a, body)).empty());
}

TEST(AvatarPieces, MagnetLaysPiecesOnTheSkin) {
	Appearance a = DefaultAppearance();
	const BodyShape body(a);
	MeshPiece p = Ball(a, 0.05f, {});
	const FVector3 top = body.Origin(BodyAnchor::Head) + FVector3{0.02f, 0.4f, 0.f};
	ASSERT_TRUE(SnapPiece(p, body, top));
	EXPECT_TRUE(p.anchor == BodyAnchor::Head);
	const FVector3 at = body.FromAnchor(p.anchor, {p.offset[0], p.offset[1], p.offset[2]});
	EXPECT_LT(std::fabs(body.Skin().SignedDistance(at)), 1e-3f);
	ASSERT_TRUE(SnapPiece(p, body, body.Origin(BodyAnchor::ArmRight) + FVector3{0.2f, 0.f, 0.f}));
	EXPECT_TRUE(p.anchor == BodyAnchor::ArmRight);
	EXPECT_FALSE(SnapPiece(p, body, {5.f, 5.f, 5.f}));
}

TEST(AvatarPieces, MirroredCopiesAreSymmetric) {
	Appearance a = DefaultAppearance();
	a.pieces.push_back(Ball(a, 0.1f, {0.15f, 0.f, 0.05f}, BodyAnchor::ArmRight));
	a.pieces[0].mirror = true;
	const auto placed = PlacePieces(a, BodyShape(a));
	ASSERT_EQ(placed.size(), size_t(2));
	for (size_t i = 0; i < placed[0].rest.size(); ++i)
		EXPECT_LT((placed[0].rest[i] - FVector3{-placed[1].rest[i].x, placed[1].rest[i].y, placed[1].rest[i].z}).Length(), 1e-5f);
	EXPECT_EQ(int(placed[1].points[0].bone), int(AvatarPart::ArmLeft));
	EXPECT_NEAR(placed[1].Surface().Winding(placed[1].Surface().Bounds().Center()), 1.f, 0.05f); // toujours tournée vers l'extérieur
}

TEST(AvatarPieces, BodyPartsBecomeEditableAndReplaceTheOriginal) {
	Appearance a = DefaultAppearance();
	a.layers.clear();
	for (const BodyAnchor anchor : {BodyAnchor::Head, BodyAnchor::Torso, BodyAnchor::ArmRight, BodyAnchor::LegLeft}) {
		const auto p = PieceFromBody(a, anchor);
		ASSERT_TRUE(p.has_value());
		EXPECT_GT(p->Mesh().faces.size(), size_t(20));
		Appearance b = a;
		b.pieces.push_back(*p);
		Sanitize(b);
		ASSERT_EQ(b.pieces.size(), size_t(1));
		const BodyShape before(a), after(b);
		const math::FAABB was = before.Skin().Bounds(), now = after.Skin().Bounds();
		EXPECT_LT((was.max - now.max).Length() + (was.min - now.min).Length(), 0.02f);
		const uint8_t bone = PlaceOf(MakeRigGeom(b), anchor).bone;
		for (const Quad &q : BuildGeometry(b).quads)
			EXPECT_FALSE(q.group == QuadGroup::Body && q.bone == bone);
	}
}

TEST(AvatarPieces, EveryCatalogEntryIsAnEditableTemplate) {
	const Appearance a = DefaultAppearance();
	for (const PartDef &d : PartCatalog()) {
		const auto p = PieceFromCatalog(a, d.id);
		ASSERT_TRUE(p.has_value());
		EXPECT_LE(p->Mesh().points.size(), PieceLimits{}.points);
		EXPECT_LE(p->Mesh().TriangleCount(), PieceLimits{}.triangles);
	}
	for (const SocketDef &d : SocketCatalog())
		EXPECT_TRUE(PieceFromCatalog(a, d.id).has_value());
}

TEST(AvatarPieces, FreezingKeepsWhatIsSeen) {
	Appearance a = DefaultAppearance();
	a.layers.clear();
	a.pieces.push_back(Tunic(a, 0.24f));
	a.pieces[0].rotation = {0.f, 20.f, 0.f};
	a.rig.proportions.waist = 1.4f;
	const BodyShape body(a);
	const auto before = PlacePieces(a, body);
	FreezePiece(a, 0, body);
	const auto after = PlacePieces(a, body);
	for (size_t i = 0; i < before[0].rest.size(); ++i)
		EXPECT_LT((before[0].rest[i] - after[0].rest[i]).Length(), 0.004f);
}

TEST(AvatarPieces, SizeStaysWithinThreeMetres) {
	Appearance a = DefaultAppearance();
	EXPECT_TRUE(FitsWorld(AvatarBounds(a)));
	a.pieces.push_back(Ball(a, 3.f, {1.4f, 1.2f, 0.f}));
	const Validation v = Validate(a);
	EXPECT_TRUE(std::ranges::contains(v.errors, std::string("avatar.error.size")));
	for (uint8_t s = 0; s < uint8_t(Species::Count); ++s) {
		Appearance b = DefaultAppearance();
		ApplySpecies(b, Species(s), Gender::Neutral);
		b.rig.proportions.globalScale = 1.65f;
		b.rig.proportions.legLength = 1.45f;
		EXPECT_TRUE(FitToWorld(b));
		EXPECT_TRUE(FitsWorld(AvatarBounds(b)));
	}
}

TEST(AvatarPieces, ModelDrawsImagesAndEveryLevel) {
	Appearance a = DefaultAppearance();
	a.layers.clear();
	a.images = {Checks("plaid", 256), Checks("lace", 64, 0)};
	a.pieces.push_back(Tunic(a, 0.27f));
	a.pieces[0].materials[0].role.clear();
	a.pieces[0].materials[0].image = "plaid";
	Sanitize(a);
	const AvatarModel model(a, {}, 1);
	EXPECT_EQ(model.AtlasHeight(), 1024);
	EXPECT_EQ(model.Atlas().size(), size_t(512 * 1024 * 4));
	size_t last = SIZE_MAX;
	for (int lod = 0; lod < 3; ++lod) {
		size_t pieces = 0;
		for (const BakedQuad &q : model.Mesh(lod).quads) {
			pieces += q.skin >= 0;
			for (size_t i = 0; i < 8; ++i)
				EXPECT_TRUE(q.uv[i] >= 0.f && q.uv[i] <= 1.f);
			if (q.skin >= 0)
				EXPECT_GT(q.uv[1], 0.5f); // dans la moitié réservée aux images
		}
		EXPECT_GT(pieces, size_t(0));
		EXPECT_LE(pieces, last);
		last = pieces;
	}
}

TEST(AvatarPieces, ClothesFollowTheLimbsInMotion) {
	Appearance a = DefaultAppearance();
	a.layers.clear();
	std::vector<polymesh::Section> s; // jupe : de la taille aux genoux
	for (int i = 0; i <= 8; ++i)
		s.push_back({{0.f, -0.72f + 0.06f * float(i), 0.f}, 0.38f - 0.012f * float(i), 0.26f - 0.012f * float(i), 2.6f});
	polymesh::Mesh m = polymesh::MakeLoft(s, 28, false, false);
	MeshPiece skirt = Tunic(a, 0.27f);
	skirt.SetMesh(std::move(m));
	a.pieces.push_back(skirt);
	auto model = std::make_shared<const AvatarModel>(a, std::span<const uint8_t>{}, 2);
	AvatarInstance instance;
	instance.SetModel(model);
	voxel::AvatarPose pose;
	for (const float swing : {0.f, 0.6f, -0.6f}) {
		pose.rotation[size_t(AvatarPart::LegRight)].x = swing;
		pose.rotation[size_t(AvatarPart::LegLeft)].x = -swing;
		AvatarFrame f;
		f.pose = &pose;
		f.dt = 0.016f;
		std::vector<voxel::ModelVertex> out;
		instance.Build(f, out);
		for (const voxel::ModelVertex &v : out)
			EXPECT_TRUE(std::isfinite(v.x) && std::isfinite(v.nx) && std::fabs(v.x) < 1.5f && std::fabs(v.z) < 1.5f);
	}
}

TEST(AvatarPieces, RaisedArmsLeaveNoWebs) {
	for (const char *id : {"cardigan", "tailcoat", "blazer", "bomber_jacket", "denim_jacket", "duffle_coat", "kimono_top", "lab_coat", "raincoat", "chainmail"})
		for (const Gender gender : {Gender::Feminine, Gender::Masculine}) {
			Appearance a = DefaultAppearance();
			ApplySpecies(a, Species::Human, gender);
			a.layers.clear();
			a.pieces.push_back(*MakePiece(a, id));
			AvatarInstance instance;
			instance.SetModel(std::make_shared<const AvatarModel>(a, std::span<const uint8_t>{}, 2, ModelScope{.hideBody = true, .onlyPart = {}, .onlySocket = {}, .onlyPiece = 0, .lods = 1}));
			voxel::AvatarPose raised;
			raised.rotation[size_t(AvatarPart::ArmRight)].x = raised.rotation[size_t(AvatarPart::ArmLeft)].x = 1.4f;
			std::vector<voxel::ModelVertex> rest, up;
			AvatarFrame f;
			f.simulate = false;
			instance.Build(f, rest);
			f.pose = &raised;
			instance.Build(f, up);
			EXPECT_EQ(rest.size(), up.size());
			float worst = 0.f;
			for (size_t t = 0; t + 2 < up.size(); t += 3)
				for (size_t k = 0; k < 3; ++k) {
					const auto length = [&](const std::vector<voxel::ModelVertex> &v) { return FVector3{v[t + k].x - v[t + (k + 1) % 3].x, v[t + k].y - v[t + (k + 1) % 3].y, v[t + k].z - v[t + (k + 1) % 3].z}.Length(); };
					worst = std::max(worst, length(up) - length(rest));
				}
			if (worst > 0.16f)
				std::printf("    %s %s : une maille s'étire de %.2f m\n", id, GenderId(gender), double(worst));
			EXPECT_LT(worst, 0.16f);
		}
}

TEST(AvatarPieces, HairStaysUnderHats) {
	for (const char *hat : {"bucket_hat", "beret", "hard_hat", "aviator_cap", "diving_helmet"})
		for (const HairStyle style : {HairStyle::Curly, HairStyle::Long, HairStyle::Dreadlocks, HairStyle::Afro, HairStyle::Swept}) {
			Appearance a = DefaultAppearance();
			a.layers.clear();
			a.face.hair = style;
			a.pieces.push_back(*MakePiece(a, hat));
			const Geometry g = BuildGeometry(a, {});
			std::vector<FVector3> points;
			std::vector<uint32_t> triangles;
			for (const Quad &q : g.quads)
				if (q.group == QuadGroup::Piece) {
					const uint32_t at = uint32_t(points.size());
					points.insert(points.end(), q.p.begin(), q.p.end());
					triangles.insert(triangles.end(), {at, at + 1, at + 2, at, at + 2, at + 3});
				}
			const physics::Surface cover(std::move(points), std::move(triangles));
			const FVector3 center{0.f, MakeRigGeom(a).headH * 0.45f, 0.f};
			size_t through = 0;
			for (const Quad &q : g.quads)
				if (q.group == QuadGroup::Layer)
					for (const FVector3 &p : {q.p[0], q.p[1], q.p[2], q.p[3], (q.p[0] + q.p[1]) * 0.5f, (q.p[1] + q.p[2]) * 0.5f, (q.p[2] + q.p[3]) * 0.5f, (q.p[3] + q.p[0]) * 0.5f, (q.p[0] + q.p[1] + q.p[2] + q.p[3]) * 0.25f}) {
						const FVector3 out = p - center;
						const auto hit = cover.Raycast({center, out / out.Length()}, out.Length());
						through += hit && out.Length() - hit->distance < 0.25f;
					}
			if (through)
				std::printf("    %s, coiffure %d : %zu points traversent\n", hat, int(style), through);
			EXPECT_EQ(through, size_t(0));
		}
}

TEST(AvatarPieces, WarpFollowsNarrowerAndWiderBodies) {
	Appearance a = DefaultAppearance();
	const RigGeom from = MakeRigGeom(a);
	for (const float build : {0.7f, 1.4f}) {
		a.rig.proportions.waist = a.rig.proportions.shoulderWidth = build;
		const RigGeom to = MakeRigGeom(a);
		for (const float side : {-0.3f, 0.3f}) { // l'écart à la peau est gardé des deux côtés
			const FVector3 q = WarpPoint(from, to, uint8_t(AvatarPart::Body), {side, 0.3f, 0.f});
			EXPECT_TRUE(build < 1.f ? std::fabs(q.x) < 0.3f : std::fabs(q.x) > 0.3f);
			EXPECT_LT((WarpPoint(to, from, uint8_t(AvatarPart::Body), q) - FVector3{side, 0.3f, 0.f}).Length(), 1e-4f);
		}
	}
}

TEST(AvatarLibrary, EveryTemplateIsSoundAndWearable) {
	std::set<std::string> ids;
	size_t wearable = 0;
	const Appearance base = DefaultAppearance();
	for (const PieceTemplate &t : PieceTemplates()) {
		EXPECT_TRUE(ids.insert(t.id).second);
		EXPECT_TRUE(!FindPart(t.id) && !FindSocket(t.id)); // aucun doublon avec le catalogue
		wearable += t.kind == PieceKind::Clothing || t.kind == PieceKind::Accessory;
		Appearance a = base;
		a.layers.clear();
		auto p = MakePiece(a, t.id);
		if (!p || p->Mesh().Empty()) {
			std::printf("VIDE %s\n", t.id.c_str());
			EXPECT_TRUE(false);
			continue;
		}
		const polymesh::Mesh &m = p->Mesh();
		EXPECT_TRUE(t.kind == PieceKind::Body || m.OpenEdges().empty());
		EXPECT_TRUE(!p->materials.empty() && std::ranges::all_of(m.faces, [&](const polymesh::Face &f) { return f.material < p->materials.size(); }));
		EXPECT_LE(m.TriangleCount(), size_t(6000));
		a.pieces.push_back(std::move(*p));
		Sanitize(a);
		EXPECT_EQ(a.pieces.size(), size_t(1));
		EXPECT_TRUE(FitsWorld(AvatarBounds(a)));
		if (t.kind == PieceKind::Body)
			continue;
		const BodyShape body(a);
		for (const PieceOverlap &o : FindOverlaps(a, body, PlacePieces(a, body))) {
			std::printf("ROUGE %s %zu faces %.3f a %.2f %.2f %.2f\n", t.id.c_str(), o.faces.size(), double(o.depth), double(o.at.x), double(o.at.y), double(o.at.z));
			EXPECT_TRUE(false);
		}
	}
	EXPECT_GE(wearable, size_t(100));
}

// Planche de contrôle : VOXELIA_SHEET=/chemin/sans-extension écrit les modèles côte à côte (RGBA brut).
TEST(AvatarLibrary, Sheet) {
	const char *path = std::getenv("VOXELIA_SHEET");
	if (!path)
		return;
	constexpr int kCell = 200, kColumns = 10, kRows = 5;
	const std::vector<PieceTemplate> &all = PieceTemplates();
	for (size_t page = 0; page * kColumns * kRows < all.size(); ++page) {
		std::vector<uint8_t> sheet(size_t(kCell) * kColumns * kCell * kRows * 4, 255);
		for (int i = 0; i < kColumns * kRows; ++i) {
			const size_t n = page * kColumns * kRows + size_t(i);
			if (n >= all.size())
				break;
			Appearance a = DefaultAppearance();
			std::erase_if(a.layers, [&](const auto &) { return all[n].kind == PieceKind::Clothing || all[n].kind == PieceKind::Body; });
			a.pieces.push_back(*MakePiece(a, all[n].id));
			Sanitize(a);
			PreviewCamera cam;
			const PieceGroup g = all[n].group;
			cam.yaw = g == PieceGroup::Back ? 2.6f : 0.45f;
			cam.focus = g == PieceGroup::Head || g == PieceGroup::Face || g == PieceGroup::Hair ? PreviewFocus::Head : g == PieceGroup::Feet ? PreviewFocus::Feet : PreviewFocus::Body;
			const std::vector<uint8_t> px = RenderAvatar(a, kCell, kCell, cam, {});
			for (int y = 0; y < kCell; ++y)
				std::copy_n(px.begin() + y * kCell * 4, kCell * 4, sheet.begin() + ((i / kColumns * kCell + y) * kCell * kColumns + i % kColumns * kCell) * 4);
		}
		std::ofstream(std::string(path) + std::to_string(page) + ".rgba", std::ios::binary).write(reinterpret_cast<const char *>(sheet.data()), std::streamsize(sheet.size()));
	}
}

TEST(AvatarLibrary, Close) {
	const char *path = std::getenv("VOXELIA_CLOSE");
	if (!path)
		return;
	Appearance a = DefaultAppearance();
	a.layers.clear();
	std::vector<uint8_t> out;
	for (const float pitch : {0.12f, 0.8f}) {
		PreviewCamera cam;
		cam.focus = PreviewFocus::Head, cam.pitch = pitch, cam.zoom = 1.2f, cam.panY = 0.f;
		const auto px = RenderAvatar(a, 800, 800, cam, {});
		out.insert(out.end(), px.begin(), px.end());
	}
	std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(out.data()), std::streamsize(out.size()));
}
