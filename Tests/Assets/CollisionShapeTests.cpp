// AETHER Engine -- collision description tests.
#include <Aether/Assets/MeshBuilder.h>
#include <Aether/Assets/ProceduralGeometry/Architecture.h>
#include <Aether/Assets/ProceduralGeometry/Environment.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using namespace aether;

TEST_CASE("Box collision descriptions validate positive extents", "[assets][collision]") {
    const auto good = CollisionShapeDescription::make_box(Vec3(0.5f));
    std::string why;
    REQUIRE(good.validate(&why));

    const auto bad = CollisionShapeDescription::make_box(Vec3(0.0f, 1.0f, 1.0f));
    REQUIRE_FALSE(bad.validate(&why));
    REQUIRE(why.find("positive") != std::string::npos);

    const auto negative = CollisionShapeDescription::make_box(Vec3(-1.0f));
    REQUIRE_FALSE(negative.validate(nullptr));
}

TEST_CASE("Sphere and capsule descriptions reject invalid sizes", "[assets][collision]") {
    REQUIRE(CollisionShapeDescription::make_sphere(1.0f).validate());
    REQUIRE_FALSE(CollisionShapeDescription::make_sphere(0.0f).validate());
    REQUIRE(CollisionShapeDescription::make_capsule(0.3f, 0.8f).validate());
    REQUIRE_FALSE(CollisionShapeDescription::make_capsule(0.3f, 0.0f).validate());
    REQUIRE(CollisionShapeDescription::make_cylinder(0.4f, 1.0f).validate());
    REQUIRE_FALSE(CollisionShapeDescription::make_cylinder(-0.4f, 1.0f).validate());
}

TEST_CASE("Convex hull requires at least four points", "[assets][collision]") {
    std::string why;
    const auto too_few = CollisionShapeDescription::make_hull(
        {Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)});
    REQUIRE_FALSE(too_few.validate(&why));
    REQUIRE(why.find("4 points") != std::string::npos);

    const auto tetra = CollisionShapeDescription::make_hull(
        {Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f)});
    REQUIRE(tetra.validate());
}

TEST_CASE("Convex hull rejects non-finite points", "[assets][collision]") {
    const auto hull = CollisionShapeDescription::make_hull(
        {Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
         Vec3(std::nanf(""), 0.0f, 1.0f)});
    REQUIRE_FALSE(hull.validate(nullptr));
}

TEST_CASE("Compound shapes require valid non-nested children", "[assets][collision]") {
    const auto compound = CollisionShapeDescription::make_compound(
        {CollisionShapeDescription::make_box(Vec3(0.5f)),
         CollisionShapeDescription::make_sphere(0.4f, Vec3(1.0f, 0.0f, 0.0f))});
    REQUIRE(compound.validate());

    const auto empty = CollisionShapeDescription::make_compound({});
    REQUIRE_FALSE(empty.validate(nullptr));

    const auto nested = CollisionShapeDescription::make_compound(
        {CollisionShapeDescription::make_compound(
            {CollisionShapeDescription::make_box(Vec3(0.5f))})});
    REQUIRE_FALSE(nested.validate(nullptr));
}

TEST_CASE("Undefined collision descriptions fail validation", "[assets][collision]") {
    const CollisionShapeDescription empty;
    REQUIRE_FALSE(empty.is_defined());
    REQUIRE_FALSE(empty.validate(nullptr));
    REQUIRE(std::string(empty.type_name()) == "none");
}

TEST_CASE("Collision shape names are stable for serialization", "[assets][collision]") {
    REQUIRE(std::string(CollisionShapeDescription::make_box(Vec3(1.0f)).type_name()) == "box");
    REQUIRE(std::string(CollisionShapeDescription::make_sphere(1.0f).type_name()) == "sphere");
    REQUIRE(std::string(CollisionShapeDescription::make_capsule(1.0f, 1.0f).type_name()) ==
            "capsule");
    REQUIRE(std::string(CollisionShapeDescription::make_hull(
                            {Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
                             Vec3(0.0f, 0.0f, 1.0f)})
                            .type_name()) == "convex_hull");
}

TEST_CASE("Per-asset collision proxies are simpler than their render meshes", "[assets][collision]") {
    // The core performance rule: never feed a detailed render mesh to physics.
    const auto crate = proc::generate_crate();
    REQUIRE(crate.collision.type == CollisionShapeType::Box);
    REQUIRE(crate.mesh.triangle_count() > 12);

    const auto rock = proc::generate_rock();
    REQUIRE(rock.collision.type == CollisionShapeType::ConvexHull);
    REQUIRE(rock.collision.hull_points.size() < rock.mesh.vertex_count());
}

TEST_CASE("box_collision_from_bounds wraps generated geometry", "[assets][collision]") {
    const auto crate = proc::generate_crate();
    const auto box = proc::box_collision_from_bounds(crate.mesh.bounds);
    REQUIRE(box.type == CollisionShapeType::Box);
    REQUIRE(box.validate());
    // Half extents must match the mesh bounds.
    REQUIRE(box.half_extents.x ==
            Catch::Approx(crate.mesh.bounds.bounds.extents().x).margin(1e-4));
}
