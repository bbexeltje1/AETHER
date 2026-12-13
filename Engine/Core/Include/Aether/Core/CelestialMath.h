#pragma once
// AETHER Engine -- double-precision math for celestial/world space.
//
// The engine rule (Docs/PLANETARY_SANDBOX.md) is:
//
//   * Authoritative world/body/orbit state is 64-bit.
//   * Gameplay and rendering only ever see a bounded, camera-relative frame.
//
// `Vec3`/`Transform` stay single precision because that is what Jolt, the
// rasteriser and the GPU consume. This header adds the double-precision types
// used *above* those boundaries: body positions at astronomical distances,
// body orientations, and the composition between a parent body and its moons.
//
// Conventions match Math.h: right-handed, +Y up, column-major matrices, angles
// in radians. A `DQuat` is glm's double quaternion in (w, x, y, z) order.

#include <Aether/Core/Math.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>

#include <cmath>

namespace aether {

using DVec4 = glm::dvec4;
using DMat3 = glm::dmat3;
using DMat4 = glm::dmat4;
using DQuat = glm::dquat;

inline bool is_finite(const DVec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool is_finite(const DQuat& q) {
    return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) &&
           std::isfinite(q.z);
}

inline DVec3 to_dvec3(const Vec3& v) { return DVec3(v.x, v.y, v.z); }

/// Converts a double world position to float only after subtracting a nearby
/// origin. This is the single conversion the renderer and physics boundary are
/// allowed to perform.
inline Vec3 relative_to_float(const DVec3& world_m, const DVec3& origin_m) {
    const DVec3 relative = world_m - origin_m;
    return Vec3(static_cast<f32>(relative.x), static_cast<f32>(relative.y),
                static_cast<f32>(relative.z));
}

inline f32 length_squared_float(const Vec3& v) { return glm::dot(v, v); }

/// Double-precision rigid transform: translation + rotation, no scale.
/// Scale is deliberately absent because celestial bodies are rigid and a
/// non-uniform scale in world space is never physically meaningful.
struct DTransform {
    DVec3 position{0.0};
    DQuat rotation{1.0, 0.0, 0.0, 0.0};

    DTransform() = default;
    DTransform(const DVec3& pos, const DQuat& rot = DQuat{1.0, 0.0, 0.0, 0.0})
        : position(pos), rotation(rot) {}

    static DTransform identity() { return DTransform{}; }

    DVec3 transform_point(const DVec3& p) const { return position + rotation * p; }
    DVec3 transform_direction(const DVec3& d) const { return rotation * d; }

    /// this applied after `child` (parent * child).
    DTransform operator*(const DTransform& child) const {
        return DTransform(position + rotation * child.position,
                          glm::normalize(rotation * child.rotation));
    }

    DTransform inverse() const {
        const DQuat inverse_rotation = glm::conjugate(rotation);
        return DTransform(-(inverse_rotation * position), inverse_rotation);
    }

    DMat4 matrix() const {
        DMat4 m = glm::translate(DMat4(1.0), position);
        m *= glm::mat4_cast(rotation);
        return m;
    }

    bool is_finite_transform() const {
        return aether::is_finite(position) && aether::is_finite(rotation);
    }
};

inline DQuat quat_from_axis_angle(const DVec3& axis, f64 radians_value) {
    const f64 axis_length = glm::length(axis);
    if (!(axis_length > 0.0) || !std::isfinite(axis_length)) {
        return DQuat{1.0, 0.0, 0.0, 0.0};
    }
    return glm::angleAxis(radians_value, axis / axis_length);
}

/// Builds the orientation whose local +Y is `up` and whose local +Z is the
/// component of `north_hint` perpendicular to `up`. This is the frame a local
/// surface simulation uses: gravity is -Y, north is +Z, east is +X.
inline DQuat orientation_from_up(const DVec3& up_in, const DVec3& north_hint) {
    const f64 up_length = glm::length(up_in);
    if (!(up_length > 0.0) || !std::isfinite(up_length)) {
        return DQuat{1.0, 0.0, 0.0, 0.0};
    }
    const DVec3 up = up_in / up_length;
    DVec3 north = north_hint - up * glm::dot(north_hint, up);
    if (glm::length2(north) < 1e-24) {
        // The hint was parallel to up (a pole). Pick any tangent.
        const DVec3 fallback =
            std::abs(up.y) < 0.9 ? DVec3(0.0, 1.0, 0.0) : DVec3(1.0, 0.0, 0.0);
        north = fallback - up * glm::dot(fallback, up);
    }
    if (glm::length2(north) < 1e-24) {
        return DQuat{1.0, 0.0, 0.0, 0.0};
    }
    north = glm::normalize(north);
    // Right-handed: right = up x north maps identity (Y up, Z north) to +X.
    const DVec3 right = glm::normalize(glm::cross(up, north));
    const DMat3 basis(right, up, north);
    return glm::normalize(glm::quat_cast(basis));
}

/// Rotates a direction into a local surface frame where +Y is up.
inline DVec3 direction_to_local(const DQuat& frame_orientation, const DVec3& world_direction) {
    return glm::conjugate(frame_orientation) * world_direction;
}

/// Rotates a local direction into world space.
inline DVec3 direction_to_world(const DQuat& frame_orientation, const DVec3& local_direction) {
    return frame_orientation * local_direction;
}

}  // namespace aether
