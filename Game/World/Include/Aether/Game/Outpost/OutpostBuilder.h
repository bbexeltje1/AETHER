#pragma once
// AETHER: OUTPOST -- outpost layout: where the buildings, machinery and props are.
//
// The layout is *data*: a list of placements with a mesh key, transform, collision
// description and (for powered devices) the electrical node it belongs to. The
// same list drives rendering, physics and the power UI, so a door can never be
// drawn in one place and simulated in another.
//
// Layouts are procedural and seeded rather than hand-placed in a scene file, which
// keeps the repository free of binary assets and makes the outpost reproducible
// from a seed (see Docs/ASSET_PIPELINE.md).

#include <Aether/Assets/MeshBuilder.h>
#include <Aether/Core/Math.h>
#include <Aether/Game/Electrical/ElectricalNetwork.h>

#include <string>
#include <vector>

namespace aether::game {

/// Which procedural generator produced a placement. Rendering and physics look
/// meshes up by this key, so a placement never owns geometry directly.
enum class PropKind : u8 {
    HabModule = 0,
    ServiceModule,
    Generator,
    Battery,
    SolarPanel,
    Terminal,
    Crate,
    Container,
    Catwalk,
    Ladder,
    DoorFrame,
    LightBar,
    Rock,
    Debris,
    RoverChassis,
    RoverWheel,
    LandingPad,
};

const char* to_string(PropKind kind);
bool parse_prop_kind(const std::string& text, PropKind& out);

/// How a placement collides.
enum class CollisionShapeKind : u8 {
    None = 0,
    Box,
    Sphere,
    Capsule,
    Cylinder,
    Convex,
    Compound,
};

const char* to_string(CollisionShapeKind kind);

struct PropCollision {
    CollisionShapeKind kind = CollisionShapeKind::Box;
    /// Half extents for a box, radius for sphere/cylinder/capsule, ignored for convex.
    Vec3 half_extents{0.5f};
    /// Offset of the shape centre from the placement origin (compound parts).
    Vec3 offset{0.0f};
    /// Static geometry never moves; kinematic actors (doors) are moved by the sim.
    bool kinematic = false;
};

/// One placed object in the outpost.
struct OutpostPlacement {
    PropKind kind = PropKind::Crate;
    Transform transform;
    Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
    PropCollision collision;
    /// Electrical node this placement is wired to, if any. Lets the renderer tint
    /// lights by power state and the UI highlight what a device is connected to.
    ElectricalNodeId electrical_node = kInvalidNode;
    /// Stable id so saves and player interactions refer to placements, not indices.
    u32 stable_id = 0;
    std::string label;
};

struct OutpostLayoutSettings {
    u64 seed = 0x1705ull;
    /// Centre of the flattened pad in world space.
    Vec3 pad_center{32.0f, 0.0f, 32.0f};
    /// Ground height of the pad.
    f32 pad_height = 0.0f;
    /// How many hab modules form the main building row.
    u32 hab_modules = 3;
    /// Solar array rows and columns.
    u32 solar_rows = 2;
    u32 solar_columns = 3;
    /// Scatter props (crates, rocks, debris) count.
    ///
    /// Trimmed from 6/10/8. The scatter ring is decorative, but 24 loose props on
    /// top of the 29 structures read as a rubbish tip rather than a settlement,
    /// and each one is both a draw call and a static collider. The rocks that
    /// remain are also pushed closer in (see `scatter_ring_scale`) so they read as
    /// the edge of a cleared yard instead of debris on the horizon.
    u32 scattered_crates = 4;
    u32 scattered_rocks = 6;
    u32 scattered_debris = 3;
    /// Multiplier on the scatter radii. 1.0 keeps the historical 20-34 m ring;
    /// 0.62 keeps the clutter inside the smoothed yard around the pad, which is
    /// both tidier and the only place the ground height is meaningful.
    f32 scatter_ring_scale = 0.62f;
    /// Rover parked on the pad.
    bool spawn_rover = true;

    /// Optional terrain height lookup, used to sit scattered props on the ground
    /// instead of at `pad_height`.
    ///
    /// Everything else in the layout sits on the levelled pad, where one height is
    /// correct by construction. The scatter ring reaches 34 m out, well past the
    /// 14 m pad, and the dunes outside it rise and fall by metres - placing those
    /// props at `pad_height` left roughly half of them floating in the air (visible
    /// in `--render`, and they are only decorative, so nothing else noticed). The
    /// builder takes a callback rather than the terrain itself to keep this module
    /// free of a dependency on the terrain implementation.
    f32 (*ground_height)(f32 x, f32 z, void* user) = nullptr;
    void* ground_height_user = nullptr;

    /// Height a scatter prop should stand on, falling back to the pad height when
    /// no terrain lookup was supplied.
    f32 scatter_ground_height(f32 x, f32 z) const {
        return ground_height != nullptr ? ground_height(x, z, ground_height_user) : pad_height;
    }
};

/// The complete outpost: placements plus the power network they belong to.
struct Outpost {
    std::vector<OutpostPlacement> placements;
    ElectricalNetwork power;
    OutpostLayoutSettings settings;

    /// Node ids of the devices the player interacts with most.
    ElectricalNodeId main_bus = kInvalidNode;
    ElectricalNodeId generator_node = kInvalidNode;
    ElectricalNodeId battery_node = kInvalidNode;
    ElectricalNodeId solar_node = kInvalidNode;
    ElectricalNodeId lights_node = kInvalidNode;
    ElectricalNodeId door_node = kInvalidNode;
    ElectricalNodeId elevator_node = kInvalidNode;
    ElectricalNodeId terminal_node = kInvalidNode;
    ElectricalNodeId isolator_node = kInvalidNode;

    /// Bounds of everything placed, for the initial camera framing and tests.
    Aabb bounds() const;
};

/// Builds the outpost layout and its electrical network.
///
/// The network and the placements are built together on purpose: every powered
/// device in the layout is wired, and every wire ends at a device that exists.
Outpost build_outpost(const OutpostLayoutSettings& settings);

/// Generates the render mesh for a placement. Called once per PropKind by the
/// renderer and cached; deterministic, so the same outpost always looks the same.
MeshData generate_prop_mesh(PropKind kind, u64 seed);

/// Validates internal consistency. Returns an empty string when the outpost is
/// sane, otherwise a human-readable reason. Used by tests and by the game at boot
/// so a bad layout fails loudly instead of rendering an empty world.
std::string validate_outpost(const Outpost& outpost);

}  // namespace aether::game
