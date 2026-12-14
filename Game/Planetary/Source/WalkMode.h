#pragma once
// AETHER Planetary Sandbox -- leaving the ship and walking on the surface.
//
// Why this is a separate unit
// ---------------------------
// The sandbox's camera has always been a free-flying one: the engine owns it, WASD
// pushes it, and its up vector is world +Y. Walking breaks all three of those
// assumptions, so this class does not try to bend the flying camera into shape.
// Instead it owns four things the app needs in walk mode and nothing else:
//
//   * where the player stands, in float64 body-local metres, on whichever body the
//     ship happened to be nearest;
//   * a Jolt bubble world in which the player is an actual collidable capsule, so
//     they stand on the terrain that is drawn rather than on an analytic guess;
//   * the first/third-person camera, expressed in the local surface frame;
//   * the ship's parking spot, so leaving walk mode puts you back where you left.
//
// Everything here is per-body. The player can disembark at Terra or at Luna and the
// gravity, camera up and terrain sampling all follow the body they are standing on.

#include <Aether/Physics/PhysicsWorld.h>
#include <Aether/Renderer/PlanetaryProjection.h>
#include <Aether/Renderer/VulkanBootstrap.h>
#include <Aether/World/CelestialSystem.h>
#include <Aether/World/PlanetTerrainBiomeSystem.h>
#include <Aether/World/PlanetWalker.h>
#include <Aether/World/PlanetWalkerCamera.h>
#include <Aether/World/ChunkKey.h>
#include <Aether/World/PlanetLodSelector.h>
#include <Aether/World/PlanetWalkerRig.h>

#include <algorithm>
#include <vector>
#include <array>
#include <cmath>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aether::game {

enum class WalkCameraMode : u8 { FirstPerson, ThirdPerson };

/// One walkable body. The sandbox has two, and a player can disembark at either.
struct WalkBody {
    ObjectId id = kInvalidObjectId;
    std::string name;
    std::shared_ptr<const world::PlanetTerrainBiomeSystem> biome;
    f64 radius_m = 0.0;
    f64 relief_m = 0.0;
    /// Surface gravity used to derive the body's mu, m/s^2.
    f64 surface_gravity_m_s2 = 9.81;
    /// Rotation of the body in world space, so a body-local direction can be
    /// converted to a world position.
    DQuat orientation{1.0, 0.0, 0.0, 0.0};
    DVec3 position_world_m{0.0};
};

/// Where the ship is parked, so walk mode can hand the camera back on exit.
struct ShipParkingSpot {
    DVec3 position_world_m{0.0};
    f32 yaw_radians = 0.0f;
    f32 pitch_radians = 0.0f;
    ObjectId body_id = kInvalidObjectId;
    bool valid = false;
};

/// Separates the walker's two things that must not be confused:
/// body-local (float64, planet-centred, up to 6.4e6 m) and world space
/// (planet transform applied).
class WalkMode {
public:
    bool begin(const WalkBody& body, const DVec3& surface_direction_body,
               const ShipParkingSpot& parking, const world::PlanetWalkerRigSettings& settings) {
        end();
        if (body.id == kInvalidObjectId || !body.biome || !body.biome->valid()) return false;
        const f64 direction_length = glm::length(surface_direction_body);
        if (!(direction_length > 1e-9)) return false;

        body_ = body;
        parking_ = parking;
        parking_.valid = true;

        // The rig samples a *PlanetTerrain*, not a biome recipe. The two share a
        // height function and the same settings, so the walker stands on the terrain
        // that is drawn. It is given its own copy of the settings rather than the
        // app's live state, because the rig keeps a pointer to it.
        world::PlanetTerrainSettings terrain_settings;
        terrain_settings.radius_m = body.biome->settings().radius_m;
        terrain_settings.relief_m = body.biome->settings().relief_m;
        terrain_settings.seed = body.biome->settings().seed;
        terrain_settings.base_frequency = body.biome->settings().continental_frequency;
        terrain_.emplace(terrain_settings);
        terrain_ptr_ = &*terrain_;
        if (!terrain_->valid()) return false;

        const DVec3 up = surface_direction_body / direction_length;
        f64 altitude = 0.0;
        if (!body.biome->sample_height(up, altitude)) return false;
        const DVec3 feet = up * (body.radius_m + altitude);

        rig_settings_ = settings;
        rig_settings_.surface_gravity_m_s2 = body.surface_gravity_m_s2;
        world_ = std::make_unique<PhysicsWorld>([] {
            PhysicsWorldSettings physics_settings;
            // The bubble's frame is the surface frame, so its up axis is +Y.
            physics_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
            return physics_settings;
        }());
        if (!rig_.initialize(*terrain_, feet, *world_, rig_settings_)) {
            end();
            return false;
        }

        camera_.reset();
        camera_mode_ = WalkCameraMode::ThirdPerson;
        yaw_ = 0.0;
        pitch_ = 0.0;
        active_ = true;
        return true;
    }

    void end() {
        rig_.release();
        world_.reset();
        terrain_.reset();
        terrain_ptr_ = nullptr;
        active_ = false;
        parking_.valid = false;
    }

    bool active() const { return active_; }
    /// The terrain this rig samples, for LOD selection.
    const world::PlanetTerrain* terrain() const { return terrain_ptr_; }
    const ShipParkingSpot& parking() const { return parking_; }
    const WalkBody& body() const { return body_; }
    world::PlanetWalkerRig& rig() { return rig_; }
    WalkCameraMode camera_mode() const { return camera_mode_; }
    void toggle_camera_mode() {
        camera_mode_ = camera_mode_ == WalkCameraMode::FirstPerson
                           ? WalkCameraMode::ThirdPerson
                           : WalkCameraMode::FirstPerson;
        camera_.reset();
    }

    /// Advances the walker and the physics bubble by one frame.
    ///
    /// `forward_world` is the camera's look direction in *body-local* space.
    bool update(const DVec3& forward_world, f64 forward_input, f64 right_input,
                f64 delta_seconds, bool jump, bool sprint) {
        if (!active_) return false;
        if (!rig_.step(forward_world, forward_input, right_input, delta_seconds, jump, sprint)) {
            return false;
        }
        const f64 steps = std::max(1.0, std::ceil(delta_seconds / 0.016));
        for (f64 i = 0.0; i < steps; ++i) world_->step();
        return true;
    }

    /// LOD view for the body underfoot, tuned for standing on it.
    ///
    /// Two corrections over the flight view, both of which matter more than they look:
    ///
    /// * **Horizon margin.** Horizon culling tests a patch's *centre* against the
    ///   horizon. On Terra at eye height the horizon is 4.7 km away, so terrain 386 m
    ///   behind you is culled - yet its peaks are still hundreds of metres tall and 2 km
    ///   away, and rise well into view. With the flight margin (0.03 rad) that leaves a
    ///   band of missing ground around the skyline. The margin here is the angle a
    ///   relief budget's worth of height subtends at the horizon, which is the honest
    ///   figure rather than a guessed constant.
    /// * **Far clip.** The renderer clips at the far plane, so a patch that is culled
    ///   must be entirely beyond it. `horizon + 2*relief` guarantees that: a patch
    ///   further than the horizon plus a mountain's height cannot be visible over the
    ///   terrain in between.
    world::PlanetLodView lod_view(const DVec3& forward_body, f64 aspect_ratio,
                                  std::size_t budget) const {
        world::PlanetLodView view;
        view.camera_relative_to_planet_m = rig_.feet_body_m();
        view.vertical_fov_radians = 60.0 * kPi / 180.0;
        view.viewport_height_px = 1080;
        view.target_error_px = 2.0;
        view.max_level = kWalkMaxLevel;
        view.max_patches = budget;
        view.camera_forward = forward_body;
        view.camera_up = rig_.up();
        view.aspect_ratio = aspect_ratio;
        view.frustum_culling = true;
        view.horizon_culling = true;
        const f64 altitude = std::max(0.5, rig_.altitude_m());
        const f64 horizon = std::sqrt(2.0 * rig_.radius_m() * altitude);
        view.horizon_margin_rad =
            std::atan2(body_.relief_m * 2.0, std::max(1000.0, horizon));
        (void)horizon;
        return view;
    }

    /// Distance beyond which nothing on this body can be visible from the surface.
    f64 far_clip_m() const {
        const f64 altitude = std::max(0.5, rig_.altitude_m());
        const f64 horizon = std::sqrt(2.0 * rig_.radius_m() * altitude);
        return horizon + 2.0 * body_.relief_m + 1000.0;
    }

    /// Patches around the player, plus the budgeted view for everything else.
    ///
    /// A single budgeted selection cannot do this, and raising the budget does not
    /// help: at ground level every patch's projected error collapses to the same value
    /// (the distance floor in the selector's error term), so the budget spreads evenly
    /// across the whole face and the ground within metres of the player ends up as a
    /// continent-sized tile. Measured at 420 patches: the finest tile underfoot was
    /// 42 km across.
    ///
    /// So refinement is aimed. `select_towards_point` descends only the branch of the
    /// quadtree that contains the player, which costs about 120 patches and guarantees a
    /// sub-3 m tile at their feet; the remaining budget then covers the rest of the
    /// visible surface at whatever resolution it can afford.
    static constexpr std::uint8_t kWalkNearLevel = 22;
    static constexpr std::size_t kWalkFarPatches = 300;
    static constexpr std::uint8_t kWalkMaxLevel = 22;

    /// Keys to stream while walking: the near chain merged with the distant cover.
    std::vector<world::ChunkKey> select_patches(const DVec3& forward_body, f64 aspect_ratio) const {
        std::set<world::ChunkKey> merged;
        const auto near_chain = world::select_towards_point(
            body_.id, terrain_ptr_->settings(), rig_.feet_body_m(), kWalkNearLevel);
        merged.insert(near_chain.begin(), near_chain.end());
        const auto far_view = lod_view(forward_body, aspect_ratio, kWalkFarPatches);
        const auto far_cover =
            world::PlanetLodSelector::select(body_.id, terrain_ptr_->settings(), far_view);
        merged.insert(far_cover.begin(), far_cover.end());
        return std::vector<world::ChunkKey>(merged.begin(), merged.end());
    }

    /// Recomputes the camera pose in body-local space.
    world::WalkerCameraPose update_camera(f64 delta_seconds) {
        world::WalkerCameraSettings settings;
        settings.eye_height_m = rig_settings_.walker.eye_height_m;
        settings.vertical_fov_degrees = 60.0f;
        const DVec3 up = rig_.up();
        // Yaw zero is the body's own north-ish reference, so the camera does not spin
        // as the planet rotates underneath it.
        const DVec3 reference = world::make_planet_surface_frame(up).north;
        return camera_.update(rig_.feet_body_m(), up, reference,
                              camera_mode_ == WalkCameraMode::FirstPerson
                                  ? world::WalkerCameraMode::FirstPerson
                                  : world::WalkerCameraMode::ThirdPerson,
                              yaw_, pitch_, delta_seconds, settings);
    }

    /// Converts a body-local pose to the world-space camera state the engine wants.
    ///
    /// The engine interprets yaw/pitch in *world* axes, while the walker's look
    /// direction is body-local. Passing the body-local angles through unchanged only
    /// works when the body's orientation is the identity; Terra spins, so in general
    /// it would aim the camera somewhere else entirely. The direction is therefore
    /// rotated into world space first and the angles recovered from it.
    render::VulkanCameraState to_camera_state(const world::WalkerCameraPose& pose) const {
        render::VulkanCameraState state;
        const DVec3 world_position =
            body_.position_world_m + body_.orientation * pose.position;
        state.position_world_m = {world_position.x, world_position.y, world_position.z};
        const DVec3 forward_world = glm::normalize(body_.orientation * pose.forward);
        const glm::vec3 forward_f(static_cast<f32>(forward_world.x),
                                  static_cast<f32>(forward_world.y),
                                  static_cast<f32>(forward_world.z));
        state.yaw_radians = render::yaw_from_direction(forward_f);
        state.pitch_radians = render::pitch_from_direction(forward_f);
        const DVec3 up_world = glm::normalize(body_.orientation * pose.up);
        state.up_world = {up_world.x, up_world.y, up_world.z};
        return state;
    }

    /// Look input, in radians. Pitch is clamped to a human neck.
    void look(f64 yaw_delta, f64 pitch_delta) {
        yaw_ += yaw_delta;
        pitch_ = std::clamp(pitch_ + pitch_delta, -1.35, 1.25);
        if (yaw_ > kPi) yaw_ -= 2.0 * kPi;
        if (yaw_ < -kPi) yaw_ += 2.0 * kPi;
    }

    f64 yaw() const { return yaw_; }
    f64 pitch() const { return pitch_; }


private:
    WalkBody body_{};
    ShipParkingSpot parking_{};
    std::optional<world::PlanetTerrain> terrain_;
    const world::PlanetTerrain* terrain_ptr_ = nullptr;
    std::unique_ptr<PhysicsWorld> world_;
    world::PlanetWalkerRig rig_;
    world::PlanetWalkerRigSettings rig_settings_{};
    world::PlanetWalkerCamera camera_;
    WalkCameraMode camera_mode_ = WalkCameraMode::ThirdPerson;
    f64 yaw_ = 0.0;
    f64 pitch_ = 0.0;
    bool active_ = false;
};

} // namespace aether::game
