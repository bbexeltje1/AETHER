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
    /// Half extents of the box the *physics* uses for the hull.
    ///
    /// This is deliberately shorter and flatter than the drawn hull above. A hull
    /// box is a rigid 3.2 m lever with its top 0.15 m above the axle, so on any
    /// grade its leading top corner digs into the ground long before the wheels
    /// run out of travel: at 20 degrees the corner is 0.55 m higher than the
    /// axle line, against 0.15 m of clearance. When that corner catches, the
    /// solver resolves a horizontal contact by pushing the whole machine up -
    /// which is the "jumping around" the machine did at every pad edge, and why
    /// it would not turn left and right evenly once its wheels finally had grip.
    /// The shorter box keeps the drawn machine exactly as it is and leaves the
    /// ground work to the suspension, which is what it is for.
    static constexpr Vec3 kHullHalfExtents{0.68f, 0.45f, 1.40f};
    /// Body mass. A 3.2 m tracked/ wheeled machine with a 55 kg bucket is about
    /// four tonnes; at the old 900 kg it was a car, and every ground-contact force
    /// (wheel load, rut depth, soil resistance) was scaled wrong.
    static constexpr f32 kMassKg = 5200.0f;
    /// Torque at the crank. Enough to climb a 30% grade at part throttle while
    /// pushing a bucket through loose ground.
    static constexpr f32 kEngineTorqueNm = 4800.0f;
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
            // Traction. A dozer that spins on 0.62-friction sand cannot push
            // anything, and a 4.2 t machine with 1.15 of longitudinal friction
            // broke away under its own blade load. The Jolt config friction and
            // the terrain's coefficient combine, so 1.55 here against 0.62 sand
            // gives a usable bite without turning the machine into a train.
            wheel.longitudinal_friction = 1.55f;
            wheel.lateral_friction = 1.25f;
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

/// The dozer blade and its push arms, in chassis-local space.
///
/// The machine is a bulldozer first and a loader second: the blade is the heavy
/// front attachment, on arms that run from the hull sides down to the mouldboard.
/// Like the wheels and the arm, the numbers live here so the render mesh, the
/// collision proxy and the physics controller cannot drift apart.
struct DozerBladeSpec {
    /// Blade centre, in chassis space, with the blade raised to its travel stop.
    /// -Y here is "fully lowered".
    ///
    /// It sits *ahead of the loader bucket*, not beside it: both attachments hang
    /// off the same end of the machine, and a blade whose box overlapped the
    /// bucket's box wedged the hinge against a body that never yields. The bucket
    /// stopped moving (0.02 m of travel instead of half a metre) and the hinge
    /// motor, still commanding, reacted against the hull as a steady yaw torque -
    /// so the machine also stopped steering. The bucket's rest box reaches 2.85 +
    /// 0.78 = 3.63 m forward, so the blade's back face has to start beyond that;
    /// 2.35 m of arm clears it by 0.16 m and is not a number to shave.
    static constexpr Vec3 kBladeRest{0.0f, -0.16f, ExcavatorSpec::kChassisHalfExtents.z + 2.35f};
    /// Blade box half extents: 2.5 m wide, 0.75 m tall, 0.22 m deep.
    static constexpr Vec3 kBladeHalfExtents{1.25f, 0.38f, 0.16f};
    /// Blade travel, metres. The lower stop puts the cutting edge just under the
    /// surface the wheels stand on; the upper stop clears a spoil heap.
    static constexpr f32 kLiftTravel = 0.78f;
    /// Vertical speed of the blade, m/s. A real dozer's hydraulics are not fast;
    /// 0.55 m/s means "lower, watch it bite, carry on" rather than a snap.
    static constexpr f32 kLiftSpeed = 0.55f;
    /// Where each push arm attaches to the hull, in chassis space.
    static constexpr f32 kArmHalfTrack = 0.72f;
    static constexpr f32 kArmRootY = -0.30f;
    /// A full blade takes a 2.5 m x 0.25 m cut: about 0.6 m^3 of sand.
    static constexpr f32 kCapacityM3 = 0.6f;
    /// Grade float: the blade is servo'd to sit this far *below* the ground
    /// surface, which is what a float/grade control does - it holds the blade
    /// against the ground instead of letting it dig or climb.
    static constexpr f32 kFloatDigDepth = 0.04f;
    /// Push resistance while cutting, newtons per cubic metre of soil per second
    /// per metre of cut. Sized so a full-width, full-depth cut at 2 m/s pulls
    /// roughly 15 kN against a 22 kN tractive budget: heavy, but it still moves.
    static constexpr f32 kResistancePerM3 = 26000.0f;
};

/// A VehicleDefinition for the excavator, with every physical property filled in.
inline VehicleDefinition make_excavator_definition(BodyId chassis) {
    VehicleDefinition definition;
    definition.chassis = chassis;
    definition.wheels = ExcavatorSpec::wheels();
    definition.anti_roll_bars = ExcavatorSpec::anti_roll_bars();
    definition.engine_max_torque_nm = ExcavatorSpec::kEngineTorqueNm;
    // A working machine drivetrain, not a car one.
    //
    // Jolt's defaults are a 1000-6000 RPM petrol engine behind a 2.66/1.78/1.30/
    // 1.00/0.74 gearbox. Through the 3.42 diffs and 0.34 m wheels that is a
    // theoretical 29 km/h, and the machine really did reach 27 km/h on the pad -
    // fast enough that the 21 degree shoulder at the pad edge acted as a ramp and
    // threw 5.2 t of steel into the air for 84 frames. Nothing about a dozer is
    // supposed to travel at that speed.
    //
    // The diesel idles at 800 and is governed at 2200 RPM, and the transmission is
    // a single-speed working reduction: 4:1 through the 3.42 diffs, a 13.7:1
    // overall drive, with no overdrive anywhere. Road speed is
    // RPM / gear / diff * 2*pi*radius / 60, so the mechanical top speed is 17 km/h
    // -- first-gear working speed, not road speed, and it is reached in about a
    // second. The engine still loads: it makes 4800 N*m at the crank, so it pulls
    // the machine up the pad shoulder instead of being thrown off it.
    //
    // Both the ratio and the gear *count* matter. Jolt's car box (2.66/1.78/1.30/
    // 1.00/0.74, 6000 RPM) is what gave the machine its 100 km/h and made every
    // pad edge a ramp. A slow-shifting multi-speed box is the other failure: it
    // spends the first second and a half of any manoeuvre shifting, and the
    // handling tests (and the driver) feel that dead time as a machine that will
    // not turn and barely leans onto its anti-roll bars. One gear is what a
    // hydrostatic drive of this size actually has, and it keeps the steering rate
    // (-0.39 rad swept in two seconds) and the lean (0.039 rad on no bars against
    // 0.002 on bars) where VehicleHandlingTests expects them.
    definition.engine_min_rpm = 800.0f;
    definition.engine_max_rpm = 2200.0f;
    definition.forward_gear_ratios = {4.0f};
    definition.differentials = ExcavatorSpec::differentials();
    definition.max_pitch_roll_angle_radians = 0.85f;
    return definition;
}

} // namespace aether::game
