#pragma once

#include <Aether/Game/Terrain/DigScoopDumpLoop.h>
#include <Aether/Game/Terrain/TerrainPhysicsSync.h>

namespace aether::game {

struct ExcavationStepResult {
    f32 excavated_volume = 0.0f;
    f32 bucket_volume = 0.0f;
    f32 volume_settled = 0.0f;
    f32 soil_resistance_newtons = 0.0f;
};

/// Small physics-driven hinged bucket with conservative payload/clump transfers.
/// The caller steps PhysicsWorld, then calls update() once per fixed tick.
class JoltDiggingTool {
public:
    JoltDiggingTool(PhysicsWorld& physics, Terrain& terrain, TerrainPhysicsSync& terrain_sync,
                    const Vec3& start_position, f32 bucket_capacity_m3 = 0.75f);
    ~JoltDiggingTool();
    JoltDiggingTool(const JoltDiggingTool&) = delete;
    JoltDiggingTool& operator=(const JoltDiggingTool&) = delete;

    bool valid() const { return bucket_body_ != kInvalidBodyId && hinge_ != kInvalidConstraintId; }
    BodyId bucket_body() const { return bucket_body_; }
    f32 hinge_angle() const { return physics_.get_hinged_tool_angle(hinge_); }
    Vec3 cutting_edge_position() const;
    void command_hinge(f32 angular_velocity_rad_s, f32 max_torque_nm = 700.0f);
    ExcavationStepResult update(f32 fixed_delta_seconds, bool cut_enabled);
    f32 clump_volume() const;
    Vec3 last_clump_position() const { return last_clump_position_; }
    f32 last_clump_speed() const { return last_clump_speed_; }
    const BucketPayload& payload() const { return transfer_.payload(); }

private:
    struct Clump {
        BodyId body = kInvalidBodyId;
        f32 volume = 0.0f;
        f32 radius = 0.2f;
        TerrainMaterial material = TerrainMaterial::LooseGround;
    };
    f32 spawn_payload_clumps(const Vec3& position, const BucketPayload& payload);
    f32 settle_clumps();
    void refresh_bucket_mass_properties();

    PhysicsWorld& physics_;
    Terrain& terrain_;
    TerrainPhysicsSync& terrain_sync_;
    DigScoopDumpLoop transfer_;
    BodyId boom_body_ = kInvalidBodyId;
    BodyId bucket_body_ = kInvalidBodyId;
    ConstraintId hinge_ = kInvalidConstraintId;
    f32 empty_bucket_mass_kg_ = 85.0f;
    f32 last_bucket_fill_volume_ = -1.0f;
    u32 slope_tick_ = 0;
    Vec3 last_clump_position_{0.0f};
    f32 last_clump_speed_ = 0.0f;
    std::vector<Clump> clumps_;
};

} // namespace aether::game
