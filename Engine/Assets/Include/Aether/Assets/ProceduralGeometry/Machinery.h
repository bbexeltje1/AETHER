#pragma once
// AETHER Engine -- procedural machinery generators.
//
// Machines are built from a small set of recognisable volumes: a base skid, a
// housing, a service panel with indicator lamps, plus function-specific parts.
// The player must recognise "generator" or "battery" at a glance, which is a
// silhouette problem first and a detail problem second.

#include <Aether/Assets/ProceduralGeometry/Architecture.h>

namespace aether::proc {

struct GeneratorParams {
    f32 width = 1.6f;
    f32 height = 1.1f;
    f32 depth = 1.0f;
    bool with_fuel_tank = true;
    bool with_cooling_fins = true;
    bool with_exhaust = true;
    u64 seed = 0x1337ull;
};

struct BatteryParams {
    f32 width = 0.9f;
    f32 height = 0.7f;
    f32 depth = 0.6f;
    /// Portable power cells get a carry handle and a smaller silhouette.
    bool portable = true;
    u32 charge_indicator_bars = 4;
};

struct StorageUnitParams {
    f32 width = 0.8f;
    f32 height = 1.9f;
    f32 depth = 0.5f;
    u32 shelf_count = 4;
    bool with_drawers = true;
};

struct PanelParams {
    f32 width = 1.1f;
    f32 height = 0.8f;
    f32 depth = 0.18f;
    u32 screen_count = 1;
    u32 button_rows = 2;
    u32 buttons_per_row = 4;
};

struct PipeParams {
    f32 length = 4.0f;
    f32 radius = 0.09f;
    u32 segments = 10;
    u32 flange_count = 2;
    Vec4 color{0.45f, 0.47f, 0.50f, 1.0f};
};

struct CableParams {
    /// Number of visual segments along the cable (sag is approximated).
    u32 segments = 12;
    f32 radius = 0.022f;
    f32 sag = 0.25f;
    Vec4 color{0.12f, 0.12f, 0.14f, 1.0f};
};

struct HousingParams {
    f32 width = 1.2f;
    f32 height = 1.2f;
    f32 depth = 1.2f;
    bool with_vent_grill = true;
    bool with_access_hatch = true;
};

struct RoboticArmParams {
    f32 base_height = 0.4f;
    f32 upper_arm_length = 1.2f;
    f32 forearm_length = 0.95f;
    f32 joint_radius = 0.12f;
    f32 arm_thickness = 0.13f;
    /// Joint angles in radians: yaw at base, shoulder pitch, elbow pitch.
    f32 yaw = 0.0f;
    f32 shoulder_pitch = 0.6f;
    f32 elbow_pitch = -1.0f;
};

struct TerminalParams {
    f32 width = 0.7f;
    f32 height = 1.15f;
    f32 depth = 0.45f;
    f32 screen_tilt_degrees = 12.0f;
    bool with_keyboard = true;
};

struct SolarPanelParams {
    f32 width = 3.0f;
    f32 height = 0.06f;
    f32 depth = 1.8f;
    u32 cell_columns = 6;
    u32 cell_rows = 4;
    f32 mast_height = 1.4f;
};

GeneratedAsset generate_generator(const GeneratorParams& params = {});
GeneratedAsset generate_battery(const BatteryParams& params = {});
GeneratedAsset generate_storage_unit(const StorageUnitParams& params = {});
GeneratedAsset generate_industrial_panel(const PanelParams& params = {});
GeneratedAsset generate_pipe(const PipeParams& params = {});
/// Static cable as a sagging tube between two local points. Runtime cable
/// physics replaces this with a strand simulation; the generator provides the
/// deterministic rest shape and the low-detail distant version.
GeneratedAsset generate_cable(const Vec3& start, const Vec3& end, const CableParams& params = {});
GeneratedAsset generate_machine_housing(const HousingParams& params = {});
/// Robotic arm split into a base and an articulated arm mesh. The arm mesh is in
/// its own local space so a physics joint can drive each segment.
GeneratedAsset generate_robotic_arm_base(const RoboticArmParams& params = {});
GeneratedAsset generate_robotic_arm_link(u32 link_index, const RoboticArmParams& params = {});
GeneratedAsset generate_terminal(const TerminalParams& params = {});
GeneratedAsset generate_solar_panel(const SolarPanelParams& params = {});

}  // namespace aether::proc
