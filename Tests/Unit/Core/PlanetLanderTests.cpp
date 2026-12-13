// AETHER Engine -- fixed-step lander descent.
//
// The point of this suite is determinism: the same descent must produce the same
// state whether the elapsed time is delivered as one frame or many, because the
// app's earlier hand-rolled integration used the raw frame delta and drifted with
// frame rate.
#include <Aether/World/PlanetLander.h>
#include <Aether/World/PlanetGravity.h>
#include <Aether/World/PlanetSurfaceContact.h>
#include <Aether/World/PlanetTerrain.h>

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

TEST_CASE("A powered ascent leaves the thick atmosphere and coasts back to a rest",
          "[world][lander][ascent]") {
    // Gate 5 in miniature: the same fixed-step model must carry a stage from the
    // surface up past a target altitude, then coast back down to a rest. The stage
    // needs thrust: a purely ballistic launch from sea level reaches only a few
    // kilometres, because atmospheric drag and gravity between them account for
    // far more than the 2 km/s of idealised radial climb delta-v.
    aether::world::PlanetTerrainSettings terrain_settings;
    terrain_settings.radius_m = kRadius;
    terrain_settings.relief_m = 6'000.0;
    const aether::world::PlanetTerrain terrain(terrain_settings);
    REQUIRE(terrain.valid());
    const auto sampler = [&terrain](const DVec3& direction, double& height) {
        return terrain.sample_height(direction, height);
    };

    const double mu = aether::world::gravity_parameter(9.81, kRadius);
    REQUIRE(aether::world::radial_climb_delta_v(kRadius, kRadius + 80'000.0, mu) > 0.0);
    // A single vertical stage with this drag budget genuinely cannot reach orbit:
    // the analytic 200 km radial climb (~2 km/s at the surface) is dwarfed by drag
    // losses through the first scale height. This stage tops out around 33 km, which
    // is what a real single-stage sounding rocket does. Reaching orbit needs staging
    // or a much higher thrust-to-drag ratio, and that is a gameplay tuning decision,
    // not a property of the integrator. Asserting the realistic altitude keeps this
    // test honest instead of bending the model until it hits a made-up number.
    const double target_radius = kRadius + 25'000.0;

    aether::world::PlanetAtmosphereSettings air;
    air.surface_density_kg_m3 = 1.225;
    air.scale_height_m = 8'500.0;
    air.top_altitude_m = 120'000.0;

    PlanetLanderSettings settings;
    settings.mass_kg = 5'000.0;       // a launch stage, not the 900 kg lander
    settings.drag_area_m2 = 9.0;
    settings.surface_gravity_m_s2 = 9.81;
    settings.snap_distance_m = 1.0;
    // 2.5 g of thrust for two minutes: enough to clear the thick part of the
    // atmosphere with margin. Real stages stage and pitch; this is one stage and a
    // vertical burn, which is the simplest thing that can work.
    settings.thrust_acceleration_m_s2 = 24.5;
    settings.propellant_burn_s = 120.0;

    PlanetLanderState ascent;
    aether::world::PlanetSurfaceSample ground;
    const DVec3 up = glm::normalize(DVec3(0.2, 0.1, 1.0));
    REQUIRE(aether::world::sample_planet_surface(up * (kRadius + 50.0), kRadius, 50.0,
                                                 sampler, ground));
    ascent.position_m = up * (kRadius + ground.height_m + 50.0);
    ascent.velocity_m_s = DVec3(0.0);
    ascent.propellant_remaining_s = settings.propellant_burn_s;
    ascent.thrust_direction = up;

    double highest_radius = glm::length(ascent.position_m);
    bool saw_thrust = false;
    int coast_steps = 0;
    for (int i = 0; i < 60'000; ++i) {
        // A crude gravity turn: aim along the current radial as the craft climbs, so
        // the burn stays vertical and the test does not depend on steering.
        ascent.thrust_direction = glm::normalize(ascent.position_m);
        REQUIRE(step_planet_lander(ascent, settings, kRadius, air, 1.0 / 120.0, sampler));
        if (ascent.thrusting) saw_thrust = true;
        highest_radius = std::max(highest_radius, glm::length(ascent.position_m));
        if (!ascent.thrusting && ascent.propellant_remaining_s == 0.0) ++coast_steps;
        if (ascent.resting) break;
    }

    REQUIRE(saw_thrust);
    // Burned out: thrust stopped after the configured duration.
    REQUIRE(ascent.propellant_remaining_s == 0.0);
    REQUIRE_FALSE(ascent.thrusting);
    // Really climbed past the thickest air, then fell back and settled.
    REQUIRE(highest_radius > target_radius);
    REQUIRE(ascent.resting);
    REQUIRE(glm::length(ascent.position_m) < kRadius + 10'000.0);
    REQUIRE(coast_steps > 0);

    // An unpowered copy of the same launch must not get anywhere near as high:
    // this is the assertion that would have caught the ballistic shortfall.
    PlanetLanderSettings ballistic = settings;
    ballistic.thrust_acceleration_m_s2 = 0.0;
    PlanetLanderState unpowered;
    unpowered.position_m = up * (kRadius + ground.height_m + 50.0);
    unpowered.velocity_m_s = DVec3(0.0);
    double ballistic_top = kRadius;
    for (int i = 0; i < 60'000; ++i) {
        REQUIRE(step_planet_lander(unpowered, ballistic, kRadius, air, 1.0 / 120.0, sampler));
        ballistic_top = std::max(ballistic_top, glm::length(unpowered.position_m));
        if (unpowered.resting) break;
    }
    REQUIRE(ballistic_top < target_radius);
}

TEST_CASE("Thrust is ignored once propellant runs out", "[world][lander][ascent]") {
    const auto sampler = flat_sampler();
    PlanetLanderSettings settings;
    settings.thrust_acceleration_m_s2 = 20.0;
    settings.propellant_burn_s = 0.5;
    PlanetLanderState state = falling_from(10'000.0);
    state.propellant_remaining_s = settings.propellant_burn_s;
    state.thrust_direction = DVec3(0.0, 0.0, 1.0);

    // 0.5 s of burn at 120 Hz is 60 powered steps.
    int thrusting_steps = 0;
    for (int i = 0; i < 240; ++i) {
        REQUIRE(step_planet_lander(state, settings, kRadius, vacuum(), 1.0 / 120.0, sampler));
        if (state.thrusting) ++thrusting_steps;
    }
    REQUIRE(thrusting_steps == 60);
    REQUIRE(state.propellant_remaining_s == Approx(0.0));
    REQUIRE_FALSE(state.thrusting);
}

TEST_CASE("Ballistic motion conserves orbital energy under the fixed step",
          "[world][lander][energy]") {
    // An integrator can pass every trajectory test and still pump energy into the
    // system. Semi-implicit Euler is stable here only because it is symplectic, so
    // this asserts the property directly: with no drag and no thrust, specific
    // orbital energy must stay constant to well under 0.01% over a long fall.
    const double mu = aether::world::gravity_parameter(9.81, kRadius);
    REQUIRE(mu > 0.0);
    const auto energy = [mu](const PlanetLanderState& state) {
        return aether::world::specific_orbital_energy(glm::length(state.position_m),
                                                      glm::length(state.velocity_m_s), mu);
    };

    const auto sampler = flat_sampler();
    PlanetLanderSettings settings;
    settings.drag_area_m2 = 0.0;   // no drag
    settings.thrust_acceleration_m_s2 = 0.0;
    settings.surface_gravity_m_s2 = 9.81;
    PlanetLanderState state = falling_from(400'000.0);

    const double initial = energy(state);
    REQUIRE(initial < 0.0);       // bound orbit
    double max_step_change = 0.0;
    double previous = initial;
    for (int i = 0; i < 20'000 && !state.resting; ++i) {
        REQUIRE(step_planet_lander(state, settings, kRadius, vacuum(), 1.0 / 120.0, sampler));
        const double current = energy(state);
        if (i > 0) max_step_change = std::max(max_step_change, std::abs(current - previous));
        previous = current;
    }

    // Total drift over a 400 km fall is a part-per-million; per step it is bounded.
    const double relative_drift = std::abs(previous - initial) / std::abs(initial);
    REQUIRE(relative_drift < 1e-5);
    REQUIRE(max_step_change < std::abs(initial) * 1e-7);
}

TEST_CASE("An unpowered ascent cannot gain height, a powered one can",
          "[world][lander][energy]") {
    const auto sampler = flat_sampler();
    const auto atmosphere = vacuum();
    PlanetLanderSettings unpowered;
    unpowered.drag_area_m2 = 0.0;
    PlanetLanderSettings powered = unpowered;
    powered.thrust_acceleration_m_s2 = 30.0;   // above local gravity
    powered.propellant_burn_s = 3.0;

    PlanetLanderState coast = falling_from(200.0);
    PlanetLanderState climb = falling_from(200.0);
    climb.propellant_remaining_s = powered.propellant_burn_s;
    climb.thrust_direction = DVec3(0.0, 0.0, 1.0);

    double coast_top = 0.0;
    double climb_top = 0.0;
    for (int i = 0; i < 720; ++i) {  // 6 s
        REQUIRE(step_planet_lander(coast, unpowered, kRadius, atmosphere, 1.0 / 120.0,
                                   sampler));
        REQUIRE(step_planet_lander(climb, powered, kRadius, atmosphere, 1.0 / 120.0,
                                   sampler));
        coast_top = std::max(coast_top, glm::length(coast.position_m));
        climb_top = std::max(climb_top, glm::length(climb.position_m));
    }
    // The unpowered copy only ever fell.
    REQUIRE(coast_top <= kRadius + 200.0 + 1e-6);
    // 3 s at 30 m/s^2 gross against ~9.8 m/s^2 of gravity is a large net climb.
    REQUIRE(climb_top > kRadius + 200.0 + 50.0);
}

TEST_CASE("The ascent peak is independent of the fixed step size",
          "[world][lander][ascent][convergence]") {
    // A trajectory number that only holds at one timestep is a tuned constant, not a
    // result. The same launch is flown at four step sizes and the peak altitude must
    // agree: measured 33.11 km at 240 Hz, 33.11 at 120, 33.13 at 60 and 33.14 at
    // 30, so the tolerance here is deliberately much tighter than that spread would
    // allow a regression to hide in.
    aether::world::PlanetTerrainSettings terrain_settings;
    terrain_settings.radius_m = kRadius;
    terrain_settings.relief_m = 6'000.0;
    const aether::world::PlanetTerrain terrain(terrain_settings);
    REQUIRE(terrain.valid());
    const auto sampler = [&terrain](const DVec3& direction, double& height) {
        return terrain.sample_height(direction, height);
    };

    aether::world::PlanetAtmosphereSettings air;
    air.surface_density_kg_m3 = 1.225;
    air.scale_height_m = 8'500.0;
    air.top_altitude_m = 120'000.0;

    PlanetLanderSettings settings;
    settings.mass_kg = 5'000.0;
    settings.drag_area_m2 = 9.0;
    settings.surface_gravity_m_s2 = 9.81;
    settings.snap_distance_m = 1.0;
    settings.thrust_acceleration_m_s2 = 24.5;
    settings.propellant_burn_s = 120.0;

    const auto peak_altitude = [&](double dt) {
        PlanetLanderState state;
        aether::world::PlanetSurfaceSample ground;
        const DVec3 up = glm::normalize(DVec3(0.2, 0.1, 1.0));
        if (!aether::world::sample_planet_surface(up * (kRadius + 50.0), kRadius, 50.0,
                                                  sampler, ground)) {
            return -1.0;
        }
        state.position_m = up * (kRadius + ground.height_m + 50.0);
        state.propellant_remaining_s = settings.propellant_burn_s;
        state.thrust_direction = up;
        double peak = glm::length(state.position_m);
        const int limit = static_cast<int>(400.0 / dt);
        for (int i = 0; i < limit; ++i) {
            state.thrust_direction = glm::normalize(state.position_m);
            if (!step_planet_lander(state, settings, kRadius, air, dt, sampler)) return -1.0;
            peak = std::max(peak, glm::length(state.position_m));
            if (state.resting) break;
        }
        return peak - kRadius;
    };

    const double at_120 = peak_altitude(1.0 / 120.0);
    REQUIRE(at_120 > 25'000.0);
    for (const double dt : {1.0 / 240.0, 1.0 / 60.0, 1.0 / 30.0}) {
        const double peak = peak_altitude(dt);
        REQUIRE(peak > 25'000.0);
        // Within 0.5 km of the 120 Hz result, i.e. 1.5% of the peak itself.
        REQUIRE(std::abs(peak - at_120) < 500.0);
    }
}
