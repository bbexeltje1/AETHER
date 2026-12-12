#pragma once

#include <Aether/Core/Math.h>
#include <Aether/Core/Noise.h>

#include <cmath>

namespace aether::world {

/// Deterministic CPU reference for spherical terrain recipes. It is intended for
/// tests, collision/streaming decisions, and matching future GPU generation; it
/// does not build a render mesh or claim to be the final GPU terrain pipeline.
struct PlanetTerrainSettings {
    f64 radius_m = 1'000'000.0;
    f64 relief_m = 8'000.0;
    f64 base_frequency = 3.0;
    u32 octaves = 6;
    f64 lacunarity = 2.0;
    f64 persistence = 0.5;
    f64 ridge_weight = 0.35;
    u64 seed = 1;
};

class PlanetTerrain {
public:
    explicit PlanetTerrain(PlanetTerrainSettings settings) : settings_(settings) {}

    const PlanetTerrainSettings& settings() const { return settings_; }

    bool valid() const {
        return std::isfinite(settings_.radius_m) && settings_.radius_m > 0.0 &&
               std::isfinite(settings_.relief_m) && settings_.relief_m >= 0.0 &&
               std::isfinite(settings_.base_frequency) && settings_.base_frequency > 0.0 &&
               settings_.octaves > 0 && std::isfinite(settings_.lacunarity) &&
               settings_.lacunarity > 0.0 && std::isfinite(settings_.persistence) &&
               settings_.persistence >= 0.0 && settings_.persistence <= 1.0 &&
               std::isfinite(settings_.ridge_weight) && settings_.ridge_weight >= 0.0 &&
               settings_.ridge_weight <= 1.0;
    }

    /// Returns altitude above the reference sphere at a direction from the body
    /// centre. Direction is normalized internally, and nonfinite/zero inputs or
    /// invalid settings are rejected without modifying output.
    bool sample_height(const DVec3& direction, f64& out_height_m) const {
        if (!valid() || !std::isfinite(direction.x) || !std::isfinite(direction.y) ||
            !std::isfinite(direction.z)) return false;
        const f64 length_squared = glm::dot(direction, direction);
        if (!std::isfinite(length_squared) || length_squared <= 1e-24) return false;
        const DVec3 unit = direction / std::sqrt(length_squared);
        const f64 sample = noise::fractal3(unit.x * settings_.base_frequency,
                                           unit.y * settings_.base_frequency,
                                           unit.z * settings_.base_frequency,
                                           settings_.seed, settings_.octaves,
                                           settings_.lacunarity, settings_.persistence);
        const f64 ridge = 1.0 - std::abs(sample);
        const f64 shaped = (1.0 - settings_.ridge_weight) * sample +
                           settings_.ridge_weight * (ridge * 2.0 - 1.0);
        const f64 height = shaped * settings_.relief_m;
        if (!std::isfinite(height)) return false;
        out_height_m = height;
        return true;
    }

    bool sample_radius(const DVec3& direction, f64& out_radius_m) const {
        f64 height = 0.0;
        if (!sample_height(direction, height)) return false;
        const f64 radius = settings_.radius_m + height;
        if (!std::isfinite(radius) || radius <= 0.0) return false;
        out_radius_m = radius;
        return true;
    }

private:
    PlanetTerrainSettings settings_;
};

} // namespace aether::world
