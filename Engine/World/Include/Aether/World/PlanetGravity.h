#pragma once
// AETHER Engine -- gravity field and orbital-speed helpers for one body.
//
// `CelestialSystem` deliberately models orbits analytically (position is a pure
// function of time), so nothing here integrates a trajectory. What gameplay and
// flight still need is the local gravity field and the handful of speeds derived
// from it: the speed that keeps a circular orbit, the speed that escapes, and the
// delta-v required to climb from one altitude to another.
//
// Conventions: `mu_m3_s2` is the standard gravitational parameter GM. A body's own
// `mu` follows from its surface gravity and radius, mu = g0 * R^2, which is how the
// planetary app derives it from the authored radius. All functions are pure and
// return 0 for invalid input rather than NaN.

#include <Aether/Core/Math.h>

#include <cmath>

namespace aether::world {

/// Standard gravitational parameter from a surface gravity and radius.
inline f64 gravity_parameter(f64 surface_gravity_m_s2, f64 radius_m) {
    if (!std::isfinite(surface_gravity_m_s2) || !std::isfinite(radius_m) ||
        !(surface_gravity_m_s2 > 0.0) || !(radius_m > 0.0)) {
        return 0.0;
    }
    const f64 mu = surface_gravity_m_s2 * radius_m * radius_m;
    return std::isfinite(mu) && mu > 0.0 ? mu : 0.0;
}

/// Local gravitational acceleration at `radius_from_centre_m`, m/s^2, directed
/// towards the body centre. Zero at or beyond infinity and for invalid input.
inline f64 gravity_acceleration(f64 radius_from_centre_m, f64 mu_m3_s2) {
    if (!std::isfinite(radius_from_centre_m) || !std::isfinite(mu_m3_s2) ||
        !(radius_from_centre_m > 0.0) || !(mu_m3_s2 > 0.0)) {
        return 0.0;
    }
    const f64 a = mu_m3_s2 / (radius_from_centre_m * radius_from_centre_m);
    return std::isfinite(a) ? a : 0.0;
}

/// Speed of a circular orbit at `radius_from_centre_m`: sqrt(mu / r).
inline f64 circular_orbit_speed(f64 radius_from_centre_m, f64 mu_m3_s2) {
    if (!std::isfinite(radius_from_centre_m) || !std::isfinite(mu_m3_s2) ||
        !(radius_from_centre_m > 0.0) || !(mu_m3_s2 > 0.0)) {
        return 0.0;
    }
    const f64 v = std::sqrt(mu_m3_s2 / radius_from_centre_m);
    return std::isfinite(v) ? v : 0.0;
}

/// Escape speed at a radius: sqrt(2 mu / r), i.e. sqrt(2) times the circular speed.
inline f64 escape_speed(f64 radius_from_centre_m, f64 mu_m3_s2) {
    return circular_orbit_speed(radius_from_centre_m, mu_m3_s2) * 1.41421356237309504880;
}

/// Surface circular-orbit speed, the "as low as it gets" orbital velocity. Useful
/// as an intuitive reference in a HUD; not a practical orbit.
inline f64 surface_orbit_speed(f64 surface_gravity_m_s2, f64 radius_m) {
    return circular_orbit_speed(radius_m, gravity_parameter(surface_gravity_m_s2, radius_m));
}

/// Specific orbital energy at a radius for a given speed: v^2/2 - mu/r, J/kg.
/// Negative is bound, zero is parabolic, positive is escaping.
inline f64 specific_orbital_energy(f64 radius_from_centre_m, f64 speed_m_s, f64 mu_m3_s2) {
    if (!std::isfinite(radius_from_centre_m) || !std::isfinite(speed_m_s) ||
        !std::isfinite(mu_m3_s2) || !(radius_from_centre_m > 0.0) || !(mu_m3_s2 > 0.0)) {
        return 0.0;
    }
    return 0.5 * speed_m_s * speed_m_s - mu_m3_s2 / radius_from_centre_m;
}

/// Radial (vertical) delta-v needed to coast from `from_radius_m` to
/// `to_radius_m` starting from rest at the lower radius, ignoring atmosphere and
/// thrust losses.
///
/// This is the exact two-point energy solution for radial motion:
///   v^2 = 2 mu (1/r0 - 1/r1)
/// so v = sqrt(2 mu (r1 - r0) / (r0 r1)). It is the minimum the ascent must supply
/// to *reach* the higher radius; arriving with any orbital speed needs more.
inline f64 radial_climb_delta_v(f64 from_radius_m, f64 to_radius_m, f64 mu_m3_s2) {
    if (!std::isfinite(from_radius_m) || !std::isfinite(to_radius_m) ||
        !std::isfinite(mu_m3_s2) || !(from_radius_m > 0.0) || !(mu_m3_s2 > 0.0) ||
        !(to_radius_m >= from_radius_m)) {
        return 0.0;
    }
    if (to_radius_m == from_radius_m) return 0.0;
    const f64 value = 2.0 * mu_m3_s2 * (to_radius_m - from_radius_m) /
                      (from_radius_m * to_radius_m);
    if (!std::isfinite(value) || value < 0.0) return 0.0;
    return std::sqrt(value);
}

/// Altitude at which the circular-orbit speed equals a given horizontal speed, i.e.
/// the radius where a craft flying at `speed_m_s` would be in a circular orbit.
/// Returns 0 when the speed is below the surface circular speed (impossible) and
/// the surface radius when it matches exactly.
inline f64 circular_orbit_radius_for_speed(f64 speed_m_s, f64 mu_m3_s2) {
    if (!std::isfinite(speed_m_s) || !std::isfinite(mu_m3_s2) || !(speed_m_s > 0.0) ||
        !(mu_m3_s2 > 0.0)) {
        return 0.0;
    }
    const f64 r = mu_m3_s2 / (speed_m_s * speed_m_s);
    return std::isfinite(r) && r > 0.0 ? r : 0.0;
}

} // namespace aether::world
