#pragma once
// AETHER Engine -- chunked heightfield terrain with persistent deformation.
//
// Design (see Docs/TECHNICAL_DECISIONS.md ADR-0004):
//   * A terrain is a grid of square chunks. Each chunk stores a height field and
//     a material field (loose ground / rock / sand / compacted).
//   * Deformation is a brush operation (dig, compact, deposit) that conserves
//     material: removing height from cells adds it to the chunk's loose-material
//     pool, and depositing takes from that pool. Mass conservation is asserted by
//     the test suite.
//   * Only dirty chunks are rebuilt into meshes, which is the whole point of the
//     chunking: a rover carving a track must not remesh the world.
//   * CPU data (heights/materials) is kept separate from derived mesh data so the
//     renderer can upload/evict meshes independently, and so saves only contain
//     the small height/material arrays.
//   * The API is heightfield based now, but heights live in a plain array behind
//     a small accessor, so a later volumetric implementation can replace storage
//     without touching gameplay code.

#include <Aether/Assets/MeshBuilder.h>
#include <Aether/Core/Math.h>
#include <Aether/Core/Platform.h>

#include <functional>
#include <string>
#include <vector>

namespace aether::game {

using TerrainChunkId = u32;

enum class TerrainMaterial : u8 {
    LooseGround = 0,
    Rock = 1,
    Sand = 2,
    Compacted = 3,
    /// Saturated soil. Authored by the water layer when a cell is wet, not by
    /// digging: it is the same ground with its pores full, so it is darker,
    /// slicker and it will not stand at the dry angle of repose.
    WetGround = 4,
    /// Standing water. A cell is water when the surface layer is more than a
    /// film deep; it pools in basins and drains down the height gradient.
    Water = 5,
};

/// Water shallower than this has drained: it is a damp film, not standing water.
inline constexpr f32 kMinWaterDepth = 0.004f;
/// Depth at which the ground reads as fully saturated for shading and traction.
inline constexpr f32 kSaturationDepth = 0.10f;

const char* to_string(TerrainMaterial material);
bool parse_terrain_material(const std::string& text, TerrainMaterial& out);

/// Physical properties that drive vehicles, tracks and dust.
struct TerrainMaterialProperties {
    f32 friction = 0.7f;
    f32 compaction_resistance = 0.5f;  ///< How much a wheel / foot compacts it.
    f32 rolling_resistance = 0.12f;
    f32 dust_lift_factor = 0.4f;       ///< Wind erosion susceptibility.
    f32 shear_strength_pa = 65000.0f;  ///< Approximate soil shear failure stress.
    f32 angle_of_repose_degrees = 36.0f;
    f32 max_talus_angle_degrees = 38.0f;
    Vec4 color{0.55f, 0.47f, 0.36f, 1.0f};
};

TerrainMaterialProperties material_properties(TerrainMaterial material);

struct TerrainSettings {
    u32 chunk_resolution = 16;    ///< Cells per chunk edge (vertices = +1).
    f32 cell_size = 1.0f;         ///< Metres per cell.
    u32 chunk_count_x = 4;
    u32 chunk_count_z = 4;
    f32 max_height = 40.0f;
    f32 min_height = -40.0f;
    u64 seed = 2024;
    /// Base terrain noise parameters used by generate_procedural().
    f32 height_scale = 6.0f;
    f32 noise_frequency = 0.06f;
    u32 octaves = 3;
    bool use_planetary_biomes = false;
    f64 biome_planet_radius_m = 300.0;
    f64 biome_relief_m = 14.0;
    f64 biome_sea_level_m = -2.0;
    f64 biome_beach_width_m = 1.5;
    f64 biome_alpine_height_m = 8.0;
    f32 biome_moisture_bias = 0.0f;

    f32 world_size_x() const { return static_cast<f32>(chunk_count_x * chunk_resolution) * cell_size; }
    f32 world_size_z() const { return static_cast<f32>(chunk_count_z * chunk_resolution) * cell_size; }
    f32 chunk_size() const { return static_cast<f32>(chunk_resolution) * cell_size; }
};

struct TerrainSampleBounds {
    u32 min_x = 0;
    u32 min_z = 0;
    u32 max_x = 0; ///< Inclusive vertex/sample bound.
    u32 max_z = 0;
    bool valid = false;
};

/// One terrain chunk: CPU-side height and material fields plus derived state.
class TerrainChunk {
public:
    TerrainChunk(TerrainChunkId id, u32 x, u32 z, const TerrainSettings& settings);

    TerrainChunkId id() const { return id_; }
    u32 chunk_x() const { return chunk_x_; }
    u32 chunk_z() const { return chunk_z_; }
    /// AABB of the chunk in world space (needs the cell size, which the chunk
    /// itself does not own).
    Aabb world_bounds(f32 cell_size) const;

    u32 resolution() const { return resolution_; }
    usize vertex_count() const { return static_cast<usize>(resolution_ + 1) * (resolution_ + 1); }
    usize cell_count() const { return static_cast<usize>(resolution_) * resolution_; }

    f32 height_at(u32 local_x, u32 local_z) const;
    void set_height_at(u32 local_x, u32 local_z, f32 height);
    TerrainMaterial material_at(u32 local_x, u32 local_z) const;
    void set_material_at(u32 local_x, u32 local_z, TerrainMaterial material);
    Vec4 biome_tint_at(u32 local_x, u32 local_z) const;
    void set_biome_tint_at(u32 local_x, u32 local_z, const Vec4& tint);

    bool dirty() const { return dirty_; }
    void mark_dirty() { dirty_ = true; }
    void clear_dirty() { dirty_ = false; }
    const TerrainSampleBounds& height_dirty_bounds() const { return height_dirty_bounds_; }
    void clear_height_dirty() { height_dirty_bounds_.valid = false; }

    /// Standing water depth on this vertex, metres (0 = dry).
    f32 water_at(u32 local_x, u32 local_z) const;
    void set_water_at(u32 local_x, u32 local_z, f32 depth);
    /// Soil moisture on this vertex, 0..1.
    f32 moisture_at(u32 local_x, u32 local_z) const;
    void set_moisture_at(u32 local_x, u32 local_z, f32 moisture);
    const std::vector<f32>& water() const { return water_; }
    const std::vector<f32>& moisture() const { return moisture_; }

    /// Loose material available for deposition (cubic metres, approximated).
    f32 loose_volume() const { return loose_volume_; }
    void set_loose_volume(f32 volume) { loose_volume_ = std::max(0.0f, volume); }

    /// Builds the render mesh from the current fields. Called only for dirty
    /// chunks, by Terrain::rebuild_dirty_chunks().
    ///
    /// `edge_west/east/north/south` carry the neighbouring chunk's *coincident*
    /// row or column of heights (or nullptr at the world border). Normals are
    /// derived from central differences, so a chunk that used a one-sided
    /// difference at its border produced a normal that disagreed with its
    /// neighbour's, and the seam showed up as a straight lighting line across the
    /// ground. Sampling across the seam removes it. The heights themselves already
    /// agree, so this only changes shading, never geometry.
    MeshData build_mesh(const TerrainSettings& settings, const f32* edge_west = nullptr,
                        const f32* edge_east = nullptr, const f32* edge_north = nullptr,
                        const f32* edge_south = nullptr) const;

    /// Serializes just the fields that change: heights, materials, loose volume.
    std::string serialize() const;
    bool deserialize(const std::string& text, std::string* error = nullptr);

    const std::vector<f32>& heights() const { return heights_; }
    const std::vector<u8>& materials() const { return materials_; }
    std::vector<f32>& heights() { return heights_; }
    std::vector<u8>& materials() { return materials_; }

private:
    TerrainChunkId id_;
    u32 chunk_x_;
    u32 chunk_z_;
    u32 resolution_;
    std::vector<f32> heights_;
    std::vector<u8> materials_;
    /// Shallow water depth and soil moisture, per vertex. Parallel to heights_ so
    /// a chunk is still one contiguous allocation pattern and no cell can be
    /// addressed by one field and not another.
    std::vector<f32> water_;
    std::vector<f32> moisture_;
    /// Per-vertex generated biome albedo. W=0 keeps the legacy material tint.
    std::vector<Vec4> biome_tints_;
    f32 loose_volume_ = 0.0f;
    bool dirty_ = true;
    TerrainSampleBounds height_dirty_bounds_{};
};

/// Result of a terrain edit operation.
struct TerrainEditResult {
    bool applied = false;
    f32 volume_moved = 0.0f;
    u32 chunks_touched = 0;
    TerrainMaterial dominant_material = TerrainMaterial::LooseGround;
};

/// The terrain for one world.
class Terrain {
public:
    explicit Terrain(const TerrainSettings& settings = {});

    const TerrainSettings& settings() const { return settings_; }

    /// Fills the height field with deterministic alien terrain.
    void generate_procedural();
    /// Flattens a rectangular area (used for the outpost pad). Returns the pad
    /// height so gameplay can place structures on it.
    ///
    /// `blend` is the width of the graded shoulder outside the pad, in metres.
    /// A hard-edged flatten is a *cliff*, not a pad: it leaves the surrounding
    /// terrain untouched one cell outside the rectangle, which on generated hills
    /// is a near-vertical wall several metres tall. The machine drives along the
    /// pad and hits that wall, and because a wheeled vehicle resolved against a
    /// vertical face converts its forward momentum into vertical momentum, it
    /// ramps up the cliff and launches - the "excavator jumping around" symptom.
    /// The shoulder ramps the pad height out to the original terrain over `blend`
    /// metres so there is always a drivable approach. A blend of 0 keeps the old
    /// hard edge for callers that want a pit wall.
    f32 flatten_area(const Vec3& center, f32 half_width, f32 half_depth, f32 height,
                     f32 blend = 0.0f);
    /// Smooths a circular area towards its average height (landing pad blasting).
    void smooth_area(const Vec3& center, f32 radius, f32 strength = 1.0f);

    /// Digs a crater-ish depression and piles the removed material on the rim.
    TerrainEditResult dig(const Vec3& center, f32 radius, f32 depth);
    /// Adds material from the chunk's loose pool.
    TerrainEditResult deposit(const Vec3& center, f32 radius, f32 height);
    /// Compacts the ground (as a rolling wheel does): lowers loose material and
    /// flips affected cells to Compacted.
    TerrainEditResult compact(const Vec3& center, f32 radius, f32 strength);
    /// Transfers loose material from chunk pools into a carried payload.
    f32 extract_loose_volume(const Vec3& center, f32 radius, f32 requested_volume);
    /// Places an exact requested material volume onto the surface, bounded by max_height.
    TerrainEditResult deposit_payload(const Vec3& center, f32 radius, f32 requested_volume,
                                     TerrainMaterial material);
    /// Vehicles: draws a track between two points. Persistent by design.
    ///
    /// `depth` is the rut's target depth below the surrounding surface, not an
    /// amount removed per call. A wheeled vehicle retreads the same ground at 60 Hz
    /// and each retread used to cut the full depth again, so a stopped-but-slipping
    /// wheel sank through the pad. The rut is now cut once, along its full length,
    /// against the surface measured before the cut, and later passes only remove
    /// what has since been filled in.
    TerrainEditResult vehicle_track(const Vec3& from, const Vec3& to, f32 width,
                                    f32 depth);
    /// As vehicle_track, but the rut floor is placed relative to `reference_height`,
    /// the ground level before any rut was cut there, instead of relative to the
    /// current (already rutted) surface. Without it a wheel that stays on one spot
    /// and slips keeps finding fresh ground to press, and the rut deepens until it
    /// becomes a pit the machine falls into.
    TerrainEditResult vehicle_track(const Vec3& from, const Vec3& to, f32 width, f32 depth,
                                    f32 reference_height);
    // -- water and moisture ---------------------------------------------------
    //
    // A shallow-water layer riding on the height field. Water is carried as a
    // depth per cell and conservation is structural: rain adds a fixed budget,
    // the flow pass only moves water between neighbours, and the only sink is
    // infiltration, which turns it into moisture in the soil beneath.
    //
    // The layer is deliberately *not* a fluid simulation. It is enough to pool
    // in a trench that gets cut below the water table, to drain along the height
    // gradient when the trench is opened downhill, and to darken and weaken the
    // sand it sits in.

    /// Adds water over a disc, clamped by the surface height it would stand at.
    f32 add_water(const Vec3& center, f32 radius, f32 volume);
    /// Water depth standing on the cell at a world position, metres.
    f32 water_depth_at(f32 world_x, f32 world_z) const;
    /// Moisture in the soil at a world position, 0 (dry) to 1 (saturated).
    f32 moisture_at(f32 world_x, f32 world_z) const;
    /// Height of the free water surface, or NaN where there is no water.
    f32 water_surface_at(f32 world_x, f32 world_z) const;

    /// True when the water layer has changed since the last call, so a renderer
    /// can rebuild its surface only when there is something new to draw.
    bool consume_water_dirty();
    /// Total standing water in the world, cubic metres.
    f32 total_water_volume() const;

    /// Flow, infiltration and the soil-parameter feedback. `delta_seconds` is
    /// simulated time, not wall time. Returns the chunks whose surface layer
    /// changed.
    u32 update_water(f32 delta_seconds, u32 steps = 1);

    /// Builds the flat-shaded water surface: one quad per wet cell, at the water
    /// line, vertex coloured by depth. Returns an empty mesh when nothing is wet.
    /// Chunked the same way the terrain is, so a future 64-bit world or GPU
    /// backend can stream it without changing this signature.
    MeshData build_water_mesh() const;

    /// Wind erosion: slowly lifts loose material from exposed cells.
    TerrainEditResult apply_wind_erosion(f32 delta_seconds, const Vec3& wind,
                                         f32 intensity);
    /// Let the surface relax toward a natural slope for {iterations} passes.
    /// Talus relaxation over the whole map. Returns the number of chunks that
    /// actually moved. Intended for tools, tests and the editor; the running game
    /// uses relax_region so a slump cannot cost a full-map re-mesh.
    u32 relax_edges(u32 iterations = 1);

    /// Talus relaxation within `radius` metres of `centre`, in world space.
    ///
    /// Every vertex whose height exceeds the local repose slope against a
    /// neighbour sheds part of the excess, which is what makes a just-cut trench
    /// face or a dumped spoil heap settle into a natural angle instead of standing
    /// as a vertical wall. Scoped to a region because the full map costs ~3 ms and
    /// dirties all 64 chunks, and soil only slumps where something disturbed it.
    /// Returns the number of chunks that moved.
    u32 relax_region(const Vec3& centre, f32 radius, u32 iterations = 1);

    /// Samples the terrain height at a world position (bilinear).
    f32 height_at_world(const Vec3& world_position) const;
    f32 height_at_world(f32 world_x, f32 world_z) const;
    Vec3 normal_at_world(f32 world_x, f32 world_z) const;
    /// Samples the surface material at a world position.
    TerrainMaterial material_at_world(f32 world_x, f32 world_z) const;
    /// Physical properties at a world position (friction for vehicles).
    ///
    /// Accounts for the water layer: saturated ground is reported as WetGround, and
    /// standing water shallow enough to drive through is reported as Water. That
    /// is the whole traction hook - the vehicle asks the terrain what it is
    /// standing on and gets a different friction and rolling resistance, with no
    /// coupling from Game/ into Engine/.
    TerrainMaterialProperties properties_at_world(f32 world_x, f32 world_z) const;

    /// True when the world position is inside the terrain extent.
    bool contains(f32 world_x, f32 world_z) const;

    // -- chunks -------------------------------------------------------------
    usize chunk_count() const { return chunks_.size(); }
    const TerrainChunk& chunk(usize index) const { return chunks_[index]; }
    TerrainChunk& chunk(usize index) { return chunks_[index]; }
    const TerrainChunk* chunk_at_world(f32 world_x, f32 world_z) const;

    /// Rebuilds meshes for dirty chunks. Returns the number rebuilt.
    u32 rebuild_dirty_chunks();
    /// Rebuilds one chunk regardless of dirty state (editor use). Neighbour rows
    /// are gathered so the rebuilt mesh shades continuously across chunk seams.
    MeshData rebuild_chunk(usize index);

    /// Triangles produced by the last rebuild, for the performance overlay.
    usize last_rebuild_triangles() const { return last_rebuild_triangles_; }
    u32 last_rebuild_chunks() const { return last_rebuild_chunks_; }

    // -- collision ----------------------------------------------------------
    /// Builds triangle-mesh collision data for static physics. Returned as
    /// vertices/indices blocks per chunk; the physics module turns these into
    /// Jolt MeshShapes.
    struct CollisionMesh {
        TerrainChunkId chunk = 0;
        std::vector<Vec3> vertices;
        std::vector<u32> indices;
        bool empty() const { return indices.empty(); }
    };
    std::vector<CollisionMesh> build_collision_meshes() const;
    /// Collision mesh for one chunk only (near-player streaming).
    CollisionMesh build_collision_mesh(const TerrainChunk& chunk) const;

    // -- persistence --------------------------------------------------------
    std::string serialize() const;
    bool deserialize(const std::string& text, std::string* error = nullptr);

    /// Called after any edit so gameplay (dust, audio) can react.
    using EditListener = std::function<void(const TerrainEditResult&, const Vec3& center, f32 radius)>;
    void set_edit_listener(EditListener listener) { edit_listener_ = std::move(listener); }

private:
    /// Builds one chunk's mesh with its neighbours' seam rows attached, so the
    /// border normals are central differences. Shared by rebuild_chunk and
    /// rebuild_dirty_chunks.
    MeshData build_chunk_mesh(usize index) const;

    /// Flat snapshot of every chunk's heights, in the same chunk-major order as
    /// chunks_. Lets an edit read a stable field while writing to the live one, so
    /// the result does not depend on chunk iteration order (which made two chunks
    /// sharing a border disagree about that border).
    std::vector<f32> gather_heights() const;

    /// Shared implementation of relax_edges/relax_region. A negative radius means
    /// the whole map.
    u32 relax_field(f32 centre_x, f32 centre_z, f32 radius, u32 iterations);

    TerrainSettings settings_;
    std::vector<TerrainChunk> chunks_;
    /// Water layer scratch, reused between passes: the flow pass reads a copy of
    /// the depths while writing the live field, so it cannot depend on chunk
    /// iteration order.
    std::vector<f32> water_scratch_;
    bool water_dirty_ = false;
    usize last_rebuild_triangles_ = 0;
    u32 last_rebuild_chunks_ = 0;
    EditListener edit_listener_;

    TerrainChunk* chunk_for_edit(f32 world_x, f32 world_z);
    /// Applies a brush: positive height_change adds material, negative removes.
    ///
    /// `depth_limited` treats |height_change| as a *target* depth below the
    /// untouched surface rather than a per-call removal. A wheel passes over the
    /// same ground every frame, so a rut that removes its depth on every call dug
    /// without bound: the surface under a driven wheel fell 12 cm in one step, the
    /// wheel lost contact, and the machine dropped into the trench it had just
    /// cut for itself. With the limit, the first pass cuts the rut and later
    /// passes only re-cut what something else filled in.
    TerrainEditResult apply_brush(const Vec3& center, f32 radius, f32 height_change,
                                  bool require_loose_material, TerrainMaterial material_override,
                                  bool has_override, bool account_loose_pool = true,
                                  bool depth_limited = false);
};

}  // namespace aether::game
