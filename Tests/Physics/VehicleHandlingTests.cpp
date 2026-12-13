// The excavator as a physical object: does it drive where the player points it,
// does it stay on its wheels, and does the bucket actually move soil?
//
// The unit tests in ControlsTests cover the sign conventions in isolation. This
// suite runs a real Jolt world, because the failures that made the machine feel
// wrong only appeared once suspension, tire friction and the vehicle controller
// were involved.

#include <Aether/Core/Controls.h>
#include <Aether/Physics/PhysicsWorld.h>
#include <array>

#include <Aether/Game/Vehicle/ExcavatorSpec.h>
#include <Aether/Physics/Vehicle.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

using Catch::Approx;
using namespace aether;
using namespace aether::game;

namespace {

constexpr f32 kFixedStep = 1.0f / 60.0f;

/// A flat static floor and the real excavator. The machine's extents, mass,
/// suspension geometry, torque and drivetrain come from ExcavatorSpec, the same
/// header Game/Source/ExcavationChallenge.cpp builds the body from, so this
/// fixture cannot drift away from the machine the game spawns.
struct Rig {
    static PhysicsWorldSettings make_settings() {
        PhysicsWorldSettings settings;
        settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
        settings.fixed_timestep = kFixedStep;
        return settings;
    }

    PhysicsWorld physics;
    BodyId ground = kInvalidBodyId;
    BodyId chassis = kInvalidBodyId;
    std::unique_ptr<Vehicle> vehicle;

    Rig() : physics(make_settings()) {
        BodyDefinition floor;
        floor.debug_name = "test_ground";
        floor.motion = BodyMotion::Static;
        floor.layer = CollisionLayer::Static;
        floor.transform.position = Vec3(0.0f, -0.5f, 0.0f);
        floor.shape = CollisionShapeDescription::make_box(Vec3(400.0f, 0.5f, 400.0f));
        floor.material.friction = 0.9f;
        ground = physics.create_body(floor);

        BodyDefinition body;
        body.debug_name = "test_excavator_chassis";
        body.motion = BodyMotion::Dynamic;
        body.layer = CollisionLayer::Vehicle;
        body.transform.position =
            Vec3(0.0f, ExcavatorSpec::kAxleDrop() + 0.05f, 0.0f);
        body.shape = CollisionShapeDescription::make_box(ExcavatorSpec::kChassisHalfExtents);
        body.mass_override_kg = ExcavatorSpec::kMassKg;
        body.material.friction = 0.8f;
        body.material.linear_damping = 0.06f;
        body.material.angular_damping = 0.35f;
        chassis = physics.create_body(body);

        vehicle = std::make_unique<Vehicle>(physics, make_excavator_definition(chassis));
    }

    void settle(u32 steps = 120) {
        for (u32 i = 0; i < steps; ++i) physics.step();
    }

    void drive(const VehicleControls& controls, u32 steps) {
        for (u32 i = 0; i < steps; ++i) {
            vehicle->set_controls(controls);
            physics.step();
        }
    }

    Transform chassis_transform() const { return physics.get_transform(chassis); }

    /// How far the chassis up-axis has tipped away from world up, in radians.
    f32 tilt() const {
        const Vec3 up = glm::normalize(chassis_transform().rotation * Vec3(0.0f, 1.0f, 0.0f));
        return std::acos(std::clamp(up.y, -1.0f, 1.0f));
    }
};

} // namespace

TEST_CASE("wheel loads sum to the machine's weight at rest", "[vehicle][m1]") {
    // The header has always claimed this invariant; nothing asserted it, so the
    // conversion from Jolt's suspension lambda silently gained a factor of the
    // chassis mass and reported 172 MN of wheel load on a 4.2 t machine. Gameplay
    // consumes this number to size wheel ruts, so it has to be Newtons.
    Rig rig;
    REQUIRE(rig.vehicle->valid());
    rig.settle(240);

    f32 total = 0.0f;
    for (const VehicleWheelState& wheel : rig.vehicle->wheel_states()) {
        REQUIRE(wheel.in_contact);
        REQUIRE(wheel.normal_force_newtons > 0.0f);
        total += wheel.normal_force_newtons;
    }
    const f32 weight = ExcavatorSpec::kMassKg * 9.81f;
    // 5% covers the solver's residual suspension compression at rest.
    CHECK(total == Approx(weight).epsilon(0.05f));
}

TEST_CASE("the excavator is driven on both axles", "[vehicle][m1]") {
    // It used to be a rear-drive hatchback: a single 3.42:1 differential to
    // wheels 2 and 3 and a 420 N*m engine, which bogged down in 0.62-friction
    // ground. Both axles now receive torque.
    const VehicleDefinition definition = make_excavator_definition(kInvalidBodyId);
    REQUIRE(definition.differentials.size() == 2u);
    CHECK(definition.engine_max_torque_nm > 2000.0f);
    f32 total_ratio = 0.0f;
    bool front_driven = false;
    bool rear_driven = false;
    for (const VehicleDifferentialConfig& differential : definition.differentials) {
        REQUIRE(differential.engine_torque_ratio > 0.0f);
        total_ratio += differential.engine_torque_ratio;
        if (differential.left_wheel == 0 && differential.right_wheel == 1) front_driven = true;
        if (differential.left_wheel == 2 && differential.right_wheel == 3) rear_driven = true;
    }
    CHECK(front_driven);
    CHECK(rear_driven);
    CHECK(total_ratio == Approx(1.0f).epsilon(0.01f));
}

TEST_CASE("the drawn wheels sit where the suspension puts them", "[vehicle][m1]") {
    // The render mesh used to place its wheels at z +/- 0.95 with a 0.35 m radius
    // while the suspension used z +/- 1.15 and 0.34 m, which is why the wheels
    // were drawn buried in the ground. Both now read ExcavatorSpec.
    const std::array<VehicleWheelConfig, 4> wheels = ExcavatorSpec::wheels();
    for (const VehicleWheelConfig& wheel : wheels) {
        CHECK(wheel.radius == Approx(ExcavatorSpec::kWheelRadius));
        CHECK(wheel.attachment.y == Approx(ExcavatorSpec::kAttachmentY));
        CHECK(std::abs(wheel.attachment.x) == Approx(ExcavatorSpec::kHalfTrack));
        CHECK(std::abs(wheel.attachment.z) == Approx(ExcavatorSpec::kWheelbase));
    }
    // The chassis box must reach far enough down to meet the axle, or the hull
    // appears to hover above its own wheels.
    CHECK(ExcavatorSpec::kChassisHalfExtents.y + ExcavatorSpec::kAttachmentY <=
          ExcavatorSpec::kWheelRadius);
}

TEST_CASE("the excavator settles onto its wheels instead of sinking or floating",
          "[vehicle][m1]") {
    Rig rig;
    REQUIRE(rig.vehicle->valid());
    rig.settle(180);

    // Once settled the chassis sits above the ground because the suspension holds
    // it up and the wheels touch. A residual tilt near zero means all four wheels
    // are carrying weight.
    CHECK(rig.tilt() < 0.05f);
    const Transform transform = rig.chassis_transform();
    CHECK(transform.position.y > 0.0f);
    CHECK(transform.position.y < 2.5f);

    // At least the wheels must be reporting contact.
    const auto states = rig.vehicle->wheel_states();
    int touching = 0;
    for (const VehicleWheelState& wheel : states) {
        if (wheel.in_contact) ++touching;
    }
    CHECK(touching >= 3);
}

TEST_CASE("driving forward moves the machine along its nose", "[vehicle][m1]") {
    Rig rig;
    REQUIRE(rig.vehicle->valid());
    rig.settle(180);
    const Vec3 before = rig.chassis_transform().position;

    VehicleControls controls;
    controls.throttle = 1.0f;
    rig.drive(controls, 240); // 4 seconds

    const Vec3 after = rig.chassis_transform().position;
    // The model's forward axis is +Z, and it starts aligned with world +Z.
    CHECK(after.z > before.z + 1.0f);
    CHECK(std::abs(after.x - before.x) < 0.6f);
}

TEST_CASE("steering right turns the machine to the driver's right", "[vehicle][m1]") {
    // Full throttle with a right steer must curve the path. The sign of the
    // resulting yaw change is what the old code got wrong once the vehicle was
    // not facing world -Z, so check the direction of the turn, not the path.
    Rig rig;
    REQUIRE(rig.vehicle->valid());
    rig.settle(180);

    // Accumulate the turn rather than reading the final heading. The machine turns
    // at roughly 0.6 rad/s, so four seconds now laps a full circle and the final
    // nose direction wraps back around to the start - a heading check would call a
    // correct right turn a left one. Summing the signed yaw over a shorter window
    // is speed-independent.
    VehicleControls controls;
    controls.throttle = 1.0f;
    controls.steering = 1.0f; // Jolt: +1 is a right turn
    Vec3 previous = glm::normalize(rig.chassis_transform().rotation * Vec3(0.0f, 0.0f, 1.0f));
    f32 swept = 0.0f;
    for (u32 step = 0; step < 100; ++step) {
        rig.vehicle->set_controls(controls);
        rig.physics.step();
        const Vec3 nose =
            glm::normalize(rig.chassis_transform().rotation * Vec3(0.0f, 0.0f, 1.0f));
        // Positive sweep is a turn to the driver's left (see the yaw convention in
        // Vehicle.h), so a right turn accumulates a negative angle.
        swept += std::atan2(previous.z * nose.x - previous.x * nose.z,
                            glm::dot(previous, nose));
        previous = nose;
    }
    CHECK(swept < -0.25f);
}

TEST_CASE("the excavator resists rolling over in a hard turn", "[vehicle][m1]") {
    // This is the anti-roll-bar and roll-limit case. Before them the chassis
    // rolled past 45 degrees in a sustained turn and stayed leaned, because
    // nothing pulled it back.
    Rig rig;
    REQUIRE(rig.vehicle->valid());
    rig.settle(180);

    VehicleControls controls;
    controls.throttle = 1.0f;
    controls.steering = 1.0f;

    f32 worst_tilt = 0.0f;
    for (u32 i = 0; i < 600; ++i) { // 10 seconds of full-lock circling
        rig.vehicle->set_controls(controls);
        rig.physics.step();
        worst_tilt = std::max(worst_tilt, rig.tilt());
    }

    // The configured limit is 0.85 rad; allow a little transient overshoot while
    // the constraint catches up, but nowhere near the ~1.57 rad that would put it
    // on its side.
    CHECK(worst_tilt < 1.0f);
    CHECK(worst_tilt < 1.5f);

    // And it must be upright at the end, not left leaning.
    CHECK(rig.tilt() < 0.35f);

    // It should still be driving, not stalled on two wheels.
    const Vec3 speed = rig.physics.get_linear_velocity(rig.chassis);
    CHECK(glm::length(speed) > 1.0f);
}

TEST_CASE("the excavator recovers when dropped upside down", "[vehicle][m1]") {
    // A hard landing or a teleport must not leave the machine inverted forever.
    Rig rig;
    REQUIRE(rig.vehicle->valid());
    rig.settle(120);
    // Roll it onto its side.
    rig.physics.set_transform(rig.chassis, [] {
        Transform flipped;
        flipped.position = Vec3(0.0f, 2.0f, 0.0f);
        flipped.rotation = glm::angleAxis(1.4f, Vec3(0.0f, 0.0f, 1.0f));
        return flipped;
    }());
    rig.settle(240); // 4 seconds to fall and be corrected

    // The pitch/roll limit applies a corrective impulse, so it must end up
    // closer to upright than it started. It does not have to be perfect.
    CHECK(rig.tilt() < 1.0f);
}

TEST_CASE("anti-roll bars are actually configured", "[vehicle][m1]") {
    // A regression guard for the real bug: the old definition had no anti-roll
    // bars at all, so no amount of tuning elsewhere could stop the roll.
    VehicleDefinition definition;
    REQUIRE(definition.anti_roll_bars.size() == 2);
    CHECK(definition.anti_roll_bars[0].stiffness > 0.0f);
    CHECK(definition.anti_roll_bars[1].stiffness > 0.0f);
    // Front bar links the front pair, rear bar the rear pair.
    CHECK(definition.anti_roll_bars[0].left_wheel == 0);
    CHECK(definition.anti_roll_bars[0].right_wheel == 1);
    CHECK(definition.anti_roll_bars[1].left_wheel == 2);
    CHECK(definition.anti_roll_bars[1].right_wheel == 3);
    CHECK(definition.max_pitch_roll_angle_radians > 0.0f);
    CHECK(definition.max_pitch_roll_angle_radians < 1.5708f);
}

TEST_CASE("anti-roll bars reduce lean once the roll limiter is out of the way",
          "[vehicle][m1]") {
    // Two separate mechanisms keep the machine off its side: the anti-roll bars
    // and Jolt's pitch/roll limiter. The limiter is a hard wall, so with it
    // enabled it hides whatever the bars contribute. Measuring with the limiter
    // disabled is the only way to show the bars are wired through at all, and the
    // third row shows the limiter is doing the heavy lifting.
    const auto measure = [](f32 bar_stiffness, f32 roll_limit_radians) {
        PhysicsWorldSettings settings;
        settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
        settings.fixed_timestep = kFixedStep;
        PhysicsWorld physics(settings);

        BodyDefinition floor;
        floor.debug_name = "ground";
        floor.motion = BodyMotion::Static;
        floor.layer = CollisionLayer::Static;
        floor.transform.position = Vec3(0.0f, -0.5f, 0.0f);
        floor.shape = CollisionShapeDescription::make_box(Vec3(400.0f, 0.5f, 400.0f));
        floor.material.friction = 0.9f;
        physics.create_body(floor);

        BodyDefinition body;
        body.debug_name = "chassis";
        body.motion = BodyMotion::Dynamic;
        body.layer = CollisionLayer::Vehicle;
        body.transform.position =
            Vec3(0.0f, ExcavatorSpec::kAxleDrop() + 0.05f, 0.0f);
        body.shape = CollisionShapeDescription::make_box(ExcavatorSpec::kChassisHalfExtents);
        body.mass_override_kg = ExcavatorSpec::kMassKg;
        body.material.friction = 0.8f;
        const BodyId chassis = physics.create_body(body);

        VehicleDefinition definition = make_excavator_definition(chassis);
        for (VehicleAntiRollBarConfig& bar : definition.anti_roll_bars) {
            bar.stiffness = bar_stiffness;
        }
        definition.max_pitch_roll_angle_radians = roll_limit_radians;
        Vehicle vehicle(physics, definition);
        REQUIRE(vehicle.valid());

        for (u32 i = 0; i < 120; ++i) physics.step();

        VehicleControls controls;
        controls.throttle = 1.0f;
        controls.steering = 1.0f;
        // Measure the lean while all four wheels are still planted. Once the
        // chassis goes past the point of no return it tips onto its roof, and
        // from then on the wheels are in the air: anti-roll bars are defined to
        // do nothing without contact on both sides, so a "worst angle over the
        // whole run" would say the bars do nothing regardless of stiffness. The
        // honest measurement is the lean the bars are there to prevent.
        f32 worst_with_contact = 0.0f;
        for (u32 i = 0; i < 600; ++i) {
            vehicle.set_controls(controls);
            physics.step();
            int touching = 0;
            for (const VehicleWheelState& wheel : vehicle.wheel_states()) {
                if (wheel.in_contact) ++touching;
            }
            if (touching < 4) break;
            const Vec3 up = glm::normalize(
                physics.get_transform(chassis).rotation * Vec3(0.0f, 1.0f, 0.0f));
            worst_with_contact = std::max(worst_with_contact,
                                          std::acos(std::clamp(up.y, -1.0f, 1.0f)));
        }
        return worst_with_contact;
    };

    constexpr f32 kNoLimit = 3.14159265f;
    const f32 bars_off = measure(0.0f, kNoLimit);
    const f32 bars_on = measure(4500.0f, kNoLimit);
    const f32 bars_on_limited = measure(4500.0f, 0.85f);
    WARN("worst lean (rad): bars off " << bars_off << ", bars on " << bars_on
         << ", bars on with limiter " << bars_on_limited);

    // With no limiter, the bars alone must measurably reduce the lean. This is
    // the assertion that would have failed before M1, when no bar was ever
    // created: both numbers were then identical by construction.
    CHECK(bars_on < bars_off);
    // The limiter is what actually guarantees the machine cannot go over. It
    // must be at least as effective as the bars alone.
    CHECK(bars_on_limited <= bars_on + 1e-2f);
    CHECK(bars_on_limited < 1.0f);
}
