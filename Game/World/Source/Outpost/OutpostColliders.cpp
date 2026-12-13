#include <Aether/Game/Outpost/OutpostColliders.h>

#include <algorithm>
#include <cmath>

namespace aether::game {
namespace {

/// Rough surface friction per prop kind. Only the player capsule and the
/// excavator's wheels ever touch these, so the value mostly decides whether a
/// wheel spins on a crate; the defaults were chosen to read "hard and grippy"
/// for structures and "loose" for rock piles.
f32 friction_for(PropKind kind) {
    switch (kind) {
        case PropKind::Ladder:
        case PropKind::Catwalk:
        case PropKind::LandingPad:
            return 0.85f;
        case PropKind::Rock:
            return 0.80f;
        case PropKind::Debris:
            return 0.55f;
        default:
            return 0.70f;
    }
}

bool overlaps_sphere(const OutpostPlacement& placement, const Vec3& point, f32 radius) {
    // Conservative test: bounding sphere of the prop's extents against the spawn
    // clearance. Being slightly too careful here only means one crate is not
    // solid; being wrong the other way blocks the player's spawn.
    const Vec3 centre = placement.transform.position + placement.collision.offset;
    const f32 extent = glm::length(placement.collision.half_extents) +
                       placement.collision.half_extents.y;
    return glm::distance(centre, point) <= radius + extent;
}

} // namespace

OutpostColliderReport create_outpost_colliders(PhysicsWorld& physics, const Outpost& outpost,
                                               const OutpostColliderSettings& settings) {
    OutpostColliderReport report;
    report.bodies.reserve(outpost.placements.size());

    for (const OutpostPlacement& placement : outpost.placements) {
        // Floor decor is excluded first, so the counters stay disjoint: a report
        // that counts one placement twice cannot be reconciled against the layout.
        if (!settings.include_floor_decor &&
            (placement.kind == PropKind::LandingPad || placement.kind == PropKind::Debris)) {
            ++report.skipped_floor_decor;
            continue;
        }
        if (placement.collision.kind == CollisionShapeKind::None) {
            ++report.skipped_no_shape;
            continue;
        }
        if (overlaps_sphere(placement, settings.spawn_point, settings.spawn_clearance_radius)) {
            ++report.skipped_spawn_clearance;
            continue;
        }

        BodyDefinition body;
        body.debug_name = std::string("outpost_") + to_string(placement.kind) + "_" +
                          std::to_string(placement.stable_id);
        body.motion = BodyMotion::Static;
        // Debris is collected with the same static pass, but on the Debris layer:
        // the layer pair filter makes Debris non-blocking against the player, so
        // pebbles do not snag the capsule, while vehicles, rays and the bucket
        // still collide with them.
        body.layer = (settings.debris_as_debris_layer && placement.kind == PropKind::Debris)
                         ? CollisionLayer::Debris
                         : CollisionLayer::Static;
        body.transform = placement.transform;
        body.transform.position.y += settings.vertical_offset;
        body.material.friction = friction_for(placement.kind);
        body.allow_sleep = true;

        const Vec3& extents = placement.collision.half_extents;
        const Vec3& offset = placement.collision.offset;
        switch (placement.collision.kind) {
            case CollisionShapeKind::Box:
                body.shape = CollisionShapeDescription::make_box(extents, offset);
                break;
            case CollisionShapeKind::Sphere:
                body.shape = CollisionShapeDescription::make_sphere(extents.x, offset);
                break;
            case CollisionShapeKind::Capsule:
                body.shape = CollisionShapeDescription::make_capsule(extents.x, extents.y, offset);
                break;
            case CollisionShapeKind::Cylinder:
                body.shape = CollisionShapeDescription::make_cylinder(extents.x, extents.y, offset);
                break;
            case CollisionShapeKind::Convex:
            case CollisionShapeKind::Compound:
                // No authored point cloud or child shapes exist for these yet.
                // Counting them keeps the omission visible instead of silently
                // producing an invisible wall later.
                ++report.skipped_unsupported_shape;
                continue;
            case CollisionShapeKind::None:
                continue;
        }

        std::string why_not;
        if (!body.shape.validate(&why_not)) {
            ++report.skipped_unsupported_shape;
            continue;
        }

        const BodyId created = physics.create_body(body);
        if (created == kInvalidBodyId) {
            ++report.skipped_unsupported_shape;
            continue;
        }
        report.bodies.push_back(created);
        ++report.bodies_created;
    }

    return report;
}

} // namespace aether::game
