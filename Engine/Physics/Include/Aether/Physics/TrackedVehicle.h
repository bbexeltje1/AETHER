#pragma once

#include <Aether/Physics/Vehicle.h>

#include <functional>
#include <memory>
#include <vector>

namespace aether {

/// One support roller in a crawler's undercarriage. The belt is represented
/// by the shared Jolt track model; these rollers provide its suspension and
/// distributed ground contacts.
struct TrackedWheelConfig {
    Vec3 attachment{0.0f};
    f32 radius = 0.42f;
    f32 width = 0.48f;
    f32 suspension_min_length = 0.08f;
    f32 suspension_max_length = 0.36f;
    f32 suspension_frequency_hz = 1.2f;
    f32 suspension_damping = 0.85f;
    f32 longitudinal_friction = 2.5f;
    f32 lateral_friction = 1.5f;
};

/// Definition of a Jolt tracked vehicle. Wheel indices are shared by the two
/// track lists and the driven-wheel indices.
struct TrackedVehicleDefinition {
    BodyId chassis = kInvalidBodyId;
    std::vector<TrackedWheelConfig> wheels;
    std::vector<u32> left_track_wheels;
    std::vector<u32> right_track_wheels;
    u32 left_driven_wheel = 0;
    u32 right_driven_wheel = 0;

    f32 engine_max_torque_nm = 2400.0f;
    f32 engine_min_rpm = 700.0f;
    f32 engine_max_rpm = 2200.0f;
    f32 forward_gear_ratio = 4.0f;
    f32 reverse_gear_ratio = -4.0f;
    f32 track_inertia = 100.0f;
    f32 track_angular_damping = 0.55f;
    f32 max_brake_torque_nm = 30000.0f;
    f32 differential_ratio = 6.0f;
    f32 max_pitch_roll_angle_radians = 0.9f;
};

struct TrackedVehicleControls {
    f32 throttle = 0.0f; ///< [-1, 1], negative is reverse.
    f32 steering = 0.0f; ///< [-1, 1], positive turns right.
    f32 brake = 0.0f;    ///< [0, 1].
};

struct TrackedWheelState {
    bool in_contact = false;
    u32 track_side = 0; ///< 0 = left, 1 = right.
    Vec3 contact_position{0.0f};
    Vec3 contact_normal{0.0f, 1.0f, 0.0f};
    Vec3 contact_longitudinal{0.0f, 0.0f, 1.0f};
    /// Track-tread velocity relative to the contacted ground at the contact point.
    Vec3 contact_velocity_world{0.0f};
    f32 normal_force_newtons = 0.0f;
    f32 angular_velocity = 0.0f;
    f32 longitudinal_slip = 0.0f;
    f32 combined_longitudinal_friction = 0.0f;
    f32 combined_lateral_friction = 0.0f;
    f32 longitudinal_impulse = 0.0f;
    f32 radius = 0.0f;
    f32 width = 0.0f;
};

/// Jolt-backed crawler drivetrain. It owns the VehicleConstraint and its step
/// listener, but not the chassis body or PhysicsWorld.
class TrackedVehicle {
public:
    TrackedVehicle(PhysicsWorld& world, const TrackedVehicleDefinition& definition);
    ~TrackedVehicle();

    TrackedVehicle(const TrackedVehicle&) = delete;
    TrackedVehicle& operator=(const TrackedVehicle&) = delete;
    TrackedVehicle(TrackedVehicle&&) = delete;
    TrackedVehicle& operator=(TrackedVehicle&&) = delete;

    bool valid() const;
    BodyId chassis() const;
    void set_controls(const TrackedVehicleControls& controls);
    void set_surface_grip_provider(SurfaceGripProvider provider);
    std::vector<TrackedWheelState> wheel_states() const;
    f32 engine_rpm() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace aether
