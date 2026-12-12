#pragma once

#include <Aether/Game/Terrain/Terrain.h>
#include <Aether/Physics/PhysicsWorld.h>

#include <vector>

namespace aether::game {

/// Owns one mutable Jolt heightfield collider per terrain chunk. Call
/// synchronize_after_edits() between physics steps; Jolt shapes are cloned and
/// replaced to avoid mutating a shape concurrently with collision queries.
class TerrainPhysicsSync {
public:
    TerrainPhysicsSync(Terrain& terrain, PhysicsWorld& physics);
    ~TerrainPhysicsSync();
    TerrainPhysicsSync(const TerrainPhysicsSync&) = delete;
    TerrainPhysicsSync& operator=(const TerrainPhysicsSync&) = delete;

    /// Applies only heightfield sample rectangles dirtied since the last sync.
    u32 synchronize_after_edits();
    BodyId body_for_chunk(usize index) const;

private:
    Terrain& terrain_;
    PhysicsWorld& physics_;
    u32 sample_count_ = 0;
    std::vector<BodyId> bodies_;
};

} // namespace aether::game
