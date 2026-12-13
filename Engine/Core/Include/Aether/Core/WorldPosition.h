#pragma once

#include <Aether/Core/Math.h>

#include <cstdint>
#include <limits>

namespace aether {

/// Large-world position stored as an integer sector plus a bounded local offset.
/// The half-open offset range [-kSectorSizeM/2, kSectorSizeM/2) makes every
/// representable position have one canonical representation.
struct WorldPosition {
    static constexpr f64 kSectorSizeM = 1'000'000.0;
    static constexpr f64 kHalfSectorM = kSectorSizeM * 0.5;

    I64Vec3 sector{0};
    DVec3 offset_m{0.0};

    /// Normalizes a sector/offset pair. Returns false for NaN, infinity, or an
    /// offset that would overflow its signed 64-bit sector coordinate.
    bool normalize() {
        WorldPosition candidate = *this;
        for (glm::length_t axis = 0; axis < 3; ++axis) {
            const f64 value = candidate.offset_m[axis];
            if (!std::isfinite(value)) return false;

            const f64 carry_f = std::floor((value + kHalfSectorM) / kSectorSizeM);
            // Leave headroom for the subsequent integer addition and avoid
            // converting an out-of-range floating value to an integer.
            constexpr f64 min_i64 = static_cast<f64>(std::numeric_limits<i64>::min());
            constexpr f64 max_i64 = static_cast<f64>(std::numeric_limits<i64>::max());
            if (carry_f < min_i64 || carry_f >= max_i64) return false;
            const i64 carry = static_cast<i64>(carry_f);
            if ((carry > 0 && candidate.sector[axis] > std::numeric_limits<i64>::max() - carry) ||
                (carry < 0 && candidate.sector[axis] < std::numeric_limits<i64>::min() - carry)) {
                return false;
            }
            candidate.sector[axis] += carry;
            candidate.offset_m[axis] -= static_cast<f64>(carry) * kSectorSizeM;

            // Correct boundary rounding while retaining the canonical range.
            if (candidate.offset_m[axis] >= kHalfSectorM) {
                if (candidate.sector[axis] == std::numeric_limits<i64>::max()) return false;
                ++candidate.sector[axis];
                candidate.offset_m[axis] -= kSectorSizeM;
            } else if (candidate.offset_m[axis] < -kHalfSectorM) {
                if (candidate.sector[axis] == std::numeric_limits<i64>::min()) return false;
                --candidate.sector[axis];
                candidate.offset_m[axis] += kSectorSizeM;
            }
        }
        *this = candidate;
        return true;
    }

    bool is_canonical() const {
        for (glm::length_t axis = 0; axis < 3; ++axis) {
            if (!std::isfinite(offset_m[axis]) || offset_m[axis] < -kHalfSectorM ||
                offset_m[axis] >= kHalfSectorM) return false;
        }
        return true;
    }

    /// Absolute position in metres. This is a convenience for double-precision
    /// celestial math; it is only exact while the result is representable in a
    /// double, which is true for any star-system-scale distance.
    DVec3 to_meters() const {
        return DVec3(static_cast<f64>(sector.x), static_cast<f64>(sector.y),
                     static_cast<f64>(sector.z)) * kSectorSizeM +
               offset_m;
    }

    /// Build a canonical world position from absolute metres. Values too large
    /// to fit sector coordinates are rejected rather than silently wrapped.
    static bool from_meters(const DVec3& meters, WorldPosition& out) {
        if (!std::isfinite(meters.x) || !std::isfinite(meters.y) || !std::isfinite(meters.z)) return false;
        WorldPosition candidate;
        candidate.offset_m = meters;
        if (!candidate.normalize()) return false;
        out = candidate;
        return true;
    }

    /// Difference in metres, if sector subtraction and requested precision are
    /// representable. Use only for nearby points; far separation loses precision
    /// when converted to floating-point local coordinates.
    bool relative_to(const WorldPosition& origin, DVec3& out) const {
        if (!is_canonical() || !origin.is_canonical()) return false;
        DVec3 result(0.0);
        for (glm::length_t axis = 0; axis < 3; ++axis) {
            const i64 a = sector[axis];
            const i64 b = origin.sector[axis];
            if ((b < 0 && a > std::numeric_limits<i64>::max() + b) ||
                (b > 0 && a < std::numeric_limits<i64>::min() + b)) {
                return false;
            }
            const i64 sector_delta = a - b;
            result[axis] = static_cast<f64>(sector_delta) * kSectorSizeM +
                           (offset_m[axis] - origin.offset_m[axis]);
            if (!std::isfinite(result[axis])) return false;
        }
        out = result;
        return true;
    }

    /// Convert to float only after subtracting a nearby floating origin.
    bool relative_float_to(const WorldPosition& origin, Vec3& out) const {
        DVec3 relative;
        if (!relative_to(origin, relative)) return false;
        if (glm::any(glm::greaterThan(glm::abs(relative), DVec3(std::numeric_limits<f32>::max())))) {
            return false;
        }
        out = Vec3(relative);
        return is_finite(out);
    }
};

/// Tracks the origin used by local simulation/rendering. Rebase only moves the
/// origin; absolute world positions remain unchanged. The caller should apply
/// the returned shift to local-frame systems such as physics when changed is true.
class FloatingOrigin {
public:
    explicit FloatingOrigin(f64 threshold_m = 10'000.0) : threshold_m_(threshold_m) {}

    const WorldPosition& position() const { return origin_; }

    bool should_rebase(const WorldPosition& camera) const {
        DVec3 local;
        if (!camera.relative_to(origin_, local)) return true;
        return glm::any(glm::greaterThan(glm::abs(local), DVec3(threshold_m_)));
    }

    /// Rebase when the camera exceeds the configured local-frame radius.
    /// Returns false without changing state for invalid threshold/camera data.
    bool update(const WorldPosition& camera) {
        if (!std::isfinite(threshold_m_) || threshold_m_ <= 0.0) return false;
        if (!camera.is_canonical()) return false;
        if (!should_rebase(camera)) return false;
        origin_ = camera;
        return true;
    }

    bool to_local(const WorldPosition& world, Vec3& local) const {
        return world.relative_float_to(origin_, local);
    }

private:
    WorldPosition origin_{};
    f64 threshold_m_;
};

} // namespace aether
