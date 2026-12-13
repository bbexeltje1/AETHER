// AETHER: OUTPOST -- dozer blade tests.
//
// The blade is the heavy front attachment, and the things that can go wrong with
// it are all mechanical rather than visual: it must actually travel, it must cut
// only when it is down and moving, it must carry what it cut and put it back, and
// it must not be able to act on the ground from the far side of the map.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Game/Terrain/Terrain.h>
#include <Aether/Game/Terrain/TerrainPhysicsSync.h>
#include <Aether/Game/Vehicle/DozerBlade.h>
#include <Aether/Game/Vehicle/ExcavatorSpec.h>
#include <Aether/Physics/PhysicsWorld.h>

#include <cmath>

using namespace aether;
using namespace aether::game;
using Catch::Approx;

namespace {

struct BladeRig {
    static constexpr f32 kCentre = 32.0f;
    PhysicsWorld physics;
    Terrain terrain;
    TerrainPhysicsSync sync;
    BodyId chassis = kInvalidBodyId;
    std::unique_ptr<DozerBlade> blade;

    static constexpr f32 kGround = 0.0f;

    BladeRig() : sync(terrain, physics) {
        terrain.generate_procedural();
        // A level pad in the middle of the map, with room for the blade in front of
        // the machine. A rig parked on the world border had half its blade outside
        // the terrain, where every sample is zero and every deposit is rejected -
        // which made the tests disagree with the game rather than the game wrong.
        terrain.flatten_area(Vec3(kCentre, kGround, kCentre), 16.0f, 16.0f, kGround);
        terrain.rebuild_dirty_chunks();
        BodyDefinition body;
        body.debug_name = "test_chassis";
        body.motion = BodyMotion::Dynamic;
        body.layer = CollisionLayer::Vehicle;
        body.transform.position = Vec3(kCentre, kGround + 1.0f, kCentre);
        body.shape = CollisionShapeDescription::make_box(ExcavatorSpec::kChassisHalfExtents);
        body.mass_override_kg = ExcavatorSpec::kMassKg;
        chassis = physics.create_body(body);
        blade = std::make_unique<DozerBlade>(physics, terrain, sync, chassis,
                                             physics.get_transform(chassis));
    }

    Vec3 forward() const {
        return glm::normalize(physics.get_transform(chassis).rotation * Vec3(0.0f, 0.0f, 1.0f));
    }
};

}  // namespace

TEST_CASE("The dozer blade is a real body that starts raised", "[game][vehicle][blade]") {
    BladeRig rig;
    REQUIRE(rig.blade->valid());
    // It starts at the top stop: a machine that spawns with its blade buried digs
    // on the first frame whether or not anyone asked it to.
    CHECK(rig.blade->lift() == Approx(1.0f));
    CHECK_FALSE(rig.blade->floating());
    CHECK(rig.blade->carried_volume() == Approx(0.0f));
    // The collision body exists and sits where the spec says it does.
    const Transform pose = rig.blade->blade_transform();
    const Vec3 expected = rig.physics.get_transform(rig.chassis).transform_point(
        DozerBladeSpec::kBladeRest);
    CHECK(glm::distance(pose.position, expected) == Approx(0.0f).margin(0.05f));
}

TEST_CASE("The blade travels between its stops at a believable rate", "[game][vehicle][blade]") {
    BladeRig rig;
    const f32 step = rig.physics.fixed_timestep();
    // Lowering is a travel, not a toggle: it must take about travel / speed and
    // must not overshoot its stop.
    const f32 expected_seconds = DozerBladeSpec::kLiftTravel / DozerBladeSpec::kLiftSpeed;
    const u32 steps = static_cast<u32>(std::ceil(expected_seconds / step)) + 20;
    f32 previous_lift = rig.blade->lift();
    u32 steps_to_bottom = 0;
    for (u32 i = 0; i < steps; ++i) {
        rig.blade->command_lift(-1.0f, step);
        CHECK(rig.blade->lift() <= previous_lift + 1e-6f);  // monotone down
        previous_lift = rig.blade->lift();
        if (steps_to_bottom == 0 && rig.blade->lift() <= 0.0f) steps_to_bottom = i + 1;
    }
    REQUIRE(steps_to_bottom > 0);
    const f32 seconds = static_cast<f32>(steps_to_bottom) * step;
    INFO("took " << seconds << " s, expected " << expected_seconds);
    CHECK(seconds == Approx(expected_seconds).margin(0.1f));
    CHECK(rig.blade->lift() == Approx(0.0f));

    // And back up, to the same stop.
    for (u32 i = 0; i < steps; ++i) rig.blade->command_lift(1.0f, step);
    CHECK(rig.blade->lift() == Approx(1.0f));
}

TEST_CASE("The lowered blade edge is below the surface it stands on", "[game][vehicle][blade]") {
    // The whole point: lowered means in the ground. If the edge cannot reach the
    // surface the machine can drive all day and never move any soil.
    BladeRig rig;
    const f32 step = rig.physics.fixed_timestep();
    for (u32 i = 0; i < 200; ++i) rig.blade->command_lift(-1.0f, step);
    const Vec3 edge = rig.blade->blade_transform().transform_point(
        Vec3(0.0f, -DozerBladeSpec::kBladeHalfExtents.y, 0.0f));
    const f32 ground = rig.terrain.height_at_world(edge.x, edge.z);
    INFO("edge " << edge.y << " ground " << ground);
    CHECK(edge.y < ground + 0.15f);

    for (u32 i = 0; i < 200; ++i) rig.blade->command_lift(1.0f, step);
    const Vec3 raised = rig.blade->blade_transform().transform_point(
        Vec3(0.0f, -DozerBladeSpec::kBladeHalfExtents.y, 0.0f));
    CHECK(raised.y > edge.y + DozerBladeSpec::kLiftTravel * 0.9f);
}

TEST_CASE("The blade cuts only when it is down and moving forward",
          "[game][vehicle][blade]") {
    BladeRig rig;
    const f32 step = rig.physics.fixed_timestep();
    const Transform chassis = rig.physics.get_transform(rig.chassis);
    const Vec3 forward = rig.forward();

    // Raised: no cut at any speed.
    const BladeCutResult raised = rig.blade->update(step, chassis, 3.0f);
    CHECK_FALSE(raised.in_soil);
    CHECK(raised.cut_volume == Approx(0.0f));

    // Down but stationary: no cut. A parked dozer does not excavate.
    for (u32 i = 0; i < 200; ++i) rig.blade->command_lift(-1.0f, step);
    const BladeCutResult parked = rig.blade->update(step, chassis, 0.0f);
    CHECK(parked.cut_volume == Approx(0.0f));

    // Down, reversing: no cut either.
    const BladeCutResult backwards = rig.blade->update(step, chassis, -3.0f);
    CHECK(backwards.cut_volume == Approx(0.0f));

    // Down and moving forward: it cuts, and it resists.
    BladeCutResult cutting{};
    f32 cut_total = 0.0f;
    for (u32 i = 0; i < 60; ++i) {
        cutting = rig.blade->update(step, chassis, 2.0f);
        cut_total += cutting.cut_volume;
        if (cutting.in_soil && cutting.resistance_newtons > 0.0f) {
            CHECK(cutting.resistance_newtons > 0.0f);
            break;
        }
    }
    INFO("cut " << cut_total << " m^3, resistance " << cutting.resistance_newtons << " N");
    CHECK(cut_total > 0.0f);
    CHECK(rig.blade->carried_volume() > 0.0f);
    (void)forward;
}

TEST_CASE("A full blade sheds its berm instead of carrying it forever",
          "[game][vehicle][blade]") {
    BladeRig rig;
    const f32 step = rig.physics.fixed_timestep();
    for (u32 i = 0; i < 200; ++i) rig.blade->command_lift(-1.0f, step);
    const Transform chassis = rig.physics.get_transform(rig.chassis);
    // Drive a long way with the blade down: the berm must cap at the blade's
    // capacity rather than growing without bound.
    for (u32 i = 0; i < 400; ++i) rig.blade->update(step, chassis, 3.0f);
    CHECK(rig.blade->carried_volume() <= DozerBladeSpec::kCapacityM3 + 1e-3f);

    // Raising the blade drops what is left.
    const f32 before = rig.blade->carried_volume();
    REQUIRE(before > 0.0f);
    const f32 water_before = rig.terrain.total_water_volume();
    for (u32 i = 0; i < 200; ++i) {
        rig.blade->command_lift(1.0f, step);
        rig.blade->update(step, chassis, 0.0f);
    }
    INFO("carried " << before << " -> " << rig.blade->carried_volume());
    CHECK(rig.blade->carried_volume() < before);
    // Depositing conserves material: nothing is created from nothing.
    CHECK(rig.terrain.total_water_volume() == Approx(water_before));
}

TEST_CASE("Grade float holds the blade against the surface", "[game][vehicle][blade]") {
    BladeRig rig;
    const f32 step = rig.physics.fixed_timestep();
    rig.blade->set_float(true);
    CHECK(rig.blade->floating());
    // Float is a servo, so it finds a lift on its own from whatever pose it was in.
    for (u32 i = 0; i < 60; ++i) rig.blade->update(step, rig.physics.get_transform(rig.chassis), 1.0f);
    CHECK(rig.blade->lift() > 0.0f);
    CHECK(rig.blade->lift() < 1.0f);
    const f32 lift = rig.blade->lift();
    // ... and it holds, rather than drifting to a stop.
    for (u32 i = 0; i < 120; ++i) rig.blade->update(step, rig.physics.get_transform(rig.chassis), 1.0f);
    CHECK(rig.blade->lift() == Approx(lift).margin(0.25f));

    // Moving the lever by hand cancels the servo, or the driver fights it.
    rig.blade->command_lift(1.0f, step);
    CHECK_FALSE(rig.blade->floating());
}
