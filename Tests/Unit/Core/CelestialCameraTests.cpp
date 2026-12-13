#include <Aether/World/CelestialCamera.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using Catch::Approx;
using aether::CelestialCameraPose;
using aether::DQuat;
using aether::DVec3;
using aether::follow_celestial_body;
using aether::world::CelestialBodyState;

namespace {

CelestialBodyState body_state(const DVec3& position, const DQuat& orientation) {
    CelestialBodyState state;
    state.id = 42;
    state.position_m = position;
    state.orientation = glm::normalize(orientation);
    state.radius_m = 6'371'000.0;
    state.relief_m = 9'000.0;
    return state;
}

void require_vector_near(const DVec3& actual, const DVec3& expected, double margin) {
    REQUIRE(actual.x == Approx(expected.x).margin(margin));
    REQUIRE(actual.y == Approx(expected.y).margin(margin));
    REQUIRE(actual.z == Approx(expected.z).margin(margin));
}

}  // namespace

TEST_CASE("A camera is unchanged when the body transform is unchanged",
          "[world][celestial][camera]") {
    const CelestialBodyState body =
        body_state(DVec3(1.0e9, -2.0e8, 3.0e8), DQuat(1.0, 0.0, 0.0, 0.0));
    CelestialCameraPose pose;
    pose.position_world_m = DVec3(1.0e9, -2.0e8, 3.0e8 + 6'380'000.0);
    pose.yaw_radians = 0.4f;
    pose.pitch_radians = -0.2f;

    const CelestialCameraPose out = follow_celestial_body(body, body, pose);
    require_vector_near(out.position_world_m, pose.position_world_m, 1e-6);
    REQUIRE(out.yaw_radians == Approx(pose.yaw_radians).margin(1e-6));
    REQUIRE(out.pitch_radians == Approx(pose.pitch_radians).margin(1e-6));
}

TEST_CASE("Body translation carries the camera without changing its view direction",
          "[world][celestial][camera]") {
    const DQuat identity(1.0, 0.0, 0.0, 0.0);
    const CelestialBodyState previous = body_state(DVec3(0.0), identity);
    const CelestialBodyState current = body_state(DVec3(100.0, -250.0, 0.5), identity);

    CelestialCameraPose pose;
    pose.position_world_m = DVec3(5.0, 10.0, 6'371'002.0);
    pose.yaw_radians = 1.1f;
    pose.pitch_radians = -0.35f;

    const CelestialCameraPose out = follow_celestial_body(previous, current, pose);
    require_vector_near(out.position_world_m + DVec3(-5.0, -10.0, -6'371'002.0),
                        DVec3(100.0, -250.0, 0.5), 1e-6);
    REQUIRE(out.yaw_radians == Approx(pose.yaw_radians).margin(1e-6));
    REQUIRE(out.pitch_radians == Approx(pose.pitch_radians).margin(1e-6));
}

TEST_CASE("A body spin rotates both the camera position and its forward vector",
          "[world][celestial][camera]") {
    const CelestialBodyState previous =
        body_state(DVec3(0.0), DQuat(1.0, 0.0, 0.0, 0.0));
    const DQuat quarter_turn = aether::quat_from_axis_angle(DVec3(0.0, 1.0, 0.0),
                                                            0.5 * 3.14159265358979323846);
    const CelestialBodyState current = body_state(DVec3(0.0), quarter_turn);

    const double altitude = 2'000.0;
    CelestialCameraPose pose;
    pose.position_world_m = DVec3(0.0, 0.0, 6'371'000.0 + altitude);
    pose.yaw_radians = 0.0f;
    pose.pitch_radians = 0.0f;

    const CelestialCameraPose out = follow_celestial_body(previous, current, pose);
    require_vector_near(out.position_world_m,
                        DVec3(6'371'000.0 + altitude, 0.0, 0.0), 1e-5);
    // Original forward is -Z; +90 degrees about Y maps it to -X.
    REQUIRE(out.yaw_radians == Approx(-1.57079632679f).margin(1e-5));
    REQUIRE(out.pitch_radians == Approx(0.0f).margin(1e-5));

    const DVec3 forward = aether::celestial_camera_forward(out.yaw_radians,
                                                           out.pitch_radians);
    require_vector_near(forward, DVec3(-1.0, 0.0, 0.0), 1e-5);
}

TEST_CASE("Forward and reverse body poses round-trip a bounded camera",
          "[world][celestial][camera]") {
    const CelestialBodyState a = body_state(DVec3(1.0e8, 2.0e7, -3.0e7),
                                             DQuat(1.0, 0.0, 0.0, 0.0));
    const CelestialBodyState b =
        body_state(DVec3(1.0e8, 2.0e7, -3.0e7),
                   aether::quat_from_axis_angle(DVec3(0.0, 1.0, 0.0), 0.7));

    CelestialCameraPose pose;
    pose.position_world_m = DVec3(1.0e8 + 400.0, 2.0e7 + 50.0, -3.0e7 + 6'372'000.0);
    pose.yaw_radians = 0.31f;
    pose.pitch_radians = -0.12f;

    const CelestialCameraPose forward = follow_celestial_body(a, b, pose);
    const CelestialCameraPose back = follow_celestial_body(b, a, forward);
    require_vector_near(back.position_world_m, pose.position_world_m, 1e-4);
    REQUIRE(back.yaw_radians == Approx(pose.yaw_radians).margin(1e-4));
    REQUIRE(back.pitch_radians == Approx(pose.pitch_radians).margin(1e-4));
}

TEST_CASE("Invalid camera or body input is returned unchanged",
          "[world][celestial][camera]") {
    CelestialCameraPose pose;
    pose.position_world_m = DVec3(1.0, 2.0, 3.0);
    pose.yaw_radians = 0.2f;
    pose.pitch_radians = -0.1f;

    CelestialBodyState invalid;
    invalid.id = 42;
    invalid.radius_m = 0.0;
    const CelestialBodyState valid = body_state(DVec3(0.0), DQuat(1.0, 0.0, 0.0, 0.0));

    const CelestialCameraPose out = follow_celestial_body(invalid, valid, pose);
    require_vector_near(out.position_world_m, pose.position_world_m, 0.0);
    REQUIRE(out.yaw_radians == pose.yaw_radians);
    REQUIRE(out.pitch_radians == pose.pitch_radians);
}
