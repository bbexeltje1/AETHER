#pragma once
// AETHER Engine -- scene renderer: turns simulation state into an image.
//
// This layer knows about *meshes, terrain and weather values*, never about
// gameplay rules. The game feeds it a camera and a list of instances; it feeds
// the fog settings from the weather simulation so dust storms actually reduce
// visibility in the rendered frame, not just in a number somewhere.

#include <Aether/Core/Math.h>
#include <Aether/Renderer/Renderer.h>

#include <memory>
#include <string>
#include <vector>

namespace aether::render {

/// A mesh kept alive by the scene (uploaded once in a GPU backend; stored as a
/// CPU copy here). Instances reference meshes by handle.
using MeshHandle = u32;
inline constexpr MeshHandle kInvalidMesh = 0;

/// One drawable placed in the world.
///
/// `transform` is always the local/render-space transform. For planetary-scale
/// content, set `position_world_m` + `use_world_position` and leave the
/// transform translation at zero; the renderer performs the camera-relative
/// subtraction in double.
struct SceneInstance {
    MeshHandle mesh = kInvalidMesh;
    Transform transform;
    Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
    DVec3 position_world_m{0.0};
    bool use_world_position = false;
};

/// A terrain chunk ready to draw: chunk-local mesh plus its world origin.
struct TerrainDraw {
    MeshHandle mesh = kInvalidMesh;
    Transform transform;  ///< translation to the chunk's world origin
    Aabb world_bounds;
    DVec3 position_world_m{0.0};
    bool use_world_position = false;
};

struct AtmosphereSettings {
    /// Multiplier applied to the fog density reported by the weather simulation.
    f32 fog_scale = 1.0f;
    /// Base fog even in clear weather: the moon has a thin but dusty atmosphere.
    f32 clear_fog_density = 0.00035f;
    /// Fog colour, usually a dusty warm grey-brown.
    Vec3 fog_color{0.66f, 0.57f, 0.46f};
    /// How quickly fog thins with altitude.
    f32 height_falloff = 0.02f;
    f32 reference_height = 0.0f;
    f32 exposure = 1.15f;
    SkyLighting sky;
};

struct FrameResult {
    RenderStats stats;
    u32 instances_drawn = 0;
    u32 instances_culled = 0;
    u32 terrain_chunks_drawn = 0;
    f32 fog_density_applied = 0.0f;
    f32 visibility_meters = 0.0f;
};

/// Owns mesh handles and a render device; composes a frame from world state.
class SceneRenderer {
public:
    SceneRenderer();
    ~SceneRenderer();

    bool initialize(const RenderSettings& settings, std::string* error);
    void shutdown();

    /// Registers a mesh and returns a handle. The mesh is copied, so callers may
    /// free their own copy immediately (a GPU backend would upload and release).
    MeshHandle add_mesh(const MeshData& mesh);

    /// Replaces an existing mesh in place, keeping its handle.
    ///
    /// Terrain that the player digs is rebuilt every time the bucket cuts, and
    /// `add_mesh` only ever appends: re-adding a chunk each frame leaked a mesh
    /// per frame and grew without bound over a play session. Updating keeps the
    /// handle stable, so the scene instance that references the chunk stays
    /// valid and nothing accumulates. Returns false for an unknown handle.
    bool update_mesh(MeshHandle handle, const MeshData& mesh);

    const MeshData* mesh(MeshHandle handle) const;
    usize mesh_count() const;

    RenderDevice& device() { return *device_; }
    const RenderDevice& device() const { return *device_; }

    /// Renders one frame.
    ///   camera          view/projection source
    ///   instances       placed meshes
    ///   terrain         terrain chunks (drawn with the same lighting)
    ///   weather_fog     0..1 dust density from the world simulation
    ///   sun_elevation   0..1 daylight factor; below ~0.05 the scene goes night
    FrameResult render_frame(const CameraParams& camera,
                             const std::vector<SceneInstance>& instances,
                             const std::vector<TerrainDraw>& terrain,
                             const AtmosphereSettings& atmosphere, f32 weather_fog,
                             f32 sun_elevation);

    const Framebuffer& framebuffer() const { return device_->framebuffer(); }

    /// Convenience: writes the last frame to a PNG file.
    bool save_frame_png(const std::string& path, std::string* error = nullptr) const;

    /// Debug: draws a box outline in the next frame (collision proxies, bounds).
    void debug_box(const Aabb& box, const Vec4& color);
    /// Debug: draws a world-space grid at a given height (editor orientation aid).
    void debug_grid(f32 height, f32 extent, f32 spacing, const Vec4& color);

    const AtmosphereSettings& atmosphere() const { return atmosphere_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::unique_ptr<RenderDevice> device_;
    AtmosphereSettings atmosphere_;
};

/// Maps 0..1 dust density to a fog density in 1/metres. Exposed for tests: the
/// mapping is a gameplay-visible rule (a storm must actually hide the outpost).
f32 fog_density_for_weather(f32 dust_density, f32 clear_fog_density, f32 fog_scale);

/// Maps a 0..1 daylight factor to a sun intensity, so night frames are dark
/// without needing a separate lighting path.
f32 sun_intensity_for_daylight(f32 daylight);

/// Maps a 0..1 daylight factor to a sky colour: warm at the horizon, cold at noon,
/// deep blue at night.
Vec3 sky_color_for_daylight(f32 daylight);

}  // namespace aether::render
