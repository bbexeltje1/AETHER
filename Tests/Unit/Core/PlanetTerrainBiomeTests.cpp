#include <Aether/World/PlanetTerrainBiomeSystem.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>

using Catch::Approx;
using aether::DVec3;
using aether::world::PlanetTerrainBiomeSample;
using aether::world::PlanetTerrainBiomeSettings;
using aether::world::PlanetTerrainBiomeSystem;

TEST_CASE("Planet biome sampling is deterministic and direction-scale invariant",
          "[world][terrain][biome]") {
    PlanetTerrainBiomeSettings settings;
    settings.seed = 0xD1CEB00CULL;
    PlanetTerrainBiomeSystem first(settings);
    PlanetTerrainBiomeSystem second(settings);

    PlanetTerrainBiomeSample a;
    PlanetTerrainBiomeSample b;
    REQUIRE(first.sample_surface(DVec3(1.0, 2.0, -3.0), a));
    REQUIRE(second.sample_surface(DVec3(10.0, 20.0, -30.0), b));

    REQUIRE(a.height_m == Approx(b.height_m).margin(1e-5));
    REQUIRE(a.radius_m == Approx(b.radius_m).margin(1e-5));
    REQUIRE(a.temperature_c == Approx(b.temperature_c).margin(1e-5));
    REQUIRE(a.moisture == Approx(b.moisture).margin(1e-6));
    REQUIRE(a.biome == b.biome);
    REQUIRE(a.material == b.material);
    REQUIRE(a.is_water == b.is_water);
    REQUIRE(a.radius_m > 0.0);
    REQUIRE(a.moisture >= 0.0f);
    REQUIRE(a.moisture <= 1.0f);
}

TEST_CASE("Planet biome sampler matches its height and radius compatibility helpers",
          "[world][terrain][biome]") {
    PlanetTerrainBiomeSettings settings;
    settings.seed = 42;
    PlanetTerrainBiomeSystem planet(settings);

    const DVec3 direction(-0.4, 0.8, 0.2);
    PlanetTerrainBiomeSample sample;
    REQUIRE(planet.sample_surface(direction, sample));

    double height = -999.0;
    double radius = -999.0;
    REQUIRE(planet.sample_height(direction, height));
    REQUIRE(planet.sample_radius(direction, radius));
    REQUIRE(height == Approx(sample.height_m).margin(1e-8));
    REQUIRE(radius == Approx(sample.radius_m).margin(1e-8));
}

TEST_CASE("Planet biome sampler rejects invalid inputs without changing output",
          "[world][terrain][biome]") {
    PlanetTerrainBiomeSettings settings;
    PlanetTerrainBiomeSystem planet(settings);

    PlanetTerrainBiomeSample output;
    output.height_m = 1234.5;
    output.biome = aether::world::PlanetBiome::Alpine;

    REQUIRE_FALSE(planet.sample_surface(DVec3(0.0), output));
    REQUIRE(output.height_m == 1234.5);
    REQUIRE(output.biome == aether::world::PlanetBiome::Alpine);

    settings.radius_m = 0.0;
    PlanetTerrainBiomeSystem invalid(settings);
    REQUIRE_FALSE(invalid.sample_surface(DVec3(1.0, 0.0, 0.0), output));
    REQUIRE(output.height_m == 1234.5);
}

TEST_CASE("Airless biome settings produce no ocean or water vertices",
          "[world][terrain][biome]") {
    PlanetTerrainBiomeSettings settings;
    settings.seed = 0xA17DE55ULL;
    settings.has_oceans = false;
    settings.sea_level_m = 0.0;
    settings.moisture_bias = -0.55;
    PlanetTerrainBiomeSystem planet(settings);
    REQUIRE(planet.valid());

    bool saw_non_ocean = false;
    for (int i = 0; i < 64; ++i) {
        const double angle = 2.0 * 3.14159265358979323846 * i / 64.0;
        PlanetTerrainBiomeSample sample;
        REQUIRE(planet.sample_surface(DVec3(std::cos(angle), 0.3, std::sin(angle)), sample));
        REQUIRE_FALSE(sample.is_water);
        REQUIRE(sample.biome != aether::world::PlanetBiome::Ocean);
        saw_non_ocean = true;
    }
    REQUIRE(saw_non_ocean);
}
