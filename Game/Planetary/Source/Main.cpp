#include <Aether/Renderer/VulkanBootstrap.h>
#include <Aether/World/CelestialCamera.h>
#include <Aether/World/CelestialSystem.h>
#include <Aether/World/PlanetLodSelector.h>
#include <Aether/World/PlanetPatchCache.h>
#include <Aether/World/PlanetPatch.h>
#include <Aether/World/PlanetAtmosphere.h>
#include <Aether/World/PlanetGravity.h>
#include <Aether/World/PlanetLander.h>
#include <Aether/World/PlanetSurfaceContact.h>

#include "WalkMode.h"

#include <SDL3/SDL.h>

#include "imgui.h"

#include <algorithm>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <set>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using aether::DVec3;
using aether::DQuat;
using aether::CelestialCameraPose;
using aether::ObjectId;
using aether::follow_celestial_body;
using aether::world::CelestialBodyDefinition;
using aether::world::CelestialBodyKind;
using aether::world::CelestialSystem;
using aether::world::ChunkKey;
using aether::world::CubeFace;
using aether::world::PlanetLodSelector;
using aether::world::PlanetLodState;
using aether::world::PlanetLodView;
using aether::world::PlanetPatch;
using aether::world::PlanetPatchBuilder;
using aether::world::PlanetPatchCache;
using aether::world::PlanetStreamer;
using aether::world::PlanetTerrainBiomeSample;
using aether::world::PlanetTerrainBiomeSettings;
using aether::world::PlanetTerrainBiomeSystem;
using aether::world::PlanetTerrainSettings;
using aether::game::WalkBody;
using aether::game::WalkCameraMode;
using aether::game::WalkMode;

constexpr ObjectId kStarId = 1;
constexpr ObjectId kPlanetId = 2;
constexpr ObjectId kMoonId = 3;
constexpr double kPi = 3.14159265358979323846;
/// Lander mass and drag area, shared by the flight integration and the HUD.
constexpr double kLanderMassKg = 900.0;

// A 64-bit stable id for a GPU patch. ChunkKey already includes the body id,
// but mixing it again keeps ids distinct even if a caller reuses a key with a
// different owner by mistake.
std::uint64_t patch_id(ObjectId body, const ChunkKey& key) {
    std::uint64_t x = key.stable_hash() ^ (body * 0x9E3779B97F4A7C15ULL);
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBULL;
    x ^= x >> 31;
    return x == 0 ? 1 : x;
}

aether::render::VulkanCelestialTransform to_render_transform(
    const aether::world::CelestialBodyState& state) {
    aether::render::VulkanCelestialTransform transform;
    transform.id = state.id;
    transform.position_world_m = {state.position_m.x, state.position_m.y, state.position_m.z};
    transform.rotation_xyzw = {state.orientation.x, state.orientation.y,
                               state.orientation.z, state.orientation.w};
    transform.radius_m = state.radius_m;
    transform.relief_m = state.relief_m;
    return transform;
}

aether::render::VulkanTerrainPatch make_gpu_patch(
    const PlanetPatch& patch, double relief_m, ObjectId body) {
    aether::render::VulkanTerrainPatch gpu;
    gpu.id = patch_id(body, patch.key);
    gpu.body_id = body;
    if (patch.vertices.empty()) return gpu;
    const DVec3 origin = patch.vertices.front().position_m;
    gpu.origin_body_m = {origin.x, origin.y, origin.z};
    gpu.vertices.reserve(patch.vertices.size());
    const double safe_relief = std::max(relief_m, 1.0);
    for (const auto& vertex : patch.vertices) {
        // Vertices are stored body-local and in double until this narrowing.
        const DVec3 local = vertex.position_m - origin;
        gpu.vertices.push_back({
            {static_cast<float>(local.x), static_cast<float>(local.y),
             static_cast<float>(local.z)},
            {static_cast<float>(vertex.normal.x), static_cast<float>(vertex.normal.y),
             static_cast<float>(vertex.normal.z)},
            {static_cast<float>(vertex.direction.x), static_cast<float>(vertex.direction.y),
             static_cast<float>(vertex.direction.z)},
            static_cast<float>(vertex.height_m / safe_relief),
            {vertex.albedo.x, vertex.albedo.y, vertex.albedo.z, vertex.albedo.w},
            vertex.roughness, vertex.water,
            // Offset and position share the patch origin, so the subtraction
            // cancels: the morph vector is translation-invariant.
            {static_cast<float>(vertex.morph_offset_m.x),
             static_cast<float>(vertex.morph_offset_m.y),
             static_cast<float>(vertex.morph_offset_m.z)},
            // Parent-scale normal, so shading blends with the geometry during an
            // LOD transition instead of popping.
            {static_cast<float>(vertex.parent_normal.x),
             static_cast<float>(vertex.parent_normal.y),
             static_cast<float>(vertex.parent_normal.z)}});
    }
    gpu.indices = patch.indices;
    return gpu;
}

struct BodyRuntime {
    ObjectId id = aether::kInvalidObjectId;
    PlanetTerrainSettings terrain;
    std::shared_ptr<const PlanetTerrainBiomeSystem> biome;
    PlanetStreamer streamer;
    PlanetPatchCache cache;
    PlanetLodState lod_state;

    BodyRuntime(ObjectId body, PlanetTerrainSettings settings,
                std::shared_ptr<const PlanetTerrainBiomeSystem> biome_system,
                std::size_t worker_count, std::size_t cache_capacity,
                std::uint32_t patch_resolution)
        : id(body), terrain(settings), biome(std::move(biome_system)),
          streamer(settings, worker_count, 512, patch_resolution),
          cache(cache_capacity) {
        if (biome) streamer.set_biome_system(biome);
    }
};

DVec3 camera_forward_world(const aether::render::VulkanCameraState& camera) {
    const double cp = std::cos(camera.pitch_radians);
    return DVec3(std::sin(camera.yaw_radians) * cp,
                 std::sin(camera.pitch_radians),
                 -std::cos(camera.yaw_radians) * cp);
}

DVec3 camera_up_world(const DVec3& forward) {
    DVec3 right = glm::cross(forward, DVec3(0.0, 1.0, 0.0));
    const double length = glm::length(right);
    if (!(length > 1e-9)) right = DVec3(1.0, 0.0, 0.0);
    else right /= length;
    return glm::normalize(glm::cross(right, forward));
}

bool build_roots(const PlanetTerrainSettings& settings,
                 const PlanetTerrainBiomeSystem* biome, ObjectId body,
                 std::uint32_t resolution,
                 std::vector<aether::render::VulkanTerrainPatch>& out) {
    for (unsigned face = 0; face < 6; ++face) {
        const auto key = ChunkKey::make(body, static_cast<CubeFace>(face), 0, 0, 0);
        PlanetPatch patch;
        if (!key || !PlanetPatchBuilder::build(settings, *key, resolution, patch, true, biome)) {
            std::fprintf(stderr, "Failed to build root patch for body %llu face %u.\n",
                         static_cast<unsigned long long>(body), face);
            return false;
        }
        out.push_back(make_gpu_patch(patch, settings.relief_m, body));
    }
    return true;
}

}  // namespace

int main() {
    CelestialSystem celestial;

    CelestialBodyDefinition star;
    star.id = kStarId;
    star.kind = CelestialBodyKind::Star;
    star.name = "Helios";
    star.radius_m = 696'340'000.0;
    star.relief_m = 0.0;
    star.rotation_period_s = 2'000'000.0;
    star.rotation_axis = DVec3(0.0, 1.0, 0.0);

    CelestialBodyDefinition planet;
    planet.id = kPlanetId;
    planet.parent = kStarId;
    planet.kind = CelestialBodyKind::Planet;
    planet.name = "Terra";
    planet.radius_m = 6'371'000.0;
    planet.relief_m = 9'000.0;
    planet.seed = 0xA37E2ULL;
    planet.rotation_period_s = 86'164.0;
    planet.rotation_axis = DVec3(0.0, 1.0, 0.0);
    planet.axial_tilt_rad = 0.408;  // 23.4 degrees
    planet.orbit_radius_m = 1.496e11;
    // Deliberately slow: the sandbox camera is world-anchored, so a fast
    // revolution would slide the planet out of the frame. Spin and the moon
    // still move at realistic rates.
    planet.orbit_period_s = 3.0e9;
    planet.orbit_phase_rad = -kPi * 0.5;
    planet.orbit_inclination_rad = 0.017;
    // A thin breathable atmosphere for the lander's drag model and, later, for
    // atmospheric scattering.
    planet.atmosphere_height_m = 120'000.0;

    CelestialBodyDefinition moon;
    moon.id = kMoonId;
    moon.parent = kPlanetId;
    moon.kind = CelestialBodyKind::Moon;
    moon.name = "Luna";
    moon.radius_m = 1'737'400.0;
    moon.relief_m = 9'000.0;
    moon.seed = 0x51E1ULL;
    moon.rotation_axis = DVec3(0.0, 1.0, 0.0);
    moon.tidally_locked = true;
    moon.orbit_radius_m = 75'000'000.0;
    moon.orbit_period_s = 200'000.0;
    moon.orbit_phase_rad = -1.2;
    moon.orbit_inclination_rad = 0.09;
    moon.atmosphere_height_m = 0.0;  // Airless: the lander has no terminal velocity.

    for (const auto* definition : {&star, &planet, &moon}) {
        std::string error;
        if (!celestial.add_body(*definition, &error)) {
            std::fprintf(stderr, "Celestial body '%s' rejected: %s\n",
                         definition->name.c_str(), error.c_str());
            return 1;
        }
    }

    PlanetTerrainSettings planet_settings;
    planet_settings.radius_m = planet.radius_m;
    planet_settings.relief_m = planet.relief_m;
    planet_settings.seed = planet.seed;

    PlanetTerrainSettings moon_settings;
    moon_settings.radius_m = moon.radius_m;
    moon_settings.relief_m = moon.relief_m;
    moon_settings.seed = moon.seed;

    // Biome recipes are separate from the geometric settings because they also
    // drive climate and materials. Keep radius/relief/seed aligned.
    PlanetTerrainBiomeSettings planet_biome;
    planet_biome.radius_m = planet.radius_m;
    planet_biome.relief_m = planet.relief_m;
    planet_biome.seed = planet.seed;
    planet_biome.sea_level_m = -1'200.0;
    planet_biome.equatorial_temperature_c = 29.0;
    planet_biome.polar_temperature_c = -38.0;

    PlanetTerrainBiomeSettings moon_biome;
    moon_biome.radius_m = moon.radius_m;
    moon_biome.relief_m = moon.relief_m;
    moon_biome.seed = moon.seed;
    moon_biome.sea_level_m = 0.0;
    moon_biome.has_oceans = false;  // Airless body: no stable surface water.
    moon_biome.equatorial_temperature_c = 8.0;
    moon_biome.polar_temperature_c = -95.0;
    moon_biome.moisture_bias = -0.55;

    // Air density follows an exponential model anchored at the sea level datum.
    // The moon is a vacuum, so the same lander physics produces genuinely different
    // behaviour per body instead of one tuned constant.
    aether::world::PlanetAtmosphereSettings planet_atmosphere;
    planet_atmosphere.surface_density_kg_m3 = 1.225;
    planet_atmosphere.scale_height_m = 8'500.0;
    planet_atmosphere.reference_altitude_m = planet_biome.sea_level_m;
    planet_atmosphere.top_altitude_m = planet.atmosphere_height_m > 0.0
                                           ? planet.atmosphere_height_m
                                           : 120'000.0;
    const aether::world::PlanetAtmosphereSettings moon_atmosphere;  // vacuum by default
    if (!aether::world::valid_atmosphere(planet_atmosphere) ||
        !aether::world::valid_atmosphere(moon_atmosphere)) {
        std::fprintf(stderr, "Atmosphere settings are invalid.\n");
        return 1;
    }

    auto planet_biome_system =
        std::make_shared<const PlanetTerrainBiomeSystem>(planet_biome);
    auto moon_biome_system =
        std::make_shared<const PlanetTerrainBiomeSystem>(moon_biome);
    if (!planet_biome_system->valid() || !moon_biome_system->valid()) {
        std::fprintf(stderr, "Biome settings rejected their radius/relief/seed combination.\n");
        return 1;
    }

    auto planet_runtime = std::make_unique<BodyRuntime>(
        kPlanetId, planet_settings, planet_biome_system, 2, 320, 64);
    auto moon_runtime = std::make_unique<BodyRuntime>(
        kMoonId, moon_settings, moon_biome_system, 1, 96, 48);

    const auto planet_state_at_start = celestial.state(kPlanetId, 0.0);
    const auto moon_state_at_start = celestial.state(kMoonId, 0.0);
    if (!planet_state_at_start || !moon_state_at_start) {
        std::fprintf(stderr, "Celestial system failed to resolve its initial state.\n");
        return 1;
    }

    // Four planet radii above the centre: the whole lit hemisphere, the moon
    // just outside the limb, and enough context to see the planet rotate.
    const DVec3 camera_start_world =
        planet_state_at_start->position_m + DVec3(0.0, 0.0, 4.0 * planet.radius_m);

    aether::render::VulkanTerrainScene terrain_scene;
    terrain_scene.planet_radius_m = static_cast<float>(planet.radius_m);
    terrain_scene.relief_m = static_cast<float>(planet.relief_m);
    terrain_scene.camera_distance_m = static_cast<float>(4.0 * planet.radius_m);
    terrain_scene.camera.position_world_m = {camera_start_world.x, camera_start_world.y,
                                             camera_start_world.z};
    terrain_scene.camera.yaw_radians = 0.0f;
    terrain_scene.camera.pitch_radians = 0.0f;
    terrain_scene.sun_color = {1.0f, 0.96f, 0.90f};
    terrain_scene.sun_intensity = 3.0f;
    terrain_scene.sun_angular_radius_rad =
        static_cast<float>(star.radius_m / planet.orbit_radius_m);
    terrain_scene.bodies = {to_render_transform(*planet_state_at_start),
                            to_render_transform(*moon_state_at_start)};

    DVec3 sun_direction_at_start(0.0);
    if (!celestial.sun_direction(kPlanetId, 0.0, sun_direction_at_start)) {
        std::fprintf(stderr, "Celestial system could not resolve the star direction.\n");
        return 1;
    }
    terrain_scene.sun_direction_world = {sun_direction_at_start.x, sun_direction_at_start.y,
                                         sun_direction_at_start.z};

    if (!build_roots(planet_settings, planet_biome_system.get(), kPlanetId, 64,
                     terrain_scene.patches) ||
        !build_roots(moon_settings, moon_biome_system.get(), kMoonId, 48,
                     terrain_scene.patches)) {
        return 1;
    }

    float time_scale = 120.0f;  // 1 real second = 2 simulated minutes.
    const auto start_time = std::chrono::steady_clock::now();
    std::unordered_map<ObjectId, aether::world::CelestialBodyState> previous_body_states;
    ObjectId camera_anchor_body = aether::kInvalidObjectId;
    bool have_previous_bodies = false;
    bool paused = false;

    // Walk mode. `walk` owns the player, the Jolt bubble and the surface camera
    // while it is active; the ship's pose is stashed so leaving puts the camera back
    // exactly where it was flown to.
    WalkMode walk;
    WalkBody walk_bodies[2];
    walk_bodies[0].id = kPlanetId;
    walk_bodies[0].name = "Terra";
    walk_bodies[0].biome = planet_biome_system;
    walk_bodies[0].radius_m = planet.radius_m;
    walk_bodies[0].relief_m = planet.relief_m;
    walk_bodies[0].surface_gravity_m_s2 = 9.81;
    walk_bodies[1].id = kMoonId;
    walk_bodies[1].name = "Luna";
    walk_bodies[1].biome = moon_biome_system;
    walk_bodies[1].radius_m = moon.radius_m;
    walk_bodies[1].relief_m = moon.relief_m;
    // Luna is airless, so a jump there hangs; its real surface gravity is what
    // makes the walk read as lunar rather than as a dark Terra.
    walk_bodies[1].surface_gravity_m_s2 = 1.62;
    // The walking LOD budget and its two-ring split live in `WalkMode`, next to the
    // reason for them.

    // Simulation time is accumulated rather than computed as
    // (wall clock since start) * time_scale. Scaling the total elapsed time means
    // moving the time-scale slider retroactively rewrites the whole simulation
    // history: the celestial bodies would jump to their positions for the new rate,
    // and setting the slider to 0 would rewind the clock to t = 0 instead of
    // freezing it. Accumulating dt keeps the timeline monotonic and makes pausing
    // and rate changes non-retroactive, which is what a simulation clock should do.
    double simulation_time = 0.0;
    auto last_frame_time = start_time;

    return aether::render::run_vulkan_window(
        "AETHER Planetary Sandbox — SDL3 + Vulkan",
        std::move(terrain_scene),
        [&celestial, &planet_runtime, &moon_runtime, &moon, &planet_biome_system,
         &moon_biome_system, &planet_atmosphere, &moon_atmosphere,
         &previous_body_states, &camera_anchor_body, &have_previous_bodies,
         &time_scale, &paused, &simulation_time, &last_frame_time, &walk, &walk_bodies](
            const aether::render::VulkanFrameStats& stats,
            const aether::render::VulkanCameraState& camera,
            aether::render::VulkanTerrainScene& frame_terrain) {
            const auto now = std::chrono::steady_clock::now();
            // Clamp the frame delta so a stalled frame or a breakpoint does not
            // inject a huge jump into the simulation timeline.
            const double real_delta =
                std::min(0.25, std::chrono::duration<double>(now - last_frame_time).count());
            last_frame_time = now;
            if (!paused) {
                simulation_time +=
                    std::max(0.0, real_delta) * static_cast<double>(std::max(0.0f, time_scale));
            }
            DVec3 camera_world(camera.position_world_m[0],
                               camera.position_world_m[1],
                               camera.position_world_m[2]);

            frame_terrain.camera = camera;
            frame_terrain.bodies.clear();
            frame_terrain.visible_patch_ids.clear();

            const auto planet_state = celestial.state(kPlanetId, simulation_time);
            const auto moon_state = celestial.state(kMoonId, simulation_time);
            if (!planet_state || !moon_state) return;

            // A landed/low-altitude camera must spin with its body. Pick the
            // nearest body, and only anchor while that body stays the same so a
            // moon/planet hand-off cannot teleport the camera. Above ten radii
            // the camera is treated as free-flying.
            const aether::world::CelestialBodyState* nearest_body = nullptr;
            double nearest_altitude = std::numeric_limits<double>::infinity();
            for (const auto* state : {&*planet_state, &*moon_state}) {
                const double altitude =
                    glm::length(camera_world - state->position_m) - state->radius_m;
                if (altitude < nearest_altitude) {
                    nearest_altitude = altitude;
                    nearest_body = state;
                }
            }
            const bool anchor_in_range =
                nearest_body != nullptr && nearest_altitude < nearest_body->radius_m * 10.0;
            if (anchor_in_range) {
                const ObjectId nearest_id = nearest_body->id;
                const auto previous_found = previous_body_states.find(nearest_id);
                if (have_previous_bodies && camera_anchor_body == nearest_id &&
                    previous_found != previous_body_states.end()) {
                    CelestialCameraPose pose;
                    pose.position_world_m = camera_world;
                    pose.yaw_radians = camera.yaw_radians;
                    pose.pitch_radians = camera.pitch_radians;
                    const CelestialCameraPose anchored =
                        follow_celestial_body(previous_found->second, *nearest_body, pose);
                    camera_world = anchored.position_world_m;
                    frame_terrain.camera.position_world_m = {
                        anchored.position_world_m.x, anchored.position_world_m.y,
                        anchored.position_world_m.z};
                    frame_terrain.camera.yaw_radians = anchored.yaw_radians;
                    frame_terrain.camera.pitch_radians = anchored.pitch_radians;
                    frame_terrain.override_camera = true;
                }
                camera_anchor_body = nearest_id;
            } else {
                camera_anchor_body = aether::kInvalidObjectId;
            }

            const DVec3 forward_world = camera_forward_world(frame_terrain.camera);
            // While walking, up is the surface normal the camera is holding, not a
            // world-Y-derived guess. Culling uses this to decide which patches can be
            // on screen, so it has to match the view matrix.
            const DVec3 up_world =
                walk.active()
                    ? glm::normalize(DVec3(frame_terrain.camera.up_world[0],
                                            frame_terrain.camera.up_world[1],
                                            frame_terrain.camera.up_world[2]))
                    : camera_up_world(forward_world);

            // Sample the biome directly under the camera for the developer HUD.
            // Address the *nearest* body: using the planet's transform and recipe
            // while flying over the moon reports the wrong biome and temperature.
            PlanetTerrainBiomeSample camera_biome;
            bool have_camera_biome = false;
            if (nearest_body != nullptr) {
                const auto& nearest_recipe = nearest_body->id == kMoonId
                                                 ? moon_biome_system
                                                 : planet_biome_system;
                const DVec3 nearest_relative = camera_world - nearest_body->position_m;
                if (glm::length2(nearest_relative) > 1e-9 && nearest_recipe) {
                    const DVec3 camera_body_direction = glm::normalize(
                        glm::conjugate(nearest_body->orientation) * nearest_relative);
                    have_camera_biome =
                        nearest_recipe->sample_surface(camera_body_direction, camera_biome);
                }
            }

            frame_terrain.bodies.push_back(to_render_transform(*planet_state));
            frame_terrain.bodies.push_back(to_render_transform(*moon_state));

            DVec3 sun_direction(0.0);
            if (celestial.sun_direction(kPlanetId, simulation_time, sun_direction)) {
                frame_terrain.sun_direction_world = {sun_direction.x, sun_direction.y,
                                                     sun_direction.z};
            }
            frame_terrain.planet_radius_m = static_cast<float>(planet_state->radius_m);
            frame_terrain.relief_m = static_cast<float>(planet_state->relief_m);

            // Keep the camera above the sampled surface rather than the body's
            // worst-case relief, so valleys can actually be entered. The sampler
            // captures the immutable biome recipe by value; it is called from the
            // input update on the same thread as this callback.
            frame_terrain.clamp_to_surface = true;
            frame_terrain.camera_minimum_clearance_m = 3.0;
            // Both recipes are captured: the engine asks for whichever body the
            // camera is actually nearest, so the moon must not inherit the
            // planet's oceans and relief.
            std::shared_ptr<const PlanetTerrainBiomeSystem> planet_recipe = planet_biome_system;
            std::shared_ptr<const PlanetTerrainBiomeSystem> moon_recipe = moon_biome_system;
            frame_terrain.sample_surface_height =
                [planet_recipe, moon_recipe](std::uint64_t body_id,
                                             const std::array<double, 3>& body_relative_m,
                                             double& height_m) {
                    const auto& recipe = body_id == kMoonId ? moon_recipe : planet_recipe;
                    if (!recipe) return false;
                    const DVec3 relative(body_relative_m[0], body_relative_m[1],
                                         body_relative_m[2]);
                    const double length = glm::length(relative);
                    if (!(length > 1e-9)) return false;
                    aether::f64 height = 0.0;
                    if (!recipe->sample_height(relative / length, height)) return false;
                    height_m = height;
                    return true;
                };

            // Keep each walkable body's live transform in step with the celestial
            // tree: Terra both spins and orbits, so a body-local up direction is only
            // meaningful together with the orientation it was taken in.
            for (WalkBody& body : walk_bodies) {
                const auto state = celestial.state(body.id, simulation_time);
                if (!state) continue;
                body.position_world_m = state->position_m;
                body.orientation = state->orientation;
                body.radius_m = state->radius_m;
                body.relief_m = state->relief_m;
            }

            // -- mode switching -------------------------------------------------
            // `disembark` puts the player on the surface directly below the ship and
            // stashes the ship's pose; `board_ship` hands the camera back to the
            // flight controller exactly where it left off.
            auto disembark = [&](const WalkBody& target_body) {
                aether::game::ShipParkingSpot parking;
                parking.position_world_m = camera_world;
                parking.yaw_radians = camera.yaw_radians;
                parking.pitch_radians = camera.pitch_radians;
                parking.body_id = target_body.id;
                // The landing point is the surface under the ship, so this works from
                // orbit as well as from a hover.
                const DVec3 body_local = glm::conjugate(target_body.orientation) *
                                         (camera_world - target_body.position_world_m);
                aether::world::PlanetWalkerRigSettings settings;
                settings.walker.jump_height_m = 0.9;
                walk.begin(target_body, body_local, parking, settings);
            };
            auto board_ship = [&]() {
                const aether::game::ShipParkingSpot parking = walk.parking();
                walk.end();
                if (!parking.valid) return;
                frame_terrain.camera.position_world_m = {
                    parking.position_world_m.x, parking.position_world_m.y,
                    parking.position_world_m.z};
                frame_terrain.camera.yaw_radians = parking.yaw_radians;
                frame_terrain.camera.pitch_radians = parking.pitch_radians;
                frame_terrain.camera.up_world = {0.0, 1.0, 0.0};
                frame_terrain.override_camera = true;
            };

            // Mode keys. Handled once per press, and only when ImGui is not using the
            // keyboard, so typing in a widget never teleports the player.
            if (!ImGui::GetIO().WantCaptureKeyboard) {
                if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
                    if (walk.active()) {
                        board_ship();
                    } else {
                        // Disembark at whichever body the ship is nearest, so the key
                        // does the obvious thing whether you are over Terra or Luna.
                        const aether::f64 planet_distance =
                            glm::length(camera_world - walk_bodies[0].position_world_m) -
                            walk_bodies[0].radius_m;
                        const aether::f64 moon_distance =
                            glm::length(camera_world - walk_bodies[1].position_world_m) -
                            walk_bodies[1].radius_m;
                        disembark(planet_distance <= moon_distance ? walk_bodies[0]
                                                                  : walk_bodies[1]);
                    }
                }
                if (walk.active() && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
                    walk.toggle_camera_mode();
                }
                if (walk.active() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                    board_ship();
                }
            }

            // ---------------------------------------------------------------
            // Walk mode
            // ---------------------------------------------------------------
            if (walk.active()) {
                const bool* keys = SDL_GetKeyboardState(nullptr);
                const bool capturing = ImGui::GetIO().WantCaptureKeyboard;
                aether::f64 forward_input = 0.0;
                aether::f64 right_input = 0.0;
                if (!capturing) {
                    if (keys[SDL_SCANCODE_W]) forward_input += 1.0;
                    if (keys[SDL_SCANCODE_S]) forward_input -= 1.0;
                    if (keys[SDL_SCANCODE_D]) right_input += 1.0;
                    if (keys[SDL_SCANCODE_A]) right_input -= 1.0;
                }
                const bool sprint = !capturing &&
                                    (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]);
                const bool jump = !capturing && keys[SDL_SCANCODE_SPACE];

                // The look direction is body-local, which is the space the walker
                // projects onto the surface. It matches the yaw/pitch convention the
                // renderer uses, so the camera and the walk agree.
                const DVec3 look_local(std::sin(walk.yaw()) * std::cos(walk.pitch()),
                                        std::sin(walk.pitch()),
                                        -std::cos(walk.yaw()) * std::cos(walk.pitch()));
                walk.update(look_local, forward_input, right_input, real_delta, jump, sprint);

                const auto pose = walk.update_camera(real_delta);
                if (pose.valid) {
                    // The capsule collision field decides where the player is, so the
                    // engine's analytic surface clamp must not also push the camera.
                    frame_terrain.camera = walk.to_camera_state(pose);
                    frame_terrain.override_camera = true;
                    frame_terrain.app_owns_camera = true;
                    frame_terrain.clamp_to_surface = false;
                    // Match the projection's far plane to the distance the patch loop
                    // culls at; a mismatch would clip visible ground into holes.
                    frame_terrain.camera_far_m = static_cast<float>(walk.far_clip_m());
                    camera_world = DVec3(frame_terrain.camera.position_world_m[0],
                                         frame_terrain.camera.position_world_m[1],
                                         frame_terrain.camera.position_world_m[2]);
                }
            }

            std::size_t selected_total = 0;
            for (auto* runtime : {planet_runtime.get(), moon_runtime.get()}) {
                const auto body_state = celestial.state(runtime->id, simulation_time);
                if (!body_state) continue;
                // While walking, only the body underfoot is streamed. Streaming the
                // moon at level 22 as well would spend the patch budget on tiles
                // hundreds of thousands of kilometres away.
                if (walk.active() && runtime->id != walk.body().id) continue;

                const DVec3 relative_world = camera_world - body_state->position_m;
                const DQuat inverse_orientation = glm::conjugate(body_state->orientation);

                PlanetLodView lod_view;
                lod_view.camera_relative_to_planet_m = inverse_orientation * relative_world;
                lod_view.vertical_fov_radians = 55.0 * kPi / 180.0;
                lod_view.viewport_height_px = 1080;
                lod_view.target_error_px = 2.0;
                lod_view.max_level = 18;
                lod_view.max_patches = runtime->id == kPlanetId ? 160 : 64;
                lod_view.camera_forward = inverse_orientation * forward_world;
                lod_view.camera_up = inverse_orientation * up_world;
                lod_view.aspect_ratio = 16.0 / 9.0;
                lod_view.frustum_culling = true;
                lod_view.horizon_culling = true;
                lod_view.horizon_margin_rad = 0.03;
                lod_view.refine_threshold_scale = 1.15;

                std::vector<ChunkKey> selected;
                if (walk.active()) {
                    // The walker's look direction in the body's own frame: the same
                    // direction the camera uses, before the body transform is applied.
                    const DVec3 forward_body = glm::normalize(
                        glm::conjugate(body_state->orientation) * forward_world);
                    // Refinement aimed at the player, plus a budgeted cover of the rest.
                    // See `WalkMode::select_patches`: a flat budget cannot reach the
                    // ground underfoot because every patch's error is equal there.
                    selected = walk.select_patches(forward_body, 16.0 / 9.0);
                } else {
                    selected = PlanetLodSelector::select(runtime->id, runtime->terrain,
                                                         lod_view, &runtime->lod_state);
                }
                selected_total += selected.size();
                runtime->cache.update(selected, runtime->streamer);
                runtime->cache.dispatch(runtime->streamer);

                for (const PlanetPatch* pending : runtime->cache.pending_uploads(4)) {
                    frame_terrain.patches.push_back(
                        make_gpu_patch(*pending, runtime->terrain.relief_m, runtime->id));
                    runtime->cache.mark_uploaded(pending->key);
                }

                for (const PlanetPatch* resident : runtime->cache.visible_patches()) {
                    const std::uint64_t id = patch_id(runtime->id, resident->key);
                    frame_terrain.visible_patch_ids.push_back(id);
                    // Geomorph weight follows camera distance continuously, so a
                    // patch that just replaced its parent already matches the
                    // coarse geometry. Re-sending the patch each frame only
                    // refreshes the weight; the engine skips the re-upload.
                    aether::render::VulkanTerrainPatch weight_update;
                    weight_update.id = id;
                    weight_update.body_id = runtime->id;
                    weight_update.morph_weight = static_cast<float>(
                        aether::world::patch_morph_weight(resident->key, runtime->terrain,
                                                          lod_view));
                    frame_terrain.patches.push_back(std::move(weight_update));
                }
            }

            previous_body_states[kPlanetId] = *planet_state;
            previous_body_states[kMoonId] = *moon_state;
            have_previous_bodies = true;

            const double altitude =
                glm::length(camera_world - planet_state->position_m) - planet_state->radius_m;

            ImGui::SetNextWindowSize(ImVec2(520, 470), ImGuiCond_FirstUseEver);
            ImGui::Begin("AETHER | Planetary Systems");
            ImGui::Text("SDL3 + Vulkan | analytic celestial tree");
            ImGui::Separator();
            ImGui::Text("GPU: %s", stats.gpu_name);
            ImGui::Text("Frame: %.2f ms  |  %.1f FPS",
                        stats.frame_time_ms, stats.frames_per_second);
            ImGui::Text("Simulation: %.1f s (%.0fx real time%s)", simulation_time, time_scale,
                        paused ? ", PAUSED" : "");
            ImGui::SliderFloat("Time scale", &time_scale, 1.0f, 1200.0f, "%.0fx", ImGuiSliderFlags_Logarithmic);
            ImGui::SameLine();
            ImGui::Checkbox("Pause", &paused);
            if (time_scale <= 0.0f && !paused) {
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f),
                                   "Time scale is zero: the simulation clock will not advance.");
            }
            ImGui::Separator();
            if (walk.active()) {
                ImGui::Text("Mode: %s  |  %s", "WALKING", walk.body().name.c_str());
                ImGui::Text("Camera: %s  (V to toggle)", walk.camera_mode() ==
                        WalkCameraMode::FirstPerson ? "first person" : "third person");
                ImGui::Text("Altitude: %.1f m  |  speed %.1f m/s  |  %s",
                            walk.rig().altitude_m(), glm::length(walk.rig().velocity_body_m_s()),
                            walk.rig().grounded() ? "grounded" : "airborne");
                if (ImGui::Button("Board ship (F or Esc)")) board_ship();
            } else {
                ImGui::Text("Mode: SHIP (free flight)");
                if (ImGui::Button("Land and walk on Terra (F)")) disembark(walk_bodies[0]);
                ImGui::SameLine();
                if (ImGui::Button("...on Luna")) disembark(walk_bodies[1]);
                ImGui::TextDisabled("F disembarks at the nearest body, V toggles the view.");
            }
            ImGui::Text("Planet: %s, radius %.0f km, relief %.1f km",
                        "Terra", planet_state->radius_m / 1000.0,
                        planet_state->relief_m / 1000.0);
            ImGui::Text("Moon: %s, orbit %.0f km, tidally locked",
                        "Luna", moon.orbit_radius_m / 1000.0);
            if (have_camera_biome) {
                const std::string_view biome_name =
                    PlanetTerrainBiomeSystem::biome_name(camera_biome.biome);
                ImGui::Text("Biome under camera (%s): %.*s  |  %.1f C, moisture %.2f",
                            nearest_body != nullptr && nearest_body->id == kMoonId ? "Luna"
                                                                                  : "Terra",
                            static_cast<int>(biome_name.size()), biome_name.data(),
                            camera_biome.temperature_c, camera_biome.moisture);
            }
            // A small lander proves the descent path is live. It is advanced by the
            // fixed-step lander model, so the trajectory is independent of the
            // frame rate: the raw frame delta would give a different fall every time
            // the display refresh changed.
            static aether::world::PlanetLanderState lander;
            static bool lander_initialized = false;
            static aether::f64 lander_rest_time = 0.0;
            static aether::f64 lander_accumulator = 0.0;
            constexpr aether::f64 kLanderFixedStep = 1.0 / 120.0;
            if (!lander_initialized) {
                lander = aether::world::PlanetLanderState{};
                lander.position_m = glm::normalize(aether::DVec3(0.35, 0.20, 1.0)) *
                                    (planet_state->radius_m + 220.0);
                lander_initialized = true;
            }
            const auto& planet_collision_recipe = planet_biome_system;
            const auto collision_sampler = [&planet_collision_recipe](const DVec3& direction,
                                                                      aether::f64& height) {
                if (!planet_collision_recipe) return false;
                return planet_collision_recipe->sample_height(direction, height);
            };
            aether::world::PlanetLanderSettings lander_settings;
            lander_settings.mass_kg = kLanderMassKg;
            lander_settings.surface_gravity_m_s2 = 9.81;
            lander_settings.snap_distance_m = 1.0;
            lander_settings.normal_epsilon_m = 25.0;
            lander_settings.max_slope_radians = 0.9;
            // Accumulate real time and spend it in whole fixed steps; the remainder
            // carries into the next frame instead of becoming a variable tail step.
            const double lander_frame_dt = std::clamp(
                static_cast<double>(stats.frame_time_ms) / 1000.0, 0.0, 0.1);
            lander_accumulator += lander_frame_dt;
            // Cap the backlog so a long hitch cannot turn into a hundred steps.
            lander_accumulator = std::min(lander_accumulator, 0.5);
            while (lander_accumulator >= kLanderFixedStep) {
                if (!aether::world::step_planet_lander(
                        lander, lander_settings, planet_state->radius_m, planet_atmosphere,
                        kLanderFixedStep, collision_sampler)) {
                    lander_accumulator = 0.0;
                    break;
                }
                if (lander.resting) {
                    lander_rest_time += kLanderFixedStep;
                } else {
                    lander_rest_time = 0.0;
                }
                lander_accumulator -= kLanderFixedStep;
            }
            aether::world::PlanetSurfaceSample lander_surface;
            const bool lander_sampled = aether::world::sample_planet_surface(
                lander.position_m, planet_state->radius_m, 25.0, collision_sampler,
                lander_surface);
            const char* lander_status = !lander_sampled
                ? "no surface"
                : (lander.resting && lander_rest_time > 0.5
                       ? "resting"
                       : (lander.sliding ? "sliding" : "descending"));
            ImGui::Text("Lander: %s | altitude %.1f m | slope %.1f deg | rest %.1f s",
                        lander_status,
                        lander_sampled ? lander_surface.altitude_m : 0.0,
                        lander_sampled ? lander_surface.slope_radians * 180.0 / kPi : 0.0,
                        lander_rest_time);
            const double lander_density = aether::world::atmosphere_density(
                lander_sampled ? lander_surface.altitude_m : 0.0, planet_atmosphere);
            const double lander_terminal = aether::world::terminal_velocity(
                kLanderMassKg, 9.81, lander_density, 1.1, 6.0);
            ImGui::Text("Air: %.4f kg/m3 | q %.1f Pa | terminal %.1f m/s | speed %.1f m/s",
                        lander_density, lander.dynamic_pressure_pa, lander_terminal,
                        glm::length(lander.velocity_m_s));
            // Orbital speeds from the body's own gravity field: the numbers a route
            // needs before anything is flown. `mu` comes from the authored surface
            // gravity and radius, matching PlanetGravity's convention.
            const double planet_mu = aether::world::gravity_parameter(9.81, planet_state->radius_m);
            const double lander_radius = lander_sampled
                                             ? planet_state->radius_m + lander_surface.altitude_m
                                             : planet_state->radius_m;
            const double circular_here =
                aether::world::circular_orbit_speed(lander_radius, planet_mu);
            const double escape_surface =
                aether::world::escape_speed(planet_state->radius_m, planet_mu);
            ImGui::Text("Orbit: circular %.0f m/s here | escape %.0f m/s at datum | mu %.4g m3/s2",
                        circular_here, escape_surface, planet_mu);
            // Cost to climb from the lander to a 200 km orbit, shown as one number so
            // the delta-v budget is visible while flying rather than only in a header.
            const auto to_leo = aether::world::hohmann_transfer(
                lander_radius, planet_state->radius_m + 200'000.0, planet_mu);
            if (to_leo.valid) {
                ImGui::Text("To 200 km orbit: %.0f m/s over %.0f s (%.0f + %.0f)",
                            to_leo.total_delta_v_m_s, to_leo.transfer_time_s,
                            to_leo.first_burn_m_s, to_leo.second_burn_m_s);
            }
            // Where the lander's *horizontal* speed would put it in a circular orbit.
            // Only the horizontal component matters: a craft falling straight down at
            // 5 m/s is not almost in orbit. Below the surface circular speed the
            // algebra implies a radius far outside the body (5 m/s suggests a radius of
            // billions of km), so a loose "same order as the body" bound keeps the HUD
            // from printing an absurd figure.
            const DVec3 lander_radial = glm::length2(lander.position_m) > 1e-9
                                            ? glm::normalize(lander.position_m)
                                            : DVec3(0.0, 0.0, 1.0);
            const double lander_horizontal =
                glm::length(lander.velocity_m_s - lander_radial *
                                                      glm::dot(lander.velocity_m_s, lander_radial));
            double lander_orbit_altitude = 0.0;
            const bool circular_possible = aether::world::circular_orbit_altitude_for_speed(
                lander_horizontal, planet_state->radius_m, planet_mu, lander_orbit_altitude);
            if (circular_possible && lander_orbit_altitude < 100.0 * planet_state->radius_m) {
                ImGui::Text("Horizontal %.0f m/s -> circular orbit at %.0f km",
                            lander_horizontal, lander_orbit_altitude / 1000.0);
            } else {
                ImGui::Text("Horizontal %.0f m/s: no nearby circular orbit (surface needs "
                            "%.0f m/s)",
                            lander_horizontal,
                            aether::world::surface_orbit_speed(9.81, planet_state->radius_m));
            }
            ImGui::Text("Altitude above planet datum: %.1f km", altitude / 1000.0);
            ImGui::Text("Sun direction: (%.3f, %.3f, %.3f)",
                        frame_terrain.sun_direction_world[0],
                        frame_terrain.sun_direction_world[1],
                        frame_terrain.sun_direction_world[2]);
            ImGui::Text("Selected LOD leaves: %zu | drawn coverage: %llu",
                        selected_total,
                        static_cast<unsigned long long>(frame_terrain.visible_patch_ids.size()));
            ImGui::Text("Planet cache: %zu resident / %zu capacity",
                        planet_runtime->cache.resident_count(),
                        planet_runtime->cache.capacity());
            ImGui::Text("Moon cache: %zu resident / %zu capacity",
                        moon_runtime->cache.resident_count(),
                        moon_runtime->cache.capacity());
            ImGui::Text("Streamer queued: planet %zu | moon %zu",
                        planet_runtime->streamer.queued_count(),
                        moon_runtime->streamer.queued_count());
            ImGui::Separator();
            ImGui::TextWrapped(
                "Controls: hold right mouse and move to look; W/A/S/D move; Q/E descend/ascend; "
                "Shift boosts speed. The planet spins, the moon orbits, and lighting follows the "
                "solved star direction. Terrain LOD is frustum/horizon culled with hysteresis.");
            ImGui::TextWrapped(
                "Precision: all body positions, orientations and patch origins stay in 64-bit; "
                "only the camera-relative origin is narrowed for the GPU.");
            ImGui::End();
        });
}
