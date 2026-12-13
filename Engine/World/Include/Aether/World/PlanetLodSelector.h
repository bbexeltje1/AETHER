#pragma once

#include <Aether/World/ChunkKey.h>
#include <Aether/World/PlanetTerrain.h>

#include <algorithm>
#include <cmath>
#include <queue>
#include <set>

namespace aether::world {

/// Camera parameters for view-dependent cube-sphere refinement.
struct PlanetLodView {
    DVec3 camera_relative_to_planet_m{0.0};
    f64 vertical_fov_radians = 1.0471975511965976;
    u32 viewport_height_px = 1080;
    f64 target_error_px = 2.0;
    u8 max_level = 20;
    usize max_patches = 16'384;
};

/// Deterministic best-first quadtree selector. It refines the patch with the
/// largest projected geometric error until the threshold, depth, or hard leaf
/// budget is reached. Thus close-to-camera regions receive detail while distant
/// terrain remains coarse; output always covers the six cube faces exactly.
/// Different edge LODs are intended to be paired with patch skirts (enabled by
/// the streamer) until explicit edge stitching/geomorphing is added.
class PlanetLodSelector {
public:
    static std::vector<ChunkKey> select(ObjectId body,
                                         const PlanetTerrainSettings& terrain,
                                         const PlanetLodView& view) {
        std::vector<ChunkKey> output;
        if (body == kInvalidObjectId || !std::isfinite(terrain.radius_m) ||
            terrain.radius_m <= 0.0 || !finite(view.camera_relative_to_planet_m) ||
            !std::isfinite(view.vertical_fov_radians) || view.vertical_fov_radians <= 0.0 ||
            view.vertical_fov_radians >= 3.141592653589793 || view.viewport_height_px == 0 ||
            !std::isfinite(view.target_error_px) || view.target_error_px <= 0.0 ||
            view.max_patches < 6) return output;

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
            leaves.insert(*root);
            candidates.push({*root, projected_error(*root, terrain.radius_m,
                                                     view.camera_relative_to_planet_m, focal_px)});
        }

        while (!candidates.empty() && leaves.size() + 3 <= view.max_patches) {
            const Candidate candidate = candidates.top();
            candidates.pop();
            if (!leaves.contains(candidate.key)) continue; // stale heap entry
            if (candidate.key.level >= max_level || candidate.error_px <= view.target_error_px)
                continue;

            leaves.erase(candidate.key);
            for (u8 quadrant = 0; quadrant < 4; ++quadrant) {
                const auto child = candidate.key.child(quadrant);
                if (!child) continue;
                leaves.insert(*child);
                candidates.push({*child, projected_error(*child, terrain.radius_m,
                                                          view.camera_relative_to_planet_m, focal_px)});
            }
        }

        output.assign(leaves.begin(), leaves.end());
        return output;
    }

private:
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

    static f64 projected_error(const ChunkKey& key, f64 radius, const DVec3& camera,
                               f64 focal_px) {
        const f64 tile_count = static_cast<f64>(u64{1} << key.level);
        const f64 u = 2.0 * (static_cast<f64>(key.x) + 0.5) / tile_count - 1.0;
        const f64 v = 2.0 * (static_cast<f64>(key.y) + 0.5) / tile_count - 1.0;
        const DVec3 center = face_direction(key.face, u, v) * radius;
        const f64 angular_width = 1.7 / tile_count;
        const f64 patch_bound_radius = radius * angular_width * 0.72;
        const f64 nearest_distance = std::max(1.0,
            glm::length(camera - center) - patch_bound_radius);
        const f64 geometric_error = radius * angular_width * angular_width / 8.0;
        return geometric_error * focal_px / nearest_distance;
    }
};

} // namespace aether::world
