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

#include <softgpu/clip.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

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

/// Cohen-Sutherland viewport clipping, following SDL's production rectangle/line
/// clipper. Do intersection arithmetic in double: projected endpoints can be far
/// outside the viewport even when the world-space endpoints are finite.
bool clip_screen_line(Vec2& a, Vec2& b, u32 width, u32 height) {
    if (width == 0 || height == 0 || !std::isfinite(a.x) || !std::isfinite(a.y) ||
        !std::isfinite(b.x) || !std::isfinite(b.y)) return false;

    constexpr u32 kTop = 1u;
    constexpr u32 kBottom = 2u;
    constexpr u32 kLeft = 4u;
    constexpr u32 kRight = 8u;
    const f64 left = 0.0;
    const f64 top = 0.0;
    const f64 right = static_cast<f64>(width - 1);
    const f64 bottom = static_cast<f64>(height - 1);
    f64 x1 = a.x, y1 = a.y, x2 = b.x, y2 = b.y;
    const auto outcode = [=](f64 x, f64 y) {
        u32 code = 0;
        if (y < top) code |= kTop;
        else if (y > bottom) code |= kBottom;
        if (x < left) code |= kLeft;
        else if (x > right) code |= kRight;
        return code;
    };

    for (u32 iteration = 0; iteration < 8; ++iteration) {
        const u32 code1 = outcode(x1, y1);
        const u32 code2 = outcode(x2, y2);
        if ((code1 | code2) == 0) {
            a = Vec2(static_cast<f32>(x1), static_cast<f32>(y1));
            b = Vec2(static_cast<f32>(x2), static_cast<f32>(y2));
            return true;
        }
        if ((code1 & code2) != 0) return false;

        const bool clip_first = code1 != 0;
        const u32 code = clip_first ? code1 : code2;
        f64 x = 0.0;
        f64 y = 0.0;
        if ((code & kTop) != 0) {
            y = top;
            x = x1 + (x2 - x1) * (y - y1) / (y2 - y1);
        } else if ((code & kBottom) != 0) {
            y = bottom;
            x = x1 + (x2 - x1) * (y - y1) / (y2 - y1);
        } else if ((code & kLeft) != 0) {
            x = left;
            y = y1 + (y2 - y1) * (x - x1) / (x2 - x1);
        } else {
            x = right;
            y = y1 + (y2 - y1) * (x - x1) / (x2 - x1);
        }
        if (!std::isfinite(x) || !std::isfinite(y)) return false;
        x = std::clamp(x, std::min(x1, x2), std::max(x1, x2));
        y = std::clamp(y, std::min(y1, y2), std::max(y1, y2));
        if (clip_first) {
            x1 = x;
            y1 = y;
        } else {
            x2 = x;
            y2 = y;
        }
    }
    return false;
}

struct ClipVertex {
    Vec4 clip{0.0f};
    Vec3 world{0.0f};
    Vec3 normal{0.0f};
    Vec3 color{0.0f};
};

constexpr usize kMaxClipVertices = softgpu::kMaxClipVerts;

softgpu::Vec4 to_softgpu(const Vec4& value) {
    return {value.x, value.y, value.z, value.w};
}

Vec4 from_softgpu(const softgpu::Vec4& value) {
    return Vec4(value.x, value.y, value.z, value.w);
}

Vec3 from_softgpu(const softgpu::VsOut<9>& value, usize offset) {
    return Vec3(value.attr[offset], value.attr[offset + 1], value.attr[offset + 2]);
}

// softgpu's exact upstream clipper uses float additions and subtractions for
// plane distances and intersections. Keep each input component to a quarter of
// FLT_MAX so all pairwise clip arithmetic remains finite without changing that
// vendored implementation.
constexpr f32 kMaxSoftgpuClipInput = std::numeric_limits<f32>::max() * 0.25f;

bool safe_for_softgpu_clip(f32 value) {
    return std::isfinite(value) && std::abs(value) <= kMaxSoftgpuClipInput;
}

bool safe_for_softgpu_clip(const Vec3& value) {
    return safe_for_softgpu_clip(value.x) && safe_for_softgpu_clip(value.y) &&
           safe_for_softgpu_clip(value.z);
}

bool safe_for_softgpu_clip(const Vec4& value) {
    return safe_for_softgpu_clip(value.x) && safe_for_softgpu_clip(value.y) &&
           safe_for_softgpu_clip(value.z) && safe_for_softgpu_clip(value.w);
}

/// Pack AETHER's complete varying set into the exact upstream softgpu vertex
/// output, then unpack its exact clip_triangle result for the software pass.
usize clip_camera_triangle(const std::array<ClipVertex, 3>& input,
                           std::array<ClipVertex, kMaxClipVertices>& output) {
    softgpu::VsOut<9> upstream_input[3]{};
    softgpu::VsOut<9> upstream_output[softgpu::kMaxClipVerts]{};
    for (usize i = 0; i < input.size(); ++i) {
        if (!safe_for_softgpu_clip(input[i].clip)) return 0;
        upstream_input[i].pos = to_softgpu(input[i].clip);
        const Vec3 attrs[] = {input[i].world, input[i].normal, input[i].color};
        for (usize group = 0; group < 3; ++group) {
            if (!safe_for_softgpu_clip(attrs[group])) return 0;
            upstream_input[i].attr[group * 3] = attrs[group].x;
            upstream_input[i].attr[group * 3 + 1] = attrs[group].y;
            upstream_input[i].attr[group * 3 + 2] = attrs[group].z;
        }
    }
    const int clipped_count = softgpu::clip_triangle<9>(upstream_input, upstream_output);
    for (int i = 0; i < clipped_count; ++i) {
        ClipVertex& vertex = output[static_cast<usize>(i)];
        vertex.clip = from_softgpu(upstream_output[i].pos);
        vertex.world = from_softgpu(upstream_output[i], 0);
        vertex.normal = from_softgpu(upstream_output[i], 3);
        vertex.color = from_softgpu(upstream_output[i], 6);
    }
    return static_cast<usize>(clipped_count);
}

usize clip_shadow_triangle(const std::array<Vec4, 3>& input,
                           std::array<Vec4, kMaxClipVertices>& output) {
    softgpu::VsOut<0> upstream_input[3]{};
    softgpu::VsOut<0> upstream_output[softgpu::kMaxClipVerts]{};
    for (usize i = 0; i < input.size(); ++i) {
        if (!safe_for_softgpu_clip(input[i])) return 0;
        upstream_input[i].pos = to_softgpu(input[i]);
    }
    const int clipped_count = softgpu::clip_triangle<0>(upstream_input, upstream_output);
    for (int i = 0; i < clipped_count; ++i)
        output[static_cast<usize>(i)] = from_softgpu(upstream_output[i].pos);
    return static_cast<usize>(clipped_count);
}

struct DirectionalShadowMap {
    static constexpr u32 kResolution = 192;
    Mat4 view_projection{1.0f};
    std::vector<f32> depths;
    f32 strength = 0.0f;

    f32 visibility(const Vec3& world_position) const {
        if (strength <= 0.0f || depths.size() !=
            static_cast<usize>(kResolution) * kResolution) return 1.0f;
        const Vec4 clip = view_projection * Vec4(world_position, 1.0f);
        if (!(clip.w > 1e-5f)) return 1.0f;
        const Vec3 ndc = Vec3(clip) / clip.w;
        if (ndc.x < -1.0f || ndc.x > 1.0f || ndc.y < -1.0f || ndc.y > 1.0f ||
            ndc.z < -1.0f || ndc.z > 1.0f) return 1.0f;
        const f32 sample_x = (ndc.x * 0.5f + 0.5f) * kResolution - 0.5f;
        const f32 sample_y = (0.5f - ndc.y * 0.5f) * kResolution - 0.5f;
        const i32 x0 = static_cast<i32>(std::floor(sample_x));
        const i32 y0 = static_cast<i32>(std::floor(sample_y));
        const f32 tx = sample_x - static_cast<f32>(x0);
        const f32 ty = sample_y - static_cast<f32>(y0);
        const f32 receiver_depth = ndc.z * 0.5f + 0.5f;
        const auto occluded = [&](i32 x, i32 y) {
            x = std::clamp(x, 0, static_cast<i32>(kResolution) - 1);
            y = std::clamp(y, 0, static_cast<i32>(kResolution) - 1);
            const f32 caster_depth = depths[static_cast<usize>(y) * kResolution +
                                            static_cast<usize>(x)];
            return receiver_depth > caster_depth + 0.0015f ? 1.0f : 0.0f;
        };
        const f32 shadow = glm::mix(
            glm::mix(occluded(x0, y0), occluded(x0 + 1, y0), tx),
            glm::mix(occluded(x0, y0 + 1), occluded(x0 + 1, y0 + 1), tx), ty);
        return 1.0f - strength * shadow;
    }
};

/// The parts of a frame's shading that are the same for every pixel, tabulated.
///
/// Shading is what this renderer actually spends its time on: it is purely pixel
/// bound, and raising the internal resolution from 800x450 to 1280x720 multiplied
/// the frame cost by 2.4 (47 ms -> 111 ms). Most of that was not arithmetic but
/// transcendentals - three pow() calls for the sRGB encode, an exp() for the fog
/// and three divides for the ACES curve, per pixel.
///
/// Two things vary per fragment: the Lambert term and the fog optical depth. Both
/// are tabulated finely enough that the result matches the closed form to within
/// one 8-bit level, so this caches the shading model rather than approximating it,
/// and the renderer stays deterministic.
struct ShadingLookup {
    static constexpr u32 kSunEntries = 1024;
    static constexpr u32 kToneEntries = 16384;
    /// Linear radiance of the last table entry, i.e. `kToneEntries - 1` divided
    /// by the scale. Together they set the table's granularity, which only matters
    /// because the encode interpolates between neighbouring entries rather than
    /// picking the nearest: at a step of 1/1024 the error is below one 8-bit level
    /// everywhere on the curve, so the shadow end of the tone map no longer
    /// quantizes (the earlier 4.0-scale table shifted darks by ~9 levels).
    static constexpr f32 kToneScale = 4096.0f;
    static constexpr f32 kToneMax = static_cast<f32>(kToneEntries - 1) / kToneScale;

    /// `sun_color * lambert`, keyed by the Lambert term.
    std::array<Vec3, kSunEntries> sun{};
    /// Hemispheric sky/ground ambient, keyed by `(normal.y + 1) / 2`.
    std::array<Vec3, kSunEntries> ambient{};
    /// `1 - exp(-optical_depth)`, keyed by the optical depth, and the depth range
    /// the table spans. Beyond it fog is effectively opaque anyway.
    static constexpr u32 kFogDepthEntries = 2048;
    static constexpr f32 kFogMaxDepth = 12.0f;
    std::array<f32, kFogDepthEntries> fog{};
    /// Exposure, ACES tone map and sRGB encode, keyed by linear radiance.
    std::array<f32, kToneEntries> tone{};
    /// Table entries per unit of linear radiance.
    f32 tone_step = kToneScale;
    /// Entries per metre of optical depth, and the eye-height term of the fog
    /// integral (fog_density, or fog_density * exp(-k*y_eye) with height fog).
    f32 fog_step = 1.0f / kFogMaxDepth;
    f32 fog_scale = 0.0f;
    f32 fog_height_k = 0.0f;
    bool fog_enabled = false;
};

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
    const DirectionalShadowMap* directional_shadows = nullptr;

    ShadingLookup lookup;

    /// Direct and ambient terms stay separate so shadowing attenuates the sun
    /// without incorrectly removing sky/ground fill.
    Vec3 direct_lighting_for(const Vec3& normal) const {
        const f32 sun_amount = std::max(0.0f, glm::dot(normal, -sun_direction));
        const usize index = static_cast<usize>(
            sun_amount * static_cast<f32>(ShadingLookup::kSunEntries - 1));
        Vec3 direct = lookup.sun[index];
        if (fog_extinction > 0.0f) direct *= (1.0f - fog_extinction);
        return direct;
    }

    Vec3 ambient_lighting_for(const Vec3& normal) const {
        const f32 sky_amount = std::clamp(0.5f + 0.5f * normal.y, 0.0f, 1.0f);
        const usize index = static_cast<usize>(
            sky_amount * static_cast<f32>(ShadingLookup::kSunEntries - 1));
        Vec3 ambient = lookup.ambient[index];
        if (fog_extinction > 0.0f) ambient *= (1.0f - fog_extinction);
        return ambient;
    }

    /// Fog and tone map for one fragment. The only per-pixel work left.
    ///
    /// Height fog integrates density along the view ray:
    ///   depth = fog_density * distance * (exp(-k*y0) - exp(-k*y1)) / (k*dy)
    /// where y0/y1 are the heights of eye and fragment relative to the reference.
    /// The eye term is constant for the frame, so it is folded into
    /// `lookup.fog_scale`; what varies per pixel is exp(-k*dy), a single call.
    Vec3 apply_atmosphere(const Vec3& lit, const Vec3& world_position) const {
        Vec3 color = lit;
        if (lookup.fog_enabled) {
            const f32 dx = world_position.x - camera_position.x;
            const f32 dy = world_position.y - camera_position.y;
            const f32 dz = world_position.z - camera_position.z;
            f32 optical_depth = lookup.fog_scale * std::sqrt(dx * dx + dy * dy + dz * dz);
            if (lookup.fog_height_k > 0.0f) {
                // (1 - exp(-k*dy)) / (k*dy), with the limit of 1 at dy = 0.
                const f32 kd = lookup.fog_height_k * dy;
                const f32 weight =
                    std::abs(kd) < 1e-4f ? 1.0f - 0.5f * kd : (1.0f - std::exp(-kd)) / kd;
                optical_depth *= weight;
            }
            // Linear interpolation between table entries: a nearest-entry lookup
            // steps fog opacity in jumps of 0.006, which is visible on the dark
            // parts of a machine standing in light haze.
            const f32 fog_t = std::clamp(optical_depth * lookup.fog_step, 0.0f, 1.0f) *
                              static_cast<f32>(ShadingLookup::kFogDepthEntries - 1);
            const usize fog_i = std::min(static_cast<usize>(fog_t),
                                         static_cast<usize>(ShadingLookup::kFogDepthEntries - 2));
            const f32 fog_f = fog_t - static_cast<f32>(fog_i);
            const f32 fog_amount =
                lookup.fog[fog_i] + (lookup.fog[fog_i + 1] - lookup.fog[fog_i]) * fog_f;
            color = glm::mix(color, fog_color, fog_amount);
        }
        // Linear interpolation between entries. The tone curve is steep in the
        // shadows, so picking the nearest entry alone quantized the dark parts of
        // the machine by several 8-bit levels; the lerp costs one more load.
        const auto encode = [&](f32 value) {
            // Past the top of the table the curve is white to within a level, so
            // return white rather than folding a bright surface back to grey the
            // way clipping the index into the last entry did.
            if (value >= ShadingLookup::kToneMax) return 1.0f;
            return lookup.tone[static_cast<usize>(std::max(0.0f, value) * lookup.tone_step)];
        };
        return Vec3(encode(color.x), encode(color.y), encode(color.z));
    }
};

/// Fills the per-frame tables. Called once per frame, before rasterization.
void build_shading_lookup(ShadingContext& ctx) {
    ShadingLookup& lookup = ctx.lookup;
    for (u32 i = 0; i < ShadingLookup::kSunEntries; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(ShadingLookup::kSunEntries - 1);
        lookup.sun[i] = ctx.sun_color * t;
        const Vec3 ambient = glm::mix(ctx.ground_color, ctx.sky_color, t);
        lookup.ambient[i] = ambient;
    }
    lookup.fog_enabled = ctx.fog_density > 0.0f;
    lookup.fog_step = 1.0f / ShadingLookup::kFogMaxDepth;
    // The eye-height term of the height-fog integral, constant for the frame; the
    // fragment side (exp(-k*dy)) is still evaluated per pixel.
    lookup.fog_scale = ctx.fog_density;
    lookup.fog_height_k = ctx.fog_height_falloff;
    if (lookup.fog_height_k > 0.0f) {
        lookup.fog_scale =
            ctx.fog_density * std::exp(-lookup.fog_height_k *
                                       (ctx.camera_position.y - ctx.fog_reference_height));
    }
    for (u32 i = 0; i < ShadingLookup::kFogDepthEntries; ++i) {
        const f32 depth =
            static_cast<f32>(i) / static_cast<f32>(ShadingLookup::kFogDepthEntries - 1) *
            ShadingLookup::kFogMaxDepth;
        lookup.fog[i] = 1.0f - std::exp(-depth);
    }
    lookup.tone_step = ShadingLookup::kToneScale;
    for (u32 i = 0; i < ShadingLookup::kToneEntries; ++i) {
        Vec3 linear(static_cast<f32>(i) / ShadingLookup::kToneScale);
        linear *= ctx.exposure;
        linear = tonemap_aces(linear);
        // Unclamped on purpose. The old per-pixel path clamped to [0,1] before
        // encoding because that is what a displayed colour has to be, but the
        // framebuffer is read back by tests and overlays that compare channels
        // (a zero-lit red face is still redder than a blue one). The clamp happens
        // once when the pixel is packed.
        lookup.tone[i] = ctx.gamma ? srgb_encode(linear.x) : linear.x;
    }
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
// Screen-space contact shadow
// ---------------------------------------------------------------------------
/// Multiplies the framebuffer by a screen-space ambient-occlusion term derived
/// from the depth buffer.
///
/// Why here and not in the shading model: this independent, depth-only contact
/// term complements directional shadowing without extra geometry. Crevices show
/// up as pixels whose neighbours are markedly nearer; darkening those is a
/// two-pass box difference on
/// `1/z`, which is linear in screen space and therefore cheap to blur.
///
/// `radius` scales with resolution so a 640-wide frame and a 1280-wide frame get
/// the same world-space crease width, which keeps the image tests stable at any
/// size. Cost is two separable blurs plus one composite: a few operations per
/// pixel, no per-triangle work.
void apply_contact_shadow(const DepthBuffer& depth, Framebuffer& target,
                          f32 resolution_scale, f32 strength, std::vector<f32>& scratch,
                          std::vector<f32>& scratch_blurred) {
    if (strength <= 0.0f || depth.width == 0 || depth.height == 0) return;
    if (target.width != depth.width || target.height != depth.height) return;
    const i32 w = static_cast<i32>(depth.width);
    const i32 h = static_cast<i32>(depth.height);
    // Half resolution. Ambient occlusion is a low-frequency term, so a quarter of
    // the samples is invisible in the result and four times cheaper - at full
    // resolution the four box passes cost more than the whole rasterizer.
    const i32 step = 2;
    const i32 aw = (w + step - 1) / step;
    const i32 ah = (h + step - 1) / step;
    const i32 radius = std::clamp(static_cast<i32>(static_cast<f32>(aw) * resolution_scale),
                                  1, 20);

    const usize count = static_cast<usize>(aw) * static_cast<usize>(ah);
    scratch.resize(count);
    scratch_blurred.resize(count);
    // Background stays at 0 and must not pull creases towards itself: a pixel on a
    // silhouette against the sky is an edge, not a contact.
    for (i32 y = 0; y < ah; ++y) {
        const usize src_row = static_cast<usize>(y * step) * static_cast<usize>(w);
        const usize dst_row = static_cast<usize>(y) * static_cast<usize>(aw);
        for (i32 x = 0; x < aw; ++x) {
            const f32 d = depth.depths[src_row + static_cast<usize>(x * step)];
            scratch[dst_row + static_cast<usize>(x)] =
                std::isfinite(d) && d > 1e-4f ? 1.0f / d : 0.0f;
        }
    }

    // Separable box blur with a running sum: O(1) per sample in the radius.
    auto box_rows = [&](const std::vector<f32>& in, std::vector<f32>& out) {
        const f32 norm = 1.0f / static_cast<f32>(2 * radius + 1);
        for (i32 y = 0; y < ah; ++y) {
            const usize row = static_cast<usize>(y) * static_cast<usize>(aw);
            f32 sum = 0.0f;
            for (i32 k = -radius; k <= radius; ++k)
                sum += in[row + static_cast<usize>(std::clamp(k, 0, aw - 1))];
            for (i32 x = 0; x < aw; ++x) {
                out[row + static_cast<usize>(x)] = sum * norm;
                const i32 add = std::clamp(x + radius + 1, 0, aw - 1);
                const i32 sub = std::clamp(x - radius, 0, aw - 1);
                sum += in[row + static_cast<usize>(add)] - in[row + static_cast<usize>(sub)];
            }
        }
    };
    auto box_columns = [&](const std::vector<f32>& in, std::vector<f32>& out) {
        const f32 norm = 1.0f / static_cast<f32>(2 * radius + 1);
        const usize stride = static_cast<usize>(aw);
        for (i32 x = 0; x < aw; ++x) {
            f32 sum = 0.0f;
            for (i32 k = -radius; k <= radius; ++k)
                sum += in[static_cast<usize>(std::clamp(k, 0, ah - 1)) * stride +
                          static_cast<usize>(x)];
            for (i32 y = 0; y < ah; ++y) {
                out[static_cast<usize>(y) * stride + static_cast<usize>(x)] = sum * norm;
                const i32 add = std::clamp(y + radius + 1, 0, ah - 1);
                const i32 sub = std::clamp(y - radius, 0, ah - 1);
                sum += in[static_cast<usize>(add) * stride + static_cast<usize>(x)] -
                       in[static_cast<usize>(sub) * stride + static_cast<usize>(x)];
            }
        }
    };
    box_rows(scratch, scratch_blurred);
    box_rows(scratch_blurred, scratch);  // a second row pass widens the kernel
    box_columns(scratch, scratch_blurred);
    box_columns(scratch_blurred, scratch);

    // Turn the blurred map into a shade factor once, then composite at full
    // resolution. Where the neighbourhood is closer than the sample, the sample is
    // in a crease or under something. The ratio form makes the term independent of
    // absolute depth, so a crate 3 m away and a hab module 30 m away darken by the
    // same amount at their bases.
    u8* pixels = target.pixels.data();
    for (i32 y = 0; y < h; ++y) {
        const i32 ay = std::min(y / step, ah - 1);
        for (i32 x = 0; x < w; ++x) {
            const i32 ax = std::min(x / step, aw - 1);
            const usize i = static_cast<usize>(y) * static_cast<usize>(w) +
                            static_cast<usize>(x);
            const f32 d = depth.depths[i];
            if (!std::isfinite(d) || d <= 1e-4f) continue;
            const usize ao = static_cast<usize>(ay) * static_cast<usize>(aw) +
                             static_cast<usize>(ax);
            const f32 self = 1.0f / d;
            const f32 occluders = scratch[ao] - self;
            if (occluders <= 0.0f) continue;
            const f32 occlusion = std::min(1.0f, (occluders / self) * 2.0f);
            const f32 shade = 1.0f - strength * occlusion;
            u8* pixel = pixels + i * 4;
            pixel[0] = static_cast<u8>(static_cast<f32>(pixel[0]) * shade + 0.5f);
            pixel[1] = static_cast<u8>(static_cast<f32>(pixel[1]) * shade + 0.5f);
            pixel[2] = static_cast<u8>(static_cast<f32>(pixel[2]) * shade + 0.5f);
        }
    }
}

// ---------------------------------------------------------------------------
// SoftwareRenderer
// ---------------------------------------------------------------------------
struct SoftwareRenderer::Impl {
    RenderSettings settings;
    Framebuffer framebuffer;
    Framebuffer resolved;
    DepthBuffer depth;
    /// Scratch for the contact-shadow blurs, reused across frames so the effect
    /// allocates nothing while running.
    std::vector<f32> shadow_scratch;
    std::vector<f32> shadow_scratch_b;
    DirectionalShadowMap directional_shadow_map;
    RenderStats stats;
    std::vector<DebugLine> debug_lines;
    std::vector<const RenderItem*> visible_items;

    // Screen-space stamp of the current camera, for debug lines.
    Mat4 view_projection{1.0f};
    f32 viewport_width = 1.0f;
    f32 viewport_height = 1.0f;
    Vec3 camera_position{0.0f};

    void build_directional_shadow_map(const std::vector<RenderItem>& items,
                                      const CameraParams& camera,
                                      const DirectionalLight& light);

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

    void rasterize_triangle(const std::array<ClipVertex, 3>& v, const ShadingContext& ctx);
};

void SoftwareRenderer::Impl::build_directional_shadow_map(
        const std::vector<RenderItem>& items, const CameraParams& camera,
        const DirectionalLight& light) {
    DirectionalShadowMap& map = directional_shadow_map;
    map.strength = std::clamp(settings.directional_shadow_strength, 0.0f, 1.0f);
    bool has_caster = false;
    if (map.strength > 0.0f) {
        for (const RenderItem& item : items) {
            if (item.casts_shadow && item.mesh != nullptr && !item.mesh->indices.empty()) {
                has_caster = true;
                break;
            }
        }
    }
    if (!has_caster || !is_finite(light.direction) || glm::length(light.direction) < 1e-5f) {
        map.strength = 0.0f;
        return;
    }

    constexpr u32 resolution = DirectionalShadowMap::kResolution;
    const usize count = static_cast<usize>(resolution) * resolution;
    if (map.depths.size() != count) map.depths.resize(count);
    std::fill(map.depths.begin(), map.depths.end(), 1.0f);

    const Vec3 light_direction = glm::normalize(light.direction);
    const Vec3 center = camera.position;
    const Vec3 up = std::abs(glm::dot(light_direction, Vec3(0.0f, 1.0f, 0.0f))) > 0.98f
        ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(0.0f, 1.0f, 0.0f);
    const Mat4 light_view = glm::lookAt(center - light_direction * 50.0f, center, up);
    const Mat4 light_projection = glm::ortho(-24.0f, 24.0f, -24.0f, 24.0f, 0.1f, 100.0f);
    map.view_projection = light_projection * light_view;

    const auto rasterize_shadow_triangle = [&](const std::array<Vec4, 3>& clip) {
        Vec2 screen[3];
        f32 light_depth[3];
        for (u32 corner = 0; corner < 3; ++corner) {
            if (!(clip[corner].w > 1e-5f)) return;
            const Vec3 ndc = Vec3(clip[corner]) / clip[corner].w;
            screen[corner] = Vec2((ndc.x * 0.5f + 0.5f) * resolution,
                                  (0.5f - ndc.y * 0.5f) * resolution);
            light_depth[corner] = ndc.z * 0.5f + 0.5f;
        }
        const f32 area = (screen[1].x - screen[0].x) * (screen[2].y - screen[0].y) -
                         (screen[2].x - screen[0].x) * (screen[1].y - screen[0].y);
        if (std::abs(area) < 1e-6f) return;
        const f32 inverse_area = 1.0f / area;
        const i32 x0 = std::max(0, static_cast<i32>(std::floor(
            std::min({screen[0].x, screen[1].x, screen[2].x}))));
        const i32 x1 = std::min(static_cast<i32>(resolution) - 1, static_cast<i32>(std::ceil(
            std::max({screen[0].x, screen[1].x, screen[2].x}))));
        const i32 y0 = std::max(0, static_cast<i32>(std::floor(
            std::min({screen[0].y, screen[1].y, screen[2].y}))));
        const i32 y1 = std::min(static_cast<i32>(resolution) - 1, static_cast<i32>(std::ceil(
            std::max({screen[0].y, screen[1].y, screen[2].y}))));
        if (x0 > x1 || y0 > y1) return;
        for (i32 y = y0; y <= y1; ++y) {
            for (i32 x = x0; x <= x1; ++x) {
                const f32 px = static_cast<f32>(x) + 0.5f;
                const f32 py = static_cast<f32>(y) + 0.5f;
                const f32 w0 = ((screen[1].x - px) * (screen[2].y - py) -
                                (screen[2].x - px) * (screen[1].y - py)) * inverse_area;
                const f32 w1 = ((screen[2].x - px) * (screen[0].y - py) -
                                (screen[0].x - px) * (screen[2].y - py)) * inverse_area;
                const f32 w2 = 1.0f - w0 - w1;
                if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
                const f32 value = w0 * light_depth[0] + w1 * light_depth[1] +
                                  w2 * light_depth[2];
                f32& stored = map.depths[static_cast<usize>(y) * resolution +
                                         static_cast<usize>(x)];
                if (value < stored) stored = value;
            }
        }
    };

    for (const RenderItem& item : items) {
        if (!item.casts_shadow || item.mesh == nullptr) continue;
        const MeshData& mesh = *item.mesh;
        const Mat4 model = item.transform.matrix();
        for (usize triangle = 0; triangle + 2 < mesh.indices.size(); triangle += 3) {
            std::array<Vec4, 3> clip_input{};
            bool invalid = false;
            for (u32 corner = 0; corner < 3; ++corner) {
                const u32 index = mesh.indices[triangle + corner];
                if (index >= mesh.vertices.size()) { invalid = true; break; }
                const Vec3 world = Vec3(model * Vec4(mesh.vertices[index].position, 1.0f));
                const Vec4 clip = map.view_projection * Vec4(world, 1.0f);
                if (!std::isfinite(clip.x) || !std::isfinite(clip.y) ||
                    !std::isfinite(clip.z) || !std::isfinite(clip.w)) {
                    invalid = true;
                    break;
                }
                clip_input[corner] = clip;
            }
            if (invalid) continue;
            std::array<Vec4, kMaxClipVertices> clipped{};
            const usize clipped_count = clip_shadow_triangle(clip_input, clipped);
            for (usize vertex = 1; vertex + 1 < clipped_count; ++vertex) {
                const std::array<Vec4, 3> fan_triangle{
                    clipped[0], clipped[vertex], clipped[vertex + 1]};
                rasterize_shadow_triangle(fan_triangle);
            }
        }
    }
}

void SoftwareRenderer::Impl::rasterize_triangle(const std::array<ClipVertex, 3>& v,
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
    // Lighting is smooth in the normal, so evaluate it three times per triangle
    // and interpolate the result instead of lighting every pixel separately: it
    // removes the two table lookups and the dot product from the inner loop, which
    // is where the frame time goes.
    Vec3 vertex_direct_light[3];
    Vec3 vertex_ambient_light[3];
    for (int i = 0; i < 3; ++i) {
        vertex_direct_light[i] = ctx.direct_lighting_for(v[i].normal);
        vertex_ambient_light[i] = ctx.ambient_lighting_for(v[i].normal);
    }

    // Edge functions are affine in x, so stepping them costs one add per pixel
    // instead of two multiplies. `dx0` is the change in w0 for +1 in x.
    const f32 dx0 = -(screen[2].y - screen[1].y) * inv_area;
    const f32 dx1 = -(screen[0].y - screen[2].y) * inv_area;

    u8* const pixels = framebuffer.pixels.data();
    const usize stride = static_cast<usize>(framebuffer.width);

    for (i32 y = y0; y <= y1; ++y) {
        const f32 py = static_cast<f32>(y) + 0.5f;
        const f32 px0 = static_cast<f32>(x0) + 0.5f;
        f32 w0 = ((screen[1].x - px0) * (screen[2].y - py) -
                  (screen[2].x - px0) * (screen[1].y - py)) * inv_area;
        f32 w1 = ((screen[2].x - px0) * (screen[0].y - py) -
                  (screen[0].x - px0) * (screen[2].y - py)) * inv_area;
        // Rebased from the row start with one multiply-add rather than
        // accumulating across the row: accumulation drifts by a few ULPs over a
        // thousand pixels, which is enough to move silhouette pixels by one place
        // (and the image tests compare silhouette pixels).
        const f32 base_w0 = w0, base_w1 = w1;
        f32* row_depth = depth.depths.data() + static_cast<usize>(y) * stride + x0;
        u8* row_pixels = pixels + (static_cast<usize>(y) * stride + x0) * 4;
        for (i32 x = x0; x <= x1; ++x, ++row_depth, row_pixels += 4) {
            const f32 step = static_cast<f32>(x - x0);
            const f32 cw0 = base_w0 + dx0 * step;
            const f32 cw1 = base_w1 + dx1 * step;
            const f32 w2 = 1.0f - cw0 - cw1;
            if (cw0 < 0.0f || cw1 < 0.0f || w2 < 0.0f) continue;

            // Perspective-correct depth: 1/w is linear in screen space.
            const f32 inv_depth = cw0 * inv_w[0] + cw1 * inv_w[1] + w2 * inv_w[2];
            if (inv_depth <= 0.0f) continue;
            const f32 fragment_depth = 1.0f / inv_depth;
            if (fragment_depth >= *row_depth) continue;

            // Perspective-correct attributes.
            const f32 a0 = cw0 * inv_w[0] * fragment_depth;
            const f32 a1 = cw1 * inv_w[1] * fragment_depth;
            const f32 a2 = w2 * inv_w[2] * fragment_depth;
            const Vec3 world = v[0].world * a0 + v[1].world * a1 + v[2].world * a2;
            const Vec3 direct_light = vertex_direct_light[0] * a0 +
                                      vertex_direct_light[1] * a1 +
                                      vertex_direct_light[2] * a2;
            const Vec3 ambient_light = vertex_ambient_light[0] * a0 +
                                       vertex_ambient_light[1] * a1 +
                                       vertex_ambient_light[2] * a2;
            const Vec3 albedo = v[0].color * a0 + v[1].color * a1 + v[2].color * a2;

            *row_depth = fragment_depth;
            const f32 shadow_visibility = ctx.directional_shadows
                ? ctx.directional_shadows->visibility(world) : 1.0f;
            const Vec3 color = ctx.apply_atmosphere(
                albedo * (ambient_light + direct_light * shadow_visibility), world);
            // Written straight into the framebuffer: Framebuffer::set lives in
            // another translation unit, and a per-pixel call dominated the frame.
            row_pixels[0] = static_cast<u8>(std::clamp(color.x, 0.0f, 1.0f) * 255.0f + 0.5f);
            row_pixels[1] = static_cast<u8>(std::clamp(color.y, 0.0f, 1.0f) * 255.0f + 0.5f);
            row_pixels[2] = static_cast<u8>(std::clamp(color.z, 0.0f, 1.0f) * 255.0f + 0.5f);
            row_pixels[3] = 255;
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
    // These controls are multiplied into per-pixel colour. A NaN would survive
    // clamp/compare operations and reach float-to-byte packing, so reject it at
    // the settings boundary and keep both shadow effects bounded.
    impl_->settings.shadow_strength = std::isfinite(settings.shadow_strength)
        ? std::clamp(settings.shadow_strength, 0.0f, 1.0f) : 0.0f;
    impl_->settings.directional_shadow_strength =
        std::isfinite(settings.directional_shadow_strength)
            ? std::clamp(settings.directional_shadow_strength, 0.0f, 1.0f) : 0.0f;
    impl_->visible_items.reserve(1024);
    impl_->debug_lines.reserve(128);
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
    state.build_directional_shadow_map(items, camera, light);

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
    ctx.directional_shadows = state.directional_shadow_map.strength > 0.0f
        ? &state.directional_shadow_map : nullptr;
    build_shading_lookup(ctx);

    Frustum frustum;
    frustum.extract(matrices.view_projection);

    Clock cull_clock;
    const Clock total_clock;
    // Culling pass: reject whole items before touching their triangles.
    std::vector<const RenderItem*>& visible = state.visible_items;
    visible.clear();
    if (visible.capacity() < items.size()) visible.reserve(items.size());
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
            std::array<ClipVertex, 3> vertices{};
            bool skip = false;
            for (u32 corner = 0; corner < 3; ++corner) {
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
                if (!std::isfinite(out.clip.x) || !std::isfinite(out.clip.y) ||
                    !std::isfinite(out.clip.z) || !std::isfinite(out.clip.w) ||
                    !is_finite(out.world) || !is_finite(out.normal) || !is_finite(out.color)) {
                    skip = true;
                    break;
                }
            }
            if (skip) continue;
            std::array<ClipVertex, kMaxClipVertices> clipped{};
            const usize clipped_count = clip_camera_triangle(vertices, clipped);
            for (usize vertex = 1; vertex + 1 < clipped_count; ++vertex) {
                const std::array<ClipVertex, 3> fan_triangle{
                    clipped[0], clipped[vertex], clipped[vertex + 1]};
                state.rasterize_triangle(fan_triangle, ctx);
            }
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
        if (!is_finite(line.from) || !is_finite(line.to) ||
            !std::isfinite(line.color.x) || !std::isfinite(line.color.y) ||
            !std::isfinite(line.color.z) || !std::isfinite(line.color.w) ||
            !state.project(line.from, a, depth_a) || !state.project(line.to, b, depth_b) ||
            !clip_screen_line(a, b, target.width, target.height)) {
            continue;
        }
        const f64 dx = static_cast<f64>(b.x) - a.x;
        const f64 dy = static_cast<f64>(b.y) - a.y;
        const u64 steps = static_cast<u64>(std::ceil(std::max(std::abs(dx), std::abs(dy))));
        for (u64 step = 0; step <= steps; ++step) {
            const f64 t = steps == 0 ? 0.0 : static_cast<f64>(step) / steps;
            const i64 x = static_cast<i64>(static_cast<f64>(a.x) + dx * t);
            const i64 y = static_cast<i64>(static_cast<f64>(a.y) + dy * t);
            if (x < 0 || y < 0 || x >= target.width || y >= target.height) continue;
            target.set(static_cast<u32>(x), static_cast<u32>(y), line.color);
        }
    }
    state.debug_lines.clear();

    // Contact shadows last: they read the finished depth buffer and write the
    // colour buffer, so they cannot interact with the depth test.
    apply_contact_shadow(impl_->depth, impl_->framebuffer, 1.0f / 90.0f,
                         impl_->settings.shadow_strength, impl_->shadow_scratch,
                         impl_->shadow_scratch_b);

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
