#include <Aether/World/PlanetTerrain.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;

TEST_CASE("Planet terrain is deterministic on a sphere and direction scale invariant", "[world][terrain]") {
    aether::world::PlanetTerrainSettings settings;
    settings.seed = 0xfeed1234ULL;
    settings.radius_m = 1'737'400.0;
    settings.relief_m = 9'000.0;
    aether::world::PlanetTerrain first(settings);
    aether::world::PlanetTerrain same(settings);

    double height_a = 0.0;
    double height_b = 0.0;
    REQUIRE(first.sample_height(aether::DVec3(1.0, 2.0, -3.0), height_a));
    REQUIRE(same.sample_height(aether::DVec3(10.0, 20.0, -30.0), height_b));
    REQUIRE(height_a == Approx(height_b).margin(1e-10));
    REQUIRE(std::abs(height_a) <= settings.relief_m);

    double radius = 0.0;
    REQUIRE(first.sample_radius(aether::DVec3(1.0, 2.0, -3.0), radius));
    REQUIRE(radius == Approx(settings.radius_m + height_a).margin(1e-9));
}

TEST_CASE("Planet terrain rejects invalid inputs without changing output", "[world][terrain]") {
    aether::world::PlanetTerrainSettings settings;
    aether::world::PlanetTerrain terrain(settings);
    double output = 123.0;
    REQUIRE_FALSE(terrain.sample_height(aether::DVec3(0.0), output));
    REQUIRE(output == 123.0);
    REQUIRE(terrain.sample_height(aether::DVec3(1.0, 0.0, 0.0), output));

    settings.radius_m = -1.0;
    aether::world::PlanetTerrain invalid(settings);
    output = 123.0;
    REQUIRE_FALSE(invalid.sample_radius(aether::DVec3(1.0, 0.0, 0.0), output));
    REQUIRE(output == 123.0);
}
