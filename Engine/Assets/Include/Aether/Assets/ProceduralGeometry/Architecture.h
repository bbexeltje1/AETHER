#pragma once
// AETHER Engine -- procedural architecture generators.
//
// All generators are deterministic functions from parameters -> MeshData +
// collision description. They produce geometry in *asset space*, centred on the
// object origin, +Y up, +Z forward. A module is sized in metres.
//
// Visual style: low-poly industrial. Detail comes from vertex colour banding and
// silhouette (beams, ribbing, chamfered panels) rather than texture detail.

#include <Aether/Assets/MeshBuilder.h>

namespace aether::proc {

// ---------------------------------------------------------------------------
// Shared palette (linear RGBA). Kept here so every generator agrees on the look.
// ---------------------------------------------------------------------------
namespace palette {
inline constexpr Vec4 kHullGrey{0.62f, 0.66f, 0.70f, 1.0f};
inline constexpr Vec4 kDarkMetal{0.20f, 0.22f, 0.25f, 1.0f};
inline constexpr Vec4 kDeckPlate{0.34f, 0.36f, 0.39f, 1.0f};
inline constexpr Vec4 kWallPanel{0.55f, 0.57f, 0.60f, 1.0f};
inline constexpr Vec4 kWallLower{0.28f, 0.30f, 0.33f, 1.0f};
inline constexpr Vec4 kAccentCyan{0.20f, 0.85f, 0.95f, 1.0f};
inline constexpr Vec4 kAccentAmber{1.00f, 0.62f, 0.16f, 1.0f};
inline constexpr Vec4 kAccentRed{0.95f, 0.22f, 0.18f, 1.0f};
inline constexpr Vec4 kGlass{0.30f, 0.55f, 0.70f, 0.65f};
inline constexpr Vec4 kRock{0.42f, 0.38f, 0.36f, 1.0f};
inline constexpr Vec4 kRockDark{0.26f, 0.24f, 0.24f, 1.0f};
inline constexpr Vec4 kSand{0.66f, 0.55f, 0.40f, 1.0f};
inline constexpr Vec4 kCrate{0.58f, 0.44f, 0.22f, 1.0f};
inline constexpr Vec4 kCrateDark{0.36f, 0.26f, 0.13f, 1.0f};
inline constexpr Vec4 kBattery{0.18f, 0.34f, 0.30f, 1.0f};
inline constexpr Vec4 kSolarBlue{0.10f, 0.18f, 0.35f, 1.0f};
}  // namespace palette

// ---------------------------------------------------------------------------
// Parameters
// ---------------------------------------------------------------------------
/// One produced asset: render mesh, collision proxy, bounds and metadata.
struct GeneratedAsset {
    MeshData mesh;
    CollisionShapeDescription collision;
    f32 mass_kg = 1.0f;
    std::string name;
    /// Triangle budget for this category (validated by the asset tool / tests).
    u32 triangle_budget = 0;
};

struct WallParams {
    f32 width = 4.0f;        ///< X extent
    f32 height = 3.0f;       ///< Y extent
    f32 thickness = 0.18f;   ///< Z extent
    bool with_ribs = true;   ///< Vertical structural ribs every ~1 m.
    bool with_lower_band = true;
    bool with_window = false;
    f32 window_width = 1.6f;
    f32 window_height = 0.9f;
    f32 window_center_height = 1.8f;
    Vec4 upper_color = palette::kWallPanel;
    Vec4 lower_color = palette::kWallLower;
};

struct FloorParams {
    f32 width = 4.0f;
    f32 length = 4.0f;
    f32 thickness = 0.12f;
    u32 plate_rows = 2;      ///< Deck plating grid for visual break-up.
    u32 plate_columns = 2;
    Vec4 color = palette::kDeckPlate;
};

struct DoorParams {
    f32 width = 1.6f;
    f32 height = 2.4f;
    f32 frame_depth = 0.22f;
    f32 panel_thickness = 0.09f;
    bool split_centre = true;  ///< Two sliding leaves (sci-fi airlock look)
    bool powered_indicator = true;
    Vec4 frame_color = palette::kDarkMetal;
    Vec4 panel_color = palette::kWallPanel;
};

struct DoorLeafParams {
    f32 width = 0.78f;
    f32 height = 2.3f;
    f32 thickness = 0.08f;
    /// Which side the leaf slides toward: +1 or -1 along its local X.
    f32 slide_direction = 1.0f;
    Vec4 color = palette::kWallPanel;
};

struct CorridorParams {
    f32 length = 6.0f;
    f32 width = 2.4f;
    f32 height = 2.7f;
    f32 wall_thickness = 0.15f;
    f32 rib_spacing = 1.5f;
    bool light_strips = true;
};

struct PlatformParams {
    f32 width = 6.0f;
    f32 depth = 6.0f;
    f32 thickness = 0.3f;
    bool with_railing = false;
    f32 railing_height = 1.0f;
    Vec4 color = palette::kDeckPlate;
};

struct BeamParams {
    Vec3 start{0.0f};
    Vec3 end{1.0f, 0.0f, 0.0f};
    f32 cross_section = 0.14f;
    /// I-beam profile thickness as a fraction of the cross section.
    f32 web_ratio = 0.35f;
    Vec4 color = palette::kDarkMetal;
};

struct ModularSectionParams {
    f32 width = 4.0f;
    f32 height = 3.0f;
    f32 depth = 4.0f;
    bool open_front = true;
    bool with_ceiling = true;
    bool with_doorway = true;
    f32 doorway_width = 1.8f;
    f32 doorway_height = 2.35f;
};

struct StairsParams {
    f32 total_height = 2.4f;
    u32 step_count = 12;
    f32 step_depth = 0.28f;
    f32 width = 1.2f;
    Vec4 color = palette::kDeckPlate;
};

struct WindowParams {
    f32 width = 1.8f;
    f32 height = 1.1f;
    f32 frame_thickness = 0.08f;
    bool mullions = true;
    u32 mullion_count = 2;
};

struct IndustrialStructureParams {
    f32 width = 3.0f;
    f32 height = 6.0f;
    f32 depth = 3.0f;
    u32 bay_count = 3;
    bool with_stairs = true;
    bool with_pipes = true;
    u64 seed = 0x51EEDull;
};

// ---------------------------------------------------------------------------
// Architecture generators
// ---------------------------------------------------------------------------
GeneratedAsset generate_wall(const WallParams& params = {});
GeneratedAsset generate_floor(const FloorParams& params = {});
/// Static door frame + indicator: the leaves are separate moving assets.
GeneratedAsset generate_door_frame(const DoorParams& params = {});
/// A single moving door leaf, origin at its hinge/rest position centre.
GeneratedAsset generate_door_leaf(const DoorLeafParams& params = {});
GeneratedAsset generate_corridor(const CorridorParams& params = {});
GeneratedAsset generate_platform(const PlatformParams& params = {});
GeneratedAsset generate_beam(const BeamParams& params = {});
GeneratedAsset generate_modular_section(const ModularSectionParams& params = {});
GeneratedAsset generate_stairs(const StairsParams& params = {});
GeneratedAsset generate_window(const WindowParams& params = {});
GeneratedAsset generate_industrial_structure(const IndustrialStructureParams& params = {});

}  // namespace aether::proc
