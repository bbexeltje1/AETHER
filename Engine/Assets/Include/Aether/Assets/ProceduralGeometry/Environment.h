#pragma once
// AETHER Engine -- procedural environment and gameplay prop generators.
//
// Everything here is deterministic in (parameters, seed). Rocks, debris and
// craters use the shared Rng so the same seed rebuilds the same alien landscape
// on every machine -- a requirement for reproducible saves and CI asset tests.

#include <Aether/Assets/ProceduralGeometry/Architecture.h>

namespace aether::proc {

// ---------------------------------------------------------------------------
// Environment
// ---------------------------------------------------------------------------
struct RockParams {
    f32 radius = 0.8f;
    u32 subdivision = 1;   ///< Icosphere-ish detail level (0 = 12 triangles).
    f32 irregularity = 0.28f;  ///< Vertex displacement scale (0 = perfect sphere).
    f32 flattening = 0.75f;    ///< Y scale; rocks settle flatter than they are tall.
    Vec4 color = palette::kRock;
    Vec4 accent_color = palette::kRockDark;
    u64 seed = 1;
};

struct TerrainPatchParams {
    f32 size = 40.0f;
    u32 resolution = 32;   ///< Cells per side; vertices per side = resolution + 1
    f32 height_scale = 2.4f;
    f32 noise_frequency = 0.12f;
    u32 octaves = 3;
    u64 seed = 7;
};

struct DebrisParams {
    u32 piece_count = 12;
    f32 field_radius = 3.0f;
    f32 max_piece_size = 0.45f;
    u64 seed = 11;
};

struct CraterParams {
    f32 radius = 1.6f;
    f32 depth = 0.35f;
    f32 rim_height = 0.09f;
    u32 segments = 16;
    u32 rings = 4;
};

struct GeologicalFormationParams {
    f32 base_radius = 2.2f;
    f32 height = 6.0f;
    u32 sides = 7;
    u32 tiers = 4;
    f32 taper = 0.72f;
    f32 twist = 0.25f;
    f32 jitter = 0.18f;
    u64 seed = 23;
};

struct VegetationParams {
    f32 height = 1.2f;
    u32 fronds = 5;
    f32 frond_length = 0.55f;
    f32 stem_radius = 0.035f;
    Vec4 stem_color{0.20f, 0.24f, 0.16f, 1.0f};
    Vec4 frond_color{0.34f, 0.52f, 0.28f, 1.0f};
    u64 seed = 31;
};

struct ModularStructureParams {
    f32 width = 2.4f;
    f32 height = 2.2f;
    f32 depth = 2.4f;
    bool with_roof = true;
    bool with_windows = true;
    u32 window_count = 2;
    Vec4 body_color = palette::kHullGrey;
};

// ---------------------------------------------------------------------------
// Gameplay props
// ---------------------------------------------------------------------------
struct ContainerParams {
    Vec3 size{0.8f, 0.8f, 0.8f};   ///< Full extents, not half extents.
    bool with_lid = true;
    bool ribbed = true;
    Vec4 color = palette::kCrate;
    Vec4 trim_color = palette::kCrateDark;
};

struct CrateParams {
    Vec3 size{0.6f, 0.6f, 0.6f};
    bool reinforced = true;
    u32 band_count = 2;
    Vec4 color = palette::kCrate;
};

struct EquipmentCaseParams {
    Vec3 size{0.55f, 0.3f, 0.4f};
    bool with_handle = true;
    bool with_latches = true;
    Vec4 color{0.30f, 0.32f, 0.36f, 1.0f};
};

struct ToolParams {
    enum class Kind : u8 { Wrench = 0, Welder, SampleTank, Probe };
    Kind kind = Kind::Wrench;
    f32 length = 0.34f;
    f32 thickness = 0.035f;
};

struct FurnitureParams {
    enum class Kind : u8 { Bench = 0, Table, Locker, Chair, Rack };
    Kind kind = Kind::Bench;
    Vec3 size{1.2f, 0.8f, 0.45f};
    Vec4 color = palette::kHullGrey;
};

struct PortableDeviceParams {
    enum class Kind : u8 { Scanner = 0, Radio, Beacon, SampleJar };
    Kind kind = Kind::Scanner;
    Vec3 size{0.18f, 0.07f, 0.12f};
    Vec4 color = palette::kDarkMetal;
    Vec4 signal_color = palette::kAccentCyan;
};

struct CollectibleParams {
    enum class Kind : u8 { DataCore = 0, MineralShard, PowerFuse, Artefact };
    Kind kind = Kind::DataCore;
    f32 size = 0.14f;
    u64 seed = 41;
};

// ---------------------------------------------------------------------------
// Generators
// ---------------------------------------------------------------------------
GeneratedAsset generate_rock(const RockParams& params = {});
GeneratedAsset generate_terrain_patch(const TerrainPatchParams& params = {});
GeneratedAsset generate_debris_field(const DebrisParams& params = {});
GeneratedAsset generate_crater(const CraterParams& params = {});
GeneratedAsset generate_geological_formation(const GeologicalFormationParams& params = {});
GeneratedAsset generate_vegetation(const VegetationParams& params = {});
GeneratedAsset generate_modular_structure(const ModularStructureParams& params = {});

GeneratedAsset generate_container(const ContainerParams& params = {});
GeneratedAsset generate_crate(const CrateParams& params = {});
GeneratedAsset generate_equipment_case(const EquipmentCaseParams& params = {});
GeneratedAsset generate_tool(const ToolParams& params = {});
GeneratedAsset generate_furniture(const FurnitureParams& params = {});
GeneratedAsset generate_portable_device(const PortableDeviceParams& params = {});
GeneratedAsset generate_collectible(const CollectibleParams& params = {});

/// Shared helper: registers every generator's collision proxy as a compound box
/// derived from the visual bounds. Used by simple props where a box is correct.
CollisionShapeDescription box_collision_from_bounds(const MeshBounds& bounds);

}  // namespace aether::proc
