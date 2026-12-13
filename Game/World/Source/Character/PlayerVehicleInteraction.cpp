#include <Aether/Game/Character/PlayerVehicleInteraction.h>

#include <algorithm>
#include <cmath>

namespace aether::game {

PlayerVehicleInteraction::PlayerVehicleInteraction(PhysicsWorld& physics,
        const CharacterDefinition& definition, BodyId vehicle, f32 enter_radius)
    : physics_(physics), vehicle_(vehicle),
      enter_radius_(std::isfinite(enter_radius) ? std::max(0.5f, enter_radius) : 3.5f),
      character_ground_clearance_(definition.radius + definition.half_height + 0.05f) {
    if (!physics_.is_valid(vehicle_)) return;
    character_ = physics_.create_character(definition);
}

PlayerVehicleInteraction::~PlayerVehicleInteraction() {
    if (character_ != kInvalidCharacterId) physics_.destroy_character(character_);
}

bool PlayerVehicleInteraction::valid() const {
    return character_ != kInvalidCharacterId && physics_.is_valid(vehicle_);
}

CharacterState PlayerVehicleInteraction::character_state() const {
    return physics_.get_character_state(character_);
}

bool PlayerVehicleInteraction::can_enter() const {
    if (!valid() || mode_ != PlayerControlMode::OnFoot) return false;
    const Vec3 player = physics_.get_character_state(character_).position;
    const Vec3 vehicle = physics_.get_transform(vehicle_).position;
    return glm::distance(player, vehicle) <= enter_radius_;
}

bool PlayerVehicleInteraction::interact() {
    if (!valid()) return false;
    if (mode_ == PlayerControlMode::OnFoot) {
        if (!can_enter()) return false;
        mode_ = PlayerControlMode::Vehicle;
        return true;
    }
    return try_exit();
}

bool PlayerVehicleInteraction::move_on_foot(const Vec3& horizontal_velocity,
                                             f32 delta_seconds, bool jump) {
    return move_on_foot(horizontal_velocity, delta_seconds, false, jump);
}

bool PlayerVehicleInteraction::move_on_foot(const Vec3& horizontal_velocity,
                                             f32 delta_seconds, bool sprint, bool jump) {
    if (!valid() || mode_ != PlayerControlMode::OnFoot) return false;
    CharacterMovementInput input;
    input.desired_horizontal_velocity = horizontal_velocity;
    input.sprint = sprint;
    input.jump = jump;
    return physics_.move_character(character_, input, delta_seconds);
}

Vec3 PlayerVehicleInteraction::interpolated_position(f32 alpha) const {
    return physics_.get_interpolated_character_position(character_, alpha);
}

bool PlayerVehicleInteraction::try_exit() {
    const Transform vehicle_transform = physics_.get_transform(vehicle_);
    const Vec3 right = glm::normalize(vehicle_transform.rotation * Vec3(1.0f, 0.0f, 0.0f));
    const Vec3 forward = glm::normalize(vehicle_transform.rotation * Vec3(0.0f, 0.0f, 1.0f));
    const f32 side_exit_distance = enter_radius_ + 1.0f;
    const f32 front_exit_distance = enter_radius_ + 1.5f;
    const Vec3 horizontal_exit = vehicle_transform.position + right * side_exit_distance;
    const Vec3 candidates[] = {horizontal_exit,
                               vehicle_transform.position - right * side_exit_distance,
                               vehicle_transform.position - forward * front_exit_distance,
                               vehicle_transform.position + forward * front_exit_distance};
    for (const Vec3& candidate : candidates) {
        const Ray ray{candidate + Vec3(0.0f, 5.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f)};
        const RaycastHit ground = physics_.raycast_all(ray, 15.0f, vehicle_);
        if (!ground.hit) continue;
        Vec3 foot_position = candidate;
        foot_position.y = ground.position.y + character_ground_clearance_;
        physics_.set_character_position(character_, foot_position);
        mode_ = PlayerControlMode::OnFoot;
        return true;
    }
    return false;
}

} // namespace aether::game
