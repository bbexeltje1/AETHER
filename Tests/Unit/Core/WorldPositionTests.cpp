#include <Aether/Core/WorldPosition.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>

using Catch::Approx;
using namespace aether;

TEST_CASE("World positions normalize into unique sectors", "[core][world]") {
    WorldPosition position;
    position.sector = I64Vec3(4, -2, 0);
    position.offset_m = DVec3(600'125.0, -700'250.0, -500'000.0);
    REQUIRE(position.normalize());
    REQUIRE(position.sector == I64Vec3(5, -3, 0));
    REQUIRE(position.offset_m.x == Approx(-399'875.0));
    REQUIRE(position.offset_m.y == Approx(299'750.0));
    REQUIRE(position.offset_m.z == Approx(-500'000.0));
    REQUIRE(position.is_canonical());
}

TEST_CASE("Large world positions retain nearby metre-scale precision", "[core][world]") {
    WorldPosition a;
    WorldPosition b;
    REQUIRE(WorldPosition::from_meters(DVec3(100'000'000.0, -43'000'000.0, 8'000'000.0), a));
    REQUIRE(WorldPosition::from_meters(DVec3(100'000'001.25, -42'999'999.5, 8'000'003.0), b));

    DVec3 relative;
    REQUIRE(b.relative_to(a, relative));
    REQUIRE(relative.x == Approx(1.25).margin(1e-9));
    REQUIRE(relative.y == Approx(0.5).margin(1e-9));
    REQUIRE(relative.z == Approx(3.0).margin(1e-9));
}

TEST_CASE("World position conversion rejects nonfinite and overflowing values", "[core][world]") {
    WorldPosition output;
    REQUIRE_FALSE(WorldPosition::from_meters(
        DVec3(std::numeric_limits<f64>::infinity(), 0.0, 0.0), output));
    REQUIRE_FALSE(WorldPosition::from_meters(
        DVec3(std::numeric_limits<f64>::max(), 0.0, 0.0), output));

    WorldPosition invalid;
    invalid.offset_m.x = std::numeric_limits<f64>::quiet_NaN();
    REQUIRE_FALSE(invalid.normalize());

    WorldPosition overflow;
    overflow.sector.x = std::numeric_limits<i64>::max();
    overflow.offset_m.x = 600'000.0;
    const WorldPosition unchanged = overflow;
    REQUIRE_FALSE(overflow.normalize());
    REQUIRE(overflow.sector == unchanged.sector);
    REQUIRE(overflow.offset_m == unchanged.offset_m);
}

TEST_CASE("Floating origin rebases without changing absolute world positions", "[core][world]") {
    FloatingOrigin origin(1'000.0);
    WorldPosition camera;
    REQUIRE(WorldPosition::from_meters(DVec3(0.0), camera));
    REQUIRE_FALSE(origin.update(camera));

    WorldPosition marker;
    REQUIRE(WorldPosition::from_meters(DVec3(100'003.25, 2.0, -9.0), marker));
    Vec3 before(0.0f);
    REQUIRE(origin.to_local(marker, before));
    REQUIRE(before.x == Approx(100'003.25f));
    REQUIRE(origin.update(marker));

    Vec3 after(0.0f);
    REQUIRE(origin.to_local(marker, after));
    REQUIRE(after == Vec3(0.0f));
    REQUIRE(origin.position().sector == marker.sector);
    REQUIRE(origin.position().offset_m == marker.offset_m);
}

TEST_CASE("Floating origin refuses noncanonical cameras and invalid thresholds", "[core][world]") {
    FloatingOrigin bad_threshold(0.0);
    WorldPosition camera;
    REQUIRE_FALSE(bad_threshold.update(camera));

    FloatingOrigin origin;
    camera.offset_m.x = WorldPosition::kHalfSectorM;
    REQUIRE_FALSE(origin.update(camera));
}
