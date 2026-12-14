// AETHER Engine -- walking on a planet surface.
//
// The thing that makes planetary walking different from flat-ground walking is
// that "down" is not a constant. Everything here checks the local frame and the
// consequences of it: gravity follows the radius, movement stays tangential, and a
// jump scales with the body's own gravity rather than using one hard-coded number.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/World/PlanetCollisionField.h>
#include <Aether/World/PlanetGravity.h>
#include <Aether/World/PlanetWalker.h>

#include <cmath>

using Catch::Approx;
using aether::f64;
using aether::DVec3;
using aether::world::PlanetWalkerBasis;
using aether::world::PlanetWalkerFrame;
using aether::world::PlanetWalkerSettings;

namespace {

// Terra and Luna, so the same input can be compared across two gravities.
constexpr f64 kTerraRadius = 6'371'000.0;
constexpr f64 kLunaRadius = 1'737'400.0;

} // namespace

TEST_CASE("The walker's up vector is radial and gravity follows the radius",
          "[world][walker]") {
    const f64 terra_mu = aether::world::gravity_parameter(9.81, kTerraRadius);
    const f64 luna_mu = aether::world::gravity_parameter(1.62, kLunaRadius);
    REQUIRE(terra_mu > 0.0);
    REQUIRE(luna_mu > 0.0);

    // Standing at the datum on the +Z axis.
    const DVec3 feet(0.0, 0.0, kTerraRadius);
    const auto frame = aether::world::make_planet_walker_frame(feet, kTerraRadius, terra_mu, 0.0);
    REQUIRE(frame.valid);
    REQUIRE(frame.up.z == Approx(1.0));
    // Surface gravity agrees with the authored value to within the datum-sphere
    // difference (g0 is quoted at 45 degrees latitude).
    REQUIRE(frame.gravity_m_s2 == Approx(9.81).epsilon(0.01));

    // Gravity weakens with altitude: at two radii it is a quarter.
    const auto high = aether::world::make_planet_walker_frame(
        DVec3(0.0, 0.0, 2.0 * kTerraRadius), kTerraRadius, terra_mu, kTerraRadius);
    REQUIRE(high.valid);
    REQUIRE(high.gravity_m_s2 == Approx(frame.gravity_m_s2 / 4.0).epsilon(0.01));

    // The up vector follows the position, which is what makes walking round a
    // planet different from walking on a plane.
    const auto elsewhere = aether::world::make_planet_walker_frame(
        DVec3(kTerraRadius, 0.0, 0.0), kTerraRadius, terra_mu, 0.0);
    REQUIRE(elsewhere.valid);
    REQUIRE(std::abs(glm::dot(frame.up, elsewhere.up)) < 1e-12);

    // Luna's gravity is genuinely different, not Terra's with a different label.
    const auto luna = aether::world::make_planet_walker_frame(
        DVec3(0.0, 0.0, kLunaRadius), kLunaRadius, luna_mu, 0.0);
    REQUIRE(luna.valid);
    REQUIRE(luna.gravity_m_s2 == Approx(1.62).epsilon(0.01));

    // Degenerate input is rejected rather than producing NaN.
    REQUIRE_FALSE(aether::world::make_planet_walker_frame(DVec3(0.0), kTerraRadius, terra_mu, 0.0).valid);
    REQUIRE_FALSE(aether::world::make_planet_walker_frame(feet, kTerraRadius, 0.0, 0.0).valid);
}

TEST_CASE("Movement requests are projected onto the surface",
          "[world][walker]") {
    const DVec3 up(0.0, 0.0, 1.0);

    // Looking along the surface: forward passes straight through.
    const DVec3 along = aether::world::project_movement_onto_surface(DVec3(1.0, 0.0, 0.0), up);
    REQUIRE(along.x == Approx(1.0));
    REQUIRE(along.z == Approx(0.0).margin(1e-12));

    // Looking partly into the ground: the vertical part is removed and the result
    // is still unit length, so pressing forward while looking down does not walk
    // into the terrain.
    const DVec3 into = aether::world::project_movement_onto_surface(DVec3(1.0, 0.0, -1.0), up);
    REQUIRE(into.z == Approx(0.0).margin(1e-12));
    REQUIRE(glm::length(into) == Approx(1.0));

    // Looking straight down has no tangential component at all.
    REQUIRE(glm::length(aether::world::project_movement_onto_surface(DVec3(0.0, 0.0, -1.0), up)) ==
            Approx(0.0).margin(1e-9));

    // The basis is orthonormal and right-handed.
    const PlanetWalkerBasis basis =
        aether::world::make_planet_walker_basis(DVec3(1.0, 0.0, 0.0), up);
    REQUIRE(basis.valid);
    REQUIRE(glm::length(basis.tangent) == Approx(1.0));
    REQUIRE(glm::length(basis.right) == Approx(1.0));
    REQUIRE(std::abs(glm::dot(basis.tangent, basis.right)) < 1e-12);
    REQUIRE(std::abs(glm::dot(basis.tangent, basis.up)) < 1e-12);
    REQUIRE(glm::distance(glm::cross(basis.tangent, basis.up), basis.right) < 1e-12);
}

TEST_CASE("A jump scales with the local gravity, not a constant",
          "[world][walker]") {
    const f64 terra_g = 9.81;
    const f64 luna_g = 1.62;
    constexpr f64 jump_height = 0.9;

    const f64 terra_speed = aether::world::jump_launch_speed(jump_height, terra_g);
    const f64 luna_speed = aether::world::jump_launch_speed(jump_height, luna_g);

    // v = sqrt(2 g h)
    REQUIRE(terra_speed == Approx(std::sqrt(2.0 * terra_g * jump_height)));
    REQUIRE(luna_speed == Approx(std::sqrt(2.0 * luna_g * jump_height)));
    // Same input, different worlds: Terra needs a much higher launch speed.
    REQUIRE(terra_speed > luna_speed * 2.0);

    // Round trip: the speed reaches the height it was computed for.
    REQUIRE(aether::world::jump_height_for_speed(terra_speed, terra_g) == Approx(jump_height));
    REQUIRE(aether::world::jump_height_for_speed(luna_speed, luna_g) == Approx(jump_height));

    // Reaching ORBIT ALTITUDE from a walk is not what this models: a 1 km launch
    // from the surface would need a speed far above walking, which is a useful
    // sanity bound on the formula rather than a claim about gameplay.
    const f64 summit = aether::world::jump_launch_speed(1'000.0, terra_g);
    REQUIRE(summit == Approx(140.0).epsilon(0.01));

    // Invalid input produces zero, never NaN.
    REQUIRE(aether::world::jump_launch_speed(-1.0, terra_g) == 0.0);
    REQUIRE(aether::world::jump_launch_speed(1.0, 0.0) == 0.0);
    REQUIRE(aether::world::jump_launch_speed(1.0, -9.81) == 0.0);
}

TEST_CASE("Walking velocity is tangential and frame-rate independent",
          "[world][walker]") {
    const DVec3 up(0.0, 0.0, 1.0);
    const PlanetWalkerBasis basis =
        aether::world::make_planet_walker_basis(DVec3(1.0, 0.0, 0.0), up);
    REQUIRE(basis.valid);

    // Grounded forward input gives full speed along the tangent.
    const DVec3 walk =
        aether::world::desired_walk_velocity(basis, 1.0, 0.0, 4.5, true, 0.25);
    REQUIRE(walk.x == Approx(4.5));
    REQUIRE(glm::dot(walk, up) == Approx(0.0).margin(1e-12));
    REQUIRE(glm::length(walk) == Approx(4.5));

    // Airborne movement is scaled down by air control, so a jump commits.
    const DVec3 air = aether::world::desired_walk_velocity(basis, 1.0, 0.0, 4.5, false, 0.25);
    REQUIRE(glm::length(air) == Approx(4.5 * 0.25));

    // Diagonal input is not faster than straight ahead.
    const DVec3 diagonal =
        aether::world::desired_walk_velocity(basis, 1.0, 1.0, 4.5, true, 0.25);
    REQUIRE(glm::length(diagonal) == Approx(4.5).epsilon(1e-9));

    // Out-of-range input is clamped rather than scaled arbitrarily.
    const DVec3 huge = aether::world::desired_walk_velocity(basis, 9.0, 0.0, 4.5, true, 1.0);
    REQUIRE(glm::length(huge) == Approx(4.5));

    // Approach is exact and timestep independent: one 0.1 s step and ten 0.01 s
    // steps must land in the same place.
    const DVec3 start(0.0);
    const DVec3 target(4.5, 0.0, 0.0);
    const DVec3 one_step = aether::world::approach_velocity(start, target, 18.0, 0.1);
    DVec3 many_steps = start;
    for (int i = 0; i < 10; ++i) {
        many_steps = aether::world::approach_velocity(many_steps, target, 18.0, 0.01);
    }
    REQUIRE(one_step.x == Approx(many_steps.x).epsilon(1e-9));
    // And it actually approaches the target without overshooting.
    REQUIRE(one_step.x > 0.0);
    REQUIRE(one_step.x < target.x);

    // A zero or negative timestep changes nothing.
    REQUIRE(aether::world::approach_velocity(target, DVec3(0.0), 18.0, 0.0) == target);
    REQUIRE(aether::world::approach_velocity(target, DVec3(0.0), 18.0, -1.0) == target);
}

TEST_CASE("The walker's eye sits above the feet along the local up",
          "[world][walker]") {
    const PlanetWalkerSettings settings;
    // A realistic eye height for a human; if this drifts the camera ends up in the
    // ground or floating above the head.
    REQUIRE(settings.eye_height_m == Approx(1.7));
    // The capsule is 1.8 m tall: two radii plus the cylinder.
    REQUIRE(2.0 * (settings.capsule_radius_m + settings.capsule_half_height_m) ==
            Approx(1.8).margin(1e-9));

    const DVec3 feet(0.0, 0.0, kTerraRadius);
    const DVec3 up(0.0, 0.0, 1.0);
    const DVec3 eye = aether::world::walker_eye_position(feet, up, settings.eye_height_m);
    REQUIRE(glm::length(eye) == Approx(kTerraRadius + settings.eye_height_m));
    // 6 371 000 m plus 1.7 m: float64 has ~15 significant digits, so a comparison of
    // the *offset* still carries about 1e-9 m of representation error. The tolerance
    // is a nanometre, which is far below anything that matters and far above the
    // rounding.
    REQUIRE(glm::distance(eye - feet, up * settings.eye_height_m) < 1e-8);

    // On a tilted part of the world the eye moves along that local up, not world Y.
    const DVec3 tilted_up = glm::normalize(DVec3(1.0, 0.0, 1.0));
    const DVec3 eye_tilted =
        aether::world::walker_eye_position(feet, tilted_up, settings.eye_height_m);
    REQUIRE(glm::dot(eye_tilted - feet, tilted_up) == Approx(settings.eye_height_m));

    // Invalid height leaves the feet untouched rather than producing NaN.
    REQUIRE(aether::world::walker_eye_position(feet, up, -1.0) == feet);
}

TEST_CASE("The walker frame agrees with the collision field's surface frame",
          "[world][walker]") {
    // Two systems describe the same place: the collision field's tangent frame and
    // the walker's up vector. If they disagree, the character collides with a
    // surface tilted relative to the one it is walking on.
    aether::world::PlanetTerrainSettings terrain_settings;
    terrain_settings.radius_m = kTerraRadius;
    terrain_settings.relief_m = 9'000.0;
    terrain_settings.seed = 0x1CEB;
    const aether::world::PlanetTerrain terrain(terrain_settings);
    REQUIRE(terrain.valid());

    const DVec3 direction = glm::normalize(DVec3(0.3, -0.4, 0.8));
    aether::world::PlanetCollisionFieldSettings field_settings;
    field_settings.sample_count = 9;
    field_settings.cell_size_m = 2.0;
    const auto field =
        aether::world::build_planet_collision_field(terrain, direction, field_settings);
    REQUIRE(field.valid);

    const f64 mu = aether::world::gravity_parameter(9.81, kTerraRadius);
    const auto frame = aether::world::make_planet_walker_frame(
        field.frame.origin_body_m * (kTerraRadius + field.frame.altitude_m), kTerraRadius, mu,
        field.frame.altitude_m);
    REQUIRE(frame.valid);
    // The collision field's frame up and the walker's up are the same direction.
    REQUIRE(glm::distance(frame.up, field.frame.up) < 1e-9);
    // And the collision field reports the same altitude the walker stands at.
    REQUIRE(frame.altitude_m == Approx(field.frame.altitude_m));
}
