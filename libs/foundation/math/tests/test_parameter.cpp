#include <cmath>
#include <limits>

#include <math/parameter.hpp>
#include <cpp-maker/test.hpp>

namespace {
constexpr math::F32Parameter kScale{1.f, 0.65f, 1.6f, 0.01f};
constexpr math::I32Parameter kCount{4, 1, 8, 1, 0, " px"};
static_assert(kScale.Clamp(3.f) == 1.6f && kScale.Clamp(0.f) == 0.65f);
static_assert(kCount.Snap(20) == 8 && kCount.IsDefault(4) && !kCount.IsDefault(5));
} // namespace

TEST(Parameter_ClampSnapAndDefault) {
	CHECK_NEAR(kScale.Clamp(std::numeric_limits<float>::quiet_NaN()), 1.f, 0.f);
	CHECK_NEAR(kScale.Clamp(std::numeric_limits<float>::infinity()), 1.f, 0.f);
	CHECK_NEAR(kScale.Snap(1.2345f), 1.23f, 1e-5f);
	CHECK_NEAR(kScale.Snap(0.1f), 0.65f, 1e-5f);
	CHECK(kScale.IsDefault(1.0004f));
	CHECK(!kScale.IsDefault(1.01f));
}

TEST(Parameter_DerivedAtRuntime) {
	const math::F32Parameter health = math::F32Parameter{20.f, 0.f, 100.f, 0.1f}.WithMax(12.f);
	CHECK_NEAR(health.max, 12.f, 0.f);
	CHECK_NEAR(health.value, 12.f, 0.f); // le défaut reste dans les bornes
	CHECK_NEAR(kScale.WithDefault(9.f).value, 1.6f, 1e-6f);
	const math::F32Parameter count = kCount.Float();
	CHECK_NEAR(count.max, 8.f, 0.f);
	CHECK_EQ(count.decimals, 0);
	CHECK_EQ(count.suffix, kCount.suffix);
}
