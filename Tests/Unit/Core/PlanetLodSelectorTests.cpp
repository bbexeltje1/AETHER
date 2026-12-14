#include <Aether/World/PlanetLodSelector.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>

#include <array>
#include <set>

using namespace aether;
using namespace aether::world;

TEST_CASE("planet LOD selection produces a bounded complete cube-face cover", "[world][lod]") {
    PlanetTerrainSettings terrain;
    terrain.radius_m = 1'737'400.0;
    PlanetLodView view;
    view.camera_relative_to_planet_m = DVec3(0.0, 0.0, terrain.radius_m + 500.0);
    view.max_level = 8;
    view.target_error_px = 3.0;

    const auto near_tiles = PlanetLodSelector::select(1, terrain, view);
    REQUIRE(near_tiles.size() > 6);
    std::set<ChunkKey> unique(near_tiles.begin(), near_tiles.end());
    REQUIRE(unique.size() == near_tiles.size());
    for (const ChunkKey& key : near_tiles) {
        REQUIRE(key.valid());
        REQUIRE(key.level <= view.max_level);
    }

    view.camera_relative_to_planet_m = DVec3(0.0, 0.0, 3'000'000'000.0);
    const auto far_tiles = PlanetLodSelector::select(1, terrain, view);
    REQUIRE(far_tiles.size() == 6);
}

TEST_CASE("planet LOD balances local refinement within a strict leaf budget", "[world][lod]") {
    PlanetTerrainSettings terrain;
    terrain.radius_m = 1'737'400.0;
    PlanetLodView view;
    view.camera_relative_to_planet_m = DVec3(0.0, 0.0, terrain.radius_m + 1'000.0);
    view.max_level = 12;
    view.max_patches = 64;
    const auto leaves = PlanetLodSelector::select(4, terrain, view);
    REQUIRE(leaves.size() <= view.max_patches);
    REQUIRE(leaves.size() > 6);

    std::array<double, 6> coverage{};
    for (const ChunkKey& key : leaves) {
        coverage[static_cast<std::size_t>(key.face)] +=
            1.0 / static_cast<double>(u64{1} << (2U * key.level));
    }
    for (double face_coverage : coverage) REQUIRE(face_coverage == Catch::Approx(1.0));

    view.camera_relative_to_planet_m = DVec3(0.0, 0.0, 3'000'000'000.0);
    const auto distant = PlanetLodSelector::select(4, terrain, view);
    REQUIRE(distant.size() == 6);
}

TEST_CASE("planet LOD selection rejects invalid view parameters", "[world][lod]") {
    PlanetTerrainSettings terrain;
    PlanetLodView view;
    view.viewport_height_px = 0;
    REQUIRE(PlanetLodSelector::select(1, terrain, view).empty());
}

TEST_CASE("LOD culling removes the far hemisphere and respects the frustum",
          "[world][lod][culling]") {
    PlanetTerrainSettings terrain;
    terrain.radius_m = 1'737'400.0;
    PlanetLodView view;
    view.camera_relative_to_planet_m = DVec3(0.0, 0.0, terrain.radius_m + 1'000.0);
    view.camera_forward = DVec3(0.0, 0.0, -1.0);
    view.camera_up = DVec3(0.0, 1.0, 0.0);
    view.frustum_culling = true;
    view.horizon_culling = true;
    view.max_level = 8;
    view.target_error_px = 3.0;

    const auto leaves = PlanetLodSelector::select(1, terrain, view);
    REQUIRE_FALSE(leaves.empty());
    bool has_near_face = false;
    for (const ChunkKey& key : leaves) {
        REQUIRE(key.valid());
        REQUIRE(key.level <= view.max_level);
        REQUIRE(key.face != CubeFace::NegativeZ);
        if (key.face == CubeFace::PositiveZ) has_near_face = true;
    }
    REQUIRE(has_near_face);

    // The same camera without culling still covers all six faces.
    view.frustum_culling = false;
    view.horizon_culling = false;
    const auto full = PlanetLodSelector::select(1, terrain, view);
    std::array<bool, 6> faces{};
    for (const ChunkKey& key : full) faces[static_cast<std::size_t>(key.face)] = true;
    for (bool present : faces) REQUIRE(present);
}

TEST_CASE("LOD state provides deterministic refinement hysteresis",
          "[world][lod][hysteresis]") {
    PlanetTerrainSettings terrain;
    terrain.radius_m = 1'737'400.0;
    PlanetLodView view;
    view.camera_relative_to_planet_m = DVec3(0.0, 0.0, terrain.radius_m + 1'000.0);
    view.max_level = 12;
    view.max_patches = 64;
    view.refine_threshold_scale = 1.2;

    PlanetLodState state;
    const auto first = PlanetLodSelector::select(4, terrain, view, &state);
    const auto second = PlanetLodSelector::select(4, terrain, view, &state);
    const auto third = PlanetLodSelector::select(4, terrain, view, &state);

    REQUIRE(state.frame == 3);
    REQUIRE(second.size() <= first.size());
    REQUIRE(third == second);
    REQUIRE_FALSE(state.previous_leaves.empty());
}

TEST_CASE("LOD rejects invalid culling and hysteresis parameters",
          "[world][lod][validation]") {
    PlanetTerrainSettings terrain;
    PlanetLodView view;
    view.refine_threshold_scale = 0.5;
    REQUIRE(PlanetLodSelector::select(1, terrain, view).empty());
    view.refine_threshold_scale = 1.0;
    view.aspect_ratio = 0.0;
    REQUIRE(PlanetLodSelector::select(1, terrain, view).empty());
    view.aspect_ratio = 16.0 / 9.0;
    view.camera_forward = DVec3(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0);
    REQUIRE(PlanetLodSelector::select(1, terrain, view).empty());
}

TEST_CASE("Morph weight fades with camera distance and is bounded", "[world][lod][morph]") {
    PlanetTerrainSettings terrain;
    terrain.radius_m = 6'371'000.0;
    const auto key = ChunkKey::make(7, CubeFace::PositiveZ, 6, 20, 20);
    REQUIRE(key);

    PlanetLodView view;
    view.viewport_height_px = 1080;
    view.vertical_fov_radians = 1.0471975511965976;
    view.target_error_px = 2.0;

    // Distance the weight from a camera hovering straight above the patch, so the
    // test isolates distance rather than face-centre direction.
    const f64 u = 2.0 * (static_cast<f64>(key->x) + 0.5) / 64.0 - 1.0;
    const f64 v = 2.0 * (static_cast<f64>(key->y) + 0.5) / 64.0 - 1.0;
    const DVec3 center_direction = glm::normalize(DVec3(u, v, 1.0));
    const auto camera_at_altitude = [&](f64 altitude_m) {
        view.camera_relative_to_planet_m =
            center_direction * (terrain.radius_m + altitude_m);
    };

    // Very far: the patch is far below the error threshold, so it is fully
    // detailed and has nothing to morph.
    camera_at_altitude(terrain.radius_m * 2.0);
    const f64 far_weight = patch_morph_weight(*key, terrain, view);
    REQUIRE(far_weight == Catch::Approx(0.0));

    // Right on the surface: the patch is far above the threshold, so it must be
    // fully morphed toward its parent.
    camera_at_altitude(10.0);
    const f64 near_weight = patch_morph_weight(*key, terrain, view);
    REQUIRE(near_weight == Catch::Approx(1.0));

    // Monotonic in distance: retreating never increases the morph weight.
    f64 previous = 1.1;
    bool saw_mid = false;
    for (f64 altitude = 10.0; altitude < terrain.radius_m * 2.0; altitude *= 1.15) {
        camera_at_altitude(altitude);
        const f64 weight = patch_morph_weight(*key, terrain, view);
        REQUIRE(weight >= 0.0);
        REQUIRE(weight <= 1.0);
        REQUIRE(weight <= previous + 1e-12);
        if (weight > 0.02 && weight < 0.98) saw_mid = true;
        previous = weight;
    }
    REQUIRE(saw_mid); // the transition is continuous, not a step
}

TEST_CASE("Morph weight rejects invalid input instead of producing garbage",
          "[world][lod][morph]") {
    PlanetTerrainSettings terrain;
    PlanetLodView view;
    const auto key = ChunkKey::make(7, CubeFace::PositiveZ, 6, 20, 20);
    REQUIRE(key);

    REQUIRE(patch_morph_weight(ChunkKey{}, terrain, view) == 0.0);

    terrain.radius_m = 0.0;
    REQUIRE(patch_morph_weight(*key, terrain, view) == 0.0);
    terrain.radius_m = 6'371'000.0;

    PlanetLodView bad_fov = view;
    bad_fov.vertical_fov_radians = 0.0;
    REQUIRE(patch_morph_weight(*key, terrain, bad_fov) == 0.0);

    PlanetLodView bad_height = view;
    bad_height.viewport_height_px = 0;
    REQUIRE(patch_morph_weight(*key, terrain, bad_height) == 0.0);

    PlanetLodView bad_target = view;
    bad_target.target_error_px = 0.0;
    REQUIRE(patch_morph_weight(*key, terrain, bad_target) == 0.0);

    PlanetLodView bad_camera = view;
    bad_camera.camera_relative_to_planet_m =
        DVec3(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0);
    REQUIRE(patch_morph_weight(*key, terrain, bad_camera) == 0.0);
}

TEST_CASE("Refinement aimed at a point reaches the ground underfoot", "[world][lod]") {
    // The bug this exists for: a budgeted selection spreads itself evenly and the
    // terrain within metres of a standing player stays continent-sized. Measured at
    // 420 patches, the finest tile was 42 km across - the surface was there and had no
    // detail on it at all.
    PlanetTerrainSettings terrain;
    terrain.radius_m = 6'371'000.0;
    terrain.relief_m = 6'000.0;
    const DVec3 feet(0.0, 0.0, terrain.radius_m + 1.7);

    const auto chain = aether::world::select_towards_point(1, terrain, feet, 22);
    REQUIRE_FALSE(chain.empty());

    // The chain contains one leaf per level, plus the face roots: about 6 * levels.
    std::set<ChunkKey> unique(chain.begin(), chain.end());
    REQUIRE(unique.size() == chain.size());
    REQUIRE(chain.size() < 200); // bounded, unlike a budgeted selection at this depth

    int finest = 0;
    for (const ChunkKey& key : chain) finest = std::max(finest, static_cast<int>(key.level));
    REQUIRE(finest == 22);
    // The guarantee that matters: a level-22 patch is about 2.6 m across on Terra, so
    // there is terrain at metre scale directly under the player.
    const f64 finest_edge_m =
        terrain.radius_m * (1.7 / std::ldexp(1.0, finest)) * 0.5 * 2.0;
    REQUIRE(finest_edge_m < 5.0);

    // And the chain actually points at the player. A root face centre is 90 degrees
    // away by construction and a level-1 patch is 45 degrees across, so the whole
    // chain cannot be close; the assertion is that the chain *converges*. Only the
    // leaves at the requested depth need to contain the player, and each contains the
    // previous level's region, so the distance must fall sharply as level rises.
    f64 previous_distance = 1e18;
    for (int level = 10; level <= 22; ++level) {
        const ChunkKey* found = nullptr;
        for (const ChunkKey& key : chain) {
            if (key.level == static_cast<u8>(level) && key.face == CubeFace::PositiveZ) {
                found = &key;
                break;
            }
        }
        INFO("level " << level);
        REQUIRE(found != nullptr);
        const f64 tiles = std::ldexp(1.0, level);
        const f64 u = 2.0 * (static_cast<f64>(found->x) + 0.5) / tiles - 1.0;
        const f64 v = 2.0 * (static_cast<f64>(found->y) + 0.5) / tiles - 1.0;
        const DVec3 centre = aether::world::cube_face_direction(found->face, u, v) * terrain.radius_m;
        const f64 distance = glm::distance(centre, feet);
        REQUIRE(distance <= previous_distance);
        previous_distance = distance;
    }
    // At the deepest level the patch is metres from the player's feet.
    REQUIRE(previous_distance < 5.0);

    // Degenerate input is empty, not a crash or an infinite loop.
    REQUIRE(aether::world::select_towards_point(1, terrain, DVec3(0.0), 22).empty());
    REQUIRE(aether::world::select_towards_point(aether::kInvalidObjectId, terrain, feet, 22)
                .empty());
}

TEST_CASE("Aimed refinement respects its level cap", "[world][lod]") {
    PlanetTerrainSettings terrain;
    terrain.radius_m = 6'371'000.0;
    const DVec3 feet(0.0, 0.0, terrain.radius_m + 1.7);
    for (const u8 cap : {0, 4, 8, 12}) {
        const auto chain = aether::world::select_towards_point(1, terrain, feet, cap);
        REQUIRE_FALSE(chain.empty());
        for (const ChunkKey& key : chain) REQUIRE(key.level <= cap);
    }
}
