// AETHER: OUTPOST entry point.
//
// Milestone 2 state: the engine boots, loads configuration, generates terrain
// and the outpost's electrical network, then runs a real fixed-step simulation.
// Rendering is not implemented yet -- this is honest about that: the game runs a
// headless simulation and reports what the simulation did. `--simulate SECONDS`
// runs a deterministic session and prints a report; `--selftest` runs assertions
// and exits non-zero on failure (used by CI on machines without a GPU).

#include <Aether/Core/Log.h>
#include <Aether/Core/Platform.h>
#include <Aether/Core/Time.h>

#include <Aether/Game/Electrical/ElectricalNetwork.h>
#include <Aether/Game/Environment/WorldSimulation.h>
#include <Aether/Game/Terrain/Terrain.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

using namespace aether;
using namespace aether::game;

struct Options {
    f32 simulate_seconds = 30.0f;
    bool self_test = false;
    bool verbose = false;
    std::string config_path = "Config/Aether.World.json";
};

Options parse_arguments(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const char* argument = argv[i];
        if (std::strcmp(argument, "--simulate") == 0 && i + 1 < argc) {
            options.simulate_seconds = static_cast<f32>(std::atof(argv[++i]));
        } else if (std::strcmp(argument, "--selftest") == 0) {
            options.self_test = true;
        } else if (std::strcmp(argument, "--verbose") == 0) {
            options.verbose = true;
        } else if (std::strcmp(argument, "--config") == 0 && i + 1 < argc) {
            options.config_path = argv[++i];
        } else if (std::strcmp(argument, "--help") == 0) {
            std::printf(
                "AETHER: OUTPOST\n"
                "  --config PATH      world configuration (default Config/Aether.World.json)\n"
                "  --simulate SECONDS headless simulation duration (default 30)\n"
                "  --selftest         run internal checks and exit (CI)\n"
                "  --verbose          log every weather and power transition\n");
            std::exit(0);
        }
    }
    return options;
}

/// Builds the outpost's electrical network: this is the gameplay spine.
/// A generator and a solar array feed a main bus; batteries buffer; the research
/// building, doors and the elevator hang off switched branches so the player can
/// isolate sections, exactly as the gameplay loop requires.
struct OutpostPower {
    ElectricalNodeId generator = kInvalidNode;
    ElectricalNodeId solar = kInvalidNode;
    ElectricalNodeId battery = kInvalidNode;
    ElectricalNodeId main_bus = kInvalidNode;
    ElectricalNodeId building_bus = kInvalidNode;
    ElectricalNodeId pad_bus = kInvalidNode;
    ElectricalNodeId lights = kInvalidNode;
    ElectricalNodeId door = kInvalidNode;
    ElectricalNodeId elevator = kInvalidNode;
    ElectricalNodeId isolator = kInvalidNode;
};

OutpostPower build_outpost_network(ElectricalNetwork& network) {
    OutpostPower ids;
    ids.generator = network.add_node(NodeKind::Generator, "generator");
    ids.solar = network.add_node(NodeKind::SolarPanel, "solar_array");
    ids.battery = network.add_node(NodeKind::Battery, "battery_bank");
    ids.main_bus = network.add_node(NodeKind::Bus, "main_bus");
    ids.building_bus = network.add_node(NodeKind::Bus, "building_bus");
    ids.pad_bus = network.add_node(NodeKind::Bus, "landing_pad_bus");
    ids.lights = network.add_node(NodeKind::Consumer, "research_lights");
    ids.door = network.add_node(NodeKind::Consumer, "blast_door");
    ids.elevator = network.add_node(NodeKind::Consumer, "cargo_elevator");
    ids.isolator = network.add_node(NodeKind::Switch, "building_isolator");

    if (ElectricalNode* generator = network.node(ids.generator)) {
        generator->rated_output_watts = 1200.0f;
        generator->fuel_remaining_units = 120.0f;
    }
    if (ElectricalNode* solar = network.node(ids.solar)) {
        solar->rated_output_watts = 500.0f;
    }
    if (ElectricalNode* battery = network.node(ids.battery)) {
        battery->capacity_joules = 200000.0f;
        battery->charge_joules = 20000.0f;
    }
    if (ElectricalNode* lights = network.node(ids.lights)) {
        lights->rated_demand_watts = 40.0f;
    }
    if (ElectricalNode* door = network.node(ids.door)) {
        door->rated_demand_watts = 180.0f;
        // The door only pulls power while it is actuating.
        door->demand_active = false;
    }
    if (ElectricalNode* elevator = network.node(ids.elevator)) {
        elevator->rated_demand_watts = 900.0f;
        elevator->demand_active = false;
    }

    network.connect(ids.generator, ids.main_bus, "generator_feed", 2400.0f, 12.0f);
    network.connect(ids.solar, ids.main_bus, "solar_feed", 1200.0f, 18.0f);
    network.connect(ids.battery, ids.main_bus, "battery_feed", 2400.0f, 6.0f);
    network.connect(ids.main_bus, ids.isolator, "to_building", 2400.0f, 25.0f);
    network.connect(ids.isolator, ids.building_bus, "building_drop", 2400.0f, 4.0f);
    network.connect(ids.building_bus, ids.lights, "lights_drop", 300.0f, 8.0f);
    network.connect(ids.building_bus, ids.door, "door_drop", 400.0f, 6.0f);
    network.connect(ids.building_bus, ids.elevator, "elevator_drop", 1200.0f, 10.0f);
    network.connect(ids.main_bus, ids.pad_bus, "pad_drop", 2400.0f, 30.0f);
    return ids;
}

/// The configuration is copied next to the executable by the build, but the game
/// can also be launched from the repository root (ctest, IDE, CI). Try the
/// executable-relative path first, then the source layout, and report which one
/// worked so a human can see why a run failed.
std::string locate_config(const std::string& preferred) {
    namespace fs = std::filesystem;
    const std::vector<std::string> candidates = {
        preferred,
        "Config/Aether.World.json",
        "Assets/Config/Aether.World.json",
        "../Assets/Config/Aether.World.json",
        "../../Assets/Config/Aether.World.json",
    };
    std::error_code code;
    for (const auto& candidate : candidates) {
        if (fs::is_regular_file(candidate, code)) return candidate;
    }
    return preferred;
}

int run_self_test() {
    int failures = 0;
    const auto check = [&failures](bool condition, const char* what) {
        if (!condition) {
            std::printf("FAIL  %s\n", what);
            ++failures;
        } else {
            std::printf("ok    %s\n", what);
        }
    };

    // 1. Configuration loads from disk.
    std::string error;
    const std::string config_path = locate_config("Config/Aether.World.json");
    const WorldConfig config = WorldConfig::load(config_path, &error);
    if (!error.empty()) {
        std::printf("      (tried %s)\n", config_path.c_str());
    }
    check(error.empty(), "configuration file loads");

    // 2. Terrain generates and is queryable.
    TerrainSettings terrain_settings;
    terrain_settings.chunk_count_x = 4;
    terrain_settings.chunk_count_z = 4;
    terrain_settings.chunk_resolution = 16;
    Terrain terrain(terrain_settings);
    terrain.generate_procedural();
    check(terrain.chunk_count() == 16, "terrain builds 16 chunks");
    const f32 ground = terrain.height_at_world(32.0f, 32.0f);
    check(std::isfinite(ground), "terrain height sample is finite");

    // 3. Deformation works and is mass-conserving.
    const f32 before = terrain.height_at_world(20.0f, 20.0f);
    const TerrainEditResult edit = terrain.dig(Vec3(20.0f, 0.0f, 20.0f), 2.0f, 0.5f);
    check(edit.applied && edit.volume_moved > 0.0f, "dig removes volume");
    check(terrain.height_at_world(20.0f, 20.0f) < before, "dig lowers the surface");

    // 4. The outpost network powers up, and the player can deliberately cause a
    //    brownout: the elevator needs 900 W, and with the generator unplugged the
    //    solar array plus batteries cannot cover lights + elevator.
    ElectricalNetwork network;
    const OutpostPower power = build_outpost_network(network);
    network.solve();
    check(network.is_powered(power.lights), "lights are powered at boot");

    network.node(power.elevator)->demand_active = true;  // someone calls the lift
    network.solve();
    const f32 supply_with_generator = network.stats().total_supply_watts;
    check(network.is_powered(power.elevator), "elevator runs while the generator is online");

    // Unplug the generator cable -- the exact interaction the player performs.
    check(network.set_cable_connected(power.generator, power.main_bus, false),
          "generator cable can be unplugged");
    network.solve();
    check(network.stats().total_supply_watts < supply_with_generator,
          "unplugging the generator reduces available supply");

    // Also unplug solar: batteries alone (600 W) cannot lift lights + elevator.
    network.set_cable_connected(power.solar, power.main_bus, false);
    network.solve();
    check(!network.is_powered(power.elevator), "batteries alone brown out the elevator");
    check(!network.is_powered(power.lights), "a brownout takes the whole bus down");

    network.set_cable_connected(power.generator, power.main_bus, true);
    network.set_cable_connected(power.solar, power.main_bus, true);
    network.solve();
    check(network.is_powered(power.elevator), "reconnecting restores the elevator");

    // 5. Weather simulation is deterministic and drags solar output down.
    WorldSimulation weather(config.weather);
    const f32 clear_efficiency = weather.solar_efficiency();
    weather.force_weather(WeatherState::SevereStorm);
    weather.update(30.0f);
    check(weather.solar_efficiency() < clear_efficiency + 1e-6f,
          "storms never increase solar efficiency");
    check(weather.wind_speed() > 6.0f, "storms raise wind speed");

    std::printf("%s (%d failure%s)\n", failures == 0 ? "SELFTEST PASSED" : "SELFTEST FAILED",
                failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    using namespace aether;
    using namespace aether::game;

    const Options options = parse_arguments(argc, argv);

    Logger::instance().set_level(options.verbose ? LogLevel::Debug : LogLevel::Info);
    AETHER_INFO("game") << "AETHER: OUTPOST starting";

    if (options.self_test) {
        return run_self_test();
    }

    std::string error;
    const std::string config_path = locate_config(options.config_path);
    const WorldConfig config = WorldConfig::load(config_path, &error);
    if (!error.empty()) {
        AETHER_WARN("game") << "configuration fallback: " << error;
    } else {
        AETHER_INFO("game") << "configuration loaded from " << config_path;
    }

    // -- terrain ------------------------------------------------------------
    TerrainSettings terrain_settings;
    terrain_settings.seed = 20241211;
    terrain_settings.chunk_count_x = 8;
    terrain_settings.chunk_count_z = 8;
    terrain_settings.chunk_resolution = 16;
    terrain_settings.cell_size = 1.0f;
    Terrain terrain(terrain_settings);
    terrain.generate_procedural();

    // Flatten the landing pad area, as the outpost builders would have done.
    const f32 pad_x = terrain_settings.world_size_x() * 0.5f;
    const f32 pad_z = terrain_settings.world_size_z() * 0.5f;
    const f32 pad_height = terrain.flatten_area(Vec3(pad_x, 0.0f, pad_z), 9.0f, 9.0f, 0.0f);
    terrain.smooth_area(Vec3(pad_x, 0.0f, pad_z), 14.0f, 0.6f);
    AETHER_INFO("game") << "landing pad flattened at height " << pad_height << " m";

    // -- electrical network -------------------------------------------------
    ElectricalNetwork network;
    const OutpostPower power = build_outpost_network(network);
    u32 power_events = 0;
    network.set_power_state_listener(
        [&power_events, options](ElectricalNodeId id, bool powered) {
            ++power_events;
            if (options.verbose) {
                AETHER_INFO("power") << "node " << id
                                     << (powered ? " powered" : " lost power");
            }
        });
    network.solve();

    // -- weather ------------------------------------------------------------
    WorldSimulation weather(config.weather);
    weather.set_time_hours(9.0f);

    // -- fixed timestep loop ------------------------------------------------
    const f32 fixed_dt = config.fixed_timestep > 0.0f ? config.fixed_timestep : 1.0f / 60.0f;
    const u64 total_steps =
        static_cast<u64>(std::max(0.0f, options.simulate_seconds) / fixed_dt);
    AETHER_INFO("game") << "simulating " << options.simulate_seconds << " s in " << total_steps
                        << " fixed steps of " << fixed_dt << " s";

    Clock clock;
    u32 storm_steps = 0;
    f32 min_battery = 1e30f;
    f32 max_battery = -1e30f;
    for (u64 step = 0; step < total_steps; ++step) {
        weather.update(fixed_dt);
        network.set_solar_efficiency(weather.solar_efficiency());
        network.update(fixed_dt);
        // The wind slowly erodes exposed terrain, which matters for the outpost's
        // foundation and for rover tracks disappearing over time.
        if (weather.storm_intensity() > 0.3f) {
            ++storm_steps;
            if (step % 30 == 0) {
                terrain.apply_wind_erosion(fixed_dt * 30.0f, weather.wind_vector(),
                                           weather.storm_intensity());
            }
        }
        if (const ElectricalNode* battery = network.node(power.battery)) {
            min_battery = std::min(min_battery, battery->charge_joules);
            max_battery = std::max(max_battery, battery->charge_joules);
        }
    }
    const f64 simulated_ms = clock.elapsed_seconds() * 1000.0;
    terrain.rebuild_dirty_chunks();

    // -- report -------------------------------------------------------------
    const ElectricalStats electrical = network.stats();
    std::printf("\n=== AETHER: OUTPOST -- simulation report ===\n");
    std::printf("simulated time     : %.1f s (%llu fixed steps)\n", options.simulate_seconds,
                static_cast<unsigned long long>(total_steps));
    std::printf("wall clock         : %.1f ms (%.3f ms/step)\n", simulated_ms,
                total_steps > 0 ? simulated_ms / static_cast<f64>(total_steps) : 0.0);
    std::printf("clock              : %s (daylight %.2f)\n", weather.time().clock_string().c_str(),
                weather.time().daylight_factor());
    std::printf("weather            : %s intensity %.2f, dust %.2f, wind %.1f m/s\n",
                to_string(weather.weather()), weather.storm_intensity(), weather.dust_density(),
                weather.wind_speed());
    std::printf("visibility         : %.0f m\n", weather.visibility_meters());
    std::printf("solar efficiency   : %.2f\n", weather.solar_efficiency());
    std::printf("electrical         : %u nodes, %u buses (%u powered), demand %.0f W\n",
                electrical.node_count, electrical.bus_count, electrical.powered_bus_count,
                electrical.total_demand_watts);
    std::printf("battery            : %.0f / %.0f J (range over run %.0f..%.0f)\n",
                electrical.total_stored_joules, electrical.total_capacity_joules, min_battery,
                max_battery);
    std::printf("power events       : %u\n", power_events);
    std::printf("storm steps        : %u\n", storm_steps);
    std::printf("terrain            : %zu chunks, %zu triangles rebuilt, pad h=%.2f\n",
                terrain.chunk_count(), terrain.last_rebuild_triangles(), pad_height);
    std::printf("ground at spawn    : %.2f m\n", terrain.height_at_world(pad_x, pad_z));
    std::printf("============================================\n");
    std::printf(
        "Note: rendering is not implemented yet, so this build runs the simulation\n"
        "headless. See ROADMAP.md phase 1.\n");
    return 0;
}
