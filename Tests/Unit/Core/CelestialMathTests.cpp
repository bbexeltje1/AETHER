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

    // Round trip. The tolerance is the *coordinate* resolution, not a made-up
    // epsilon: at 1 au one ULP is 2^-52 * 2^37 = 3.05e-5 m, and a one-ULP difference
    // in the quaternion moves the result by about 4e-5 m. GCC and MSVC legitimately
    // differ by that much because `std::sin(kPi * 0.5)` is not required to round
    // identically, so a 1e-9 threshold here asserts bit-identical libm results
    // between compilers, which is neither required nor achievable. It failed on MSVC
    // with an error of 4.3e-5 m; the composed transform was correct.
    const DVec3 point(4.0, 5.0, 6.0);
    const DVec3 back = world.inverse().transform_point(world.transform_point(point));
    const f64 coordinate_ulp = std::ldexp(1.0, std::ilogb(au) - 52);
    INFO("round-trip error " << glm::distance(back, point) << " m, one ULP at 1 au is "
                             << coordinate_ulp << " m");
    REQUIRE(glm::distance(back, point) < 16.0 * coordinate_ulp);

    // The property that actually matters, and which is not weakened by the
    // tolerance above: a rigid transform is an isometry. Distances between
    // transformed points must match distances between the originals. This is what
    // catches a real bug in the composition or the inverse - a wrong rotation
    // convention, a transposed basis, a sign error - because any of those distort
    // the geometry rather than merely smearing it by a few ULP.
    const DVec3 a(4.0, 5.0, 6.0);
    const DVec3 b(17.0, -3.0, 2.5);
    const f64 original_span = glm::distance(a, b);
    const f64 transformed_span =
        glm::distance(world.transform_point(a), world.transform_point(b));
    REQUIRE(std::abs(transformed_span - original_span) < 16.0 * coordinate_ulp);

    // And the rotation alone round-trips to full double precision, because it is
    // applied to a small vector where no cancellation with the translation occurs.
    const DVec3 direction(0.36, 0.48, 0.8);
    const DVec3 direction_back =
        glm::conjugate(world.rotation) * (world.rotation * direction);
    REQUIRE(glm::distance(direction_back, direction) < 1e-14);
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
