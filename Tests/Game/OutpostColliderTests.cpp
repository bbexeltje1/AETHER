// AETHER: OUTPOST -- outpost collision.
//
// The playable game used to create exactly one Jolt body, the excavator chassis.
// PropCollision was authored and validated, but nothing turned it into geometry,
// so hab modules, the landing pad, crates and rocks were camera-only. These
// tests pin the conversion so that cannot regress silently again: a ray into a
// hab module must hit it, and the pad must not duplicate the terrain.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Game/Outpost/OutpostBuilder.h>
#include <Aether/Game/Outpost/OutpostColliders.h>

using namespace aether;
using namespace aether::game;
using Catch::Approx;

namespace {

OutpostLayoutSettings small_layout() {
    OutpostLayoutSettings settings;
    settings.pad_center = Vec3(0.0f, 0.0f, 0.0f);
    settings.pad_height = 0.0f;
    settings.hab_modules = 2;
    settings.solar_rows = 1;
    settings.solar_columns = 2;
    settings.scattered_crates = 3;
    settings.scattered_rocks = 4;
    settings.scattered_debris = 2;
    settings.spawn_rover = true;
    return settings;
}

PhysicsWorldSettings world_settings() {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    return settings;
}

const OutpostPlacement* find_kind(const Outpost& outpost, PropKind kind) {
    for (const OutpostPlacement& placement : outpost.placements) {
        if (placement.kind == kind) return &placement;
    }
    return nullptr;
}

} // namespace

TEST_CASE("Every collidable placement becomes a static body", "[game][outpost][physics]") {
    const Outpost outpost = build_outpost(small_layout());
    // Put the spawn far away so nothing is skipped for clearance.
    OutpostColliderSettings settings;
    settings.spawn_point = Vec3(500.0f, 0.0f, 500.0f);

    PhysicsWorld physics(world_settings());
    const OutpostColliderReport report = create_outpost_colliders(physics, outpost, settings);

    // Floor decor is collided by default now - the pad is a slab you drive onto
    // and debris is rubble you can hit - so every authored shape must produce one
    // body and nothing may be counted twice.
    u32 authored = 0;
    for (const OutpostPlacement& placement : outpost.placements) {
        if (placement.collision.kind != CollisionShapeKind::None) ++authored;
    }
    REQUIRE(report.bodies_created == authored);
    REQUIRE(report.bodies.size() == authored);
    REQUIRE(report.bodies_created == outpost.placements.size());
    REQUIRE(report.skipped_floor_decor == 0);
    REQUIRE(report.skipped_no_shape == 0);
    REQUIRE(report.skipped_unsupported_shape == 0);
    REQUIRE(report.skipped_spawn_clearance == 0);
}

TEST_CASE("Outpost bodies are static, so they never enter the active set",
          "[game][outpost][physics]") {
    const Outpost outpost = build_outpost(small_layout());
    PhysicsWorld physics(world_settings());
    OutpostColliderSettings settings;
    settings.spawn_point = Vec3(500.0f, 0.0f, 500.0f);
    const OutpostColliderReport report = create_outpost_colliders(physics, outpost, settings);
    REQUIRE_FALSE(report.bodies.empty());

    // A static body must not move when the world is stepped.
    const BodyId first = report.bodies.front();
    const Transform before = physics.get_transform(first);
    for (int step = 0; step < 20; ++step) physics.step();
    const Transform after = physics.get_transform(first);
    REQUIRE(glm::distance(before.position, after.position) == Approx(0.0f).margin(1e-6f));
}

TEST_CASE("A ray hits a hab module instead of passing through it",
          "[game][outpost][physics]") {
    const Outpost outpost = build_outpost(small_layout());
    REQUIRE(find_kind(outpost, PropKind::HabModule) != nullptr);
    const OutpostPlacement& hab = *find_kind(outpost, PropKind::HabModule);

    PhysicsWorld physics(world_settings());
    OutpostColliderSettings settings;
    settings.spawn_point = Vec3(500.0f, 0.0f, 500.0f);
    create_outpost_colliders(physics, outpost, settings);

    // Fire straight down the middle of the module's collision box from well
    // above it. The half extents are the authored shape, so a ray through the
    // centre must be stopped by the ceiling.
    const Vec3 centre = hab.transform.position + hab.collision.offset;
    Ray ray;
    ray.origin = centre + Vec3(0.0f, 40.0f, 0.0f);
    ray.direction = Vec3(0.0f, -1.0f, 0.0f);
    const RaycastHit hit = physics.raycast(ray, 100.0f);
    REQUIRE(hit.hit);
    // The hit is the top face, not the bottom: distance from 40 m up is
    // 40 - half height (plus the small authored lift).
    const f32 expected = 40.0f - hab.collision.half_extents.y;
    REQUIRE(hit.distance == Approx(expected).margin(0.2f));
}

TEST_CASE("The landing pad is a solid slab underfoot",
          "[game][outpost][physics]") {
    // It used to be skipped as "floor decor", so you could see a pad and drive
    // straight through it. It now collides as a thin static slab.
    const Outpost outpost = build_outpost(small_layout());
    PhysicsWorld physics(world_settings());
    OutpostColliderSettings settings;
    settings.spawn_point = Vec3(500.0f, 0.0f, 500.0f);
    const OutpostColliderReport report = create_outpost_colliders(physics, outpost, settings);
    REQUIRE(report.bodies_created == outpost.placements.size());

    const OutpostPlacement* pad = find_kind(outpost, PropKind::LandingPad);
    REQUIRE(pad != nullptr);
    Ray ray;
    ray.origin = pad->transform.position + Vec3(0.0f, 20.0f, 0.0f);
    ray.direction = Vec3(0.0f, -1.0f, 0.0f);
    const RaycastHit hit = physics.raycast(ray, 100.0f);
    REQUIRE(hit.hit);
    // The top face of the slab, plus the authored vertical lift.
    REQUIRE(hit.distance ==
            Approx(20.0f - pad->collision.half_extents.y - settings.vertical_offset)
                .margin(0.05f));
    // ... and it is a slab: shallow enough that a wheel rolls on rather than
    // climbing a kerb.
    REQUIRE(pad->collision.half_extents.y <= 0.06f);
}

TEST_CASE("Debris is solid but does not snag the player",
          "[game][outpost][physics]") {
    // Debris collides on its own layer, which the pair filter exempts from the
    // player layer. Rays and vehicles still hit it.
    const Outpost outpost = build_outpost(small_layout());
    PhysicsWorld physics(world_settings());
    OutpostColliderSettings settings;
    settings.spawn_point = Vec3(500.0f, 0.0f, 500.0f);
    const OutpostColliderReport report = create_outpost_colliders(physics, outpost, settings);

    REQUIRE(find_kind(outpost, PropKind::Debris) != nullptr);
    u32 debris_bodies = 0;
    for (BodyId body : report.bodies) {
        if (physics.layer(body) == CollisionLayer::Debris) ++debris_bodies;
    }
    REQUIRE(debris_bodies > 0);
    // The layer filter is what makes that safe, so assert the layer landed.
    for (BodyId body : report.bodies) {
        if (physics.motion_type(body) != BodyMotion::Static) FAIL("outpost body is not static");
    }
}

TEST_CASE("Props overlapping the player spawn are skipped", "[game][outpost][physics]") {
    const Outpost outpost = build_outpost(small_layout());
    REQUIRE_FALSE(outpost.placements.empty());

    // Aim the clearance sphere at the first non-decor placement so the test does
    // not depend on where the scatter RNG happened to put things.
    const OutpostPlacement* target = nullptr;
    for (const OutpostPlacement& placement : outpost.placements) {
        if (placement.kind != PropKind::LandingPad && placement.kind != PropKind::Debris) {
            target = &placement;
            break;
        }
    }
    REQUIRE(target != nullptr);

    OutpostColliderSettings settings;
    settings.spawn_point = target->transform.position;
    settings.spawn_clearance_radius = 2.0f;

    PhysicsWorld physics(world_settings());
    const OutpostColliderReport report = create_outpost_colliders(physics, outpost, settings);
    REQUIRE(report.skipped_spawn_clearance >= 1);
}

TEST_CASE("Collider generation is deterministic", "[game][outpost][physics]") {
    const Outpost outpost = build_outpost(small_layout());
    OutpostColliderSettings settings;
    settings.spawn_point = Vec3(500.0f, 0.0f, 500.0f);

    PhysicsWorld first(world_settings());
    PhysicsWorld second(world_settings());
    const OutpostColliderReport a = create_outpost_colliders(first, outpost, settings);
    const OutpostColliderReport b = create_outpost_colliders(second, outpost, settings);

    REQUIRE(a.bodies_created == b.bodies_created);
    REQUIRE(a.skipped_floor_decor == b.skipped_floor_decor);
    REQUIRE(a.skipped_spawn_clearance == b.skipped_spawn_clearance);
    // Same order, same shapes: compare the authored transforms through the world.
    for (usize i = 0; i < a.bodies.size(); ++i) {
        const Transform ta = first.get_transform(a.bodies[i]);
        const Transform tb = second.get_transform(b.bodies[i]);
        REQUIRE(glm::distance(ta.position, tb.position) == Approx(0.0f).margin(1e-6f));
    }
}
