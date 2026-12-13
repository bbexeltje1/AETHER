#pragma once

#include <Aether/Game/Terrain/DigScoopDumpLoop.h>
#include <Aether/Game/Terrain/ScmSoil.h>
#include <Aether/Game/Terrain/SoilPhysics.h>
#include <Aether/Game/Terrain/TerrainPhysicsSync.h>
#include <Aether/Physics/TrackedVehicle.h>

#include <array>
#include <memory>
#include <vector>

namespace aether::game {

struct ExcavatorHydraulicControls {
    f32 boom = 0.0f;  ///< Positive raises the boom.
    f32 stick = 0.0f; ///< Positive extends the stick.
    f32 bucket = 0.0f;///< Positive dumps, negative curls in.
    f32 swing = 0.0f; ///< Positive swings the upper house right.
};

struct CrawlerExcavatorSpec {
    static constexpr Vec3 kChassisHalfExtents{1.05f, 0.46f, 1.72f};
    static constexpr f32 kMassKg = 9200.0f;
    static constexpr f32 kTrackHalfGauge = 1.22f;
    static constexpr f32 kTrackRollerRadius = 0.42f;
    static constexpr f32 kTrackRollerWidth = 0.50f;
    static constexpr f32 kTrackHalfLength = 1.55f;
    static constexpr f32 kUpperMassKg = 7200.0f;
    static constexpr Vec3 kUpperHalfExtents{1.12f, 0.46f, 1.12f};
    static constexpr f32 kBoomMassKg = 2450.0f;
    static constexpr f32 kBoomHalfLength = 1.78f;
    static constexpr f32 kBoomHalfThickness = 0.22f;
    static constexpr f32 kStickMassKg = 1120.0f;
    static constexpr f32 kStickHalfLength = 1.32f;
    static constexpr f32 kStickHalfThickness = 0.17f;
    static constexpr f32 kBucketMassKg = 760.0f;
    static constexpr Vec3 kBucketHalfExtents{0.56f, 0.32f, 0.48f};
    static constexpr f32 kBucketCapacityM3 = 1.05f;
    static constexpr f32 kBoomTorqueNm = 360000.0f;
    static constexpr f32 kStickTorqueNm = 235000.0f;
    static constexpr f32 kBucketTorqueNm = 155000.0f;
    static constexpr f32 kSwingTorqueNm = 82000.0f;
};

struct CrawlerExcavatorStep {
    f32 excavated_volume_m3 = 0.0f;
    f32 deposited_volume_m3 = 0.0f;
    f32 bucket_fill_m3 = 0.0f;
    f32 soil_resistance_newtons = 0.0f;
    u32 track_segments = 0;
    u32 soil_contact_patches = 0;
    f32 average_soil_sinkage_m = 0.0f;
    f32 average_soil_shear_stress_pa = 0.0f;
    u32 loose_soil_clumps_spawned = 0;
    u32 loose_soil_clumps_settled = 0;
    bool bucket_in_soil = false;
};

/// One complete excavator assembly. Jolt owns the chassis, rotating upper
/// structure, boom, stick and bucket as separate dynamic bodies; hydraulic
/// pressure/flow limits drive the articulated hinge motors. Terrain owns the
/// persistent material while this machine owns its temporary bucket payload.
class CrawlerExcavator {
public:
    CrawlerExcavator(PhysicsWorld& physics, Terrain& terrain,
                     TerrainPhysicsSync& terrain_sync, const Vec3& chassis_position);
    ~CrawlerExcavator();

    CrawlerExcavator(const CrawlerExcavator&) = delete;
    CrawlerExcavator& operator=(const CrawlerExcavator&) = delete;

    bool valid() const;
    BodyId chassis() const { return chassis_; }
    BodyId upper_body() const { return upper_; }
    BodyId boom_body() const { return boom_; }
    BodyId stick_body() const { return stick_; }
    BodyId bucket_body() const { return bucket_; }

    const TrackedVehicle& tracked_vehicle() const { return *tracked_; }
    TrackedVehicle& tracked_vehicle() { return *tracked_; }

    void set_drive_controls(const TrackedVehicleControls& controls);
    void set_hydraulic_controls(const ExcavatorHydraulicControls& controls);
    void set_scoop_active(bool active);
    void request_dump(const Vec3& target);
    void before_physics_step(f32 delta_seconds);
    CrawlerExcavatorStep after_physics_step(f32 delta_seconds);
    void reset_track_history();

    Vec3 cutting_edge_position() const;
    Transform bucket_transform() const;
    bool bucket_in_soil() const;
    f32 bucket_fill() const;
    f32 bucket_fill_ratio() const;
    f32 hydraulic_pressure_mpa() const { return hydraulic_pressure_mpa_; }
    f32 hydraulic_load() const { return hydraulic_load_; }
    f32 engine_rpm() const;
    f32 boom_angle() const;
    f32 stick_angle() const;
    f32 bucket_angle() const;
    f32 swing_angle() const;
    u32 loose_soil_clump_count() const;
    std::vector<Transform> loose_soil_clump_transforms() const;
    void append_loose_soil_clump_transforms(std::vector<Transform>& out) const;

private:
    struct LooseSoilClump {
        BodyId body = kInvalidBodyId;
        f32 volume_m3 = 0.0f;
        f32 radius_m = 0.2f;
        TerrainMaterial material = TerrainMaterial::LooseGround;
    };

    struct TrackPath {
        Vec3 last_position{0.0f};
        bool valid = false;
    };

    bool create_assembly(const Vec3& chassis_position);
    void update_hydraulics(f32 delta_seconds);
    void update_track_deformation(CrawlerExcavatorStep& result);
    void update_bucket_soil(f32 delta_seconds, CrawlerExcavatorStep& result);
    f32 spawn_soil_clumps(const BucketPayload& payload, const Vec3& source,
                          const Vec3& release_direction, f32 launch_speed);
    void settle_soil_clumps(CrawlerExcavatorStep& result);
    void synchronize_bucket_mass();

    PhysicsWorld& physics_;
    Terrain& terrain_;
    TerrainPhysicsSync& terrain_sync_;
    BodyId chassis_ = kInvalidBodyId;
    BodyId upper_ = kInvalidBodyId;
    BodyId boom_ = kInvalidBodyId;
    BodyId stick_ = kInvalidBodyId;
    BodyId bucket_ = kInvalidBodyId;
    ConstraintId swing_joint_ = kInvalidConstraintId;
    ConstraintId boom_joint_ = kInvalidConstraintId;
    ConstraintId stick_joint_ = kInvalidConstraintId;
    ConstraintId bucket_joint_ = kInvalidConstraintId;
    std::unique_ptr<TrackedVehicle> tracked_;
    std::unique_ptr<DigScoopDumpLoop> payload_;
    std::vector<LooseSoilClump> loose_soil_clumps_;
    f32 soil_spill_accumulator_m3_ = 0.0f;
    f32 last_bucket_mass_kg_ = -1.0f;
    u32 soil_clump_sequence_ = 0;

    TrackedVehicleControls drive_controls_{};
    ExcavatorHydraulicControls hydraulic_controls_{};
    ExcavatorHydraulicControls spool_{};
    bool scoop_active_ = false;
    bool dump_requested_ = false;
    Vec3 dump_target_{0.0f};
    f32 hydraulic_pressure_mpa_ = 0.0f;
    f32 hydraulic_load_ = 0.0f;
    f32 last_bucket_angle_ = 0.0f;
    std::array<TrackPath, 2> track_paths_{};
    /// One persistent SCM sample per terrain grid cell touched by a roller.
    ScmSoilGrid scm_soil_grid_{0.15f};
    /// SCM shear envelope from the previous completed step; consumed by Jolt
    /// when it combines wheel friction for the next step.
    std::array<f32, 2> soil_grip_scale_{1.0f, 1.0f};
};

TrackedVehicleDefinition make_crawler_excavator_definition(BodyId chassis);

} // namespace aether::game
