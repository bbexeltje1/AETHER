#pragma once

#include <Aether/Game/Terrain/DigScoopDumpLoop.h>
#include <Aether/Game/Terrain/TerrainPhysicsSync.h>

namespace aether::game {

/// Where a digging tool is mounted.
///
/// A standalone tool is hinged to a kinematic anchor in the world, which is what
/// the offline demo uses. A vehicle-mounted tool is hinged to the chassis and
/// rides with it, which is what the playable excavator needs: the bucket has to
/// travel with the machine instead of staying behind when it drives off.
struct DiggingToolMount {
    BodyId anchor_body = kInvalidBodyId;       ///< kInvalidBodyId means a world anchor
    Vec3 local_anchor{0.0f, 0.35f, -0.5f};     ///< hinge point, in the anchor's space
    Vec3 local_axis{1.0f, 0.0f, 0.0f};         ///< hinge axis, in the anchor's space
    /// Where the bucket body sits at rest, in the anchor's space. Only used when
    /// anchoring to a body; the world case positions from start_position.
    Vec3 local_bucket_rest{0.0f, -0.35f, 1.35f};
    bool dynamic_anchor = false;
};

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
    /// Mounts the tool on another body. The hinge point and axis are expressed in
    /// that body's local space, so the bucket follows the machine.
    JoltDiggingTool(PhysicsWorld& physics, Terrain& terrain, TerrainPhysicsSync& terrain_sync,
                    const DiggingToolMount& mount, f32 bucket_capacity_m3 = 0.75f);
    ~JoltDiggingTool();
    JoltDiggingTool(const JoltDiggingTool&) = delete;
    JoltDiggingTool& operator=(const JoltDiggingTool&) = delete;

    bool valid() const { return bucket_body_ != kInvalidBodyId && hinge_ != kInvalidConstraintId; }
    BodyId bucket_body() const { return bucket_body_; }
    f32 hinge_angle() const { return physics_.get_hinged_tool_angle(hinge_); }
    Vec3 cutting_edge_position() const;
    /// Bucket pose, so a renderer can draw it where the simulation put it.
    Transform bucket_transform() const;
    /// True when `cut_enabled` recently moved soil, for HUD feedback.
    bool cutting() const { return last_excavated_volume_ > 0.0f; }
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
    void create_bucket(const Vec3& world_anchor, const Vec3& world_axis,
                       const Vec3& bucket_start, BodyId anchor_body);
    f32 spawn_payload_clumps(const Vec3& position, const BucketPayload& payload);
    f32 settle_clumps();
    void refresh_bucket_mass_properties();

    PhysicsWorld& physics_;
    Terrain& terrain_;
    TerrainPhysicsSync& terrain_sync_;
    DigScoopDumpLoop transfer_;
    BodyId boom_body_ = kInvalidBodyId;
    /// False when the anchor is a caller-owned body (a chassis) rather than the
    /// kinematic anchor this tool creates for itself.
    bool owns_anchor_ = true;
    BodyId bucket_body_ = kInvalidBodyId;
    ConstraintId hinge_ = kInvalidConstraintId;
    /// Light relative to a chassis. A heavy bucket hanging off a hinge is a
    /// pendulum: it shifts the combined centre of mass and yaws the machine when
    /// it accelerates. 55 kg is enough to feel the payload change without the
    /// tail wagging the dog.
    f32 empty_bucket_mass_kg_ = 55.0f;
    f32 last_bucket_fill_volume_ = -1.0f;
    u32 slope_tick_ = 0;
    Vec3 last_clump_position_{0.0f};
    f32 last_clump_speed_ = 0.0f;
    f32 last_excavated_volume_ = 0.0f;
    std::vector<Clump> clumps_;
};

} // namespace aether::game
