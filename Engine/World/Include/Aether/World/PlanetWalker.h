#pragma once
// AETHER Engine -- walking on a cube-sphere planet.
//
// Why this is not just "a Jolt character"
// --------------------------------------
// Down is not a constant. On a planet, gravity points at the body centre, so the
// player's own up vector is the radial direction and changes as they walk. Jolt's
// CharacterVirtual handles capsules, slopes and stepping but it has no opinion
// about which way is down, so every input has to be rotated into the local frame
// before it is handed over, and the gravity vector has to be re-derived each step.
//
// This header owns exactly that: the local up, the tangential movement plane, the
// gravity magnitude from PlanetGravity, and the jump impulse. It is
// renderer-neutral, and it holds no Jolt types, so its arithmetic is unit-testable
// without a physics world.

#include <Aether/Core/Math.h>
#include <Aether/World/PlanetGravity.h>

#include <cmath>

namespace aether::world {

/// Tuning for a walking character on a planet surface.
struct PlanetWalkerSettings {
    /// Eye height above the feet, metres. The camera sits this high.
    f64 eye_height_m = 1.7;
    /// Capsule radius and half-height, metres. Total height is
    /// 2 * (radius + half_height), so 0.35 + 0.55 gives a 1.8 m capsule.
    f64 capsule_radius_m = 0.35;
    f64 capsule_half_height_m = 0.55;
    /// Ground speed, metres per second. 4.5 m/s is a brisk jog.
    f64 walk_speed_m_s = 4.5;
    /// Speed multiplier while sprinting.
    f64 sprint_multiplier = 2.0;
    /// Slope the character can stand on, degrees. Steeper terrain cannot be
    /// climbed; the character slides back down it.
    f64 max_slope_degrees = 50.0;
    /// Jump height at the surface, metres. The launch speed is derived from the
    /// body's own gravity, so a jump on Luna goes far higher than on Terra for the
    /// same input.
    f64 jump_height_m = 0.9;
    /// Highest step the character can walk up without jumping, metres.
    f64 step_height_m = 0.4;
    /// How quickly the character's velocity snaps to the input, 1/s. Higher is
    /// crisper, lower is floatier. Applied as an exponential approach so the result
    /// does not depend on the frame rate.
    f64 acceleration_1_s = 18.0;
    /// Fraction of speed kept while airborne. 1 keeps full air control, 0 makes
    /// jumps commit to their launch velocity.
    f64 air_control = 0.25;
};

/// The local frame a character is standing in, on a planet surface.
struct PlanetWalkerFrame {
    /// Radial direction, pointing away from the body centre. This is "up".
    DVec3 up{0.0, 0.0, 1.0};
    /// Gravitational acceleration along `-up`, m/s^2. Zero for an invalid body.
    f64 gravity_m_s2 = 0.0;
    /// Altitude above the body datum, metres.
    f64 altitude_m = 0.0;
    /// True when the frame could be derived.
    bool valid = false;
};

/// Derives the walking frame at a body-local position.
///
/// `mu_m3_s2` is the body's gravitational parameter (see `gravity_parameter`).
/// Returns an invalid frame for a degenerate position or a non-positive mu, rather
/// than producing a NaN up vector that would silently poison every later step.
inline PlanetWalkerFrame make_planet_walker_frame(const DVec3& position_body_m, f64 radius_m,
                                                  f64 mu_m3_s2, f64 terrain_altitude_m) {
    PlanetWalkerFrame frame;
    const f64 length = glm::length(position_body_m);
    if (!std::isfinite(length) || !(length > 1e-9)) return frame;
    if (!std::isfinite(mu_m3_s2) || !(mu_m3_s2 > 0.0)) return frame;
    if (!std::isfinite(radius_m) || !(radius_m > 0.0)) return frame;
    if (!std::isfinite(terrain_altitude_m)) return frame;

    frame.up = position_body_m / length;
    frame.gravity_m_s2 = gravity_acceleration(length, mu_m3_s2);
    frame.altitude_m = terrain_altitude_m;
    frame.valid = frame.gravity_m_s2 > 0.0;
    return frame;
}

/// Maps a world-space movement request onto the planet surface.
///
/// `request_world` is a direction in body-local space (already rotated by whatever
/// camera the player is using) and `up` is the radial direction. The vertical part
/// of the request is discarded and the tangential part renormalised, so pointing the
/// camera at the ground and pressing forward does not try to walk into it. Returns a
/// zero vector when the request has no tangential component, which happens when the
/// player is looking straight down.
inline DVec3 project_movement_onto_surface(const DVec3& request_world, const DVec3& up) {
    const DVec3 upstream = request_world - up * glm::dot(request_world, up);
    const f64 length = glm::length(upstream);
    if (!std::isfinite(length) || !(length > 1e-6)) return DVec3(0.0);
    return upstream / length;
}

/// Builds an orthonormal movement basis on the surface: `tangent` is the requested
/// direction projected onto the surface, `right` completes a right-handed frame
/// with `up`. Any of the outputs may be zero when the inputs are degenerate.
struct PlanetWalkerBasis {
    DVec3 tangent{0.0};
    DVec3 right{0.0};
    DVec3 up{0.0, 0.0, 1.0};
    bool valid = false;
};

inline PlanetWalkerBasis make_planet_walker_basis(const DVec3& forward_world, const DVec3& up) {
    PlanetWalkerBasis basis;
    basis.tangent = project_movement_onto_surface(forward_world, up);
    if (glm::length2(basis.tangent) < 1e-12) return basis;
    basis.up = up;
    // right = tangent x up keeps the frame right-handed in the same sense as the
    // surface frame in PlanetCollisionField, so the two agree.
    basis.right = glm::normalize(glm::cross(basis.tangent, up));
    basis.valid = true;
    return basis;
}

/// Launch speed needed to reach `jump_height_m` against `gravity_m_s2`.
///
/// v = sqrt(2 g h). On Luna (1.62 m/s^2) a 0.9 m jump needs 1.7 m/s; on Terra
/// (9.81) it needs 4.2 m/s. Deriving it from the local gravity is what makes the
/// same jump input feel like a jump rather than a hop or a moon-leap.
inline f64 jump_launch_speed(f64 jump_height_m, f64 gravity_m_s2) {
    if (!std::isfinite(jump_height_m) || !std::isfinite(gravity_m_s2)) return 0.0;
    if (!(jump_height_m > 0.0) || !(gravity_m_s2 > 0.0)) return 0.0;
    const f64 speed = std::sqrt(2.0 * gravity_m_s2 * jump_height_m);
    return std::isfinite(speed) ? speed : 0.0;
}

/// Height a jump reaches for a given launch speed, the inverse of
/// `jump_launch_speed`. Useful for tests and for HUD readouts.
inline f64 jump_height_for_speed(f64 launch_speed_m_s, f64 gravity_m_s2) {
    if (!std::isfinite(launch_speed_m_s) || !std::isfinite(gravity_m_s2)) return 0.0;
    if (!(launch_speed_m_s > 0.0) || !(gravity_m_s2 > 0.0)) return 0.0;
    return (launch_speed_m_s * launch_speed_m_s) / (2.0 * gravity_m_s2);
}

/// Frame-rate independent approach of `current` toward `target`.
///
/// The naive `current += (target - current) * k * dt` explodes when `k * dt > 1`
/// and changes behaviour with the timestep. This uses the exact exponential
/// solution instead, so a 30 Hz and a 240 Hz session converge identically.
inline DVec3 approach_velocity(const DVec3& current, const DVec3& target, f64 rate_1_s,
                              f64 delta_seconds) {
    if (!std::isfinite(rate_1_s) || !std::isfinite(delta_seconds)) return current;
    if (!(delta_seconds > 0.0)) return current;
    const f64 clamped_rate = std::max(0.0, std::min(rate_1_s, 200.0));
    const f64 blend = 1.0 - std::exp(-clamped_rate * delta_seconds);
    return current + (target - current) * blend;
}

/// The tangential velocity a walker wants this step, given the input.
///
/// `forward_input` and `right_input` are in [-1, 1]. The result is always parallel
/// to the surface, so the character cannot accelerate into the ground or fly by
/// holding forward while looking up.
inline DVec3 desired_walk_velocity(const PlanetWalkerBasis& basis, f64 forward_input,
                                   f64 right_input, f64 speed_m_s, bool grounded,
                                   f64 air_control) {
    if (!basis.valid) return DVec3(0.0);
    f64 forward = std::isfinite(forward_input) ? forward_input : 0.0;
    f64 right = std::isfinite(right_input) ? right_input : 0.0;
    forward = std::max(-1.0, std::min(1.0, forward));
    right = std::max(-1.0, std::min(1.0, right));
    DVec3 wish = basis.tangent * forward + basis.right * right;
    const f64 length = glm::length(wish);
    // Normalise the input so diagonal movement is not faster than straight ahead.
    if (length > 1.0) wish /= length;
    const f64 scale = std::isfinite(speed_m_s) && speed_m_s > 0.0 ? speed_m_s : 0.0;
    const f64 control = grounded ? 1.0
                                 : std::max(0.0, std::min(std::isfinite(air_control)
                                                              ? air_control : 0.0, 1.0));
    return wish * (scale * control);
}

/// Eye position for a camera, from the character's feet position.
inline DVec3 walker_eye_position(const DVec3& feet_position_body_m, const DVec3& up,
                                 f64 eye_height_m) {
    if (!std::isfinite(eye_height_m) || eye_height_m < 0.0) return feet_position_body_m;
    return feet_position_body_m + up * eye_height_m;
}

} // namespace aether::world
