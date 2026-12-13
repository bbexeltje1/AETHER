#pragma once
// AETHER Engine -- math umbrella header.
//
// GLM provides the vector/matrix primitives (header-only, MIT). This header
// pins the conventions used everywhere in AETHER so simulation code never has
// to guess:
//
//   * Right-handed coordinate system, +Y up, +Z towards the viewer (GL style).
//   * Matrices are column-major; camera looks down -Z (GLM defaults).
//   * Angles in radians everywhere in engine API.
//   * Physics (Jolt) uses the same handedness and Y-up; conversion helpers live
//     in Aether/Physics/PhysicsConversions.h.
//
// The engine compiles with GLM_FORCE_DEPTH_ZERO_TO_ONE in mind but does not
// force it: the renderer wrapper decides. AETHER_TRANSFORM uses a quaternion so
// it can be stored in components and sent straight to physics.

#include <Aether/Core/Platform.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/norm.hpp>
#include <glm/gtx/rotate_vector.hpp>
#include <glm/gtx/quaternion.hpp>

#include <cmath>
#include <limits>

namespace aether {

using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using Vec4 = glm::vec4;
using DVec3 = glm::dvec3;
using I64Vec3 = glm::i64vec3;
using Quat = glm::quat;
using Mat3 = glm::mat3;
using Mat4 = glm::mat4;
using UVec2 = glm::uvec2;
using UVec3 = glm::uvec3;

inline constexpr f64 kPi = 3.14159265358979323846;
inline constexpr f32 kPiF = 3.14159265358979323846f;
inline constexpr f32 kEpsilon = 1.0e-6f;
inline constexpr f32 kDegToRad = kPiF / 180.0f;
inline constexpr f32 kRadToDeg = 180.0f / kPiF;

/// Standard lunar gravity used by the first outpost environment (moon-like).
inline constexpr f32 kMoonGravity = -1.62f;   // m/s^2, Y axis
inline constexpr f32 kEarthGravity = -9.81f;

constexpr f32 radians(f32 degrees) { return degrees * kDegToRad; }
constexpr f32 degrees(f32 radians_value) { return radians_value * kRadToDeg; }
constexpr f32 clamp01(f32 v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

inline bool is_finite(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool is_finite(const Quat& q) {
    return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) &&
           std::isfinite(q.z);
}

/// Rigid transform used by components, assets and serialization.
/// Basis is a rotation quaternion + translation; scale is kept separate because
/// physics bodies only support uniform scale. Serialized as TRS.
struct Transform {
    Vec3 position{0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f};

    Transform() = default;
    Transform(const Vec3& pos, const Quat& rot = Quat{1.0f, 0.0f, 0.0f, 0.0f},
              const Vec3& scl = Vec3{1.0f})
        : position(pos), rotation(rot), scale(scl) {}

    static Transform identity() { return Transform{}; }

    static Transform from_euler_degrees(const Vec3& pos, const Vec3& euler_deg) {
        const Vec3 r = glm::radians(euler_deg);
        return Transform(pos, Quat(Vec3(r.x, r.y, r.z)));
    }

    Mat4 matrix() const {
        Mat4 m = glm::translate(Mat4(1.0f), position);
        m *= glm::mat4_cast(rotation);
        m = glm::scale(m, scale);
        return m;
    }

    /// Matrix without scale, for normals and physics shapes.
    Mat4 matrix_no_scale() const {
        Mat4 m = glm::translate(Mat4(1.0f), position);
        m *= glm::mat4_cast(rotation);
        return m;
    }

    Vec3 transform_point(const Vec3& p) const { return position + rotation * (scale * p); }
    Vec3 transform_direction(const Vec3& d) const { return rotation * d; }

    /// Compose: this transform applied after `child` (i.e. parent * child).
    Transform operator*(const Transform& child) const {
        Transform out;
        out.position = position + rotation * (scale * child.position);
        out.rotation = glm::normalize(rotation * child.rotation);
        out.scale = scale * child.scale;
        return out;
    }

    Transform inverse() const {
        Transform out;
        out.rotation = glm::conjugate(rotation);
        const Vec3 safe_scale{
            scale.x != 0.0f ? 1.0f / scale.x : 1.0f,
            scale.y != 0.0f ? 1.0f / scale.y : 1.0f,
            scale.z != 0.0f ? 1.0f / scale.z : 1.0f};
        out.scale = safe_scale;
        out.position = -(out.rotation * (safe_scale * position));
        return out;
    }

    Vec3 forward() const { return rotation * Vec3{0.0f, 0.0f, -1.0f}; }
    Vec3 right() const { return rotation * Vec3{1.0f, 0.0f, 0.0f}; }
    Vec3 up() const { return rotation * Vec3{0.0f, 1.0f, 0.0f}; }

    bool is_finite_transform() const {
        return aether::is_finite(position) && aether::is_finite(rotation) &&
               aether::is_finite(scale);
    }
};

/// Axis-aligned bounding box. Used by culling, asset validation and broadphase
/// sanity checks. Always stores min/max with min <= max (see grow/normalize).
struct Aabb {
    Vec3 min{std::numeric_limits<f32>::max()};
    Vec3 max{-std::numeric_limits<f32>::max()};

    Aabb() = default;
    Aabb(const Vec3& mn, const Vec3& mx) : min(mn), max(mx) {}

    static Aabb from_center_extents(const Vec3& center, const Vec3& extents) {
        return Aabb(center - extents, center + extents);
    }

    bool is_valid() const {
        return min.x <= max.x && min.y <= max.y && min.z <= max.z;
    }

    bool is_empty() const { return !(min.x <= max.x); }

    Vec3 center() const { return (min + max) * 0.5f; }
    Vec3 extents() const { return (max - min) * 0.5f; }
    Vec3 size() const { return max - min; }
    f32 radius() const { return is_valid() ? glm::length(extents()) : 0.0f; }

    void grow(const Vec3& p) {
        min = glm::min(min, p);
        max = glm::max(max, p);
    }

    void grow(const Aabb& other) {
        if (other.is_valid()) {
            min = glm::min(min, other.min);
            max = glm::max(max, other.max);
        }
    }

    Aabb expanded(f32 amount) const {
        return Aabb(min - Vec3(amount), max + Vec3(amount));
    }

    /// Transforms the box by a rigid transform and returns its AABB.
    Aabb transformed(const Transform& t) const {
        if (!is_valid()) return Aabb{};
        Aabb out;
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner{(i & 1) ? max.x : min.x, (i & 2) ? max.y : min.y,
                              (i & 4) ? max.z : min.z};
            out.grow(t.transform_point(corner));
        }
        return out;
    }

    bool contains(const Vec3& p) const {
        return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y &&
               p.z >= min.z && p.z <= max.z;
    }

    bool overlaps(const Aabb& other) const {
        return min.x <= other.max.x && max.x >= other.min.x && min.y <= other.max.y &&
               max.y >= other.min.y && min.z <= other.max.z && max.z >= other.min.z;
    }
};

/// Ray used by interaction queries, terrain probes and picking.
struct Ray {
    Vec3 origin{0.0f};
    Vec3 direction{0.0f, 0.0f, -1.0f};  // expected normalized

    Vec3 at(f32 t) const { return origin + direction * t; }
};

struct Plane {
    Vec3 normal{0.0f, 1.0f, 0.0f};
    f32 distance = 0.0f;

    f32 signed_distance(const Vec3& p) const { return glm::dot(normal, p) + distance; }
};

/// View/projection builder shared by the renderer and the editor cameras.
struct CameraMatrices {
    Mat4 view{1.0f};
    Mat4 projection{1.0f};
    Mat4 view_projection{1.0f};

    Mat4 inverse_view{1.0f};
    Mat4 inverse_projection{1.0f};
};

/// Right-handed, Y-up perspective camera parameters.
///
/// Two coordinate modes are supported:
///
///   * Local mode (default): `position`/`target` are float positions in the
///     bounded local frame. This is what the outpost game and most tests use.
///   * Camera-relative mode (`use_world_origin = true`): `position_world_m` and
///     `target_world_m` are the authoritative 64-bit world positions. The view
///     matrix is built at the origin from their difference, and every drawable
///     must supply a `position_world_m` so the renderer can subtract the camera
///     in double before narrowing to float. This is the mode that survives
///     planetary and orbital scale without jitter.
struct CameraParams {
    Vec3 position{0.0f, 1.7f, 5.0f};
    Vec3 target{0.0f, 1.2f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    f32 vertical_fov_degrees = 60.0f;
    f32 near_plane = 0.05f;
    f32 far_plane = 2000.0f;
    f32 aspect_ratio = 16.0f / 9.0f;

    /// Double-precision world eye/target used when `use_world_origin` is true.
    DVec3 position_world_m{0.0};
    DVec3 target_world_m{0.0};
    bool use_world_origin = false;
};

/// Builds view/projection. Kept free of any graphics API so editor overlays and
/// tests can use it (frustum extraction, projection validation).
inline CameraMatrices build_camera_matrices(const CameraParams& params) {
    CameraMatrices out;
    Vec3 direction;
    Vec3 eye;
    if (params.use_world_origin) {
        // Subtract the two absolute positions in double, then narrow the small
        // result. Building the view at the origin is what removes the jitter:
        // the view matrix never contains a large translation.
        const DVec3 direction_d = params.target_world_m - params.position_world_m;
        direction = glm::length2(direction_d) > 1e-18
                        ? Vec3(glm::normalize(direction_d))
                        : Vec3(0.0f, 0.0f, -1.0f);
        eye = Vec3(0.0f);
    } else {
        direction = params.target - params.position;
        eye = params.position;
    }
    out.view = glm::lookAt(eye, eye + direction, params.up);
    out.projection = glm::perspective(radians(params.vertical_fov_degrees),
                                      params.aspect_ratio > 0.0f ? params.aspect_ratio : 1.0f,
                                      params.near_plane, params.far_plane);
    out.view_projection = out.projection * out.view;
    out.inverse_view = glm::inverse(out.view);
    out.inverse_projection = glm::inverse(out.projection);
    return out;
}

/// Six frustum planes extracted from a view-projection matrix (Gribb/Hartmann).
struct Frustum {
    Plane planes[6];

    void extract(const Mat4& m) {
        // Rows of the (column-major) matrix.
        Vec4 row0{m[0][0], m[1][0], m[2][0], m[3][0]};
        Vec4 row1{m[0][1], m[1][1], m[2][1], m[3][1]};
        Vec4 row2{m[0][2], m[1][2], m[2][2], m[3][2]};
        Vec4 row3{m[0][3], m[1][3], m[2][3], m[3][3]};
        const Vec4 raw[6] = {row3 + row0, row3 - row0, row3 + row1,
                             row3 - row1, row3 + row2, row3 - row2};
        for (int i = 0; i < 6; ++i) {
            const f32 len = glm::length(Vec3(raw[i]));
            const f32 inv = len > 0.0f ? 1.0f / len : 0.0f;
            planes[i].normal = Vec3(raw[i]) * inv;
            planes[i].distance = raw[i].w * inv;
        }
    }

    bool intersects(const Aabb& box) const {
        if (!box.is_valid()) return false;
        for (const Plane& plane : planes) {
            // Pick the box corner furthest along the plane normal.
            const Vec3 positive{plane.normal.x >= 0.0f ? box.max.x : box.min.x,
                                plane.normal.y >= 0.0f ? box.max.y : box.min.y,
                                plane.normal.z >= 0.0f ? box.max.z : box.min.z};
            if (plane.signed_distance(positive) < 0.0f) return false;
        }
        return true;
    }
};

}  // namespace aether
