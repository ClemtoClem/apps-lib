// Outils de dessin du Studio : formes, filtres, cartes de hauteur et de profondeur.
#include <cpp-maker/test.hpp>

#include <vector>

#include "voxelia/studio/image_tools.hpp"

using namespace voxelia::studio;

namespace {
struct Image {
	explicit Image(int w, int h, Pixel fill = {0, 0, 0, 255}) : px(size_t(w) * size_t(h) * 4), map{px.data(), w, h} {
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
				map.Set(x, y, fill);
	}
	int Count(const Pixel &p) const {
		int n = 0;
		for (int y = 0; y < map.height; ++y)
			for (int x = 0; x < map.width; ++x)
				n += map.Get(x, y) == p;
		return n;
	}
	std::vector<uint8_t> px;
	Bitmap map;
};
constexpr Pixel kRed{255, 0, 0, 255}, kWhite{255, 255, 255, 255}, kBlack{0, 0, 0, 255};
} // namespace

TEST(ImageTools_ShapesStayInsideTheSelection) {
	Image i(16, 16);
	DrawShape(i.map, WholeImage(i.map), ImageShape::Line, 0, 0, 15, 15, 1, false, kRed);
	CHECK_EQ(i.Count(kRed), 16);
	Image r(16, 16);
	DrawShape(r.map, WholeImage(r.map), ImageShape::Rectangle, 2, 3, 6, 9, 1, false, kRed);
	CHECK_EQ(r.Count(kRed), 5 * 7 - 3 * 5);
	DrawShape(r.map, WholeImage(r.map), ImageShape::Rectangle, 6, 9, 2, 3, 1, true, kRed);
	CHECK_EQ(r.Count(kRed), 35);
	Image e(16, 16);
	DrawShape(e.map, WholeImage(e.map), ImageShape::Ellipse, 0, 0, 15, 15, 1, true, kRed);
	CHECK(e.map.Get(8, 8) == kRed && e.map.Get(0, 0) == kBlack);
	CHECK(e.Count(kRed) > 190 && e.Count(kRed) < 215); // disque de rayon 8 : environ 201
	// Hors de la sélection, et hors de l'image : rien.
	Image s(16, 16);
	DrawShape(s.map, {4, 4, 7, 7}, ImageShape::Rectangle, -20, -20, 40, 40, 3, true, kRed);
	CHECK_EQ(s.Count(kRed), 16);
	DrawShape(s.map, WholeImage(s.map), ImageShape::Line, -5, -5, 30, 12, 4, false, kWhite);
	CHECK(s.Count(kWhite) > 0);
}

TEST(ImageTools_GradientFiltersAndAdjust) {
	Image g(5, 1);
	DrawGradient(g.map, WholeImage(g.map), 0, 0, 4, 0, false, kBlack, kWhite);
	CHECK_EQ(int(g.map.Get(0, 0)[0]), 0);
	CHECK_EQ(int(g.map.Get(2, 0)[0]), 128);
	CHECK_EQ(int(g.map.Get(4, 0)[0]), 255);
	const std::vector<uint8_t> before = g.px;
	for (const ImageFilter f : {ImageFilter::Invert, ImageFilter::FlipX, ImageFilter::FlipY}) { // deux fois : retour
		ApplyFilter(g.map, WholeImage(g.map), f);
		ApplyFilter(g.map, WholeImage(g.map), f);
		CHECK(g.px == before);
	}
	Adjust(g.map, WholeImage(g.map), {});
	CHECK(g.px == before);
	Image c(2, 2, {200, 40, 40, 255});
	Adjust(c.map, WholeImage(c.map), {.hue = 120.f});
	CHECK(c.map.Get(0, 0) == (Pixel{40, 200, 40, 255}));
	Adjust(c.map, WholeImage(c.map), {.saturation = -1.f});
	CHECK(c.map.Get(0, 0)[0] == c.map.Get(0, 0)[1]);
	Image blur(8, 8, kWhite);
	ApplyFilter(blur.map, WholeImage(blur.map), ImageFilter::Blur);
	CHECK_EQ(blur.Count(kWhite), 64); // uni : inchangé, bords compris
	Image t(3, 2);
	t.map.Set(0, 0, kRed);
	const std::vector<uint8_t> turned = Rotated(t.map);
	CHECK(Bitmap(const_cast<uint8_t *>(turned.data()), 2, 3).Get(1, 0) == kRed);
}

TEST(ImageTools_HeightNormalAndDepthMaps) {
	Image flat(8, 8, {90, 90, 90, 255});
	std::vector<uint8_t> h = HeightFromColor(flat.map, false);
	std::vector<uint8_t> n = NormalFromHeight({h.data(), 8, 8}, 4.f);
	CHECK(Bitmap(n.data(), 8, 8).Get(3, 3) == (Pixel{128, 128, 255, 255})); // plat : normale droite
	Image ramp(8, 1);
	for (int x = 0; x < 8; ++x)
		ramp.map.Set(x, 0, {uint8_t(40 + x * 10), uint8_t(40 + x * 10), uint8_t(40 + x * 10), 255});
	h = HeightFromColor(ramp.map, false); // étirée de 0 à 255
	CHECK(h[0] == 0 && h[7 * 4] == 255);
	n = NormalFromHeight({h.data(), 8, 1}, 2.f);
	CHECK(n[3 * 4] < 128); // monte vers la droite : la normale penche à gauche
	// Deux cubes : le plus proche de l'observateur est blanc, le plus loin sombre, le vide transparent.
	voxel::Model model;
	model.unitsPerBlock = 16.f;
	voxel::ModelPart part;
	voxel::ModelBox a, b;
	a.from = {0, 0, 0};
	a.size = {4, 4, 4};
	b.from = {8, 0, 8};
	b.size = {4, 4, 8};
	part.boxes = {a, b};
	model.parts.push_back(part);
	const std::vector<uint8_t> d = DepthFromModel(model, voxel::BoxFace::PosZ, 12, 4);
	const Bitmap m{const_cast<uint8_t *>(d.data()), 12, 4};
	CHECK(m.Get(10, 2) == kWhite);
	CHECK(m.Get(1, 2)[3] == 255 && m.Get(1, 2)[0] == 64);
	CHECK_EQ(int(m.Get(6, 2)[3]), 0);
	const std::vector<uint8_t> back = DepthFromModel(model, voxel::BoxFace::NegZ, 12, 4);
	CHECK(Bitmap(const_cast<uint8_t *>(back.data()), 12, 4).Get(10, 2) == kWhite); // vu de derrière : l'autre cube
}
