// Tests du contrôleur d'esquisse : interactions à la souris simulées par des rayons de caméra
// (accrochage à l'origine et aux sommets, verrouillage d'axe, enchaînement de lignes), saisie
// de cotes avec unités, rectangle depuis le centre, cotes pilotantes et profils.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <sandbox/editor/sketch_controller.hpp>

#include "shown.hpp"

using namespace sandbox;
using modeling::LengthUnit;
using modeling::MeasureKind;
using modeling::UnitSettings;
using modeling::sketch::Constraint;
using modeling::sketch::ConstraintId;
using modeling::sketch::ConstraintKind;
using modeling::sketch::CurveKind;
using modeling::sketch::PlaneFrame;
using modeling::sketch::ProfileSet;
using modeling::sketch::Sketch;
using modeling::sketch::SketchSolver;
using modeling::sketch::SolveReport;
using modeling::sketch::Vec2d;
using Vec3 = math::FVector3;

namespace {

/// Caméra de test : projette un point du monde en pixels puis relance le rayon correspondant.
struct TestCamera {
	math::FMatrix4 viewProj, inverse;
	float width = 1000.f, height = 700.f;
	Vec3 eye;

	TestCamera(const Vec3 &eyeIn, const Vec3 &target) : eye(eyeIn) {
		viewProj = math::FMatrix4::Perspective(50.f * math::PI / 180.f, width / height, 0.05f, 100.f) *
				   math::FMatrix4::LookAt(eye, target, {0.f, 1.f, 0.f});
		inverse = viewProj.Inverse();
	}
	Option<math::FVector2> Project(const Vec3 &p) const {
		if ((p - eye).Dot(Forward()) <= 0.f)
			return NONE;
		const Vec3 ndc = viewProj.ProjectPoint(p);
		return Some(math::FVector2{(ndc.x + 1.f) * 0.5f * width, (1.f - ndc.y) * 0.5f * height});
	}
	Vec3 Forward() const {
		const Vec3 a = inverse.ProjectPoint({0.f, 0.f, 0.f}), b = inverse.ProjectPoint({0.f, 0.f, 1.f});
		return (b - a).Normalized();
	}
	/// Rayon caméra passant par `world` : depuis l'œil vers le point visé (précision float de
	/// la caméra, sans quantification en pixels qui fausserait les cotes de quelques dixièmes de mm).
	math::FRay RayTo(const Vec3 &world) const { return math::FRay{eye, (world - eye).Normalized()}; }
};

Vec3 World(const PlaneFrame &plane, const Vec2d &p) {
	const modeling::sketch::Vec3d w = plane.ToWorld(p);
	return {static_cast<float>(w.x), static_cast<float>(w.y), static_cast<float>(w.z)};
}

math::FRay RayTo(const TestCamera &camera, const PlaneFrame &plane, const Vec2d &p) {
	return camera.RayTo(World(plane, p));
}

SolveReport ReportOf(const Sketch &sketch) {
	Sketch copy = sketch;
	return SketchSolver{}.Solve(copy);
}

const Constraint *FindDimension(const Sketch &sketch, ConstraintKind kind, modeling::parametric::ParameterId parameter) {
	for (const Constraint &constraint : sketch.constraints)
		if (constraint.kind == kind && constraint.parameter == parameter)
			return &constraint;
	return nullptr;
}

} // namespace

TEST(SketchController, RectangleByCameraRaysIsFullyConstrainedAtOrigin) {
	const PlaneFrame plane = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	const TestCamera camera({5.f, 6.f, 7.f}, {0.f, 0.f, 0.f});
	SketchController controller(plane);
	controller.SetTool(SketchToolKind::Rectangle);
	REQUIRE(controller.Tool() == SketchToolKind::Rectangle);
	CHECK(String(SketchToolName(controller.Tool())) == "sandbox.sketch.rectangle");

	// Survol de l'origine : accroche et aperçu avant tout clic.
	controller.Hover(RayTo(camera, plane, {0.0, 0.0}));
	CHECK(Shown(controller.Preview().inference) == "Origine");
	CHECK(Shown(controller.Preview().hint).Contains("premier coin"));
	CHECK(!controller.Click(RayTo(camera, plane, {0.0, 0.0})));
	CHECK(controller.InProgress());

	// Second coin : le rectangle est entièrement contraint (origine fixée + 6 équations).
	controller.Hover(RayTo(camera, plane, {0.1, 0.06}));
	const SketchPreview preview = controller.Preview();
	CHECK(Shown(preview.measure).Contains("100,00 mm"));
	CHECK(Shown(preview.measure).Contains("60,00 mm"));
	CHECK(preview.lines.size() >= 4u);
	REQUIRE(controller.Click(RayTo(camera, plane, {0.1, 0.06})));
	CHECK(!controller.InProgress());
	CHECK_EQ(controller.ActiveSketch().curves.size(), 4u);
	CHECK_EQ(controller.ActiveSketch().points.size(), 4u);
	CHECK(controller.ActiveSketch().points[0].fixed);
	const SolveReport report = ReportOf(controller.ActiveSketch());
	CHECK(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 0);
	CHECK(Shown(controller.Status()).Contains("Rectangle"));

	// Paramètres pilotants créés automatiquement.
	REQUIRE(controller.Parameters().Find("largeur_1").IsSome());
	REQUIRE(controller.Parameters().Find("hauteur_1").IsSome());
	const auto widthId = controller.Parameters().Find("largeur_1").Unwrap();
	const auto heightId = controller.Parameters().Find("hauteur_1").Unwrap();
	CHECK_NEAR(controller.Parameters().Get(widthId)->si, 0.1, 1e-5); // rayon caméra float
	CHECK_NEAR(controller.Parameters().Get(heightId)->si, 0.06, 1e-5);
	REQUIRE(controller.Profiles().profiles.size() == 1u);
	CHECK_NEAR(controller.Profiles().profiles[0].area, 0.006, 1e-5);

	// Modifier la hauteur par la contrainte pilotante met à jour le profil.
	const Constraint *heightConstraint = FindDimension(controller.ActiveSketch(), ConstraintKind::Distance, heightId);
	REQUIRE(heightConstraint != nullptr);
	const ConstraintId heightConstraintId = heightConstraint->id;
	REQUIRE(controller.SetDimension(heightConstraintId, "80mm"));
	CHECK_NEAR(controller.Parameters().Get(heightId)->si, 0.08, 1e-9);
	REQUIRE(controller.Profiles().profiles.size() == 1u);
	CHECK_NEAR(controller.Profiles().profiles[0].area, 0.008, 1e-5);
	CHECK_NEAR(controller.ActiveSketch().points[2].p.y, 0.08, 1e-7);

	// Une cote nulle ou négative est refusée, sans toucher la géométrie.
	CHECK(!controller.SetDimension(heightConstraintId, "0 mm"));
	CHECK(!controller.SetDimension(heightConstraintId, "-5 mm"));
	CHECK(controller.StatusIsError());
	CHECK_NEAR(controller.Parameters().Get(heightId)->si, 0.08, 1e-9);
	CHECK_NEAR(controller.Profiles().profiles[0].area, 0.008, 1e-5);
}

TEST(SketchController, TypedDimensionsAndInvalidInputAreTransactional) {
	const PlaneFrame plane = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	const TestCamera camera({5.f, 6.f, 7.f}, {0.f, 0.f, 0.f});
	SketchController controller(plane);
	controller.SetTool(SketchToolKind::Rectangle);
	(void)controller.Click(RayTo(camera, plane, {0.0, 0.0}));
	controller.Hover(RayTo(camera, plane, {0.03, 0.02}));

	// Saisie invalide : le geste reste en cours et rien n'est créé.
	CHECK(!controller.ApplyTyped("abc"));
	CHECK(controller.StatusIsError());
	CHECK(controller.InProgress());
	CHECK(controller.ActiveSketch().curves.empty());
	CHECK(controller.Parameters().All().empty());

	// Deux cotes séparées par « ; », avec unités et expression.
	REQUIRE(controller.ApplyTyped("100mm;60mm"));
	CHECK(!controller.InProgress());
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("largeur_1").Unwrap())->si, 0.1, 1e-9);
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("hauteur_1").Unwrap())->si, 0.06, 1e-9);
	REQUIRE(controller.Profiles().profiles.size() == 1u);
	CHECK_NEAR(controller.Profiles().profiles[0].area, 0.006, 1e-9);
	CHECK_EQ(ReportOf(controller.ActiveSketch()).degreesOfFreedom, 0);

	// Une seule cote : la hauteur suit le curseur. Rectangle placé à part pour ne pas recouvrir
	// le premier (les profils partitionnent les régions qui se chevauchent).
	(void)controller.Click(RayTo(camera, plane, {0.2, 0.0}));
	controller.Hover(RayTo(camera, plane, {0.28, 0.03}));
	REQUIRE(controller.ApplyTyped("2 * 60mm")); // 120 mm de large, 30 mm de haut
	REQUIRE(controller.Parameters().Find("largeur_2").IsSome());
	REQUIRE(controller.Parameters().Find("hauteur_2").IsSome());
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("largeur_2").Unwrap())->si, 0.12, 1e-9);
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("hauteur_2").Unwrap())->si, 0.03, 1e-5);
	REQUIRE_EQ(controller.Profiles().profiles.size(), 2u);
	CHECK_NEAR(controller.Profiles().profiles[0].area + controller.Profiles().profiles[1].area, 0.006 + 0.0036, 1e-5);

	// Un champ vide garde la cote du curseur ; tout vide est refusé.
	(void)controller.Click(RayTo(camera, plane, {0.2, 0.1}));
	controller.Hover(RayTo(camera, plane, {0.24, 0.12}));
	CHECK(!controller.ApplyTyped(";"));
	CHECK(controller.InProgress());
	REQUIRE(controller.ApplyTyped(";40 mm"));
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("hauteur_3").Unwrap())->si, 0.04, 1e-9);
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("largeur_3").Unwrap())->si, 0.04, 1e-5);
}

TEST(SketchController, RectangleFromCenterWithControlAndConstructionDiagonal) {
	const PlaneFrame plane = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	const TestCamera camera({5.f, 6.f, 7.f}, {0.f, 0.f, 0.f});
	SketchController controller(plane);
	controller.SetTool(SketchToolKind::Rectangle);
	CHECK(!controller.Click(RayTo(camera, plane, {0.0, 0.0}), false, true)); // Ctrl : centre
	CHECK(controller.InProgress());
	CHECK(Shown(controller.Status()).Contains("centre"));
	REQUIRE(controller.Click(RayTo(camera, plane, {0.05, 0.03}), false, true));

	// Centre à l'origine (fixé) + 4 coins + diagonale de construction, 10 mm de marge.
	CHECK_EQ(controller.ActiveSketch().points.size(), 5u);
	CHECK_EQ(controller.ActiveSketch().curves.size(), 5u); // 4 bords + 1 diagonale de construction
	CHECK(controller.ActiveSketch().curves[4].construction);
	CHECK(controller.ActiveSketch().points[0].fixed);
	CHECK_NEAR((controller.ActiveSketch().points[0].p - Vec2d{0.0, 0.0}).Length(), 0.0, 1e-12);
	const SolveReport report = ReportOf(controller.ActiveSketch());
	CHECK(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 0);
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("largeur_1").Unwrap())->si, 0.1, 1e-5);
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("hauteur_1").Unwrap())->si, 0.06, 1e-5);

	// La diagonale de construction ne crée ni arête de profil ni trou.
	const ProfileSet profiles = controller.Profiles();
	REQUIRE_EQ(profiles.profiles.size(), 1u);
	CHECK(profiles.profiles[0].holes.empty());
	CHECK_EQ(profiles.profiles[0].outer.points.size(), 4u);
	CHECK_NEAR(profiles.profiles[0].area, 0.006, 1e-5);
	// Les coins sont bien symétriques par rapport au centre.
	double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
	for (size_t i = 1; i < controller.ActiveSketch().points.size(); ++i) {
		const Vec2d &p = controller.ActiveSketch().points[i].p;
		minX = std::min(minX, p.x);
		maxX = std::max(maxX, p.x);
		minY = std::min(minY, p.y);
		maxY = std::max(maxY, p.y);
	}
	CHECK_NEAR(minX, -0.05, 1e-5);
	CHECK_NEAR(maxX, 0.05, 1e-5);
	CHECK_NEAR(minY, -0.03, 1e-5);
	CHECK_NEAR(maxY, 0.03, 1e-5);
}

TEST(SketchController, LineChainSnapsClosesTriangleAndTypesLengths) {
	const PlaneFrame plane = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	const TestCamera camera({5.f, 6.f, 7.f}, {0.f, 0.f, 0.f});
	SketchController controller(plane);
	controller.SetTool(SketchToolKind::Line);

	// Premier point sur l'origine, puis survol quasi horizontal : verrouillage d'axe inféré.
	(void)controller.Click(RayTo(camera, plane, {0.0, 0.0}));
	controller.Hover(RayTo(camera, plane, {0.06, 0.0005}));
	CHECK(Shown(controller.Preview().inference) == "Horizontal");
	CHECK(Shown(controller.Preview().measure).Contains("Longueur"));
	REQUIRE(controller.Click(RayTo(camera, plane, {0.06, 0.0005})));
	CHECK(controller.InProgress()); // enchaînement : l'extrémité devient le point de départ
	CHECK_EQ(controller.ActiveSketch().curves.size(), 1u);
	CHECK_NEAR(controller.ActiveSketch().points[1].p.y, 0.0, 1e-9); // verrouillé horizontal

	// Deuxième segment quasi vertical : verrouillé vertical.
	controller.Hover(RayTo(camera, plane, {0.0602, 0.04}));
	CHECK(Shown(controller.Preview().inference) == "Vertical");
	REQUIRE(controller.Click(RayTo(camera, plane, {0.0602, 0.04})));
	CHECK_EQ(controller.ActiveSketch().curves.size(), 2u);

	// Dernier segment : clic sur l'origine existante → accrochage au sommet et fermeture.
	controller.Hover(RayTo(camera, plane, {0.0, 0.0}));
	CHECK(Shown(controller.Preview().inference) == "Origine");
	REQUIRE(controller.Click(RayTo(camera, plane, {0.0, 0.0})));
	controller.Cancel();
	CHECK_EQ(controller.ActiveSketch().curves.size(), 3u);
	CHECK_EQ(controller.ActiveSketch().points.size(), 3u); // aucun sommet dupliqué
	CHECK(controller.Preview().lines.size() >= 3u);
	const ProfileSet profiles = controller.Profiles();
	REQUIRE_EQ(profiles.profiles.size(), 1u);
	CHECK_EQ(profiles.profiles[0].outer.points.size(), 3u);
	CHECK_NEAR(profiles.profiles[0].area, 0.5 * 0.06 * 0.04, 1e-5);

	// Ligne pilotée par une longueur tapée avec unité impériale.
	SketchController typed(plane);
	typed.SetTool(SketchToolKind::Line);
	(void)typed.Click(RayTo(camera, plane, {0.0, 0.0}));
	typed.Hover(RayTo(camera, plane, {0.05, 0.0}));
	REQUIRE(typed.ApplyTyped("5 pieds"));
	REQUIRE(typed.Parameters().Find("longueur_1").IsSome());
	CHECK_NEAR(typed.Parameters().Get(typed.Parameters().Find("longueur_1").Unwrap())->si, 1.524, 1e-9);
	CHECK_NEAR(typed.ActiveSketch().points[1].p.x, 1.524, 1e-8);
	CHECK_NEAR(typed.ActiveSketch().points[1].p.y, 0.0, 1e-8);
	CHECK_EQ(ReportOf(typed.ActiveSketch()).degreesOfFreedom, 0); // origine fixée, horizontale + longueur
	CHECK(typed.InProgress()); // chaînage depuis l'extrémité atteinte
	typed.Cancel();
	CHECK(!typed.InProgress());
}

TEST(SketchController, CircleProfileAndDrivingRadius) {
	const PlaneFrame plane = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	const TestCamera camera({5.f, 6.f, 7.f}, {0.f, 0.f, 0.f});
	SketchController controller(plane);
	controller.SetTool(SketchToolKind::Circle);
	(void)controller.Click(RayTo(camera, plane, {0.0, 0.0}));
	controller.Hover(RayTo(camera, plane, {0.03, 0.0}));
	CHECK(Shown(controller.Preview().measure).Contains("Rayon 30,00 mm"));
	REQUIRE(controller.Click(RayTo(camera, plane, {0.03, 0.0})));
	CHECK_EQ(controller.ActiveSketch().curves.size(), 1u);
	CHECK_EQ(controller.ActiveSketch().curves[0].kind, CurveKind::Circle);
	REQUIRE(controller.Parameters().Find("rayon_1").IsSome());
	const auto radiusId = controller.Parameters().Find("rayon_1").Unwrap();
	CHECK_NEAR(controller.Parameters().Get(radiusId)->si, 0.03, 1e-5);

	const SolveReport report = ReportOf(controller.ActiveSketch());
	CHECK(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 1); // le point du rayon peut tourner autour du centre
	REQUIRE_EQ(controller.Profiles().profiles.size(), 1u);
	const double initialArea = controller.Profiles().profiles[0].area;
	CHECK_NEAR(initialArea, std::numbers::pi * 0.03 * 0.03, 1e-4);

	// Modifier le rayon par la contrainte Radius pilote le profil.
	const Constraint *radiusConstraint = FindDimension(controller.ActiveSketch(), ConstraintKind::Radius, radiusId);
	REQUIRE(radiusConstraint != nullptr);
	REQUIRE(controller.SetDimension(radiusConstraint->id, "50 mm"));
	CHECK_NEAR(controller.Parameters().Get(radiusId)->si, 0.05, 1e-9);
	REQUIRE_EQ(controller.Profiles().profiles.size(), 1u);
	CHECK_NEAR(controller.Profiles().profiles[0].area, std::numbers::pi * 0.05 * 0.05, 3e-4);

	// Cercle saisi directement au clavier (sans mouvement de souris) : direction +u par défaut.
	SketchController typed(plane);
	typed.SetTool(SketchToolKind::Circle);
	(void)typed.Click(RayTo(camera, plane, {0.0, 0.0}));
	REQUIRE(typed.ApplyTyped("25 mm"));
	CHECK_NEAR(typed.Parameters().Get(typed.Parameters().Find("rayon_1").Unwrap())->si, 0.025, 1e-9);
	CHECK_NEAR(typed.ActiveSketch().points[1].p.x, 0.025, 1e-9);
}

TEST(SketchController, ProfileAtChoosesRingOrInnerDisk) {
	const PlaneFrame plane = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	SketchController controller(plane);
	controller.SetTool(SketchToolKind::Rectangle);
	(void)controller.ClickAt({0.0, 0.0});
	REQUIRE(controller.ClickAt({0.2, 0.1}));
	controller.SetTool(SketchToolKind::Circle);
	(void)controller.ClickAt({0.1, 0.05});
	REQUIRE(controller.ClickAt({0.13, 0.05}));
	const ProfileSet profiles = controller.Profiles();
	REQUIRE_EQ(profiles.profiles.size(), 2u);
	REQUIRE_EQ(profiles.profiles[0].holes.size(), 1u); // anneau (rectangle percé)
	CHECK_EQ(profiles.profiles[1].holes.size(), 0u);  // disque intérieur

	// Dans l'anneau : profil 0 ; dans le trou : le plus petit profil contenant le point (1).
	CHECK(controller.ProfileAt({0.02, 0.02}) == Some(size_t(0)));
	CHECK(controller.ProfileAt({0.1, 0.05}) == Some(size_t(1)));
	CHECK(controller.ProfileAt({0.3, 0.3}).IsNone());
	// Même choix par rayon caméra vertical au-dessus du centre du cercle.
	const Vec3 center = World(plane, {0.1, 0.05});
	const math::FRay down{{center.x, 1.f, center.z}, {0.f, -1.f, 0.f}};
	CHECK(controller.ProfileAtRay(down) == Some(size_t(1)));
	const Vec3 ring = World(plane, {0.02, 0.02});
	const math::FRay ringRay{{ring.x, 1.f, ring.z}, {0.f, -1.f, 0.f}};
	CHECK(controller.ProfileAtRay(ringRay) == Some(size_t(0)));
}

TEST(SketchController, RayParallelToPlaneAndEmptyInputsFailCleanly) {
	const PlaneFrame plane = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	SketchController controller(plane);
	controller.SetTool(SketchToolKind::Rectangle);
	// Rayon horizontal au-dessus du sol : aucune intersection, aucun clic ne crée de point.
	controller.Hover(math::FRay{{0.f, 5.f, 0.f}, {1.f, 0.f, 0.f}});
	CHECK(controller.Preview().measure.IsEmpty());
	CHECK(!controller.Click(math::FRay{{0.f, 5.f, 0.f}, {1.f, 0.f, 0.f}}));
	CHECK(controller.StatusIsError());
	CHECK(controller.ActiveSketch().points.empty());

	// Saisie sans premier point, ou outil Sélection : refus explicite.
	controller.SetTool(SketchToolKind::Select);
	CHECK(!controller.ApplyTyped("100mm"));
	CHECK(controller.StatusIsError());
	controller.SetTool(SketchToolKind::Rectangle);
	CHECK(!controller.ApplyTyped("100mm"));
	CHECK(controller.ActiveSketch().points.empty());
}

TEST(SketchController, ImperialDisplayUnitsFormatLiveMeasure) {
	const PlaneFrame plane = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	UnitSettings imperial;
	imperial.length = LengthUnit::Inch;
	imperial.decimals = 2;
	SketchController controller(plane, imperial);
	controller.SetTool(SketchToolKind::Rectangle);
	(void)controller.ClickAt({0.0, 0.0});
	controller.Hover(math::FRay{{0.1f, 1.0f, -0.1f}, {0.0f, -1.0f, 0.0f}}); // rayon vertical vers (0.1, 0.1)
	CHECK(Shown(controller.Preview().measure).Contains("3,94 in"));
	REQUIRE(controller.ClickAt({0.1, 0.1}));
	// Nombre nu saisi dans l'unité d'affichage : 10 in = 254 mm.
	(void)controller.ClickAt({0.0, 0.0});
	controller.Hover(math::FRay{{0.05f, 1.0f, -0.05f}, {0.0f, -1.0f, 0.0f}});
	REQUIRE(controller.ApplyTyped("10;5"));
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("largeur_2").Unwrap())->si, 0.254, 1e-9);
	CHECK_NEAR(controller.Parameters().Get(controller.Parameters().Find("hauteur_2").Unwrap())->si, 0.127, 1e-9);
}
