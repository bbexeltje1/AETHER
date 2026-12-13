#pragma once
// AETHER Engine -- celestial body descriptions and resolved state.
//
// A body is a rigid sphere with a deterministic terrain recipe, a spin, and an
// optional circular orbit around a parent. The star system is a tree: a star at
// the barycentre, planets around it, moons around planets. Every position and
// orientation in this header is 64-bit; nothing here is ever stored in a float
// render transform.

#include <Aether/Core/CelestialMath.h>
#include <Aether/Core/Platform.h>

#include <string>

namespace aether::world {

using CelestialBodyId = ObjectId;

enum class CelestialBodyKind : u8 {
    Star = 0,
    Planet = 1,
    Moon = 2,
};

/// Authored, immutable description of one body. Runtime state is solved from
/// this plus simulation time, so a save file only needs the definitions and the
/// clock -- not per-frame mesh or orbit caches.
struct CelestialBodyDefinition {
    ObjectId id = kInvalidObjectId;
    ObjectId parent = kInvalidObjectId;
    CelestialBodyKind kind = CelestialBodyKind::Planet;
    std::string name;

    // -- physical shape -----------------------------------------------------
    f64 radius_m = 1'737'400.0;   ///< Moon-like default.
    f64 relief_m = 9'000.0;       ///< Peak-to-trough terrain budget.
    u64 seed = 1;                 ///< Deterministic terrain seed.

    // -- spin ---------------------------------------------------------------
    /// Local axis in body space. Normalized on use.
    DVec3 rotation_axis{0.0, 1.0, 0.0};
    /// Sidereal spin period in seconds. Zero means "not spinning". Negative is
    /// retrograde; the sign is preserved.
    f64 rotation_period_s = 86'400.0;
    /// A tidally locked body keeps one face toward its parent; rotation_period_s
    /// is then ignored and the spin follows the orbit.
    bool tidally_locked = false;
    f64 axial_tilt_rad = 0.0;

    // -- orbit (circular, around `parent`) ----------------------------------
    f64 orbit_radius_m = 0.0;       ///< 0 = co-located with the parent/barycentre.
    f64 orbit_period_s = 0.0;       ///< Required when orbit_radius_m > 0.
    f64 orbit_phase_rad = 0.0;      ///< Angle at t = 0.
    f64 orbit_inclination_rad = 0.0;///< Tilt of the orbital plane about world X.

    // -- presentation hints -------------------------------------------------
    f64 atmosphere_height_m = 0.0;
    Vec3 atmosphere_color{0.55f, 0.69f, 0.92f};
};

/// Resolved state at one instant, in the system's double-precision frame.
struct CelestialBodyState {
    ObjectId id = kInvalidObjectId;
    DVec3 position_m{0.0};
    DQuat orientation{1.0, 0.0, 0.0, 0.0};
    DVec3 spin_axis_world{0.0, 1.0, 0.0};
    DVec3 angular_velocity_rad_s{0.0};
    f64 radius_m = 0.0;
    f64 relief_m = 0.0;

    bool valid() const {
        return id != kInvalidObjectId && aether::is_finite(position_m) &&
               aether::is_finite(orientation) && std::isfinite(radius_m) &&
               radius_m > 0.0;
    }
};

}  // namespace aether::world
