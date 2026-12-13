#pragma once
// AETHER Engine -- the bounded local frame used by rendering and physics.
//
// A `LocalFrame` is the bridge between 64-bit world state and single-precision
// simulation. It stores an absolute origin (`WorldPosition`, sector + double
// offset) and an orientation that maps local space to world space. Local space
// is small: a few kilometres at most, so float/Jolt coordinates keep
// millimetre-scale precision there.
//
// Rebase protocol:
//   1. Compute the new origin (usually the camera/player position) in double.
//   2. `rebase_to(new_origin)` and capture the returned world delta from the
//      caller's own bookkeeping.
//   3. Hand the same delta to `PhysicsWorld::shift_world()` so bodies keep their
//      absolute positions while their local coordinates stay bounded.
// Nothing in local space changes meaning; only the origin moves.

#include <Aether/Core/CelestialMath.h>
#include <Aether/Core/WorldPosition.h>

#include <cmath>

namespace aether {

struct LocalFrame {
    WorldPosition origin{};
    /// Local -> world rotation. Local +Y is the surface up vector.
    DQuat orientation{1.0, 0.0, 0.0, 0.0};
    /// Rebase once the tracked camera exceeds this distance from the origin.
    /// Four kilometres keeps float coordinates comfortably below the point
    /// where a centimetre of jitter becomes visible.
    f64 rebase_threshold_m = 4'000.0;

    bool valid() const {
        return origin.is_canonical() && aether::is_finite(orientation) &&
               std::isfinite(rebase_threshold_m) && rebase_threshold_m > 0.0;
    }

    DVec3 origin_meters() const { return origin.to_meters(); }

    DVec3 local_to_world(const DVec3& local_m) const {
        return origin_meters() + orientation * local_m;
    }

    DVec3 world_to_local(const DVec3& world_m) const {
        return glm::conjugate(orientation) * (world_m - origin_meters());
    }

    DVec3 local_direction_to_world(const DVec3& local_direction) const {
        return orientation * local_direction;
    }

    DVec3 world_direction_to_local(const DVec3& world_direction) const {
        return glm::conjugate(orientation) * world_direction;
    }

    /// The only world->render conversion allowed: subtract in double, cast the
    /// small remainder to float. Keeping this in one function makes the policy
    /// auditable with a grep.
    static Vec3 camera_relative_float(const DVec3& world_m, const DVec3& camera_world_m) {
        return relative_to_float(world_m, camera_world_m);
    }

    /// Moves the origin if the camera has travelled beyond the threshold.
    /// Returns true when the frame was rebased.
    bool update(const DVec3& camera_world_m) {
        if (!aether::is_finite(camera_world_m) || !valid()) return false;
        const DVec3 delta = camera_world_m - origin_meters();
        if (glm::length2(delta) <= rebase_threshold_m * rebase_threshold_m) return false;
        return rebase_to(camera_world_m);
    }

    /// Rebases to an explicit absolute position. Returns false for invalid input
    /// (the caller must not shift physics in that case).
    bool rebase_to(const DVec3& new_origin_world_m) {
        if (!aether::is_finite(new_origin_world_m)) return false;
        WorldPosition next;
        if (!WorldPosition::from_meters(new_origin_world_m, next)) return false;
        origin = next;
        return true;
    }

    /// Sets the local +Y axis from a world up vector; `north_hint` selects the
    /// tangent direction that becomes local +Z.
    bool set_orientation_from_up(const DVec3& world_up, const DVec3& north_hint) {
        if (!aether::is_finite(world_up) || !aether::is_finite(north_hint)) return false;
        if (!(glm::length2(world_up) > 0.0)) return false;
        orientation = orientation_from_up(world_up, north_hint);
        return aether::is_finite(orientation);
    }

    /// Gravity vector for a local simulation whose +Y is up.
    DVec3 local_gravity(f64 surface_gravity_m_s2) const {
        return DVec3(0.0, -std::abs(surface_gravity_m_s2), 0.0);
    }
};

}  // namespace aether
