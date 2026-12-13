#include <Aether/Physics/TrackedVehicle.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>

using Catch::Approx;
using namespace aether;

namespace {

PhysicsWorldSettings crawler_world_settings() {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    settings.fixed_timestep = 1.0f / 60.0f;
    return settings;
}

TrackedVehicleDefinition test_tracked_definition(BodyId chassis) {
    TrackedVehicleDefinition definition;
    definition.chassis = chassis;
    definition.engine_max_torque_nm = 3200.0f;
    definition.engine_min_rpm = 650.0f;
    definition.engine_max_rpm = 2200.0f;
    definition.forward_gear_ratio = 4.0f;
    definition.reverse_gear_ratio = -4.0f;
    definition.differential_ratio = 6.0f;
    definition.track_inertia = 90.0f;
    definition.max_brake_torque_nm = 24000.0f;

    constexpr std::array<f32, 3> positions{-1.15f, 0.0f, 1.15f};
    for (u32 side = 0; side < 2; ++side) {
        for (usize i = 0; i < positions.size(); ++i) {
            TrackedWheelConfig wheel;
            wheel.attachment = Vec3(side == 0 ? -1.15f : 1.15f,
                                    -0.08f, positions[i]);
            wheel.radius = 0.42f;
            wheel.width = 0.48f;
            wheel.suspension_min_length = 0.05f;
            wheel.suspension_max_length = 0.34f;
            wheel.longitudinal_friction = 2.5f;
            wheel.lateral_friction = 1.5f;
            const u32 index = static_cast<u32>(definition.wheels.size());
            definition.wheels.push_back(wheel);
            (side == 0 ? definition.left_track_wheels
                       : definition.right_track_wheels).push_back(index);
            if (i == 2) {
                if (side == 0) definition.left_driven_wheel = index;
                else definition.right_driven_wheel = index;
            }
        }
    }
    return definition;
}

} // namespace

TEST_CASE("Jolt tracked vehicle uses independent left and right belts", "[physics][vehicle][tracked]") {
    PhysicsWorld physics(crawler_world_settings());

    BodyDefinition floor;
    floor.debug_name = "tracked_test_floor";
    floor.motion = BodyMotion::Static;
    floor.layer = CollisionLayer::Static;
    floor.transform.position = Vec3(0.0f, -0.5f, 0.0f);
    floor.shape = CollisionShapeDescription::make_box(Vec3(30.0f, 0.5f, 30.0f));
    floor.material.friction = 0.9f;
    REQUIRE(physics.create_body(floor) != kInvalidBodyId);

    BodyDefinition chassis;
    chassis.debug_name = "tracked_test_chassis";
    chassis.motion = BodyMotion::Dynamic;
    chassis.layer = CollisionLayer::Vehicle;
    chassis.transform.position = Vec3(0.0f, 0.80f, 0.0f);
    chassis.shape = CollisionShapeDescription::make_box(Vec3(1.0f, 0.4f, 1.5f));
    chassis.mass_override_kg = 9000.0f;
    chassis.material.friction = 0.8f;
    chassis.allow_sleep = false;
    const BodyId chassis_id = physics.create_body(chassis);
    REQUIRE(chassis_id != kInvalidBodyId);

    TrackedVehicle tracked(physics, test_tracked_definition(chassis_id));
    REQUIRE(tracked.valid());
    REQUIRE(tracked.wheel_states().size() == 6);

    for (u32 step = 0; step < 180; ++step) physics.step();
    const auto contact_states = tracked.wheel_states();
    for (const TrackedWheelState& wheel : contact_states) {
        CHECK(wheel.width == Approx(0.48f));
    }
    const u32 contacting = static_cast<u32>(std::count_if(
        contact_states.begin(), contact_states.end(),
        [](const TrackedWheelState& wheel) { return wheel.in_contact; }));
    CHECK(contacting >= 4);
    CHECK(tracked.engine_rpm() >= 650.0f);

    const Vec3 start = physics.get_transform(chassis_id).position;
    tracked.set_controls(TrackedVehicleControls{0.65f, 0.0f, 0.0f});
    for (u32 step = 0; step < 150; ++step) physics.step();
    const Vec3 finish = physics.get_transform(chassis_id).position;
    CHECK(finish.z > start.z + 0.25f);

    tracked.set_controls(TrackedVehicleControls{0.0f, 1.0f, 0.0f});
    for (u32 step = 0; step < 90; ++step) physics.step();
    const Quat final_rotation = physics.get_transform(chassis_id).rotation;
    CHECK(std::abs(glm::angle(final_rotation)) > 0.02f);

    tracked.set_controls(TrackedVehicleControls{0.0f, 0.0f, 1.0f});
    for (u32 step = 0; step < 30; ++step) physics.step();
    CHECK(tracked.valid());
}
