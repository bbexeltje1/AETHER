#include <Aether/World/PlanetStreamer.h>

#include <catch2/catch_test_macros.hpp>

using aether::world::ChunkKey;
using aether::world::CubeFace;
using aether::world::PlanetStreamer;
using aether::world::PlanetTerrainSettings;
using aether::world::QueueRequestResult;

static ChunkKey stream_key(aether::u32 x) {
    return *ChunkKey::make(55, CubeFace::PositiveY, 3, x, 2);
}

TEST_CASE("Planet streamer generates prioritized patches with bounded dispatch", "[world][streaming]") {
    PlanetTerrainSettings settings;
    settings.seed = 12345;
    PlanetStreamer streamer(settings, 2, 8);
    const ChunkKey low = stream_key(0);
    const ChunkKey high_a = stream_key(1);
    const ChunkKey high_b = stream_key(2);

    REQUIRE(streamer.request(low, 1) == QueueRequestResult::Accepted);
    REQUIRE(streamer.request(high_a, 10) == QueueRequestResult::Accepted);
    REQUIRE(streamer.request(high_b, 10) == QueueRequestResult::Accepted);
    REQUIRE(streamer.request(high_a, 50) == QueueRequestResult::AlreadyQueued);
    REQUIRE(streamer.queued_count() == 3);

    REQUIRE(streamer.dispatch_available() == 2);
    REQUIRE(streamer.in_flight_count() == 2);
    REQUIRE(streamer.queued_count() == 1);
    streamer.wait_idle();
    auto first = streamer.take_completed();
    REQUIRE(first.size() == 2);
    REQUIRE(first[0].success);
    REQUIRE(first[1].success);
    REQUIRE(first[0].patch.vertices.size() == 17 * 17 + 4 * 17);
    REQUIRE(first[0].patch.indices.size() == 16 * 16 * 6 + 4 * 16 * 6);

    REQUIRE(streamer.dispatch_available() == 1);
    streamer.wait_idle();
    auto last = streamer.take_completed();
    REQUIRE(last.size() == 1);
    REQUIRE(last.front().success);
    REQUIRE(last.front().key == low);
    REQUIRE(streamer.in_flight_count() == 0);
}

TEST_CASE("Planet streamer cancels queued requests before dispatch", "[world][streaming]") {
    PlanetStreamer streamer(PlanetTerrainSettings{}, 1, 4);
    const ChunkKey canceled = stream_key(3);
    const ChunkKey keep = stream_key(4);
    REQUIRE(streamer.request(canceled, 0) == QueueRequestResult::Accepted);
    REQUIRE(streamer.request(keep, 1) == QueueRequestResult::Accepted);
    REQUIRE(streamer.cancel(canceled));
    REQUIRE_FALSE(streamer.cancel(canceled));
    REQUIRE(streamer.queued_count() == 1);
    REQUIRE(streamer.dispatch_available() == 1);
    streamer.wait_idle();
    const auto completed = streamer.take_completed();
    REQUIRE(completed.size() == 1);
    REQUIRE(completed.front().key == keep);
    REQUIRE(completed.front().success);
}

TEST_CASE("Planet streamer honours a caller-chosen patch resolution", "[world][streaming][lod]") {
    PlanetTerrainSettings settings;
    settings.seed = 777;
    PlanetStreamer streamer(settings, 1, 4, 32);
    const ChunkKey key = stream_key(5);
    REQUIRE(streamer.request(key, 1) == QueueRequestResult::Accepted);
    REQUIRE(streamer.dispatch_available() == 1);
    streamer.wait_idle();
    const auto completed = streamer.take_completed();
    REQUIRE(completed.size() == 1);
    REQUIRE(completed.front().success);
    REQUIRE(completed.front().patch.resolution == 32);
    REQUIRE(completed.front().patch.vertices.size() == 33 * 33 + 4 * 33);
}
