#include <Aether/Core/Noise.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>

using Catch::Approx;

TEST_CASE("Seeded value noise is reproducible and spatially continuous", "[core][noise]") {
    const double a = aether::noise::value3(123.125, -9.75, 0.5, 0x123456789abcdef0ULL);
    const double repeat = aether::noise::value3(123.125, -9.75, 0.5, 0x123456789abcdef0ULL);
    const double other_seed = aether::noise::value3(123.125, -9.75, 0.5, 0x123456789abcdef1ULL);
    const double nearby = aether::noise::value3(123.126, -9.75, 0.5, 0x123456789abcdef0ULL);
    REQUIRE(a == repeat);
    REQUIRE(a != other_seed);
    REQUIRE(std::abs(a - nearby) < 0.01);
    REQUIRE(a >= -1.0);
    REQUIRE(a <= 1.0);
}

TEST_CASE("Fractal noise is bounded, seeded, and rejects invalid settings", "[core][noise]") {
    const double sample = aether::noise::fractal3(0.12, 3.4, -7.1, 42, 6);
    REQUIRE(sample == Approx(aether::noise::fractal3(0.12, 3.4, -7.1, 42, 6)));
    REQUIRE(sample >= -1.0);
    REQUIRE(sample <= 1.0);
    REQUIRE(aether::noise::fractal3(1.0, 2.0, 3.0, 1, 0) == 0.0);
    REQUIRE(aether::noise::fractal3(1.0, 2.0, 3.0, 1, 5, 2.0, -0.5) == 0.0);
    REQUIRE(aether::noise::value3(std::numeric_limits<double>::infinity(), 0.0, 0.0, 1) == 0.0);
    REQUIRE(aether::noise::value3(9.0e18, 0.0, 0.0, 1) == 0.0);
}
