// AETHER Engine -- gravity field and orbital speeds.
//
// Gate 5's acceptance criterion is a complete space-to-surface-to-space route, so
// the numbers that decide whether a route exists must be correct and testable
// without a GPU. These use Earth's canonical values, which are known to four
// significant figures, rather than asserting whatever the code happens to return.
#include <Aether/World/PlanetGravity.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

using Catch::Approx;
using aether::world::circular_orbit_radius_for_speed;
using aether::world::circular_orbit_speed;
using aether::world::escape_speed;
using aether::world::gravity_acceleration;
using aether::world::gravity_parameter;
using aether::world::radial_climb_delta_v;
using aether::world::specific_orbital_energy;
using aether::world::surface_orbit_speed;

namespace {
constexpr double kEarthRadius = 6'371'000.0;
constexpr double kEarthG0 = 9.80665;
constexpr double kEarthMu = 3.986004418e14; // GM of Earth, m^3/s^2
} // namespace

TEST_CASE("Gravity parameter matches Earth's published GM", "[world][gravity]") {
    const double mu = gravity_parameter(kEarthG0, kEarthRadius);
    // g0*R^2 lands within a fraction of a percent of the published GM. The two
    // differ only because Earth's g0 is quoted for a 45-degree latitude datum while
    // GM is the absolute mass constant; a spherical body model cannot resolve that.
    REQUIRE(mu == Approx(kEarthMu).epsilon(0.002));
    REQUIRE(gravity_parameter(0.0, kEarthRadius) == 0.0);
    REQUIRE(gravity_parameter(kEarthG0, 0.0) == 0.0);
    REQUIRE(gravity_parameter(-1.0, kEarthRadius) == 0.0);
    REQUIRE(gravity_parameter(kEarthG0, std::numeric_limits<double>::quiet_NaN()) == 0.0);
}

TEST_CASE("Surface gravity and inverse-square falloff", "[world][gravity]") {
    const double mu = kEarthMu;
    // Same datum-sphere caveat as above: within 0.2%, and exactly inverse-square.
    REQUIRE(gravity_acceleration(kEarthRadius, mu) ==
            Approx(kEarthG0).epsilon(0.002));
    // At two radii it is a quarter; at three, a ninth.
    REQUIRE(gravity_acceleration(2.0 * kEarthRadius, mu) ==
            Approx(gravity_acceleration(kEarthRadius, mu) / 4.0).margin(1e-12));
    REQUIRE(gravity_acceleration(3.0 * kEarthRadius, mu) ==
            Approx(gravity_acceleration(kEarthRadius, mu) / 9.0).margin(1e-12));
    REQUIRE(gravity_acceleration(0.0, mu) == 0.0);
    REQUIRE(gravity_acceleration(kEarthRadius, 0.0) == 0.0);
}

TEST_CASE("Circular and escape speeds match the textbook values", "[world][gravity]") {
    const double mu = kEarthMu;
    // Low Earth orbit ~7.9 km/s, escape ~11.2 km/s.
    REQUIRE(circular_orbit_speed(kEarthRadius, mu) == Approx(7'910.0).epsilon(0.01));
    REQUIRE(escape_speed(kEarthRadius, mu) == Approx(11'190.0).epsilon(0.01));
    // Escape is exactly sqrt(2) times circular at the same radius.
    REQUIRE(escape_speed(kEarthRadius, mu) ==
            Approx(circular_orbit_speed(kEarthRadius, mu) * std::sqrt(2.0)).margin(1e-9));
    // Geostationary altitude: circular speed at 42 164 km is ~3.07 km/s.
    REQUIRE(circular_orbit_speed(42'164'000.0, mu) == Approx(3'074.0).epsilon(0.01));
    // surface_orbit_speed is the same thing at the datum.
    // surface_orbit_speed derives mu from g0*R^2, so it agrees with the same
    // computation to within the datum-sphere difference above.
    REQUIRE(surface_orbit_speed(kEarthG0, kEarthRadius) ==
            Approx(circular_orbit_speed(kEarthRadius, mu)).epsilon(0.002));

    REQUIRE(circular_orbit_speed(0.0, mu) == 0.0);
    REQUIRE(circular_orbit_speed(kEarthRadius, -1.0) == 0.0);
}

TEST_CASE("Specific orbital energy classifies the trajectory", "[world][gravity]") {
    const double mu = kEarthMu;
    const double v_circular = circular_orbit_speed(kEarthRadius, mu);
    // A circular orbit is bound: negative energy.
    REQUIRE(specific_orbital_energy(kEarthRadius, v_circular, mu) < 0.0);
    // Exactly escape speed is parabolic: zero energy.
    REQUIRE(specific_orbital_energy(kEarthRadius, escape_speed(kEarthRadius, mu), mu) ==
            Approx(0.0).margin(1e-6));
    // Faster than escape is hyperbolic: positive energy.
    REQUIRE(specific_orbital_energy(kEarthRadius, escape_speed(kEarthRadius, mu) * 1.1, mu) >
            0.0);
    REQUIRE(specific_orbital_energy(0.0, 100.0, mu) == 0.0);
}

TEST_CASE("Radial climb delta-v matches the energy solution", "[world][gravity]") {
    const double mu = kEarthMu;
    // Climbing one kilometre from the surface at 1 g needs ~140 m/s of radial
    // speed: sqrt(2 * g * h) with the local g.
    const double climb = radial_climb_delta_v(kEarthRadius, kEarthRadius + 1'000.0, mu);
    REQUIRE(climb ==
            Approx(std::sqrt(2.0 * gravity_acceleration(kEarthRadius, mu) * 1'000.0))
                .epsilon(0.01));
    // No change of radius means no delta-v.
    REQUIRE(radial_climb_delta_v(kEarthRadius, kEarthRadius, mu) == 0.0);
    // Descending is not a climb.
    REQUIRE(radial_climb_delta_v(kEarthRadius, kEarthRadius * 0.5, mu) == 0.0);
    // Monotonic in altitude.
    double previous = 0.0;
    for (double altitude = 100.0; altitude < 2'000'000.0; altitude *= 2.0) {
        const double dv = radial_climb_delta_v(kEarthRadius, kEarthRadius + altitude, mu);
        REQUIRE(dv > previous);
        previous = dv;
    }
    // Leaving the well entirely approaches escape speed.
    REQUIRE(radial_climb_delta_v(kEarthRadius, kEarthRadius * 1.0e6, mu) ==
            Approx(escape_speed(kEarthRadius, mu)).epsilon(0.001));
}

TEST_CASE("A climb to orbit altitude is achievable with a known speed budget",
          "[world][gravity]") {
    // Concrete Gate 5 check: from the surface to a 200 km orbit.
    const double mu = kEarthMu;
    const double orbit_radius = kEarthRadius + 200'000.0;
    const double climb = radial_climb_delta_v(kEarthRadius, orbit_radius, mu);
    const double orbital = circular_orbit_speed(orbit_radius, mu);

    // Climbing 200 km costs ~2 km/s of radial speed, and the orbital speed there
    // is ~7.8 km/s. The classic "~9.4 km/s to LEO" figure is the sum minus the
    // rotation bonus, so a budget of twice the sum must be conservative.
    REQUIRE(climb == Approx(1'980.0).epsilon(0.02));
    REQUIRE(orbital == Approx(7'784.0).epsilon(0.01));
    REQUIRE(climb + orbital < 10'000.0);

    // The speed that would hold a circular orbit at the surface is higher than at
    // 200 km, which is why a launch is easier the higher it gets.
    REQUIRE(circular_orbit_speed(kEarthRadius, mu) > orbital);

    // Inverse helper: the radius a given speed orbits at.
    REQUIRE(circular_orbit_radius_for_speed(orbital, mu) == Approx(orbit_radius).margin(1.0));
    REQUIRE(circular_orbit_radius_for_speed(0.0, mu) == 0.0);
    REQUIRE(circular_orbit_radius_for_speed(orbital, 0.0) == 0.0);
}

TEST_CASE("A Hohmann transfer to geostationary orbit matches the textbook budget",
          "[world][gravity][hohmann]") {
    const double mu = aether::world::gravity_parameter(9.81, 6'371'000.0);
    const double leo = 6'371'000.0 + 200'000.0;
    const double gso = 42'164'000.0;

    const auto transfer = aether::world::hohmann_transfer(leo, gso, mu);
    REQUIRE(transfer.valid);
    // LEO -> GSO is about 3.9 km/s of delta-v, split roughly 2.4 + 1.5 km/s.
    REQUIRE(transfer.total_delta_v_m_s > 3'800.0);
    REQUIRE(transfer.total_delta_v_m_s < 4'000.0);
    REQUIRE(transfer.first_burn_m_s > transfer.second_burn_m_s);
    REQUIRE(transfer.first_burn_m_s == Approx(transfer.total_delta_v_m_s -
                                              transfer.second_burn_m_s));
    // The transfer ellipse is slower at apoapsis than the target circular speed,
    // which is why the second burn must be prograde.
    REQUIRE(transfer.periapsis_speed_m_s > transfer.apoapsis_speed_m_s);
    const double target_speed = aether::world::circular_orbit_speed(gso, mu);
    REQUIRE(transfer.apoapsis_speed_m_s < target_speed);
    // Semi-major axis is the mean of the two radii.
    REQUIRE(transfer.semi_major_axis_m == Approx(0.5 * (leo + gso)));
    // A GEO transfer takes about 5.25 hours (half the 24 h period, roughly).
    REQUIRE(transfer.transfer_time_s == Approx(19'000.0).margin(1'000.0));
}

TEST_CASE("Hohmann transfers reject bad geometry instead of returning NaN",
          "[world][gravity][hohmann]") {
    const double mu = aether::world::gravity_parameter(9.81, 6'371'000.0);
    // Descending transfers are the same problem with the burn signs flipped; the
    // helper deliberately handles the ascending case only, so it must say so.
    REQUIRE_FALSE(aether::world::hohmann_transfer(42'164'000.0, 6'571'000.0, mu).valid);
    REQUIRE_FALSE(aether::world::hohmann_transfer(6'571'000.0, 6'571'000.0, mu).valid);
    REQUIRE_FALSE(aether::world::hohmann_transfer(0.0, 6'571'000.0, mu).valid);
    REQUIRE_FALSE(aether::world::hohmann_transfer(6'571'000.0, 42'164'000.0, 0.0).valid);

    // A small raise costs far less than a large one: the cost is not linear.
    const auto small = aether::world::hohmann_transfer(6'571'000.0, 6'671'000.0, mu);
    const auto large = aether::world::hohmann_transfer(6'571'000.0, 42'164'000.0, mu);
    REQUIRE(small.valid);
    REQUIRE(large.valid);
    REQUIRE(small.total_delta_v_m_s < large.total_delta_v_m_s);
}

TEST_CASE("A circular orbit altitude is reported only when one exists",
          "[world][gravity][orbit]") {
    const double radius = 6'371'000.0;
    const double mu = aether::world::gravity_parameter(9.81, radius);

    // The raw radius form is pure algebra. A speed at or above escape speed demands
    // a radius at or below the surface, which is not an orbit - and the raw form
    // happily returns it, which is exactly why the altitude form exists.
    const double escape = aether::world::escape_speed(radius, mu);
    REQUIRE(aether::world::circular_orbit_radius_for_speed(escape, mu) < radius);

    // The surface-aware form refuses any speed whose orbit would be underground.
    double altitude = -12345.0;
    REQUIRE_FALSE(
        aether::world::circular_orbit_altitude_for_speed(escape, radius, mu, altitude));
    REQUIRE(altitude == -12345.0);  // untouched on failure

    // Exactly the surface circular speed is not an orbit either: zero altitude is
    // grazing terrain, so it must be rejected rather than reported as 0 m.
    const double surface_speed = aether::world::circular_orbit_speed(radius, mu);
    REQUIRE_FALSE(
        aether::world::circular_orbit_altitude_for_speed(surface_speed, radius, mu, altitude));

    // A real orbit round-trips against the radius-based speed formula.
    const double target_altitude = 400'000.0;
    const double speed =
        aether::world::circular_orbit_speed(radius + target_altitude, mu);
    REQUIRE(aether::world::circular_orbit_altitude_for_speed(speed, radius, mu, altitude));
    REQUIRE(altitude == Approx(target_altitude).epsilon(1e-9));
}
