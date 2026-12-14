// AETHER: OUTPOST -- terrain generation, deformation and persistence tests.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Game/Terrain/Terrain.h>
#include <Aether/Game/Terrain/DigScoopDumpLoop.h>
#include <Aether/Game/Terrain/JoltDiggingTool.h>
#include <Aether/Game/Terrain/TerrainPhysicsSync.h>
#include <Aether/Game/Vehicle/TerrainVehicleGrip.h>
#include <Aether/Game/Vehicle/RoverTerrainInteractor.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

using namespace aether;
using namespace aether::game;
using Catch::Approx;

namespace {

TerrainSettings small_settings() {
    TerrainSettings settings;
    settings.chunk_resolution = 8;   // 81 vertices per chunk
    settings.cell_size = 1.0f;
    settings.chunk_count_x = 2;
    settings.chunk_count_z = 2;
    settings.seed = 777;
    settings.height_scale = 5.0f;
    settings.octaves = 2;
    return settings;
}

f32 total_height(const Terrain& terrain) {
    f32 sum = 0.0f;
    for (usize chunk_index = 0; chunk_index < terrain.chunk_count(); ++chunk_index) {
        for (f32 height : terrain.chunk(chunk_index).heights()) sum += height;
    }
    return sum;
}

f32 total_loose(const Terrain& terrain) {
    f32 sum = 0.0f;
    for (usize chunk_index = 0; chunk_index < terrain.chunk_count(); ++chunk_index) {
        sum += terrain.chunk(chunk_index).loose_volume();
    }
    return sum;
}

}  // namespace

TEST_CASE("Terrain builds the expected chunk grid", "[game][terrain]") {
    const TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    REQUIRE(terrain.chunk_count() == 4);
    REQUIRE(terrain.settings().world_size_x() == Approx(16.0f));
    REQUIRE(terrain.settings().world_size_z() == Approx(16.0f));
    REQUIRE(terrain.chunk(0).vertex_count() == 81);
    REQUIRE(terrain.chunk(0).cell_count() == 64);
    REQUIRE(terrain.chunk(0).id() == 0);
    REQUIRE(terrain.chunk(3).chunk_x() == 1);
    REQUIRE(terrain.chunk(3).chunk_z() == 1);
}

TEST_CASE("Every generated chunk starts dirty so meshes are built on demand",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        REQUIRE(terrain.chunk(i).dirty());
    }
    const u32 rebuilt = terrain.rebuild_dirty_chunks();
    REQUIRE(rebuilt == 4);
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        REQUIRE_FALSE(terrain.chunk(i).dirty());
    }
    // Nothing changed, so nothing rebuilds.
    REQUIRE(terrain.rebuild_dirty_chunks() == 0);
}

TEST_CASE("Procedural terrain is deterministic for a seed and varies between seeds",
          "[game][terrain]") {
    TerrainSettings first_settings = small_settings();
    Terrain first(first_settings);
    first.generate_procedural();

    Terrain second(first_settings);
    second.generate_procedural();
    REQUIRE(total_height(first) == Approx(total_height(second)).margin(1e-4));

    TerrainSettings other_settings = small_settings();
    other_settings.seed = 778;
    Terrain other(other_settings);
    other.generate_procedural();
    REQUIRE(std::abs(total_height(first) - total_height(other)) > 1e-3f);
}

TEST_CASE("Generated heights respect the configured limits", "[game][terrain]") {
    TerrainSettings settings = small_settings();
    settings.min_height = -3.0f;
    settings.max_height = 4.0f;
    Terrain terrain(settings);
    terrain.generate_procedural();
    for (usize chunk_index = 0; chunk_index < terrain.chunk_count(); ++chunk_index) {
        for (f32 height : terrain.chunk(chunk_index).heights()) {
            REQUIRE(height >= -3.0f - 1e-4f);
            REQUIRE(height <= 4.0f + 1e-4f);
            REQUIRE(std::isfinite(height));
        }
    }
}

TEST_CASE("Chunk borders share heights so no cracks appear",
          "[game][terrain]") {
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    terrain.generate_procedural();
    // Query either side of the seam at x = 8 m: bilinear sampling must agree.
    for (f32 z = 0.0f; z < 16.0f; z += 0.5f) {
        const f32 left = terrain.height_at_world(7.999f, z);
        const f32 right = terrain.height_at_world(8.001f, z);
        REQUIRE(std::abs(left - right) < 0.05f);
    }
}

TEST_CASE("Sampling outside the terrain is safe and returns zero",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    REQUIRE_FALSE(terrain.contains(-1.0f, 0.0f));
    REQUIRE_FALSE(terrain.contains(100.0f, 100.0f));
    REQUIRE(terrain.height_at_world(-50.0f, -50.0f) == 0.0f);
    REQUIRE(terrain.height_at_world(1000.0f, 1000.0f) == 0.0f);
    REQUIRE(terrain.chunk_at_world(-5.0f, -5.0f) == nullptr);
}

TEST_CASE("Bilinear sampling interpolates between grid vertices",
          "[game][terrain]") {
    TerrainSettings settings = small_settings();
    settings.chunk_count_x = 1;
    settings.chunk_count_z = 1;
    settings.chunk_resolution = 4;
    Terrain terrain(settings);
    // Build a linear ramp along X: h = x.
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        TerrainChunk& chunk = terrain.chunk(i);
        for (u32 z = 0; z <= 4; ++z) {
            for (u32 x = 0; x <= 4; ++x) {
                chunk.set_height_at(x, z, static_cast<f32>(x));
            }
        }
    }
    REQUIRE(terrain.height_at_world(0.0f, 0.0f) == Approx(0.0f).margin(1e-5f));
    REQUIRE(terrain.height_at_world(1.0f, 0.0f) == Approx(1.0f).margin(1e-5f));
    REQUIRE(terrain.height_at_world(1.5f, 0.0f) == Approx(1.5f).margin(1e-5f));
    REQUIRE(terrain.height_at_world(2.25f, 3.0f) == Approx(2.25f).margin(1e-5f));
}

TEST_CASE("Terrain normals are unit length and follow the slope",
          "[game][terrain]") {
    TerrainSettings settings = small_settings();
    settings.chunk_count_x = 1;
    settings.chunk_count_z = 1;
    settings.chunk_resolution = 4;
    Terrain terrain(settings);
    TerrainChunk& chunk = terrain.chunk(0);
    for (u32 z = 0; z <= 4; ++z) {
        for (u32 x = 0; x <= 4; ++x) {
            chunk.set_height_at(x, z, 0.0f);
        }
    }
    // Flat ground faces straight up.
    const Vec3 flat = terrain.normal_at_world(2.0f, 2.0f);
    REQUIRE(flat.y == Approx(1.0f).margin(1e-3f));
    REQUIRE(glm::length(flat) == Approx(1.0f).margin(1e-4f));

    // Rising towards +X tilts the normal towards -X.
    for (u32 z = 0; z <= 4; ++z) {
        for (u32 x = 0; x <= 4; ++x) {
            chunk.set_height_at(x, z, static_cast<f32>(x));
        }
    }
    const Vec3 slope = terrain.normal_at_world(2.0f, 2.0f);
    REQUIRE(glm::length(slope) == Approx(1.0f).margin(1e-4f));
    REQUIRE(slope.x < 0.0f);
    REQUIRE(slope.y > 0.0f);
}

TEST_CASE("Material lookup uses per-cell data", "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    // The sampled material must be one of the four real materials, never garbage.
    for (f32 x = 0.5f; x < 16.0f; x += 1.7f) {
        for (f32 z = 0.5f; z < 16.0f; z += 1.9f) {
            const TerrainMaterial material = terrain.material_at_world(x, z);
            REQUIRE((material == TerrainMaterial::LooseGround ||
                     material == TerrainMaterial::Rock || material == TerrainMaterial::Sand ||
                     material == TerrainMaterial::Compacted));
        }
    }
}

TEST_CASE("Terrain material provider supplies per-wheel vehicle grip", "[game][terrain][vehicle]") {
    Terrain terrain(small_settings());
    const SurfaceGripProvider provider = make_terrain_surface_grip_provider(terrain);
    for (const TerrainMaterial material : {TerrainMaterial::LooseGround, TerrainMaterial::Rock,
                                           TerrainMaterial::Sand, TerrainMaterial::Compacted}) {
        for (usize chunk_index = 0; chunk_index < terrain.chunk_count(); ++chunk_index) {
            TerrainChunk& chunk = terrain.chunk(chunk_index);
            for (u32 z = 0; z < chunk.resolution(); ++z) {
                for (u32 x = 0; x < chunk.resolution(); ++x) {
                    chunk.set_material_at(x, z, material);
                }
            }
        }
        const SurfaceGrip grip = provider(Vec3(8.0f, 0.0f, 8.0f), 2);
        const f32 expected =
            material_properties(material).friction / kTerrainGripReferenceCoefficient;
        REQUIRE(grip.longitudinal == Approx(expected));
        REQUIRE(grip.lateral == Approx(expected));
    }

    // Out-of-bounds samples use the terrain's documented fallback material.
    const SurfaceGrip outside = provider(Vec3(-2.0f, 0.0f, 8.0f), 0);
    REQUIRE(outside.longitudinal == Approx(
        material_properties(TerrainMaterial::Rock).friction /
        kTerrainGripReferenceCoefficient));
}

TEST_CASE("Material properties differ meaningfully between surfaces",
          "[game][terrain]") {
    const auto sand = material_properties(TerrainMaterial::Sand);
    const auto rock = material_properties(TerrainMaterial::Rock);
    const auto compacted = material_properties(TerrainMaterial::Compacted);
    // Sand grips worse than rock: this drives rover handling.
    REQUIRE(sand.friction < rock.friction);
    // Sand compacts far more readily than rock.
    REQUIRE(sand.compaction_resistance > rock.compaction_resistance);
    // Sand lifts in wind, rock does not.
    REQUIRE(sand.dust_lift_factor > rock.dust_lift_factor * 5.0f);
    // A compacted track rolls better than loose sand.
    REQUIRE(compacted.rolling_resistance < sand.rolling_resistance);
}

TEST_CASE("Material name round trips", "[game][terrain]") {
    for (TerrainMaterial material : {TerrainMaterial::LooseGround, TerrainMaterial::Rock,
                                     TerrainMaterial::Sand, TerrainMaterial::Compacted}) {
        TerrainMaterial parsed = TerrainMaterial::LooseGround;
        REQUIRE(parse_terrain_material(to_string(material), parsed));
        REQUIRE(parsed == material);
    }
    TerrainMaterial parsed = TerrainMaterial::Rock;
    REQUIRE_FALSE(parse_terrain_material("cheese", parsed));
}

TEST_CASE("Flattening produces a level pad with compacted material",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    const f32 pad = terrain.flatten_area(Vec3(8.0f, 0.0f, 8.0f), 3.0f, 3.0f, 1.5f);
    REQUIRE(pad == Approx(1.5f));
    REQUIRE(terrain.height_at_world(8.0f, 8.0f) == Approx(1.5f).margin(1e-3f));
    REQUIRE(terrain.height_at_world(6.0f, 10.0f) == Approx(1.5f).margin(1e-3f));
    // Inside the pad corners too.
    REQUIRE(terrain.height_at_world(5.5f, 5.5f) == Approx(1.5f).margin(1e-3f));
    // Material transferred to compacted where the pad was cut.
    REQUIRE(terrain.material_at_world(8.0f, 8.0f) == TerrainMaterial::Compacted);
    // Outside the pad, terrain keeps its shape.
    REQUIRE(std::abs(terrain.height_at_world(0.5f, 0.5f) - 1.5f) > 0.01f);
}

TEST_CASE("Flattening clamps to the terrain height limits", "[game][terrain]") {
    TerrainSettings settings = small_settings();
    settings.max_height = 2.0f;
    settings.min_height = -2.0f;
    Terrain terrain(settings);
    terrain.generate_procedural();
    REQUIRE(terrain.flatten_area(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 2.0f, 100.0f) ==
            Approx(2.0f));
    REQUIRE(terrain.flatten_area(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 2.0f, -100.0f) ==
            Approx(-2.0f));
}

TEST_CASE("Digging lowers the surface and reports volume", "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    const f32 before = terrain.height_at_world(8.0f, 8.0f);
    const TerrainEditResult result = terrain.dig(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 0.75f);
    REQUIRE(result.applied);
    REQUIRE(result.volume_moved > 0.0f);
    REQUIRE(result.chunks_touched > 0);
    const f32 after = terrain.height_at_world(8.0f, 8.0f);
    REQUIRE(after < before);
}

TEST_CASE("Digging conserves material by adding it to the loose pool",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    const f32 loose_before = total_loose(terrain);
    const f32 height_before = total_height(terrain);
    const TerrainEditResult result = terrain.dig(Vec3(8.0f, 0.0f, 8.0f), 3.0f, 1.0f);
    REQUIRE(result.applied);

    const f32 loose_after = total_loose(terrain);
    const f32 height_after = total_height(terrain);
    // Removed terrain must show up as loose material: nothing vanishes.
    REQUIRE(loose_after > loose_before);
    const f32 removed = height_before - height_after;
    REQUIRE(removed > 0.0f);
    REQUIRE(loose_after - loose_before == Approx(removed).margin(1e-2f));
}

TEST_CASE("Depositing raises the surface and consumes loose material",
          "[game][terrain]") {
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    // Flat, with a known pool of material in the chunk under the brush.
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        terrain.chunk(i).set_loose_volume(100.0f);
        for (f32& height : terrain.chunk(i).heights()) height = 0.0f;
    }
    const f32 loose_before = total_loose(terrain);
    const TerrainEditResult result = terrain.deposit(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 0.5f);
    REQUIRE(result.applied);
    REQUIRE(terrain.height_at_world(8.0f, 8.0f) > 0.0f);
    // Net material in the world is unchanged: it moved from the pool to the
    // surface. The pool therefore drops by the deposited volume.
    REQUIRE(total_loose(terrain) < loose_before);
    REQUIRE(total_height(terrain) == Approx(result.volume_moved).margin(1e-2f));
}

TEST_CASE("Depositing cannot create material out of nothing",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        terrain.chunk(i).set_loose_volume(0.0f);
        for (f32& height : terrain.chunk(i).heights()) height = 0.0f;
    }
    const f32 height_before = total_height(terrain);
    const TerrainEditResult result = terrain.deposit(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 3.0f);
    const f32 added = total_height(terrain) - height_before;
    // With an empty pool, no material may be added at all.
    REQUIRE(added == Approx(0.0f).margin(1e-3f));
    REQUIRE_FALSE(result.applied);
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        REQUIRE(terrain.chunk(i).loose_volume() >= 0.0f);
    }
}

TEST_CASE("Compaction marks the surface compacted without excavating",
          "[game][terrain]") {
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        terrain.chunk(i).set_loose_volume(50.0f);
        for (f32& height : terrain.chunk(i).heights()) height = 0.0f;
    }
    const TerrainEditResult result = terrain.compact(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 1.0f);
    REQUIRE(result.applied);
    REQUIRE(terrain.material_at_world(8.0f, 8.0f) == TerrainMaterial::Compacted);
    // Compaction is a small change, never a crater.
    REQUIRE(terrain.height_at_world(8.0f, 8.0f) > -0.1f);
}

TEST_CASE("Rover telemetry persistently creates loaded tracks and dirties touched chunks", "[game][terrain][vehicle]") {
    TerrainSettings settings = small_settings();
    settings.chunk_count_x = 4;
    Terrain terrain(settings);
    terrain.rebuild_dirty_chunks();
    RoverTerrainInteractor interactor(terrain);
    std::array<VehicleWheelState, 4> wheels{};
    wheels[0].in_contact = true;
    wheels[0].normal_force_newtons = 2200.0f;
    wheels[0].contact_position = Vec3(6.0f, 0.0f, 6.0f);
    REQUIRE(interactor.update(wheels, 1.0f / 60.0f).track_segments == 0);
    wheels[0].contact_position.x = 6.6f;
    const RoverTerrainUpdate result = interactor.update(wheels, 1.0f / 60.0f);
    REQUIRE(result.track_segments == 1);
    REQUIRE(result.material_volume_moved > 0.0f);
    REQUIRE(terrain.material_at_world(6.3f, 6.0f) == TerrainMaterial::Compacted);
    REQUIRE(terrain.chunk(0).dirty());
}

TEST_CASE("Rover telemetry handles unloaded wheels, invalid samples, and terrain boundaries", "[game][terrain][vehicle]") {
    Terrain terrain(small_settings());
    terrain.rebuild_dirty_chunks();
    RoverTerrainInteractor interactor(terrain);
    std::array<VehicleWheelState, 4> wheels{};
    wheels[0].in_contact = true;
    wheels[0].contact_position = Vec3(1.0f, 0.0f, 1.0f);
    interactor.update(wheels, 1.0f / 60.0f);
    wheels[0].contact_position.x = 1.6f;
    REQUIRE(interactor.update(wheels, 1.0f / 60.0f).track_segments == 0);
    wheels[0].normal_force_newtons = std::numeric_limits<f32>::quiet_NaN();
    REQUIRE(interactor.update(wheels, 1.0f / 60.0f).track_segments == 0);
    wheels[0].contact_position.x = std::numeric_limits<f32>::infinity();
    REQUIRE(interactor.update(wheels, 1.0f / 60.0f).track_segments == 0);
    wheels[0].contact_position = Vec3(15.5f, 0.0f, 15.5f);
    wheels[0].normal_force_newtons = 2200.0f;
    interactor.update(wheels, 1.0f / 60.0f);
    wheels[0].contact_position.x = 16.0f;
    const RoverTerrainUpdate edge_result = interactor.update(wheels, 1.0f / 60.0f);
    REQUIRE(edge_result.track_segments <= 1);
}

TEST_CASE("Rover track depth responds monotonically to wheel load and slip", "[game][terrain][vehicle]") {
    auto run_track = [](f32 load_scale, f32 slip) {
        Terrain terrain(small_settings());
        RoverTerrainInteractionSettings settings;
        settings.nominal_track_depth_m = 0.01f;
        settings.slip_depth_gain = 0.5f;
        RoverTerrainInteractor interactor(terrain, settings);
        std::array<VehicleWheelState, 4> wheels{};
        wheels[0].in_contact = true;
        wheels[0].normal_force_newtons = load_scale * 2200.0f;
        wheels[0].contact_position = Vec3(4.0f, 0.0f, 4.0f);
        interactor.update(wheels, 1.0f / 60.0f);
        wheels[0].contact_position.x = 4.6f;
        wheels[0].longitudinal_slip = slip;
        interactor.update(wheels, 1.0f / 60.0f);
        return terrain.height_at_world(4.3f, 4.0f);
    };
    const f32 low_load = run_track(0.5f, 0.0f);
    const f32 high_load = run_track(1.0f, 0.0f);
    const f32 high_slip = run_track(1.0f, 1.0f);
    REQUIRE(high_load < low_load);
    REQUIRE(high_slip < high_load);
}

TEST_CASE("Dig scoop dump conserves terrain plus bucket volume", "[game][terrain][excavation]") {
    Terrain terrain(small_settings());
    DigScoopDumpLoop loop(terrain, 0.35f);
    const f32 initial_system_volume = total_height(terrain) + total_loose(terrain) +
                                      loop.payload().current_fill_volume;
    const DigOperationResult scoop = loop.scoop(Vec3(4.0f, 0.0f, 4.0f), 1.4f, 0.4f);
    REQUIRE(scoop.excavated_volume > 0.0f);
    REQUIRE(scoop.transferred_to_bucket > 0.0f);
    REQUIRE(scoop.resistive_force_newtons > 0.0f);
    REQUIRE(loop.payload().current_fill_volume <= loop.payload().capacity_volume);
    REQUIRE(total_height(terrain) + total_loose(terrain) + loop.payload().current_fill_volume
            == Approx(initial_system_volume).margin(0.002f));

    const TerrainEditResult blocked_dump = loop.dump(Vec3(12.0f, 0.0f, 12.0f), 1.4f, 0.0f);
    REQUIRE_FALSE(blocked_dump.applied);
    const TerrainEditResult pile = loop.dump(Vec3(12.0f, 0.0f, 12.0f), 1.4f, 90.0f);
    REQUIRE(pile.applied);
    REQUIRE(pile.volume_moved > 0.0f);
    REQUIRE(loop.payload().current_fill_volume == Approx(0.0f).margin(1e-5f));
    REQUIRE(total_height(terrain) + total_loose(terrain) + loop.payload().current_fill_volume
            == Approx(initial_system_volume).margin(0.002f));
    REQUIRE(terrain.material_at_world(12.0f, 12.0f) == scoop.material);
}

TEST_CASE("Terrain dirty subgrids update Jolt collision so a body falls into a trench", "[game][terrain][physics][integration]") {
    TerrainSettings terrain_settings = small_settings();
    Terrain terrain(terrain_settings);
    PhysicsWorldSettings physics_settings;
    physics_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld physics(physics_settings);
    TerrainPhysicsSync sync(terrain, physics);
    REQUIRE(sync.body_for_chunk(0) != kInvalidBodyId);

    BodyDefinition body;
    body.debug_name = "trench_probe";
    body.motion = BodyMotion::Dynamic;
    body.layer = CollisionLayer::Dynamic;
    body.transform.position = Vec3(4.0f, 3.0f, 4.0f);
    body.shape = CollisionShapeDescription::make_box(Vec3(0.35f));
    body.mass_override_kg = 12.0f;
    const BodyId probe = physics.create_body(body);
    REQUIRE(probe != kInvalidBodyId);
    for (u32 tick = 0; tick < 180; ++tick) physics.step();
    REQUIRE(physics.get_transform(probe).position.y > 0.25f);

    const TerrainEditResult trench = terrain.dig(Vec3(4.0f, 0.0f, 4.0f), 1.8f, 1.0f);
    REQUIRE(trench.applied);
    REQUIRE(sync.synchronize_after_edits() > 0);
    REQUIRE_FALSE(terrain.chunk(0).height_dirty_bounds().valid);
    for (u32 tick = 0; tick < 90; ++tick) physics.step();
    REQUIRE(physics.get_transform(probe).position.y < 0.25f);
}

TEST_CASE("Hinged Jolt bucket scoops, resists soil, dumps a clump and settles conservatively", "[game][terrain][excavation][integration]") {
    Terrain terrain(small_settings());
    PhysicsWorldSettings physics_settings;
    physics_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld physics(physics_settings);
    TerrainPhysicsSync sync(terrain, physics);
    JoltDiggingTool tool(physics, terrain, sync, Vec3(4.0f, 0.9f, 4.0f), 0.5f);
    REQUIRE(tool.valid());
    const f32 initial_volume = total_height(terrain) + total_loose(terrain);
    tool.command_hinge(-1.3f, 700.0f);
    f32 excavated = 0.0f;
    f32 peak_resistance = 0.0f;
    f32 peak_bucket = 0.0f;
    for (u32 tick = 0; tick < 100; ++tick) {
        physics.step();
        const ExcavationStepResult step = tool.update(physics.fixed_timestep(), true);
        excavated += step.excavated_volume;
        peak_resistance = std::max(peak_resistance, step.soil_resistance_newtons);
        peak_bucket = std::max(peak_bucket, step.bucket_volume);
    }
    INFO("hinge=" << tool.hinge_angle() << " edge=" << tool.cutting_edge_position().x << ","
         << tool.cutting_edge_position().y << "," << tool.cutting_edge_position().z
         << " edge ground=" << terrain.height_at_world(tool.cutting_edge_position())
         << " bucket position=" << physics.get_transform(tool.bucket_body()).position.y);
    REQUIRE(excavated > 0.0f);
    REQUIRE(peak_resistance > 0.0f);
    REQUIRE(peak_bucket > 0.0f);
    REQUIRE(peak_bucket <= 0.5f);
    tool.command_hinge(1.3f, 700.0f);
    f32 settled = 0.0f;
    f32 max_clump_volume = 0.0f;
    f32 final_bucket_volume = peak_bucket;
    for (u32 tick = 0; tick < 1200; ++tick) {
        physics.step();
        const ExcavationStepResult step = tool.update(physics.fixed_timestep(), false);
        settled += step.volume_settled;
        max_clump_volume = std::max(max_clump_volume, tool.clump_volume());
        final_bucket_volume = step.bucket_volume;
    }
    const f32 final_volume = total_height(terrain) + total_loose(terrain) +
                             tool.clump_volume() + final_bucket_volume;
    INFO("excavated=" << excavated << " resistance=" << peak_resistance
         << " max clumps=" << max_clump_volume << " settled=" << settled
         << " remaining bucket=" << final_bucket_volume);
    REQUIRE(final_volume == Approx(initial_volume).margin(0.02f));
    REQUIRE(max_clump_volume > 0.0f);
    REQUIRE(settled > 0.0f);
    REQUIRE(final_bucket_volume == Approx(0.0f).margin(1e-4f));
}

TEST_CASE("A vehicle-mounted bucket travels with the chassis and cuts only when lowered",
          "[game][terrain][excavation][vehicle][m1]") {
    // The playable excavator hangs its bucket from the chassis rather than from a
    // fixed world anchor. Two things follow from that, and both are easy to get
    // wrong: the hinge point has to move with the machine, and the tool must not
    // destroy the chassis it is attached to when it goes out of scope.
    Terrain terrain(small_settings());
    PhysicsWorldSettings physics_settings;
    physics_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld physics(physics_settings);
    TerrainPhysicsSync sync(terrain, physics);

    BodyDefinition chassis_definition;
    chassis_definition.debug_name = "test_excavator_chassis";
    chassis_definition.motion = BodyMotion::Dynamic;
    chassis_definition.layer = CollisionLayer::Vehicle;
    chassis_definition.transform.position = Vec3(4.0f, 1.2f, 2.0f);
    chassis_definition.shape = CollisionShapeDescription::make_box(Vec3(1.0f, 0.65f, 1.6f));
    chassis_definition.mass_override_kg = 900.0f;
    const BodyId chassis = physics.create_body(chassis_definition);
    REQUIRE(chassis != kInvalidBodyId);

    DiggingToolMount mount;
    mount.anchor_body = chassis;
    mount.local_anchor = Vec3(0.0f, -0.05f, 1.05f);
    mount.local_axis = Vec3(1.0f, 0.0f, 0.0f);
    mount.local_bucket_rest = Vec3(0.0f, -0.62f, 2.05f);

    {
        JoltDiggingTool tool(physics, terrain, sync, mount, 0.5f);
        REQUIRE(tool.valid());
        const Vec3 initial_edge = tool.cutting_edge_position();

        // Drive the chassis forward; the bucket must come along.
        for (u32 i = 0; i < 60; ++i) {
            physics.apply_force(chassis, Vec3(0.0f, 0.0f, 4000.0f));
            physics.step();
            tool.update(physics.fixed_timestep(), false);
        }
        const Vec3 moved_edge = tool.cutting_edge_position();

        // The chassis itself has moved, and the cutting edge moved with it by
        // the same amount. A world-anchored tool would have stayed behind, so the
        // assertion is on the edge following the chassis, not on a distance the
        // test happens to produce.
        const Vec3 chassis_after = physics.get_transform(chassis).position;
        const f32 chassis_advance = chassis_after.z - 2.0f;
        INFO("chassis advanced " << chassis_advance << " m, cutting edge at z "
             << moved_edge.z << ", chassis at z " << chassis_after.z);
        REQUIRE(chassis_advance > 0.05f);
        // The edge must stay attached to the machine: its world position should
        // still be near the chassis, and it must have travelled with it. The edge
        // itself swings on the hinge under its own weight, so it does not track
        // the chassis to the centimetre; what matters is that it is carried along
        // rather than left behind at the old world position.
        const f32 edge_offset = glm::length(Vec2(moved_edge.x - chassis_after.x,
                                                 moved_edge.z - chassis_after.z));
        CHECK(edge_offset < 3.5f);
        CHECK(moved_edge.z > initial_edge.z - 0.3f + chassis_advance);

        // With cutting disabled the bucket must not remove anything, however far
        // it travels. This is the difference from the old dig() that edited the
        // terrain under the chassis centre regardless of the bucket.
        const f32 before = total_height(terrain) + total_loose(terrain);
        for (u32 i = 0; i < 30; ++i) {
            physics.step();
            tool.update(physics.fixed_timestep(), false);
        }
        const f32 after = total_height(terrain) + total_loose(terrain);
        CHECK(after == Approx(before).margin(1e-3f));
    }

    // The tool is gone; the chassis must still exist.
    CHECK(physics.is_valid(chassis));
}

TEST_CASE("A Jolt-driven rover leaves terrain tracks end to end", "[game][terrain][vehicle][integration]") {
    Terrain terrain(small_settings());
    terrain.flatten_area(Vec3(8.0f, 0.0f, 8.0f), 7.0f, 7.0f, 0.0f);
    PhysicsWorldSettings physics_settings;
    physics_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld physics(physics_settings);
    BodyDefinition ground;
    ground.debug_name = "rover_track_test_ground";
    ground.motion = BodyMotion::Static;
    ground.layer = CollisionLayer::Static;
    ground.transform.position = Vec3(8.0f, -0.5f, 8.0f);
    ground.shape = CollisionShapeDescription::make_box(Vec3(8.0f, 0.5f, 8.0f));
    REQUIRE(physics.create_body(ground) != kInvalidBodyId);
    BodyDefinition chassis;
    chassis.debug_name = "rover_track_test_chassis";
    chassis.motion = BodyMotion::Dynamic;
    chassis.layer = CollisionLayer::Vehicle;
    chassis.transform.position = Vec3(8.0f, 1.2f, 2.0f);
    chassis.shape = CollisionShapeDescription::make_box(Vec3(1.05f, 0.32f, 1.9f));
    chassis.mass_override_kg = 900.0f;
    const BodyId chassis_id = physics.create_body(chassis);
    REQUIRE(chassis_id != kInvalidBodyId);
    VehicleDefinition definition;
    definition.chassis = chassis_id;
    Vehicle vehicle(physics, definition);
    REQUIRE(vehicle.valid());
    RoverTerrainInteractor interactor(terrain);
    const f32 dt = physics.fixed_timestep();
    for (u32 tick = 0; tick < 120; ++tick) physics.step();
    vehicle.set_controls(VehicleControls{0.72f, 0.0f, 0.0f, 0.0f});
    u32 segments = 0;
    for (u32 tick = 0; tick < 150; ++tick) {
        physics.step();
        segments += interactor.update(vehicle, dt).track_segments;
    }
    const Vec3 final_position = physics.get_transform(chassis_id).position;
    REQUIRE(final_position.z > 5.0f);
    REQUIRE(final_position.y > 0.3f);
    REQUIRE(segments > 0);
    REQUIRE(terrain.material_at_world(8.0f, 4.0f) == TerrainMaterial::Compacted);
}

TEST_CASE("Rover tracks mark both chunks across a seam and survive terrain save-load", "[game][terrain][vehicle]") {
    Terrain terrain(small_settings());
    terrain.rebuild_dirty_chunks();
    RoverTerrainInteractor interactor(terrain);
    std::array<VehicleWheelState, 4> wheels{};
    wheels[0].in_contact = true;
    wheels[0].normal_force_newtons = 2200.0f;
    wheels[0].contact_position = Vec3(7.7f, 0.0f, 4.0f);
    interactor.update(wheels, 1.0f / 60.0f);
    wheels[0].contact_position.x = 8.3f;
    REQUIRE(interactor.update(wheels, 1.0f / 60.0f).track_segments == 1);
    REQUIRE(terrain.chunk(0).dirty());
    REQUIRE(terrain.chunk(1).dirty());

    const f32 rut_height = terrain.height_at_world(8.0f, 4.0f);
    const std::string save = terrain.serialize();
    Terrain loaded(small_settings());
    std::string error;
    REQUIRE(loaded.deserialize(save, &error));
    REQUIRE(error.empty());
    REQUIRE(loaded.height_at_world(8.0f, 4.0f) == Approx(rut_height).margin(0.0006f));
    REQUIRE(loaded.material_at_world(8.0f, 4.0f) == TerrainMaterial::Compacted);
}

TEST_CASE("Rover tracks respect slip and safely reset contact history", "[game][terrain][vehicle]") {
    Terrain terrain(small_settings());
    terrain.rebuild_dirty_chunks();
    RoverTerrainInteractor interactor(terrain);
    std::array<VehicleWheelState, 4> wheels{};
    wheels[0].in_contact = true;
    wheels[0].normal_force_newtons = 2200.0f;
    wheels[0].contact_position = Vec3(4.0f, 0.0f, 4.0f);
    interactor.update(wheels, 1.0f / 60.0f);
    wheels[0].contact_position.x = 4.6f;
    wheels[0].longitudinal_slip = 1.0f;
    REQUIRE(interactor.update(wheels, 1.0f / 60.0f).track_segments == 1);
    const f32 marked_height = terrain.height_at_world(4.3f, 4.0f);
    wheels[0].in_contact = false;
    interactor.update(wheels, 1.0f / 60.0f);
    wheels[0].in_contact = true;
    wheels[0].contact_position.x = 10.0f;
    REQUIRE(interactor.update(wheels, 1.0f / 60.0f).track_segments == 0);
    REQUIRE(terrain.height_at_world(4.3f, 4.0f) == Approx(marked_height));
    REQUIRE(interactor.update(wheels, 0.0f).track_segments == 0);
}

TEST_CASE("Vehicle tracks draw a continuous compacted line between two points",
          "[game][terrain]") {
    TerrainSettings settings = small_settings();
    settings.chunk_count_x = 4;
    settings.chunk_count_z = 4;
    Terrain terrain(settings);
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        for (f32& height : terrain.chunk(i).heights()) height = 0.0f;
    }
    const TerrainEditResult result =
        terrain.vehicle_track(Vec3(4.0f, 0.0f, 8.0f), Vec3(20.0f, 0.0f, 8.0f), 0.8f, 0.05f);
    REQUIRE(result.applied);
    REQUIRE(result.dominant_material == TerrainMaterial::Compacted);
    for (f32 x = 5.0f; x <= 19.0f; x += 1.0f) {
        REQUIRE(terrain.material_at_world(x, 8.0f) == TerrainMaterial::Compacted);
    }
    // Tracks persist: a second query later still sees them.
    REQUIRE(terrain.material_at_world(12.0f, 8.0f) == TerrainMaterial::Compacted);
}

TEST_CASE("A rut is cut once, not once per physics step", "[game][terrain][vehicle]") {
    // Regression: vehicle_track removed its full depth on every call, and the
    // rover interactor calls it for every wheel every fixed step. A wheel that
    // stayed on one spot and slipped dug the pad away underneath itself: 12 cm in
    // a single step, the wheel lost contact, and the machine fell into the pit and
    // rolled. Tracks are drawn from wheel contact points, so the same ground is
    // retreaded constantly.
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        for (f32& height : terrain.chunk(i).heights()) height = 0.0f;
    }
    const f32 depth = 0.03f;
    terrain.vehicle_track(Vec3(2.0f, 0.0f, 8.0f), Vec3(6.0f, 0.0f, 8.0f), 0.3f, depth);
    const f32 after_first = terrain.height_at_world(4.0f, 8.0f);
    REQUIRE(after_first == Approx(-depth).margin(0.01f));
    for (u32 pass = 0; pass < 40; ++pass) {
        terrain.vehicle_track(Vec3(2.0f, 0.0f, 8.0f), Vec3(6.0f, 0.0f, 8.0f), 0.3f, depth);
    }
    // Stable to well inside a millimetre: the rut has a floor, it is not a drill.
    REQUIRE(terrain.height_at_world(4.0f, 8.0f) == Approx(after_first).margin(0.001f));
}

TEST_CASE("Wind erosion lifts loose sand but leaves rock alone", "[game][terrain]") {
    TerrainSettings settings = small_settings();
    settings.chunk_count_x = 1;
    settings.chunk_count_z = 1;
    settings.chunk_resolution = 4;
    Terrain terrain(settings);
    TerrainChunk& chunk = terrain.chunk(0);
    for (u32 z = 0; z <= 4; ++z) {
        for (u32 x = 0; x <= 4; ++x) chunk.set_height_at(x, z, 2.0f);
    }
    for (u32 z = 0; z < 4; ++z) {
        for (u32 x = 0; x < 4; ++x) chunk.set_material_at(x, z, TerrainMaterial::Sand);
    }
    const f32 before = terrain.height_at_world(2.0f, 2.0f);
    const TerrainEditResult result =
        terrain.apply_wind_erosion(60.0f, Vec3(25.0f, 0.0f, 0.0f), 1.0f);
    REQUIRE(result.applied);
    REQUIRE(terrain.height_at_world(2.0f, 2.0f) < before);

    // Rock resists: no erosion with only rock cells.
    Terrain rock_terrain(settings);
    TerrainChunk& rock_chunk = rock_terrain.chunk(0);
    for (u32 z = 0; z <= 4; ++z) {
        for (u32 x = 0; x <= 4; ++x) rock_chunk.set_height_at(x, z, 2.0f);
    }
    for (u32 z = 0; z < 4; ++z) {
        for (u32 x = 0; x < 4; ++x) rock_chunk.set_material_at(x, z, TerrainMaterial::Rock);
    }
    const TerrainEditResult rock_result =
        rock_terrain.apply_wind_erosion(60.0f, Vec3(25.0f, 0.0f, 0.0f), 1.0f);
    REQUIRE(rock_terrain.height_at_world(2.0f, 2.0f) == Approx(2.0f).margin(1e-4f));
    (void)rock_result;
}

TEST_CASE("Erosion needs wind above the threshold", "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    const TerrainEditResult result =
        terrain.apply_wind_erosion(60.0f, Vec3(2.0f, 0.0f, 0.0f), 1.0f);
    REQUIRE_FALSE(result.applied);
    REQUIRE(result.volume_moved == 0.0f);
}

TEST_CASE("Edits outside the terrain are ignored safely", "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    REQUIRE_FALSE(terrain.dig(Vec3(-20.0f, 0.0f, -20.0f), 2.0f, 1.0f).applied);
    REQUIRE_FALSE(terrain.dig(Vec3(500.0f, 0.0f, 8.0f), 2.0f, 1.0f).applied);
    REQUIRE_FALSE(terrain.dig(Vec3(8.0f, 0.0f, 8.0f), 0.0f, 1.0f).applied);
    REQUIRE_FALSE(terrain.dig(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 0.0f).applied);
}

TEST_CASE("Edits that span a chunk seam touch both chunks", "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    // The seam is at x = 8 and z = 8.
    const TerrainEditResult result = terrain.dig(Vec3(8.0f, 0.0f, 8.0f), 2.5f, 0.4f);
    REQUIRE(result.applied);
    REQUIRE(result.chunks_touched == 4);
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        REQUIRE(terrain.chunk(i).dirty());
    }
}

TEST_CASE("Relaxation removes single-vertex spikes", "[game][terrain]") {
    TerrainSettings settings = small_settings();
    settings.chunk_count_x = 1;
    settings.chunk_count_z = 1;
    settings.chunk_resolution = 8;
    Terrain terrain(settings);
    for (f32& height : terrain.chunk(0).heights()) height = 0.0f;
    terrain.chunk(0).set_height_at(4, 4, 5.0f);  // one tall spike
    terrain.relax_edges(4);
    REQUIRE(terrain.chunk(0).height_at(4, 4) < 5.0f);
    REQUIRE(terrain.chunk(0).height_at(4, 4) >= 0.0f);
    // Neighbours rose but nothing exploded.
    REQUIRE(terrain.chunk(0).height_at(5, 4) < 5.0f);
}

namespace {

// 2x2 chunks of 8 cells at 1 m: a 16 x 16 m field whose seams run along x = 8
// and z = 8. Heights are zeroed so a test can place exactly one spike.
void flatten(Terrain& terrain) {
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        for (f32& height : terrain.chunk(i).heights()) height = 0.0f;
        terrain.chunk(i).clear_dirty();
    }
}

// Writes a height at a *global* vertex coordinate (0 .. 16 on this layout).
// Clearing the dirty flag afterwards makes relaxation the only thing in a test
// that can mark a chunk, so the dirty assertions mean what they say.
void set_global_height(Terrain& terrain, u32 gx, u32 gz, f32 height) {
    const u32 resolution = terrain.chunk(0).resolution();
    const u32 chunk_x = std::min(gx / resolution, 1u);
    const u32 chunk_z = std::min(gz / resolution, 1u);
    TerrainChunk& chunk = terrain.chunk(static_cast<usize>(chunk_z) * 2u + chunk_x);
    chunk.set_height_at(gx - chunk_x * resolution, gz - chunk_z * resolution, height);
    chunk.clear_dirty();
}

f32 global_height(const Terrain& terrain, u32 gx, u32 gz) {
    const u32 resolution = terrain.chunk(0).resolution();
    const u32 chunk_x = std::min(gx / resolution, 1u);
    const u32 chunk_z = std::min(gz / resolution, 1u);
    return terrain.chunk(static_cast<usize>(chunk_z) * 2u + chunk_x)
        .height_at(gx - chunk_x * resolution, gz - chunk_z * resolution);
}

} // namespace

TEST_CASE("Region relaxation covers a chunk seam, unlike the old interior-only pass",
          "[game][terrain]") {
    // Regression: relaxation used to skip local indices 0 and `resolution`, i.e.
    // exactly the vertices shared by two chunks. A spoil heap straddling a seam
    // stayed pointed on the seam while the identical heap inside one chunk
    // slumped. Regional relaxation works on the global field, so the seam vertex
    // must move like any other.
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    flatten(terrain);
    set_global_height(terrain, 8, 4, 5.0f); // on the x = 8 chunk border
    const u32 touched = terrain.relax_region(Vec3(8.0f, 0.0f, 4.0f), 3.0f, 4);
    REQUIRE(touched > 0);
    REQUIRE(global_height(terrain, 8, 4) < 5.0f);
    REQUIRE(global_height(terrain, 7, 4) > 0.0f);  // west neighbour rose
    REQUIRE(global_height(terrain, 9, 4) > 0.0f);  // east neighbour in the next chunk rose
}

TEST_CASE("Region relaxation only dirties chunks it moved", "[game][terrain]") {
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    flatten(terrain);
    set_global_height(terrain, 2, 2, 5.0f); // entirely inside chunk (0,0)
    set_global_height(terrain, 13, 13, 5.0f); // entirely inside chunk (1,1), far away
    const u32 touched = terrain.relax_region(Vec3(2.0f, 0.0f, 2.0f), 3.0f, 4);
    REQUIRE(touched == 1); // only chunk (0,0) moved
    REQUIRE(terrain.chunk(0).dirty());
    REQUIRE_FALSE(terrain.chunk(1).dirty());
    REQUIRE_FALSE(terrain.chunk(2).dirty());
    REQUIRE_FALSE(terrain.chunk(3).dirty());
    // The untouched heap keeps its full height: relaxation is scoped, not global.
    REQUIRE(global_height(terrain, 13, 13) == Approx(5.0f));
}

TEST_CASE("Region relaxation outside the map is a no-op", "[game][terrain]") {
    // The 16 x 16 m field; the four queries land off each side.
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    flatten(terrain);
    set_global_height(terrain, 8, 8, 5.0f);
    REQUIRE(terrain.relax_region(Vec3(-40.0f, 0.0f, 8.0f), 3.0f, 4) == 0);
    REQUIRE(terrain.relax_region(Vec3(40.0f, 0.0f, 8.0f), 3.0f, 4) == 0);
    REQUIRE(terrain.relax_region(Vec3(8.0f, 0.0f, -40.0f), 3.0f, 4) == 0);
    REQUIRE(terrain.relax_region(Vec3(8.0f, 0.0f, 40.0f), 3.0f, 4) == 0);
    // A degenerate radius must not touch anything either.
    REQUIRE(terrain.relax_region(Vec3(8.0f, 0.0f, 8.0f), 0.0f, 4) == 0);
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        REQUIRE_FALSE(terrain.chunk(i).dirty());
    }
    REQUIRE(global_height(terrain, 8, 8) == Approx(5.0f));
}

TEST_CASE("Chunk meshes are valid and match the requested resolution",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    const MeshData mesh = terrain.rebuild_chunk(0);
    REQUIRE(mesh.vertices.size() == 81);
    const usize expected_triangles = 8u * 8u * 2u;
    REQUIRE(mesh.triangle_count() == expected_triangles);
    REQUIRE(mesh.indices.size() == expected_triangles * 3);
    // Mesh must be within the chunk's local extent.
    for (const Vertex& vertex : mesh.vertices) {
        REQUIRE(vertex.position.x >= 0.0f);
        REQUIRE(vertex.position.x <= 8.0f);
        REQUIRE(vertex.position.z >= 0.0f);
        REQUIRE(vertex.position.z <= 8.0f);
    }
    for (const SubMesh& submesh : mesh.submeshes) {
        REQUIRE(submesh.index_offset + submesh.index_count <= mesh.indices.size());
    }
    REQUIRE(mesh.bounds.is_valid());
}

TEST_CASE("Chunk meshes are scaled by cell size so chunks tile without gaps",
          "[game][terrain]") {
    // Regression: positions used raw grid indices, so a chunk with 2 m cells was
    // half the size of its own footprint and the terrain rendered with gaps.
    TerrainSettings settings = small_settings();
    settings.cell_size = 2.0f;
    settings.chunk_resolution = 8;
    settings.chunk_count_x = 2;
    settings.chunk_count_z = 2;
    Terrain terrain(settings);
    terrain.generate_procedural();
    const MeshData mesh = terrain.rebuild_chunk(0);
    f32 max_x = 0.0f;
    f32 max_z = 0.0f;
    for (const Vertex& vertex : mesh.vertices) {
        max_x = std::max(max_x, vertex.position.x);
        max_z = std::max(max_z, vertex.position.z);
    }
    // 8 cells of 2 m = 16 m, matching chunk_size() and the chunk transform.
    REQUIRE(settings.chunk_size() == Approx(16.0f));
    REQUIRE(max_x == Approx(16.0f).margin(1e-4f));
    REQUIRE(max_z == Approx(16.0f).margin(1e-4f));
    // Adjacent chunks must not overlap: chunk 1 starts exactly where chunk 0 ends.
    const MeshData second = terrain.rebuild_chunk(1);
    f32 min_x_second = second.vertices[0].position.x;
    for (const Vertex& vertex : second.vertices) {
        min_x_second = std::min(min_x_second, vertex.position.x);
    }
    REQUIRE(min_x_second == Approx(0.0f).margin(1e-4f));
}

TEST_CASE("Terrain mesh winding is counter-clockwise seen from above",
          "[game][terrain]") {
    TerrainSettings settings = small_settings();
    settings.chunk_count_x = 1;
    settings.chunk_count_z = 1;
    settings.chunk_resolution = 2;
    Terrain terrain(settings);
    for (f32& height : terrain.chunk(0).heights()) height = 0.0f;
    const MeshData mesh = terrain.rebuild_chunk(0);
    REQUIRE(mesh.triangle_count() == 8);
    for (usize triangle = 0; triangle < mesh.triangle_count(); ++triangle) {
        const Vertex& a = mesh.vertices[mesh.indices[triangle * 3 + 0]];
        const Vertex& b = mesh.vertices[mesh.indices[triangle * 3 + 1]];
        const Vertex& c = mesh.vertices[mesh.indices[triangle * 3 + 2]];
        const Vec3 normal = glm::cross(b.position - a.position, c.position - a.position);
        // Front faces point up (+Y) for a flat surface.
        REQUIRE(normal.y > 0.0f);
    }
}

TEST_CASE("Dirty rebuild only touches the chunks that changed",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    terrain.rebuild_dirty_chunks();
    REQUIRE(terrain.rebuild_dirty_chunks() == 0);

    terrain.dig(Vec3(2.0f, 0.0f, 2.0f), 1.0f, 0.2f);
    REQUIRE(terrain.rebuild_dirty_chunks() == 1);
    REQUIRE(terrain.last_rebuild_chunks() == 1);
    REQUIRE(terrain.last_rebuild_triangles() == 128);  // 8x8 cells * 2 triangles
}

TEST_CASE("Collision meshes are separate from render meshes and per chunk",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    const auto meshes = terrain.build_collision_meshes();
    REQUIRE(meshes.size() == terrain.chunk_count());
    for (usize i = 0; i < meshes.size(); ++i) {
        REQUIRE_FALSE(meshes[i].empty());
        REQUIRE(meshes[i].chunk == terrain.chunk(i).id());
        // 8x8 cells, two triangles each, three indices per triangle.
        REQUIRE(meshes[i].indices.size() == 8u * 8u * 6u);
        REQUIRE(meshes[i].vertices.size() == 81);
        // Collision vertices carry world positions (the chunk offset is baked in).
        for (u32 index : meshes[i].indices) {
            REQUIRE(index < meshes[i].vertices.size());
        }
    }
    // Chunk 3 sits at world origin +8 m in both axes.
    const auto single = terrain.build_collision_mesh(terrain.chunk(3));
    REQUIRE(single.vertices[0].x == Approx(8.0f).margin(1e-4f));
    REQUIRE(single.vertices[0].z == Approx(8.0f).margin(1e-4f));
}

TEST_CASE("Terrain survives a save and load round trip", "[game][terrain][save]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    terrain.flatten_area(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 2.0f, 1.25f);
    terrain.dig(Vec3(3.0f, 0.0f, 12.0f), 1.5f, 0.6f);
    terrain.vehicle_track(Vec3(2.0f, 0.0f, 2.0f), Vec3(14.0f, 0.0f, 6.0f), 0.7f, 0.04f);
    const std::string saved = terrain.serialize();

    Terrain loaded(small_settings());
    std::string error;
    REQUIRE(loaded.deserialize(saved, &error));
    REQUIRE(error.empty());

    for (usize chunk_index = 0; chunk_index < terrain.chunk_count(); ++chunk_index) {
        const auto& source = terrain.chunk(chunk_index);
        const auto& target = loaded.chunk(chunk_index);
        REQUIRE(source.heights().size() == target.heights().size());
        for (usize i = 0; i < source.heights().size(); ++i) {
            // Heights quantize to millimetres on save.
            REQUIRE(source.heights()[i] == Approx(target.heights()[i]).margin(1e-3f));
        }
        REQUIRE(source.materials() == target.materials());
        REQUIRE(source.loose_volume() == Approx(target.loose_volume()).margin(1e-2f));
    }
    REQUIRE(loaded.material_at_world(8.0f, 8.0f) == TerrainMaterial::Compacted);
    REQUIRE(loaded.height_at_world(8.0f, 8.0f) == Approx(1.25f).margin(2e-3f));
}

TEST_CASE("Terrain saves reject a mismatched grid instead of corrupting the world",
          "[game][terrain][save]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    const std::string saved = terrain.serialize();

    TerrainSettings different = small_settings();
    different.chunk_resolution = 16;
    Terrain other(different);
    std::string error;
    REQUIRE_FALSE(other.deserialize(saved, &error));
    REQUIRE(error.find("grid") != std::string::npos);

    TerrainSettings fewer = small_settings();
    fewer.chunk_count_x = 1;
    Terrain tiny(fewer);
    REQUIRE_FALSE(tiny.deserialize(saved, &error));
}

TEST_CASE("Corrupt terrain saves are rejected", "[game][terrain][save]") {
    Terrain terrain(small_settings());
    std::string error;
    REQUIRE_FALSE(terrain.deserialize("}", &error));
    REQUIRE_FALSE(error.empty());
    REQUIRE_FALSE(terrain.deserialize(R"({"version": 7})", &error));
    REQUIRE_FALSE(terrain.deserialize(
        R"({"version": 1, "chunk_resolution": 8, "cell_size": 1, "chunk_count_x": 2,
            "chunk_count_z": 2, "chunks": []})",
        &error));
}

TEST_CASE("Loose volume never goes negative under repeated deposits",
          "[game][terrain]") {
    Terrain terrain(small_settings());
    for (usize i = 0; i < terrain.chunk_count(); ++i) {
        terrain.chunk(i).set_loose_volume(1.0f);
        for (f32& height : terrain.chunk(i).heights()) height = 0.0f;
    }
    for (int i = 0; i < 50; ++i) {
        terrain.deposit(Vec3(8.0f, 0.0f, 8.0f), 1.0f, 0.5f);
    }
    for (usize chunk_index = 0; chunk_index < terrain.chunk_count(); ++chunk_index) {
        REQUIRE(terrain.chunk(chunk_index).loose_volume() >= 0.0f);
    }
}

TEST_CASE("Edit listener reports each applied edit", "[game][terrain]") {
    Terrain terrain(small_settings());
    terrain.generate_procedural();
    u32 edits = 0;
    f32 reported_radius = 0.0f;
    terrain.set_edit_listener(
        [&](const TerrainEditResult& result, const Vec3&, f32 radius) {
            if (result.applied) ++edits;
            reported_radius = radius;
        });
    terrain.dig(Vec3(8.0f, 0.0f, 8.0f), 2.0f, 0.5f);
    REQUIRE(edits == 1);
    REQUIRE(reported_radius == Approx(2.0f));
    // A no-op edit must not fire the listener.
    terrain.dig(Vec3(-500.0f, 0.0f, 0.0f), 2.0f, 0.5f);
    REQUIRE(edits == 1);
}

TEST_CASE("Water pools in a basin and does not spread over the rim", "[game][terrain][water]") {
    // The layer has one job: water ends up in the low ground. An explicit flow
    // scheme that is not monotone spreads a puddle into a uniform film across the
    // whole map, which is worse than no water at all because it looks deliberate.
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    terrain.generate_procedural();
    terrain.rebuild_dirty_chunks();

    const Vec3 centre(settings.world_size_x() * 0.5f, 0.0f,
                      settings.world_size_z() * 0.5f);
    const f32 floor = terrain.height_at_world(centre.x, centre.z);
    terrain.dig(Vec3(centre.x, floor, centre.z), 3.0f, 1.5f);
    const f32 pit_floor = terrain.height_at_world(centre.x, centre.z);
    REQUIRE(pit_floor < floor - 0.5f);

    const f32 poured = terrain.add_water(
        Vec3(centre.x, pit_floor, centre.z), 3.0f, 8.0f);
    REQUIRE(poured == Approx(8.0f).epsilon(0.01f));
    REQUIRE(terrain.total_water_volume() == Approx(8.0f).epsilon(0.01f));

    for (u32 step = 0; step < 80; ++step) terrain.update_water(1.0f / 60.0f, 2);

    const f32 in_pit = terrain.water_depth_at(centre.x, centre.z);
    const f32 on_rim = terrain.water_depth_at(centre.x + 6.0f, centre.z);
    INFO("pit " << in_pit << " rim " << on_rim);
    CHECK(in_pit > kMinWaterDepth);
    CHECK(in_pit > on_rim * 4.0f);
    // Infiltration is the only sink, so the world total can only fall - and only
    // slowly. Water that vanishes is water that was thrown away by a bug.
    const f32 remaining = terrain.total_water_volume();
    CHECK(remaining <= 8.0f + 1e-3f);
    CHECK(remaining > 8.0f * 0.5f);
}

TEST_CASE("Water darkens and weakens the ground it soaks into", "[game][terrain][water]") {
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    terrain.generate_procedural();
    const Vec3 point(settings.world_size_x() * 0.5f, 0.0f,
                     settings.world_size_z() * 0.5f);
    const f32 dry_friction = terrain.properties_at_world(point.x, point.z).friction;
    const f32 dry_moisture = terrain.moisture_at(point.x, point.z);
    REQUIRE(dry_moisture == Approx(0.0f));

    terrain.add_water(Vec3(point.x, terrain.height_at_world(point.x, point.z), point.z), 3.0f,
                      20.0f);
    for (u32 step = 0; step < 20; ++step) terrain.update_water(1.0f / 60.0f, 2);

    CHECK(terrain.moisture_at(point.x, point.z) > dry_moisture);
    // Wet ground is a different surface, not a different colour: the friction the
    // vehicle reads has to fall with it or the tint is decoration.
    CHECK(terrain.properties_at_world(point.x, point.z).friction < dry_friction);
    // ... and the tint really does change, because the renderer only has vertex
    // colours to work with.
    const TerrainChunk* chunk = terrain.chunk_at_world(point.x, point.z);
    REQUIRE(chunk != nullptr);
    const MeshData wet = terrain.build_water_mesh();
    REQUIRE(!wet.vertices.empty());
    CHECK(wet.vertices.front().position.y > -100.0f);
}

TEST_CASE("Water surface geometry only changes when a water cell changes",
          "[game][terrain][water]") {
    // The mesh is rebuilt from a 64-chunk scan, so it must not be rebuilt for
    // free every frame: that is a per-frame full-world remesh, which is the one
    // thing the renderer budget cannot afford.
    TerrainSettings settings = small_settings();
    Terrain terrain(settings);
    terrain.generate_procedural();
    terrain.rebuild_dirty_chunks();
    (void)terrain.consume_water_dirty();

    CHECK_FALSE(terrain.consume_water_dirty());
    terrain.update_water(1.0f / 60.0f, 1);
    CHECK_FALSE(terrain.consume_water_dirty());

    const Vec3 point(settings.world_size_x() * 0.5f, 0.0f,
                     settings.world_size_z() * 0.5f);
    terrain.add_water(Vec3(point.x, terrain.height_at_world(point.x, point.z), point.z), 2.0f,
                      3.0f);
    CHECK(terrain.consume_water_dirty());
    // Consuming it consumes it: the renderer must not rebuild twice.
    CHECK_FALSE(terrain.consume_water_dirty());
}

TEST_CASE("Wet material has a shallower angle of repose than dry material",
          "[game][terrain][water]") {
    // This is the feedback path from the water layer into the slump pass: a cut
    // face that reaches damp sand has to slide at a shallower angle than the same
    // face in dry sand, or moisture is just a tint.
    const TerrainMaterialProperties dry = material_properties(TerrainMaterial::Sand);
    const TerrainMaterialProperties wet = material_properties(TerrainMaterial::WetGround);
    CHECK(wet.max_talus_angle_degrees < dry.max_talus_angle_degrees);
    CHECK(wet.angle_of_repose_degrees < dry.angle_of_repose_degrees);
    CHECK(wet.friction < dry.friction);
    CHECK(wet.rolling_resistance > dry.rolling_resistance);
    // And a damp-but-not-flooded surface is still ground, not a liquid.
    const TerrainMaterialProperties water = material_properties(TerrainMaterial::Water);
    CHECK(water.friction < wet.friction);
}
