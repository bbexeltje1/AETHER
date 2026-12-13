#pragma once
// AETHER Engine -- render device abstraction and software rasterizer.
//
// Why a software backend first?
//
//   The engine has to be verifiable in environments without a GPU (CI, headless
//   servers, this development sandbox). A software rasterizer gives the whole
//   pipeline -- culling, clipping, lighting, depth, tone mapping -- a real,
//   inspectable implementation that tests can assert against pixel by pixel.
//   The same `RenderDevice` interface is what a bgfx backend implements later; no
//   gameplay or scene code changes when that lands.
//
// This is not a stub. It rasterizes triangles, interpolates perspective-correct
// attributes, does per-pixel Lambert + hemispheric ambient lighting, exponential
// fog driven by weather, ACES tone mapping, gamma, and writes PNG output.

#include <Aether/Assets/MeshBuilder.h>
#include <Aether/Core/Math.h>
#include <Aether/Core/Platform.h>

#include <memory>
#include <string>
#include <vector>

namespace aether::render {

/// sRGB-ish RGBA colour, 8 bits per channel, row 0 at the top of the image.
struct Framebuffer {
    u32 width = 0;
    u32 height = 0;
    /// Tightly packed RGBA8, size = width * height * 4.
    std::vector<u8> pixels;

    void resize(u32 w, u32 h);
    bool empty() const { return pixels.empty(); }

    void set(u32 x, u32 y, const Vec4& color);
    Vec4 get(u32 x, u32 y) const;
    /// Reads a pixel with bounds clamping, so filters never read out of range.
    Vec4 get_clamped(i32 x, i32 y) const;

    /// Writes a PNG (8-bit RGBA, no interlacing) with the built-in encoder.
    bool save_png(const std::string& path, std::string* error = nullptr) const;
    /// Downsample by an integer factor with a box filter. Used to resolve the
    /// supersampled render target back to the requested output size; a factor of
    /// 1 returns the image unchanged. Returns false if the factor does not divide
    /// the dimensions exactly.
    bool downsample(u32 factor, Framebuffer& out) const;
    /// Loads a PNG written by save_png (used by tests to verify round trips).
    bool load_png(const std::string& path, std::string* error = nullptr);
};

/// Depth buffer with a "far" value of +infinity: nothing can be in front of it,
/// so no clearing is required per frame.
struct DepthBuffer {
    u32 width = 0;
    u32 height = 0;
    std::vector<f32> depths;

    void resize(u32 w, u32 h);
    void clear();
};

struct DirectionalLight {
    Vec3 direction{-0.4f, -0.8f, -0.45f};  ///< pointing *from* the sky
    Vec3 color{1.0f, 0.96f, 0.88f};
    f32 intensity = 1.1f;
};

struct SkyLighting {
    Vec3 sky_color{0.55f, 0.62f, 0.75f};
    Vec3 ground_color{0.22f, 0.18f, 0.14f};
    f32 intensity = 0.45f;
};

struct FogSettings {
    Vec3 color{0.72f, 0.62f, 0.50f};
    /// Density in 1/metres; 0 disables fog.
    f32 density = 0.0f;
    /// Uniform absorption applied to every surface regardless of distance, 0..1.
    /// Models short-range extinction in dense suspended dust.
    f32 extinction = 0.0f;
    /// Height falloff: fog thins with altitude. 0 = uniform.
    f32 height_falloff = 0.0f;
    f32 reference_height = 0.0f;
};

struct RenderSettings {
    u32 width = 1280;
    u32 height = 720;
    /// Supersampling factor: 1 = off, 2 = 4x pixels (slow but crisp tests).
    u32 supersample = 1;
    f32 exposure = 1.0f;
    /// sRGB encode the final image. Off is useful for numeric tests.
    bool gamma_correct = true;
    bool draw_wireframe = false;
    /// Screen-space ambient occlusion strength, 0 disables it.
    ///
    /// The scene is flat shaded with per-vertex colours and there is no shadow
    /// map, so geometry that meets the ground - a hab module, a crate, a wheel -
    /// had no contact shadow and read as a cardboard cut-out pasted onto the sand.
    /// This darkens creases from the depth buffer alone (a difference of Gaussian
    /// on inverse depth), which needs no extra geometry, no lighting pass and no
    /// per-object work, and is deterministic: the same frame always produces the
    /// same bytes, which the image tests depend on.
    f32 shadow_strength = 0.0f;
};

/// A transform + mesh pair submitted for drawing. The mesh is owned by the
/// caller (an asset cache, or the terrain), matching how a GPU backend would
/// reference an uploaded buffer.
struct RenderItem {
    const MeshData* mesh = nullptr;
    /// Local transform. In camera-relative mode its translation is ignored when
    /// `use_world_position` is set.
    Transform transform;
    /// Per-item tint multiplied into vertex colour. White for no tint.
    Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
    /// Optional: skip drawing when false (e.g. culled upstream).
    bool visible = true;
    /// Absolute 64-bit world position. When `use_world_position` is true and
    /// the camera is in world-origin mode, the renderer computes
    /// `position_world_m - camera.position_world_m` in double and uses that
    /// small offset as the model translation.
    DVec3 position_world_m{0.0};
    bool use_world_position = false;
};

struct RenderStats {
    u64 triangles_submitted = 0;
    u64 triangles_after_culling = 0;
    u64 triangles_rasterized = 0;
    u64 pixels_shaded = 0;
    u32 draw_calls = 0;
    u32 items_culled = 0;
    f32 cull_time_ms = 0.0f;
    f32 raster_time_ms = 0.0f;
    f32 total_time_ms = 0.0f;
};

/// A backend-agnostic renderer interface.
class RenderDevice {
public:
    virtual ~RenderDevice() = default;
    virtual bool initialize(const RenderSettings& settings, std::string* error) = 0;
    virtual void shutdown() = 0;
    /// Draws the scene into the internal framebuffer.
    virtual void render(const CameraParams& camera, const std::vector<RenderItem>& items,
                        const DirectionalLight& light, const SkyLighting& sky,
                        const FogSettings& fog, const Vec3& fog_origin) = 0;
    virtual const Framebuffer& framebuffer() const = 0;
    /// The display-resolution image: identical to framebuffer() for backends
    /// without supersampling. Backends that render at a higher internal
    /// resolution override this to return the resolved image, so callers never
    /// need to know or care whether supersampling is active.
    virtual const Framebuffer& resolved_framebuffer() const { return framebuffer(); }
    virtual const RenderStats& stats() const = 0;
    virtual const char* backend_name() const = 0;
    /// Submits a world-space debug line for the next frame. Backends that cannot
    /// draw lines (or do not want to pay for them) may ignore it; the default is
    /// a no-op so this never becomes a required capability.
    virtual void submit_debug_line(const Vec3& from, const Vec3& to, const Vec4& color) {
        (void)from;
        (void)to;
        (void)color;
    }
};

/// CPU rasterizer. Deterministic: identical input produces identical pixels,
/// which is what makes image tests meaningful.
class SoftwareRenderer final : public RenderDevice {
public:
    SoftwareRenderer();
    ~SoftwareRenderer() override;

    bool initialize(const RenderSettings& settings, std::string* error) override;
    void shutdown() override;
    void render(const CameraParams& camera, const std::vector<RenderItem>& items,
                const DirectionalLight& light, const SkyLighting& sky,
                const FogSettings& fog, const Vec3& fog_origin) override;
    const Framebuffer& framebuffer() const override;
    const RenderStats& stats() const override;
    const char* backend_name() const override { return "software"; }
    void submit_debug_line(const Vec3& from, const Vec3& to, const Vec4& color) override;

    /// Fills the framebuffer with a vertical sky gradient (cheap background).
    void clear_to_sky(const SkyLighting& sky, f32 sun_elevation);
    /// Draws a world-space debug line (grids, axes, collision shapes).
    void draw_line(const Vec3& a, const Vec3& b, const Vec4& color);
    /// Draws a wireframe box (collision proxy visualisation).
    void draw_aabb(const Aabb& box, const Vec4& color);

    /// The resolved (downsampled) image at the requested settings.width x
    /// settings.height. With supersample 1 this is the framebuffer itself.
    const Framebuffer& resolved_framebuffer() const override;
    /// Box-filters the supersampled framebuffer into the resolved image.
    /// Idempotent; rendering again invalidates the result.
    bool resolve();

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

/// A world-space line submitted for debug drawing. Stored separately from meshes
/// so debug geometry never contaminates asset meshes.
struct DebugLine {
    Vec3 from;
    Vec3 to;
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
};

/// Deterministic noise applied before fog, used to make dust visible in a still
/// frame. Not used in tests that compare exact pixels.
u32 value_hash_u32(u32 x);

/// Converts an sRGB-authored colour to linear light.
///
/// Colour values everywhere in this engine (material palettes, fog colours, sky
/// gradients) are authored the way an artist would type them: as sRGB. Shading
/// happens in linear light, so every authored colour crosses this function
/// exactly once, at the boundary. Skipping it makes a "dark ochre" (0.42) render
/// at 0.68 after the output transfer function -- which is why dust storms used to
/// look like bright milk.
Vec3 srgb_to_linear(const Vec3& srgb);
/// Converts linear light to sRGB, for writing final pixels.
Vec3 linear_to_srgb(const Vec3& linear);

}  // namespace aether::render
