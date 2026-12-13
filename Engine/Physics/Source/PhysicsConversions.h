#pragma once
// AETHER Engine -- internal conversions between AETHER math and Jolt types.
//
// This header is private to Engine/Physics: it is the only place in the engine
// that is allowed to know about Jolt. Everything else talks AETHER types.

#include <Aether/Core/Math.h>
#include <Aether/Physics/PhysicsWorld.h>

#include <Jolt/Jolt.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Math/Vec4.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/EActivation.h>

namespace aether::physics_detail {

inline JPH::Vec3 to_jolt(const Vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }
inline Vec3 from_jolt(const JPH::Vec3& v) { return Vec3(v.GetX(), v.GetY(), v.GetZ()); }
inline Vec3 from_jolt(const JPH::Float3& v) { return Vec3(v.x, v.y, v.z); }

inline JPH::Quat to_jolt(const Quat& q) { return JPH::Quat(q.x, q.y, q.z, q.w); }
inline Quat from_jolt(const JPH::Quat& q) {
    return Quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
}

inline JPH::RVec3 to_jolt_position(const Vec3& v) {
    return JPH::RVec3(v.x, v.y, v.z);
}
inline Vec3 from_jolt_position(const JPH::RVec3& v) {
    return Vec3(static_cast<f32>(v.GetX()), static_cast<f32>(v.GetY()),
                static_cast<f32>(v.GetZ()));
}

/// Collision layer -> Jolt object layer index (see AetherObjectLayer in
/// PhysicsWorld.cpp). Sensors live on their own layers.
inline JPH::ObjectLayer to_object_layer(CollisionLayer layer, bool is_sensor) {
    switch (layer) {
        case CollisionLayer::Static:  return 0;
        case CollisionLayer::Dynamic: return static_cast<JPH::ObjectLayer>(is_sensor ? 6 : 1);
        case CollisionLayer::Player:  return static_cast<JPH::ObjectLayer>(is_sensor ? 6 : 2);
        case CollisionLayer::Vehicle: return static_cast<JPH::ObjectLayer>(is_sensor ? 6 : 3);
        case CollisionLayer::Sensor:  return 5;
        case CollisionLayer::Debris:  return static_cast<JPH::ObjectLayer>(is_sensor ? 6 : 4);
        // Tool bodies keep colliding with other moving bodies, but the object-pair
        // filter excludes them from static terrain so their cutting geometry can
        // enter the soil and drive the terrain interaction path.
        case CollisionLayer::Tool:            return 7;
        case CollisionLayer::ArticulatedPart: return 8;
    }
    return 1;
}

/// Jolt activation flag: activating wakes the body; DontActivate leaves it asleep.
inline JPH::EActivation to_activation(bool allow_sleep) {
    return allow_sleep ? JPH::EActivation::Activate : JPH::EActivation::DontActivate;
}

}  // namespace aether::physics_detail
