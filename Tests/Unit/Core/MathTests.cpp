// AETHER Engine -- math, transform, bounds and camera tests.
#include <Aether/Core/Math.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using namespace aether;

TEST_CASE("Transform composes parent and child transforms", "[core][math]") {
    Transform parent;
    parent.position = Vec3(10.0f, 0.0f, 0.0f);
    parent.rotation = glm::angleAxis(kPiF * 0.5f, Vec3(0.0f, 1.0f, 0.0f));

    Transform child;
    child.position = Vec3(2.0f, 0.0f, 0.0f);

    const Transform world = parent * child;
    // Rotating +X by 90 degrees about Y maps it to -Z.
    REQUIRE(world.position.x == Approx(10.0f).margin(1e-5));
    REQUIRE(world.position.z == Approx(-2.0f).margin(1e-5));
}

TEST_CASE("Transform inverse round-trips a point", "[core][math]") {
    Transform t;
    t.position = Vec3(1.5f, -2.0f, 3.25f);
    t.rotation = glm::angleAxis(radians(37.0f), glm::normalize(Vec3(0.3f, 1.0f, 0.2f)));
    t.scale = Vec3(0.5f);

    const Vec3 point(4.0f, 5.0f, 6.0f);
    const Vec3 world = t.transform_point(point);
    const Vec3 back = t.inverse().transform_point(world);
    REQUIRE(glm::distance(back, point) < 1e-4f);
}

TEST_CASE("Transform basis vectors follow the rotation", "[core][math]") {
    Transform t;
    t.rotation = glm::angleAxis(kPiF * 0.5f, Vec3(0.0f, 1.0f, 0.0f));
    REQUIRE(glm::distance(t.forward(), Vec3(-1.0f, 0.0f, 0.0f)) < 1e-5f);
    REQUIRE(glm::distance(t.up(), Vec3(0.0f, 1.0f, 0.0f)) < 1e-5f);
}

TEST_CASE("Aabb grows, validates and reports extents", "[core][math]") {
    Aabb box;
    REQUIRE_FALSE(box.is_valid());
    box.grow(Vec3(1.0f, 2.0f, 3.0f));
    box.grow(Vec3(-1.0f, 0.0f, 1.0f));
    REQUIRE(box.is_valid());
    REQUIRE(box.min == Vec3(-1.0f, 0.0f, 1.0f));
    REQUIRE(box.max == Vec3(1.0f, 2.0f, 3.0f));
    REQUIRE(box.center() == Vec3(0.0f, 1.0f, 2.0f));
    REQUIRE(box.size() == Vec3(2.0f, 2.0f, 2.0f));
    REQUIRE(box.contains(Vec3(0.0f, 1.0f, 2.0f)));
    REQUIRE_FALSE(box.contains(Vec3(5.0f, 1.0f, 2.0f)));
}

TEST_CASE("Aabb overlap and expansion behave predictably", "[core][math]") {
    const Aabb a(Vec3(0.0f), Vec3(2.0f));
    const Aabb b(Vec3(1.0f), Vec3(3.0f));
    const Aabb c(Vec3(5.0f), Vec3(6.0f));
    REQUIRE(a.overlaps(b));
    REQUIRE_FALSE(a.overlaps(c));
    REQUIRE(a.expanded(3.0f).overlaps(c));
}

TEST_CASE("Transformed AABB encloses all rotated corners", "[core][math]") {
    Aabb unit(Vec3(-0.5f), Vec3(0.5f));  // a 1x1x1 box
    Transform rotation;
    rotation.rotation = glm::angleAxis(radians(45.0f), Vec3(0.0f, 1.0f, 0.0f));
    const Aabb rotated = unit.transformed(rotation);
    REQUIRE(rotated.is_valid());
    // A 1 m cube rotated 45 degrees about Y spans sqrt(2) on X and Z.
    REQUIRE(rotated.size().x == Approx(std::sqrt(2.0f)).margin(1e-4));
    REQUIRE(rotated.size().z == Approx(std::sqrt(2.0f)).margin(1e-4));
    REQUIRE(rotated.size().y == Approx(1.0f).margin(1e-4));
}

TEST_CASE("Ray evaluates positions along its direction", "[core][math]") {
    Ray ray;
    ray.origin = Vec3(1.0f, 0.0f, 0.0f);
    ray.direction = Vec3(0.0f, 0.0f, -1.0f);
    REQUIRE(ray.at(5.0f) == Vec3(1.0f, 0.0f, -5.0f));
}

TEST_CASE("Camera matrices invert consistently", "[core][math]") {
    CameraParams params;
    params.position = Vec3(0.0f, 2.0f, 5.0f);
    params.target = Vec3(0.0f, 1.0f, 0.0f);
    const CameraMatrices matrices = build_camera_matrices(params);

    const Mat4 identity = matrices.view * matrices.inverse_view;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            REQUIRE(identity[column][row] ==
                    Approx(column == row ? 1.0f : 0.0f).margin(1e-4));
        }
    }
    REQUIRE(matrices.projection[2][3] == Approx(-1.0f).margin(1e-5));
}

TEST_CASE("Frustum culling accepts inside boxes and rejects distant ones", "[core][math]") {
    CameraParams params;
    params.position = Vec3(0.0f, 0.0f, 10.0f);
    params.target = Vec3(0.0f);
    params.far_plane = 100.0f;
    const CameraMatrices matrices = build_camera_matrices(params);

    Frustum frustum;
    frustum.extract(matrices.view_projection);

    const Aabb in_front(Vec3(-1.0f, -1.0f, -1.0f), Vec3(1.0f, 1.0f, 1.0f));
    REQUIRE(frustum.intersects(in_front));

    const Aabb behind(Vec3(-1.0f, -1.0f, 20.0f), Vec3(1.0f, 1.0f, 22.0f));
    REQUIRE_FALSE(frustum.intersects(behind));

    const Aabb far_away(Vec3(500.0f, 0.0f, 0.0f), Vec3(501.0f, 1.0f, 1.0f));
    REQUIRE_FALSE(frustum.intersects(far_away));
}

TEST_CASE("Angle conversions round-trip", "[core][math]") {
    REQUIRE(degrees(radians(45.0f)) == Approx(45.0f));
    REQUIRE(radians(180.0f) == Approx(kPiF));
    REQUIRE(clamp01(-2.0f) == 0.0f);
    REQUIRE(clamp01(0.25f) == 0.25f);
    REQUIRE(clamp01(9.0f) == 1.0f);
}

TEST_CASE("Finiteness checks catch NaN and infinity", "[core][math]") {
    REQUIRE(is_finite(Vec3(1.0f, 2.0f, 3.0f)));
    REQUIRE_FALSE(is_finite(Vec3(std::nanf(""), 0.0f, 0.0f)));
    REQUIRE_FALSE(is_finite(Vec3(std::numeric_limits<f32>::infinity(), 0.0f, 0.0f)));

    Transform t;
    t.position = Vec3(std::nanf(""), 0.0f, 0.0f);
    REQUIRE_FALSE(t.is_finite_transform());
}

TEST_CASE("Moon gravity constant matches the design target", "[core][math]") {
    REQUIRE(kMoonGravity == Approx(-1.62f));
    REQUIRE(kEarthGravity == Approx(-9.81f));
}
