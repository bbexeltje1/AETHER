// AETHER Engine -- scene composition.
#include <Aether/Core/Log.h>
#include <Aether/Renderer/SceneRenderer.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aether::render {

f32 fog_density_for_weather(f32 dust_density, f32 clear_fog_density, f32 fog_scale) {
    // Dust storms are thick: at full density the outpost disappears past ~40 m.
    // The curve is quadratic so light haze is atmospheric and heavy storms are
    // genuinely disorienting, which is the gameplay intent.
    const f32 d = std::clamp(dust_density, 0.0f, 1.0f);
    const f32 storm = 0.055f * d * d + 0.004f * d;
    return std::max(0.0f, clear_fog_density + storm * std::max(0.0f, fog_scale));
}

f32 sun_intensity_for_daylight(f32 daylight) {
    const f32 d = std::clamp(daylight, 0.0f, 1.0f);
    // Night keeps a small contribution so the scene is legible, never pure black.
    return 0.05f + 1.15f * d;
}

Vec3 sky_color_for_daylight(f32 daylight) {
    const f32 d = std::clamp(daylight, 0.0f, 1.0f);
    const Vec3 night(0.02f, 0.03f, 0.06f);
    const Vec3 dawn(0.55f, 0.36f, 0.28f);
    const Vec3 noon(0.48f, 0.58f, 0.76f);
    if (d < 0.25f) {
        return glm::mix(night, dawn, d / 0.25f);
    }
    return glm::mix(dawn, noon, (d - 0.25f) / 0.75f);
}

struct SceneRenderer::Impl {
    std::vector<MeshData> meshes;
    std::vector<RenderItem> render_items;
    std::vector<DebugLine> pending_debug_lines;
    RenderSettings settings;
};

SceneRenderer::SceneRenderer() : impl_(std::make_unique<Impl>()) {}

SceneRenderer::~SceneRenderer() = default;

bool SceneRenderer::initialize(const RenderSettings& settings, std::string* error) {
    impl_->settings = settings;
    impl_->render_items.reserve(1024);
    impl_->pending_debug_lines.reserve(128);
    device_ = std::make_unique<SoftwareRenderer>();
    if (!device_->initialize(settings, error)) {
        device_.reset();
        return false;
    }
    return true;
}

void SceneRenderer::shutdown() {
    if (device_) device_->shutdown();
    device_.reset();
    impl_->meshes.clear();
}

MeshHandle SceneRenderer::add_mesh(const MeshData& mesh) {
    impl_->meshes.push_back(mesh);
    return static_cast<MeshHandle>(impl_->meshes.size());  // 1-based
}

bool SceneRenderer::update_mesh(MeshHandle handle, const MeshData& mesh) {
    if (handle == kInvalidMesh || handle > impl_->meshes.size()) return false;
    impl_->meshes[handle - 1] = mesh;
    return true;
}

const MeshData* SceneRenderer::mesh(MeshHandle handle) const {
    if (handle == kInvalidMesh || handle > impl_->meshes.size()) return nullptr;
    return &impl_->meshes[handle - 1];
}

usize SceneRenderer::mesh_count() const { return impl_->meshes.size(); }

void SceneRenderer::debug_box(const Aabb& box, const Vec4& color) {
    if (!box.is_valid() || !is_finite(box.min) || !is_finite(box.max) ||
        !std::isfinite(color.x) || !std::isfinite(color.y) ||
        !std::isfinite(color.z) || !std::isfinite(color.w)) return;
    const Vec3& mn = box.min;
    const Vec3& mx = box.max;
    const Vec3 corners[8] = {{mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mn.y, mx.z},
                             {mn.x, mn.y, mx.z}, {mn.x, mx.y, mn.z}, {mx.x, mx.y, mn.z},
                             {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}};
    const int edges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                              {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& edge : edges) {
        impl_->pending_debug_lines.push_back(
            DebugLine{corners[edge[0]], corners[edge[1]], color});
    }
}

void SceneRenderer::debug_grid(f32 height, f32 extent, f32 spacing, const Vec4& color) {
    if (!std::isfinite(height) || !std::isfinite(extent) || !std::isfinite(spacing) ||
        !std::isfinite(color.x) || !std::isfinite(color.y) ||
        !std::isfinite(color.z) || !std::isfinite(color.w) ||
        spacing <= 0.0f || extent <= 0.0f) return;
    constexpr f64 kMaxDebugGridSteps = 1024.0;
    const f64 requested_steps = static_cast<f64>(extent) / static_cast<f64>(spacing);
    if (!std::isfinite(requested_steps) || requested_steps > kMaxDebugGridSteps) return;
    const i32 steps = static_cast<i32>(requested_steps);
    for (i32 i = -steps; i <= steps; ++i) {
        const f32 offset = i * spacing;
        impl_->pending_debug_lines.push_back(
            DebugLine{Vec3(-extent, height, offset), Vec3(extent, height, offset), color});
        impl_->pending_debug_lines.push_back(
            DebugLine{Vec3(offset, height, -extent), Vec3(offset, height, extent), color});
    }
}

FrameResult SceneRenderer::render_frame(const CameraParams& camera,
                                        const std::vector<SceneInstance>& instances,
                                        const std::vector<TerrainDraw>& terrain,
                                        const AtmosphereSettings& atmosphere, f32 weather_fog,
                                        f32 sun_elevation) {
    FrameResult result;
    if (!device_) return result;
    atmosphere_ = atmosphere;

    const f32 daylight = std::clamp(sun_elevation, 0.0f, 1.0f);
    const f32 dust = std::clamp(weather_fog, 0.0f, 1.0f);

    // Lighting from the time of day, with dust dimming and warming the sun.
    DirectionalLight light;
    const f32 sun_elevation_angle = 0.15f + daylight * 0.8f;
    light.direction = glm::normalize(Vec3(-0.45f, -sun_elevation_angle, -0.35f));
    light.color = glm::mix(Vec3(1.0f, 0.72f, 0.48f), Vec3(1.0f, 0.97f, 0.92f),
                           daylight) * glm::mix(Vec3(1.0f), Vec3(1.05f, 0.92f, 0.78f), dust);
    light.intensity = sun_intensity_for_daylight(daylight) * (1.0f - 0.72f * dust);

    SkyLighting sky;
    sky.sky_color = sky_color_for_daylight(daylight);
    // A dusty sky is brown and dim: the storm blocks the sun more than it
    // scatters it, which is what makes the outpost lights matter.
    sky.sky_color = glm::mix(sky.sky_color, Vec3(0.34f, 0.27f, 0.20f),
                             dust * 0.85f);
    sky.ground_color = glm::mix(Vec3(0.10f, 0.08f, 0.07f), Vec3(0.24f, 0.19f, 0.14f), dust);
    // Ambient is deliberately lower than the sun so surfaces read as lit shapes
    // rather than uniformly pale cut-outs.
    sky.intensity = (0.10f + 0.26f * daylight) * (1.0f - 0.25f * dust);

    FogSettings fog;
    // Dust absorbs as well as scatters: a heavy storm is a dark ochre wall, not a
    // bright fog bank. Mixing towards a mid tone keeps near geometry silhouetted.
    fog.color = glm::mix(atmosphere.fog_color, Vec3(0.42f, 0.33f, 0.25f), dust);
    fog.density = fog_density_for_weather(dust, atmosphere.clear_fog_density,
                                          atmosphere.fog_scale);
    // Short-range extinction: suspended dust blocks light even 5 m away, so
    // surfaces lose contrast and colour as the storm rises. Without this the
    // foreground stays fully lit against a brown sky and reads as a filter.
    fog.extinction = 1.0f - std::exp(-dust * 1.35f);
    fog.extinction = glm::clamp(fog.extinction, 0.0f, 0.92f);
    fog.height_falloff = atmosphere.height_falloff;
    fog.reference_height = atmosphere.reference_height;
    result.fog_density_applied = fog.density;
    result.visibility_meters = fog.density > 0.0f ? 3.0f / fog.density : 10000.0f;

    // Build the draw list: instances first, terrain second. Order does not
    // matter for correctness because the depth buffer resolves it.
    std::vector<RenderItem>& items = impl_->render_items;
    items.clear();
    if (items.capacity() < instances.size() + terrain.size())
        items.reserve(instances.size() + terrain.size());
    for (const SceneInstance& instance : instances) {
        const MeshData* source = mesh(instance.mesh);
        if (source == nullptr) continue;
        items.push_back(RenderItem{source, instance.transform, instance.tint,
                                   instance.visible, instance.casts_shadow});
        if (instance.visible) ++result.instances_drawn;
    }
    for (const TerrainDraw& chunk : terrain) {
        const MeshData* source = mesh(chunk.mesh);
        if (source == nullptr) continue;
        items.push_back(RenderItem{source, chunk.transform, Vec4(1.0f), true});
        ++result.terrain_chunks_drawn;
    }

    // Debug lines go through the device interface, so a future GPU backend can
    // implement them with its own line pipeline without touching this file.
    for (const DebugLine& line : impl_->pending_debug_lines) {
        device_->submit_debug_line(line.from, line.to, line.color);
    }
    impl_->pending_debug_lines.clear();

    device_->render(camera, items, light, sky, fog, camera.position);

    result.stats = device_->stats();
    result.instances_culled = result.stats.items_culled;
    return result;
}

bool SceneRenderer::save_frame_png(const std::string& path, std::string* error) const {
    if (!device_) {
        if (error) *error = "renderer is not initialized";
        return false;
    }
    // Save the resolved image, not the supersampled render target: a 2x
    // supersampled 1280x720 frame is written as 1280x720, not 2560x1440.
    return device_->resolved_framebuffer().save_png(path, error);
}

}  // namespace aether::render
