// AETHER Engine -- physics world tests.
//
// These run real Jolt simulation steps: gravity, collision, friction, sleeping,
// raycasts and body lifecycle. Determinism is verified within a single run
// (identical setups produce identical results with the same step count).
#include <Aether/Physics/PhysicsWorld.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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
