// AETHER Engine -- configuration tests.
#include <Aether/Core/Config.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

using Catch::Approx;

TEST_CASE("Config reads nested values with typed accessors", "[core][config]") {
    constexpr auto kJson = R"({
        "simulation": { "gravity": -1.62, "fixed_dt": 0.0166667, "max_bodies": 4096 },
        "rendering": { "fog": true, "title": "AETHER: OUTPOST" },
        "player": { "spawn": { "x": 1.5, "y": 2.5, "z": -3.0 } }
    })";

    aether::ConfigLoadResult result;
    const aether::Config config = aether::Config::parse(kJson, &result);
    REQUIRE(result.ok);
    REQUIRE(result.error.empty());

    REQUIRE(config.get_f32("simulation.gravity", 0.0f) == Approx(-1.62f));
    REQUIRE(config.get_f64("simulation.fixed_dt", 0.0) == Approx(0.0166667));
    REQUIRE(config.get_i32("simulation.max_bodies", 0) == 4096);
    REQUIRE(config.get_bool("rendering.fog", false));
    REQUIRE(config.get_string("rendering.title", "") == "AETHER: OUTPOST");
    REQUIRE(config.get_vec3_if_present("player.spawn", aether::Vec3(0.0f)) ==
            aether::Vec3(1.5f, 2.5f, -3.0f));
}

TEST_CASE("Config falls back to defaults for missing keys", "[core][config]") {
    const aether::Config config = aether::Config::parse(R"({"a": 1})");
    REQUIRE(config.get_f32("missing.key", 7.5f) == Approx(7.5f));
    REQUIRE(config.get_bool("missing.flag", true));
    REQUIRE(config.get_string("missing.text", "fallback") == "fallback");
    REQUIRE_FALSE(config.has("missing.key"));
}

TEST_CASE("Config rejects malformed JSON without throwing", "[core][config]") {
    aether::ConfigLoadResult result;
    const aether::Config config = aether::Config::parse("{ this is not json", &result);
    REQUIRE_FALSE(result.ok);
    REQUIRE_FALSE(result.error.empty());
    REQUIRE(config.leaf_count() == 0);
}

TEST_CASE("Config rejects a non-object root document", "[core][config]") {
    aether::ConfigLoadResult result;
    aether::Config::parse("[1, 2, 3]", &result);
    REQUIRE_FALSE(result.ok);
    REQUIRE(result.error.find("object") != std::string::npos);
}

TEST_CASE("Config type mismatches fall back to defaults", "[core][config]") {
    const aether::Config config = aether::Config::parse(R"({"a": "text", "b": true})");
    REQUIRE(config.get_f32("a", 3.0f) == Approx(3.0f));
    REQUIRE(config.get_bool("b", false));
    // A string can be read as a string; a number for a bool cannot.
    REQUIRE(config.get_string("a", "") == "text");
}

TEST_CASE("Config round-trips through JSON after mutation", "[core][config]") {
    aether::Config config = aether::Config::parse(R"({"simulation": {"gravity": -9.81}})");
    config.set_f64("simulation.gravity", -1.62);
    config.set_bool("simulation.enabled", true);
    config.set_string("simulation.name", "outpost");

    const std::string json = config.to_json();
    const aether::Config reloaded = aether::Config::parse(json);
    REQUIRE(reloaded.get_f32("simulation.gravity", 0.0f) == Approx(-1.62f));
    REQUIRE(reloaded.get_bool("simulation.enabled", false));
    REQUIRE(reloaded.get_string("simulation.name", "") == "outpost");
}

TEST_CASE("Config merge lets the override document win", "[core][config]") {
    aether::Config base = aether::Config::parse(R"({"a": 1, "b": 2})");
    const aether::Config override_config = aether::Config::parse(R"({"b": 20, "c": 30})");
    base.merge(override_config);
    REQUIRE(base.get_i32("a", 0) == 1);
    REQUIRE(base.get_i32("b", 0) == 20);
    REQUIRE(base.get_i32("c", 0) == 30);
}

TEST_CASE("Config keys enumerates children of a path", "[core][config]") {
    const aether::Config config =
        aether::Config::parse(R"({"simulation": {"gravity": 1, "wind": 2}, "other": 3})");
    const auto children = config.keys("simulation");
    REQUIRE(children.size() == 2);
}

TEST_CASE("Config loads from a file and reports open failures", "[core][config]") {
    const auto path = std::filesystem::temp_directory_path() / "aether_config_test.json";
    {
        std::ofstream out(path);
        out << R"({"engine": {"name": "AETHER"}})";
    }
    aether::ConfigLoadResult result;
    const aether::Config config = aether::Config::load_from_file(path, &result);
    REQUIRE(result.ok);
    REQUIRE(config.get_string("engine.name", "") == "AETHER");
    std::filesystem::remove(path);

    const aether::Config missing =
        aether::Config::load_from_file(path, &result);
    REQUIRE_FALSE(result.ok);
    REQUIRE(result.error.find("cannot open") != std::string::npos);
    REQUIRE(missing.leaf_count() == 0);
}

TEST_CASE("Config parses arrays as indexed keys", "[core][config]") {
    const aether::Config config = aether::Config::parse(R"({"speeds": [1.5, 2.5, 3.5]})");
    REQUIRE(config.get_f32("speeds.0", 0.0f) == Approx(1.5f));
    REQUIRE(config.get_f32("speeds.2", 0.0f) == Approx(3.5f));
    REQUIRE(config.get_i32("speeds.__array_count", 0) == 3);
}
