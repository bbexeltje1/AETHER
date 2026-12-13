#pragma once

#include <Aether/Game/Terrain/TerrainPhysicsSync.h>
#include <Aether/Game/Vehicle/ExcavatorSpec.h>

namespace aether::game {

/// What the blade is doing to the ground this tick.
struct BladeCutResult {
    /// Soil shoved forward into the carried berm, m^3.
    f32 cut_volume = 0.0f;
    /// Soil dropped behind when the blade is lifted or the berm overflows, m^3.
    f32 deposit_volume = 0.0f;
    /// Berm currently carried on the blade, m^3.
    f32 carried_volume = 0.0f;
    /// Extra push force the soil resists with, in newtons.
    f32 resistance_newtons = 0.0f;
    /// True when the cutting edge is under the surface this tick.
    bool in_soil = false;
    /// Depth of cut at the blade centre, metres (0 when it is clear of the ground).
    f32 cut_depth = 0.0f;
    /// True while grade float is holding the blade against the surface.
    bool floating = false;
};

/// A heavy dozer blade on push arms, hung off a vehicle chassis.
///
/// The blade is a kinematic proxy rather than a dynamic body: the hydraulics are
/// stiff enough that a simulated linkage would only add jitter, and a kinematic
/// body lets the blade hold a commanded height exactly, which is what "grade"
/// means. It is a first-class Jolt body, though, so soil, clumps and free bodies
/// still collide with the steel.
///
/// Cutting is done against the terrain height field the same way the bucket does
/// it, and the soil goes into a carried berm that is dropped where the driver
/// leaves it. Feedback into the vehicle is force only - `resistance_newtons` is
/// the caller's to apply - so the blade never writes into physics it does not own.
class DozerBlade {
public:
    DozerBlade(PhysicsWorld& physics, Terrain& terrain, TerrainPhysicsSync& terrain_sync,
               BodyId chassis_body, const Transform& chassis_transform);
    ~DozerBlade();
    DozerBlade(const DozerBlade&) = delete;
    DozerBlade& operator=(const DozerBlade&) = delete;

    bool valid() const { return body_ != kInvalidBodyId; }
    BodyId body() const { return body_; }

    /// Blade centre with lift applied, in world space. This is what a renderer
    /// draws, and what the push arms should be drawn between.
    Transform blade_transform() const;
    /// Push arm attachment on each side of the hull, in world space.
    Vec3 arm_root(u32 side) const;

    /// 0 = fully lowered, 1 = fully raised.
    f32 lift() const { return lift_; }
    bool floating() const { return float_mode_; }
    f32 carried_volume() const { return carried_volume_; }

    /// Raises or lowers continuously. `direction` is clamped to [-1, 1].
    /// Returns true if the lift stopped at a stop this call.
    bool command_lift(f32 direction, f32 fixed_delta_seconds);
    /// Grade float: the blade servo's to `kFloatDigDepth` under the surface it
    /// passes over instead of holding a fixed height. Off = hold the commanded lift.
    void set_float(bool enabled) { float_mode_ = enabled; }

    /// Drives the blade each fixed tick. The chassis pose is passed in rather than
    /// read back from physics so the blade and the drawn machine cannot disagree
    /// by a substep. `ground_speed` is the machine's forward speed, used to size
    /// the cut.
    BladeCutResult update(f32 fixed_delta_seconds, const Transform& chassis_transform,
                          f32 ground_speed);

private:
    void apply_pose(const Transform& chassis_transform);
    f32 surface_height(const Transform& chassis_transform) const;

    PhysicsWorld& physics_;
    Terrain& terrain_;
    TerrainPhysicsSync& terrain_sync_;
    BodyId chassis_body_ = kInvalidBodyId;
    BodyId body_ = kInvalidBodyId;
    f32 lift_ = 1.0f;
    bool float_mode_ = false;
    f32 carried_volume_ = 0.0f;
    /// Grade float holds the recent surface rather than every bump, or the blade
    /// would cut a staircase.
    f32 float_height_ = 0.0f;
    bool float_initialised_ = false;
    f32 last_lift_ = 1.0f;
    f32 deposit_cooldown_ = 0.0f;
    u32 deposit_budget_ = 0;
    f32 residual_volume_ = 0.0f;
};

}  // namespace aether::game
