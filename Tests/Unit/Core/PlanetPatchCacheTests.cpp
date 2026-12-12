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
