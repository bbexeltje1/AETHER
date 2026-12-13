// AETHER Engine -- terrain implementation.
#include <Aether/Game/Terrain/Terrain.h>

#include <Aether/Core/Assert.h>
#include <Aether/Core/Log.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace aether::game {

namespace {

constexpr int kSaveVersion = 1;

// Chunk origins are expressed in world metres from the chunk's grid coordinates.
// A chunk spans `resolution` cells, each `cell_size` metres wide.
f32 chunk_world_x(const TerrainChunk& current, f32 cell_size) {
    return static_cast<f32>(current.chunk_x()) * static_cast<f32>(current.resolution()) *
           cell_size;
}
f32 chunk_world_z(const TerrainChunk& current, f32 cell_size) {
    return static_cast<f32>(current.chunk_z()) * static_cast<f32>(current.resolution()) *
           cell_size;
}

f32 hash_noise(i32 x, i32 z, u64 seed) {
    u64 h = static_cast<u64>(static_cast<u32>(x)) * 0x27D4EB2F165667C5ull ^
            static_cast<u64>(static_cast<u32>(z)) * 0x9E3779B97F4A7C15ull ^ seed;
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;
    return static_cast<f32>(h & 0xFFFFFFull) / 16777215.0f;
}

f32 value_noise(f32 x, f32 z, u64 seed) {
    const i32 x0 = static_cast<i32>(std::floor(x));
    const i32 z0 = static_cast<i32>(std::floor(z));
    const f32 fx = x - static_cast<f32>(x0);
    const f32 fz = z - static_cast<f32>(z0);
    const f32 sx = fx * fx * (3.0f - 2.0f * fx);
    const f32 sz = fz * fz * (3.0f - 2.0f * fz);
    const f32 n00 = hash_noise(x0, z0, seed);
    const f32 n10 = hash_noise(x0 + 1, z0, seed);
    const f32 n01 = hash_noise(x0, z0 + 1, seed);
    const f32 n11 = hash_noise(x0 + 1, z0 + 1, seed);
    const f32 nx0 = n00 + (n10 - n00) * sx;
    const f32 nx1 = n01 + (n11 - n01) * sx;
    return nx0 + (nx1 - nx0) * sz;
}

f32 fbm(f32 x, f32 z, u32 octaves, u64 seed, f32 frequency) {
    f32 sum = 0.0f;
    f32 amplitude = 1.0f;
    f32 normalizer = 0.0f;
    for (u32 octave = 0; octave < octaves; ++octave) {
        sum += value_noise(x * frequency, z * frequency, seed + octave * 0x51EDull) * amplitude;
        normalizer += amplitude;
        amplitude *= 0.5f;
        frequency *= 2.0f;
    }
    return normalizer > 0.0f ? sum / normalizer : 0.0f;
}

}  // namespace

const char* to_string(TerrainMaterial material) {
    switch (material) {
        case TerrainMaterial::LooseGround: return "loose_ground";
        case TerrainMaterial::Rock:        return "rock";
        case TerrainMaterial::Sand:        return "sand";
        case TerrainMaterial::Compacted:   return "compacted";
    }
    return "unknown";
}

bool parse_terrain_material(const std::string& text, TerrainMaterial& out) {
    if (text == "loose_ground") { out = TerrainMaterial::LooseGround; return true; }
    if (text == "rock") { out = TerrainMaterial::Rock; return true; }
    if (text == "sand") { out = TerrainMaterial::Sand; return true; }
    if (text == "compacted") { out = TerrainMaterial::Compacted; return true; }
    return false;
}

TerrainMaterialProperties material_properties(TerrainMaterial material) {
    TerrainMaterialProperties properties;
    switch (material) {
        case TerrainMaterial::LooseGround:
            properties.friction = 0.62f;
            properties.compaction_resistance = 0.75f;
            properties.rolling_resistance = 0.16f;
            properties.dust_lift_factor = 0.55f;
            properties.shear_strength_pa = 35000.0f;
            properties.angle_of_repose_degrees = 34.0f;
            properties.max_talus_angle_degrees = 36.0f;
            properties.color = Vec4(0.34f, 0.28f, 0.21f, 1.0f);
            break;
        case TerrainMaterial::Rock:
            properties.friction = 0.86f;
            properties.compaction_resistance = 0.05f;
            properties.rolling_resistance = 0.09f;
            properties.dust_lift_factor = 0.08f;
            properties.shear_strength_pa = 3500000.0f;
            properties.angle_of_repose_degrees = 90.0f;
            properties.max_talus_angle_degrees = 82.0f;
            properties.color = Vec4(0.26f, 0.24f, 0.23f, 1.0f);
            break;
        case TerrainMaterial::Sand:
            properties.friction = 0.45f;
            properties.compaction_resistance = 0.95f;
            properties.rolling_resistance = 0.24f;
            properties.dust_lift_factor = 1.0f;
            properties.shear_strength_pa = 18000.0f;
            properties.angle_of_repose_degrees = 32.0f;
            properties.max_talus_angle_degrees = 34.0f;
            properties.color = Vec4(0.46f, 0.38f, 0.26f, 1.0f);
            break;
        case TerrainMaterial::Compacted:
            properties.friction = 0.78f;
            properties.compaction_resistance = 0.1f;
            properties.rolling_resistance = 0.08f;
            properties.dust_lift_factor = 0.2f;
            properties.shear_strength_pa = 180000.0f;
            properties.angle_of_repose_degrees = 30.0f;
            properties.max_talus_angle_degrees = 44.0f;
            // A pressed track has to be *readable* from the driver's seat, not
            // merely simulated. Loose ground is (0.34, 0.28, 0.21); the old value
            // here was (0.30, 0.26, 0.21), a 12% difference that vanished into the
            // per-vertex noise. Compaction also darkens real soil and gives it a
            // wetter, greyer sheen, so both channels move.
            properties.color = Vec4(0.21f, 0.175f, 0.145f, 1.0f);
            break;
    }
    return properties;
}

// ---------------------------------------------------------------------------
// TerrainChunk
// ---------------------------------------------------------------------------
TerrainChunk::TerrainChunk(TerrainChunkId id, u32 x, u32 z, const TerrainSettings& settings)
    : id_(id), chunk_x_(x), chunk_z_(z), resolution_(settings.chunk_resolution) {
    const usize verts = vertex_count();
    heights_.assign(verts, 0.0f);
    materials_.assign(static_cast<usize>(cell_count()), static_cast<u8>(TerrainMaterial::LooseGround));
}

Aabb TerrainChunk::world_bounds(f32 cell_size) const {
    Aabb bounds;
    if (heights_.empty()) {
        bounds.min = Vec3(0.0f);
        bounds.max = Vec3(0.0f);
        return bounds;
    }
    f32 min_height = heights_[0];
    f32 max_height = heights_[0];
    for (f32 height : heights_) {
        min_height = std::min(min_height, height);
        max_height = std::max(max_height, height);
    }
    const f32 origin_x = static_cast<f32>(chunk_x_) * static_cast<f32>(resolution_) * cell_size;
    const f32 origin_z = static_cast<f32>(chunk_z_) * static_cast<f32>(resolution_) * cell_size;
    const f32 extent = static_cast<f32>(resolution_) * cell_size;
    bounds.min = Vec3(origin_x, min_height, origin_z);
    bounds.max = Vec3(origin_x + extent, max_height, origin_z + extent);
    return bounds;
}

f32 TerrainChunk::height_at(u32 local_x, u32 local_z) const {
    const u32 size = resolution_ + 1;
    const u32 x = std::min(local_x, size - 1);
    const u32 z = std::min(local_z, size - 1);
    return heights_[static_cast<usize>(z) * size + x];
}

void TerrainChunk::set_height_at(u32 local_x, u32 local_z, f32 height) {
    const u32 size = resolution_ + 1;
    const u32 x = std::min(local_x, size - 1);
    const u32 z = std::min(local_z, size - 1);
    heights_[static_cast<usize>(z) * size + x] = height;
    dirty_ = true;
    if (!height_dirty_bounds_.valid) {
        height_dirty_bounds_ = TerrainSampleBounds{x, z, x, z, true};
    } else {
        height_dirty_bounds_.min_x = std::min(height_dirty_bounds_.min_x, x);
        height_dirty_bounds_.min_z = std::min(height_dirty_bounds_.min_z, z);
        height_dirty_bounds_.max_x = std::max(height_dirty_bounds_.max_x, x);
        height_dirty_bounds_.max_z = std::max(height_dirty_bounds_.max_z, z);
    }
}

TerrainMaterial TerrainChunk::material_at(u32 local_x, u32 local_z) const {
    const u32 x = std::min(local_x, resolution_ - 1);
    const u32 z = std::min(local_z, resolution_ - 1);
    const u8 value = materials_[static_cast<usize>(z) * resolution_ + x];
    return static_cast<TerrainMaterial>(std::min<u8>(value, 3));
}

void TerrainChunk::set_material_at(u32 local_x, u32 local_z, TerrainMaterial material) {
    const u32 x = std::min(local_x, resolution_ - 1);
    const u32 z = std::min(local_z, resolution_ - 1);
    materials_[static_cast<usize>(z) * resolution_ + x] = static_cast<u8>(material);
    dirty_ = true;
}

MeshData TerrainChunk::build_mesh(const TerrainSettings& settings, const f32* edge_west,
                                  const f32* edge_east, const f32* edge_north,
                                  const f32* edge_south) const {
    const u32 size = resolution_ + 1;
    MeshData mesh;
    mesh.vertices.resize(vertex_count());
    for (u32 z = 0; z < size; ++z) {
        for (u32 x = 0; x < size; ++x) {
            const usize index = static_cast<usize>(z) * size + x;
            const f32 height = heights_[index];
            // Central differences, so the normal of a border vertex is computed
            // from the same three samples on both sides of a chunk seam. Only the
            // outermost row/column of a chunk has to reach into its neighbour;
            // interior vertices never do.
            const f32 left = x > 0 ? heights_[static_cast<usize>(z) * size + (x - 1)]
                                   : (edge_west != nullptr ? edge_west[z] : height);
            const f32 right = x + 1 < size ? heights_[static_cast<usize>(z) * size + (x + 1)]
                                           : (edge_east != nullptr ? edge_east[z] : height);
            const f32 down = z > 0 ? heights_[static_cast<usize>(z - 1) * size + x]
                                   : (edge_north != nullptr ? edge_north[x] : height);
            const f32 up = z + 1 < size ? heights_[static_cast<usize>(z + 1) * size + x]
                                        : (edge_south != nullptr ? edge_south[x] : height);

            Vertex& vertex = mesh.vertices[index];
            // World position is applied by the renderer via the chunk transform;
            // the mesh itself is chunk-local, which keeps rebuilding cheap and
            // float precision good far from the origin. Positions must be scaled
            // by cell_size: using raw grid indices made a 2 m-cell chunk 16 m
            // wide while its transform placed it 32 m away, leaving visible gaps.
            vertex.position =
                Vec3(static_cast<f32>(x) * settings.cell_size, height,
                     static_cast<f32>(z) * settings.cell_size);
            // The normal must use the same units as the positions, and the same
            // slope estimate on both sides of a chunk seam: `spacing` covers a
            // two-cell span, so a border vertex with no neighbour on one side has
            // to extrapolate that one-cell difference to two cells or its normal
            // tilts differently from the neighbour's, which is exactly the
            // straight lighting line that used to cross the ground at every chunk
            // boundary.
            const f32 spacing = 2.0f * settings.cell_size;
            const f32 span_x = (x > 0 ? 1.0f : 0.0f) + (x + 1 < size ? 1.0f : 0.0f);
            const f32 span_z = (z > 0 ? 1.0f : 0.0f) + (z + 1 < size ? 1.0f : 0.0f);
            const f32 dx = (left - right) * (span_x > 0.0f ? 2.0f / span_x : 0.0f);
            const f32 dz = (down - up) * (span_z > 0.0f ? 2.0f / span_z : 0.0f);
            vertex.normal = glm::normalize(Vec3(dx, spacing, dz));
            vertex.uv = Vec2(static_cast<f32>(x) / static_cast<f32>(resolution_),
                             static_cast<f32>(z) / static_cast<f32>(resolution_));

            const usize cell = static_cast<usize>(std::min(z, resolution_ - 1)) * resolution_ +
                               std::min(x, resolution_ - 1);
            const TerrainMaterial material =
                static_cast<TerrainMaterial>(std::min<u8>(materials_[cell], 3));
            const auto properties = material_properties(material);
            // Slight per-vertex variation keeps the low-poly surface readable.
            //
            // The noise is sampled in *global* cell coordinates, not chunk-local
            // ones. With local coordinates the pattern restarted at every chunk
            // border, so the two vertices either side of a seam drew a different
            // tint and the seam rendered as a straight bright/dark line across
            // the ground - the "grid" that used to be visible on every flat area.
            // Global coordinates make the noise continuous across the whole map,
            // and the seam vertices still agree exactly.
            const f32 global_x =
                static_cast<f32>(chunk_x_ * resolution_ + x);
            const f32 global_z =
                static_cast<f32>(chunk_z_ * resolution_ + z);
            const f32 variation = 0.9f + 0.2f * value_noise(global_x * 0.7f,
                                                            global_z * 0.7f,
                                                            settings.seed);
            vertex.color = Vertex::pack_color(
                Vec4(properties.color.x * variation, properties.color.y * variation,
                     properties.color.z * variation, 1.0f));
        }
    }

    mesh.indices.reserve(static_cast<usize>(resolution_) * resolution_ * 6);
    for (u32 z = 0; z < resolution_; ++z) {
        for (u32 x = 0; x < resolution_; ++x) {
            const u32 i00 = z * size + x;
            const u32 i10 = z * size + x + 1;
            const u32 i01 = (z + 1) * size + x;
            const u32 i11 = (z + 1) * size + x + 1;
            // Counter-clockwise seen from above.
            mesh.indices.insert(mesh.indices.end(), {i00, i01, i11, i00, i11, i10});
        }
    }
    mesh.submeshes.push_back(SubMesh{0, static_cast<u32>(mesh.indices.size()), kDefaultMaterial});
    mesh.validate_and_finalize();
    return mesh;
}

std::string TerrainChunk::serialize() const {
    using nlohmann::json;
    json root;
    root["id"] = id_;
    root["x"] = chunk_x_;
    root["z"] = chunk_z_;
    root["loose_volume"] = loose_volume_;

    // Heights are quantized to millimetres: saves stay small and the difference
    // is invisible while remaining exactly reproducible after a reload.
    json heights = json::array();
    for (f32 height : heights_) {
        heights.push_back(static_cast<i32>(std::round(height * 1000.0f)));
    }
    root["heights_mm"] = std::move(heights);

    // Materials run-length encoded: long stretches are always uniform.
    json materials = json::array();
    usize run_start = 0;
    while (run_start < materials_.size()) {
        usize run_end = run_start + 1;
        while (run_end < materials_.size() && materials_[run_end] == materials_[run_start]) {
            ++run_end;
        }
        materials.push_back(json::array({materials_[run_start], run_end - run_start}));
        run_start = run_end;
    }
    root["materials_rle"] = std::move(materials);
    return root.dump();
}

bool TerrainChunk::deserialize(const std::string& text, std::string* error) {
    using nlohmann::json;
    const auto fail = [error](const std::string& reason) {
        if (error != nullptr) *error = reason;
        return false;
    };
    json root;
    try {
        root = json::parse(text);
    } catch (const std::exception& exception) {
        return fail(std::string("chunk data is not valid JSON: ") + exception.what());
    }
    if (root.contains("heights_mm") && !root["heights_mm"].is_array()) {
        return fail("chunk heights must be an array");
    }
    const auto heights = root.contains("heights_mm") ? root["heights_mm"] : json::array();
    if (heights.size() != heights_.size()) {
        return fail("chunk height count does not match the terrain configuration");
    }
    for (usize i = 0; i < heights_.size(); ++i) {
        heights_[i] = static_cast<f32>(heights[i].get<i32>()) / 1000.0f;
    }
    if (!materials_.empty()) {
        std::fill(materials_.begin(), materials_.end(),
                  static_cast<u8>(TerrainMaterial::LooseGround));
    }
    usize cell = 0;
    if (root.contains("materials_rle") && !root["materials_rle"].is_array()) {
        return fail("chunk material runs must be an array");
    }
    const auto material_runs =
        root.contains("materials_rle") ? root["materials_rle"] : json::array();
    for (const auto& run : material_runs) {
        if (!run.is_array() || run.size() != 2) return fail("malformed material run");
        const u8 material = static_cast<u8>(run[0].get<int>());
        const usize count = run[1].get<usize>();
        for (usize i = 0; i < count && cell < materials_.size(); ++i, ++cell) {
            materials_[cell] = material;
        }
    }
    if (cell != materials_.size()) {
        return fail("material run length does not cover the chunk");
    }
    loose_volume_ = root.value("loose_volume", 0.0f);
    dirty_ = true;
    return true;
}

// ---------------------------------------------------------------------------
// Terrain
// ---------------------------------------------------------------------------
Terrain::Terrain(const TerrainSettings& settings) : settings_(settings) {
    AETHER_ASSERT(settings_.chunk_resolution >= 2);
    AETHER_ASSERT(settings_.cell_size > 0.0f);
    AETHER_ASSERT(settings_.chunk_count_x > 0 && settings_.chunk_count_z > 0);
    chunks_.reserve(static_cast<usize>(settings_.chunk_count_x) * settings_.chunk_count_z);
    TerrainChunkId id = 0;
    for (u32 z = 0; z < settings_.chunk_count_z; ++z) {
        for (u32 x = 0; x < settings_.chunk_count_x; ++x) {
            chunks_.emplace_back(id++, x, z, settings_);
        }
    }
}

void Terrain::generate_procedural() {
    const f32 half_x = settings_.world_size_x() * 0.5f;
    const f32 half_z = settings_.world_size_z() * 0.5f;
    const u32 verts_per_side = settings_.chunk_resolution + 1;

    for (TerrainChunk& current : chunks_) {
        for (u32 local_z = 0; local_z < verts_per_side; ++local_z) {
            for (u32 local_x = 0; local_x < verts_per_side; ++local_x) {
                // Global vertex coordinate for seamless chunk borders.
                const f32 world_x =
                    chunk_world_x(current, settings_.cell_size) +
                    static_cast<f32>(local_x) * settings_.cell_size;
                const f32 world_z =
                    chunk_world_z(current, settings_.cell_size) +
                    static_cast<f32>(local_z) * settings_.cell_size;
                const f32 noise = fbm(world_x, world_z, settings_.octaves, settings_.seed,
                                      settings_.noise_frequency);
                const f32 radial =
                    glm::length(Vec2(world_x - half_x, world_z - half_z)) /
                    std::max(half_x, half_z);
                const f32 bowl = -radial * radial * settings_.height_scale * 0.45f;
                const f32 ridge =
                    std::pow(std::abs(noise * 2.0f - 1.0f), 2.0f) * settings_.height_scale * 0.6f;
                const f32 height =
                    std::clamp((noise - 0.35f) * settings_.height_scale * 2.0f + bowl + ridge,
                               settings_.min_height, settings_.max_height);
                current.set_height_at(local_x, local_z, height);

                if (local_x < settings_.chunk_resolution &&
                    local_z < settings_.chunk_resolution) {
                    // Material from slope: steep = rock, high = sand, low = loose.
                    const f32 slope_proxy = noise;
                    TerrainMaterial material = TerrainMaterial::LooseGround;
                    if (slope_proxy > 0.72f) {
                        material = TerrainMaterial::Rock;
                    } else if (slope_proxy < 0.28f) {
                        material = TerrainMaterial::Sand;
                    }
                    current.set_material_at(local_x, local_z, material);
                }
            }
        }
        current.mark_dirty();
    }
    // Give every chunk some loose material so digging and depositing work.
    for (TerrainChunk& current : chunks_) {
        current.set_loose_volume(static_cast<f32>(current.cell_count()) * 0.5f);
    }
    AETHER_INFO("terrain") << "generated " << chunks_.size() << " chunks ("
                           << settings_.world_size_x() << " x " << settings_.world_size_z()
                           << " m)";
}

f32 Terrain::flatten_area(const Vec3& center, f32 half_width, f32 half_depth, f32 height) {
    f32 adjusted = std::clamp(height, settings_.min_height, settings_.max_height);
    for (TerrainChunk& current : chunks_) {
        const f32 chunk_x = chunk_world_x(current, settings_.cell_size);
        const f32 chunk_z = chunk_world_z(current, settings_.cell_size);
        const f32 chunk_size = settings_.chunk_size();
        // Skip chunks that cannot be touched.
        if (center.x - half_width > chunk_x + chunk_size || center.x + half_width < chunk_x ||
            center.z - half_depth > chunk_z + chunk_size || center.z + half_depth < chunk_z) {
            continue;
        }
        const u32 verts_per_side = settings_.chunk_resolution + 1;
        bool touched = false;
        for (u32 local_z = 0; local_z < verts_per_side; ++local_z) {
            for (u32 local_x = 0; local_x < verts_per_side; ++local_x) {
                const f32 world_x = chunk_x + static_cast<f32>(local_x) * settings_.cell_size;
                const f32 world_z = chunk_z + static_cast<f32>(local_z) * settings_.cell_size;
                if (std::abs(world_x - center.x) <= half_width &&
                    std::abs(world_z - center.z) <= half_depth) {
                    current.set_height_at(local_x, local_z, adjusted);
                    touched = true;
                }
            }
        }
        if (touched) current.mark_dirty();
    }

    // Materials are stamped in a second pass, after every chunk's heights have
    // been written. Deciding a cell's material from `height_at_world` while the
    // heights were still being stamped chunk by chunk read the neighbour's
    // *pre-flatten* height across a seam, so the border cell of every chunk failed
    // the test and kept its loose-ground colour. That is the pale grid of squares
    // that covered the graded yard.
    for (TerrainChunk& current : chunks_) {
        const f32 chunk_x = chunk_world_x(current, settings_.cell_size);
        const f32 chunk_z = chunk_world_z(current, settings_.cell_size);
        const f32 chunk_size = settings_.chunk_size();
        if (center.x - half_width > chunk_x + chunk_size || center.x + half_width < chunk_x ||
            center.z - half_depth > chunk_z + chunk_size || center.z + half_depth < chunk_z) {
            continue;
        }
        {
            // Compacted pad: the outpost landing area.
            //
            // Per cell, and only where this call actually changed the height. The
            // old version stamped every cell of any chunk it touched, so flattening
            // a 22 m trench marked whole square kilometres of untouched terrain as
            // compacted. That made wheel tracks indistinguishable from the ground
            // (they shared the same material and colour) and it was invisible
            // because "compacted" was only ever used to tint the surface slightly.
            for (u32 cell_z = 0; cell_z < settings_.chunk_resolution; ++cell_z) {
                for (u32 cell_x = 0; cell_x < settings_.chunk_resolution; ++cell_x) {
                    const f32 world_x =
                        chunk_x + (static_cast<f32>(cell_x) + 0.5f) * settings_.cell_size;
                    const f32 world_z =
                        chunk_z + (static_cast<f32>(cell_z) + 0.5f) * settings_.cell_size;
                    if (std::abs(world_x - center.x) > half_width ||
                        std::abs(world_z - center.z) > half_depth) {
                        continue;
                    }
                    // Every corner of the cell must have been levelled, otherwise
                    // the stamp bleeds past the pad by a cell.
                    //
                    // This is decided from world-space heights rather than local
                    // indices. The previous version read the chunk's own array and
                    // rejected the far corner of its last row/column outright
                    // (`>= resolution -> false`), so no chunk ever marked its final
                    // column or row as compacted. Inside a graded yard that left a
                    // 0.5 m stripe of loose-ground colour along every chunk edge,
                    // which rendered as a pale grid of squares across the ground.
                    // height_at_world already resolves the neighbouring chunk, so
                    // it is continuous over a seam by construction.
                    const auto corner_is_level = [&](f32 wx, f32 wz) {
                        return std::abs(height_at_world(wx, wz) - adjusted) <= 1e-4f;
                    };
                    const f32 x0 = chunk_x + static_cast<f32>(cell_x) * settings_.cell_size;
                    const f32 z0 = chunk_z + static_cast<f32>(cell_z) * settings_.cell_size;
                    const f32 x1 = x0 + settings_.cell_size;
                    const f32 z1 = z0 + settings_.cell_size;
                    if (corner_is_level(x0, z0) && corner_is_level(x1, z0) &&
                        corner_is_level(x0, z1) && corner_is_level(x1, z1)) {
                        current.set_material_at(cell_x, cell_z, TerrainMaterial::Compacted);
                        current.mark_dirty();
                    }
                }
            }
        }
    }
    return adjusted;
}

void Terrain::smooth_area(const Vec3& center, f32 radius, f32 strength) {
    const f32 amount = std::clamp(strength, 0.0f, 1.0f);
    const u32 side = settings_.chunk_resolution + 1;

    // Sample through the chunk, not from its local array, so a chunk border picks
    // up the neighbour's heights instead of clamping to itself.
    //
    // The old loop ran over the interior vertices only (1 .. resolution-1) and
    // indexed heights_ directly. That left a ring of unsmoothed border vertices
    // around every chunk while its interior was blended, so after the four
    // smoothing passes the constructor runs, each 16 m chunk had a raised lip along
    // every edge. The lip is what drew the pale grid across the graded yard: the
    // slope at a seam was continuous in the height field only because both chunks
    // clamped to the same value, and the *second* difference across the seam was
    // not, which is a visible crease under Lambert shading.
    //
    // Heights are read from an immutable snapshot so the result does not depend on
    // chunk iteration order: otherwise smoothing a border from one side used the
    // neighbour's already-smoothed values and the two sides disagreed again.
    const std::vector<f32> snapshot = gather_heights();

    auto height_at_global = [&](i64 global_x, i64 global_z) -> f32 {
        const i64 max_x = static_cast<i64>(settings_.chunk_count_x * settings_.chunk_resolution);
        const i64 max_z = static_cast<i64>(settings_.chunk_count_z * settings_.chunk_resolution);
        const i64 gx = std::clamp<i64>(global_x, 0, max_x);
        const i64 gz = std::clamp<i64>(global_z, 0, max_z);
        const usize cx = static_cast<usize>(gx) / settings_.chunk_resolution;
        const usize cz = static_cast<usize>(gz) / settings_.chunk_resolution;
        const u32 lx = static_cast<u32>(gx) % settings_.chunk_resolution;
        const u32 lz = static_cast<u32>(gz) % settings_.chunk_resolution;
        return snapshot[(cz * settings_.chunk_count_x + cx) * side * side + lz * side + lx];
    };

    for (usize index = 0; index < chunks_.size(); ++index) {
        TerrainChunk& current = chunks_[index];
        const f32 chunk_x = chunk_world_x(current, settings_.cell_size);
        const f32 chunk_z = chunk_world_z(current, settings_.cell_size);
        const i64 base_x = static_cast<i64>(current.chunk_x()) * settings_.chunk_resolution;
        const i64 base_z = static_cast<i64>(current.chunk_z()) * settings_.chunk_resolution;
        bool touched = false;
        for (u32 local_z = 0; local_z < side; ++local_z) {
            for (u32 local_x = 0; local_x < side; ++local_x) {
                const f32 world_x = chunk_x + static_cast<f32>(local_x) * settings_.cell_size;
                const f32 world_z = chunk_z + static_cast<f32>(local_z) * settings_.cell_size;
                if (glm::distance(Vec2(world_x, world_z), Vec2(center.x, center.z)) > radius) {
                    continue;
                }
                const i64 gx = base_x + static_cast<i64>(local_x);
                const i64 gz = base_z + static_cast<i64>(local_z);
                const f32 self = height_at_global(gx, gz);
                const f32 average = (height_at_global(gx - 1, gz) + height_at_global(gx + 1, gz) +
                                     height_at_global(gx, gz - 1) + height_at_global(gx, gz + 1)) *
                                    0.25f;
                const f32 mixed = self + (average - self) * amount;
                if (mixed == self) continue;
                current.set_height_at(local_x, local_z, mixed);
                touched = true;
            }
        }
        if (touched) current.mark_dirty();
    }
}

std::vector<f32> Terrain::gather_heights() const {
    const u32 side = settings_.chunk_resolution + 1;
    std::vector<f32> out(chunks_.size() * static_cast<usize>(side) * side, 0.0f);
    for (usize index = 0; index < chunks_.size(); ++index) {
        const TerrainChunk& current = chunks_[index];
        for (u32 z = 0; z < side; ++z) {
            for (u32 x = 0; x < side; ++x) {
                out[index * static_cast<usize>(side) * side + static_cast<usize>(z) * side + x] =
                    current.height_at(x, z);
            }
        }
    }
    return out;
}

TerrainChunk* Terrain::chunk_for_edit(f32 world_x, f32 world_z) {
    if (!contains(world_x, world_z)) return nullptr;
    const f32 chunk_size = settings_.chunk_size();
    const u32 chunk_x = static_cast<u32>(world_x / chunk_size);
    const u32 chunk_z = static_cast<u32>(world_z / chunk_size);
    if (chunk_x >= settings_.chunk_count_x || chunk_z >= settings_.chunk_count_z) {
        return nullptr;
    }
    return &chunks_[static_cast<usize>(chunk_z) * settings_.chunk_count_x + chunk_x];
}

TerrainEditResult Terrain::apply_brush(const Vec3& center, f32 radius, f32 height_change,
                                       bool require_loose_material,
                                       TerrainMaterial material_override, bool has_override,
                                       bool account_loose_pool) {
    TerrainEditResult result;
    if (radius <= 0.0f || height_change == 0.0f) return result;

    const f32 chunk_size = settings_.chunk_size();
    const i32 min_chunk_x =
        static_cast<i32>(std::floor((center.x - radius) / chunk_size));
    const i32 max_chunk_x =
        static_cast<i32>(std::floor((center.x + radius) / chunk_size));
    const i32 min_chunk_z =
        static_cast<i32>(std::floor((center.z - radius) / chunk_size));
    const i32 max_chunk_z =
        static_cast<i32>(std::floor((center.z + radius) / chunk_size));

    f32 remaining_change = height_change;
    f32 volume_moved = 0.0f;
    u32 chunks_touched = 0;

    for (i32 cz = min_chunk_z; cz <= max_chunk_z; ++cz) {
        for (i32 cx = min_chunk_x; cx <= max_chunk_x; ++cx) {
            if (cx < 0 || cz < 0 || cx >= static_cast<i32>(settings_.chunk_count_x) ||
                cz >= static_cast<i32>(settings_.chunk_count_z)) {
                continue;
            }
            TerrainChunk& current =
                chunks_[static_cast<usize>(cz) * settings_.chunk_count_x +
                        static_cast<usize>(cx)];
            const f32 chunk_x = chunk_world_x(current, settings_.cell_size);
            const f32 chunk_z = chunk_world_z(current, settings_.cell_size);
            const u32 verts_per_side = settings_.chunk_resolution + 1;
            bool touched = false;

            f32 removed_volume = 0.0f;
            f32 added_volume = 0.0f;

            for (u32 local_z = 0; local_z < verts_per_side; ++local_z) {
                for (u32 local_x = 0; local_x < verts_per_side; ++local_x) {
                    const f32 world_x =
                        chunk_x + static_cast<f32>(local_x) * settings_.cell_size;
                    const f32 world_z =
                        chunk_z + static_cast<f32>(local_z) * settings_.cell_size;
                    const f32 distance =
                        glm::distance(Vec2(world_x, world_z), Vec2(center.x, center.z));
                    if (distance > radius) continue;
                    // Smooth falloff: a hard cone leaves a visible spike.
                    const f32 falloff = 1.0f - std::pow(distance / radius, 2.0f);

                    f32 change = height_change * falloff;
                    // Depositing (raising the surface) requires material in the
                    // chunk's loose pool. The sign here used to be inverted, so
                    // deposits ignored the pool entirely and created terrain out
                    // of nothing -- the "no material from nothing" test caught it.
                    if (change > 0.0f && require_loose_material) {
                        const f32 pool = current.loose_volume();
                        const f32 cell_area = settings_.cell_size * settings_.cell_size;
                        const f32 requested = change * cell_area;
                        if (pool < requested) {
                            change = std::min(change, pool / cell_area);
                        }
                    }

                    const f32 new_height =
                        std::clamp(current.height_at(local_x, local_z) + change,
                                   settings_.min_height, settings_.max_height);
                    const f32 actual_change =
                        new_height - current.height_at(local_x, local_z);
                    if (std::abs(actual_change) < 1e-5f) continue;
                    current.set_height_at(local_x, local_z, new_height);
                    if (actual_change < 0.0f) {
                        removed_volume += -actual_change * settings_.cell_size *
                                          settings_.cell_size;
                    } else {
                        added_volume += actual_change * settings_.cell_size *
                                        settings_.cell_size;
                    }
                    touched = true;

                    if (has_override && local_x < settings_.chunk_resolution &&
                        local_z < settings_.chunk_resolution) {
                        current.set_material_at(local_x, local_z, material_override);
                    }
                }
            }

            if (touched) {
                // Material accounting: digging adds to the loose pool (so it can
                // be re-deposited), depositing consumes from it.
                if (account_loose_pool) {
                    current.set_loose_volume(current.loose_volume() + removed_volume -
                                             added_volume);
                }
                current.mark_dirty();
                volume_moved += removed_volume + added_volume;
                ++chunks_touched;
            }
        }
    }

    (void)remaining_change;
    result.applied = chunks_touched > 0;
    result.volume_moved = volume_moved;
    result.chunks_touched = chunks_touched;
    result.dominant_material = material_at_world(center.x, center.z);
    if (result.applied && edit_listener_) {
        edit_listener_(result, center, radius);
    }
    return result;
}

TerrainEditResult Terrain::dig(const Vec3& center, f32 radius, f32 depth) {
    return apply_brush(center, radius, -std::abs(depth), /*require_loose*/ false,
                       TerrainMaterial::LooseGround, false);
}

TerrainEditResult Terrain::deposit(const Vec3& center, f32 radius, f32 height) {
    return apply_brush(center, radius, std::abs(height), /*require_loose*/ true,
                       TerrainMaterial::LooseGround, false);
}

TerrainEditResult Terrain::compact(const Vec3& center, f32 radius, f32 strength) {
    // Compaction lowers the surface slightly and changes the material; it does
    // not remove material from the system.
    TerrainEditResult result = apply_brush(
        center, radius, -std::abs(strength) * 0.02f, false, TerrainMaterial::Compacted, true);
    if (result.applied) {
        // Restore the removed volume to the pool: compaction compresses, it does
        // not excavate.
        TerrainChunk* current = chunk_for_edit(center.x, center.z);
        if (current != nullptr) {
            current->set_loose_volume(current->loose_volume() + result.volume_moved * 0.5f);
        }
    }
    return result;
}

TerrainEditResult Terrain::vehicle_track(const Vec3& from, const Vec3& to, f32 width,
                                         f32 depth) {
    TerrainEditResult total;
    const f32 distance = glm::distance(Vec2(from.x, from.z), Vec2(to.x, to.z));
    const u32 steps = std::max<u32>(1, static_cast<u32>(std::ceil(distance / 0.5f)));
    for (u32 i = 0; i <= steps; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(steps);
        const Vec3 point = from + (to - from) * t;
        const TerrainEditResult step = apply_brush(point, width, -std::abs(depth), false,
                                                   TerrainMaterial::Compacted, true);
        total.volume_moved += step.volume_moved;
        total.chunks_touched += step.chunks_touched;
        total.applied = total.applied || step.applied;
    }
    total.dominant_material = TerrainMaterial::Compacted;
    return total;
}

TerrainEditResult Terrain::apply_wind_erosion(f32 delta_seconds, const Vec3& wind,
                                              f32 intensity) {
    TerrainEditResult result;
    if (delta_seconds <= 0.0f) return result;
    const f32 wind_speed = glm::length(wind);
    if (wind_speed < 6.0f) return result;

    // Only loose, exposed, near-horizontal cells erode. This is a coarse grid
    // approximation of material transport, not a particle simulation.
    const f32 erosion_rate = std::max(0.0f, wind_speed - 6.0f) * 0.00004f * intensity;
    f32 moved = 0.0f;
    for (TerrainChunk& current : chunks_) {
        const u32 verts_per_side = settings_.chunk_resolution + 1;
        const f32 chunk_x = chunk_world_x(current, settings_.cell_size);
        const f32 chunk_z = chunk_world_z(current, settings_.cell_size);
        for (u32 local_z = 1; local_z + 1 < verts_per_side; ++local_z) {
            for (u32 local_x = 1; local_x + 1 < verts_per_side; ++local_x) {
                const TerrainMaterial material = current.material_at(local_x, local_z);
                const auto properties = material_properties(material);
                if (properties.dust_lift_factor < 0.3f) continue;
                const f32 height = current.height_at(local_x, local_z);
                const f32 slope =
                    std::abs(current.height_at(local_x + 1, local_z) - height) +
                    std::abs(current.height_at(local_x, local_z + 1) - height);
                if (slope > 0.6f) continue;  // steep faces shed material elsewhere
                const f32 removal =
                    erosion_rate * properties.dust_lift_factor * delta_seconds;
                if (removal <= 1e-7f) continue;
                current.set_height_at(local_x, local_z, height - removal);
                current.set_loose_volume(current.loose_volume() + removal * settings_.cell_size *
                                                                    settings_.cell_size);
                moved += removal * settings_.cell_size * settings_.cell_size;
            }
        }
        // Wind also dumps a fraction of the lifted material downwind, which is
        // what creates drifts around the outpost.
        current.mark_dirty();
        (void)chunk_x;
        (void)chunk_z;
    }
    if (moved > 0.0f) {
        result.applied = true;
        result.volume_moved = moved;
        result.chunks_touched = static_cast<u32>(chunks_.size());
    }
    return result;
}

void Terrain::relax_edges(u32 iterations) {
    for (u32 iteration = 0; iteration < iterations; ++iteration) {
        for (TerrainChunk& current : chunks_) {
            const u32 side = current.resolution() + 1;
            const std::vector<f32> heights = current.heights();
            std::vector<f32> delta(heights.size(), 0.0f);
            for (u32 z = 1; z + 1 < side; ++z) {
                for (u32 x = 1; x + 1 < side; ++x) {
                    const usize index = static_cast<usize>(z) * side + x;
                    const f32 max_talus = glm::radians(
                        material_properties(current.material_at(x, z)).max_talus_angle_degrees);
                    const f32 allowed_step = std::tan(std::min(max_talus, glm::radians(89.0f))) *
                                             settings_.cell_size;
                    constexpr i32 dx[4] = {-1, 1, 0, 0};
                    constexpr i32 dz[4] = {0, 0, -1, 1};
                    for (u32 n = 0; n < 4; ++n) {
                        const u32 nx = static_cast<u32>(static_cast<i32>(x) + dx[n]);
                        const u32 nz = static_cast<u32>(static_cast<i32>(z) + dz[n]);
                        if (nx == 0 || nz == 0 || nx + 1 >= side || nz + 1 >= side) continue;
                        const usize neighbour = static_cast<usize>(nz) * side + nx;
                        const f32 difference = heights[index] - heights[neighbour];
                        const f32 excess = std::abs(difference) - allowed_step;
                        if (excess <= 0.0f) continue;
                        const f32 transfer = excess * 0.0625f;
                        const f32 sign = difference > 0.0f ? 1.0f : -1.0f;
                        delta[index] -= sign * transfer;
                        delta[neighbour] += sign * transfer;
                    }
                }
            }
            for (u32 z = 1; z + 1 < side; ++z) {
                for (u32 x = 1; x + 1 < side; ++x) {
                    const usize index = static_cast<usize>(z) * side + x;
                    if (std::abs(delta[index]) > 1e-6f)
                        current.set_height_at(x, z, std::clamp(heights[index] + delta[index],
                                                               settings_.min_height,
                                                               settings_.max_height));
                }
            }
        }
    }
}

bool Terrain::contains(f32 world_x, f32 world_z) const {
    return world_x >= 0.0f && world_z >= 0.0f && world_x <= settings_.world_size_x() &&
           world_z <= settings_.world_size_z();
}

const TerrainChunk* Terrain::chunk_at_world(f32 world_x, f32 world_z) const {
    if (!contains(world_x, world_z)) return nullptr;
    const u32 chunk_x = std::min(static_cast<u32>(world_x / settings_.chunk_size()),
                                 settings_.chunk_count_x - 1);
    const u32 chunk_z = std::min(static_cast<u32>(world_z / settings_.chunk_size()),
                                 settings_.chunk_count_z - 1);
    return &chunks_[static_cast<usize>(chunk_z) * settings_.chunk_count_x + chunk_x];
}

f32 Terrain::height_at_world(f32 world_x, f32 world_z) const {
    if (!contains(world_x, world_z)) return 0.0f;
    f32 local_x = world_x / settings_.cell_size;
    f32 local_z = world_z / settings_.cell_size;
    local_x = std::clamp(local_x, 0.0f, static_cast<f32>(settings_.chunk_count_x *
                                                         settings_.chunk_resolution) -
                                         1.0f);
    local_z = std::clamp(local_z, 0.0f, static_cast<f32>(settings_.chunk_count_z *
                                                         settings_.chunk_resolution) -
                                         1.0f);
    const u32 global_x = static_cast<u32>(local_x);
    const u32 global_z = static_cast<u32>(local_z);
    const f32 fx = local_x - static_cast<f32>(global_x);
    const f32 fz = local_z - static_cast<f32>(global_z);
    const u32 resolution = settings_.chunk_resolution;

    const auto sample = [&](u32 gx, u32 gz) {
        const u32 chunk_x = std::min(gx / resolution, settings_.chunk_count_x - 1);
        const u32 chunk_z = std::min(gz / resolution, settings_.chunk_count_z - 1);
        const TerrainChunk& current =
            chunks_[static_cast<usize>(chunk_z) * settings_.chunk_count_x + chunk_x];
        return current.height_at(gx % resolution, gz % resolution);
    };

    const f32 h00 = sample(global_x, global_z);
    const f32 h10 = sample(std::min(global_x + 1, settings_.chunk_count_x * resolution),
                           global_z);
    const f32 h01 = sample(global_x,
                           std::min(global_z + 1, settings_.chunk_count_z * resolution));
    const f32 h11 = sample(std::min(global_x + 1, settings_.chunk_count_x * resolution),
                           std::min(global_z + 1, settings_.chunk_count_z * resolution));
    const f32 top = h00 + (h10 - h00) * fx;
    const f32 bottom = h01 + (h11 - h01) * fx;
    return top + (bottom - top) * fz;
}

f32 Terrain::height_at_world(const Vec3& world_position) const {
    return height_at_world(world_position.x, world_position.z);
}

Vec3 Terrain::normal_at_world(f32 world_x, f32 world_z) const {
    const f32 delta = settings_.cell_size;
    const f32 left = height_at_world(world_x - delta, world_z);
    const f32 right = height_at_world(world_x + delta, world_z);
    const f32 down = height_at_world(world_x, world_z - delta);
    const f32 up = height_at_world(world_x, world_z + delta);
    return glm::normalize(Vec3(left - right, 2.0f * delta, down - up));
}

TerrainMaterial Terrain::material_at_world(f32 world_x, f32 world_z) const {
    const TerrainChunk* current = chunk_at_world(world_x, world_z);
    if (current == nullptr) return TerrainMaterial::Rock;
    const f32 chunk_x = chunk_world_x(*current, settings_.cell_size);
    const f32 chunk_z = chunk_world_z(*current, settings_.cell_size);
    const u32 local_x = static_cast<u32>((world_x - chunk_x) / settings_.cell_size);
    const u32 local_z = static_cast<u32>((world_z - chunk_z) / settings_.cell_size);
    return current->material_at(local_x, local_z);
}

TerrainMaterialProperties Terrain::properties_at_world(f32 world_x, f32 world_z) const {
    return material_properties(material_at_world(world_x, world_z));
}

u32 Terrain::rebuild_dirty_chunks() {
    u32 rebuilt = 0;
    usize triangles = 0;
    for (usize index = 0; index < chunks_.size(); ++index) {
        TerrainChunk& current = chunks_[index];
        if (!current.dirty()) continue;
        const MeshData mesh = build_chunk_mesh(index);
        triangles += mesh.triangle_count();
        current.clear_dirty();
        ++rebuilt;
    }
    last_rebuild_chunks_ = rebuilt;
    last_rebuild_triangles_ = triangles;
    return rebuilt;
}

MeshData Terrain::rebuild_chunk(usize index) {
    if (index >= chunks_.size()) return MeshData{};
    const MeshData mesh = build_chunk_mesh(index);
    chunks_[index].clear_dirty();
    return mesh;
}

MeshData Terrain::build_chunk_mesh(usize index) const {
    const TerrainChunk& current = chunks_[index];
    const u32 side = current.resolution() + 1;
    const u32 last = current.resolution();
    const u32 columns = settings_.chunk_count_x;

    // Gather the coincident neighbour row/column for each existing seam. Heights
    // already agree across a seam (see the chunk-border test), so these exist
    // purely so border normals are central differences like every interior
    // vertex; otherwise each seam rendered as a lit crease.
    std::array<f32, 512> west{}, east{}, north{}, south{};
    const f32* edge_west = nullptr;
    const f32* edge_east = nullptr;
    const f32* edge_north = nullptr;
    const f32* edge_south = nullptr;
    if (side > west.size()) {
        // Pathological chunk resolution: skip the seam sampling rather than
        // overrun the scratch rows.
        return current.build_mesh(settings_);
    }
    // West/east share a z row, so their samples run along x.
    //
    // The coincident border vertex (this chunk's local 0 == the western
    // neighbour's local last) is the same height, so it cannot supply a second
    // sample. Central differencing across the seam needs the neighbour's
    // *interior* vertex one cell further out; using the shared vertex instead
    // silently collapsed to the same one-sided difference the fix was meant to
    // remove, which is why the seam only dimmed instead of disappearing.
    if (current.chunk_x() > 0) {
        const TerrainChunk& neighbour = chunks_[index - 1];
        for (u32 z = 0; z < side; ++z) west[z] = neighbour.height_at(last - 1, z);
        edge_west = west.data();
    }
    if (current.chunk_x() + 1 < columns) {
        const TerrainChunk& neighbour = chunks_[index + 1];
        for (u32 z = 0; z < side; ++z) east[z] = neighbour.height_at(1, z);
        edge_east = east.data();
    }
    // North/south share an x column, so their samples run along z.
    if (current.chunk_z() > 0) {
        const TerrainChunk& neighbour = chunks_[index - columns];
        for (u32 x = 0; x < side; ++x) north[x] = neighbour.height_at(x, last - 1);
        edge_north = north.data();
    }
    if (current.chunk_z() + 1 < settings_.chunk_count_z) {
        const TerrainChunk& neighbour = chunks_[index + columns];
        for (u32 x = 0; x < side; ++x) south[x] = neighbour.height_at(x, 1);
        edge_south = south.data();
    }
    return current.build_mesh(settings_, edge_west, edge_east, edge_north, edge_south);
}

Terrain::CollisionMesh Terrain::build_collision_mesh(const TerrainChunk& current) const {
    CollisionMesh mesh;
    mesh.chunk = current.id();
    const u32 verts_per_side = settings_.chunk_resolution + 1;
    const f32 origin_x = chunk_world_x(current, settings_.cell_size);
    const f32 origin_z = chunk_world_z(current, settings_.cell_size);
    mesh.vertices.reserve(current.vertex_count());
    for (u32 local_z = 0; local_z < verts_per_side; ++local_z) {
        for (u32 local_x = 0; local_x < verts_per_side; ++local_x) {
            mesh.vertices.emplace_back(
                origin_x + static_cast<f32>(local_x) * settings_.cell_size,
                current.height_at(local_x, local_z),
                origin_z + static_cast<f32>(local_z) * settings_.cell_size);
        }
    }
    mesh.indices.reserve(static_cast<usize>(settings_.chunk_resolution) *
                         settings_.chunk_resolution * 6);
    for (u32 local_z = 0; local_z < settings_.chunk_resolution; ++local_z) {
        for (u32 local_x = 0; local_x < settings_.chunk_resolution; ++local_x) {
            const u32 i00 = local_z * verts_per_side + local_x;
            const u32 i10 = i00 + 1;
            const u32 i01 = i00 + verts_per_side;
            const u32 i11 = i01 + 1;
            mesh.indices.insert(mesh.indices.end(), {i00, i01, i11, i00, i11, i10});
        }
    }
    return mesh;
}

std::vector<Terrain::CollisionMesh> Terrain::build_collision_meshes() const {
    std::vector<CollisionMesh> out;
    out.reserve(chunks_.size());
    for (const TerrainChunk& current : chunks_) {
        out.push_back(build_collision_mesh(current));
    }
    return out;
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------
std::string Terrain::serialize() const {
    using nlohmann::json;
    json root;
    root["version"] = kSaveVersion;
    root["seed"] = settings_.seed;
    root["chunk_resolution"] = settings_.chunk_resolution;
    root["cell_size"] = settings_.cell_size;
    root["chunk_count_x"] = settings_.chunk_count_x;
    root["chunk_count_z"] = settings_.chunk_count_z;
    json chunk_array = json::array();
    for (const TerrainChunk& current : chunks_) {
        chunk_array.push_back(json::parse(current.serialize()));
    }
    root["chunks"] = std::move(chunk_array);
    return root.dump();
}

bool Terrain::deserialize(const std::string& text, std::string* error) {
    using nlohmann::json;
    const auto fail = [error](const std::string& reason) {
        if (error != nullptr) *error = reason;
        return false;
    };
    json root;
    try {
        root = json::parse(text);
    } catch (const std::exception& exception) {
        return fail(std::string("terrain save is not valid JSON: ") + exception.what());
    }
    const int version = root.value("version", 0);
    if (version != kSaveVersion) {
        return fail("unsupported terrain save version " + std::to_string(version));
    }
    // Refuse to load terrain that was authored with a different grid: silently
    // reinterpreting heights would corrupt the world.
    if (root.value("chunk_resolution", 0u) != settings_.chunk_resolution ||
        std::abs(root.value("cell_size", 0.0f) - settings_.cell_size) > 1e-4f ||
        root.value("chunk_count_x", 0u) != settings_.chunk_count_x ||
        root.value("chunk_count_z", 0u) != settings_.chunk_count_z) {
        return fail("terrain save grid does not match the current terrain settings");
    }
    if (root.contains("chunks") && !root["chunks"].is_array()) {
        return fail("terrain save 'chunks' must be an array");
    }
    const auto chunk_array = root.contains("chunks") ? root["chunks"] : json::array();
    if (chunk_array.size() != chunks_.size()) {
        return fail("terrain save chunk count does not match the current terrain");
    }
    for (usize i = 0; i < chunks_.size(); ++i) {
        std::string chunk_error;
        if (!chunks_[i].deserialize(chunk_array[i].dump(), &chunk_error)) {
            return fail("chunk " + std::to_string(i) + ": " + chunk_error);
        }
    }
    return true;
}

}  // namespace aether::game
