// Motifs de matière : raccord sans couture, bornes, couleurs, noms.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <generator/Pattern.hpp>

using namespace generator;

TEST(Pattern, NamesRoundTrip) {
	for (const PatternKind kind : kPatternKinds) {
		CHECK(!PatternName(kind).empty());
		CHECK(PatternFromName(PatternName(kind)) == kind);
	}
	CHECK(!PatternFromName("inconnu").has_value());
}

TEST(Pattern, EveryKindTilesWithoutSeam) {
	constexpr uint32_t kSize = 128;
	for (const PatternKind kind : kPatternKinds) {
		const Pattern p(kind, kSize);
		REQUIRE(p.Texels().size() == size_t(kSize) * kSize);
		const auto at = [&](uint32_t x, uint32_t row) -> const Pattern::Texel & { return p.Texels()[size_t(row) * kSize + x]; };
		// Écart moyen entre deux colonnes (ou lignes) voisines ; celui du raccord ne dépasse pas les autres.
		const auto step = [&](uint32_t i, bool columns) {
			float sum = 0.f;
			for (uint32_t k = 0; k < kSize; ++k) {
				const Pattern::Texel &a = columns ? at(i, k) : at(k, i), &b = columns ? at((i + 1) % kSize, k) : at(k, (i + 1) % kSize);
				sum += std::fabs(a.mix - b.mix) + std::fabs(a.shade - b.shade) + std::fabs(a.height - b.height);
			}
			return sum / float(kSize);
		};
		for (const bool columns : {true, false}) {
			float inside = 0.f;
			for (uint32_t i = 0; i + 1 < kSize; ++i)
				inside = std::max(inside, step(i, columns));
			CHECK(step(kSize - 1, columns) <= inside * 1.05f + 1e-4f);
		}
		float lo = 9.f, hi = -9.f;
		for (const Pattern::Texel &t : p.Texels()) {
			CHECK(t.mix >= 0.f && t.mix <= 1.f && t.height >= 0.f && t.height <= 1.f);
			const float tone = t.shade - t.mix * 0.5f;
			lo = std::min(lo, tone);
			hi = std::max(hi, tone);
		}
		CHECK(hi - lo > 0.05f); // le motif se voit
		if (const char *dir = std::getenv("PATTERN_DUMP")) { // contrôle visuel : PATTERN_DUMP=/dossier
			const Pattern big(kind, 256);
			const std::vector<uint8_t> px = big.Colorize({0.72f, 0.45f, 0.28f}, {0.85f, 0.82f, 0.76f});
			if (std::FILE *f = std::fopen((std::string(dir) + "/" + std::string(PatternName(kind)) + ".ppm").c_str(), "wb")) {
				std::fprintf(f, "P6 256 256 255\n");
				for (size_t i = 0; i < px.size(); i += 4)
					std::fwrite(&px[i], 1, 3, f);
				std::fclose(f);
			}
		}
	}
}

TEST(Pattern, ColorsAndHeight) {
	const Pattern p(PatternKind::Checker, 16);
	const std::vector<uint8_t> rgba = p.Colorize({1.f, 0.f, 0.f}, {0.f, 0.f, 1.f});
	CHECK_EQ(rgba.size(), size_t(16 * 16 * 4));
	CHECK_EQ(rgba[0], uint8_t(255));
	CHECK_EQ(rgba[8 * 4 + 2], uint8_t(255));
	CHECK_EQ(rgba[3], uint8_t(255));
	const std::vector<uint8_t> brick = Pattern(PatternKind::Brick, 64).Colorize({1.f, 1.f, 1.f}, {1.f, 1.f, 1.f}, true);
	CHECK(brick[3] < 40); // coin de l'image : dans le mortier, en creux
	CHECK(Pattern(PatternKind::Wood, 32, 1).Colorize({1.f, 1.f, 1.f}, {}) != Pattern(PatternKind::Wood, 32, 2).Colorize({1.f, 1.f, 1.f}, {}));
	CHECK_EQ(Pattern(PatternKind::Wood, 1).Size(), 8u);
}
