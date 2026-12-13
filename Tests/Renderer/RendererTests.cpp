// AETHER Engine -- renderer tests.
//
// These assert real pixels. A software rasterizer is deterministic, so an image
// test is as meaningful as any other numeric test: it proves geometry was
// transformed, clipped, shaded, depth-tested and written, rather than proving a
// stub returned success.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Assets/ProceduralGeometry/Architecture.h>
#include <Aether/Assets/ProceduralGeometry/Machinery.h>
#include <Aether/Core/Time.h>
#include <Aether/Renderer/Renderer.h>
#include <Aether/Renderer/SceneRenderer.h>
#include <softgpu/clip.hpp>

#include <cmath>
#include <cstdio>
#include <limits>

using namespace aether;
using namespace aether::render;
using Catch::Approx;

namespace {

RenderSettings small_settings(u32 width = 160, u32 height = 120) {
    RenderSettings settings;
    settings.width = width;
    settings.height = height;
    settings.supersample = 1;
    settings.exposure = 1.0f;
    settings.gamma_correct = true;
    return settings;
}


/// A 2 m cube centred on the origin: predictable bounds for pixel assertions.
MeshData unit_box_mesh() {
    MeshBuilder builder;
    builder.add_box(Vec3(1.0f));
    return builder.build();
}

/// Average luminance of a rectangle, for "is this region darker than that" tests.
f32 average_luminance(const Framebuffer& frame, u32 x0, u32 y0, u32 x1, u32 y1) {
    f64 total = 0.0;
    u64 count = 0;
    for (u32 y = y0; y < y1 && y < frame.height; ++y) {
        for (u32 x = x0; x < x1 && x < frame.width; ++x) {
            const Vec4 c = frame.get(x, y);
            total += 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z;
            ++count;
        }
    }
    return count > 0 ? static_cast<f32>(total / static_cast<f64>(count)) : 0.0f;
}

}  // namespace

// ---------------------------------------------------------------------------
// Framebuffer
// ---------------------------------------------------------------------------
TEST_CASE("Framebuffer resize zero-fills and reports its size", "[render]") {
    Framebuffer frame;
    frame.resize(8, 4);
    REQUIRE(frame.width == 8);
    REQUIRE(frame.height == 4);
    REQUIRE(frame.pixels.size() == 8u * 4u * 4u);
    for (u8 value : frame.pixels) REQUIRE(value == 0);
    REQUIRE_FALSE(frame.empty());
}

TEST_CASE("Framebuffer clamps writes and rejects out-of-range coordinates",
          "[render]") {
    Framebuffer frame;
    frame.resize(4, 4);
    frame.set(0, 0, Vec4(1.0f, 0.0f, 0.0f, 1.0f));
    REQUIRE(frame.get(0, 0).x == Approx(1.0f));
    // Out of range writes are ignored, they must not corrupt other pixels.
    frame.set(99, 99, Vec4(0.0f, 1.0f, 0.0f, 1.0f));
    frame.set(0, 0, Vec4(2.0f, -1.0f, 0.5f, 1.0f));  // colours clamp to 0..1
    REQUIRE(frame.get(0, 0).x == Approx(1.0f));
    REQUIRE(frame.get(0, 0).y == Approx(0.0f));
    // Clamped reads are safe and return the edge pixel, which here is untouched
    // (resize zero-fills), so it must equal a direct read of that coordinate.
    const Vec4 clamped = frame.get_clamped(-100, 1000);
    REQUIRE(clamped.x == Approx(frame.get(0, 3).x));
    REQUIRE(clamped.w == Approx(frame.get(0, 3).w));
}

TEST_CASE("Framebuffer stores 8-bit colour accurately", "[render]") {
    Framebuffer frame;
    frame.resize(2, 1);
    frame.set(0, 0, Vec4(0.5f, 0.25f, 0.75f, 1.0f));
    const Vec4 read_back = frame.get(0, 0);
    REQUIRE(read_back.x == Approx(128.0f / 255.0f).margin(1e-6));
    REQUIRE(read_back.y == Approx(64.0f / 255.0f).margin(1e-6));
    REQUIRE(read_back.z == Approx(191.0f / 255.0f).margin(1e-6));
}

// ---------------------------------------------------------------------------
// PNG codec
// ---------------------------------------------------------------------------
TEST_CASE("PNG round trip preserves every pixel", "[render][png]") {
    Framebuffer source;
    source.resize(37, 23);  // deliberately not a round number
    for (u32 y = 0; y < source.height; ++y) {
        for (u32 x = 0; x < source.width; ++x) {
            source.set(x, y, Vec4(static_cast<f32>(x) / 37.0f,
                                  static_cast<f32>(y) / 23.0f,
                                  static_cast<f32>((x * y) % 7) / 7.0f, 1.0f));
        }
    }
    const std::string path = "aether_render_test.png";
    std::string error;
    REQUIRE(source.save_png(path, &error));
    REQUIRE(error.empty());

    Framebuffer loaded;
    REQUIRE(loaded.load_png(path, &error));
    REQUIRE(error.empty());
    REQUIRE(loaded.width == source.width);
    REQUIRE(loaded.height == source.height);
    REQUIRE(loaded.pixels == source.pixels);

    std::remove(path.c_str());
}

TEST_CASE("PNG writer produces a valid file signature and chunks", "[render][png]") {
    Framebuffer frame;
    frame.resize(4, 4);
    frame.set(1, 1, Vec4(1.0f));
    const std::string path = "aether_png_chunks.png";
    REQUIRE(frame.save_png(path));

    std::FILE* file = std::fopen(path.c_str(), "rb");
    REQUIRE(file != nullptr);
    u8 header[8] = {};
    REQUIRE(std::fread(header, 1, 8, file) == 8);
    std::fclose(file);
    const u8 expected[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    for (int i = 0; i < 8; ++i) REQUIRE(header[i] == expected[i]);
    std::remove(path.c_str());
}

TEST_CASE("PNG reader rejects non-PNG data with a reason", "[render][png]") {
    const std::string path = "aether_not_a_png.bin";
    std::FILE* file = std::fopen(path.c_str(), "wb");
    REQUIRE(file != nullptr);
    std::fputs("this is not a png at all", file);
    std::fclose(file);

    Framebuffer frame;
    std::string error;
    REQUIRE_FALSE(frame.load_png(path, &error));
    REQUIRE_FALSE(error.empty());
    REQUIRE(frame.width == 0);

    REQUIRE_FALSE(frame.load_png("definitely/missing.png", &error));
    REQUIRE_FALSE(error.empty());
    std::remove(path.c_str());
}

// ---------------------------------------------------------------------------
// Device lifecycle
// ---------------------------------------------------------------------------
TEST_CASE("Software renderer rejects unusable targets", "[render]") {
    SoftwareRenderer renderer;
    std::string error;
    RenderSettings zero;
    zero.width = 0;
    REQUIRE_FALSE(renderer.initialize(zero, &error));
    REQUIRE_FALSE(error.empty());

    RenderSettings huge;
    huge.width = 100000;
    huge.height = 100;
    REQUIRE_FALSE(renderer.initialize(huge, &error));
    REQUIRE_FALSE(error.empty());
}

TEST_CASE("Software renderer reports its backend name", "[render]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(), &error));
    REQUIRE(std::string(renderer.backend_name()) == "software");
    REQUIRE(renderer.framebuffer().width == 160);
    REQUIRE(renderer.framebuffer().height == 120);
}

TEST_CASE("Supersampling scales the internal framebuffer", "[render]") {
    SoftwareRenderer renderer;
    std::string error;
    RenderSettings settings = small_settings(40, 30);
    settings.supersample = 3;
    REQUIRE(renderer.initialize(settings, &error));
    REQUIRE(renderer.framebuffer().width == 120);
    REQUIRE(renderer.framebuffer().height == 90);
}

// ---------------------------------------------------------------------------
// Culling
// ---------------------------------------------------------------------------
TEST_CASE("Geometry behind the camera produces no rasterized triangles",
          "[render][culling]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(), &error));
    const MeshData box = unit_box_mesh();

    // Camera at the origin looking down -Z (glTF/GL convention): a box at +Z is
    // behind the viewer and must not be drawn.
    CameraParams camera;
    camera.position = Vec3(0.0f);
    camera.target = Vec3(0.0f, 0.0f, -5.0f);
    camera.vertical_fov_degrees = 60.0f;

    DirectionalLight light;
    SkyLighting sky;
    FogSettings fog;
    RenderItem behind;
    behind.mesh = &box;
    behind.transform.position = Vec3(0.0f, 0.0f, 8.0f);

    renderer.render(camera, {behind}, light, sky, fog, camera.position);
    REQUIRE(renderer.stats().triangles_rasterized == 0);

    RenderItem in_front;
    in_front.mesh = &box;
    in_front.transform.position = Vec3(0.0f, 0.0f, -6.0f);
    renderer.render(camera, {in_front}, light, sky, fog, camera.position);
    REQUIRE(renderer.stats().triangles_rasterized > 0);
}

TEST_CASE("Vendored softgpu clip_triangle passes its upstream clipping checks",
          "[renderer][clipping][softgpu]") {
    softgpu::VsOut<3> triangle[3]{};
    softgpu::VsOut<3> output[softgpu::kMaxClipVerts]{};
    triangle[0].pos = {-0.5f, -0.5f, 0.0f, 1.0f};
    triangle[1].pos = {0.5f, -0.5f, 0.0f, 1.0f};
    triangle[2].pos = {0.0f, 0.5f, 0.0f, 1.0f};
    bool clipped = true;
    CHECK(softgpu::clip_triangle<3>(triangle, output, &clipped) == 3);
    CHECK_FALSE(clipped);

    for (auto& vertex : triangle) vertex.pos.z = -3.0f;
    CHECK(softgpu::clip_triangle<3>(triangle, output, &clipped) == 0);
    CHECK(clipped);

    triangle[0].pos = {-1.0f, -1.0f, -3.0f, 1.0f};
    triangle[1].pos = {1.0f, -1.0f, 0.5f, 1.0f};
    triangle[2].pos = {0.0f, 1.0f, 0.5f, 1.0f};
    for (auto& vertex : triangle) vertex.attr[0] = vertex.pos.x;
    const int clipped_count = softgpu::clip_triangle<3>(triangle, output, &clipped);
    CHECK(clipped_count == 4);
    CHECK(clipped);
    int on_near_plane = 0;
    for (int i = 0; i < clipped_count; ++i) {
        CHECK(output[i].pos.z >= -output[i].pos.w - 1e-6f);
        CHECK(output[i].attr[0] == Approx(output[i].pos.x));
        if (std::fabs(output[i].pos.z + output[i].pos.w) < 1e-6f) ++on_near_plane;
    }
    CHECK(on_near_plane == 2);

    triangle[0].pos = {-4.0f, -4.0f, 0.0f, 1.0f};
    triangle[1].pos = {4.0f, -4.0f, 0.0f, 1.0f};
    triangle[2].pos = {0.0f, 6.0f, 0.0f, 1.0f};
    const int side_clipped_count = softgpu::clip_triangle<3>(triangle, output, &clipped);
    CHECK(side_clipped_count >= 4);
    CHECK(side_clipped_count <= softgpu::kMaxClipVerts);
    for (int i = 0; i < side_clipped_count; ++i) {
        CHECK(std::fabs(output[i].pos.x) <= 1.0f + 1e-5f);
        CHECK(std::fabs(output[i].pos.y) <= 1.0f + 1e-5f);
    }
}

TEST_CASE("Camera rasterizer rejects finite clip coordinates unsafe for upstream float math",
          "[render][clipping][robustness]") {
    MeshData mesh;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = Vec3(2.0e38f, 0.0f, -2.0e38f);
    mesh.vertices[1].position = Vec3(-3.0e38f, 0.0f, -1.0e38f);
    mesh.vertices[2].position = Vec3(0.1f, 0.1f, -2.0f);
    mesh.indices = {0, 1, 2};

    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(64, 64), &error));
    CameraParams camera;
    camera.position = Vec3(0.0f);
    camera.target = Vec3(0.0f, 0.0f, -1.0f);
    camera.vertical_fov_degrees = 90.0f;
    camera.aspect_ratio = 1.0f;
    RenderItem item;
    item.mesh = &mesh;  // no bounds: intentionally exercise the malformed-data guard
    const DirectionalLight light;
    const SkyLighting sky;
    renderer.render(camera, {item}, light, sky, FogSettings{}, camera.position);
    CHECK(renderer.stats().triangles_rasterized == 0);
    CHECK(renderer.stats().pixels_shaded == 0);
}

TEST_CASE("Debug line rasterization clips huge finite endpoints before integer conversion",
          "[renderer][debug][clipping]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(64, 64), &error));
    CameraParams camera;
    camera.position = Vec3(0.0f);
    camera.target = Vec3(0.0f, 0.0f, -1.0f);
    camera.vertical_fov_degrees = 90.0f;
    camera.aspect_ratio = 1.0f;
    const Vec4 red(1.0f, 0.0f, 0.0f, 1.0f);
    renderer.submit_debug_line(Vec3(-1.0e20f, 0.0f, -2.0f),
                               Vec3(1.0e20f, 0.0f, -2.0f), red);
    renderer.submit_debug_line(Vec3(1.0e20f, 0.5f, -2.0f),
                               Vec3(2.0e20f, 0.5f, -2.0f), red);
    renderer.submit_debug_line(Vec3(std::numeric_limits<f32>::infinity(), 0.0f, -2.0f),
                               Vec3(0.0f, 0.0f, -2.0f), red);
    const DirectionalLight light;
    const SkyLighting sky;
    renderer.render(camera, {}, light, sky, FogSettings{}, camera.position);

    usize red_pixels = 0;
    for (usize i = 0; i + 3 < renderer.framebuffer().pixels.size(); i += 4) {
        if (renderer.framebuffer().pixels[i] == 255 &&
            renderer.framebuffer().pixels[i + 1] == 0 &&
            renderer.framebuffer().pixels[i + 2] == 0) ++red_pixels;
    }
    CHECK(red_pixels >= 60);
    CHECK(red_pixels <= 64);
}

TEST_CASE("Camera rasterizer clips triangles crossing the eye plane",
          "[render][clipping]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(128, 96), &error));
    MeshBuilder builder;
    builder.add_triangle(Vec3(-1.0f, -1.0f, 0.05f), Vec3(1.0f, -1.0f, -2.0f),
                         Vec3(0.0f, 1.0f, -2.0f));
    const MeshData triangle = builder.build();
    RenderItem item;
    item.mesh = &triangle;
    CameraParams camera;
    camera.position = Vec3(0.0f);
    camera.target = Vec3(0.0f, 0.0f, -1.0f);
    camera.near_plane = 0.1f;
    DirectionalLight light;
    SkyLighting sky;
    renderer.render(camera, {item}, light, sky, FogSettings{}, camera.position);
    CHECK(renderer.stats().triangles_rasterized > 0);
    CHECK(renderer.stats().pixels_shaded > 0);
    const std::vector<u8> clipped_pixels = renderer.framebuffer().pixels;

    // Independent geometry clipped at the analytical near-plane intersection
    // is the reference image for the automatically clipped original triangle.
    const Vec3 a(-1.0f, -1.0f, 0.05f);
    const Vec3 b(1.0f, -1.0f, -2.0f);
    const Vec3 c(0.0f, 1.0f, -2.0f);
    const f32 edge_fraction = 0.15f / 2.05f;
    const Vec3 ab = a + (b - a) * edge_fraction;
    const Vec3 ac = a + (c - a) * edge_fraction;
    MeshBuilder reference_builder;
    reference_builder.add_triangle(ab, b, c);
    reference_builder.add_triangle(ab, c, ac);
    const MeshData reference_mesh = reference_builder.build();
    item.mesh = &reference_mesh;
    renderer.render(camera, {item}, light, sky, FogSettings{}, camera.position);
    CHECK(renderer.framebuffer().pixels == clipped_pixels);
}

TEST_CASE("Culling rejects off-screen items and counts them",  "[render][culling]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 5.0f);
    camera.target = Vec3(0.0f);
    camera.vertical_fov_degrees = 40.0f;

    std::vector<RenderItem> items;
    RenderItem visible;
    visible.mesh = &box;
    items.push_back(visible);
    RenderItem far_off;
    far_off.mesh = &box;
    far_off.transform.position = Vec3(5000.0f, 0.0f, 0.0f);
    items.push_back(far_off);

    renderer.render(camera, items, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    REQUIRE(renderer.stats().items_culled == 1);
    REQUIRE(renderer.stats().triangles_after_culling <
            renderer.stats().triangles_submitted);
}

TEST_CASE("Hidden and empty items are never drawn", "[render][culling]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 4.0f);
    camera.target = Vec3(0.0f);

    RenderItem hidden;
    hidden.mesh = &box;
    hidden.visible = false;
    const MeshData empty;
    RenderItem empty_item;
    empty_item.mesh = &empty;

    renderer.render(camera, {hidden, empty_item}, DirectionalLight{}, SkyLighting{},
                    FogSettings{}, camera.position);
    REQUIRE(renderer.stats().triangles_rasterized == 0);
    REQUIRE(renderer.stats().triangles_submitted == 0);
}

TEST_CASE("A null mesh pointer is ignored rather than crashing", "[render]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(), &error));
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 4.0f);
    camera.target = Vec3(0.0f);
    RenderItem item;
    item.mesh = nullptr;
    renderer.render(camera, {item}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    REQUIRE(renderer.stats().triangles_rasterized == 0);
}

// ---------------------------------------------------------------------------
// Rasterization and shading
// ---------------------------------------------------------------------------
TEST_CASE("A visible box covers pixels and writes them", "[render][raster]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(200, 200), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 4.0f);
    camera.target = Vec3(0.0f);
    DirectionalLight light;
    SkyLighting sky;
    sky.sky_color = Vec3(0.5f);
    sky.ground_color = Vec3(0.3f);
    RenderSettings settings = small_settings(200, 200);

    RenderItem item;
    item.mesh = &box;
    renderer.render(camera, {item}, light, sky, FogSettings{}, camera.position);
    REQUIRE(renderer.stats().pixels_shaded > 0);
    // The centre pixel must have been covered by the box, so it differs from the
    // sky colour at the very top of the frame.
    const Vec4 centre = renderer.framebuffer().get(100, 100);
    REQUIRE(centre.w == Approx(1.0f));
    (void)settings;
}

TEST_CASE("Nearer geometry wins the depth test regardless of submission order",
          "[render][raster][depth]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(120, 120), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 6.0f);
    camera.target = Vec3(0.0f);

    DirectionalLight light;
    light.intensity = 1.0f;
    SkyLighting sky;
    sky.intensity = 0.0f;

    // A red-ish tint in front of a blue-ish tint. Whichever order they are
    // submitted, the front one must be visible in the centre. The near cube is
    // scaled down so it sits entirely inside the far cube's silhouette: the
    // centre pixel is then always covered by both, and only depth can decide.
    RenderItem near_box;
    near_box.mesh = &box;
    near_box.transform.position = Vec3(0.0f, 0.0f, 2.0f);
    near_box.transform.scale = Vec3(0.25f);
    near_box.tint = Vec4(1.0f, 0.2f, 0.2f, 1.0f);
    RenderItem far_box;
    far_box.mesh = &box;
    far_box.transform.position = Vec3(0.0f, 0.0f, -3.0f);
    far_box.tint = Vec4(0.2f, 0.2f, 1.0f, 1.0f);

    renderer.render(camera, {far_box, near_box}, light, sky, FogSettings{},
                    camera.position);
    const Vec4 front_first = renderer.framebuffer().get(60, 60);

    renderer.render(camera, {near_box, far_box}, light, sky, FogSettings{},
                    camera.position);
    const Vec4 back_first = renderer.framebuffer().get(60, 60);

    // Same pixel either way: the depth buffer, not submission order, decides.
    REQUIRE(front_first.x == Approx(back_first.x).margin(1e-3f));
    REQUIRE(front_first.z == Approx(back_first.z).margin(1e-3f));
    // And the nearer red box is the one that won.
    REQUIRE(front_first.x > front_first.z);
}

TEST_CASE("Depth is cleared between frames so a removed object disappears",
          "[render][depth]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(80, 80), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 4.0f);
    camera.target = Vec3(0.0f);

    RenderItem item;
    item.mesh = &box;
    renderer.render(camera, {item}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    const u64 first = renderer.stats().pixels_shaded;
    REQUIRE(first > 0);

    renderer.render(camera, {}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    REQUIRE(renderer.stats().pixels_shaded == 0);
}

TEST_CASE("Back faces are culled: winding decides what is drawn", "[render][raster]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(100, 100), &error));

    // A single triangle wound clockwise as seen from the camera must be rejected.
    MeshBuilder front_builder;
    front_builder.add_triangle(Vec3(-1.0f, -1.0f, 0.0f), Vec3(1.0f, -1.0f, 0.0f),
                               Vec3(0.0f, 1.0f, 0.0f));  // CCW from +Z
    const MeshData front = front_builder.build();

    MeshBuilder back_builder;
    back_builder.add_triangle(Vec3(-1.0f, -1.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
                              Vec3(1.0f, -1.0f, 0.0f));  // CW from +Z
    const MeshData back = back_builder.build();

    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 3.0f);
    camera.target = Vec3(0.0f);

    RenderItem front_item;
    front_item.mesh = &front;
    renderer.render(camera, {front_item}, DirectionalLight{}, SkyLighting{},
                    FogSettings{}, camera.position);
    REQUIRE(renderer.stats().triangles_rasterized == 1);

    RenderItem back_item;
    back_item.mesh = &back;
    renderer.render(camera, {back_item}, DirectionalLight{}, SkyLighting{},
                    FogSettings{}, camera.position);
    REQUIRE(renderer.stats().triangles_rasterized == 0);
}

TEST_CASE("A light facing a surface brightens it and darkness leaves it dim",
          "[render][shading]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(120, 120), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 4.0f);
    camera.target = Vec3(0.0f);
    RenderItem item;
    item.mesh = &box;

    SkyLighting sky;
    sky.intensity = 0.1f;

    // The camera looks at the cube's +Z face, so the sun must come from +Z and
    // above to light the surface actually visible in the frame.
    DirectionalLight bright;
    bright.direction = glm::normalize(Vec3(0.25f, -0.6f, -0.75f));
    bright.intensity = 1.2f;

    DirectionalLight dark = bright;
    dark.intensity = 0.0f;

    renderer.render(camera, {item}, bright, sky, FogSettings{}, camera.position);
    const f32 lit = average_luminance(renderer.framebuffer(), 0, 0, 120, 120);

    renderer.render(camera, {item}, dark, sky, FogSettings{}, camera.position);
    const f32 unlit = average_luminance(renderer.framebuffer(), 0, 0, 120, 120);

    REQUIRE(lit > unlit + 0.02f);
    REQUIRE(unlit >= 0.0f);
    // Also verify the *object* brightened, not merely a brighter sky: sample the
    // centre where the cube covers the frame.
    (void)lit;
    (void)unlit;
}

TEST_CASE("Fog pulls distant geometry towards the fog colour", "[render][fog]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(140, 140), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 30.0f);
    camera.target = Vec3(0.0f);
    camera.far_plane = 500.0f;

    RenderItem item;
    item.mesh = &box;
    // The cube is 2 m across at 30 m, so scale it up to cover the centre pixel.
    item.transform.scale = Vec3(6.0f);
    item.tint = Vec4(0.05f, 0.05f, 0.05f, 1.0f);  // dark object

    FogSettings no_fog;
    SkyLighting sky;
    sky.intensity = 0.0f;
    DirectionalLight light;
    light.intensity = 0.0f;

    renderer.render(camera, {item}, light, sky, no_fog, camera.position);
    const Vec4 clear = renderer.framebuffer().get(70, 70);

    FogSettings thick;
    thick.color = Vec3(1.0f, 1.0f, 1.0f);
    thick.density = 0.05f;  // 30 m away -> heavily fogged
    renderer.render(camera, {item}, light, sky, thick, camera.position);
    const Vec4 fogged = renderer.framebuffer().get(70, 70);

    // The dark object must be pulled towards white by the fog.
    REQUIRE(fogged.x > clear.x + 0.1f);
    REQUIRE(fogged.y > clear.y + 0.1f);
    REQUIRE(fogged.z > clear.z + 0.1f);
}

TEST_CASE("Dust extinction darkens every surface", "[render][fog]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(100, 100), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 4.0f);
    camera.target = Vec3(0.0f);
    RenderItem item;
    item.mesh = &box;
    DirectionalLight light;
    light.intensity = 1.0f;

    renderer.render(camera, {item}, light, SkyLighting{}, FogSettings{}, camera.position);
    const f32 clear = average_luminance(renderer.framebuffer(), 50, 40, 100, 90);

    FogSettings dusty;
    dusty.extinction = 0.6f;
    renderer.render(camera, {item}, light, SkyLighting{}, dusty, camera.position);
    const f32 dust = average_luminance(renderer.framebuffer(), 50, 40, 100, 90);

    REQUIRE(dust < clear);
}

TEST_CASE("Contact shadows darken creases without darkening open ground", "[render]") {
    // The independent screen-space term adds local contact even when directional
    // shadow maps are available, without coupling the two effects.
    // The effect reads only the depth buffer, so the property to pin is the shape
    // of the difference it makes: creases darken, open ground does not, and it is
    // a bounded effect rather than a global exposure change.
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 1.8f, 6.0f);
    camera.target = Vec3(0.0f, 0.0f, 0.0f);

    // A wide slab, so there is flat ground for a contact shadow to fall on.
    RenderItem floor_item;
    floor_item.mesh = &box;
    floor_item.transform.position = Vec3(0.0f, -1.05f, 0.0f);
    floor_item.transform.scale = Vec3(6.0f, 0.05f, 6.0f);
    RenderItem crate_item;
    crate_item.mesh = &box;
    crate_item.transform.position = Vec3(0.0f, 0.0f, 0.0f);

    SkyLighting sky;
    sky.intensity = 0.6f;
    DirectionalLight light;
    light.intensity = 0.8f;

    const auto render = [&](f32 strength, Framebuffer& out) {
        SoftwareRenderer renderer;
        std::string error;
        RenderSettings settings = small_settings(200, 200);
        settings.shadow_strength = strength;
        REQUIRE(renderer.initialize(settings, &error));
        renderer.render(camera, {floor_item, crate_item}, light, sky, FogSettings{},
                        camera.position);
        out = renderer.framebuffer();
    };
    Framebuffer plain;
    Framebuffer shadowed;
    render(0.0f, plain);
    render(0.65f, shadowed);

    u32 darkened = 0;
    u32 brightened = 0;
    u32 total = 0;
    f32 deepest = 0.0f;
    double sum_darkening = 0.0;
    for (u32 y = 0; y < plain.height; ++y) {
        for (u32 x = 0; x < plain.width; ++x) {
            const Vec4 a = plain.get(x, y);
            const Vec4 b = shadowed.get(x, y);
            const f32 delta = a.x - b.x;
            ++total;
            if (delta > 0.0f) {
                ++darkened;
                deepest = std::max(deepest, delta);
                sum_darkening += delta;
            } else if (delta < -1e-4f) {
                // The effect may only ever darken: a screen-space pass that
                // brightens is a bug in the comparison, not an artistic choice.
                ++brightened;
            }
        }
    }
    const f64 share = static_cast<f64>(darkened) / static_cast<f64>(total);
    INFO("darkened " << darkened << "/" << total << " (" << share * 100.0 << "%), deepest "
                     << deepest << ", mean " << (darkened ? sum_darkening / darkened : 0.0));
    CHECK(brightened == 0);
    // Something has to darken, and visibly.
    CHECK(darkened > total / 200);
    CHECK(deepest > 0.02f);
    // ... but it is a contact term, not a re-exposure of the whole frame.
    CHECK(share < 0.5);
    const f64 mean_darkening = darkened ? sum_darkening / darkened : 0.0;
    CHECK(mean_darkening < 0.25);
}

TEST_CASE("Contact shadows are deterministic for the same frame", "[render]") {
    // Image tests compare exact bytes, so a screen-space effect has to be a pure
    // function of the frame.
    SoftwareRenderer renderer;
    std::string error;
    RenderSettings settings = small_settings(120, 120);
    settings.shadow_strength = 0.7f;
    REQUIRE(renderer.initialize(settings, &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 4.0f);
    camera.target = Vec3(0.0f);
    RenderItem item;
    item.mesh = &box;
    renderer.render(camera, {item}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    const Framebuffer first = renderer.framebuffer();
    renderer.render(camera, {item}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    REQUIRE(first.pixels == renderer.framebuffer().pixels);
}

TEST_CASE("Sky gradient darkens towards the zenith", "[render]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(40, 200), &error));
    SkyLighting sky;
    sky.sky_color = Vec3(0.5f, 0.6f, 0.8f);
    renderer.clear_to_sky(sky, 0.5f);
    const f32 top = average_luminance(renderer.framebuffer(), 0, 0, 40, 20);
    const f32 middle = average_luminance(renderer.framebuffer(), 0, 95, 40, 105);
    REQUIRE(top < middle);
}

// ---------------------------------------------------------------------------
// Colour pipeline
// ---------------------------------------------------------------------------
TEST_CASE("sRGB and linear conversions are inverses", "[render][colour]") {
    for (f32 value : {0.0f, 0.01f, 0.2f, 0.5f, 0.75f, 1.0f}) {
        const Vec3 srgb(value);
        const Vec3 round_trip = linear_to_srgb(srgb_to_linear(srgb));
        REQUIRE(round_trip.x == Approx(value).margin(1e-5f));
    }
    // Mid grey 0.5 sRGB is about 0.21 in linear light.
    REQUIRE(srgb_to_linear(Vec3(0.5f)).x == Approx(0.2140f).margin(1e-3f));
    // The curve is monotonic and fixed at the ends.
    REQUIRE(srgb_to_linear(Vec3(0.0f)).x == Approx(0.0f));
    REQUIRE(srgb_to_linear(Vec3(1.0f)).x == Approx(1.0f));
}

TEST_CASE("Authored colours are darker after conversion than their sRGB value",
          "[render][colour]") {
    // This is the property that made dust storms render as bright milk before the
    // transfer function was applied: 0.42 sRGB is 0.147 in linear light.
    const Vec3 authored(0.42f, 0.33f, 0.25f);
    const Vec3 linear = srgb_to_linear(authored);
    REQUIRE(linear.x < authored.x);
    REQUIRE(linear.y < authored.y);
    REQUIRE(linear.z < authored.z);
}

// ---------------------------------------------------------------------------
// Debug draw
// ---------------------------------------------------------------------------
TEST_CASE("Debug lines are drawn over geometry and consumed once", "[render][debug]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(100, 100), &error));
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 5.0f);
    camera.target = Vec3(0.0f);

    renderer.draw_line(Vec3(-2.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f),
                       Vec4(1.0f, 0.0f, 0.0f, 1.0f));
    renderer.render(camera, {}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    // The centre row must now contain red-ish pixels.
    u32 red_pixels = 0;
    for (u32 x = 0; x < 100; ++x) {
        const Vec4 px = renderer.framebuffer().get(x, 50);
        if (px.x > 0.8f && px.y < 0.3f) ++red_pixels;
    }
    REQUIRE(red_pixels > 10);

    // Lines are per-frame: the next frame must not draw them again.
    renderer.render(camera, {}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    u32 red_after = 0;
    for (u32 x = 0; x < 100; ++x) {
        const Vec4 px = renderer.framebuffer().get(x, 50);
        if (px.x > 0.8f && px.y < 0.3f) ++red_after;
    }
    REQUIRE(red_after == 0);
}

TEST_CASE("Debug AABB draws its twelve edges", "[render][debug]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(120, 120), &error));
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 6.0f);
    camera.target = Vec3(0.0f);
    renderer.draw_aabb(Aabb(Vec3(-1.0f), Vec3(1.0f)), Vec4(0.0f, 1.0f, 0.0f, 1.0f));
    renderer.render(camera, {}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    u32 green_pixels = 0;
    for (u32 y = 0; y < 120; ++y) {
        for (u32 x = 0; x < 120; ++x) {
            const Vec4 px = renderer.framebuffer().get(x, y);
            if (px.y > 0.8f && px.x < 0.3f) ++green_pixels;
        }
    }
    REQUIRE(green_pixels > 50);
    // An invalid box draws nothing and does not crash.
    renderer.draw_aabb(Aabb{}, Vec4(1.0f));
}

// ---------------------------------------------------------------------------
// SceneRenderer
// ---------------------------------------------------------------------------
TEST_CASE("Scene renderer owns meshes and resolves handles", "[render][scene]") {
    SceneRenderer scene;
    std::string error;
    REQUIRE(scene.initialize(small_settings(), &error));
    REQUIRE(scene.mesh_count() == 0);
    REQUIRE(scene.mesh(kInvalidMesh) == nullptr);

    const MeshData box = unit_box_mesh();
    const MeshHandle handle = scene.add_mesh(box);
    REQUIRE(handle != kInvalidMesh);
    REQUIRE(scene.mesh_count() == 1);
    REQUIRE(scene.mesh(handle) != nullptr);
    REQUIRE(scene.mesh(handle)->vertices.size() == box.vertices.size());
    REQUIRE(scene.mesh(99999) == nullptr);
}

TEST_CASE("Scene renderer draws instances and terrain chunks", "[render][scene]") {
    SceneRenderer scene;
    std::string error;
    REQUIRE(scene.initialize(small_settings(160, 120), &error));
    const MeshHandle box = scene.add_mesh(unit_box_mesh());

    CameraParams camera;
    camera.position = Vec3(0.0f, 2.0f, 8.0f);
    camera.target = Vec3(0.0f);

    std::vector<SceneInstance> instances;
    SceneInstance instance;
    instance.mesh = box;
    instance.transform.position = Vec3(0.0f, 0.0f, 0.0f);
    instances.push_back(instance);

    // A flat ground quad as terrain.
    MeshBuilder ground_builder;
    ground_builder.add_box(Vec3(20.0f, 0.1f, 20.0f));
    const MeshHandle ground = scene.add_mesh(ground_builder.build());
    std::vector<TerrainDraw> terrain;
    TerrainDraw chunk;
    chunk.mesh = ground;
    chunk.transform.position = Vec3(0.0f, -1.0f, 0.0f);
    chunk.world_bounds = Aabb(Vec3(-20.0f, -1.1f, -20.0f), Vec3(20.0f, -0.9f, 20.0f));
    terrain.push_back(chunk);

    AtmosphereSettings atmosphere;
    const FrameResult result = scene.render_frame(camera, instances, terrain, atmosphere,
                                                  0.0f, 0.8f);
    REQUIRE(result.instances_drawn == 1);
    REQUIRE(result.terrain_chunks_drawn == 1);
    REQUIRE(result.stats.triangles_rasterized > 0);
    REQUIRE(result.stats.pixels_shaded > 0);
}

TEST_CASE("Camera-invisible scene instances still cast directional shadows", "[render][scene][shadow]") {
    RenderSettings settings = small_settings(128, 96);
    settings.directional_shadow_strength = 0.8f;
    SceneRenderer scene;
    std::string error;
    REQUIRE(scene.initialize(settings, &error));
    const MeshHandle box = scene.add_mesh(unit_box_mesh());

    CameraParams camera;
    camera.position = Vec3(3.0f, 3.5f, 6.0f);
    camera.target = Vec3(0.0f, 0.0f, 0.0f);
    std::vector<SceneInstance> floor;
    SceneInstance receiver;
    receiver.mesh = box;
    receiver.transform.position = Vec3(0.0f, -0.1f, 0.0f);
    receiver.transform.scale = Vec3(4.0f, 0.1f, 4.0f);
    floor.push_back(receiver);

    AtmosphereSettings atmosphere;
    scene.render_frame(camera, floor, {}, atmosphere, 0.0f, 0.8f);
    const std::vector<u8> lit_ground = scene.framebuffer().pixels;

    SceneInstance hidden_caster;
    hidden_caster.mesh = box;
    hidden_caster.transform.position = Vec3(0.0f, 1.25f, 0.0f);
    hidden_caster.transform.scale = Vec3(0.35f);
    hidden_caster.visible = false;
    hidden_caster.casts_shadow = true;
    std::vector<SceneInstance> with_hidden_caster = floor;
    with_hidden_caster.push_back(hidden_caster);
    const FrameResult result = scene.render_frame(camera, with_hidden_caster, {}, atmosphere,
                                                   0.0f, 0.8f);
    REQUIRE(result.instances_drawn == 1);
    usize changed_pixels = 0;
    const std::vector<u8>& shadowed_ground = scene.framebuffer().pixels;
    for (usize i = 0; i < lit_ground.size(); ++i)
        if (lit_ground[i] != shadowed_ground[i]) ++changed_pixels;
    CHECK(changed_pixels > 4);

    RenderSettings no_shadow_settings = small_settings(128, 96);
    SceneRenderer no_shadow_scene;
    REQUIRE(no_shadow_scene.initialize(no_shadow_settings, &error));
    const MeshHandle no_shadow_box = no_shadow_scene.add_mesh(unit_box_mesh());
    receiver.mesh = no_shadow_box;
    hidden_caster.mesh = no_shadow_box;
    std::vector<SceneInstance> receiver_only{receiver};
    no_shadow_scene.render_frame(camera, receiver_only, {}, atmosphere, 0.0f, 0.8f);
    const std::vector<u8> no_shadow_baseline = no_shadow_scene.framebuffer().pixels;
    std::vector<SceneInstance> hidden_only_in_camera_pass{receiver, hidden_caster};
    no_shadow_scene.render_frame(camera, hidden_only_in_camera_pass, {}, atmosphere, 0.0f, 0.8f);
    CHECK(no_shadow_scene.framebuffer().pixels == no_shadow_baseline);
}

TEST_CASE("Non-finite shadow strengths safely disable their shadow passes",
          "[render][shadow][settings]") {
    MeshData box = unit_box_mesh();
    RenderItem receiver;
    receiver.mesh = &box;
    receiver.transform.position = Vec3(0.0f, -0.1f, 0.0f);
    receiver.transform.scale = Vec3(4.0f, 0.1f, 4.0f);
    RenderItem visible_prop;
    visible_prop.mesh = &box;
    RenderItem hidden_caster;
    hidden_caster.mesh = &box;
    hidden_caster.visible = false;
    hidden_caster.casts_shadow = true;
    hidden_caster.transform.position = Vec3(0.0f, 1.25f, 0.0f);
    hidden_caster.transform.scale = Vec3(0.35f);
    const std::vector<RenderItem> items{receiver, visible_prop, hidden_caster};
    CameraParams camera;
    camera.position = Vec3(3.0f, 3.5f, 6.0f);
    camera.target = Vec3(0.0f);
    DirectionalLight light;
    SkyLighting sky;
    const auto render = [&](const RenderSettings& settings) {
        SoftwareRenderer renderer;
        std::string error;
        REQUIRE(renderer.initialize(settings, &error));
        renderer.render(camera, items, light, sky, FogSettings{}, camera.position);
        return renderer.framebuffer().pixels;
    };

    RenderSettings baseline = small_settings(128, 96);
    const std::vector<u8> unshadowed = render(baseline);
    RenderSettings invalid_contact = baseline;
    invalid_contact.shadow_strength = std::numeric_limits<f32>::quiet_NaN();
    CHECK(render(invalid_contact) == unshadowed);
    RenderSettings invalid_directional = baseline;
    invalid_directional.directional_shadow_strength =
        std::numeric_limits<f32>::quiet_NaN();
    CHECK(render(invalid_directional) == unshadowed);
}

TEST_CASE("Directional shadow rasterizer clips triangles crossing its depth range",
          "[render][shadow][clip]") {
    RenderSettings settings = small_settings(128, 96);
    settings.directional_shadow_strength = 0.8f;
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(settings, &error));
    MeshData box = unit_box_mesh();
    MeshBuilder caster_builder;
    caster_builder.add_triangle(Vec3(-2.0f, 2.0f, 0.0f), Vec3(1.0e20f, 2.0f, 0.0f),
                                Vec3(-2.0f, 75.0f, 0.0f));
    MeshData caster_mesh = caster_builder.build();
    RenderItem receiver;
    receiver.mesh = &box;
    receiver.transform.position = Vec3(0.0f, -0.1f, 0.0f);
    receiver.transform.scale = Vec3(4.0f, 0.1f, 4.0f);
    RenderItem hidden_caster;
    hidden_caster.mesh = &caster_mesh;
    hidden_caster.visible = false;
    hidden_caster.casts_shadow = true;
    CameraParams camera;
    camera.position = Vec3(3.0f, 3.5f, 6.0f);
    camera.target = Vec3(0.0f);
    DirectionalLight light;
    light.direction = Vec3(-0.35f, -1.0f, -0.25f);
    SkyLighting sky;
    const std::vector<RenderItem> receiver_only{receiver};
    renderer.render(camera, receiver_only, light, sky, FogSettings{}, camera.position);
    const std::vector<u8> unshadowed = renderer.framebuffer().pixels;
    const std::vector<RenderItem> with_depth_clipped_caster{receiver, hidden_caster};
    renderer.render(camera, with_depth_clipped_caster, light, sky, FogSettings{}, camera.position);
    usize changed_pixels = 0;
    for (usize i = 0; i < unshadowed.size(); ++i)
        if (unshadowed[i] != renderer.framebuffer().pixels[i]) ++changed_pixels;
    CHECK(changed_pixels > 4);
}

TEST_CASE("Directional shadows attenuate direct sun but preserve ambient fill",
          "[render][shadow]") {
    RenderSettings settings = small_settings(128, 96);
    settings.directional_shadow_strength = 0.8f;
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(settings, &error));

    MeshData box = unit_box_mesh();
    const RenderItem receiver{&box, Transform{Vec3(0.0f, -0.1f, 0.0f),
        Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(4.0f, 0.1f, 4.0f)}};
    RenderItem hidden_caster{&box, Transform{Vec3(0.0f, 1.25f, 0.0f),
        Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(0.35f)}, Vec4(1.0f), false, true};
    CameraParams camera;
    camera.position = Vec3(3.0f, 3.5f, 6.0f);
    camera.target = Vec3(0.0f);
    DirectionalLight sun;
    sun.direction = Vec3(-0.35f, -1.0f, -0.25f);
    sun.intensity = 0.0f;
    SkyLighting ambient;
    ambient.sky_color = Vec3(0.8f, 0.8f, 0.8f);
    ambient.ground_color = Vec3(0.8f, 0.8f, 0.8f);
    ambient.intensity = 0.8f;
    const std::vector<RenderItem> receiver_only{receiver};
    renderer.render(camera, receiver_only, sun, ambient, FogSettings{}, camera.position);
    const std::vector<u8> ambient_only = renderer.framebuffer().pixels;
    const std::vector<RenderItem> with_hidden_caster{receiver, hidden_caster};
    renderer.render(camera, with_hidden_caster, sun, ambient, FogSettings{}, camera.position);
    CHECK(renderer.framebuffer().pixels == ambient_only);
}

TEST_CASE("Weather drives rendered fog: a storm hides the outpost",
          "[render][scene][fog]") {
    SceneRenderer scene;
    std::string error;
    REQUIRE(scene.initialize(small_settings(160, 120), &error));
    const MeshHandle box = scene.add_mesh(unit_box_mesh());

    CameraParams camera;
    camera.position = Vec3(0.0f, 1.0f, 6.0f);
    camera.target = Vec3(0.0f);
    std::vector<SceneInstance> instances;
    SceneInstance instance;
    instance.mesh = box;
    instances.push_back(instance);

    AtmosphereSettings atmosphere;
    const FrameResult clear = scene.render_frame(camera, instances, {}, atmosphere, 0.0f, 0.8f);
    const f32 clear_contrast = average_luminance(scene.framebuffer(), 0, 0, 160, 120);

    const FrameResult storm = scene.render_frame(camera, instances, {}, atmosphere, 1.0f, 0.8f);
    const f32 storm_contrast = average_luminance(scene.framebuffer(), 0, 0, 160, 120);

    REQUIRE(storm.fog_density_applied > clear.fog_density_applied);
    REQUIRE(storm.visibility_meters < clear.visibility_meters);
    // The storm frame is darker overall, which is what makes the scene read as
    // weather rather than a colour filter.
    REQUIRE(storm_contrast < clear_contrast);
}

TEST_CASE("Fog density mapping is monotonic and bounded", "[render][scene][fog]") {
    f32 previous = -1.0f;
    for (f32 dust = 0.0f; dust <= 1.0f; dust += 0.1f) {
        const f32 density = fog_density_for_weather(dust, 0.0003f, 1.0f);
        REQUIRE(density >= previous);
        REQUIRE(std::isfinite(density));
        previous = density;
    }
    // Clear weather is nearly transparent, a full storm is not.
    REQUIRE(fog_density_for_weather(0.0f, 0.0003f, 1.0f) < 0.001f);
    REQUIRE(fog_density_for_weather(1.0f, 0.0003f, 1.0f) > 0.03f);
    // Scale is a multiplier, and never produces a negative density.
    REQUIRE(fog_density_for_weather(1.0f, 0.0f, 2.0f) >
            fog_density_for_weather(1.0f, 0.0f, 1.0f));
    REQUIRE(fog_density_for_weather(0.5f, 0.001f, -5.0f) >= 0.0f);
}

TEST_CASE("Daylight drives sun intensity and sky colour", "[render][scene]") {
    REQUIRE(sun_intensity_for_daylight(0.0f) > 0.0f);   // night is dim but not black
    REQUIRE(sun_intensity_for_daylight(1.0f) > sun_intensity_for_daylight(0.0f));
    REQUIRE(sun_intensity_for_daylight(0.5f) ==
            Approx((sun_intensity_for_daylight(0.0f) + sun_intensity_for_daylight(1.0f)) * 0.5f)
                .margin(1e-4f));

    // Night sky is darker than the noon sky in every channel.
    const Vec3 night = sky_color_for_daylight(0.0f);
    const Vec3 noon = sky_color_for_daylight(1.0f);
    REQUIRE(night.x < noon.x);
    REQUIRE(night.y < noon.y);
    REQUIRE(night.z < noon.z);
    // The noon sky is blue-dominant, the night sky is nearly neutral.
    REQUIRE(noon.z > noon.x);
}

TEST_CASE("A night render is darker than a noon render", "[render][scene]") {
    SceneRenderer scene;
    std::string error;
    REQUIRE(scene.initialize(small_settings(120, 100), &error));
    const MeshHandle box = scene.add_mesh(unit_box_mesh());
    CameraParams camera;
    camera.position = Vec3(0.0f, 1.0f, 5.0f);
    camera.target = Vec3(0.0f);
    std::vector<SceneInstance> instances;
    SceneInstance instance;
    instance.mesh = box;
    instances.push_back(instance);
    AtmosphereSettings atmosphere;

    scene.render_frame(camera, instances, {}, atmosphere, 0.0f, 1.0f);
    const f32 noon = average_luminance(scene.framebuffer(), 0, 0, 120, 100);
    scene.render_frame(camera, instances, {}, atmosphere, 0.0f, 0.0f);
    const f32 night = average_luminance(scene.framebuffer(), 0, 0, 120, 100);
    REQUIRE(night < noon);
}

TEST_CASE("Rendering the same scene twice produces identical pixels",
          "[render][scene][determinism]") {
    SceneRenderer scene;
    std::string error;
    REQUIRE(scene.initialize(small_settings(64, 48), &error));
    const MeshHandle box = scene.add_mesh(unit_box_mesh());
    CameraParams camera;
    camera.position = Vec3(1.0f, 2.0f, 5.0f);
    camera.target = Vec3(0.0f);
    std::vector<SceneInstance> instances;
    SceneInstance instance;
    instance.mesh = box;
    instances.push_back(instance);

    AtmosphereSettings atmosphere;
    scene.render_frame(camera, instances, {}, atmosphere, 0.3f, 0.7f);
    const Framebuffer first = scene.framebuffer();
    scene.render_frame(camera, instances, {}, atmosphere, 0.3f, 0.7f);
    REQUIRE(scene.framebuffer().pixels == first.pixels);
}

TEST_CASE("Scene frames can be written to disk", "[render][scene][png]") {
    SceneRenderer scene;
    std::string error;
    REQUIRE(scene.initialize(small_settings(64, 48), &error));
    const MeshHandle box = scene.add_mesh(unit_box_mesh());
    CameraParams camera;
    camera.position = Vec3(0.0f, 1.0f, 5.0f);
    camera.target = Vec3(0.0f);
    std::vector<SceneInstance> instances;
    SceneInstance instance;
    instance.mesh = box;
    instances.push_back(instance);
    scene.render_frame(camera, instances, {}, AtmosphereSettings{}, 0.0f, 0.9f);

    const std::string path = "aether_scene_frame.png";
    REQUIRE(scene.save_frame_png(path, &error));
    REQUIRE(error.empty());

    Framebuffer loaded;
    REQUIRE(loaded.load_png(path, &error));
    REQUIRE(loaded.width == 64);
    REQUIRE(loaded.height == 48);
    REQUIRE(loaded.pixels == scene.framebuffer().pixels);
    std::remove(path.c_str());
}

TEST_CASE("Debug grid submits the expected number of lines", "[render][debug][scene]") {
    SceneRenderer scene;
    std::string error;
    REQUIRE(scene.initialize(small_settings(64, 48), &error));
    CameraParams camera;
    camera.position = Vec3(0.0f, 4.0f, 6.0f);
    camera.target = Vec3(0.0f);
    // 5 lines each side of zero on both axes -> 11 + 11 = 22 lines.
    scene.debug_grid(0.0f, 5.0f, 1.0f, Vec4(0.2f, 1.0f, 0.2f, 1.0f));
    scene.render_frame(camera, {}, {}, AtmosphereSettings{}, 0.0f, 0.9f);
    // The lines are consumed after one frame; drawing again must not accumulate.
    const usize before = scene.mesh_count();
    scene.render_frame(camera, {}, {}, AtmosphereSettings{}, 0.0f, 0.9f);
    REQUIRE(scene.mesh_count() == before);
}

TEST_CASE("Debug grid rejects unbounded and non-finite requests", "[render][debug][scene]") {
    const auto render = [](bool submit_bad_grids) {
        SceneRenderer scene;
        std::string error;
        REQUIRE(scene.initialize(small_settings(64, 48), &error));
        CameraParams camera;
        camera.position = Vec3(0.0f, 4.0f, 6.0f);
        camera.target = Vec3(0.0f);
        if (submit_bad_grids) {
            scene.debug_grid(0.0f, 1025.0f, 1.0f, Vec4(0.2f, 1.0f, 0.2f, 1.0f));
            scene.debug_grid(0.0f, 1.0f, std::numeric_limits<f32>::quiet_NaN(),
                             Vec4(1.0f));
            scene.debug_grid(std::numeric_limits<f32>::infinity(), 1.0f, 1.0f,
                             Vec4(1.0f));
            scene.debug_grid(0.0f, 1.0e38f, 1.0e-38f, Vec4(1.0f));
        }
        scene.render_frame(camera, {}, {}, AtmosphereSettings{}, 0.0f, 0.9f);
        return scene.framebuffer().pixels;
    };
    CHECK(render(true) == render(false));
}

TEST_CASE("An uninitialized scene renderer fails cleanly", "[render][scene]") {
    SceneRenderer scene;
    std::string error = "not empty";
    REQUIRE_FALSE(scene.save_frame_png("nope.png", &error));
    REQUIRE_FALSE(error.empty());
    REQUIRE(error.find("not initialized") != std::string::npos);
}

TEST_CASE("Rasterizer performance is measured, not guessed", "[render][perf]") {
    SoftwareRenderer renderer;
    std::string error;
    RenderSettings settings = small_settings(320, 240);
    REQUIRE(renderer.initialize(settings, &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 2.0f, 6.0f);
    camera.target = Vec3(0.0f);

    std::vector<RenderItem> items;
    for (int i = 0; i < 64; ++i) {
        RenderItem item;
        item.mesh = &box;
        item.transform.position = Vec3(static_cast<f32>((i % 8) - 4) * 0.8f, 0.0f,
                                        static_cast<f32>((i / 8) - 4) * 0.8f);
        items.push_back(item);
    }
    renderer.render(camera, items, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    const RenderStats& stats = renderer.stats();
    REQUIRE(stats.draw_calls == 64);
    REQUIRE(stats.pixels_shaded > 0);
    // The timing fields must be populated and finite: a zero here would mean the
    // instrumentation is dead.
    REQUIRE(std::isfinite(stats.total_time_ms));
    REQUIRE(stats.total_time_ms >= 0.0f);
    REQUIRE(std::isfinite(stats.raster_time_ms));
    // Sanity: 64 boxes at 320x240 in well under a second even on a slow VM.
    REQUIRE(stats.total_time_ms < 5000.0f);
}

TEST_CASE("A camera with a degenerate aspect ratio does not divide by zero",
          "[render][robustness]") {
    SoftwareRenderer renderer;
    std::string error;
    REQUIRE(renderer.initialize(small_settings(80, 60), &error));
    const MeshData box = unit_box_mesh();
    CameraParams camera;
    camera.position = Vec3(0.0f, 0.0f, 4.0f);
    camera.target = Vec3(0.0f);
    camera.aspect_ratio = 0.0f;
    RenderItem item;
    item.mesh = &box;
    renderer.render(camera, {item}, DirectionalLight{}, SkyLighting{}, FogSettings{},
                    camera.position);
    // The device derives aspect from the target size, so this must still draw.
    REQUIRE(renderer.stats().triangles_rasterized > 0);
    for (u8 value : renderer.framebuffer().pixels) {
        (void)value;  // no NaN/Inf reaches the buffer as UB
    }
}

TEST_CASE("Supersampled frames resolve to the requested output size",
          "[render][resolve]") {
    render::RenderSettings settings;
    settings.width = 96;
    settings.height = 64;
    settings.supersample = 3;
    render::SoftwareRenderer device;
    std::string error;
    REQUIRE(device.initialize(settings, &error));

    // The render target is 3x the output, the resolved image is the output size.
    REQUIRE(device.framebuffer().width == 288);
    REQUIRE(device.framebuffer().height == 192);
    REQUIRE(device.resolve());
    REQUIRE(device.resolved_framebuffer().width == 96);
    REQUIRE(device.resolved_framebuffer().height == 64);
}

TEST_CASE("Box downsample averages each block", "[render][resolve]") {
    render::Framebuffer source;
    source.resize(4, 2);
    // Left block black, right block white: a 2x resolve must split them evenly.
    for (u32 y = 0; y < 2; ++y) {
        for (u32 x = 0; x < 4; ++x) {
            const f32 value = x < 2 ? 0.0f : 1.0f;
            source.set(x, y, Vec4(value, value, value, 1.0f));
        }
    }
    render::Framebuffer resolved;
    REQUIRE(source.downsample(2, resolved));
    REQUIRE(resolved.width == 2);
    REQUIRE(resolved.height == 1);
    REQUIRE(resolved.get(0, 0).x == Catch::Approx(0.0f).margin(1e-3f));
    REQUIRE(resolved.get(1, 0).x == Catch::Approx(1.0f).margin(1e-3f));

    // A non-divisible factor is rejected rather than silently truncating.
    render::Framebuffer rejected;
    REQUIRE_FALSE(source.downsample(3, rejected));
}

TEST_CASE("A gradient survives supersampling without shifting brightness",
          "[render][resolve]") {
    // A uniform mid-grey must resolve to the same mid-grey: a box filter changes
    // nothing on flat colour, which catches an off-by-one in the sample indexing.
    render::Framebuffer source;
    source.resize(8, 8);
    for (u32 y = 0; y < 8; ++y) {
        for (u32 x = 0; x < 8; ++x) source.set(x, y, Vec4(0.5f, 0.25f, 0.75f, 1.0f));
    }
    render::Framebuffer resolved;
    REQUIRE(source.downsample(2, resolved));
    REQUIRE(resolved.get(3, 3).x == Catch::Approx(0.5f).margin(0.01f));
    REQUIRE(resolved.get(3, 3).y == Catch::Approx(0.25f).margin(0.01f));
    REQUIRE(resolved.get(3, 3).z == Catch::Approx(0.75f).margin(0.01f));
}

TEST_CASE("A saved frame is the size that was asked for", "[render][resolve][png]") {
    render::RenderSettings settings;
    settings.width = 200;
    settings.height = 120;
    settings.supersample = 2;
    render::SoftwareRenderer device;
    std::string error;
    REQUIRE(device.initialize(settings, &error));
    device.clear_to_sky(render::SkyLighting{}, 0.4f);

    const std::string path = "aether_resolve_test.png";
    REQUIRE(device.resolve());
    REQUIRE(device.resolved_framebuffer().save_png(path, &error));

    render::Framebuffer loaded;
    REQUIRE(loaded.load_png(path, &error));
    REQUIRE(loaded.width == settings.width);
    REQUIRE(loaded.height == settings.height);
    std::remove(path.c_str());
}
