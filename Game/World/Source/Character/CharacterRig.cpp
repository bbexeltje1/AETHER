#include <Aether/Game/Character/CharacterRig.h>

#include <Aether/Assets/MeshBuilder.h>

#include <algorithm>
#include <cmath>

namespace aether::game {
namespace {
constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kFeetOffset = CharacterDefinition{}.radius + CharacterDefinition{}.half_height;

Quat from_up(const Vec3& direction) {
    const Vec3 to = glm::normalize(direction);
    const Vec3 up(0.0f, 1.0f, 0.0f);
    const f32 d = glm::dot(up, to);
    if (d > 0.9999f) return Quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.9999f) return glm::angleAxis(kPi, Vec3(1.0f, 0.0f, 0.0f));
    const Vec3 axis = glm::normalize(glm::cross(up, to));
    return glm::angleAxis(std::acos(std::clamp(d, -1.0f, 1.0f)), axis);
}

Vec3 basis_point(const Vec3& origin, const Vec3& right, const Vec3& forward,
                 f32 x, f32 y, f32 z) {
    return origin + right * x + Vec3(0.0f, y, 0.0f) + forward * z;
}
} // namespace

bool CharacterRig::initialize(render::SceneRenderer& scene) {
    MeshBuilder cube;
    cube.add_box(Vec3(0.5f), Transform{}, kDefaultMaterial, Vec4(1.0f));
    mesh_ = scene.add_mesh(cube.build());
    return mesh_ != render::kInvalidMesh;
}

void CharacterRig::update(const PhysicsWorld& physics, const CharacterState& state,
                          f32 look_yaw, f32 look_pitch, f32 delta_seconds) {
    if (!is_finite(state.position)) return;  // retain the last valid pose
    const Vec3 velocity = is_finite(state.velocity) ? state.velocity : Vec3(0.0f);
    look_yaw = std::isfinite(look_yaw) ? look_yaw : look_yaw_;
    look_pitch = std::isfinite(look_pitch) ? look_pitch : look_pitch_;
    delta_seconds = std::isfinite(delta_seconds)
        ? std::clamp(delta_seconds, 0.0f, 0.25f) : 0.0f;
    Vec3 horizontal(velocity.x, 0.0f, velocity.z);
    f32 speed = glm::length(horizontal);
    if (!std::isfinite(speed)) {
        horizontal = Vec3(0.0f);
        speed = 0.0f;
    }
    if (speed > 0.12f) {
        const f32 target_yaw = std::atan2(horizontal.x, horizontal.z);
        f32 difference = std::remainder(target_yaw - body_yaw_, 2.0f * kPi);
        body_yaw_ += difference * (1.0f - std::exp(-delta_seconds * 10.0f));
    } else if (std::abs(std::remainder(look_yaw - body_yaw_, 2.0f * kPi)) > 0.8f) {
        f32 difference = std::remainder(look_yaw - body_yaw_, 2.0f * kPi);
        body_yaw_ += difference * (1.0f - std::exp(-delta_seconds * 2.0f));
    }
    look_yaw_ = look_yaw;
    look_pitch_ = std::clamp(look_pitch, -1.40f, 1.25f);
    const f32 stride = std::clamp(speed / 3.5f, 0.0f, 1.35f);
    if (speed > 0.12f) gait_phase_ += delta_seconds * (5.5f + stride * 4.0f);
    const f32 swing = std::sin(gait_phase_) * 0.34f * stride;
    const f32 opposite_swing = -swing;
    const f32 bounce = state.grounded && speed > 0.12f
        ? std::abs(std::sin(gait_phase_ * 2.0f)) * 0.025f : 0.0f;

    const Vec3 feet(state.position.x, state.position.y - kFeetOffset, state.position.z);
    const f32 c = std::cos(body_yaw_);
    const f32 s = std::sin(body_yaw_);
    const Vec3 right(c, 0.0f, -s);
    const Vec3 forward(s, 0.0f, c);
    const Quat body_rotation = glm::angleAxis(body_yaw_, Vec3(0.0f, 1.0f, 0.0f));
    const f32 torso_turn = std::clamp(std::remainder(look_yaw_ - body_yaw_, 2.0f * kPi),
                                      -0.48f, 0.48f);
    const Quat torso_rotation = glm::angleAxis(torso_turn * 0.55f, Vec3(0.0f, 1.0f, 0.0f)) *
        glm::angleAxis(std::clamp(-velocity.y * 0.025f, -0.20f, 0.20f),
                       Vec3(1.0f, 0.0f, 0.0f));
    const Vec4 suit(0.68f, 0.57f, 0.39f, 1.0f);
    const Vec4 dark(0.17f, 0.19f, 0.21f, 1.0f);
    const Vec4 gloves(0.30f, 0.31f, 0.29f, 1.0f);
    const Vec4 helmet(0.88f, 0.84f, 0.72f, 1.0f);

    const auto box = [&](usize index, const Vec3& position, const Vec3& dimensions,
                         const Quat& rotation, const Vec4& tint) {
        pose_[index] = PartPose{position, glm::normalize(rotation), dimensions, tint};
    };
    const auto segment = [&](usize index, const Vec3& a, const Vec3& b, f32 width,
                             f32 depth, const Quat& parent_rotation, const Vec4& tint) {
        const Vec3 delta = b - a;
        const f32 length = glm::length(delta);
        box(index, (a + b) * 0.5f, Vec3(width, std::max(0.05f, length), depth),
            glm::normalize(parent_rotation * from_up(delta)), tint);
    };

    const f32 body_bob = bounce + (!state.grounded ? -0.045f : 0.0f);
    box(0, feet + Vec3(0.0f, 1.30f + body_bob, 0.0f), Vec3(0.50f, 0.70f, 0.30f),
        body_rotation * torso_rotation, suit);
    box(1, feet + Vec3(0.0f, 0.88f + body_bob, 0.0f), Vec3(0.40f, 0.24f, 0.28f),
        body_rotation, dark);

    const Quat head_rotation = body_rotation *
        glm::angleAxis(std::clamp(std::remainder(look_yaw_ - body_yaw_, 2.0f * kPi),
                                  -1.15f, 1.15f), Vec3(0.0f, 1.0f, 0.0f)) *
        glm::angleAxis(-look_pitch_, Vec3(1.0f, 0.0f, 0.0f));
    box(2, feet + Vec3(0.0f, 1.86f + body_bob, 0.0f), Vec3(0.34f, 0.34f, 0.32f),
        head_rotation, helmet);

    for (i32 side : {-1, 1}) {
        const usize arm_index = side < 0 ? 3 : 5;
        const usize forearm_index = side < 0 ? 4 : 6;
        const f32 arm_swing = (side < 0 ? swing : opposite_swing) * 0.55f;
        const Vec3 shoulder = basis_point(feet, right, forward, side * 0.32f,
                                           1.56f + body_bob, 0.0f);
        const Vec3 elbow = basis_point(feet, right, forward, side * 0.40f,
                                        1.20f + body_bob, arm_swing * 0.65f);
        const Vec3 wrist = basis_point(feet, right, forward, side * 0.42f,
                                        0.92f + body_bob, arm_swing);
        segment(arm_index, shoulder, elbow, 0.20f, 0.20f, body_rotation, suit);
        segment(forearm_index, elbow, wrist, 0.16f, 0.16f, body_rotation, gloves);

        const f32 leg_swing = side < 0 ? swing : opposite_swing;
        const f32 target_x = side * 0.14f;
        const f32 target_z = leg_swing * 0.58f;
        Vec3 foot_target = basis_point(feet, right, forward, target_x, 0.0f,
                                       target_z + (state.grounded ? 0.0f : 0.04f));
        Vec3 foot_normal(0.0f, 1.0f, 0.0f);
        if (state.grounded) {
            Ray ground_ray{foot_target + Vec3(0.0f, 0.55f, 0.0f), Vec3(0.0f, -1.0f, 0.0f)};
            const RaycastHit ground = physics.raycast_all(ground_ray, 1.15f);
            if (ground.hit) {
                foot_target.y = ground.position.y + 0.06f;
                foot_normal = ground.normal;
            } else {
                foot_target.y = feet.y;
            }
        } else {
            foot_target.y = feet.y + 0.08f + std::max(0.0f, velocity.y * 0.025f);
        }

        const Vec3 hip = basis_point(feet, right, forward, side * 0.13f,
                                     0.82f + body_bob, 0.0f);
        Vec3 ankle = foot_target + Vec3(0.0f, 0.10f, 0.0f);
        constexpr f32 upper_length = 0.46f;
        constexpr f32 lower_length = 0.43f;
        Vec3 hip_to_ankle = ankle - hip;
        f32 hip_ankle_distance = glm::length(hip_to_ankle);
        if (hip_ankle_distance < 1e-4f) {
            hip_to_ankle = Vec3(0.0f, -1.0f, 0.0f);
            hip_ankle_distance = 1.0f;
        }
        const f32 solved_distance = std::clamp(hip_ankle_distance,
            std::abs(upper_length - lower_length) + 0.01f,
            upper_length + lower_length - 0.01f);
        const Vec3 leg_direction = hip_to_ankle / hip_ankle_distance;
        ankle = hip + leg_direction * solved_distance;
        foot_target = ankle - Vec3(0.0f, 0.10f, 0.0f);
        const f32 along = (upper_length * upper_length - lower_length * lower_length +
                           solved_distance * solved_distance) / (2.0f * solved_distance);
        const f32 perpendicular = std::sqrt(std::max(0.0f,
            upper_length * upper_length - along * along));
        const Vec3 bend_direction = glm::normalize(forward -
            leg_direction * glm::dot(forward, leg_direction));
        const Vec3 knee = hip + leg_direction * along + bend_direction * perpendicular;
        segment(side < 0 ? 7 : 9, hip, knee, 0.22f, 0.23f, body_rotation, dark);
        segment(side < 0 ? 8 : 10, knee, ankle, 0.19f, 0.20f, body_rotation, suit);
        const Vec3 local_foot_normal = glm::inverse(body_rotation) * foot_normal;
        const Quat boot_rotation = body_rotation * from_up(local_foot_normal);
        box(side < 0 ? 11 : 12, foot_target + forward * 0.07f + Vec3(0.0f, 0.045f, 0.0f),
            Vec3(0.28f, 0.12f, 0.40f), boot_rotation, dark);
    }

    // Convert the generated world-space targets into a fixed parented skeleton.
    // Each frame's LocalToModel pass is a bounded topological walk over 13 parts.
    root_position_ = feet;
    root_rotation_ = body_rotation;
    const std::array<PartPose, kPartCount> world_pose = pose_;
    for (usize i = 0; i < pose_.size(); ++i) {
        const i32 parent = parent_[i];
        const Vec3 parent_position = parent < 0 ? root_position_ : world_pose[parent].position;
        const Quat parent_rotation = parent < 0 ? root_rotation_ : world_pose[parent].rotation;
        const Quat inverse_parent = glm::inverse(parent_rotation);
        pose_[i] = PartPose{
            inverse_parent * (world_pose[i].position - parent_position),
            glm::normalize(inverse_parent * world_pose[i].rotation),
            world_pose[i].scale,
            world_pose[i].tint};
    }
}

void CharacterRig::append_instances(std::vector<render::SceneInstance>& out,
                                    bool first_person) const {
    if (!initialized()) return;
    std::array<Transform, kPartCount> model{};
    for (usize i = 0; i < pose_.size(); ++i) {
        const PartPose& local = pose_[i];
        const i32 parent = parent_[i];
        if (parent < 0) {
            model[i].position = root_position_ + root_rotation_ * local.position;
            model[i].rotation = glm::normalize(root_rotation_ * local.rotation);
        } else {
            model[i].position = model[parent].position + model[parent].rotation * local.position;
            model[i].rotation = glm::normalize(model[parent].rotation * local.rotation);
        }
        model[i].scale = local.scale;
    }
    for (usize i = 0; i < pose_.size(); ++i) {
        render::SceneInstance instance;
        instance.mesh = mesh_;
        instance.transform = model[i];
        instance.tint = pose_[i].tint;
        instance.casts_shadow = true;
        if (first_person && i == 2) {
            instance.visible = false;
            instance.casts_shadow = true;
        }
        out.push_back(instance);
    }
}

} // namespace aether::game
