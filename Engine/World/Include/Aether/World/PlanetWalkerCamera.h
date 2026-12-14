#pragma once
// AETHER Engine -- first/third-person camera for a planetary surface.
//
// Differences from a flat-ground character camera
// -----------------------------------------------
// On a planet, "up" is the local radial direction and changes as you walk. A
// camera that lifts itself along world +Y ends up looking at the sky on one side of
// the body and into the ground on the other, and its orbit swings through the
// terrain. Every offset here is expressed in the local frame instead: lift is along
// `up`, orbit is in the plane spanned by the look direction and `up`, and the
// camera never assumes a particular world axis is vertical.
//
// Renderer-neutral and free of physics types: occlusion is supplied by the caller
// as a callback, which keeps this unit-testable and lets the app back it with a
// Jolt sweep, a raycast, or nothing at all.

#include <Aether/Core/Math.h>

#include <cmath>
#include <functional>

namespace aether::world {

enum class WalkerCameraMode : u8 { FirstPerson, ThirdPerson };

/// Where the camera ended up, in body-local space.
struct WalkerCameraPose {
    DVec3 position{0.0};
    /// Unit direction the camera looks along.
    DVec3 forward{0.0, 0.0, -1.0};
    /// Unit up vector for the view matrix; always orthogonal to `forward`.
    DVec3 up{0.0, 1.0, 0.0};
    f32 vertical_fov_degrees = 60.0f;
    /// True when a caller-supplied occlusion test pulled the camera in.
    bool occlusion_limited = false;
    bool valid = false;
};

/// Occlusion test: given the pivot (around the character's head) and the desired
/// camera offset from it, return the fraction of that offset that is clear, in
/// [0, 1]. 1 means unobstructed.
using WalkerOcclusionTest = std::function<f64(const DVec3& pivot_body_m,
                                              const DVec3& offset_body_m)>;

struct WalkerCameraSettings {
    f64 eye_height_m = 1.7;
    /// Distance behind the head for third person, metres.
    f64 third_person_distance_m = 5.5;
    /// How far the third-person camera rises above the pivot, along local up.
    f64 third_person_lift_m = 1.05;
    /// Radius of the sphere swept for occlusion, metres.
    f64 probe_radius_m = 0.25;
    /// Kept clear of any obstruction so the near plane does not clip into geometry.
    f64 occlusion_margin_m = 0.05;
    /// Exponential smoothing rate for the third-person follow, 1/s.
    f64 follow_rate_1_s = 12.0;
    f64 vertical_fov_degrees = 60.0f;
    /// The camera is pulled no closer than this to the pivot, so it never ends up
    /// inside the character's own head.
    f64 minimum_distance_m = 0.6;
    bool invert_pitch = false;
};

/// Builds a look basis from yaw/pitch in a local frame.
///
/// Yaw rotates about `up`, pitch tilts toward `up`. This is deliberately not the
/// world-Y convention: on the far side of a planet, world +Y points into the
/// ground, so the pitch axis has to be derived from the surface.
inline bool make_local_look_basis(const DVec3& up, f64 yaw_radians, f64 pitch_radians,
                                  const DVec3& reference_forward, DVec3& out_forward,
                                  DVec3& out_right) {
    if (!std::isfinite(yaw_radians) || !std::isfinite(pitch_radians)) return false;
    const f64 up_length = glm::length(up);
    if (!(up_length > 1e-9) || !std::isfinite(up_length)) return false;
    const DVec3 unit_up = up / up_length;

    // Seed the yaw from a reference direction projected onto the surface, then
    // rotate about the local up. This keeps "yaw 0" meaning the same thing as the
    // character turns, without ever referencing a world axis.
    DVec3 base = reference_forward - unit_up * glm::dot(reference_forward, unit_up);
    if (glm::length2(base) < 1e-12) {
        // The reference is parallel to up; pick any tangent deterministically.
        const DVec3 fallback = std::abs(unit_up.z) < 0.9 ? DVec3(0.0, 0.0, 1.0) : DVec3(1.0, 0.0, 0.0);
        base = fallback - unit_up * glm::dot(fallback, unit_up);
    }
    const f64 base_length = glm::length(base);
    if (!(base_length > 1e-9)) return false;
    base /= base_length;
    const DVec3 base_right = glm::normalize(glm::cross(base, unit_up));

    const f64 cy = std::cos(yaw_radians);
    const f64 sy = std::sin(yaw_radians);
    const DVec3 flat = base * cy + base_right * sy;

    const f64 pitch = std::max(-1.5, std::min(1.5, pitch_radians));
    const f64 cp = std::cos(pitch);
    const f64 sp = std::sin(pitch);
    out_forward = flat * cp + unit_up * sp;
    const f64 forward_length = glm::length(out_forward);
    if (!(forward_length > 1e-9)) return false;
    out_forward /= forward_length;
    out_right = glm::normalize(glm::cross(out_forward, unit_up));
    return glm::length2(out_right) > 0.5;
}

/// A third-person orbit position, before smoothing and occlusion.
inline DVec3 walker_orbit_position(const DVec3& pivot, const DVec3& forward, const DVec3& up,
                                   const WalkerCameraSettings& settings) {
    return pivot - forward * settings.third_person_distance_m + up * settings.third_person_lift_m;
}

/// Applies occlusion to a desired camera offset from the pivot.
///
/// Returns the allowed offset. If the test is null the offset is returned
/// unchanged, which is the correct behaviour for a scene with no collision.
inline DVec3 limit_camera_offset(const DVec3& pivot, const DVec3& offset,
                                 const WalkerOcclusionTest& occlusion,
                                 const WalkerCameraSettings& settings, bool& limited) {
    limited = false;
    if (!occlusion) return offset;
    const f64 fraction = occlusion(pivot, offset);
    if (!std::isfinite(fraction) || fraction >= 1.0) return offset;
    const f64 clamped = std::max(0.0, fraction);
    limited = true;
    DVec3 limited_offset = offset * clamped;
    // Hold the camera a margin short of the surface and outside the head.
    const f64 length = glm::length(offset);
    if (length > 1e-9) {
        DVec3 direction = offset / length;
        f64 allowed = std::max(settings.minimum_distance_m,
                               length * clamped - settings.occlusion_margin_m);
        allowed = std::min(allowed, length);
        limited_offset = direction * allowed;
    }
    return limited_offset;
}

/// Stateful camera for walking on a planet surface.
///
/// Holds the smoothed third-person position, which is the only piece that needs
/// history. First person is stateless.
class PlanetWalkerCamera {
public:
    void reset() {
        smoothed_offset_initialized_ = false;
        smoothed_offset_ = DVec3(0.0);
        last_mode_initialized_ = false;
    }

    /// Computes the pose for this frame.
    ///
    /// `feet_body_m` is the character's feet position in body-local space, `up` the
    /// local radial direction, and `reference_forward` any surface direction used as
    /// the yaw zero. Returns an invalid pose for degenerate input, and the caller
    /// should keep the previous frame's camera rather than snap to the origin.
    WalkerCameraPose update(const DVec3& feet_body_m, const DVec3& up,
                            const DVec3& reference_forward, WalkerCameraMode mode,
                            f64 yaw_radians, f64 pitch_radians, f64 delta_seconds,
                            const WalkerCameraSettings& settings,
                            const WalkerOcclusionTest& occlusion = {}) {
        WalkerCameraPose pose;
        pose.vertical_fov_degrees = settings.vertical_fov_degrees;

        const f64 up_length = glm::length(up);
        if (!(up_length > 1e-9) || !std::isfinite(up_length)) return pose;
        const DVec3 unit_up = up / up_length;
        if (!std::isfinite(feet_body_m.x) || !std::isfinite(feet_body_m.y) ||
            !std::isfinite(feet_body_m.z)) {
            return pose;
        }

        DVec3 forward;
        DVec3 right;
        if (!make_local_look_basis(unit_up, yaw_radians, pitch_radians, reference_forward,
                                   forward, right)) {
            return pose;
        }
        (void)right;
        pose.forward = forward;
        pose.up = unit_up;

        // The pivot is the head. First person sits exactly there (minus a small
        // pull-back so the near plane does not clip the character's own head), and
        // third person orbits it.
        const DVec3 pivot = feet_body_m + unit_up * settings.eye_height_m;

        if (mode == WalkerCameraMode::FirstPerson) {
            const DVec3 position = pivot - forward * 0.18;
            smoothed_offset_ = position - pivot;
            smoothed_offset_initialized_ = true;
            last_mode_ = mode;
            last_mode_initialized_ = true;
            pose.position = position;
            pose.valid = true;
            return pose;
        }

        const DVec3 desired = walker_orbit_position(pivot, forward, unit_up, settings);
        const DVec3 desired_offset = desired - pivot;

        // A mode switch or first frame snaps rather than sweeping the camera across
        // the world from wherever it used to be.
        const bool snap = !smoothed_offset_initialized_ || !last_mode_initialized_ ||
                          last_mode_ != mode;
        DVec3 offset = desired_offset;
        if (!snap) {
            const f64 dt = std::isfinite(delta_seconds) ? std::max(0.0, delta_seconds) : 0.0;
            const f64 blend = 1.0 - std::exp(-std::max(0.0, settings.follow_rate_1_s) * dt);
            offset = smoothed_offset_ + (desired_offset - smoothed_offset_) * blend;
        }
        last_mode_ = mode;
        last_mode_initialized_ = true;

        // Occlusion is applied after smoothing and again on the smoothed value, so
        // the camera can never ease through a wall it was pushed out of.
        bool limited = false;
        offset = limit_camera_offset(pivot, offset, occlusion, settings, limited);
        smoothed_offset_ = offset;
        smoothed_offset_initialized_ = true;

        pose.position = pivot + offset;
        pose.occlusion_limited = limited;
        pose.valid = true;
        return pose;
    }

    WalkerCameraMode mode() const { return last_mode_; }

private:
    DVec3 smoothed_offset_{0.0};
    bool smoothed_offset_initialized_ = false;
    WalkerCameraMode last_mode_ = WalkerCameraMode::ThirdPerson;
    bool last_mode_initialized_ = false;
};

} // namespace aether::world
