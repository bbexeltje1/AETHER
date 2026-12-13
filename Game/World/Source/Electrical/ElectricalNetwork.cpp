// AETHER Engine -- electrical network implementation.
#include <Aether/Game/Electrical/ElectricalNetwork.h>

#include <Aether/Core/Assert.h>
#include <Aether/Core/Log.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_map>
#include <unordered_set>

namespace aether::game {

namespace {
constexpr int kSaveVersion = 1;

const char* kind_name(NodeKind kind) {
    switch (kind) {
        case NodeKind::Bus:       return "bus";
        case NodeKind::Generator: return "generator";
        case NodeKind::SolarPanel: return "solar";
        case NodeKind::Battery:   return "battery";
        case NodeKind::Consumer:  return "consumer";
        case NodeKind::Switch:    return "switch";
    }
    return "unknown";
}

bool parse_kind(const std::string& text, NodeKind& out) {
    if (text == "bus") { out = NodeKind::Bus; return true; }
    if (text == "generator") { out = NodeKind::Generator; return true; }
    if (text == "solar") { out = NodeKind::SolarPanel; return true; }
    if (text == "battery") { out = NodeKind::Battery; return true; }
    if (text == "consumer") { out = NodeKind::Consumer; return true; }
    if (text == "switch") { out = NodeKind::Switch; return true; }
    return false;
}
}  // namespace

// ---------------------------------------------------------------------------
// Authoring
// ---------------------------------------------------------------------------
ElectricalNodeId ElectricalNetwork::add_node(NodeKind kind, std::string label,
                                             ElectricalNodeId requested_id) {
    ElectricalNode node;
    node.kind = kind;
    node.label = std::move(label);
    node.id = requested_id == kInvalidNode ? next_id_++ : requested_id;
    if (requested_id != kInvalidNode && requested_id >= next_id_) {
        next_id_ = requested_id + 1;
    }
    if (find_node(node.id) != nullptr) {
        AETHER_ERROR("electrical") << "duplicate node id " << node.id;
        return kInvalidNode;
    }
    // Sensible defaults per kind so authoring stays terse.
    switch (kind) {
        case NodeKind::Battery:
            node.capacity_joules = 200000.0f;  // ~55 Wh, one portable cell
            node.charge_joules = node.capacity_joules * 0.5f;
            break;
        case NodeKind::Generator:
            node.rated_output_watts = 1200.0f;
            node.fuel_remaining_units = 60.0f;
            node.fuel_burn_per_second = 0.02f;
            break;
        case NodeKind::SolarPanel:
            node.rated_output_watts = 500.0f;
            break;
        case NodeKind::Consumer:
            node.rated_demand_watts = 60.0f;
            break;
        default:
            break;
    }
    nodes_.push_back(std::move(node));
    return nodes_.back().id;
}

bool ElectricalNetwork::connect(ElectricalNodeId a, ElectricalNodeId b, std::string label,
                                f32 max_watts, f32 length_m) {
    if (a == b || find_node(a) == nullptr || find_node(b) == nullptr) return false;
    for (const auto& existing : connections_) {
        if ((existing.a == a && existing.b == b) || (existing.a == b && existing.b == a)) {
            return false;  // already wired
        }
    }
    ElectricalConnection connection;
    connection.a = a;
    connection.b = b;
    connection.label = std::move(label);
    connection.max_watts = max_watts;
    connection.cable_length_m = length_m;
    connections_.push_back(std::move(connection));
    return true;
}

bool ElectricalNetwork::disconnect(ElectricalNodeId a, ElectricalNodeId b) {
    const auto it = std::remove_if(connections_.begin(), connections_.end(),
                                   [a, b](const ElectricalConnection& connection) {
                                       return (connection.a == a && connection.b == b) ||
                                              (connection.a == b && connection.b == a);
                                   });
    if (it == connections_.end()) return false;
    connections_.erase(it, connections_.end());
    return true;
}

bool ElectricalNetwork::set_cable_connected(ElectricalNodeId a, ElectricalNodeId b,
                                            bool connected) {
    for (auto& connection : connections_) {
        if ((connection.a == a && connection.b == b) ||
            (connection.a == b && connection.b == a)) {
            if (connection.physically_connected == connected) return false;
            connection.physically_connected = connected;
            return true;
        }
    }
    return false;
}

bool ElectricalNetwork::remove_node(ElectricalNodeId id) {
    const auto it = std::find_if(nodes_.begin(), nodes_.end(),
                                 [id](const ElectricalNode& node) { return node.id == id; });
    if (it == nodes_.end()) return false;
    nodes_.erase(it);
    connections_.erase(std::remove_if(connections_.begin(), connections_.end(),
                                      [id](const ElectricalConnection& connection) {
                                          return connection.a == id || connection.b == id;
                                      }),
                       connections_.end());
    return true;
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------
ElectricalNode* ElectricalNetwork::find_node(ElectricalNodeId id) {
    for (auto& node : nodes_) {
        if (node.id == id) return &node;
    }
    return nullptr;
}

const ElectricalNode* ElectricalNetwork::find_node(ElectricalNodeId id) const {
    return const_cast<ElectricalNetwork*>(this)->find_node(id);
}

bool ElectricalNetwork::has_node(ElectricalNodeId id) const {
    return find_node(id) != nullptr;
}

const ElectricalNode* ElectricalNetwork::node(ElectricalNodeId id) const {
    return find_node(id);
}

ElectricalNode* ElectricalNetwork::node(ElectricalNodeId id) { return find_node(id); }

bool ElectricalNetwork::is_powered(ElectricalNodeId id) const {
    const ElectricalNode* found = find_node(id);
    return found != nullptr && found->powered;
}

bool ElectricalNetwork::is_connected(ElectricalNodeId a, ElectricalNodeId b) const {
    for (const auto& connection : connections_) {
        if (((connection.a == a && connection.b == b) ||
             (connection.a == b && connection.b == a)) &&
            connection.physically_connected && !connection.failed) {
            return true;
        }
    }
    return false;
}

void ElectricalNetwork::set_solar_efficiency(f32 efficiency) {
    solar_efficiency_ = std::clamp(efficiency, 0.0f, 1.0f);
}

void ElectricalNetwork::set_power_state_listener(
    std::function<void(ElectricalNodeId, bool)> listener) {
    power_state_listener_ = std::move(listener);
}

void ElectricalNetwork::clear() {
    nodes_.clear();
    connections_.clear();
    buses_.clear();
    next_id_ = 1;
}

f32 ElectricalNetwork::total_energy_joules() const {
    f32 total = 0.0f;
    for (const auto& node : nodes_) {
        if (node.kind == NodeKind::Battery) total += node.charge_joules;
        if (node.kind == NodeKind::Generator) {
            // Fuel carries energy; 1 unit == 3.6 MJ for bookkeeping purposes so
            // the tests can assert conservation across the whole system.
            total += node.fuel_remaining_units * 3.6e6f;
        }
    }
    return total;
}

// ---------------------------------------------------------------------------
// Bus construction
// ---------------------------------------------------------------------------
void ElectricalNetwork::rebuild_buses() {
    buses_.clear();
    // Capture the previous power state so the notification below reports real
    // transitions rather than being wiped by the recomputation.
    std::unordered_map<ElectricalNodeId, bool> previous_power;
    previous_power.reserve(nodes_.size());
    for (const auto& node : nodes_) previous_power[node.id] = node.powered;

    // Adjacency over usable connections.
    std::unordered_map<ElectricalNodeId, std::vector<ElectricalNodeId>> adjacency;
    for (const auto& connection : connections_) {
        if (!connection.physically_connected || connection.failed) continue;
        const ElectricalNode* a = find_node(connection.a);
        const ElectricalNode* b = find_node(connection.b);
        if (a == nullptr || b == nullptr) continue;
        // An open switch does not conduct. This is the rule that lets players
        // isolate a branch by flipping one component.
        if ((a->kind == NodeKind::Switch && !a->closed) ||
            (b->kind == NodeKind::Switch && !b->closed)) {
            continue;
        }
        adjacency[connection.a].push_back(connection.b);
        adjacency[connection.b].push_back(connection.a);
    }

    std::unordered_set<ElectricalNodeId> visited;
    for (const auto& start : nodes_) {
        if (visited.count(start.id) != 0) continue;
        Bus bus;
        std::deque<ElectricalNodeId> queue{start.id};
        visited.insert(start.id);
        while (!queue.empty()) {
            const ElectricalNodeId current = queue.front();
            queue.pop_front();
            bus.nodes.push_back(current);
            for (ElectricalNodeId next : adjacency[current]) {
                if (visited.insert(next).second) queue.push_back(next);
            }
        }

        // Aggregate the bus.
        f32 dispatchable_supply = 0.0f;
        f32 solar_supply = 0.0f;
        f32 battery_discharge = 0.0f;
        for (ElectricalNodeId id : bus.nodes) {
            ElectricalNode* node_ptr = find_node(id);
            AETHER_ASSERT(node_ptr != nullptr);
            switch (node_ptr->kind) {
                case NodeKind::Generator:
                    if (node_ptr->running && node_ptr->fuel_remaining_units > 0.0f) {
                        dispatchable_supply += node_ptr->rated_output_watts;
                    }
                    break;
                case NodeKind::SolarPanel:
                    if (node_ptr->running) {
                        solar_supply += node_ptr->rated_output_watts * solar_efficiency_ *
                                        node_ptr->efficiency;
                    }
                    break;
                case NodeKind::Battery:
                    if (node_ptr->charge_joules > 0.0f) {
                        battery_discharge += node_ptr->max_discharge_watts;
                    }
                    break;
                case NodeKind::Consumer:
                    if (node_ptr->demand_active) {
                        bus.demand += node_ptr->rated_demand_watts;
                    }
                    break;
                default:
                    break;
            }
        }
        bus.supply_capacity = dispatchable_supply + solar_supply + battery_discharge;
        bus.powered = bus.supply_capacity > 0.0f &&
                      bus.supply_capacity + 1e-3f >= bus.demand;
        buses_.push_back(std::move(bus));
    }

    // Publish power state to nodes and notify listeners on genuine changes.
    for (const Bus& bus : buses_) {
        for (ElectricalNodeId id : bus.nodes) {
            ElectricalNode* node_ptr = find_node(id);
            AETHER_ASSERT(node_ptr != nullptr);
            node_ptr->powered = bus.powered;
            const auto previous = previous_power.find(id);
            const bool was_powered = previous != previous_power.end() && previous->second;
            if (was_powered != node_ptr->powered && power_state_listener_) {
                power_state_listener_(id, node_ptr->powered);
            }
        }
    }
}

void ElectricalNetwork::solve() {
    rebuild_buses();
    // Consumers' `supplied_watts` is a simulation output, so it must reflect the
    // current topology immediately. Without this, a network solved (not stepped)
    // after a rewiring reported stale supply figures -- caught by the brownout
    // test, which disables a load and then reads the light's supplied watts.
    for (auto& node_value : nodes_) {
        if (node_value.kind == NodeKind::Consumer) {
            node_value.supplied_watts =
                node_value.demand_active && node_value.powered
                    ? node_value.rated_demand_watts
                    : 0.0f;
        }
    }
}

// ---------------------------------------------------------------------------
// Simulation
// ---------------------------------------------------------------------------
void ElectricalNetwork::update(f32 delta_seconds) {
    if (delta_seconds <= 0.0f) {
        rebuild_buses();
        return;
    }
    rebuild_buses();
    distribute_energy(delta_seconds);
}

void ElectricalNetwork::distribute_energy(f32 delta_seconds) {
    // Energy bookkeeping per bus. The rule model is intentionally simple:
    //
    //  1. Demand can be met by generators, solar output and battery discharge.
    //  2. Solar and generators deliver first (they are "free" while running).
    //  3. Batteries cover the remainder.
    //  4. Any surplus (supply > demand) charges batteries on the same bus.
    //
    // No power is transferred between buses: isolation is the point of the game.
    for (const Bus& bus : buses_) {
        if (bus.nodes.empty()) continue;

        // Gather the participants.
        std::vector<ElectricalNode*> generators;
        std::vector<ElectricalNode*> solar_panels;
        std::vector<ElectricalNode*> batteries;
        std::vector<ElectricalNode*> consumers;
        for (ElectricalNodeId id : bus.nodes) {
            ElectricalNode* node_ptr = find_node(id);
            switch (node_ptr->kind) {
                case NodeKind::Generator:  generators.push_back(node_ptr); break;
                case NodeKind::SolarPanel: solar_panels.push_back(node_ptr); break;
                case NodeKind::Battery:    batteries.push_back(node_ptr); break;
                case NodeKind::Consumer:
                    if (node_ptr->demand_active) consumers.push_back(node_ptr);
                    break;
                default: break;
            }
        }

        // 1. Available supply this tick (watts).
        f32 available = 0.0f;
        for (ElectricalNode* generator : generators) {
            if (generator->running && generator->fuel_remaining_units > 0.0f) {
                available += generator->rated_output_watts;
            }
        }
        f32 solar_available = 0.0f;
        for (ElectricalNode* panel : solar_panels) {
            if (panel->running) {
                solar_available += panel->rated_output_watts * solar_efficiency_ *
                                   panel->efficiency;
            }
        }
        available += solar_available;
        for (ElectricalNode* battery : batteries) {
            if (battery->charge_joules > 0.0f) available += battery->max_discharge_watts;
        }

        const bool can_meet_demand = available + 1e-3f >= bus.demand;
        for (ElectricalNode* node_ptr : consumers) node_ptr->supplied_watts = 0.0f;
        for (ElectricalNode* node_ptr : batteries) node_ptr->supplied_watts = 0.0f;
        // Generation is what the world actually feeds in: fuel burners and the
        // sun. A battery's discharge capacity is NOT generation -- counting it as
        // surplus would let a battery charge itself on paper, which a test caught.
        const f32 generation_watts =
            available - [&batteries] {
                f32 discharge = 0.0f;
                for (const ElectricalNode* battery : batteries) {
                    if (battery->charge_joules > 0.0f) discharge += battery->max_discharge_watts;
                }
                return discharge;
            }();

        // 2. Distribute demand to consumers (all or nothing on this bus).
        for (ElectricalNode* consumer : consumers) {
            consumer->supplied_watts = can_meet_demand ? consumer->rated_demand_watts : 0.0f;
        }

        if (!can_meet_demand) {
            // Brownout: no consumer runs, but batteries still discharge into the
            // load. Without this the pack could never drain below the point where
            // demand exceeds supply -- a permanent soft-lock no player could fix.
            for (ElectricalNode* battery : batteries) {
                if (battery->charge_joules <= 0.0f) continue;
                const f32 requested_joules = battery->max_discharge_watts * delta_seconds;
                const f32 delivered_joules =
                    std::min(requested_joules, battery->charge_joules);
                battery->charge_joules -= delivered_joules;
            }
            continue;
        }

        f32 remaining_demand = bus.demand;

        // 2b. Solar output also serves the load directly: it is generation, so it
        // must be subtracted before batteries are asked to discharge. Skipping
        // this made every sunlit bus discharge its batteries while simultaneously
        // reporting a surplus it then refused to bank.
        const f32 solar_served = std::min(remaining_demand, solar_available);
        remaining_demand -= solar_served;

        // 3. Generators deliver first, burning fuel proportionally.
        for (ElectricalNode* generator : generators) {
            if (remaining_demand <= 0.0f) break;
            if (!generator->running || generator->fuel_remaining_units <= 0.0f) continue;
            const f32 contribution = std::min(remaining_demand, generator->rated_output_watts);
            remaining_demand -= contribution;
            // Fuel burn scales with the fraction of rated output actually used.
            const f32 load = generator->rated_output_watts > 1e-3f
                                 ? contribution / generator->rated_output_watts
                                 : 0.0f;
            generator->fuel_remaining_units =
                std::max(0.0f, generator->fuel_remaining_units -
                                   generator->fuel_burn_per_second * load * delta_seconds);
            if (generator->fuel_remaining_units <= 0.0f) {
                generator->running = false;
                AETHER_INFO("electrical") << "generator '" << generator->label
                                          << "' ran out of fuel";
            }
        }

        // 4. Batteries cover the remainder (discharge).
        for (ElectricalNode* battery : batteries) {
            if (remaining_demand <= 0.0f) break;
            if (battery->charge_joules <= 0.0f) continue;
            const f32 contribution = std::min(remaining_demand, battery->max_discharge_watts);
            const f32 available_joules = battery->charge_joules;
            const f32 requested_joules = contribution * delta_seconds;
            const f32 delivered_joules = std::min(requested_joules, available_joules);
            if (delivered_joules <= 0.0f) continue;
            battery->charge_joules -= delivered_joules;
            const f32 actually_delivered_watts = delivered_joules / delta_seconds;
            remaining_demand -= actually_delivered_watts;
            battery->supplied_watts = actually_delivered_watts;
        }

        // 5. Surplus charges batteries (with round-trip loss). Only real
        // generation counts, and only what the load did not consume.
        f32 surplus_watts = generation_watts - bus.demand;
        if (remaining_demand > 1e-4f) {
            // Part of the load had to come from batteries: no surplus exists.
            surplus_watts = std::min(surplus_watts, 0.0f);
        }
        if (surplus_watts > 0.0f) {
            for (ElectricalNode* battery : batteries) {
                if (surplus_watts <= 0.0f) break;
                const f32 room =
                    battery->capacity_joules - battery->charge_joules;
                if (room <= 0.0f) continue;
                const f32 contribution = std::min(surplus_watts, battery->max_charge_watts);
                const f32 stored = contribution * delta_seconds * battery->charge_efficiency;
                const f32 accepted = std::min(stored, room);
                battery->charge_joules += accepted;
                // Consume the *stored* energy from the surplus, not the raw draw,
                // so a lossy battery does not create free energy down the line.
                surplus_watts -= accepted / std::max(delta_seconds, 1e-6f);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Reporting
// ---------------------------------------------------------------------------
std::vector<BusState> ElectricalNetwork::bus_states() const {
    std::vector<BusState> out;
    out.reserve(buses_.size());
    for (usize i = 0; i < buses_.size(); ++i) {
        BusState state;
        state.bus_index = i;
        state.powered = buses_[i].powered;
        state.demand_watts = buses_[i].demand;
        state.supply_watts = buses_[i].supply_capacity;
        state.node_count = static_cast<u32>(buses_[i].nodes.size());
        for (ElectricalNodeId id : buses_[i].nodes) {
            const ElectricalNode* node_ptr = find_node(id);
            if (node_ptr == nullptr) continue;
            if (node_ptr->kind == NodeKind::Battery) {
                state.stored_joules += node_ptr->charge_joules;
                state.capacity_joules += node_ptr->capacity_joules;
            }
        }
        out.push_back(state);
    }
    return out;
}

ElectricalStats ElectricalNetwork::stats() const {
    ElectricalStats out;
    out.node_count = static_cast<u32>(nodes_.size());
    out.connection_count = static_cast<u32>(connections_.size());
    out.bus_count = static_cast<u32>(buses_.size());
    for (const auto& bus : buses_) {
        if (bus.powered && bus.demand > 0.0f) {
            // A live bus with no load is not delivering anything: a generator
            // wired only to itself must not inflate the reported supply.
            ++out.powered_bus_count;
            // Only live buses can serve their load, so only they contribute to
            // the reported figures. Summing every node in the world would claim
            // power the outpost does not actually have (and did, before a test
            // caught it).
            out.total_demand_watts += bus.demand;
            out.total_supply_watts += bus.supply_capacity;
        }
    }
    for (const auto& node_value : nodes_) {
        if (node_value.kind == NodeKind::Battery) {
            out.total_stored_joules += node_value.charge_joules;
            out.total_capacity_joules += node_value.capacity_joules;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------
std::string ElectricalNetwork::serialize() const {
    using nlohmann::json;
    json root;
    root["version"] = kSaveVersion;
    root["next_id"] = next_id_;
    root["solar_efficiency"] = solar_efficiency_;

    json nodes = json::array();
    for (const auto& node_value : nodes_) {
        json entry;
        entry["id"] = node_value.id;
        entry["kind"] = kind_name(node_value.kind);
        entry["label"] = node_value.label;
        entry["rated_output_watts"] = node_value.rated_output_watts;
        entry["running"] = node_value.running;
        entry["fuel_remaining"] = node_value.fuel_remaining_units;
        entry["fuel_burn"] = node_value.fuel_burn_per_second;
        entry["efficiency"] = node_value.efficiency;
        entry["capacity_joules"] = node_value.capacity_joules;
        entry["charge_joules"] = node_value.charge_joules;
        entry["charge_efficiency"] = node_value.charge_efficiency;
        entry["max_charge_watts"] = node_value.max_charge_watts;
        entry["max_discharge_watts"] = node_value.max_discharge_watts;
        entry["rated_demand_watts"] = node_value.rated_demand_watts;
        entry["demand_active"] = node_value.demand_active;
        entry["closed"] = node_value.closed;
        nodes.push_back(std::move(entry));
    }
    root["nodes"] = std::move(nodes);

    json connections = json::array();
    for (const auto& connection : connections_) {
        json entry;
        entry["a"] = connection.a;
        entry["b"] = connection.b;
        entry["physically_connected"] = connection.physically_connected;
        entry["length_m"] = connection.cable_length_m;
        entry["max_watts"] = connection.max_watts;
        entry["failed"] = connection.failed;
        entry["label"] = connection.label;
        connections.push_back(std::move(entry));
    }
    root["connections"] = std::move(connections);
    return root.dump();
}

bool ElectricalNetwork::deserialize(const std::string& text, std::string* error) {
    using nlohmann::json;
    const auto fail = [error](const std::string& reason) {
        if (error != nullptr) *error = reason;
        return false;
    };
    json root;
    try {
        root = json::parse(text);
    } catch (const std::exception& exception) {
        return fail(std::string("electrical save is not valid JSON: ") + exception.what());
    }
    if (!root.is_object()) return fail("electrical save root must be an object");
    const int version = root.value("version", 0);
    if (version != kSaveVersion) {
        return fail("unsupported electrical save version " + std::to_string(version) +
                    " (expected " + std::to_string(kSaveVersion) + ")");
    }

    ElectricalNetwork rebuilt;
    rebuilt.solar_efficiency_ = root.value("solar_efficiency", 1.0f);
    rebuilt.next_id_ = root.value("next_id", static_cast<ElectricalNodeId>(1));

    // Validate container types explicitly: json::value() throws on a type
    // mismatch, and a corrupt save must return an error, never an exception.
    if (root.contains("nodes") && !root["nodes"].is_array()) {
        return fail("electrical save 'nodes' must be an array");
    }
    if (root.contains("connections") && !root["connections"].is_array()) {
        return fail("electrical save 'connections' must be an array");
    }
    const auto loaded_nodes = root.contains("nodes") ? root["nodes"] : json::array();
    for (const auto& entry : loaded_nodes) {
        if (!entry.is_object()) return fail("electrical node entry must be an object");
        NodeKind kind = NodeKind::Bus;
        const std::string kind_text = entry.value("kind", "bus");
        if (!parse_kind(kind_text, kind)) {
            return fail("unknown electrical node kind '" + kind_text + "'");
        }
        ElectricalNode node_value;
        node_value.id = entry.value("id", static_cast<ElectricalNodeId>(0));
        if (node_value.id == kInvalidNode) return fail("electrical node has no id");
        node_value.kind = kind;
        node_value.label = entry.value("label", std::string{});
        node_value.rated_output_watts = entry.value("rated_output_watts", 0.0f);
        node_value.running = entry.value("running", true);
        node_value.fuel_remaining_units = entry.value("fuel_remaining", 0.0f);
        node_value.fuel_burn_per_second = entry.value("fuel_burn", 0.0f);
        node_value.efficiency = entry.value("efficiency", 1.0f);
        node_value.capacity_joules = entry.value("capacity_joules", 0.0f);
        node_value.charge_joules = entry.value("charge_joules", 0.0f);
        node_value.charge_efficiency = entry.value("charge_efficiency", 0.92f);
        node_value.max_charge_watts = entry.value("max_charge_watts", 400.0f);
        node_value.max_discharge_watts = entry.value("max_discharge_watts", 600.0f);
        node_value.rated_demand_watts = entry.value("rated_demand_watts", 0.0f);
        node_value.demand_active = entry.value("demand_active", true);
        node_value.closed = entry.value("closed", true);
        rebuilt.nodes_.push_back(std::move(node_value));
    }

    std::unordered_set<ElectricalNodeId> known_ids;
    for (const auto& node_value : rebuilt.nodes_) known_ids.insert(node_value.id);

    const auto loaded_connections =
        root.contains("connections") ? root["connections"] : json::array();
    for (const auto& entry : loaded_connections) {
        if (!entry.is_object()) return fail("electrical connection entry must be an object");
        ElectricalConnection connection;
        connection.a = entry.value("a", static_cast<ElectricalNodeId>(0));
        connection.b = entry.value("b", static_cast<ElectricalNodeId>(0));
        if (known_ids.count(connection.a) == 0 || known_ids.count(connection.b) == 0) {
            return fail("electrical connection references an unknown node");
        }
        connection.physically_connected = entry.value("physically_connected", true);
        connection.cable_length_m = entry.value("length_m", 1.0f);
        connection.max_watts = entry.value("max_watts", 2400.0f);
        connection.failed = entry.value("failed", false);
        connection.label = entry.value("label", std::string{});
        rebuilt.connections_.push_back(std::move(connection));
    }

    rebuilt.solve();
    *this = std::move(rebuilt);
    return true;
}

}  // namespace aether::game
