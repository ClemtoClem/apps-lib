// Adaptation responsive : breakpoints, échelle, orientation, safe-area.
#include <cpp-maker/test.hpp>

#include <ui/responsive.hpp>

TEST(Responsive_PhonePortrait) {
	const ui::Viewport v = ui::MakeViewport(392.f, 846.f, 2.75f, {0.f, 0.f, 392.f, 846.f});
	CHECK(v.portrait);
	CHECK(v.breakpoint == ui::Breakpoint::Compact);
	CHECK(v.scale >= 0.75f);
	CHECK(v.scale <= 2.f);
	CHECK(v.TouchTarget() >= 44.f);
	CHECK_EQ(v.Bounds().w, 392.f);
}

TEST(Responsive_PhoneLandscape) {
	const ui::Viewport v = ui::MakeViewport(846.f, 392.f, 2.75f, {0.f, 0.f, 846.f, 392.f});
	CHECK(!v.portrait);
	CHECK(v.breakpoint == ui::Breakpoint::Compact);
	CHECK(v.scale >= 0.75f);
	CHECK(v.ShortSide() == 392.f);
}

TEST(Responsive_TabletAndDesktop) {
	const ui::Viewport tablet = ui::MakeViewport(1280.f, 800.f, 2.f, {0.f, 0.f, 1280.f, 800.f});
	CHECK(tablet.breakpoint == ui::Breakpoint::Medium);
	CHECK(!tablet.portrait);

	const ui::Viewport desktop = ui::MakeViewport(1920.f, 1080.f, 1.f, {0.f, 0.f, 1920.f, 1080.f});
	CHECK(desktop.breakpoint == ui::Breakpoint::Expanded);
	CHECK(desktop.scale <= 2.f);

	const ui::Viewport uhd = ui::MakeViewport(3840.f, 2160.f, 1.f, {0.f, 0.f, 3840.f, 2160.f});
	CHECK_EQ(uhd.scale, 2.f); // plafonnée
}

TEST(Responsive_SafeAreaNormalization) {
	// Safe-area exprimée en pixels physiques (densité 2) : elle doit être ramenée en points.
	const ui::Viewport v = ui::MakeViewport(400.f, 800.f, 2.f, {0.f, 100.f, 800.f, 1200.f});
	CHECK(v.Bounds().y <= 60.f);
	CHECK(v.Bounds().w <= 400.f);
	CHECK_EQ(v.Bounds().h, 600.f);
}

TEST(Responsive_DegenerateValuesAreSafe) {
	const ui::Viewport v = ui::MakeViewport(0.f, 0.f, 0.f, {0.f, 0.f, 0.f, 0.f});
	CHECK_EQ(v.width, 1.f);
	CHECK_EQ(v.height, 1.f);
	CHECK_EQ(v.dpiScale, 1.f);
	CHECK(v.scale >= 0.75f);
	CHECK_EQ(v.Bounds().w, 1.f);
}

TEST(Responsive_OrientationAndHelpers) {
	const ui::Viewport portrait = ui::MakeViewport(392.f, 846.f, 1.f, {10.f, 40.f, 372.f, 760.f});
	CHECK(portrait.GetOrientation() == ui::Orientation::Portrait);
	CHECK(portrait.IsPortrait() && !portrait.IsLandscape());
	CHECK(portrait.Choose(1, 2) == 1);
	CHECK_EQ(portrait.Columns(1, 2, 3), 1);
	CHECK(portrait.Gutter(8.f, 16.f) <= 16.f);
	const ui::SafeInsets in = portrait.Insets();
	CHECK_NEAR(in.left, 10.f, 0.01f);
	CHECK_NEAR(in.top, 40.f, 0.01f);
	CHECK_NEAR(in.right, 10.f, 0.01f);
	CHECK_NEAR(in.bottom, 46.f, 0.01f);
	const sdl3::FRect bounded = portrait.BoundedContent(340.f, 600.f);
	CHECK(bounded.w <= 340.f && bounded.h <= 600.f);
	CHECK_NEAR(bounded.x + bounded.w * 0.5f, portrait.Bounds().x + portrait.Bounds().w * 0.5f, 0.01f);
	const sdl3::FRect full = portrait.BoundedContent(10.f, 0.f);
	CHECK_NEAR(full.h, portrait.Bounds().h, 0.01f);

	const ui::Viewport landscape = ui::MakeViewport(846.f, 392.f, 1.f, {});
	CHECK(landscape.GetOrientation() == ui::Orientation::Landscape);
	CHECK(landscape.IsLandscape() && !landscape.IsPortrait());
	CHECK(landscape.Choose(1, 2) == 2);
	CHECK_EQ(landscape.Columns(1, 2, 3), 1);
}
