#pragma once
// AETHER Engine -- deterministic celestial mechanics and surface frames.
//
// This is intentionally not an N-body integrator. It is a stable, analytic
// circular-orbit model: enough for a first star system, seamless surface/orbit
// transitions, and a moon that can be visited without a loading screen. Because
// state is a pure function of time, there is no drift, save/load is trivial, and
// headless tests can assert exact positions.
//
// Everything here is 64-bit. Convert to float only through `LocalFrame` or
// `relative_to_float` at the renderer/physics boundary.

#include <Aether/World/CelestialBody.h>
#include <Aether/World/LocalFrame.h>

#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace aether::world {

inline constexpr f64 kTwoPi = 6.283185307179586476925286766559;

class CelestialSystem {
public:
    CelestialSystem() = default;

    /// Adds a body. Definitions are immutable once added; a duplicate id, an
    /// unknown parent, an impossible orbit, or non-finite values are rejected
    /// with a reason instead of corrupting the tree.
    bool add_body(const CelestialBodyDefinition& definition, std::string* error = nullptr) {
        if (error) error->clear();
        if (definition.id == kInvalidObjectId) {
            if (error) *error = "celestial body id must not be invalid";
            return false;
        }
        if (index_.contains(definition.id)) {
            if (error) *error = "duplicate celestial body id";
            return false;
        }
        if (!std::isfinite(definition.radius_m) || definition.radius_m <= 0.0 ||
            !std::isfinite(definition.relief_m) || definition.relief_m < 0.0 ||
            !aether::is_finite(definition.rotation_axis) ||
            !(glm::length2(definition.rotation_axis) > 0.0) ||
            !std::isfinite(definition.rotation_period_s) ||
            !std::isfinite(definition.axial_tilt_rad) ||
            !std::isfinite(definition.orbit_radius_m) ||
            !std::isfinite(definition.orbit_period_s) ||
            !std::isfinite(definition.orbit_phase_rad) ||
            !std::isfinite(definition.orbit_inclination_rad) ||
            !std::isfinite(definition.atmosphere_height_m)) {
            if (error) *error = "celestial body contains non-finite or negative values";
            return false;
        }
        if (definition.kind == CelestialBodyKind::Star &&
            definition.parent != kInvalidObjectId) {
            if (error) *error = "a star cannot have a parent body";
            return false;
        }
        if (definition.kind == CelestialBodyKind::Moon &&
            definition.parent == kInvalidObjectId) {
            if (error) *error = "a moon requires a parent body";
            return false;
        }

        if (definition.parent != kInvalidObjectId) {
            const auto parent_found = index_.find(definition.parent);
            if (parent_found == index_.end()) {
                if (error) *error = "celestial body parent does not exist";
                return false;
            }
            const CelestialBodyDefinition& parent = bodies_[parent_found->second];
            if (definition.orbit_radius_m < 0.0) {
                if (error) *error = "orbit radius must not be negative";
                return false;
            }
            if (definition.orbit_radius_m > 0.0) {
                if (!(definition.orbit_period_s > 0.0)) {
                    if (error) *error = "an orbiting body needs a positive orbit period";
                    return false;
                }
                if (definition.orbit_radius_m < parent.radius_m + definition.radius_m) {
                    if (error) *error = "orbit intersects the parent body";
                    return false;
                }
            }
        }

        index_.emplace(definition.id, bodies_.size());
        bodies_.push_back(definition);
        return true;
    }

    const CelestialBodyDefinition* body(ObjectId id) const {
        const auto found = index_.find(id);
        return found == index_.end() ? nullptr : &bodies_[found->second];
    }

    std::vector<ObjectId> body_ids() const {
        std::vector<ObjectId> ids;
        ids.reserve(bodies_.size());
        for (const CelestialBodyDefinition& definition : bodies_) ids.push_back(definition.id);
        return ids;
    }

    usize body_count() const { return bodies_.size(); }

    /// Resolves a body's absolute state. Returns nullopt for an unknown body or
    /// non-finite time; a body whose parent chain is malformed.
    std::optional<CelestialBodyState> state(ObjectId id, f64 time_seconds) const {
        if (!std::isfinite(time_seconds)) return std::nullopt;
        return solve(id, time_seconds, 0);
    }

    /// Convenience wrappers that report failure rather than returning a
    /// half-initialized state.
    bool body_position(ObjectId id, f64 time_seconds, DVec3& out_position_m) const {
        const auto resolved = state(id, time_seconds);
        if (!resolved) return false;
        out_position_m = resolved->position_m;
        return true;
    }

    bool body_orientation(ObjectId id, f64 time_seconds, DQuat& out_orientation) const {
        const auto resolved = state(id, time_seconds);
        if (!resolved) return false;
        out_orientation = resolved->orientation;
        return true;
    }

    /// Position of one body relative to another, in double. This is the value a
    /// moon-travel or landing system consumes.
    bool relative_position(ObjectId body_id, ObjectId relative_to, f64 time_seconds,
                           DVec3& out_relative_m) const {
        DVec3 a;
        DVec3 b;
        if (!body_position(body_id, time_seconds, a) ||
            !body_position(relative_to, time_seconds, b)) return false;
        out_relative_m = a - b;
        return true;
    }

    /// Direction from a body toward the system's star. This replaces the
    /// hard-coded sun direction in the renderer.
    bool sun_direction(ObjectId body_id, f64 time_seconds, DVec3& out_direction) const {
        const ObjectId star = star_id();
        if (star == kInvalidObjectId || star == body_id) return false;
        DVec3 body_position_m;
        DVec3 star_position_m;
        if (!body_position(body_id, time_seconds, body_position_m) ||
            !body_position(star, time_seconds, star_position_m)) return false;
        const DVec3 direction = star_position_m - body_position_m;
        const f64 length = glm::length(direction);
        if (!(length > 0.0) || !std::isfinite(length)) return false;
        out_direction = direction / length;
        return true;
    }

    ObjectId star_id() const {
        for (const CelestialBodyDefinition& definition : bodies_) {
            if (definition.kind == CelestialBodyKind::Star) return definition.id;
        }
        return kInvalidObjectId;
    }

    /// World position of a point on a body's reference sphere.
    bool surface_position(ObjectId body_id, const DVec3& surface_direction_body,
                          f64 time_seconds, DVec3& out_world_m) const {
        const auto resolved = state(body_id, time_seconds);
        if (!resolved) return false;
        const f64 direction_length = glm::length(surface_direction_body);
        if (!(direction_length > 0.0) || !std::isfinite(direction_length)) return false;
        const DVec3 local_up = surface_direction_body / direction_length;
        const DVec3 world_up = glm::normalize(resolved->orientation * local_up);
        out_world_m = resolved->position_m + world_up * resolved->radius_m;
        return aether::is_finite(out_world_m);
    }

    /// Builds a local simulation frame at a surface point. Local +Y is the
    /// outward surface normal; the body's spin axis supplies local north.
    bool make_local_frame(ObjectId body_id, const DVec3& surface_direction_body,
                          f64 time_seconds, LocalFrame& out_frame,
                          f64 rebase_threshold_m = 4'000.0) const {
        const auto resolved = state(body_id, time_seconds);
        const CelestialBodyDefinition* definition = body(body_id);
        if (!resolved || definition == nullptr) return false;
        const f64 direction_length = glm::length(surface_direction_body);
        if (!(direction_length > 0.0) || !std::isfinite(direction_length)) return false;
        const DVec3 local_up = surface_direction_body / direction_length;
        const DVec3 world_up = glm::normalize(resolved->orientation * local_up);
        const DVec3 origin_world = resolved->position_m + world_up * resolved->radius_m;

        DVec3 north_hint = resolved->orientation * glm::normalize(definition->rotation_axis);
        if (glm::length2(north_hint - world_up * glm::dot(north_hint, world_up)) < 1e-20) {
            north_hint = resolved->orientation * DVec3(1.0, 0.0, 0.0);
        }

        LocalFrame frame;
        if (!WorldPosition::from_meters(origin_world, frame.origin)) return false;
        frame.orientation = orientation_from_up(world_up, north_hint);
        frame.rebase_threshold_m = rebase_threshold_m;
        if (!frame.valid()) return false;
        out_frame = frame;
        return true;
    }

private:
    std::optional<CelestialBodyState> solve(ObjectId id, f64 time_seconds,
                                            u32 depth) const {
        if (depth > 16) return std::nullopt;
        const auto found = index_.find(id);
        if (found == index_.end()) return std::nullopt;
        const CelestialBodyDefinition& definition = bodies_[found->second];

        DVec3 position(0.0);
        if (definition.parent != kInvalidObjectId) {
            const auto parent = solve(definition.parent, time_seconds, depth + 1);
            if (!parent) return std::nullopt;
            position = parent->position_m + orbit_offset(definition, time_seconds);
        }

        const f64 orbit_angle = orbit_angle_at(definition, time_seconds);
        DQuat orientation{1.0, 0.0, 0.0, 0.0};
        f64 spin_rate = 0.0;
        if (definition.tidally_locked && definition.parent != kInvalidObjectId) {
            // One face toward the parent: the spin matches the orbit angular
            // rate. The 180-degree offset is not needed because the surface
            // direction is authored in body space.
            spin_rate = definition.orbit_period_s > 0.0 ? kTwoPi / definition.orbit_period_s : 0.0;
            // For a +Y spin axis, a body at orbital angle `a` faces the parent
            // when its local +X is rotated by pi - a (the Y-axis spin is
            // clockwise in the orbit plane, hence the subtraction).
            orientation = quat_from_axis_angle(DVec3(0.0, 0.0, 1.0), definition.axial_tilt_rad) *
                          quat_from_axis_angle(definition.rotation_axis, kPi - orbit_angle);
        } else if (definition.rotation_period_s != 0.0) {
            spin_rate = kTwoPi / definition.rotation_period_s;
            const f64 spin_angle = spin_rate * time_seconds;
            orientation = quat_from_axis_angle(DVec3(0.0, 0.0, 1.0), definition.axial_tilt_rad) *
                          quat_from_axis_angle(definition.rotation_axis, spin_angle);
        } else {
            orientation = quat_from_axis_angle(DVec3(0.0, 0.0, 1.0), definition.axial_tilt_rad);
        }
        orientation = glm::normalize(orientation);

        CelestialBodyState state;
        state.id = definition.id;
        state.position_m = position;
        state.orientation = orientation;
        state.spin_axis_world =
            glm::normalize(orientation * glm::normalize(definition.rotation_axis));
        state.angular_velocity_rad_s = state.spin_axis_world * spin_rate;
        state.radius_m = definition.radius_m;
        state.relief_m = definition.relief_m;
        if (!state.valid()) return std::nullopt;
        return state;
    }

    static f64 orbit_angle_at(const CelestialBodyDefinition& definition, f64 time_seconds) {
        if (!(definition.orbit_period_s > 0.0) || definition.orbit_radius_m == 0.0) {
            return definition.orbit_phase_rad;
        }
        return definition.orbit_phase_rad + kTwoPi * time_seconds / definition.orbit_period_s;
    }

    static DVec3 orbit_offset(const CelestialBodyDefinition& definition, f64 time_seconds) {
        if (definition.orbit_radius_m == 0.0) return DVec3(0.0);
        const f64 angle = orbit_angle_at(definition, time_seconds);
        const DVec3 planar(std::cos(angle) * definition.orbit_radius_m, 0.0,
                           std::sin(angle) * definition.orbit_radius_m);
        // Rotate the orbital plane about X so the orbit can be inclined.
        const f64 c = std::cos(definition.orbit_inclination_rad);
        const f64 s = std::sin(definition.orbit_inclination_rad);
        return DVec3(planar.x, planar.y * c - planar.z * s, planar.y * s + planar.z * c);
    }

    std::vector<CelestialBodyDefinition> bodies_;
    std::unordered_map<ObjectId, usize> index_;
};

}  // namespace aether::world
