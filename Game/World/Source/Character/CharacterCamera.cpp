#include <Aether/Game/Character/CharacterCamera.h>

#include <algorithm>
#include <cmath>

namespace aether::game {

CameraParams CharacterCamera::update(const PhysicsWorld& physics, const Vec3& actor_position,
                                     CharacterCameraMode mode, f32 yaw, f32 pitch,
                                     f32 delta_seconds, f32 field_of_view, BodyId ignore,
                                     BodyId ignore_second, bool vehicle) {
    if (!is_finite(actor_position)) {
        reset();
        mode_initialized_ = false;
        return CameraParams{};
    }
    if (!std::isfinite(yaw)) yaw = 0.0f;
    if (!std::isfinite(pitch)) pitch = 0.0f;
    if (!std::isfinite(delta_seconds)) delta_seconds = 0.0f;
    delta_seconds = std::max(0.0f, delta_seconds);
    field_of_view = std::isfinite(field_of_view)
        ? std::clamp(field_of_view, 10.0f, 120.0f) : 70.0f;
    // Keep ordinary chase motion smooth, but never interpolate across a world
    // teleport or respawn as though it were a single continuous physics step.
    if (actor_position_initialized_) {
        const Vec3 actor_delta = actor_position - last_actor_position_;
        if (!is_finite(actor_delta) || glm::dot(actor_delta, actor_delta) > 64.0f)
            initialized_ = false;
    }
    last_actor_position_ = actor_position;
    actor_position_initialized_ = true;
    if (!mode_initialized_ || last_mode_ != mode) {
        initialized_ = false;
        last_mode_ = mode;
        mode_initialized_ = true;
    }
    pitch = std::clamp(pitch, -1.40f, 1.25f);
    const Vec3 forward = glm::normalize(Vec3(std::sin(yaw) * std::cos(pitch),
                                              std::sin(pitch),
                                              std::cos(yaw) * std::cos(pitch)));
    const f32 eye_height = mode == CharacterCameraMode::FirstPerson
        ? (vehicle ? 1.05f : 1.48f) : (vehicle ? 1.05f : 0.96f);
    const Vec3 pivot = actor_position + Vec3(0.0f, eye_height, 0.0f);
    CameraParams camera;
    camera.vertical_fov_degrees = field_of_view;
    if (mode == CharacterCameraMode::FirstPerson) {
        // Keep the near head/body geometry ahead of the eye point when the
        // player looks down, rather than placing the camera just in front of it.
        camera.position = pivot - forward * 0.18f;
        camera.target = camera.position + forward * 30.0f;
        smoothed_position_ = camera.position;
        initialized_ = true;
        return camera;
    }

    const f32 distance = vehicle ? 11.0f : 5.5f;
    const f32 lift = vehicle ? 4.0f : 1.05f;
    const Vec3 desired = pivot - forward * distance + Vec3(0.0f, lift, 0.0f);
    const Vec3 displacement = desired - pivot;
    const RaycastHit obstruction = physics.sweep_sphere(pivot, 0.22f, displacement,
                                                        ignore, ignore_second);
    Vec3 collision_limited = desired;
    if (obstruction.hit) {
        const f32 safe_fraction = std::max(0.0f, obstruction.fraction - 0.025f);
        collision_limited = pivot + displacement * safe_fraction;
    }
    if (!initialized_) {
        smoothed_position_ = collision_limited;
        initialized_ = true;
    } else {
        const f32 blend = 1.0f - std::exp(-std::max(0.0f, delta_seconds) * 12.0f);
        smoothed_position_ = glm::mix(smoothed_position_, collision_limited, blend);
        // Recheck after smoothing so the camera cannot ease through a nearby wall.
        const Vec3 smoothed_displacement = smoothed_position_ - pivot;
        const RaycastHit smoothed_obstruction = physics.sweep_sphere(
            pivot, 0.22f, smoothed_displacement, ignore, ignore_second);
        if (smoothed_obstruction.hit) {
            smoothed_position_ = pivot + smoothed_displacement *
                std::max(0.0f, smoothed_obstruction.fraction - 0.025f);
        }
    }
    camera.position = smoothed_position_;
    camera.target = pivot;
    return camera;
}

} // namespace aether::game
