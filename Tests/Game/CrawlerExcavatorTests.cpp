#include <Aether/Game/Vehicle/CrawlerExcavator.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using Catch::Approx;
using namespace aether;
using namespace aether::game;

TEST_CASE("Crawler excavator owns a tracked chassis and articulated Jolt arm",
          "[game][excavator][tracked]") {
    PhysicsWorldSettings world_settings;
    world_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    world_settings.fixed_timestep = 1.0f / 60.0f;
    PhysicsWorld physics(world_settings);

    TerrainSettings terrain_settings;
    terrain_settings.chunk_resolution = 16;
    terrain_settings.chunk_count_x = 4;
    terrain_settings.chunk_count_z = 4;
    terrain_settings.cell_size = 1.0f;
    terrain_settings.height_scale = 0.0f;
    Terrain terrain(terrain_settings);
    terrain.generate_procedural();
    TerrainPhysicsSync terrain_sync(terrain, physics);

    const f32 x = terrain.settings().world_size_x() * 0.5f;
    const f32 z = terrain.settings().world_size_z() * 0.5f;
    const f32 ground = terrain.height_at_world(x, z);
    CrawlerExcavator machine(physics, terrain, terrain_sync,
                             Vec3(x, ground + 0.80f, z));

    REQUIRE(machine.valid());
    CHECK(physics.is_valid(machine.chassis()));
    CHECK(physics.is_valid(machine.upper_body()));
    CHECK(physics.is_valid(machine.boom_body()));
    CHECK(physics.is_valid(machine.stick_body()));
    CHECK(physics.is_valid(machine.bucket_body()));
    CHECK(machine.tracked_vehicle().wheel_states().size() == 10);

    constexpr f32 dt = 1.0f / 60.0f;
    CrawlerExcavatorStep soil_step;
    for (u32 step = 0; step < 180; ++step) {
        machine.before_physics_step(dt);
        physics.step();
        soil_step = machine.after_physics_step(dt);
    }
    const auto wheels = machine.tracked_vehicle().wheel_states();
    u32 left_contacts = 0;
    u32 right_contacts = 0;
    for (const TrackedWheelState& wheel : wheels) {
        if (!wheel.in_contact) continue;
        if (wheel.track_side == 0) ++left_contacts;
        else ++right_contacts;
    }
    CHECK(left_contacts >= 2);
    CHECK(right_contacts >= 2);
    CHECK(soil_step.soil_contact_patches >= 4);
    CHECK(soil_step.average_soil_sinkage_m > 0.0f);

    machine.set_drive_controls(TrackedVehicleControls{0.5f, 0.0f, 0.0f});
    const Vec3 start = physics.get_transform(machine.chassis()).position;
    for (u32 step = 0; step < 120; ++step) {
        machine.before_physics_step(dt);
        physics.step();
        machine.after_physics_step(dt);
    }
    const Vec3 finish = physics.get_transform(machine.chassis()).position;
    CHECK(finish.z > start.z + 0.15f);

    ExcavatorHydraulicControls controls;
    controls.boom = 0.7f;
    controls.swing = 0.5f;
    machine.set_hydraulic_controls(controls);
    const f32 boom_before = machine.boom_angle();
    const f32 swing_before = machine.swing_angle();
    for (u32 step = 0; step < 180; ++step) {
        machine.before_physics_step(dt);
        physics.step();
        machine.after_physics_step(dt);
    }
    CHECK(std::abs(machine.boom_angle() - boom_before) > 0.02f);
    CHECK(std::abs(machine.swing_angle() - swing_before) > 0.02f);
    CHECK(machine.hydraulic_load() >= 0.0f);
    CHECK(machine.hydraulic_load() <= 1.0f);
}

TEST_CASE("Crawler excavator bucket cuts terrain and transfers soil into its payload",
          "[game][excavator][digging]") {
    PhysicsWorldSettings world_settings;
    world_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    world_settings.fixed_timestep = 1.0f / 60.0f;
    PhysicsWorld physics(world_settings);

    TerrainSettings terrain_settings;
    terrain_settings.chunk_resolution = 16;
    terrain_settings.chunk_count_x = 4;
    terrain_settings.chunk_count_z = 4;
    terrain_settings.cell_size = 1.0f;
    terrain_settings.height_scale = 0.0f;
    Terrain terrain(terrain_settings);
    terrain.generate_procedural();
    TerrainPhysicsSync terrain_sync(terrain, physics);

    const f32 x = terrain.settings().world_size_x() * 0.5f;
    const f32 z = terrain.settings().world_size_z() * 0.5f;
    const f32 ground = terrain.height_at_world(x, z);
    CrawlerExcavator machine(physics, terrain, terrain_sync,
                             Vec3(x, ground + 0.80f, z));
    REQUIRE(machine.valid());
    CHECK(physics.layer(machine.bucket_body()) == CollisionLayer::Tool);

    // Drive the cutting lip below the surface with a known nonzero edge velocity.
    // This isolates the soil-transfer contract from arm-controller tuning: the
    // normal playable controls are covered by the separate gameplay check.
    Transform bucket = machine.bucket_transform();
    const Vec3 cutting_edge = machine.cutting_edge_position();
    REQUIRE(terrain.contains(cutting_edge.x, cutting_edge.z));
    constexpr Vec3 tooth_local(0.0f, -0.29f, 0.52f);
    const Vec3 target_tooth(x, ground - 0.05f, z);
    bucket.position = target_tooth - bucket.rotation * tooth_local;
    physics.reset_transform(machine.bucket_body(), bucket);
    physics.set_linear_velocity(machine.bucket_body(), Vec3(0.0f, -1.0f, 0.0f));
    machine.set_scoop_active(true);

    const Vec3 lowered_edge = machine.cutting_edge_position();
    const f32 height_before =
        terrain.height_at_world(lowered_edge.x, lowered_edge.z);
    const CrawlerExcavatorStep result = machine.after_physics_step(1.0f / 60.0f);
    const f32 height_after =
        terrain.height_at_world(lowered_edge.x, lowered_edge.z);
    CHECK(result.excavated_volume_m3 > 0.0f);
    CHECK(result.bucket_fill_m3 > 0.0f);
    CHECK(height_after < height_before);
}


TEST_CASE("crawler differential steering pivots the chassis on A and D input",
          "[game][excavator][tracked][controls]") {
    // A held pivot spins continuously, so this measures the *direction* of the
    // first half second of rotation rather than a heading after a fixed number of
    // steps. The previous version dotted the final heading against a side vector
    // after 2.5 s; once the machine had rotated past 90 degrees that dot product
    // changed sign and the test failed on correct behaviour.
    const auto pivot_turn = [](f32 steering) {
        PhysicsWorldSettings world_settings;
        world_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
        world_settings.fixed_timestep = 1.0f / 60.0f;
        PhysicsWorld physics(world_settings);

        TerrainSettings terrain_settings;
        terrain_settings.chunk_resolution = 16;
        terrain_settings.chunk_count_x = 4;
        terrain_settings.chunk_count_z = 4;
        terrain_settings.cell_size = 1.0f;
        terrain_settings.height_scale = 0.0f;
        Terrain terrain(terrain_settings);
        terrain.generate_procedural();
        TerrainPhysicsSync terrain_sync(terrain, physics);

        const f32 x = terrain.settings().world_size_x() * 0.5f;
        const f32 z = terrain.settings().world_size_z() * 0.5f;
        const f32 ground = terrain.height_at_world(x, z);
        CrawlerExcavator machine(physics, terrain, terrain_sync,
                                 Vec3(x, ground + 0.80f, z));
        REQUIRE(machine.valid());

        constexpr f32 dt = 1.0f / 60.0f;
        const auto step_once = [&]() {
            machine.before_physics_step(dt);
            physics.step();
            machine.after_physics_step(dt);
        };
        const auto heading = [&]() {
            const Vec3 forward = glm::normalize(
                physics.get_transform(machine.chassis()).rotation * Vec3(0.0f, 0.0f, 1.0f));
            return std::atan2(forward.x, forward.z);
        };
        const auto settle = [&](u32 steps) {
            machine.set_drive_controls(TrackedVehicleControls{0.0f, 0.0f, 0.0f});
            for (u32 i = 0; i < steps; ++i) step_once();
        };

        settle(180);
        const Vec3 start_position = physics.get_transform(machine.chassis()).position;
        const f32 heading_before = heading();

        // Half a second of pure steering with no throttle: a pivot turn.
        machine.set_drive_controls(TrackedVehicleControls{0.0f, steering, 0.0f});
        for (u32 i = 0; i < 30; ++i) step_once();

        const f32 turned = heading() - heading_before;
        const Vec3 travelled = physics.get_transform(machine.chassis()).position - start_position;
        return std::pair<f32, f32>(turned, glm::length(Vec3(travelled.x, 0.0f, travelled.z)));
    };

    // Positive steering is driver-right: the heading yaw decreases in this basis.
    const auto right_turn = pivot_turn(0.9f);
    REQUIRE(right_turn.first < -0.09f);   // more than ~5 degrees of yaw
    // Negative steering is the exact mirror.
    const auto left_turn = pivot_turn(-0.9f);
    REQUIRE(left_turn.first > 0.09f);
    // Opposing input really is opposing, not two arbitrary amounts.
    REQUIRE(left_turn.first == Approx(-right_turn.first).margin(0.05f));
    // A pivot rotates in place: neither direction should drive the machine away.
    REQUIRE(right_turn.second < 1.0f);
    REQUIRE(left_turn.second < 1.0f);
}

TEST_CASE("a loaded bucket can move upward out of soil and emits visible soil clumps",
          "[game][excavator][digging][recovery]") {
    PhysicsWorldSettings world_settings;
    world_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    world_settings.fixed_timestep = 1.0f / 60.0f;
    PhysicsWorld physics(world_settings);

    TerrainSettings terrain_settings;
    terrain_settings.chunk_resolution = 16;
    terrain_settings.chunk_count_x = 4;
    terrain_settings.chunk_count_z = 4;
    terrain_settings.cell_size = 1.0f;
    terrain_settings.height_scale = 0.0f;
    Terrain terrain(terrain_settings);
    terrain.generate_procedural();
    TerrainPhysicsSync terrain_sync(terrain, physics);

    const f32 x = terrain.settings().world_size_x() * 0.5f;
    const f32 z = terrain.settings().world_size_z() * 0.5f;
    const f32 ground = terrain.height_at_world(x, z);
    CrawlerExcavator machine(physics, terrain, terrain_sync,
                             Vec3(x, ground + 0.80f, z));
    REQUIRE(machine.valid());

    Transform bucket = machine.bucket_transform();
    constexpr Vec3 tooth_local(0.0f, -0.29f, 0.52f);
    const Vec3 target_tooth(x, ground - 0.05f, z);
    bucket.position = target_tooth - bucket.rotation * tooth_local;
    physics.reset_transform(machine.bucket_body(), bucket);
    physics.set_linear_velocity(machine.bucket_body(), Vec3(0.0f, -1.0f, 0.0f));
    machine.set_scoop_active(true);

    constexpr f32 dt = 1.0f / 60.0f;
    CrawlerExcavatorStep cut;
    for (u32 step = 0; step < 140; ++step) {
        Transform advancing_bucket = machine.bucket_transform();
        advancing_bucket.position.y -= 0.014f;
        physics.reset_transform(machine.bucket_body(), advancing_bucket);
        physics.set_linear_velocity(machine.bucket_body(), Vec3(0.0f, -1.0f, 0.0f));
        cut = machine.after_physics_step(dt);
    }
    CHECK(machine.bucket_fill_ratio() > 0.85f);
    CHECK(machine.loose_soil_clump_count() > 0);
    CHECK(machine.loose_soil_clump_transforms().size() ==
          machine.loose_soil_clump_count());

    // Command a linkage movement, then give the tooth upward velocity. The soil
    // adapter must not apply the old whole-velocity impulse against extraction.
    machine.set_scoop_active(false);
    ExcavatorHydraulicControls controls;
    controls.stick = 1.0f;
    machine.set_hydraulic_controls(controls);
    for (u32 step = 0; step < 8; ++step) machine.before_physics_step(dt);
    physics.set_linear_velocity(machine.bucket_body(), Vec3(0.0f, 1.0f, 0.0f));
    const Vec3 velocity_before = physics.get_linear_velocity(machine.bucket_body());
    machine.after_physics_step(dt);
    const Vec3 velocity_after = physics.get_linear_velocity(machine.bucket_body());
    CHECK(velocity_after.y >= velocity_before.y - 1e-4f);
}
