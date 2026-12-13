#pragma once

#include <Aether/Game/Terrain/SoilMaterial.h>

namespace aether::game {

/// Persistent state for one SCM soil sample/contact cell. Heights and distances
/// are metres; pressures/stresses are Pa; compaction is normalized 0..1.
struct SoilState {
    SoilMaterialId material_id = SoilMaterialId::LooseGround;
    f32 initial_surface_m = 0.0f;
    f32 current_surface_m = 0.0f;
    f32 elastic_sinkage_m = 0.0f;
    f32 plastic_sinkage_m = 0.0f;
    f32 normal_pressure_pa = 0.0f;
    f32 yield_pressure_pa = 0.0f;
    f32 accumulated_shear_displacement_m = 0.0f;
    f32 shear_stress_pa = 0.0f;
    f32 compaction = 0.0f;
    bool yielded = false;
};

/// Inputs for one deterministic fixed-size SCM update.
/// penetration_m is the total penetration measured from the initial surface.
struct SoilStepInput {
    f32 fixed_step_seconds = 1.0f / 60.0f;
    f32 contact_width_m = 0.5f;
    f32 penetration_m = 0.0f;
    f32 shear_velocity_m_per_s = 0.0f;
    f32 compaction_effort = 0.0f;
    f32 moisture_fraction = 0.0f;
};

class SoilPhysics {
public:
    static SoilState make_state(SoilMaterialId material, f32 initial_surface_m = 0.0f);

    /// Bekker pressure-sinkage law: (kc / width + kphi) * sinkage^n.
    /// Returns zero for zero sinkage and NaN for invalid inputs/materials.
    static f32 bekker_pressure_pa(const SoilMaterialProperties& material,
                                  f32 contact_width_m, f32 sinkage_m);
    /// Inverse Bekker law: estimates sinkage from measured normal pressure.
    static f32 bekker_sinkage_for_pressure_m(const SoilMaterialProperties& material,
                                             f32 contact_width_m,
                                             f32 normal_pressure_pa);

    /// Mohr-Coulomb shear strength, with saturation-ready moisture weakening.
    static f32 mohr_coulomb_strength_pa(const SoilMaterialProperties& material,
                                        f32 normal_pressure_pa,
                                        f32 moisture_fraction = 0.0f);

    /// Janosi-Hanamoto shear stress for accumulated shear displacement.
    static f32 janosi_hanamoto_stress_pa(const SoilMaterialProperties& material,
                                         f32 normal_pressure_pa,
                                         f32 shear_displacement_m,
                                         f32 moisture_fraction = 0.0f);

    /// Advances one soil sample by exactly input.fixed_step_seconds.
    /// Invalid input returns false and leaves state unchanged.
    static bool step(SoilState& state, const SoilMaterialProperties& material,
                     const SoilStepInput& input);
};

}  // namespace aether::game
