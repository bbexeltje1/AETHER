#pragma once

#include <Aether/Physics/PhysicsWorld.h>

namespace aether::game {

enum class PlayerControlMode : u8 { OnFoot, Vehicle };

/// Owns the on-foot Jolt virtual character and provides the enter/exit state
/// transition for one usable vehicle. Vehicle driving remains with the vehicle
/// controller; this class only routes who currently owns player input.
class PlayerVehicleInteraction {
public:
    PlayerVehicleInteraction(PhysicsWorld& physics, const CharacterDefinition& definition,
                              BodyId vehicle, f32 enter_radius = 3.5f);
    ~PlayerVehicleInteraction();
    PlayerVehicleInteraction(const PlayerVehicleInteraction&) = delete;
    PlayerVehicleInteraction& operator=(const PlayerVehicleInteraction&) = delete;

    bool valid() const;
    PlayerControlMode mode() const { return mode_; }
    CharacterId character() const { return character_; }
    bool can_enter() const;
    bool interact(); ///< Enter if near the vehicle; otherwise exit if currently driving.
    bool move_on_foot(const Vec3& horizontal_velocity, f32 delta_seconds, bool jump = false);
    bool move_on_foot(const Vec3& horizontal_velocity, f32 delta_seconds,
                      bool sprint, bool jump);
    CharacterState character_state() const;
    Vec3 interpolated_position(f32 alpha) const;

private:
    bool try_exit();

    PhysicsWorld& physics_;
    BodyId vehicle_ = kInvalidBodyId;
    CharacterId character_ = kInvalidCharacterId;
    f32 enter_radius_ = 3.5f;
    f32 character_ground_clearance_ = 1.25f;
    PlayerControlMode mode_ = PlayerControlMode::OnFoot;
};

} // namespace aether::game
