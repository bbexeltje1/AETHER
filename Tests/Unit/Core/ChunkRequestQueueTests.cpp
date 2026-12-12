#include <Aether/World/ChunkRequestQueue.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>
#include <vector>

using aether::world::ChunkKey;
using aether::world::ChunkRequestQueue;
using aether::world::CubeFace;
using aether::world::QueueRequestResult;

static ChunkKey make_key(aether::u32 x) {
    return *ChunkKey::make(1, CubeFace::PositiveX, 8, x, 0);
}

TEST_CASE("Chunk request queue prioritizes urgent work and preserves FIFO ties", "[world][streaming]") {
    ChunkRequestQueue queue(8);
    REQUIRE(queue.request(make_key(0), 1) == QueueRequestResult::Accepted);
    REQUIRE(queue.request(make_key(1), 3) == QueueRequestResult::Accepted);
    REQUIRE(queue.request(make_key(2), 3) == QueueRequestResult::Accepted);
    REQUIRE(queue.request(make_key(3), 2) == QueueRequestResult::Accepted);

    REQUIRE(queue.try_pop()->key == make_key(1));
    REQUIRE(queue.try_pop()->key == make_key(2));
    REQUIRE(queue.try_pop()->key == make_key(3));
    REQUIRE(queue.try_pop()->key == make_key(0));
    REQUIRE_FALSE(queue.try_pop().has_value());
}

TEST_CASE("Chunk request queue deduplicates, cancels, and applies capacity backpressure", "[world][streaming]") {
    ChunkRequestQueue queue(2);
    const ChunkKey a = make_key(0);
    const ChunkKey b = make_key(1);
    const ChunkKey c = make_key(2);
    REQUIRE(queue.request(a, 0) == QueueRequestResult::Accepted);
    REQUIRE(queue.request(a, 10) == QueueRequestResult::AlreadyQueued);
    REQUIRE(queue.request(b, 0) == QueueRequestResult::Accepted);
    REQUIRE(queue.request(c, 100) == QueueRequestResult::Full);
    REQUIRE(queue.size() == 2);
    REQUIRE(queue.cancel(a));
    REQUIRE_FALSE(queue.cancel(a));
    REQUIRE(queue.request(c, 100) == QueueRequestResult::Accepted);
    REQUIRE(queue.try_pop()->key == c);
    REQUIRE(queue.try_pop()->key == b);
    REQUIRE(queue.size() == 0);
}

TEST_CASE("Chunk request queue rejects malformed keys and supports concurrent producers", "[world][streaming]") {
    ChunkRequestQueue queue(128);
    REQUIRE(queue.request(ChunkKey{}, 0) == QueueRequestResult::InvalidKey);

    std::vector<std::thread> producers;
    std::atomic<bool> failed{false};
    for (aether::u32 worker = 0; worker < 4; ++worker) {
        producers.emplace_back([worker, &queue, &failed] {
            for (aether::u32 i = 0; i < 32; ++i) {
                const aether::u32 x = worker * 32 + i;
                const auto result = queue.request(make_key(x), static_cast<aether::i32>(x % 5));
                if (result != QueueRequestResult::Accepted) failed.store(true);
            }
        });
    }
    for (auto& producer : producers) producer.join();
    REQUIRE_FALSE(failed.load());
    REQUIRE(queue.size() == 128);

    aether::usize popped = 0;
    while (queue.try_pop()) ++popped;
    REQUIRE(popped == 128);
}
