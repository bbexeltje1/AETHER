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

}  // namespace aether
