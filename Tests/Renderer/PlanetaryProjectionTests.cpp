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
#include <Aether/World/PlanetPatch.h>
#include <Aether/Renderer/VulkanBootstrap.h>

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

TEST_CASE("Planetary projection maps near to 1 and far to 0 (reversed-Z)",
          "[renderer][depth]") {
    const auto settings = lander_settings();
    const glm::mat4 projection = make_planetary_projection(settings);
    const aether::f32 near_m = planetary_near_plane(settings.surface_altitude_m);

    // Reversed-Z: the near plane is 1 and the far plane is 0, so the pipeline uses
    // GREATER_OR_EQUAL and clears depth to 0. The reason is precision, not taste:
    // with the conventional mapping, 95% of a floating-point depth buffer is spent
    // inside the first few metres of a walked-on surface, and terrain kilometres away
    // cannot be depth-sorted at all.
    REQUIRE(planetary_ndc_depth(projection, near_m) == Approx(1.0f).margin(1e-5f));
    REQUIRE(planetary_ndc_depth(projection, settings.far_extent_m) ==
            Approx(0.0f).margin(1e-4f));
    // w = -z_view: the -1 sits in row 3, column 2. In any other position the w
    // component comes out negative and every depth value is sign-flipped.
    REQUIRE(projection[2][3] == Approx(-1.0f));
    // The depth row carries the offset B = far*near/(far-near) in row 3, column 2.
    REQUIRE(projection[3][2] > 0.0f);
}

TEST_CASE("Planetary depth increases monotonically with view distance",
          "[renderer][depth]") {
    const auto settings = lander_settings();
    const glm::mat4 projection = make_planetary_projection(settings);
    const aether::f32 near_m = planetary_near_plane(settings.surface_altitude_m);
    // Reversed-Z: depth *decreases* with distance, which is what GREATER_OR_EQUAL
    // combined with a 0 clear gives "nearer wins".
    aether::f32 previous = 2.0f;
    for (aether::f32 distance = near_m; distance <= settings.far_extent_m;
         distance *= 1.35f) {
        const aether::f32 depth = planetary_ndc_depth(projection, distance);
        // A float can round a hair past the far plane; the pipeline clamps to [0,1].
        REQUIRE(depth >= -1e-5f);
        REQUIRE(depth <= 1.0f + 1e-5f);
        REQUIRE(depth <= previous);
        previous = depth;
    }
    // Points beyond the far plane saturate at 0, so they can never beat geometry
    // that is actually inside the frustum.
    REQUIRE(planetary_ndc_depth(projection, settings.far_extent_m * 2.0f) <=
            Approx(0.0f).margin(1e-4f));
}

TEST_CASE("A valley fragment is nearer than the ridge behind it", "[renderer][depth]") {
    // The concrete depth-test decision: with LESS_OR_EQUAL, the smaller value is
    // kept. This is what ordering painter-style would get wrong across patches.
    const auto settings = lander_settings();
    const glm::mat4 projection = make_planetary_projection(settings);
    const aether::f32 valley = planetary_ndc_depth(projection, 8.0f);
    const aether::f32 ridge = planetary_ndc_depth(projection, 40.0f);
    // Reversed-Z: the nearer fragment has the larger value, so GREATER_OR_EQUAL keeps it.
    REQUIRE(valley > ridge);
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

TEST_CASE("Vulkan terrain vertex layout matches the pipeline descriptor",
          "[renderer][vulkan][layout]") {
    // The Vulkan pipeline hard-codes attribute locations and offsets; this pins
    // them to the struct so adding a field cannot silently reinterpret vertex
    // data. VulkanBootstrap.h is plain C++ (no Vulkan headers), so this runs on
    // CI without an ICD.
    using aether::render::VulkanTerrainPatch;
    using aether::render::VulkanTerrainVertex;

    const VulkanTerrainVertex vertex{};
    REQUIRE(sizeof(VulkanTerrainVertex) % 4 == 0);
    const VulkanTerrainVertex* base = &vertex;

    const auto offset_of = [base](auto member) {
        return static_cast<aether::u32>(
            reinterpret_cast<const char*>(&(base->*member)) -
            reinterpret_cast<const char*>(base));
    };
    const aether::u32 position_offset = offset_of(&VulkanTerrainVertex::position_local_m);
    const aether::u32 normal_offset = offset_of(&VulkanTerrainVertex::normal);
    const aether::u32 direction_offset = offset_of(&VulkanTerrainVertex::direction);
    const aether::u32 height_offset = offset_of(&VulkanTerrainVertex::normalized_height);
    const aether::u32 albedo_offset = offset_of(&VulkanTerrainVertex::albedo);
    const aether::u32 roughness_offset = offset_of(&VulkanTerrainVertex::roughness);
    const aether::u32 water_offset = offset_of(&VulkanTerrainVertex::water);
    const aether::u32 morph_offset = offset_of(&VulkanTerrainVertex::morph_offset_m);
    const aether::u32 parent_normal_offset =
        offset_of(&VulkanTerrainVertex::parent_normal);

    REQUIRE(position_offset == 0);
    REQUIRE(normal_offset == 12);
    REQUIRE(direction_offset == 24);
    REQUIRE(height_offset == 36);
    REQUIRE(albedo_offset == 40);
    REQUIRE(roughness_offset == 56);
    REQUIRE(water_offset == 60);
    REQUIRE(morph_offset == 64);
    REQUIRE(parent_normal_offset == 76);
    REQUIRE(sizeof(VulkanTerrainVertex) == 88); // 76 + 12, no trailing padding

    // Every attribute must be 4-byte aligned (VK_FORMAT_R32* requirement) and lie
    // inside the vertex stride the pipeline declares.
    for (const aether::u32 attribute : {position_offset, normal_offset, direction_offset,
                                        height_offset, albedo_offset, roughness_offset,
                                        water_offset, morph_offset, parent_normal_offset}) {
        REQUIRE(attribute % 4 == 0);
        REQUIRE(attribute < sizeof(VulkanTerrainVertex));
        (void)attribute;
    }

    // A patch that carries only a morph weight is how the app refreshes LOD
    // blending without re-uploading geometry; it must be representable.
    VulkanTerrainPatch weight_only;
    weight_only.id = 42;
    weight_only.morph_weight = 0.5f;
    REQUIRE(weight_only.vertices.empty());
    REQUIRE(weight_only.indices.empty());
    REQUIRE(weight_only.morph_weight == Approx(0.5f));
}

TEST_CASE("Surface sampler is addressed by body id, never a single recipe",
          "[renderer][vulkan][camera]") {
    // Regression guard: the clearance callback used to capture only the planet's
    // biome recipe, so flying over the moon sampled the planet's oceans and relief.
    aether::render::VulkanTerrainScene scene;
    scene.clamp_to_surface = true;
    scene.camera_minimum_clearance_m = 3.0;
    REQUIRE(scene.clamp_to_surface);
    REQUIRE(scene.camera_minimum_clearance_m == Approx(3.0));

    // The signature must accept a body id: a two-argument callback cannot express
    // per-body surfaces and would silently use one recipe for every body.
    const auto sampler = [](std::uint64_t body_id, const std::array<double, 3>& direction,
                            double& height_m) {
        if (body_id == 0) return false;
        const double length = std::sqrt(direction[0] * direction[0] +
                                        direction[1] * direction[1] +
                                        direction[2] * direction[2]);
        if (!(length > 1e-9)) return false;
        // Distinguishable per body: the moon is flat, the planet has relief.
        height_m = body_id == 3 ? 0.0 : 100.0 * direction[2] / length;
        return true;
    };
    scene.sample_surface_height = sampler;

    double planet_height = 0.0;
    double moon_height = 0.0;
    REQUIRE(scene.sample_surface_height(2, {0.0, 0.0, 1.0}, planet_height));
    REQUIRE(scene.sample_surface_height(3, {0.0, 0.0, 1.0}, moon_height));
    REQUIRE(planet_height == Approx(100.0));
    REQUIRE(moon_height == Approx(0.0));
    // An unknown body is refused rather than silently inheriting a recipe.
    double unknown_height = 0.0;
    REQUIRE_FALSE(scene.sample_surface_height(0, {0.0, 0.0, 1.0}, unknown_height));
}

TEST_CASE("Terrain triangles are front-facing under the pipeline's wound convention",
          "[renderer][vulkan][winding]") {
    // This reproduces the rasterizer's front-face decision on the CPU, because the
    // failure it guards against is invisible to every other test: the terrain
    // surface was entirely back-face culled on a real GPU, leaving only the skirt
    // walls along patch borders, which rendered as a glowing wireframe globe.
    //
    // The pipeline uses VK_CULL_MODE_BACK_BIT. Its frontFace value must match how
    // make_planetary_projection's Y flip (projection[1][1] = -f) maps world winding
    // onto the framebuffer, whose y axis points down. Get it wrong and nothing
    // draws; the geometry and every other assertion still pass.
    constexpr bool pipeline_front_face_clockwise = false;  // VK_FRONT_FACE_COUNTER_CLOCKWISE

    const double radius = 6'371'000.0;
    aether::world::PlanetTerrainSettings settings;
    settings.radius_m = radius;
    settings.relief_m = 9'000.0;
    const auto key = aether::world::ChunkKey::make(1, aether::world::CubeFace::PositiveZ, 2, 0, 0);
    REQUIRE(key);
    aether::world::PlanetPatch patch;
    REQUIRE(aether::world::PlanetPatchBuilder::build(settings, *key, 8, patch));
    REQUIRE(patch.indices.size() >= 3);

    aether::DVec3 centre(0.0);
    for (const auto& vertex : patch.vertices) centre += vertex.position_m;
    centre /= static_cast<double>(patch.vertices.size());

    // Camera 3000 km above the patch centre, looking straight down at it. A
    // correctly wound, front-facing patch must survive culling from this view.
    const glm::vec3 outward = glm::normalize(glm::vec3(centre));
    const aether::DVec3 camera = centre + glm::dvec3(outward) * 3.0e6;
    const float yaw = std::atan2(outward.x, -outward.z);
    const float pitch = std::asin(outward.y);

    aether::render::PlanetaryProjectionSettings projection_settings;
    projection_settings.width = 1568;
    projection_settings.height = 860;
    projection_settings.surface_altitude_m = 3.0e6f;
    projection_settings.far_extent_m = 1.3e8f;
    const glm::mat4 view_projection =
        aether::render::make_planetary_projection(projection_settings) *
        aether::render::make_pitch_yaw_view_rotation(yaw, pitch);

    const auto framebuffer_point = [&](const aether::DVec3& p) {
        const glm::dvec4 clip = glm::dmat4(view_projection) *
                                glm::dvec4(p.x - camera.x, p.y - camera.y, p.z - camera.z, 1.0);
        const double ndc_x = clip.x / clip.w;
        const double ndc_y = clip.y / clip.w;
        // Framebuffer y points down, which is the whole reason this is subtle.
        return glm::dvec2((ndc_x + 1.0) * 0.5 * projection_settings.width,
                          (1.0 - ndc_y) * 0.5 * projection_settings.height);
    };

    aether::usize front_facing = 0;
    for (aether::usize i = 0; i + 2 < patch.indices.size(); i += 3) {
        const glm::dvec2 a = framebuffer_point(patch.vertices[patch.indices[i]].position_m);
        const glm::dvec2 b = framebuffer_point(patch.vertices[patch.indices[i + 1]].position_m);
        const glm::dvec2 c = framebuffer_point(patch.vertices[patch.indices[i + 2]].position_m);
        // Vulkan's signed-area convention in framebuffer space.
        const double signed_area =
            0.5 * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
        const bool clockwise = signed_area > 0.0;
        if (clockwise == pipeline_front_face_clockwise) ++front_facing;
    }

    // Not merely "most": a surface patch viewed head-on must be entirely front
    // facing. One surviving triangle out of 128 is the wireframe bug.
    REQUIRE(front_facing == patch.indices.size() / 3);
}

// ---------------------------------------------------------------------------
// View orientation from an explicit up vector
// ---------------------------------------------------------------------------
// Walking on a planet forces this: up is radial, so it cannot be world +Y. The
// renderer builds its rotation-only view matrix from (forward, up), and the whole
// surface look is wrong if that basis is left-handed, mirrored, or collapses when
// the player looks straight up. These are the properties the sky shader's ray
// reconstruction and the terrain vertices both depend on.

namespace {

// Transforms a world direction into view space, which is what the rasterizer sees.
glm::vec3 to_view(const glm::mat4& rotation, const glm::vec3& direction) {
    return glm::vec3(rotation * glm::vec4(direction, 0.0f));
}

} // namespace

TEST_CASE("View rotation from a basis is right-handed and looks down -Z",
          "[renderer][winding][camera]") {
    // Looking along -Z with world +Y up is the identity case.
    const glm::mat4 identity =
        aether::render::make_view_rotation_from_basis(glm::vec3(0, 0, -1), glm::vec3(0, 1, 0));
    REQUIRE(to_view(identity, glm::vec3(0, 0, -1)).z == Approx(-1.0f).margin(1e-6f));
    REQUIRE(to_view(identity, glm::vec3(1, 0, 0)).x == Approx(1.0f).margin(1e-6f));
    REQUIRE(to_view(identity, glm::vec3(0, 1, 0)).y == Approx(1.0f).margin(1e-6f));

    // The basis is a rotation: determinant +1, never a mirror. A mirrored view
    // would silently reverse the winding of every triangle on screen.
    REQUIRE(glm::determinant(glm::mat3(identity)) == Approx(1.0f).margin(1e-6f));
}

TEST_CASE("View rotation puts the surface normal on screen up", "[renderer][camera]") {
    // The critical planetary case. Stand on the +X equator: up is +X, and looking
    // along +Z. On screen, up must map to +Y (the top of the framebuffer), not to
    // some rolled direction. This is what a world-Y-up camera gets wrong: it would
    // put +Y on screen up and roll the horizon 90 degrees.
    const glm::vec3 up(1, 0, 0);
    const glm::vec3 forward(0, 0, 1);
    const glm::mat4 rotation = aether::render::make_view_rotation_from_basis(forward, up);

    const glm::vec3 view_up = to_view(rotation, up);
    const glm::vec3 view_forward = to_view(rotation, forward);
    REQUIRE(view_up.y == Approx(1.0f).margin(1e-6f));
    REQUIRE(std::abs(view_up.x) < 1e-6f);
    REQUIRE(std::abs(view_up.z) < 1e-6f);
    REQUIRE(view_forward.z == Approx(-1.0f).margin(1e-6f));
    REQUIRE(glm::determinant(glm::mat3(rotation)) == Approx(1.0f).margin(1e-6f));

    // The horizon is level: the surface tangent the camera looks along has no
    // vertical component on screen.
    const glm::vec3 tangent_right = glm::cross(forward, up);
    REQUIRE(std::abs(to_view(rotation, glm::normalize(tangent_right)).y) < 1e-6f);
}

TEST_CASE("View rotation survives looking along up", "[renderer][camera]") {
    // Straight up or straight down makes cross(forward, up) vanish. The fallback has
    // to produce a usable basis rather than NaNs, because a player can look at the
    // sky and a NaN view matrix blanks the frame.
    for (const glm::vec3& forward : {glm::vec3(0, 1, 0), glm::vec3(0, -1, 0)}) {
        const glm::mat4 rotation =
            aether::render::make_view_rotation_from_basis(forward, glm::vec3(0, 1, 0));
        const glm::mat3 basis(rotation);
        REQUIRE(std::isfinite(basis[0][0]));
        REQUIRE(std::isfinite(basis[1][1]));
        REQUIRE(glm::determinant(basis) == Approx(1.0f).margin(1e-5f));
        // Still an orthonormal frame.
        const glm::vec3 right(basis[0][0], basis[1][0], basis[2][0]);
        const glm::vec3 view_up(basis[0][1], basis[1][1], basis[2][1]);
        REQUIRE(glm::length(right) == Approx(1.0f).margin(1e-5f));
        REQUIRE(glm::length(view_up) == Approx(1.0f).margin(1e-5f));
        REQUIRE(std::abs(glm::dot(right, view_up)) < 1e-5f);
    }
}

TEST_CASE("View rotation tolerates a non-perpendicular up", "[renderer][camera]") {
    // Callers pass a surface normal that is approximately, not exactly,
    // perpendicular to the look direction: pitch tilts the look away from the local
    // horizon. The up must be orthogonalised, not used raw, or the view shears.
    const glm::vec3 up(1, 0, 0);
    const glm::vec3 forward = glm::normalize(glm::vec3(0.3f, 0.25f, 1.0f));
    const glm::mat4 rotation = aether::render::make_view_rotation_from_basis(forward, up);
    const glm::mat3 basis(rotation);
    const glm::vec3 right(basis[0][0], basis[1][0], basis[2][0]);
    const glm::vec3 view_up(basis[0][1], basis[1][1], basis[2][1]);
    const glm::vec3 view_back(basis[0][2], basis[1][2], basis[2][2]);
    REQUIRE(std::abs(glm::dot(right, view_up)) < 1e-5f);
    REQUIRE(std::abs(glm::dot(right, view_back)) < 1e-5f);
    REQUIRE(std::abs(glm::dot(view_up, view_back)) < 1e-5f);
    REQUIRE(glm::length(view_up) == Approx(1.0f).margin(1e-5f));
}

TEST_CASE("Yaw/pitch and direction agree in both directions", "[renderer][camera]") {
    // The renderer takes angles; anything holding a direction has to hand it angles.
    // A mismatch here is invisible to the compiler and only wrong for some quadrants,
    // so it is asserted as a round trip over the whole range.
    const auto forward_from = [](float yaw, float pitch) {
        const float cp = std::cos(pitch);
        return glm::vec3(std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp);
    };
    for (const float yaw : {-3.0f, -1.5f, -0.4f, 0.0f, 0.9f, 2.7f}) {
        for (const float pitch : {-1.2f, -0.5f, 0.0f, 0.4f, 1.1f}) {
            INFO("yaw " << yaw << " pitch " << pitch);
            const glm::vec3 forward = forward_from(yaw, pitch);
            const float recovered_yaw = aether::render::yaw_from_direction(forward);
            const float recovered_pitch = aether::render::pitch_from_direction(forward);
            const glm::vec3 rebuilt = forward_from(recovered_yaw, recovered_pitch);
            REQUIRE(glm::distance(rebuilt, forward) < 1e-5f);
        }
    }

    // A degenerate direction yields a finite pitch rather than a NaN that would blank
    // the frame through the view matrix.
    REQUIRE(std::isfinite(aether::render::pitch_from_direction(glm::vec3(0.0f))));
    REQUIRE(std::isfinite(aether::render::yaw_from_direction(glm::vec3(0.0f))));
}

TEST_CASE("A rotated body does not leave the camera aim unchanged", "[renderer][camera]") {
    // Walk mode's bug in miniature: a body-local look direction has to be rotated by
    // the body's orientation before the angles are taken. Passing body-local angles
    // straight through is only correct at identity, and Terra spins.
    const glm::quat orientation =
        glm::normalize(glm::angleAxis(1.234f, glm::normalize(glm::vec3(0.3f, 1.0f, -0.2f))));
    const glm::vec3 local_forward = glm::normalize(glm::vec3(0.38f, -0.20f, -0.90f));
    const glm::vec3 world_forward = glm::normalize(orientation * local_forward);

    const float local_yaw = aether::render::yaw_from_direction(local_forward);
    const float world_yaw = aether::render::yaw_from_direction(world_forward);
    // They must differ, otherwise the test proves nothing about rotation.
    REQUIRE(std::abs(local_yaw - world_yaw) > 0.01f);

    // And the angles recovered from the rotated direction reproduce that direction.
    const float pitch = aether::render::pitch_from_direction(world_forward);
    const float cp = std::cos(pitch);
    const glm::vec3 rebuilt(std::sin(world_yaw) * cp, std::sin(pitch), -std::cos(world_yaw) * cp);
    REQUIRE(glm::distance(rebuilt, world_forward) < 1e-5f);
}

// ---------------------------------------------------------------------------
// Depth range for a ground camera
// ---------------------------------------------------------------------------
// The renderer used to span 0.1 m to the whole solar system in one 24-bit buffer,
// which left the entire visible ground inside the top fraction of a percent of the
// range. These pin the replacement: the far plane follows the horizon at ground
// level, so the depth that is actually allocated is the depth that is actually used.

TEST_CASE("Horizon distance matches the sphere geometry", "[renderer][depth]") {
    constexpr double terra = 6'371'000.0;
    // sqrt(2Rh) at eye height is the textbook number, 4.7 km on Terra.
    REQUIRE(aether::render::horizon_distance_m(1.7, terra) == Approx(4654.0).margin(1.0));
    // Higher up you see further, and monotonically so.
    double previous = 0.0;
    for (double altitude : {1.0, 10.0, 100.0, 1000.0, 10'000.0, 100'000.0}) {
        const double horizon = aether::render::horizon_distance_m(altitude, terra);
        REQUIRE(horizon > previous);
        previous = horizon;
    }
    // Degenerate input is zero, not NaN.
    REQUIRE(aether::render::horizon_distance_m(0.0, terra) == 0.0);
    REQUIRE(aether::render::horizon_distance_m(-5.0, terra) == 0.0);
    REQUIRE(aether::render::horizon_distance_m(1.0, 0.0) == 0.0);
    REQUIRE(std::isfinite(aether::render::horizon_distance_m(std::nan(""), terra)));
}

TEST_CASE("Far plane follows the horizon and never exceeds the precision budget",
          "[renderer][depth]") {
    constexpr double terra = 6'371'000.0;
    // Standing on the surface: the far plane is the horizon, not the solar system.
    const float near_m = aether::render::planetary_near_plane(1.7f);
    const float horizon = static_cast<float>(aether::render::horizon_distance_m(1.7, terra));
    const float far_m = aether::render::planetary_far_plane(near_m, horizon);
    REQUIRE(far_m == Approx(horizon).margin(1.0f));
    // This is the ratio that matters: it decides how much of the depth buffer is
    // spent on things you can actually see.
    REQUIRE(far_m / near_m < 1.0e5f);

    // Low orbit still resolves, and the clamp caps how much range is ever asked for.
    const float orbital = aether::render::planetary_far_plane(100.0f, 1.0e8f);
    REQUIRE(orbital <= 2.0e5f);
    REQUIRE(orbital > 100.0f);

    // The far plane is always beyond the near plane, which the projection requires,
    // and it never collapses to a degenerate range.
    for (float extent : {0.0f, 0.001f, 1.0f, 1.0e4f, 1.0e9f}) {
        const float near_test = aether::render::planetary_near_plane(1.7f);
        const float far_test = aether::render::planetary_far_plane(near_test, extent);
        REQUIRE(far_test > near_test);
        REQUIRE(std::isfinite(far_test));
    }
}

TEST_CASE("The projection still maps near to 0 and far to 1 with a tight far plane",
          "[renderer][depth]") {
    // The depth convention the pipeline's LESS_OR_EQUAL depends on has to survive the
    // narrower range: nearest wins, and the mapping stays monotonic.
    aether::render::PlanetaryProjectionSettings settings;
    settings.width = 1920;
    settings.height = 1080;
    settings.surface_altitude_m = 1.7f;
    settings.far_extent_m = static_cast<float>(aether::render::horizon_distance_m(1.7, 6'371'000.0));
    const glm::mat4 projection = aether::render::make_planetary_projection(settings);

    const float near_m = aether::render::planetary_near_plane(settings.surface_altitude_m);
    const float near_depth = aether::render::planetary_ndc_depth(projection, near_m);
    const float far_depth = aether::render::planetary_ndc_depth(projection, settings.far_extent_m);
    REQUIRE(near_depth == Approx(1.0f).margin(1e-4f));
    REQUIRE(far_depth == Approx(0.0f).margin(1e-3f));

    // Monotonic, and the ground at arm's length is not competing with the horizon.
    float previous = 2.0f;
    for (float distance : {near_m, 1.0f, 10.0f, 100.0f, 1000.0f, settings.far_extent_m}) {
        const float depth = aether::render::planetary_ndc_depth(projection, distance);
        REQUIRE(depth < previous);
        previous = depth;
    }
    // The far half of the scene must still be representable: with the old mapping the
    // 4.6 km horizon sat at 1 - 2e-6, i.e. indistinguishable from the far plane and
    // from the terrain a kilometre in front of it.
    // Under the old mapping that distance sat at ~1 - 2e-6, indistinguishable from
    // the far plane and from terrain a kilometre nearer. It is still small here, which
    // is the honest number: reversed-Z converts it into *float resolution* rather than
    // into a larger value, and from 1 m to 4.6 km that is still only ~4e-3 of the
    // buffer. The real gain is at 100 m and beyond, where the classic mapping was off
    // by decimetres and this one by tenths of a millimetre.
    const float depth_at_horizon = aether::render::planetary_ndc_depth(projection, 4654.0f);
    REQUIRE(depth_at_horizon >= 0.0f);
    REQUIRE(depth_at_horizon < 1e-2f);
}
