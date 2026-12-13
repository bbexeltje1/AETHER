#pragma once

#include <Aether/Game/Character/PlayerVehicleInteraction.h>
#include <Aether/Renderer/SceneRenderer.h>

#include <array>
#include <vector>

namespace aether::game {

/// Compact rigid-limb humanoid. The fixed-size pose is intentionally compatible
/// with the current CPU renderer; it can later be replaced by an ozz skeleton
/// without changing the physics or camera facade.
class CharacterRig {
public:
    static constexpr usize kPartCount = 13;

    bool initialize(render::SceneRenderer& scene);
    void update(const PhysicsWorld& physics, const CharacterState& state,
                f32 look_yaw, f32 look_pitch, f32 delta_seconds);
    void append_instances(std::vector<render::SceneInstance>& out,
                          bool first_person) const;
    bool initialized() const { return mesh_ != render::kInvalidMesh; }

private:
    struct PartPose {
        Vec3 position{0.0f};
        Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        Vec3 scale{1.0f};
        Vec4 tint{1.0f};
    };

    render::MeshHandle mesh_ = render::kInvalidMesh;
    std::array<PartPose, kPartCount> pose_{}; // local bone transforms; scale is per mesh part
    std::array<i32, kPartCount> parent_{{-1, -1, 0, -1, 3, -1, 5, -1, 7, -1, 9, 8, 10}};
    Vec3 root_position_{0.0f};
    Quat root_rotation_{1.0f, 0.0f, 0.0f, 0.0f};
    f32 gait_phase_ = 0.0f;
    f32 body_yaw_ = 0.0f;
    f32 look_yaw_ = 0.0f;
    f32 look_pitch_ = 0.0f;
};

} // namespace aether::game
