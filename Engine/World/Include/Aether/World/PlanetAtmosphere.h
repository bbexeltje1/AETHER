#pragma once
// AETHER Engine -- planetary atmosphere model.
//
// A body either has no atmosphere (an airless moon) or a thin exponential one. The
// model only needs to answer two questions for gameplay and physics:
//
//   * what is the air density at this altitude, so drag scales correctly;
//   * what drag force does this velocity produce, so a falling craft has a
//     terminal speed instead of accelerating forever.
//
// It is deliberately simple: an isothermal exponential atmosphere. That is less
// accurate than a layered model but it is continuous, monotonic, has a sane
// vacuum limit, and is cheap enough to evaluate per body per frame. Like the
// surface contact helpers it is a pure function in World, with no physics-engine
// or renderer dependency, so it can be tested deterministically and reused by a
// GPU flight model later.
//
// Realistic reference values: Earth sea-level density 1.225 kg/m^3 with a 8 500 m
// scale height; Mars 0.020 kg/m^3 with ~11 100 m. Both are representable here.

#include <Aether/Core/Math.h>

#include <algorithm>
#include <cmath>

namespace aether::world {

/// Exponential atmosphere description. `density_zero` means vacuum.
struct PlanetAtmosphereSettings {
    /// Density at the reference altitude (sea level), in kg/m^3.
    f64 surface_density_kg_m3 = 1.225;
    /// Height over which density falls by a factor of e, in metres.
    f64 scale_height_m = 8'500.0;
    /// Altitude where the exponential is anchored; usually the sea level datum.
    f64 reference_altitude_m = 0.0;
    /// Altitude above which the atmosphere is treated as vacuum, in metres.
    /// The exponential never reaches zero, so a hard cutoff keeps distant objects
    /// free of pointless drag work.
    f64 top_altitude_m = 120'000.0;

    bool vacuum() const { return !(surface_density_kg_m3 > 0.0); }
};

/// True when the settings can be evaluated. A vacuum atmosphere is valid: it just
/// removes drag, which is what an airless moon needs.
inline bool valid_atmosphere(const PlanetAtmosphereSettings& settings) {
    return std::isfinite(settings.surface_density_kg_m3) &&
           settings.surface_density_kg_m3 >= 0.0 &&
           std::isfinite(settings.scale_height_m) && settings.scale_height_m > 0.0 &&
           std::isfinite(settings.reference_altitude_m) &&
           std::isfinite(settings.top_altitude_m) &&
           settings.top_altitude_m > settings.reference_altitude_m;
}

/// Air density at `altitude_m`, in kg/m^3. Returns 0 above the atmosphere top and
/// for a vacuum body; never returns a negative or non-finite value.
inline f64 atmosphere_density(f64 altitude_m, const PlanetAtmosphereSettings& settings) {
    if (!valid_atmosphere(settings)) return 0.0;
    if (!std::isfinite(altitude_m)) return 0.0;
    if (altitude_m >= settings.top_altitude_m) return 0.0;
    if (settings.vacuum()) return 0.0;
    // Below the reference altitude the exponential would grow without bound; a
    // craft under the datum should see at most the surface density.
    const f64 height = std::max(0.0, altitude_m - settings.reference_altitude_m);
    const f64 density =
        settings.surface_density_kg_m3 * std::exp(-height / settings.scale_height_m);
    if (!std::isfinite(density) || density < 0.0) return 0.0;
    return std::min(density, settings.surface_density_kg_m3);
}

/// Aerodynamic drag force on a body moving at `velocity_m_s` relative to the air.
///
/// F = -0.5 * rho * Cd * A * |v| * v
///
/// The quadratic form is what gives a falling craft a terminal velocity rather than
/// runaway acceleration. Returns a zero vector for zero density, which is the
/// vacuum path.
inline DVec3 aerodynamic_drag_force(const DVec3& velocity_m_s, f64 density_kg_m3,
                                    f64 drag_coefficient, f64 area_m2) {
    if (!aether::is_finite(velocity_m_s) || !std::isfinite(density_kg_m3) ||
        !std::isfinite(drag_coefficient) || !std::isfinite(area_m2)) {
        return DVec3(0.0);
    }
    if (!(density_kg_m3 > 0.0) || !(drag_coefficient > 0.0) || !(area_m2 > 0.0)) {
        return DVec3(0.0);
    }
    const f64 speed2 = glm::length2(velocity_m_s);
    if (!(speed2 > 0.0) || !std::isfinite(speed2)) return DVec3(0.0);
    const f64 speed = std::sqrt(speed2);
    const f64 magnitude = 0.5 * density_kg_m3 * drag_coefficient * area_m2 * speed2;
    if (!std::isfinite(magnitude)) return DVec3(0.0);
    return -(velocity_m_s / speed) * magnitude;
}

/// Terminal speed of a falling body: the speed where drag equals weight.
///
/// v_t = sqrt(2 * m * g / (rho * Cd * A))
///
/// Returns 0 when there is no drag (vacuum), which callers should read as "no
/// terminal velocity - it keeps accelerating".
inline f64 terminal_velocity(f64 mass_kg, f64 gravity_m_s2, f64 density_kg_m3,
                             f64 drag_coefficient, f64 area_m2) {
    if (!std::isfinite(mass_kg) || !std::isfinite(gravity_m_s2) ||
        !std::isfinite(density_kg_m3) || !std::isfinite(drag_coefficient) ||
        !std::isfinite(area_m2)) {
        return 0.0;
    }
    if (!(mass_kg > 0.0) || !(gravity_m_s2 > 0.0) || !(density_kg_m3 > 0.0) ||
        !(drag_coefficient > 0.0) || !(area_m2 > 0.0)) {
        return 0.0;
    }
    const f64 value = 2.0 * mass_kg * gravity_m_s2 / (density_kg_m3 * drag_coefficient * area_m2);
    if (!std::isfinite(value) || value <= 0.0) return 0.0;
    return std::sqrt(value);
}

/// Effective ballistic coefficient m / (Cd * A), in kg/m^2. A single number that
/// flight tuning can expose directly; drag force is 0.5 * rho * |v|^2 / beta
/// along -v.
inline f64 ballistic_coefficient(f64 mass_kg, f64 drag_coefficient, f64 area_m2) {
    if (!std::isfinite(mass_kg) || !std::isfinite(drag_coefficient) ||
        !std::isfinite(area_m2)) {
        return 0.0;
    }
    const f64 denominator = drag_coefficient * area_m2;
    if (!(mass_kg > 0.0) || !(denominator > 0.0)) return 0.0;
    return mass_kg / denominator;
}

} // namespace aether::world
