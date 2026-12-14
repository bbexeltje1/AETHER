#pragma once

#include <Aether/Core/Math.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aether::render {

/// Camera and body measurements needed to build the planetary projection.
/// Kept renderer-neutral and free of Vulkan types so the depth convention is
/// unit-testable without a GPU (this repository has no Vulkan ICD on CI).
struct PlanetaryProjectionSettings {
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    /// Vertical field of view. The sandbox uses 55 degrees.
    float vertical_fov_radians = 55.0f * 3.14159265358979323846f / 180.0f;
    /// Distance from the camera to the nearest body surface, used to choose a
    /// near plane that keeps depth precision where the camera actually is.
    float surface_altitude_m = 0.0f;
    /// Largest camera-to-body-extent distance across every rendered body.
    float far_extent_m = 1.0f;
};

/// Near plane policy: 1% of the altitude above the active body, clamped to
/// [0.1 m, 100 m]. A landed camera gets a 0.1 m near plane; an orbital camera
/// gets 100 m, which keeps the depth range usable at both scales.
inline float planetary_near_plane(float surface_altitude_m) {
    const float altitude = std::max(0.1f, surface_altitude_m);
    return std::max(0.1f, std::min(100.0f, altitude * 0.01f));
}

/// Vulkan-convention perspective projection: the view frustum's near plane maps
/// to depth 0 and the far plane to depth 1, and the projection is the standard
/// right-handed one with the Y flip Vulkan's framebuffer origin requires.
///
/// The pipeline uses `VK_COMPARE_OP_LESS_OR_EQUAL` for terrain, so this mapping
/// is what makes "nearer wins": depth grows monotonically with view distance.
inline glm::mat4 make_planetary_projection(const PlanetaryProjectionSettings& settings) {
    const float near_m = planetary_near_plane(settings.surface_altitude_m);
    const float far_m = std::max(settings.far_extent_m, near_m * 1.0001f);
    const float f = 1.0f / std::tan(std::max(settings.vertical_fov_radians, 1e-4f) * 0.5f);
    const float aspect = static_cast<float>(settings.width) /
                         static_cast<float>(std::max(1u, settings.height));
    glm::mat4 projection(0.0f);
    projection[0][0] = f / aspect;
    projection[1][1] = -f; // Vulkan framebuffer Y axis points down.
    projection[2][2] = far_m / (near_m - far_m);
    projection[2][3] = -1.0f;
    projection[3][2] = (far_m * near_m) / (near_m - far_m);
    return projection;
}

/// Rotation-only view matrix for a yaw/pitch camera. Translation is applied
/// separately in double precision by the renderer (camera-relative vertices).
inline glm::mat4 make_pitch_yaw_view_rotation(float yaw_radians, float pitch_radians) {
    const float cp = std::cos(pitch_radians);
    const glm::vec3 forward(std::sin(yaw_radians) * cp, std::sin(pitch_radians),
                            -std::cos(yaw_radians) * cp);
    glm::vec3 right = glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f));
    if (glm::length2(right) < 1e-12f) right = glm::vec3(1.0f, 0.0f, 0.0f);
    right = glm::normalize(right);
    const glm::vec3 up = glm::normalize(glm::cross(right, forward));
    glm::mat4 rotation(1.0f);
    rotation[0][0] = right.x; rotation[1][0] = right.y; rotation[2][0] = right.z;
    rotation[0][1] = up.x;    rotation[1][1] = up.y;    rotation[2][1] = up.z;
    rotation[0][2] = -forward.x; rotation[1][2] = -forward.y;
    rotation[2][2] = -forward.z;
    return rotation;
}

/// Inverse of the yaw/pitch look convention above.
///
/// `forward = (sin(yaw)cos(pitch), sin(pitch), -cos(yaw)cos(pitch))`, so
/// `yaw = atan2(x, -z)` and `pitch = asin(y)`. These exist because a caller that
/// holds a *direction* - a walking player's body-local look, a scripted camera, a
/// look-at - has to hand the engine angles, and computing them anywhere else invites
/// a different convention that is only wrong for some quadrants.
inline float yaw_from_direction(const glm::vec3& forward) {
    return std::atan2(forward.x, -forward.z);
}

inline float pitch_from_direction(const glm::vec3& forward) {
    const float length = glm::length(forward);
    if (!(length > 1e-12f)) return 0.0f;
    return std::asin(std::clamp(forward.y / length, -1.0f, 1.0f));
}

/// Rotation-only view matrix for a camera with an explicit up vector.
///
/// The yaw/pitch variant above hard-codes world +Y as up, which is correct for a
/// flying camera but wrong on a planet surface: there, up is radial and changes as
/// the player walks, so on the far side of the body the horizon would be rolled 90
/// degrees. This takes the camera's own basis instead. `forward` and `up` are
/// orthogonalised here, so a caller may pass a surface normal that is not exactly
/// perpendicular to the look direction.
inline glm::mat4 make_view_rotation_from_basis(const glm::vec3& forward,
                                              const glm::vec3& up) {
    glm::vec3 f = forward;
    const float f_length = glm::length(f);
    if (!(f_length > 1e-12f)) f = glm::vec3(0.0f, 0.0f, -1.0f);
    else f /= f_length;
    glm::vec3 right = glm::cross(f, up);
    if (glm::length2(right) < 1e-12f) {
        // Looking straight along up: any perpendicular will do, but it must be
        // chosen deterministically so the frame does not spin.
        const glm::vec3 fallback = std::abs(f.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f)
                                                        : glm::vec3(1.0f, 0.0f, 0.0f);
        right = glm::cross(f, fallback);
    }
    right = glm::normalize(right);
    const glm::vec3 true_up = glm::normalize(glm::cross(right, f));
    glm::mat4 rotation(1.0f);
    rotation[0][0] = right.x; rotation[1][0] = right.y; rotation[2][0] = right.z;
    rotation[0][1] = true_up.x; rotation[1][1] = true_up.y; rotation[2][1] = true_up.z;
    rotation[0][2] = -f.x; rotation[1][2] = -f.y; rotation[2][2] = -f.z;
    return rotation;
}

/// NDC depth of a point `distance_m` straight ahead of the camera. Returns 1.0
/// for points at or beyond the far plane, matching what the rasterizer would
/// clamp to.
inline float planetary_ndc_depth(const glm::mat4& projection, float distance_m) {
    const glm::vec4 clip = projection * glm::vec4(0.0f, 0.0f, -distance_m, 1.0f);
    if (std::abs(clip.w) < 1e-20f) return 1.0f;
    return clip.z / clip.w;
}

} // namespace aether::render
