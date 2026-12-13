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
