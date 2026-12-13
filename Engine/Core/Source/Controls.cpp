#include <Aether/Core/Controls.h>

#include <algorithm>
#include <cmath>

namespace aether {

Vec3 ViewAngles::forward() const {
    return Vec3(std::sin(yaw), 0.0f, std::cos(yaw));
}

Vec3 ViewAngles::look_direction() const {
    const f32 cos_pitch = std::cos(pitch);
    return Vec3(std::sin(yaw) * cos_pitch, std::sin(pitch), std::cos(yaw) * cos_pitch);
}

Vec3 ViewAngles::right() const {
    // forward x up, written out. See the header for why this is not (cos, 0, -sin).
    return Vec3(std::cos(yaw), 0.0f, -std::sin(yaw)) * -1.0f;
}

ViewAngles::Basis ViewAngles::planar_basis() const {
    Basis basis;
    basis.forward = forward();
    basis.right = right();
    return basis;
}

void ViewAngles::look(f32 delta_yaw, f32 delta_pitch, f32 pitch_min, f32 pitch_max) {
    yaw += delta_yaw;
    pitch = std::clamp(pitch + delta_pitch, pitch_min, pitch_max);
    // Keep yaw bounded so it cannot lose precision over a long session.
    constexpr f32 kTwoPi = 6.283185307179586f;
    if (yaw > kTwoPi || yaw < -kTwoPi) {
        yaw = std::fmod(yaw, kTwoPi);
    }
}

Vec3 MoveInput::to_world(const ViewAngles& view) const {
    const ViewAngles::Basis basis = view.planar_basis();
    Vec3 direction = basis.right * lateral + basis.forward * forward;
    const f32 length_squared = glm::dot(direction, direction);
    if (length_squared <= 1e-12f) return Vec3(0.0f);
    return direction * (1.0f / std::sqrt(length_squared));
}

bool MoveInput::idle() const {
    return std::abs(lateral) < 1e-6f && std::abs(forward) < 1e-6f;
}

bool SteeringHint::idle() const {
    return std::abs(throttle) < 1e-6f && std::abs(steering) < 1e-6f;
}

SteeringHint steering_from_move(const Vec3& desired_world_direction,
                                const Vec3& heading_forward,
                                const Vec3& driver_right,
                                f32 brake_deadzone) {
    SteeringHint hint;
    const f32 heading_length_squared = glm::dot(heading_forward, heading_forward);
    if (heading_length_squared <= 1e-12f) return hint;

    const Vec3 heading = heading_forward * (1.0f / std::sqrt(heading_length_squared));

    // The player's right-hand side, projected onto the ground plane and
    // normalised. This is what "steer right" means: it has to match what moving
    // the camera right does, not which side of the chassis is +X.
    Vec3 right(driver_right.x, 0.0f, driver_right.z);
    const f32 right_length = glm::length(right);
    if (right_length <= 1e-6f) {
        // No usable driver frame: fall back to the vehicle's own right-hand side
        // so the function stays total instead of failing to steer.
        right = glm::cross(heading, Vec3(0.0f, 1.0f, 0.0f));
    } else {
        right = right * (1.0f / right_length);
    }

    const Vec3 planar(desired_world_direction.x, 0.0f, desired_world_direction.z);
    const f32 magnitude = glm::length(planar);
    if (magnitude <= brake_deadzone) {
        // Standing still with no input: hold the vehicle rather than let it creep.
        hint.brake = 0.25f;
        return hint;
    }

    const Vec3 direction = planar * (1.0f / magnitude);
    hint.throttle = glm::dot(direction, heading);
    hint.steering = glm::dot(direction, right);

    // Steering authority should not vanish when reversing, but the wheel sign has
    // to flip: driving backwards and turning the wheel right still turns the
    // vehicle's nose to the player's right.
    //
    // The epsilon matters. A request that is exactly sideways has zero throttle,
    // and floating-point noise makes that dot product land a hair above or below
    // zero. Testing against 0.0f then flips the steering sign at random, which
    // reads as the vehicle suddenly turning the wrong way. Only a real reverse
    // request mirrors the wheel.
    constexpr f32 kReverseThreshold = 1e-3f;
    if (hint.throttle < -kReverseThreshold) hint.steering = -hint.steering;

    hint.throttle = std::clamp(hint.throttle, -1.0f, 1.0f);
    hint.steering = std::clamp(hint.steering, -1.0f, 1.0f);
    return hint;
}

f32 slope_ahead(f32 centre_height, f32 ahead_height, f32 probe_distance_m) {
    if (probe_distance_m <= 1e-6f) return 0.0f;
    return std::atan2(ahead_height - centre_height, probe_distance_m);
}

} // namespace aether
