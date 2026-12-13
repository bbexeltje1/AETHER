// AETHER Engine -- terrain implementation.
#include <Aether/Game/Terrain/Terrain.h>

#include <Aether/Core/Assert.h>
#include <Aether/Core/Log.h>
#include <Aether/World/PlanetTerrainBiomeSystem.h>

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
/// Distance from `point` to the segment `a`-`b`, in 2D.
f32 distance_to_segment(const Vec2& point, const Vec2& a, const Vec2& b) {
    const Vec2 ab = b - a;
    const f32 length_squared = glm::dot(ab, ab);
    if (length_squared <= 1e-12f) return glm::distance(point, a);
    const f32 t = std::clamp(glm::dot(point - a, ab) / length_squared, 0.0f, 1.0f);
    return glm::distance(point, a + ab * t);
}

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
        case TerrainMaterial::WetGround:   return "wet_ground";
        case TerrainMaterial::Water:       return "water";
    }
    return "unknown";
}

bool parse_terrain_material(const std::string& text, TerrainMaterial& out) {
    if (text == "loose_ground") { out = TerrainMaterial::LooseGround; return true; }
    if (text == "rock") { out = TerrainMaterial::Rock; return true; }
    if (text == "wet_ground") { out = TerrainMaterial::WetGround; return true; }
    if (text == "water") { out = TerrainMaterial::Water; return true; }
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
        case TerrainMaterial::WetGround:
            // Saturated sand: the films of water between grains stop them
            // interlocking. Grip and bearing both fall, and it will only stand at
            // a shallower slope than the dry material it came from, which is why
            // a cut face that reaches damp ground slumps as soon as it is opened.
            properties.friction = 0.34f;
            properties.compaction_resistance = 1.0f;
            properties.rolling_resistance = 0.30f;
            properties.dust_lift_factor = 0.05f;
            properties.shear_strength_pa = 9000.0f;
            properties.angle_of_repose_degrees = 22.0f;
            properties.max_talus_angle_degrees = 25.0f;
            properties.color = Vec4(0.24f, 0.19f, 0.14f, 1.0f);
            break;
        case TerrainMaterial::Water:
            properties.friction = 0.05f;
            properties.compaction_resistance = 0.0f;
            properties.rolling_resistance = 0.42f;
            properties.dust_lift_factor = 0.0f;
            properties.shear_strength_pa = 0.0f;
            properties.angle_of_repose_degrees = 0.0f;
            properties.max_talus_angle_degrees = 0.0f;
            properties.color = Vec4(0.13f, 0.22f, 0.24f, 1.0f);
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
    water_.assign(verts, 0.0f);
    moisture_.assign(verts, 0.0f);
    biome_tints_.assign(verts, Vec4(0.0f));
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
    // Clamp to the last *authored* material. WetGround and Water are written by the
    // water layer at render time rather than stored here, so a stored value is
    // always one of the four dry materials.
    return static_cast<TerrainMaterial>(std::min<u8>(value, 3));
}

f32 TerrainChunk::water_at(u32 local_x, u32 local_z) const {
    const u32 size = resolution_ + 1;
    const u32 x = std::min(local_x, size - 1);
    const u32 z = std::min(local_z, size - 1);
    return water_[static_cast<usize>(z) * size + x];
}

void TerrainChunk::set_water_at(u32 local_x, u32 local_z, f32 depth) {
    const u32 size = resolution_ + 1;
    const u32 x = std::min(local_x, size - 1);
    const u32 z = std::min(local_z, size - 1);
    water_[static_cast<usize>(z) * size + x] = std::max(0.0f, depth);
}

f32 TerrainChunk::moisture_at(u32 local_x, u32 local_z) const {
    const u32 size = resolution_ + 1;
    const u32 x = std::min(local_x, size - 1);
    const u32 z = std::min(local_z, size - 1);
    return moisture_[static_cast<usize>(z) * size + x];
}

void TerrainChunk::set_moisture_at(u32 local_x, u32 local_z, f32 moisture) {
    const u32 size = resolution_ + 1;
    const u32 x = std::min(local_x, size - 1);
    const u32 z = std::min(local_z, size - 1);
    moisture_[static_cast<usize>(z) * size + x] = std::clamp(moisture, 0.0f, 1.0f);
}

void TerrainChunk::set_material_at(u32 local_x, u32 local_z, TerrainMaterial material) {
    const u32 x = std::min(local_x, resolution_ - 1);
    const u32 z = std::min(local_z, resolution_ - 1);
    materials_[static_cast<usize>(z) * resolution_ + x] = static_cast<u8>(material);
    dirty_ = true;
}

Vec4 TerrainChunk::biome_tint_at(u32 local_x, u32 local_z) const {
    const u32 size = resolution_ + 1;
    const u32 x = std::min(local_x, size - 1);
    const u32 z = std::min(local_z, size - 1);
    return biome_tints_[static_cast<usize>(z) * size + x];
}

void TerrainChunk::set_biome_tint_at(u32 local_x, u32 local_z, const Vec4& tint) {
    const u32 size = resolution_ + 1;
    const u32 x = std::min(local_x, size - 1);
    const u32 z = std::min(local_z, size - 1);
    if (!std::isfinite(tint.x) || !std::isfinite(tint.y) ||
        !std::isfinite(tint.z) || !std::isfinite(tint.w)) return;
    biome_tints_[static_cast<usize>(z) * size + x] = tint;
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
            // Wet ground is darker and slightly red-shifted. This is the only place
            // the water layer touches the ground mesh: no second material pass, no
            // blended overlay, just the per-vertex colour the renderer already
            // consumes. A damp patch reads as damp because it is *tinted*, which
            // costs one multiply per vertex.
            const f32 moisture = std::clamp(
                moisture_[index] + std::clamp(water_[index] / (2.0f * kMinWaterDepth + 0.06f),
                                              0.0f, 1.0f) * 0.85f,
                0.0f, 1.0f);
            const f32 wet = 1.0f - 0.42f * moisture;
            const Vec4 biome_tint = biome_tints_[index];
            const f32 red = biome_tint.w > 0.0f
                ? properties.color.x * 0.22f + biome_tint.x * 0.78f : properties.color.x;
            const f32 green = biome_tint.w > 0.0f
                ? properties.color.y * 0.22f + biome_tint.y * 0.78f : properties.color.y;
            const f32 blue = biome_tint.w > 0.0f
                ? properties.color.z * 0.22f + biome_tint.z * 0.78f : properties.color.z;
            vertex.color = Vertex::pack_color(
                Vec4(red * variation * wet,
                     green * variation * wet * (1.0f - 0.06f * moisture),
                     blue * variation * wet * (1.0f - 0.16f * moisture), 1.0f));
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

    aether::world::PlanetTerrainBiomeSettings biome_settings;
    biome_settings.radius_m = settings_.biome_planet_radius_m;
    biome_settings.relief_m = settings_.biome_relief_m;
    biome_settings.sea_level_m = settings_.biome_sea_level_m;
    biome_settings.beach_width_m = settings_.biome_beach_width_m;
    biome_settings.alpine_height_m = settings_.biome_alpine_height_m;
    biome_settings.climate_axis = DVec3(0.0, 0.0, 1.0);
    biome_settings.equatorial_temperature_c = 30.0;
    biome_settings.polar_temperature_c = -42.0;
    biome_settings.temperature_noise_c = 4.5;
    biome_settings.moisture_bias = settings_.biome_moisture_bias;
    biome_settings.seed = settings_.seed;
    const aether::world::PlanetTerrainBiomeSystem biome_system(biome_settings);

    for (TerrainChunk& current : chunks_) {
        for (u32 local_z = 0; local_z < verts_per_side; ++local_z) {
            for (u32 local_x = 0; local_x < verts_per_side; ++local_x) {
                const f32 world_x =
                    chunk_world_x(current, settings_.cell_size) +
                    static_cast<f32>(local_x) * settings_.cell_size;
                const f32 world_z =
                    chunk_world_z(current, settings_.cell_size) +
                    static_cast<f32>(local_z) * settings_.cell_size;
                const f32 noise = fbm(world_x, world_z, settings_.octaves, settings_.seed,
                                      settings_.noise_frequency);

                f32 height = 0.0f;
                TerrainMaterial material = TerrainMaterial::LooseGround;
                if (settings_.use_planetary_biomes) {
                    const DVec3 direction(
                        (static_cast<f64>(world_x) - half_x) / settings_.biome_planet_radius_m,
                        1.0,
                        (static_cast<f64>(world_z) - half_z) / settings_.biome_planet_radius_m);
                    aether::world::PlanetTerrainBiomeSample biome;
                    if (!biome_system.sample_surface(direction, biome)) {
                        AETHER_ERROR("terrain") << "planetary biome sampler rejected terrain settings";
                        continue;
                    }
                    const f32 local_detail =
                        (noise - 0.5f) * settings_.height_scale * 0.9f +
                        std::pow(std::abs(noise * 2.0f - 1.0f), 2.0f) *
                            settings_.height_scale * 0.24f;
                    height = std::clamp(static_cast<f32>(biome.height_m) + local_detail,
                                        settings_.min_height, settings_.max_height);
                    current.set_biome_tint_at(local_x, local_z, biome.albedo);
                    switch (biome.material) {
                        case aether::world::PlanetSurfaceMaterial::Water:
                        case aether::world::PlanetSurfaceMaterial::Sand:
                            material = TerrainMaterial::Sand;
                            break;
                        case aether::world::PlanetSurfaceMaterial::Ice:
                        case aether::world::PlanetSurfaceMaterial::Snow:
                        case aether::world::PlanetSurfaceMaterial::Rock:
                        case aether::world::PlanetSurfaceMaterial::Gravel:
                            material = TerrainMaterial::Rock;
                            break;
                        case aether::world::PlanetSurfaceMaterial::Soil:
                        case aether::world::PlanetSurfaceMaterial::Grass:
                        case aether::world::PlanetSurfaceMaterial::ForestFloor:
                            material = TerrainMaterial::LooseGround;
                            break;
                    }
                    if (biome.is_water) {
                        const f32 water_depth = settings_.biome_sea_level_m - height;
                        current.set_water_at(local_x, local_z,
                            std::max(kMinWaterDepth * 2.0f, water_depth));
                    }
                } else {
                    const f32 radial =
                        glm::length(Vec2(world_x - half_x, world_z - half_z)) /
                        std::max(half_x, half_z);
                    const f32 bowl = -radial * radial * settings_.height_scale * 0.45f;
                    const f32 ridge =
                        std::pow(std::abs(noise * 2.0f - 1.0f), 2.0f) *
                        settings_.height_scale * 0.6f;
                    height = std::clamp(
                        (noise - 0.35f) * settings_.height_scale * 2.0f + bowl + ridge,
                        settings_.min_height, settings_.max_height);
                    if (local_x < settings_.chunk_resolution &&
                        local_z < settings_.chunk_resolution) {
                        if (noise > 0.72f) material = TerrainMaterial::Rock;
                        else if (noise < 0.28f) material = TerrainMaterial::Sand;
                    }
                }

                current.set_height_at(local_x, local_z, height);
                if (local_x < settings_.chunk_resolution &&
                    local_z < settings_.chunk_resolution) {
                    current.set_material_at(local_x, local_z, material);
                }
            }
        }
        current.mark_dirty();
    }
    for (TerrainChunk& current : chunks_) {
        current.set_loose_volume(static_cast<f32>(current.cell_count()) * 0.5f);
    }
    AETHER_INFO("terrain") << "generated " << chunks_.size() << " chunks ("
                           << settings_.world_size_x() << " x " << settings_.world_size_z()
                           << " m)"
                           << (settings_.use_planetary_biomes ? " with planetary biomes" : "");
}

f32 Terrain::flatten_area(const Vec3& center, f32 half_width, f32 half_depth,
                          f32 height, f32 blend) {
    f32 adjusted = std::clamp(height, settings_.min_height, settings_.max_height);
    // The shoulder has to read the terrain *before* it is overwritten, or the ramp
    // blends the pad into itself and produces a straight wall again.
    const std::vector<f32> original =
        blend > 0.0f ? gather_heights() : std::vector<f32>{};
    const u32 verts_per_chunk = settings_.chunk_resolution + 1;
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
                const f32 outside_x = std::abs(world_x - center.x) - half_width;
                const f32 outside_z = std::abs(world_z - center.z) - half_depth;
                const f32 outside = std::max(outside_x, outside_z);
                if (outside <= 0.0f) {
                    current.set_height_at(local_x, local_z, adjusted);
                    touched = true;
                } else if (outside < blend) {
                    // Smoothstep, not linear: a linear ramp still has a slope
                    // discontinuity at both ends, and the wheels find it.
                    const f32 t = outside / blend;
                    const f32 eased = t * t * (3.0f - 2.0f * t);
                    const usize chunk_index =
                        static_cast<usize>(current.chunk_z()) * settings_.chunk_count_x +
                        static_cast<usize>(current.chunk_x());
                    const usize offset =
                        chunk_index * static_cast<usize>(verts_per_chunk) * verts_per_chunk +
                        static_cast<usize>(local_z) * verts_per_chunk +
                        static_cast<usize>(local_x);
                    const f32 upslope = original[offset];
                    current.set_height_at(local_x, local_z,
                                          adjusted + (upslope - adjusted) * eased);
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
                                       bool account_loose_pool, bool depth_limited) {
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
                    if (depth_limited && change < 0.0f) {
                        // Treat `change` as a target depth below the surface this
                        // vertex's neighbours already sit at. The reference is the
                        // tallest of the four orthogonal neighbours (the local
                        // ground), so a repeated pass over the same rut converges
                        // instead of digging deeper every frame, while a rut that
                        // silts up can be cut again. A strict per-vertex limit is
                        // not enough: a wheel running along a line pushes every
                        // crossed cell down and the run sinks a little each pass.
                        const f32 self = current.height_at(local_x, local_z);
                        f32 reference = self;
                        if (local_x > 0) reference = std::max(reference, current.height_at(local_x - 1, local_z));
                        if (local_x + 1 < verts_per_side) reference = std::max(reference, current.height_at(local_x + 1, local_z));
                        if (local_z > 0) reference = std::max(reference, current.height_at(local_x, local_z - 1));
                        if (local_z + 1 < verts_per_side) reference = std::max(reference, current.height_at(local_x, local_z + 1));
                        const f32 target = reference + change;
                        if (self <= target) continue;
                        change = target - self;
                    }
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
    // Measure the surrounding ground now: this is the surface the rut is cut into,
    // before this call changes it. Samples along the whole run share it so a long
    // segment cannot step its own reference down as it goes.
    f32 reference = 0.0f;
    u32 samples = 0;
    const f32 distance = glm::distance(Vec2(from.x, from.z), Vec2(to.x, to.z));
    const u32 steps = std::max<u32>(1, static_cast<u32>(std::ceil(distance / 0.5f)));
    // Sample perpendicular to the direction of travel, one cell beyond the rut's
    // rim: sampling along the axis would read the rut this same pass is about to
    // cut, and sampling exactly on the rim reads it through bilinear interpolation
    // (a rut 0.3 m wide in 1 m cells, sampled at 0.3 m, is already 70% cut), which
    // leaves the rut deepening by that fraction every pass instead of converging.
    Vec2 direction(to.x - from.x, to.z - from.z);
    const f32 length = glm::length(direction);
    direction = length > 1e-6f ? direction / length : Vec2(0.0f, 1.0f);
    const Vec2 perpendicular(-direction.y, direction.x);
    const f32 rim = width + settings_.cell_size;
    for (u32 i = 0; i <= steps; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(steps);
        const Vec3 point = from + (to - from) * t;
        const f32 left = height_at_world(point.x + perpendicular.x * rim,
                                         point.z + perpendicular.y * rim);
        const f32 right = height_at_world(point.x - perpendicular.x * rim,
                                          point.z - perpendicular.y * rim);
        reference += (left + right) * 0.5f;
        ++samples;
    }
    if (samples == 0) return {};
    return vehicle_track(from, to, width, depth, reference / static_cast<f32>(samples));
}

TerrainEditResult Terrain::vehicle_track(const Vec3& from, const Vec3& to, f32 width,
                                         f32 depth, f32 reference_height) {
    TerrainEditResult total;
    const f32 target = -std::abs(depth);
    if (!(width > 0.0f) || target == 0.0f) return total;
    const f32 distance = glm::distance(Vec2(from.x, from.z), Vec2(to.x, to.z));
    const usize columns = static_cast<usize>(settings_.chunk_count_x);
    const usize rows = static_cast<usize>(settings_.chunk_count_z);
    // One pass over every vertex in the rut's bounding box: a per-sample brush caps
    // the height, so overlapping samples still only cut to the target. Doing it in
    // one pass also means the reference surface each vertex is measured against has
    // not been cut yet by a neighbouring sample of the same track.
    for (usize cz = 0; cz < rows; ++cz) {
        for (usize cx = 0; cx < columns; ++cx) {
            TerrainChunk& current = chunks_[cz * columns + cx];
            const f32 ox = chunk_world_x(current, settings_.cell_size);
            const f32 oz = chunk_world_z(current, settings_.cell_size);
            const u32 side = settings_.chunk_resolution + 1;
            // Reference heights come from a snapshot taken before this pass. Read
            // live, each vertex would measure against a neighbour this same rut has
            // already cut, and the rut would cascade downward along its own length
            // 3 cm at a time until the wheel fell through the pad.
            const std::vector<f32> before = current.heights();
            f32 removed = 0.0f;
            bool touched = false;
            for (u32 lz = 0; lz < side; ++lz) {
                for (u32 lx = 0; lx < side; ++lx) {
                    const f32 wx = ox + static_cast<f32>(lx) * settings_.cell_size;
                    const f32 wz = oz + static_cast<f32>(lz) * settings_.cell_size;
                    const f32 distance_to_axis = distance_to_segment(
                        Vec2(wx, wz), Vec2(from.x, from.z), Vec2(to.x, to.z));
                    if (distance_to_axis > width) continue;
                    // Round-bottomed rut, full depth on the axis, zero at the rim.
                    const f32 rim = distance_to_axis / width;
                    const f32 falloff = std::sqrt(std::max(0.0f, 1.0f - rim * rim));
                    // Measure against the neighbours outside the rut, not the
                    // neighbours inside it: two crossing tracks would otherwise
                    // each use the other's cut as their reference and dig a pit.
                    const usize index = static_cast<usize>(lz) * side + lx;
                    const f32 self = before[index];
                    // Never below the untouched ground, never above the current
                    // surface (a rut does not raise ground it has already cut).
                    const f32 floor_height = std::min(
                        self, std::max(settings_.min_height, reference_height +
                                                            target * falloff));
                    if (self <= floor_height) continue;
                    const f32 change = floor_height - self;
                    current.set_height_at(lx, lz, floor_height);
                    if (lx < settings_.chunk_resolution && lz < settings_.chunk_resolution) {
                        current.set_material_at(lx, lz, TerrainMaterial::Compacted);
                    }
                    removed += -change * settings_.cell_size * settings_.cell_size;
                    touched = true;
                }
            }
            if (!touched) continue;
            current.mark_dirty();
            total.chunks_touched++;
            total.volume_moved += removed;
        }
    }
    total.applied = total.chunks_touched > 0;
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

u32 Terrain::relax_edges(u32 iterations) { return relax_field(0.0f, 0.0f, -1.0f, iterations); }

u32 Terrain::relax_region(const Vec3& centre, f32 radius, u32 iterations) {
    if (!(radius > 0.0f) || !std::isfinite(radius)) return 0;
    return relax_field(centre.x, centre.z, radius, iterations);
}

u32 Terrain::relax_field(f32 centre_x, f32 centre_z, f32 radius, u32 iterations) {
    const u32 steps_x = settings_.chunk_count_x * settings_.chunk_resolution;
    const u32 steps_z = settings_.chunk_count_z * settings_.chunk_resolution;
    if (steps_x < 2 || steps_z < 2 || iterations == 0) return 0;

    // Talus relaxation over the *global* height field.
    //
    // The old version iterated each chunk's interior (local 1 .. resolution-1),
    // so no vertex on a chunk border was ever relaxed and the four cells touching
    // a seam kept their full slope. Real soil does not know where the chunk grid
    // is, so a spoil heap that happened to straddle a boundary stayed pointed
    // there while the rest of it slumped - and a heap entirely inside one chunk
    // slumped while the identical heap on a seam did not.
    //
    // Working in global coordinates against a snapshot also makes one iteration
    // independent of chunk visitation order, which the per-chunk version was not:
    // it read the live array, so a cell relaxed from the west saw its eastern
    // neighbour's pre- or post-relaxation height depending on visit order.
    //
    // The snapshot is taken once per *iteration*, not once per call. Taking it
    // outside the loop made every iteration after the first compute its excess
    // from the original heights while writing onto terrain that had already
    // moved, so the same delta was applied again and again instead of relaxing
    // the slope that was actually there. The visible result was a talus solver
    // that stopped dead at about 46 degrees no matter what the material was:
    // `relax_region(c, r, 20)` left a heap at 2.30 m where twenty separate
    // `relax_region(c, r, 1)` calls brought it to 1.93 m.
    std::vector<f32> snapshot;
    const u32 columns = settings_.chunk_count_x;
    const u32 rows = settings_.chunk_count_z;
    const u32 resolution = settings_.chunk_resolution;
    const f32 cell = settings_.cell_size;

    // The final vertex of the world (gx == steps_x) lives in the last chunk at
    // local index `resolution`, so the chunk index has to be clamped before use:
    // dividing steps_x by the resolution otherwise yields chunk_count_x, one past
    // the end. The old code never had to get this right because it skipped
    // borders entirely.
    // Vertex window. One vertex of margin on each side so a moving edge vertex can
    // still see its neighbour outside the region.
    u32 gx0 = 0;
    u32 gz0 = 0;
    u32 gx1 = steps_x;
    u32 gz1 = steps_z;
    if (radius > 0.0f) {
        const f32 min_x = centre_x - radius;
        const f32 max_x = centre_x + radius;
        const f32 min_z = centre_z - radius;
        const f32 max_z = centre_z + radius;
        if (max_x < 0.0f || max_z < 0.0f ||
            min_x > settings_.world_size_x() || min_z > settings_.world_size_z()) {
            return 0; // entirely outside the terrain
        }
        const f32 inv = 1.0f / cell;
        gx0 = static_cast<u32>(std::max(0.0f, std::floor(min_x * inv))) > 1
                  ? static_cast<u32>(std::max(0.0f, std::floor(min_x * inv))) - 1
                  : 0;
        gz0 = static_cast<u32>(std::max(0.0f, std::floor(min_z * inv))) > 1
                  ? static_cast<u32>(std::max(0.0f, std::floor(min_z * inv))) - 1
                  : 0;
        gx1 = std::min<u32>(steps_x,
                            static_cast<u32>(std::ceil(std::max(0.0f, max_x) * inv)) + 1);
        gz1 = std::min<u32>(steps_z,
                            static_cast<u32>(std::ceil(std::max(0.0f, max_z) * inv)) + 1);
    }

    // Snapshot and delta both cover the active window plus one vertex of margin.
    // They used to cover (and gather_heights() used to copy) the entire world:
    // 67k floats every pass, which was 7.0 ms of a 7.1 ms slump pass at any radius.
    const u32 win_x0 = gx0 > 0 ? gx0 - 1 : 0;
    const u32 win_z0 = gz0 > 0 ? gz0 - 1 : 0;
    const u32 win_x1 = std::min<u32>(steps_x, gx1 + 1);
    const u32 win_z1 = std::min<u32>(steps_z, gz1 + 1);
    const u32 win_w = win_x1 - win_x0 + 1;
    const u32 win_h = win_z1 - win_z0 + 1;

    auto split = [&](i64 gx, i64 gz, usize& chunk_index, u32& local_x, u32& local_z) {
        const u32 cx = std::min<u32>(static_cast<u32>(gx) / resolution, columns - 1);
        const u32 cz = std::min<u32>(static_cast<u32>(gz) / resolution, rows - 1);
        chunk_index = static_cast<usize>(cz) * columns + cx;
        local_x = static_cast<u32>(gx) - cx * resolution;
        local_z = static_cast<u32>(gz) - cz * resolution;
    };
    // The snapshot only covers the active window plus one vertex of margin (the
    // pass never reads further than a neighbour step). Copying the whole world -
    // 64 chunks of 33x33 vertices, 67k floats - cost 7.0 ms of the 7.1 ms a
    // 10 m slump pass took, and the pass runs five times a second while soil is
    // moving. Outside the window the live value is correct anyway: nothing in
    // the pass touches it.
    auto read = [&](i64 gx, i64 gz) -> f32 {
        usize chunk_index = 0;
        u32 lx = 0;
        u32 lz = 0;
        split(gx, gz, chunk_index, lx, lz);
        lx = std::min(lx, resolution);
        lz = std::min(lz, resolution);
        if (!snapshot.empty() && gx >= static_cast<i64>(win_x0) &&
            gx <= static_cast<i64>(win_x1) && gz >= static_cast<i64>(win_z0) &&
            gz <= static_cast<i64>(win_z1)) {
            return snapshot[static_cast<usize>(gz - win_z0) * win_w +
                            static_cast<usize>(gx - win_x0)];
        }
        return chunks_[chunk_index].height_at(lx, lz);
    };
    // Material decides the repose angle: rock barely moves, sand cascades. The
    // material grid is per cell, so a corner vertex reuses the last cell rather
    // than reading past it.
    auto repose_step = [&](i64 gx, i64 gz) -> f32 {
        usize chunk_index = 0;
        u32 lx = 0;
        u32 lz = 0;
        split(gx, gz, chunk_index, lx, lz);
        lx = std::min(lx, resolution - 1);
        lz = std::min(lz, resolution - 1);
        const TerrainChunk& chunk = chunks_[chunk_index];
        const TerrainMaterial material = chunk.material_at(lx, lz);
        f32 max_talus =
            glm::radians(material_properties(material).max_talus_angle_degrees);
        // Wet ground will not stand as steep as the same material dry, so a cut
        // face that reaches damp sand slumps shallower than one in dry sand. This
        // is the feedback the water layer has on the slump pass: the saturated
        // angle of repose, reached through the material, not a separate rule.
        if (chunk.water_at(lx, lz) > kMinWaterDepth ||
            chunk.moisture_at(lx, lz) > 0.5f) {
            max_talus = std::min(max_talus,
                                 glm::radians(material_properties(TerrainMaterial::WetGround)
                                                  .max_talus_angle_degrees));
        }
        return std::tan(std::min(max_talus, glm::radians(89.0f))) * cell;
    };


    // Every chunk keeps its own copy of the vertices on its border, and the renderer
    // and heightfield both read that copy. Writing only the one chunk `split`
    // happens to pick leaves the other side of every seam holding the pre-relaxation
    // height, which shows up as a vertical wall along the chunk grid. Write all
    // copies of the vertex: two on a border, four on a corner.
    auto write_vertex = [&](u32 gx, u32 gz, f32 height) {
        const u32 cx = std::min<u32>(gx / resolution, columns - 1);
        const u32 cz = std::min<u32>(gz / resolution, rows - 1);
        const u32 lx = gx - cx * resolution;
        const u32 lz = gz - cz * resolution;
        const u32 x_lo = lx == 0 && cx > 0 ? cx - 1 : cx;
        const u32 z_lo = lz == 0 && cz > 0 ? cz - 1 : cz;
        for (u32 zc = z_lo; zc <= cz; ++zc) {
            for (u32 xc = x_lo; xc <= cx; ++xc) {
                TerrainChunk& chunk = chunks_[static_cast<usize>(zc) * columns + xc];
                chunk.set_height_at(gx - xc * resolution, gz - zc * resolution, height);
            }
        }
    };

    std::vector<f32> delta(static_cast<usize>(win_w) * win_h, 0.0f);
    std::vector<u8> moved(static_cast<usize>(columns) * rows, 0);
    // delta is windowed, so every index into it is relative to win_x0/win_z0.
    // Indexing it with the global stride wrote past the end of the vector.
    auto delta_index = [&](i64 gx, i64 gz) {
        return static_cast<usize>(gz - static_cast<i64>(win_z0)) * win_w +
               static_cast<usize>(gx - static_cast<i64>(win_x0));
    };
    constexpr i32 dx[4] = {-1, 1, 0, 0};
    constexpr i32 dz[4] = {0, 0, -1, 1};

    for (u32 iteration = 0; iteration < iterations; ++iteration) {
        // Each iteration sees the world as the previous one left it. Only the
        // active window is copied; the pass cannot read outside it.
        snapshot.resize(static_cast<usize>(win_w) * win_h);
        for (u32 gz = win_z0; gz <= win_z1; ++gz) {
            for (u32 gx = win_x0; gx <= win_x1; ++gx) {
                usize chunk_index = 0;
                u32 lx = 0;
                u32 lz = 0;
                split(gx, gz, chunk_index, lx, lz);
                lx = std::min(lx, resolution);
                lz = std::min(lz, resolution);
                snapshot[static_cast<usize>(gz - win_z0) * win_w + (gx - win_x0)] =
                    chunks_[chunk_index].height_at(lx, lz);
            }
        }
        std::fill(delta.begin(), delta.end(), 0.0f);
        for (u32 gz = gz0; gz <= gz1; ++gz) {
            for (u32 gx = gx0; gx <= gx1; ++gx) {
                const usize index = delta_index(gx, gz);
                const f32 self = read(gx, gz);
                const f32 allowed_step = repose_step(gx, gz);
                for (u32 n = 0; n < 4; ++n) {
                    const i64 nx = static_cast<i64>(gx) + dx[n];
                    const i64 nz = static_cast<i64>(gz) + dz[n];
                    if (nx < 0 || nz < 0 || nx > static_cast<i64>(steps_x) ||
                        nz > static_cast<i64>(steps_z)) {
                        continue;
                    }
                    const f32 difference = self - read(nx, nz);
                    const f32 excess = std::abs(difference) - allowed_step;
                    if (excess <= 0.0f) continue;
                    // A sixteenth of the excess per neighbour per pass. Spread
                    // over four neighbours this shifts at most a quarter of one
                    // cell's overhang per iteration, which is stable; a larger
                    // share oscillates between passes.
                    const f32 transfer = excess * 0.0625f;
                    const f32 sign = difference > 0.0f ? 1.0f : -1.0f;
                    delta[index] -= sign * transfer;
                    delta[delta_index(nx, nz)] += sign * transfer;
                }
            }
        }

        for (u32 gz = gz0; gz <= gz1; ++gz) {
            for (u32 gx = gx0; gx <= gx1; ++gx) {
                const f32 change = delta[delta_index(gx, gz)];
                if (std::abs(change) <= 1e-6f) continue;
                const f32 before = read(gx, gz);
                const f32 after =
                    std::clamp(before + change, settings_.min_height, settings_.max_height);
                if (after == before) continue;
                // `before` and the deltas both come from this iteration's
                // snapshot, so the pass is order-independent, and the write lands
                // on the live vertex the next iteration will snapshot.
                write_vertex(gx, gz, after);
                usize chunk_index = 0;
                u32 lx = 0;
                u32 lz = 0;
                split(gx, gz, chunk_index, lx, lz);
                moved[chunk_index] = 1;
                if (gx % resolution == 0 && gx > 0) moved[chunk_index - 1] = 1;
                if (gz % resolution == 0 && gz > 0) moved[chunk_index - columns] = 1;
                if (gx % resolution == 0 && gx > 0 && gz % resolution == 0 && gz > 0)
                    moved[chunk_index - columns - 1] = 1;
            }
        }
    }

    u32 touched = 0;
    for (usize i = 0; i < moved.size(); ++i) {
        if (moved[i]) {
            chunks_[i].mark_dirty();
            ++touched;
        }
    }
    return touched;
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
    const TerrainMaterial material = material_at_world(world_x, world_z);
    if (material == TerrainMaterial::Rock) return material_properties(material);
    const f32 depth = water_depth_at(world_x, world_z);
    if (depth > 0.06f) return material_properties(TerrainMaterial::Water);
    if (depth > kMinWaterDepth || moisture_at(world_x, world_z) > 0.45f) {
        return material_properties(TerrainMaterial::WetGround);
    }
    return material_properties(material);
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
