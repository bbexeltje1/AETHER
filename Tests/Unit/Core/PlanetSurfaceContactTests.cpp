// AETHER Engine -- planetary terrain surface contact.
//
// These tests pin the behaviour a craft, character or probe needs before it can
// stand on a planet: a continuous analytic normal, an altitude from a cheap
// sample, and a contact response that stops a fall without eating forward speed.
// Everything is a pure function over a terrain sampler, so it is deterministic
// and needs neither a GPU nor Jolt.
#include <Aether/World/PlanetSurfaceContact.h>
#include <Aether/World/PlanetTerrain.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

using Catch::Approx;
using aether::DVec3;
using aether::world::PlanetGroundContact;
using aether::world::PlanetSurfaceSample;
using aether::world::resolve_planet_ground_contact;
using aether::world::sample_planet_surface;

namespace {

constexpr double kRadius = 6'371'000.0;

// A north-facing ramp: height rises linearly with +Y. The exact analytic normal is
// known, so the central difference can be checked instead of merely "not NaN".
double ramp_height(double gradient) {
    return gradient;
}

auto flat_sampler() {
    return [](const DVec3&, double& height) {
        height = 0.0;
        return true;
    };
}

} // namespace

TEST_CASE("Surface sampling reports altitude and an analytic normal on flat ground",
          "[world][terrain][contact]") {
    const auto flat = flat_sampler();
    // 100 m above a 100 m epsilon: altitude must be that 100 m, normal radial.
    const DVec3 point = DVec3(0.0, 0.0, 1.0) * (kRadius + 100.0);
    PlanetSurfaceSample sample;
    REQUIRE(sample_planet_surface(point, kRadius, 100.0, flat, sample));
    REQUIRE(sample.valid);
    REQUIRE(sample.height_m == Approx(0.0));
    REQUIRE(sample.altitude_m == Approx(100.0).margin(1e-6));
    REQUIRE(glm::length(sample.normal) == Approx(1.0).margin(1e-12));
    REQUIRE(glm::dot(sample.normal, sample.up) == Approx(1.0).margin(1e-12));
    REQUIRE(sample.slope_radians == Approx(0.0).margin(1e-9));
}

TEST_CASE("Analytic normal matches the ramp's true gradient", "[world][terrain][contact]") {
    // h = gradient * y, so dh/dnorth = gradient and the normal tilts by atan(g).
    const double gradient = 0.5;
    const auto ramp = [gradient](const DVec3& direction, double& height) {
        const double length = glm::length(direction);
        if (!(length > 1e-12)) return false;
        height = ramp_height(gradient) * (direction.y / length) * kRadius;
        return true;
    };
    PlanetSurfaceSample sample;
    REQUIRE(sample_planet_surface(DVec3(0.0, 0.0, kRadius), kRadius, 10.0, ramp, sample));
    const double expected_slope = std::atan(gradient);
    REQUIRE(sample.slope_radians == Approx(expected_slope).margin(1e-4));
    // Tilt is towards -Y for ground that rises towards +Y.
    REQUIRE(sample.normal.y < 0.0);
    REQUIRE(glm::dot(sample.normal, sample.up) > 0.0);
}

TEST_CASE("Contact stops a fall and keeps forward speed", "[world][terrain][contact]") {
    const auto flat = flat_sampler();
    const DVec3 point = DVec3(0.0, 0.0, 1.0) * (kRadius + 1.0);
    // Falling at 9 m/s while walking at 4 m/s across the surface.
    const DVec3 velocity(4.0, 0.0, -9.0);
    PlanetGroundContact contact;
    REQUIRE(resolve_planet_ground_contact(point, velocity, kRadius, 2.0, 100.0,
                                          0.9, flat, contact));
    REQUIRE(contact.touched);
    REQUIRE(contact.stood);
    REQUIRE_FALSE(contact.slid);
    // Placed exactly on the ground.
    REQUIRE(glm::length(contact.position) == Approx(kRadius).margin(1e-6));
    // The inward (radial) component is gone; the tangential 4 m/s remains.
    REQUIRE(contact.velocity.x == Approx(4.0).margin(1e-9));
    REQUIRE(std::abs(contact.velocity.z) < 0.05);
}

TEST_CASE("Well above the ground nothing is modified", "[world][terrain][contact]") {
    const auto flat = flat_sampler();
    const DVec3 point = DVec3(0.0, 0.0, 1.0) * (kRadius + 50.0);
    const DVec3 velocity(1.0, 2.0, -3.0);
    PlanetGroundContact contact;
    REQUIRE(resolve_planet_ground_contact(point, velocity, kRadius, 2.0, 100.0, 0.9, flat,
                                          contact));
    REQUIRE_FALSE(contact.touched);
    REQUIRE(contact.position.z == Approx(point.z));
    REQUIRE(contact.velocity.z == Approx(-3.0));
}

TEST_CASE("A slope steeper than the limit slides but is still lifted out of the ground",
          "[world][terrain][contact]") {
    // 60 degree ramp: steeper than a 45 degree limit, shallower than a wall.
    const double gradient = std::tan(60.0 * 3.14159265358979323846 / 180.0);
    const auto ramp = [gradient](const DVec3& direction, double& height) {
        const double length = glm::length(direction);
        if (!(length > 1e-12)) return false;
        height = gradient * (direction.y / length) * kRadius;
        return true;
    };
    const DVec3 point = DVec3(0.0, 0.0, 1.0) * kRadius;
    const DVec3 velocity(0.0, 0.0, -5.0);
    const double limit = 45.0 * 3.14159265358979323846 / 180.0;
    PlanetGroundContact contact;
    REQUIRE(resolve_planet_ground_contact(point, velocity, kRadius, 2.0, 10.0, limit, ramp,
                                          contact));
    REQUIRE(contact.touched);
    REQUIRE(contact.slid);
    REQUIRE_FALSE(contact.stood);
    // Never left under the surface.
    REQUIRE(glm::length(contact.position) >= kRadius);
}

TEST_CASE("Surface sampling and contact reject unusable input", "[world][terrain][contact]") {
    const auto flat = flat_sampler();
    const auto failing = [](const DVec3&, double&) { return false; };
    PlanetSurfaceSample sample;
    REQUIRE_FALSE(sample_planet_surface(DVec3(0.0), kRadius, 100.0, flat, sample));
    REQUIRE_FALSE(sample_planet_surface(DVec3(0.0, 0.0, 1.0), 0.0, 100.0, flat, sample));
    REQUIRE_FALSE(sample_planet_surface(DVec3(0.0, 0.0, 1.0), kRadius, 0.0, flat, sample));
    REQUIRE_FALSE(sample_planet_surface(
        DVec3(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), kRadius, 100.0, flat,
        sample));
    REQUIRE_FALSE(sample_planet_surface(DVec3(0.0, 0.0, 1.0), kRadius, 100.0, failing, sample));

    PlanetGroundContact contact;
    REQUIRE_FALSE(resolve_planet_ground_contact(
        DVec3(0.0, 0.0, 1.0), DVec3(0.0), kRadius, -1.0, 100.0, 0.9, flat, contact));
    REQUIRE_FALSE(resolve_planet_ground_contact(
        DVec3(0.0, 0.0, 1.0), DVec3(0.0), kRadius, 2.0, 100.0, 2.0, flat, contact));
    REQUIRE_FALSE(resolve_planet_ground_contact(
        DVec3(0.0, 0.0, 1.0),
        DVec3(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), kRadius, 2.0, 100.0, 0.9,
        flat, contact));
}

TEST_CASE("A falling probe settles on real terrain and stays there", "[world][terrain][contact]") {
    // Integration-style check: a point falls under constant gravity onto the
    // deterministic terrain, and the contact resolver has to bring it to rest
    // instead of letting it sink or oscillate.
    aether::world::PlanetTerrainSettings settings;
    settings.radius_m = 1'737'400.0; // Moon-sized, so a fall is survivable.
    settings.relief_m = 9'000.0;
    const aether::world::PlanetTerrain terrain(settings);
    REQUIRE(terrain.valid());
    const auto sampler = [&terrain](const DVec3& direction, double& height) {
        return terrain.sample_height(direction, height);
    };

    const double gravity = 1.62;
    const double dt = 1.0 / 120.0;
    DVec3 position = DVec3(0.0, 0.0, 1.0) * (settings.radius_m + 400.0);
    DVec3 velocity(0.0);
    double lowest_altitude = std::numeric_limits<double>::infinity();
    bool ever_touched = false;

    for (int step = 0; step < 1200; ++step) {
        velocity.z -= gravity * dt;
        position += velocity * dt;
        PlanetGroundContact contact;
        REQUIRE(resolve_planet_ground_contact(position, velocity, settings.radius_m, 1.5,
                                              60.0, 1.0, sampler, contact));
        if (contact.touched) ever_touched = true;
        if (contact.stood) {
            position = contact.position;
            velocity = contact.velocity;
        } else if (contact.touched) {
            // Too steep: lifted out but still moving downhill.
            position = contact.position;
        }
        PlanetSurfaceSample surface;
        if (sample_planet_surface(position, settings.radius_m, 60.0, sampler, surface)) {
            lowest_altitude = std::min(lowest_altitude, surface.altitude_m);
        }
    }

    REQUIRE(ever_touched);
    // The resolver never lets the probe sink more than a snap distance below the
    // surface, and it must have come to rest above it.
    REQUIRE(lowest_altitude >= -1.5 - 1e-6);
    PlanetSurfaceSample resting;
    REQUIRE(sample_planet_surface(position, settings.radius_m, 60.0, sampler, resting));
    REQUIRE(resting.altitude_m >= -1.5 - 1e-6);
    // Settled, not falling: the radial velocity has been removed.
    REQUIRE(glm::dot(velocity, resting.up) > -0.5);
}
