#pragma once

#include <Aether/Game/Terrain/Terrain.h>
#include <Aether/Physics/Vehicle.h>

namespace aether::game {

/// Convert the authored material coefficient into a dimensionless multiplier.
/// Jolt already combines each wheel's tread friction with the heightfield body's
/// friction. Multiplying that combined value by the raw terrain coefficient again
/// double-counts the surface and reduced dry-sand track traction to ~0.6. Use dry
/// sand (0.45) as the calibration point: it yields 1.0, looser soil can provide
/// more bite, and saturated ground still reduces traction.
inline constexpr f32 kTerrainGripReferenceCoefficient = 0.45f;

inline SurfaceGrip terrain_surface_grip(const Terrain& terrain,
                                        const Vec3& contact_position) {
    const f32 coefficient = std::max(0.0f, terrain.properties_at_world(
        contact_position.x, contact_position.z).friction);
    const f32 multiplier = coefficient / kTerrainGripReferenceCoefficient;
    return SurfaceGrip{multiplier, multiplier};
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
