#include <Aether/Game/Terrain/Terrain.h>

#include <algorithm>
#include <cmath>

namespace aether::game {
namespace {
f32 chunk_origin_x(const TerrainChunk& chunk, f32 cell_size) {
    return static_cast<f32>(chunk.chunk_x() * chunk.resolution()) * cell_size;
}
f32 chunk_origin_z(const TerrainChunk& chunk, f32 cell_size) {
    return static_cast<f32>(chunk.chunk_z() * chunk.resolution()) * cell_size;
}
}

f32 Terrain::extract_loose_volume(const Vec3& center, f32 radius, f32 requested_volume) {
    if (!contains(center.x, center.z) || !(radius > 0.0f) || !(requested_volume > 0.0f) ||
        !std::isfinite(requested_volume)) return 0.0f;
    struct Candidate { TerrainChunk* chunk; f32 distance_squared; };
    std::vector<Candidate> candidates;
    for (TerrainChunk& chunk : chunks_) {
        const f32 origin_x = chunk_origin_x(chunk, settings_.cell_size);
        const f32 origin_z = chunk_origin_z(chunk, settings_.cell_size);
        const f32 size = settings_.chunk_size();
        const f32 closest_x = std::clamp(center.x, origin_x, origin_x + size);
        const f32 closest_z = std::clamp(center.z, origin_z, origin_z + size);
        const f32 distance_squared = glm::dot(Vec2(center.x - closest_x, center.z - closest_z), Vec2(center.x - closest_x, center.z - closest_z));
        if (distance_squared <= radius * radius && chunk.loose_volume() > 0.0f)
            candidates.push_back({&chunk, distance_squared});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.distance_squared < b.distance_squared;
    });
    f32 remaining = requested_volume;
    for (Candidate& candidate : candidates) {
        const f32 removed = std::min(remaining, candidate.chunk->loose_volume());
        candidate.chunk->set_loose_volume(candidate.chunk->loose_volume() - removed);
        remaining -= removed;
        if (remaining <= 1e-6f) break;
    }
    return requested_volume - remaining;
}

TerrainEditResult Terrain::deposit_payload(const Vec3& center, f32 radius,
                                           f32 requested_volume, TerrainMaterial material) {
    TerrainEditResult result;
    if (!contains(center.x, center.z) || !(radius > 0.0f) || !(requested_volume > 0.0f) ||
        !std::isfinite(requested_volume)) return result;
    const f32 cell_area = settings_.cell_size * settings_.cell_size;
    f32 remaining = requested_volume;
    // Distribute by smooth radial weight. Repeated passes let high cells saturate
    // at max_height without losing the remaining payload.
    for (u32 pass = 0; pass < 32 && remaining > 1e-6f; ++pass) {
        f32 total_weight = 0.0f;
        for (const TerrainChunk& chunk : chunks_) {
            const f32 ox = chunk_origin_x(chunk, settings_.cell_size);
            const f32 oz = chunk_origin_z(chunk, settings_.cell_size);
            for (u32 z = 0; z <= chunk.resolution(); ++z) for (u32 x = 0; x <= chunk.resolution(); ++x) {
                const f32 wx = ox + static_cast<f32>(x) * settings_.cell_size;
                const f32 wz = oz + static_cast<f32>(z) * settings_.cell_size;
                const f32 d = glm::distance(Vec2(wx, wz), Vec2(center.x, center.z));
                if (d <= radius && chunk.height_at(x, z) < settings_.max_height - 1e-6f)
                    total_weight += 1.0f - (d / radius) * (d / radius);
            }
        }
        if (total_weight <= 0.0f) break;
        const f32 volume_this_pass = remaining;
        f32 moved_this_pass = 0.0f;
        for (TerrainChunk& chunk : chunks_) {
            const f32 ox = chunk_origin_x(chunk, settings_.cell_size);
            const f32 oz = chunk_origin_z(chunk, settings_.cell_size);
            for (u32 z = 0; z <= chunk.resolution(); ++z) for (u32 x = 0; x <= chunk.resolution(); ++x) {
                const f32 wx = ox + static_cast<f32>(x) * settings_.cell_size;
                const f32 wz = oz + static_cast<f32>(z) * settings_.cell_size;
                const f32 d = glm::distance(Vec2(wx, wz), Vec2(center.x, center.z));
                if (d > radius) continue;
                const f32 weight = 1.0f - (d / radius) * (d / radius);
                const f32 old_height = chunk.height_at(x, z);
                if (weight <= 0.0f || old_height >= settings_.max_height - 1e-6f) continue;
                const f32 requested_height = volume_this_pass * weight / total_weight / cell_area;
                const f32 new_height = std::min(settings_.max_height, old_height + requested_height);
                const f32 moved = (new_height - old_height) * cell_area;
                if (moved <= 0.0f) continue;
                chunk.set_height_at(x, z, new_height);
                if (x < chunk.resolution() && z < chunk.resolution())
                    chunk.set_material_at(x, z, material);
                moved_this_pass += moved;
                ++result.chunks_touched;
            }
        }
        if (moved_this_pass <= 1e-7f) break;
        result.volume_moved += moved_this_pass;
        remaining = std::max(0.0f, remaining - moved_this_pass);
    }
    result.applied = result.volume_moved > 0.0f;
    result.dominant_material = material;
    return result;
}

} // namespace aether::game
