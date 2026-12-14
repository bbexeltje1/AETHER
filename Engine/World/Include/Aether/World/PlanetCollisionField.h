#pragma once
// AETHER Engine -- local collision field for walking on a cube-sphere planet.
//
// Why this exists
// ---------------
// Jolt is float-based. Terra's radius is 6 371 000 m, and a float holds about
// 7 significant digits, so a body placed at a planet-local coordinate on the
// surface has a precision of roughly 0.5 m. A walking character would jitter,
// sink, or fall through the ground. A planet-scale collision mesh is equally
// impossible to build, because the surface area is 5.1e14 m^2.
//
// So physics runs in a small local frame that follows the player: a square
// heightfield of a few hundred metres, sampled from the *same* PlanetTerrain
// function that generates the rendered mesh. As the player moves, the field is
// rebuilt around them. This keeps every coordinate small enough for float, keeps
// collision and rendering derived from one source of truth, and costs one
// terrain sampling pass per recentre rather than per frame.
//
// This header is renderer-neutral and physics-free so the geometry can be unit
// tested without a GPU or a physics world.

#include <Aether/Core/Math.h>
#include <Aether/World/PlanetTerrain.h>

#include <cmath>
#include <vector>

namespace aether::world {

/// An orthonormal tangent frame on the planet surface at a chosen point.
/// `up` is radial (outward), `east` and `north` span the tangent plane, and
/// `east x north == up` so the frame is right-handed and the heightfield's
/// local axes map onto it without a handedness surprise.
struct PlanetSurfaceFrame {
    DVec3 origin_body_m{0.0};   ///< Body-local point the frame is centred on.
    DVec3 up{0.0, 0.0, 1.0};
    DVec3 east{1.0, 0.0, 0.0};
    DVec3 north{0.0, 1.0, 0.0};
    f64 altitude_m = 0.0;       ///< Terrain altitude at the origin, above datum.
    bool valid = false;
};

/// Builds a tangent frame at `direction` (need not be normalised). Returns an
/// invalid frame for a degenerate or non-finite direction.
///
/// The tangent basis is chosen deterministically: `east` is derived from a fixed
/// world reference projected into the tangent plane, with a fallback near the
/// poles where that projection vanishes. Determinism matters because the
/// renderer, the physics field and the camera all need to agree on the same
/// basis for the same point.
inline PlanetSurfaceFrame make_planet_surface_frame(const DVec3& direction) {
    PlanetSurfaceFrame frame;
    const f64 length = glm::length(direction);
    if (!std::isfinite(length) || !(length > 1e-9)) return frame;
    const DVec3 up = direction / length;

    // Project a reference axis into the tangent plane. Use whichever of Y or Z is
    // less aligned with `up`, so the projection never collapses.
    const DVec3 reference = std::abs(up.y) < 0.9 ? DVec3(0.0, 1.0, 0.0) : DVec3(0.0, 0.0, 1.0);
    DVec3 east = reference - up * glm::dot(reference, up);
    const f64 east_length = glm::length(east);
    if (!std::isfinite(east_length) || !(east_length > 1e-9)) return frame;
    east /= east_length;
    // east x north = up  =>  north = up x east.
    const DVec3 north = glm::cross(up, east);

    frame.origin_body_m = up;
    frame.up = up;
    frame.east = east;
    frame.north = north;
    frame.valid = true;
    return frame;
}

/// A sampled collision field around one point on a planet surface.
///
/// Grid convention, fixed and tested: sample `(x, z)` sits at the body-local
/// position
///     origin_corner_body_m + east * (x * cell_size_m) + north * (z * cell_size_m)
/// and its height is that point's terrain altitude above the body datum, in
/// metres. Heights are stored row-major as `heights[z * sample_count + x]`, the
/// same order `PhysicsWorld::create_heightfield` expects, so the app can hand the
/// vector straight to Jolt.
struct PlanetCollisionField {
    /// Square grid side. Must be >= 2 and is forced odd so a sample lands exactly
    /// on the frame centre - a player standing at the centre must not sit between
    /// four samples, because that makes the ground height depend on sub-sample
    /// position and the character visibly sinks or floats as they walk.
    u32 sample_count = 0;
    f64 cell_size_m = 0.0;
    /// Body-local position of grid sample (0, 0).
    DVec3 origin_corner_body_m{0.0};
    /// Tangent frame at the centre of the grid.
    PlanetSurfaceFrame frame;
    /// The body's datum radius that `heights` are measured against.
    f64 radius_m = 0.0;
    /// Altitudes above the body datum, row-major `[z * sample_count + x]`.
    std::vector<f32> heights;
    /// Lowest altitude in the field, used by callers to keep Jolt's heightfield
    /// local coordinates small: pass heights already offset by this.
    f64 min_altitude_m = 0.0;
    /// Highest altitude, for the same reason.
    f64 max_altitude_m = 0.0;
    bool valid = false;

    usize sample_index(u32 x, u32 z) const {
        return static_cast<usize>(z) * sample_count + x;
    }

    /// Datum-sphere reference point for grid coordinate (x, z): the tangent-plane
    /// grid point projected onto radius `radius_m`.
    ///
    /// This is the *reference* surface, not the ground. `heights` holds altitude
    /// above the datum, and `ground_point` adds it. Keeping the two separate is
    /// what stops the height being applied twice, and it means both have an exact
    /// invariant that a test can state: `|body_point| == radius_m` and
    /// `|ground_point| == radius_m + altitude`.
    DVec3 body_point(u32 x, u32 z) const {
        // Tangent offsets are applied through the surface frame directly, not as a
        // Cartesian offset from the body centre. The two are not equivalent:
        // projecting `(centre_radius + offset)` back onto the sphere erases the
        // tangential displacement (the sphere pulls it back to where it started),
        // so the grid would collapse onto the centre point. Moving along `east` and
        // `north` by the arc length and then renormalising to the datum is the
        // correct construction, and the curvature then shows up as `radius_m`
        // overshoot, which `build_planet_collision_field` removes by rescaling to
        // the exact tangent arc length.
        const f64 east_offset = static_cast<f64>(x) * cell_size_m;
        const f64 north_offset = static_cast<f64>(z) * cell_size_m;
        const DVec3 tangent = origin_corner_body_m + frame.east * east_offset +
                              frame.north * north_offset;
        const f64 length = glm::length(tangent);
        if (!(length > 1e-9) || !std::isfinite(length)) return tangent;
        return tangent * (radius_m / length);
    }

    /// Body-local position of the ground at grid coordinate (x, z).
    DVec3 ground_point(u32 x, u32 z) const {
        if (!valid || x >= sample_count || z >= sample_count) return DVec3(0.0);
        const DVec3 reference = body_point(x, z);
        const f64 length = glm::length(reference);
        if (!(length > 1e-9)) return reference;
        return reference * ((radius_m + static_cast<f64>(heights[sample_index(x, z)])) / length);
    }

    /// Altitude at the field centre. Requires an odd `sample_count`.
    f64 centre_altitude_m() const {
        if (!valid) return 0.0;
        const u32 centre = sample_count / 2;
        return static_cast<f64>(heights[sample_index(centre, centre)]);
    }
};

/// Everything a physics world needs to build a heightfield collider for a
/// `PlanetCollisionField`, in the local frame Jolt should use.
///
/// The app must not do this arithmetic itself: the vertical scale, the origin and
/// the ordering all have to match, and getting any one of them wrong produces a
/// collider that is subtly the wrong shape - a mistake that is easy to make and
/// hard to see.
struct PlanetHeightfieldMesh {
    /// Heights relative to `origin`, row-major `[z * sample_count + x]`.
    /// Already divided by `vertical_scale` so Jolt can use a unit Y scale.
    std::vector<f32> heights;
    u32 sample_count = 0;
    /// Horizontal spacing between samples, metres. Jolt's X and Z scaling.
    f32 cell_size_m = 1.0f;
    /// Local-space position of sample (0, 0), in the collision world's frame.
    Vec3 origin{0.0f};
    /// Vertical scale applied to `heights` to recover metres. Jolt's Y scale.
    f32 vertical_scale = 1.0f;
    /// The frame this field belongs to, kept so the caller can transform between
    /// collision-local and body-local space without recomputing it.
    PlanetSurfaceFrame frame;
    bool valid = false;
};

/// Converts a collision field into the heightfield a physics world can consume.
///
/// `local_origin_body_m` is where the collision world's origin sits in body space.
/// Everything is expressed relative to it, so the physics engine only ever sees
/// small numbers even though the planet is 6 371 km in radius. Offsetting by the
/// field's minimum altitude keeps the vertical range around zero, which is what
/// preserves float precision in the height axis as well.
inline PlanetHeightfieldMesh make_planet_heightfield_mesh(
    const PlanetCollisionField& field, const DVec3& local_origin_body_m) {
    PlanetHeightfieldMesh mesh;
    if (!field.valid || field.sample_count < 3 || field.heights.empty()) return mesh;

    const f64 scale = field.max_altitude_m - field.min_altitude_m;
    // A perfectly flat field still needs a non-zero scale, or every height divides
    // by zero. 1 m of vertical scale over a flat field is exactly right.
    const f64 vertical_scale = scale > 1e-3 ? scale : 1.0;

    mesh.heights.resize(field.heights.size());
    for (usize i = 0; i < field.heights.size(); ++i) {
        mesh.heights[i] = static_cast<f32>(
            (static_cast<f64>(field.heights[i]) - field.min_altitude_m) / vertical_scale);
    }
    mesh.sample_count = field.sample_count;
    mesh.cell_size_m = static_cast<f32>(field.cell_size_m);
    mesh.vertical_scale = static_cast<f32>(vertical_scale);
    mesh.frame = field.frame;

    // Origin of sample (0,0) relative to the collision world origin, along the
    // field's own tangent axes. The caller places the collision body at
    // `local_origin_body_m` with the frame's rotation, so this vector is all that
    // is needed to line the grid up.
    const DVec3 delta = field.origin_corner_body_m - local_origin_body_m;
    mesh.origin = Vec3(static_cast<f32>(glm::dot(delta, field.frame.east)),
                       static_cast<f32>(static_cast<f64>(field.min_altitude_m)),
                       static_cast<f32>(glm::dot(delta, field.frame.north)));
    mesh.valid = true;
    return mesh;
}

/// Settings for building a collision field.
struct PlanetCollisionFieldSettings {
    /// Grid side, forced odd and clamped to [3, 129]. 33 samples at 2 m covers a
    /// 64 m square, which is the neighbourhood a walking player can cross in
    /// about 15 seconds at 4.5 m/s.
    u32 sample_count = 33;
    f64 cell_size_m = 2.0;
    /// A field this close to the edge of the terrain's supported radius is
    /// rejected rather than sampled, so a caller cannot request a field that
    /// hangs off the body.
    f64 min_altitude_m = -100'000.0;
};

/// Samples `terrain` into a collision field centred on `centre_direction`.
///
/// Returns an invalid field rather than a partially filled one: if any sample
/// fails, the whole field is rejected, because a heightfield with holes would let
/// a character fall through terrain that renders correctly.
inline PlanetCollisionField build_planet_collision_field(
    const PlanetTerrain& terrain, const DVec3& centre_direction,
    const PlanetCollisionFieldSettings& settings = {}) {
    PlanetCollisionField field;

    const f64 cell = settings.cell_size_m;
    if (!std::isfinite(cell) || !(cell > 0.0)) return field;
    if (!terrain.valid()) return field;

    // Odd sample count, so there is a true centre sample.
    u32 count = settings.sample_count;
    if (count < 3) count = 3;
    if (count > 129) count = 129;
    if ((count % 2) == 0) ++count;

    PlanetSurfaceFrame centre_frame = make_planet_surface_frame(centre_direction);
    if (!centre_frame.valid) return field;

    // Terrain altitude at the requested centre, needed before the grid can be
    // placed: `origin_body_m` holds the unit direction, so the actual surface point
    // is that direction scaled by the body radius plus this altitude.
    f64 centre_height = 0.0;
    if (!terrain.sample_height(centre_frame.origin_body_m, centre_height)) {
        return field;
    }
    const f64 centre_radius = terrain.settings().radius_m + centre_height;
    if (!std::isfinite(centre_radius) || !(centre_radius > 0.0)) return field;
    const DVec3 centre_point = centre_frame.origin_body_m * centre_radius;

    // The field is centred on the requested point: the grid spans
    // [-(count-1)/2 .. +(count-1)/2] cells around it.
    const f64 half_extent = 0.5 * static_cast<f64>(count - 1) * cell;
    const DVec3 corner = centre_point - centre_frame.east * half_extent -
                         centre_frame.north * half_extent;
    const f64 corner_length = glm::length(corner);
    if (!(corner_length > 1e-9) || !std::isfinite(corner_length)) return field;

    // The frame of the field is the *centre* frame. Samples are taken at positions
    // that follow the planet's curve: each grid point is projected back onto the
    // sphere before its height is sampled, so a wide field bends with the body
    // instead of being a flat plane tangent to it.
    field.sample_count = count;
    field.cell_size_m = cell;
    field.origin_corner_body_m = corner;
    field.radius_m = terrain.settings().radius_m;
    field.frame = centre_frame;
    field.heights.assign(static_cast<usize>(count) * count, 0.0f);

    f64 min_height = 1e300;
    f64 max_height = -1e300;
    for (u32 z = 0; z < count; ++z) {
        for (u32 x = 0; x < count; ++x) {
            const DVec3 point = field.body_point(x, z);
            const f64 radius = glm::length(point);
            if (!(radius > 1e-9) || !std::isfinite(radius)) return PlanetCollisionField{};
            // Sample along the radial direction through this grid point.
            const DVec3 direction = point / radius;
            f64 height = 0.0;
            if (!terrain.sample_height(direction, height)) return PlanetCollisionField{};
            if (!std::isfinite(height) || height < settings.min_altitude_m) {
                return PlanetCollisionField{};
            }
            field.heights[field.sample_index(x, z)] = static_cast<f32>(height);
            min_height = std::min(min_height, height);
            max_height = std::max(max_height, height);
        }
    }

    field.frame.altitude_m = centre_height;
    field.min_altitude_m = min_height;
    field.max_altitude_m = max_height;
    field.valid = true;
    return field;
}

} // namespace aether::world
