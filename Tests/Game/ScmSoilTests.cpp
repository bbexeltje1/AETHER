#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Aether/Game/Terrain/ScmSoil.h>
#include <cmath>
#include <utility>
#include <vector>

using namespace aether;
using namespace aether::game;
using Catch::Approx;

TEST_CASE("SCM tiled storage allocates only touched nodes", "[game][soil][scm]") {
    ScmSoilGrid grid(0.15f);
    REQUIRE(grid.is_valid());
    REQUIRE(grid.node_count() == 0);
    REQUIRE(grid.tile_count() == 0);
    auto* a = grid.get_or_create(0, 0, 2.0f);
    REQUIRE(a != nullptr);
    REQUIRE(grid.node_count() == 1);
    REQUIRE(grid.tile_count() == 1);
    REQUIRE(grid.find(0, 0) == a);
    REQUIRE(grid.get_or_create(15, 15, 9.0f) != nullptr);
    REQUIRE(grid.node_count() == 2);
    REQUIRE(grid.tile_count() == 1);
    REQUIRE(grid.get_or_create(16, 0, 3.0f) != nullptr);
    REQUIRE(grid.node_count() == 3);
    REQUIRE(grid.tile_count() == 2);
    REQUIRE(grid.get_or_create(0, 0, 99.0f) == a);
    REQUIRE(a->initial_surface_m == Approx(2.0f));
    grid.clear();
    REQUIRE(grid.node_count() == 0);
    REQUIRE(grid.tile_count() == 0);
}

TEST_CASE("SCM tiled storage handles negative grid coordinates", "[game][soil][scm]") {
    ScmSoilGrid grid(0.1f);
    auto* a = grid.get_or_create(-1, -1, 1.25f);
    auto* b = grid.get_or_create(-16, -16, 2.5f);
    auto* c = grid.get_or_create(-17, -17, 3.75f);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    REQUIRE(c != nullptr);
    REQUIRE(grid.find(-1, -1) == a);
    REQUIRE(grid.find(-16, -16) == b);
    REQUIRE(grid.find(-17, -17) == c);
    REQUIRE(grid.tile_count() == 2);
    REQUIRE(grid.node_count() == 3);
}

TEST_CASE("SCM active-domain candidate enumeration is bounded and allocation-free",
          "[game][soil][scm]") {
    std::vector<std::pair<std::int32_t, std::int32_t>> coords;
    ScmSoilGrid::for_each_candidate(-1, 1, 2, 3,
        [&](std::int32_t x, std::int32_t z) { coords.emplace_back(x, z); });
    REQUIRE(coords.size() == 6);
    REQUIRE((coords.front() == std::pair<std::int32_t, std::int32_t>{-1, 2}));
    REQUIRE((coords.back() == std::pair<std::int32_t, std::int32_t>{1, 3}));
    std::size_t invalid_bounds_calls = 0;
    volatile std::int32_t invalid_min_x = 2;
    ScmSoilGrid::for_each_candidate(invalid_min_x, 1, 0, 1,
        [&](std::int32_t, std::int32_t) { ++invalid_bounds_calls; });
    REQUIRE(invalid_bounds_calls == 0);
}


TEST_CASE("SCM groups four-neighbour hits and computes convex-hull correction",
          "[game][soil][scm]") {
    const std::vector<ScmGridCoord> hits{
        {0, 0}, {1, 0}, {0, 1}, {1, 1}, {1, 1}};
    const auto patches = ScmNodeSolver::build_contact_patches(hits, 0.1f);
    REQUIRE(patches.size() == 1);
    REQUIRE(patches[0].nodes.size() == 4);
    REQUIRE(patches[0].area_m2 == Approx(0.01f).margin(1.0e-6f));
    REQUIRE(patches[0].perimeter_m == Approx(0.4f).margin(1.0e-6f));
    REQUIRE(patches[0].oob_m_inv == Approx(20.0f).margin(1.0e-4f));
}

TEST_CASE("SCM keeps diagonal-only hits in separate contact patches",
          "[game][soil][scm]") {
    const std::vector<ScmGridCoord> hits{{0, 0}, {1, 1}, {8, 8}, {8, 9}};
    const auto patches = ScmNodeSolver::build_contact_patches(hits, 0.2f);
    REQUIRE(patches.size() == 3);
    REQUIRE(patches[0].nodes.size() == 1);
    REQUIRE(patches[1].nodes.size() == 1);
    REQUIRE(patches[2].nodes.size() == 2);
    REQUIRE(patches[0].oob_m_inv == 0.0f);
}

TEST_CASE("SCM node solver follows elastic trial and Bekker plastic yield", "[game][soil][scm]") {
    auto material = soil_material_preset(SoilMaterialId::Sand);
    ScmNodeState node;
    node.yield_pressure_pa = 100.0f;
    ScmContactInput input;
    input.patch_oob_m_inv = 2.0f;
    input.node_area_m2 = 0.04f;
    input.hit_point_world = Vec3{0.0f, -0.08f, 0.0f};
    input.body_com_world = Vec3{0.0f, 1.0f, 0.0f};
    ScmContactResult result;
    REQUIRE(ScmNodeSolver::step(node, material, input, Vec3{1.0f, 0.0f, 0.0f}, result));
    REQUIRE(result.active);
    REQUIRE(result.penetration_m == Approx(0.08f));
    REQUIRE(node.yield_pressure_pa > 100.0f);
    REQUIRE(node.plastic_sinkage_m > 0.0f);
    REQUIRE(node.elastic_sinkage_m >= 0.0f);
    REQUIRE(result.normal_pressure_pa > 0.0f);
    REQUIRE(glm::length(result.force_world) > 0.0f);
    REQUIRE(glm::length(result.torque_about_com_world) > 0.0f);
}

TEST_CASE("SCM node solver retains shear history and resists tangential motion",
          "[game][soil][scm]") {
    auto material = soil_material_preset(SoilMaterialId::Clay);
    ScmNodeState node;
    node.yield_pressure_pa = 1.0e9f;
    ScmContactInput input;
    input.hit_point_world = Vec3{0.0f, -0.02f, 0.0f};
    input.contact_velocity_world = Vec3{2.0f, 0.0f, 0.0f};
    input.body_com_world = Vec3{0.0f, 1.0f, 0.0f};
    input.patch_oob_m_inv = 1.0f;
    ScmContactResult result;
    REQUIRE(ScmNodeSolver::step(node, material, input, Vec3{0.0f}, result));
    REQUIRE(result.active);
    REQUIRE(node.shear_displacement_m > 0.0f);
    REQUIRE(node.shear_stress_pa > 0.0f);
    REQUIRE(result.force_world.x < 0.0f);
    const f32 first_shear = node.shear_displacement_m;
    input.contact_velocity_world = Vec3{0.0f};
    REQUIRE(ScmNodeSolver::step(node, material, input, Vec3{0.0f}, result));
    REQUIRE(node.shear_displacement_m == Approx(first_shear));
}

TEST_CASE("SCM node solver rejects invalid input without mutating state", "[game][soil][scm]") {
    const auto material = soil_material_preset(SoilMaterialId::Sand);
    ScmNodeState node;
    node.yield_pressure_pa = 1000.0f;
    const ScmNodeState before = node;
    ScmContactInput input;
    input.fixed_step_seconds = 0.0f;
    ScmContactResult result;
    REQUIRE_FALSE(ScmNodeSolver::step(node, material, input, Vec3{0.0f}, result));
    REQUIRE(node.initial_surface_m == before.initial_surface_m);
    REQUIRE(node.yield_pressure_pa == before.yield_pressure_pa);
    REQUIRE(node.shear_displacement_m == before.shear_displacement_m);
}


TEST_CASE("SCM per-node response matches the pinned Chrono contact equations",
          "[game][soil][scm]") {
    auto material = soil_material_preset(SoilMaterialId::Sand);
    material.bekker_kc_pa_m_power_1_minus_n = 0.0f;
    material.bekker_kphi_pa_per_m_power_n = 100000.0f;
    material.bekker_exponent_n = 1.0f;
    material.cohesion_pa = 1000.0f;
    material.internal_friction_angle_rad = 0.5f;
    material.janosi_hanamoto_k_m = 0.1f;
    material.elastic_stiffness_pa_per_m = 100000.0f;
    material.yield_pressure_pa = 1.0f;

    ScmNodeState node;
    node.yield_pressure_pa = 1.0f;
    ScmContactInput input;
    input.fixed_step_seconds = 0.01f;
    input.patch_oob_m_inv = 2.0f;
    input.node_area_m2 = 0.02f;
    input.damping_pa_s_per_m = 1000.0f;
    input.hit_point_world = Vec3{0.0f, -0.2f, 0.0f};
    input.contact_velocity_world = Vec3{2.0f, -1.0f, 0.0f};
    input.body_com_world = Vec3{0.0f, 1.0f, 0.0f};

    ScmContactResult result;
    REQUIRE(ScmNodeSolver::step(node, material, input,
                                Vec3{1.0f, 0.0f, 0.0f}, result));
    REQUIRE(result.active);
    REQUIRE(result.penetration_m == Approx(0.2f));
    REQUIRE(node.yield_pressure_pa == Approx(20000.0f));
    REQUIRE(result.normal_pressure_pa == Approx(21000.0f));
    REQUIRE(result.shear_stress_pa == Approx(2260.854f).margin(0.02f));
    REQUIRE(result.force_world.x == Approx(-45.2171f).margin(0.02f));
    REQUIRE(result.force_world.y == Approx(420.0f));
    REQUIRE(result.torque_about_com_world.z == Approx(374.7829f).margin(0.03f));
}

TEST_CASE("SCM node solver applies unilateral contact and unloads", "[game][soil][scm]") {
    const auto material = soil_material_preset(SoilMaterialId::Sand);
    ScmNodeState node;
    node.yield_pressure_pa = 1.0e9f;
    node.normal_pressure_pa = 123.0f;
    node.shear_stress_pa = 456.0f;
    node.plastic_flow_m_per_s = 0.5f;
    node.plastic_sinkage_m = 0.01f;
    ScmContactInput input;
    input.hit_point_world = Vec3{0.0f, 0.02f, 0.0f};
    ScmContactResult result;
    REQUIRE(ScmNodeSolver::step(node, material, input, Vec3{0.0f}, result));
    REQUIRE_FALSE(result.active);
    REQUIRE(node.normal_pressure_pa == 0.0f);
    REQUIRE(node.shear_stress_pa == 0.0f);
    REQUIRE(node.plastic_flow_m_per_s == 0.0f);
    REQUIRE(node.plastic_sinkage_m == Approx(0.01f));
}
