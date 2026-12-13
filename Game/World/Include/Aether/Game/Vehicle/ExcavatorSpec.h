#pragma once
// AETHER: OUTPOST -- the excavator, described once.
//
// The machine's collision box, its suspension geometry and its render mesh used
// to be three independent sets of literals living in three files, and they had
// drifted: the collider was 2.0 x 1.3 x 3.2 m with wheels at z +/- 1.15, the
// drawn wheels sat at z +/- 0.95 with a 0.35 m radius, and the box body was
// 0.10 m shorter than the collider. The result was a machine whose wheels were
// visibly buried in the ground and whose hull floated clear of them.
//
// This header is the single source of truth. The game builds the Jolt body, the
// VehicleDefinition and the mesh from these numbers, and Tests/Physics
// /VehicleHandlingTests uses the same constants, so a change cannot silently
// desynchronise geometry from simulation again.

#include <Aether/Core/Math.h>
#include <Aether/Physics/Vehicle.h>

#include <array>

namespace aether::game {

struct ExcavatorSpec {
    /// Half extents of the chassis collision box. The render body is built from
    /// these too, so the hull you see is the hull that collides.
    ///
    /// The width is deliberately narrower than the track (see kHalfTrack): a hull
    /// wider than its own axles swallows the wheels, which is exactly what the old
    /// 1.05 m half-width did against a 0.92 m half-track - the wheels were drawn
    /// as thin slivers inside the body and the machine looked like it was sliding
    /// on its belly. The stance is also what keeps it upright now that the centre
    /// of mass is fixed at the box centre.
    static constexpr Vec3 kChassisHalfExtents{0.68f, 0.55f, 1.60f};
    /// Body mass. A 3.2 m tracked/ wheeled machine with a 55 kg bucket is about
    /// four tonnes; at the old 900 kg it was a car, and every ground-contact force
    /// (wheel load, rut depth, soil resistance) was scaled wrong.
    static constexpr f32 kMassKg = 4200.0f;
    /// Torque at the crank. Enough to climb a 30% grade at part throttle while
    /// pushing a bucket through loose ground.
    static constexpr f32 kEngineTorqueNm = 3200.0f;
    /// Wheel radius and half track / wheelbase, shared by the mesh and the
    /// suspension. `attachment_y` is relative to the chassis centre.
    static constexpr f32 kWheelRadius = 0.42f;
    static constexpr f32 kWheelWidth = 0.34f;
    static constexpr f32 kHalfTrack = 0.92f;   ///< x offset of each wheel plane
    static constexpr f32 kWheelbase = 1.28f;   ///< z offset, front and rear
    static constexpr f32 kAttachmentY = -0.20f;
    static constexpr f32 kSuspensionMin = 0.10f;
    static constexpr f32 kSuspensionMax = 0.34f;

    /// The four wheels in the order Jolt expects: 0 front-left, 1 front-right,
    /// 2 rear-left, 3 rear-right.
    static std::array<VehicleWheelConfig, 4> wheels() {
        std::array<VehicleWheelConfig, 4> out{};
        const f32 xs[4] = {-kHalfTrack, kHalfTrack, -kHalfTrack, kHalfTrack};
        const f32 zs[4] = {kWheelbase, kWheelbase, -kWheelbase, -kWheelbase};
        for (int i = 0; i < 4; ++i) {
            VehicleWheelConfig& wheel = out[static_cast<usize>(i)];
            wheel.attachment = Vec3(xs[i], kAttachmentY, zs[i]);
            wheel.radius = kWheelRadius;
            wheel.width = kWheelWidth;
            wheel.suspension_min_length = kSuspensionMin;
            wheel.suspension_max_length = kSuspensionMax;
            // Ride frequency, not stiffness. A heavy machine rides at roughly
            // 1 Hz; raising it "to stop the hull bottoming out" is the wrong
            // instinct and actively dangerous, because a stiffer spring pushes the
            // body up harder than the roll limiter can catch. At 1.55 Hz this
            // 4.2 t hull rocked onto the limiter in a hard turn and stayed leaned
            // at 0.85 rad with the wheels barely loaded. At 1.05 Hz it leans a
            // couple of degrees and keeps all four wheels down.
            wheel.suspension_frequency_hz = 1.05f;
            wheel.suspension_damping = 0.72f;
            wheel.longitudinal_friction = 1.15f;
            wheel.lateral_friction = 1.0f;
            wheel.max_brake_torque_nm = 6000.0f;
            // Front wheels steer; the rear pair does not. A machine this size
            // turns about its centre, so the rear needs no steer angle but does
            // need a handbrake that can actually hold it on a slope.
            wheel.max_steer_angle_radians = i < 2 ? 0.62f : 0.0f;
            wheel.max_handbrake_torque_nm = 6000.0f;
        }
        return out;
    }

    /// Both axles driven, evenly. The old definition drove the rear axle only,
    /// through a 3.42:1 differential, which on loose ground meant the front
    /// wheels did nothing but steer and the machine bogged down.
    static std::vector<VehicleDifferentialConfig> differentials() {
        return {VehicleDifferentialConfig{0, 1, 3.42f, 0.5f},
                VehicleDifferentialConfig{2, 3, 3.42f, 0.5f}};
    }

    static std::array<VehicleAntiRollBarConfig, 2> anti_roll_bars() {
        // Stiff bars: a tall, narrow hull on soft springs rolls onto two wheels in
        // a turn and then stays there. Scaled up with the mass.
        return {VehicleAntiRollBarConfig{0, 1, 26000.0f},
                VehicleAntiRollBarConfig{2, 3, 22000.0f}};
    }

    /// How far below the chassis centre the bottom of the wheels sits when the
    /// suspension is at full droop. Used to place the hull at spawn and to draw
    /// the wheels where the suspension actually puts them.
    static constexpr f32 kAxleDrop() {
        return kWheelRadius + kSuspensionMax + (-kAttachmentY);
    }
};

/// The excavator's digging arm, in chassis-local space.
///
/// The hinge, the bucket's rest pose and the bucket's own box all live here for
/// the same reason the wheels do: the mount used to be four literals in the game
/// executable that were only correct for one particular hull size. When the hull
/// grew, the hinge ended up buried inside it and the machine could not dig.
struct ExcavatorArmSpec {
    /// Hinge point on the hull, just outside the front face.
    static constexpr Vec3 kHinge{0.0f, -0.12f, ExcavatorSpec::kChassisHalfExtents.z + 0.15f};
    /// Bucket body centre at rest.
    static constexpr Vec3 kBucketRest{0.0f, -0.16f, ExcavatorSpec::kChassisHalfExtents.z + 1.25f};
    /// Bucket collision box and matching render box.
    static constexpr Vec3 kBucketHalfExtents{0.62f, 0.28f, 0.78f};
    /// Cutting edge, in the bucket's own space.
    static constexpr Vec3 kCuttingEdgeLocal{0.0f, -0.22f, 0.72f};
    /// The lip along the cutting edge, in the bucket's own space.
    static constexpr Vec3 kLipLocal{0.0f, -0.20f, 0.78f};
    /// Hinge torque. The bucket is ~55 kg on a metre of leverage, and loose soil
    /// pushes back, so it needs well over its own weight to bite.
    static constexpr f32 kHingeTorqueNm = 2600.0f;
};

/// A VehicleDefinition for the excavator, with every physical property filled in.
inline VehicleDefinition make_excavator_definition(BodyId chassis) {
    VehicleDefinition definition;
    definition.chassis = chassis;
    definition.wheels = ExcavatorSpec::wheels();
    definition.anti_roll_bars = ExcavatorSpec::anti_roll_bars();
    definition.engine_max_torque_nm = ExcavatorSpec::kEngineTorqueNm;
    definition.differentials = ExcavatorSpec::differentials();
    definition.max_pitch_roll_angle_radians = 0.85f;
    return definition;
}

} // namespace aether::game
