// AETHER Engine -- timing tests.
#include <Aether/Core/Time.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <thread>

using namespace aether;

using Catch::Approx;

TEST_CASE("Clock measures elapsed time monotonically", "[core][time]") {
    aether::Clock clock;
    const f64 first = clock.elapsed_seconds();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const f64 second = clock.elapsed_seconds();
    REQUIRE(second >= first);
    REQUIRE(second >= 0.001);
}

TEST_CASE("Clock lap returns the interval since the previous lap", "[core][time]") {
    aether::Clock clock;
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    const f64 lap = clock.lap_seconds();
    REQUIRE(lap >= 0.002);
    const f64 immediate = clock.lap_seconds();
    REQUIRE(immediate < lap);
}

TEST_CASE("FrameTimer clamps pathological frame deltas", "[core][time]") {
    aether::FrameTimer timer(/*smoothing*/ 1.0);
    timer.set_max_delta_seconds(0.1);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    timer.tick();
    REQUIRE(timer.delta_seconds() <= 0.1);
    REQUIRE(timer.delta_seconds() > 0.0);
    REQUIRE(timer.frame_index() == 1);
}

TEST_CASE("FixedStepAccumulator produces 60 steps per simulated second", "[core][time]") {
    aether::FixedStepAccumulator accumulator(1.0 / 60.0, 8, 0.5);
    u32 steps = 0;
    // Feed 120 frames of 1/120 s => exactly 1 second of simulation.
    for (int i = 0; i < 120; ++i) {
        accumulator.add(1.0 / 120.0);
        while (accumulator.consume_step()) ++steps;
    }
    REQUIRE(steps == 60);
    REQUIRE(accumulator.total_steps() == 60);
}

TEST_CASE("FixedStepAccumulator exposes interpolation alpha in [0,1)", "[core][time]") {
    aether::FixedStepAccumulator accumulator(0.1, 8, 0.5);
    accumulator.add(0.05);
    REQUIRE_FALSE(accumulator.consume_step());
    REQUIRE(accumulator.alpha() == Approx(0.5).margin(1e-9));

    accumulator.add(0.06);
    REQUIRE(accumulator.consume_step());
    REQUIRE(accumulator.alpha() == Approx(0.1).margin(1e-6));
    REQUIRE(accumulator.alpha() >= 0.0);
    REQUIRE(accumulator.alpha() < 1.0);
}

TEST_CASE("FixedStepAccumulator caps steps per frame and records overruns", "[core][time]") {
    aether::FixedStepAccumulator accumulator(1.0 / 60.0, 3, 1.0);
    accumulator.add(1.0);  // a full second in one frame
    u32 steps = 0;
    while (accumulator.consume_step()) ++steps;
    REQUIRE(steps == 3);
    REQUIRE(accumulator.overrun_count() >= 1);
}

TEST_CASE("FixedStepAccumulator ignores non-positive deltas", "[core][time]") {
    aether::FixedStepAccumulator accumulator(0.01, 4, 0.1);
    accumulator.add(0.0);
    accumulator.add(-1.0);
    REQUIRE_FALSE(accumulator.consume_step());
    REQUIRE(accumulator.total_steps() == 0);
}

TEST_CASE("FixedStepAccumulator reset clears pending time", "[core][time]") {
    aether::FixedStepAccumulator accumulator(0.01, 4, 0.1);
    accumulator.add(0.5);
    accumulator.reset();
    REQUIRE_FALSE(accumulator.consume_step());
    REQUIRE(accumulator.alpha() == Approx(0.0));
}
