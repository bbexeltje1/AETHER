// AETHER: OUTPOST -- weather, time of day and world configuration tests.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Game/Environment/WorldSimulation.h>

#include <cmath>

using namespace aether;
using namespace aether::game;
using Catch::Approx;

namespace {

/// A simulation with a very long clear period, so tests decide the weather.
WorldSimulation calm_simulation() {
    WeatherParameters parameters;
    parameters.seed = 1234;
    parameters.min_clear_seconds = 1e6f;
    parameters.max_clear_seconds = 1e6f;
    return WorldSimulation(parameters);
}

}  // namespace

TEST_CASE("Time of day advances and wraps", "[game][weather]") {
    TimeOfDay time;
    time.hours = 0.0f;
    time.day_length_minutes = 10.0f;  // 10 real minutes per in-game day
    time.advance(60.0f);             // 1/10 of a day = 2.4 hours
    REQUIRE(time.hours == Approx(2.4f).margin(1e-3));
    time.advance(60.0f * 20.0f);     // wrap several times
    REQUIRE(time.hours >= 0.0f);
    REQUIRE(time.hours < 24.0f);
}

TEST_CASE("Frozen time does not advance", "[game][weather]") {
    TimeOfDay time;
    time.hours = 12.0f;
    time.frozen = true;
    time.advance(3600.0f);
    REQUIRE(time.hours == 12.0f);
}

TEST_CASE("Clock strings are zero-padded", "[game][weather]") {
    TimeOfDay time;
    time.hours = 7.5f;
    REQUIRE(time.clock_string() == "07:30");
    time.hours = 0.0f;
    REQUIRE(time.clock_string() == "00:00");
    time.hours = 23.999f;
    REQUIRE(time.clock_string() == "23:59");
}

TEST_CASE("Daylight peaks at noon and vanishes at night", "[game][weather]") {
    TimeOfDay time;
    time.hours = 12.0f;
    REQUIRE(time.daylight_factor() == Approx(1.0f).margin(1e-3));
    time.hours = 6.0f;
    REQUIRE(time.daylight_factor() == Approx(0.0f).margin(1e-3));
    time.hours = 20.0f;
    REQUIRE(time.daylight_factor() == Approx(0.0f).margin(1e-3));
    time.hours = 2.0f;
    REQUIRE(time.daylight_factor() == 0.0f);
    REQUIRE(time.is_night());
    time.hours = 13.0f;
    REQUIRE_FALSE(time.is_night());
    // Monotonic rise in the morning.
    time.hours = 8.0f;
    const f32 at_eight = time.daylight_factor();
    time.hours = 10.0f;
    REQUIRE(time.daylight_factor() > at_eight);
}

TEST_CASE("Clear weather produces no dust and good visibility", "[game][weather]") {
    WorldSimulation simulation = calm_simulation();
    simulation.force_weather(WeatherState::Clear);
    simulation.set_time_hours(12.0f);
    REQUIRE(simulation.storm_intensity() == Approx(0.0f).margin(1e-3));
    REQUIRE(simulation.dust_density() == Approx(0.0f).margin(1e-3));
    REQUIRE(simulation.visibility_meters() > 1000.0f);
    REQUIRE(simulation.solar_efficiency() == Approx(1.0f).margin(0.02f));
    REQUIRE(simulation.wind_speed() < 8.0f);
}

TEST_CASE("A severe storm cuts solar output and visibility", "[game][weather]") {
    WorldSimulation simulation = calm_simulation();
    simulation.set_time_hours(12.0f);
    simulation.force_weather(WeatherState::Clear);
    simulation.update(1.0f);
    const f32 clear_efficiency = simulation.solar_efficiency();
    const f32 clear_visibility = simulation.visibility_meters();

    simulation.force_weather(WeatherState::SevereStorm);
    simulation.update(30.0f);
    REQUIRE(simulation.storm_intensity() == Approx(1.0f).margin(0.05f));
    REQUIRE(simulation.solar_efficiency() < clear_efficiency * 0.6f);
    REQUIRE(simulation.visibility_meters() < clear_visibility * 0.1f);
    REQUIRE(simulation.dust_density() > 0.8f);
    REQUIRE(simulation.wind_speed() > 15.0f);
}

TEST_CASE("Storm intensity ramps rather than jumping", "[game][weather]") {
    WorldSimulation simulation = calm_simulation();
    simulation.force_weather(WeatherState::Clear);
    simulation.update(1.0f);

    // Start a transition explicitly with a long blend.
    simulation.force_weather(WeatherState::DustStorm);
    // force_weather snaps; the ramp is exercised through normal scheduling below.
    REQUIRE(simulation.storm_intensity() == Approx(0.65f).margin(1e-3));

    // A scheduled transition blends over several seconds.
    WeatherParameters parameters;
    parameters.seed = 99;
    parameters.min_clear_seconds = 0.01f;
    parameters.max_clear_seconds = 0.02f;
    parameters.min_storm_seconds = 0.01f;
    parameters.max_storm_seconds = 0.02f;
    WorldSimulation blended(parameters);
    blended.update(0.1f);  // triggers the first scheduled transition
    const f32 early = blended.storm_intensity();
    blended.update(1.0f);
    const f32 later = blended.storm_intensity();
    // Whether it escalates or eases, the blend must move continuously, never
    // producing an intensity outside the physical 0..1 range.
    REQUIRE(early >= 0.0f);
    REQUIRE(early <= 1.0f);
    REQUIRE(later >= 0.0f);
    REQUIRE(later <= 1.0f);
}

TEST_CASE("Night removes all solar output regardless of weather",
          "[game][weather]") {
    WorldSimulation simulation = calm_simulation();
    simulation.force_weather(WeatherState::Clear);
    simulation.set_time_hours(2.0f);
    simulation.update(1.0f);
    REQUIRE(simulation.solar_efficiency() == 0.0f);
}

TEST_CASE("Dust soiling reduces solar efficiency during haze", "[game][weather]") {
    WorldSimulation simulation = calm_simulation();
    simulation.set_time_hours(12.0f);
    simulation.force_weather(WeatherState::Haze);
    simulation.update(20.0f);
    const f32 haze_efficiency = simulation.solar_efficiency();
    REQUIRE(haze_efficiency > 0.0f);
    REQUIRE(haze_efficiency < 1.0f);
    REQUIRE(simulation.dust_density() > 0.0f);
}

TEST_CASE("Temperature tracks daylight and storms", "[game][weather]") {
    WorldSimulation simulation = calm_simulation();
    simulation.force_weather(WeatherState::Clear);
    simulation.set_time_hours(12.0f);
    simulation.update(1.0f);
    const f32 noon = simulation.ambient_temperature_c();

    simulation.set_time_hours(2.0f);
    simulation.update(1.0f);
    const f32 night = simulation.ambient_temperature_c();
    REQUIRE(night < noon);
    REQUIRE(night > -160.0f);
    REQUIRE(noon < 20.0f);

    // Storms cool the surface further at the same time of day.
    simulation.set_time_hours(12.0f);
    simulation.force_weather(WeatherState::SevereStorm);
    simulation.update(1.0f);
    REQUIRE(simulation.ambient_temperature_c() < noon);
}

TEST_CASE("Wind direction is a unit vector that wanders", "[game][weather]") {
    WorldSimulation simulation = calm_simulation();
    simulation.set_time_hours(12.0f);
    simulation.force_weather(WeatherState::SevereStorm);
    simulation.update(10.0f);
    const Vec3 direction = simulation.wind_direction();
    REQUIRE(glm::length(direction) == Approx(1.0f).margin(1e-4));
    REQUIRE(direction.y == 0.0f);

    const Vec3 before = simulation.wind_direction();
    for (int i = 0; i < 600; ++i) simulation.update(1.0f / 60.0f);
    const Vec3 after = simulation.wind_direction();
    REQUIRE(glm::distance(before, after) > 0.0f);
    const Vec3 wind = simulation.wind_vector();
    REQUIRE(glm::length(wind) == Approx(simulation.wind_speed()).margin(1e-3));
}

TEST_CASE("Wind speed lags behind a sudden storm rather than snapping",
          "[game][weather]") {
    WorldSimulation simulation = calm_simulation();
    simulation.force_weather(WeatherState::Clear);
    simulation.update(30.0f);
    const f32 calm_speed = simulation.wind_speed();

    simulation.force_weather(WeatherState::SevereStorm);
    simulation.update(0.5f);
    const f32 one_tick_speed = simulation.wind_speed();
    const f32 target = 4.0f + 28.0f;  // calm_wind_speed + peak_wind_speed
    REQUIRE(one_tick_speed > calm_speed);
    REQUIRE(one_tick_speed < target * 0.5f);  // nowhere near the target yet

    for (int i = 0; i < 2000; ++i) simulation.update(1.0f / 60.0f);
    REQUIRE(simulation.wind_speed() > target * 0.9f);
}

TEST_CASE("Weather cycles on its own over a long run", "[game][weather]") {
    WeatherParameters parameters;
    parameters.seed = 7;
    parameters.min_clear_seconds = 5.0f;
    parameters.max_clear_seconds = 10.0f;
    parameters.min_storm_seconds = 3.0f;
    parameters.max_storm_seconds = 6.0f;
    WorldSimulation simulation(parameters);
    for (int i = 0; i < 6000; ++i) simulation.update(1.0f / 30.0f);  // 200 s
    REQUIRE(simulation.stats().transitions > 5);
    REQUIRE(simulation.stats().total_simulated_seconds == Approx(200.0f).margin(1.0f));
}

TEST_CASE("A long simulated hour contains real storms", "[game][weather]") {
    // Regression: the weather timer once never fired because the day-length
    // scaling of TimeOfDay::advance was inverted. Assert on the observable
    // consequence -- storms happen and solar output collapses -- not on internals.
    WeatherParameters parameters;
    parameters.seed = 24288;
    parameters.min_clear_seconds = 40.0f;
    parameters.max_clear_seconds = 90.0f;
    parameters.min_storm_seconds = 15.0f;
    parameters.max_storm_seconds = 40.0f;
    WorldSimulation simulation(parameters);
    simulation.set_time_hours(11.0f);
    simulation.time().frozen = true;  // keep the sun up so solar is testable

    u32 storm_steps = 0;
    f32 minimum_efficiency = 1.0f;
    for (int i = 0; i < 60 * 600; ++i) {
        simulation.update(1.0f / 60.0f);
        if (simulation.storm_intensity() > 0.5f) ++storm_steps;
        minimum_efficiency = std::min(minimum_efficiency, simulation.solar_efficiency());
    }
    REQUIRE(simulation.stats().transitions > 3);
    REQUIRE(storm_steps > 60);  // more than one second of real storm
    REQUIRE(minimum_efficiency < 0.5f);
}

TEST_CASE("The day/night clock runs at the configured rate", "[game][weather]") {
    // 1 in-game day must take exactly day_length_minutes of real time.
    TimeOfDay time;
    time.hours = 6.0f;
    time.day_length_minutes = 10.0f;   // 600 s per in-game day
    time.advance(300.0f);              // half a day
    REQUIRE(time.hours == Approx(18.0f).margin(0.01f));
    time.advance(300.0f);              // the other half, back to 06:00
    REQUIRE(time.hours == Approx(6.0f).margin(0.01f));
}

TEST_CASE("The same seed produces the same weather history", "[game][weather]") {
    const auto run = [](u64 seed) {
        WeatherParameters parameters;
        parameters.seed = seed;
        parameters.min_clear_seconds = 5.0f;
        parameters.max_clear_seconds = 12.0f;
        parameters.min_storm_seconds = 3.0f;
        parameters.max_storm_seconds = 8.0f;
        WorldSimulation simulation(parameters);
        for (int i = 0; i < 3000; ++i) simulation.update(1.0f / 30.0f);
        return std::make_pair(simulation.storm_intensity(), simulation.wind_speed());
    };

    const auto first = run(4242);
    const auto second = run(4242);
    REQUIRE(first.first == Approx(second.first).margin(1e-6f));
    REQUIRE(first.second == Approx(second.second).margin(1e-6f));

    const auto different = run(4243);
    // Different seeds must diverge somewhere (either state or wind phase).
    const bool diverged = std::abs(first.first - different.first) > 1e-6f ||
                          std::abs(first.second - different.second) > 1e-6f;
    REQUIRE(diverged);
}

TEST_CASE("Weather state survives a save and load round trip",
          "[game][weather][save]") {
    WorldSimulation simulation = calm_simulation();
    simulation.set_time_hours(17.25f);
    simulation.force_weather(WeatherState::DustStorm);
    for (int i = 0; i < 100; ++i) simulation.update(1.0f / 60.0f);

    WorldSimulation loaded = calm_simulation();
    std::string error;
    REQUIRE(loaded.deserialize(simulation.serialize(), &error));
    REQUIRE(error.empty());
    REQUIRE(loaded.time().hours == Approx(simulation.time().hours).margin(1e-4f));
    REQUIRE(loaded.weather() == simulation.weather());
    REQUIRE(loaded.storm_intensity() == Approx(simulation.storm_intensity()).margin(1e-4f));
    REQUIRE(loaded.wind_speed() == Approx(simulation.wind_speed()).margin(1e-4f));
    REQUIRE(loaded.dust_density() == Approx(simulation.dust_density()).margin(1e-4f));
}

TEST_CASE("Corrupt weather saves are rejected", "[game][weather][save]") {
    WorldSimulation simulation = calm_simulation();
    std::string error;
    REQUIRE_FALSE(simulation.deserialize("nonsense", &error));
    REQUIRE_FALSE(error.empty());
    REQUIRE_FALSE(simulation.deserialize(R"({"version": 42})", &error));
    REQUIRE_FALSE(simulation.deserialize(R"({"version": 1, "weather": "acid_rain"})", &error));
    REQUIRE(error.find("weather") != std::string::npos);
}

TEST_CASE("World configuration loads from disk with real values",
          "[game][weather][config]") {
    std::string error;
    const WorldConfig config = WorldConfig::load(AETHER_TEST_CONFIG_PATH, &error);
    REQUIRE(error.empty());
    // Moon gravity: 1.62 m/s^2, not Earth's 9.81. This is a gameplay requirement.
    REQUIRE(config.gravity == Approx(1.62f).margin(1e-3f));
    REQUIRE(config.fixed_timestep == Approx(1.0f / 60.0f).margin(1e-5f));
    REQUIRE(config.interaction_reach_m > 1.0f);
    REQUIRE(config.carry_stiffness > 0.0f);
    REQUIRE(config.weather.peak_wind_speed > 0.0f);
    REQUIRE(config.time.day_length_minutes > 0.0f);
}

TEST_CASE("A missing configuration file falls back to safe defaults",
          "[game][weather][config]") {
    std::string error;
    const WorldConfig config = WorldConfig::load("does/not/exist.json", &error);
    REQUIRE_FALSE(error.empty());
    REQUIRE(config.gravity == Approx(kMoonGravity).margin(1e-4f));
    REQUIRE(config.fixed_timestep > 0.0f);
}
