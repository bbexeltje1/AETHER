#pragma once

// AETHER: deterministic spherical terrain, climate, and biome sampling.
// Depends on vendored FastNoiseLite (MIT), exposed as <FastNoiseLite.h>.
//
// The sampler consumes a planet-centred direction, not cube-face UV coordinates.
// Consequently the same point sampled by adjacent cube-sphere patches produces
// identical height, climate, biome, and material values.
//
// Example:
//   PlanetTerrainBiomeSystem planet(settings);
//   PlanetTerrainBiomeSample s;
//   if (planet.sample_surface(vertex.direction, s)) {
//       vertex.position_m = vertex.direction * s.radius_m;
//       vertex.albedo = s.albedo;
//       vertex.roughness = s.roughness;
//   }
//
// Configure once and share as const across terrain workers. Sampling allocates
// no memory. FastNoiseLite's GetNoise/DomainWarp public sampling functions are
// const, and all per-layer seeds are derived deterministically from the body seed.

#include <Aether/Core/Math.h>
#include <Aether/Core/Noise.h>
#include <FastNoiseLite.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace aether::world {

enum class PlanetBiome : u8 {
    Ocean, Beach, IceCap, Tundra, BorealForest, TemperateForest,
    Grassland, Savanna, Desert, TropicalDryForest, TropicalRainforest,
    Alpine, RockyHighlands
};

enum class PlanetSurfaceMaterial : u8 {
    Water, Sand, Ice, Snow, Rock, Gravel, Soil, Grass, ForestFloor
};

struct PlanetTerrainBiomeSettings {
    f64 radius_m = 1'737'400.0;
    f64 relief_m = 9'000.0;
    f64 sea_level_m = 0.0;
    f64 beach_width_m = 220.0;
    /// Airless/icy bodies can disable the ocean class entirely. Heights are then
    /// centred on the reference sphere and low basins classify as beach/gravel
    /// rather than water.
    bool has_oceans = true;
    f64 alpine_height_m = 3'400.0;

    DVec3 climate_axis{0.0, 1.0, 0.0};
    f64 equatorial_temperature_c = 27.0;
    f64 polar_temperature_c = -32.0;
    f64 lapse_rate_c_per_km = 6.5;
    f64 temperature_noise_c = 4.0;
    f64 moisture_bias = 0.0;

    f32 continental_frequency = 2.35f;
    f32 mountain_frequency = 7.5f;
    f32 detail_frequency = 38.0f;
    f32 climate_frequency = 3.2f;
    f32 domain_warp_amplitude = 0.16f;
    u32 continental_octaves = 5;
    u32 mountain_octaves = 4;
    u32 detail_octaves = 3;
    u32 climate_octaves = 4;
    u64 seed = 0xA37E2ULL;
};

struct PlanetTerrainBiomeSample {
    f64 height_m = 0.0;       // Height above reference sphere.
    f64 radius_m = 0.0;       // Final planet-centred radial distance.
    f64 temperature_c = 0.0;
    f32 moisture = 0.0f;      // [0, 1]
    f32 continentalness = 0.0f;
    f32 mountainness = 0.0f;
    f32 latitude = 0.0f;      // Radians from climate_axis.
    PlanetBiome biome = PlanetBiome::Ocean;
    PlanetSurfaceMaterial material = PlanetSurfaceMaterial::Water;
    Vec4 albedo{0.025f, 0.10f, 0.18f, 1.0f}; // Starter linear RGBA tint.
    f32 roughness = 0.08f;
    bool is_water = true;
};

class PlanetTerrainBiomeSystem {
public:
    explicit PlanetTerrainBiomeSystem(PlanetTerrainBiomeSettings settings = {})
        : settings_(settings),
          warp_(seed_for(settings.seed, 0x77617270ULL)),
          continents_(seed_for(settings.seed, 0x636f6e74696eULL)),
          mountains_(seed_for(settings.seed, 0x6d6f756e7461ULL)),
          detail_(seed_for(settings.seed, 0x64657461696cULL)),
          climate_(seed_for(settings.seed, 0x636c696d6174ULL)),
          temperature_(seed_for(settings.seed, 0x74656d706572ULL)) {
        warp_.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
        warp_.SetFrequency(1.0f);
        warp_.SetFractalType(FastNoiseLite::FractalType_DomainWarpProgressive);
        warp_.SetFractalOctaves(3);
        warp_.SetFractalLacunarity(2.0f);
        warp_.SetFractalGain(0.5f);
        warp_.SetDomainWarpType(FastNoiseLite::DomainWarpType_OpenSimplex2);
        warp_.SetDomainWarpAmp(settings_.domain_warp_amplitude);

        configure(continents_, FastNoiseLite::NoiseType_OpenSimplex2S,
                  settings_.continental_octaves);
        configure(mountains_, FastNoiseLite::NoiseType_OpenSimplex2,
                  settings_.mountain_octaves);
        configure(detail_, FastNoiseLite::NoiseType_OpenSimplex2S,
                  settings_.detail_octaves);
        configure(climate_, FastNoiseLite::NoiseType_OpenSimplex2,
                  settings_.climate_octaves);
        configure(temperature_, FastNoiseLite::NoiseType_Perlin, 3);
    }

    const PlanetTerrainBiomeSettings& settings() const { return settings_; }

    bool valid() const {
        const f64 axis_len2 = glm::dot(settings_.climate_axis, settings_.climate_axis);
        const f64 height_origin = settings_.has_oceans ? settings_.sea_level_m : 0.0;
        return std::isfinite(settings_.radius_m) && settings_.radius_m > 0.0 &&
            std::isfinite(settings_.relief_m) && settings_.relief_m >= 0.0 &&
            settings_.radius_m > settings_.relief_m + std::abs(height_origin) &&
            std::isfinite(settings_.sea_level_m) &&
            std::isfinite(settings_.beach_width_m) && settings_.beach_width_m >= 0.0 &&
            std::isfinite(settings_.alpine_height_m) && settings_.alpine_height_m >= 0.0 &&
            finite(settings_.climate_axis) && std::isfinite(axis_len2) && axis_len2 > 1e-20 &&
            std::isfinite(settings_.equatorial_temperature_c) &&
            std::isfinite(settings_.polar_temperature_c) &&
            std::isfinite(settings_.lapse_rate_c_per_km) && settings_.lapse_rate_c_per_km >= 0.0 &&
            std::isfinite(settings_.temperature_noise_c) && settings_.temperature_noise_c >= 0.0 &&
            std::isfinite(settings_.moisture_bias) &&
            settings_.moisture_bias >= -1.0 && settings_.moisture_bias <= 1.0 &&
            positive(settings_.continental_frequency) && positive(settings_.mountain_frequency) &&
            positive(settings_.detail_frequency) && positive(settings_.climate_frequency) &&
            std::isfinite(settings_.domain_warp_amplitude) &&
            settings_.domain_warp_amplitude >= 0.0f && settings_.domain_warp_amplitude <= 1.0f &&
            octaves_ok(settings_.continental_octaves) && octaves_ok(settings_.mountain_octaves) &&
            octaves_ok(settings_.detail_octaves) && octaves_ok(settings_.climate_octaves);
    }

    // Output remains unchanged when settings or direction are invalid.
    bool sample_surface(const DVec3& direction, PlanetTerrainBiomeSample& output) const {
        if (!valid() || !finite(direction)) return false;
        const f64 len2 = glm::dot(direction, direction);
        if (!std::isfinite(len2) || len2 <= 1e-24) return false;
        const DVec3 unit = direction / std::sqrt(len2);

        // A 3D warp of the normalized radial direction avoids cube-face seams.
        f32 x = static_cast<f32>(unit.x), y = static_cast<f32>(unit.y);
        f32 z = static_cast<f32>(unit.z);
        warp_.DomainWarp(x, y, z);

        const f32 continental = unit_noise(continents_, x, y, z,
                                            settings_.continental_frequency);
        const f32 mountain_raw = sample(mountains_, x, y, z,
                                         settings_.mountain_frequency);
        const f32 mountainness = clamp01(1.0f - std::abs(mountain_raw));
        const f32 fine = sample(detail_, x, y, z, settings_.detail_frequency);
        const f32 climate_value = sample(climate_, x, y, z, settings_.climate_frequency);
        const f32 thermal_value = sample(temperature_, x, y, z,
                                          settings_.climate_frequency * 1.7f);

        // Broad continental shapes dominate; ridges add landform variation and
        // small detail is deliberately low amplitude to protect collision stability.
        const f32 land_mask = smoothstep(0.49f, 0.64f, continental);
        const f32 continental_shape = continental * 2.0f - 1.0f;
        const f64 height_origin = settings_.has_oceans ? settings_.sea_level_m : 0.0;
        const f64 raw_height = height_origin + settings_.relief_m *
            (static_cast<f64>(continental_shape) * 0.72 +
             static_cast<f64>(land_mask * mountainness) * 0.28 +
             static_cast<f64>(fine) * 0.035);
        const f64 height = std::clamp(raw_height,
            height_origin - settings_.relief_m,
            height_origin + settings_.relief_m);
        const f64 radius = settings_.radius_m + height;
        if (!std::isfinite(height) || !std::isfinite(radius) || radius <= 0.0) return false;

        const DVec3 axis = glm::normalize(settings_.climate_axis);
        const f64 axial = std::clamp(glm::dot(unit, axis), -1.0, 1.0);
        const f64 latitude = std::asin(axial);
        const f64 pole_factor = std::abs(axial);
        const f64 base_temp = settings_.equatorial_temperature_c +
            (settings_.polar_temperature_c - settings_.equatorial_temperature_c) * pole_factor;
        const f64 elevation_km = std::max(0.0, height - settings_.sea_level_m) / 1000.0;
        const f64 temp = base_temp - elevation_km * settings_.lapse_rate_c_per_km +
            static_cast<f64>(thermal_value) * settings_.temperature_noise_c;

        const f32 coastal = 1.0f - std::abs(continental - 0.5f) * 2.0f;
        const f32 moisture = clamp01(0.50f + climate_value * 0.34f +
                                      static_cast<f32>(settings_.moisture_bias) +
                                      coastal * 0.10f);

        PlanetTerrainBiomeSample result;
        result.height_m = height;
        result.radius_m = radius;
        result.temperature_c = temp;
        result.moisture = moisture;
        result.continentalness = continental;
        result.mountainness = mountainness;
        result.latitude = static_cast<f32>(latitude);
        result.biome = classify(height, temp, moisture, mountainness);
        result.material = material_for(result.biome);
        result.albedo = albedo_for(result.biome);
        result.roughness = roughness_for(result.biome);
        result.is_water = settings_.has_oceans && result.biome == PlanetBiome::Ocean;
        output = result;
        return true;
    }

    bool sample_height(const DVec3& direction, f64& out) const {
        PlanetTerrainBiomeSample sample;
        if (!sample_surface(direction, sample)) return false;
        out = sample.height_m;
        return true;
    }

    bool sample_radius(const DVec3& direction, f64& out) const {
        PlanetTerrainBiomeSample sample;
        if (!sample_surface(direction, sample)) return false;
        out = sample.radius_m;
        return true;
    }

    static std::string_view biome_name(PlanetBiome biome) {
        switch (biome) {
        case PlanetBiome::Ocean: return "Ocean";
        case PlanetBiome::Beach: return "Beach";
        case PlanetBiome::IceCap: return "Ice Cap";
        case PlanetBiome::Tundra: return "Tundra";
        case PlanetBiome::BorealForest: return "Boreal Forest";
        case PlanetBiome::TemperateForest: return "Temperate Forest";
        case PlanetBiome::Grassland: return "Grassland";
        case PlanetBiome::Savanna: return "Savanna";
        case PlanetBiome::Desert: return "Desert";
        case PlanetBiome::TropicalDryForest: return "Tropical Dry Forest";
        case PlanetBiome::TropicalRainforest: return "Tropical Rainforest";
        case PlanetBiome::Alpine: return "Alpine";
        case PlanetBiome::RockyHighlands: return "Rocky Highlands";
        }
        return "Unknown";
    }

private:
    static bool finite(const DVec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }
    static bool positive(f32 v) { return std::isfinite(v) && v > 0.0f; }
    static bool octaves_ok(u32 v) { return v >= 1 && v <= 10; }
    static f32 clamp01(f32 v) { return std::clamp(v, 0.0f, 1.0f); }
    static f32 smoothstep(f32 a, f32 b, f32 v) {
        const f32 t = clamp01((v - a) / (b - a));
        return t * t * (3.0f - 2.0f * t);
    }
    static int seed_for(u64 seed, u64 salt) {
        return static_cast<int>(aether::noise::mix64(seed ^ salt) & 0x7fffffffULL);
    }
    static void configure(FastNoiseLite& n, FastNoiseLite::NoiseType type, u32 octaves) {
        n.SetNoiseType(type);
        n.SetFrequency(1.0f);
        n.SetFractalType(FastNoiseLite::FractalType_FBm);
        n.SetFractalOctaves(static_cast<int>(octaves));
        n.SetFractalLacunarity(2.0f);
        n.SetFractalGain(0.5f);
    }
    static f32 sample(const FastNoiseLite& n, f32 x, f32 y, f32 z, f32 frequency) {
        return n.GetNoise(x * frequency, y * frequency, z * frequency);
    }
    static f32 unit_noise(const FastNoiseLite& n, f32 x, f32 y, f32 z, f32 frequency) {
        return clamp01(0.5f + 0.5f * sample(n, x, y, z, frequency));
    }

    PlanetBiome classify(f64 h, f64 t, f32 m, f32 mountainness) const {
        if (settings_.has_oceans) {
            if (h < settings_.sea_level_m) return PlanetBiome::Ocean;
            if (h <= settings_.sea_level_m + settings_.beach_width_m)
                return PlanetBiome::Beach;
        } else if (h <= settings_.sea_level_m + settings_.beach_width_m) {
            // Dry basins are sand/gravel, never water.
            return PlanetBiome::Beach;
        }
        if (t <= -12.0) return PlanetBiome::IceCap;
        if (h - settings_.sea_level_m >= settings_.alpine_height_m)
            return mountainness > 0.73f ? PlanetBiome::RockyHighlands : PlanetBiome::Alpine;
        if (t <= 3.0) return PlanetBiome::Tundra;
        if (t <= 11.0) return m >= 0.43f ? PlanetBiome::BorealForest : PlanetBiome::Grassland;
        if (t >= 25.0) {
            if (m >= 0.72f) return PlanetBiome::TropicalRainforest;
            if (m >= 0.48f) return PlanetBiome::TropicalDryForest;
            if (m >= 0.25f) return PlanetBiome::Savanna;
            return PlanetBiome::Desert;
        }
        if (t >= 19.0 && m < 0.22f) return PlanetBiome::Desert;
        if (m >= 0.62f) return PlanetBiome::TemperateForest;
        if (m < 0.30f) return PlanetBiome::Savanna;
        return PlanetBiome::Grassland;
    }

    static PlanetSurfaceMaterial material_for(PlanetBiome b) {
        switch (b) {
        case PlanetBiome::Ocean: return PlanetSurfaceMaterial::Water;
        case PlanetBiome::Beach:
        case PlanetBiome::Desert: return PlanetSurfaceMaterial::Sand;
        case PlanetBiome::IceCap: return PlanetSurfaceMaterial::Ice;
        case PlanetBiome::Tundra: return PlanetSurfaceMaterial::Snow;
        case PlanetBiome::BorealForest:
        case PlanetBiome::TemperateForest:
        case PlanetBiome::TropicalDryForest:
        case PlanetBiome::TropicalRainforest: return PlanetSurfaceMaterial::ForestFloor;
        case PlanetBiome::Grassland: return PlanetSurfaceMaterial::Grass;
        case PlanetBiome::Savanna: return PlanetSurfaceMaterial::Soil;
        case PlanetBiome::Alpine: return PlanetSurfaceMaterial::Gravel;
        case PlanetBiome::RockyHighlands: return PlanetSurfaceMaterial::Rock;
        }
        return PlanetSurfaceMaterial::Rock;
    }

    static Vec4 albedo_for(PlanetBiome b) {
        switch (b) {
        case PlanetBiome::Ocean: return {0.025f, 0.10f, 0.18f, 1.0f};
        case PlanetBiome::Beach: return {0.72f, 0.61f, 0.39f, 1.0f};
        case PlanetBiome::IceCap: return {0.78f, 0.88f, 0.94f, 1.0f};
        case PlanetBiome::Tundra: return {0.48f, 0.50f, 0.43f, 1.0f};
        case PlanetBiome::BorealForest: return {0.19f, 0.29f, 0.19f, 1.0f};
        case PlanetBiome::TemperateForest: return {0.18f, 0.34f, 0.20f, 1.0f};
        case PlanetBiome::Grassland: return {0.43f, 0.51f, 0.25f, 1.0f};
        case PlanetBiome::Savanna: return {0.60f, 0.49f, 0.27f, 1.0f};
        case PlanetBiome::Desert: return {0.68f, 0.48f, 0.27f, 1.0f};
        case PlanetBiome::TropicalDryForest: return {0.29f, 0.40f, 0.19f, 1.0f};
        case PlanetBiome::TropicalRainforest: return {0.10f, 0.31f, 0.16f, 1.0f};
        case PlanetBiome::Alpine: return {0.47f, 0.48f, 0.46f, 1.0f};
        case PlanetBiome::RockyHighlands: return {0.34f, 0.32f, 0.30f, 1.0f};
        }
        return {1.0f, 0.0f, 1.0f, 1.0f};
    }

    static f32 roughness_for(PlanetBiome b) {
        switch (b) {
        case PlanetBiome::Ocean: return 0.08f;
        case PlanetBiome::Beach: return 0.88f;
        case PlanetBiome::IceCap: return 0.24f;
        case PlanetBiome::Alpine: return 0.89f;
        case PlanetBiome::RockyHighlands: return 0.84f;
        default: return 0.95f;
        }
    }

    PlanetTerrainBiomeSettings settings_;
    FastNoiseLite warp_, continents_, mountains_, detail_, climate_, temperature_;
};

} // namespace aether::world
