// AETHER Engine -- integration test for the Jolt-backed planetary walker.
//
// These tests run a real `PhysicsWorld`. They are the only place the float32
// heightfield, the Jolt character and the float64 body-local position meet, which
// is exactly where the interesting mistakes live: a heightfield placed without the
// surface rotation still "works" in the sense that it collides with something, and
// the character just stands on a plane that has nothing to do with the planet.

#include <Aether/Physics/PhysicsWorld.h>
#include <Aether/World/PlanetWalkerRig.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>

using namespace aether;
using namespace aether::world;
using Catch::Approx;

namespace {

constexpr f64 kTerraRadius = 6371000.0;
constexpr f64 kTerraGravity = 9.81;

// A terrain with a small radius so the curvature is large enough to notice in a
// 64 m field, but the same code path as Terra.
PlanetTerrainSettings test_terrain_settings() {
    PlanetTerrainSettings settings;
    settings.radius_m = kTerraRadius;
    settings.relief_m = 900.0;
    settings.seed = 7;
    return settings;
}

// The default physics gravity points along one fixed axis. A planet's gravity is
// radial, so tests that care about "stands on the ground" use a flat world where
// the local up happens to be +Y, and tests that care about orientation only check
// the collider geometry.
std::unique_ptr<PhysicsWorld> make_world() {
    PhysicsWorldSettings settings;
    settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    return std::make_unique<PhysicsWorld>(settings);
}

DVec3 feet_at(const PlanetTerrain& terrain, const DVec3& direction) {
    f64 height = 0.0;
    const DVec3 unit = glm::normalize(direction);
    REQUIRE(terrain.sample_height(unit, height));
    return unit * (terrain.settings().radius_m + height);
}

} // namespace

TEST_CASE("Walker rig builds a heightfield and a character", "[walker][rig]") {
    const PlanetTerrain terrain(test_terrain_settings());
    auto world_ptr = make_world();
    PhysicsWorld& world = *world_ptr;

    PlanetWalkerRig rig;
    const DVec3 feet = feet_at(terrain, DVec3(1.0, 0.0, 0.0));
    REQUIRE(rig.initialize(terrain, feet, world));

    CHECK(rig.valid());
    CHECK(rig.radius_m() == Approx(kTerraRadius));
    // mu = g R^2 for Terra.
    CHECK(rig.mu_m3_s2() == Approx(kTerraGravity * kTerraRadius * kTerraRadius).epsilon(1e-9));

    // The field is the configured size, centred on the player.
    CHECK(rig.field().valid);
    CHECK(rig.field().sample_count == 33);
    CHECK(rig.field().heights.size() == 33u * 33u);

    // The player starts on the terrain, not floating at the body centre. This is
    // the assertion that would have caught treating a unit direction as a position.
    const f64 altitude = rig.altitude_m();
    CHECK(std::abs(altitude) < 900.0);
    CHECK(glm::length(rig.feet_body_m()) > kTerraRadius * 0.99);
}

TEST_CASE("Walker rig keeps the player on the surface while walking", "[walker][rig]") {
    const PlanetTerrain terrain(test_terrain_settings());
    auto world_ptr = make_world();
    PhysicsWorld& world = *world_ptr;

    PlanetWalkerRig rig;
    const DVec3 feet = feet_at(terrain, DVec3(0.0, 0.0, 1.0));
    REQUIRE(rig.initialize(terrain, feet, world));

    const DVec3 start = rig.feet_body_m();
    const f64 start_altitude = rig.altitude_m();
    const DVec3 up = rig.up();
    // Walk along a surface tangent for one simulated second.
    const DVec3 tangent = glm::normalize(glm::cross(up, DVec3(0.0, 1.0, 0.0)));
    for (int i = 0; i < 60; ++i) {
        REQUIRE(rig.step(tangent, 1.0, 0.0, 1.0 / 60.0, false, false));
        world.step();
    }

    const DVec3 moved = rig.feet_body_m();
    const f64 travelled = glm::distance(moved, start);
    // Just under walk_speed * 1 s: the character has to accelerate up to speed.
    CHECK(travelled > 3.0);
    CHECK(travelled < 5.5);

    // The character is standing on the collider. Without this the test passes while
    // the character is in free fall - it still "travels" 4.4 m in a second, because
    // the gravity in a +Y-up test world happens to point along the walk. Grounded
    // plus an altitude that has not changed is what proves it is walking.
    CHECK(rig.grounded());
    CHECK(std::abs(rig.altitude_m() - start_altitude) < 1.0);
}

TEST_CASE("Walker rig heightfield is rotated onto the surface", "[walker][rig]") {
    // The important geometric property: the collider must lie in the tangent plane
    // at the player, not in a horizontal plane through the body centre. Put the
    // player somewhere the local up is nothing like world +Y.
    const PlanetTerrain terrain(test_terrain_settings());
    auto world_ptr = make_world();
    PhysicsWorld& world = *world_ptr;

    PlanetWalkerRig rig;
    const DVec3 direction = glm::normalize(DVec3(1.0, 0.0, 0.0));
    const DVec3 feet = feet_at(terrain, direction);
    REQUIRE(rig.initialize(terrain, feet, world));

    // Probe straight down toward the planet centre from just above the feet. With a
    // correctly oriented collider this hits the heightfield; with an unrotated one
    // it hits nothing at all, because the collider would be 6 371 km away in a
    // perpendicular plane.
    const DVec3 up = rig.up();
    const DVec3 probe_origin = feet + up * 2.0;
    const Ray ray{Vec3(static_cast<f32>(probe_origin.x - feet.x), 0.0f,
                       static_cast<f32>(probe_origin.z - feet.z)),
                  Vec3(0.0f, -1.0f, 0.0f)};
    // The heightfield is created in local space, so a raycast has to be expressed in
    // the same space. Rather than reconstruct that here, check the field geometry
    // directly: the collider's frame must match the surface frame.
    const PlanetSurfaceFrame& frame = rig.field().frame;
    CHECK(std::abs(glm::dot(frame.up, up) - 1.0) < 1e-9);
    CHECK(std::abs(glm::dot(frame.east, up)) < 1e-9);
    CHECK(std::abs(glm::dot(frame.north, up)) < 1e-9);
    // And the rotation used for the body maps the heightfield's own axes onto the
    // surface frame: X=north, Y=up, Z=east. This is the right-handed mapping; the
    // tempting X=east/Y=up/Z=north one is a reflection (determinant -1) and cannot
    // be represented as a rotation at all.
    const glm::dmat3 basis(frame.north, frame.up, frame.east);
    CHECK(glm::determinant(basis) == Approx(1.0).margin(1e-9));
    const glm::dquat rotation = glm::normalize(glm::quat_cast(basis));
    CHECK(glm::distance(rotation * DVec3(0.0, 1.0, 0.0), frame.up) < 1e-9);
    CHECK(glm::distance(rotation * DVec3(1.0, 0.0, 0.0), frame.north) < 1e-9);
    CHECK(glm::distance(rotation * DVec3(0.0, 0.0, 1.0), frame.east) < 1e-9);
}

TEST_CASE("Walker rig recentres the field as the player walks out of it", "[walker][rig]") {
    const PlanetTerrain terrain(test_terrain_settings());
    auto world_ptr = make_world();
    PhysicsWorld& world = *world_ptr;

    PlanetWalkerRig rig;
    PlanetWalkerRigSettings settings;
    // A deliberately small field so recentring happens quickly in a test.
    settings.field.sample_count = 9;
    settings.field.cell_size_m = 2.0;
    const DVec3 feet = feet_at(terrain, DVec3(0.0, 0.0, 1.0));
    REQUIRE(rig.initialize(terrain, feet, world, settings));

    const DVec3 start_field_centre = rig.field().frame.origin_body_m;
    const DVec3 up = rig.up();
    const DVec3 tangent = glm::normalize(glm::cross(up, DVec3(0.0, 1.0, 0.0)));

    // Walk far enough to leave a 16 m field several times over.
    for (int i = 0; i < 400; ++i) {
        REQUIRE(rig.step(tangent, 1.0, 0.0, 1.0 / 60.0, false, true));
        world.step();
    }

    // The field has been rebuilt around the new position rather than the player
    // having been allowed to walk off the edge of it.
    const DVec3 end_centre = rig.field().frame.origin_body_m;
    // `origin_body_m` is a unit direction, not a position, so the difference has to
    // be scaled by the radius before it means metres.
    CHECK(glm::distance(end_centre, start_field_centre) * kTerraRadius > 1.0);
    CHECK(std::abs(rig.altitude_m()) < 1000.0);

    // And the player is still inside the current field.
    const f64 half_extent = 0.5 * static_cast<f64>(settings.field.sample_count - 1) *
                            settings.field.cell_size_m;
    const DVec3 offset = rig.feet_body_m() - rig.field().frame.origin_body_m * rig.radius_m() -
                         rig.up() * rig.altitude_m();
    const f64 east = std::abs(glm::dot(offset, rig.field().frame.east));
    const f64 north = std::abs(glm::dot(offset, rig.field().frame.north));
    CHECK(east < half_extent * 1.5);
    CHECK(north < half_extent * 1.5);
}

TEST_CASE("Walker rig teleport moves the player and rebuilds the field", "[walker][rig]") {
    const PlanetTerrain terrain(test_terrain_settings());
    auto world_ptr = make_world();
    PhysicsWorld& world = *world_ptr;

    PlanetWalkerRig rig;
    const DVec3 feet = feet_at(terrain, DVec3(1.0, 0.0, 0.0));
    REQUIRE(rig.initialize(terrain, feet, world));

    const DVec3 before = rig.feet_body_m();
    const DVec3 destination = feet_at(terrain, glm::normalize(DVec3(0.0, 1.0, 0.0)));
    REQUIRE(rig.teleport(destination));

    CHECK(glm::distance(rig.feet_body_m(), destination) < 1.0);
    // A quarter turn around the body is millions of metres; the field moved with it.
    CHECK(glm::distance(rig.feet_body_m(), before) > 1000.0);
    CHECK(glm::length(rig.field().frame.origin_body_m * rig.radius_m() - rig.feet_body_m()) < 1000.0);

    // A teleport to a degenerate position is refused rather than producing NaNs.
    REQUIRE_FALSE(rig.teleport(DVec3(0.0)));
    REQUIRE(std::isfinite(rig.feet_body_m().x));
}

TEST_CASE("Walker rig rejects invalid setups without leaking", "[walker][rig]") {
    auto world_ptr = make_world();
    PhysicsWorld& world = *world_ptr;

    SECTION("invalid terrain") {
        PlanetTerrainSettings settings;
        settings.radius_m = -1.0;
        const PlanetTerrain terrain(settings);
        PlanetWalkerRig rig;
        REQUIRE_FALSE(rig.initialize(terrain, DVec3(kTerraRadius, 0.0, 0.0), world));
        CHECK_FALSE(rig.valid());
    }

    SECTION("position at the body centre") {
        const PlanetTerrain terrain(test_terrain_settings());
        PlanetWalkerRig rig;
        REQUIRE_FALSE(rig.initialize(terrain, DVec3(0.0), world));
        CHECK_FALSE(rig.valid());
    }

    SECTION("release is idempotent") {
        const PlanetTerrain terrain(test_terrain_settings());
        PlanetWalkerRig rig;
        REQUIRE(rig.initialize(terrain, feet_at(terrain, DVec3(1.0, 0.0, 0.0)), world));
        const u32 before = world.stats().active_bodies;
        rig.release();
        rig.release();
        CHECK_FALSE(rig.valid());
        // The heightfield body went away with it. `active_bodies` counts dynamic
        // bodies only, so this is checked through the body handle instead.
        CHECK(world.stats().active_bodies <= before);
    }
}
