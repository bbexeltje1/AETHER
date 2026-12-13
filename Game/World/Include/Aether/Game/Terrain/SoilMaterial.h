#pragma once

#include <Aether/Core/Platform.h>

namespace aether::game {

enum class SoilMaterialId : u8 {
    LooseGround = 0,
    Sand = 1,
    Clay = 2,
    CompactedSoil = 3,
};

/// SI material parameters for the Bekker/Janosi-Hanamoto soil model.
/// Bekker units: kc [Pa*m^(1-n)], kphi [Pa/m^n], n [-].
/// Strength and stiffness values are in Pa and Pa/m respectively.
struct SoilMaterialProperties {
    SoilMaterialId id = SoilMaterialId::LooseGround;
    f32 bulk_density_kg_m3 = 1500.0f;
    f32 bekker_kc_pa_m_power_1_minus_n = 12000.0f;
    f32 bekker_kphi_pa_per_m_power_n = 900000.0f;
    f32 bekker_exponent_n = 1.0f;
    f32 cohesion_pa = 8000.0f;
    f32 internal_friction_angle_rad = 0.45f;
    f32 janosi_hanamoto_k_m = 0.025f;
    f32 elastic_stiffness_pa_per_m = 2.0e6f;
    f32 yield_pressure_pa = 65000.0f;
    f32 compaction_rate_per_second = 0.35f;
    f32 max_compaction = 0.85f;
    /// Fraction of cohesion lost at full saturation (0..1).
    f32 moisture_cohesion_reduction = 0.25f;
    /// Friction-angle reduction at full saturation, radians.
    f32 moisture_friction_reduction_rad = 0.08f;
};

/// Returns true only when every parameter is finite and physically usable.
bool is_valid_soil_material(const SoilMaterialProperties& material);

/// Stable, authored starter materials. These are independent of TerrainMaterial.
SoilMaterialProperties soil_material_preset(SoilMaterialId id);

}  // namespace aether::game
