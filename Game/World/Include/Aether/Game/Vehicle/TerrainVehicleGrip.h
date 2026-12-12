#pragma once

#include <Aether/Game/Terrain/Terrain.h>
#include <Aether/Physics/Vehicle.h>

namespace aether::game {

/// Convert the terrain's authored friction coefficient into the vehicle's
/// per-wheel grip multiplier. Jolt still combines this with the tire curve and
/// collision body's friction; the same terrain materials therefore remain
/// usable for non-vehicle contacts without coupling Engine/ to Game/.
inline SurfaceGrip terrain_surface_grip(const Terrain& terrain,
                                        const Vec3& contact_position) {
    const f32 coefficient = std::max(0.0f, terrain.properties_at_world(
        contact_position.x, contact_position.z).friction);
    return SurfaceGrip{coefficient, coefficient};
}

/// Convenience adapter for `Vehicle::set_surface_grip_provider`. The terrain
/// must outlive the returned provider and must not be mutated concurrently with
/// physics-step sampling.
inline SurfaceGripProvider make_terrain_surface_grip_provider(const Terrain& terrain) {
    return [&terrain](const Vec3& position, u32) {
        return terrain_surface_grip(terrain, position);
    };
}

} // namespace aether::game
