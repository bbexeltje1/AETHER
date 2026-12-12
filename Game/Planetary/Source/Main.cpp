#include <Aether/Renderer/VulkanBootstrap.h>
#include <Aether/World/PlanetLodSelector.h>
#include <Aether/World/PlanetPatchCache.h>
#include <Aether/World/PlanetPatch.h>

#include "imgui.h"

#include <cstdio>
#include <algorithm>
#include <utility>

static aether::render::VulkanTerrainPatch make_gpu_patch(
    const aether::world::PlanetPatch& patch, double relief_m) {
    aether::render::VulkanTerrainPatch gpu;
    gpu.id = patch.key.stable_hash();
    if (patch.vertices.empty()) return gpu;
    const aether::DVec3 origin = patch.vertices.front().position_m;
    gpu.origin_world_m = {origin.x, origin.y, origin.z};
    gpu.vertices.reserve(patch.vertices.size());
    for (const auto& vertex : patch.vertices) {
        const aether::DVec3 local = vertex.position_m - origin;
        gpu.vertices.push_back({
            {static_cast<float>(local.x), static_cast<float>(local.y), static_cast<float>(local.z)},
            {static_cast<float>(vertex.normal.x), static_cast<float>(vertex.normal.y),
             static_cast<float>(vertex.normal.z)},
            {static_cast<float>(vertex.direction.x), static_cast<float>(vertex.direction.y),
             static_cast<float>(vertex.direction.z)},
            static_cast<float>(vertex.height_m / relief_m)});
    }
    gpu.indices = patch.indices;
    return gpu;
}

int main() {
    aether::world::PlanetTerrainSettings settings;
    settings.radius_m = 1'737'400.0;
    settings.relief_m = 9'000.0;
    settings.seed = 0xA37E2ULL;

    const auto root = aether::world::ChunkKey::make(
        1, aether::world::CubeFace::PositiveZ, 0, 0, 0);
    aether::world::PlanetPatch patch;
    if (!root || !aether::world::PlanetPatchBuilder::build(settings, *root, 32, patch)) {
        std::fprintf(stderr, "Failed to build the deterministic planetary reference patch.\n");
        return 1;
    }

    aether::render::VulkanTerrainScene terrain_scene;
    terrain_scene.planet_radius_m = static_cast<float>(settings.radius_m);
    terrain_scene.relief_m = static_cast<float>(settings.relief_m);
    terrain_scene.camera_distance_m = terrain_scene.planet_radius_m + 100'000.0f;
    const aether::DVec3 camera_start_world(0.0, 0.0, terrain_scene.camera_distance_m);
    terrain_scene.camera.position_world_m = {camera_start_world.x, camera_start_world.y, camera_start_world.z};
    for (unsigned face = 0; face < 6; ++face) {
        const auto key = aether::world::ChunkKey::make(
            1, static_cast<aether::world::CubeFace>(face), 0, 0, 0);
        aether::world::PlanetPatch cpu_patch;
        if (!key || !aether::world::PlanetPatchBuilder::build(settings, *key, 64, cpu_patch, true)) {
            std::fprintf(stderr, "Failed to build GPU upload patch for cube face %u.\n", face);
            return 1;
        }

        auto gpu_patch = make_gpu_patch(cpu_patch, settings.relief_m);
        terrain_scene.patches.push_back(std::move(gpu_patch));
    }

    aether::world::PlanetLodView lod_view;
    lod_view.camera_relative_to_planet_m = camera_start_world;
    lod_view.max_level = 12;
    lod_view.max_patches = 128;
    aether::world::PlanetStreamer streamer(settings, 2, 512);
    aether::world::PlanetPatchCache patch_cache(256);

    return aether::render::run_vulkan_window(
        "AETHER Planetary Sandbox — SDL3 + Vulkan",
        std::move(terrain_scene),
        [&settings, &patch, &lod_view, &streamer, &patch_cache](
            const aether::render::VulkanFrameStats& stats,
            const aether::render::VulkanCameraState& camera,
            aether::render::VulkanTerrainScene& frame_terrain) {
            const aether::DVec3 camera_world(camera.position_world_m[0],
                                              camera.position_world_m[1],
                                              camera.position_world_m[2]);
            lod_view.camera_relative_to_planet_m = camera_world;
            const auto selected_patches = aether::world::PlanetLodSelector::select(1, settings, lod_view);
            frame_terrain.camera = camera;
            patch_cache.update(selected_patches, streamer);
            for (const auto* resident : patch_cache.visible_patches()) {
                if (std::find(stats.uploaded_terrain_patch_ids.begin(),
                              stats.uploaded_terrain_patch_ids.end(), resident->key.stable_hash()) !=
                    stats.uploaded_terrain_patch_ids.end()) {
                    patch_cache.mark_uploaded(resident->key);
                }
            }
            patch_cache.dispatch(streamer);
            const auto visible_patches = patch_cache.visible_patches();
            frame_terrain.visible_patch_ids.reserve(visible_patches.size());
            for (const auto* resident : visible_patches)
                frame_terrain.visible_patch_ids.push_back(resident->key.stable_hash());
            for (const auto* pending : patch_cache.pending_uploads(4))
                frame_terrain.patches.push_back(make_gpu_patch(*pending, settings.relief_m));
            ImGui::SetNextWindowSize(ImVec2(460, 350), ImGuiCond_FirstUseEver);
            ImGui::Begin("AETHER | Planetary Systems");
            ImGui::Text("SDL3 + Vulkan bootstrap");
            ImGui::Separator();
            ImGui::Text("GPU: %s", stats.gpu_name);
            ImGui::Text("Frame: %.2f ms  |  %.1f FPS",
                        stats.frame_time_ms, stats.frames_per_second);
            ImGui::Text("Reference body radius: %.0f km", settings.radius_m / 1000.0);
            ImGui::Text("CPU reference patch: %zu vertices, %zu triangles",
                        patch.vertices.size(), patch.indices.size() / 3);
            ImGui::Text("Selected quadtree patches: %zu", selected_patches.size());
            ImGui::Text("Camera radius: %.1f km", glm::length(camera_world) / 1000.0);
            ImGui::TextWrapped("Controls: hold right mouse and move to look; W/A/S/D move; Q/E descend/ascend; Shift boosts speed.");
            ImGui::Text("LOD policy: projected geometric error, bounded to %zu patches",
                        lod_view.max_patches);
            ImGui::Text("Resident CPU patches: %zu / %zu", patch_cache.resident_count(),
                        patch_cache.capacity());
            ImGui::Text("Visible coverage patches: %zu | queued: %zu | active: %zu",
                        visible_patches.size(), streamer.queued_count(), streamer.in_flight_count());
            ImGui::Text("Vulkan-resident terrain patches: %zu", visible_patches.size());
            ImGui::Text("CPU patches awaiting bounded GPU upload: %zu",
                        patch_cache.pending_uploads(patch_cache.capacity()).size());
            ImGui::TextWrapped("Vulkan draws a camera-relative cube-sphere patch set. Mesh generation remains deterministic CPU work; shader-based height generation and GPU-driven LOD remain future improvements.");
            ImGui::End();
        });
}
