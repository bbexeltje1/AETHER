#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace aether::render {

struct VulkanFrameStats {
    const char* gpu_name = "unknown";
    float frame_time_ms = 0.0f;
    float frames_per_second = 0.0f;
    std::vector<std::uint64_t> uploaded_terrain_patch_ids;
};

struct VulkanTerrainVertex {
    std::array<float, 3> position_local_m{};
    std::array<float, 3> normal{};
    std::array<float, 3> direction{};
    float normalized_height = 0.0f;
    /// Linear RGBA biome tint sampled on the CPU from the same direction as the
    /// height. Interpolating it per vertex avoids material rebinds.
    std::array<float, 4> albedo{0.12f, 0.24f, 0.17f, 1.0f};
    float roughness = 0.9f;
    /// 1 = water, 0 = land. Interpolates across shorelines.
    float water = 0.0f;
    /// Displacement toward the parent LOD's coarser surface, in metres, in body
    /// space. The vertex shader applies `morph_weight * morph_offset_m`; keeping
    /// the target in the vertex avoids a second height evaluation on the GPU.
    std::array<float, 3> morph_offset_m{};
    /// Surface normal at the parent LOD's coarser sampling scale, in body space.
    /// The fragment shader lerps `normal` toward this by the morph weight so a LOD
    /// transition changes geometry without popping the lighting.
    std::array<float, 3> parent_normal{0.0f, 0.0f, 1.0f};
};

/// Resolved double-precision transform of one celestial body for this frame.
/// Patches reference a body by id, so a planet can rotate and a moon can orbit
/// without re-uploading vertex buffers.
struct VulkanCelestialTransform {
    std::uint64_t id = 0;
    std::array<double, 3> position_world_m{};
    /// Rotation as (x, y, z, w); identity is (0, 0, 0, 1).
    std::array<double, 4> rotation_xyzw{0.0, 0.0, 0.0, 1.0};
    double radius_m = 0.0;
    double relief_m = 0.0;
};

struct VulkanTerrainPatch {
    std::uint64_t id = 0;
    std::vector<VulkanTerrainVertex> vertices;
    std::vector<std::uint32_t> indices;
    /// Patch centre in body-local space. The body transform is applied at draw
    /// time, so rotation costs one quaternion push constant, not a vertex
    /// re-upload.
    std::array<double, 3> origin_body_m{};
    std::uint64_t body_id = 0;
    /// Geomorph weight in [0, 1]: 1 draws the parent's coarse shape, 0 the full
    /// detail. The app recomputes this per frame; see `patch_morph_weight`.
    float morph_weight = 0.0f;
};

struct VulkanCameraState {
    std::array<double, 3> position_world_m{};
    float yaw_radians = 0.0f;
    float pitch_radians = 0.0f;
    /// Unit up vector for the view matrix. Defaults to world +Y, which is what a
    /// flying camera over a planet's north pole sees anyway.
    ///
    /// A shell mode does not set this, because on the surface of a planet `up` is
    /// radial and rotates as the player walks: hard-coding world +Y rolls the
    /// horizon by up to 90 degrees and pitches the view into the ground on the far
    /// side of the body. Walk mode sets it to the local surface normal, and the
    /// renderer builds its view matrix from this instead of from yaw/pitch alone.
    std::array<double, 3> up_world{0.0, 1.0, 0.0};
};

struct VulkanTerrainScene {
    std::vector<VulkanTerrainPatch> patches; // newly generated patches to upload
    std::vector<std::uint64_t> visible_patch_ids;
    /// Current transforms of every body that owns a patch this frame.
    std::vector<VulkanCelestialTransform> bodies;
    /// Unit direction from the active body toward the star, in world space.
    std::array<double, 3> sun_direction_world{0.0, 0.0, -1.0};
    float sun_angular_radius_rad = 0.00465f;  ///< ~0.266 degrees (the Sun).
    std::array<float, 3> sun_color{1.0f, 0.96f, 0.90f};
    float sun_intensity = 3.0f;
    VulkanCameraState camera;
    /// When true, the engine copies `camera` back into its authoritative camera
    /// state after the game callback. Used by body-anchored cameras; leave false
    /// for input-driven cameras that the engine already owns.
    bool override_camera = false;
    /// When true, the app drives the camera and the engine's free-fly WASD/QE
    /// controller is disabled for the frame. Set this whenever the app applies its
    /// own movement, or both controllers act on the same camera and the two
    /// velocities add.
    bool app_owns_camera = false;
    float camera_distance_m = 0.0f;
    /// Explicit far plane for the projection. When non-zero the app owns it, which
    /// is what walking needs: the app culls patches past this distance, so the
    /// projection has to clip at exactly the same place or a culled patch leaves a
    /// hole where geometry inside the frustum was skipped. Zero keeps the engine's
    /// own altitude-derived policy.
    float camera_far_m = 0.0f;
    float planet_radius_m = 0.0f;
    float relief_m = 0.0f;
    /// Body-local camera clearance policy. When set, the engine keeps the camera
    /// at least `camera_minimum_clearance_m` above the *sampled* surface instead
    /// of the worst-case relief bound, so valleys can be entered. The sampler is
    /// supplied by the app because only it owns the terrain recipe.
    bool clamp_to_surface = false;
    double camera_minimum_clearance_m = 2.0;
    /// Samples the surface of `body_id` at a body-local direction. The body id is
    /// passed explicitly: the engine clamps against whichever body is nearest, and
    /// a planet's recipe must never be used for its moon.
    std::function<bool(std::uint64_t body_id, const std::array<double, 3>& body_relative_m,
                       double& height_m)>
        sample_surface_height;
};

/// Runs the SDL3/Vulkan window and submits one ImGui frame per presented frame.
/// Game code owns the callback and all game-specific widgets; the engine owns
/// window, swapchain, device, allocator, synchronization, and ImGui backends.
int run_vulkan_window(const char* title,
                      VulkanTerrainScene terrain,
                      const std::function<void(const VulkanFrameStats&, const VulkanCameraState&,
                                               VulkanTerrainScene&)>& draw_game_ui);

} // namespace aether::render
