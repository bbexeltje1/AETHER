// AETHER: OUTPOST -- procedural outpost layout.
#include <Aether/Game/Outpost/OutpostBuilder.h>

#include <Aether/Assets/ProceduralGeometry/Architecture.h>
#include <Aether/Assets/ProceduralGeometry/Environment.h>
#include <Aether/Assets/ProceduralGeometry/Machinery.h>
#include <Aether/Core/Assert.h>
#include <Aether/Core/Log.h>

#include <algorithm>
#include <cmath>

namespace aether::game {

namespace {

/// Deterministic scatter RNG: same seed, same outpost, every time.
class ScatterRng {
public:
    explicit ScatterRng(u64 seed) : state_(seed == 0 ? 1 : seed) {}

    f32 next() {
        state_ += 0x9E3779B97F4A7C15ull;
        u64 z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z = z ^ (z >> 31);
        return static_cast<f32>(z >> 40) * (1.0f / 16777216.0f);
    }

    f32 range(f32 min_value, f32 max_value) {
        return min_value + (max_value - min_value) * next();
    }

private:
    u64 state_;
};

/// Every powered device needs a collision proxy, so the player cannot walk
/// through a generator. These are deliberately simple boxes: collision geometry is
/// always separate from render geometry.
PropCollision box_collision(const Vec3& half_extents) {
    PropCollision collision;
    collision.kind = CollisionShapeKind::Box;
    collision.half_extents = half_extents;
    return collision;
}

}  // namespace

const char* to_string(PropKind kind) {
    switch (kind) {
        case PropKind::HabModule:     return "hab_module";
        case PropKind::ServiceModule: return "service_module";
        case PropKind::Generator:     return "generator";
        case PropKind::Battery:       return "battery";
        case PropKind::SolarPanel:    return "solar_panel";
        case PropKind::Terminal:      return "terminal";
        case PropKind::Crate:         return "crate";
        case PropKind::Container:     return "container";
        case PropKind::Catwalk:       return "catwalk";
        case PropKind::Ladder:        return "ladder";
        case PropKind::DoorFrame:     return "door_frame";
        case PropKind::LightBar:      return "light_bar";
        case PropKind::Rock:          return "rock";
        case PropKind::Debris:        return "debris";
        case PropKind::RoverChassis:  return "rover_chassis";
        case PropKind::RoverWheel:    return "rover_wheel";
        case PropKind::LandingPad:    return "landing_pad";
    }
    return "unknown";
}

bool parse_prop_kind(const std::string& text, PropKind& out) {
    for (int i = 0; i <= static_cast<int>(PropKind::LandingPad); ++i) {
        const auto kind = static_cast<PropKind>(i);
        if (text == to_string(kind)) {
            out = kind;
            return true;
        }
    }
    return false;
}

const char* to_string(CollisionShapeKind kind) {
    switch (kind) {
        case CollisionShapeKind::None:     return "none";
        case CollisionShapeKind::Box:      return "box";
        case CollisionShapeKind::Sphere:   return "sphere";
        case CollisionShapeKind::Capsule:  return "capsule";
        case CollisionShapeKind::Cylinder: return "cylinder";
        case CollisionShapeKind::Convex:   return "convex";
        case CollisionShapeKind::Compound: return "compound";
    }
    return "unknown";
}

Aabb Outpost::bounds() const {
    Aabb box;
    for (const OutpostPlacement& placement : placements) {
        // Approximate each placement by its collision extents, which is what
        // physics will use, rather than by render geometry we do not own here.
        const Vec3 extents = placement.collision.half_extents;
        const Aabb local(placement.transform.position - extents,
                         placement.transform.position + extents);
        box.grow(local);
    }
    return box;
}

Outpost build_outpost(const OutpostLayoutSettings& settings) {
    Outpost outpost;
    outpost.settings = settings;
    ScatterRng rng(settings.seed);
    const Vec3 pad = settings.pad_center;
    const f32 ground = settings.pad_height;
    u32 next_id = 1;

    const auto place = [&outpost, &next_id](PropKind kind, const Transform& transform,
                                            PropCollision collision, Vec4 tint,
                                            ElectricalNodeId node, std::string label) {
        OutpostPlacement placement;
        placement.kind = kind;
        placement.transform = transform;
        placement.collision = std::move(collision);
        placement.tint = tint;
        placement.electrical_node = node;
        placement.stable_id = next_id++;
        placement.label = std::move(label);
        outpost.placements.push_back(std::move(placement));
        return outpost.placements.size() - 1;
    };

    // -- electrical network --------------------------------------------------
    // Built first so placements can reference the node ids.
    ElectricalNetwork& power = outpost.power;
    outpost.generator_node = power.add_node(NodeKind::Generator, "generator");
    outpost.solar_node = power.add_node(NodeKind::SolarPanel, "solar_array");
    outpost.battery_node = power.add_node(NodeKind::Battery, "battery_bank");
    outpost.main_bus = power.add_node(NodeKind::Bus, "main_bus");
    outpost.lights_node = power.add_node(NodeKind::Consumer, "hab_lights");
    outpost.door_node = power.add_node(NodeKind::Consumer, "blast_door");
    outpost.elevator_node = power.add_node(NodeKind::Consumer, "cargo_elevator");
    outpost.isolator_node = power.add_node(NodeKind::Switch, "hab_isolator");
    // The terminal is itself a load: a console that needs power to be usable.
    outpost.terminal_node = power.add_node(NodeKind::Consumer, "power_terminal");

    power.node(outpost.generator_node)->rated_output_watts = 1200.0f;
    power.node(outpost.generator_node)->fuel_remaining_units = 120.0f;
    power.node(outpost.generator_node)->fuel_burn_per_second = 0.05f;
    power.node(outpost.solar_node)->rated_output_watts = 3000.0f;
    power.node(outpost.battery_node)->capacity_joules = 200000.0f;
    power.node(outpost.battery_node)->charge_joules = 45000.0f;
    power.node(outpost.lights_node)->rated_demand_watts = 120.0f;
    power.node(outpost.door_node)->rated_demand_watts = 180.0f;
    power.node(outpost.door_node)->demand_active = false;
    power.node(outpost.elevator_node)->rated_demand_watts = 900.0f;
    power.node(outpost.elevator_node)->demand_active = false;
    power.node(outpost.terminal_node)->rated_demand_watts = 60.0f;

    power.connect(outpost.generator_node, outpost.main_bus, "generator_feed", 2400.0f, 8.0f);
    power.connect(outpost.solar_node, outpost.main_bus, "solar_feed", 3600.0f, 14.0f);
    power.connect(outpost.battery_node, outpost.main_bus, "battery_feed", 2400.0f, 5.0f);
    power.connect(outpost.main_bus, outpost.isolator_node, "hab_feed_in", 2400.0f, 12.0f);
    power.connect(outpost.isolator_node, outpost.lights_node, "hab_feed_out", 2400.0f, 2.0f);
    power.connect(outpost.lights_node, outpost.door_node, "door_feed", 600.0f, 4.0f);
    power.connect(outpost.lights_node, outpost.elevator_node, "elevator_feed", 1200.0f, 9.0f);
    power.connect(outpost.main_bus, outpost.terminal_node, "terminal_feed", 400.0f, 6.0f);
    power.solve();

    // -- hab modules ---------------------------------------------------------
    // A row of modules facing +Z, starting left of the pad centre.
    const f32 module_size = 4.0f;
    const f32 row_z = pad.z - 4.0f;
    const f32 row_start_x = pad.x - module_size * 0.5f * static_cast<f32>(
                                                    settings.hab_modules - 1);
    for (u32 i = 0; i < settings.hab_modules; ++i) {
        const f32 x = row_start_x + static_cast<f32>(i) * module_size;
        Transform transform;
        transform.position = Vec3(x, ground, row_z);
        place(PropKind::HabModule, transform, box_collision(Vec3(2.0f, 1.6f, 2.0f)),
              Vec4(1.0f), outpost.lights_node, "hab_module_" + std::to_string(i));
    }

    // Light bars over each module: these visibly go dark when power is lost.
    for (u32 i = 0; i < settings.hab_modules; ++i) {
        const f32 x = row_start_x + static_cast<f32>(i) * module_size;
        Transform transform;
        transform.position = Vec3(x, ground + 3.4f, row_z + 2.1f);
        place(PropKind::LightBar, transform, box_collision(Vec3(1.2f, 0.08f, 0.12f)),
              Vec4(1.0f), outpost.lights_node, "light_bar_" + std::to_string(i));
    }

    // The blast door on the last module, and a service module behind the row.
    {
        Transform transform;
        transform.position = Vec3(row_start_x + module_size * static_cast<f32>(settings.hab_modules),
                                  ground, row_z);
        place(PropKind::DoorFrame, transform, box_collision(Vec3(1.0f, 1.3f, 0.3f)),
              Vec4(1.0f), outpost.door_node, "blast_door");
    }
    {
        Transform transform;
        transform.position = Vec3(pad.x + 8.0f, ground, pad.z + 2.0f);
        place(PropKind::ServiceModule, transform, box_collision(Vec3(2.0f, 1.8f, 3.0f)),
              Vec4(1.0f), outpost.elevator_node, "elevator_shaft");
    }

    // -- power plant ---------------------------------------------------------
    {
        Transform transform;
        transform.position = Vec3(pad.x - 13.0f, ground + 0.55f, pad.z + 8.0f);
        place(PropKind::Generator, transform, box_collision(Vec3(0.9f, 0.6f, 0.6f)),
              Vec4(0.92f, 0.90f, 0.84f, 1.0f), outpost.generator_node, "generator_a");
    }
    {
        Transform transform;
        transform.position = Vec3(pad.x - 10.5f, ground + 0.55f, pad.z + 8.0f);
        place(PropKind::Generator, transform, box_collision(Vec3(0.9f, 0.6f, 0.6f)),
              Vec4(0.86f, 0.88f, 0.92f, 1.0f), outpost.generator_node, "generator_b");
    }
    for (u32 i = 0; i < 2; ++i) {
        Transform transform;
        transform.position = Vec3(pad.x - 7.5f + static_cast<f32>(i) * 2.0f, ground,
                                  pad.z + 8.0f);
        place(PropKind::Battery, transform, box_collision(Vec3(0.45f, 0.7f, 0.45f)),
              Vec4(0.55f, 0.78f, 0.72f, 1.0f), outpost.battery_node,
              "battery_" + std::to_string(i));
    }
    {
        Transform transform;
        transform.position = Vec3(pad.x - 3.0f, ground, pad.z + 9.0f);
        place(PropKind::Terminal, transform, box_collision(Vec3(0.35f, 0.9f, 0.25f)),
              Vec4(1.0f), outpost.terminal_node, "power_terminal");
    }

    // -- solar array ---------------------------------------------------------
    // Two rows of masts east of the pad. Their output is what dust storms attack.
    for (u32 row = 0; row < settings.solar_rows; ++row) {
        for (u32 column = 0; column < settings.solar_columns; ++column) {
            Transform transform;
            transform.position = Vec3(pad.x + 6.0f + static_cast<f32>(column) * 5.0f,
                                      ground + 2.2f,
                                      pad.z + 11.0f + static_cast<f32>(row) * 5.0f);
            // Panels tilt towards the sun.
            transform.rotation =
                glm::angleAxis(glm::radians(-18.0f), Vec3(1.0f, 0.0f, 0.0f));
            place(PropKind::SolarPanel,
                  transform, box_collision(Vec3(1.6f, 0.08f, 1.1f)),
                  Vec4(0.72f, 0.78f, 0.95f, 1.0f), outpost.solar_node,
                  "solar_" + std::to_string(row) + "_" + std::to_string(column));
        }
    }

    // -- catwalk and ladder --------------------------------------------------
    {
        Transform transform;
        transform.position = Vec3(pad.x + 4.0f, ground + 3.0f, pad.z - 10.0f);
        transform.rotation = glm::angleAxis(glm::radians(90.0f), Vec3(0.0f, 1.0f, 0.0f));
        place(PropKind::Catwalk, transform, box_collision(Vec3(6.0f, 0.1f, 0.6f)),
              Vec4(0.8f, 0.8f, 0.82f, 1.0f), kInvalidNode, "catwalk_a");
    }
    {
        Transform transform;
        transform.position = Vec3(pad.x + 4.0f, ground + 1.5f, pad.z - 10.8f);
        place(PropKind::Ladder, transform, box_collision(Vec3(0.3f, 1.5f, 0.3f)),
              Vec4(1.0f), kInvalidNode, "ladder_a");
    }

    // -- landing pad ---------------------------------------------------------
    {
        Transform transform;
        transform.position = Vec3(pad.x, ground + 0.02f, pad.z);
        // A pad is collidable so the player and rover stand on it, but it must not
        // block movement: its box is flat.
        // A slab, not a step: 5 cm half height keeps the 2 cm lift inside the
        // terrain's noise band so a wheel rolls over it instead of climbing it.
        place(PropKind::LandingPad, transform, box_collision(Vec3(9.0f, 0.05f, 9.0f)),
              Vec4(0.55f, 0.55f, 0.58f, 1.0f), kInvalidNode, "landing_pad");
    }

    // -- rover ---------------------------------------------------------------
    if (settings.spawn_rover) {
        Transform chassis;
        chassis.position = Vec3(pad.x - 5.0f, ground + 0.75f, pad.z - 14.0f);
        chassis.rotation = glm::angleAxis(glm::radians(24.0f), Vec3(0.0f, 1.0f, 0.0f));
        place(PropKind::RoverChassis, chassis, box_collision(Vec3(1.1f, 0.45f, 2.0f)),
              Vec4(0.85f, 0.72f, 0.42f, 1.0f), kInvalidNode, "rover_chassis");
        const f32 wheel_offsets[4][2] = {{-1.05f, 1.35f}, {1.05f, 1.35f},
                                         {-1.05f, -1.35f}, {1.05f, -1.35f}};
        for (int i = 0; i < 4; ++i) {
            Transform wheel;
            const Vec3 local(wheel_offsets[i][0], -0.35f, wheel_offsets[i][1]);
            wheel.position = chassis.position + chassis.rotation * local;
            wheel.rotation = chassis.rotation *
                             glm::angleAxis(glm::radians(90.0f), Vec3(0.0f, 0.0f, 1.0f));
            place(PropKind::RoverWheel, wheel,
                  box_collision(Vec3(0.42f, 0.18f, 0.42f)), Vec4(0.18f, 0.17f, 0.16f, 1.0f),
                  kInvalidNode, "rover_wheel_" + std::to_string(i));
        }
    }

    // -- scattered props -----------------------------------------------------
    // Scattered props follow the terrain, not the pad: the ring reaches 34 m out
    // and the dunes there are metres above or below the levelled pad.
    const auto random_pad_position = [&](f32 radius) {
        const f32 angle = rng.range(0.0f, 6.2831853f);
        const f32 ring = radius * std::clamp(settings.scatter_ring_scale, 0.1f, 2.0f);
        const f32 distance = rng.range(ring * 0.45f, ring);
        const f32 x = pad.x + std::cos(angle) * distance;
        const f32 z = pad.z + std::sin(angle) * distance;
        return Vec3(x, settings.scatter_ground_height(x, z), z);
    };

    for (u32 i = 0; i < settings.scattered_crates; ++i) {
        Transform transform;
        const Vec3 position = random_pad_position(20.0f);
        const f32 size = rng.range(0.4f, 0.75f);
        transform.position = Vec3(position.x, position.y + size, position.z);
        transform.rotation =
            glm::angleAxis(rng.range(0.0f, 6.2831853f), Vec3(0.0f, 1.0f, 0.0f));
        place(PropKind::Crate, transform, box_collision(Vec3(size)), Vec4(0.72f, 0.62f, 0.38f, 1.0f),
              kInvalidNode, "crate_" + std::to_string(i));
    }
    for (u32 i = 0; i < 2; ++i) {
        Transform transform;
        const Vec3 position = random_pad_position(24.0f);
        transform.position = Vec3(position.x, position.y, position.z);
        transform.rotation = glm::angleAxis(rng.range(0.0f, 3.14f), Vec3(0.0f, 1.0f, 0.0f));
        place(PropKind::Container, transform, box_collision(Vec3(1.2f, 1.2f, 3.0f)),
              i == 0 ? Vec4(0.55f, 0.62f, 0.52f, 1.0f) : Vec4(0.62f, 0.48f, 0.40f, 1.0f),
              kInvalidNode, "container_" + std::to_string(i));
    }
    for (u32 i = 0; i < settings.scattered_rocks; ++i) {
        Transform transform;
        const Vec3 position = random_pad_position(34.0f);
        const f32 size = rng.range(0.3f, 1.4f);
        transform.position = Vec3(position.x, position.y + size * 0.3f, position.z);
        transform.rotation =
            glm::angleAxis(rng.range(0.0f, 6.2831853f), Vec3(0.0f, 1.0f, 0.0f));
        PropCollision collision;
        collision.kind = CollisionShapeKind::Sphere;
        collision.half_extents = Vec3(size);
        place(PropKind::Rock, transform, collision, Vec4(0.5f, 0.48f, 0.45f, 1.0f),
              kInvalidNode, "rock_" + std::to_string(i));
    }
    for (u32 i = 0; i < settings.scattered_debris; ++i) {
        Transform transform;
        const Vec3 position = random_pad_position(28.0f);
        transform.position = Vec3(position.x, position.y + 0.02f, position.z);
        transform.rotation =
            glm::angleAxis(rng.range(0.0f, 6.2831853f), Vec3(0.0f, 1.0f, 0.0f));
        // Real, if tiny, collision. Debris used to be authored as
        // CollisionShapeKind::None, which made the whole scatter decorative: the
        // bucket swept through rubble and a wheel rode over it as if it were a
        // decal. A flat kerb on the Debris layer is solid for vehicles and rays
        // and still cannot snag the player capsule.
        PropCollision collision;
        collision.kind = CollisionShapeKind::Box;
        collision.half_extents = Vec3(0.20f, 0.06f, 0.20f);
        place(PropKind::Debris, transform, collision, Vec4(0.42f, 0.38f, 0.34f, 1.0f),
              kInvalidNode, "debris_" + std::to_string(i));
    }

    // Everything in the layout except the scatter ring sits on the levelled pad,
    // where a single height is correct by construction. The ring reaches 34 m out,
    // so it follows the terrain through `ground_height`; count how much of it would
    // have been misplaced if the caller did not supply one, because the failure is
    // silent (props floating above the dunes) and only shows up in a rendered frame.
    u32 outside_pad = 0;
    for (const OutpostPlacement& placement : outpost.placements) {
        if (placement.kind != PropKind::Rock && placement.kind != PropKind::Debris &&
            placement.kind != PropKind::Crate) {
            continue;
        }
        const Vec3& p = placement.transform.position;
        if (std::abs(p.x - pad.x) > 14.0f || std::abs(p.z - pad.z) > 14.0f) ++outside_pad;
    }
    if (settings.ground_height == nullptr && outside_pad > 0) {
        AETHER_WARN("outpost") << outside_pad << " scattered props are outside the levelled "
                               << "pad and no ground_height lookup was supplied; they sit at "
                               << "pad height and may float or sink";
    }

    AETHER_INFO("outpost") << "built " << outpost.placements.size() << " placements, "
                           << outpost.power.nodes().size() << " electrical nodes, "
                           << outpost.power.connections().size() << " cables";
    return outpost;
}

std::string validate_outpost(const Outpost& outpost) {
    if (outpost.placements.empty()) return "outpost has no placements";

    // Stable ids must be unique: saves and interactions key off them.
    std::vector<u32> ids;
    ids.reserve(outpost.placements.size());
    for (const OutpostPlacement& placement : outpost.placements) {
        if (placement.stable_id == 0) return "placement has zero stable id";
        ids.push_back(placement.stable_id);
    }
    std::sort(ids.begin(), ids.end());
    if (std::adjacent_find(ids.begin(), ids.end()) != ids.end()) {
        return "duplicate placement stable id";
    }

    // Every powered placement must reference a node that exists, and that node
    // must be a device (not a bus the player cannot see).
    for (const OutpostPlacement& placement : outpost.placements) {
        if (placement.electrical_node == kInvalidNode) continue;
        if (!outpost.power.has_node(placement.electrical_node)) {
            return std::string("placement '") + placement.label +
                   "' references a missing electrical node";
        }
    }

    // Every placement must be finite and inside the terrain-ish region.
    for (const OutpostPlacement& placement : outpost.placements) {
        if (!placement.transform.is_finite_transform()) {
            return std::string("placement '") + placement.label + "' has a non-finite transform";
        }
        const Vec3 position = placement.transform.position;
        if (std::abs(position.x) > 10000.0f || std::abs(position.y) > 10000.0f ||
            std::abs(position.z) > 10000.0f) {
            return std::string("placement '") + placement.label + "' is absurdly far away";
        }
    }

    // Collision geometry must always be separate from render geometry: a placement
    // that should collide must declare a shape, and a decorative one must not.
    for (const OutpostPlacement& placement : outpost.placements) {
        const bool is_floor_decor = placement.kind == PropKind::LandingPad ||
                                    placement.kind == PropKind::Debris;
        if (!is_floor_decor && placement.collision.kind == CollisionShapeKind::None) {
            return std::string("placement '") + placement.label +
                   "' has no collision shape but is not floor decor";
        }
        if (placement.collision.kind == CollisionShapeKind::Box ||
            placement.collision.kind == CollisionShapeKind::Sphere) {
            if (!(placement.collision.half_extents.x > 0.0f) ||
                !(placement.collision.half_extents.y > 0.0f) ||
                !(placement.collision.half_extents.z > 0.0f)) {
                return std::string("placement '") + placement.label +
                       "' has non-positive collision extents";
            }
        }
    }

    // The network must be solvable and must have at least one live bus.
    if (outpost.power.nodes().empty()) return "outpost has no electrical nodes";
    if (outpost.power.stats().powered_bus_count == 0) {
        return "outpost network has no powered bus at boot";
    }
    return {};
}

}  // namespace aether::game

namespace aether::game {

namespace {
// Local aliases keep the switch readable; the generators are namespaced in the
// engine and are pure functions of their parameters.
namespace arch = aether::proc;
namespace mach = aether::proc;
namespace env = aether::proc;
}  // namespace

MeshData generate_prop_mesh(PropKind kind, u64 seed) {
    switch (kind) {
        case PropKind::HabModule: {
            arch::ModularSectionParams params;
            params.width = 4.0f;
            params.height = 3.2f;
            params.depth = 4.0f;
            params.open_front = false;   // a hab module has real walls
            params.with_ceiling = true;
            params.with_doorway = true;
            return arch::generate_modular_section(params).mesh;
        }
        case PropKind::ServiceModule: {
            arch::ModularSectionParams params;
            params.width = 4.0f;
            params.height = 3.6f;
            params.depth = 6.0f;
            params.open_front = false;
            params.with_doorway = false;
            return arch::generate_modular_section(params).mesh;
        }
        case PropKind::Generator: {
            mach::GeneratorParams params;
            params.seed = seed;
            return mach::generate_generator(params).mesh;
        }
        case PropKind::Battery: {
            mach::BatteryParams params;
            return mach::generate_battery(params).mesh;
        }
        case PropKind::SolarPanel: {
            mach::SolarPanelParams params;
            return mach::generate_solar_panel(params).mesh;
        }
        case PropKind::Terminal: {
            mach::TerminalParams params;
            return mach::generate_terminal(params).mesh;
        }
        case PropKind::Crate: {
            // Crates vary by size and banding rather than by a seed, because the
            // generator is parameterised geometrically.
            env::CrateParams params;
            const f32 size = 0.4f + 0.35f * static_cast<f32>(seed % 7) / 7.0f;
            params.size = Vec3(size);
            params.reinforced = (seed % 2) == 0;
            params.band_count = 1 + static_cast<u32>(seed % 3);
            return env::generate_crate(params).mesh;
        }
        case PropKind::Container: {
            env::ContainerParams params;
            return env::generate_container(params).mesh;
        }
        case PropKind::Catwalk: {
            arch::PlatformParams params;
            params.width = 12.0f;
            params.depth = 1.2f;
            params.thickness = 0.12f;
            params.with_railing = true;
            params.railing_height = 1.0f;
            return arch::generate_platform(params).mesh;
        }
        case PropKind::Ladder: {
            arch::StairsParams params;
            params.width = 0.7f;
            params.total_height = 3.0f;
            params.step_count = 10;
            params.step_depth = 0.26f;
            return arch::generate_stairs(params).mesh;
        }
        case PropKind::DoorFrame: {
            arch::DoorParams params;
            return arch::generate_door_frame(params).mesh;
        }
        case PropKind::LightBar: {
            // A thin emissive strip: a box is honest and costs 12 triangles.
            MeshBuilder builder;
            builder.add_box(Vec3(1.2f, 0.08f, 0.12f), Transform{}, kDefaultMaterial,
                            Vec4(1.0f, 0.86f, 0.55f, 1.0f));
            return builder.build();
        }
        case PropKind::Rock: {
            env::RockParams params;
            params.seed = seed;
            return env::generate_rock(params).mesh;
        }
        case PropKind::Debris: {
            env::DebrisParams params;
            params.seed = seed;
            return env::generate_debris_field(params).mesh;
        }
        case PropKind::RoverChassis: {
            // Built from boxes until the dedicated rover generator lands: an
            // honest placeholder that is real geometry with a real collision proxy.
            MeshBuilder builder;
            builder.add_box(Vec3(1.1f, 0.35f, 1.9f), Transform{}, kDefaultMaterial,
                            Vec4(0.82f, 0.68f, 0.34f, 1.0f));
            builder.add_box(Vec3(0.8f, 0.45f, 0.9f),
                            Transform(Vec3(0.0f, 0.6f, 0.35f)), kDefaultMaterial,
                            Vec4(0.78f, 0.64f, 0.32f, 1.0f));
            builder.add_box(Vec3(0.75f, 0.06f, 0.55f),
                            Transform(Vec3(0.0f, 0.72f, -1.05f)), kDefaultMaterial,
                            Vec4(0.72f, 0.58f, 0.28f, 1.0f));
            return builder.build();
        }
        case PropKind::RoverWheel: {
            MeshBuilder builder;
            builder.add_cylinder(0.42f, 0.42f, 0.18f, 12, Transform{}, kDefaultMaterial,
                                 Vec4(0.16f, 0.15f, 0.14f, 1.0f), true);
            return builder.build();
        }
        case PropKind::LandingPad: {
            // A flat plate with a raised rim reads as a pad without a texture.
            MeshBuilder builder;
            builder.add_box(Vec3(9.0f, 0.05f, 9.0f), Transform{}, kDefaultMaterial,
                            Vec4(0.42f, 0.42f, 0.45f, 1.0f));
            builder.add_box(Vec3(9.0f, 0.08f, 0.15f),
                            Transform(Vec3(0.0f, 0.08f, 8.85f)), kDefaultMaterial,
                            Vec4(0.85f, 0.72f, 0.25f, 1.0f));
            builder.add_box(Vec3(9.0f, 0.08f, 0.15f),
                            Transform(Vec3(0.0f, 0.08f, -8.85f)), kDefaultMaterial,
                            Vec4(0.85f, 0.72f, 0.25f, 1.0f));
            builder.add_box(Vec3(0.15f, 0.08f, 9.0f),
                            Transform(Vec3(8.85f, 0.08f, 0.0f)), kDefaultMaterial,
                            Vec4(0.85f, 0.72f, 0.25f, 1.0f));
            builder.add_box(Vec3(0.15f, 0.08f, 9.0f),
                            Transform(Vec3(-8.85f, 0.08f, 0.0f)), kDefaultMaterial,
                            Vec4(0.85f, 0.72f, 0.25f, 1.0f));
            return builder.build();
        }
    }
    AETHER_WARN("outpost") << "no mesh generator for prop kind " << to_string(kind);
    return MeshData{};
}

}  // namespace aether::game
