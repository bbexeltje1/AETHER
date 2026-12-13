#include <Aether/Game/Terrain/DigScoopDumpLoop.h>

#include <algorithm>
#include <cmath>

namespace aether::game {

DigScoopDumpLoop::DigScoopDumpLoop(Terrain& terrain, f32 bucket_capacity_m3)
    : terrain_(terrain) {
    payload_.capacity_volume = std::isfinite(bucket_capacity_m3)
                                  ? std::clamp(bucket_capacity_m3, 0.01f, 100.0f)
                                  : 0.75f;
}

DigOperationResult DigScoopDumpLoop::scoop(const Vec3& cutting_edge, f32 radius, f32 depth) {
    DigOperationResult result;
    if (payload_.current_fill_volume >= payload_.capacity_volume || !(radius > 0.0f) ||
        !(depth > 0.0f) || !std::isfinite(radius) || !std::isfinite(depth)) return result;
    result.material = terrain_.material_at_world(cutting_edge.x, cutting_edge.z);
    const TerrainMaterialProperties properties = material_properties(result.material);
    const f32 available = payload_.capacity_volume - payload_.current_fill_volume;
    // Cut one shallow bite at a time; excess excavation stays in the terrain's
    // loose pool rather than disappearing when the bucket is near full.
    // The terrain heightfield stores vertex samples, not continuous voxels. A
    // brush smaller than the half-cell diagonal can land between all vertices
    // and remove nothing. Expand only to the smallest guaranteed sample footprint;
    // this keeps the cut bounded by the tool while making it independent of the
    // bucket's sub-cell position.
    const f32 sample_coverage_radius =
        terrain_.settings().cell_size * 0.72f;
    const f32 effective_radius = std::max(radius, sample_coverage_radius);
    const TerrainEditResult cut = terrain_.dig(cutting_edge, effective_radius, depth);
    result.excavated_volume = cut.volume_moved;
    result.transferred_to_bucket = terrain_.extract_loose_volume(
        cutting_edge, effective_radius, std::min(available, cut.volume_moved));
    result.resistive_force_newtons = properties.shear_strength_pa *
        (2.0f * radius * std::max(0.01f, std::min(depth, 0.25f))) * 0.08f;
    if (result.transferred_to_bucket > 0.0f) {
        if (payload_.current_fill_volume <= 1e-6f) payload_.material = result.material;
        payload_.current_fill_volume += result.transferred_to_bucket;
    }
    return result;
}

BucketPayload DigScoopDumpLoop::release_payload() {
    const BucketPayload released = payload_;
    payload_.current_fill_volume = 0.0f;
    return released;
}

BucketPayload DigScoopDumpLoop::take_payload(f32 volume) {
    BucketPayload taken = payload_;
    const f32 requested = std::isfinite(volume) ? std::max(0.0f, volume) : 0.0f;
    taken.current_fill_volume = std::min(payload_.current_fill_volume, requested);
    payload_.current_fill_volume = std::max(0.0f,
        payload_.current_fill_volume - taken.current_fill_volume);
    return taken;
}

f32 DigScoopDumpLoop::restore_payload(f32 volume, TerrainMaterial material) {
    if (!std::isfinite(volume) || volume <= 0.0f) return 0.0f;
    const f32 restored = std::min(volume, payload_.capacity_volume - payload_.current_fill_volume);
    if (restored > 0.0f) {
        if (payload_.current_fill_volume <= 1e-6f) payload_.material = material;
        payload_.current_fill_volume += restored;
    }
    return restored;
}

TerrainEditResult DigScoopDumpLoop::dump(const Vec3& pile_center, f32 radius,
                                          f32 bucket_tilt_degrees) {
    TerrainEditResult result;
    if (payload_.current_fill_volume <= 1e-6f || !std::isfinite(bucket_tilt_degrees) ||
        bucket_tilt_degrees < material_properties(payload_.material).angle_of_repose_degrees) {
        return result;
    }
    result = terrain_.deposit_payload(pile_center, radius, payload_.current_fill_volume,
                                      payload_.material);
    payload_.current_fill_volume = std::max(0.0f,
        payload_.current_fill_volume - result.volume_moved);
    return result;
}

} // namespace aether::game
