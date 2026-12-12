#pragma once

#include <Aether/Core/Platform.h>
#include <Aether/Core/Noise.h>

#include <compare>
#include <cstdint>
#include <optional>

namespace aether::world {

enum class CubeFace : u8 { PositiveX, NegativeX, PositiveY, NegativeY, PositiveZ, NegativeZ };

/// Stable address of one node in a planet's cube-sphere quadtree. x/y are in
/// [0, 2^level); level zero denotes one of the six root faces.
struct ChunkKey {
    static constexpr u8 kMaxLevel = 30;

    ObjectId body_id = kInvalidObjectId;
    CubeFace face = CubeFace::PositiveX;
    u8 level = 0;
    u32 x = 0;
    u32 y = 0;

    static std::optional<ChunkKey> make(ObjectId body, CubeFace cube_face,
                                         u8 lod, u32 tile_x, u32 tile_y) {
        if (body == kInvalidObjectId || static_cast<u8>(cube_face) > 5 || lod > kMaxLevel) {
            return std::nullopt;
        }
        const u32 dimension = u32{1} << lod;
        if (tile_x >= dimension || tile_y >= dimension) return std::nullopt;
        return ChunkKey{body, cube_face, lod, tile_x, tile_y};
    }

    bool valid() const {
        return make(body_id, face, level, x, y).has_value();
    }

    std::optional<ChunkKey> parent() const {
        if (!valid() || level == 0) return std::nullopt;
        return ChunkKey{body_id, face, static_cast<u8>(level - 1), x >> 1U, y >> 1U};
    }

    /// Child order is row-major: 0 lower-left, 1 lower-right, 2 upper-left,
    /// 3 upper-right. Invalid keys and maximum-depth keys have no children.
    std::optional<ChunkKey> child(u8 quadrant) const {
        if (!valid() || level >= kMaxLevel || quadrant > 3) return std::nullopt;
        const u32 child_x = (x << 1U) | static_cast<u32>(quadrant & 1U);
        const u32 child_y = (y << 1U) | static_cast<u32>((quadrant >> 1U) & 1U);
        return ChunkKey{body_id, face, static_cast<u8>(level + 1), child_x, child_y};
    }

    u64 stable_hash() const {
        if (!valid()) return 0;
        u64 hash = noise::mix64(body_id);
        hash = noise::mix64(hash ^ static_cast<u64>(static_cast<u8>(face)));
        hash = noise::mix64(hash ^ (static_cast<u64>(level) << 56U));
        hash = noise::mix64(hash ^ (static_cast<u64>(x) << 24U) ^ y);
        return hash == 0 ? 1 : hash;
    }

    auto operator<=>(const ChunkKey&) const = default;
};

} // namespace aether::world
