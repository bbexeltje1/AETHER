#pragma once

#include <Aether/Core/Platform.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aether::noise {

/// Stable 64-bit mixing primitive. This is intentionally independent of the
/// standard library RNG so seeded world generation remains reproducible.
constexpr u64 mix64(u64 value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

constexpr u64 lattice_hash(i64 x, i64 y, i64 z, u64 seed) {
    u64 h = mix64(seed ^ 0x6a09e667f3bcc909ULL);
    h = mix64(h ^ mix64(static_cast<u64>(x)));
    h = mix64(h ^ mix64(static_cast<u64>(y) + 0xbb67ae8584caa73bULL));
    return mix64(h ^ mix64(static_cast<u64>(z) + 0x3c6ef372fe94f82bULL));
}

inline f64 lattice_value(i64 x, i64 y, i64 z, u64 seed) {
    // Use the high 53 bits so conversion to IEEE-754 double is deterministic
    // and cannot round to the excluded endpoint of [0, 1).
    const u64 bits = lattice_hash(x, y, z, seed) >> 11U;
    return static_cast<f64>(bits) * (1.0 / 9007199254740992.0) * 2.0 - 1.0;
}

inline f64 fade(f64 t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
inline f64 lerp(f64 a, f64 b, f64 t) { return a + (b - a) * t; }

/// Smooth deterministic 3D value noise in approximately [-1, 1]. Nonfinite or
/// out-of-int64 lattice coordinates return zero rather than invoking undefined
/// floating-to-integer conversion.
inline f64 value3(f64 x, f64 y, f64 z, u64 seed) {
    // Keep margin from int64 limits: converting its maximum to double rounds
    // up to 2^63, so comparing against a casted numeric_limits bound is unsafe.
    constexpr f64 coordinate_limit = 8.0e18;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        std::abs(x) > coordinate_limit || std::abs(y) > coordinate_limit ||
        std::abs(z) > coordinate_limit) return 0.0;

    const i64 ix = static_cast<i64>(std::floor(x));
    const i64 iy = static_cast<i64>(std::floor(y));
    const i64 iz = static_cast<i64>(std::floor(z));
    const f64 fx = fade(x - static_cast<f64>(ix));
    const f64 fy = fade(y - static_cast<f64>(iy));
    const f64 fz = fade(z - static_cast<f64>(iz));

    f64 z_slices[2]{};
    for (i64 dz = 0; dz <= 1; ++dz) {
        f64 rows[2]{};
        for (i64 dy = 0; dy <= 1; ++dy) {
            const f64 a = lattice_value(ix, iy + dy, iz + dz, seed);
            const f64 b = lattice_value(ix + 1, iy + dy, iz + dz, seed);
            rows[dy] = lerp(a, b, fx);
        }
        z_slices[dz] = lerp(rows[0], rows[1], fy);
    }
    return lerp(z_slices[0], z_slices[1], fz);
}

/// Normalized multi-octave noise. Invalid parameters produce zero; frequency
/// lacunarity and persistence are explicit so terrain recipes stay data-driven.
inline f64 fractal3(f64 x, f64 y, f64 z, u64 seed, u32 octaves,
                    f64 lacunarity = 2.0, f64 persistence = 0.5) {
    if (octaves == 0 || !std::isfinite(lacunarity) || lacunarity <= 0.0 ||
        !std::isfinite(persistence) || persistence < 0.0) return 0.0;

    f64 amplitude = 1.0;
    f64 frequency = 1.0;
    f64 sum = 0.0;
    f64 normalization = 0.0;
    for (u32 octave = 0; octave < octaves; ++octave) {
        const f64 sample = value3(x * frequency, y * frequency, z * frequency,
                                  mix64(seed + octave));
        sum += sample * amplitude;
        normalization += amplitude;
        amplitude *= persistence;
        frequency *= lacunarity;
        if (!std::isfinite(frequency) || !std::isfinite(amplitude)) break;
    }
    return normalization > 0.0 ? sum / normalization : 0.0;
}

} // namespace aether::noise
