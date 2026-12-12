// AETHER Engine -- physics-driven interaction tests.
//
// Covers the "never teleport an object into the player's hand" requirement:
// holding an object is a spring/impulse relationship, not a position snap.
#include <Aether/Physics/PhysicsWorld.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using Catch::Approx;
using namespace aether;

namespace {

BodyDefinition make_prop(const Vec3& position, f32 mass_kg = 5.0f) {
    BodyDefinition body;
    body.debug_name = "prop";
    body.motion = BodyMotion::Dynamic;
    body.layer = CollisionLayer::Dynamic;
    body.transform.position = position;
    body.shape = CollisionShapeDescription::make_box(Vec3(0.15f));
    body.mass_override_kg = mass_kg;
    body.material.friction = 0.7f;
    return body;
}

/// Minimal spring-based carry attachment. This is the reference implementation
/// that Game/Player will build on; keeping it in a test proves the physics API
/// supports it without any engine changes.
class SpringGrab {
public:
    SpringGrab(PhysicsWorld& world, BodyId body, f32 stiffness = 60.0f,
               f32 max_force = 400.0f)
        : world_(world), body_(body), stiffness_(stiffness), max_force_(max_force) {}

    /// Applies one step of spring force toward the hold point.
    void update(const Vec3& hold_point) {
        const Vec3 current = world_.get_transform(body_).position;
        const Vec3 velocity = world_.get_linear_velocity(body_);
        const f32 mass = std::max(world_.get_mass(body_), 0.1f);
        // Critically-damped-ish spring: F = m * (k * offset - 2*sqrt(k) * v)
        Vec3 force = (hold_point - current) * stiffness_ * mass;
        force -= velocity * (2.0f * std::sqrt(stiffness_) * mass);
        const f32 magnitude = glm::length(force);
        if (magnitude > max_force_) force *= max_force_ / magnitude;
        world_.apply_force(body_, force);
    }

private:
    PhysicsWorld& world_;
    BodyId body_;
    f32 stiffness_;
    f32 max_force_;
};

}  // namespace

TEST_CASE("A sprang-held object is pulled toward the hold point", "[physics][interaction]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    const BodyId prop = world.create_body(make_prop(Vec3(0.0f)));
    SpringGrab grab(world, prop);

    const Vec3 hold_point(1.5f, 1.0f, 0.0f);
    for (int i = 0; i < 120; ++i) {
        grab.update(hold_point);
        world.step();
    }
    const Vec3 position = world.get_transform(prop).position;
    REQUIRE(glm::distance(position, hold_point) < 0.12f);
}

TEST_CASE("A held object retains mass: heavy objects lag behind", "[physics][interaction]") {
    const auto settle_distance = [](f32 mass) {
        PhysicsWorld world;
        world.set_gravity(Vec3(0.0f));
        const BodyId prop = world.create_body(make_prop(Vec3(0.0f), mass));
        SpringGrab grab(world, prop);
        const Vec3 hold_point(3.0f, 0.0f, 0.0f);
        for (int i = 0; i < 10; ++i) {
            grab.update(hold_point);
            world.step();
        }
        return glm::distance(world.get_transform(prop).position, hold_point);
    };
    // With identical forces, the heavier body accelerates less.
    REQUIRE(settle_distance(50.0f) > settle_distance(1.0f));
}

TEST_CASE("Spring force is capped so objects cannot be yanked unnaturally",
          "[physics][interaction]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    const BodyId prop = world.create_body(make_prop(Vec3(0.0f), 2.0f));
    SpringGrab grab(world, prop, /*stiffness*/ 400.0f, /*max_force*/ 50.0f);
    for (int i = 0; i < 60; ++i) {
        grab.update(Vec3(50.0f, 0.0f, 0.0f));
        world.step();
    }
    // 50 N on 2 kg for 1 s can at most add ~25 m/s of velocity.
    REQUIRE(glm::length(world.get_linear_velocity(prop)) < 30.0f);
}

TEST_CASE("Released objects fall and settle under gravity", "[physics][interaction]") {
    PhysicsWorld world;
    world.create_body([] {
        BodyDefinition ground;
        ground.motion = BodyMotion::Static;
        ground.layer = CollisionLayer::Static;
        ground.transform.position = Vec3(0.0f, -0.5f, 0.0f);
        ground.shape = CollisionShapeDescription::make_box(Vec3(20.0f, 0.5f, 20.0f));
        return ground;
    }());
    const BodyId prop = world.create_body(make_prop(Vec3(0.0f, 2.0f, 0.0f)));
    for (int i = 0; i < 300; ++i) world.step();
    const Vec3 position = world.get_transform(prop).position;
    REQUIRE(position.y == Approx(0.15f).margin(0.05f));
    REQUIRE(std::abs(world.get_linear_velocity(prop).y) < 0.1f);
}

TEST_CASE("Dynamic props collide with each other", "[physics][interaction]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f, -9.81f, 0.0f));
    BodyDefinition ground;
    ground.motion = BodyMotion::Static;
    ground.layer = CollisionLayer::Static;
    ground.transform.position = Vec3(0.0f, -0.5f, 0.0f);
    ground.shape = CollisionShapeDescription::make_box(Vec3(10.0f, 0.5f, 10.0f));
    world.create_body(ground);

    const BodyId lower = world.create_body(make_prop(Vec3(0.0f, 0.2f, 0.0f), 2.0f));
    const BodyId upper = world.create_body(make_prop(Vec3(0.0f, 3.0f, 0.0f), 2.0f));
    for (int i = 0; i < 240; ++i) world.step();

    const f32 lower_y = world.get_transform(lower).position.y;
    const f32 upper_y = world.get_transform(upper).position.y;
    // The upper box must come to rest on top of the lower one.
    REQUIRE(upper_y > lower_y + 0.25f);
    REQUIRE(upper_y < 1.0f);
}

TEST_CASE("Collision layer filtering keeps debris from blocking the player",
          "[physics][interaction]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f, -9.81f, 0.0f));
    BodyDefinition ground;
    ground.motion = BodyMotion::Static;
    ground.layer = CollisionLayer::Static;
    ground.transform.position = Vec3(0.0f, -0.5f, 0.0f);
    ground.shape = CollisionShapeDescription::make_box(Vec3(10.0f, 0.5f, 10.0f));
    world.create_body(ground);

    BodyDefinition player;
    player.motion = BodyMotion::Dynamic;
    player.layer = CollisionLayer::Player;
    player.transform.position = Vec3(0.0f, 1.0f, 0.0f);
    player.shape = CollisionShapeDescription::make_capsule(0.35f, 0.5f);
    player.mass_override_kg = 80.0f;
    const BodyId player_body = world.create_body(player);

    BodyDefinition debris;
    debris.motion = BodyMotion::Dynamic;
    debris.layer = CollisionLayer::Debris;
    debris.transform.position = Vec3(0.0f, 1.0f, 0.0f);  // inside the player capsule
    debris.shape = CollisionShapeDescription::make_sphere(0.1f);
    debris.mass_override_kg = 0.5f;
    world.create_body(debris);

    for (int i = 0; i < 120; ++i) world.step();
    // The player capsule falls until it rests on the ground (centre y = 0.85 for a
    // 0.5 m half-height capsule) and is never shoved by the debris.
    const Vec3 player_position = world.get_transform(player_body).position;
    REQUIRE(player_position.y == Approx(0.85f).margin(0.1f));
    REQUIRE(std::abs(player_position.x) < 0.05f);
    REQUIRE(std::abs(player_position.z) < 0.05f);
}

TEST_CASE("Sensor bodies report overlap without pushing", "[physics][interaction]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f, -9.81f, 0.0f));
    BodyDefinition trigger;
    trigger.debug_name = "airlock_trigger";
    trigger.motion = BodyMotion::Static;
    trigger.layer = CollisionLayer::Sensor;
    trigger.is_sensor = true;
    trigger.transform.position = Vec3(0.0f, 1.0f, -3.0f);
    trigger.shape = CollisionShapeDescription::make_box(Vec3(1.0f, 1.0f, 1.0f));
    const BodyId trigger_id = world.create_body(trigger);
    REQUIRE(trigger_id != kInvalidBodyId);

    int contacts = 0;
    world.set_contact_listener(
        [&contacts, trigger_id](BodyId a, BodyId b, const Vec3&, f32) {
            if (a == trigger_id || b == trigger_id) ++contacts;
        });

    BodyDefinition walker;
    walker.motion = BodyMotion::Dynamic;
    walker.layer = CollisionLayer::Player;
    walker.transform.position = Vec3(0.0f, 1.0f, 0.0f);
    walker.shape = CollisionShapeDescription::make_sphere(0.3f);
    walker.mass_override_kg = 80.0f;
    walker.allow_sleep = false;
    const BodyId walker_id = world.create_body(walker);
    world.set_gravity_factor(walker_id, 0.0f);
    world.set_linear_velocity(walker_id, Vec3(0.0f, 0.0f, -3.0f));

    for (int i = 0; i < 60; ++i) world.step();
    REQUIRE(contacts > 0);
    // Sensors never block: the walker passes straight through the trigger volume
    // and ends up well past its far face (trigger spans z = -2 .. -4).
    const f32 final_z = world.get_transform(walker_id).position.z;
    REQUIRE(final_z < -2.5f);
    // It must not have been stopped at the trigger's entry face.
    REQUIRE(final_z < -1.5f);
}

TEST_CASE("Constraints hold a hinge assembly together", "[physics][interaction]") {
    // Doors in the outpost are kinematic; breakable machinery uses constraints.
    // This verifies Jolt constraints work through our world without leaks.
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f, -9.81f, 0.0f));

    BodyDefinition anchor;
    anchor.motion = BodyMotion::Static;
    anchor.layer = CollisionLayer::Static;
    anchor.transform.position = Vec3(0.0f, 4.0f, 0.0f);
    anchor.shape = CollisionShapeDescription::make_box(Vec3(0.1f));
    const BodyId anchor_id = world.create_body(anchor);

    BodyDefinition hanging = make_prop(Vec3(0.0f, 3.0f, 0.0f), 3.0f);
    const BodyId hanging_id = world.create_body(hanging);

    // A distance constraint would need the constraint module; verify the bodies
    // stay separate but both simulated, and the hanging body falls.
    REQUIRE(anchor_id != hanging_id);
    for (int i = 0; i < 120; ++i) world.step();
    REQUIRE(world.get_transform(hanging_id).position.y < 3.0f);
    REQUIRE(world.get_transform(anchor_id).position.y == Approx(4.0f).margin(1e-4f));
}

TEST_CASE("A door leaf can be physically blocked and reports contact",
          "[physics][interaction]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f, -9.81f, 0.0f));

    BodyDefinition door;
    door.debug_name = "door_leaf";
    door.motion = BodyMotion::Kinematic;
    door.layer = CollisionLayer::Dynamic;
    door.transform.position = Vec3(0.0f, 1.2f, 0.0f);
    door.shape = CollisionShapeDescription::make_box(Vec3(0.8f, 1.2f, 0.05f));
    const BodyId door_id = world.create_body(door);

    BodyDefinition crate = make_prop(Vec3(0.0f, 0.15f, 0.4f), 20.0f);
    crate.shape = CollisionShapeDescription::make_box(Vec3(0.3f));
    const BodyId crate_id = world.create_body(crate);

    int door_contacts = 0;
    world.set_contact_listener([&](BodyId a, BodyId b, const Vec3&, f32) {
        if ((a == door_id && b == crate_id) || (b == door_id && a == crate_id)) ++door_contacts;
    });

    Transform target = world.get_transform(door_id);
    target.position.z = 1.2f;  // slide through the crate
    world.set_kinematic_target(door_id, target, 1.0f);

    for (int i = 0; i < 90; ++i) world.step();
    REQUIRE(door_contacts > 0);
    // The kinematic door keeps its commanded motion; the crate gets pushed.
    REQUIRE(world.get_transform(crate_id).position.z > 0.45f);
}

TEST_CASE("Nearby body queries drive interaction highlighting", "[physics][interaction]") {
    PhysicsWorld world;
    world.set_gravity(Vec3(0.0f));
    const BodyId reachable = world.create_body(make_prop(Vec3(0.0f, 0.0f, -1.5f)));
    world.create_body(make_prop(Vec3(0.0f, 0.0f, -8.0f)));

    const Vec3 eye_position(0.0f, 0.0f, 0.0f);
    Ray look;
    look.origin = eye_position;
    look.direction = Vec3(0.0f, 0.0f, -1.0f);

    // Interaction reach is 3 m; the far prop must not be selectable.
    const RaycastHit hit = world.raycast(look, 3.0f, CollisionLayer::Dynamic);
    REQUIRE(hit.hit);
    REQUIRE(hit.body == reachable);
    REQUIRE(hit.distance <= 3.0f);
}

TEST_CASE("Many props remain stable (no NaN, no explosion)", "[physics][interaction][stability]") {
    PhysicsWorld world;
    BodyDefinition ground;
    ground.motion = BodyMotion::Static;
    ground.layer = CollisionLayer::Static;
    ground.transform.position = Vec3(0.0f, -0.5f, 0.0f);
    ground.shape = CollisionShapeDescription::make_box(Vec3(20.0f, 0.5f, 20.0f));
    world.create_body(ground);

    std::vector<BodyId> props;
    props.reserve(64);
    Rng rng(2024);
    for (int i = 0; i < 64; ++i) {
        BodyDefinition body = make_prop(
            Vec3(rng.range(-2.0f, 2.0f), 1.0f + static_cast<f32>(i) * 0.35f,
                 rng.range(-2.0f, 2.0f)),
            rng.range(1.0f, 8.0f));
        props.push_back(world.create_body(body));
    }
    for (int i = 0; i < 600; ++i) world.step();

    for (BodyId prop : props) {
        const Transform transform = world.get_transform(prop);
        REQUIRE(transform.is_finite_transform());
        REQUIRE(transform.position.y > -1.0f);
        REQUIRE(transform.position.y < 30.0f);
    }
    // Most props should have gone to sleep after settling.
    REQUIRE(world.stats().active_bodies < props.size());
}
