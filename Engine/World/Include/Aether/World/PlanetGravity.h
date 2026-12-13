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

/// Radius at which the circular-orbit speed equals `speed_m_s`, i.e. `mu / v^2`.
///
/// This is pure field algebra and knows nothing about the body's surface: for a
/// slow speed it returns a radius *below* the surface, which is not an orbit. Use
/// `circular_orbit_altitude_for_speed` when the body radius is known. (An earlier
/// draft of this comment claimed it returned 0 for such speeds; it cannot, and a
/// caller relying on that would have been handed an impossible orbit.)
inline f64 circular_orbit_radius_for_speed(f64 speed_m_s, f64 mu_m3_s2) {
    if (!std::isfinite(speed_m_s) || !std::isfinite(mu_m3_s2) || !(speed_m_s > 0.0) ||
        !(mu_m3_s2 > 0.0)) {
        return 0.0;
    }
    const f64 r = mu_m3_s2 / (speed_m_s * speed_m_s);
    return std::isfinite(r) && r > 0.0 ? r : 0.0;
}

/// Altitude above a body of `surface_radius_m` at which a craft moving horizontally
/// at `speed_m_s` would be in a circular orbit. Returns false - leaving `altitude_m`
/// untouched - when the speed is at or below the surface circular speed, because no
/// such orbit exists. The caller must supply the surface radius; without it "below
/// the surface" is not expressible.
inline bool circular_orbit_altitude_for_speed(f64 speed_m_s, f64 surface_radius_m,
                                              f64 mu_m3_s2, f64& altitude_m) {
    if (!std::isfinite(surface_radius_m) || !(surface_radius_m > 0.0)) return false;
    const f64 radius = circular_orbit_radius_for_speed(speed_m_s, mu_m3_s2);
    if (!(radius > surface_radius_m)) return false;
    altitude_m = radius - surface_radius_m;
    return true;
}

/// A two-impulse Hohmann transfer between coplanar circular orbits.
///
/// This is the cheapest transfer between two circular orbits and the standard
/// "what does it cost to get there" answer for gameplay: mission text can quote a
/// number instead of the player guessing. Both burns are prograde; the transfer
/// assumes the orbits are circular and coplanar, which is what `CelestialSystem`
/// models for authored moons anyway.
struct HohmannTransfer {
    /// False when the inputs are invalid (non-positive radii, r1 >= r2, bad mu).
    bool valid = false;
    /// Semi-major axis of the transfer ellipse, metres.
    f64 semi_major_axis_m = 0.0;
    /// Coast time from the first burn to the second, seconds.
    f64 transfer_time_s = 0.0;
    /// Speed at periapsis on the transfer ellipse, m/s.
    f64 periapsis_speed_m_s = 0.0;
    /// Speed at apoapsis on the transfer ellipse, m/s.
    f64 apoapsis_speed_m_s = 0.0;
    /// Prograde burn at `r1` to enter the transfer ellipse, m/s.
    f64 first_burn_m_s = 0.0;
    /// Prograde burn at `r2` to circularise, m/s.
    f64 second_burn_m_s = 0.0;
    /// Sum of both burns, m/s. The number a mission planner budgets.
    f64 total_delta_v_m_s = 0.0;
};

/// Hohmann transfer from a circular orbit at `from_radius_m` to one at
/// `to_radius_m`. Returns an invalid result (`valid == false`) rather than NaN for
/// invalid input, including a degenerate `from == to` with zero delta-v.
inline HohmannTransfer hohmann_transfer(f64 from_radius_m, f64 to_radius_m, f64 mu_m3_s2) {
    HohmannTransfer transfer;
    if (!std::isfinite(from_radius_m) || !std::isfinite(to_radius_m) ||
        !std::isfinite(mu_m3_s2) || !(from_radius_m > 0.0) || !(mu_m3_s2 > 0.0) ||
        !(to_radius_m > from_radius_m)) {
        return transfer;
    }
    const f64 a = 0.5 * (from_radius_m + to_radius_m);
    const f64 v1 = std::sqrt(mu_m3_s2 / from_radius_m);
    const f64 v2 = std::sqrt(mu_m3_s2 / to_radius_m);
    transfer.periapsis_speed_m_s =
        std::sqrt(mu_m3_s2 * (2.0 / from_radius_m - 1.0 / a));
    transfer.apoapsis_speed_m_s =
        std::sqrt(mu_m3_s2 * (2.0 / to_radius_m - 1.0 / a));
    transfer.first_burn_m_s = transfer.periapsis_speed_m_s - v1;
    transfer.second_burn_m_s = v2 - transfer.apoapsis_speed_m_s;
    transfer.total_delta_v_m_s = transfer.first_burn_m_s + transfer.second_burn_m_s;
    transfer.semi_major_axis_m = a;
    transfer.transfer_time_s =
        kPi * std::sqrt(a * a * a / mu_m3_s2);
    if (!std::isfinite(transfer.total_delta_v_m_s) ||
        !std::isfinite(transfer.transfer_time_s)) {
        return HohmannTransfer{};
    }
    transfer.valid = true;
    return transfer;
}

} // namespace aether::world
