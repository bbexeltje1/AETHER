#pragma once
// AETHER Engine -- cameras anchored to a rotating celestial body.
//
// A landed or low-altitude camera must rotate with the body, otherwise a
// realistic spin rate makes the ground slide away while the player is standing
// still. This helper re-expresses a camera pose authored against a previous body
// transform into the current transform. It is deliberately free of Vulkan and of
// the renderer's yaw/pitch storage details: callers pass and receive a simple
// pose, and can map that to whatever camera representation they use.
//
// The full correction is a quaternion. The yaw/pitch form cannot represent roll,
// so this helper rotates the view direction and discards roll. That is correct
// for a camera whose up vector is world +Y; a six-DOF flight camera should store
// the full orientation instead.

#include <Aether/Core/CelestialMath.h>
#include <Aether/World/CelestialBody.h>

#include <algorithm>
#include <cmath>

namespace aether {

/// Renderer-neutral camera pose. `yaw_radians` and `pitch_radians` use the same
/// convention as `VulkanCameraState`: forward =
/// (sin(yaw)cos(pitch), sin(pitch), -cos(yaw)cos(pitch)).
struct CelestialCameraPose {
    DVec3 position_world_m{0.0};
    f32 yaw_radians = 0.0f;
    f32 pitch_radians = 0.0f;
};

inline DVec3 celestial_camera_forward(f32 yaw_radians, f32 pitch_radians) {
    const f64 cp = std::cos(static_cast<f64>(pitch_radians));
    return DVec3(std::sin(static_cast<f64>(yaw_radians)) * cp,
                 std::sin(static_cast<f64>(pitch_radians)),
                 -std::cos(static_cast<f64>(yaw_radians)) * cp);
}

/// Carries a camera from `previous` body state to `current` body state. The
/// camera's body-relative offset and its view direction rotate with the body;
/// world translation is applied explicitly. Returns the input unchanged if
/// either state is invalid or the time step is degenerate.
inline CelestialCameraPose follow_celestial_body(
    const world::CelestialBodyState& previous,
    const world::CelestialBodyState& current,
    const CelestialCameraPose& pose) {
    if (!previous.valid() || !current.valid() || !aether::is_finite(pose.position_world_m) ||
        !std::isfinite(pose.yaw_radians) || !std::isfinite(pose.pitch_radians)) {
        return pose;
    }

    const DQuat delta = glm::normalize(current.orientation *
                                       glm::conjugate(previous.orientation));
    CelestialCameraPose out;
    out.position_world_m =
        current.position_m + delta * (pose.position_world_m - previous.position_m);

    const DVec3 forward = celestial_camera_forward(pose.yaw_radians, pose.pitch_radians);
    const DVec3 rotated = delta * forward;
    const f64 length = glm::length(rotated);
    if (!(length > 1e-12) || !aether::is_finite(rotated)) return pose;

    const DVec3 unit = rotated / length;
    out.pitch_radians = static_cast<f32>(
        std::asin(std::clamp(unit.y, -1.0, 1.0)));
    out.yaw_radians = static_cast<f32>(std::atan2(unit.x, -unit.z));

    if (!aether::is_finite(out.position_world_m) || !std::isfinite(out.yaw_radians) ||
        !std::isfinite(out.pitch_radians)) {
        return pose;
    }
    return out;
}

/// Ground clearance for a camera flying over a body whose surface is a radial
/// height field.
///
/// The renderer used to clamp the camera to `radius + relief + clearance`, i.e.
/// the worst-case peak of the whole body. That is safe but wrong near the
/// surface: a valley can never be entered and the camera stops hundreds of
/// metres above visible ground. Sampling the height field along the camera's
/// actual direction gives a floor that follows the terrain.
///
/// `minimum_clearance_m` is kept strictly above zero so the camera can never end
/// up exactly on the surface, where the near plane would clip through geometry.
/// Returns false (and leaves `out_clearance_m` untouched) when the inputs are
/// not usable, so a caller can fall back to a conservative bound.
template <typename SampleHeightFn>
bool camera_surface_clearance(const DVec3& camera_body_relative_m, f64 surface_radius_m,
                              f64 minimum_clearance_m, SampleHeightFn&& sample_height,
                              f64& out_clearance_m) {
    if (!aether::is_finite(camera_body_relative_m) || !std::isfinite(surface_radius_m) ||
        !(surface_radius_m > 0.0) || !std::isfinite(minimum_clearance_m) ||
        !(minimum_clearance_m > 0.0)) {
        return false;
    }
    const f64 distance = glm::length(camera_body_relative_m);
    if (!(distance > 1e-9)) return false;

    f64 height = 0.0;
    if (!sample_height(camera_body_relative_m / distance, height)) return false;
    if (!std::isfinite(height)) return false;

    out_clearance_m = distance - (surface_radius_m + height);
    return std::isfinite(out_clearance_m);
}

/// Moves `camera_body_relative_m` out along its own radial direction until it
/// clears the surface by at least `minimum_clearance_m`. Returns true when the
/// camera was moved (and writes the corrected position), false when no change
/// was needed or the inputs are unusable.
template <typename SampleHeightFn>
bool push_camera_above_surface(DVec3& camera_body_relative_m, f64 surface_radius_m,
                               f64 minimum_clearance_m, SampleHeightFn&& sample_height) {
    const DVec3 original = camera_body_relative_m;
    f64 clearance = 0.0;
    if (!camera_surface_clearance(camera_body_relative_m, surface_radius_m,
                                  minimum_clearance_m, sample_height, clearance)) {
        return false;
    }
    if (clearance >= minimum_clearance_m) return false;

    // Move out along the radial direction. On a slope the surface height changes
    // as the direction changes, so the correction is iterated a bounded number of
    // times instead of trusting one step; the final sample decides the result.
    DVec3 candidate = camera_body_relative_m;
    for (int iteration = 0; iteration < 4; ++iteration) {
        f64 iteration_clearance = 0.0;
        const f64 distance = glm::length(candidate);
        if (!(distance > 1e-9)) break;
        if (!camera_surface_clearance(candidate, surface_radius_m, minimum_clearance_m,
                                      sample_height, iteration_clearance)) {
            break;
        }
        if (iteration_clearance >= minimum_clearance_m) {
            camera_body_relative_m = candidate;
            return true;
        }
        candidate = candidate + (candidate / distance) *
                                    (minimum_clearance_m - iteration_clearance);
        if (!aether::is_finite(candidate)) {
            camera_body_relative_m = original;
            return false;
        }
    }

    f64 final_clearance = 0.0;
    if (!camera_surface_clearance(candidate, surface_radius_m, minimum_clearance_m,
                                  sample_height, final_clearance) ||
        final_clearance < minimum_clearance_m - 1e-6) {
        // Could not make progress (pathological step); leaving the camera where it
        // was is safer than teleporting it somewhere unvalidated.
        camera_body_relative_m = original;
        return false;
    }
    camera_body_relative_m = candidate;
    return true;
}

}  // namespace aether
