#pragma once
// AETHER Engine -- a walking player on a planet surface, backed by Jolt.
//
// Why this exists
// ---------------
// Jolt is float-based and Terra is 6 371 km in radius, so a character cannot be
// simulated directly in body-local coordinates: float32 has roughly 0.5 m of
// precision out there, which is coarser than the character itself. The approach
// here is the standard one for planetary games:
//
//   * keep the authoritative position in float64 body-local metres;
//   * build a small heightfield -- a few tens of metres -- centred on the player,
//     sampled from the same terrain that generates the drawn mesh;
//   * run the Jolt character in that heightfield's small local frame, where float32
//     is precise to well under a millimetre;
//   * map the result straight back out to float64.
//
// The field is rebuilt when the player walks far enough from its centre, which is a
// few times a minute rather than every frame.
//
// The Jolt bodies live in a *bubble*: a dedicated `PhysicsWorld` whose axes are the
// surface frame at the field centre (X east, Y up, Z north), not the planet's axes.
// That is what lets the heightfield stay axis-aligned - a Jolt heightfield cannot be
// placed at an arbitrary orientation on a left-handed surface frame - and it also
// means the only bodies in that world exist for walking. The app recreates the bubble
// when the player is teleported far away.
//
// This unit owns the coupling between `PlanetCollisionField`, `PlanetWalker` and
// Jolt. It deliberately knows nothing about cameras or input; `PlanetWalkerCamera`
// consumes the pose this produces.

#include <Aether/Core/Math.h>
#include <Aether/Physics/PhysicsWorld.h>
#include <Aether/World/PlanetCollisionField.h>
#include <Aether/World/PlanetGravity.h>
#include <Aether/World/PlanetTerrain.h>
#include <Aether/World/PlanetWalker.h>

#include <cmath>
#include <limits>
#include <vector>

namespace aether::world {

struct PlanetWalkerRigSettings {
    PlanetCollisionFieldSettings field;
    PlanetWalkerSettings walker;
    /// Surface gravity used to derive the body's gravitational parameter, m/s^2.
    f64 surface_gravity_m_s2 = 9.81;
    /// The player is re-centred once they get this far out, as a fraction of the
    /// field's half-width. 1.0 would mean standing on the outermost sample, where
    /// the heightfield has run out, so this stays well inside it.
    f64 recentre_edge_fraction = 0.5;
};

/// A walking player bound to a terrain and a Jolt world.
///
/// The app owns the `PhysicsWorld` and steps it; this unit only creates and moves
/// the character inside it.
class PlanetWalkerRig {
public:
    PlanetWalkerRig() = default;
    PlanetWalkerRig(const PlanetWalkerRig&) = delete;
    PlanetWalkerRig& operator=(const PlanetWalkerRig&) = delete;

    ~PlanetWalkerRig() = default;

    /// Binds the rig to a terrain. `feet_body_m` is the starting feet position in
    /// body-local metres and should be at or near the surface.
    bool initialize(const PlanetTerrain& terrain, const DVec3& feet_body_m, PhysicsWorld& physics,
                    const PlanetWalkerRigSettings& settings = {}) {
        release();
        if (!terrain.valid()) return false;
        if (!std::isfinite(feet_body_m.x) || !std::isfinite(feet_body_m.y) ||
            !std::isfinite(feet_body_m.z)) {
            return false;
        }
        const f64 length = glm::length(feet_body_m);
        if (!(length > 1e-9)) return false;

        terrain_ = &terrain;
        physics_ = &physics;
        settings_ = settings;
        radius_m_ = terrain.settings().radius_m;
        mu_m3_s2_ = gravity_parameter(settings_.surface_gravity_m_s2, radius_m_);
        if (!(mu_m3_s2_ > 0.0)) return false;

        position_body_m_ = feet_body_m;
        velocity_body_m_s_ = DVec3(0.0);
        grounded_ = false;

        if (!rebuild_field(feet_body_m)) return false;

        CharacterDefinition definition;
        definition.radius = static_cast<f32>(settings_.walker.capsule_radius_m);
        definition.half_height = static_cast<f32>(settings_.walker.capsule_half_height_m);
        definition.max_slope_degrees = static_cast<f32>(settings_.walker.max_slope_degrees);
        definition.max_speed = static_cast<f32>(settings_.walker.walk_speed_m_s *
                                               std::max(1.0, settings_.walker.sprint_multiplier));
        // The launch speed comes from this body's own gravity, so the same jump
        // input clears the same height on Terra and on Luna.
        definition.jump_speed = static_cast<f32>(jump_launch_speed(
            settings_.walker.jump_height_m, gravity_acceleration(radius_m_, mu_m3_s2_)));
        definition.step_height = static_cast<f32>(settings_.walker.step_height_m);
        definition.position = to_field_local(centre_for(position_body_m_));
        character_ = physics.create_character(definition);
        if (character_ == kInvalidCharacterId) {
            release();
            return false;
        }
        initialized_ = true;
        return true;
    }

    /// Destroys the character and heightfield this rig created.
    void release() {
        if (physics_ != nullptr) {
            if (character_ != kInvalidCharacterId) physics_->destroy_character(character_);
            if (field_body_ != kInvalidBodyId) physics_->destroy_body(field_body_);
        }
        character_ = kInvalidCharacterId;
        field_body_ = kInvalidBodyId;
        physics_ = nullptr;
        terrain_ = nullptr;
        initialized_ = false;
        field_ = PlanetCollisionField{};
        position_body_m_ = DVec3(0.0);
        velocity_body_m_s_ = DVec3(0.0);
        grounded_ = false;
    }

    /// Advances the walker by one frame.
    ///
    /// `forward_world` is the look direction in body-local space; `forward_input`
    /// and `right_input` are in [-1, 1]. Movement is projected onto the surface, so
    /// looking at the ground does not walk into it.
    bool step(const DVec3& forward_world, f64 forward_input, f64 right_input, f64 delta_seconds,
              bool jump, bool sprint) {
        if (!initialized_ || physics_ == nullptr) return false;
        if (!std::isfinite(delta_seconds) || !(delta_seconds > 0.0)) return false;
        // A long frame delta would tunnel the character through the terrain, so the
        // step is split. The cap also bounds how much work one frame can do.
        constexpr f64 kMaxSubstep = 1.0 / 60.0;
        f64 remaining = std::min(delta_seconds, 0.5);
        bool consumed_jump = false;
        while (remaining > 1e-9) {
            const f64 dt = std::min(kMaxSubstep, remaining);
            remaining -= dt;
            const bool jump_now = jump && !consumed_jump;
            if (!substep(forward_world, forward_input, right_input, dt, jump_now, sprint)) {
                return false;
            }
            consumed_jump = consumed_jump || jump_now;
        }
        return true;
    }

    /// Where the player's feet are, in body-local metres.
    DVec3 feet_body_m() const { return position_body_m_; }
    /// Velocity in body-local metres per second.
    DVec3 velocity_body_m_s() const { return velocity_body_m_s_; }
    /// Radial direction at the player: local up.
    DVec3 up() const { return up_at(position_body_m_); }
    f64 radius_m() const { return radius_m_; }
    f64 mu_m3_s2() const { return mu_m3_s2_; }
    /// Height of the feet above the body datum, metres.
    f64 altitude_m() const { return glm::length(position_body_m_) - radius_m_; }
    bool grounded() const { return grounded_; }
    bool valid() const { return initialized_; }
    const PlanetCollisionField& field() const { return field_; }

    /// The walking frame at the current position, for camera and HUD use.
    PlanetWalkerFrame frame() const {
        return make_planet_walker_frame(position_body_m_, radius_m_, mu_m3_s2_, altitude_m());
    }

    /// Teleports the player and rebuilds the collision field around the new spot.
    bool teleport(const DVec3& feet_body_m) {
        if (!initialized_ || terrain_ == nullptr || physics_ == nullptr) return false;
        const f64 length = glm::length(feet_body_m);
        if (!(length > 1e-9) || !std::isfinite(length)) return false;
        position_body_m_ = feet_body_m;
        velocity_body_m_s_ = DVec3(0.0);
        grounded_ = false;
        if (!rebuild_field(feet_body_m)) return false;
        physics_->set_character_position(character_, to_field_local(centre_for(feet_body_m)));
        return true;
    }

private:
    static DVec3 up_at(const DVec3& position_body_m) {
        const f64 length = glm::length(position_body_m);
        if (!(length > 1e-9)) return DVec3(0.0, 0.0, 1.0);
        return position_body_m / length;
    }

    /// The capsule's centre sits half a capsule above the feet.
    DVec3 centre_for(const DVec3& feet_body_m) const {
        const f64 offset =
            settings_.walker.capsule_radius_m + settings_.walker.capsule_half_height_m;
        return feet_body_m + up_at(feet_body_m) * offset;
    }

    /// Body-local -> heightfield-local.
    ///
    /// Local Y is the altitude above the body datum, and local X/Z are offsets along
    /// the surface frame. The origin is the datum point under the grid centre, so
    /// every local coordinate stays within tens of metres of it - which is the whole
    /// point of doing this in the first place.
    ///
    /// Do not subtract the field's minimum altitude here. `make_planet_heightfield_mesh`
    /// already folds it in: it stores `(h - min_altitude) / vertical_scale` as the
    /// heights and puts `min_altitude` in the body's origin, so the collider surface
    /// comes out at the true altitude. Subtracting it a second time buries the
    /// collider below the character, which does not crash or warn - the character
    /// simply falls through the world.
    Vec3 to_field_local(const DVec3& body_m) const {
        return Vec3(static_cast<f32>(glm::dot(body_m - field_origin_body_m_, field_.frame.east)),
                    static_cast<f32>(glm::dot(body_m - field_origin_body_m_, field_.frame.up)),
                    static_cast<f32>(glm::dot(body_m - field_origin_body_m_, field_.frame.north)));
    }

    /// Heightfield-local -> body-local. Inverse of `to_field_local`.
    DVec3 to_body(const Vec3& local) const {
        return field_origin_body_m_ + field_.frame.east * static_cast<f64>(local.x) +
               field_.frame.up * static_cast<f64>(local.y) +
               field_.frame.north * static_cast<f64>(local.z);
    }

    bool rebuild_field(const DVec3& centre_body_m) {
        field_ = build_planet_collision_field(*terrain_, up_at(centre_body_m), settings_.field);
        if (!field_.valid || field_.heights.empty()) return false;
        // The collision body's origin: the datum point under the grid centre, lifted
        // by the field's lowest altitude so the heightfield's Y coordinates start
        // near zero instead of at 6 371 km.
        field_origin_body_m_ = field_.frame.origin_body_m * field_.radius_m;

        const PlanetHeightfieldMesh mesh = make_planet_heightfield_mesh(field_, field_origin_body_m_);
        if (!mesh.valid) return false;

        if (field_body_ != kInvalidBodyId) {
            physics_->destroy_body(field_body_);
            field_body_ = kInvalidBodyId;
        }
        field_body_ = physics_->create_heightfield("planet_walker_field", mesh.heights,
                                                   mesh.sample_count, mesh.cell_size_m,
                                                   mesh.origin);
        return field_body_ != kInvalidBodyId;
    }

    /// Heightfield bodies are created axis-aligned, with no rotation, because the
    /// physics world is a *bubble*: a dedicated `PhysicsWorld` whose axes are the
    /// surface frame itself (X east, Y up, Z north) rather than the planet's.
    ///
    /// Rotating the collider instead does not work, and fails in a way that looks
    /// plausible: a Jolt heightfield spans its local X/Z with heights along local Y,
    /// and the surface frame is left-handed (`east x north = up`), so there is no
    /// rotation that maps one onto the other - the frame-to-quaternion cast silently
    /// yields an unrelated rotation and the ground ends up standing on edge. Keeping
    /// the bubble's axes equal to the surface frame avoids the conversion completely.
    /// The cost is that the bubble is tied to one spot on the planet and is rebuilt
    /// as the player moves, which this class already does.

    bool substep(const DVec3& forward_world, f64 forward_input, f64 right_input, f64 dt,
                 bool jump, bool sprint) {
        const DVec3 up = up_at(position_body_m_);
        const PlanetWalkerBasis basis = make_planet_walker_basis(forward_world, up);
        const f64 speed = settings_.walker.walk_speed_m_s *
                          (sprint ? std::max(1.0, settings_.walker.sprint_multiplier) : 1.0);
        const DVec3 wish = desired_walk_velocity(basis, forward_input, right_input, speed, grounded_,
                                                 settings_.walker.air_control);
        // Jolt works in the heightfield's local axes; the wish velocity is in body
        // space, so it is expressed in the same basis.
        const Vec3 wish_local(static_cast<f32>(glm::dot(wish, field_.frame.east)),
                              static_cast<f32>(glm::dot(wish, field_.frame.up)),
                              static_cast<f32>(glm::dot(wish, field_.frame.north)));
        if (!physics_->move_character(character_, wish_local, static_cast<f32>(dt), jump)) {
            return false;
        }
        const CharacterState state = physics_->get_character_state(character_);
        const DVec3 centre_body = to_body(Vec3(state.position.x, state.position.y, state.position.z));
        const f64 capsule_offset =
            settings_.walker.capsule_radius_m + settings_.walker.capsule_half_height_m;
        position_body_m_ = centre_body - up_at(centre_body) * capsule_offset;
        velocity_body_m_s_ = field_.frame.east * static_cast<f64>(state.velocity.x) +
                             field_.frame.up * static_cast<f64>(state.velocity.y) +
                             field_.frame.north * static_cast<f64>(state.velocity.z);
        grounded_ = state.grounded;

        const f64 half_extent = 0.5 * static_cast<f64>(field_.sample_count - 1) * field_.cell_size_m;
        const f64 limit = half_extent * std::min(1.0, std::max(0.1, settings_.recentre_edge_fraction));
        const DVec3 offset = position_body_m_ - field_origin_body_m_;
        const f64 east = glm::dot(offset, field_.frame.east);
        const f64 north = glm::dot(offset, field_.frame.north);
        if (std::abs(east) > limit || std::abs(north) > limit) {
            const DVec3 centre = centre_for(position_body_m_);
            if (!rebuild_field(position_body_m_)) return false;
            physics_->set_character_position(character_, to_field_local(centre));
        }
        return true;
    }

    const PlanetTerrain* terrain_ = nullptr;
    PhysicsWorld* physics_ = nullptr;
    PlanetWalkerRigSettings settings_{};
    PlanetCollisionField field_{};
    DVec3 field_origin_body_m_{0.0};
    BodyId field_body_ = kInvalidBodyId;
    CharacterId character_ = kInvalidCharacterId;
    DVec3 position_body_m_{0.0};
    DVec3 velocity_body_m_s_{0.0};
    f64 radius_m_ = 0.0;
    f64 mu_m3_s2_ = 0.0;
    bool grounded_ = false;
    bool initialized_ = false;
};

} // namespace aether::world
