#include <Aether/Core/CelestialMath.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using Catch::Approx;
using namespace aether;

TEST_CASE("Double transforms compose and invert at astronomical distances",
          "[core][celestial][math]") {
    constexpr f64 au = 1.495978707e11;
    DTransform parent(DVec3(au, 0.0, 0.0),
                      quat_from_axis_angle(DVec3(0.0, 1.0, 0.0), kPi * 0.5));
    DTransform child(DVec3(2.0, 0.0, 0.0));

    const DTransform world = parent * child;
    REQUIRE(world.position.x == Approx(au).margin(1e-6));
    REQUIRE(world.position.z == Approx(-2.0).margin(1e-9));

    const DVec3 point(4.0, 5.0, 6.0);
    const DVec3 back = world.inverse().transform_point(world.transform_point(point));
    REQUIRE(glm::distance(back, point) < 1e-9);
}

TEST_CASE("Camera-relative conversion subtracts before narrowing to float",
          "[core][celestial][precision]") {
    constexpr f64 au = 1.495978707e11;
    const DVec3 camera(au, 0.0, 0.0);
    const DVec3 nearby = camera + DVec3(1.25, -0.5, 3.0);

    const Vec3 relative = relative_to_float(nearby, camera);
    REQUIRE(relative.x == Approx(1.25f).margin(1e-6f));
    REQUIRE(relative.y == Approx(-0.5f).margin(1e-6f));
    REQUIRE(relative.z == Approx(3.0f).margin(1e-6f));
}

TEST_CASE("Orientation from up maps the local basis onto the surface frame",
          "[core][celestial][math]") {
    const DVec3 up = glm::normalize(DVec3(1.0, 1.0, 0.0));
    const DQuat orientation = orientation_from_up(up, DVec3(0.0, 0.0, 1.0));

    const DVec3 mapped_up = orientation * DVec3(0.0, 1.0, 0.0);
    REQUIRE(glm::distance(mapped_up, up) < 1e-12);

    const DVec3 mapped_north = orientation * DVec3(0.0, 0.0, 1.0);
    REQUIRE(std::abs(glm::dot(mapped_north, up)) < 1e-12);
    REQUIRE(mapped_north.z > 0.0);
}

TEST_CASE("Orientation from up survives a pole hint that is parallel to up",
          "[core][celestial][math]") {
    const DQuat orientation = orientation_from_up(DVec3(0.0, 1.0, 0.0),
                                                   DVec3(0.0, 1.0, 0.0));
    const DVec3 mapped_up = orientation * DVec3(0.0, 1.0, 0.0);
    REQUIRE(glm::distance(mapped_up, DVec3(0.0, 1.0, 0.0)) < 1e-12);
    REQUIRE(aether::is_finite(orientation));
}
