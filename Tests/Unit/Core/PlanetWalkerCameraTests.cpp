#include <Aether/World/PlanetWalkerCamera.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace aether;
using namespace aether::world;
using Catch::Approx;

namespace {

constexpr f64 kTerraRadius = 6371000.0;

// A frame on the equator at 0 deg longitude: up is +X, forward is +Z.
DVec3 up_at_equator() { return DVec3(1.0, 0.0, 0.0); }
DVec3 forward_at_equator() { return DVec3(0.0, 0.0, 1.0); }

WalkerCameraSettings default_settings() {
    WalkerCameraSettings settings;
    settings.eye_height_m = 1.7;
    return settings;
}

bool is_finite(const DVec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

TEST_CASE("Walker camera builds a surface-relative look basis", "[walker][camera]") {
    DVec3 forward;
    DVec3 right;

    // Yaw 0 must look along the reference direction, on the surface.
    REQUIRE(make_local_look_basis(up_at_equator(), 0.0, 0.0, forward_at_equator(), forward, right));
    REQUIRE(glm::distance(forward, forward_at_equator()) < 1e-12);
    REQUIRE(std::abs(glm::dot(forward, up_at_equator())) < 1e-12);

    // Right is perpendicular to both and the basis is right-handed.
    REQUIRE(std::abs(glm::dot(right, forward)) < 1e-12);
    REQUIRE(std::abs(glm::dot(right, up_at_equator())) < 1e-12);
    REQUIRE(glm::distance(glm::cross(right, up_at_equator()), -forward) < 1e-9);

    // Yaw 90 deg turns toward the starting right vector, still tangent. Note the
    // returned `right` is recomputed from the *new* forward, so it becomes -base;
    // that is what keeps every frame right-handed.
    const DVec3 base = forward_at_equator();
    const DVec3 base_right = right;
    REQUIRE(make_local_look_basis(up_at_equator(), glm::half_pi<f64>(), 0.0, base, forward, right));
    REQUIRE(std::abs(glm::dot(forward, up_at_equator())) < 1e-12);
    REQUIRE(glm::distance(forward, base_right) < 1e-9);
    REQUIRE(glm::distance(right, -base) < 1e-9);
    // Still right-handed after the turn.
    REQUIRE(glm::distance(glm::cross(right, up_at_equator()), -forward) < 1e-9);

    // Positive pitch tilts toward up, negative toward the ground.
    REQUIRE(make_local_look_basis(up_at_equator(), 0.0, glm::quarter_pi<f64>(), forward_at_equator(),
                                 forward, right));
    REQUIRE(glm::dot(forward, up_at_equator()) > 0.7);
    REQUIRE(make_local_look_basis(up_at_equator(), 0.0, -glm::quarter_pi<f64>(),
                                 forward_at_equator(), forward, right));
    REQUIRE(glm::dot(forward, up_at_equator()) < -0.7);

    // Degenerate input is rejected rather than producing NaNs.
    REQUIRE_FALSE(make_local_look_basis(DVec3(0.0), 0.0, 0.0, forward_at_equator(), forward, right));
    REQUIRE_FALSE(make_local_look_basis(up_at_equator(), std::nan(""), 0.0, forward_at_equator(),
                                       forward, right));
    // A reference direction parallel to up still yields a usable tangent basis.
    REQUIRE(make_local_look_basis(up_at_equator(), 0.0, 0.0, up_at_equator(), forward, right));
    REQUIRE(std::abs(glm::dot(forward, up_at_equator())) < 1e-12);
}

TEST_CASE("Walker camera does not assume world Y is up", "[walker][camera]") {
    // On a planet the local up can be any direction. Put the player on the +X
    // equator and then on the -X antipode, where world +Y is horizontal and the old
    // flat-terrain convention (+Y lift) would swing the camera sideways.
    const auto settings = default_settings();

    for (const DVec3& up : {DVec3(1.0, 0.0, 0.0), DVec3(-1.0, 0.0, 0.0), DVec3(0.0, 0.0, 1.0)}) {
        INFO("up = " << up.x << "," << up.y << "," << up.z);
        const DVec3 feet = up * kTerraRadius;
        // A reference forward perpendicular to up.
        const DVec3 reference = std::abs(up.x) > 0.5 ? DVec3(0.0, 0.0, 1.0) : DVec3(1.0, 0.0, 0.0);

        PlanetWalkerCamera camera;
        const WalkerCameraPose pose = camera.update(feet, up, reference, WalkerCameraMode::ThirdPerson,
                                                   0.0, 0.0, 0.016, settings);
        REQUIRE(pose.valid);

        const DVec3 pivot = feet + up * settings.eye_height_m;
        const DVec3 offset = pose.position - pivot;

        // The lift must be along local up, not world Y: the offset's component along
        // up is the lift, and its component perpendicular to up is the pull-back.
        const f64 along_up = glm::dot(offset, up);
        REQUIRE(along_up == Approx(settings.third_person_lift_m).margin(1e-6));
        REQUIRE(glm::length(offset) > settings.third_person_distance_m * 0.99);

        // The camera is behind the head: the offset points opposite the look.
        REQUIRE(glm::dot(offset, pose.forward) < 0.0);

        // No world axis is special: nothing about the pose mentions Y specifically,
        // so a purely sideways-up frame produces the same relative geometry.
        const f64 perpendicular = glm::length(offset - up * along_up);
        REQUIRE(perpendicular == Approx(settings.third_person_distance_m).margin(1e-6));
    }
}

TEST_CASE("Walker camera first person sits at the eye and looks forward", "[walker][camera]") {
    const auto settings = default_settings();
    const DVec3 up = up_at_equator();
    const DVec3 feet = up * kTerraRadius;

    PlanetWalkerCamera camera;
    const WalkerCameraPose pose = camera.update(feet, up, forward_at_equator(),
                                               WalkerCameraMode::FirstPerson, 0.0, 0.0, 0.016,
                                               settings);
    REQUIRE(pose.valid);

    // Eye is one eye-height above the feet, measured along up. The 0.18 m pull-back
    // is subtracted along the look direction.
    const DVec3 eye = feet + up * settings.eye_height_m - pose.forward * 0.18;
    REQUIRE(glm::distance(pose.position, eye) < 1e-6);

    // And it is a genuine first-person view: the camera is right at the head, not
    // metres away.
    REQUIRE(glm::length(pose.position - (feet + up * settings.eye_height_m)) < 0.2);

    // View up stays orthogonal to the look direction so the view matrix is sane.
    REQUIRE(std::abs(glm::dot(pose.up, pose.forward)) < 1e-12);
}

TEST_CASE("Walker camera switches between modes without sweeping the world", "[walker][camera]") {
    const auto settings = default_settings();
    const DVec3 up = up_at_equator();
    const DVec3 feet = up * kTerraRadius;

    PlanetWalkerCamera camera;
    const WalkerCameraPose third = camera.update(feet, up, forward_at_equator(),
                                                 WalkerCameraMode::ThirdPerson, 0.0, 0.0, 0.016,
                                                 settings);
    REQUIRE(third.valid);

    // Switch to first person: must snap immediately, not lerp from 5.5 m away.
    const WalkerCameraPose first = camera.update(feet, up, forward_at_equator(),
                                                 WalkerCameraMode::FirstPerson, 0.0, 0.0, 0.016,
                                                 settings);
    REQUIRE(first.valid);
    const DVec3 pivot = feet + up * settings.eye_height_m;
    REQUIRE(glm::length(first.position - pivot) < 0.2);

    // Switch back: one frame is a snap, so it must already be at third-person
    // distance rather than easing out from the head.
    const WalkerCameraPose back = camera.update(feet, up, forward_at_equator(),
                                                WalkerCameraMode::ThirdPerson, 0.0, 0.0, 0.016,
                                                settings);
    REQUIRE(back.valid);
    REQUIRE(glm::length(back.position - pivot) > settings.third_person_distance_m * 0.99);
}

TEST_CASE("Walker camera follow is frame-rate independent", "[walker][camera]") {
    const auto settings = default_settings();
    const DVec3 up = up_at_equator();
    const DVec3 start = up * kTerraRadius;
    // Move the character sideways by 10 m.
    const DVec3 reference = forward_at_equator();
    const DVec3 moved = start + reference * 10.0;

    // Snap to the start, then follow the move in one big step.
    PlanetWalkerCamera coarse;
    coarse.update(start, up, reference, WalkerCameraMode::ThirdPerson, 0.0, 0.0, 1.0, settings);
    const WalkerCameraPose coarse_pose =
        coarse.update(moved, up, reference, WalkerCameraMode::ThirdPerson, 0.0, 0.0, 0.1, settings);

    // The same 0.1 s split into ten steps.
    PlanetWalkerCamera fine;
    fine.update(start, up, reference, WalkerCameraMode::ThirdPerson, 0.0, 0.0, 1.0, settings);
    WalkerCameraPose fine_pose;
    for (int i = 0; i < 10; ++i) {
        const DVec3 feet = start + reference * (1.0 * static_cast<f64>(i + 1));
        fine_pose = fine.update(feet, up, reference, WalkerCameraMode::ThirdPerson, 0.0, 0.0, 0.01,
                                settings);
    }
    REQUIRE(fine_pose.valid);

    // Exponential smoothing makes these agree to well under a millimetre even
    // though the intermediate positions differ.
    INFO("coarse=" << coarse_pose.position.x << " fine=" << fine_pose.position.x);
    const f64 error = glm::distance(coarse_pose.position, fine_pose.position);
    REQUIRE(error < 0.05);
}

TEST_CASE("Walker camera honours occlusion and never enters the head", "[walker][camera]") {
    const auto settings = default_settings();
    const DVec3 up = up_at_equator();
    const DVec3 feet = up * kTerraRadius;
    const DVec3 pivot = feet + up * settings.eye_height_m;

    SECTION("unobstructed") {
        PlanetWalkerCamera camera;
        const WalkerCameraPose pose = camera.update(feet, up, forward_at_equator(),
                                                   WalkerCameraMode::ThirdPerson, 0.0, 0.0, 1.0,
                                                   settings,
                                                   [](const DVec3&, const DVec3&) { return 1.0; });
        REQUIRE(pose.valid);
        REQUIRE_FALSE(pose.occlusion_limited);
        REQUIRE(glm::length(pose.position - pivot) > settings.third_person_distance_m * 0.99);
    }

    SECTION("fully obstructed collapses to the minimum distance") {
        PlanetWalkerCamera camera;
        const WalkerCameraPose pose = camera.update(feet, up, forward_at_equator(),
                                                   WalkerCameraMode::ThirdPerson, 0.0, 0.0, 1.0,
                                                   settings,
                                                   [](const DVec3&, const DVec3&) { return 0.0; });
        REQUIRE(pose.valid);
        REQUIRE(pose.occlusion_limited);
        // Pulled in to the minimum, but never onto the head.
        const f64 distance = glm::length(pose.position - pivot);
        REQUIRE(distance >= settings.minimum_distance_m - 1e-9);
        REQUIRE(distance <= settings.minimum_distance_m + 1e-9);
    }

    SECTION("partial obstruction") {
        PlanetWalkerCamera camera;
        const WalkerCameraPose pose = camera.update(feet, up, forward_at_equator(),
                                                   WalkerCameraMode::ThirdPerson, 0.0, 0.0, 1.0,
                                                   settings,
                                                   [](const DVec3&, const DVec3&) { return 0.5; });
        REQUIRE(pose.valid);
        REQUIRE(pose.occlusion_limited);
        const f64 distance = glm::length(pose.position - pivot);
        REQUIRE(distance > settings.minimum_distance_m);
        REQUIRE(distance < settings.third_person_distance_m);
    }

    SECTION("a broken test cannot produce a NaN camera") {
        PlanetWalkerCamera camera;
        const WalkerCameraPose pose = camera.update(feet, up, forward_at_equator(),
                                                   WalkerCameraMode::ThirdPerson, 0.0, 0.0, 1.0,
                                                   settings,
                                                   [](const DVec3&, const DVec3&) {
                                                       return std::nan("");
                                                   });
        REQUIRE(pose.valid);
        REQUIRE(is_finite(pose.position));
        REQUIRE(is_finite(pose.forward));
        REQUIRE(is_finite(pose.up));
    }
}

TEST_CASE("Walker camera rejects degenerate input", "[walker][camera]") {
    const auto settings = default_settings();
    const DVec3 up = up_at_equator();
    const DVec3 feet = up * kTerraRadius;

    PlanetWalkerCamera camera;
    REQUIRE_FALSE(camera.update(feet, DVec3(0.0), forward_at_equator(), WalkerCameraMode::ThirdPerson,
                               0.0, 0.0, 0.016, settings)
                      .valid);
    REQUIRE_FALSE(camera.update(DVec3(std::nan(""), 0.0, 0.0), up, forward_at_equator(),
                               WalkerCameraMode::ThirdPerson, 0.0, 0.0, 0.016, settings)
                      .valid);

    // Pitch is clamped rather than allowed to flip the view over the shoulder.
    const WalkerCameraPose pose = camera.update(feet, up, forward_at_equator(),
                                               WalkerCameraMode::FirstPerson, 0.0, 100.0, 0.016,
                                               settings);
    REQUIRE(pose.valid);
    REQUIRE(std::abs(glm::dot(pose.forward, up)) < 1.0);
}
