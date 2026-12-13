// AETHER Engine -- atmosphere model.
//
// The model exists so a craft falling toward a planet with air reaches a terminal
// speed while the same craft over an airless moon keeps accelerating. These tests
// pin the analytic properties (monotonic decay, vacuum limit, quadratic drag) and
// integrate a fall to prove a real terminal velocity is reached.
#include <Aether/World/PlanetAtmosphere.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

using Catch::Approx;
using aether::DVec3;
using aether::world::aerodynamic_drag_force;
using aether::world::atmosphere_density;
using aether::world::ballistic_coefficient;
using aether::world::PlanetAtmosphereSettings;
using aether::world::terminal_velocity;
using aether::world::valid_atmosphere;

namespace {

PlanetAtmosphereSettings earth_like() {
    PlanetAtmosphereSettings settings;
    settings.surface_density_kg_m3 = 1.225;
    settings.scale_height_m = 8'500.0;
    settings.top_altitude_m = 120'000.0;
    return settings;
}

PlanetAtmosphereSettings vacuum_like() {
    PlanetAtmosphereSettings settings;
    settings.surface_density_kg_m3 = 0.0;
    return settings;
}

} // namespace

TEST_CASE("Density decays exponentially from the surface", "[world][atmosphere]") {
    const auto air = earth_like();
    REQUIRE(valid_atmosphere(air));
    REQUIRE(atmosphere_density(0.0, air) == Approx(1.225));
    // One scale height up: 1/e of the surface density.
    REQUIRE(atmosphere_density(8'500.0, air) == Approx(1.225 / std::exp(1.0)).margin(1e-12));
    REQUIRE(atmosphere_density(17'000.0, air) ==
            Approx(1.225 / (std::exp(1.0) * std::exp(1.0))).margin(1e-12));

    // Monotonic, never negative, never above the surface value.
    double previous = atmosphere_density(0.0, air);
    for (double altitude = 100.0; altitude <= 120'000.0; altitude += 500.0) {
        const double density = atmosphere_density(altitude, air);
        REQUIRE(density >= 0.0);
        REQUIRE(density <= previous + 1e-15);
        previous = density;
    }
    // Hard cutoff: above the top there is no air at all.
    REQUIRE(atmosphere_density(120'000.0, air) == 0.0);
    REQUIRE(atmosphere_density(1'000'000.0, air) == 0.0);
    // Under the datum the density is clamped, not extrapolated upwards.
    REQUIRE(atmosphere_density(-2'000.0, air) == Approx(1.225));
}

TEST_CASE("A vacuum body has no density and no drag", "[world][atmosphere]") {
    const auto vacuum = vacuum_like();
    REQUIRE(valid_atmosphere(vacuum));
    REQUIRE(atmosphere_density(0.0, vacuum) == 0.0);
    REQUIRE(atmosphere_density(1'000.0, vacuum) == 0.0);
    const DVec3 force = aerodynamic_drag_force(DVec3(0.0, 0.0, -100.0), 0.0, 1.0, 10.0);
    REQUIRE(glm::length(force) == 0.0);
    REQUIRE(terminal_velocity(900.0, 9.81, 0.0, 1.0, 10.0) == 0.0);
}

TEST_CASE("Drag opposes the velocity and scales with density and speed squared",
          "[world][atmosphere]") {
    const auto air = earth_like();
    const DVec3 falling(0.0, 0.0, -80.0);
    const double rho = atmosphere_density(0.0, air);
    const DVec3 drag = aerodynamic_drag_force(falling, rho, 1.0, 4.0);
    REQUIRE(drag.z > 0.0);                        // pushes back, i.e. upwards
    REQUIRE(drag.x == Approx(0.0));
    REQUIRE(drag.y == Approx(0.0));

    // 0.5 * rho * Cd * A * v^2 at 80 m/s.
    const double expected = 0.5 * rho * 1.0 * 4.0 * 80.0 * 80.0;
    REQUIRE(glm::length(drag) == Approx(expected).margin(1e-9));

    // Same velocity at twice the density is twice the force; twice the speed is
    // four times the force (quadratic law).
    const DVec3 double_density = aerodynamic_drag_force(falling, rho * 2.0, 1.0, 4.0);
    REQUIRE(glm::length(double_density) == Approx(expected * 2.0).margin(1e-9));
    const DVec3 double_speed = aerodynamic_drag_force(DVec3(0.0, 0.0, -160.0), rho, 1.0, 4.0);
    REQUIRE(glm::length(double_speed) == Approx(expected * 4.0).margin(1e-9));

    // Zero velocity has no drag, and degenerate inputs return zero rather than NaN.
    REQUIRE(glm::length(aerodynamic_drag_force(DVec3(0.0), rho, 1.0, 4.0)) == 0.0);
    REQUIRE(glm::length(aerodynamic_drag_force(falling, rho, 0.0, 4.0)) == 0.0);
    REQUIRE(glm::length(aerodynamic_drag_force(falling, rho, 1.0, 0.0)) == 0.0);
    REQUIRE(glm::length(aerodynamic_drag_force(
                DVec3(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), rho, 1.0, 4.0)) ==
            0.0);
}

TEST_CASE("Terminal velocity matches the analytic value", "[world][atmosphere]") {
    const auto air = earth_like();
    const double rho = atmosphere_density(0.0, air);
    const double mass = 900.0;
    const double gravity = 9.81;
    const double cd = 1.1;
    const double area = 4.0;
    const double expected = std::sqrt(2.0 * mass * gravity / (rho * cd * area));
    REQUIRE(terminal_velocity(mass, gravity, rho, cd, area) == Approx(expected).margin(1e-9));

    // Ballistic coefficient is m / (Cd * A) and is consistent with the same inputs.
    REQUIRE(ballistic_coefficient(mass, cd, area) == Approx(mass / (cd * area)).margin(1e-12));
    REQUIRE(ballistic_coefficient(0.0, cd, area) == 0.0);
    REQUIRE(ballistic_coefficient(mass, 0.0, area) == 0.0);
}

TEST_CASE("A falling craft converges to terminal velocity in air but never in vacuum",
          "[world][atmosphere]") {
    const double mass = 900.0;
    const double gravity = 9.81;
    const double cd = 1.1;
    const double area = 4.0;
    const double dt = 1.0 / 120.0;
    const double rho_surface = atmosphere_density(0.0, earth_like());
    const double expected_terminal = terminal_velocity(mass, gravity, rho_surface, cd, area);

    // Holding the density fixed isolates the drag law: a quadratic drag term with a
    // constant coefficient converges to exactly the analytic terminal velocity.
    double speed = 0.0;
    for (int step = 0; step < 6'000; ++step) {
        const double drag = 0.5 * rho_surface * cd * area * speed * speed;
        speed += (gravity - drag / mass) * dt;
    }
    REQUIRE(speed == Approx(expected_terminal).epsilon(0.01));

    // Falling through a decaying atmosphere from 8 km cannot exceed the surface
    // terminal velocity by much, and is far slower than the same fall in vacuum.
    const auto fall_from = [&](const PlanetAtmosphereSettings& atmosphere) {
        double falling_speed = 0.0;
        double altitude = 8'000.0;
        for (int step = 0; step < 3'000 && altitude > 0.0; ++step) {
            const double rho = atmosphere_density(altitude, atmosphere);
            const double drag = 0.5 * rho * cd * area * falling_speed * falling_speed;
            falling_speed += (gravity - drag / mass) * dt;
            altitude -= falling_speed * dt;
        }
        return falling_speed;
    };
    const double air_speed = fall_from(earth_like());
    const double vacuum_speed = fall_from(vacuum_like());
    REQUIRE(air_speed < expected_terminal * 2.0);
    REQUIRE(vacuum_speed > air_speed * 2.0);
}

TEST_CASE("Atmosphere settings are validated", "[world][atmosphere]") {
    REQUIRE(valid_atmosphere(earth_like()));
    REQUIRE(valid_atmosphere(vacuum_like()));

    PlanetAtmosphereSettings bad = earth_like();
    bad.scale_height_m = 0.0;
    REQUIRE_FALSE(valid_atmosphere(bad));
    REQUIRE(atmosphere_density(0.0, bad) == 0.0);  // invalid settings are inert

    bad = earth_like();
    bad.surface_density_kg_m3 = -1.0;
    REQUIRE_FALSE(valid_atmosphere(bad));

    bad = earth_like();
    bad.top_altitude_m = -5.0;
    REQUIRE_FALSE(valid_atmosphere(bad));

    bad = earth_like();
    bad.surface_density_kg_m3 = std::numeric_limits<double>::quiet_NaN();
    REQUIRE_FALSE(valid_atmosphere(bad));
    REQUIRE(atmosphere_density(0.0, bad) == 0.0);
}
