#pragma once
// AETHER Engine -- a probe/craft descending onto a planetary surface.
//
// This composes the three pieces that already exist for planetary flight:
//
//   * gravity toward the body centre (`CelestialBodyState::radius_m`),
//   * aerodynamic drag from `PlanetAtmosphere.h`,
//   * ground contact from `PlanetSurfaceContact.h`.
//
// The reason it is a separate, fixed-step struct rather than a few lines in the
// app is determinism: integrating with the raw frame delta makes the trajectory
// depend on the frame rate (a 30 FPS fall and a 240 FPS fall from the same height
// land at different speeds). Everything here advances by an explicit `dt`, so a
// caller with a fixed-step accumulator gets the same result regardless of how the
// elapsed time is chunked.
//
// Body-local double precision throughout, like the rest of World.

#include <Aether/World/PlanetAtmosphere.h>
#include <Aether/World/PlanetSurfaceContact.h>

#include <algorithm>
#include <cmath>

namespace aether::world {

/// Physical description of the falling object. Everything is exposed so flight
/// tuning can change mass/area without touching the integrator.
struct PlanetLanderSettings {
    f64 mass_kg = 900.0;
    f64 drag_coefficient = 1.1;
    f64 drag_area_m2 = 6.0;
    /// Gravity at the body surface, m/s^2. Callers scale it per body; the model
    /// does the inverse-square falloff itself.
    f64 surface_gravity_m_s2 = 9.81;
    /// Ground snapping tolerance used by the contact resolver, metres.
    f64 snap_distance_m = 1.5;
    /// Tangent-basis epsilon for the analytic surface normal, metres.
    f64 normal_epsilon_m = 25.0;
    /// Steepest slope the object can rest on, radians.
    f64 max_slope_radians = 0.9;
    /// Fraction of tangential speed retained per ground step (rolling/contact
    /// friction). 1.0 keeps every bit of speed, 0.0 stops dead on touchdown.
    f64 ground_friction = 0.92;
};

/// Simulation state. Position and velocity are body-local.
struct PlanetLanderState {
    DVec3 position_m{0.0};
    DVec3 velocity_m_s{0.0};
    bool resting = false;
    bool sliding = false;
    /// Dynamic pressure from the last step, Pa. Useful for a HUD and for
    /// deciding when aerodynamic heating/effects should start.
    f64 dynamic_pressure_pa = 0.0;
    /// Air density from the last step, kg/m^3.
    f64 air_density_kg_m3 = 0.0;
    /// Slope under the object from the last sample, radians.
    f64 slope_radians = 0.0;
    /// Total simulated time since construction, seconds.
    f64 elapsed_s = 0.0;
    /// Completed integration steps.
    u64 steps = 0;
};

/// Advances a lander by exactly `dt` seconds.
///
/// Semi-implicit (symplectic) Euler: velocity is updated first, then position.
/// That is stable for a gravity well at the step sizes a game uses and avoids the
/// energy gain of explicit Euler. Drag is applied from the pre-step velocity so a
/// single step can never overshoot to a negative speed.
///
/// Returns false (leaving `state` untouched) for a non-positive or non-finite dt,
/// a body radius of zero, or a surface that cannot be sampled - a silent no-op is
/// worse than a refused step, because it hides a broken sampler.
template <typename SampleHeightFn>
bool step_planet_lander(PlanetLanderState& state, const PlanetLanderSettings& settings,
                        f64 body_radius_m, const PlanetAtmosphereSettings& atmosphere,
                        f64 dt, SampleHeightFn&& sample_height) {
    if (!std::isfinite(dt) || !(dt > 0.0) || !std::isfinite(body_radius_m) ||
        !(body_radius_m > 0.0) || !aether::is_finite(state.position_m) ||
        !aether::is_finite(state.velocity_m_s)) {
        return false;
    }

    const f64 distance = glm::length(state.position_m);
    if (!(distance > 1e-9)) return false;
    const DVec3 up = state.position_m / distance;

    // Sample the ground first: its height is needed for both the altitude used by
    // the atmosphere and for this step's contact decision.
    PlanetSurfaceSample surface;
    if (!sample_planet_surface(state.position_m, body_radius_m, settings.normal_epsilon_m,
                               sample_height, surface)) {
        return false;
    }

    // Gravity: inverse-square from the surface value, using the surface as r0.
    const f64 altitude = std::max(0.0, distance - body_radius_m);
    const f64 scale = body_radius_m / (body_radius_m + altitude);
    const f64 gravity = settings.surface_gravity_m_s2 * scale * scale;

    // Air drag from the current velocity. `atmosphere_density` is clamped and
    // returns zero for a vacuum body, so the same code path covers airless moons.
    const f64 density = atmosphere_density(altitude, atmosphere);
    const DVec3 drag_force = aerodynamic_drag_force(
        state.velocity_m_s, density, settings.drag_coefficient, settings.drag_area_m2);

    DVec3 velocity = state.velocity_m_s;
    velocity -= up * (gravity * dt);
    if (settings.mass_kg > 0.0) velocity += (drag_force / settings.mass_kg) * dt;

    DVec3 position = state.position_m + velocity * dt;

    // Contact. The resolver places the object on the surface and removes only the
    // inward velocity component, so a slide preserves downhill speed.
    PlanetGroundContact contact;
    bool resting = false;
    bool sliding = false;
    if (resolve_planet_ground_contact(position, velocity, body_radius_m,
                                      settings.snap_distance_m, settings.normal_epsilon_m,
                                      settings.max_slope_radians, sample_height, contact)) {
        if (contact.touched) {
            position = contact.position;
            velocity = contact.velocity;
            resting = contact.stood;
            sliding = contact.slid;
            if (resting) {
                velocity *= std::clamp(settings.ground_friction, 0.0, 1.0);
                // Below a visible threshold, stop completely: an object that keeps
                // creeping at 1e-9 m/s never reports as settled.
                if (glm::length2(velocity) < 1e-4) velocity = DVec3(0.0);
            }
        }
    }

    state.position_m = position;
    state.velocity_m_s = velocity;
    state.resting = resting;
    state.sliding = sliding;
    state.slope_radians = surface.slope_radians;
    state.air_density_kg_m3 = density;
    state.dynamic_pressure_pa = 0.5 * density * glm::length2(velocity);
    state.elapsed_s += dt;
    ++state.steps;
    return true;
}

/// Advances by `seconds` using fixed `fixed_dt` steps.
///
/// The remainder is left un-simulated rather than clipped with a variable-length
/// tail step, because a partial step is exactly the frame-rate dependence this
/// header exists to remove. Returns the number of steps taken; stops early and
/// returns the count so far if a step fails.
template <typename SampleHeightFn>
u32 advance_planet_lander(PlanetLanderState& state, const PlanetLanderSettings& settings,
                          f64 body_radius_m, const PlanetAtmosphereSettings& atmosphere,
                          f64 seconds, f64 fixed_dt, SampleHeightFn&& sample_height) {
    if (!std::isfinite(seconds) || !(seconds > 0.0) || !std::isfinite(fixed_dt) ||
        !(fixed_dt > 0.0)) {
        return 0;
    }
    u32 steps = 0;
    f64 remaining = seconds;
    while (remaining >= fixed_dt) {
        if (!step_planet_lander(state, settings, body_radius_m, atmosphere, fixed_dt,
                                sample_height)) {
            break;
        }
        remaining -= fixed_dt;
        ++steps;
    }
    return steps;
}

} // namespace aether::world
