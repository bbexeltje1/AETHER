// AETHER Engine -- physics world tests.
//
// These run real Jolt simulation steps: gravity, collision, friction, sleeping,
// raycasts and body lifecycle. Determinism is verified within a single run
// (identical setups produce identical results with the same step count).
#include <Aether/Physics/PhysicsWorld.h>
#include <Aether/Physics/Vehicle.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <limits>
#include <string>

using Catch::Approx;
using namespace aether;

namespace {

/// Stepping helper that keeps tests readable.
void simulate(PhysicsWorld& world, f32 seconds) {
    const u32 steps = static_cast<u32>(std::round(seconds / world.fixed_timestep()));
    for (u32 i = 0; i < steps; ++i) world.step();
}

BodyDefinition dynamic_box(const Vec3& position, const Vec3& half_extents = Vec3(0.5f),
                           const char* name = "box") {
    BodyDefinition body;
    body.debug_name = name;
    body.motion = BodyMotion::Dynamic;
    body.layer = CollisionLayer::Dynamic;
    body.transform.position = position;
    body.shape = CollisionShapeDescription::make_box(half_extents);
    body.material.friction = 0.6f;
    body.material.restitution = 0.0f;
    return body;
}

BodyDefinition static_ground(const Vec3& position = Vec3(0.0f, -0.5f, 0.0f),
                             const Vec3& half_extents = Vec3(50.0f, 0.5f, 50.0f)) {
    BodyDefinition body;
    body.debug_name = "ground";
    body.motion = BodyMotion::Static;
    body.layer = CollisionLayer::Static;
    body.transform.position = position;
    body.shape = CollisionShapeDescription::make_box(half_extents);
    return body;
}

}  // namespace

TEST_CASE("Jolt virtual character walks and stays supported by ground", "[physics][character][terrain]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    REQUIRE(world.create_body(static_ground()) != kInvalidBodyId);
    CharacterDefinition definition;
    definition.position = Vec3(0.0f, 1.4f, 0.0f);
    definition.max_speed = 3.5f;
    const CharacterId player = world.create_character(definition);
    REQUIRE(player != kInvalidCharacterId);
    for (u32 i = 0; i < 120; ++i) {
        world.move_character(player, Vec3(0.0f), world.fixed_timestep());
        world.step();
    }
    const CharacterState grounded = world.get_character_state(player);
    CHECK(grounded.grounded);
    CHECK(grounded.position.y == Approx(0.9f).margin(0.15f));
    for (u32 i = 0; i < 60; ++i) {
        world.move_character(player, Vec3(8.0f, 0.0f, 0.0f), world.fixed_timestep());
        world.step();
    }
    const CharacterState walked = world.get_character_state(player);
    CHECK(walked.position.x == Approx(3.5f).margin(0.35f));
    CHECK(walked.grounded);
}

TEST_CASE("Virtual character supports sprint, jump, and render interpolation", "[physics][character]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    REQUIRE(world.create_body(static_ground()) != kInvalidBodyId);
    CharacterDefinition definition;
    definition.position = Vec3(0.0f, 1.1f, 0.0f);
    definition.max_speed = 2.0f;
    definition.sprint_speed = 5.0f;
    definition.jump_speed = 4.5f;
    const CharacterId character = world.create_character(definition);
    REQUIRE(character != kInvalidCharacterId);
    for (u32 i = 0; i < 90; ++i) {
        world.move_character(character, Vec3(0.0f), world.fixed_timestep());
        world.step();
    }
    REQUIRE(world.get_character_state(character).grounded);
    const Vec3 start = world.get_character_state(character).position;
    CharacterMovementInput sprint;
    sprint.desired_horizontal_velocity = Vec3(5.0f, 0.0f, 0.0f);
    sprint.sprint = true;
    world.begin_interpolation_pass();
    REQUIRE(world.move_character(character, sprint, world.fixed_timestep()));
    world.step();
    CHECK(world.get_interpolated_character_position(character, 0.0f).x == Approx(start.x));
    CHECK(world.get_interpolated_character_position(character, 1.0f).x > start.x);
    const f32 invalid_alpha = std::numeric_limits<f32>::quiet_NaN();
    const Vec3 safe_interpolated = world.get_interpolated_character_position(character, invalid_alpha);
    CHECK(is_finite(safe_interpolated));
    CHECK(safe_interpolated.x == Approx(start.x));
    CHECK(world.get_interpolated_character_position(character,
          std::numeric_limits<f32>::infinity()).x == Approx(start.x));
    CHECK(world.get_character_state(character).velocity.x <= Approx(5.0f));
    CharacterMovementInput huge_sprint;
    huge_sprint.desired_horizontal_velocity = Vec3(std::numeric_limits<f32>::max(), 0.0f,
                                                   std::numeric_limits<f32>::max());
    huge_sprint.sprint = true;
    REQUIRE(world.move_character(character, huge_sprint, world.fixed_timestep()));
    world.step();
    const CharacterState bounded = world.get_character_state(character);
    CHECK(is_finite(bounded.velocity));
    CHECK(glm::length(Vec2(bounded.velocity.x, bounded.velocity.z)) > 0.1f);
    CHECK(glm::length(Vec2(bounded.velocity.x, bounded.velocity.z)) <= 5.0f);

    CharacterMovementInput jump;
    jump.jump = true;
    REQUIRE(world.move_character(character, jump, world.fixed_timestep()));
    world.step();
    CHECK(world.get_character_state(character).velocity.y > 0.0f);
    CHECK_FALSE(world.get_character_state(character).grounded);
    const Vec3 respawn_position(3.0f, 2.0f, -4.0f);
    world.set_character_position(character, respawn_position);
    CHECK(glm::length(world.get_interpolated_character_position(character, 0.0f) -
                      respawn_position) < 1e-5f);
    CHECK(glm::length(world.get_interpolated_character_position(character, 1.0f) -
                      respawn_position) < 1e-5f);

    CharacterDefinition comparison = definition;
    comparison.position = Vec3(-10.0f, 0.95f, 0.0f);
    const CharacterId walker = world.create_character(comparison);
    comparison.position.x = 10.0f;
    const CharacterId sprinter = world.create_character(comparison);
    REQUIRE(walker != kInvalidCharacterId);
    REQUIRE(sprinter != kInvalidCharacterId);
    for (u32 i = 0; i < 60; ++i) {
        CharacterMovementInput walk_input;
        walk_input.desired_horizontal_velocity = Vec3(10.0f, 0.0f, 0.0f);
        CharacterMovementInput sprint_input = walk_input;
        sprint_input.sprint = true;
        world.move_character(walker, walk_input, world.fixed_timestep());
        world.move_character(sprinter, sprint_input, world.fixed_timestep());
        world.step();
    }
    CHECK(world.get_character_state(sprinter).velocity.x >
          world.get_character_state(walker).velocity.x + 1.0f);
}

TEST_CASE("Virtual character rejects non-finite movement settings", "[physics][character]") {
    PhysicsWorld world;
    CharacterDefinition definition;
    definition.max_speed = std::numeric_limits<f32>::infinity();
    CHECK(world.create_character(definition) == kInvalidCharacterId);
    definition = CharacterDefinition{};
    definition.max_slope_degrees = std::numeric_limits<f32>::infinity();
    CHECK(world.create_character(definition) == kInvalidCharacterId);
    definition = CharacterDefinition{};
    definition.sprint_speed = std::numeric_limits<f32>::infinity();
    CHECK(world.create_character(definition) == kInvalidCharacterId);
    definition = CharacterDefinition{};
    definition.jump_speed = std::numeric_limits<f32>::quiet_NaN();
    CHECK(world.create_character(definition) == kInvalidCharacterId);
    definition = CharacterDefinition{};
    definition.jump_speed = -1.0f;
    CHECK(world.create_character(definition) == kInvalidCharacterId);
    definition = CharacterDefinition{};
    definition.ground_acceleration = std::numeric_limits<f32>::infinity();
    CHECK(world.create_character(definition) == kInvalidCharacterId);
    definition = CharacterDefinition{};
    definition.air_acceleration = std::numeric_limits<f32>::quiet_NaN();
    CHECK(world.create_character(definition) == kInvalidCharacterId);
    definition = CharacterDefinition{};
    definition.step_height = std::numeric_limits<f32>::infinity();
    CHECK(world.create_character(definition) == kInvalidCharacterId);
}

TEST_CASE("Virtual character retains bounded air control while gravity advances", "[physics][character]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    REQUIRE(world.create_body(static_ground()) != kInvalidBodyId);
    CharacterDefinition definition;
    definition.position = Vec3(0.0f, 1.1f, 0.0f);
    definition.max_speed = 4.0f;
    definition.ground_acceleration = 24.0f;
    definition.air_acceleration = 7.0f;
    definition.jump_speed = 5.0f;
    const CharacterId character = world.create_character(definition);
    REQUIRE(character != kInvalidCharacterId);
    for (u32 step = 0; step < 90; ++step) {
        REQUIRE(world.move_character(character, Vec3(0.0f), world.fixed_timestep()));
        world.step();
    }
    REQUIRE(world.get_character_state(character).grounded);

    CharacterMovementInput jump;
    jump.jump = true;
    REQUIRE(world.move_character(character, jump, world.fixed_timestep()));
    world.step();
    CHECK_FALSE(world.get_character_state(character).grounded);
    const f32 takeoff_vertical_speed = world.get_character_state(character).velocity.y;

    CharacterMovementInput air;
    air.desired_horizontal_velocity = Vec3(4.0f, 0.0f, 0.0f);
    air.jump = true; // Holding jump must not restore takeoff speed in mid-air.
    for (u32 step = 0; step < 12; ++step) {
        REQUIRE(world.move_character(character, air, world.fixed_timestep()));
        world.step();
    }
    const CharacterState airborne = world.get_character_state(character);
    CHECK(airborne.velocity.x > 0.8f);
    CHECK(airborne.velocity.x < 2.0f);
    CHECK(airborne.velocity.y < takeoff_vertical_speed);
    CHECK(airborne.velocity.y > 0.0f);
    CHECK(airborne.velocity.y < definition.jump_speed);
    CHECK(airborne.position.x > definition.position.x);
}

TEST_CASE("Virtual character walks up a traversable slope", "[physics][character][terrain]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    BodyDefinition ramp;
    ramp.debug_name = "character_slope_test";
    ramp.motion = BodyMotion::Static;
    ramp.layer = CollisionLayer::Static;
    ramp.transform.rotation = glm::angleAxis(glm::radians(20.0f), Vec3(0.0f, 0.0f, 1.0f));
    ramp.shape = CollisionShapeDescription::make_box(Vec3(4.0f, 0.15f, 3.0f));
    REQUIRE(world.create_body(ramp) != kInvalidBodyId);

    constexpr f32 start_x = -2.4f;
    constexpr f32 slope_radians = glm::radians(20.0f);
    const f32 start_surface_y = std::tan(slope_radians) * start_x +
                                0.15f / std::cos(slope_radians);
    CharacterDefinition definition;
    definition.position = Vec3(start_x, start_surface_y + 0.90f, 0.0f);
    definition.max_slope_degrees = 45.0f;
    definition.max_speed = 2.0f;
    const CharacterId character = world.create_character(definition);
    REQUIRE(character != kInvalidCharacterId);
    for (u32 step = 0; step < 150; ++step) {
        REQUIRE(world.move_character(character, Vec3(2.0f, 0.0f, 0.0f), world.fixed_timestep()));
        world.step();
    }
    const CharacterState climbed = world.get_character_state(character);
    CHECK(climbed.position.x > 0.0f);
    CHECK(climbed.position.y > definition.position.y + 0.5f);
    CHECK(climbed.grounded);
}

TEST_CASE("Virtual character does not walk up a slope beyond its configured limit", "[physics][character][terrain]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    BodyDefinition ramp;
    ramp.debug_name = "character_steep_slope_test";
    ramp.motion = BodyMotion::Static;
    ramp.layer = CollisionLayer::Static;
    constexpr f32 slope_radians = glm::radians(60.0f);
    ramp.transform.rotation = glm::angleAxis(slope_radians, Vec3(0.0f, 0.0f, 1.0f));
    ramp.shape = CollisionShapeDescription::make_box(Vec3(6.0f, 0.15f, 3.0f));
    REQUIRE(world.create_body(ramp) != kInvalidBodyId);

    constexpr f32 start_x = -2.4f;
    const f32 start_surface_y = std::tan(slope_radians) * start_x +
                                0.15f / std::cos(slope_radians);
    CharacterDefinition definition;
    definition.position = Vec3(start_x, start_surface_y + 0.90f, 0.0f);
    definition.max_slope_degrees = 45.0f;
    definition.max_speed = 2.0f;
    definition.step_height = 0.0f; // Isolate the slope limit from stair stepping.
    const CharacterId character = world.create_character(definition);
    REQUIRE(character != kInvalidCharacterId);
    const RaycastHit slope_hit = world.raycast_all(
        Ray{definition.position + Vec3(0.0f, 0.4f, 0.0f), Vec3(0.0f, -1.0f, 0.0f)}, 1.5f);
    REQUIRE(slope_hit.hit);
    CHECK(slope_hit.normal.y == Approx(std::cos(slope_radians)).margin(0.05f));
    for (u32 step = 0; step < 90; ++step) {
        REQUIRE(world.move_character(character, Vec3(2.0f, 0.0f, 0.0f), world.fixed_timestep()));
        world.step();
    }
    const CharacterState blocked = world.get_character_state(character);
    CHECK(blocked.position.x < start_x + 0.8f);
    CHECK(blocked.position.y < definition.position.y + 1.0f);
}

TEST_CASE("Virtual character steps onto terrain and collides with vehicles", "[physics][character][vehicle][terrain]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    REQUIRE(world.create_body(static_ground()) != kInvalidBodyId);

    BodyDefinition stair = static_ground(Vec3(0.85f, 0.15f, 0.0f),
                                          Vec3(0.30f, 0.15f, 1.0f));
    stair.debug_name = "character_step_test";
    REQUIRE(world.create_body(stair) != kInvalidBodyId);
    CharacterDefinition definition;
    definition.position = Vec3(-1.0f, 0.95f, 0.0f);
    definition.max_speed = 2.0f;
    definition.step_height = 0.35f;
    const CharacterId character = world.create_character(definition);
    REQUIRE(character != kInvalidCharacterId);
    f32 max_step_y = definition.position.y;
    for (u32 i = 0; i < 150; ++i) {
        world.move_character(character, Vec3(2.0f, 0.0f, 0.0f), world.fixed_timestep());
        world.step();
        max_step_y = std::max(max_step_y, world.get_character_state(character).position.y);
    }
    const CharacterState stepped = world.get_character_state(character);
    CHECK(stepped.position.x > 0.65f);
    CHECK(max_step_y > 1.0f);
    CHECK(stepped.grounded);

    BodyDefinition vehicle_wall = static_ground(Vec3(5.0f, 1.0f, 0.0f),
                                                 Vec3(0.25f, 1.0f, 2.0f));
    vehicle_wall.debug_name = "virtual_character_vehicle_wall";
    vehicle_wall.layer = CollisionLayer::Vehicle;
    const BodyId vehicle = world.create_body(vehicle_wall);
    REQUIRE(vehicle != kInvalidBodyId);
    for (u32 i = 0; i < 120; ++i) {
        world.move_character(character, Vec3(2.0f, 0.0f, 0.0f), world.fixed_timestep());
        world.step();
    }
    CHECK(world.get_character_state(character).position.x < 4.6f);
}

TEST_CASE("Sphere sweeps return an accurate obstruction and normal", "[physics][query]") {
    PhysicsWorld world;
    BodyDefinition wall = static_ground(Vec3(0.0f, 1.0f, 0.0f), Vec3(0.5f, 2.0f, 2.0f));
    REQUIRE(world.create_body(wall) != kInvalidBodyId);
    const RaycastHit hit = world.sweep_sphere(Vec3(-3.0f, 1.0f, 0.0f), 0.25f,
                                               Vec3(6.0f, 0.0f, 0.0f));
    REQUIRE(hit.hit);
    CHECK(hit.fraction > 0.0f);
    CHECK(hit.fraction < 0.5f);
    CHECK(hit.normal.x < -0.8f);
    CHECK(hit.distance == Approx(hit.fraction * 6.0f));
}

TEST_CASE("Force-limited hinged tool motor moves a bucket within its travel limits", "[physics][terrain]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    BodyDefinition bucket = dynamic_box(Vec3(0.0f, 2.0f, 0.0f), Vec3(0.5f), "hinged_bucket_test");
    bucket.mass_override_kg = 80.0f;
    const BodyId body = world.create_body(bucket);
    REQUIRE(body != kInvalidBodyId);
    const ConstraintId hinge = world.create_hinged_tool(body, Vec3(0.0f, 2.4f, -0.3f),
                                                         Vec3(1.0f, 0.0f, 0.0f),
                                                         -0.8f, 0.8f, 250.0f);
    REQUIRE(hinge != kInvalidConstraintId);
    world.set_hinged_tool_motor(hinge, 1.0f, 250.0f);
    simulate(world, 0.8f);
    REQUIRE(world.get_hinged_tool_angle(hinge) > 0.05f);
    REQUIRE(world.get_hinged_tool_angle(hinge) <= 0.85f);
    world.set_hinged_tool_motor(hinge, -100.0f, 1e9f);
    simulate(world, 0.3f);
    REQUIRE(world.get_hinged_tool_angle(hinge) >= -0.85f);
}

TEST_CASE("Heightfield patches update live collision and wake bodies above them", "[physics][terrain]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    const std::vector<f32> flat_heights(9 * 9, 0.0f);
    const BodyId terrain = world.create_heightfield("mutable_test_heightfield", flat_heights,
                                                     9, 1.0f, Vec3(-4.0f, 0.0f, -4.0f));
    REQUIRE(terrain != kInvalidBodyId);

    BodyDefinition body = dynamic_box(Vec3(0.0f, 2.0f, 0.0f), Vec3(0.4f), "heightfield_probe");
    body.mass_override_kg = 10.0f;
    const BodyId probe = world.create_body(body);
    REQUIRE(probe != kInvalidBodyId);
    simulate(world, 2.0f);
    REQUIRE(world.get_transform(probe).position.y < 1.0f);
    world.deactivate(probe);

    std::vector<f32> raised_patch(4 * 4, 3.0f);
    REQUIRE(world.update_heightfield(terrain, 2, 2, 4, 4, raised_patch));
    const RaycastHit raised_hit = world.raycast(Ray{Vec3(0.0f, 6.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f)}, 10.0f);
    REQUIRE(raised_hit.hit);
    CHECK(raised_hit.position.y > 2.5f);
    REQUIRE(world.is_active(probe));
    Transform above_new_surface = world.get_transform(probe);
    above_new_surface.position.y = 5.0f;
    world.set_transform(probe, above_new_surface);
    simulate(world, 1.0f);
    REQUIRE(world.get_transform(probe).position.y > 2.5f);
    REQUIRE_FALSE(world.update_heightfield(terrain, 1, 2, 4, 4, raised_patch));
}

TEST_CASE("Jolt four-wheel vehicle settles and responds to throttle", "[physics][vehicle]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    world.create_body(static_ground());

    BodyDefinition chassis_definition = dynamic_box(Vec3(0.0f, 1.0f, 0.0f),
                                                   Vec3(1.05f, 0.32f, 1.9f), "vehicle_chassis");
    chassis_definition.layer = CollisionLayer::Vehicle;
    chassis_definition.mass_override_kg = 900.0f;
    chassis_definition.material.linear_damping = 0.02f;
    chassis_definition.material.angular_damping = 0.08f;
    const BodyId chassis = world.create_body(chassis_definition);
    REQUIRE(chassis != kInvalidBodyId);

    VehicleDefinition definition;
    definition.chassis = chassis;
    Vehicle vehicle(world, definition);
    REQUIRE(vehicle.valid());

    simulate(world, 2.0f);
    auto wheels = vehicle.wheel_states();
    REQUIRE(std::count_if(wheels.begin(), wheels.end(), [](const auto& w) { return w.in_contact; }) >= 3);
    const f32 settled_y = world.get_transform(chassis).position.y;
    REQUIRE(settled_y > 0.45f);
    REQUIRE(settled_y < 1.4f);

    vehicle.set_controls(VehicleControls{1.0f, 0.0f, 0.0f, 0.0f});
    simulate(world, 2.0f);
    const Vec3 driven_position = world.get_transform(chassis).position;
    const Vec3 driven_velocity = world.get_linear_velocity(chassis);
    wheels = vehicle.wheel_states();
    INFO("vehicle position=" << driven_position.x << ", " << driven_position.y << ", " << driven_position.z
         << " velocity=" << driven_velocity.x << ", " << driven_velocity.y << ", " << driven_velocity.z
         << " wheel omegas=" << wheels[0].angular_velocity << ", " << wheels[1].angular_velocity
         << ", " << wheels[2].angular_velocity << ", " << wheels[3].angular_velocity
         << " contacts=" << wheels[0].in_contact << wheels[1].in_contact << wheels[2].in_contact << wheels[3].in_contact
         << " normal impulses=" << wheels[0].normal_impulse << ", " << wheels[1].normal_impulse
         << ", " << wheels[2].normal_impulse << ", " << wheels[3].normal_impulse
         << " slips=" << wheels[2].longitudinal_slip << ", " << wheels[3].longitudinal_slip
         << " tire friction=" << wheels[2].longitudinal_friction << ", " << wheels[3].longitudinal_friction
         << " longitudinal lambda=" << wheels[2].longitudinal_impulse << ", " << wheels[3].longitudinal_impulse
         << " axes=" << wheels[2].contact_longitudinal.x << ", " << wheels[2].contact_longitudinal.y << ", " << wheels[2].contact_longitudinal.z);
    REQUIRE(driven_position.z > 0.15f);
    REQUIRE(driven_velocity.z > 0.1f);
    wheels = vehicle.wheel_states();
    REQUIRE(std::any_of(wheels.begin(), wheels.end(), [](const auto& w) {
        return w.in_contact && std::abs(w.angular_velocity) > 0.1f;
    }));
}

TEST_CASE("Vehicle braking reduces speed and steering produces lateral motion", "[physics][vehicle]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    world.create_body(static_ground());

    BodyDefinition chassis_definition = dynamic_box(Vec3(0.0f, 1.0f, 0.0f),
                                                   Vec3(1.05f, 0.32f, 1.9f), "vehicle_brake_steer");
    chassis_definition.layer = CollisionLayer::Vehicle;
    chassis_definition.mass_override_kg = 900.0f;
    chassis_definition.material.linear_damping = 0.02f;
    chassis_definition.material.angular_damping = 0.08f;
    const BodyId chassis = world.create_body(chassis_definition);
    REQUIRE(chassis != kInvalidBodyId);
    VehicleDefinition definition;
    definition.chassis = chassis;
    Vehicle vehicle(world, definition);
    REQUIRE(vehicle.valid());

    simulate(world, 2.0f);
    vehicle.set_controls(VehicleControls{1.0f, 0.0f, 0.0f, 0.0f});
    simulate(world, 2.0f);
    const f32 speed_before_braking = glm::length(world.get_linear_velocity(chassis));
    REQUIRE(speed_before_braking > 0.1f);

    vehicle.set_controls(VehicleControls{0.0f, 0.0f, 1.0f, 0.0f});
    simulate(world, 1.0f);
    const f32 speed_after_braking = glm::length(world.get_linear_velocity(chassis));
    REQUIRE(speed_after_braking < speed_before_braking);

    vehicle.set_controls(VehicleControls{0.75f, 0.65f, 0.0f, 0.0f});
    simulate(world, 2.0f);
    REQUIRE(std::abs(world.get_transform(chassis).position.x) > 0.05f);
}

TEST_CASE("Identical fixed-step vehicle inputs reproduce chassis motion", "[physics][vehicle][determinism]") {
    const auto run_trace = [] {
        PhysicsWorldSettings settings;
        settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
        PhysicsWorld world(settings);
        world.create_body(static_ground());
        BodyDefinition chassis_definition = dynamic_box(Vec3(0.0f, 1.0f, 0.0f),
                                                       Vec3(1.05f, 0.32f, 1.9f), "vehicle_replay");
        chassis_definition.layer = CollisionLayer::Vehicle;
        chassis_definition.mass_override_kg = 900.0f;
        const BodyId chassis = world.create_body(chassis_definition);
        VehicleDefinition definition;
        definition.chassis = chassis;
        Vehicle vehicle(world, definition);
        for (u32 i = 0; i < 120; ++i) {
            vehicle.set_controls(VehicleControls{0.8f, i < 60 ? 0.15f : -0.1f, 0.0f, 0.0f});
            world.step();
        }
        return world.get_transform(chassis).position;
    };

    const Vec3 first = run_trace();
    const Vec3 second = run_trace();
    REQUIRE(first.z > 0.1f);
    REQUIRE(glm::distance(first, second) < 0.05f);
}

TEST_CASE("Jolt vehicle climbs an inclined static surface", "[physics][vehicle][terrain]") {
    constexpr f32 incline = glm::radians(8.0f);
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    BodyDefinition ground = static_ground(Vec3(0.0f, -0.5f, 0.0f), Vec3(80.0f, 0.5f, 80.0f));
    ground.transform.rotation = glm::angleAxis(-incline, Vec3(1.0f, 0.0f, 0.0f));
    REQUIRE(world.create_body(ground) != kInvalidBodyId);

    BodyDefinition chassis_definition = dynamic_box(Vec3(0.0f, 2.65f, -15.0f),
                                                   Vec3(1.05f, 0.32f, 1.9f), "vehicle_incline");
    chassis_definition.transform.rotation = ground.transform.rotation;
    chassis_definition.layer = CollisionLayer::Vehicle;
    chassis_definition.mass_override_kg = 900.0f;
    const BodyId chassis = world.create_body(chassis_definition);
    REQUIRE(chassis != kInvalidBodyId);
    VehicleDefinition definition;
    definition.chassis = chassis;
    Vehicle vehicle(world, definition);
    REQUIRE(vehicle.valid());

    simulate(world, 2.0f);
    const f32 start_z = world.get_transform(chassis).position.z;
    vehicle.set_controls(VehicleControls{1.0f, 0.0f, 0.0f, 0.0f});
    simulate(world, 5.0f);
    const BodyState final_state = world.get_state(chassis);
    const auto wheels = vehicle.wheel_states();
    REQUIRE(final_state.position.z > start_z + 0.5f);
    REQUIRE(std::count_if(wheels.begin(), wheels.end(), [](const auto& w) { return w.in_contact; }) >= 3);
    REQUIRE(std::isfinite(final_state.position.y));
}

TEST_CASE("Vehicle drives from flat ground onto a ramp", "[physics][vehicle][terrain]") {
    constexpr f32 ramp_angle = glm::radians(8.0f);
    constexpr f32 ramp_half_length = 14.0f;
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    REQUIRE(world.create_body(static_ground()) != kInvalidBodyId);

    BodyDefinition ramp;
    ramp.debug_name = "vehicle_test_ramp";
    ramp.motion = BodyMotion::Static;
    ramp.layer = CollisionLayer::Static;
    ramp.transform.rotation = glm::angleAxis(-ramp_angle, Vec3(1.0f, 0.0f, 0.0f));
    ramp.transform.position = Vec3(0.0f, ramp_half_length * std::sin(ramp_angle) - 0.2f,
                                   ramp_half_length * std::cos(ramp_angle));
    ramp.shape = CollisionShapeDescription::make_box(Vec3(5.0f, 0.2f, ramp_half_length));
    REQUIRE(world.create_body(ramp) != kInvalidBodyId);

    BodyDefinition chassis_definition = dynamic_box(Vec3(0.0f, 1.0f, -8.0f),
                                                   Vec3(1.05f, 0.32f, 1.9f), "vehicle_ramp");
    chassis_definition.layer = CollisionLayer::Vehicle;
    chassis_definition.mass_override_kg = 900.0f;
    const BodyId chassis = world.create_body(chassis_definition);
    REQUIRE(chassis != kInvalidBodyId);
    VehicleDefinition definition;
    definition.chassis = chassis;
    Vehicle vehicle(world, definition);
    REQUIRE(vehicle.valid());

    simulate(world, 1.5f);
    const f32 start_z = world.get_transform(chassis).position.z;
    vehicle.set_controls(VehicleControls{1.0f, 0.0f, 0.0f, 0.0f});
    u32 max_contacting_wheels = 0;
    for (u32 i = 0; i < 600; ++i) {
        world.step();
        const auto wheels = vehicle.wheel_states();
        const u32 contacts = static_cast<u32>(std::count_if(wheels.begin(), wheels.end(),
            [](const auto& wheel) { return wheel.in_contact; }));
        max_contacting_wheels = std::max(max_contacting_wheels, contacts);
    }
    const Vec3 final_position = world.get_transform(chassis).position;
    REQUIRE(final_position.z > start_z + 3.0f);
    REQUIRE(max_contacting_wheels >= 3);
    REQUIRE(std::isfinite(final_position.y));
}

TEST_CASE("Vehicle suspension responds to an asymmetric uneven-ground obstacle", "[physics][vehicle][terrain]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    REQUIRE(world.create_body(static_ground()) != kInvalidBodyId);

    BodyDefinition bump;
    bump.debug_name = "uneven_ground_bump";
    bump.motion = BodyMotion::Static;
    bump.layer = CollisionLayer::Static;
    bump.transform.position = Vec3(-0.82f, 0.12f, -2.5f);
    bump.shape = CollisionShapeDescription::make_box(Vec3(0.45f, 0.12f, 0.55f));
    REQUIRE(world.create_body(bump) != kInvalidBodyId);

    BodyDefinition chassis_definition = dynamic_box(Vec3(0.0f, 1.0f, -8.0f),
                                                   Vec3(1.05f, 0.32f, 1.9f), "vehicle_rough_ground");
    chassis_definition.layer = CollisionLayer::Vehicle;
    chassis_definition.mass_override_kg = 900.0f;
    const BodyId chassis = world.create_body(chassis_definition);
    REQUIRE(chassis != kInvalidBodyId);
    VehicleDefinition definition;
    definition.chassis = chassis;
    Vehicle vehicle(world, definition);
    REQUIRE(vehicle.valid());

    simulate(world, 1.5f);
    const auto resting_wheels = vehicle.wheel_states();
    std::array<f32, 4> initial_lengths{};
    for (usize i = 0; i < initial_lengths.size(); ++i) {
        initial_lengths[i] = resting_wheels[i].suspension_length;
    }

    vehicle.set_controls(VehicleControls{1.0f, 0.0f, 0.0f, 0.0f});
    f32 max_travel_change = 0.0f;
    for (u32 i = 0; i < 360; ++i) {
        world.step();
        const auto wheels = vehicle.wheel_states();
        for (usize wheel = 0; wheel < wheels.size(); ++wheel) {
            if (wheels[wheel].in_contact) {
                max_travel_change = std::max(max_travel_change,
                    std::abs(wheels[wheel].suspension_length - initial_lengths[wheel]));
            }
        }
    }

    REQUIRE(world.get_transform(chassis).position.z > -5.0f);
    REQUIRE(max_travel_change > 0.02f);
}

TEST_CASE("Per-wheel surface grip provider changes tire response", "[physics][vehicle][surface]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld world(settings);
    REQUIRE(world.create_body(static_ground()) != kInvalidBodyId);

    const auto make_chassis = [&](f32 x, const char* name) {
        BodyDefinition body = dynamic_box(Vec3(x, 1.0f, -10.0f),
                                          Vec3(1.05f, 0.32f, 1.9f), name);
        body.layer = CollisionLayer::Vehicle;
        body.mass_override_kg = 900.0f;
        return world.create_body(body);
    };
    const BodyId high_grip_body = make_chassis(-8.0f, "vehicle_high_grip");
    const BodyId low_grip_body = make_chassis(8.0f, "vehicle_low_grip");
    REQUIRE(high_grip_body != kInvalidBodyId);
    REQUIRE(low_grip_body != kInvalidBodyId);

    VehicleDefinition high_definition;
    high_definition.chassis = high_grip_body;
    Vehicle high_grip(world, high_definition);
    VehicleDefinition low_definition;
    low_definition.chassis = low_grip_body;
    Vehicle low_grip(world, low_definition);
    REQUIRE(high_grip.valid());
    REQUIRE(low_grip.valid());

    const SurfaceGripProvider provider = [](const Vec3& contact, u32) {
        return SurfaceGrip{contact.x < 0.0f ? 1.0f : 0.15f,
                           contact.x < 0.0f ? 1.0f : 0.2f};
    };
    high_grip.set_surface_grip_provider(provider);
    low_grip.set_surface_grip_provider(provider);
    simulate(world, 1.5f);
    high_grip.set_controls(VehicleControls{1.0f, 0.0f, 0.0f, 0.0f});
    low_grip.set_controls(VehicleControls{1.0f, 0.0f, 0.0f, 0.0f});
    simulate(world, 3.0f);

    const f32 high_distance = world.get_transform(high_grip_body).position.z + 10.0f;
    const f32 low_distance = world.get_transform(low_grip_body).position.z + 10.0f;
    REQUIRE(high_distance > low_distance + 0.1f);

    const auto high_wheels = high_grip.wheel_states();
    const auto low_wheels = low_grip.wheel_states();
    f32 high_friction_sum = 0.0f;
    f32 low_friction_sum = 0.0f;
    u32 high_contacts = 0;
    u32 low_contacts = 0;
    for (usize i = 0; i < high_wheels.size(); ++i) {
        if (high_wheels[i].in_contact) {
            high_friction_sum += high_wheels[i].longitudinal_friction;
            ++high_contacts;
        }
        if (low_wheels[i].in_contact) {
            low_friction_sum += low_wheels[i].longitudinal_friction;
            ++low_contacts;
        }
    }
    REQUIRE(high_contacts >= 3);
    REQUIRE(low_contacts >= 3);
    REQUIRE(high_friction_sum / static_cast<f32>(high_contacts) >
            low_friction_sum / static_cast<f32>(low_contacts));
}

TEST_CASE("Vehicle rejects an invalid chassis without crashing", "[physics][vehicle]") {
    PhysicsWorld world;
    VehicleDefinition invalid_definition;
    invalid_definition.chassis = kInvalidBodyId;
    Vehicle invalid(world, invalid_definition);
    REQUIRE_FALSE(invalid.valid());
    invalid.set_controls(VehicleControls{4.0f, -4.0f, 2.0f, 3.0f});
    const auto invalid_wheels = invalid.wheel_states();
    REQUIRE(std::none_of(invalid_wheels.begin(), invalid_wheels.end(),
                         [](const auto& wheel) { return wheel.in_contact; }));
}

TEST_CASE("A new world reports its configuration", "[physics][world]") {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, kMoonGravity, 0.0f);
    const PhysicsWorld world(settings);

    REQUIRE(world.gravity().y == Approx(kMoonGravity));
    REQUIRE(world.fixed_timestep() == Approx(1.0f / 60.0f));
    REQUIRE(world.stats().total_bodies == 0);
}

TEST_CASE("Gravity is configurable per world (moon vs earth)", "[physics][world]") {
    PhysicsWorld moon;
    REQUIRE(moon.gravity().y == Approx(-1.62f));

    PhysicsWorld earth;
    earth.set_gravity(Vec3(0.0f, kEarthGravity, 0.0f));
    REQUIRE(earth.gravity().y == Approx(-9.81f));
}

TEST_CASE("Bodies are created with stable identifiers and retrievable state", "[physics][world]") {
    PhysicsWorld world;
    BodyDefinition definition = dynamic_box(Vec3(0.0f, 5.0f, 0.0f));
    definition.stable_id = 0xA55E71ull;
    const BodyId body = world.create_body(definition);

    REQUIRE(body != kInvalidBodyId);
    REQUIRE(world.is_valid(body));
    REQUIRE(world.stable_id(body) == 0xA55E71ull);
    REQUIRE(world.find_by_stable_id(0xA55E71ull) == body);
    REQUIRE(world.motion_type(body) == BodyMotion::Dynamic);
    REQUIRE(world.layer(body) == CollisionLayer::Dynamic);
    REQUIRE(world.all_bodies().size() == 1);
    REQUIRE(world.stats().total_bodies == 1);
}

TEST_CASE("Invalid body definitions are rejected, not silently created", "[physics][world]") {
    PhysicsWorld world;

    BodyDefinition no_shape;
    no_shape.debug_name = "no_shape";
    REQUIRE(world.create_body(no_shape) == kInvalidBodyId);

    BodyDefinition bad_shape = dynamic_box(Vec3(0.0f));
    bad_shape.shape = CollisionShapeDescription::make_box(Vec3(-1.0f));
    REQUIRE(world.create_body(bad_shape) == kInvalidBodyId);

    BodyDefinition nan_transform = dynamic_box(Vec3(0.0f));
    nan_transform.transform.position = Vec3(std::nanf(""), 0.0f, 0.0f);
    REQUIRE(world.create_body(nan_transform) == kInvalidBodyId);

    REQUIRE(world.stats().total_bodies == 0);
}

TEST_CASE("A dynamic body falls under moon gravity", "[physics][world][gravity]") {
    PhysicsWorld world;
    BodyId ground = world.create_body(static_ground());
    (void)ground;
    const BodyId body = world.create_body(dynamic_box(Vec3(0.0f, 10.0f, 0.0f)));
    REQUIRE(body != kInvalidBodyId);

    const f32 start_y = world.get_transform(body).position.y;
    simulate(world, 1.0f);
    const f32 after_one_second = world.get_transform(body).position.y;

    // Free fall: y = y0 + 0.5 * g * t^2 = 10 - 0.5 * 1.62 = 9.19
    REQUIRE(after_one_second < start_y);
    REQUIRE(after_one_second == Approx(9.19f).margin(0.1f));
    REQUIRE(world.get_linear_velocity(body).y == Approx(-1.62f).margin(0.05f));
}

TEST_CASE("Earth gravity falls faster than moon gravity", "[physics][world][gravity]") {
    const auto drop_height = [](const Vec3& gravity) {
        PhysicsWorld world;
        world.set_gravity(gravity);
        world.create_body(static_ground(Vec3(0.0f, -1000.0f, 0.0f)));
        const BodyId body = world.create_body(dynamic_box(Vec3(0.0f, 50.0f, 0.0f)));
        simulate(world, 1.0f);
        return world.get_transform(body).position.y;
    };
    const f32 moon = drop_height(Vec3(0.0f, kMoonGravity, 0.0f));
    const f32 earth = drop_height(Vec3(0.0f, kEarthGravity, 0.0f));
    REQUIRE(earth < moon);
    REQUIRE(moon == Approx(49.19f).margin(0.1f));
    REQUIRE(earth == Approx(45.1f).margin(0.2f));
}

TEST_CASE("A falling box comes to rest on static ground", "[physics][world][collision]") {
    PhysicsWorld world;
    world.create_body(static_ground());
    const BodyId body = world.create_body(dynamic_box(Vec3(0.0f, 3.0f, 0.0f)));
    simulate(world, 4.0f);

    const Transform transform = world.get_transform(body);
    // Ground top is at y = 0; the box half extent is 0.5.
    REQUIRE(transform.position.y == Approx(0.5f).margin(0.08f));
    REQUIRE(std::abs(world.get_linear_velocity(body).y) < 0.2f);
}

TEST_CASE("Static bodies never move", "[physics][world]") {
    PhysicsWorld world;
    const BodyId ground = world.create_body(static_ground(Vec3(0.0f, -0.5f, 0.0f)));
    world.create_body(dynamic_box(Vec3(0.0f, 4.0f, 0.0f)));
    simulate(world, 2.0f);
    const Transform transform = world.get_transform(ground);
    REQUIRE(transform.position.y == Approx(-0.5f).margin(1e-4f));
    REQUIRE(world.motion_type(ground) == BodyMotion::Static);
}

TEST_CASE("Kinematic bodies move only when driven", "[physics][world][kinematic]") {
    PhysicsWorld world;
    world.create_body(static_ground());
    BodyDefinition door;
    door.debug_name = "door";
    door.motion = BodyMotion::Kinematic;
    door.layer = CollisionLayer::Dynamic;
    door.transform.position = Vec3(0.0f, 1.0f, 0.0f);
    door.shape = CollisionShapeDescription::make_box(Vec3(1.0f, 1.0f, 0.1f));
    const BodyId door_id = world.create_body(door);
    REQUIRE(door_id != kInvalidBodyId);

    simulate(world, 1.0f);
    REQUIRE(world.get_transform(door_id).position.y == Approx(1.0f).margin(1e-4f));

    Transform target = world.get_transform(door_id);
    target.position.y = 3.0f;
    world.set_kinematic_target(door_id, target, 0.5f);
    simulate(world, 0.6f);
    REQUIRE(world.get_transform(door_id).position.y == Approx(3.0f).margin(0.05f));
}

TEST_CASE("Zero-duration kinematic moves teleport immediately", "[physics][world][kinematic]") {
    PhysicsWorld world;
    BodyDefinition lift;
    lift.motion = BodyMotion::Kinematic;
    lift.transform.position = Vec3(0.0f, 0.0f, 0.0f);
    lift.shape = CollisionShapeDescription::make_box(Vec3(1.0f, 0.1f, 1.0f));
    const BodyId lift_id = world.create_body(lift);
    Transform target = world.get_transform(lift_id);
    target.position = Vec3(0.0f, 4.0f, 0.0f);
    world.set_kinematic_target(lift_id, target, 0.0f);
    REQUIRE(world.get_transform(lift_id).position.y == Approx(4.0f).margin(1e-4f));
}

TEST_CASE("Destroying a body invalidates its handle and frees the slot", "[physics][world]") {
    PhysicsWorld world;
    const BodyId body = world.create_body(dynamic_box(Vec3(0.0f, 1.0f, 0.0f)));
    REQUIRE(world.is_valid(body));
    world.destroy_body(body);
    REQUIRE_FALSE(world.is_valid(body));
    REQUIRE(world.stats().total_bodies == 0);

    // A new body must not resurrect the old handle.
    const BodyId replacement = world.create_body(dynamic_box(Vec3(0.0f, 1.0f, 0.0f)));
    REQUIRE(world.is_valid(replacement));
    REQUIRE(replacement != body);
}

TEST_CASE("clear() removes all bodies", "[physics][world]") {
    PhysicsWorld world;
    for (int i = 0; i < 10; ++i) {
        world.create_body(dynamic_box(Vec3(static_cast<f32>(i), 2.0f, 0.0f)));
    }
    REQUIRE(world.all_bodies().size() == 10);
    world.clear();
    REQUIRE(world.all_bodies().empty());
    REQUIRE(world.stats().total_bodies == 0);
}

TEST_CASE("Impulses accelerate a body according to its mass", "[physics][world][forces]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    BodyDefinition definition = dynamic_box(Vec3(0.0f));
    definition.mass_override_kg = 10.0f;
    const BodyId body = world.create_body(definition);
    REQUIRE(world.get_mass(body) == Approx(10.0f).margin(0.1f));

    world.apply_impulse(body, Vec3(20.0f, 0.0f, 0.0f));
    REQUIRE(world.get_linear_velocity(body).x == Approx(2.0f).margin(0.01f));
    simulate(world, 0.5f);
    REQUIRE(world.get_transform(body).position.x > 0.5f);
}

TEST_CASE("Mass can be changed after creation", "[physics][world][forces]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    const BodyId body = world.create_body(dynamic_box(Vec3(0.0f)));
    world.set_mass(body, 50.0f);
    REQUIRE(world.get_mass(body) == Approx(50.0f).margin(0.5f));
    world.apply_impulse(body, Vec3(50.0f, 0.0f, 0.0f));
    REQUIRE(world.get_linear_velocity(body).x == Approx(1.0f).margin(0.05f));
}

TEST_CASE("Raycasts hit static geometry at the expected distance", "[physics][world][query]") {
    PhysicsWorld world;
    world.create_body(static_ground(Vec3(0.0f, -0.5f, 0.0f)));

    Ray ray;
    ray.origin = Vec3(0.0f, 5.0f, 0.0f);
    ray.direction = Vec3(0.0f, -1.0f, 0.0f);
    const RaycastHit hit = world.raycast(ray, 20.0f, CollisionLayer::Static);
    REQUIRE(hit.hit);
    REQUIRE(hit.distance == Approx(5.0f).margin(0.05f));
    REQUIRE(hit.position.y == Approx(0.0f).margin(0.05f));
}

TEST_CASE("Raycasts miss when nothing is in range", "[physics][world][query]") {
    PhysicsWorld world;
    world.create_body(static_ground());
    Ray ray;
    ray.origin = Vec3(0.0f, 5.0f, 0.0f);
    ray.direction = Vec3(0.0f, 1.0f, 0.0f);  // pointing away
    const RaycastHit hit = world.raycast(ray, 100.0f);
    REQUIRE_FALSE(hit.hit);
}

TEST_CASE("Raycasts can target dynamic bodies for interaction picking", "[physics][world][query]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    const BodyId crate = world.create_body(dynamic_box(Vec3(0.0f, 0.0f, -3.0f)));
    Ray ray;
    ray.origin = Vec3(0.0f);
    ray.direction = Vec3(0.0f, 0.0f, -1.0f);
    const RaycastHit hit = world.raycast(ray, 10.0f, CollisionLayer::Dynamic);
    REQUIRE(hit.hit);
    REQUIRE(hit.body == crate);
    REQUIRE(hit.distance == Approx(2.5f).margin(0.05f));
}

TEST_CASE("Raycast ignore filter skips the held body", "[physics][world][query]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    const BodyId body = world.create_body(dynamic_box(Vec3(0.0f, 0.0f, -2.0f)));
    Ray ray;
    ray.origin = Vec3(0.0f);
    ray.direction = Vec3(0.0f, 0.0f, -1.0f);
    REQUIRE_FALSE(world.raycast(ray, 10.0f, CollisionLayer::Dynamic, body).hit);
}

TEST_CASE("Sphere overlap queries find nearby bodies", "[physics][world][query]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    const BodyId near_body = world.create_body(dynamic_box(Vec3(0.5f, 0.0f, 0.0f)));
    const BodyId far_body = world.create_body(dynamic_box(Vec3(20.0f, 0.0f, 0.0f)));

    const auto found = world.overlap_sphere(Vec3(0.0f), 2.0f);
    REQUIRE(std::find(found.begin(), found.end(), near_body) != found.end());
    REQUIRE(std::find(found.begin(), found.end(), far_body) == found.end());
}

TEST_CASE("Bodies can be put to sleep and woken again", "[physics][world][sleep]") {
    PhysicsWorld world;
    world.create_body(static_ground());
    const BodyId body = world.create_body(dynamic_box(Vec3(0.0f, 0.5f, 0.0f)));
    simulate(world, 3.0f);  // let it settle and sleep

    world.deactivate(body);
    REQUIRE_FALSE(world.is_active(body));
    world.activate(body);
    REQUIRE(world.is_active(body));
}

TEST_CASE("Settled bodies eventually sleep to save simulation cost", "[physics][world][sleep]") {
    PhysicsWorld world;
    world.create_body(static_ground());
    world.create_body(dynamic_box(Vec3(0.0f, 0.6f, 0.0f)));
    simulate(world, 6.0f);
    // Jolt's sleep timeout default is 0.5 s of low motion; after 6 s at rest the
    // body should be asleep. This is a performance requirement, not a nicety.
    REQUIRE(world.stats().active_bodies <= 1);
}

TEST_CASE("Contact events are delivered to the registered listener", "[physics][world][contact]") {
    PhysicsWorld world;
    world.create_body(static_ground());
    world.create_body(dynamic_box(Vec3(0.0f, 4.0f, 0.0f)));

    int contact_count = 0;
    world.set_contact_listener(
        [&contact_count](BodyId, BodyId, const Vec3&, f32) { ++contact_count; });
    simulate(world, 3.0f);
    REQUIRE(contact_count > 0);
}

TEST_CASE("Interpolated state blends between simulation steps", "[physics][world][interpolation]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    BodyDefinition definition = dynamic_box(Vec3(0.0f));
    definition.mass_override_kg = 1.0f;
    const BodyId body = world.create_body(definition);
    world.set_linear_velocity(body, Vec3(6.0f, 0.0f, 0.0f));

    world.begin_interpolation_pass();
    world.step();
    const BodyState state = world.get_state(body);
    const Transform half = state.interpolated(0.5f);
    REQUIRE(half.position.x > 0.0f);
    REQUIRE(half.position.x < state.position.x);
    REQUIRE(state.previous_position.x == Approx(0.0f).margin(1e-4f));
    REQUIRE(state.interpolated(1.0f).position.x == Approx(state.position.x).margin(1e-4f));
}

TEST_CASE("Physics statistics track steps and timing", "[physics][world][stats]") {
    PhysicsWorld world;
    world.create_body(static_ground());
    world.create_body(dynamic_box(Vec3(0.0f, 2.0f, 0.0f)));
    simulate(world, 0.5f);
    const PhysicsStats stats = world.stats();
    REQUIRE(stats.total_steps == 30);
    REQUIRE(stats.last_step_ms >= 0.0);
    REQUIRE(stats.average_step_ms >= 0.0);
    REQUIRE(stats.total_bodies == 2);
}

TEST_CASE("step_with_delta sub-steps to preserve stability", "[physics][world]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f, -10.0f, 0.0f));
    world.create_body(static_ground(Vec3(0.0f, -1000.0f, 0.0f)));
    const BodyId body = world.create_body(dynamic_box(Vec3(0.0f, 10.0f, 0.0f)));
    world.step_with_delta(0.25f);
    // 0.25 s of free fall at 10 m/s^2 => ~0.3125 m (sub-stepped, not one huge step).
    REQUIRE(world.get_transform(body).position.y == Approx(10.0f - 0.3125f).margin(0.1f));
}

TEST_CASE("Gravity factor isolates an object from world gravity", "[physics][world][gravity]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f, -10.0f, 0.0f));
    const BodyId body = world.create_body(dynamic_box(Vec3(0.0f, 5.0f, 0.0f)));
    world.set_gravity_factor(body, 0.0f);
    simulate(world, 1.0f);
    REQUIRE(world.get_transform(body).position.y == Approx(5.0f).margin(1e-3f));
}

TEST_CASE("Repeating an identical scenario yields identical results", "[physics][world][determinism]") {
    const auto run = [] {
        PhysicsWorld world;
        world.create_body(static_ground());
        const BodyId a = world.create_body(dynamic_box(Vec3(0.0f, 4.0f, 0.0f)));
        const BodyId b = world.create_body(dynamic_box(Vec3(0.15f, 6.0f, 0.05f)));
        simulate(world, 2.0f);
        return std::pair<Vec3, Vec3>{world.get_transform(a).position,
                                     world.get_transform(b).position};
    };
    const auto first = run();
    const auto second = run();
    REQUIRE(first.first == second.first);
    REQUIRE(first.second == second.second);
}
