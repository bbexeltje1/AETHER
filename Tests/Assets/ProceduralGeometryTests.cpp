// AETHER Engine -- procedural generator tests.
//
// These are the quality gate for the asset pipeline: every generator must
// produce finite, in-budget geometry with a valid collision proxy, and must be
// deterministic for a given seed.
#include <Aether/Assets/ProceduralGeometry/Architecture.h>
#include <Aether/Assets/ProceduralGeometry/Environment.h>
#include <Aether/Assets/ProceduralGeometry/Machinery.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

using Catch::Approx;
using namespace aether;

namespace {

/// Verifies the invariants every generated asset must satisfy.
void require_valid_asset(const proc::GeneratedAsset& asset) {
    INFO("asset: " << asset.name);
    REQUIRE_FALSE(asset.mesh.is_empty());
    REQUIRE(asset.mesh.has_finite_data());
    REQUIRE(asset.mesh.bounds.is_valid());
    for (u32 index : asset.mesh.indices) {
        REQUIRE(index < asset.mesh.vertex_count());
    }
    REQUIRE(asset.mesh.indices.size() % 3 == 0);
    REQUIRE(asset.mesh.triangle_count() == asset.mesh.indices.size() / 3);

    u32 covered = 0;
    for (const SubMesh& submesh : asset.mesh.submeshes) {
        REQUIRE(submesh.index_count % 3 == 0);
        covered += submesh.index_count;
    }
    REQUIRE(covered == asset.mesh.indices.size());

    if (asset.triangle_budget == 0) return;
    INFO("triangles: " << asset.mesh.triangle_count() << " budget: " << asset.triangle_budget);
    REQUIRE(asset.mesh.triangle_count() <= asset.triangle_budget);

    // Collision must be defined and valid for every interactive asset.
    // (Static architecture uses a real collider too, but a few generators such as
    // craters and cables intentionally have none -- they are carved or simulated.)
    if (asset.mass_kg > 0.0f) {
        REQUIRE(asset.collision.is_defined());
        std::string why;
        REQUIRE(asset.collision.validate(&why));
        INFO("collision: " << why);
    }
}

MeshData mesh_of(const proc::GeneratedAsset& asset) { return asset.mesh; }

}  // namespace

TEST_CASE("Architecture generators produce valid assets", "[assets][procedural]") {
    require_valid_asset(proc::generate_wall());
    require_valid_asset(proc::generate_floor());
    require_valid_asset(proc::generate_door_frame());
    require_valid_asset(proc::generate_door_leaf());
    require_valid_asset(proc::generate_corridor());
    require_valid_asset(proc::generate_platform());
    require_valid_asset(proc::generate_stairs());
    require_valid_asset(proc::generate_window());
    require_valid_asset(proc::generate_modular_section());
    require_valid_asset(proc::generate_industrial_structure());
}

TEST_CASE("Beam generator spans the requested endpoints", "[assets][procedural]") {
    proc::BeamParams params;
    params.start = Vec3(0.0f, 0.0f, 0.0f);
    params.end = Vec3(6.0f, 0.0f, 0.0f);
    params.cross_section = 0.2f;
    const auto asset = proc::generate_beam(params);
    require_valid_asset(asset);
    REQUIRE(asset.mesh.bounds.bounds.size().x == Approx(6.0f).margin(0.3f));
    REQUIRE(asset.mesh.bounds.bounds.size().y == Approx(0.2f).margin(0.05f));
}

TEST_CASE("Beam generator rejects a degenerate segment", "[assets][procedural]") {
    proc::BeamParams params;
    params.start = Vec3(1.0f, 1.0f, 1.0f);
    params.end = Vec3(1.0f, 1.0f, 1.0f);
    const auto asset = proc::generate_beam(params);
    REQUIRE(asset.mesh.is_empty());
}

TEST_CASE("Wall dimensions match the requested size", "[assets][procedural]") {
    proc::WallParams params;
    params.width = 5.0f;
    params.height = 2.5f;
    params.thickness = 0.2f;
    const auto asset = proc::generate_wall(params);
    const Vec3 size = asset.mesh.bounds.bounds.size();
    REQUIRE(size.x == Approx(5.0f).margin(0.15f));
    REQUIRE(size.y == Approx(2.56f).margin(0.15f));  // includes the top cap rail
    REQUIRE(size.z == Approx(0.2f).margin(0.15f));
}

TEST_CASE("Wall window variant adds geometry inside the budget", "[assets][procedural]") {
    proc::WallParams params;
    const auto plain = proc::generate_wall(params);
    params.with_window = true;
    const auto with_window = proc::generate_wall(params);
    require_valid_asset(with_window);
    REQUIRE(with_window.mesh.triangle_count() > plain.mesh.triangle_count());
    REQUIRE(with_window.mesh.triangle_count() <= with_window.triangle_budget);
}

TEST_CASE("Stairs rise exactly to the requested height", "[assets][procedural]") {
    proc::StairsParams params;
    params.total_height = 2.4f;
    params.step_count = 12;
    params.step_depth = 0.3f;
    const auto asset = proc::generate_stairs(params);
    require_valid_asset(asset);
    REQUIRE(asset.mesh.bounds.bounds.max.y == Approx(2.4f).margin(0.05f));
    REQUIRE(asset.mesh.bounds.bounds.min.y == Approx(0.0f).margin(0.05f));
}

TEST_CASE("Machinery generators produce valid assets", "[assets][procedural]") {
    require_valid_asset(proc::generate_generator());
    require_valid_asset(proc::generate_battery());
    proc::BatteryParams installed;
    installed.portable = false;
    require_valid_asset(proc::generate_battery(installed));
    require_valid_asset(proc::generate_storage_unit());
    require_valid_asset(proc::generate_industrial_panel());
    require_valid_asset(proc::generate_pipe());
    require_valid_asset(proc::generate_machine_housing());
    require_valid_asset(proc::generate_robotic_arm_base());
    require_valid_asset(proc::generate_robotic_arm_link(0));
    require_valid_asset(proc::generate_robotic_arm_link(1));
    require_valid_asset(proc::generate_terminal());
    require_valid_asset(proc::generate_solar_panel());
}

TEST_CASE("Generator mass and collision reflect heavy machinery", "[assets][procedural]") {
    const auto asset = proc::generate_generator();
    REQUIRE(asset.mass_kg > 200.0f);
    REQUIRE(asset.collision.type == CollisionShapeType::Compound);
    std::string why;
    REQUIRE(asset.collision.validate(&why));
}

TEST_CASE("Portable power cell is light enough to carry", "[assets][procedural]") {
    const auto asset = proc::generate_battery();
    REQUIRE(asset.mass_kg <= 25.0f);
    REQUIRE(asset.mesh.bounds.bounds.size().y < 1.0f);
}

TEST_CASE("Environment generators produce valid assets", "[assets][procedural]") {
    require_valid_asset(proc::generate_rock());
    require_valid_asset(proc::generate_debris_field());
    require_valid_asset(proc::generate_crater());
    require_valid_asset(proc::generate_geological_formation());
    require_valid_asset(proc::generate_vegetation());
    require_valid_asset(proc::generate_modular_structure());
}

TEST_CASE("Gameplay prop generators produce valid assets", "[assets][procedural]") {
    require_valid_asset(proc::generate_container());
    require_valid_asset(proc::generate_crate());
    require_valid_asset(proc::generate_equipment_case());
    require_valid_asset(proc::generate_tool());
    require_valid_asset(proc::generate_furniture());
    require_valid_asset(proc::generate_portable_device());
    require_valid_asset(proc::generate_collectible());
}

TEST_CASE("Tool variants all generate geometry", "[assets][procedural]") {
    for (auto kind : {proc::ToolParams::Kind::Wrench, proc::ToolParams::Kind::Welder,
                      proc::ToolParams::Kind::SampleTank, proc::ToolParams::Kind::Probe}) {
        proc::ToolParams params;
        params.kind = kind;
        const auto asset = proc::generate_tool(params);
        require_valid_asset(asset);
    }
}

TEST_CASE("Furniture variants all generate geometry", "[assets][procedural]") {
    for (auto kind : {proc::FurnitureParams::Kind::Bench, proc::FurnitureParams::Kind::Table,
                      proc::FurnitureParams::Kind::Locker, proc::FurnitureParams::Kind::Chair,
                      proc::FurnitureParams::Kind::Rack}) {
        proc::FurnitureParams params;
        params.kind = kind;
        require_valid_asset(proc::generate_furniture(params));
    }
}

TEST_CASE("Collectible variants all generate geometry", "[assets][procedural]") {
    for (auto kind : {proc::CollectibleParams::Kind::DataCore,
                      proc::CollectibleParams::Kind::MineralShard,
                      proc::CollectibleParams::Kind::PowerFuse,
                      proc::CollectibleParams::Kind::Artefact}) {
        proc::CollectibleParams params;
        params.kind = kind;
        require_valid_asset(proc::generate_collectible(params));
    }
}

TEST_CASE("Rock generator is deterministic for a fixed seed", "[assets][procedural][determinism]") {
    proc::RockParams params;
    params.seed = 9876;
    const auto first = proc::generate_rock(params);
    const auto second = proc::generate_rock(params);
    REQUIRE(first.mesh.vertex_count() == second.mesh.vertex_count());
    REQUIRE(first.mesh.indices == second.mesh.indices);
    for (usize i = 0; i < first.mesh.vertices.size(); ++i) {
        REQUIRE(first.mesh.vertices[i].position == second.mesh.vertices[i].position);
    }
}

TEST_CASE("Rock seeds produce different silhouettes", "[assets][procedural]") {
    proc::RockParams a;
    a.seed = 1;
    proc::RockParams b;
    b.seed = 2;
    const auto rock_a = proc::generate_rock(a);
    const auto rock_b = proc::generate_rock(b);
    REQUIRE(rock_a.mesh.bounds.bounds.size() != rock_b.mesh.bounds.bounds.size());
}

TEST_CASE("Cable generator sags between endpoints", "[assets][procedural]") {
    proc::CableParams params;
    params.sag = 0.5f;
    const Vec3 start(-2.0f, 1.0f, 0.0f);
    const Vec3 end(2.0f, 1.0f, 0.0f);
    const auto asset = proc::generate_cable(start, end, params);
    REQUIRE_FALSE(asset.mesh.is_empty());
    // The lowest point must be below both endpoints by roughly the sag.
    REQUIRE(asset.mesh.bounds.bounds.min.y < 1.0f - params.sag * 0.9f);
    REQUIRE(asset.mesh.bounds.bounds.min.y > 1.0f - params.sag * 1.1f);
    REQUIRE(asset.mesh.bounds.bounds.max.x == Approx(2.0f).margin(0.1f));
}

TEST_CASE("Cable rejects coincident endpoints", "[assets][procedural]") {
    const auto asset = proc::generate_cable(Vec3(1.0f), Vec3(1.0f));
    REQUIRE(asset.mesh.is_empty());
}

TEST_CASE("Terrain patch has matching vertex grid and flat-topped triangles", "[assets][terrain]") {
    proc::TerrainPatchParams params;
    params.resolution = 8;
    params.size = 16.0f;
    const auto asset = proc::generate_terrain_patch(params);
    const u32 expected_vertices = (params.resolution + 1) * (params.resolution + 1);
    REQUIRE(asset.mesh.vertex_count() == expected_vertices);
    REQUIRE(asset.mesh.triangle_count() == params.resolution * params.resolution * 2);
    const Vec3 size = asset.mesh.bounds.bounds.size();
    REQUIRE(size.x == Approx(params.size).margin(1e-3));
    REQUIRE(size.z == Approx(params.size).margin(1e-3));
    REQUIRE(size.y > 0.0f);
}

TEST_CASE("Terrain patch is deterministic", "[assets][terrain][determinism]") {
    proc::TerrainPatchParams params;
    params.seed = 424242;
    const auto a = proc::generate_terrain_patch(params);
    const auto b = proc::generate_terrain_patch(params);
    REQUIRE(a.mesh.indices == b.mesh.indices);
    for (usize i = 0; i < a.mesh.vertices.size(); ++i) {
        REQUIRE(a.mesh.vertices[i].position == b.mesh.vertices[i].position);
    }
}

TEST_CASE("Terrain patch slope shading varies with height", "[assets][terrain]") {
    proc::TerrainPatchParams params;
    params.resolution = 12;
    const auto asset = proc::generate_terrain_patch(params);
    std::set<u32> colours;
    for (const Vertex& vertex : asset.mesh.vertices) colours.insert(vertex.color);
    // Sand / transition / rock bands must all appear on a noisy patch.
    REQUIRE(colours.size() >= 3);
}

TEST_CASE("Modular section composes from wall and floor generators", "[assets][procedural]") {
    proc::ModularSectionParams params;
    params.width = 4.0f;
    params.depth = 4.0f;
    params.height = 3.0f;
    const auto asset = proc::generate_modular_section(params);
    require_valid_asset(asset);
    const Vec3 size = asset.mesh.bounds.bounds.size();
    REQUIRE(size.x == Approx(4.2f).margin(0.3f));
    REQUIRE(size.z == Approx(4.2f).margin(0.3f));
    REQUIRE(size.y == Approx(3.12f).margin(0.2f));
}

TEST_CASE("Modular section with window walls stays inside budget", "[assets][procedural]") {
    proc::ModularSectionParams params;
    params.with_ceiling = false;
    params.open_front = false;
    const auto asset = proc::generate_modular_section(params);
    require_valid_asset(asset);
}

TEST_CASE("Generated asset statistics are serializable", "[assets][procedural]") {
    const auto asset = proc::generate_crate();
    const std::string json = asset.mesh.stats_json();
    REQUIRE(json.find("\"vertices\"") != std::string::npos);
    REQUIRE(json.find("\"triangles\"") != std::string::npos);
    REQUIRE(json.find("\"gpu_bytes\"") != std::string::npos);
}
