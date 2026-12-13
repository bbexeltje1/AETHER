#include <Aether/World/CelestialSystem.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>

using Catch::Approx;
using namespace aether;
using namespace aether::world;

namespace {

constexpr f64 kAu = 1.495978707e11;
constexpr f64 kEarthRadius = 6.371e6;
constexpr f64 kMoonRadius = 1.7374e6;
constexpr f64 kMoonOrbit = 3.844e8;

CelestialSystem make_system(f64 moon_orbit = kMoonOrbit) {
    CelestialSystem system;

    CelestialBodyDefinition sun;
    sun.id = 1;
    sun.kind = CelestialBodyKind::Star;
    sun.name = "sol";
    sun.radius_m = 6.96e8;
    sun.relief_m = 0.0;
    sun.rotation_period_s = 2.0e6;
    REQUIRE(system.add_body(sun));

    CelestialBodyDefinition earth;
    earth.id = 2;
    earth.parent = 1;
    earth.kind = CelestialBodyKind::Planet;
    earth.name = "earth";
    earth.radius_m = kEarthRadius;
    earth.relief_m = 9'000.0;
    earth.rotation_axis = DVec3(0.0, 1.0, 0.0);
    earth.rotation_period_s = 86'164.0;
    earth.orbit_radius_m = kAu;
    earth.orbit_period_s = 3.155814976e7;
    earth.orbit_phase_rad = 0.0;
    REQUIRE(system.add_body(earth));

    CelestialBodyDefinition moon;
    moon.id = 3;
    moon.parent = 2;
    moon.kind = CelestialBodyKind::Moon;
    moon.name = "moon";
    moon.radius_m = kMoonRadius;
    moon.relief_m = 9'000.0;
    moon.rotation_axis = DVec3(0.0, 1.0, 0.0);
    moon.tidally_locked = true;
    moon.orbit_radius_m = moon_orbit;
    moon.orbit_period_s = 2.3605915e6;
    REQUIRE(system.add_body(moon));

    return system;
}

}  // namespace

TEST_CASE("Celestial positions resolve analytically at 1 AU", "[world][celestial]") {
    const CelestialSystem system = make_system();

    DVec3 earth(0.0);
    REQUIRE(system.body_position(2, 0.0, earth));
    REQUIRE(glm::distance(earth, DVec3(kAu, 0.0, 0.0)) < 1e-6);

    DVec3 moon(0.0);
    REQUIRE(system.body_position(3, 0.0, moon));
    REQUIRE(glm::length(moon - earth) == Approx(kMoonOrbit).margin(1.0));

    // A quarter of a year later the orbit has advanced a quarter turn in XZ.
    const f64 quarter_year = 3.155814976e7 * 0.25;
    REQUIRE(system.body_position(2, quarter_year, earth));
    REQUIRE(glm::distance(earth, DVec3(0.0, 0.0, kAu)) < 100.0);
}

TEST_CASE("Celestial rotation advances at the sidereal rate", "[world][celestial]") {
    const CelestialSystem system = make_system();
    const f64 quarter_day = 86'164.0 * 0.25;

    // Identity, not garbage: these are output parameters, but if a call ever
    // failed without writing them the test would silently rotate by whatever was
    // on the stack. The compiler warns about exactly that; -Werror would stop CI.
    DQuat orientation(1.0, 0.0, 0.0, 0.0);
    REQUIRE(system.body_orientation(2, quarter_day, orientation));
    // +90 degrees about +Y maps local +X to world -Z.
    const DVec3 x_axis = orientation * DVec3(1.0, 0.0, 0.0);
    REQUIRE(glm::distance(x_axis, DVec3(0.0, 0.0, -1.0)) < 1e-6);
}

TEST_CASE("A tidally locked moon keeps one face toward its planet",
          "[world][celestial]") {
    const CelestialSystem system = make_system();

    for (f64 fraction : {0.0, 0.25, 0.5, 0.75}) {
        const f64 time = 2.3605915e6 * fraction;
        DVec3 moon(0.0);
        DVec3 earth(0.0);
        // Identity, not garbage: these are output parameters, but if a call ever
    // failed without writing them the test would silently rotate by whatever was
    // on the stack. The compiler warns about exactly that; -Werror would stop CI.
    DQuat orientation(1.0, 0.0, 0.0, 0.0);
        REQUIRE(system.body_position(3, time, moon));
        REQUIRE(system.body_position(2, time, earth));
        REQUIRE(system.body_orientation(3, time, orientation));

        const DVec3 toward_parent = glm::normalize(earth - moon);
        const DVec3 local_plus_x = orientation * DVec3(1.0, 0.0, 0.0);
        REQUIRE(glm::dot(local_plus_x, toward_parent) == Approx(1.0).margin(1e-6));
    }
}

TEST_CASE("Sun direction points from a body toward the star", "[world][celestial]") {
    const CelestialSystem system = make_system();
    DVec3 direction(0.0);
    REQUIRE(system.sun_direction(2, 0.0, direction));
    REQUIRE(glm::distance(direction, DVec3(-1.0, 0.0, 0.0)) < 1e-6);

    // The star has no meaningful direction toward itself.
    REQUIRE_FALSE(system.sun_direction(1, 0.0, direction));
}

TEST_CASE("Surface frames place local up along the body normal", "[world][celestial]") {
    const CelestialSystem system = make_system();

    DVec3 body_position(0.0);
    REQUIRE(system.body_position(2, 0.0, body_position));

    LocalFrame frame;
    REQUIRE(system.make_local_frame(2, DVec3(0.0, 0.0, 1.0), 0.0, frame, 2'000.0));
    REQUIRE(frame.valid());
    REQUIRE(frame.rebase_threshold_m == Approx(2'000.0));

    const DVec3 origin = frame.origin.to_meters();
    REQUIRE(glm::distance(origin, body_position) == Approx(kEarthRadius).margin(1.0));
    const DVec3 up = frame.local_direction_to_world(DVec3(0.0, 1.0, 0.0));
    REQUIRE(glm::dot(up, glm::normalize(origin - body_position)) == Approx(1.0).margin(1e-9));
}

TEST_CASE("Double relative positions keep metre precision at 1 AU",
          "[world][celestial][precision]") {
    const CelestialSystem system = make_system(kMoonOrbit + 1.0);
    DVec3 relative(0.0);
    REQUIRE(system.relative_position(3, 2, 0.0, relative));
    REQUIRE(relative.x == Approx(kMoonOrbit + 1.0).margin(1e-4));
    REQUIRE(relative.y == Approx(0.0).margin(1e-4));
    REQUIRE(relative.z == Approx(0.0).margin(1e-4));
}

TEST_CASE("Celestial definitions reject malformed trees and values",
          "[world][celestial][validation]") {
    CelestialSystem system;
    std::string error;

    CelestialBodyDefinition star;
    star.id = 1;
    star.kind = CelestialBodyKind::Star;
    REQUIRE(system.add_body(star, &error));

    REQUIRE_FALSE(system.add_body(star, &error));
    REQUIRE_FALSE(error.empty());

    CelestialBodyDefinition duplicate = star;
    duplicate.id = 1;
    REQUIRE_FALSE(system.add_body(duplicate, &error));

    CelestialBodyDefinition orphan;
    orphan.id = 7;
    orphan.kind = CelestialBodyKind::Planet;
    orphan.parent = 99;
    orphan.orbit_radius_m = 1.0e9;
    orphan.orbit_period_s = 1.0e6;
    REQUIRE_FALSE(system.add_body(orphan, &error));

    CelestialBodyDefinition moon_without_parent;
    moon_without_parent.id = 8;
    moon_without_parent.kind = CelestialBodyKind::Moon;
    REQUIRE_FALSE(system.add_body(moon_without_parent, &error));

    CelestialBodyDefinition intersecting;
    intersecting.id = 9;
    intersecting.kind = CelestialBodyKind::Planet;
    intersecting.parent = 1;
    intersecting.radius_m = star.radius_m;
    intersecting.orbit_radius_m = star.radius_m;
    intersecting.orbit_period_s = 1.0e6;
    REQUIRE_FALSE(system.add_body(intersecting, &error));

    CelestialBodyDefinition bad_axis;
    bad_axis.id = 10;
    bad_axis.kind = CelestialBodyKind::Planet;
    bad_axis.parent = 1;
    bad_axis.rotation_axis = DVec3(0.0);
    bad_axis.orbit_radius_m = 1.0e10;
    bad_axis.orbit_period_s = 1.0e6;
    REQUIRE_FALSE(system.add_body(bad_axis, &error));

    REQUIRE_FALSE(system.state(2, 0.0).has_value());
    REQUIRE_FALSE(system.state(1, std::numeric_limits<f64>::quiet_NaN()).has_value());
    REQUIRE(system.body_count() == 1);
}
