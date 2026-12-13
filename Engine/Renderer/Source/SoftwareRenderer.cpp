// AETHER Engine -- software rasterizer.
//
// Pipeline, in order:
//   1. Per item: transform bounds to world space, frustum-cull, sort nothing
//      (depth buffer resolves order, which is the point of having one).
//   2. Per triangle: transform to clip space, reject back faces in screen space,
//      fast-reject if the near plane is behind everything.
//   3. Rasterize with the standard edge-function loop, perspective-correct
//      attribute interpolation (1/w), depth test against a +inf buffer.
//   4. Shade per pixel: Lambert sun + hemispheric sky/ground ambient, exponential
//      height fog toward the fog colour, then exposure and gamma.
//
// Determinism: no threads, no floating-point order dependence, no time input.
// The same scene always produces the same bytes, so image tests can assert on
// exact pixels and dump a PNG for a human to look at.

#include <Aether/Core/Log.h>
#include <Aether/Core/Time.h>
#include <Aether/Renderer/Renderer.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aether::render {

namespace {

constexpr f32 kInv255 = 1.0f / 255.0f;

/// ACES filmic approximation (Narkowicz). Keeps highlights from clipping while
/// staying cheap enough for a CPU rasterizer.
Vec3 tonemap_aces(const Vec3& x) {
    constexpr f32 a = 2.51f;
    constexpr f32 b = 0.03f;
    constexpr f32 c = 2.43f;
    constexpr f32 d = 0.59f;
    constexpr f32 e = 0.14f;
    Vec3 numerator = x * (x * a + Vec3(b));
    Vec3 denominator = x * (x * c + Vec3(d)) + Vec3(e);
    return {numerator.x / denominator.x, numerator.y / denominator.y,
            numerator.z / denominator.z};
}

f32 srgb_decode(f32 srgb) {
    srgb = std::clamp(srgb, 0.0f, 1.0f);
    return srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
}

f32 srgb_encode(f32 linear) {
    linear = std::clamp(linear, 0.0f, 1.0f);
    return linear <= 0.0031308f ? linear * 12.92f
                                : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
}

Vec3 unpack_color(u32 packed) {
    return Vec3((packed & 0xFFu) * kInv255, ((packed >> 8) & 0xFFu) * kInv255,
                ((packed >> 16) & 0xFFu) * kInv255);
}

struct ClipVertex {
    Vec4 clip{0.0f};
    Vec3 world{0.0f};
    Vec3 normal{0.0f};
    Vec3 color{0.0f};
};

/// Per-pixel shading inputs, kept small so the inner loop stays cache friendly.
struct ShadingContext {
    Vec3 sun_direction;  // normalized, pointing from sky to ground
    Vec3 sun_color;
    Vec3 sky_color;
    Vec3 ground_color;
    Vec3 fog_color;
    f32 fog_density = 0.0f;
    f32 fog_extinction = 0.0f;
    f32 fog_height_falloff = 0.0f;
    f32 fog_reference_height = 0.0f;
    f32 exposure = 1.0f;
    bool gamma = true;
    /// Camera position: required for a correct fog distance. Computing distance
    /// from a point above the fragment instead (an earlier bug) meant near ground
    /// never fogged while distant geometry did, which looked like a haze gradient
    /// glued to the terrain.
    Vec3 camera_position{0.0f};
};

Vec3 shade(const ShadingContext& ctx, const Vec3& world_position, const Vec3& normal,
           const Vec3& albedo) {
    const Vec3 n = normal;  // already normalized by the vertex stage
    const f32 sun_amount = std::max(0.0f, glm::dot(n, -ctx.sun_direction));
    // Hemispheric ambient: sky above, bounced ground light below.
    const f32 sky_amount = 0.5f + 0.5f * n.y;
    const Vec3 ambient = glm::mix(ctx.ground_color, ctx.sky_color, sky_amount);

    Vec3 lit = albedo * (ctx.sun_color * sun_amount + ambient);

    // Short-range extinction: dust between the eye and the surface absorbs light
    // uniformly, which keeps the near field from staying bright during a storm.
    if (ctx.fog_extinction > 0.0f) {
        lit *= (1.0f - ctx.fog_extinction);
    }

    // Exponential fog with a height falloff, integrated along the view ray so
    // dust genuinely pools in low ground instead of being sampled once at the
    // fragment. The analytic form of
    //     density(y) = d * exp(-k * (y - y0))
    // along a straight segment of length L with vertical delta dy gives the
    // closed-form optical depth below, which costs one exp().
    if (ctx.fog_density > 0.0f) {
        const f32 distance = glm::distance(world_position, ctx.camera_position);
        f32 optical_depth = ctx.fog_density * distance;
        if (ctx.fog_height_falloff > 0.0f && distance > 1e-4f) {
            const f32 k = ctx.fog_height_falloff;
            const f32 y_start = ctx.camera_position.y - ctx.fog_reference_height;
            const f32 dy = world_position.y - ctx.camera_position.y;
            const f32 start_density = std::exp(-k * y_start);
            if (std::abs(dy * k) < 1e-4f) {
                optical_depth = ctx.fog_density * start_density * distance;
            } else {
                const f32 end_density = std::exp(-k * (y_start + dy));
                const f32 average_density = (start_density - end_density) / (k * dy);
                optical_depth = ctx.fog_density * average_density * distance;
            }
        }
        const f32 amount = 1.0f - std::exp(-std::max(0.0f, optical_depth));
        lit = glm::mix(lit, ctx.fog_color, std::clamp(amount, 0.0f, 1.0f));
    }

    lit *= ctx.exposure;
    lit = tonemap_aces(lit);
    if (ctx.gamma) {
        lit = Vec3(srgb_encode(lit.x), srgb_encode(lit.y), srgb_encode(lit.z));
    }
    return glm::clamp(lit, Vec3(0.0f), Vec3(1.0f));
}

}  // namespace

Vec3 srgb_to_linear(const Vec3& srgb) {
    return Vec3(srgb_decode(srgb.x), srgb_decode(srgb.y), srgb_decode(srgb.z));
}

Vec3 linear_to_srgb(const Vec3& linear) {
    return Vec3(srgb_encode(linear.x), srgb_encode(linear.y), srgb_encode(linear.z));
}

u32 value_hash_u32(u32 x) {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

// ---------------------------------------------------------------------------
// DepthBuffer
// ---------------------------------------------------------------------------
void DepthBuffer::resize(u32 w, u32 h) {
    width = w;
    height = h;
    depths.assign(static_cast<usize>(w) * h, std::numeric_limits<f32>::infinity());
}

void DepthBuffer::clear() {
    std::fill(depths.begin(), depths.end(), std::numeric_limits<f32>::infinity());
}

// ---------------------------------------------------------------------------
// SoftwareRenderer
// ---------------------------------------------------------------------------
struct SoftwareRenderer::Impl {
    RenderSettings settings;
    Framebuffer framebuffer;
    Framebuffer resolved;
    DepthBuffer depth;
    RenderStats stats;
    std::vector<DebugLine> debug_lines;

    // Screen-space stamp of the current camera, for debug lines.
    Mat4 view_projection{1.0f};
    f32 viewport_width = 1.0f;
    f32 viewport_height = 1.0f;
    Vec3 camera_position{0.0f};

    bool project(const Vec3& world, Vec2& out_screen, f32& out_depth) const {
        const Vec4 clip = view_projection * Vec4(world, 1.0f);
        if (clip.w <= 1e-5f) return false;  // behind the eye
        const f32 inv_w = 1.0f / clip.w;
        out_screen.x = (clip.x * inv_w * 0.5f + 0.5f) * viewport_width;
        // Screen Y grows downward; NDC Y grows upward.
        out_screen.y = (0.5f - clip.y * inv_w * 0.5f) * viewport_height;
        out_depth = clip.w;
        return true;
    }

    void rasterize_triangle(const ClipVertex (&v)[3], const ShadingContext& ctx);
};

void SoftwareRenderer::Impl::rasterize_triangle(const ClipVertex (&v)[3],
                                                const ShadingContext& ctx) {
    // 1. Perspective divide to screen space.
    Vec2 screen[3];
    f32 inv_w[3];
    for (int i = 0; i < 3; ++i) {
        if (v[i].clip.w <= 1e-5f) return;  // any vertex behind the eye: skip
        const f32 iw = 1.0f / v[i].clip.w;
        inv_w[i] = iw;
        screen[i].x = (v[i].clip.x * iw * 0.5f + 0.5f) * viewport_width;
        screen[i].y = (0.5f - v[i].clip.y * iw * 0.5f) * viewport_height;
    }

    // 2. Back-face rejection in screen space (CCW front faces, Y flipped).
    const f32 area = (screen[1].x - screen[0].x) * (screen[2].y - screen[0].y) -
                     (screen[2].x - screen[0].x) * (screen[1].y - screen[0].y);
    if (area >= 0.0f) return;  // degenerate or back facing
    const f32 inv_area = 1.0f / area;

    // 3. Bounding box, clipped to the framebuffer.
    const f32 min_x = std::min({screen[0].x, screen[1].x, screen[2].x});
    const f32 max_x = std::max({screen[0].x, screen[1].x, screen[2].x});
    const f32 min_y = std::min({screen[0].y, screen[1].y, screen[2].y});
    const f32 max_y = std::max({screen[0].y, screen[1].y, screen[2].y});
    const i32 x0 = std::max(0, static_cast<i32>(std::floor(min_x)));
    const i32 x1 = std::min(static_cast<i32>(framebuffer.width) - 1,
                            static_cast<i32>(std::ceil(max_x)));
    const i32 y0 = std::max(0, static_cast<i32>(std::floor(min_y)));
    const i32 y1 = std::min(static_cast<i32>(framebuffer.height) - 1,
                            static_cast<i32>(std::ceil(max_y)));
    if (x0 > x1 || y0 > y1) return;

    ++stats.triangles_rasterized;

    for (i32 y = y0; y <= y1; ++y) {
        for (i32 x = x0; x <= x1; ++x) {
            const f32 px = static_cast<f32>(x) + 0.5f;
            const f32 py = static_cast<f32>(y) + 0.5f;
            // Barycentrics from edge functions.
            const f32 w0 = ((screen[1].x - px) * (screen[2].y - py) -
                            (screen[2].x - px) * (screen[1].y - py)) *
                           inv_area;
            const f32 w1 = ((screen[2].x - px) * (screen[0].y - py) -
                            (screen[0].x - px) * (screen[2].y - py)) *
                           inv_area;
            const f32 w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

            // Perspective-correct depth: 1/w is linear in screen space.
            const f32 inv_depth = w0 * inv_w[0] + w1 * inv_w[1] + w2 * inv_w[2];
            if (inv_depth <= 0.0f) continue;
            const f32 fragment_depth = 1.0f / inv_depth;
            const usize index = static_cast<usize>(y) * framebuffer.width + x;
            if (fragment_depth >= depth.depths[index]) continue;

            // Perspective-correct attributes.
            const f32 a0 = w0 * inv_w[0] * fragment_depth;
            const f32 a1 = w1 * inv_w[1] * fragment_depth;
            const f32 a2 = w2 * inv_w[2] * fragment_depth;
            const Vec3 world = v[0].world * a0 + v[1].world * a1 + v[2].world * a2;
            const Vec3 normal =
                glm::normalize(v[0].normal * a0 + v[1].normal * a1 + v[2].normal * a2);
            const Vec3 albedo = v[0].color * a0 + v[1].color * a1 + v[2].color * a2;

            depth.depths[index] = fragment_depth;
            const Vec3 color = shade(ctx, world, normal, albedo);
            framebuffer.set(static_cast<u32>(x), static_cast<u32>(y),
                            Vec4(color, 1.0f));
            ++stats.pixels_shaded;
        }
    }
}

SoftwareRenderer::SoftwareRenderer() : impl_(std::make_unique<Impl>()) {}

SoftwareRenderer::~SoftwareRenderer() = default;

bool SoftwareRenderer::initialize(const RenderSettings& settings, std::string* error) {
    if (settings.width == 0 || settings.height == 0) {
        if (error) *error = "render target must have non-zero width and height";
        return false;
    }
    if (settings.width > 8192 || settings.height > 8192) {
        if (error) *error = "render target exceeds the 8192 pixel limit";
        return false;
    }
    impl_->settings = settings;
    const u32 scale = std::max(1u, settings.supersample);
    impl_->framebuffer.resize(settings.width * scale, settings.height * scale);
    impl_->resolved = Framebuffer{};
    if (scale == 1) impl_->resolved.resize(settings.width, settings.height);
    impl_->depth.resize(impl_->framebuffer.width, impl_->framebuffer.height);
    if (error) error->clear();
    AETHER_INFO("render") << "software renderer initialized (" << impl_->framebuffer.width
                          << "x" << impl_->framebuffer.height << ", supersample "
                          << scale << ")";
    return true;
}

void SoftwareRenderer::shutdown() {
    impl_->framebuffer = Framebuffer{};
    impl_->resolved = Framebuffer{};
    impl_->depth = DepthBuffer{};
    impl_->stats = RenderStats{};
}

const Framebuffer& SoftwareRenderer::framebuffer() const { return impl_->framebuffer; }

const RenderStats& SoftwareRenderer::stats() const { return impl_->stats; }

void SoftwareRenderer::clear_to_sky(const SkyLighting& sky, f32 sun_elevation) {
    Framebuffer& target = impl_->framebuffer;
    const f32 height = static_cast<f32>(std::max(1u, target.height));
    // Horizon glow brightens as the sun approaches it: still cheap, but the
    // silhouette reads correctly at dawn and dusk.
    const f32 glow = std::exp(-std::abs(sun_elevation - 0.15f) * 3.0f);
    const Vec3 horizon = glm::mix(sky.sky_color * 1.15f, Vec3(0.92f, 0.62f, 0.38f),
                                  std::clamp(glow, 0.0f, 0.8f));
    const Vec3 zenith = sky.sky_color * 0.85f;
    // The gradient is authored in sRGB, so it is written without a second
    // transfer-function pass below (see `gamma_correct` handling).
    for (u32 y = 0; y < target.height; ++y) {
        const f32 t = static_cast<f32>(y) / height;
        // Smoothstep so the gradient does not band at the horizon line.
        const f32 eased = t * t * (3.0f - 2.0f * t);
        // Blend in linear light so the gradient does not band, then encode.
        const Vec3 color = linear_to_srgb(
            glm::mix(srgb_to_linear(zenith), srgb_to_linear(horizon), eased));
        const Vec4 packed_color(color, 1.0f);
        for (u32 x = 0; x < target.width; ++x) target.set(x, y, packed_color);
    }
}

void SoftwareRenderer::draw_line(const Vec3& a, const Vec3& b, const Vec4& color) {
    impl_->debug_lines.push_back(DebugLine{a, b, color});
}

void SoftwareRenderer::submit_debug_line(const Vec3& from, const Vec3& to,
                                        const Vec4& color) {
    draw_line(from, to, color);
}

void SoftwareRenderer::draw_aabb(const Aabb& box, const Vec4& color) {
    if (!box.is_valid()) return;
    const Vec3& mn = box.min;
    const Vec3& mx = box.max;
    const Vec3 corners[8] = {{mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mn.y, mx.z},
                             {mn.x, mn.y, mx.z}, {mn.x, mx.y, mn.z}, {mx.x, mx.y, mn.z},
                             {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}};
    const int edges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                              {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& edge : edges) {
        draw_line(corners[edge[0]], corners[edge[1]], color);
    }
}

void SoftwareRenderer::render(const CameraParams& camera, const std::vector<RenderItem>& items,
                              const DirectionalLight& light, const SkyLighting& sky,
                              const FogSettings& fog, const Vec3& fog_origin) {
    // `fog_origin` is retained for backends that anchor volumetric fog to a
    // reference height rather than the camera; the software path uses the camera.
    (void)fog_origin;
    Impl& state = *impl_;
    Framebuffer& target = state.framebuffer;
    if (target.empty()) return;

    state.stats = RenderStats{};
    state.depth.clear();

    CameraParams adjusted = camera;
    adjusted.aspect_ratio = static_cast<f32>(target.width) /
                            static_cast<f32>(std::max(1u, target.height));
    const CameraMatrices matrices = build_camera_matrices(adjusted);
    state.view_projection = matrices.view_projection;
    state.viewport_width = static_cast<f32>(target.width);
    state.viewport_height = static_cast<f32>(target.height);
    state.camera_position = camera.position;

    // Sun elevation drives the sky gradient; derive it from the light direction.
    clear_to_sky(sky, -light.direction.y);

    ShadingContext ctx;
    ctx.sun_direction = glm::normalize(light.direction);
    ctx.sun_color = srgb_to_linear(light.color) * light.intensity;
    ctx.sky_color = srgb_to_linear(sky.sky_color) * sky.intensity;
    ctx.ground_color = srgb_to_linear(sky.ground_color) * sky.intensity;
    ctx.fog_color = srgb_to_linear(fog.color);
    ctx.fog_density = std::max(0.0f, fog.density);
    ctx.fog_extinction = std::clamp(fog.extinction, 0.0f, 1.0f);
    ctx.fog_height_falloff = fog.height_falloff;
    ctx.fog_reference_height = fog.reference_height;
    ctx.exposure = impl_->settings.exposure;
    ctx.gamma = impl_->settings.gamma_correct;
    ctx.camera_position = camera.position;

    Frustum frustum;
    frustum.extract(matrices.view_projection);

    Clock cull_clock;
    const Clock total_clock;
    // Culling pass: reject whole items before touching their triangles.
    std::vector<const RenderItem*> visible;
    visible.reserve(items.size());
    for (const RenderItem& item : items) {
        ++state.stats.draw_calls;
        if (item.mesh == nullptr || !item.visible) continue;
        if (item.mesh->indices.empty()) continue;
        state.stats.triangles_submitted += item.mesh->indices.size() / 3;
        const Aabb world_bounds =
            item.mesh->bounds.is_valid() ? item.mesh->bounds.bounds.transformed(item.transform)
                                         : Aabb{};
        // An invalid bounds means "unknown": draw it rather than cull it.
        if (world_bounds.is_valid() && !frustum.intersects(world_bounds)) {
            ++state.stats.items_culled;
            continue;
        }
        visible.push_back(&item);
        state.stats.triangles_after_culling += item.mesh->indices.size() / 3;
    }
    state.stats.cull_time_ms = static_cast<f32>(cull_clock.elapsed_seconds() * 1000.0);

    Clock raster_clock;
    for (const RenderItem* item : visible) {
        const MeshData& mesh = *item->mesh;
        const Mat4 model = item->transform.matrix();
        const Mat4 mvp = matrices.view_projection * model;
        // Normals need the inverse-transpose of the model's rotation/scale.
        const Mat3 normal_matrix =
            glm::transpose(glm::inverse(Mat3(model)));
        const Vec4 tint = item->tint;

        for (usize triangle = 0; triangle + 2 < mesh.indices.size(); triangle += 3) {
            ClipVertex vertices[3];
            bool skip = false;
            for (int corner = 0; corner < 3; ++corner) {
                const u32 vertex_index = mesh.indices[triangle + corner];
                if (vertex_index >= mesh.vertices.size()) {
                    skip = true;  // malformed mesh: validated meshes cannot do this
                    break;
                }
                const Vertex& source = mesh.vertices[vertex_index];
                ClipVertex& out = vertices[corner];
                out.clip = mvp * Vec4(source.position, 1.0f);
                out.world = Vec3(model * Vec4(source.position, 1.0f));
                out.normal = glm::normalize(normal_matrix * source.normal);
                out.color = unpack_color(source.color) * Vec3(tint);
            }
            if (skip) continue;
            state.rasterize_triangle(vertices, ctx);
        }
    }
    state.stats.raster_time_ms = static_cast<f32>(raster_clock.elapsed_seconds() * 1000.0);

    // Debug lines are drawn last, on top, without depth testing: they are a
    // developer overlay and must never be hidden by geometry.
    for (const DebugLine& line : state.debug_lines) {
        Vec2 a;
        Vec2 b;
        f32 depth_a = 0.0f;
        f32 depth_b = 0.0f;
        if (!state.project(line.from, a, depth_a) || !state.project(line.to, b, depth_b)) {
            continue;
        }
        const f32 dx = b.x - a.x;
        const f32 dy = b.y - a.y;
        const i32 steps = static_cast<i32>(std::max(std::abs(dx), std::abs(dy))) + 1;
        for (i32 step = 0; step <= steps; ++step) {
            const f32 t = static_cast<f32>(step) / static_cast<f32>(steps);
            const i32 x = static_cast<i32>(a.x + dx * t);
            const i32 y = static_cast<i32>(a.y + dy * t);
            if (x < 0 || y < 0 || x >= static_cast<i32>(target.width) ||
                y >= static_cast<i32>(target.height)) {
                continue;
            }
            target.set(static_cast<u32>(x), static_cast<u32>(y), line.color);
        }
    }
    state.debug_lines.clear();

    state.stats.total_time_ms = static_cast<f32>(total_clock.elapsed_seconds() * 1000.0);
}

bool SoftwareRenderer::resolve() {
    const u32 factor = std::max(1u, impl_->settings.supersample);
    if (factor == 1) return true;  // framebuffer is already the output
    if (!impl_->framebuffer.downsample(factor, impl_->resolved)) {
        AETHER_ERROR("render") << "cannot resolve " << impl_->framebuffer.width << "x"
                               << impl_->framebuffer.height << " by " << factor;
        return false;
    }
    return true;
}

const Framebuffer& SoftwareRenderer::resolved_framebuffer() const {
    // With a factor of 1 the rendered buffer *is* the output, so never hand back
    // an empty image just because resolve() was not called.
    if (std::max(1u, impl_->settings.supersample) == 1) return impl_->framebuffer;
    if (impl_->resolved.empty()) {
        // resolve() is logically const: it only recomputes a derived image.
        const_cast<SoftwareRenderer*>(this)->resolve();
    }
    return impl_->resolved;
}

}  // namespace aether::render
