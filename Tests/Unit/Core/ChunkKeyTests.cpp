#include <Aether/World/ChunkKey.h>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Chunk keys validate and address a complete quadtree", "[world][streaming]") {
    using aether::world::ChunkKey;
    using aether::world::CubeFace;

    const auto root = ChunkKey::make(7, CubeFace::PositiveZ, 0, 0, 0);
    REQUIRE(root.has_value());
    REQUIRE(root->valid());
    REQUIRE_FALSE(root->parent().has_value());

    for (aether::u8 quadrant = 0; quadrant < 4; ++quadrant) {
        const auto child = root->child(quadrant);
        REQUIRE(child.has_value());
        REQUIRE(child->parent() == root);
        REQUIRE(child->level == 1);
        REQUIRE(child->x == static_cast<aether::u32>(quadrant & 1U));
        REQUIRE(child->y == static_cast<aether::u32>((quadrant >> 1U) & 1U));
    }
}

TEST_CASE("Chunk keys reject invalid IDs, faces, levels, and tile coordinates", "[world][streaming]") {
    using aether::world::ChunkKey;
    using aether::world::CubeFace;

    REQUIRE_FALSE(ChunkKey::make(0, CubeFace::PositiveX, 0, 0, 0));
    REQUIRE_FALSE(ChunkKey::make(1, static_cast<CubeFace>(9), 0, 0, 0));
    REQUIRE_FALSE(ChunkKey::make(1, CubeFace::PositiveX, 31, 0, 0));
    REQUIRE_FALSE(ChunkKey::make(1, CubeFace::PositiveX, 3, 8, 0));
    REQUIRE_FALSE(ChunkKey::make(1, CubeFace::PositiveX, 3, 0, 8));

    const auto deepest = ChunkKey::make(1, CubeFace::NegativeY, ChunkKey::kMaxLevel,
                                        (aether::u32{1} << ChunkKey::kMaxLevel) - 1,
                                        (aether::u32{1} << ChunkKey::kMaxLevel) - 1);
    REQUIRE(deepest.has_value());
    REQUIRE_FALSE(deepest->child(0));
    REQUIRE_FALSE(deepest->child(4));
}

TEST_CASE("Chunk key hashes are deterministic and distinguish tested addresses", "[world][streaming]") {
    using aether::world::ChunkKey;
    using aether::world::CubeFace;

    const auto a = ChunkKey::make(1234, CubeFace::PositiveX, 12, 321, 654);
    const auto same = ChunkKey::make(1234, CubeFace::PositiveX, 12, 321, 654);
    const auto b = ChunkKey::make(1234, CubeFace::PositiveX, 12, 321, 655);
    const auto other_body = ChunkKey::make(1235, CubeFace::PositiveX, 12, 321, 654);
    REQUIRE(a->stable_hash() == same->stable_hash());
    REQUIRE(a->stable_hash() != b->stable_hash());
    REQUIRE(a->stable_hash() != other_body->stable_hash());
}
