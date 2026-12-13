#pragma once

#include <Aether/Game/Terrain/Terrain.h>
#include <Aether/Physics/Vehicle.h>

#include <array>

namespace aether::game {

struct RoverTerrainInteractionSettings {
    /// Rut width. Wide enough to cover two 0.5 m heightfield cells, so the rut
    /// survives rasterisation instead of falling between vertices.
    f32 track_width_m = 0.55f;
    /// Distance between rut segments. Must be smaller than a heightfield cell or
    /// the ruts come out as a dotted line instead of a track.
    f32 track_spacing_m = 0.25f;
    f32 reference_wheel_load_n = 2200.0f;
    // A loaded wheel on loose ground presses a few centimetres. The old 0.004 m
    // nominal depth was invisible on any surface, and 0.035 m maximum meant the
    // route was pinned at the clamp rather than following wheel load.
    f32 nominal_track_depth_m = 0.012f;
    f32 max_track_depth_m = 0.03f;
    f32 slip_depth_gain = 0.5f;
};

struct RoverTerrainUpdate {
    u32 track_segments = 0;
    f32 material_volume_moved = 0.0f;
};

/// Transfers wheel contact/slip telemetry into persistent heightfield tracks.
/// Edits mark Terrain chunks dirty; mesh/collision rebuilding remains the
/// caller's responsibility and is deliberately not performed every physics tick.
class RoverTerrainInteractor {
public:
    explicit RoverTerrainInteractor(Terrain& terrain,
                                   const RoverTerrainInteractionSettings& settings = {});

    RoverTerrainInteractor(const RoverTerrainInteractor&) = delete;
    RoverTerrainInteractor& operator=(const RoverTerrainInteractor&) = delete;

    RoverTerrainUpdate update(const Vehicle& vehicle, f32 fixed_delta_seconds);
    RoverTerrainUpdate update(const std::array<VehicleWheelState, 4>& wheels,
                             f32 fixed_delta_seconds);
    void reset();

private:
    struct WheelPath {
        Vec3 segment_start{0.0f};
        Vec3 last_observed{0.0f};
        f32 accumulated_distance = 0.0f;
        bool has_contact_history = false;
    };

    Terrain& terrain_;
    RoverTerrainInteractionSettings settings_;
    std::array<WheelPath, 4> paths_{};
};

} // namespace aether::game
