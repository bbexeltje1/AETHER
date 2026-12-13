#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Game/Terrain/SoilPhysics.h>

#include <array>
#include <cmath>
#include <limits>

using namespace aether;
using namespace aether::game;
using Catch::Approx;

TEST_CASE("Soil material presets and parameter validation", "[game][soil]") {
    constexpr std::array<SoilMaterialId, 4> ids{
        SoilMaterialId::LooseGround, SoilMaterialId::Sand,
        SoilMaterialId::Clay, SoilMaterialId::CompactedSoil};
    for (const SoilMaterialId id : ids) {
        REQUIRE(is_valid_soil_material(soil_material_preset(id)));
    }

    auto invalid = soil_material_preset(SoilMaterialId::Sand);
    invalid.janosi_hanamoto_k_m = 0.0f;
    REQUIRE_FALSE(is_valid_soil_material(invalid));
    invalid = soil_material_preset(SoilMaterialId::Sand);
    invalid.internal_friction_angle_rad =
        std::numeric_limits<f32>::quiet_NaN();
    REQUIRE_FALSE(is_valid_soil_material(invalid));
}

TEST_CASE("Bekker pressure increases with sinkage", "[game][soil]") {
    const auto sand = soil_material_preset(SoilMaterialId::Sand);
    const f32 shallow = SoilPhysics::bekker_pressure_pa(sand, 0.4f, 0.02f);
    const f32 deep = SoilPhysics::bekker_pressure_pa(sand, 0.4f, 0.08f);
    REQUIRE(shallow > 0.0f);
    REQUIRE(deep > shallow);
}

TEST_CASE("Bekker pressure and inverse sinkage are consistent", "[game][soil]") {
    const auto sand = soil_material_preset(SoilMaterialId::Sand);
    const f32 expected_sinkage = 0.045f;
    const f32 pressure = SoilPhysics::bekker_pressure_pa(
        sand, 0.42f, expected_sinkage);
    const f32 recovered = SoilPhysics::bekker_sinkage_for_pressure_m(
        sand, 0.42f, pressure);
    REQUIRE(recovered == Approx(expected_sinkage).margin(1e-5f));
}

TEST_CASE("Bekker pressure responds to contact width", "[game][soil]") {
    const auto loose = soil_material_preset(SoilMaterialId::LooseGround);
    const f32 narrow = SoilPhysics::bekker_pressure_pa(loose, 0.2f, 0.05f);
    const f32 wide = SoilPhysics::bekker_pressure_pa(loose, 0.8f, 0.05f);
    REQUIRE(narrow > wide);
}

TEST_CASE("Elastic sinkage recovers when the contact unloads", "[game][soil]") {
    const auto sand = soil_material_preset(SoilMaterialId::Sand);
    auto state = SoilPhysics::make_state(sand.id, 12.0f);
    SoilStepInput input;
    input.contact_width_m = 0.5f;
    input.penetration_m = 0.01f;
    REQUIRE(SoilPhysics::step(state, sand, input));
    REQUIRE(state.elastic_sinkage_m == Approx(0.01f).margin(1e-5f));
    REQUIRE(state.current_surface_m == Approx(12.0f).margin(1e-6f));

    input.penetration_m = 0.0f;
    REQUIRE(SoilPhysics::step(state, sand, input));
    REQUIRE(state.elastic_sinkage_m == Approx(0.0f).margin(1e-6f));
    REQUIRE(state.current_surface_m == Approx(12.0f).margin(1e-6f));
}

TEST_CASE("Yielding leaves permanent plastic sinkage", "[game][soil]") {
    auto soft = soil_material_preset(SoilMaterialId::LooseGround);
    soft.yield_pressure_pa = 1000.0f;
    auto state = SoilPhysics::make_state(soft.id, 3.0f);
    SoilStepInput input;
    input.penetration_m = 0.12f;
    input.contact_width_m = 0.35f;
    REQUIRE(SoilPhysics::step(state, soft, input));
    REQUIRE(state.yielded);
    REQUIRE(state.plastic_sinkage_m > 0.0f);
    const f32 permanent = state.plastic_sinkage_m;

    input.penetration_m = 0.0f;
    REQUIRE(SoilPhysics::step(state, soft, input));
    REQUIRE(state.plastic_sinkage_m == Approx(permanent).margin(1e-6f));
    REQUIRE(state.current_surface_m == Approx(3.0f - permanent).margin(1e-5f));
}

TEST_CASE("Janosi-Hanamoto shear grows with displacement", "[game][soil]") {
    const auto clay = soil_material_preset(SoilMaterialId::Clay);
    const f32 small = SoilPhysics::janosi_hanamoto_stress_pa(clay, 50000.0f, 0.005f);
    const f32 large = SoilPhysics::janosi_hanamoto_stress_pa(clay, 50000.0f, 0.04f);
    REQUIRE(small > 0.0f);
    REQUIRE(large > small);
}

TEST_CASE("Janosi-Hanamoto shear approaches but never exceeds Mohr-Coulomb cap",
          "[game][soil]") {
    const auto clay = soil_material_preset(SoilMaterialId::Clay);
    const f32 cap = SoilPhysics::mohr_coulomb_strength_pa(clay, 80000.0f);
    const f32 near_cap = SoilPhysics::janosi_hanamoto_stress_pa(clay, 80000.0f, 0.5f);
    REQUIRE(near_cap < cap);
    REQUIRE(near_cap == Approx(cap).margin(0.05f));
    REQUIRE(near_cap <= cap);
}

TEST_CASE("Compaction evolves predictably and remains bounded", "[game][soil]") {
    const auto sand = soil_material_preset(SoilMaterialId::Sand);
    auto first = SoilPhysics::make_state(sand.id);
    auto second = SoilPhysics::make_state(sand.id);
    SoilStepInput input;
    input.compaction_effort = 0.8f;
    for (int i = 0; i < 120; ++i) {
        REQUIRE(SoilPhysics::step(first, sand, input));
        REQUIRE(SoilPhysics::step(second, sand, input));
    }
    REQUIRE(first.compaction > 0.0f);
    REQUIRE(first.compaction <= sand.max_compaction);
    REQUIRE(first.compaction == Approx(second.compaction).margin(1e-7f));
    REQUIRE(first.yield_pressure_pa > sand.yield_pressure_pa);
}

TEST_CASE("Invalid and non-finite soil inputs are rejected safely", "[game][soil]") {
    const auto sand = soil_material_preset(SoilMaterialId::Sand);
    auto state = SoilPhysics::make_state(sand.id);
    const SoilState before = state;
    SoilStepInput input;
    input.penetration_m = std::numeric_limits<f32>::infinity();
    REQUIRE_FALSE(SoilPhysics::step(state, sand, input));
    REQUIRE(state.plastic_sinkage_m == before.plastic_sinkage_m);
    REQUIRE(std::isnan(SoilPhysics::bekker_pressure_pa(sand, 0.0f, 0.1f)));
    REQUIRE(std::isnan(SoilPhysics::mohr_coulomb_strength_pa(sand, -1.0f)));
}

TEST_CASE("Identical fixed-step sequences are deterministic", "[game][soil]") {
    const auto clay = soil_material_preset(SoilMaterialId::Clay);
    auto first = SoilPhysics::make_state(clay.id, -2.0f);
    auto second = SoilPhysics::make_state(clay.id, -2.0f);
    SoilStepInput input;
    input.contact_width_m = 0.42f;
    input.compaction_effort = 0.35f;
    input.moisture_fraction = 0.4f;

    for (int i = 0; i < 300; ++i) {
        input.penetration_m = 0.015f + 0.0001f * static_cast<f32>(i % 20);
        input.shear_velocity_m_per_s = 0.2f + 0.01f * static_cast<f32>(i % 7);
        REQUIRE(SoilPhysics::step(first, clay, input));
        REQUIRE(SoilPhysics::step(second, clay, input));
    }

    REQUIRE(first.current_surface_m == second.current_surface_m);
    REQUIRE(first.elastic_sinkage_m == second.elastic_sinkage_m);
    REQUIRE(first.plastic_sinkage_m == second.plastic_sinkage_m);
    REQUIRE(first.normal_pressure_pa == second.normal_pressure_pa);
    REQUIRE(first.shear_stress_pa == second.shear_stress_pa);
    REQUIRE(first.accumulated_shear_displacement_m ==
            second.accumulated_shear_displacement_m);
    REQUIRE(first.compaction == second.compaction);
}
