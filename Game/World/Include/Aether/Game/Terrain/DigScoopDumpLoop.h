#pragma once

#include <Aether/Game/Terrain/Terrain.h>

namespace aether::game {

struct BucketPayload {
    f32 current_fill_volume = 0.0f;
    f32 capacity_volume = 1.0f;
    TerrainMaterial material = TerrainMaterial::LooseGround;
};

struct DigOperationResult {
    f32 excavated_volume = 0.0f;
    f32 transferred_to_bucket = 0.0f;
    f32 resistive_force_newtons = 0.0f;
    TerrainMaterial material = TerrainMaterial::LooseGround;
};

/// Conservative three-state material transfer helper. The caller owns tool
/// motion/physics and supplies the bucket's current world tilt for dumping.
class DigScoopDumpLoop {
public:
    explicit DigScoopDumpLoop(Terrain& terrain, f32 bucket_capacity_m3 = 0.75f);
    DigOperationResult scoop(const Vec3& cutting_edge, f32 radius, f32 depth);
    TerrainEditResult dump(const Vec3& pile_center, f32 radius, f32 bucket_tilt_degrees);
    const BucketPayload& payload() const { return payload_; }
    BucketPayload release_payload();
    /// Removes up to volume from the bucket while preserving its material.
    BucketPayload take_payload(f32 volume);
    f32 restore_payload(f32 volume, TerrainMaterial material);
    void clear_payload() { payload_.current_fill_volume = 0.0f; }

private:
    Terrain& terrain_;
    BucketPayload payload_;
};

} // namespace aether::game
