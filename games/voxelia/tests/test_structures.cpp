// Formules (à la mathplot) et structures de blocs du plugin « edit ».
#include <cpp-maker/test.hpp>

#include <map>

#include "voxelia/plugins/formula.hpp"
#include "voxelia/world/structures.hpp"

namespace {

using voxelia::Clip;
using voxelia::formula::Program;

double Eval(std::string_view text, std::initializer_list<double> values = {}, std::vector<std::string> vars = {"x", "y", "z"}) {
	auto p = Program::Compile(text, vars);
	if (!p)
		return -12345.0;
	std::vector<double> v(values);
	v.resize(vars.size(), 0.0);
	return p.Value().Eval(v);
}

} // namespace

TEST(Formula_ArithmeticAndPrecedence) {
	CHECK_NEAR(Eval("1 + 2 * 3"), 7, 1e-12);
	CHECK_NEAR(Eval("(1 + 2) * 3"), 9, 1e-12);
	CHECK_NEAR(Eval("2^3^2"), 512, 1e-9); // associatif à droite
	CHECK_NEAR(Eval("-2^2"), -4, 1e-12);
	CHECK_NEAR(Eval("2^-1"), 0.5, 1e-12);
	CHECK_NEAR(Eval("7 % 3"), 1, 1e-12);
	CHECK_NEAR(Eval("-7 % 3"), 2, 1e-12); // modulo mathématique
	CHECK_NEAR(Eval("1e3 + .5"), 1000.5, 1e-9);
	CHECK_NEAR(Eval("x*y + z", {2, 3, 4}), 10, 1e-12);
}

TEST(Formula_ImplicitMultiplicationAndFunctions) {
	CHECK_NEAR(Eval("2pi"), 2 * 3.14159265358979323846, 1e-9);
	CHECK_NEAR(Eval("10cos(0)"), 10, 1e-12);
	CHECK_NEAR(Eval("(x+1)(x-1)", {3}), 8, 1e-12);
	CHECK_NEAR(Eval("2 x", {4}), 8, 1e-12);
	CHECK_NEAR(Eval("3x^2", {2}), 12, 1e-12); // 3·(x²)
	CHECK_NEAR(Eval("max(1, 5, 3) + min(4, 2)"), 7, 1e-12);
	CHECK_NEAR(Eval("atan2(1, 1)"), 3.14159265358979323846 / 4, 1e-12);
	CHECK_NEAR(Eval("clamp(5, 0, 2)"), 2, 1e-12);
	CHECK_NEAR(Eval("|x - 5|", {2}), 3, 1e-12);
	CHECK_NEAR(Eval("sqrt(16) + abs(-2) + floor(2.7)"), 8, 1e-12);
	CHECK_NEAR(Eval("2e"), 2 * std::exp(1.0), 1e-9); // 2 × e, pas un exposant
}

TEST(Formula_RelationsAndErrors) {
	auto rel = Program::Compile("x^2 + y^2 <= 4 and z > 0", std::vector<std::string>{"x", "y", "z"});
	CHECK(rel.IsOk());
	CHECK(rel.Value().IsRelation());
	const double inside[] = {1, 1, 1}, outside[] = {3, 0, 1};
	CHECK_EQ(rel.Value().Eval(inside), 1.0);
	CHECK_EQ(rel.Value().Eval(outside), 0.0);
	CHECK_FALSE(Program::Compile("x + y", std::vector<std::string>{"x", "y"}).Value().IsRelation());
	CHECK_NEAR(Eval("not (x > 1) or x == 5", {5}), 1, 1e-12);
	const std::vector<std::string> xyz{"x", "y", "z"};
	CHECK_FALSE(voxelia::formula::Check("x +", xyz).empty());
	CHECK_FALSE(voxelia::formula::Check("foo(x)", xyz).empty());
	CHECK_FALSE(voxelia::formula::Check("q * 2", xyz).empty()); // variable inconnue
	CHECK_FALSE(voxelia::formula::Check("sin x", xyz).empty());
	CHECK_FALSE(voxelia::formula::Check("(x", xyz).empty());
	CHECK_FALSE(voxelia::formula::Check("atan2(x)", xyz).empty());
	CHECK(voxelia::formula::Check("10cos(t)", std::vector<std::string>{"u", "v", "w", "t"}).empty());
	CHECK_NEAR(Eval("1/0"), 1e300, 1e290); // pas d'infini qui se propage
}

TEST(Structures_RotateMirrorHollowTrim) {
	Clip c;
	c.Resize({3, 1, 2});
	c.Set(0, 0, 0, 7);
	c.Set(2, 0, 1, 9);
	c.anchor = {0, 0, 0};
	c.RotateY(1); // (x, z) → (sz − 1 − z, x)
	CHECK_EQ(c.size.x, 2);
	CHECK_EQ(c.size.z, 3);
	CHECK_EQ(c.At(1, 0, 0), voxel::BlockId(7));
	CHECK_EQ(c.At(0, 0, 2), voxel::BlockId(9));
	CHECK(c.anchor == math::IVec3(1, 0, 0));
	c.RotateY(3); // retour à l'identique
	CHECK_EQ(c.At(0, 0, 0), voxel::BlockId(7));
	CHECK(c.anchor == math::IVec3(0, 0, 0));
	c.Mirror(0);
	CHECK_EQ(c.At(2, 0, 0), voxel::BlockId(7));
	CHECK(c.anchor == math::IVec3(2, 0, 0));

	Clip cube;
	cube.Resize({3, 3, 3}, 5);
	CHECK_EQ(cube.Blocks(), size_t(27));
	cube.Hollow();
	CHECK_EQ(cube.Blocks(), size_t(26)); // seul le centre disparaît
	Clip slab;
	slab.Resize({3, 1, 3}, 5);
	slab.Hollow(1); // rectangle plat : bord dans le plan XZ
	CHECK_EQ(slab.Blocks(), size_t(8));

	Clip sparse;
	sparse.Resize({5, 5, 5});
	sparse.Set(2, 3, 4, 1);
	sparse.anchor = {0, 0, 0};
	sparse.Trim();
	CHECK(sparse.size == math::IVec3(1, 1, 1));
	CHECK(sparse.anchor == math::IVec3(-2, -3, -4)); // même position dans le monde
}

TEST(Structures_CopyPasteKeepsAnchorAndAir) {
	std::map<std::tuple<int, int, int>, voxel::BlockId> world;
	world[{10, 5, 10}] = 3;
	world[{11, 5, 10}] = voxel::kAir;
	const Clip c = voxelia::CopyBox({11, 5, 10}, {10, 6, 10}, [&](int x, int y, int z) {
		const auto it = world.find({x, y, z});
		return std::pair<voxel::BlockId, uint8_t>{it == world.end() ? voxel::kAir : it->second, uint8_t(0)};
	});
	CHECK(c.size == math::IVec3(2, 2, 1));
	CHECK_EQ(c.Blocks(), size_t(1));
	std::map<std::tuple<int, int, int>, voxel::BlockId> target;
	auto writer = [&](int x, int y, int z, voxel::BlockId id, uint8_t) {
		target[{x, y, z}] = id;
		return true;
	};
	CHECK_EQ(voxelia::PasteClip(c, {0, 0, 0}, true, writer), size_t(4)); // l'air efface
	target.clear();
	CHECK_EQ(voxelia::PasteClip(c, {0, 0, 0}, false, writer), size_t(1)); // l'air ne remplace rien
	CHECK(target.contains({0, 0, 0}));
}

TEST(Structures_PlotShapes) {
	voxelia::PlotSpec ball;
	ball.expression = "x^2 + y^2 + z^2 <= 9";
	const int box[6] = {-3, -3, -3, 3, 3, 3};
	std::copy(std::begin(box), std::end(box), ball.box);
	auto solid = voxelia::Plot(ball, 4);
	CHECK(solid.IsOk());
	CHECK(solid.Value().size == math::IVec3(7, 7, 7));
	CHECK(solid.Value().anchor == math::IVec3(3, 3, 3)); // origine de la formule au collage
	const size_t full = solid.Value().Blocks();
	ball.hollow = true;
	auto shell = voxelia::Plot(ball, 4);
	CHECK_LT(shell.Value().Blocks(), full);

	voxelia::PlotSpec sphere = ball; // surface f = 0 (changement de signe)
	sphere.hollow = false;
	sphere.expression = "x^2 + y^2 + z^2 - 9";
	auto surface = voxelia::Plot(sphere, 4);
	CHECK(surface.IsOk());
	CHECK_LT(surface.Value().Blocks(), full);
	CHECK_GT(surface.Value().Blocks(), size_t(20));

	voxelia::PlotSpec helix;
	helix.kind = "curve";
	helix.x = "5cos(t)";
	helix.y = "t";
	helix.z = "5sin(t)";
	helix.range[0][0] = 0;
	helix.range[0][1] = 6.283;
	helix.range[0][2] = 12; // peu d'échantillons : les segments relient les points
	auto curve = voxelia::Plot(helix, 2);
	CHECK(curve.IsOk());
	CHECK_GT(curve.Value().Blocks(), size_t(25));

	voxelia::PlotSpec big = ball;
	big.maxSize = {4, 4, 4};
	CHECK_FALSE(voxelia::Plot(big, 1).IsOk()); // trop grand : refusé
	voxelia::PlotSpec bad = ball;
	bad.expression = "x +";
	CHECK_FALSE(voxelia::Plot(bad, 1).IsOk());
}

TEST(Structures_FileFormatsRoundTrip) {
	Clip c;
	c.Resize({2, 2, 1});
	c.Set(0, 0, 0, 1);
	c.Set(1, 1, 0, 2, 3);
	c.Set(1, 0, 0, voxel::kAir);
	c.anchor = {1, 0, 0};
	const std::map<voxel::BlockId, std::string> names{{voxel::kAir, "vanilla:air"}, {1, "vanilla:stone"}, {2, "vanilla:dirt"}};
	auto namer = [&](voxel::BlockId id) { return names.at(id); };
	auto resolver = [&](std::string_view n) -> std::optional<voxel::BlockId> {
		for (const auto &[id, name] : names)
			if (name == n)
				return id;
		return std::nullopt;
	};
	for (std::string_view format : {"vxs", "json", "we"}) {
		auto text = voxelia::WriteStructure(c, format, namer);
		CHECK(text.IsOk());
		std::vector<std::string> unknown;
		auto back = voxelia::ReadStructure(text.Value(), format, resolver, unknown);
		CHECK(back.IsOk());
		CHECK(unknown.empty());
		CHECK_EQ(back.Value().At(0, 0, 0), voxel::BlockId(1));
		CHECK_EQ(back.Value().At(1, 1, 0), voxel::BlockId(2));
		if (format != "json") // le format de plugin ne garde pas l'orientation
			CHECK_EQ(back.Value().orient[back.Value().Index(1, 1, 0)], uint8_t(3));
		if (format != "we") // WorldEdit n'écrit pas l'air
			CHECK(back.Value().anchor == math::IVec3(1, 0, 0));
	}
	CHECK_EQ(voxelia::StructureFormat("maison.vxs.json"), std::string("vxs"));
	CHECK_EQ(voxelia::StructureFormat("maison.we"), std::string("we"));
	CHECK_FALSE(voxelia::WriteStructure(c, "mts", namer).IsOk());
	std::vector<std::string> unknown;
	auto we = voxelia::ReadStructure(R"(5:return {{["x"] = 0, ["y"] = 0, ["z"] = 0, ["name"] = "default:stone"}, {x = 1, y = 0, z = 0, name = "plugin:unknown"}})",
									 "we", resolver, unknown);
	CHECK(we.IsOk());
	CHECK_EQ(we.Value().At(0, 0, 0), voxel::BlockId(1)); // default:stone → vanilla:stone
	CHECK_EQ(unknown.size(), size_t(1));
}
