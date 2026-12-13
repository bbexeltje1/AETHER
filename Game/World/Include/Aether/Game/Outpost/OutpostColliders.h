#pragma once
// AETHER: OUTPOST -- turns outpost placements into static Jolt bodies.
//
// Separate from OutpostBuilder on purpose. The builder is pure data: it decides
// where a hab module and a crate go and what shape should stop you walking
// through them. This unit is the only thing that knows about PhysicsWorld, so the
// layout can still be built, validated and rendered in a test with no physics
// world at all (Tests/Game/OutpostTests.cpp does exactly that).
//
// Before this existed, `PropCollision` was authored and validated but nothing
// ever consumed it outside a debug wireframe in Game/Source/Main.cpp. The
// playable game only ever created one body, the excavator chassis, so the whole
// settlement - hab modules, landing pad, generators, crates, rocks - was camera
// geometry you walked straight through.

#include <Aether/Game/Outpost/OutpostBuilder.h>
#include <Aether/Physics/PhysicsWorld.h>

#include <string>
#include <vector>

namespace aether::game {

/// Tunables for converting a layout into collision.
struct OutpostColliderSettings {
    /// Where the player capsule starts. Any prop whose shape overlaps this sphere
    /// is skipped, so spawning is never obstructed by a crate that happened to
    /// scatter onto the spawn point.
    Vec3 spawn_point{0.0f};
    /// Radius around spawn_point that must stay clear. The default player capsule
    /// is 0.35 m radius; 1.2 m leaves room to step out in any direction.
    f32 spawn_clearance_radius = 1.2f;
    /// Opt *out* of floor decor (the landing pad slab, loose debris).
    ///
    /// Default is on: the pad is a solid slab you can drive onto, and debris is a
    /// low kerb. Both used to be skipped as "decor", which meant the whole outpost
    /// came in two flavours of ghost - walk-through pad, walk-through rubble.
    /// The pad is deliberately thin (0.05 m half height) so it acts as a surface,
    /// not a step.
    bool include_floor_decor = true;
    /// Debris is a pebble field. Thin, low blocks would catch the character
    /// capsule, so it is collided but as a body on the Debris layer, which the
    /// layer filter already makes non-blocking for the player while still solid
    /// for vehicles and rays.
    bool debris_as_debris_layer = true;
    /// Lift every shape by this much. The outpost sits on a levelled pad whose
    /// recorded height can be a few centimetres off the terrain's actual surface
    /// after smoothing; without a small lift the flat pad legs sit fractionally
    /// below the ground and the player's capsule snags on their edges.
    f32 vertical_offset = 0.02f;
};

/// What actually got created, for tests and for the HUD.
struct OutpostColliderReport {
    u32 bodies_created = 0;
    u32 skipped_no_shape = 0;
    u32 skipped_floor_decor = 0;
    u32 skipped_spawn_clearance = 0;
    u32 skipped_unsupported_shape = 0;
    /// The bodies, in placement order. Owned by the PhysicsWorld; destroying the
    /// world destroys them.
    std::vector<BodyId> bodies;

    bool operator==(const OutpostColliderReport&) const = default;
};

/// Creates one static body per collidable placement.
///
/// Bodies are `BodyMotion::Static` + `CollisionLayer::Static`, so Jolt never puts
/// them in the active set: 50-odd extra bodies cost no per-step work, and the
/// heightfield terrain and the excavator both collide with them through the
/// existing layer filters.
///
/// Deterministic and idempotent: the same layout always yields the same body
/// count and order, which is what the tests assert.
OutpostColliderReport create_outpost_colliders(PhysicsWorld& physics, const Outpost& outpost,
                                               const OutpostColliderSettings& settings = {});

} // namespace aether::game
