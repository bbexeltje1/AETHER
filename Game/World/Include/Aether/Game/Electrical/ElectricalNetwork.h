#pragma once
// AETHER Engine -- graph-based electrical simulation (game domain).
//
// Deliberately simple, deliberately consistent. It is not an electrical
// engineering model: it is a *rule* model, so a player can reason about it:
//
//   * Devices are nodes. Connections are edges (cables, hard-wired links).
//   * A node is POWERED if it is connected to a live bus: a bus is live when at
//     least one source on it can deliver energy.
//   * Sources: a generator (produces power while it runs and has fuel) and a
//     battery (a store of joules that can both charge and discharge).
//   * Every consumer on a live bus draws its rated watts. Energy is conserved:
//     what consumers take, sources must give; batteries must receive it to
//     charge. If demand exceeds supply the bus browns out and *no* consumer on
//     that bus is powered -- a deliberate, learnable rule that creates puzzles.
//   * A switch simply gates a connection. A disconnected cable cannot carry
//     energy, no matter what the graph looks like.
//
// Everything here is deterministic: same initial state + same dt sequence gives
// identical results, which the tests assert.

#include <Aether/Core/Platform.h>

#include <functional>
#include <string>
#include <vector>

namespace aether::game {

using ElectricalNodeId = u64;
inline constexpr ElectricalNodeId kInvalidNode = 0;

/// What a node does in the network.
enum class NodeKind : u8 {
    Bus = 0,        ///< A junction / distribution point. Never draws power itself.
    Generator,      ///< Produces electrical power from fuel.
    SolarPanel,     ///< Produces power proportional to solar efficiency (weather).
    Battery,        ///< Stores joules; charges when surplus exists, discharges otherwise.
    Consumer,       ///< Draws a rated load when powered (lights, door actuator...).
    Switch,         ///< Gates its connections when open.
};

struct ElectricalNode {
    ElectricalNodeId id = kInvalidNode;
    NodeKind kind = NodeKind::Bus;
    std::string label;

    // -- generator / solar --
    f32 rated_output_watts = 0.0f;
    /// Generators burn fuel while running; solar does not.
    bool running = true;
    f32 fuel_remaining_units = 0.0f;
    f32 fuel_burn_per_second = 0.0f;
    /// Efficiency multiplier from environment (dust on panels): 0..1.
    f32 efficiency = 1.0f;

    // -- battery --
    f32 capacity_joules = 0.0f;
    f32 charge_joules = 0.0f;
    /// Round-trip efficiency of charging, e.g. 0.92.
    f32 charge_efficiency = 0.92f;
    f32 max_charge_watts = 400.0f;
    f32 max_discharge_watts = 600.0f;

    // -- consumer --
    f32 rated_demand_watts = 0.0f;
    /// Some devices (a door actuator) pull only while active. Default: a light
    /// draws whenever its bus is live.
    bool demand_active = true;

    // -- switch --
    bool closed = true;

    // -- simulation output --
    bool powered = false;
    f32 supplied_watts = 0.0f;
};

struct ElectricalConnection {
    ElectricalNodeId a = kInvalidNode;
    ElectricalNodeId b = kInvalidNode;
    /// A cable can be physically unplugged; isolating it removes it from the graph
    /// without deleting it, so the player can reconnect the same cable later.
    bool physically_connected = true;
    f32 cable_length_m = 1.0f;
    /// Rated current handling; exceeding it marks the cable as failed.
    f32 max_watts = 2400.0f;
    bool failed = false;
    std::string label;
};

/// Per-bus summary, useful for UI and tests.
struct BusState {
    u64 bus_index = 0;
    bool powered = false;
    f32 demand_watts = 0.0f;
    f32 supply_watts = 0.0f;
    f32 stored_joules = 0.0f;
    f32 capacity_joules = 0.0f;
    u32 node_count = 0;
};

struct ElectricalStats {
    u32 node_count = 0;
    u32 connection_count = 0;
    u32 bus_count = 0;
    u32 powered_bus_count = 0;
    f32 total_demand_watts = 0.0f;
    f32 total_supply_watts = 0.0f;
    f32 total_stored_joules = 0.0f;
    f32 total_capacity_joules = 0.0f;
};

/// The electrical network for one world.
class ElectricalNetwork {
public:
    // -- authoring ----------------------------------------------------------
    ElectricalNodeId add_node(NodeKind kind, std::string label,
                              ElectricalNodeId requested_id = kInvalidNode);
    /// Adds a cable between two nodes. Returns false when either node is unknown.
    bool connect(ElectricalNodeId a, ElectricalNodeId b, std::string label = {},
                 f32 max_watts = 2400.0f, f32 length_m = 1.0f);
    bool disconnect(ElectricalNodeId a, ElectricalNodeId b);
    /// Physically unplug / replug an existing cable (the key player interaction).
    bool set_cable_connected(ElectricalNodeId a, ElectricalNodeId b, bool connected);
    bool remove_node(ElectricalNodeId id);

    // -- queries ------------------------------------------------------------
    bool has_node(ElectricalNodeId id) const;
    const ElectricalNode* node(ElectricalNodeId id) const;
    ElectricalNode* node(ElectricalNodeId id);
    const std::vector<ElectricalNode>& nodes() const { return nodes_; }
    const std::vector<ElectricalConnection>& connections() const { return connections_; }

    bool is_powered(ElectricalNodeId id) const;
    /// True when a cable exists and is physically connected and not failed.
    bool is_connected(ElectricalNodeId a, ElectricalNodeId b) const;

    // -- simulation ---------------------------------------------------------
    /// Advances the network by dt seconds: solves live buses, transfers energy,
    /// burns fuel, charges and discharges batteries.
    void update(f32 delta_seconds);

    /// Recomputes bus membership and power state without advancing time. Call it
    /// after authoring changes so UI can show the result immediately.
    void solve();

    std::vector<BusState> bus_states() const;
    ElectricalStats stats() const;

    /// Global environmental multiplier applied to solar panels (weather module
    /// drives this: dust storms reduce it).
    void set_solar_efficiency(f32 efficiency);
    f32 solar_efficiency() const { return solar_efficiency_; }

    // -- persistence --------------------------------------------------------
    /// Stable, version-tagged serialization. No pointers, no engine internals.
    std::string serialize() const;
    bool deserialize(const std::string& text, std::string* error = nullptr);

    /// Called whenever a powered state changes, so gameplay can react (lights on,
    /// door actuators enabled, machinery hum).
    void set_power_state_listener(std::function<void(ElectricalNodeId, bool)> listener);

    void clear();

    /// Diagnostics used by tests: total energy in the system, in joules.
    f32 total_energy_joules() const;

private:
    struct Bus {
        std::vector<ElectricalNodeId> nodes;
        bool powered = false;
        f32 demand = 0.0f;
        f32 supply_capacity = 0.0f;
    };

    std::vector<ElectricalNode> nodes_;
    std::vector<ElectricalConnection> connections_;
    std::vector<Bus> buses_;
    ElectricalNodeId next_id_ = 1;
    f32 solar_efficiency_ = 1.0f;
    std::function<void(ElectricalNodeId, bool)> power_state_listener_;

    ElectricalNode* find_node(ElectricalNodeId id);
    const ElectricalNode* find_node(ElectricalNodeId id) const;
    /// Builds buses from connected components, honouring open switches.
    void rebuild_buses();
    void distribute_energy(f32 delta_seconds);
};

}  // namespace aether::game
