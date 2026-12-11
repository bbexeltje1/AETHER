// AETHER Engine -- MeshBuilder tests.
#include <Aether/Assets/MeshBuilder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>

using Catch::Approx;
using namespace aether;

TEST_CASE("Vertex colour packing round-trips", "[assets][mesh]") {
    const Vec4 colour(0.2f, 0.4f, 0.6f, 1.0f);
    const Vec4 unpacked = Vertex::unpack_color(Vertex::pack_color(colour));
    REQUIRE(unpacked.x == Approx(0.2f).margin(1.0f / 255.0f));
    REQUIRE(unpacked.y == Approx(0.4f).margin(1.0f / 255.0f));
    REQUIRE(unpacked.z == Approx(0.6f).margin(1.0f / 255.0f));
    REQUIRE(unpacked.w == Approx(1.0f));
}

TEST_CASE("Vertex colour packing clamps out-of-range input", "[assets][mesh]") {
    const Vec4 unpacked = Vertex::unpack_color(Vertex::pack_color(Vec4(-3.0f, 4.0f, 0.0f, 1.0f)));
    REQUIRE(unpacked.x == Approx(0.0f));
    REQUIRE(unpacked.y == Approx(1.0f));
}

TEST_CASE("A single triangle produces valid geometry", "[assets][mesh]") {
    MeshBuilder builder;
    builder.add_triangle(Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
    const MeshData mesh = builder.build();

    REQUIRE(mesh.vertex_count() == 3);
    REQUIRE(mesh.triangle_count() == 1);
    REQUIRE(mesh.submeshes.size() == 1);
    REQUIRE(mesh.bounds.is_valid());
    REQUIRE(mesh.has_finite_data());
}

TEST_CASE("Triangle normals follow counter-clockwise winding", "[assets][mesh]") {
    MeshBuilder builder;
    // CCW in the XY plane viewed from +Z.
    builder.add_triangle(Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
    const MeshData mesh = builder.build();
    REQUIRE(mesh.vertices[0].normal.z == Approx(1.0f).margin(1e-5));
}

TEST_CASE("Box generation yields 12 triangles and 24 unique vertices", "[assets][mesh]") {
    MeshBuilder builder;
    builder.add_box(Vec3(1.0f, 1.0f, 1.0f));
    const MeshData mesh = builder.build();

    REQUIRE(mesh.triangle_count() == 12);
    // Six faces x four corners: no vertex sharing between faces because normals differ.
    REQUIRE(mesh.vertex_count() == 24);
    const Vec3 size = mesh.bounds.bounds.size();
    REQUIRE(size.x == Approx(2.0f).margin(1e-5));
    REQUIRE(size.y == Approx(2.0f).margin(1e-5));
    REQUIRE(size.z == Approx(2.0f).margin(1e-5));
}

TEST_CASE("Box face normals point away from the centre", "[assets][mesh]") {
    MeshBuilder builder;
    builder.add_box(Vec3(0.5f, 1.5f, 2.5f));
    const MeshData mesh = builder.build();
    for (const Vertex& vertex : mesh.vertices) {
        // For a non-cubic box the normal is axis aligned, so the exact centre
        // direction differs; the face normal must still point away from it.
        REQUIRE(glm::dot(glm::normalize(vertex.position), vertex.normal) > 0.0f);
        // ... and be one of the six axis directions.
        REQUIRE(glm::length(glm::abs(vertex.normal)) == Approx(1.0f).margin(1e-4));
        const Vec3 absolute = glm::abs(vertex.normal);
        REQUIRE((absolute.x + absolute.y + absolute.z) == Approx(1.0f).margin(1e-4));
    }
}

TEST_CASE("Cylinder geometry is bounded and finite", "[assets][mesh]") {
    MeshBuilder builder;
    builder.add_cylinder(0.5f, 0.5f, 1.0f, 16, Transform::identity(),
                         kDefaultMaterial, Vec4(1.0f), true);
    const MeshData mesh = builder.build();
    REQUIRE(mesh.triangle_count() > 0);
    REQUIRE(mesh.has_finite_data());
    REQUIRE(mesh.bounds.bounds.size().x == Approx(1.0f).margin(0.05f));
    REQUIRE(mesh.bounds.bounds.size().y == Approx(2.0f).margin(0.01f));
}

TEST_CASE("Cylinder caps can be disabled", "[assets][mesh]") {
    MeshBuilder closed;
    closed.add_cylinder(0.5f, 0.5f, 1.0f, 12, Transform::identity(), kDefaultMaterial,
                        Vec4(1.0f), true);
    MeshBuilder open;
    open.add_cylinder(0.5f, 0.5f, 1.0f, 12, Transform::identity(), kDefaultMaterial,
                      Vec4(1.0f), false);
    REQUIRE(closed.triangle_count() > open.triangle_count());
}

TEST_CASE("Sphere radius is respected", "[assets][mesh]") {
    MeshBuilder builder;
    builder.add_sphere(2.0f, 16, 8);
    const MeshData mesh = builder.build();
    for (const Vertex& vertex : mesh.vertices) {
        REQUIRE(glm::length(vertex.position) == Approx(2.0f).margin(1e-3));
    }
}

TEST_CASE("Torus has the expected silhouette extents", "[assets][mesh]") {
    MeshBuilder builder;
    builder.add_torus(1.0f, 0.25f, 24, 12);
    const MeshData mesh = builder.build();
    const Vec3 size = mesh.bounds.bounds.size();
    REQUIRE(size.x == Approx(2.5f).margin(0.05f));
    REQUIRE(size.y == Approx(0.5f).margin(0.02f));
    REQUIRE(size.z == Approx(2.5f).margin(0.05f));
}

TEST_CASE("Degenerate triangles are removed by validation", "[assets][mesh]") {
    MeshData mesh;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = Vec3(0.0f);
    mesh.vertices[1].position = Vec3(0.0f);  // duplicate
    mesh.vertices[2].position = Vec3(1.0f, 0.0f, 0.0f);
    mesh.indices = {0, 1, 2};
    REQUIRE_FALSE(mesh.validate_and_finalize());
}

TEST_CASE("Zero-area (collinear) triangles are removed", "[assets][mesh]") {
    MeshData mesh;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = Vec3(0.0f);
    mesh.vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
    mesh.vertices[2].position = Vec3(2.0f, 0.0f, 0.0f);
    mesh.indices = {0, 1, 2};
    REQUIRE_FALSE(mesh.validate_and_finalize());
}

TEST_CASE("Out-of-range indices are rejected", "[assets][mesh]") {
    MeshData mesh;
    mesh.vertices.resize(3);
    mesh.indices = {0, 1, 7};
    REQUIRE_FALSE(mesh.validate_and_finalize());
}

TEST_CASE("Non-finite geometry is rejected", "[assets][mesh]") {
    MeshData mesh;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = Vec3(std::nanf(""), 0.0f, 0.0f);
    mesh.vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
    mesh.vertices[2].position = Vec3(0.0f, 1.0f, 0.0f);
    mesh.indices = {0, 1, 2};
    REQUIRE_FALSE(mesh.validate_and_finalize());
    REQUIRE_FALSE(mesh.has_finite_data());
}

TEST_CASE("Submesh material ranges cover the index buffer", "[assets][mesh]") {
    MeshBuilder builder;
    builder.begin_submesh(0);
    builder.add_box(Vec3(0.5f));
    builder.end_submesh();
    builder.begin_submesh(3);
    builder.add_box(Vec3(0.5f), Transform{Vec3(2.0f, 0.0f, 0.0f)});
    builder.end_submesh();
    const MeshData mesh = builder.build();

    REQUIRE(mesh.submeshes.size() == 2);
    REQUIRE(mesh.submeshes[0].material == 0);
    REQUIRE(mesh.submeshes[1].material == 3);
    u32 covered = 0;
    for (const SubMesh& submesh : mesh.submeshes) covered += submesh.index_count;
    REQUIRE(covered == mesh.indices.size());
}

TEST_CASE("Appending meshes offsets indices and preserves materials", "[assets][mesh]") {
    MeshBuilder first;
    first.add_box(Vec3(0.5f));
    const MeshData first_mesh = first.build();

    MeshBuilder combined;
    combined.append(first_mesh);
    combined.append(first_mesh, Transform{Vec3(5.0f, 0.0f, 0.0f)});
    const MeshData mesh = combined.build();

    REQUIRE(mesh.triangle_count() == 24);
    REQUIRE(mesh.vertex_count() == 48);
    for (u32 index : mesh.indices) {
        REQUIRE(index < mesh.vertex_count());
    }
    REQUIRE(mesh.bounds.bounds.max.x == Approx(5.5f).margin(1e-4));
}

TEST_CASE("Builder PRNG is deterministic for the same seed", "[assets][mesh][determinism]") {
    const auto generate = [](u64 seed) {
        MeshBuilder builder;
        builder.set_random_seed(seed);
        const f32 a = builder.random_f32(0.0f, 10.0f);
        const u32 b = builder.random_u32(0, 1000);
        const f32 c = builder.random_f32(-5.0f, 5.0f);
        return std::array<f32, 3>{a, static_cast<f32>(b), c};
    };
    const auto one = generate(12345);
    const auto two = generate(12345);
    const auto three = generate(999);
    REQUIRE(one == two);
    REQUIRE(one != three);
}

TEST_CASE("Rng produces well-distributed values in range", "[assets][mesh]") {
    Rng rng(42);
    f32 min_value = 1.0f;
    f32 max_value = -1.0f;
    f64 sum = 0.0;
    constexpr int kSamples = 10000;
    for (int i = 0; i < kSamples; ++i) {
        const f32 value = rng.next_f32();
        REQUIRE(value >= 0.0f);
        REQUIRE(value < 1.0f);
        min_value = std::min(min_value, value);
        max_value = std::max(max_value, value);
        sum += value;
    }
    REQUIRE(min_value < 0.01f);
    REQUIRE(max_value > 0.99f);
    REQUIRE(sum / kSamples == Approx(0.5).margin(0.02));
}

TEST_CASE("Rng integer ranges are inclusive and bounded", "[assets][mesh]") {
    Rng rng(7);
    std::set<u32> seen;
    for (int i = 0; i < 2000; ++i) {
        const u32 value = rng.range_u32(3, 6);
        REQUIRE(value >= 3);
        REQUIRE(value <= 6);
        seen.insert(value);
    }
    REQUIRE(seen.size() == 4);
    REQUIRE(rng.range_u32(5, 5) == 5);
}

TEST_CASE("Rng reseeding reproduces the first sequence", "[assets][mesh][determinism]") {
    Rng rng(1234);
    const u64 a = rng.next_u64();
    const u64 b = rng.next_u64();
    rng.reseed(1234);
    REQUIRE(rng.next_u64() == a);
    REQUIRE(rng.next_u64() == b);
}

TEST_CASE("recompute_normals rebuilds consistent normals", "[assets][mesh]") {
    MeshData mesh;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = Vec3(0.0f);
    mesh.vertices[1].position = Vec3(1.0f, 0.0f, 0.0f);
    mesh.vertices[2].position = Vec3(0.0f, 1.0f, 0.0f);
    mesh.indices = {0, 1, 2};
    for (Vertex& vertex : mesh.vertices) vertex.normal = Vec3(0.0f, 0.0f, -1.0f);
    mesh.recompute_normals();
    for (const Vertex& vertex : mesh.vertices) {
        REQUIRE(vertex.normal.z == Approx(1.0f).margin(1e-5));
        REQUIRE(glm::length(vertex.normal) == Approx(1.0f).margin(1e-5));
    }
}

TEST_CASE("Mesh statistics report memory and size", "[assets][mesh]") {
    MeshBuilder builder;
    builder.add_box(Vec3(1.0f, 2.0f, 3.0f));
    const MeshData mesh = builder.build();
    REQUIRE(mesh.gpu_bytes() == mesh.vertices.size() * sizeof(Vertex) +
                                    mesh.indices.size() * sizeof(u32));
    const std::string json = mesh.stats_json();
    REQUIRE(json.find("\"triangles\":12") != std::string::npos);
    REQUIRE(json.find("\"finite\":true") != std::string::npos);
}
