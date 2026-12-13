#pragma once
#include <Aether/Core/Math.h>
#include <Aether/Game/Terrain/SoilMaterial.h>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace aether::game {

/// Persistent state for one deformed SCM grid node. SI units.
struct ScmNodeState {
    SoilMaterialId material_id = SoilMaterialId::LooseGround;
    f32 initial_surface_m = 0.0f;
    f32 current_surface_m = 0.0f;
    Vec3 initial_normal{0.0f, 1.0f, 0.0f};
    f32 hit_level_m = 0.0f;
    f32 sinkage_m = 0.0f;
    f32 plastic_sinkage_m = 0.0f;
    f32 elastic_sinkage_m = 0.0f;
    f32 shear_displacement_m = 0.0f;
    f32 yield_pressure_pa = 0.0f;
    f32 normal_pressure_pa = 0.0f;
    f32 shear_stress_pa = 0.0f;
    f32 plastic_flow_m_per_s = 0.0f;
};

/// One contact sample produced by a geometry adapter (Jolt in R3).
/// patch_oob_m_inv is contact-patch perimeter/(2*area), in inverse metres.
struct ScmContactInput {
    f32 fixed_step_seconds = 1.0f / 60.0f;
    f32 patch_oob_m_inv = 0.0f;
    f32 node_area_m2 = 0.01f;
    f32 damping_pa_s_per_m = 0.0f;
    f32 moisture_fraction = 0.0f;
    Vec3 hit_point_world{0.0f};
    Vec3 contact_velocity_world{0.0f};
    Vec3 body_com_world{0.0f};
};

struct ScmContactResult {
    bool active = false;
    f32 penetration_m = 0.0f;
    f32 normal_pressure_pa = 0.0f;
    f32 shear_stress_pa = 0.0f;
    Vec3 force_world{0.0f};
    Vec3 torque_about_com_world{0.0f};
};

struct ScmGridCoord {
    std::int32_t x = 0;
    std::int32_t z = 0;
    bool operator==(const ScmGridCoord&) const = default;
};

struct ScmContactPatch {
    std::vector<ScmGridCoord> nodes;
    f32 area_m2 = 0.0f;
    f32 perimeter_m = 0.0f;
    f32 oob_m_inv = 0.0f;
};

/// AETHER-owned adaptation of Chrono SCM's per-node elastic/plastic contact update.
/// Geometry queries remain outside this pure core; contact-patch geometry is built here.
class ScmNodeSolver {
public:
    /// Inverse Chrono SCM Bekker law using perimeter/(2*area) patch correction.
    static f32 bekker_sinkage_for_pressure_m(const SoilMaterialProperties& material,
                                             f32 patch_oob_m_inv, f32 pressure_pa);
    /// Four-neighbour grouping followed by a 2D convex hull, matching Chrono SCM.
    /// Duplicate hit coordinates are ignored; output order is deterministic.
    static std::vector<ScmContactPatch> build_contact_patches(
        const std::vector<ScmGridCoord>& hit_nodes, f32 grid_spacing_m);

    static bool step(ScmNodeState& node, const SoilMaterialProperties& material,
                     const ScmContactInput& input, const Vec3& node_position_world,
                     ScmContactResult& result);
};

/// Sparse 16x16 tiled storage. Untouched regular-grid nodes consume no storage.
class ScmSoilGrid {
public:
    static constexpr std::int32_t kTileSide = 16;
    static constexpr std::size_t kNodesPerTile = 256;

    explicit ScmSoilGrid(f32 grid_spacing_m = 0.15f);
    bool is_valid() const { return grid_spacing_m_ > 0.0f; }
    f32 grid_spacing_m() const { return grid_spacing_m_; }

    ScmNodeState* find(std::int32_t grid_x, std::int32_t grid_z);
    const ScmNodeState* find(std::int32_t grid_x, std::int32_t grid_z) const;
    ScmNodeState* get_or_create(std::int32_t grid_x, std::int32_t grid_z,
                                f32 initial_surface_m,
                                SoilMaterialId material_id = SoilMaterialId::LooseGround,
                                const Vec3& initial_normal = Vec3{0.0f, 1.0f, 0.0f});
    std::size_t node_count() const { return node_count_; }
    std::size_t tile_count() const { return tiles_.size(); }
    void clear();

    /// Enumerate inclusive active-domain grid bounds without allocating node state.
    template <typename Callback>
    static void for_each_candidate(std::int32_t min_x, std::int32_t max_x,
                                   std::int32_t min_z, std::int32_t max_z,
                                   Callback&& callback) {
        if (min_x > max_x || min_z > max_z) return;
        for (std::int64_t z = min_z; z <= static_cast<std::int64_t>(max_z); ++z)
            for (std::int64_t x = min_x; x <= static_cast<std::int64_t>(max_x); ++x)
                callback(static_cast<std::int32_t>(x), static_cast<std::int32_t>(z));
    }

private:
    struct Tile {
        std::array<ScmNodeState, kNodesPerTile> nodes{};
        std::bitset<kNodesPerTile> occupied{};
    };
    static std::uint64_t tile_key(std::int32_t tile_x, std::int32_t tile_z);
    static std::size_t local_index(std::int32_t grid_x, std::int32_t grid_z,
                                   std::int32_t tile_x, std::int32_t tile_z);
    static std::int32_t floor_tile(std::int32_t coordinate);

    f32 grid_spacing_m_ = 0.15f;
    std::size_t node_count_ = 0;
    std::unordered_map<std::uint64_t, Tile> tiles_;
};

}  // namespace aether::game
