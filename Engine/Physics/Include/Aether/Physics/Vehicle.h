#pragma once

#include <Aether/Physics/PhysicsWorld.h>

#include <array>
#include <vector>
#include <functional>
#include <memory>

namespace aether {

/// Four-wheel vehicle built on the PhysicsWorld's Jolt VehicleConstraint.
/// Jolt remains an implementation detail: game code sees only AETHER types.
struct VehicleWheelConfig {
    Vec3 attachment{0.0f};
    f32 radius = 0.34f;
    f32 width = 0.22f;
    f32 suspension_min_length = 0.12f;
    f32 suspension_max_length = 0.48f;
    f32 suspension_frequency_hz = 1.8f;
    f32 suspension_damping = 0.65f;
    f32 longitudinal_friction = 1.0f;
    f32 lateral_friction = 1.0f;
    f32 max_brake_torque_nm = 1800.0f;
    f32 max_handbrake_torque_nm = 0.0f;
    f32 max_steer_angle_radians = 0.0f;
};

/// An anti-roll bar linking two wheels. Jolt applies an impulse proportional to
/// the difference in suspension length, which resists body roll in a corner
/// without stiffening the springs in a straight line.
struct VehicleAntiRollBarConfig {
    int left_wheel = 0;
    int right_wheel = 1;
    f32 stiffness = 1000.0f; ///< N/m. 0 disables it.
};

/// One driven axle. Jolt calls these differentials; a four-wheel-drive machine
/// simply lists both axles, and a torque bias is expressed through the ratio.
struct VehicleDifferentialConfig {
    int left_wheel = 0;
    int right_wheel = 1;
    f32 differential_ratio = 3.42f;
    /// Share of the engine torque that reaches this axle, 0..1.
    f32 engine_torque_ratio = 1.0f;
};

struct VehicleDefinition {
    BodyId chassis = kInvalidBodyId;
    /// Engine speed band, RPM. Jolt defaults to a 1000-6000 RPM petrol engine with
    /// a car gearbox; that is where a heavy machine's absurd top speed came from.
    /// Road speed is `RPM / gear_ratio / differential_ratio * 2*pi*radius / 60`, so
    /// at 6000 RPM in top gear a 0.34 m wheel covers 27 km/h - and a 5.2 t machine
    /// arriving at a shoulder at that speed leaves the ground. A working machine has
    /// a low-revving diesel and a working-gear transmission; see ExcavatorSpec.
    f32 engine_min_rpm = 1000.0f;
    f32 engine_max_rpm = 6000.0f;
    /// Gear ratios, first gear first. An empty list keeps Jolt's car gearbox.
    std::vector<f32> forward_gear_ratios;
    /// Engine torque at the crank, in N*m.
    ///
    /// This used to be a hard-coded 420 N*m inside PhysicsWorld::Vehicle, which is
    /// a hatchback figure: on a 900 kg machine in loose ground (friction 0.62) it
    /// could barely start moving, and the only driven axle was the rear one. A
    /// working machine needs roughly an order of magnitude more, and needs it on
    /// every wheel that is on the ground.
    f32 engine_max_torque_nm = 420.0f;
    /// Axles that receive engine torque. Empty means the historical single rear
    /// axle, so a definition that does not set this keeps the old behaviour.
    std::vector<VehicleDifferentialConfig> differentials;
    std::array<VehicleWheelConfig, 4> wheels{{
        {{-0.82f, -0.28f,  1.15f}, 0.34f, 0.22f, 0.12f, 0.48f, 1.8f, 0.65f, 1.0f, 1.0f, 1800.0f, 0.0f, 0.55f},
        {{ 0.82f, -0.28f,  1.15f}, 0.34f, 0.22f, 0.12f, 0.48f, 1.8f, 0.65f, 1.0f, 1.0f, 1800.0f, 0.0f, 0.55f},
        {{-0.82f, -0.28f, -1.15f}, 0.34f, 0.22f, 0.12f, 0.48f, 1.8f, 0.65f, 1.0f, 1.0f, 1800.0f, 3500.0f, 0.0f},
        {{ 0.82f, -0.28f, -1.15f}, 0.34f, 0.22f, 0.12f, 0.48f, 1.8f, 0.65f, 1.0f, 1.0f, 1800.0f, 3500.0f, 0.0f}
    }};
    /// Both axles are braced. Without any anti-roll bar the chassis rolled onto
    /// two wheels in a turn and then stayed there: nothing pulled it back, and
    /// only the wheels' own contact forces resisted.
    std::array<VehicleAntiRollBarConfig, 2> anti_roll_bars{{
        {0, 1, 4500.0f}, // front axle
        {2, 3, 4000.0f}, // rear axle
    }};
    /// Maximum pitch/roll before the vehicle is held upright. Jolt applies a
    /// corrective impulse beyond this angle, so a bad landing tips back onto its
    /// wheels instead of finishing the roll. A quarter turn (90 degrees) would be
    /// fully inverted; this keeps it well short of that while still allowing a
    /// visible lean on a side slope.
    f32 max_pitch_roll_angle_radians = 0.85f; // ~49 degrees
};

/// Per-contact grip multiplier supplied by the game/world layer. Values multiply
/// the tire's authored friction curve and the contacted body's friction.
struct SurfaceGrip {
    f32 longitudinal = 1.0f;
    f32 lateral = 1.0f;
};

using SurfaceGripProvider = std::function<SurfaceGrip(const Vec3& contact_position,
                                                       u32 wheel_index)>;

struct VehicleControls {
    f32 throttle = 0.0f; ///< [-1,1], negative requests reverse on automatic transmission
    /// [-1,1], positive steers to the driver's right.
    ///
    /// Verified by simulation, not by reading Jolt: Jolt's controller stores this
    /// as `mRightInput` and applies `SetSteerAngle(-mRightInput * max)`, but the
    /// wheel's own forward axis is mirrored, so the two negations cancel and the
    /// vehicle turns right for a positive value. Tests/Physics/VehicleHandlingTests
    /// pins the observed behaviour so a future Jolt bump cannot flip it silently.
    f32 steering = 0.0f;
    f32 brake = 0.0f;    ///< [0,1]
    f32 handbrake = 0.0f;///< [0,1]
};

struct VehicleWheelState {
    bool in_contact = false;
    f32 suspension_length = 0.0f;
    f32 angular_velocity = 0.0f;
    f32 longitudinal_slip = 0.0f;
    f32 lateral_slip = 0.0f;
    f32 longitudinal_friction = 0.0f;
    f32 lateral_friction = 0.0f;
    /// Jolt's raw suspension constraint impulse (`GetSuspensionLambda()`). It is
    /// not a force; divide by the timestep to get one (see
    /// `normal_force_newtons`). Kept for physics debugging.
    f32 normal_impulse = 0.0f;
    /// The wheel's load on the ground in Newtons: lambda / dt. At rest the four
    /// values sum to mass * gravity, which is what
    /// Tests/Physics/VehicleHandlingTests pins. `normal_impulse` scaled by the
    /// chassis mass as well - so a 4.2 t machine reported 172 MN of wheel load.
    f32 normal_force_newtons = 0.0f;
    f32 longitudinal_impulse = 0.0f;
    Vec3 contact_longitudinal{0.0f};
    Vec3 contact_position{0.0f};
};

/// Lifetime: keep the chassis body alive for the lifetime of this object, and
/// destroy the vehicle before destroying its PhysicsWorld.
class Vehicle {
public:
    Vehicle(PhysicsWorld& world, const VehicleDefinition& definition);
    ~Vehicle();
    Vehicle(const Vehicle&) = delete;
    Vehicle& operator=(const Vehicle&) = delete;
    Vehicle(Vehicle&&) = delete;
    Vehicle& operator=(Vehicle&&) = delete;

    bool valid() const;
    /// Optional material lookup; empty restores Jolt's body/tire friction combine.
    /// Called once per contacting wheel during simulation, so callbacks should be
    /// deterministic, allocation-free, and safe for the physics thread. Set or
    /// replace the provider only while the world is not stepping.
    void set_surface_grip_provider(SurfaceGripProvider provider);
    void set_controls(const VehicleControls& controls);
    std::array<VehicleWheelState, 4> wheel_states() const;
    BodyId chassis() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace aether
