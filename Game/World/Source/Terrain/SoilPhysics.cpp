#include <Aether/Game/Terrain/SoilPhysics.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace aether::game {
namespace {

constexpr f32 kPiOverTwo = 1.57079632679f;

bool finite_input(const SoilStepInput& in) {
    return std::isfinite(in.fixed_step_seconds) &&
           std::isfinite(in.contact_width_m) &&
           std::isfinite(in.penetration_m) &&
           std::isfinite(in.shear_velocity_m_per_s) &&
           std::isfinite(in.compaction_effort) &&
           std::isfinite(in.moisture_fraction);
}

f32 invalid_value() {
    return std::numeric_limits<f32>::quiet_NaN();
}

}  // namespace

SoilState SoilPhysics::make_state(SoilMaterialId material, f32 initial_surface_m) {
    SoilState state;
    state.material_id = material;
    state.initial_surface_m = initial_surface_m;
    state.current_surface_m = initial_surface_m;
    const SoilMaterialProperties properties = soil_material_preset(material);
    state.yield_pressure_pa = properties.yield_pressure_pa;
    return state;
}

f32 SoilPhysics::bekker_pressure_pa(const SoilMaterialProperties& m,
                                    f32 width, f32 sinkage) {
    if (!is_valid_soil_material(m) || !std::isfinite(width) ||
        !std::isfinite(sinkage) || width <= 0.0f || sinkage < 0.0f) {
        return invalid_value();
    }
    if (sinkage == 0.0f) return 0.0f;

    const f32 coefficient =
        m.bekker_kc_pa_m_power_1_minus_n / width +
        m.bekker_kphi_pa_per_m_power_n;
    const f32 pressure = coefficient * std::pow(sinkage, m.bekker_exponent_n);
    return std::isfinite(pressure) ? pressure : invalid_value();
}

f32 SoilPhysics::bekker_sinkage_for_pressure_m(const SoilMaterialProperties& m,
                                               f32 width, f32 pressure) {
    if (!is_valid_soil_material(m) || !std::isfinite(width) ||
        !std::isfinite(pressure) || width <= 0.0f || pressure < 0.0f) {
        return invalid_value();
    }
    if (pressure == 0.0f) return 0.0f;
    const f32 coefficient =
        m.bekker_kc_pa_m_power_1_minus_n / width +
        m.bekker_kphi_pa_per_m_power_n;
    const f32 sinkage = std::pow(pressure / coefficient,
                                 1.0f / m.bekker_exponent_n);
    return std::isfinite(sinkage) ? sinkage : invalid_value();
}

f32 SoilPhysics::mohr_coulomb_strength_pa(const SoilMaterialProperties& m,
                                          f32 normal_pressure,
                                          f32 moisture) {
    if (!is_valid_soil_material(m) || !std::isfinite(normal_pressure) ||
        !std::isfinite(moisture) || normal_pressure < 0.0f ||
        moisture < 0.0f || moisture > 1.0f) {
        return invalid_value();
    }
    const f32 cohesion = m.cohesion_pa *
        (1.0f - m.moisture_cohesion_reduction * moisture);
    const f32 friction_angle = std::clamp(
        m.internal_friction_angle_rad -
            m.moisture_friction_reduction_rad * moisture,
        0.0f, kPiOverTwo - 1.0e-5f);
    const f32 strength = cohesion + normal_pressure * std::tan(friction_angle);
    return std::isfinite(strength) ? strength : invalid_value();
}

f32 SoilPhysics::janosi_hanamoto_stress_pa(const SoilMaterialProperties& m,
                                           f32 normal_pressure,
                                           f32 displacement,
                                           f32 moisture) {
    if (!std::isfinite(displacement) || displacement < 0.0f) return invalid_value();
    const f32 cap = mohr_coulomb_strength_pa(m, normal_pressure, moisture);
    if (!std::isfinite(cap)) return invalid_value();
    const f32 stress = cap * (1.0f - std::exp(-displacement / m.janosi_hanamoto_k_m));
    return std::clamp(stress, 0.0f, cap);
}

bool SoilPhysics::step(SoilState& state, const SoilMaterialProperties& m,
                       const SoilStepInput& in) {
    if (!is_valid_soil_material(m) || !finite_input(in) ||
        state.material_id != m.id ||
        !std::isfinite(state.initial_surface_m) ||
        !std::isfinite(state.current_surface_m) ||
        !std::isfinite(state.elastic_sinkage_m) ||
        !std::isfinite(state.plastic_sinkage_m) ||
        !std::isfinite(state.normal_pressure_pa) ||
        !std::isfinite(state.yield_pressure_pa) ||
        !std::isfinite(state.accumulated_shear_displacement_m) ||
        !std::isfinite(state.shear_stress_pa) ||
        !std::isfinite(state.compaction) ||
        state.normal_pressure_pa < 0.0f || state.yield_pressure_pa < 0.0f ||
        state.accumulated_shear_displacement_m < 0.0f || state.shear_stress_pa < 0.0f ||
        in.fixed_step_seconds <= 0.0f || in.contact_width_m <= 0.0f ||
        in.penetration_m < 0.0f || in.shear_velocity_m_per_s < 0.0f ||
        in.compaction_effort < 0.0f || in.compaction_effort > 1.0f ||
        in.moisture_fraction < 0.0f || in.moisture_fraction > 1.0f ||
        state.elastic_sinkage_m < 0.0f || state.plastic_sinkage_m < 0.0f ||
        state.compaction < 0.0f || state.compaction > 1.0f) {
        return false;
    }

    // Copy-then-commit keeps the state unchanged if an extreme finite input
    // overflows an intermediate calculation.
    SoilState next = state;
    const f32 dt = in.fixed_step_seconds;
    const f32 compaction_delta = in.compaction_effort *
        m.compaction_rate_per_second * dt * (1.0f - next.compaction);
    if (!std::isfinite(compaction_delta)) return false;
    const f32 updated_compaction = next.compaction + compaction_delta;
    if (!std::isfinite(updated_compaction)) return false;
    next.compaction = std::clamp(updated_compaction, 0.0f, m.max_compaction);

    const f32 yield_pressure =
        m.yield_pressure_pa * (1.0f + 2.0f * next.compaction);
    const f32 elastic_limit = yield_pressure / m.elastic_stiffness_pa_per_m;
    if (!std::isfinite(yield_pressure) || !std::isfinite(elastic_limit)) return false;
    const f32 target_plastic =
        std::max(0.0f, in.penetration_m - elastic_limit);
    if (!std::isfinite(target_plastic)) return false;

    // Plastic deformation is irreversible; unloading only releases the
    // recoverable elastic component.
    next.plastic_sinkage_m = std::max(
        next.plastic_sinkage_m, std::min(in.penetration_m, target_plastic));
    next.elastic_sinkage_m =
        std::max(0.0f, in.penetration_m - next.plastic_sinkage_m);
    next.current_surface_m =
        next.initial_surface_m - next.plastic_sinkage_m;

    const f32 pressure = bekker_pressure_pa(m, in.contact_width_m,
                                             in.penetration_m);
    if (!std::isfinite(pressure) || !std::isfinite(next.current_surface_m)) {
        return false;
    }
    next.normal_pressure_pa = pressure;
    next.yield_pressure_pa = yield_pressure;
    next.yielded = pressure > yield_pressure;

    const f32 shear_increment = in.shear_velocity_m_per_s * dt;
    if (!std::isfinite(shear_increment) ||
        !std::isfinite(next.accumulated_shear_displacement_m + shear_increment)) {
        return false;
    }
    next.accumulated_shear_displacement_m += shear_increment;
    next.shear_stress_pa = janosi_hanamoto_stress_pa(
        m, pressure, next.accumulated_shear_displacement_m,
        in.moisture_fraction);
    if (!std::isfinite(next.shear_stress_pa)) return false;

    state = next;
    return true;
}

}  // namespace aether::game
