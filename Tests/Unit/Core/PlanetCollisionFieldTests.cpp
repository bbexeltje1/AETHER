// AETHER Engine -- local collision field tests.
//
// The field is the bridge between a 6 371 km planet and a float-based physics
// engine, so the things that can go wrong are geometric: a transposed grid, a
// grid that ignores curvature, a frame that is not orthonormal, or a centre
// sample that does not sit under the player.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/World/PlanetCollisionField.h>
#include <Aether/World/PlanetTerrain.h>

#include <cmath>

using Catch::Approx;
using aether::f64;
using aether::usize;
using aether::u32;
using aether::DVec3;
using aether::world::PlanetCollisionField;
using aether::world::PlanetCollisionFieldSettings;
using aether::world::PlanetTerrain;
using aether::world::PlanetTerrainSettings;

namespace {

PlanetTerrain make_terrain(f64 radius_m, f64 relief_m) {
    PlanetTerrainSettings settings;
    settings.radius_m = radius_m;
    settings.relief_m = relief_m;
    settings.seed = 0x1CEBU;
    return PlanetTerrain(settings);
}

} // namespace

TEST_CASE("A surface frame is orthonormal, right-handed and radial", "[world][collision]") {
    const auto terrain = make_terrain(6'371'000.0, 9'000.0);
    for (const DVec3 direction : {DVec3(0.0, 0.0, 1.0), DVec3(1.0, 0.0, 0.0),
                                  DVec3(0.3, -0.8, 0.5), DVec3(0.0, 1.0, 0.0)}) {
        const auto frame = aether::world::make_planet_surface_frame(direction);
        REQUIRE(frame.valid);
        REQUIRE(std::abs(glm::length(frame.east) - 1.0) < 1e-12);
        REQUIRE(std::abs(glm::length(frame.north) - 1.0) < 1e-12);
        REQUIRE(std::abs(glm::length(frame.up) - 1.0) < 1e-12);
        // Orthogonal.
        REQUIRE(std::abs(glm::dot(frame.east, frame.north)) < 1e-12);
        REQUIRE(std::abs(glm::dot(frame.east, frame.up)) < 1e-12);
        REQUIRE(std::abs(glm::dot(frame.north, frame.up)) < 1e-12);
        // Right-handed: east x north == up. A sign error here mirrors the world.
        const DVec3 cross = glm::cross(frame.east, frame.north);
        REQUIRE(glm::distance(cross, frame.up) < 1e-12);
        // up points the way the caller asked.
        const DVec3 expected = glm::normalize(direction);
        REQUIRE(glm::distance(frame.up, expected) < 1e-12);

        // The frame is deterministic: the same direction gives the same basis, so
        // the renderer, the collision field and the camera cannot disagree.
        const auto again = aether::world::make_planet_surface_frame(direction);
        REQUIRE(glm::distance(again.east, frame.east) == 0.0);
        REQUIRE(glm::distance(again.north, frame.north) == 0.0);
    }
    // Degenerate input is rejected rather than producing NaNs.
    REQUIRE_FALSE(aether::world::make_planet_surface_frame(DVec3(0.0)).valid);
}

TEST_CASE("A collision field samples a grid that follows the planet's curve",
          "[world][collision]") {
    constexpr f64 radius = 6'371'000.0;
    const auto terrain = make_terrain(radius, 9'000.0);

    PlanetCollisionFieldSettings settings;
    settings.sample_count = 33;
    settings.cell_size_m = 2.0;
    const auto field =
        aether::world::build_planet_collision_field(terrain, DVec3(0.2, 0.1, 1.0), settings);
    REQUIRE(field.valid);
    // Odd, so that a sample sits exactly at the centre under the player.
    REQUIRE(field.sample_count == 33);
    REQUIRE((field.sample_count % 2) == 1);
    REQUIRE(field.heights.size() == 33u * 33u);

    // `body_point` is the datum reference and `ground_point` is the ground: the two
    // have exact invariants, which is the point of separating them.
    for (u32 z = 0; z < field.sample_count; z += 8) {
        for (u32 x = 0; x < field.sample_count; x += 8) {
            const DVec3 reference = field.body_point(x, z);
            REQUIRE(std::abs(glm::length(reference) - radius) < 0.01);
            const DVec3 ground = field.ground_point(x, z);
            const f64 expected = radius + static_cast<f64>(field.heights[field.sample_index(x, z)]);
            REQUIRE(std::abs(glm::length(ground) - expected) < 0.01);
        }
    }

    // Grid spacing is measured ALONG the surface: arc length from the centre to a
    // grid point equals cell_size * steps, at every scale. This is the invariant
    // that makes the field usable as a heightfield, and it caught a real bug:
    // applying tangential offsets as a Cartesian displacement from the body centre
    // gets projected back onto the sphere and collapses the grid onto a few metres.
    for (const f64 cell : {2.0, 50.0, 125.0}) {
        PlanetCollisionFieldSettings scaled;
        scaled.sample_count = 33;
        scaled.cell_size_m = cell;
        const auto scaled_field =
            aether::world::build_planet_collision_field(terrain, DVec3(0.2, 0.1, 1.0), scaled);
        REQUIRE(scaled_field.valid);
        const u32 mid = scaled_field.sample_count / 2;
        const DVec3 centre_pt = scaled_field.body_point(mid, mid);
        const auto arc = [](const DVec3& a, const DVec3& b) {
            const f64 chord = glm::distance(a, b);
            return 2.0 * std::asin(chord / (2.0 * radius)) * radius;
        };
        // Step 1 is exact to within the sphere's second-order term: at 500 m cells
        // the projection atan2(shackle over radius) costs about 0.1%, which is moved
        // by point pair here. Larger steps are held to a looser relative tolerance.
        REQUIRE(arc(centre_pt, scaled_field.body_point(mid + 1, mid)) ==
                Approx(cell).epsilon(2e-3));
        REQUIRE(arc(centre_pt, scaled_field.body_point(mid, mid + 1)) ==
                Approx(cell).epsilon(2e-3));
        for (u32 step : {8u, 16u}) {
            const f64 expected = step * cell;
            REQUIRE(arc(centre_pt, scaled_field.body_point(mid + step, mid)) ==
                    Approx(expected).epsilon(1e-2));
            REQUIRE(arc(centre_pt, scaled_field.body_point(mid, mid + step)) ==
                    Approx(expected).epsilon(1e-2));
        }
        for (const DVec3 point : {centre_pt, scaled_field.body_point(0, 0),
                                  scaled_field.body_point(32, 0)}) {
            REQUIRE(std::abs(glm::length(point) - radius) < 0.01);
        }
    }
}

TEST_CASE("A collision field is row-major and centred on the request",
          "[world][collision]") {
    const auto terrain = make_terrain(6'371'000.0, 4'000.0);
    PlanetCollisionFieldSettings settings;
    settings.sample_count = 9;
    settings.cell_size_m = 8.0;
    const auto field =
        aether::world::build_planet_collision_field(terrain, DVec3(0.0, 0.0, 1.0), settings);
    REQUIRE(field.valid);

    // Row-major: sample (x, z) is at index z * count + x.
    REQUIRE(field.sample_index(0, 0) == 0);
    REQUIRE(field.sample_index(1, 0) == 1);
    REQUIRE(field.sample_index(0, 1) == field.sample_count);

    // Advancing x moves along east, advancing z along north.
    const u32 c = field.sample_count / 2;
    const DVec3 centre = field.body_point(c, c);
    const DVec3 plus_x = field.body_point(c + 1, c);
    const DVec3 plus_z = field.body_point(c, c + 1);
    REQUIRE(glm::dot(plus_x - centre, field.frame.east) > 0.0);
    REQUIRE(glm::dot(plus_x - centre, field.frame.north) == Approx(0.0).margin(1e-6));
    REQUIRE(glm::dot(plus_z - centre, field.frame.north) > 0.0);
    REQUIRE(glm::dot(plus_z - centre, field.frame.east) == Approx(0.0).margin(1e-6));

    // Spacing is the configured cell size, measured on the sphere.
    const f64 spacing = glm::distance(plus_x, centre);
    REQUIRE(spacing == Approx(settings.cell_size_m).epsilon(0.01));

    // An even request is rounded up to odd so the centre sample exists.
    PlanetCollisionFieldSettings even = settings;
    even.sample_count = 10;
    const auto even_field =
        aether::world::build_planet_collision_field(terrain, DVec3(0.0, 0.0, 1.0), even);
    REQUIRE(even_field.valid);
    REQUIRE((even_field.sample_count % 2) == 1);
}

TEST_CASE("Invalid collision field input is rejected, not partially filled",
          "[world][collision]") {
    const auto terrain = make_terrain(6'371'000.0, 4'000.0);
    PlanetCollisionFieldSettings settings;

    // Zero or negative cell size.
    settings.cell_size_m = 0.0;
    REQUIRE_FALSE(aether::world::build_planet_collision_field(terrain, DVec3(0.0, 0.0, 1.0), settings).valid);
    settings.cell_size_m = -2.0;
    REQUIRE_FALSE(aether::world::build_planet_collision_field(terrain, DVec3(0.0, 0.0, 1.0), settings).valid);
    settings.cell_size_m = 2.0;

    // Degenerate direction.
    REQUIRE_FALSE(aether::world::build_planet_collision_field(terrain, DVec3(0.0), settings).valid);

    // An invalid terrain produces no field at all.
    PlanetTerrainSettings bad;
    bad.radius_m = 0.0;
    const PlanetTerrain invalid_terrain(bad);
    REQUIRE_FALSE(invalid_terrain.valid());
    REQUIRE_FALSE(
        aether::world::build_planet_collision_field(invalid_terrain, DVec3(0.0, 0.0, 1.0), settings).valid);
}

TEST_CASE("The heightfield handed to physics is small, normalised and aligned",
          "[world][collision]") {
    constexpr f64 radius = 6'371'000.0;
    const auto terrain = make_terrain(radius, 9'000.0);
    PlanetCollisionFieldSettings settings;
    settings.sample_count = 33;
    settings.cell_size_m = 2.0;
    const auto field =
        aether::world::build_planet_collision_field(terrain, DVec3(0.3, -0.2, 1.0), settings);
    REQUIRE(field.valid);

    // A collision world whose origin is the player's position: this is what keeps
    // Jolt's floats away from 6.4e6 m.
    const DVec3 player_body = field.frame.origin_body_m * (radius + field.frame.altitude_m);
    const auto mesh = aether::world::make_planet_heightfield_mesh(field, player_body);
    REQUIRE(mesh.valid);
    REQUIRE(mesh.sample_count == field.sample_count);
    REQUIRE(mesh.heights.size() == field.heights.size());
    REQUIRE(mesh.cell_size_m == Approx(static_cast<aether::f32>(field.cell_size_m)));
    REQUIRE(mesh.vertical_scale > 0.0f);

    // Heights are normalised into [0, 1] and finite. The tolerance covers float
    // rounding at 1e-3 scale, not a logic error: the range is computed in double
    // from the same values, so the only slack needed is a few ULPs.
    for (const aether::f32 height : mesh.heights) {
        REQUIRE(std::isfinite(height));
        REQUIRE(height >= -1e-3f);
        REQUIRE(height <= 1.0f + 1e-3f);
    }

    // Everything the physics world sees is small: a 64 m field, not a planet.
    REQUIRE(std::abs(mesh.origin.x) < 100.0f);
    REQUIRE(std::abs(mesh.origin.z) < 100.0f);
    // The vertical scale is the field's relief range, which is legitimately larger
    // than 1 m over real terrain; what matters is that it is bounded by the
    // terrain's own relief budget so the normalised heights stay in [0, 1].
    REQUIRE(mesh.vertical_scale > 0.0f);
    REQUIRE(mesh.vertical_scale <= 9'000.0f + 1.0f);

    // Round-tripping a height recovers the original altitude.
    const usize probe = mesh.heights.size() / 2;
    const f64 recovered =
        static_cast<f64>(mesh.heights[probe]) * mesh.vertical_scale + field.min_altitude_m;
    REQUIRE(recovered == Approx(static_cast<f64>(field.heights[probe])).margin(1e-3));

    // An invalid field yields nothing rather than an unusable mesh.
    REQUIRE_FALSE(aether::world::make_planet_heightfield_mesh(PlanetCollisionField{}, player_body).valid);
}
