#include <Aether/Game/Vehicle/DozerBlade.h>

#include <Aether/Assets/MeshBuilder.h>

#include <algorithm>
#include <cmath>

// The blade.
//
// Cutting is done against the terrain height field exactly the way the bucket does
// it, and the soil goes into a carried berm instead of a bucket. That is the whole
// difference: a dozer does not lift the material, it keeps it rolling in front of
// the mouldboard, and deposits it when the blade is raised or when the berm gets
// bigger than the blade can hold. The berm is a carried *volume*, not simulated
// sand: adding it to the blade shape's mass every tick would make the machine
// heavier than its own engine, and simulated grains on a 2.5 m blade are a
// particle system the renderer has no path for.
//
// The push resistance is real, though, and it is the point of the feature: force
// against the direction of travel, scaled by how deep and how fast the blade is
// cutting, so a deep cut at speed stalls the machine and the driver has to lift.

namespace aether::game {
namespace {

/// Seconds between deposit puffs while the berm is being dropped. The terrain
/// brush is the expensive part of this class and there is no reason to call it at
/// the fixed-step rate.
constexpr f32 kDepositInterval = 0.12f;
/// Radius the dropped berm is spread over, metres.
constexpr f32 kDepositRadius = 1.1f;
/// A raised blade keeps its load until it is above this fraction of full lift.
constexpr f32 kShedLift = 0.85f;

}  // namespace

DozerBlade::DozerBlade(PhysicsWorld& physics, Terrain& terrain, TerrainPhysicsSync& terrain_sync,
                       BodyId chassis_body, const Transform& chassis_transform)
    : physics_(physics), terrain_(terrain), terrain_sync_(terrain_sync),
      chassis_body_(chassis_body) {
    (void)terrain_sync_;
    BodyDefinition definition;
    definition.debug_name = "dozer_blade";
    definition.motion = BodyMotion::Kinematic;
    // A blade is a tool, not a vehicle: it is carried *by* the machine and must
    // never resolve contacts against it. As CollisionLayer::Vehicle it collided
    // with the chassis that owns it (and with every other vehicle body), so the
    // solver pushed the hull and the blade apart every step they overlapped - a
    // permanent source of hop and jitter with the blade anywhere near the machine.
    // The Debris layer is solid against terrain and props (soil, clumps, loose
    // crates) and is exempt from the vehicle/player pairs in the layer filter,
    // which is exactly the contract a tool wants.
    definition.layer = CollisionLayer::Debris;
    definition.transform.position =
        chassis_transform.transform_point(DozerBladeSpec::kBladeRest);
    definition.transform.rotation = chassis_transform.rotation;
    definition.shape =
        CollisionShapeDescription::make_box(DozerBladeSpec::kBladeHalfExtents);
    body_ = physics_.create_body(definition);
}

DozerBlade::~DozerBlade() {
    if (body_ != kInvalidBodyId) physics_.destroy_body(body_);
}

Transform DozerBlade::blade_transform() const {
    const Transform chassis = physics_.get_transform(chassis_body_);
    Vec3 local = DozerBladeSpec::kBladeRest;
    local.y -= (1.0f - lift_) * DozerBladeSpec::kLiftTravel;
    return Transform(chassis.transform_point(local), chassis.rotation);
}

Vec3 DozerBlade::arm_root(u32 side) const {
    const Transform chassis = physics_.get_transform(chassis_body_);
    const f32 x = side == 0 ? -DozerBladeSpec::kArmHalfTrack : DozerBladeSpec::kArmHalfTrack;
    return chassis.transform_point(Vec3(x, DozerBladeSpec::kArmRootY,
                                        ExcavatorSpec::kChassisHalfExtents.z * 0.55f));
}

bool DozerBlade::command_lift(f32 direction, f32 fixed_delta_seconds) {
    if (!std::isfinite(direction) || !(fixed_delta_seconds > 0.0f)) return false;
    const f32 clamped = std::clamp(direction, -1.0f, 1.0f);
    const f32 before = lift_;
    // `lift_` is a fraction of the travel, but kLiftSpeed is in metres per second,
    // so the rate has to be divided by the travel: advancing the fraction by a
    // speed in m/s made the blade take 1.8 s to cover 0.78 m and called it 0.55
    // m/s. Ignoring this also silently made every lift-based timing wrong.
    const f32 rate = DozerBladeSpec::kLiftSpeed / DozerBladeSpec::kLiftTravel;
    lift_ = std::clamp(lift_ + clamped * rate * fixed_delta_seconds, 0.0f, 1.0f);
    // Moving the lever by hand cancels the float servo: a driver who pulls the
    // blade up does not want it pushed straight back down.
    if (std::abs(clamped) > 1e-3f) float_mode_ = false;
    return before != lift_ && (lift_ == 0.0f || lift_ == 1.0f);
}

f32 DozerBlade::surface_height(const Transform& chassis_transform) const {
    // Sample a few cells along the cutting edge and take the highest, so the blade
    // rides over a ridge instead of being driven under it: the edge is 2.5 m wide
    // and a single centre sample misses the corner of a berm it is about to hit.
    const Vec3 centre = chassis_transform.transform_point(DozerBladeSpec::kBladeRest);
    const Vec3 right = chassis_transform.right();
    f32 highest = terrain_.height_at_world(centre.x, centre.z);
    for (f32 offset : {-1.0f, -0.5f, 0.5f, 1.0f}) {
        const Vec3 sample = centre + right * offset;
        highest = std::max(highest, terrain_.height_at_world(sample.x, sample.z));
    }
    return highest;
}

void DozerBlade::apply_pose(const Transform& chassis_transform) {
    if (body_ == kInvalidBodyId) return;
    Vec3 local = DozerBladeSpec::kBladeRest;
    local.y -= (1.0f - lift_) * DozerBladeSpec::kLiftTravel;
    const Transform pose(chassis_transform.transform_point(local), chassis_transform.rotation);
    // Kinematic with an immediate target: the blade is servo'd by hydraulics that
    // are much stiffer than the machine, so letting Jolt integrate it would only
    // add lag and jitter against the terrain it is holding grade on.
    physics_.set_kinematic_target(body_, pose, 0.0f);
}

BladeCutResult DozerBlade::update(f32 fixed_delta_seconds, const Transform& chassis_transform,
                                  f32 ground_speed) {
    BladeCutResult result;
    if (!(fixed_delta_seconds > 0.0f) || !std::isfinite(fixed_delta_seconds)) return result;
    if (deposit_cooldown_ > 0.0f) deposit_cooldown_ -= fixed_delta_seconds;

    const f32 surface = surface_height(chassis_transform);
    if (float_mode_) {
        // Grade float: hold the last surface, filtered, and let the servo pull the
        // blade down to kFloatDigDepth. The filter is what stops the blade from
        // following every rut it cuts and cutting a staircase out of the ground.
        if (!float_initialised_) {
            float_height_ = surface;
            float_initialised_ = true;
        } else {
            float_height_ += (surface - float_height_) * 0.25f;
        }
        // Where the blade centre sits when the cutting edge is kFloatDigDepth under
        // the float surface. The lift value is the travel fraction that puts it
        // there; clamp to the stops so a float on a hill cannot drive the blade
        // through the hull.
        const f32 wanted_edge = float_height_ - DozerBladeSpec::kFloatDigDepth;
        const f32 wanted_centre = wanted_edge + DozerBladeSpec::kBladeHalfExtents.y;
        const f32 raised_centre =
            chassis_transform.transform_point(DozerBladeSpec::kBladeRest).y;
        const f32 travel = raised_centre - wanted_centre;
        lift_ = std::clamp(1.0f - travel / DozerBladeSpec::kLiftTravel, 0.0f, 1.0f);
        float_initialised_ = true;
        result.floating = true;
    } else {
        float_initialised_ = false;
    }

    apply_pose(chassis_transform);
    result.floating = float_mode_;

    // Where is the cutting edge, and is it under the surface?
    const Transform blade = blade_transform();
    const Vec3 edge = blade.transform_point(
        Vec3(0.0f, -DozerBladeSpec::kBladeHalfExtents.y,
             DozerBladeSpec::kBladeHalfExtents.z * 0.55f));
    const f32 ground = terrain_.height_at_world(edge.x, edge.z);
    const f32 depth = ground - edge.y;
    result.in_soil = depth > 0.0f;
    result.cut_depth = std::max(0.0f, depth);

    // Reserve the width of the cut for the outer corners, so a cut with one corner
    // in a bank still bites.
    f32 bite_width = 0.0f;
    const Vec3 right = blade.right();
    for (f32 offset : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f}) {
        const Vec3 sample = edge + right * (offset * DozerBladeSpec::kBladeHalfExtents.x);
        const f32 sample_ground = terrain_.height_at_world(sample.x, sample.z);
        if (sample_ground - sample.y > 0.0f) bite_width += DozerBladeSpec::kBladeHalfExtents.x / 2.5f;
    }
    result.cut_depth = std::min(result.cut_depth, 0.35f);

    if (result.in_soil && std::abs(ground_speed) > 0.05f) {
        // The swept volume, capped by what the blade can carry. `ground_speed` is
        // signed, so reversing with the blade down does not cut.
        const f32 forward = std::max(0.0f, ground_speed);
        const f32 swept = result.cut_depth * bite_width * forward * fixed_delta_seconds;
        const f32 room = DozerBladeSpec::kCapacityM3 - carried_volume_;
        const f32 taken = std::clamp(std::min(swept, room), 0.0f, DozerBladeSpec::kCapacityM3);
        if (taken > 0.0f) {
            // Take the soil out of the terrain where the blade met it. If the chunk
            // has no loose material there, the cut is into undisturbed ground: dig
            // instead, which is what a dozer does to compacted sand.
            const f32 removed =
                terrain_.extract_loose_volume(edge, kDepositRadius, taken);
            if (removed > 0.0f) {
                const f32 target_depth = removed / (kDepositRadius * kDepositRadius * 3.14159f);
                terrain_.dig(Vec3(edge.x, edge.y, edge.z), kDepositRadius,
                             std::min(0.05f, target_depth));
            } else {
                terrain_.dig(Vec3(edge.x, edge.y, edge.z), kDepositRadius,
                             std::min(0.05f, taken / (kDepositRadius * kDepositRadius * 3.14159f)));
            }
            carried_volume_ += taken;
            result.cut_volume = taken;
        }
        // Push resistance: proportional to how much steel is buried and how far it
        // is being dragged through soil this tick. This is the feedback that makes
        // a deep cut feel heavy instead of free.
        const f32 bite = result.cut_depth * std::max(0.0f, bite_width);
        result.resistance_newtons =
            DozerBladeSpec::kResistancePerM3 * bite * std::max(0.0f, forward) * 0.05f;
        // Cutting shallow, wet ground pulls less: the blade slices rather than
        // compacts it.
        const f32 moisture = terrain_.moisture_at(edge.x, edge.z);
        result.resistance_newtons *= 1.0f - 0.35f * moisture;
    }

    // Shedding. A blade raised above the shed line drops what it is carrying, and
    // a full blade overflows while it is still pushing: a real berm curls over and
    // builds a ridge in front of the machine.
    const bool shed = lift_ >= kShedLift && carried_volume_ > 0.0f;
    const bool overflowing = carried_volume_ >= DozerBladeSpec::kCapacityM3 * 0.999f;
    if ((shed || overflowing) && deposit_cooldown_ <= 0.0f && carried_volume_ > 1e-4f) {
        const Vec3 drop = blade.transform_point(
            Vec3(0.0f, -DozerBladeSpec::kBladeHalfExtents.y * 0.6f,
                 DozerBladeSpec::kBladeHalfExtents.z + 0.35f));
        // The surface under the blade's front face, so the berm is laid on the
        // ground the machine is standing on rather than at the height the edge was
        // at before it was lifted.
        const f32 deposit_height = terrain_.height_at_world(drop.x, drop.z);
        const f32 amount = carried_volume_;
        const TerrainEditResult deposited = terrain_.deposit_payload(
            Vec3(drop.x, deposit_height, drop.z), kDepositRadius, amount,
            terrain_.moisture_at(drop.x, drop.z) > 0.4f ? TerrainMaterial::WetGround
                                                       : TerrainMaterial::LooseGround);
        if (deposited.volume_moved > 0.0f) {
            carried_volume_ = std::max(0.0f, carried_volume_ - deposited.volume_moved);
            result.deposit_volume = deposited.volume_moved;
        }
        deposit_cooldown_ = kDepositInterval;
    }
    result.carried_volume = carried_volume_;
    return result;
}

}  // namespace aether::game
