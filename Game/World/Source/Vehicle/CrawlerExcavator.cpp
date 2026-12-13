#include <Aether/Game/Vehicle/CrawlerExcavator.h>

#include <Aether/Game/Vehicle/TerrainVehicleGrip.h>

#include <algorithm>
#include <cmath>

namespace aether::game {
namespace {

constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kReliefPressurePa = 35.0e6f;
constexpr f32 kSwingReliefPressurePa = 27.5e6f;
constexpr f32 kPumpFlowM3s = 429.0f / 60000.0f;
constexpr f32 kPumpPowerW = 109000.0f;
constexpr f32 kLooseSoilDensity = 1510.0f;

f32 safe_command(f32 value) {
    return std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
}

SoilMaterialId soil_material_id(TerrainMaterial material) {
    switch (material) {
    case TerrainMaterial::Sand: return SoilMaterialId::Sand;
    case TerrainMaterial::Compacted: return SoilMaterialId::CompactedSoil;
    case TerrainMaterial::Rock: return SoilMaterialId::CompactedSoil;
    case TerrainMaterial::LooseGround:
    case TerrainMaterial::WetGround:
    case TerrainMaterial::Water:
    default: return SoilMaterialId::LooseGround;
    }
}

Transform body_transform(const Vec3& position, const Quat& rotation) {
    Transform transform;
    transform.position = position;
    transform.rotation = glm::normalize(rotation);
    return transform;
}

BodyDefinition make_dynamic_box(const char* name, const Vec3& position,
                                const Quat& rotation, const Vec3& half_extents,
                                f32 mass, f32 friction = 0.72f) {
    BodyDefinition definition;
    definition.debug_name = name;
    definition.motion = BodyMotion::Dynamic;
    definition.layer = CollisionLayer::Dynamic;
    definition.transform = body_transform(position, rotation);
    definition.shape = CollisionShapeDescription::make_box(half_extents);
    definition.mass_override_kg = mass;
    definition.material.friction = friction;
    definition.material.restitution = 0.0f;
    definition.material.linear_damping = 0.015f;
    definition.material.angular_damping = 0.04f;
    definition.allow_sleep = false;
    definition.use_ccd = true;
    return definition;
}

} // namespace

TrackedVehicleDefinition make_crawler_excavator_definition(BodyId chassis) {
    TrackedVehicleDefinition definition;
    definition.chassis = chassis;
    definition.engine_max_torque_nm = 2400.0f;
    definition.engine_min_rpm = 700.0f;
    definition.engine_max_rpm = 2200.0f;
    definition.forward_gear_ratio = 4.0f;
    definition.reverse_gear_ratio = -4.0f;
    definition.track_inertia = 135.0f;
    definition.track_angular_damping = 0.42f;
    definition.max_brake_torque_nm = 30000.0f;
    definition.differential_ratio = 6.2f;
    definition.max_pitch_roll_angle_radians = 0.92f;

    // Five support rollers per track distribute the load over the track belt.
    // The Jolt controller solves one belt per side; the rollers are support
    // contacts rather than dozens of independently constrained shoes.
    constexpr std::array<f32, 5> kLongitudinal = {-1.48f, -0.74f, 0.0f, 0.74f, 1.48f};
    for (u32 side = 0; side < 2; ++side) {
        for (usize station = 0; station < kLongitudinal.size(); ++station) {
            TrackedWheelConfig wheel;
            const f32 x = side == 0 ? -CrawlerExcavatorSpec::kTrackHalfGauge
                                    : CrawlerExcavatorSpec::kTrackHalfGauge;
            wheel.attachment = Vec3(x, -0.08f, kLongitudinal[station]);
            wheel.radius = CrawlerExcavatorSpec::kTrackRollerRadius;
            wheel.width = CrawlerExcavatorSpec::kTrackRollerWidth;
            wheel.suspension_min_length = 0.06f;
            wheel.suspension_max_length = 0.34f;
            wheel.suspension_frequency_hz = 1.15f;
            wheel.suspension_damping = 0.88f;
            wheel.longitudinal_friction = 2.6f;
            wheel.lateral_friction = 1.55f;
            const u32 index = static_cast<u32>(definition.wheels.size());
            definition.wheels.push_back(wheel);
            if (side == 0) definition.left_track_wheels.push_back(index);
            else definition.right_track_wheels.push_back(index);
            if (station == 4) {
                if (side == 0) definition.left_driven_wheel = index;
                else definition.right_driven_wheel = index;
            }
        }
    }
    return definition;
}

CrawlerExcavator::CrawlerExcavator(PhysicsWorld& physics, Terrain& terrain,
                                   TerrainPhysicsSync& terrain_sync,
                                   const Vec3& chassis_position)
    : physics_(physics), terrain_(terrain), terrain_sync_(terrain_sync),
      payload_(std::make_unique<DigScoopDumpLoop>(
          terrain, CrawlerExcavatorSpec::kBucketCapacityM3)) {
    create_assembly(chassis_position);
}

CrawlerExcavator::~CrawlerExcavator() {
    // Remove the step listener before the chassis is destroyed. Jolt removes
    // child constraints automatically as each connected body is deleted.
    tracked_.reset();
    for (BodyId* id : {&bucket_, &stick_, &boom_, &upper_, &chassis_}) {
        if (*id != kInvalidBodyId && physics_.is_valid(*id)) physics_.destroy_body(*id);
        *id = kInvalidBodyId;
    }
}

bool CrawlerExcavator::create_assembly(const Vec3& chassis_position) {
    BodyDefinition chassis;
    chassis.debug_name = "crawler_excavator_undercarriage";
    chassis.motion = BodyMotion::Dynamic;
    chassis.layer = CollisionLayer::Vehicle;
    chassis.transform.position = chassis_position;
    chassis.shape = CollisionShapeDescription::make_box(
        CrawlerExcavatorSpec::kChassisHalfExtents);
    chassis.mass_override_kg = CrawlerExcavatorSpec::kMassKg;
    chassis.material.friction = 0.82f;
    chassis.material.linear_damping = 0.025f;
    chassis.material.angular_damping = 0.08f;
    chassis.allow_sleep = false;
    chassis_ = physics_.create_body(chassis);
    if (chassis_ == kInvalidBodyId) return false;

    tracked_ = std::make_unique<TrackedVehicle>(
        physics_, make_crawler_excavator_definition(chassis_));
    if (!tracked_->valid()) return false;
    tracked_->set_surface_grip_provider(
        [this](const Vec3& position, u32 side) {
            SurfaceGrip grip = terrain_surface_grip(terrain_, position);
            const f32 scale = side < soil_grip_scale_.size()
                ? soil_grip_scale_[side] : 1.0f;
            grip.longitudinal *= scale;
            grip.lateral *= scale;
            return grip;
        });

    // The upper house sits on the chassis top plane. Its lower face meets the
    // undercarriage at the slew bearing without interpenetrating its collision
    // box; the vertical hinge rotates only this upper assembly.
    const Transform base = physics_.get_transform(chassis_);
    const Vec3 upper_position = base.position +
        Vec3(0.0f, CrawlerExcavatorSpec::kChassisHalfExtents.y +
                       CrawlerExcavatorSpec::kUpperHalfExtents.y,
             -0.05f);
    BodyDefinition upper = make_dynamic_box(
        "crawler_excavator_upper_house", upper_position, base.rotation,
        CrawlerExcavatorSpec::kUpperHalfExtents,
        CrawlerExcavatorSpec::kUpperMassKg);
    upper.layer = CollisionLayer::ArticulatedPart;
    upper_ = physics_.create_body(upper);
    if (upper_ == kInvalidBodyId) return false;

    const Vec3 slew_anchor = base.position +
        Vec3(0.0f, CrawlerExcavatorSpec::kChassisHalfExtents.y, -0.05f);
    swing_joint_ = physics_.create_hinged_tool(
        upper_, slew_anchor, Vec3(0.0f, 1.0f, 0.0f),
        -kPi, kPi, CrawlerExcavatorSpec::kSwingTorqueNm, chassis_);
    if (swing_joint_ == kInvalidConstraintId) return false;

    // The boom's rear edge starts just outside the upper house front face.
    // Every arm link is a separate dynamic body and is joined at its real pin.
    const Transform upper_pose = physics_.get_transform(upper_);
    const Vec3 boom_pin = upper_pose.position +
        upper_pose.rotation * Vec3(0.0f, 0.18f, CrawlerExcavatorSpec::kUpperHalfExtents.z + 0.035f);
    const Quat boom_rotation = glm::normalize(
        upper_pose.rotation * glm::angleAxis(glm::radians(-18.0f), Vec3(1.0f, 0.0f, 0.0f)));
    const Vec3 boom_center = boom_pin + boom_rotation *
        Vec3(0.0f, 0.0f, CrawlerExcavatorSpec::kBoomHalfLength);
    BodyDefinition boom = make_dynamic_box(
        "crawler_excavator_boom", boom_center, boom_rotation,
        Vec3(CrawlerExcavatorSpec::kBoomHalfThickness,
             CrawlerExcavatorSpec::kBoomHalfThickness,
             CrawlerExcavatorSpec::kBoomHalfLength),
        CrawlerExcavatorSpec::kBoomMassKg);
    boom.layer = CollisionLayer::ArticulatedPart;
    boom_ = physics_.create_body(boom);
    if (boom_ == kInvalidBodyId) return false;
    const Vec3 boom_axis = upper_pose.rotation * Vec3(-1.0f, 0.0f, 0.0f);
    const Vec3 stick_axis = upper_pose.rotation * Vec3(1.0f, 0.0f, 0.0f);
    boom_joint_ = physics_.create_hinged_tool(
        boom_, boom_pin, boom_axis, -1.05f, 0.75f,
        CrawlerExcavatorSpec::kBoomTorqueNm, upper_);
    if (boom_joint_ == kInvalidConstraintId) return false;

    const Vec3 stick_pin = boom_pin + boom_rotation *
        Vec3(0.0f, 0.0f, 2.0f * CrawlerExcavatorSpec::kBoomHalfLength);
    const Quat stick_rotation = glm::normalize(
        boom_rotation * glm::angleAxis(glm::radians(70.0f), Vec3(1.0f, 0.0f, 0.0f)));
    const Vec3 stick_center = stick_pin + stick_rotation *
        Vec3(0.0f, 0.0f, CrawlerExcavatorSpec::kStickHalfLength);
    BodyDefinition stick = make_dynamic_box(
        "crawler_excavator_stick", stick_center, stick_rotation,
        Vec3(CrawlerExcavatorSpec::kStickHalfThickness,
             CrawlerExcavatorSpec::kStickHalfThickness,
             CrawlerExcavatorSpec::kStickHalfLength),
        CrawlerExcavatorSpec::kStickMassKg);
    stick.layer = CollisionLayer::ArticulatedPart;
    stick_ = physics_.create_body(stick);
    if (stick_ == kInvalidBodyId) return false;
    stick_joint_ = physics_.create_hinged_tool(
        stick_, stick_pin, stick_axis, -1.25f, 1.20f,
        CrawlerExcavatorSpec::kStickTorqueNm, boom_);
    if (stick_joint_ == kInvalidConstraintId) return false;

    const Vec3 bucket_pin = stick_pin + stick_rotation *
        Vec3(0.0f, 0.0f, 2.0f * CrawlerExcavatorSpec::kStickHalfLength);
    const Quat bucket_rotation = glm::normalize(
        stick_rotation * glm::angleAxis(glm::radians(-12.0f), Vec3(1.0f, 0.0f, 0.0f)));
    const Vec3 bucket_center = bucket_pin + bucket_rotation *
        Vec3(0.0f, 0.0f, CrawlerExcavatorSpec::kBucketHalfExtents.z);
    BodyDefinition bucket = make_dynamic_box(
        "crawler_excavator_bucket", bucket_center, bucket_rotation,
        CrawlerExcavatorSpec::kBucketHalfExtents,
        CrawlerExcavatorSpec::kBucketMassKg, 0.92f);
    bucket.layer = CollisionLayer::Tool;
    bucket_ = physics_.create_body(bucket);
    if (bucket_ == kInvalidBodyId) return false;
    bucket_joint_ = physics_.create_hinged_tool(
        bucket_, bucket_pin, stick_axis, -1.45f, 1.45f,
        CrawlerExcavatorSpec::kBucketTorqueNm, stick_);
    if (bucket_joint_ == kInvalidConstraintId) return false;

    // Park all actuators in closed-valve hold. Commands are refreshed every
    // fixed step by before_physics_step().
    physics_.set_hinged_tool_motor(swing_joint_, 0.0f,
                                   CrawlerExcavatorSpec::kSwingTorqueNm, true);
    physics_.set_hinged_tool_motor(boom_joint_, 0.0f,
                                   CrawlerExcavatorSpec::kBoomTorqueNm, true);
    physics_.set_hinged_tool_motor(stick_joint_, 0.0f,
                                   CrawlerExcavatorSpec::kStickTorqueNm, true);
    physics_.set_hinged_tool_motor(bucket_joint_, 0.0f,
                                   CrawlerExcavatorSpec::kBucketTorqueNm, true);
    return valid();
}

bool CrawlerExcavator::valid() const {
    return chassis_ != kInvalidBodyId && upper_ != kInvalidBodyId &&
           boom_ != kInvalidBodyId && stick_ != kInvalidBodyId &&
           bucket_ != kInvalidBodyId && tracked_ && tracked_->valid() &&
           swing_joint_ != kInvalidConstraintId &&
           boom_joint_ != kInvalidConstraintId &&
           stick_joint_ != kInvalidConstraintId &&
           bucket_joint_ != kInvalidConstraintId;
}

void CrawlerExcavator::set_drive_controls(const TrackedVehicleControls& controls) {
    drive_controls_ = controls;
    if (tracked_) tracked_->set_controls(controls);
}

void CrawlerExcavator::set_hydraulic_controls(const ExcavatorHydraulicControls& controls) {
    hydraulic_controls_.boom = safe_command(controls.boom);
    hydraulic_controls_.stick = safe_command(controls.stick);
    hydraulic_controls_.bucket = safe_command(controls.bucket);
    hydraulic_controls_.swing = safe_command(controls.swing);
}

void CrawlerExcavator::set_scoop_active(bool active) {
    scoop_active_ = active;
}

void CrawlerExcavator::request_dump(const Vec3& target) {
    if (!std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z)) return;
    dump_target_ = target;
    dump_requested_ = true;
}

void CrawlerExcavator::before_physics_step(f32 delta_seconds) {
    if (!valid() || !(delta_seconds > 0.0f)) return;
    update_hydraulics(delta_seconds);
}

void CrawlerExcavator::update_hydraulics(f32 delta_seconds) {
    // Spool movement has its own ramp and must pass through neutral before a
    // direction reversal. This avoids instant velocity changes at the arm pins.
    const auto ramp = [delta_seconds](f32 current, f32 target) {
        if (std::abs(current) > 1e-4f && current * target < 0.0f)
            return std::copysign(std::max(0.0f, std::abs(current) - 5.0f * delta_seconds), current);
        const f32 rate = std::abs(target) > std::abs(current) ? 3.3f : 5.0f;
        return current + std::clamp(target - current, -rate * delta_seconds,
                                    rate * delta_seconds);
    };
    ExcavatorHydraulicControls requested = hydraulic_controls_;
    if (scoop_active_) requested.bucket = -1.0f;
    if (dump_requested_) requested.bucket = 1.0f;
    spool_.boom = ramp(spool_.boom, requested.boom);
    spool_.stick = ramp(spool_.stick, requested.stick);
    spool_.bucket = ramp(spool_.bucket, requested.bucket);
    spool_.swing = ramp(spool_.swing, requested.swing);

    constexpr f32 kBoomArea = 2.0f * 3.14159265f * 0.12f * 0.12f * 0.25f;
    constexpr f32 kStickArea = 3.14159265f * 0.14f * 0.14f * 0.25f;
    constexpr f32 kBucketArea = 3.14159265f * 0.12f * 0.12f * 0.25f;
    constexpr f32 kBoomLever = 0.55f;
    constexpr f32 kStickLever = 0.45f;
    constexpr f32 kBucketLever = 0.38f;
    constexpr f32 kBoomRodSpeed = 0.39f;
    constexpr f32 kStickRodSpeed = 0.48f;
    constexpr f32 kBucketRodSpeed = 0.42f;
    constexpr f32 kSwingMaxSpeed = 0.62f;

    const f32 boom_flow = std::abs(spool_.boom) * kBoomRodSpeed * kBoomArea;
    const f32 stick_flow = std::abs(spool_.stick) * kStickRodSpeed * kStickArea;
    const f32 bucket_flow = std::abs(spool_.bucket) * kBucketRodSpeed * kBucketArea;
    const f32 swing_flow = std::abs(spool_.swing) *
        (CrawlerExcavatorSpec::kSwingTorqueNm / kSwingReliefPressurePa) * kSwingMaxSpeed;
    const f32 requested_flow = boom_flow + stick_flow + bucket_flow + swing_flow;
    const f32 flow_share = requested_flow > 1e-7f
        ? std::min(1.0f, kPumpFlowM3s / requested_flow) : 1.0f;

    const f32 requested_power = requested_flow * kReliefPressurePa;
    const f32 power_share = requested_power > 1.0f
        ? std::min(1.0f, kPumpPowerW / requested_power) : 1.0f;
    const bool active = requested_flow > 1e-7f;
    // The working pressure follows commanded cylinder flow, while the
    // independent power share limits how much speed/torque the engine can supply.
    hydraulic_pressure_mpa_ = active
        ? 10.0f + 25.0f * std::min(1.0f, requested_flow / kPumpFlowM3s)
        : 0.0f;
    hydraulic_load_ = active ? std::clamp(requested_power / kPumpPowerW, 0.0f, 1.0f) : 0.0f;

    const f32 pressure_ratio = active
        ? std::clamp(hydraulic_pressure_mpa_ / 35.0f, 0.20f, 1.0f)
        : 0.72f; // Closed valves retain useful holding torque without pump flow.
    // Flow limits actuator speed; available pump power limits pressure/torque
    // below. Applying power_share to both speed and torque throttles output power
    // by its square, making loaded hydraulic functions far slower than the pump
    // budget requires.
    const f32 actuator_share = active ? flow_share : 1.0f;
    const f32 boom_speed = spool_.boom * kBoomRodSpeed / kBoomLever * actuator_share;
    const f32 stick_speed = spool_.stick * kStickRodSpeed / kStickLever * actuator_share;
    const f32 bucket_speed = spool_.bucket * kBucketRodSpeed / kBucketLever * actuator_share;
    const f32 swing_speed = spool_.swing * kSwingMaxSpeed * actuator_share;

    physics_.set_hinged_tool_motor(
        swing_joint_, swing_speed,
        CrawlerExcavatorSpec::kSwingTorqueNm *
            std::clamp(hydraulic_pressure_mpa_ / 27.5f, 0.45f, 1.0f) *
            (active ? power_share : 1.0f), true);
    physics_.set_hinged_tool_motor(
        boom_joint_, boom_speed,
        CrawlerExcavatorSpec::kBoomTorqueNm * pressure_ratio *
            (active ? power_share : 1.0f), true);
    physics_.set_hinged_tool_motor(
        stick_joint_, stick_speed,
        CrawlerExcavatorSpec::kStickTorqueNm * pressure_ratio *
            (active ? power_share : 1.0f), true);
    physics_.set_hinged_tool_motor(
        bucket_joint_, bucket_speed,
        CrawlerExcavatorSpec::kBucketTorqueNm * pressure_ratio *
            (active ? power_share : 1.0f), true);
}

CrawlerExcavatorStep CrawlerExcavator::after_physics_step(f32 delta_seconds) {
    CrawlerExcavatorStep result;
    if (!valid() || !(delta_seconds > 0.0f)) return result;
    update_track_deformation(result);
    update_bucket_soil(delta_seconds, result);
    result.bucket_fill_m3 = bucket_fill();
    result.bucket_in_soil = bucket_in_soil();
    return result;
}

void CrawlerExcavator::update_track_deformation(CrawlerExcavatorStep& result) {
    const std::vector<TrackedWheelState> wheels = tracked_->wheel_states();
    std::array<Vec3, 2> side_positions{};
    std::array<f32, 2> side_sinkage{};
    std::array<f32, 2> side_reference{};
    std::array<f32, 2> side_shear_ratio{};
    std::array<u32, 2> side_contacts{};

    const f32 grid_spacing = scm_soil_grid_.grid_spacing_m();
    const BodyState chassis_state = physics_.get_state(chassis_);
    for (const TrackedWheelState& wheel : wheels) {
        if (!wheel.in_contact || wheel.track_side >= 2 ||
            !terrain_.contains(wheel.contact_position.x, wheel.contact_position.z) ||
            !(wheel.normal_force_newtons > 0.0f) ||
            !(wheel.width > 0.0f) || !(wheel.radius > 0.0f)) {
            continue;
        }

        const TerrainMaterial terrain_material = terrain_.material_at_world(
            wheel.contact_position.x, wheel.contact_position.z);
        if (terrain_material == TerrainMaterial::Rock) continue;
        const SoilMaterialId material_id = soil_material_id(terrain_material);
        const SoilMaterialProperties material = soil_material_preset(material_id);
        const f32 moisture = std::clamp(
            std::max(terrain_.moisture_at(wheel.contact_position.x,
                                          wheel.contact_position.z),
                     terrain_.water_depth_at(wheel.contact_position.x,
                                             wheel.contact_position.z) / kSaturationDepth),
            0.0f, 1.0f);

        const auto grid_x = static_cast<std::int32_t>(
            std::lround(wheel.contact_position.x / grid_spacing));
        const auto grid_z = static_cast<std::int32_t>(
            std::lround(wheel.contact_position.z / grid_spacing));
        const f32 node_x = static_cast<f32>(grid_x) * grid_spacing;
        const f32 node_z = static_cast<f32>(grid_z) * grid_spacing;
        if (!terrain_.contains(node_x, node_z)) continue;
        const f32 initial_surface = terrain_.height_at_world(node_x, node_z);
        const Vec3 initial_normal = terrain_.normal_at_world(node_x, node_z);
        ScmNodeState* sample = scm_soil_grid_.get_or_create(
            grid_x, grid_z, initial_surface, material_id, initial_normal);
        if (sample == nullptr) continue;

        // Jolt retains normal support in this first coupling contract. Its
        // suspension load supplies contact pressure; invert the same SCM
        // Bekker law to obtain equivalent penetration, then update persistent
        // plastic sinkage and shear history through the Chrono-derived solver.
        f32 contact_length = 0.22f;
        f32 sinkage = 0.0f;
        f32 contact_area = 0.0f;
        f32 patch_oob = 0.0f;
        for (u32 iteration = 0; iteration < 3; ++iteration) {
            contact_area = std::max(0.01f, wheel.width * contact_length);
            patch_oob = 1.0f / wheel.width + 1.0f / contact_length;
            const f32 pressure = wheel.normal_force_newtons / contact_area;
            sinkage = ScmNodeSolver::bekker_sinkage_for_pressure_m(
                material, patch_oob, pressure);
            if (!std::isfinite(sinkage)) {
                sinkage = 0.0f;
                break;
            }
            sinkage = std::clamp(sinkage, 0.0f, 0.16f);
            const f32 chord_squared = std::max(
                0.0f, 2.0f * wheel.radius * sinkage - sinkage * sinkage);
            contact_length = std::clamp(
                2.0f * std::sqrt(chord_squared), 0.08f, 0.65f);
        }
        contact_area = std::max(0.01f, wheel.width * contact_length);
        patch_oob = 1.0f / wheel.width + 1.0f / contact_length;
        const f32 final_pressure = wheel.normal_force_newtons / contact_area;
        sinkage = ScmNodeSolver::bekker_sinkage_for_pressure_m(
            material, patch_oob, final_pressure);
        if (!std::isfinite(sinkage)) continue;
        sinkage = std::clamp(sinkage, 0.0f, 0.16f);

        ScmContactInput input;
        input.fixed_step_seconds = physics_.fixed_timestep();
        input.patch_oob_m_inv = patch_oob;
        input.node_area_m2 = contact_area;
        input.moisture_fraction = moisture;
        input.hit_point_world = Vec3(
            node_x, sample->initial_surface_m - sinkage /
                std::max(0.1f, sample->initial_normal.y), node_z);
        input.contact_velocity_world = wheel.contact_velocity_world;
        input.body_com_world = chassis_state.position;

        ScmContactResult contact;
        const Vec3 node_position(node_x, sample->current_surface_m, node_z);
        if (!ScmNodeSolver::step(*sample, material, input, node_position, contact) ||
            !contact.active) {
            continue;
        }

        const f32 shear_cap = SoilPhysics::mohr_coulomb_strength_pa(
            material, contact.normal_pressure_pa, moisture);
        const f32 shear_ratio = shear_cap > 1.0f
            ? std::clamp(contact.shear_stress_pa / shear_cap, 0.0f, 1.0f)
            : 0.0f;
        const u32 side = wheel.track_side;
        side_positions[side] += wheel.contact_position;
        side_sinkage[side] += sample->plastic_sinkage_m;
        side_reference[side] += sample->initial_surface_m;
        side_shear_ratio[side] += shear_ratio;
        ++side_contacts[side];
        ++result.soil_contact_patches;
        result.average_soil_sinkage_m += sinkage;
        result.average_soil_shear_stress_pa += contact.shear_stress_pa;
    }

    if (result.soil_contact_patches > 0) {
        const f32 count = static_cast<f32>(result.soil_contact_patches);
        result.average_soil_sinkage_m /= count;
        result.average_soil_shear_stress_pa /= count;
    }

    bool terrain_changed = false;
    for (u32 side = 0; side < 2; ++side) {
        const u32 contacts = side_contacts[side];
        if (contacts == 0) {
            track_paths_[side].valid = false;
            soil_grip_scale_[side] = 1.0f;
            continue;
        }

        const f32 inverse_count = 1.0f / static_cast<f32>(contacts);
        const Vec3 average = side_positions[side] * inverse_count;
        const f32 depth = std::clamp(side_sinkage[side] * inverse_count,
                                     0.0f, 0.12f);
        const f32 reference = side_reference[side] * inverse_count;
        const f32 shear_ratio = side_shear_ratio[side] * inverse_count;
        // Jolt remains the only rigid-body force solver. SCM supplies the
        // constitutive shear envelope and plastic rut depth for the next step.
        soil_grip_scale_[side] = std::clamp(
            0.20f + 0.80f * shear_ratio, 0.20f, 1.0f);

        TrackPath& path = track_paths_[side];
        if (!path.valid) {
            path.last_position = average;
            path.valid = true;
            continue;
        }
        const f32 distance = glm::distance(
            Vec2(path.last_position.x, path.last_position.z),
            Vec2(average.x, average.z));
        if (distance < 0.22f) continue;
        if (depth > 0.0005f) {
            const TerrainEditResult rut = terrain_.vehicle_track(
                path.last_position, average, 0.66f, depth, reference);
            if (rut.applied) {
                ++result.track_segments;
                terrain_changed = true;
            }
        }
        path.last_position = average;
    }
    if (terrain_changed) terrain_sync_.synchronize_after_edits();
}

void CrawlerExcavator::update_bucket_soil(f32 delta_seconds,
                                          CrawlerExcavatorStep& result) {
    const Vec3 edge = cutting_edge_position();
    if (!terrain_.contains(edge.x, edge.z)) {
        if (dump_requested_) {
            dump_requested_ = false;
            spool_.bucket = 0.0f;
        }
        return;
    }

    if (dump_requested_ && bucket_angle() > 0.82f && payload_) {
        const TerrainEditResult deposited = payload_->dump(
            dump_target_, 1.1f, 110.0f);
        result.deposited_volume_m3 += deposited.volume_moved;
        // A dump command is a one-shot action. Do not leave the bucket
        // permanently driven against its open stop when it was empty or the
        // destination could not accept more material.
        terrain_sync_.synchronize_after_edits();
        dump_requested_ = false;
        scoop_active_ = false;
        hydraulic_controls_.bucket = 0.0f;
    }

    const f32 ground = terrain_.height_at_world(edge.x, edge.z);
    const f32 depth = ground - edge.y;
    const bool commanded = scoop_active_ || std::abs(spool_.bucket) > 0.12f ||
                           std::abs(spool_.stick) > 0.12f;
    if (depth <= 0.0f || !commanded ||
        bucket_fill() >= CrawlerExcavatorSpec::kBucketCapacityM3) return;

    // Cutting transfers material only while the tooth is moving through the
    // ground. A stationary bucket can hold its load or press against soil, but
    // it must not remove another brush volume every fixed tick.
    const BodyState state = physics_.get_state(bucket_);
    const Vec3 lever = edge - state.position;
    const Vec3 edge_velocity = state.linear_velocity +
        glm::cross(state.angular_velocity, lever);
    const f32 edge_speed = glm::length(edge_velocity);
    if (edge_speed < 0.05f) return;

    const f32 bite_depth = std::clamp(
        std::min(depth, edge_speed * delta_seconds * 0.8f), 0.005f, 0.055f);
    const DigOperationResult bite = payload_->scoop(edge, 0.52f, bite_depth);
    result.excavated_volume_m3 += bite.transferred_to_bucket;
    result.soil_resistance_newtons = bite.resistive_force_newtons;
    if (bite.transferred_to_bucket > 0.0f) {
        physics_.set_mass(bucket_, CrawlerExcavatorSpec::kBucketMassKg +
                                    payload_->payload().current_fill_volume * kLooseSoilDensity);
        terrain_sync_.synchronize_after_edits();

        const Vec3 resisting = -edge_velocity / edge_speed *
                               bite.resistive_force_newtons * delta_seconds;
        physics_.apply_impulse_at(bucket_, resisting, edge);
    }
}

void CrawlerExcavator::reset_track_history() {
    track_paths_ = {};
}

Vec3 CrawlerExcavator::cutting_edge_position() const {
    if (bucket_ == kInvalidBodyId || !physics_.is_valid(bucket_)) return Vec3(0.0f);
    const Transform pose = physics_.get_transform(bucket_);
    // The cutting edge is the row of teeth at the bucket's front lower lip,
    // not the bucket's centre or its rear face.
    return pose.position + pose.rotation * Vec3(0.0f, -0.29f, 0.52f);
}

Transform CrawlerExcavator::bucket_transform() const {
    return bucket_ != kInvalidBodyId && physics_.is_valid(bucket_)
        ? physics_.get_transform(bucket_) : Transform{};
}

bool CrawlerExcavator::bucket_in_soil() const {
    const Vec3 edge = cutting_edge_position();
    return terrain_.contains(edge.x, edge.z) &&
           edge.y <= terrain_.height_at_world(edge.x, edge.z) + 0.10f;
}

f32 CrawlerExcavator::bucket_fill() const {
    return payload_ ? payload_->payload().current_fill_volume : 0.0f;
}

f32 CrawlerExcavator::bucket_fill_ratio() const {
    return std::clamp(bucket_fill() / CrawlerExcavatorSpec::kBucketCapacityM3, 0.0f, 1.0f);
}

f32 CrawlerExcavator::engine_rpm() const {
    return tracked_ ? tracked_->engine_rpm() : 0.0f;
}

f32 CrawlerExcavator::boom_angle() const {
    return boom_joint_ == kInvalidConstraintId ? 0.0f : physics_.get_hinged_tool_angle(boom_joint_);
}

f32 CrawlerExcavator::stick_angle() const {
    return stick_joint_ == kInvalidConstraintId ? 0.0f : physics_.get_hinged_tool_angle(stick_joint_);
}

f32 CrawlerExcavator::bucket_angle() const {
    return bucket_joint_ == kInvalidConstraintId ? 0.0f : physics_.get_hinged_tool_angle(bucket_joint_);
}

f32 CrawlerExcavator::swing_angle() const {
    return swing_joint_ == kInvalidConstraintId ? 0.0f : physics_.get_hinged_tool_angle(swing_joint_);
}

} // namespace aether::game
