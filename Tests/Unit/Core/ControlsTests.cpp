// Movement basis, look direction and steering: the sign conventions that made
// A and D mirrored and the mouse look inverted.
//
// These are conventions, not preferences, and they are invisible in a screenshot.
// Each case names the observable behaviour it protects.

#include <Aether/Core/Controls.h>

#include <catch2/catch_test_macros.hpp>

// <cmath> is here for std::abs on floats. GCC happens to provide it through
// <algorithm> inside Math.h, MSVC does not: without this the file fails to
// compile on Windows with "std::abs is ambiguous" / "not a member of std".
#include <cmath>

using namespace aether;

namespace {

bool nearly_equal(f32 a, f32 b, f32 epsilon = 1e-5f) {
    return std::abs(a - b) <= epsilon;
}

bool nearly_equal(const Vec3& a, const Vec3& b, f32 epsilon = 1e-5f) {
    return nearly_equal(a.x, b.x, epsilon) && nearly_equal(a.y, b.y, epsilon) &&
           nearly_equal(a.z, b.z, epsilon);
}

} // namespace

TEST_CASE("the camera basis is right-handed with up = +Y", "[controls]") {
    // The convention every vector below is derived from. If this fails, the
    // renderer and the input agree with each other but not with the world.
    ViewAngles view;
    view.yaw = 0.0f;
    view.pitch = 0.0f;

    // Looking down +Z, with the ground plane as XZ: forward x up is the
    // right-hand side. That is -X here.
    CHECK(nearly_equal(view.forward(), Vec3(0.0f, 0.0f, 1.0f)));
    CHECK(nearly_equal(view.right(), Vec3(-1.0f, 0.0f, 0.0f)));

    // Cross product identity, checked directly rather than assumed.
    const Vec3 cross = glm::cross(view.forward(), Vec3(0.0f, 1.0f, 0.0f));
    CHECK(nearly_equal(view.right(), cross));
}

TEST_CASE("the basis rotates with yaw and stays orthonormal", "[controls]") {
    for (const f32 degrees : {0.0f, 30.0f, 90.0f, 135.0f, 270.0f}) {
        ViewAngles view;
        view.yaw = static_cast<f32>(degrees * kPi / 180.0);
        const ViewAngles::Basis basis = view.planar_basis();

        CHECK(nearly_equal(glm::length(basis.forward), 1.0f));
        CHECK(nearly_equal(glm::length(basis.right), 1.0f));
        CHECK(nearly_equal(glm::dot(basis.forward, basis.right), 0.0f));
        CHECK(nearly_equal(basis.forward.y, 0.0f));
        CHECK(nearly_equal(basis.right.y, 0.0f));
        // right must always be forward x up, at every angle.
        CHECK(nearly_equal(basis.right, glm::cross(basis.forward, Vec3(0.0f, 1.0f, 0.0f))));
    }
}

TEST_CASE("pressing D moves the player to their own right", "[controls]") {
    // This is the regression the mirrored A/D bug was: 'right' was computed as
    // +forward x -up, so D walked left. Verified against the camera, not against
    // a literal, by requiring the movement to land on the same side as the
    // camera's right vector.
    ViewAngles view;
    view.yaw = 0.7f; // an arbitrary heading, not axis-aligned

    MoveInput input;
    input.lateral = 1.0f; // the right-hand key
    input.forward = 0.0f;

    const Vec3 moved = input.to_world(view);
    CHECK(nearly_equal(moved, view.right()));
    CHECK(glm::dot(moved, view.right()) > 0.0f);

    input.lateral = -1.0f; // the left-hand key
    const Vec3 left = input.to_world(view);
    CHECK(glm::dot(left, view.right()) < 0.0f);
    CHECK(nearly_equal(left, -moved));
}

TEST_CASE("pressing W moves the player where they are looking", "[controls]") {
    ViewAngles view;
    view.yaw = -1.2f;

    MoveInput input;
    input.forward = 1.0f;
    CHECK(nearly_equal(input.to_world(view), view.forward()));

    input.forward = -1.0f;
    CHECK(nearly_equal(input.to_world(view), -view.forward()));
}

TEST_CASE("diagonal input is normalised, not faster", "[controls]") {
    ViewAngles view;
    view.yaw = 0.3f;

    MoveInput input;
    input.lateral = 1.0f;
    input.forward = 1.0f;
    CHECK(nearly_equal(glm::length(input.to_world(view)), 1.0f));

    input.lateral = -1.0f;
    input.forward = 1.0f;
    CHECK(nearly_equal(glm::length(input.to_world(view)), 1.0f));

    input.lateral = 0.0f;
    input.forward = 0.0f;
    CHECK(input.idle());
    CHECK(nearly_equal(input.to_world(view), Vec3(0.0f)));
}

TEST_CASE("opposite keys cancel instead of fighting", "[controls]") {
    ViewAngles view;
    MoveInput input;
    input.lateral = 1.0f;
    input.forward = 1.0f;
    const Vec3 first = input.to_world(view);

    // Releasing and pressing the opposite key must give exactly the mirror.
    input.lateral = -1.0f;
    input.forward = -1.0f;
    CHECK(nearly_equal(input.to_world(view), -first));
}

TEST_CASE("moving the mouse right turns the view right", "[controls]") {
    // The game added xrel to yaw. Because increasing yaw swings forward from +Z
    // towards +X, and +X is the player's left when facing +Z, that turned the
    // view left. The correction is a negative sign, expressed here as a
    // requirement on the observable result rather than on the constant.
    ViewAngles view;
    view.yaw = 0.0f;
    const Vec3 before = view.forward();

    const f32 sensitivity = 0.0025f;
    const f32 mouse_dx = 120.0f;
    // Turning right means the new forward lies on the old right-hand side.
    view.look(-mouse_dx * sensitivity, 0.0f);

    const f32 along_old_right = glm::dot(view.forward(), Vec3(-1.0f, 0.0f, 0.0f));
    CHECK(along_old_right > 0.0f);
    CHECK_FALSE(nearly_equal(view.forward(), before));
}

TEST_CASE("pitch is clamped so the camera never flips", "[controls]") {
    ViewAngles view;
    view.look(0.0f, 100.0f);
    CHECK(view.pitch <= 0.55f);
    view.look(0.0f, -100.0f);
    CHECK(view.pitch >= -1.15f);

    // A clamped pitch still produces a unit look direction.
    CHECK(nearly_equal(glm::length(view.look_direction()), 1.0f, 1e-4f));
}

TEST_CASE("yaw stays bounded over a long session", "[controls]") {
    ViewAngles view;
    for (int i = 0; i < 10000; ++i) view.look(0.01f, 0.0f);
    CHECK(std::abs(view.yaw) <= 2.0f * static_cast<f32>(kPi) + 1e-3f);
    // The direction is unchanged by the wrapping.
    CHECK(nearly_equal(glm::length(view.forward()), 1.0f));
}

TEST_CASE("steering is relative to the vehicle, not to the world", "[controls]") {
    // The old code fed camera-space velocity straight into the controller as
    // throttle = -z, which only worked while the vehicle faced world -Z. Drive
    // forwards in four different headings and require "forward" every time.
    for (const f32 degrees : {0.0f, 90.0f, 180.0f, 270.0f}) {
        ViewAngles view;
        view.yaw = static_cast<f32>(degrees * kPi / 180.0);
        const Vec3 heading = view.forward();
        const SteeringHint hint = steering_from_move(heading, heading, view.right());
        CHECK(hint.throttle > 0.99f);
        CHECK(std::abs(hint.steering) < 1e-4f);
    }
}

TEST_CASE("steering turns towards where the player is looking", "[controls]") {
    // The camera faces the vehicle from behind, so the vehicle's heading is
    // roughly the camera's forward and the player's right is the camera's right.
    ViewAngles view;
    view.yaw = 0.0f;
    const Vec3 heading = view.forward(); // +Z
    const Vec3 driver_right = view.right();

    // Ask to travel where the player sees as right: steering must be positive,
    // which Jolt reads as a right turn.
    const SteeringHint right = steering_from_move(driver_right, heading, driver_right);
    CHECK(right.steering > 0.0f);
    CHECK(std::abs(right.throttle) < 1e-5f);

    const SteeringHint left = steering_from_move(-driver_right, heading, driver_right);
    CHECK(left.steering < 0.0f);

    // A 45 degree request splits throttle and steering roughly evenly.
    const f32 s = std::sqrt(0.5f);
    const SteeringHint diag = steering_from_move(heading * s + driver_right * s,
                                                 heading, driver_right);
    CHECK(nearly_equal(diag.throttle, s, 1e-4f));
    CHECK(nearly_equal(diag.steering, s, 1e-4f));
}

TEST_CASE("steering stays consistent as the driver turns the camera", "[controls]") {
    // Turning the camera must not flip the meaning of left and right. Sweep a
    // full circle and require "towards the player's right" to always steer right.
    for (int i = 0; i < 12; ++i) {
        ViewAngles view;
        view.yaw = static_cast<f32>(i * kPi / 6.0);
        const Vec3 heading = view.forward();
        const SteeringHint hint = steering_from_move(view.right(), heading, view.right());
        CHECK(hint.steering > 0.0f);
    }
}

TEST_CASE("reversing still steers the way the driver expects", "[controls]") {
    ViewAngles view;
    const Vec3 heading = view.forward();
    const Vec3 driver_right = view.right();

    // Reversing while asking to go towards the player's right and backwards.
    const SteeringHint hint = steering_from_move(-heading - driver_right, heading, driver_right);
    CHECK(hint.throttle < 0.0f);
    // The wheel sign mirrors in reverse, so the nose still swings to the player's
    // right. Without this the vehicle turns the wrong way when backing up.
    CHECK(hint.steering > 0.0f);
}

TEST_CASE("no input brakes instead of creeping", "[controls]") {
    ViewAngles view;
    const SteeringHint hint = steering_from_move(Vec3(0.0f), view.forward(), view.right());
    CHECK(hint.brake > 0.0f);
    CHECK(std::abs(hint.throttle) < 1e-6f);
    CHECK(std::abs(hint.steering) < 1e-6f);
    CHECK(hint.idle());
}

TEST_CASE("steering ignores vertical motion and degenerate headings", "[controls]") {
    ViewAngles view;
    // Falling or climbing must not produce throttle.
    const SteeringHint vertical = steering_from_move(Vec3(0.0f, -9.0f, 0.0f),
                                                     view.forward(), view.right());
    CHECK(vertical.idle());

    // A zero-length heading cannot produce a basis; it must not divide by zero.
    const SteeringHint degenerate = steering_from_move(Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f),
                                                       view.right());
    CHECK(degenerate.idle());

    // A zero-length driver frame still steers, using the vehicle's own side.
    const SteeringHint no_frame = steering_from_move(Vec3(1.0f, 0.0f, 0.0f), view.forward(),
                                                     Vec3(0.0f));
    CHECK(std::abs(no_frame.steering) > 0.5f);
}

TEST_CASE("slope ahead reports uphill as positive", "[controls]") {
    CHECK(nearly_equal(slope_ahead(10.0f, 10.0f, 2.0f), 0.0f));
    CHECK(slope_ahead(10.0f, 12.0f, 2.0f) > 0.0f);   // uphill
    CHECK(slope_ahead(10.0f, 8.0f, 2.0f) < 0.0f);    // downhill
    CHECK(nearly_equal(slope_ahead(10.0f, 11.0f, 1.0f), static_cast<f32>(kPi) / 4.0f, 1e-5f));
    CHECK(nearly_equal(slope_ahead(10.0f, 99.0f, 0.0f), 0.0f)); // no distance
}

TEST_CASE("looking right and pressing forward drives towards the camera, not the nose",
          "[controls][m2]") {
    // The bug this pins: WASD was interpreted against the chassis' own heading, so
    // D meant "turn the machine right" wherever the player was looking. With a
    // mouse the player expects the camera to be the aim.
    ViewAngles view;
    view.yaw = 0.0f;                                  // facing +Z
    MoveInput forward_input;
    forward_input.forward = 1.0f;
    const Vec3 desired = forward_input.to_world(view); // = +Z

    // Machine pointing along +X (90 degrees off the requested direction).
    const Vec3 heading(1.0f, 0.0f, 0.0f);
    const Vec3 driver_right = view.right();
    const SteeringHint hint = drive_towards(desired, heading, driver_right);

    // With `right = forward x up`, a machine facing +X has its own right along
    // +Z, so the request (+Z) is to the machine's right and it must steer right
    // while driving. Getting this side wrong is what the tests are for.
    CHECK(hint.steering > 0.2f);
    CHECK(hint.throttle > 0.5f);
}

TEST_CASE("a machine already facing the request drives straight", "[controls][m2]") {
    ViewAngles view;
    MoveInput forward_input;
    forward_input.forward = 1.0f;
    const Vec3 desired = forward_input.to_world(view);
    const SteeringHint hint = drive_towards(desired, desired, view.right());
    CHECK(std::abs(hint.steering) < 1e-3f);
    CHECK(hint.throttle > 0.9f);
    CHECK(hint.brake == 0.0f);
}

TEST_CASE("the turn is symmetric: asking right and asking left mirror", "[controls][m2]") {
    ViewAngles view;
    MoveInput right_input;
    right_input.lateral = 1.0f;
    MoveInput left_input;
    left_input.lateral = -1.0f;
    const Vec3 nose(0.0f, 0.0f, 1.0f);
    const SteeringHint right = drive_towards(right_input.to_world(view), nose, view.right());
    const SteeringHint left = drive_towards(left_input.to_world(view), nose, view.right());
    CHECK(right.steering > 0.2f);
    CHECK(left.steering < -0.2f);
    CHECK(std::abs(right.steering + left.steering) < 1e-4f);
}

TEST_CASE("asking straight backwards selects reverse and mirrors the wheel",
          "[controls][m2]") {
    ViewAngles view;
    MoveInput back;
    back.forward = -1.0f;
    const Vec3 nose(0.0f, 0.0f, 1.0f);
    MoveInput back_right;
    back_right.forward = -1.0f;
    back_right.lateral = 0.5f;
    const SteeringHint hint = drive_towards(back_right.to_world(view), nose, view.right());
    CHECK(hint.throttle < 0.0f);
    // Reversing to the player's right swings the nose to the player's left.
    CHECK(hint.steering < 0.0f);
    const SteeringHint straight_back = drive_towards(back.to_world(view), nose, view.right());
    CHECK(straight_back.throttle < 0.0f);
}

TEST_CASE("no input brakes instead of idling forward", "[controls][m2]") {
    ViewAngles view;
    MoveInput idle;
    const SteeringHint hint = drive_towards(idle.to_world(view), Vec3(0.0f, 0.0f, 1.0f),
                                            view.right());
    CHECK(hint.throttle == 0.0f);
    CHECK(hint.brake > 0.0f);
    CHECK(hint.idle());
}
