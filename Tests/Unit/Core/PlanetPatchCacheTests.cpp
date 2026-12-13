#include <Aether/World/PlanetPatchCache.h>

#include <catch2/catch_test_macros.hpp>

using namespace aether;
using namespace aether::world;

TEST_CASE("patch cache keeps parent coverage until every desired child is resident", "[world][streaming]") {
    PlanetTerrainSettings settings;
    settings.radius_m = 20'000.0;
    settings.relief_m = 80.0;
    PlanetStreamer streamer(settings, 2, 128);
    PlanetPatchCache cache(64);

    std::vector<ChunkKey> roots;
    for (u8 face = 0; face < 6; ++face) {
        const auto key = ChunkKey::make(77, static_cast<CubeFace>(face), 0, 0, 0);
        REQUIRE(key);
        roots.push_back(*key);
    }
    cache.update(roots, streamer);
    while (streamer.queued_count() != 0 || streamer.in_flight_count() != 0) {
        cache.dispatch(streamer);
        streamer.wait_idle();
        cache.update(roots, streamer);
    }
    REQUIRE(cache.resident_count() == 6);
    REQUIRE(cache.visible_patches().size() == 6);

    std::vector<ChunkKey> refined;
    const auto parent = roots.front();
    for (u8 quadrant = 0; quadrant < 4; ++quadrant) {
        const auto child = parent.child(quadrant);
        REQUIRE(child);
        refined.push_back(*child);
    }
    refined.insert(refined.end(), roots.begin() + 1, roots.end());
    cache.update(refined, streamer);
    // Four missing child leaves resolve to their single resident parent.
    REQUIRE(cache.visible_patches().size() == 6);

    while (streamer.queued_count() != 0 || streamer.in_flight_count() != 0) {
        cache.dispatch(streamer);
        streamer.wait_idle();
        cache.update(refined, streamer);
    }
    REQUIRE(cache.visible_patches().size() == 9);
    REQUIRE(cache.pending_uploads(2).size() == 2);
}

TEST_CASE("patch cache falls back to six roots when desired detail exceeds its bound", "[world][streaming]") {
    PlanetPatchCache cache(6);
    PlanetTerrainSettings settings;
    PlanetStreamer streamer(settings, 1, 64);
    std::vector<ChunkKey> excessive;
    for (u8 face = 0; face < 6; ++face) {
        const auto root = ChunkKey::make(2, static_cast<CubeFace>(face), 0, 0, 0);
        REQUIRE(root);
        for (u8 q = 0; q < 4; ++q) excessive.push_back(*root->child(q));
    }
    cache.update(excessive, streamer);
    REQUIRE(cache.desired_count() == 6);
    REQUIRE(cache.capacity() == 6);
}

TEST_CASE("separate caches keep a planet and moon body independent", "[world][streaming][celestial][lod]") {
    PlanetTerrainSettings planet_settings;
    planet_settings.radius_m = 6'371'000.0;
    planet_settings.relief_m = 9'000.0;
    planet_settings.seed = 11;
    PlanetTerrainSettings moon_settings;
    moon_settings.radius_m = 1'737'400.0;
    moon_settings.relief_m = 9'000.0;
    moon_settings.seed = 22;

    PlanetStreamer planet_streamer(planet_settings, 1, 32, 32);
    PlanetStreamer moon_streamer(moon_settings, 1, 32, 24);
    PlanetPatchCache planet_cache(32);
    PlanetPatchCache moon_cache(32);

    std::vector<ChunkKey> planet_roots;
    std::vector<ChunkKey> moon_roots;
    for (u8 face = 0; face < 6; ++face) {
        const auto planet = ChunkKey::make(101, static_cast<CubeFace>(face), 0, 0, 0);
        const auto moon = ChunkKey::make(202, static_cast<CubeFace>(face), 0, 0, 0);
        REQUIRE(planet);
        REQUIRE(moon);
        planet_roots.push_back(*planet);
        moon_roots.push_back(*moon);
    }

    for (int pass = 0; pass < 8; ++pass) {
        planet_cache.update(planet_roots, planet_streamer);
        moon_cache.update(moon_roots, moon_streamer);
        planet_cache.dispatch(planet_streamer);
        moon_cache.dispatch(moon_streamer);
        planet_streamer.wait_idle();
        moon_streamer.wait_idle();
    }
    planet_cache.update(planet_roots, planet_streamer);
    moon_cache.update(moon_roots, moon_streamer);

    const auto planet_visible = planet_cache.visible_patches();
    const auto moon_visible = moon_cache.visible_patches();
    REQUIRE(planet_visible.size() == 6);
    REQUIRE(moon_visible.size() == 6);
    for (const PlanetPatch* patch : planet_visible) REQUIRE(patch->key.body_id == 101);
    for (const PlanetPatch* patch : moon_visible) REQUIRE(patch->key.body_id == 202);
    REQUIRE(planet_visible.front()->resolution == 32);
    REQUIRE(moon_visible.front()->resolution == 24);
}
