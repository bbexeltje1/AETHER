#pragma once
// AETHER Engine -- Jolt Physics integration.
//
// Design rules (see Docs/ARCHITECTURE.md):
//  * The rest of the engine never includes Jolt headers. Everything crosses this
//    boundary as AETHER types (Vec3/Quat/Transform, BodyId, handles).
//  * Fixed timestep only. The caller drives step(); rendering interpolates with
//    BodyState::interpolated().
//  * Gravity is per-world configuration, never hard-coded: the outpost uses
//    moon gravity (1.62 m/s^2) while tests can use anything.
//  * Bodies are referenced by an opaque, serializable BodyId -- never a pointer.

#include <Aether/Core/Math.h>
#include <Aether/Core/Platform.h>
#include <Aether/Assets/MeshBuilder.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aether {

using BodyId = u32;
using ConstraintId = u32;
using CharacterId = u32;
inline constexpr BodyId kInvalidBodyId = 0xFFFFFFFFu;
inline constexpr ConstraintId kInvalidConstraintId = 0xFFFFFFFFu;
inline constexpr CharacterId kInvalidCharacterId = 0xFFFFFFFFu;

/// Collision layers. Cheap filtering happens in Jolt's broadphase via object
/// layers; gameplay queries use these masks.
enum class CollisionLayer : u8 {
    Static = 0,     ///< Architecture, terrain, structures.
    Dynamic = 1,    ///< Props, cargo, machinery parts.
    Player = 2,     ///< Character controller capsule.
    Vehicle = 3,    ///< Rover chassis and wheels.
    Sensor = 4,     ///< Trigger volumes, interaction probes.
    Debris = 5,     ///< Non-blocking clutter.
    Tool = 6,       ///< Excavation tools cut terrain through gameplay contact, not rigid blocking.
    ArticulatedPart = 7, ///< Crawler links use constraints, not self-collision contacts.
};

/// Motion class of a body.
enum class BodyMotion : u8 {
    Static = 0,     ///< Never moves; no mass.
    Kinematic = 1,  ///< Moved by game logic (doors, elevators).
    Dynamic = 2,    ///< Fully simulated.
};

/// Physical material: frictional properties shared by many bodies.
struct PhysicsMaterial {
    f32 friction = 0.6f;
    f32 restitution = 0.05f;
    f32 linear_damping = 0.05f;
    f32 angular_damping = 0.12f;
    /// Density in kg/m^3; mass is derived from the collision shape volume when
    /// a body is created with ShapeDefinition::mass_override_kg == 0.
    f32 density = 950.0f;
};

struct BodyDefinition {
    std::string debug_name;
    BodyMotion motion = BodyMotion::Dynamic;
    CollisionLayer layer = CollisionLayer::Dynamic;
    Transform transform;
    CollisionShapeDescription shape;
    PhysicsMaterial material;
    f32 mass_override_kg = 0.0f;  ///< 0 = derive from density and shape volume.
    bool allow_sleep = true;
    bool is_sensor = false;
    /// Continuous collision detection for fast/small objects (tools, debris).
    bool use_ccd = false;
    u64 stable_id = 0;  ///< Persistence identifier (0 = engine-assigned).
};

/// Per-body simulation state. Interpolation lives here so the renderer can
/// smooth between fixed steps without touching physics internals.
struct CharacterDefinition {
    Vec3 position{0.0f, 1.0f, 0.0f};
    f32 radius = 0.35f;
    f32 half_height = 0.55f; ///< Capsule cylinder half-height (capsule total height = 2*(radius+half_height)).
    f32 max_slope_degrees = 50.0f;
    f32 max_speed = 4.5f;
    f32 sprint_speed = 6.0f;
    f32 jump_speed = 5.0f;
    f32 ground_acceleration = 24.0f;
    f32 air_acceleration = 7.0f;
    f32 step_height = 0.35f;
};

struct CharacterMovementInput {
    Vec3 desired_horizontal_velocity{0.0f};
    bool sprint = false;
    bool jump = false;
};

struct CharacterState {
    Vec3 position{0.0f};
    Vec3 velocity{0.0f};
    bool grounded = false;
};

struct BodyState {
    Vec3 position{0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 linear_velocity{0.0f};
    Vec3 angular_velocity{0.0f};
    Vec3 previous_position{0.0f};
    Quat previous_rotation{1.0f, 0.0f, 0.0f, 0.0f};
    bool active = true;

    /// Render-time transform blended between the last two physics steps.
    Transform interpolated(f32 alpha) const {
        Transform t;
        t.position = previous_position + (position - previous_position) * alpha;
        t.rotation = glm::normalize(glm::slerp(previous_rotation, rotation, alpha));
        return t;
    }
};

/// Hit result from a raycast.
struct RaycastHit {
    bool hit = false;
    BodyId body = kInvalidBodyId;
    Vec3 position{0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    f32 distance = 0.0f;
    f32 fraction = 0.0f;
};

/// Description of a physics world to create.
struct PhysicsWorldSettings {
    Vec3 gravity{0.0f, kMoonGravity, 0.0f};  ///< Moon-like by default.
    f32 fixed_timestep = 1.0f / 60.0f;
    /// Collision steps per physics step. 1 is correct for our object velocities;
    /// raise it if fast vehicles tunnel through thin walls.
    u32 collision_steps = 1;
    /// Maximum bodies simulated per step (performance guard).
    u32 max_bodies = 8192;
    bool enable_sleeping = true;
    usize temperature_buffer_bytes = 8ull * 1024ull * 1024ull;
    usize max_temp_allocator_bytes = 16ull * 1024ull * 1024ull;
};

/// Broad stats exposed for the debug overlay and performance tests.
struct PhysicsStats {
    u32 active_bodies = 0;
    u32 total_bodies = 0;
    f64 last_step_ms = 0.0;
    f64 average_step_ms = 0.0;
    u64 total_steps = 0;
};

/// The physics world. One instance per running world; owned by the game layer.
class Vehicle;
class TrackedVehicle;

class PhysicsWorld {
    friend class Vehicle;
    friend class TrackedVehicle;
public:
    explicit PhysicsWorld(const PhysicsWorldSettings& settings = {});
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;
    PhysicsWorld(PhysicsWorld&&) noexcept;
    PhysicsWorld& operator=(PhysicsWorld&&) noexcept;

    // -- body lifecycle -----------------------------------------------------
    BodyId create_body(const BodyDefinition& definition);
    /// Creates a query-driven Jolt CharacterVirtual capsule (no per-character rigid body).
    CharacterId create_character(const CharacterDefinition& definition);
    bool move_character(CharacterId id, const Vec3& desired_horizontal_velocity,
                        f32 delta_seconds, bool jump = false);
    bool move_character(CharacterId id, const CharacterMovementInput& input,
                        f32 delta_seconds);
    CharacterState get_character_state(CharacterId id) const;
    Vec3 get_interpolated_character_position(CharacterId id, f32 alpha) const;
    void set_character_position(CharacterId id, const Vec3& position);
    void destroy_character(CharacterId id);
    /// Creates a static Jolt heightfield. Heights are row-major Z*sample_count+X.
    BodyId create_heightfield(const std::string& debug_name, const std::vector<f32>& heights,
                              u32 sample_count, f32 cell_size, const Vec3& origin);
    /// Updates an aligned heightfield sample patch (x/z and dimensions must satisfy Jolt's block constraints).
    bool update_heightfield(BodyId id, u32 x, u32 z, u32 width, u32 height,
                            const std::vector<f32>& patch);
    void destroy_body(BodyId id);
    bool is_valid(BodyId id) const;
    /// Destroys every body; resets counters. World settings persist.
    void clear();

    // -- transforms ---------------------------------------------------------
    Transform get_transform(BodyId id) const;
    void set_transform(BodyId id, const Transform& transform, bool activate = true);
    /// Teleports a body without generating contacts (used by saves/loads).
    void reset_transform(BodyId id, const Transform& transform);

    Vec3 get_linear_velocity(BodyId id) const;
    void set_linear_velocity(BodyId id, const Vec3& velocity);
    void set_angular_velocity(BodyId id, const Vec3& velocity);
    void apply_impulse(BodyId id, const Vec3& impulse);
    void apply_impulse_at(BodyId id, const Vec3& impulse, const Vec3& world_point);
    void apply_force(BodyId id, const Vec3& force);
    /// Sum of accumulated forces is cleared each step; call every frame for
    /// continuous forces (wind, thrusters, magnetic fields).
    void apply_torque(BodyId id, const Vec3& torque);

    f32 get_mass(BodyId id) const;
    void set_mass(BodyId id, f32 mass_kg);
    void set_gravity_factor(BodyId id, f32 factor);
    void set_linear_damping(BodyId id, f32 damping);
    void set_angular_damping(BodyId id, f32 damping);
    /// Replaces a body's shape and updates its center of mass/inertia when requested.
    bool set_shape(BodyId id, const CollisionShapeDescription& shape,
                   bool update_mass_properties = true);
    /// Creates a force-limited motorized hinge between a dynamic body and world.
    ConstraintId create_hinged_tool(BodyId body, const Vec3& world_anchor,
                                    const Vec3& world_axis, f32 min_angle_radians,
                                    f32 max_angle_radians, f32 max_torque_nm,
                                    BodyId anchor_body = kInvalidBodyId);
    void set_hinged_tool_motor(ConstraintId id, f32 target_velocity_rad_s,
                               f32 max_torque_nm, bool enabled = true);
    f32 get_hinged_tool_angle(ConstraintId id) const;

    BodyMotion motion_type(BodyId id) const;
    CollisionLayer layer(BodyId id) const;
    u64 stable_id(BodyId id) const;
    BodyId find_by_stable_id(u64 stable_id) const;
    std::vector<BodyId> all_bodies() const;

    // -- state --------------------------------------------------------------
    /// Root motion state (single body, no interpolation history).
    BodyState get_state(BodyId id) const;
    /// Copies current transform into previous_* then steps.
    void begin_interpolation_pass();

    bool is_active(BodyId id) const;
    void activate(BodyId id);
    void deactivate(BodyId id);

    /// Kinematic target for doors, elevators, robotic arms.
    void set_kinematic_target(BodyId id, const Transform& target, f32 duration_seconds);

    // -- simulation ---------------------------------------------------------
    /// Advances the world by exactly the configured fixed timestep.
    void step();
    /// Advances the world by an arbitrary delta (internally sub-stepped).
    /// Prefer the fixed-step accumulator in Aether/Core/Time.h for gameplay.
    void step_with_delta(f32 delta_seconds);

    // -- queries ------------------------------------------------------------
    RaycastHit raycast(const Ray& ray, f32 max_distance,
                       CollisionLayer layer = CollisionLayer::Static,
                       BodyId ignore = kInvalidBodyId) const;
    /// Ray test against every layer, ignoring up to two bodies.
    ///
    /// The second ignore exists for the vehicle camera, which must not be pushed
    /// forward by the chassis it is following or by its own bucket.
    RaycastHit raycast_all(const Ray& ray, f32 max_distance,
                           BodyId ignore = kInvalidBodyId,
                           BodyId ignore_second = kInvalidBodyId) const;
    /// Sweeps a sphere through the world. Used by shoulder cameras and foot probes.
    RaycastHit sweep_sphere(const Vec3& origin, f32 radius, const Vec3& displacement,
                            BodyId ignore = kInvalidBodyId,
                            BodyId ignore_second = kInvalidBodyId) const;
    /// Calls the visitor for each body whose AABB overlaps the sphere.
    void query_sphere(const Vec3& center, f32 radius,
                      const std::function<void(BodyId)>& visitor) const;
    /// Returns the ids of bodies overlapping a sphere.
    std::vector<BodyId> overlap_sphere(const Vec3& center, f32 radius) const;

    // -- contact events -----------------------------------------------------
    /// Registers a callback invoked once per physics step for each new contact
    /// between a body and anything else. Used by interaction and damage systems.
    void set_contact_listener(
        std::function<void(BodyId, BodyId, const Vec3& position, f32 impulse)> listener);

    // -- configuration ------------------------------------------------------
    const PhysicsWorldSettings& settings() const { return settings_; }
    void set_gravity(const Vec3& gravity);
    Vec3 gravity() const { return settings_.gravity; }
    f32 fixed_timestep() const { return settings_.fixed_timestep; }
    PhysicsStats stats() const;

    /// Internal access for the vehicle module (which needs Jolt types directly).
    void* native_world();
    const void* native_world() const;

    /// Validates a shape description against the world's limits.
    static bool validate_shape(const CollisionShapeDescription& shape, std::string* why_not);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    PhysicsWorldSettings settings_;
};

}  // namespace aether
