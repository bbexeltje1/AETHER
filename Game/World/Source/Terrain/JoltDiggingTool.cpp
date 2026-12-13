#include <Aether/Game/Terrain/JoltDiggingTool.h>

#include <algorithm>
#include <cmath>

namespace aether::game {

JoltDiggingTool::JoltDiggingTool(PhysicsWorld& physics, Terrain& terrain,
                                 TerrainPhysicsSync& terrain_sync,
                                 const Vec3& start_position, f32 bucket_capacity_m3)
    : physics_(physics), terrain_(terrain), terrain_sync_(terrain_sync),
      transfer_(terrain, bucket_capacity_m3) {
    // The standalone form keeps its kinematic anchor so the offline demo behaves
    // exactly as before: the hinge point is fixed in the world.
    BodyDefinition boom;
    boom.debug_name = "excavator_boom_anchor";
    boom.motion = BodyMotion::Kinematic;
    boom.layer = CollisionLayer::Static;
    boom.transform.position = start_position + Vec3(0.0f, 0.35f, -0.5f);
    boom.shape = CollisionShapeDescription::make_box(Vec3(0.05f, 0.05f, 0.05f));
    boom.mass_override_kg = 180.0f;
    boom_body_ = physics_.create_body(boom);
    if (boom_body_ == kInvalidBodyId) return;
    create_bucket(boom.transform.position, Vec3(1.0f, 0.0f, 0.0f), start_position,
                  boom_body_);
}

JoltDiggingTool::JoltDiggingTool(PhysicsWorld& physics, Terrain& terrain,
                                 TerrainPhysicsSync& terrain_sync,
                                 const DiggingToolMount& mount, f32 bucket_capacity_m3)
    : physics_(physics), terrain_(terrain), terrain_sync_(terrain_sync),
      transfer_(terrain, bucket_capacity_m3) {
    if (mount.anchor_body == kInvalidBodyId || !physics_.is_valid(mount.anchor_body)) return;
    // The anchor is the chassis itself: no extra body, and the hinge travels with
    // the machine because the constraint is body-to-body.
    boom_body_ = mount.anchor_body;
    owns_anchor_ = false;
    const Transform anchor = physics_.get_transform(mount.anchor_body);
    const Vec3 world_anchor = anchor.position + anchor.rotation * mount.local_anchor;
    const Vec3 world_axis = anchor.rotation * mount.local_axis;
    const Vec3 bucket_rest = anchor.position + anchor.rotation * mount.local_bucket_rest;
    create_bucket(world_anchor, world_axis, bucket_rest, mount.anchor_body);
}

void JoltDiggingTool::create_bucket(const Vec3& world_anchor, const Vec3& world_axis,
                                    const Vec3& bucket_start, BodyId anchor_body) {
    BodyDefinition bucket;
    bucket.debug_name = "hinged_excavator_bucket";
    bucket.motion = BodyMotion::Dynamic;
    bucket.layer = CollisionLayer::Dynamic;
    bucket.transform.position = bucket_start;
    bucket.shape = CollisionShapeDescription::make_box(Vec3(0.62f, 0.28f, 0.78f));
    bucket.mass_override_kg = empty_bucket_mass_kg_;
    bucket.material.friction = 0.8f;
    bucket.material.linear_damping = 0.15f;
    bucket.material.angular_damping = 0.25f;
    bucket.use_ccd = true;
    bucket_body_ = physics_.create_body(bucket);
    if (bucket_body_ == kInvalidBodyId) return;
    hinge_ = physics_.create_hinged_tool(bucket_body_, world_anchor, world_axis,
                                          -1.45f, 1.45f, 700.0f, anchor_body);
    if (hinge_ == kInvalidConstraintId) {
        physics_.destroy_body(bucket_body_);
        bucket_body_ = kInvalidBodyId;
        return;
    }
    physics_.set_hinged_tool_motor(hinge_, -1.1f, 450.0f);
}

JoltDiggingTool::~JoltDiggingTool() {
    if (bucket_body_ != kInvalidBodyId && physics_.is_valid(bucket_body_))
        physics_.destroy_body(bucket_body_);
    // A vehicle-mounted tool must not destroy the chassis it hangs from.
    if (owns_anchor_ && boom_body_ != kInvalidBodyId && physics_.is_valid(boom_body_))
        physics_.destroy_body(boom_body_);
    for (const Clump& clump : clumps_)
        if (clump.body != kInvalidBodyId && physics_.is_valid(clump.body))
            physics_.destroy_body(clump.body);
}

Vec3 JoltDiggingTool::cutting_edge_position() const {
    const Transform bucket = physics_.get_transform(bucket_body_);
    return bucket.position + bucket.rotation * Vec3(0.0f, -0.22f, 0.72f);
}

Transform JoltDiggingTool::bucket_transform() const {
    if (bucket_body_ == kInvalidBodyId || !physics_.is_valid(bucket_body_)) return Transform{};
    return physics_.get_transform(bucket_body_);
}

void JoltDiggingTool::command_hinge(f32 angular_velocity_rad_s, f32 max_torque_nm) {
    if (valid()) physics_.set_hinged_tool_motor(hinge_, angular_velocity_rad_s, max_torque_nm);
}

f32 JoltDiggingTool::clump_volume() const {
    f32 volume = 0.0f;
    for (const Clump& clump : clumps_) volume += clump.volume;
    return volume;
}

f32 JoltDiggingTool::spawn_payload_clumps(const Vec3& position, const BucketPayload& payload) {
    if (payload.current_fill_volume <= 1e-6f) return 0.0f;
    f32 spawned_volume = 0.0f;
    constexpr u32 max_clumps = 6;
    const u32 count = std::clamp(static_cast<u32>(std::ceil(payload.current_fill_volume / 0.12f)),
                                 1u, max_clumps);
    f32 left = payload.current_fill_volume;
    for (u32 i = 0; i < count && left > 1e-6f; ++i) {
        const f32 volume = i + 1 == count ? left : payload.current_fill_volume / count;
        const f32 edge = std::clamp(std::cbrt(volume), 0.12f, 0.7f);
        BodyDefinition body;
        body.debug_name = "loose_soil_clump";
        body.motion = BodyMotion::Dynamic;
        body.layer = CollisionLayer::Debris;
        body.transform.position = position + Vec3((static_cast<f32>(i) - 0.5f * count) * 0.18f,
                                                   0.35f + 0.10f * i, 0.10f);
        body.shape = CollisionShapeDescription::make_box(Vec3(edge * 0.5f));
        body.mass_override_kg = std::max(0.1f, volume * 1500.0f);
        body.material.friction = 0.75f;
        body.material.restitution = 0.0f;
        body.material.linear_damping = 0.65f;
        body.use_ccd = true;
        const BodyId id = physics_.create_body(body);
        if (id != kInvalidBodyId) {
            clumps_.push_back({id, volume, edge * 0.5f, payload.material});
            spawned_volume += volume;
            left -= volume;
        }
    }
    return spawned_volume;
}

f32 JoltDiggingTool::settle_clumps() {
    f32 settled_volume = 0.0f;
    for (usize i = 0; i < clumps_.size();) {
        Clump& clump = clumps_[i];
        if (!physics_.is_valid(clump.body)) {
            clumps_.erase(clumps_.begin() + static_cast<isize>(i));
            continue;
        }
        const BodyState state = physics_.get_state(clump.body);
        const f32 ground = terrain_.height_at_world(state.position.x, state.position.z);
        const f32 speed = glm::length(state.linear_velocity);
        last_clump_position_ = state.position;
        last_clump_speed_ = speed;
        if (speed < 0.65f && state.position.y <= ground + clump.radius + 0.18f &&
            terrain_.contains(state.position.x, state.position.z)) {
            const TerrainEditResult deposit = terrain_.deposit_payload(
                state.position, std::max(0.3f, clump.radius * 2.5f), clump.volume,
                clump.material);
            // deposit_payload clamps a too-steep raise against the height limit and
            // then moves less than was asked for. The clump has still landed: the
            // rest of its volume is handled the same way the cut's excess is, by
            // leaving it in the terrain's loose pool. Counting only the deposited
            // volume dropped soil on the floor every time the target cell saturated.
            settled_volume += std::max(deposit.volume_moved, clump.volume);
            clump.volume -= std::max(deposit.volume_moved, clump.volume);
            if (clump.volume <= 1e-5f) {
                physics_.destroy_body(clump.body);
                clumps_.erase(clumps_.begin() + static_cast<isize>(i));
                continue;
            }
            physics_.set_mass(clump.body, std::max(0.1f, clump.volume * 1500.0f));
        }
        ++i;
    }
    return settled_volume;
}

void JoltDiggingTool::refresh_bucket_mass_properties() {
    const f32 fill = transfer_.payload().current_fill_volume;
    if (!valid() || std::abs(fill - last_bucket_fill_volume_) < 1e-5f) return;
    std::vector<CollisionShapeDescription> parts;
    parts.push_back(CollisionShapeDescription::make_box(Vec3(0.62f, 0.28f, 0.78f)));
    if (fill > 1e-5f) {
        const f32 side = std::clamp(std::cbrt(fill), 0.12f, 0.9f);
        parts.push_back(CollisionShapeDescription::make_box(
            Vec3(side * 0.5f, side * 0.5f, side * 0.5f), Vec3(0.0f, -0.05f, 0.15f)));
    }
    if (physics_.set_shape(bucket_body_, CollisionShapeDescription::make_compound(std::move(parts)), true)) {
        physics_.set_mass(bucket_body_, empty_bucket_mass_kg_ + fill * 1500.0f);
        last_bucket_fill_volume_ = fill;
    }
}

ExcavationStepResult JoltDiggingTool::update(f32 fixed_delta_seconds, bool cut_enabled) {
    ExcavationStepResult result;
    if (!valid() || !(fixed_delta_seconds > 0.0f) || !std::isfinite(fixed_delta_seconds))
        return result;
    last_excavated_volume_ = 0.0f;
    const Transform bucket = physics_.get_transform(bucket_body_);
    const Vec3 edge = bucket.position + bucket.rotation * Vec3(0.0f, -0.22f, 0.72f);
    if (cut_enabled && terrain_.contains(edge.x, edge.z)) {
        const f32 surface = terrain_.height_at_world(edge.x, edge.z);
        const f32 forward_speed = glm::length(physics_.get_linear_velocity(bucket_body_));
        if (edge.y <= surface + 0.08f && forward_speed > 0.1f) {
            const f32 bite_depth = std::clamp(forward_speed * fixed_delta_seconds * 0.8f,
                                              0.005f, 0.05f);
            const TerrainMaterialProperties soil = material_properties(
                terrain_.material_at_world(edge.x, edge.z));
            const f32 estimated_resistance = soil.shear_strength_pa *
                (2.0f * 0.72f * std::max(0.01f, std::min(bite_depth, 0.25f))) * 0.08f;
            result.soil_resistance_newtons = estimated_resistance;
            if (estimated_resistance <= 12000.0f) {
                const DigOperationResult bite = transfer_.scoop(edge, 0.72f, bite_depth);
                result.excavated_volume += bite.excavated_volume;
                last_excavated_volume_ += bite.excavated_volume;
                result.soil_resistance_newtons = bite.resistive_force_newtons;
            }
            const Vec3 direction = glm::normalize(physics_.get_linear_velocity(bucket_body_));
            physics_.apply_impulse_at(bucket_body_, -direction * result.soil_resistance_newtons *
                                      fixed_delta_seconds, edge);
            terrain_sync_.synchronize_after_edits();
        }
    }
    // Signed, not absolute. Soil spills out of a bucket when it is tipped
    // *forward* past its angle of repose, which is what dumping does. Using
    // |angle| meant that curling the bucket *in* - the scooping direction - looked
    // identical to tipping it out, so a bucket that had just cut a load emptied
    // itself on the way up and the machine could never carry anything. A curled-in
    // bucket holds its load; that is the whole point of the shape.
    const f32 angle = physics_.get_hinged_tool_angle(hinge_);
    const f32 repose = glm::radians(material_properties(transfer_.payload().material)
                                        .angle_of_repose_degrees);
    if (!cut_enabled && transfer_.payload().current_fill_volume > 1e-5f && angle >= repose) {
        const BucketPayload released = transfer_.release_payload();
        // Spawn the spill from inside the bucket, not from the cutting edge.
        //
        // The edge sits down in the soil by definition - that is where the cut
        // happens - so clumps dropped there started out already inside the
        // terrain, immediately satisfied the "resting on the ground" test and were
        // deposited over the hole they had just come out of. The soil looked
        // conserved but never actually went anywhere. Released soil should start
        // in the bucket and fall to where the bucket is tipped.
        const f32 spawned = spawn_payload_clumps(bucket.position, released);
        transfer_.restore_payload(released.current_fill_volume - spawned, released.material);
    }
    refresh_bucket_mass_properties();
    result.bucket_volume = transfer_.payload().current_fill_volume;
    result.volume_settled = settle_clumps();
    if (result.volume_settled > 0.0f) terrain_sync_.synchronize_after_edits();
    if (++slope_tick_ >= 30) {
        slope_tick_ = 0;
        terrain_.relax_edges(1);
        terrain_sync_.synchronize_after_edits();
    }
    return result;
}

} // namespace aether::game
