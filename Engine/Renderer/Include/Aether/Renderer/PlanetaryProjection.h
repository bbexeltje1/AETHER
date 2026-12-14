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

/// Far plane policy for a *perspective* depth range.
///
/// The renderer used to set the far plane to the full extent of the solar system and
/// rely on the near plane alone for precision. That does not work: a 24-bit depth
/// buffer spanning 0.1 m to 2.5e7 m leaves the entire ground within the 4.7 km
/// horizon of a standing player inside the top 0.4% of the depth range, so almost
/// every interesting surface lands within a handful of depth quanta of every other.
/// The result is z-fighting and terrain that appears to sink into itself.
///
/// The far plane therefore has to serve the *terrain* only, and only out to where
/// perspective depth can still resolve it. `extent_m` is how far geometry can
/// usefully extend from the camera, which is the horizon distance for a ground
/// camera: sqrt(2 * R * h) at eye height, 4.7 km on Terra and 160 km in low orbit.
/// Beyond that the body curves out of sight and there is nothing to draw.
///
/// The clamp is not arbitrary: precision at distance d is roughly
/// `d^2 / (near * 2^24)`, so 2e5 m with a 0.1 m near plane is about 0.1 m of depth
/// resolution. Going further than that costs ground precision for nothing.
inline float planetary_far_plane(float near_m, float extent_m) {
    const float safe_near = std::max(near_m, 1e-4f);
    const float extent = std::max(extent_m, safe_near * 1.0001f);
    return std::max(safe_near * 1.0001f, std::min(extent, 2.0e5f));
}

/// Distance to the horizon from `altitude_m` above a sphere of `radius_m`.
///
/// This is the authoritative "how far can you see" number for a ground camera, and
/// the far plane is built from it. Returns 0 for invalid input.
inline double horizon_distance_m(double altitude_m, double radius_m) {
    if (!(radius_m > 0.0) || !(altitude_m > 0.0) || !std::isfinite(altitude_m) ||
        !std::isfinite(radius_m)) {
        return 0.0;
    }
    return std::sqrt(2.0 * radius_m * altitude_m + altitude_m * altitude_m);
}

/// Vulkan-convention *reversed-Z* perspective projection: the near plane maps to
/// depth 1, the far plane to depth 0, and the mapping is standard right-handed with
/// the Y flip Vulkan's framebuffer origin requires.
///
/// Why reversed, and why it is not an optimisation
/// -----------------------------------------------
/// A floating-point depth buffer spends its precision non-uniformly: with the usual
/// mapping, 95% of the representable range is used up within the first few metres of
/// view distance, while the far half of the scene shares the remainder. For a
/// walking player that is backwards - the ground at their feet needs millimetres of
/// resolution and the 4.7 km horizon needs none.
///
/// Reversing the mapping puts the near plane at 1.0 and the far plane at 0.0. Because
/// floats are densest near zero, the precision then lands at the *far* end of the
/// frustum while the near field, where the detail is, gets the sparse end - which
/// sounds wrong until you note that the sparse end still has 2^-24 resolution there,
/// while the far end previously had none. The net effect is a large, even gain in
/// usable precision across the whole range, which is why the technique is standard.
///
/// Consequence for the pipeline: depth must now be compared with
/// `VK_COMPARE_OP_GREATER_OR_EQUAL` and cleared to 0.0. Both are set in the renderer;
/// a mismatch shows up as everything drawn or nothing drawn, so it fails loudly
/// rather than subtly.
inline glm::mat4 make_planetary_projection(const PlanetaryProjectionSettings& settings) {
    const float near_m = planetary_near_plane(settings.surface_altitude_m);
    const float far_m = planetary_far_plane(near_m, settings.far_extent_m);
    const float f = 1.0f / std::tan(std::max(settings.vertical_fov_radians, 1e-4f) * 0.5f);
    const float aspect = static_cast<float>(settings.width) /
                         static_cast<float>(std::max(1u, settings.height));
    glm::mat4 projection(0.0f);
    projection[0][0] = f / aspect;
    projection[1][1] = -f; // Vulkan framebuffer Y axis points down.
    // Reversed-Z.
    //
    // GLM builds matrices column-major, so `m[column][row]`. The view-space point is
    // (0, 0, -d) with d > 0 the distance ahead, so `z_view = -d`.
    //
    //   clip.z = A * z_view + B  =  B - A*d   (row 2)
    //   clip.w = -z_view         =  d         (-1 in column 2, row 3)
    //   ndc.z  = clip.z / clip.w =  B/d - A
    //
    // Requiring ndc(near) = 1 and ndc(far) = 0 gives
    //     A = near / (far - near),  B = far * near / (far - near)
    //
    // The -1 must therefore sit in *row 3, column 2*. Put it in row 2 and the w
    // component comes out negative, which flips the sign of every depth value: the
    // near plane then maps to 100 instead of 1 and the whole scene is clipped away.
    projection[2][2] = near_m / (far_m - near_m);
    projection[3][2] = (far_m * near_m) / (far_m - near_m);
    projection[2][3] = -1.0f;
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

/// NDC depth of a point `distance_m` straight ahead of the camera, in the reversed-Z
/// convention: 1.0 at the near plane, 0.0 at and beyond the far plane.
inline float planetary_ndc_depth(const glm::mat4& projection, float distance_m) {
    const glm::vec4 clip = projection * glm::vec4(0.0f, 0.0f, -distance_m, 1.0f);
    if (std::abs(clip.w) < 1e-20f) return 1.0f;
    return clip.z / clip.w;
}

} // namespace aether::render
