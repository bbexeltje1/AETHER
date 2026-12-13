// AETHER Engine -- planetary projection and depth-convention tests.
//
// The Vulkan frontend cannot run on CI (there is no ICD in the build
// environment), so the depth convention it depends on is asserted here instead:
// a depth-tested terrain pipeline is only correct if the projection maps the
// near plane to 0, the far plane to 1, and increases monotonically with
// distance. Those are exactly the properties VK_COMPARE_OP_LESS_OR_EQUAL needs.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Renderer/PlanetaryProjection.h>

#include <cmath>

using aether::render::make_pitch_yaw_view_rotation;
using aether::render::make_planetary_projection;
using aether::render::planetary_ndc_depth;
using aether::render::planetary_near_plane;
using aether::render::PlanetaryProjectionSettings;
using Catch::Approx;

namespace {

PlanetaryProjectionSettings lander_settings() {
    PlanetaryProjectionSettings settings;
    settings.width = 1280;
    settings.height = 720;
    settings.surface_altitude_m = 2.0f;   // standing on the ground
    settings.far_extent_m = 400'000.0f;   // moon in view
    return settings;
}

} // namespace

TEST_CASE("Planetary near plane follows altitude inside fixed bounds", "[renderer][depth]") {
    REQUIRE(planetary_near_plane(0.0f) == Approx(0.1f));
    REQUIRE(planetary_near_plane(-50.0f) == Approx(0.1f));
    REQUIRE(planetary_near_plane(2.0f) == Approx(0.1f));       // 1% of 2 m, clamped up
    REQUIRE(planetary_near_plane(1'000.0f) == Approx(10.0f));  // 1% of 1 km
    REQUIRE(planetary_near_plane(50'000.0f) == Approx(100.0f));// clamped at 100 m
    // Monotonic and bounded: a higher camera never gets a nearer near plane.
    aether::f32 previous = 0.0f;
    for (aether::f32 altitude = 0.0f; altitude < 200'000.0f; altitude += 25.0f) {
        const aether::f32 near_m = planetary_near_plane(altitude);
        REQUIRE(near_m >= 0.1f);
        REQUIRE(near_m <= 100.0f);
        REQUIRE(near_m >= previous);
        previous = near_m;
    }
}

TEST_CASE("Planetary projection maps near to 0 and far to 1 in Vulkan convention",
          "[renderer][depth]") {
    const auto settings = lander_settings();
    const glm::mat4 projection = make_planetary_projection(settings);
    const aether::f32 near_m = planetary_near_plane(settings.surface_altitude_m);

    // Reverse-Z would put 1 at the near plane; terrain uses LESS_OR_EQUAL, so a
    // conventional 0..1 mapping is required for nearer fragments to win.
    REQUIRE(planetary_ndc_depth(projection, near_m) == Approx(0.0f).margin(1e-5f));
    REQUIRE(planetary_ndc_depth(projection, settings.far_extent_m) ==
            Approx(1.0f).margin(1e-4f));
    REQUIRE(projection[2][3] == Approx(-1.0f)); // right-handed, w = -z
}

TEST_CASE("Planetary depth increases monotonically with view distance",
          "[renderer][depth]") {
    const auto settings = lander_settings();
    const glm::mat4 projection = make_planetary_projection(settings);
    const aether::f32 near_m = planetary_near_plane(settings.surface_altitude_m);
    aether::f32 previous = -1.0f;
    for (aether::f32 distance = near_m; distance < settings.far_extent_m;
         distance *= 1.35f) {
        const aether::f32 depth = planetary_ndc_depth(projection, distance);
        REQUIRE(depth >= 0.0f);
        REQUIRE(depth <= 1.0f + 1e-5f);
        REQUIRE(depth >= previous);
        previous = depth;
    }
    // Points beyond the far plane saturate at 1, so they can never beat geometry
    // that is actually inside the frustum.
    REQUIRE(planetary_ndc_depth(projection, settings.far_extent_m * 2.0f) >=
            Approx(1.0f).margin(1e-4f));
}

TEST_CASE("A valley fragment is nearer than the ridge behind it", "[renderer][depth]") {
    // The concrete depth-test decision: with LESS_OR_EQUAL, the smaller value is
    // kept. This is what ordering painter-style would get wrong across patches.
    const auto settings = lander_settings();
    const glm::mat4 projection = make_planetary_projection(settings);
    const aether::f32 valley = planetary_ndc_depth(projection, 8.0f);
    const aether::f32 ridge = planetary_ndc_depth(projection, 40.0f);
    REQUIRE(valley < ridge);
    // Both are well inside the representable range, i.e. not a precision tie.
    REQUIRE(valley >= 0.0f);
    REQUIRE(ridge <= 1.0f);
}

TEST_CASE("Planetary projection keeps the Vulkan Y flip and aspect ratio",
          "[renderer][depth]") {
    PlanetaryProjectionSettings wide = lander_settings();
    wide.width = 1920;
    wide.height = 1080;
    PlanetaryProjectionSettings square = lander_settings();
    square.width = 1080;
    square.height = 1080;
    const glm::mat4 wide_projection = make_planetary_projection(wide);
    const glm::mat4 square_projection = make_planetary_projection(square);

    REQUIRE(wide_projection[1][1] < 0.0f);  // Vulkan framebuffer Y points down.
    REQUIRE(wide_projection[1][1] == Approx(square_projection[1][1]));
    REQUIRE(wide_projection[0][0] < square_projection[0][0]);

    // A camera-space point straight ahead lands on the framebuffer centre.
    const glm::mat4 view = make_pitch_yaw_view_rotation(0.0f, 0.0f);
    const glm::vec4 clip = wide_projection * (view * glm::vec4(0.0f, 0.0f, -25.0f, 1.0f));
    REQUIRE(clip.x == Approx(0.0f).margin(1e-5f));
    REQUIRE(clip.y == Approx(0.0f).margin(1e-5f));
    REQUIRE(clip.w == Approx(25.0f).margin(1e-4f));
}

TEST_CASE("Degenerate pitch-yaw view still yields an orthonormal basis",
          "[renderer][depth]") {
    // Looking straight down is the gimbal case that used to produce a zero-length
    // right vector and a NaN view matrix (and therefore undefined depth).
    for (const aether::f32 pitch : {1.5707964f, -1.5707964f, 0.0f, 0.7f}) {
        const glm::mat4 view = make_pitch_yaw_view_rotation(0.3f, pitch);
        for (int column = 0; column < 3; ++column) {
            const glm::vec3 axis(view[column]);
            REQUIRE(std::isfinite(axis.x));
            REQUIRE(std::isfinite(axis.y));
            REQUIRE(std::isfinite(axis.z));
            REQUIRE(glm::length(axis) == Approx(1.0f).margin(1e-5f));
        }
        const glm::vec3 right(view[0]);
        const glm::vec3 up(view[1]);
        const glm::vec3 back(view[2]);
        REQUIRE(glm::dot(right, up) == Approx(0.0f).margin(1e-5f));
        REQUIRE(glm::dot(right, back) == Approx(0.0f).margin(1e-5f));
        REQUIRE(glm::dot(up, back) == Approx(0.0f).margin(1e-5f));
    }
}
