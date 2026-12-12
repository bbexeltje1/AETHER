#include <Aether/World/PlanetPatch.h>

#include <catch2/catch_test_macros.hpp>

using aether::world::ChunkKey;
using aether::world::CubeFace;
using aether::world::PlanetPatch;
using aether::world::PlanetPatchBuilder;
using aether::world::PlanetTerrainSettings;

TEST_CASE("Planet patch generation creates finite outward-facing triangle meshes", "[world][terrain]") {
    PlanetTerrainSettings settings;
    settings.seed = 8675309;
    for (aether::u8 face = 0; face < 6; ++face) {
        const auto key = ChunkKey::make(9, static_cast<CubeFace>(face), 0, 0, 0);
        REQUIRE(key.has_value());
        PlanetPatch patch;
        REQUIRE(PlanetPatchBuilder::build(settings, *key, 8, patch));
        REQUIRE(patch.vertices.size() == 81);
        REQUIRE(patch.indices.size() == 8 * 8 * 6);
        for (const auto& vertex : patch.vertices) {
            REQUIRE(std::isfinite(vertex.position_m.x));
            REQUIRE(std::isfinite(vertex.normal.x));
            REQUIRE(std::abs(glm::length(vertex.normal) - 1.0) < 1e-8);
            REQUIRE(glm::length(vertex.position_m) >= settings.radius_m - settings.relief_m - 1e-6);
            REQUIRE(glm::length(vertex.position_m) <= settings.radius_m + settings.relief_m + 1e-6);
        }
        for (aether::usize i = 0; i < patch.indices.size(); i += 3) {
            const auto& a = patch.vertices[patch.indices[i]].position_m;
            const auto& b = patch.vertices[patch.indices[i + 1]].position_m;
            const auto& c = patch.vertices[patch.indices[i + 2]].position_m;
            REQUIRE(glm::dot(glm::cross(b - a, c - a), a + b + c) > 0.0);
        }
    }
}

TEST_CASE("Planet patches can add camera-hiding LOD skirts on all four edges", "[world][terrain]") {
    PlanetTerrainSettings settings;
    const auto key = ChunkKey::make(3, CubeFace::PositiveZ, 2, 1, 1);
    REQUIRE(key);
    PlanetPatch patch;
    REQUIRE(PlanetPatchBuilder::build(settings, *key, 8, patch, true));
    REQUIRE(patch.vertices.size() == 9 * 9 + 4 * 9);
    REQUIRE(patch.indices.size() == 8 * 8 * 6 + 4 * 8 * 6);
    for (aether::u32 i = 81; i < patch.vertices.size(); ++i) {
        REQUIRE(glm::length(patch.vertices[i].position_m) < settings.radius_m + settings.relief_m);
        REQUIRE(glm::length(patch.vertices[i].position_m) > 0.0);
    }
}

TEST_CASE("Adjacent same-face patches share exact edge samples", "[world][terrain]") {
    PlanetTerrainSettings settings;
    const auto left_key = ChunkKey::make(1, CubeFace::PositiveZ, 2, 1, 1);
    const auto right_key = ChunkKey::make(1, CubeFace::PositiveZ, 2, 2, 1);
    REQUIRE(left_key.has_value());
    REQUIRE(right_key.has_value());
    PlanetPatch left;
    PlanetPatch right;
    REQUIRE(PlanetPatchBuilder::build(settings, *left_key, 16, left));
    REQUIRE(PlanetPatchBuilder::build(settings, *right_key, 16, right));
    for (aether::u32 row = 0; row <= 16; ++row) {
        const auto& a = left.vertices[row * 17 + 16].position_m;
        const auto& b = right.vertices[row * 17].position_m;
        REQUIRE(a.x == b.x);
        REQUIRE(a.y == b.y);
        REQUIRE(a.z == b.z);
    }
}

TEST_CASE("Planet patch builder rejects invalid requests and leaves output unchanged", "[world][terrain]") {
    PlanetTerrainSettings settings;
    PlanetPatch patch;
    patch.resolution = 77;
    const auto key = ChunkKey::make(1, CubeFace::PositiveX, 0, 0, 0);
    REQUIRE(key.has_value());
    REQUIRE_FALSE(PlanetPatchBuilder::build(settings, *key, 0, patch));
    REQUIRE(patch.resolution == 77);
    REQUIRE_FALSE(PlanetPatchBuilder::build(settings, *key, PlanetPatchBuilder::kMaxResolution + 1, patch));
    REQUIRE(patch.resolution == 77);
}
