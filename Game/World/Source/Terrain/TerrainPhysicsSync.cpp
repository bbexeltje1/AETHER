#include <Aether/Game/Terrain/TerrainPhysicsSync.h>

#include <algorithm>

namespace aether::game {
namespace {

std::vector<f32> chunk_samples(const TerrainChunk& chunk, u32 count) {
    std::vector<f32> samples(static_cast<usize>(count) * count);
    const u32 resolution = chunk.resolution();
    for (u32 z = 0; z < count; ++z) {
        for (u32 x = 0; x < count; ++x) {
            samples[static_cast<usize>(z) * count + x] =
                chunk.height_at(std::min(x, resolution), std::min(z, resolution));
        }
    }
    return samples;
}

} // namespace

TerrainPhysicsSync::TerrainPhysicsSync(Terrain& terrain, PhysicsWorld& physics)
    : terrain_(terrain), physics_(physics), sample_count_(terrain.settings().chunk_resolution + 2) {
    // Jolt's heightfield mutable blocks require even sample starts and extents.
    // The extra final sample duplicates the heightfield edge for a block-aligned update.
    bodies_.reserve(terrain_.chunk_count());
    for (usize i = 0; i < terrain_.chunk_count(); ++i) {
        const TerrainChunk& chunk = terrain_.chunk(i);
        const Vec3 origin(static_cast<f32>(chunk.chunk_x()) * terrain_.settings().chunk_size(),
                          0.0f,
                          static_cast<f32>(chunk.chunk_z()) * terrain_.settings().chunk_size());
        bodies_.push_back(physics_.create_heightfield(
            "terrain_chunk_" + std::to_string(chunk.id()),
            chunk_samples(chunk, sample_count_), sample_count_,
            terrain_.settings().cell_size, origin));
        terrain_.chunk(i).clear_height_dirty();
    }
}

TerrainPhysicsSync::~TerrainPhysicsSync() {
    for (BodyId body : bodies_) {
        if (body != kInvalidBodyId && physics_.is_valid(body)) physics_.destroy_body(body);
    }
}

u32 TerrainPhysicsSync::synchronize_after_edits() {
    u32 updated = 0;
    for (usize i = 0; i < terrain_.chunk_count(); ++i) {
        TerrainChunk& chunk = terrain_.chunk(i);
        const TerrainSampleBounds bounds = chunk.height_dirty_bounds();
        if (!bounds.valid || i >= bodies_.size() || bodies_[i] == kInvalidBodyId) continue;
        const u32 start_x = bounds.min_x & ~1u;
        const u32 start_z = bounds.min_z & ~1u;
        const u32 end_x = std::min(sample_count_, (bounds.max_x + 2u) & ~1u);
        const u32 end_z = std::min(sample_count_, (bounds.max_z + 2u) & ~1u);
        const u32 width = end_x - start_x;
        const u32 height = end_z - start_z;
        std::vector<f32> patch(static_cast<usize>(width) * height);
        for (u32 z = 0; z < height; ++z) {
            for (u32 x = 0; x < width; ++x) {
                patch[static_cast<usize>(z) * width + x] =
                    chunk.height_at(std::min(start_x + x, chunk.resolution()),
                                    std::min(start_z + z, chunk.resolution()));
            }
        }
        if (physics_.update_heightfield(bodies_[i], start_x, start_z, width, height, patch)) {
            chunk.clear_height_dirty();
            ++updated;
        }
    }
    return updated;
}

BodyId TerrainPhysicsSync::body_for_chunk(usize index) const {
    return index < bodies_.size() ? bodies_[index] : kInvalidBodyId;
}

} // namespace aether::game
