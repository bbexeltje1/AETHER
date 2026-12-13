#include <Aether/World/PlanetLodSelector.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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
