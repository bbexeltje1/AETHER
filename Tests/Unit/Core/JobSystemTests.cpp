#include <Aether/Core/JobSystem.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <stdexcept>
#include <vector>

TEST_CASE("JobSystem runs submitted work and transports results", "[core][jobs]") {
    aether::JobSystem jobs(2);
    auto value = jobs.submit([](int a, int b) { return a + b; }, 20, 22);
    REQUIRE(value.get() == 42);

    std::atomic<int> completed{0};
    std::vector<std::future<void>> futures;
    for (int i = 0; i < 128; ++i) {
        futures.emplace_back(jobs.submit([&completed] { completed.fetch_add(1); }));
    }
    for (auto& future : futures) future.get();
    jobs.wait_idle();
    REQUIRE(completed.load() == 128);
    REQUIRE(jobs.pending_count() == 0);
}

TEST_CASE("JobSystem propagates task exceptions through futures", "[core][jobs]") {
    aether::JobSystem jobs(1);
    auto failed = jobs.submit([]() -> int { throw std::runtime_error("expected task failure"); });
    REQUIRE_THROWS_AS(failed.get(), std::runtime_error);
    REQUIRE(jobs.submit([] { return 7; }).get() == 7);
}

TEST_CASE("JobSystem shutdown drains queued work and rejects later submissions", "[core][jobs]") {
    aether::JobSystem jobs(2);
    std::atomic<int> completed{0};
    for (int i = 0; i < 64; ++i) {
        jobs.submit([&completed] { completed.fetch_add(1); });
    }
    jobs.shutdown();
    REQUIRE(completed.load() == 64);
    REQUIRE(jobs.worker_count() == 2);
    REQUIRE_THROWS_AS(jobs.submit([] {}), std::runtime_error);
}
