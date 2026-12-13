#include <Aether/World/LocalFrame.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>

using Catch::Approx;
using namespace aether;

namespace {

LocalFrame make_frame(const DVec3& origin, f64 threshold = 4'000.0) {
    LocalFrame frame;
    REQUIRE(WorldPosition::from_meters(origin, frame.origin));
    frame.rebase_threshold_m = threshold;
    frame.orientation = quat_from_axis_angle(DVec3(0.0, 1.0, 0.0), kPi * 0.25);
    return frame;
}

}  // namespace

TEST_CASE("Local frame round-trips points and directions at 1 AU",
          "[core][frame][precision]") {
    constexpr f64 au = 1.495978707e11;
    const LocalFrame frame = make_frame(DVec3(au, -au * 0.5, 3.0));

    const DVec3 local(12.5, -3.25, 8.0);
    const DVec3 world = frame.local_to_world(local);
    const DVec3 back = frame.world_to_local(world);
    // Sector normalization costs a few micrometres at 1 AU; that is still
    // five orders of magnitude below a float's 16 km resolution there.
    REQUIRE(glm::distance(back, local) < 1e-4);

    const DVec3 world_direction = frame.local_direction_to_world(local);
    const DVec3 local_direction = frame.world_direction_to_local(world_direction);
    REQUIRE(glm::distance(local_direction, local) < 1e-9);
}

TEST_CASE("Local frame rebases past its threshold and preserves world points",
          "[core][frame][rebase]") {
    LocalFrame frame = make_frame(DVec3(0.0), 1'000.0);
    const DVec3 world_point(100.0, 20.0, -40.0);
    const DVec3 before = frame.world_to_local(world_point);

    REQUIRE_FALSE(frame.update(DVec3(500.0, 0.0, 0.0)));
    REQUIRE(frame.world_to_local(world_point) == before);

    REQUIRE(frame.update(DVec3(5'000.0, 0.0, 0.0)));
    REQUIRE(frame.origin.to_meters().x == Approx(5'000.0).margin(1e-9));

    const DVec3 after = frame.world_to_local(world_point);
    // The world point did not move; only the origin did. Its local coordinate
    // must therefore differ by exactly the origin shift, rotated into local.
    const DVec3 shift = frame.world_direction_to_local(DVec3(-5'000.0, 0.0, 0.0));
    REQUIRE(glm::distance(after, before + shift) < 1e-6);

    // And it still maps back to the same absolute world position.
    REQUIRE(glm::distance(frame.local_to_world(after), world_point) < 1e-6);
}

TEST_CASE("Local frame rejects invalid origins and thresholds",
          "[core][frame][validation]") {
    LocalFrame frame;
    REQUIRE(WorldPosition::from_meters(DVec3(0.0), frame.origin));
    frame.rebase_threshold_m = 0.0;
    REQUIRE_FALSE(frame.valid());
    REQUIRE_FALSE(frame.update(DVec3(1.0, 0.0, 0.0)));

    LocalFrame valid = make_frame(DVec3(0.0));
    REQUIRE_FALSE(valid.rebase_to(DVec3(std::numeric_limits<f64>::infinity(), 0.0, 0.0)));
    REQUIRE_FALSE(valid.update(DVec3(std::numeric_limits<f64>::quiet_NaN(), 0.0, 0.0)));
    REQUIRE(valid.origin.to_meters() == DVec3(0.0));
}

TEST_CASE("Local frame orientation puts local up along the surface normal",
          "[core][frame][orientation]") {
    LocalFrame frame;
    REQUIRE(WorldPosition::from_meters(DVec3(0.0), frame.origin));
    const DVec3 up = glm::normalize(DVec3(0.3, 0.9, -0.2));
    REQUIRE(frame.set_orientation_from_up(up, DVec3(0.0, 0.0, 1.0)));
    REQUIRE(glm::distance(frame.local_direction_to_world(DVec3(0.0, 1.0, 0.0)), up) <
            1e-12);
    // Local gravity points along -Y, i.e. into the body.
    const DVec3 gravity = frame.local_gravity(1.62);
    REQUIRE(gravity.y == Approx(-1.62));
    REQUIRE(glm::dot(frame.local_direction_to_world(gravity), up) < 0.0);
}
