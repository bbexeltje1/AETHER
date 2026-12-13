#include <Aether/Game/Terrain/SoilMaterial.h>

#include <cmath>

namespace aether::game {

bool is_valid_soil_material(const SoilMaterialProperties& m) {
    const bool known_id =
        m.id == SoilMaterialId::LooseGround || m.id == SoilMaterialId::Sand ||
        m.id == SoilMaterialId::Clay || m.id == SoilMaterialId::CompactedSoil;
    const bool finite =
        known_id &&
        std::isfinite(m.bulk_density_kg_m3) &&
        std::isfinite(m.bekker_kc_pa_m_power_1_minus_n) &&
        std::isfinite(m.bekker_kphi_pa_per_m_power_n) &&
        std::isfinite(m.bekker_exponent_n) &&
        std::isfinite(m.cohesion_pa) &&
        std::isfinite(m.internal_friction_angle_rad) &&
        std::isfinite(m.janosi_hanamoto_k_m) &&
        std::isfinite(m.elastic_stiffness_pa_per_m) &&
        std::isfinite(m.yield_pressure_pa) &&
        std::isfinite(m.compaction_rate_per_second) &&
        std::isfinite(m.max_compaction) &&
        std::isfinite(m.moisture_cohesion_reduction) &&
        std::isfinite(m.moisture_friction_reduction_rad);

    return finite &&
        m.bulk_density_kg_m3 > 0.0f &&
        m.bekker_kc_pa_m_power_1_minus_n >= 0.0f &&
        m.bekker_kphi_pa_per_m_power_n >= 0.0f &&
        (m.bekker_kc_pa_m_power_1_minus_n > 0.0f ||
         m.bekker_kphi_pa_per_m_power_n > 0.0f) &&
        m.bekker_exponent_n > 0.0f &&
        m.cohesion_pa >= 0.0f &&
        m.internal_friction_angle_rad >= 0.0f &&
        m.internal_friction_angle_rad < 1.57079632679f &&
        m.janosi_hanamoto_k_m > 0.0f &&
        m.elastic_stiffness_pa_per_m > 0.0f &&
        m.yield_pressure_pa > 0.0f &&
        m.compaction_rate_per_second >= 0.0f &&
        m.max_compaction >= 0.0f && m.max_compaction <= 1.0f &&
        m.moisture_cohesion_reduction >= 0.0f &&
        m.moisture_cohesion_reduction <= 1.0f &&
        m.moisture_friction_reduction_rad >= 0.0f &&
        m.moisture_friction_reduction_rad <= m.internal_friction_angle_rad;
}

SoilMaterialProperties soil_material_preset(SoilMaterialId id) {
    SoilMaterialProperties m;
    m.id = id;

    switch (id) {
    case SoilMaterialId::LooseGround:
        m.bulk_density_kg_m3 = 1450.0f;
        m.bekker_kc_pa_m_power_1_minus_n = 9000.0f;
        m.bekker_kphi_pa_per_m_power_n = 700000.0f;
        m.bekker_exponent_n = 1.05f;
        m.cohesion_pa = 5000.0f;
        m.internal_friction_angle_rad = 0.48f;
        m.janosi_hanamoto_k_m = 0.025f;
        m.elastic_stiffness_pa_per_m = 1.5e6f;
        m.yield_pressure_pa = 45000.0f;
        m.compaction_rate_per_second = 0.30f;
        m.max_compaction = 0.75f;
        break;
    case SoilMaterialId::Sand:
        m.bulk_density_kg_m3 = 1650.0f;
        m.bekker_kc_pa_m_power_1_minus_n = 5000.0f;
        m.bekker_kphi_pa_per_m_power_n = 1100000.0f;
        m.bekker_exponent_n = 1.10f;
        m.cohesion_pa = 1000.0f;
        m.internal_friction_angle_rad = 0.58f;
        m.janosi_hanamoto_k_m = 0.018f;
        m.elastic_stiffness_pa_per_m = 1.2e6f;
        m.yield_pressure_pa = 35000.0f;
        m.compaction_rate_per_second = 0.45f;
        m.max_compaction = 0.90f;
        m.moisture_cohesion_reduction = 0.10f;
        m.moisture_friction_reduction_rad = 0.12f;
        break;
    case SoilMaterialId::Clay:
        m.bulk_density_kg_m3 = 1750.0f;
        m.bekker_kc_pa_m_power_1_minus_n = 22000.0f;
        m.bekker_kphi_pa_per_m_power_n = 850000.0f;
        m.bekker_exponent_n = 0.90f;
        m.cohesion_pa = 28000.0f;
        m.internal_friction_angle_rad = 0.32f;
        m.janosi_hanamoto_k_m = 0.035f;
        m.elastic_stiffness_pa_per_m = 3.0e6f;
        m.yield_pressure_pa = 95000.0f;
        m.compaction_rate_per_second = 0.18f;
        m.max_compaction = 0.65f;
        m.moisture_cohesion_reduction = 0.70f;
        m.moisture_friction_reduction_rad = 0.10f;
        break;
    case SoilMaterialId::CompactedSoil:
        m.bulk_density_kg_m3 = 1950.0f;
        m.bekker_kc_pa_m_power_1_minus_n = 45000.0f;
        m.bekker_kphi_pa_per_m_power_n = 1800000.0f;
        m.bekker_exponent_n = 1.0f;
        m.cohesion_pa = 18000.0f;
        m.internal_friction_angle_rad = 0.52f;
        m.janosi_hanamoto_k_m = 0.012f;
        m.elastic_stiffness_pa_per_m = 5.0e6f;
        m.yield_pressure_pa = 180000.0f;
        m.compaction_rate_per_second = 0.05f;
        m.max_compaction = 0.35f;
        break;
    default:
        // An unknown identity is deliberately invalid rather than silently
        // substituting a different soil type.
        m.bulk_density_kg_m3 = 0.0f;
        break;
    }
    return m;
}

}  // namespace aether::game
