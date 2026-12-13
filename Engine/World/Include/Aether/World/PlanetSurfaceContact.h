#pragma once
// AETHER Engine -- resolving a moving point against planetary terrain.
//
// The terrain of a celestial body is a radial height field: for a body-local
// direction `u` the surface sits at `radius_m + height(u)`. Physics and gameplay
// need three things from that field before a craft, character or probe can stand
// on it:
//
//   1. how high the ground is under me (altitude), from a cheap sample;
//   2. which way it faces (an analytic normal, not the patch's triangle normal,
//      so it is continuous across patch and LOD boundaries);
//   3. what happens when I touch it -- slide along the slope, stop the inward
//      motion, or stay where I am when the slope is too steep to stand on.
//
// This header owns (1)-(3) as pure functions over the terrain sampler, so they can
// be tested deterministically without a GPU or a physics engine. `PhysicsWorld`
// and a future Vulkan-side collision path both consume the same results, which is
// why it lives in World rather than Physics.
//
// Precision rule: everything here is body-local double precision. Callers subtract
// the body position in double and only narrow when uploading to a GPU.

#include <Aether/Core/Math.h>

#include <algorithm>
#include <cmath>

namespace aether::world {

/// Sampled ground under a body-local point.
struct PlanetSurfaceSample {
    bool valid = false;
    /// Height above the reference sphere, in metres.
    f64 height_m = 0.0;
    /// Signed separation from the point to the surface along the radial: positive
    /// above the ground, negative below it.
    f64 altitude_m = 0.0;
    /// Unit surface normal in body-local space.
    DVec3 normal{0.0, 1.0, 0.0};
    /// Slope in radians away from the local vertical: 0 is flat, pi/2 is a wall.
    f64 slope_radians = 0.0;
    /// Unit local up at the point (radial direction).
    DVec3 up{0.0, 1.0, 0.0};
};

/// Result of attempting to rest a point on the surface.
struct PlanetGroundContact {
    bool touched = false;      ///< The point was at or below the surface.
    bool stood = false;        ///< It was placed on the ground and is supported.
    bool slid = false;         ///< Slope exceeded the limit, so it keeps sliding.
    DVec3 position{0.0};       ///< Corrected body-local position.
    DVec3 velocity{0.0};       ///< Corrected body-local velocity.
    PlanetSurfaceSample surface;
};

/// Samples the surface under `body_relative_m`.
///
/// `sample_height` maps a unit direction to a height above the reference sphere.
/// The normal is a central difference of the same function in a tangent basis, so
/// it is independent of which patch the point happens to be over.
template <typename SampleHeightFn>
bool sample_planet_surface(const DVec3& body_relative_m, f64 radius_m, f64 epsilon_m,
                           SampleHeightFn&& sample_height, PlanetSurfaceSample& out) {
    if (!aether::is_finite(body_relative_m) || !std::isfinite(radius_m) || !(radius_m > 0.0) ||
        !std::isfinite(epsilon_m) || !(epsilon_m > 0.0)) {
        return false;
    }
    const f64 distance = glm::length(body_relative_m);
    if (!(distance > 1e-9)) return false;
    const DVec3 up = body_relative_m / distance;

    f64 height = 0.0;
    if (!sample_height(up, height) || !std::isfinite(height)) return false;

    // Tangent basis: east then north, the same convention PlanetPatch uses so the
    // analytic normals agree with the rendered geometry.
    const DVec3 reference = std::abs(up.y) < 0.95 ? DVec3(0.0, 1.0, 0.0)
                                                  : DVec3(1.0, 0.0, 0.0);
    DVec3 east = glm::cross(reference, up);
    const f64 east_length = glm::length(east);
    if (!(east_length > 1e-12)) return false;
    east /= east_length;
    const DVec3 north = glm::cross(up, east);

    const f64 angular_epsilon = epsilon_m / radius_m;
    const DVec3 east_direction = glm::normalize(up + east * angular_epsilon);
    const DVec3 west_direction = glm::normalize(up - east * angular_epsilon);
    const DVec3 north_direction = glm::normalize(up + north * angular_epsilon);
    const DVec3 south_direction = glm::normalize(up - north * angular_epsilon);

    f64 h_east = 0.0;
    f64 h_west = 0.0;
    f64 h_north = 0.0;
    f64 h_south = 0.0;
    if (!sample_height(east_direction, h_east) || !sample_height(west_direction, h_west) ||
        !sample_height(north_direction, h_north) || !sample_height(south_direction, h_south)) {
        return false;
    }
    const f64 scale = 2.0 * epsilon_m;
    const DVec3 normal = up - east * ((h_east - h_west) / scale) -
                             north * ((h_north - h_south) / scale);
    const f64 normal_length = glm::length(normal);
    if (!(normal_length > 1e-12) || !aether::is_finite(normal)) return false;

    out.up = up;
    out.height_m = height;
    out.normal = normal / normal_length;
    out.altitude_m = distance - (radius_m + height);
    out.slope_radians = std::acos(std::clamp(glm::dot(out.normal, up), -1.0, 1.0));
    out.valid = true;
    return true;
}

/// Rests a point on the terrain.
///
/// Behaviour, in order:
///  * Above the ground by more than `snap_distance_m`: nothing happens.
///  * Within `snap_distance_m` of the ground, or below it: the point is placed
///    exactly on the surface and its inward (radial) velocity is removed, which is
///    what stops a fall rather than bouncing it.
///  * On a slope steeper than `max_slope_radians`: the point is still lifted out of
///    the ground, but it is reported as sliding and keeps its tangential velocity
///    so gravity can pull it down the slope.
///  * Tangential velocity is preserved in every case: sliding along the ground must
///    not feel like hitting a wall.
///
/// Returns false (leaving `out` untouched) when the surface cannot be sampled.
template <typename SampleHeightFn>
bool resolve_planet_ground_contact(const DVec3& body_relative_m, const DVec3& velocity_m_s,
                                   f64 radius_m, f64 snap_distance_m, f64 epsilon_m,
                                   f64 max_slope_radians, SampleHeightFn&& sample_height,
                                   PlanetGroundContact& out) {
    if (!aether::is_finite(velocity_m_s) || !std::isfinite(snap_distance_m) ||
        !(snap_distance_m >= 0.0) || !std::isfinite(max_slope_radians) ||
        max_slope_radians < 0.0 || max_slope_radians > 1.5707963267948966) {
        return false;
    }

    PlanetSurfaceSample surface;
    if (!sample_planet_surface(body_relative_m, radius_m, epsilon_m, sample_height, surface)) {
        return false;
    }

    PlanetGroundContact contact;
    contact.surface = surface;
    if (surface.altitude_m > snap_distance_m) {
        contact.position = body_relative_m;
        contact.velocity = velocity_m_s;
        out = contact;
        return true;
    }

    // Place the point on the surface: its radial distance becomes the sampled
    // surface radius at this direction.
    const f64 distance = glm::length(body_relative_m);
    const f64 surface_radius = radius_m + surface.height_m;
    contact.touched = true;
    contact.position = (body_relative_m / distance) * surface_radius;

    // Split velocity into the surface's normal and tangent components. Only the
    // inward part is removed: walking up a hill must not lose forward speed.
    const DVec3 normal = surface.normal;
    const f64 normal_speed = glm::dot(velocity_m_s, normal);
    DVec3 tangent_velocity = velocity_m_s - normal * normal_speed;
    const bool too_steep = surface.slope_radians > max_slope_radians;
    if (normal_speed < 0.0) {
        // Softly kill the inward component; a small outwards remainder would make
        // the point skip along the ground.
        tangent_velocity = velocity_m_s - normal * std::min(normal_speed, 0.0);
    }
    contact.velocity = tangent_velocity;
    contact.slid = too_steep;
    contact.stood = !too_steep;
    out = contact;
    return true;
}

} // namespace aether::world
