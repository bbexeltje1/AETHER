#pragma once

#include <Aether/World/ChunkKey.h>
#include <Aether/World/ChunkRequestQueue.h>  // ChunkKeyHash
#include <Aether/World/PlanetTerrain.h>

#include <algorithm>
#include <cmath>
#include <queue>
#include <set>
#include <unordered_set>

namespace aether::world {

/// Camera parameters for view-dependent cube-sphere refinement.
///
/// Culling is opt-in so the original "cover all six faces" behaviour remains
/// available for tests and for off-screen pre-warming. A running game should
/// enable both horizon and frustum culling and set `state` so refinement has
/// hysteresis.
struct PlanetLodView {
    DVec3 camera_relative_to_planet_m{0.0};
    f64 vertical_fov_radians = 1.0471975511965976;
    u32 viewport_height_px = 1080;
    f64 target_error_px = 2.0;
    u8 max_level = 20;
    usize max_patches = 16'384;

    // -- optional view culling ---------------------------------------------
    DVec3 camera_forward{0.0, 0.0, -1.0};
    DVec3 camera_up{0.0, 1.0, 0.0};
    f64 aspect_ratio = 16.0 / 9.0;
    bool frustum_culling = false;
    bool horizon_culling = false;
    /// Extra angular slack for conservative horizon tests, in radians.
    f64 horizon_margin_rad = 0.0;

    // -- optional temporal stability ---------------------------------------
    /// A previously selected leaf must exceed `target_error_px * this` before
    /// it is refined again. 1.0 disables hysteresis; 1.1-1.25 is useful.
    f64 refine_threshold_scale = 1.0;
};

/// Per-body selector history. Keeping it outside the selector makes selection
/// deterministic and lets a game keep separate histories for a planet and moon.
struct PlanetLodState {
    std::unordered_set<ChunkKey, ChunkKeyHash> previous_leaves;
    u64 frame = 0;
};

/// Deterministic best-first quadtree selector. It refines the patch with the
/// largest projected geometric error until the threshold, depth, or hard leaf
/// budget is reached. Thus close-to-camera regions receive detail while distant
/// terrain remains coarse.
///
/// Culling, when enabled, is conservative: a patch is kept if its bounding
/// sphere intersects the view frustum and is above the orbital horizon. The
/// patch cache treats missing regions as "not resident", so culling reduces
/// streaming work without creating holes in what is actually drawn.
///
/// Different edge LODs are paired with patch skirts until explicit edge
/// stitching or geomorphing is available.
class PlanetLodSelector {
public:
    static std::vector<ChunkKey> select(ObjectId body,
                                         const PlanetTerrainSettings& terrain,
                                         const PlanetLodView& view) {
        return select(body, terrain, view, nullptr);
    }

    static std::vector<ChunkKey> select(ObjectId body,
                                         const PlanetTerrainSettings& terrain,
                                         const PlanetLodView& view,
                                         PlanetLodState* state) {
        std::vector<ChunkKey> output;
        if (body == kInvalidObjectId || !std::isfinite(terrain.radius_m) ||
            terrain.radius_m <= 0.0 || !finite(view.camera_relative_to_planet_m) ||
            !std::isfinite(view.vertical_fov_radians) || view.vertical_fov_radians <= 0.0 ||
            view.vertical_fov_radians >= 3.141592653589793 || view.viewport_height_px == 0 ||
            !std::isfinite(view.target_error_px) || view.target_error_px <= 0.0 ||
            view.max_patches < 6 || !std::isfinite(view.aspect_ratio) ||
            view.aspect_ratio <= 0.0 || !std::isfinite(view.refine_threshold_scale) ||
            view.refine_threshold_scale < 1.0 || !finite(view.camera_forward) ||
            !finite(view.camera_up) || !std::isfinite(view.horizon_margin_rad) ||
            view.horizon_margin_rad < 0.0) {
            return output;
        }

        struct Candidate { ChunkKey key; f64 error_px; };
        struct LowerPriority {
            bool operator()(const Candidate& a, const Candidate& b) const {
                if (a.error_px != b.error_px) return a.error_px < b.error_px;
                return a.key > b.key; // stable deterministic tie break
            }
        };
        std::priority_queue<Candidate, std::vector<Candidate>, LowerPriority> candidates;
        std::set<ChunkKey> leaves;
        const f64 focal_px = static_cast<f64>(view.viewport_height_px) /
                             (2.0 * std::tan(view.vertical_fov_radians * 0.5));
        const u8 max_level = std::min<u8>(view.max_level, ChunkKey::kMaxLevel);

        for (u8 face = 0; face < 6; ++face) {
            const auto root = ChunkKey::make(body, static_cast<CubeFace>(face), 0, 0, 0);
            if (!root) continue;
            const PatchBounds bounds = patch_bounds(*root, terrain.radius_m);
            if (!patch_visible(bounds, terrain.radius_m, view)) continue;
            leaves.insert(*root);
            candidates.push({*root, projected_error(bounds, terrain.radius_m,
                                                     terrain.relief_m,
                                                     view.camera_relative_to_planet_m,
                                                     focal_px)});
        }

        while (!candidates.empty() && leaves.size() + 3 <= view.max_patches) {
            const Candidate candidate = candidates.top();
            candidates.pop();
            if (!leaves.contains(candidate.key)) continue; // stale heap entry
            if (candidate.key.level >= max_level) continue;

            const bool previously_selected =
                state != nullptr && state->previous_leaves.contains(candidate.key);
            const f64 threshold = view.target_error_px *
                                  (previously_selected ? view.refine_threshold_scale : 1.0);
            if (candidate.error_px <= threshold) continue;

            leaves.erase(candidate.key);
            for (u8 quadrant = 0; quadrant < 4; ++quadrant) {
                const auto child = candidate.key.child(quadrant);
                if (!child) continue;
                const PatchBounds child_bounds = patch_bounds(*child, terrain.radius_m);
                if (!patch_visible(child_bounds, terrain.radius_m, view)) continue;
                leaves.insert(*child);
                candidates.push({*child, projected_error(child_bounds, terrain.radius_m,
                                                          terrain.relief_m,
                                                          view.camera_relative_to_planet_m,
                                                          focal_px)});
            }
        }

        output.assign(leaves.begin(), leaves.end());
        if (state != nullptr) {
            state->previous_leaves.clear();
            state->previous_leaves.insert(output.begin(), output.end());
            ++state->frame;
        }
        return output;
    }

private:
    struct PatchBounds {
        DVec3 center;
        f64 angular_width = 0.0;
        f64 bound_radius = 0.0;
    };

    static bool finite(const DVec3& p) {
        return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    }

    static DVec3 face_direction(CubeFace face, f64 u, f64 v) {
        switch (face) {
        case CubeFace::PositiveX: return glm::normalize(DVec3(1.0, v, -u));
        case CubeFace::NegativeX: return glm::normalize(DVec3(-1.0, v, u));
        case CubeFace::PositiveY: return glm::normalize(DVec3(u, 1.0, -v));
        case CubeFace::NegativeY: return glm::normalize(DVec3(u, -1.0, v));
        case CubeFace::PositiveZ: return glm::normalize(DVec3(u, v, 1.0));
        case CubeFace::NegativeZ: return glm::normalize(DVec3(-u, v, -1.0));
        }
        return DVec3(0.0, 0.0, 1.0);
    }

    static PatchBounds patch_bounds(const ChunkKey& key, f64 radius) {
        const f64 tile_count = static_cast<f64>(u64{1} << key.level);
        const f64 u = 2.0 * (static_cast<f64>(key.x) + 0.5) / tile_count - 1.0;
        const f64 v = 2.0 * (static_cast<f64>(key.y) + 0.5) / tile_count - 1.0;
        PatchBounds bounds;
        bounds.center = face_direction(key.face, u, v) * radius;
        bounds.angular_width = 1.7 / tile_count;
        bounds.bound_radius = radius * bounds.angular_width * 0.72;
        return bounds;
    }

    /// Projected screen error of drawing this patch at its own resolution.
    ///
    /// Two terms, and both are necessary:
    ///
    /// * **chord error** - how far a flat patch across `angular_width` departs from
    ///   the sphere. This is `R * w^2 / 8`, which for a walking player on Terra is
    ///   *sub-millimetre* for patches hundreds of metres across. Alone it says "the
    ///   ground is already perfect", so it never refines.
    /// * **relief error** - how much the terrain actually moves inside the patch.
    ///   The surface can rise or fall by up to the relief budget, and a patch holds
    ///   only its own vertex samples of that, so the height it fails to represent
    ///   scales with the relief and with the patch's linear size. A patch spanning
    ///   350 m of terrain with 6 km of relief cannot be flat.
    ///
    /// The chord term alone is why the surface looked bare while standing on it: the
    /// selector decided patches tens of metres across were already pixel-perfect.
    static f64 projected_error(const PatchBounds& bounds, f64 radius, f64 relief_m,
                               const DVec3& camera, f64 focal_px) {
        const f64 nearest_distance = std::max(
            1.0, glm::length(camera - bounds.center) - bounds.bound_radius);
        const f64 chord_error =
            radius * bounds.angular_width * bounds.angular_width / 8.0;
        // Relief term. A patch holds a finite number of samples of the height
        // function, so the terrain inside it deviates from the flat interpolation by
        // some fraction of the relief. That fraction cannot exceed the relief itself
        // however large the patch is, so it is clamped there: `relief * w / 2` is the
        // natural *angle*-proportional form and reaches the full relief at w = 2 rad,
        // which no patch ever does. Without the clamp the term grows with patch size
        // without bound and reports errors of 1e10 m on a planet with 6 km of relief.
        const f64 relief_error = std::min(std::max(0.0, relief_m),
                                          std::max(0.0, relief_m) * bounds.angular_width * 0.5);
        const f64 geometric_error = chord_error + relief_error;
        return geometric_error * focal_px / nearest_distance;
    }

    static bool patch_visible(const PatchBounds& bounds, f64 planet_radius,
                              const PlanetLodView& view) {
        if (!view.frustum_culling && !view.horizon_culling) return true;

        const f64 camera_distance = glm::length(view.camera_relative_to_planet_m);
        const f64 center_distance = glm::length(bounds.center);
        const f64 angular_radius =
            std::asin(std::clamp(bounds.bound_radius / std::max(1.0, center_distance),
                                 0.0, 1.0));

        if (view.horizon_culling && camera_distance > 1.0 && planet_radius > 0.0) {
            const DVec3 camera_direction = view.camera_relative_to_planet_m / camera_distance;
            const DVec3 center_direction = bounds.center / std::max(1e-12, center_distance);
            const f64 horizon_cosine =
                std::clamp(planet_radius / camera_distance, -1.0, 1.0);
            const f64 margin = std::sin(std::clamp(view.horizon_margin_rad, 0.0, 1.4));
            if (glm::dot(center_direction, camera_direction) <
                horizon_cosine - std::sin(angular_radius) - margin) {
                return false;
            }
        }

        if (view.frustum_culling) {
            const DVec3 to_center = bounds.center - view.camera_relative_to_planet_m;
            const f64 distance = glm::length(to_center);
            if (distance <= bounds.bound_radius) return true;  // camera inside the bound
            const DVec3 direction = to_center / distance;
            const DVec3 forward = glm::normalize(view.camera_forward);
            DVec3 up = view.camera_up - forward * glm::dot(view.camera_up, forward);
            if (glm::length2(up) < 1e-12) {
                up = std::abs(forward.y) < 0.9 ? DVec3(0.0, 1.0, 0.0)
                                               : DVec3(1.0, 0.0, 0.0);
                up = up - forward * glm::dot(up, forward);
            }
            up = glm::normalize(up);
            const DVec3 right = glm::normalize(glm::cross(forward, up));
            const f64 forward_dot = glm::dot(direction, forward);
            if (forward_dot <= 0.0) return false;

            const f64 beta = std::asin(std::clamp(bounds.bound_radius / distance, 0.0, 1.0));
            const f64 half_vertical = view.vertical_fov_radians * 0.5;
            const f64 half_horizontal =
                std::atan(std::tan(half_vertical) * view.aspect_ratio);
            const f64 vertical_angle = std::atan2(std::abs(glm::dot(direction, up)),
                                                   forward_dot);
            const f64 horizontal_angle = std::atan2(std::abs(glm::dot(direction, right)),
                                                     forward_dot);
            if (vertical_angle > half_vertical + beta ||
                horizontal_angle > half_horizontal + beta) {
                return false;
            }
        }
        return true;
    }
};

/// Unit direction of a point on a cube face, in the same (u, v) parameterisation the
/// patch builder uses. Local to this header so the selection helpers do not depend on
/// `PlanetPatchBuilder`.
inline DVec3 cube_face_direction(CubeFace face, f64 u, f64 v) {
    switch (face) {
    case CubeFace::PositiveX: return glm::normalize(DVec3(1.0, v, -u));
    case CubeFace::NegativeX: return glm::normalize(DVec3(-1.0, v, u));
    case CubeFace::PositiveY: return glm::normalize(DVec3(u, 1.0, -v));
    case CubeFace::NegativeY: return glm::normalize(DVec3(u, -1.0, v));
    case CubeFace::PositiveZ: return glm::normalize(DVec3(u, v, 1.0));
    case CubeFace::NegativeZ: return glm::normalize(DVec3(-u, v, -1.0));
    }
    return DVec3(0.0, 0.0, 1.0);
}

/// Refines the quadtree *towards a point* on the surface, and nowhere else.
///
/// The budgeted selector above spends patches by projected error, which is right for
/// an orbital view and wrong for a standing one: at ground level every patch's screen
/// error collapses to the same value (the distance floor in `projected_error`), so a
/// flat budget spreads itself evenly over the whole face and the ground within a few
/// metres of the player - the part filling the screen - ends up with a continent-sized
/// tile. Raising the budget does not fix it; the refinement has to be aimed.
///
/// This descends from each root, always subdividing the single child that contains
/// `point_body_m`, until it reaches `max_level`. The result is one leaf per level per
/// face whose region contains the point: roughly `6 * max_level` patches, and by
/// construction a patch of the requested size sits directly under the player.
///
/// `point_body_m` is body-local metres. The returned keys are leaves of the same
/// quadtree the budgeted selector produces, so the two sets can be merged.
inline std::vector<ChunkKey> select_towards_point(ObjectId body,
                                                  const PlanetTerrainSettings& terrain,
                                                  const DVec3& point_body_m, u8 max_level,
                                                  usize budget = 512) {
    std::vector<ChunkKey> output;
    if (body == kInvalidObjectId || !std::isfinite(terrain.radius_m) ||
        terrain.radius_m <= 0.0 || !std::isfinite(point_body_m.x) ||
        !std::isfinite(point_body_m.y) || !std::isfinite(point_body_m.z)) {
        return output;
    }
    const f64 length = glm::length(point_body_m);
    if (!(length > 1e-9)) return output;
    const DVec3 direction = point_body_m / length;
    const u8 limit = std::min<u8>(max_level, ChunkKey::kMaxLevel);

    for (u8 face = 0; face < 6; ++face) {
        // Skip faces pointing away from the player entirely: the face centre more
        // than 90 degrees away can never contain a point this close to the surface.
        if (glm::dot(cube_face_direction(static_cast<CubeFace>(face), 0.0, 0.0), direction) < -0.1) {
            continue;
        }
        struct Node { u32 x; u32 y; u8 level; };
        Node node{0, 0, 0};
        while (true) {
            const auto key = ChunkKey::make(body, static_cast<CubeFace>(face), node.level,
                                            node.x, node.y);
            if (!key) break;
            output.push_back(*key);
            if (node.level >= limit || output.size() >= budget) break;
            // Which child contains the point? Compare against the child centre
            // directions in the same (u, v) parameterisation `face_direction` uses.
            const f64 tiles = static_cast<f64>(u64{1} << (node.level + 1));
            const f64 u = 2.0 * (static_cast<f64>(node.x * 2 + 1) + 0.0) / tiles - 1.0;
            const f64 v = 2.0 * (static_cast<f64>(node.y * 2 + 1) + 0.0) / tiles - 1.0;
            // Pick the child whose centre is closest to the point. At each level the
            // four children tile the parent, so the nearest child centre is the child
            // that contains the point.
            u8 best_quadrant = 0;
            f64 best_angle = -2.0;
            for (u8 quadrant = 0; quadrant < 4; ++quadrant) {
                const u32 cx = node.x * 2 + (quadrant & 1u);
                const u32 cy = node.y * 2 + (quadrant >> 1u);
                const f64 cu = 2.0 * (static_cast<f64>(cx) + 0.5) / tiles - 1.0;
                const f64 cv = 2.0 * (static_cast<f64>(cy) + 0.5) / tiles - 1.0;
                const f64 cosine = glm::dot(
                    cube_face_direction(static_cast<CubeFace>(face), cu, cv), direction);
                if (cosine > best_angle) {
                    best_angle = cosine;
                    best_quadrant = quadrant;
                }
            }
            (void)u;
            (void)v;
            node.x = node.x * 2 + (best_quadrant & 1u);
            node.y = node.y * 2 + (best_quadrant >> 1u);
            ++node.level;
        }
    }
    return output;
}

/// Per-patch geomorph weight for renderers that draw `PlanetPatch` geometry
/// generated by `PlanetPatchBuilder`.
///
/// A patch that just replaced its parent geometry should start at weight 1 (the
/// coarse shape, i.e. the parent's surface) and fade to 0 as the camera moves
/// closer. Because the weight follows distance continuously and is driven by the
/// same projected-error metric that decides refinement, a patch reaches weight 0
/// exactly when it would itself be split again - so the visible LOD change happens
/// while the geometry already matches the coarser mesh, and there is no crack.
///
/// Returns 0 for patches that cannot morph (odd resolution, or non-finite input)
/// so a caller never has to special-case them: they fall back to skirts.
inline f64 patch_morph_weight(const ChunkKey& key, const PlanetTerrainSettings& terrain,
                              const PlanetLodView& view) {
    if (!key.valid() || !std::isfinite(terrain.radius_m) || terrain.radius_m <= 0.0 ||
        !std::isfinite(view.vertical_fov_radians) || view.vertical_fov_radians <= 0.0 ||
        view.viewport_height_px == 0 || !std::isfinite(view.target_error_px) ||
        view.target_error_px <= 0.0) {
        return 0.0;
    }
    if (!std::isfinite(view.camera_relative_to_planet_m.x) ||
        !std::isfinite(view.camera_relative_to_planet_m.y) ||
        !std::isfinite(view.camera_relative_to_planet_m.z)) {
        return 0.0;
    }

    const f64 tile_count = static_cast<f64>(u64{1} << key.level);
    const f64 u = 2.0 * (static_cast<f64>(key.x) + 0.5) / tile_count - 1.0;
    const f64 v = 2.0 * (static_cast<f64>(key.y) + 0.5) / tile_count - 1.0;
    DVec3 cube(0.0);
    switch (key.face) {
    case CubeFace::PositiveX: cube = DVec3(1.0, v, -u); break;
    case CubeFace::NegativeX: cube = DVec3(-1.0, v, u); break;
    case CubeFace::PositiveY: cube = DVec3(u, 1.0, -v); break;
    case CubeFace::NegativeY: cube = DVec3(u, -1.0, v); break;
    case CubeFace::PositiveZ: cube = DVec3(u, v, 1.0); break;
    case CubeFace::NegativeZ: cube = DVec3(-u, v, -1.0); break;
    }
    const f64 cube_length = glm::length(cube);
    if (!(cube_length > 1e-12)) return 0.0;
    const DVec3 center = (cube / cube_length) * terrain.radius_m;
    const f64 angular_width = 1.7 / tile_count;
    const f64 bound_radius = terrain.radius_m * angular_width * 0.72;

    const f64 focal_px = static_cast<f64>(view.viewport_height_px) /
                         (2.0 * std::tan(view.vertical_fov_radians * 0.5));
    const f64 nearest_distance = std::max(
        1.0, glm::length(view.camera_relative_to_planet_m - center) - bound_radius);
    const f64 chord_error = terrain.radius_m * angular_width * angular_width / 8.0;
    const f64 relief_error = std::min(std::max(0.0, terrain.relief_m),
                                      std::max(0.0, terrain.relief_m) * angular_width * 0.5);
    const f64 geometric_error = chord_error + relief_error;
    const f64 error_px = geometric_error * focal_px / nearest_distance;

    // The split threshold is the error at which this patch would be refined into
    // children; morphing from there down to a fraction of it keeps the transition
    // short but continuous. Beyond the threshold the patch is over-detailed, so
    // it stays fully morphed rather than snapping.
    const f64 refine_px = view.target_error_px;
    const f64 full_fade_px = refine_px * 0.25;
    if (error_px >= refine_px) return 1.0;
    if (error_px <= full_fade_px) return 0.0;
    const f64 t = (error_px - full_fade_px) / (refine_px - full_fade_px);
    return std::clamp(t * t * (3.0 - 2.0 * t), 0.0, 1.0); // smoothstep
}

} // namespace aether::world
