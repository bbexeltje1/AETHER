#pragma once

#include <Aether/Physics/PhysicsWorld.h>

namespace aether::game {

enum class CharacterCameraMode : u8 { FirstPerson, ThirdPerson };

/// Single first-/third-person camera controller with collision-aware orbit.
class CharacterCamera {
public:
    aether::CameraParams update(const PhysicsWorld& physics, const Vec3& actor_position,
                                CharacterCameraMode mode, f32 yaw, f32 pitch,
                                f32 delta_seconds, f32 field_of_view,
                                BodyId ignore = kInvalidBodyId,
                                BodyId ignore_second = kInvalidBodyId,
                                bool vehicle = false);
    void reset() {
        initialized_ = false;
        actor_position_initialized_ = false;
    }

private:
    Vec3 smoothed_position_{0.0f};
    Vec3 last_actor_position_{0.0f};
    CharacterCameraMode last_mode_ = CharacterCameraMode::ThirdPerson;
    bool mode_initialized_ = false;
    bool initialized_ = false;
    bool actor_position_initialized_ = false;
};

} // namespace aether::game
