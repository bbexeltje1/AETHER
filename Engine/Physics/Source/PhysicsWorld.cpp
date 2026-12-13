// AETHER Engine -- Jolt Physics integration.
#include <Aether/Physics/PhysicsWorld.h>
#include <Aether/Physics/Vehicle.h>
#include <Aether/Physics/TrackedVehicle.h>

#include <Aether/Core/Assert.h>
#include <Aether/Core/Log.h>

#include "PhysicsConversions.h"

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/MotionProperties.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollidePointResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CompoundShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/MutableCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/TriangleShape.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <Jolt/Physics/Vehicle/TrackedVehicleController.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>

JPH_SUPPRESS_WARNINGS

namespace aether {

using namespace physics_detail;

namespace {

std::atomic<u32> g_body_generation{1};

// ---------------------------------------------------------------------------
// Filters
// ---------------------------------------------------------------------------
/// Object layers:
///   0 static, 1 dynamic, 2 player, 3 vehicle, 4 debris, 6 sensor
/// Layer 5 is deliberately unused so sensor bodies never collide with each other.
/// Layer filtering happens in the broadphase, which is what keeps the simulation
/// cheap; gameplay raycasts use the CollisionLayer enum instead.
struct AetherObjectLayerPairFilter final : JPH::ObjectLayerPairFilter {
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        // Sensors collide with every non-sensor layer, including static geometry
        // (area triggers on a floor are a normal outpost pattern). Two sensors
        // never interact with each other.
        constexpr JPH::ObjectLayer kSensorLayer = 6;
        if (a == kSensorLayer || b == kSensorLayer) {
            return !(a == kSensorLayer && b == kSensorLayer);
        }
        // Debris is intentionally non-blocking for the player to keep movement
        // predictable, but it still collides with the world and props.
        if ((a == 4 && b == 2) || (b == 4 && a == 2)) return false;
        // Excavation tools need to cross the static heightfield boundary. Their
        // bucket/teeth are resolved by the soil interaction layer; allowing a
        // rigid terrain contact here prevents the cutting edge from ever entering
        // the surface and makes the brush-based excavation path unreachable.
        constexpr JPH::ObjectLayer kToolLayer = 7;
        if ((a == kToolLayer && b == 0) || (b == kToolLayer && a == 0))
            return false;

        // Constrained crawler links must not friction-lock against the chassis
        // or adjacent links. They still collide with terrain and ordinary objects.
        constexpr JPH::ObjectLayer kVehicleLayer = 3;
        constexpr JPH::ObjectLayer kArticulatedLayer = 8;
        if ((a == kArticulatedLayer && b == kVehicleLayer) ||
            (b == kArticulatedLayer && a == kVehicleLayer) ||
            (a == kArticulatedLayer && b == kArticulatedLayer) ||
            (a == kToolLayer && b == kVehicleLayer) ||
            (b == kToolLayer && a == kVehicleLayer) ||
            (a == kToolLayer && b == kArticulatedLayer) ||
            (b == kToolLayer && a == kArticulatedLayer))
            return false;
        return true;
    }
};

struct AetherBroadPhaseLayerInterface final : JPH::BroadPhaseLayerInterface {
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        // Moving objects in layer 1, everything else static in layer 0.
        return JPH::BroadPhaseLayer(layer == 0 ? 0 : 1);
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        return inLayer.GetValue() == 0 ? "STATIC" : "MOVING";
    }
#endif
};

struct AetherObjectVsBroadPhaseLayerFilter final : JPH::ObjectVsBroadPhaseLayerFilter {
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broad_phase) const override {
        if (layer == 0) return broad_phase.GetValue() == 1;  // static vs moving only
        return true;
    }
};

/// Routes contact callbacks to AETHER BodyIds. Jolt's BodyID index/sequence
/// packing is not a stable key across versions, so the listener asks the world to
/// translate ids through the stable-id table instead of decoding them here.
struct AetherContactListener final : JPH::ContactListener {
    std::function<void(BodyId, BodyId, const Vec3&, f32)>* listener = nullptr;
    /// Maps a raw Jolt body id to our BodyId; set by PhysicsWorld::Impl.
    std::function<BodyId(const JPH::BodyID&)>* resolver = nullptr;

    JPH::ValidateResult OnContactValidate(const JPH::Body&, const JPH::Body&,
                                          JPH::RVec3Arg, const JPH::CollideShapeResult&) override {
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2,
                        const JPH::ContactManifold& manifold,
                        JPH::ContactSettings& settings) override {
        if (listener == nullptr || !*listener) return;
        // Impulse magnitude is filled by Jolt after resolution; we report the
        // relative approach speed as a stable proxy for damage math.
        // mBaseOffset is relative to body 1; report a point near that body so
        // gameplay (sparks, damage decals) has a sensible world position.
        const Vec3 point = from_jolt_position(body1.GetPosition());
        const Vec3 v1 = from_jolt(body1.GetLinearVelocity());
        const Vec3 v2 = from_jolt(body2.GetLinearVelocity());
        const f32 relative = glm::dot(v2 - v1, from_jolt(manifold.mWorldSpaceNormal));
        if (resolver == nullptr || !*resolver) return;
        const BodyId id1 = (*resolver)(body1.GetID());
        const BodyId id2 = (*resolver)(body2.GetID());
        if (id1 == kInvalidBodyId || id2 == kInvalidBodyId) return;
        (*listener)(id1, id2, point, relative);
        (void)settings;
    }

    void OnContactPersisted(const JPH::Body&, const JPH::Body&, const JPH::ContactManifold&,
                            JPH::ContactSettings&) override {}
    void OnContactRemoved(const JPH::SubShapeIDPair&) override {}
};

/// AETHER body id <-> Jolt body id map. Jolt reuses indices, so we keep our own
/// generation counter to make BodyIds stable and detect stale handles.
struct BodySlot {
    JPH::BodyID jolt{};
    u32 generation = 1;
    bool alive = false;
    bool is_sensor = false;
    BodyMotion motion = BodyMotion::Dynamic;
    CollisionLayer layer = CollisionLayer::Dynamic;
    u64 stable_id = 0;
};

std::atomic<int> g_jolt_init_count{0};
std::mutex g_jolt_init_mutex;

/// Jolt routes tracing and assertions through two global callbacks that the
/// application must install *before* any Jolt code runs. AETHER forwards them to
/// its own logger so physics problems show up in the same place as engine logs.
void jolt_trace_callback(const char* format, ...) {
    char buffer[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    Logger::instance().dispatch(LogLevel::Debug, "jolt", __FILE__, 0, buffer);
}

#if defined(JPH_ENABLE_ASSERTS)
bool jolt_assert_callback(const char* expression, const char* message, const char* file,
                          JPH::uint line) {
    Logger::instance().dispatch(LogLevel::Critical, "jolt-assert", file,
                                static_cast<i32>(line),
                                std::string("assertion failed: ") +
                                    (expression != nullptr ? expression : "?") +
                                    (message != nullptr ? std::string(" -- ") + message
                                                        : std::string()));
    return false;  // do not break; log and continue, our own asserts stay fatal
}
#endif

/// Runs at static-initialisation time, before main(), so no Jolt API can ever be
/// called with missing callbacks.
const bool g_jolt_callbacks_installed = [] {
    JPH::RegisterDefaultAllocator();
    JPH::Trace = jolt_trace_callback;
    JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = jolt_assert_callback;)
    return true;
}();

void ensure_jolt_types_registered() {
    // g_jolt_callbacks_installed is a file-scope static; touching it here also
    // guarantees it is initialised before Jolt is used, regardless of link order.
    AETHER_ASSERT_MSG(g_jolt_callbacks_installed, "Jolt callbacks failed to install");
    std::lock_guard<std::mutex> lock(g_jolt_init_mutex);
    if (g_jolt_init_count.fetch_add(1) == 0) {
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }
}

void release_jolt_types() {
    std::lock_guard<std::mutex> lock(g_jolt_init_mutex);
    if (g_jolt_init_count.fetch_sub(1) == 1) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

/// Builds a Jolt shape from an AETHER shape description.
JPH::ShapeRefC build_shape(const CollisionShapeDescription& desc, std::string* error) {
    switch (desc.type) {
        case CollisionShapeType::Box: {
            const auto* shape = new JPH::BoxShape(to_jolt(desc.half_extents));
            shape->SetEmbedded();
            return shape;
        }
        case CollisionShapeType::Sphere: {
            const auto* shape = new JPH::SphereShape(desc.radius);
            shape->SetEmbedded();
            return shape;
        }
        case CollisionShapeType::Capsule: {
            // Jolt capsules are aligned with Y and take half height of the
            // cylindrical part; AETHER's half_height is the total cylinder half
            // extent, so it maps directly.
            const auto* shape = new JPH::CapsuleShape(desc.half_height, desc.radius);
            shape->SetEmbedded();
            return shape;
        }
        case CollisionShapeType::Cylinder: {
            const auto* shape = new JPH::CylinderShape(desc.half_height, desc.radius);
            shape->SetEmbedded();
            return shape;
        }
        case CollisionShapeType::ConvexHull: {
            JPH::Array<JPH::Vec3> points;
            points.reserve(desc.hull_points.size());
            for (const Vec3& p : desc.hull_points) points.push_back(to_jolt(p));
            JPH::ConvexHullShapeSettings settings(points);
            settings.mMaxConvexRadius = 0.02f;
            auto result = settings.Create();
            if (result.HasError()) {
                if (error != nullptr) *error = result.GetError().c_str();
                return nullptr;
            }
            JPH::ShapeRefC shape = result.Get();
            shape->SetEmbedded();
            return shape;
        }
        case CollisionShapeType::Compound: {
            JPH::StaticCompoundShapeSettings settings;
            for (const CollisionShapeDescription& child : desc.children) {
                JPH::ShapeRefC child_shape = build_shape(child, error);
                if (child_shape == nullptr) return nullptr;
                settings.AddShape(to_jolt(child.offset), to_jolt(child.rotation), child_shape);
            }
            auto result = settings.Create();
            if (result.HasError()) {
                if (error != nullptr) *error = result.GetError().c_str();
                return nullptr;
            }
            JPH::ShapeRefC shape = result.Get();
            shape->SetEmbedded();
            return shape;
        }
        case CollisionShapeType::TriangleMesh:
            if (error != nullptr) {
                *error = "triangle mesh colliders must be created through the terrain/static "
                         "mesh path, not create_body";
            }
            return nullptr;
        case CollisionShapeType::None:
        default:
            if (error != nullptr) *error = "collision shape type is None";
            return nullptr;
    }
}

f32 shape_volume(const CollisionShapeDescription& desc) {
    switch (desc.type) {
        case CollisionShapeType::Box:
            return 8.0f * desc.half_extents.x * desc.half_extents.y * desc.half_extents.z;
        case CollisionShapeType::Sphere:
            return (4.0f / 3.0f) * static_cast<f32>(kPi) * desc.radius * desc.radius * desc.radius;
        case CollisionShapeType::Capsule:
            return static_cast<f32>(kPi) * desc.radius * desc.radius * (2.0f * desc.half_height) +
                   (4.0f / 3.0f) * static_cast<f32>(kPi) * desc.radius * desc.radius * desc.radius;
        case CollisionShapeType::Cylinder:
            return static_cast<f32>(kPi) * desc.radius * desc.radius * (2.0f * desc.half_height);
        case CollisionShapeType::Compound: {
            f32 total = 0.0f;
            for (const auto& child : desc.children) total += shape_volume(child);
            return total;
        }
        case CollisionShapeType::ConvexHull: {
            if (desc.hull_points.size() < 4) return 0.1f;
            // Rough volume via bounding box of the hull points.
            Aabb box;
            for (const Vec3& p : desc.hull_points) box.grow(p);
            const Vec3 size = box.size();
            return std::max(0.001f, size.x * size.y * size.z * 0.4f);
        }
        default:
            return 0.001f;
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// PhysicsWorld::Impl
// ---------------------------------------------------------------------------
struct PhysicsWorld::Impl {
    JPH::TempAllocatorImpl temp_allocator;
    /// Jolt's own pool implementation. It lives in the vendored library, is
    /// MIT licensed, and supports the barriers that PhysicsSystem::Update needs.
    /// Thread count is (hardware concurrency - 1) by default; the calling thread
    /// participates in simulation work too.
    JPH::JobSystemThreadPool job_system;
    JPH::PhysicsSystem system;
    AetherObjectLayerPairFilter object_vs_object;
    AetherBroadPhaseLayerInterface broad_phase_interface;
    AetherObjectVsBroadPhaseLayerFilter object_vs_broadphase;
    AetherContactListener contact_listener;
    std::function<void(BodyId, BodyId, const Vec3&, f32)> user_contact_listener;
    std::function<BodyId(const JPH::BodyID&)> jolt_id_resolver;
    std::unordered_map<u32, BodyId> jolt_to_aether;
    std::unordered_map<BodyId, f32> heightfield_cell_sizes;
    struct HingedTool {
        JPH::Ref<JPH::HingeConstraint> constraint;
        BodyId body = kInvalidBodyId;
        BodyId anchor_body = kInvalidBodyId;
    };
    std::unordered_map<ConstraintId, HingedTool> hinged_tools;
    ConstraintId next_constraint_id = 1;
    struct VirtualCharacter {
        JPH::Ref<JPH::CharacterVirtual> character;
        Vec3 previous_position{0.0f};
        f32 max_speed = 4.5f;
        f32 sprint_speed = 6.0f;
        f32 jump_speed = 5.0f;
        f32 ground_acceleration = 24.0f;
        f32 air_acceleration = 7.0f;
        f32 step_height = 0.35f;
    };
    std::unordered_map<CharacterId, VirtualCharacter> characters;
    CharacterId next_character_id = 1;

    /// Our slots. Indexed by slot index; Jolt indices are reused so the
    /// generation counter is what makes BodyIds unique.
    std::vector<BodySlot> slots;
    std::vector<u32> free_slots;
    std::unordered_map<u64, BodyId> stable_index;

    /// Interpolation history, indexed by slot.
    std::vector<Vec3> previous_positions;
    std::vector<Quat> previous_rotations;

    /// Kinematic animation targets.
    struct KinematicTarget {
        Transform from;
        Transform to;
        f32 elapsed = 0.0f;
        f32 duration = 0.0f;
        bool active = false;
    };
    std::vector<KinematicTarget> kinematic_targets;

    PhysicsStats stats;
    f64 accumulated_step_ms = 0.0;
    u64 step_count = 0;

    Impl(const PhysicsWorldSettings& settings)
        : temp_allocator(static_cast<JPH::uint>(std::max<usize>(1, settings.temperature_buffer_bytes))),
          job_system(/*maxJobs*/ 2048, /*maxBarriers*/ 8, /*numThreads*/ -1) {
        ensure_jolt_types_registered();
        system.Init(static_cast<JPH::uint>(std::max<u32>(settings.max_bodies, 64)),
                    /*numBodyMutexes*/ 0,
                    /*maxBodyPairs*/ 4096,
                    /*maxContactConstraints*/ 2048, broad_phase_interface, object_vs_broadphase,
                    object_vs_object);
        contact_listener.listener = &user_contact_listener;
        jolt_id_resolver = [this](const JPH::BodyID& id) {
            const auto it = jolt_to_aether.find(id.GetIndex());
            return it != jolt_to_aether.end() ? it->second : kInvalidBodyId;
        };
        contact_listener.resolver = &jolt_id_resolver;
        system.SetContactListener(&contact_listener);
        system.SetGravity(to_jolt(settings.gravity));
    }

    ~Impl() { release_jolt_types(); }

    BodySlot* slot(BodyId id) {
        const u32 index = id & 0xFFFFu;
        const u32 generation = id >> 16;
        if (index >= slots.size()) return nullptr;
        BodySlot& s = slots[index];
        return (s.alive && s.generation == generation) ? &s : nullptr;
    }

    const BodySlot* slot(BodyId id) const { return const_cast<Impl*>(this)->slot(id); }

    BodyId allocate_slot(const JPH::BodyID& jolt_id, u32 generation) {
        u32 index;
        if (!free_slots.empty()) {
            index = free_slots.back();
            free_slots.pop_back();
        } else {
            index = static_cast<u32>(slots.size());
            slots.emplace_back();
            previous_positions.emplace_back();
            previous_rotations.emplace_back();
            kinematic_targets.emplace_back();
        }
        slots[index].jolt = jolt_id;
        slots[index].generation = generation;
        slots[index].alive = true;
        return (generation << 16) | index;
    }

    void free_body(const BodyId id) {
        BodySlot* s = slot(id);
        if (s == nullptr) return;
        if (!s->jolt.IsInvalid()) system.GetBodyInterface().RemoveBody(s->jolt);
        if (!s->jolt.IsInvalid()) system.GetBodyInterface().DestroyBody(s->jolt);
        s->jolt = JPH::BodyID();
        s->alive = false;
        s->generation = s->generation + 1 >= 0xFFFFu ? 1 : s->generation + 1;
        if (s->stable_id != 0) stable_index.erase(s->stable_id);
        if (!s->jolt.IsInvalid()) jolt_to_aether.erase(s->jolt.GetIndex());
        s->stable_id = 0;
        const u32 index = id & 0xFFFFu;
        free_slots.push_back(index);
        kinematic_targets[index].active = false;
    }

    void sync_stats(u32 active) {
        stats.total_bodies = static_cast<u32>(system.GetNumBodies());
        stats.active_bodies = active;
        stats.total_steps = step_count;
        stats.average_step_ms = step_count > 0 ? accumulated_step_ms / static_cast<f64>(step_count) : 0.0;
    }

    /// Advances kinematic bodies toward their targets. Runs before the physics
    /// step so constraints see the new transform.
    void animate_kinematics(f32 dt) {
        auto& body_interface = system.GetBodyInterface();
        for (usize i = 0; i < slots.size(); ++i) {
            BodySlot& s = slots[i];
            if (!s.alive || s.motion != BodyMotion::Kinematic) continue;
            KinematicTarget& target = kinematic_targets[i];
            if (!target.active) continue;
            target.elapsed += dt;
            const f32 t = target.duration <= 0.0f ? 1.0f
                                                  : std::min(1.0f, target.elapsed / target.duration);
            // Smoothstep easing: mechanical equipment accelerates and settles.
            const f32 ease = t * t * (3.0f - 2.0f * t);
            Transform current;
            current.position = target.from.position +
                               (target.to.position - target.from.position) * ease;
            current.rotation =
                glm::normalize(glm::slerp(target.from.rotation, target.to.rotation, ease));
            body_interface.SetPositionAndRotation(
                s.jolt, to_jolt_position(current.position), to_jolt(current.rotation),
                JPH::EActivation::Activate);
            if (t >= 1.0f) target.active = false;
        }
    }
};

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------
PhysicsWorld::PhysicsWorld(const PhysicsWorldSettings& settings)
    : impl_(std::make_unique<Impl>(settings)), settings_(settings) {
    AETHER_ASSERT(settings_.fixed_timestep > 0.0f);
    AETHER_INFO("physics") << "Jolt physics world created (gravity " << settings_.gravity.y
                           << " m/s^2, dt " << settings_.fixed_timestep << "s)";
}

PhysicsWorld::~PhysicsWorld() = default;
PhysicsWorld::PhysicsWorld(PhysicsWorld&&) noexcept = default;
PhysicsWorld& PhysicsWorld::operator=(PhysicsWorld&&) noexcept = default;

// ---------------------------------------------------------------------------
// Bodies
// ---------------------------------------------------------------------------
CharacterId PhysicsWorld::create_character(const CharacterDefinition& definition) {
    if (!impl_ || !is_finite(definition.position) || !(definition.radius > 0.05f) ||
        !(definition.half_height >= 0.0f) || !(definition.max_speed > 0.0f) ||
        !(definition.jump_speed >= 0.0f) || !std::isfinite(definition.radius) || !std::isfinite(definition.half_height) ||
        !std::isfinite(definition.max_slope_degrees) ||
        !std::isfinite(definition.max_speed) || !std::isfinite(definition.sprint_speed) ||
        !std::isfinite(definition.jump_speed) ||
        !std::isfinite(definition.ground_acceleration) ||
        !std::isfinite(definition.air_acceleration) ||
        !std::isfinite(definition.step_height)) return kInvalidCharacterId;
    JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
    JPH::RefConst<JPH::Shape> capsule = new JPH::CapsuleShape(definition.half_height,
                                                              definition.radius);
    settings->mShape = capsule;
    settings->mMaxSlopeAngle = JPH::DegreesToRadians(std::clamp(definition.max_slope_degrees,
                                                                 0.0f, 89.0f));
    settings->mMaxStrength = 100.0f;
    settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -definition.radius);
    JPH::Ref<JPH::CharacterVirtual> character = new JPH::CharacterVirtual(
        settings, to_jolt_position(definition.position), JPH::Quat::sIdentity(), 0,
        &impl_->system);
    const CharacterId id = impl_->next_character_id++;
    Impl::VirtualCharacter state;
    state.character = std::move(character);
    state.previous_position = definition.position;
    state.max_speed = definition.max_speed;
    state.sprint_speed = std::max(definition.max_speed, definition.sprint_speed);
    state.jump_speed = definition.jump_speed;
    state.ground_acceleration = std::max(0.0f, definition.ground_acceleration);
    state.air_acceleration = std::max(0.0f, definition.air_acceleration);
    state.step_height = std::max(0.0f, definition.step_height);
    impl_->characters.emplace(id, std::move(state));
    return id;
}

bool PhysicsWorld::move_character(CharacterId id, const Vec3& desired_horizontal_velocity,
                                  f32 delta_seconds, bool jump) {
    CharacterMovementInput input;
    input.desired_horizontal_velocity = desired_horizontal_velocity;
    input.jump = jump;
    return move_character(id, input, delta_seconds);
}

bool PhysicsWorld::move_character(CharacterId id, const CharacterMovementInput& input,
                                  f32 delta_seconds) {
    if (!impl_ || !is_finite(input.desired_horizontal_velocity) || !(delta_seconds > 0.0f) ||
        !std::isfinite(delta_seconds)) return false;
    const auto it = impl_->characters.find(id);
    if (it == impl_->characters.end()) return false;
    Impl::VirtualCharacter& state = it->second;
    JPH::CharacterVirtual& character = *state.character;
    Vec3 desired = input.desired_horizontal_velocity;
    desired.y = 0.0f;
    const f32 speed_limit = input.sprint ? state.sprint_speed : state.max_speed;
    const f64 desired_speed = std::sqrt(static_cast<f64>(desired.x) * desired.x +
                                        static_cast<f64>(desired.z) * desired.z);
    if (desired_speed > static_cast<f64>(speed_limit) && desired_speed > 1e-5)
        desired *= static_cast<f32>(static_cast<f64>(speed_limit) / desired_speed);

    JPH::Vec3 velocity = character.GetLinearVelocity();
    const bool grounded = character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    const f32 acceleration = grounded ? state.ground_acceleration : state.air_acceleration;
    const Vec3 current_horizontal(velocity.GetX(), 0.0f, velocity.GetZ());
    const Vec3 difference = desired - current_horizontal;
    const f32 difference_length = glm::length(difference);
    const Vec3 adjusted = difference_length > acceleration * delta_seconds && difference_length > 1e-5f
        ? current_horizontal + difference * ((acceleration * delta_seconds) / difference_length)
        : desired;
    velocity.SetX(adjusted.x);
    velocity.SetZ(adjusted.z);
    if (grounded) {
        if (velocity.GetY() < 0.0f) velocity.SetY(0.0f);
        if (input.jump) velocity.SetY(state.jump_speed);
    } else {
        velocity += to_jolt(gravity()) * delta_seconds;
    }
    character.SetLinearVelocity(velocity);
    JPH::CharacterVirtual::ExtendedUpdateSettings update_settings;
    update_settings.mStickToFloorStepDown = JPH::Vec3(0.0f, -0.5f, 0.0f);
    update_settings.mWalkStairsStepUp = JPH::Vec3(0.0f, state.step_height, 0.0f);
    character.ExtendedUpdate(delta_seconds, to_jolt(gravity()), update_settings,
        impl_->system.GetDefaultBroadPhaseLayerFilter(static_cast<JPH::ObjectLayer>(2)),
        impl_->system.GetDefaultLayerFilter(static_cast<JPH::ObjectLayer>(2)),
        JPH::BodyFilter{}, JPH::ShapeFilter{}, impl_->temp_allocator);
    return true;
}

CharacterState PhysicsWorld::get_character_state(CharacterId id) const {
    CharacterState result;
    if (!impl_) return result;
    const auto it = impl_->characters.find(id);
    if (it == impl_->characters.end()) return result;
    result.position = from_jolt_position(it->second.character->GetPosition());
    result.velocity = from_jolt(it->second.character->GetLinearVelocity());
    result.grounded = it->second.character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    return result;
}

Vec3 PhysicsWorld::get_interpolated_character_position(CharacterId id, f32 alpha) const {
    if (!impl_) return Vec3(0.0f);
    const auto it = impl_->characters.find(id);
    if (it == impl_->characters.end()) return Vec3(0.0f);
    const Vec3 current = from_jolt_position(it->second.character->GetPosition());
    const f32 safe_alpha = std::isfinite(alpha) ? std::clamp(alpha, 0.0f, 1.0f) : 0.0f;
    return glm::mix(it->second.previous_position, current, safe_alpha);
}

void PhysicsWorld::destroy_character(CharacterId id) {
    if (impl_) impl_->characters.erase(id);
}

void PhysicsWorld::set_character_position(CharacterId id, const Vec3& position) {
    if (!impl_ || !is_finite(position)) return;
    const auto it = impl_->characters.find(id);
    if (it == impl_->characters.end()) return;
    it->second.character->SetPosition(to_jolt_position(position));
    it->second.previous_position = position;
    it->second.character->SetLinearVelocity(JPH::Vec3::sZero());
    it->second.character->RefreshContacts(
        impl_->system.GetDefaultBroadPhaseLayerFilter(static_cast<JPH::ObjectLayer>(2)),
        impl_->system.GetDefaultLayerFilter(static_cast<JPH::ObjectLayer>(2)),
        JPH::BodyFilter{}, JPH::ShapeFilter{}, impl_->temp_allocator);
}

BodyId PhysicsWorld::create_body(const BodyDefinition& definition) {
    if (!definition.shape.is_defined()) {
        AETHER_ERROR("physics") << "create_body('" << definition.debug_name
                                << "') rejected: no collision shape";
        return kInvalidBodyId;
    }
    std::string why;
    if (!validate_shape(definition.shape, &why)) {
        AETHER_ERROR("physics") << "create_body('" << definition.debug_name
                                << "') rejected: " << why;
        return kInvalidBodyId;
    }
    if (!definition.transform.is_finite_transform()) {
        AETHER_ERROR("physics") << "create_body('" << definition.debug_name
                                << "') rejected: non-finite transform";
        return kInvalidBodyId;
    }

    JPH::ShapeRefC shape = build_shape(definition.shape, &why);
    if (shape == nullptr) {
        AETHER_ERROR("physics") << "create_body('" << definition.debug_name
                                << "') shape build failed: " << why;
        return kInvalidBodyId;
    }

    JPH::BodyCreationSettings settings(
        shape, to_jolt_position(definition.transform.position),
        to_jolt(definition.transform.rotation),
        definition.motion == BodyMotion::Static    ? JPH::EMotionType::Static
        : definition.motion == BodyMotion::Kinematic ? JPH::EMotionType::Kinematic
                                                     : JPH::EMotionType::Dynamic,
        to_object_layer(definition.layer, definition.is_sensor));

    settings.mAllowSleeping = definition.allow_sleep && settings_.enable_sleeping;
    settings.mIsSensor = definition.is_sensor;
    settings.mUseManifoldReduction = false;
    settings.mLinearDamping = definition.material.linear_damping;
    settings.mAngularDamping = definition.material.angular_damping;
    settings.mFriction = definition.material.friction;
    settings.mRestitution = definition.material.restitution;
    if (definition.use_ccd) settings.mMotionQuality = JPH::EMotionQuality::LinearCast;

    if (definition.motion == BodyMotion::Dynamic) {
        f32 mass = definition.mass_override_kg;
        if (mass <= 0.0f) {
            mass = shape_volume(definition.shape) * definition.material.density;
        }
        mass = std::max(mass, 0.01f);
        // The centre of mass is the shape's centroid: this Jolt version's
        // MassProperties carries only mass and inertia, with no offset field, so
        // stability has to come from geometry (track width, spring rate,
        // anti-roll bars) rather than from lowering the roll centre.
        settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = mass;
    }

    JPH::Body* body = impl_->system.GetBodyInterface().CreateBody(settings);
    if (body == nullptr) {
        AETHER_ERROR("physics") << "create_body('" << definition.debug_name
                                << "') failed: Jolt returned null (body limit reached?)";
        return kInvalidBodyId;
    }
    const JPH::BodyID jolt_id = body->GetID();
    impl_->system.GetBodyInterface().AddBody(
        jolt_id, definition.motion == BodyMotion::Static ? JPH::EActivation::DontActivate
                                                         : to_activation(definition.allow_sleep));

    const u32 generation = g_body_generation.fetch_add(1) & 0x7FFFu;
    const BodyId id = impl_->allocate_slot(jolt_id, generation == 0 ? 1 : generation);
    BodySlot* slot = impl_->slot(id);
    AETHER_ASSERT(slot != nullptr);
    slot->is_sensor = definition.is_sensor;
    slot->motion = definition.motion;
    slot->layer = definition.layer;
    slot->stable_id = definition.stable_id;
    if (definition.stable_id != 0) {
        impl_->stable_index[definition.stable_id] = id;
    }
    impl_->jolt_to_aether[jolt_id.GetIndex()] = id;
    impl_->previous_positions[id & 0xFFFFu] = definition.transform.position;
    impl_->previous_rotations[id & 0xFFFFu] = definition.transform.rotation;
    impl_->sync_stats(impl_->stats.active_bodies);
    return id;
}

BodyId PhysicsWorld::create_heightfield(const std::string& debug_name,
                                        const std::vector<f32>& heights,
                                        u32 sample_count, f32 cell_size,
                                        const Vec3& origin) {
    if (sample_count < 3 || heights.size() != static_cast<usize>(sample_count) * sample_count ||
        !std::all_of(heights.begin(), heights.end(), [](f32 height) { return std::isfinite(height); }) ||
        !std::isfinite(cell_size) || cell_size <= 0.0f || !std::isfinite(origin.x) ||
        !std::isfinite(origin.y) || !std::isfinite(origin.z)) {
        AETHER_ERROR("physics") << "invalid heightfield parameters for '" << debug_name << "'";
        return kInvalidBodyId;
    }
    JPH::HeightFieldShapeSettings shape_settings(
        heights.data(), JPH::Vec3::sZero(), JPH::Vec3(cell_size, 1.0f, cell_size), sample_count);
    shape_settings.mBlockSize = 2;
    shape_settings.mBitsPerSample = 16;
    shape_settings.mMinHeightValue = -128.0f;
    shape_settings.mMaxHeightValue = 128.0f;
    auto shape_result = shape_settings.Create();
    if (shape_result.HasError()) {
        AETHER_ERROR("physics") << "heightfield creation failed: " << shape_result.GetError().c_str();
        return kInvalidBodyId;
    }
    JPH::ShapeRefC shape = shape_result.Get();
    JPH::BodyCreationSettings body_settings(
        shape, to_jolt_position(origin), JPH::Quat::sIdentity(), JPH::EMotionType::Static,
        to_object_layer(CollisionLayer::Static, false));
    body_settings.mFriction = 0.9f;
    JPH::Body* body = impl_->system.GetBodyInterface().CreateBody(body_settings);
    if (body == nullptr) return kInvalidBodyId;
    const JPH::BodyID jolt_id = body->GetID();
    impl_->system.GetBodyInterface().AddBody(jolt_id, JPH::EActivation::DontActivate);
    const u32 generation = g_body_generation.fetch_add(1) & 0x7FFFu;
    const BodyId id = impl_->allocate_slot(jolt_id, generation == 0 ? 1 : generation);
    BodySlot* slot = impl_->slot(id);
    AETHER_ASSERT(slot != nullptr);
    slot->motion = BodyMotion::Static;
    slot->layer = CollisionLayer::Static;
    impl_->jolt_to_aether[jolt_id.GetIndex()] = id;
    impl_->previous_positions[id & 0xFFFFu] = origin;
    impl_->previous_rotations[id & 0xFFFFu] = Quat(1.0f, 0.0f, 0.0f, 0.0f);
    impl_->heightfield_cell_sizes[id] = cell_size;
    impl_->sync_stats(impl_->stats.active_bodies);
    return id;
}

bool PhysicsWorld::update_heightfield(BodyId id, u32 x, u32 z, u32 width, u32 height,
                                      const std::vector<f32>& patch) {
    BodySlot* slot = impl_->slot(id);
    const auto cell_size_it = impl_->heightfield_cell_sizes.find(id);
    if (slot == nullptr || cell_size_it == impl_->heightfield_cell_sizes.end() || width == 0 ||
        height == 0 || patch.size() != static_cast<usize>(width) * height ||
        (x & 1u) != 0 || (z & 1u) != 0 || (width & 1u) != 0 || (height & 1u) != 0) {
        return false;
    }
    const f32 cell_size = cell_size_it->second;
    JPH::Ref<JPH::HeightFieldShape> updated_shape;
    Vec3 origin;
    {
        JPH::BodyLockWrite lock(impl_->system.GetBodyLockInterface(), slot->jolt);
        if (!lock.Succeeded()) return false;
        JPH::Body& body = lock.GetBody();
        if (body.GetShape()->GetSubType() != JPH::EShapeSubType::HeightField) return false;
        auto* field = static_cast<JPH::HeightFieldShape*>(const_cast<JPH::Shape*>(body.GetShape()));
        if (x + width > field->GetSampleCount() || z + height > field->GetSampleCount()) return false;
        origin = from_jolt_position(body.GetPosition());
        updated_shape = field->Clone();
        updated_shape->SetHeights(x, z, width, height, patch.data(), width,
                                  impl_->temp_allocator, 0.996195f);
    }
    auto& body_interface = impl_->system.GetBodyInterface();
    body_interface.SetShape(slot->jolt, updated_shape, false, JPH::EActivation::Activate);
    const JPH::Vec3 min_point(origin.x + (static_cast<f32>(x) - 2.0f) * cell_size,
                              origin.y - 100.0f,
                              origin.z + (static_cast<f32>(z) - 2.0f) * cell_size);
    const JPH::Vec3 max_point(origin.x + (static_cast<f32>(x + width) + 2.0f) * cell_size,
                              origin.y + 100.0f,
                              origin.z + (static_cast<f32>(z + height) + 2.0f) * cell_size);
    body_interface.ActivateBodiesInAABox(JPH::AABox(min_point, max_point),
                                         JPH::BroadPhaseLayerFilter(),
                                         JPH::ObjectLayerFilter());
    return true;
}

void PhysicsWorld::destroy_body(BodyId id) {
    impl_->heightfield_cell_sizes.erase(id);
    for (auto it = impl_->hinged_tools.begin(); it != impl_->hinged_tools.end();) {
        if (it->second.body == id || it->second.anchor_body == id) {
            impl_->system.RemoveConstraint(it->second.constraint);
            it = impl_->hinged_tools.erase(it);
        } else {
            ++it;
        }
    }
    impl_->free_body(id);
    impl_->sync_stats(impl_->stats.active_bodies);
}

bool PhysicsWorld::is_valid(BodyId id) const { return impl_->slot(id) != nullptr; }

void PhysicsWorld::clear() {
    impl_->characters.clear();
    for (auto& [constraint_id, binding] : impl_->hinged_tools) {
        (void)constraint_id;
        impl_->system.RemoveConstraint(binding.constraint);
    }
    impl_->hinged_tools.clear();
    for (BodyId id : all_bodies()) impl_->free_body(id);
    impl_->heightfield_cell_sizes.clear();
    impl_->stable_index.clear();
    impl_->stats = PhysicsStats{};
    impl_->step_count = 0;
    impl_->accumulated_step_ms = 0.0;
}

// ---------------------------------------------------------------------------
// Transforms and velocities
// ---------------------------------------------------------------------------
Transform PhysicsWorld::get_transform(BodyId id) const {
    const BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return Transform{};
    JPH::RVec3 position;
    JPH::Quat rotation;
    impl_->system.GetBodyInterface().GetPositionAndRotation(slot->jolt, position, rotation);
    Transform t;
    t.position = from_jolt_position(position);
    t.rotation = from_jolt(rotation);
    return t;
}

void PhysicsWorld::set_transform(BodyId id, const Transform& transform, bool activate) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().SetPositionAndRotation(
        slot->jolt, to_jolt_position(transform.position), to_jolt(transform.rotation),
        activate ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
}

void PhysicsWorld::reset_transform(BodyId id, const Transform& transform) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().SetPositionAndRotation(
        slot->jolt, to_jolt_position(transform.position), to_jolt(transform.rotation),
        JPH::EActivation::Activate);
    impl_->system.GetBodyInterface().SetLinearAndAngularVelocity(
        slot->jolt, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    impl_->previous_positions[id & 0xFFFFu] = transform.position;
    impl_->previous_rotations[id & 0xFFFFu] = transform.rotation;
}

Vec3 PhysicsWorld::get_linear_velocity(BodyId id) const {
    const BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return Vec3(0.0f);
    return from_jolt(impl_->system.GetBodyInterface().GetLinearVelocity(slot->jolt));
}

void PhysicsWorld::set_linear_velocity(BodyId id, const Vec3& velocity) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().SetLinearVelocity(slot->jolt, to_jolt(velocity));
}

void PhysicsWorld::set_angular_velocity(BodyId id, const Vec3& velocity) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().SetAngularVelocity(slot->jolt, to_jolt(velocity));
}

void PhysicsWorld::apply_impulse(BodyId id, const Vec3& impulse) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().AddImpulse(slot->jolt, to_jolt(impulse));
}

void PhysicsWorld::apply_impulse_at(BodyId id, const Vec3& impulse, const Vec3& world_point) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().AddImpulse(slot->jolt, to_jolt(impulse),
                                                to_jolt_position(world_point));
}

void PhysicsWorld::apply_force(BodyId id, const Vec3& force) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().AddForce(slot->jolt, to_jolt(force));
}

void PhysicsWorld::apply_torque(BodyId id, const Vec3& torque) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().AddTorque(slot->jolt, to_jolt(torque));
}

namespace {

/// Jolt's BodyInterface intentionally has no mass/damping setters: those live on
/// Body/MotionProperties, reached through the lock interface. This helper wraps
/// that access once so the rest of the file stays readable.
template <typename Fn>
bool with_body_motion(JPH::PhysicsSystem& system, const JPH::BodyID& body_id, Fn&& fn) {
    const JPH::BodyLockInterfaceLocking& lock_interface = system.GetBodyLockInterface();
    JPH::BodyLockWrite lock(lock_interface, body_id);
    if (!lock.Succeeded()) return false;
    JPH::Body& body = lock.GetBody();
    JPH::MotionProperties* motion = body.GetMotionPropertiesUnchecked();
    if (motion == nullptr) return false;
    fn(body, *motion);
    return true;
}

}  // namespace

f32 PhysicsWorld::get_mass(BodyId id) const {
    const BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return 0.0f;
    f32 mass = 0.0f;
    with_body_motion(impl_->system, slot->jolt, [&mass](JPH::Body&, JPH::MotionProperties& m) {
        mass = 1.0f / std::max(1e-6f, m.GetInverseMass());
    });
    return mass;
}

void PhysicsWorld::set_mass(BodyId id, f32 mass_kg) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    with_body_motion(impl_->system, slot->jolt,
                     [mass_kg](JPH::Body& body, JPH::MotionProperties& motion) {
                         // Rebuild the full mass properties from the shape so the
                         // inertia tensor stays consistent with the new mass.
                         JPH::MassProperties properties =
                             body.GetShape()->GetMassProperties();
                         properties.ScaleToMass(std::max(0.01f, mass_kg));
                         motion.SetMassProperties(JPH::EAllowedDOFs::All, properties);
                     });
}

void PhysicsWorld::set_gravity_factor(BodyId id, f32 factor) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().SetGravityFactor(slot->jolt, factor);
}

void PhysicsWorld::set_linear_damping(BodyId id, f32 damping) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    with_body_motion(impl_->system, slot->jolt,
                     [damping](JPH::Body&, JPH::MotionProperties& m) {
                         m.SetLinearDamping(std::max(0.0f, damping));
                     });
}

void PhysicsWorld::set_angular_damping(BodyId id, f32 damping) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    with_body_motion(impl_->system, slot->jolt,
                     [damping](JPH::Body&, JPH::MotionProperties& m) {
                         m.SetAngularDamping(std::max(0.0f, damping));
                     });
}

bool PhysicsWorld::set_shape(BodyId id, const CollisionShapeDescription& description,
                             bool update_mass_properties) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr || slot->motion == BodyMotion::Static) return false;
    std::string error;
    if (!validate_shape(description, &error)) return false;
    JPH::ShapeRefC shape = build_shape(description, &error);
    if (shape == nullptr) return false;
    impl_->system.GetBodyInterface().SetShape(slot->jolt, shape, update_mass_properties,
                                              JPH::EActivation::Activate);
    return true;
}

ConstraintId PhysicsWorld::create_hinged_tool(BodyId id, const Vec3& world_anchor,
                                               const Vec3& world_axis,
                                               f32 min_angle_radians,
                                               f32 max_angle_radians,
                                               f32 max_torque_nm,
                                               BodyId anchor_body_id) {
    BodySlot* slot = impl_->slot(id);
    BodySlot* anchor_slot = anchor_body_id == kInvalidBodyId ? nullptr : impl_->slot(anchor_body_id);
    if (slot == nullptr || slot->motion != BodyMotion::Dynamic ||
        (anchor_body_id != kInvalidBodyId && anchor_slot == nullptr) || anchor_body_id == id ||
        !std::isfinite(world_anchor.x) || !std::isfinite(world_anchor.y) ||
        !std::isfinite(world_anchor.z) || !std::isfinite(max_torque_nm) ||
        max_torque_nm <= 0.0f || !std::isfinite(min_angle_radians) ||
        !std::isfinite(max_angle_radians) || min_angle_radians > max_angle_radians) {
        return kInvalidConstraintId;
    }
    Vec3 axis = world_axis;
    if (glm::length2(axis) < 1e-8f) return kInvalidConstraintId;
    axis = glm::normalize(axis);
    Vec3 normal = std::abs(axis.x) < 0.8f ? glm::cross(axis, Vec3(1.0f, 0.0f, 0.0f))
                                          : glm::cross(axis, Vec3(0.0f, 1.0f, 0.0f));
    normal = glm::normalize(normal);
    JPH::Ref<JPH::HingeConstraint> hinge;
    {
        JPH::BodyLockRead lock1(impl_->system.GetBodyLockInterface(), slot->jolt);
        if (!lock1.Succeeded()) return kInvalidConstraintId;
        JPH::HingeConstraintSettings settings;
        settings.mSpace = JPH::EConstraintSpace::WorldSpace;
        settings.mPoint1 = to_jolt_position(world_anchor);
        settings.mPoint2 = to_jolt_position(world_anchor);
        settings.mHingeAxis1 = to_jolt(axis);
        settings.mHingeAxis2 = to_jolt(axis);
        settings.mNormalAxis1 = to_jolt(normal);
        settings.mNormalAxis2 = to_jolt(normal);
        settings.mLimitsMin = std::clamp(min_angle_radians, -JPH::JPH_PI, 0.0f);
        settings.mLimitsMax = std::clamp(max_angle_radians, 0.0f, JPH::JPH_PI);
        settings.mMotorSettings = JPH::MotorSettings(3.0f, 0.8f, 0.0f,
                                                      std::clamp(max_torque_nm, 1.0f, 1000000.0f));
        JPH::TwoBodyConstraint* raw = nullptr;
        if (anchor_slot == nullptr) {
            raw = settings.Create(const_cast<JPH::Body&>(lock1.GetBody()),
                                  JPH::Body::sFixedToWorld);
        } else {
            JPH::BodyLockRead lock2(impl_->system.GetBodyLockInterface(), anchor_slot->jolt);
            if (!lock2.Succeeded()) return kInvalidConstraintId;
            raw = settings.Create(const_cast<JPH::Body&>(lock1.GetBody()),
                                  const_cast<JPH::Body&>(lock2.GetBody()));
        }
        auto* typed = static_cast<JPH::HingeConstraint*>(raw);
        if (typed == nullptr) return kInvalidConstraintId;
        hinge = typed;
    }
    impl_->system.AddConstraint(hinge);
    const ConstraintId constraint_id = impl_->next_constraint_id++;
    impl_->hinged_tools.emplace(constraint_id,
        Impl::HingedTool{hinge, id, anchor_body_id});
    return constraint_id;
}

void PhysicsWorld::set_hinged_tool_motor(ConstraintId id, f32 target_velocity_rad_s,
                                          f32 max_torque_nm, bool enabled) {
    const auto it = impl_->hinged_tools.find(id);
    if (it == impl_->hinged_tools.end()) return;
    JPH::HingeConstraint& hinge = *it->second.constraint;
    if (!std::isfinite(target_velocity_rad_s) || !std::isfinite(max_torque_nm)) {
        hinge.SetMotorState(JPH::EMotorState::Off);
        return;
    }
    const f32 torque = std::clamp(std::abs(max_torque_nm), 1.0f, 1000000.0f);
    hinge.GetMotorSettings().SetTorqueLimit(torque);

    // Taper commanded speed using a stopping-distance envelope. Jolt's hard
    // rotation limit is a final safety constraint, but a very high velocity
    // target can otherwise drive a heavy linkage beyond its travel before the
    // limit solver has time to remove the momentum.
    f32 target_velocity = std::clamp(target_velocity_rad_s, -8.0f, 8.0f);
    constexpr f32 kLimitMarginRadians = 0.02f;
    constexpr f32 kAngularDecelerationRadiansPerSecondSquared = 2.0f;
    const f32 angle = hinge.GetCurrentAngle();
    if (target_velocity > 0.0f) {
        const f32 remaining = std::max(
            0.0f, hinge.GetLimitsMax() - angle - kLimitMarginRadians);
        const f32 safe_speed = std::sqrt(
            2.0f * kAngularDecelerationRadiansPerSecondSquared * remaining);
        target_velocity = std::min(target_velocity, safe_speed);
    } else if (target_velocity < 0.0f) {
        const f32 remaining = std::max(
            0.0f, angle - hinge.GetLimitsMin() - kLimitMarginRadians);
        const f32 safe_speed = std::sqrt(
            2.0f * kAngularDecelerationRadiansPerSecondSquared * remaining);
        target_velocity = std::max(target_velocity, -safe_speed);
    }

    hinge.SetTargetAngularVelocity(target_velocity);
    hinge.SetMotorState(enabled ? JPH::EMotorState::Velocity : JPH::EMotorState::Off);
    activate(it->second.body);
}

f32 PhysicsWorld::get_hinged_tool_angle(ConstraintId id) const {
    const auto it = impl_->hinged_tools.find(id);
    return it == impl_->hinged_tools.end() ? 0.0f : it->second.constraint->GetCurrentAngle();
}

BodyMotion PhysicsWorld::motion_type(BodyId id) const {
    const BodySlot* slot = impl_->slot(id);
    return slot != nullptr ? slot->motion : BodyMotion::Static;
}

CollisionLayer PhysicsWorld::layer(BodyId id) const {
    const BodySlot* slot = impl_->slot(id);
    return slot != nullptr ? slot->layer : CollisionLayer::Static;
}

u64 PhysicsWorld::stable_id(BodyId id) const {
    const BodySlot* slot = impl_->slot(id);
    return slot != nullptr ? slot->stable_id : 0;
}

BodyId PhysicsWorld::find_by_stable_id(u64 stable_id) const {
    const auto it = impl_->stable_index.find(stable_id);
    return it != impl_->stable_index.end() ? it->second : kInvalidBodyId;
}

std::vector<BodyId> PhysicsWorld::all_bodies() const {
    std::vector<BodyId> out;
    out.reserve(impl_->slots.size());
    for (u32 i = 0; i < impl_->slots.size(); ++i) {
        if (impl_->slots[i].alive) {
            out.push_back((impl_->slots[i].generation << 16) | i);
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
BodyState PhysicsWorld::get_state(BodyId id) const {
    BodyState state;
    const BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return state;
    JPH::RVec3 position;
    JPH::Quat rotation;
    const auto& body_interface = impl_->system.GetBodyInterface();
    body_interface.GetPositionAndRotation(slot->jolt, position, rotation);
    state.position = from_jolt_position(position);
    state.rotation = from_jolt(rotation);
    state.linear_velocity = from_jolt(body_interface.GetLinearVelocity(slot->jolt));
    state.angular_velocity = from_jolt(body_interface.GetAngularVelocity(slot->jolt));
    state.previous_position = impl_->previous_positions[id & 0xFFFFu];
    state.previous_rotation = impl_->previous_rotations[id & 0xFFFFu];
    state.active = body_interface.IsActive(slot->jolt);
    return state;
}

void PhysicsWorld::begin_interpolation_pass() {
    for (auto& [id, character] : impl_->characters) {
        (void)id;
        character.previous_position = from_jolt_position(character.character->GetPosition());
    }
    for (usize i = 0; i < impl_->slots.size(); ++i) {
        if (!impl_->slots[i].alive) continue;
        JPH::RVec3 position;
        JPH::Quat rotation;
        impl_->system.GetBodyInterface().GetPositionAndRotation(impl_->slots[i].jolt, position,
                                                                rotation);
        impl_->previous_positions[i] = from_jolt_position(position);
        impl_->previous_rotations[i] = from_jolt(rotation);
    }
}

bool PhysicsWorld::is_active(BodyId id) const {
    const BodySlot* slot = impl_->slot(id);
    return slot != nullptr && impl_->system.GetBodyInterface().IsActive(slot->jolt);
}

void PhysicsWorld::activate(BodyId id) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().ActivateBody(slot->jolt);
}

void PhysicsWorld::deactivate(BodyId id) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr) return;
    impl_->system.GetBodyInterface().DeactivateBody(slot->jolt);
}

void PhysicsWorld::set_kinematic_target(BodyId id, const Transform& target,
                                        f32 duration_seconds) {
    BodySlot* slot = impl_->slot(id);
    if (slot == nullptr || slot->motion != BodyMotion::Kinematic) {
        AETHER_WARN("physics") << "set_kinematic_target requires a kinematic body";
        return;
    }
    auto& target_state = impl_->kinematic_targets[id & 0xFFFFu];
    target_state.from = get_transform(id);
    target_state.to = target;
    target_state.elapsed = 0.0f;
    target_state.duration = std::max(0.0f, duration_seconds);
    target_state.active = true;
    // Apply immediately for zero-duration moves (teleport semantics).
    if (target_state.duration <= 0.0f) {
        set_transform(id, target);
        target_state.active = false;
    }
}

// ---------------------------------------------------------------------------
// Simulation
// ---------------------------------------------------------------------------
void PhysicsWorld::step() {
    const auto start = std::chrono::steady_clock::now();
    impl_->animate_kinematics(settings_.fixed_timestep);
    impl_->system.Update(settings_.fixed_timestep, settings_.collision_steps,
                         &impl_->temp_allocator, &impl_->job_system);
    const auto end = std::chrono::steady_clock::now();
    const f64 ms = std::chrono::duration<f64, std::milli>(end - start).count();
    impl_->stats.last_step_ms = ms;
    impl_->accumulated_step_ms += ms;
    ++impl_->step_count;

    u32 active = 0;
    const auto& body_interface = impl_->system.GetBodyInterface();
    for (const BodySlot& slot : impl_->slots) {
        if (slot.alive && body_interface.IsActive(slot.jolt)) ++active;
    }
    impl_->sync_stats(active);
}

void PhysicsWorld::step_with_delta(f32 delta_seconds) {
    if (delta_seconds <= 0.0f) return;
    const u32 steps = std::max<u32>(
        1, static_cast<u32>(std::ceil(delta_seconds / settings_.fixed_timestep)));
    const f32 sub_dt = delta_seconds / static_cast<f32>(steps);
    for (u32 i = 0; i < steps; ++i) {
        impl_->animate_kinematics(sub_dt);
        impl_->system.Update(sub_dt, settings_.collision_steps, &impl_->temp_allocator,
                             &impl_->job_system);
    }
    impl_->stats.total_steps = impl_->step_count + steps;
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------
RaycastHit PhysicsWorld::raycast(const Ray& ray, f32 max_distance, CollisionLayer layer,
                                 BodyId ignore) const {
    RaycastHit hit;
    if (max_distance <= 0.0f) return hit;
    const Vec3 direction = glm::normalize(ray.direction);
    JPH::RRayCast jolt_ray(to_jolt_position(ray.origin),
                           to_jolt(direction * max_distance));
    JPH::RayCastResult result;
    JPH::BroadPhaseLayerFilter broad_phase_filter;
    auto* ignore_slot = ignore != kInvalidBodyId ? impl_->slot(ignore) : nullptr;
    struct IgnoreFilter final : JPH::BodyFilter {
        const BodySlot* slot = nullptr;
        [[nodiscard]] bool ShouldCollide(const JPH::BodyID& id) const override {
            return slot == nullptr || id != slot->jolt;
        }
        [[nodiscard]] bool ShouldCollideLocked(const JPH::Body&) const override { return true; }
    };
    IgnoreFilter body_filter;
    body_filter.slot = ignore_slot;
    // Layer filter: static layer means "world only", used by interaction rays.
    struct LayerFilter final : JPH::ObjectLayerFilter {
        CollisionLayer layer = CollisionLayer::Static;
        [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer object_layer) const override {
            if (layer == CollisionLayer::Static) return object_layer == 0;
            if (layer == CollisionLayer::Dynamic) return object_layer == 1;
            return true;
        }
    };
    LayerFilter layer_filter;
    layer_filter.layer = layer;
    if (!impl_->system.GetNarrowPhaseQuery().CastRay(jolt_ray, result, broad_phase_filter,
                                                     layer_filter, body_filter)) {
        return hit;
    }
    hit.hit = true;
    hit.distance = result.mFraction * max_distance;
    hit.fraction = result.mFraction;
    hit.position = ray.origin + direction * hit.distance;
    for (usize i = 0; i < impl_->slots.size(); ++i) {
        const BodySlot& slot = impl_->slots[i];
        if (slot.alive && slot.jolt == result.mBodyID) {
            hit.body = (slot.generation << 16) | static_cast<u32>(i);
            break;
        }
    }
    {
        JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), result.mBodyID);
        if (lock.Succeeded())
            hit.normal = from_jolt(lock.GetBody().GetWorldSpaceSurfaceNormal(
                result.mSubShapeID2, to_jolt_position(hit.position)));
        else
            hit.normal = -direction;
    }
    return hit;
}

RaycastHit PhysicsWorld::raycast_all(const Ray& ray, f32 max_distance,
                                     BodyId ignore, BodyId ignore_second) const {
    RaycastHit hit;
    if (max_distance <= 0.0f) return hit;
    const Vec3 direction = glm::normalize(ray.direction);
    JPH::RRayCast jolt_ray(to_jolt_position(ray.origin), to_jolt(direction * max_distance));
    JPH::RayCastResult result;
    JPH::BroadPhaseLayerFilter broad_phase_filter;
    auto* ignore_slot = ignore != kInvalidBodyId ? impl_->slot(ignore) : nullptr;
    auto* ignore_slot_second =
        ignore_second != kInvalidBodyId ? impl_->slot(ignore_second) : nullptr;
    struct IgnoreFilter final : JPH::BodyFilter {
        const BodySlot* slot = nullptr;
        const BodySlot* slot_second = nullptr;
        [[nodiscard]] bool ShouldCollide(const JPH::BodyID& id) const override {
            if (slot != nullptr && id == slot->jolt) return false;
            if (slot_second != nullptr && id == slot_second->jolt) return false;
            return true;
        }
        [[nodiscard]] bool ShouldCollideLocked(const JPH::Body&) const override { return true; }
    };
    IgnoreFilter body_filter;
    body_filter.slot = ignore_slot;
    body_filter.slot_second = ignore_slot_second;
    if (!impl_->system.GetNarrowPhaseQuery().CastRay(jolt_ray, result, broad_phase_filter,
                                                     JPH::ObjectLayerFilter(), body_filter)) {
        return hit;
    }
    hit.hit = true;
    hit.distance = result.mFraction * max_distance;
    hit.fraction = result.mFraction;
    hit.position = ray.origin + direction * hit.distance;
    for (usize i = 0; i < impl_->slots.size(); ++i) {
        if (impl_->slots[i].alive && impl_->slots[i].jolt == result.mBodyID) {
            hit.body = (impl_->slots[i].generation << 16) | static_cast<u32>(i);
            break;
        }
    }
    {
        JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), result.mBodyID);
        if (lock.Succeeded())
            hit.normal = from_jolt(lock.GetBody().GetWorldSpaceSurfaceNormal(
                result.mSubShapeID2, to_jolt_position(hit.position)));
        else
            hit.normal = -direction;
    }
    return hit;
}

RaycastHit PhysicsWorld::sweep_sphere(const Vec3& origin, f32 radius,
                                     const Vec3& displacement, BodyId ignore,
                                     BodyId ignore_second) const {
    RaycastHit hit;
    if (!impl_ || !is_finite(origin) || !is_finite(displacement) ||
        !(radius > 0.0f) || !std::isfinite(radius)) return hit;
    const f32 length = glm::length(displacement);
    if (length <= 1e-6f) return hit;

    const BodySlot* ignored = ignore != kInvalidBodyId ? impl_->slot(ignore) : nullptr;
    const BodySlot* ignored_second = ignore_second != kInvalidBodyId ? impl_->slot(ignore_second) : nullptr;
    struct IgnoreFilter final : JPH::BodyFilter {
        const BodySlot* first = nullptr;
        const BodySlot* second = nullptr;
        bool ShouldCollide(const JPH::BodyID& id) const override {
            return (first == nullptr || id != first->jolt) &&
                   (second == nullptr || id != second->jolt);
        }
        bool ShouldCollideLocked(const JPH::Body&) const override { return true; }
    } body_filter;
    body_filter.first = ignored;
    body_filter.second = ignored_second;

    JPH::SphereShape sphere(radius);
    sphere.SetEmbedded();
    const JPH::RShapeCast cast(&sphere, JPH::Vec3::sOne(),
        JPH::RMat44::sTranslation(to_jolt_position(origin)), to_jolt(displacement));
    JPH::ShapeCastSettings settings;
    settings.mUseShrunkenShapeAndConvexRadius = true;
    settings.mReturnDeepestPoint = true;
    struct Closest final : JPH::CastShapeCollector {
        JPH::ShapeCastResult result;
        Closest() { result.mFraction = 1.0f; }
        void AddHit(const JPH::ShapeCastResult& candidate) override {
            if (candidate.mFraction < result.mFraction) {
                result = candidate;
                UpdateEarlyOutFraction(candidate.mFraction);
            }
        }
    } collector;
    impl_->system.GetNarrowPhaseQuery().CastShape(cast, settings,
        cast.mCenterOfMassStart.GetTranslation(), collector,
        JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(), body_filter);
    if (collector.result.mFraction >= 1.0f) return hit;

    hit.hit = true;
    hit.fraction = collector.result.mFraction;
    hit.distance = length * hit.fraction;
    hit.position = origin + displacement * hit.fraction;
    hit.normal = -from_jolt(collector.result.mPenetrationAxis.Normalized());
    for (usize i = 0; i < impl_->slots.size(); ++i) {
        const BodySlot& slot = impl_->slots[i];
        if (slot.alive && slot.jolt == collector.result.mBodyID2) {
            hit.body = (slot.generation << 16) | static_cast<u32>(i);
            break;
        }
    }
    return hit;
}

void PhysicsWorld::query_sphere(const Vec3& center, f32 radius,
                                const std::function<void(BodyId)>& visitor) const {
    for (const BodyId id : overlap_sphere(center, radius)) visitor(id);
}

std::vector<BodyId> PhysicsWorld::overlap_sphere(const Vec3& center, f32 radius) const {
    std::vector<BodyId> out;
    if (radius <= 0.0f) return out;
    // Broadphase AABB query first, then precise distance check in our own space.
    const JPH::AABox box(to_jolt(center - Vec3(radius)), to_jolt(center + Vec3(radius)));
    struct Collector final : JPH::CollideShapeBodyCollector {
        std::vector<JPH::BodyID>* body_ids = nullptr;
        void AddHit(const JPH::BodyID& inBodyID) override { body_ids->push_back(inBodyID); }
    };
    std::vector<JPH::BodyID> candidates;
    Collector collector;
    collector.body_ids = &candidates;
    impl_->system.GetBroadPhaseQuery().CollideAABox(box, collector);

    const Vec3 center_world = center;
    for (usize i = 0; i < impl_->slots.size(); ++i) {
        const BodySlot& slot = impl_->slots[i];
        if (!slot.alive) continue;
        if (std::find(candidates.begin(), candidates.end(), slot.jolt) == candidates.end()) {
            continue;
        }
        const Transform t = get_transform((slot.generation << 16) | static_cast<u32>(i));
        // Body origin check; precise shape overlap is not needed for gameplay
        // probes (interaction reach), and this stays allocation-light.
        if (glm::distance(t.position, center_world) <= radius + 0.5f) {
            out.push_back((slot.generation << 16) | static_cast<u32>(i));
        }
    }
    return out;
}

void PhysicsWorld::set_contact_listener(
    std::function<void(BodyId, BodyId, const Vec3&, f32)> listener) {
    impl_->user_contact_listener = std::move(listener);
}

// ---------------------------------------------------------------------------
// Configuration and stats
// ---------------------------------------------------------------------------
void PhysicsWorld::set_gravity(const Vec3& gravity) {
    settings_.gravity = gravity;
    impl_->system.SetGravity(to_jolt(gravity));
}

PhysicsStats PhysicsWorld::stats() const { return impl_->stats; }

void* PhysicsWorld::native_world() { return &impl_->system; }
const void* PhysicsWorld::native_world() const { return &impl_->system; }

bool PhysicsWorld::validate_shape(const CollisionShapeDescription& shape,
                                  std::string* why_not) {
    return shape.validate(why_not);
}

// ---------------------------------------------------------------------------
// AETHER vehicle facade. Jolt types and handles remain in this translation unit.
// ---------------------------------------------------------------------------
namespace {

/// Lets a wheel probe both the static (terrain, outpost floors) and the moving
/// (props, debris) broadphase layers. See Impl::wheel_broad_phase_filter.
struct WheelBroadPhaseFilter final : JPH::BroadPhaseLayerFilter {
    [[nodiscard]] bool ShouldCollide(JPH::BroadPhaseLayer layer) const override {
        return layer.GetValue() <= 1;
    }
};

/// Object layers a wheel may land on. Layer 0 is terrain/static, 1 is dynamic
/// props, 4 is debris. Vehicles (3) and players (2) are skipped: driving over a
/// crate is a suspension event, driving into another chassis is not.
struct WheelObjectLayerFilter final : JPH::ObjectLayerFilter {
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer layer) const override {
        return layer == 0 || layer == 1 || layer == 4;
    }
};

}  // namespace

struct Vehicle::Impl {
    PhysicsWorld* world = nullptr;
    BodyId chassis_id = kInvalidBodyId;
    JPH::Ref<JPH::VehicleConstraint> constraint;
    JPH::Ref<JPH::VehicleCollisionTesterRay> collision_tester;
    SurfaceGripProvider surface_grip_provider;
    /// Chassis mass and timestep, cached so wheel_states() can turn Jolt's
    /// per-unit-mass suspension lambda into Newtons.
    f32 chassis_mass = 1.0f;
    f32 fixed_dt = 1.0f / 60.0f;

    /// Filters handed to the wheel collision tester.
    ///
    /// A wheel must find ground wherever it is drivable: the terrain heightfield
    /// and the outpost live in the static broadphase layer, props and debris in
    /// the moving one. Jolt's default filter is derived from the tester's own
    /// object layer through the PhysicsSystem's filters, and AETHER's
    /// `AetherObjectVsBroadPhaseLayerFilter` says "layer 0 vs the static
    /// broadphase layer = false" (that rule exists so static bodies are not tested
    /// against each other in the narrowphase). Reusing it here made every wheel ray
    /// pass through the ground, so these override it and accept both broadphase
    /// layers, then reject the vehicle layer (other cars) in the narrowphase.
    WheelBroadPhaseFilter wheel_broad_phase_filter;
    WheelObjectLayerFilter wheel_object_layer_filter;
};

Vehicle::Vehicle(PhysicsWorld& world, const VehicleDefinition& definition)
    : impl_(std::make_unique<Impl>()) {
    impl_->world = &world;
    impl_->chassis_id = definition.chassis;
    impl_->fixed_dt = world.fixed_timestep();
    PhysicsWorld::Impl& physics = *world.impl_;
    BodySlot* chassis_slot = physics.slot(definition.chassis);
    if (chassis_slot == nullptr || chassis_slot->motion != BodyMotion::Dynamic) {
        impl_.reset();
        return;
    }

    JPH::BodyLockWrite body_lock(physics.system.GetBodyLockInterface(), chassis_slot->jolt);
    if (!body_lock.Succeeded()) {
        impl_.reset();
        return;
    }
    // Wheel loads are reported in Newtons and Jolt's suspension lambda is a
    // per-unit-mass impulse coefficient, so the chassis mass is needed. Read it
    // from the locked body, which is the authoritative value the mass override in
    // create_body() produced; doing it before the lock got a null body and a
    // hard-coded 1.0 kg.
    const JPH::MotionProperties* chassis_motion = body_lock.GetBody().GetMotionProperties();
    const f32 chassis_inverse_mass =
        chassis_motion != nullptr ? chassis_motion->GetInverseMass() : 0.0f;
    impl_->chassis_mass = chassis_inverse_mass > 0.0f ? 1.0f / chassis_inverse_mass : 1.0f;

    JPH::VehicleConstraintSettings settings;
    settings.mUp = JPH::Vec3::sAxisY();
    settings.mForward = JPH::Vec3::sAxisZ();
    // Jolt holds the vehicle upright beyond this angle by applying a corrective
    // impulse, which is what stops a bad landing from ending on the roof. It is
    // a hard limit, not the damping the old vehicle relied on.
    settings.mMaxPitchRollAngle = std::clamp(definition.max_pitch_roll_angle_radians,
                                             0.0f, JPH::JPH_PI);
    auto controller_settings = new JPH::WheeledVehicleControllerSettings();
    // Torque and drivetrain come from the definition. They used to be literals
    // here, which meant every vehicle in the project was a 420 N*m rear-wheel
    // drive hatchback no matter what the caller asked for.
    controller_settings->mEngine.mMaxTorque = std::max(0.0f, definition.engine_max_torque_nm);
    // Engine speed band. Left at Jolt's 1000-6000 car defaults a machine reaches
    // road-car speeds, which is both wrong for the vehicle and the reason it used
    // to launch off every terrain step at full throttle.
    controller_settings->mEngine.mMinRPM = std::max(1.0f, definition.engine_min_rpm);
    controller_settings->mEngine.mMaxRPM =
        std::max(controller_settings->mEngine.mMinRPM + 1.0f, definition.engine_max_rpm);
    if (!definition.forward_gear_ratios.empty()) {
        JPH::Array<float> ratios;
        for (f32 ratio : definition.forward_gear_ratios) {
            if (ratio > 0.0f) ratios.push_back(ratio);
        }
        if (!ratios.empty()) controller_settings->mTransmission.mGearRatios = ratios;
    }
    controller_settings->mEngine.mNormalizedTorque.Clear();
    controller_settings->mEngine.mNormalizedTorque.AddPoint(0.0f, 0.65f);
    controller_settings->mEngine.mNormalizedTorque.AddPoint(0.45f, 1.0f);
    controller_settings->mEngine.mNormalizedTorque.AddPoint(1.0f, 0.72f);
    if (definition.differentials.empty()) {
        // Historical default: one driven rear axle.
        JPH::VehicleDifferentialSettings rear_diff;
        rear_diff.mLeftWheel = 2;
        rear_diff.mRightWheel = 3;
        rear_diff.mDifferentialRatio = 3.42f;
        rear_diff.mEngineTorqueRatio = 1.0f;
        controller_settings->mDifferentials.push_back(rear_diff);
    } else {
        for (const VehicleDifferentialConfig& differential : definition.differentials) {
            JPH::VehicleDifferentialSettings jolt_diff;
            jolt_diff.mLeftWheel = differential.left_wheel;
            jolt_diff.mRightWheel = differential.right_wheel;
            jolt_diff.mDifferentialRatio = std::max(0.01f, differential.differential_ratio);
            jolt_diff.mEngineTorqueRatio = std::clamp(differential.engine_torque_ratio, 0.0f, 1.0f);
            controller_settings->mDifferentials.push_back(jolt_diff);
        }
    }
    settings.mController = controller_settings;

    for (const VehicleWheelConfig& wheel : definition.wheels) {
        if (wheel.radius <= 0.0f || wheel.width <= 0.0f ||
            wheel.suspension_min_length < 0.0f ||
            wheel.suspension_max_length <= wheel.suspension_min_length ||
            wheel.suspension_frequency_hz <= 0.0f || wheel.suspension_damping < 0.0f) {
            impl_.reset();
            return;
        }
        auto wheel_settings = new JPH::WheelSettingsWV();
        wheel_settings->mPosition = to_jolt(wheel.attachment);
        wheel_settings->mRadius = wheel.radius;
        wheel_settings->mWidth = wheel.width;
        wheel_settings->mSuspensionMinLength = wheel.suspension_min_length;
        wheel_settings->mSuspensionMaxLength = wheel.suspension_max_length;
        wheel_settings->mSuspensionSpring = JPH::SpringSettings(
            JPH::ESpringMode::FrequencyAndDamping, wheel.suspension_frequency_hz,
            wheel.suspension_damping);
        wheel_settings->mMaxSteerAngle = wheel.max_steer_angle_radians;
        wheel_settings->mMaxBrakeTorque = wheel.max_brake_torque_nm;
        wheel_settings->mMaxHandBrakeTorque = wheel.max_handbrake_torque_nm;
        // Scale Jolt's validated default curve shape rather than inventing a new
        // tire model. The x coordinates are slip ratio and slip angle degrees.
        const f32 longitudinal_scale = std::max(0.0f, wheel.longitudinal_friction);
        const f32 lateral_scale = std::max(0.0f, wheel.lateral_friction);
        wheel_settings->mLongitudinalFriction.Clear();
        wheel_settings->mLongitudinalFriction.AddPoint(0.0f, 0.0f);
        wheel_settings->mLongitudinalFriction.AddPoint(0.06f, 1.2f * longitudinal_scale);
        wheel_settings->mLongitudinalFriction.AddPoint(0.2f, 1.0f * longitudinal_scale);
        wheel_settings->mLongitudinalFriction.AddPoint(3.0f, 0.8f * longitudinal_scale);
        wheel_settings->mLateralFriction.Clear();
        wheel_settings->mLateralFriction.AddPoint(0.0f, 0.0f);
        wheel_settings->mLateralFriction.AddPoint(3.0f, 1.2f * lateral_scale);
        wheel_settings->mLateralFriction.AddPoint(20.0f, 1.0f * lateral_scale);
        wheel_settings->mLateralFriction.AddPoint(45.0f, 0.8f * lateral_scale);
        settings.mWheels.push_back(wheel_settings);
    }

    // Wheels are added above, so the bar indices now refer to real wheels.
    for (const VehicleAntiRollBarConfig& bar : definition.anti_roll_bars) {
        if (bar.stiffness <= 0.0f) continue;
        if (bar.left_wheel < 0 || bar.right_wheel < 0 ||
            bar.left_wheel >= static_cast<int>(settings.mWheels.size()) ||
            bar.right_wheel >= static_cast<int>(settings.mWheels.size()) ||
            bar.left_wheel == bar.right_wheel) {
            continue;
        }
        JPH::VehicleAntiRollBar anti_roll;
        anti_roll.mLeftWheel = bar.left_wheel;
        anti_roll.mRightWheel = bar.right_wheel;
        anti_roll.mStiffness = bar.stiffness;
        settings.mAntiRollBars.push_back(anti_roll);
    }

    impl_->constraint = new JPH::VehicleConstraint(body_lock.GetBody(), settings);
    // Which layer the wheel rays are allowed to hit.
    //
    // `VehicleCollisionTesterRay` filters to exactly one object layer, and this was
    // hard-coded to 3 - the Vehicle layer. The wheels therefore only ever cast at
    // other vehicles: they could not see the terrain, the outpost or anything else,
    // so the suspension never found ground within its ray length. Jolt then reports
    // the wheels as unsupported, `in_contact` goes false on flat sand, and the
    // chassis is only caught by its own box collider hitting the heightfield - a
    // per-contact impulse that ramps the machine up slopes and over pad edges
    // instead of a suspension rolling over them. That is the hopping.
    //
    // 0 (Static) is the layer the terrain and the outpost live on; a wheel must not
    // be blocked by a crate or by another vehicle's body.
    impl_->collision_tester = new JPH::VehicleCollisionTesterRay(
        static_cast<JPH::ObjectLayer>(0), JPH::Vec3::sAxisY());
    // The tester derives its filters from the object layer above via the
    // PhysicsSystem's filters, and those reject "static vs static" so that static
    // bodies never enter the narrowphase against each other. For a wheel ray that
    // rule is fatal - it means the ray cannot hit the terrain. Override both
    // filters so wheels test against terrain plus props and skip other vehicles.
    impl_->collision_tester->SetBroadPhaseLayerFilter(&impl_->wheel_broad_phase_filter);
    impl_->collision_tester->SetObjectLayerFilter(&impl_->wheel_object_layer_filter);
    impl_->constraint->SetVehicleCollisionTester(impl_->collision_tester);
    Impl* vehicle_impl = impl_.get();
    impl_->constraint->SetCombineFriction(
        [vehicle_impl](JPH::uint wheel_index, float& longitudinal, float& lateral,
                       const JPH::Body& surface_body, const JPH::SubShapeID&) {
            const f32 body_friction = std::max(0.0f, surface_body.GetFriction());
            longitudinal = std::sqrt(std::max(0.0f, longitudinal) * body_friction);
            lateral = std::sqrt(std::max(0.0f, lateral) * body_friction);
            if (!vehicle_impl->surface_grip_provider || wheel_index >= 4) return;
            const JPH::Wheel* wheel = vehicle_impl->constraint->GetWheel(wheel_index);
            if (wheel == nullptr || !wheel->HasContact()) return;
            const Vec3 contact = from_jolt_position(wheel->GetContactPosition());
            const SurfaceGrip grip = vehicle_impl->surface_grip_provider(contact, wheel_index);
            const auto bounded_scale = [](f32 scale) {
                return scale >= 0.0f ? std::min(scale, 4.0f) : 0.0f;
            };
            longitudinal *= bounded_scale(grip.longitudinal);
            lateral *= bounded_scale(grip.lateral);
        });
    physics.system.AddConstraint(impl_->constraint);
    physics.system.AddStepListener(impl_->constraint);
}

Vehicle::~Vehicle() {
    if (!impl_ || !impl_->constraint || impl_->world == nullptr) return;
    JPH::PhysicsSystem& system = impl_->world->impl_->system;
    system.RemoveStepListener(impl_->constraint);
    system.RemoveConstraint(impl_->constraint);
}

bool Vehicle::valid() const {
    return impl_ != nullptr && impl_->constraint != nullptr;
}

void Vehicle::set_surface_grip_provider(SurfaceGripProvider provider) {
    if (impl_) impl_->surface_grip_provider = std::move(provider);
}

void Vehicle::set_controls(const VehicleControls& controls) {
    if (!impl_ || !impl_->constraint) return;
    auto* controller = static_cast<JPH::WheeledVehicleController*>(impl_->constraint->GetController());
    if (controller == nullptr) return;
    const VehicleControls bounded{
        std::clamp(controls.throttle, -1.0f, 1.0f),
        std::clamp(controls.steering, -1.0f, 1.0f),
        std::clamp(controls.brake, 0.0f, 1.0f),
        std::clamp(controls.handbrake, 0.0f, 1.0f)};
    controller->SetDriverInput(bounded.throttle, bounded.steering, bounded.brake,
                                bounded.handbrake);
    // Jolt may put the chassis to sleep while parked. Driver input is a real
    // wake-up event; otherwise the wheel step listener can update wheel spin
    // while the chassis remains immobile.
    if (bounded.throttle != 0.0f || bounded.steering != 0.0f ||
        bounded.brake != 0.0f || bounded.handbrake != 0.0f) {
        impl_->world->activate(impl_->chassis_id);
    }
}

std::array<VehicleWheelState, 4> Vehicle::wheel_states() const {
    std::array<VehicleWheelState, 4> states{};
    if (!impl_ || !impl_->constraint) return states;
    for (u32 i = 0; i < states.size(); ++i) {
        const auto* wheel = static_cast<const JPH::WheelWV*>(impl_->constraint->GetWheel(i));
        if (wheel == nullptr) continue;
        states[i].in_contact = wheel->HasContact();
        states[i].suspension_length = wheel->GetSuspensionLength();
        states[i].angular_velocity = wheel->GetAngularVelocity();
        states[i].longitudinal_slip = wheel->mLongitudinalSlip;
        states[i].lateral_slip = wheel->mLateralSlip;
        states[i].longitudinal_friction = wheel->mCombinedLongitudinalFriction;
        states[i].lateral_friction = wheel->mCombinedLateralFriction;
        states[i].normal_impulse = wheel->GetSuspensionLambda();
        // Jolt's GetSuspensionLambda() is an already-mass-scaled impulse
        // coefficient: divided by dt it is the wheel load in Newtons, and the four
        // values sum to mass * gravity at rest. Verified at 900 kg and at the
        // excavator's 4.2 t by Tests/Physics/VehicleHandlingTests.
        //
        // The old expression also multiplied by the chassis mass, so it reported
        // 172 MN of wheel load on the 4.2 t machine instead of 41 kN - a factor of
        // 4175 - while gameplay code consumed it to size wheel ruts. The header
        // documented the "sums to mass * gravity" invariant but nothing asserted
        // it, which is why it survived.
        states[i].normal_force_newtons = states[i].normal_impulse / impl_->fixed_dt;
        states[i].longitudinal_impulse = wheel->GetLongitudinalLambda();
        if (wheel->HasContact()) {
            states[i].contact_longitudinal = from_jolt(wheel->GetContactLongitudinal());
            states[i].contact_position = from_jolt_position(wheel->GetContactPosition());
        }
    }
    return states;
}

BodyId Vehicle::chassis() const {
    return impl_ ? impl_->chassis_id : kInvalidBodyId;
}

}  // namespace aether

namespace aether {

// ---------------------------------------------------------------------------
// Tracked vehicle (crawler) wrapper
// ---------------------------------------------------------------------------

struct TrackedVehicle::Impl {
    PhysicsWorld* world = nullptr;
    BodyId chassis_id = kInvalidBodyId;
    JPH::Ref<JPH::VehicleConstraint> constraint;
    JPH::Ref<JPH::VehicleCollisionTesterRay> collision_tester;
    SurfaceGripProvider surface_grip_provider;
    std::vector<u32> wheel_sides;
    std::vector<f32> wheel_radii;
    std::vector<f32> wheel_widths;
    f32 fixed_dt = 1.0f / 60.0f;
    WheelBroadPhaseFilter wheel_broad_phase_filter;
    WheelObjectLayerFilter wheel_object_layer_filter;
};

TrackedVehicle::TrackedVehicle(PhysicsWorld& world,
                               const TrackedVehicleDefinition& definition)
    : impl_(std::make_unique<Impl>()) {
    if (definition.chassis == kInvalidBodyId ||
        definition.wheels.empty() ||
        definition.left_track_wheels.empty() ||
        definition.right_track_wheels.empty() ||
        definition.left_driven_wheel >= definition.wheels.size() ||
        definition.right_driven_wheel >= definition.wheels.size()) {
        impl_.reset();
        return;
    }

    impl_->world = &world;
    impl_->chassis_id = definition.chassis;
    impl_->fixed_dt = world.fixed_timestep();

    PhysicsWorld::Impl& physics = *world.impl_;
    BodySlot* chassis_slot = physics.slot(definition.chassis);
    if (chassis_slot == nullptr || chassis_slot->motion != BodyMotion::Dynamic) {
        impl_.reset();
        return;
    }

    JPH::BodyLockWrite body_lock(physics.system.GetBodyLockInterface(), chassis_slot->jolt);
    if (!body_lock.Succeeded()) {
        impl_.reset();
        return;
    }

    JPH::VehicleConstraintSettings settings;
    settings.mUp = JPH::Vec3::sAxisY();
    settings.mForward = JPH::Vec3::sAxisZ();
    settings.mMaxPitchRollAngle = std::clamp(
        definition.max_pitch_roll_angle_radians, 0.0f, JPH::JPH_PI);

    auto* controller_settings = new JPH::TrackedVehicleControllerSettings();
    controller_settings->mEngine.mMaxTorque =
        std::max(0.0f, definition.engine_max_torque_nm);
    controller_settings->mEngine.mMinRPM = std::max(1.0f, definition.engine_min_rpm);
    controller_settings->mEngine.mMaxRPM =
        std::max(controller_settings->mEngine.mMinRPM + 1.0f,
                 definition.engine_max_rpm);
    controller_settings->mEngine.mNormalizedTorque.Clear();
    controller_settings->mEngine.mNormalizedTorque.AddPoint(0.0f, 0.68f);
    controller_settings->mEngine.mNormalizedTorque.AddPoint(0.45f, 1.0f);
    controller_settings->mEngine.mNormalizedTorque.AddPoint(1.0f, 0.70f);
    controller_settings->mTransmission.mMode = JPH::ETransmissionMode::Auto;
    controller_settings->mTransmission.mGearRatios = {definition.forward_gear_ratio};
    controller_settings->mTransmission.mReverseGearRatios = {definition.reverse_gear_ratio};
    controller_settings->mTransmission.mShiftUpRPM =
        std::max(definition.engine_min_rpm + 100.0f, definition.engine_max_rpm * 0.82f);
    controller_settings->mTransmission.mShiftDownRPM =
        std::max(definition.engine_min_rpm + 50.0f, definition.engine_max_rpm * 0.42f);
    controller_settings->mTransmission.mClutchStrength = 14.0f;

    // VehicleConstraint owns the selected controller through this Ref. Without
    // assigning the tracked settings, Jolt constructs its default controller,
    // while AETHER later treats it as TrackedVehicleController (undefined behavior).
    settings.mController = controller_settings;

    auto configure_track = [&](JPH::ETrackSide side,
                               const std::vector<u32>& wheel_indices,
                               u32 driven_wheel) -> bool {
        JPH::VehicleTrackSettings& track =
            controller_settings->mTracks[static_cast<int>(side)];
        if (std::find(wheel_indices.begin(), wheel_indices.end(), driven_wheel) ==
            wheel_indices.end()) return false;
        track.mDrivenWheel = driven_wheel;
        track.mInertia = std::max(0.1f, definition.track_inertia);
        track.mAngularDamping = std::max(0.0f, definition.track_angular_damping);
        track.mMaxBrakeTorque = std::max(0.0f, definition.max_brake_torque_nm);
        track.mDifferentialRatio = std::max(0.01f, definition.differential_ratio);
        for (u32 index : wheel_indices) {
            if (index >= definition.wheels.size()) return false;
            track.mWheels.push_back(index);
            impl_->wheel_sides.resize(definition.wheels.size(), 0);
            impl_->wheel_sides[index] = side == JPH::ETrackSide::Left ? 0u : 1u;
        }
        return true;
    };
    if (!configure_track(JPH::ETrackSide::Left, definition.left_track_wheels,
                         definition.left_driven_wheel) ||
        !configure_track(JPH::ETrackSide::Right, definition.right_track_wheels,
                         definition.right_driven_wheel)) {
        impl_.reset();
        return;
    }

    impl_->wheel_radii.reserve(definition.wheels.size());
    impl_->wheel_widths.reserve(definition.wheels.size());
    for (const TrackedWheelConfig& wheel : definition.wheels) {
        if (!std::isfinite(wheel.radius) || !std::isfinite(wheel.width) ||
            wheel.radius <= 0.0f || wheel.width <= 0.0f ||
            wheel.suspension_min_length < 0.0f ||
            wheel.suspension_max_length <= wheel.suspension_min_length ||
            wheel.suspension_frequency_hz <= 0.0f ||
            wheel.suspension_damping < 0.0f) {
            impl_.reset();
            return;
        }
        auto* wheel_settings = new JPH::WheelSettingsTV();
        wheel_settings->mPosition = to_jolt(wheel.attachment);
        wheel_settings->mSuspensionDirection = -JPH::Vec3::sAxisY();
        wheel_settings->mSteeringAxis = JPH::Vec3::sAxisY();
        wheel_settings->mWheelUp = JPH::Vec3::sAxisY();
        wheel_settings->mWheelForward = JPH::Vec3::sAxisZ();
        wheel_settings->mRadius = wheel.radius;
        wheel_settings->mWidth = wheel.width;
        wheel_settings->mSuspensionMinLength = wheel.suspension_min_length;
        wheel_settings->mSuspensionMaxLength = wheel.suspension_max_length;
        wheel_settings->mSuspensionSpring = JPH::SpringSettings(
            JPH::ESpringMode::FrequencyAndDamping,
            wheel.suspension_frequency_hz, wheel.suspension_damping);
        wheel_settings->mLongitudinalFriction =
            std::max(0.0f, wheel.longitudinal_friction);
        wheel_settings->mLateralFriction = std::max(0.0f, wheel.lateral_friction);
        wheel_settings->mEnableSuspensionForcePoint = true;
        wheel_settings->mSuspensionForcePoint = to_jolt(
            wheel.attachment + Vec3(0.0f, -wheel.suspension_max_length, 0.0f));
        settings.mWheels.push_back(wheel_settings);
        impl_->wheel_radii.push_back(wheel.radius);
        impl_->wheel_widths.push_back(wheel.width);
    }

    impl_->constraint = new JPH::VehicleConstraint(body_lock.GetBody(), settings);
    impl_->collision_tester = new JPH::VehicleCollisionTesterRay(
        static_cast<JPH::ObjectLayer>(0), JPH::Vec3::sAxisY());
    impl_->collision_tester->SetBroadPhaseLayerFilter(&impl_->wheel_broad_phase_filter);
    impl_->collision_tester->SetObjectLayerFilter(&impl_->wheel_object_layer_filter);
    impl_->constraint->SetVehicleCollisionTester(impl_->collision_tester);

    Impl* vehicle_impl = impl_.get();
    impl_->constraint->SetCombineFriction(
        [vehicle_impl](JPH::uint wheel_index, float& longitudinal, float& lateral,
                       const JPH::Body& surface_body, const JPH::SubShapeID&) {
            const f32 body_friction = std::max(0.0f, surface_body.GetFriction());
            longitudinal = std::sqrt(std::max(0.0f, longitudinal) * body_friction);
            lateral = std::sqrt(std::max(0.0f, lateral) * body_friction);
            if (!vehicle_impl->surface_grip_provider ||
                wheel_index >= vehicle_impl->wheel_sides.size()) return;
            const JPH::Wheel* wheel = vehicle_impl->constraint->GetWheel(wheel_index);
            if (wheel == nullptr || !wheel->HasContact()) return;
            const SurfaceGrip grip = vehicle_impl->surface_grip_provider(
                from_jolt_position(wheel->GetContactPosition()),
                vehicle_impl->wheel_sides[wheel_index]);
            const auto bounded = [](f32 scale) {
                return std::isfinite(scale) && scale >= 0.0f
                    ? std::min(scale, 4.0f) : 0.0f;
            };
            longitudinal *= bounded(grip.longitudinal);
            lateral *= bounded(grip.lateral);
        });

    physics.system.AddConstraint(impl_->constraint);
    physics.system.AddStepListener(impl_->constraint);
}

TrackedVehicle::~TrackedVehicle() {
    if (!impl_ || !impl_->constraint || impl_->world == nullptr) return;
    JPH::PhysicsSystem& system = impl_->world->impl_->system;
    system.RemoveStepListener(impl_->constraint);
    system.RemoveConstraint(impl_->constraint);
}

bool TrackedVehicle::valid() const {
    return impl_ != nullptr && impl_->constraint != nullptr;
}

BodyId TrackedVehicle::chassis() const {
    return impl_ ? impl_->chassis_id : kInvalidBodyId;
}

void TrackedVehicle::set_surface_grip_provider(SurfaceGripProvider provider) {
    if (impl_) impl_->surface_grip_provider = std::move(provider);
}

void TrackedVehicle::set_controls(const TrackedVehicleControls& controls) {
    if (!valid()) return;
    auto* controller = static_cast<JPH::TrackedVehicleController*>(
        impl_->constraint->GetController());
    if (controller == nullptr) return;

    const f32 throttle = std::clamp(
        std::isfinite(controls.throttle) ? controls.throttle : 0.0f, -1.0f, 1.0f);
    const f32 steering = std::clamp(
        std::isfinite(controls.steering) ? controls.steering : 0.0f, -1.0f, 1.0f);
    const f32 brake = std::clamp(
        std::isfinite(controls.brake) ? controls.brake : 0.0f, 0.0f, 1.0f);

    f32 forward = throttle;
    f32 left_ratio = 1.0f + steering;
    f32 right_ratio = 1.0f - steering;
    if (std::abs(throttle) < 0.02f && std::abs(steering) > 0.02f) {
        // Counter-rotating tracks pivot the machine around its centre. Jolt
        // requires a nonzero drive input for the engine to deliver torque.
        forward = 0.35f;
        left_ratio = steering > 0.0f ? 1.0f : -1.0f;
        right_ratio = -left_ratio;
    }
    left_ratio = std::clamp(left_ratio, -1.0f, 1.0f);
    right_ratio = std::clamp(right_ratio, -1.0f, 1.0f);
    if (std::abs(left_ratio) < 0.025f)
        left_ratio = std::copysign(0.025f, left_ratio == 0.0f ? 1.0f : left_ratio);
    if (std::abs(right_ratio) < 0.025f)
        right_ratio = std::copysign(0.025f, right_ratio == 0.0f ? 1.0f : right_ratio);

    controller->SetDriverInput(forward, left_ratio, right_ratio, brake);
    if (std::abs(forward) > 0.001f || std::abs(steering) > 0.001f || brake > 0.001f)
        impl_->world->activate(impl_->chassis_id);
}

std::vector<TrackedWheelState> TrackedVehicle::wheel_states() const {
    std::vector<TrackedWheelState> states;
    if (!valid()) return states;
    states.resize(impl_->wheel_radii.size());
    const JPH::Wheels& wheels = impl_->constraint->GetWheels();
    const JPH::Body* chassis_body = impl_->constraint->GetVehicleBody();
    for (u32 index = 0; index < states.size(); ++index) {
        const JPH::Wheel* wheel = wheels[index];
        if (wheel == nullptr) continue;
        TrackedWheelState& state = states[index];
        state.track_side = impl_->wheel_sides[index];
        state.radius = impl_->wheel_radii[index];
        state.width = impl_->wheel_widths[index];
        state.in_contact = wheel->HasContact();
        state.normal_force_newtons = wheel->GetSuspensionLambda() /
                                     std::max(impl_->fixed_dt, 1e-5f);
        state.angular_velocity = wheel->GetAngularVelocity();
        if (!state.in_contact) continue;
        state.contact_position = from_jolt_position(wheel->GetContactPosition());
        state.contact_normal = from_jolt(wheel->GetContactNormal());
        state.contact_longitudinal = from_jolt(wheel->GetContactLongitudinal());
        const JPH::Vec3 relative = chassis_body->GetPointVelocity(
            wheel->GetContactPosition()) - wheel->GetContactPointVelocity();
        const f32 ground_speed = relative.Dot(wheel->GetContactLongitudinal());
        const f32 belt_speed = state.angular_velocity * state.radius;
        const Vec3 relative_velocity = from_jolt(relative);
        state.contact_velocity_world = relative_velocity +
            state.contact_longitudinal * (belt_speed - ground_speed);
        const f32 denominator = std::max({0.5f, std::abs(ground_speed), std::abs(belt_speed)});
        state.longitudinal_slip = std::clamp((belt_speed - ground_speed) / denominator,
                                             -3.0f, 3.0f);
    }
    return states;
}

f32 TrackedVehicle::engine_rpm() const {
    if (!valid()) return 0.0f;
    const auto* controller = static_cast<const JPH::TrackedVehicleController*>(
        impl_->constraint->GetController());
    return controller != nullptr ? controller->GetEngine().GetCurrentRPM() : 0.0f;
}


} // namespace aether
