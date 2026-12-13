#pragma once

#include <Aether/World/ChunkKey.h>
#include <Aether/World/PlanetTerrain.h>
#include <Aether/World/PlanetTerrainBiomeSystem.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace aether::world {

struct PlanetPatchVertex {
    DVec3 position_m{0.0}; // Relative to the planet centre; retain double precision until rebasing.
    DVec3 normal{0.0};
    DVec3 direction{0.0};
    f64 height_m = 0.0;

    // Biome material data. Kept per-vertex so biome transitions interpolate
    // smoothly and no texture atlas or material rebinding is required.
    Vec4 albedo{0.12f, 0.24f, 0.17f, 1.0f};
    f32 roughness = 0.9f;
    /// 1.0 for water, 0.0 for land. A float keeps GPU vertex layout simple and
    /// lets shoreline interpolation fade specular highlights.
    f32 water = 0.0f;

    /// Displacement from this vertex to the surface the *parent* (coarser) mesh
    /// draws over the same area. `position_m + weight * morph_offset_m` is the
    /// geomorph: at weight 0 the patch is fully detailed, at weight 1 its
    /// geometry coincides with the parent's. Zero when the patch is not
    /// morphable (see `PlanetPatch::morphable`).
    DVec3 morph_offset_m{0.0};
    /// Surface normal sampled at the parent LOD's (coarser) scale. The shader
    /// blends `normal` toward this by the morph weight, so an LOD transition does
    /// not change the lighting. Equals `normal` when the patch is not morphable.
    DVec3 parent_normal{0.0, 1.0, 0.0};
};

struct PlanetPatch {
    ChunkKey key;
    u32 resolution = 0;
    std::vector<PlanetPatchVertex> vertices;
    std::vector<u32> indices;
    /// True when every vertex carries a valid `morph_offset_m`. Morphing needs
    /// the parent lattice to coincide with this patch's even grid lines, which
    /// holds for even resolutions only; odd resolutions fall back to skirts.
    bool morphable = false;
};

/// CPU reference mesh builder for one cube-sphere quadtree node. The same
/// deterministic surface function can later feed compute-generated GPU patches.
class PlanetPatchBuilder {
public:
    static constexpr u32 kMaxResolution = 256;

    static bool build(const PlanetTerrainSettings& settings, const ChunkKey& key,
                      u32 resolution, PlanetPatch& output, bool add_skirts = false,
                      const PlanetTerrainBiomeSystem* biome = nullptr) {
        if (!key.valid() || resolution == 0 || resolution > kMaxResolution) return false;
        const PlanetTerrain terrain(settings);
        if (biome != nullptr) {
            if (!biome->valid()) return false;
        } else if (!terrain.valid()) {
            return false;
        }

        PlanetPatch patch;
        patch.key = key;
        patch.resolution = resolution;
        const u64 side = static_cast<u64>(resolution) + 1;
        const u64 vertex_count = side * side;
        const u64 index_count = static_cast<u64>(resolution) * resolution * 6;
        if (vertex_count > std::numeric_limits<u32>::max()) return false;
        patch.vertices.reserve(static_cast<usize>(vertex_count));
        patch.indices.reserve(static_cast<usize>(index_count));

        const u64 tile_count = u64{1} << key.level;
        const u64 denominator = tile_count * resolution;
        for (u32 row = 0; row <= resolution; ++row) {
            for (u32 column = 0; column <= resolution; ++column) {
                const u64 grid_x = static_cast<u64>(key.x) * resolution + column;
                const u64 grid_y = static_cast<u64>(key.y) * resolution + row;
                const f64 u = 2.0 * static_cast<f64>(grid_x) / static_cast<f64>(denominator) - 1.0;
                const f64 v = 2.0 * static_cast<f64>(grid_y) / static_cast<f64>(denominator) - 1.0;
                const DVec3 direction = face_direction(key.face, u, v);

                f64 height = 0.0;
                f64 radius = 0.0;
                Vec4 albedo{0.12f, 0.24f, 0.17f, 1.0f};
                f32 roughness = 0.9f;
                f32 water = 0.0f;
                if (biome != nullptr) {
                    PlanetTerrainBiomeSample sample;
                    if (!biome->sample_surface(direction, sample)) return false;
                    height = sample.height_m;
                    radius = sample.radius_m;
                    albedo = sample.albedo;
                    roughness = sample.roughness;
                    water = sample.is_water ? 1.0f : 0.0f;
                    // Oceans render as a flat sea-level shell. Clamping water
                    // vertices here keeps that in core geometry (and testable)
                    // instead of branching on water in the vertex shader.
                    if (sample.is_water) {
                        radius = biome->settings().radius_m +
                                 biome->settings().sea_level_m;
                    }
                } else {
                    if (!terrain.sample_height(direction, height)) return false;
                    radius = settings.radius_m + height;
                }
                if (!std::isfinite(radius) || radius <= 0.0) return false;
                patch.vertices.push_back(PlanetPatchVertex{direction * radius, DVec3(0.0),
                                                            direction, height, albedo,
                                                            roughness, water});
            }
        }

        const auto index = [side](u32 x, u32 y) {
            return static_cast<u32>(static_cast<u64>(y) * side + x);
        };
        for (u32 row = 0; row < resolution; ++row) {
            for (u32 column = 0; column < resolution; ++column) {
                const u32 a = index(column, row);
                const u32 b = index(column + 1, row);
                const u32 c = index(column, row + 1);
                const u32 d = index(column + 1, row + 1);
                append_outward_triangle(patch, a, b, d);
                append_outward_triangle(patch, a, d, c);
            }
        }
        // Analytic normals from the same surface function are continuous across
        // patch and cube-face boundaries. Triangle-area normals only see one
        // patch and create a visible lighting seam at shared edges.
        const f64 tile_count_f = static_cast<f64>(u64{1} << key.level);
        const f64 cell_angle = 1.7 / (tile_count_f * static_cast<f64>(resolution));
        const f64 normal_epsilon = std::max(1e-7, cell_angle * 0.5);
        // Two cells: the coarser mesh's own sampling scale.
        const f64 parent_normal_epsilon = std::max(1e-7, cell_angle * 2.0);
        const f64 normal_radius = biome != nullptr ? biome->settings().radius_m
                                                   : settings.radius_m;
        const auto height_at = [&](const DVec3& direction, f64& height) -> bool {
            if (biome != nullptr) {
                PlanetTerrainBiomeSample sample;
                if (!biome->sample_surface(direction, sample)) return false;
                height = sample.height_m;
                return true;
            }
            return terrain.sample_height(direction, height);
        };
        bool analytic_ok = true;
        for (PlanetPatchVertex& vertex : patch.vertices) {
            DVec3 normal;
            if (!analytic_normal(vertex.direction, normal_radius, normal_epsilon,
                                 height_at, normal)) {
                analytic_ok = false;
                break;
            }
            vertex.normal = normal;
            // Parent-scale normal for the geomorph. The parent mesh spans several
            // of this patch's cells, so its curvature is what geometry-only normals
            // miss; sampling with a coarser epsilon gives the normal the parent's
            // surface would have at the same direction.
            DVec3 parent_normal;
            if (!analytic_normal(vertex.direction, normal_radius, parent_normal_epsilon,
                                 height_at, parent_normal)) {
                analytic_ok = false;
                break;
            }
            vertex.parent_normal = parent_normal;
        }
        if (!analytic_ok) calculate_vertex_normals(patch);
        for (PlanetPatchVertex& vertex : patch.vertices) {
            // A flat sea-level surface has a radial normal; seabed normals would
            // make the ocean look like blue terrain.
            if (vertex.water > 0.5f) vertex.normal = glm::normalize(vertex.direction);
            // A fallback normal has no analytic parent counterpart; blending toward a
            // stale value would be arbitrary, so it mirrors the detail normal.
            if (!analytic_ok) vertex.parent_normal = vertex.normal;
            if (vertex.water > 0.5f) vertex.parent_normal = vertex.normal;
        }
        // Geomorph targets. A child patch and its parent sample the same surface
        // function at exactly the same directions on the even grid lines (parent
        // lattice == this patch's even vertices), so the child's own position is
        // already the parent value there. Between those lines the parent draws a
        // flat triangle, i.e. the bilinear interpolation of its corners; the
        // offset to that target is what the shader fades by the morph weight.
        patch.morphable = resolution % 2 == 0 && resolution >= 2;
        if (patch.morphable) {
            const u32 side_vertices = resolution + 1;
            const auto position_at = [&](u32 column, u32 row) -> const DVec3& {
                return patch.vertices[static_cast<usize>(row) * side_vertices + column].position_m;
            };
            for (u32 row = 0; row <= resolution; ++row) {
                for (u32 column = 0; column <= resolution; ++column) {
                    PlanetPatchVertex& vertex =
                        patch.vertices[static_cast<usize>(row) * side_vertices + column];
                    const u32 base_column = column / 2;
                    const u32 base_row = row / 2;
                    const u32 far_column = std::min(base_column + 1, resolution / 2);
                    const u32 far_row = std::min(base_row + 1, resolution / 2);
                    const f64 frac_x = (column % 2 == 0) ? 0.0 : 0.5;
                    const f64 frac_y = (row % 2 == 0) ? 0.0 : 0.5;
                    const DVec3& p00 = position_at(base_column * 2, base_row * 2);
                    const DVec3& p10 = position_at(far_column * 2, base_row * 2);
                    const DVec3& p01 = position_at(base_column * 2, far_row * 2);
                    const DVec3& p11 = position_at(far_column * 2, far_row * 2);
                    const DVec3 near_row = p00 + (p10 - p00) * frac_x;
                    const DVec3 far_row_point = p01 + (p11 - p01) * frac_x;
                    const DVec3 target = near_row + (far_row_point - near_row) * frac_y;
                    const DVec3 offset = target - vertex.position_m;
                    if (!std::isfinite(offset.x) || !std::isfinite(offset.y) ||
                        !std::isfinite(offset.z)) {
                        patch.morphable = false;
                        break;
                    }
                    vertex.morph_offset_m = offset;
                }
                if (!patch.morphable) break;
            }
            if (!patch.morphable) {
                for (PlanetPatchVertex& vertex : patch.vertices) vertex.morph_offset_m = DVec3(0.0);
            }
        }
        if (add_skirts) {
            PlanetTerrainSettings skirt_settings = settings;
            if (biome != nullptr) {
                skirt_settings.radius_m = biome->settings().radius_m;
                skirt_settings.relief_m = biome->settings().relief_m;
            }
            append_skirts(patch, skirt_settings);
        }
        output = std::move(patch);
        return true;
    }

private:
    /// Central-difference normal of the radial height field at `direction`.
    /// Sampling the same deterministic function on both sides of an edge makes
    /// the result independent of which patch owns the vertex.
    template <typename HeightFn>
    static bool analytic_normal(const DVec3& direction, f64 radius, f64 epsilon,
                                HeightFn&& height_at, DVec3& out_normal) {
        const DVec3 up = glm::normalize(direction);
        if (!std::isfinite(up.x) || !std::isfinite(up.y) || !std::isfinite(up.z) ||
            !(radius > 0.0) || !(epsilon > 0.0)) {
            return false;
        }
        const DVec3 reference = std::abs(up.y) < 0.95 ? DVec3(0.0, 1.0, 0.0)
                                                       : DVec3(1.0, 0.0, 0.0);
        const DVec3 east = glm::normalize(glm::cross(reference, up));
        const DVec3 north = glm::normalize(glm::cross(up, east));
        const DVec3 east_direction = glm::normalize(up + east * epsilon);
        const DVec3 west_direction = glm::normalize(up - east * epsilon);
        const DVec3 north_direction = glm::normalize(up + north * epsilon);
        const DVec3 south_direction = glm::normalize(up - north * epsilon);

        f64 h_east = 0.0;
        f64 h_west = 0.0;
        f64 h_north = 0.0;
        f64 h_south = 0.0;
        if (!height_at(east_direction, h_east) || !height_at(west_direction, h_west) ||
            !height_at(north_direction, h_north) || !height_at(south_direction, h_south)) {
            return false;
        }
        const f64 scale = 2.0 * epsilon * radius;
        const f64 dh_de = (h_east - h_west) / scale;
        const f64 dh_dn = (h_north - h_south) / scale;
        if (!std::isfinite(dh_de) || !std::isfinite(dh_dn)) return false;
        const DVec3 normal = up - east * dh_de - north * dh_dn;
        const f64 length = glm::length(normal);
        if (!(length > 1e-12) || !std::isfinite(length)) return false;
        out_normal = normal / length;
        return true;
    }

    static void append_skirts(PlanetPatch& patch, const PlanetTerrainSettings& settings) {
        const u32 resolution = patch.resolution;
        const u32 side = resolution + 1;
        const f64 angular_width = 1.7 / static_cast<f64>(u64{1} << patch.key.level);
        const f64 sagitta_bound = settings.radius_m * angular_width * angular_width / 8.0;
        const f64 required_depth = std::max(settings.relief_m * 2.0 + 1.0, sagitta_bound + 1.0);
        const f64 skirt_depth = std::min(required_depth, settings.radius_m * 0.5);

        std::array<std::vector<u32>, 4> edges;
        for (u32 i = 0; i <= resolution; ++i) {
            edges[0].push_back(i);                         // north
            edges[1].push_back(i * side + resolution);    // east
            edges[2].push_back(resolution * side + resolution - i); // south, reversed
            edges[3].push_back((resolution - i) * side);  // west, reversed
        }
        for (const auto& edge : edges) {
            std::vector<u32> skirt_indices;
            skirt_indices.reserve(edge.size());
            for (u32 source : edge) {
                PlanetPatchVertex skirt = patch.vertices[source];
                skirt.position_m -= skirt.direction * skirt_depth;
                skirt_indices.push_back(static_cast<u32>(patch.vertices.size()));
                patch.vertices.push_back(skirt);
            }
            for (u32 i = 0; i < resolution; ++i) {
                const u32 a = edge[i];
                const u32 b = edge[i + 1];
                const u32 skirt_a = skirt_indices[i];
                const u32 skirt_b = skirt_indices[i + 1];
                append_outward_triangle(patch, a, b, skirt_b);
                append_outward_triangle(patch, a, skirt_b, skirt_a);
            }
        }
    }

    static DVec3 face_direction(CubeFace face, f64 u, f64 v) {
        DVec3 cube(0.0);
        switch (face) {
        case CubeFace::PositiveX: cube = DVec3(1.0, v, -u); break;
        case CubeFace::NegativeX: cube = DVec3(-1.0, v, u); break;
        case CubeFace::PositiveY: cube = DVec3(u, 1.0, -v); break;
        case CubeFace::NegativeY: cube = DVec3(u, -1.0, v); break;
        case CubeFace::PositiveZ: cube = DVec3(u, v, 1.0); break;
        case CubeFace::NegativeZ: cube = DVec3(-u, v, -1.0); break;
        }
        return glm::normalize(cube);
    }

    static void append_outward_triangle(PlanetPatch& patch, u32 a, u32 b, u32 c) {
        const DVec3& pa = patch.vertices[a].position_m;
        const DVec3& pb = patch.vertices[b].position_m;
        const DVec3& pc = patch.vertices[c].position_m;
        const DVec3 cross = glm::cross(pb - pa, pc - pa);
        if (glm::dot(cross, pa + pb + pc) >= 0.0) {
            patch.indices.insert(patch.indices.end(), {a, b, c});
        } else {
            patch.indices.insert(patch.indices.end(), {a, c, b});
        }
    }

    static void calculate_vertex_normals(PlanetPatch& patch) {
        for (usize i = 0; i < patch.indices.size(); i += 3) {
            const u32 a = patch.indices[i];
            const u32 b = patch.indices[i + 1];
            const u32 c = patch.indices[i + 2];
            const DVec3 face = glm::cross(patch.vertices[b].position_m - patch.vertices[a].position_m,
                                          patch.vertices[c].position_m - patch.vertices[a].position_m);
            patch.vertices[a].normal += face;
            patch.vertices[b].normal += face;
            patch.vertices[c].normal += face;
        }
        for (PlanetPatchVertex& vertex : patch.vertices) {
            const f64 normal_length = glm::length(vertex.normal);
            vertex.normal = normal_length > 1e-18 ? vertex.normal / normal_length : vertex.direction;
        }
    }
};

} // namespace aether::world
