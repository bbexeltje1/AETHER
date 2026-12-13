// AETHER: OUTPOST -- electrical network tests.
//
// These assert the actual rule model documented in ElectricalNetwork.h. When a
// rule changes on purpose, the test changes with it; when a rule breaks by
// accident, the test catches it.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Game/Electrical/ElectricalNetwork.h>

using namespace aether;
using namespace aether::game;
using Catch::Approx;

namespace {

struct Fixture {
    ElectricalNetwork network;
    ElectricalNodeId generator = kInvalidNode;
    ElectricalNodeId solar = kInvalidNode;
    ElectricalNodeId battery = kInvalidNode;
    ElectricalNodeId bus = kInvalidNode;
    ElectricalNodeId light = kInvalidNode;
    ElectricalNodeId door = kInvalidNode;

    Fixture() {
        generator = network.add_node(NodeKind::Generator, "generator");
        solar = network.add_node(NodeKind::SolarPanel, "solar");
        battery = network.add_node(NodeKind::Battery, "battery");
        bus = network.add_node(NodeKind::Bus, "bus");
        light = network.add_node(NodeKind::Consumer, "light");
        door = network.add_node(NodeKind::Consumer, "door");

        network.node(generator)->rated_output_watts = 1000.0f;
        network.node(generator)->fuel_remaining_units = 100.0f;
        network.node(generator)->fuel_burn_per_second = 0.1f;
        network.node(solar)->rated_output_watts = 300.0f;
        network.node(battery)->capacity_joules = 10000.0f;
        network.node(battery)->charge_joules = 5000.0f;
        network.node(battery)->max_charge_watts = 500.0f;
        network.node(battery)->max_discharge_watts = 500.0f;
        network.node(battery)->charge_efficiency = 1.0f;  // exact arithmetic
        network.node(light)->rated_demand_watts = 100.0f;
        network.node(door)->rated_demand_watts = 150.0f;
        network.node(door)->demand_active = false;

        network.connect(generator, bus, "gen_feed", 2400.0f, 5.0f);
        network.connect(solar, bus, "solar_feed", 1200.0f, 10.0f);
        network.connect(battery, bus, "battery_feed", 2400.0f, 2.0f);
        network.connect(bus, light, "light_drop", 300.0f, 4.0f);
        network.connect(bus, door, "door_drop", 400.0f, 4.0f);
    }
};

}  // namespace

TEST_CASE("An empty electrical network is valid", "[game][electrical]") {
    ElectricalNetwork network;
    network.solve();
    REQUIRE(network.stats().node_count == 0);
    REQUIRE(network.stats().bus_count == 0);
    REQUIRE_FALSE(network.is_powered(1));
}

TEST_CASE("Nodes get unique stable ids", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId first = network.add_node(NodeKind::Bus, "a");
    const ElectricalNodeId second = network.add_node(NodeKind::Bus, "b");
    REQUIRE(first != kInvalidNode);
    REQUIRE(second != kInvalidNode);
    REQUIRE(first != second);
    REQUIRE(network.has_node(first));
    REQUIRE(network.has_node(second));
    REQUIRE_FALSE(network.has_node(first + second + 1000));
}

TEST_CASE("Duplicate requested ids are rejected", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId id = network.add_node(NodeKind::Bus, "a", 42);
    REQUIRE(id == 42);
    REQUIRE(network.add_node(NodeKind::Bus, "duplicate", 42) == kInvalidNode);
    REQUIRE(network.has_node(42));
}

TEST_CASE("Kind defaults keep authoring terse", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId battery = network.add_node(NodeKind::Battery, "cell");
    const ElectricalNodeId generator = network.add_node(NodeKind::Generator, "gen");
    const ElectricalNodeId consumer = network.add_node(NodeKind::Consumer, "lamp");

    REQUIRE(network.node(battery)->capacity_joules > 0.0f);
    REQUIRE(network.node(battery)->charge_joules > 0.0f);
    REQUIRE(network.node(generator)->rated_output_watts > 0.0f);
    REQUIRE(network.node(generator)->fuel_remaining_units > 0.0f);
    REQUIRE(network.node(consumer)->rated_demand_watts > 0.0f);
}

TEST_CASE("A connected consumer on a powered bus is powered", "[game][electrical]") {
    Fixture fixture;
    fixture.network.solve();
    REQUIRE(fixture.network.is_powered(fixture.light));
    REQUIRE(fixture.network.is_powered(fixture.bus));
    REQUIRE(fixture.network.stats().powered_bus_count == 1);
}

TEST_CASE("An isolated consumer is never powered", "[game][electrical]") {
    Fixture fixture;
    const ElectricalNodeId orphan = fixture.network.add_node(NodeKind::Consumer, "orphan");
    fixture.network.node(orphan)->rated_demand_watts = 10.0f;
    fixture.network.solve();
    REQUIRE(fixture.network.is_powered(fixture.light));
    REQUIRE_FALSE(fixture.network.is_powered(orphan));
    REQUIRE(fixture.network.stats().bus_count == 2);
}

TEST_CASE("Unplugging a cable drops power downstream and replugging restores it",
          "[game][electrical]") {
    Fixture fixture;
    fixture.network.solve();
    REQUIRE(fixture.network.is_powered(fixture.light));

    REQUIRE(fixture.network.set_cable_connected(fixture.bus, fixture.light, false));
    fixture.network.solve();
    REQUIRE_FALSE(fixture.network.is_powered(fixture.light));

    // Idempotent: unplugging twice reports no change.
    REQUIRE_FALSE(fixture.network.set_cable_connected(fixture.bus, fixture.light, false));

    REQUIRE(fixture.network.set_cable_connected(fixture.bus, fixture.light, true));
    fixture.network.solve();
    REQUIRE(fixture.network.is_powered(fixture.light));
}

TEST_CASE("An unplugged cable still exists and can be replugged", "[game][electrical]") {
    Fixture fixture;
    const usize cables = fixture.network.connections().size();
    fixture.network.set_cable_connected(fixture.bus, fixture.light, false);
    REQUIRE(fixture.network.connections().size() == cables);
    REQUIRE_FALSE(fixture.network.is_connected(fixture.bus, fixture.light));
    fixture.network.set_cable_connected(fixture.bus, fixture.light, true);
    REQUIRE(fixture.network.is_connected(fixture.bus, fixture.light));
}

TEST_CASE("Disconnecting a cable removes it from the graph permanently", "[game][electrical]") {
    Fixture fixture;
    const usize before = fixture.network.connections().size();
    REQUIRE(fixture.network.disconnect(fixture.bus, fixture.light));
    REQUIRE(fixture.network.connections().size() == before - 1);
    REQUIRE_FALSE(fixture.network.disconnect(fixture.bus, fixture.light));
    fixture.network.solve();
    REQUIRE_FALSE(fixture.network.is_powered(fixture.light));
}

TEST_CASE("Duplicate connections are rejected but reversed ones are duplicates too",
          "[game][electrical]") {
    Fixture fixture;
    const usize before = fixture.network.connections().size();
    REQUIRE_FALSE(fixture.network.connect(fixture.bus, fixture.light));
    REQUIRE_FALSE(fixture.network.connect(fixture.light, fixture.bus));
    REQUIRE(fixture.network.connections().size() == before);
}

TEST_CASE("Connecting unknown nodes fails", "[game][electrical]") {
    Fixture fixture;
    REQUIRE_FALSE(fixture.network.connect(fixture.bus, 9999));
    REQUIRE_FALSE(fixture.network.connect(9999, fixture.bus));
    REQUIRE_FALSE(fixture.network.connect(fixture.bus, fixture.bus));
}

TEST_CASE("An open switch isolates its branch", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId source = network.add_node(NodeKind::Generator, "gen");
    const ElectricalNodeId switch_node = network.add_node(NodeKind::Switch, "iso");
    const ElectricalNodeId lamp = network.add_node(NodeKind::Consumer, "lamp");
    network.node(source)->rated_output_watts = 500.0f;
    network.node(lamp)->rated_demand_watts = 50.0f;
    network.connect(source, switch_node);
    network.connect(switch_node, lamp);

    network.solve();
    REQUIRE(network.is_powered(lamp));

    network.node(switch_node)->closed = false;
    network.solve();
    REQUIRE_FALSE(network.is_powered(lamp));

    network.node(switch_node)->closed = true;
    network.solve();
    REQUIRE(network.is_powered(lamp));
}

TEST_CASE("Demand above supply browns out the whole bus", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId source = network.add_node(NodeKind::Generator, "gen");
    const ElectricalNodeId bus = network.add_node(NodeKind::Bus, "bus");
    const ElectricalNodeId small = network.add_node(NodeKind::Consumer, "light");
    const ElectricalNodeId big = network.add_node(NodeKind::Consumer, "smelter");
    network.node(source)->rated_output_watts = 600.0f;
    network.node(small)->rated_demand_watts = 40.0f;
    network.node(big)->rated_demand_watts = 900.0f;
    network.connect(source, bus);
    network.connect(bus, small);
    network.connect(bus, big);

    network.solve();
    REQUIRE_FALSE(network.is_powered(small));
    REQUIRE_FALSE(network.is_powered(big));
    REQUIRE(network.node(small)->supplied_watts == 0.0f);

    // Disabling the heavy load brings the bus back.
    network.node(big)->demand_active = false;
    network.solve();
    REQUIRE(network.is_powered(small));
    REQUIRE(network.node(small)->supplied_watts == Approx(40.0f));
}

TEST_CASE("Two buses are electrically independent", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId source_a = network.add_node(NodeKind::Generator, "gen_a");
    const ElectricalNodeId source_b = network.add_node(NodeKind::Generator, "gen_b");
    const ElectricalNodeId bus_a = network.add_node(NodeKind::Bus, "bus_a");
    const ElectricalNodeId bus_b = network.add_node(NodeKind::Bus, "bus_b");
    const ElectricalNodeId lamp_a = network.add_node(NodeKind::Consumer, "lamp_a");
    const ElectricalNodeId lamp_b = network.add_node(NodeKind::Consumer, "lamp_b");
    network.node(source_a)->rated_output_watts = 500.0f;
    network.node(source_b)->rated_output_watts = 500.0f;
    network.node(lamp_a)->rated_demand_watts = 10.0f;
    network.node(lamp_b)->rated_demand_watts = 10.0f;
    network.connect(source_a, bus_a);
    network.connect(bus_a, lamp_a);
    network.connect(source_b, bus_b);
    network.connect(bus_b, lamp_b);

    network.solve();
    REQUIRE(network.is_powered(lamp_a));
    REQUIRE(network.is_powered(lamp_b));

    // Killing one source must not affect the other.
    network.set_cable_connected(source_a, bus_a, false);
    network.solve();
    REQUIRE_FALSE(network.is_powered(lamp_a));
    REQUIRE(network.is_powered(lamp_b));
    // Unplugging splits the dead generator onto its own unpowered bus, so there
    // are now three components -- and the orphaned bus is not counted as live.
    REQUIRE(network.stats().bus_count == 3);
    REQUIRE(network.stats().powered_bus_count == 1);
}

TEST_CASE("Generators burn fuel only while loaded", "[game][electrical]") {
    Fixture fixture;
    // Load above the solar contribution, so the generator is actually loaded.
    fixture.network.node(fixture.door)->demand_active = true;  // +150 W
    fixture.network.node(fixture.light)->rated_demand_watts = 400.0f;
    fixture.network.solve();

    const f32 fuel_before = fixture.network.node(fixture.generator)->fuel_remaining_units;
    fixture.network.update(10.0f);
    const f32 fuel_after = fixture.network.node(fixture.generator)->fuel_remaining_units;
    REQUIRE(fuel_after < fuel_before);

    // Disconnect all consumers: an idle generator burns no fuel.
    fixture.network.disconnect(fixture.bus, fixture.light);
    fixture.network.disconnect(fixture.bus, fixture.door);
    fixture.network.node(fixture.door)->demand_active = false;
    fixture.network.solve();
    const f32 idle_before = fixture.network.node(fixture.generator)->fuel_remaining_units;
    fixture.network.update(10.0f);
    const f32 idle_after = fixture.network.node(fixture.generator)->fuel_remaining_units;
    REQUIRE(idle_after == Approx(idle_before).margin(1e-5));
}

TEST_CASE("A generator with no fuel delivers nothing", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId source = network.add_node(NodeKind::Generator, "gen");
    const ElectricalNodeId lamp = network.add_node(NodeKind::Consumer, "lamp");
    network.node(source)->rated_output_watts = 500.0f;
    network.node(source)->fuel_remaining_units = 0.0f;
    network.node(lamp)->rated_demand_watts = 10.0f;
    network.connect(source, lamp);
    network.solve();
    REQUIRE_FALSE(network.is_powered(lamp));
}

TEST_CASE("A generator that runs dry stops delivering power", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId source = network.add_node(NodeKind::Generator, "gen");
    const ElectricalNodeId lamp = network.add_node(NodeKind::Consumer, "lamp");
    network.node(source)->rated_output_watts = 500.0f;
    // Fuel burn scales with load (100 W of 500 W rated = 20 % load), so a
    // 1.0 unit/s rated burn actually consumes 0.2 units/s.
    network.node(source)->fuel_remaining_units = 0.05f;
    network.node(source)->fuel_burn_per_second = 1.0f;
    network.node(lamp)->rated_demand_watts = 100.0f;
    network.connect(source, lamp);
    network.solve();
    REQUIRE(network.is_powered(lamp));

    for (int i = 0; i < 60; ++i) network.update(1.0f / 60.0f);
    REQUIRE_FALSE(network.node(source)->running);
    REQUIRE(network.node(source)->fuel_remaining_units == Approx(0.0f).margin(1e-4));
    network.solve();
    REQUIRE_FALSE(network.is_powered(lamp));
}

TEST_CASE("Solar output scales with environmental efficiency", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId solar = network.add_node(NodeKind::SolarPanel, "solar");
    const ElectricalNodeId lamp = network.add_node(NodeKind::Consumer, "lamp");
    network.node(solar)->rated_output_watts = 600.0f;
    network.node(lamp)->rated_demand_watts = 500.0f;
    network.connect(solar, lamp);

    network.set_solar_efficiency(1.0f);
    network.solve();
    REQUIRE(network.is_powered(lamp));

    // A dust storm halves the panel output: 300 W cannot run a 500 W load.
    network.set_solar_efficiency(0.5f);
    network.solve();
    REQUIRE_FALSE(network.is_powered(lamp));

    network.set_solar_efficiency(0.9f);
    network.solve();
    REQUIRE(network.is_powered(lamp));
}

TEST_CASE("Solar efficiency is clamped to a physical range", "[game][electrical]") {
    ElectricalNetwork network;
    network.set_solar_efficiency(4.0f);
    REQUIRE(network.solar_efficiency() == 1.0f);
    network.set_solar_efficiency(-2.0f);
    REQUIRE(network.solar_efficiency() == 0.0f);
}

TEST_CASE("A surplus charges batteries with losses", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId solar = network.add_node(NodeKind::SolarPanel, "solar");
    const ElectricalNodeId battery = network.add_node(NodeKind::Battery, "battery");
    const ElectricalNodeId lamp = network.add_node(NodeKind::Consumer, "lamp");
    network.node(solar)->rated_output_watts = 1000.0f;
    network.node(battery)->capacity_joules = 100000.0f;
    network.node(battery)->charge_joules = 0.0f;
    network.node(battery)->max_charge_watts = 400.0f;
    network.node(battery)->max_discharge_watts = 0.0f;  // isolate the charge path
    network.node(battery)->charge_efficiency = 0.9f;
    network.node(lamp)->rated_demand_watts = 200.0f;
    network.connect(solar, battery);
    network.connect(battery, lamp);

    const f32 before = network.node(battery)->charge_joules;
    // Small fixed steps, the way the game runs it: a single 10 s step would let
    // the pack drain before the surplus rule ever applies.
    for (int i = 0; i < 600; ++i) network.update(1.0f / 60.0f);
    const f32 after = network.node(battery)->charge_joules;
    // 400 W charge cap for 10 s at 90 % efficiency = 3600 J.
    REQUIRE(after - before == Approx(3600.0f).margin(20.0f));
}

TEST_CASE("Batteries discharge to cover demand", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId battery = network.add_node(NodeKind::Battery, "battery");
    const ElectricalNodeId lamp = network.add_node(NodeKind::Consumer, "lamp");
    network.node(battery)->capacity_joules = 100000.0f;
    network.node(battery)->charge_joules = 5000.0f;
    network.node(battery)->max_discharge_watts = 300.0f;
    // No charge path: make the pack unable to accept a charge this tick.
    network.node(battery)->max_charge_watts = 0.0f;
    network.node(lamp)->rated_demand_watts = 200.0f;
    network.connect(battery, lamp);

    network.solve();
    REQUIRE(network.is_powered(lamp));

    network.update(10.0f);
    // 200 W for 10 s = 2000 J drawn from the pack.
    REQUIRE(network.node(battery)->charge_joules == Approx(3000.0f).margin(5.0f));
}

TEST_CASE("An empty battery cannot power a load", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId battery = network.add_node(NodeKind::Battery, "battery");
    const ElectricalNodeId lamp = network.add_node(NodeKind::Consumer, "lamp");
    network.node(battery)->charge_joules = 0.0f;
    network.node(lamp)->rated_demand_watts = 50.0f;
    network.connect(battery, lamp);
    network.solve();
    REQUIRE_FALSE(network.is_powered(lamp));
}

TEST_CASE("Battery charge never exceeds capacity or goes negative", "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId solar = network.add_node(NodeKind::SolarPanel, "solar");
    const ElectricalNodeId battery = network.add_node(NodeKind::Battery, "battery");
    network.node(solar)->rated_output_watts = 5000.0f;
    network.node(battery)->capacity_joules = 1000.0f;
    network.node(battery)->charge_joules = 950.0f;
    network.node(battery)->max_charge_watts = 2000.0f;
    network.node(battery)->charge_efficiency = 1.0f;
    network.connect(solar, battery);

    for (int i = 0; i < 200; ++i) network.update(0.1f);
    REQUIRE(network.node(battery)->charge_joules <= 1000.0f + 1e-3f);
    REQUIRE(network.node(battery)->charge_joules == Approx(1000.0f).margin(1e-3));

    // Drain it completely with a load and no generation.
    const ElectricalNodeId lamp = network.add_node(NodeKind::Consumer, "lamp");
    network.node(lamp)->rated_demand_watts = 2000.0f;
    network.node(lamp)->demand_active = true;
    network.connect(battery, lamp);
    // Remove the solar feed entirely: a severed cable, not a disabled panel.
    REQUIRE(network.disconnect(solar, battery));
    for (int i = 0; i < 500; ++i) network.update(0.1f);
    REQUIRE(network.node(battery)->charge_joules >= 0.0f);
    REQUIRE(network.node(battery)->charge_joules == Approx(0.0f).margin(1e-3));
}

TEST_CASE("Battery round trip conserves energy within its efficiency",
          "[game][electrical]") {
    ElectricalNetwork network;
    const ElectricalNodeId solar = network.add_node(NodeKind::SolarPanel, "solar");
    const ElectricalNodeId battery = network.add_node(NodeKind::Battery, "battery");
    network.node(solar)->rated_output_watts = 1000.0f;
    network.node(battery)->capacity_joules = 100000.0f;
    network.node(battery)->charge_joules = 0.0f;
    network.node(battery)->max_charge_watts = 1000.0f;
    network.node(battery)->charge_efficiency = 0.8f;
    network.connect(solar, battery);

    network.update(60.0f);
    const f32 stored = network.node(battery)->charge_joules;
    // Input energy ceiling for 60 s: 1000 W * 60 s = 60000 J of "supply".
    REQUIRE(stored > 0.0f);
    REQUIRE(stored <= 60000.0f * 0.8f + 1.0f);
}

TEST_CASE("Power state listener fires on transitions only", "[game][electrical]") {
    Fixture fixture;
    u32 powered_events = 0;
    u32 unpowered_events = 0;
    fixture.network.set_power_state_listener(
        [&](ElectricalNodeId, bool powered) {
            if (powered) {
                ++powered_events;
            } else {
                ++unpowered_events;
            }
        });

    fixture.network.solve();
    const u32 after_first_solve = powered_events;
    REQUIRE(after_first_solve > 0);

    // Repeated solves in a steady state must not re-fire.
    for (int i = 0; i < 10; ++i) fixture.network.solve();
    REQUIRE(powered_events == after_first_solve);
    REQUIRE(unpowered_events == 0);

    fixture.network.set_cable_connected(fixture.bus, fixture.light, false);
    fixture.network.solve();
    REQUIRE(unpowered_events > 0);
}

TEST_CASE("Removing a node removes its cables", "[game][electrical]") {
    Fixture fixture;
    REQUIRE(fixture.network.remove_node(fixture.light));
    for (const auto& connection : fixture.network.connections()) {
        REQUIRE(connection.a != fixture.light);
        REQUIRE(connection.b != fixture.light);
    }
    REQUIRE_FALSE(fixture.network.remove_node(fixture.light));
}

TEST_CASE("Bus states report demand, supply and storage", "[game][electrical]") {
    Fixture fixture;
    fixture.network.node(fixture.door)->demand_active = true;
    fixture.network.solve();
    const auto states = fixture.network.bus_states();
    REQUIRE(states.size() == 1);
    REQUIRE(states[0].powered);
    REQUIRE(states[0].demand_watts == Approx(250.0f));  // 100 light + 150 door
    REQUIRE(states[0].supply_watts > states[0].demand_watts);
    REQUIRE(states[0].stored_joules == Approx(5000.0f));
    REQUIRE(states[0].capacity_joules == Approx(10000.0f));
    REQUIRE(states[0].node_count == 6);
}

TEST_CASE("Electrical state survives a save and load round trip", "[game][electrical][save]") {
    Fixture fixture;
    fixture.network.set_cable_connected(fixture.bus, fixture.door, false);
    fixture.network.node(fixture.door)->demand_active = true;
    fixture.network.update(5.0f);
    fixture.network.solve();

    const std::string saved = fixture.network.serialize();

    ElectricalNetwork loaded;
    std::string error;
    REQUIRE(loaded.deserialize(saved, &error));
    REQUIRE(error.empty());
    REQUIRE(loaded.nodes().size() == fixture.network.nodes().size());
    REQUIRE(loaded.connections().size() == fixture.network.connections().size());
    REQUIRE(loaded.is_powered(fixture.light));
    REQUIRE_FALSE(loaded.is_connected(fixture.bus, fixture.door));
    REQUIRE(loaded.node(fixture.battery)->charge_joules ==
            Approx(fixture.network.node(fixture.battery)->charge_joules).margin(1e-2f));
    REQUIRE(loaded.node(fixture.door)->demand_active);

    // Re-serializing must produce an equivalent document, not drift.
    ElectricalNetwork again;
    REQUIRE(again.deserialize(loaded.serialize(), &error));
    REQUIRE(again.stats().node_count == loaded.stats().node_count);
}

TEST_CASE("Corrupt electrical saves are rejected with a reason", "[game][electrical][save]") {
    ElectricalNetwork network;
    std::string error;

    REQUIRE_FALSE(network.deserialize("{ not json", &error));
    REQUIRE_FALSE(error.empty());

    REQUIRE_FALSE(network.deserialize("[]", &error));

    REQUIRE_FALSE(network.deserialize(R"({"version": 99, "nodes": [], "connections": []})",
                                      &error));
    REQUIRE(error.find("version") != std::string::npos);

    // A connection referencing a node that does not exist must not load.
    REQUIRE_FALSE(network.deserialize(
        R"({"version": 1, "next_id": 10,
            "nodes": [{"id": 1, "kind": "bus"}],
            "connections": [{"a": 1, "b": 77}]})",
        &error));
    REQUIRE(error.find("unknown node") != std::string::npos);

    // Unknown kinds are rejected rather than silently becoming buses.
    REQUIRE_FALSE(network.deserialize(
        R"({"version": 1, "nodes": [{"id": 1, "kind": "warp_core"}], "connections": []})",
        &error));
    REQUIRE(error.find("kind") != std::string::npos);
}

TEST_CASE("A failed load leaves the existing network untouched", "[game][electrical][save]") {
    Fixture fixture;
    const usize nodes_before = fixture.network.nodes().size();
    std::string error;
    REQUIRE_FALSE(fixture.network.deserialize(R"({"version": 1, "nodes": "nope"})", &error));
    REQUIRE(fixture.network.nodes().size() == nodes_before);
}

TEST_CASE("The network is deterministic across identical runs", "[game][electrical]") {
    const auto run = []() {
        Fixture fixture;
        fixture.network.node(fixture.door)->demand_active = true;
        fixture.network.set_solar_efficiency(0.37f);
        for (int i = 0; i < 600; ++i) {
            // Weather flickers the panel output, as it does in the game.
            if (i % 60 == 0) {
                fixture.network.set_solar_efficiency(0.2f + 0.01f * static_cast<f32>(i % 7));
            }
            fixture.network.update(1.0f / 60.0f);
        }
        return fixture.network.node(fixture.battery)->charge_joules;
    };
    REQUIRE(run() == Approx(run()).margin(1e-4f));
}

TEST_CASE("Total system energy is reported for burn accounting",
          "[game][electrical]") {
    Fixture fixture;
    const f32 energy = fixture.network.total_energy_joules();
    // 100 fuel units * 3.6 MJ + 5000 J battery.
    REQUIRE(energy == Approx(100.0f * 3.6e6f + 5000.0f).margin(1.0f));
}
