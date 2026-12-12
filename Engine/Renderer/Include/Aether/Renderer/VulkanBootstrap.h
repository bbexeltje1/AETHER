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
};

struct VulkanTerrainPatch {
    std::uint64_t id = 0;
    std::vector<VulkanTerrainVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::array<double, 3> origin_world_m{};
};

struct VulkanCameraState {
    std::array<double, 3> position_world_m{};
    float yaw_radians = 0.0f;
    float pitch_radians = 0.0f;
};

struct VulkanTerrainScene {
    std::vector<VulkanTerrainPatch> patches; // newly generated patches to upload
    std::vector<std::uint64_t> visible_patch_ids;
    VulkanCameraState camera;
    float camera_distance_m = 0.0f;
    float planet_radius_m = 0.0f;
    float relief_m = 0.0f;
};

/// Runs the SDL3/Vulkan window and submits one ImGui frame per presented frame.
/// Game code owns the callback and all game-specific widgets; the engine owns
/// window, swapchain, device, allocator, synchronization, and ImGui backends.
int run_vulkan_window(const char* title,
                      VulkanTerrainScene terrain,
                      const std::function<void(const VulkanFrameStats&, const VulkanCameraState&,
                                               VulkanTerrainScene&)>& draw_game_ui);

} // namespace aether::render
