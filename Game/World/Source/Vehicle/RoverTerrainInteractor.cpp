#include <Aether/Game/Vehicle/RoverTerrainInteractor.h>

#include <algorithm>
#include <cmath>

namespace aether::game {
namespace {

f32 finite_clamp(f32 value, f32 fallback, f32 min_value, f32 max_value) {
    return std::isfinite(value) ? std::clamp(value, min_value, max_value) : fallback;
}

} // namespace

RoverTerrainInteractor::RoverTerrainInteractor(
    Terrain& terrain, const RoverTerrainInteractionSettings& settings)
    : terrain_(terrain), settings_(settings) {
    settings_.track_width_m = finite_clamp(settings.track_width_m, 0.34f, 0.05f, 5.0f);
    settings_.track_spacing_m = finite_clamp(settings.track_spacing_m, 0.5f, 0.05f, 10.0f);
    settings_.reference_wheel_load_n =
        finite_clamp(settings.reference_wheel_load_n, 2200.0f, 1.0f, 100000.0f);
    settings_.max_track_depth_m = finite_clamp(settings.max_track_depth_m, 0.035f, 0.0001f, 0.2f);
    settings_.nominal_track_depth_m =
        finite_clamp(settings.nominal_track_depth_m, 0.004f, 0.0f, settings_.max_track_depth_m);
    settings_.slip_depth_gain = finite_clamp(settings.slip_depth_gain, 0.5f, 0.0f, 3.0f);
}

RoverTerrainUpdate RoverTerrainInteractor::update(const Vehicle& vehicle,
                                                   f32 fixed_delta_seconds) {
    return update(vehicle.wheel_states(), fixed_delta_seconds);
}

RoverTerrainUpdate RoverTerrainInteractor::update(
    const std::array<VehicleWheelState, 4>& wheels, f32 fixed_delta_seconds) {
    RoverTerrainUpdate update_result;
    if (!(fixed_delta_seconds > 0.0f) || !std::isfinite(fixed_delta_seconds)) return update_result;

    for (usize index = 0; index < paths_.size(); ++index) {
        WheelPath& path = paths_[index];
        const VehicleWheelState& wheel = wheels[index];
        if (!wheel.in_contact || !std::isfinite(wheel.contact_position.x) ||
            !std::isfinite(wheel.contact_position.y) || !std::isfinite(wheel.contact_position.z)) {
            // Do not bridge a rut across a jump or a missing contact interval.
            path = WheelPath{};
            continue;
        }

        if (!path.has_contact_history) {
            path.segment_start = wheel.contact_position;
            path.last_observed = wheel.contact_position;
            path.has_contact_history = true;
            continue;
        }

        const f32 travelled = glm::distance(
            Vec2(path.last_observed.x, path.last_observed.z),
            Vec2(wheel.contact_position.x, wheel.contact_position.z));
        path.accumulated_distance += travelled;
        path.last_observed = wheel.contact_position;
        if (path.accumulated_distance < settings_.track_spacing_m) continue;

        const f32 segment_length = glm::distance(
            Vec2(path.segment_start.x, path.segment_start.z),
            Vec2(wheel.contact_position.x, wheel.contact_position.z));
        if (segment_length >= settings_.track_spacing_m * 0.5f) {
            // Wheel load in Newtons. This used to be Jolt's suspension lambda
            // divided by dt, which is a per-unit-mass impulse coefficient, not a
            // force: it read ~8000 N per wheel on a 900 kg machine (32 kN total,
            // four times what gravity produces). Because the depth was then
            // clamped to max_track_depth_m it never showed up as a bug, it just
            // meant every rut was pinned at the clamp.
            const f32 normal_force = std::isfinite(wheel.normal_force_newtons)
                                         ? std::max(0.0f, wheel.normal_force_newtons)
                                         : 0.0f;
            const f32 load_scale = std::clamp(
                normal_force / settings_.reference_wheel_load_n, 0.0f, 2.0f);
            const f32 slip = std::isfinite(wheel.longitudinal_slip)
                                 ? std::clamp(std::abs(wheel.longitudinal_slip), 0.0f, 3.0f)
                                 : 0.0f;
            const f32 depth = std::clamp(
                settings_.nominal_track_depth_m * load_scale *
                    (1.0f + settings_.slip_depth_gain * slip),
                0.0f, settings_.max_track_depth_m);
            if (depth > 0.0f) {
                const TerrainEditResult edit = terrain_.vehicle_track(
                    path.segment_start, wheel.contact_position, settings_.track_width_m, depth);
                if (edit.applied) {
                    ++update_result.track_segments;
                    update_result.material_volume_moved += edit.volume_moved;
                }
            }
        }
        path.segment_start = wheel.contact_position;
        path.accumulated_distance = 0.0f;
    }
    return update_result;
}

void RoverTerrainInteractor::reset() {
    paths_ = {};
}

} // namespace aether::game
