// AETHER Engine -- fixed-step lander descent.
//
// The point of this suite is determinism: the same descent must produce the same
// state whether the elapsed time is delivered as one frame or many, because the
// app's earlier hand-rolled integration used the raw frame delta and drifted with
// frame rate.
#include <Aether/World/PlanetLander.h>
#include <Aether/World/PlanetSurfaceContact.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

using Catch::Approx;
using aether::DVec3;
using aether::world::advance_planet_lander;
using aether::world::PlanetAtmosphereSettings;
using aether::world::PlanetLanderSettings;
using aether::world::PlanetLanderState;

using aether::world::step_planet_lander;

namespace {

constexpr double kRadius = 6'371'000.0;

auto flat_sampler() {
    return [](const DVec3&, double& height) {
        height = 0.0;
        return true;
    };
}

PlanetAtmosphereSettings air() {
    PlanetAtmosphereSettings settings;
    settings.surface_density_kg_m3 = 1.225;
    settings.scale_height_m = 8'500.0;
    settings.top_altitude_m = 120'000.0;
    return settings;
}

PlanetAtmosphereSettings vacuum() {
    PlanetAtmosphereSettings settings;
    settings.surface_density_kg_m3 = 0.0;
    return settings;
}

PlanetLanderState falling_from(double altitude_m) {
    PlanetLanderState state;
    state.position_m = DVec3(0.0, 0.0, 1.0) * (kRadius + altitude_m);
    return state;
}

} // namespace

TEST_CASE("The same descent is identical regardless of frame chunking",
          "[world][lander][determinism]") {
    const auto sampler = flat_sampler();
    const PlanetLanderSettings settings;
    const auto atmosphere = air();

    // One 600-frame stream at 120 Hz vs 120 batches of 5 steps.
    PlanetLanderState fine = falling_from(500.0);
    for (int i = 0; i < 600; ++i) {
        REQUIRE(step_planet_lander(fine, settings, kRadius, atmosphere, 1.0 / 120.0, sampler));
    }
    PlanetLanderState batched = falling_from(500.0);
    for (int i = 0; i < 120; ++i) {
        REQUIRE(advance_planet_lander(batched, settings, kRadius, atmosphere, 5.0 / 120.0,
                                      1.0 / 120.0, sampler) == 5);
    }

    REQUIRE(fine.steps == batched.steps);
    REQUIRE(glm::length(fine.position_m - batched.position_m) < 1e-9);
    REQUIRE(glm::length(fine.velocity_m_s - batched.velocity_m_s) < 1e-9);
    REQUIRE(fine.resting == batched.resting);
}

TEST_CASE("A lander comes to rest on the surface and reports contact", "[world][lander]") {
    const auto sampler = flat_sampler();
    const PlanetLanderSettings settings;
    PlanetLanderState state = falling_from(300.0);
    // Ten seconds of fall is ample from 300 m.
    for (int i = 0; i < 1'200; ++i) {
        REQUIRE(step_planet_lander(state, settings, kRadius, air(), 1.0 / 120.0, sampler));
    }
    REQUIRE(state.resting);
    REQUIRE_FALSE(state.sliding);
    REQUIRE(glm::length(state.velocity_m_s) == Approx(0.0).margin(1e-6));
    REQUIRE(glm::length(state.position_m) == Approx(kRadius).margin(1.0));
    REQUIRE(state.elapsed_s == Approx(10.0).margin(1e-9));
    REQUIRE(state.steps == 1'200);
    // Dynamic pressure decays to nothing once it stops.
    REQUIRE(state.dynamic_pressure_pa == Approx(0.0).margin(1e-3));
}

TEST_CASE("Air limits the descent speed that vacuum does not", "[world][lander][atmosphere]") {
    const auto sampler = flat_sampler();
    const PlanetLanderSettings settings;
    PlanetLanderState in_air = falling_from(4'000.0);
    PlanetLanderState in_vacuum = falling_from(4'000.0);
    for (int i = 0; i < 600; ++i) {
        REQUIRE(step_planet_lander(in_air, settings, kRadius, air(), 1.0 / 120.0, sampler));
        REQUIRE(step_planet_lander(in_vacuum, settings, kRadius, vacuum(), 1.0 / 120.0,
                                   sampler));
    }
    const double air_speed = glm::length(in_air.velocity_m_s);
    const double vacuum_speed = glm::length(in_vacuum.velocity_m_s);
    REQUIRE(air_speed > 0.0);
    REQUIRE(vacuum_speed > air_speed);
    // Air is reported; vacuum has none.
    REQUIRE(in_air.air_density_kg_m3 > 0.0);
    REQUIRE(in_vacuum.air_density_kg_m3 == 0.0);
    REQUIRE(in_air.dynamic_pressure_pa > 0.0);
    REQUIRE(in_vacuum.dynamic_pressure_pa == 0.0);
}

TEST_CASE("A lander keeps downhill speed on a sliding slope", "[world][lander][contact]") {
    // 60-degree slope: steeper than the 0.9 rad (~52 degree) limit.
    const double gradient = std::tan(60.0 * 3.14159265358979323846 / 180.0);
    const auto ramp = [gradient](const DVec3& direction, double& height) {
        const double length = glm::length(direction);
        if (!(length > 1e-12)) return false;
        height = gradient * (direction.y / length) * kRadius;
        return true;
    };
    const PlanetLanderSettings settings;
    PlanetLanderState state;
    state.position_m = DVec3(0.0, 0.0, 1.0) * kRadius; // on the slope surface
    for (int i = 0; i < 120; ++i) {
        REQUIRE(step_planet_lander(state, settings, kRadius, vacuum(), 1.0 / 120.0, ramp));
    }
    REQUIRE(state.sliding);
    REQUIRE_FALSE(state.resting);
    // Never left below the surface it is sliding on (the ramp dips below the
    // reference radius, so altitude is the measure, not the raw radius).
    const auto ramp_sample = [&](const DVec3& d, double& h) { return ramp(d, h); };
    aether::world::PlanetSurfaceSample surface;
    REQUIRE(aether::world::sample_planet_surface(state.position_m, kRadius, 10.0,
                                                 ramp_sample, surface));
    REQUIRE(surface.altitude_m >= -1.0);
}

TEST_CASE("Advancing leaves no partial step and rejects bad timing", "[world][lander]") {
    const auto sampler = flat_sampler();
    const PlanetLanderSettings settings;
    PlanetLanderState state = falling_from(100.0);
    // 0.5 s of requested time at 1/60 s is exactly 30 steps; the leftover 0 s is 0.
    REQUIRE(advance_planet_lander(state, settings, kRadius, air(), 0.5, 1.0 / 60.0,
                                  sampler) == 30);
    REQUIRE(state.steps == 30);
    // A short remainder does not simulate a partial step.
    const auto steps_before = state.steps;
    REQUIRE(advance_planet_lander(state, settings, kRadius, air(), 1.0 / 120.0, 1.0 / 60.0,
                                  sampler) == 0);
    REQUIRE(state.steps == steps_before);

    REQUIRE(advance_planet_lander(state, settings, kRadius, air(), 0.0, 1.0 / 60.0,
                                  sampler) == 0);
    REQUIRE(advance_planet_lander(state, settings, kRadius, air(), 1.0, 0.0, sampler) == 0);

    PlanetLanderState untouched = falling_from(100.0);
    const DVec3 before = untouched.position_m;
    REQUIRE_FALSE(step_planet_lander(untouched, settings, kRadius, air(), 0.0, sampler));
    REQUIRE_FALSE(step_planet_lander(untouched, settings, kRadius, air(),
                                     std::numeric_limits<double>::quiet_NaN(), sampler));
    REQUIRE_FALSE(step_planet_lander(untouched, settings, 0.0, air(), 1.0 / 120.0, sampler));
    REQUIRE(untouched.position_m.z == before.z);
    REQUIRE(untouched.steps == 0);
    // A failing sampler is refused rather than silently skipped.
    const auto failing = [](const DVec3&, double&) { return false; };
    REQUIRE_FALSE(step_planet_lander(untouched, settings, kRadius, air(), 1.0 / 120.0,
                                     failing));
}

TEST_CASE("Gravity falls off with altitude", "[world][lander]") {
    const auto sampler = flat_sampler();
    PlanetLanderSettings settings;
    settings.drag_area_m2 = 0.0;  // isolate gravity
    // A short fall from just above the surface vs from one radius up. Starting far
    // enough above the snap distance keeps contact out of the comparison.
    PlanetLanderState low = falling_from(50.0);
    PlanetLanderState high = falling_from(kRadius);
    for (int i = 0; i < 12; ++i) {  // 0.1 s: no contact yet, no `resting`
        REQUIRE(step_planet_lander(low, settings, kRadius, vacuum(), 1.0 / 120.0, sampler));
        REQUIRE(step_planet_lander(high, settings, kRadius, vacuum(), 1.0 / 120.0, sampler));
    }
    REQUIRE_FALSE(low.resting);
    REQUIRE_FALSE(high.resting);
    const double low_fall = glm::length(low.velocity_m_s);
    const double high_fall = glm::length(high.velocity_m_s);
    REQUIRE(high_fall > 0.0);
    REQUIRE(low_fall > high_fall);
    // At the surface the acceleration is the configured value to within a step.
    REQUIRE(low_fall == Approx(9.81 * 0.1).margin(0.05));
    // At one radius up it is a quarter of that.
    REQUIRE(high_fall == Approx(9.81 * 0.1 * 0.25).margin(0.02));
}
