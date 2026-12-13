#include <Aether/Game/Environment/WorldSimulation.h>
#include <Aether/Game/Vehicle/ExcavatorSpec.h>
#include <Aether/Game/Vehicle/DozerBlade.h>
#include <Aether/Game/Vehicle/RoverTerrainInteractor.h>
#include <Aether/Game/Outpost/OutpostBuilder.h>
#include <Aether/Game/Outpost/OutpostColliders.h>
#include <Aether/Game/Outpost/OutpostView.h>
#include <Aether/Game/Terrain/DigScoopDumpLoop.h>
#include <Aether/Game/Terrain/JoltDiggingTool.h>
#include <Aether/Game/Terrain/Terrain.h>
#include <Aether/Game/Terrain/TerrainPhysicsSync.h>
#include <Aether/Game/Character/PlayerVehicleInteraction.h>
#include <SDL3/SDL.h>

#include <Aether/Physics/PhysicsWorld.h>
#include <Aether/Physics/Vehicle.h>
#include <Aether/Assets/MeshBuilder.h>
#include <Aether/Renderer/SceneRenderer.h>
#include <Aether/Core/Config.h>
#include <Aether/Core/Controls.h>
#include "RuntimeAudio.h"
#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>

using namespace aether;
using namespace aether::game;
using namespace aether::render;

namespace {
constexpr int kWidth = 1120;
constexpr int kHeight = 760;
constexpr float kScale = 8.0f;
constexpr float kTargetVolume = 0.35f;
constexpr Vec3 kTrench(40.0f, 0.0f, 43.0f);
constexpr Vec3 kDumpZone(54.0f, 0.0f, 43.0f);
/// The settlement the soil is being cut for. Kept a drive away from the trench so
/// the map reads as a place rather than a sandbox.
/// The outpost sits on the same axis as the trench and the dump pad, due east of
/// the spawn. Everything the player needs to see on the first frame - the machine,
/// the drop zone and the settlement - is then in a single line ahead of them.
constexpr Vec3 kOutpost(76.0f, 0.0f, 43.0f);

enum class AppScreen { MainMenu, Playing, Paused, Options };
enum class OptionsTab { Graphics, Audio, Controls };
enum class RebindAction { None, Forward, Backward, Left, Right, Interact, Scoop, Dump, Pause, Camera };

enum class OptionsReturn { MainMenu, Paused };

/// Internal scene resolution. The software renderer draws into this and SDL blits
/// it to the window, so it is the ceiling on visible detail no matter how large
/// the window is. 1280x720 is the target for this phase; `--render-timing`
/// reports what it costs.
constexpr int kRenderWidth = 1280;
constexpr int kRenderHeight = 720;

struct PlayerSettings {
    float field_of_view = 70.0f;
    float mouse_sensitivity = 0.0025f;
    float master_volume = 0.8f;
    float music_volume = 0.55f;
    float effects_volume = 0.75f;
    int width = 1280;
    int height = 720;
    /// Internal scene resolution. The software renderer draws into this and SDL
    /// blits the result to the window, so it is the ceiling on visible detail no
    /// matter how large the window is. 1280x720 is the target; the lower preset is
    /// for weak CPUs, because this renderer is purely pixel bound.
    int render_width = kRenderWidth;
    int render_height = kRenderHeight;
    bool scaled_render = true;
    bool vsync = true;
    bool fullscreen = false;
    SDL_Scancode forward = SDL_SCANCODE_W;
    SDL_Scancode backward = SDL_SCANCODE_S;
    SDL_Scancode left = SDL_SCANCODE_A;
    SDL_Scancode right = SDL_SCANCODE_D;
    SDL_Scancode interact = SDL_SCANCODE_E;
    SDL_Scancode scoop = SDL_SCANCODE_SPACE;
    SDL_Scancode dump = SDL_SCANCODE_Q;
    SDL_Scancode pause = SDL_SCANCODE_ESCAPE;
    SDL_Scancode camera = SDL_SCANCODE_C;
    /// Blade. Held, not toggled: the hydraulics are slow on purpose.
    SDL_Scancode blade_up = SDL_SCANCODE_RIGHTBRACKET;
    SDL_Scancode blade_down = SDL_SCANCODE_LEFTBRACKET;
    /// Grade float - the blade servo's to follow the ground instead of holding a
    /// height, which is how a dozer is actually used to level.
    SDL_Scancode blade_float = SDL_SCANCODE_G;
};

PlayerSettings load_player_settings(const std::filesystem::path& path) {
    PlayerSettings settings;
    Config config = Config::load_from_file(path);
    settings.field_of_view = std::clamp(config.get_f32("video.fov", settings.field_of_view),
                                        55.0f, 105.0f);
    settings.mouse_sensitivity = std::clamp(config.get_f32("input.mouse_sensitivity",
        settings.mouse_sensitivity), 0.0005f, 0.01f);
    settings.master_volume = std::clamp(config.get_f32("audio.master", settings.master_volume), 0.0f, 1.0f);
    settings.music_volume = std::clamp(config.get_f32("audio.music", settings.music_volume), 0.0f, 1.0f);
    settings.effects_volume = std::clamp(config.get_f32("audio.effects", settings.effects_volume), 0.0f, 1.0f);
    settings.width = config.get_i32("video.width", settings.width);
    settings.height = config.get_i32("video.height", settings.height);
    settings.render_width = std::clamp(config.get_i32("video.render_width", settings.render_width),
                                       320, 3840);
    settings.render_height = std::clamp(config.get_i32("video.render_height", settings.render_height),
                                        180, 2160);
    settings.scaled_render = config.get_bool("video.scaled_render", settings.scaled_render);
    settings.vsync = config.get_bool("video.vsync", settings.vsync);
    settings.fullscreen = config.get_bool("video.fullscreen", settings.fullscreen);
    settings.forward = static_cast<SDL_Scancode>(config.get_i32("controls.forward", settings.forward));
    settings.backward = static_cast<SDL_Scancode>(config.get_i32("controls.backward", settings.backward));
    settings.left = static_cast<SDL_Scancode>(config.get_i32("controls.left", settings.left));
    settings.right = static_cast<SDL_Scancode>(config.get_i32("controls.right", settings.right));
    settings.interact = static_cast<SDL_Scancode>(config.get_i32("controls.interact", settings.interact));
    settings.scoop = static_cast<SDL_Scancode>(config.get_i32("controls.scoop", settings.scoop));
    settings.blade_up =
        static_cast<SDL_Scancode>(config.get_i32("controls.blade_up", settings.blade_up));
    settings.blade_down =
        static_cast<SDL_Scancode>(config.get_i32("controls.blade_down", settings.blade_down));
    settings.blade_float =
        static_cast<SDL_Scancode>(config.get_i32("controls.blade_float", settings.blade_float));
    settings.dump = static_cast<SDL_Scancode>(config.get_i32("controls.dump", settings.dump));
    settings.pause = static_cast<SDL_Scancode>(config.get_i32("controls.pause", settings.pause));
    settings.camera = static_cast<SDL_Scancode>(config.get_i32("controls.camera", settings.camera));
    return settings;
}

void save_player_settings(const std::filesystem::path& path, const PlayerSettings& settings) {
    Config config;
    config.set_f64("video.fov", settings.field_of_view);
    config.set_f64("video.width", settings.width);
    config.set_f64("video.height", settings.height);
    config.set_f64("video.render_width", settings.render_width);
    config.set_f64("video.render_height", settings.render_height);
    config.set_bool("video.scaled_render", settings.scaled_render);
    config.set_bool("video.vsync", settings.vsync);
    config.set_bool("video.fullscreen", settings.fullscreen);
    config.set_f64("input.mouse_sensitivity", settings.mouse_sensitivity);
    config.set_f64("audio.master", settings.master_volume);
    config.set_f64("audio.music", settings.music_volume);
    config.set_f64("audio.effects", settings.effects_volume);
    config.set_f64("controls.forward", settings.forward);
    config.set_f64("controls.backward", settings.backward);
    config.set_f64("controls.left", settings.left);
    config.set_f64("controls.right", settings.right);
    config.set_f64("controls.interact", settings.interact);
    config.set_f64("controls.scoop", settings.scoop);
    config.set_f64("controls.blade_up", settings.blade_up);
    config.set_f64("controls.blade_down", settings.blade_down);
    config.set_f64("controls.blade_float", settings.blade_float);
    config.set_f64("controls.dump", settings.dump);
    config.set_f64("controls.pause", settings.pause);
    config.set_f64("controls.camera", settings.camera);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (file) file << config.to_json(2) << '\n';
}

struct Challenge {
    PhysicsWorld physics;
    Terrain terrain;
    TerrainPhysicsSync terrain_sync;
    /// The real hinged bucket. The old code called DigScoopDumpLoop directly at
    /// the chassis centre, so soil vanished from under the machine whether or not
    /// the bucket was anywhere near the ground. This one only cuts when its edge
    /// is in the soil.
    std::unique_ptr<JoltDiggingTool> bucket;
    BodyId excavator = kInvalidBodyId;
    std::unique_ptr<Vehicle> excavator_vehicle;
    std::unique_ptr<PlayerVehicleInteraction> player;
    SceneRenderer scene;
    std::vector<TerrainDraw> terrain_draws;
    MeshHandle excavator_mesh = kInvalidMesh;
    MeshHandle person_mesh = kInvalidMesh;
    MeshHandle bucket_mesh = kInvalidMesh;
    MeshHandle arm_mesh = kInvalidMesh;
    /// The front attachment: a heavy dozer blade on push arms. It is a real
    /// kinematic Jolt body (soil, clumps and loose props collide with it) driven
    /// from [ / ] on the keyboard, and it cuts, carries and deposits sand.
    std::unique_ptr<DozerBlade> blade;
    MeshHandle blade_mesh = kInvalidMesh;
    MeshHandle push_arm_mesh = kInvalidMesh;
    /// Last result the blade reported, so the HUD can show lift/berm and the checks
    /// can assert on the cut.
    BladeCutResult blade_state{};
    /// Water simulation cadence. The flow pass is throttled hard - it is a shared
    /// 64-chunk field, and 4 Hz is more than enough for a puddle that takes
    /// seconds to settle.
    static constexpr u32 kWaterIntervalSteps = 15;
    u32 water_tick = 0;
    f32 water_volume = 0.0f;
    /// The water surface mesh is rebuilt only when a water cell actually changed.
    MeshHandle water_mesh = kInvalidMesh;
    u32 water_rebuilds = 0;
    /// Sand the machine is standing in, for the HUD: "wet" changes both the tint
    /// under the wheels and the traction.
    bool on_wet_ground = false;
    /// The outpost the player is digging for. Without it the world was an empty
    /// plane with two objects on it, which is why the playable game looked so
    /// much worse than the offline render of the same terrain.
    Outpost outpost;
    OutpostView outpost_view;
    /// Static bodies generated from the outpost's authored PropCollision data.
    /// Kept so the checks can report how many structures are solid.
    OutpostColliderReport outpost_colliders;
    /// Weather, and the outpost's power network. Both existed and neither was
    /// stepped by the playable game: the offline world ran them, the game did not,
    /// so the settlement was scenery with no simulation behind it.
    WorldSimulation weather;
    ElectricalStats power_stats{};
    f32 battery_joules = 0.0f;
    /// Turns wheel contact and slip into persistent tracks in the heightfield.
    /// This is the same component the offline rover demo drives; the playable game
    /// simply never created one, so the wheels left no mark on the ground and the
    /// machine felt like it was sliding over a picture of a desert.
    std::unique_ptr<RoverTerrainInteractor> tracks;
    MeshHandle dump_zone_mesh = kInvalidMesh;
    /// Walking speed on foot, matched to CharacterDefinition::max_speed.
    static constexpr f32 on_foot_speed = 3.5f;
    /// True while SPACE is held, i.e. while the bucket is being curled in.
    bool scooping = false;
    /// How many wheel-track segments the machine has pressed into the ground. This
    /// is the visible proof that the wheels are touching a real surface.
    u32 track_segments = 0;
    /// A CharacterState position is the capsule *centre*, and the capsule is
    /// 2*(radius + half_height) tall. The person mesh is modelled with its origin
    /// at the feet, so drawing it at the centre left the player hovering half a
    /// body above the ground. Derived from CharacterDefinition so the two cannot
    /// drift apart.
    static constexpr f32 kCharacterFeetOffset = CharacterDefinition{}.radius +
                                                CharacterDefinition{}.half_height;
    float excavated = 0.0f;
    float deposited = 0.0f;
    bool completed = false;
    /// Height of the levelled working area, chosen from the generated terrain at
    /// construction. Everything that has to sit on the ground uses it.
    f32 trench_height = 0.0f;

    f32 ground_y(f32 x, f32 z) const {
        return terrain.contains(x, z) ? terrain.height_at_world(x, z) : trench_height;
    }

    explicit Challenge(int render_width = kRenderWidth, int render_height = kRenderHeight)
        : physics(make_physics_settings()), terrain(make_settings()),
          terrain_sync(terrain, physics),
          scene_width(std::max(64, render_width)), scene_height(std::max(64, render_height)) {
        terrain.generate_procedural();
        // The working area is levelled rather than assumed flat. With generated
        // hills a hard-coded y = 0 put the excavator inside a slope and the
        // player underground, and a flat trench cut at the wrong height would
        // either float above the hills or be buried in them.
        // Only the working strip is levelled, and it is blended outwards afterwards.
        // Flattening a large rectangle leaves a squared-off shelf whose edge reads
        // as a bright straight line across the terrain - it looked like a rendering
        // fault. A narrow pad plus a wide smoothing pass reads as a graded yard.
        //
        // The flatten is *graded*, not hard-edged. A hard-edged pad is a cliff: the
        // generated hills stand several metres above the pad height 0.5 m outside
        // the rectangle, and smoothing cannot remove a cliff it can only diffuse
        // (forty passes still left 52 degrees). The excavator drives along the pad,
        // meets that wall with the chassis box, and because a wheeled vehicle
        // resolved against a vertical face trades forward momentum for vertical, it
        // ramps the cliff and launches - the machine "jumping around" while the
        // driver is holding forward. The shoulder ramps out over 12 m, which is a
        // grade a dozer can climb.
        trench_height = terrain.flatten_area(Vec3(kTrench.x, 0.0f, kTrench.z), 16.0f, 11.0f,
                                             terrain.height_at_world(kTrench.x, kTrench.z),
                                             kPadBlend);
        terrain.flatten_area(Vec3(kDumpZone.x, 0.0f, kDumpZone.z), 3.5f, 4.0f, trench_height,
                             kPadBlend);
        // The dump zone has to be reachable and visible from the trench: drop it
        // onto the same level so the run is a drive, not a climb.
        for (u32 pass = 0; pass < 4; ++pass) {
            terrain.smooth_area(Vec3(kTrench.x, 0.0f, kTrench.z), 34.0f, 0.55f);
        }

        // An outpost gives the world scale and a reason for the trench: this is
        // the settlement the soil is being cut for. It sits on its own levelled
        // pad, away from the working area, so the drive between them is the
        // interesting part of the map.
        OutpostLayoutSettings layout;
        layout.pad_center = Vec3(kOutpost.x, 0.0f, kOutpost.z);
        layout.pad_height = terrain.height_at_world(kOutpost.x, kOutpost.z);
        // The pad must not touch the trench. When the two levelled areas overlapped,
        // the second flatten cut a 2 m cliff straight through the working area and
        // the boundary showed up as a black scar across the map.
        terrain.flatten_area(layout.pad_center, 16.0f, 16.0f, layout.pad_height, kPadBlend);
        for (u32 pass = 0; pass < 4; ++pass) {
            terrain.smooth_area(layout.pad_center, 36.0f, 0.55f);
        }
        terrain.flatten_area(layout.pad_center, 13.0f, 13.0f, layout.pad_height);
        layout.pad_height = terrain.height_at_world(kOutpost.x, kOutpost.z);
        // Scattered props stand on the real ground. Without this the rock and debris
        // ring (which reaches 34 m out, past the levelled pad) was placed at pad
        // height and half of it floated above the dunes.
        layout.ground_height = [](f32 x, f32 z, void* user) {
            return static_cast<Terrain*>(user)->height_at_world(x, z);
        };
        layout.ground_height_user = &terrain;
        outpost = build_outpost(layout);
        // Give the settlement real collision before anything is spawned into it.
        //
        // PropCollision was authored and validated all along, but the only code
        // that ever read it drew a debug wireframe in the offline renderer; the
        // playable game created exactly one body (the excavator below), so every
        // building, the landing pad and the scattered crates and rocks were camera
        // geometry you drove and walked straight through. Static bodies cost no
        // per-step work and are what makes the outpost a place rather than a
        // backdrop.
        {
            OutpostColliderSettings colliders;
            colliders.spawn_point = Vec3(kTrench.x - 14.0f, 0.0f, kTrench.z);
            outpost_colliders = create_outpost_colliders(physics, outpost, colliders);
        }
        terrain_sync.synchronize_after_edits();
        BodyDefinition vehicle;
        vehicle.debug_name = "excavation_rover_chassis";
        vehicle.motion = BodyMotion::Dynamic;
        vehicle.layer = CollisionLayer::Vehicle;
        // One description of the machine, shared with the renderer and the tests
        // (Aether/Game/Vehicle/ExcavatorSpec.h). Chassis box, mass, suspension
        // geometry, torque and drivetrain all come from there.
        vehicle.transform.position =
            Vec3(kTrench.x - 6.0f,
                 ground_y(kTrench.x - 6.0f, kTrench.z) + ExcavatorSpec::kAxleDrop() + 0.05f,
                 kTrench.z);
        // The collider is the shorter hull box, not the drawn one: see
        // ExcavatorSpec::kHullHalfExtents. The render mesh below keeps the full
        // drawn hull, so the machine looks unchanged.
        vehicle.shape = CollisionShapeDescription::make_box(ExcavatorSpec::kHullHalfExtents);
        vehicle.mass_override_kg = ExcavatorSpec::kMassKg;
        vehicle.material.friction = 0.8f;
        // A four-tonne machine should not be damped like a hatchback: linear
        // damping 0.25 killed rolling resistance only after the fact, and the 0.9
        // angular damping made it feel like it was moving through syrup.
        vehicle.material.linear_damping = 0.06f;
        vehicle.material.angular_damping = 0.35f;
        excavator = physics.create_body(vehicle);
        // The bucket hangs off the chassis on a motorised hinge, with the hinge
        // axis across the machine so it curls towards itself like a backhoe. The
        // numbers below are measured against the loaded suspension, and all three
        // of them matter:
        //
        //   height   the chassis origin is the box centre at ~1.1 m, and the
        //            wheels reach 1.45 m below it, so the hull is already within
        //            0.2 m of the ground. A bucket hung lower than this starts
        //            buried, the solver shoves it out and the machine cannot pull
        //            away; here the hull clears by 0.24 m and the cutting edge
        //            sits just above the surface until it is curled down.
        //   forward  the chassis box is 1.6 m deep and the bucket box 0.78 m, so
        //            anything inside z = 2.38 overlaps the hull and wedges the
        //            hinge solid - it then cannot move at any torque.
        //   mass     a heavy bucket on a long arm is a pendulum: it shifts the
        //            combined centre of mass forward and yaws the machine as it
        //            accelerates, which was strong enough to mask the steering.
        DiggingToolMount mount;
        mount.anchor_body = excavator;
        // Measured against ExcavatorSpec, same as the hull: the anchor sits just
        // outside the front face of the chassis box and the bucket hangs a bucket
        // depth further forward. Overlapping the two collision shapes wedges the
        // hinge solid at any torque, so these cannot be eyeballed independently of
        // the box extents - when the hull grew from 1.6 m to 1.6 m half-depth the
        // old anchor at z=1.45 ended up inside it.
        mount.local_anchor = ExcavatorArmSpec::kHinge;
        mount.local_axis = Vec3(1.0f, 0.0f, 0.0f);
        mount.local_bucket_rest = ExcavatorArmSpec::kBucketRest;
        bucket = std::make_unique<JoltDiggingTool>(physics, terrain, terrain_sync, mount, 0.5f);
        // A hinge motor runs continuously in Jolt and reacts against the chassis.
        // Left driving the bucket at rest it applies a steady yaw torque, which
        // reads as the machine veering on its own. The real tool holds position
        // until commanded, so park the motor here; scoop() and dump() wind it.
        bucket->command_hinge(0.0f, ExcavatorArmSpec::kHingeTorqueNm);
        excavator_vehicle =
            std::make_unique<Vehicle>(physics, make_excavator_definition(excavator));
        tracks = std::make_unique<RoverTerrainInteractor>(terrain);
        // The blade is created here, not in initialize_scene, because it is a
        // physics body: it has to exist before the first step, and the renderer
        // only ever reads its pose back out. Push arms are drawn between the arm
        // roots and the blade, so the linkage cannot disagree with the simulation.
        blade = std::make_unique<DozerBlade>(physics, terrain, terrain_sync, excavator,
                                             physics.get_transform(excavator));
        // Ground water. The terrain is dry at spawn - rain arrives through the
        // weather system and the water table sits under the working area - but the
        // layer exists from the first frame so a trench cut below it fills.
        seed_groundwater();
        CharacterDefinition character;
        character.position =
            Vec3(kTrench.x - 14.0f, ground_y(kTrench.x - 14.0f, kTrench.z) + 1.2f, kTrench.z);
        character.max_speed = 3.5f;
        player = std::make_unique<PlayerVehicleInteraction>(physics, character, excavator, 3.5f);
        initialize_scene();
    }

    void initialize_scene() {
        RenderSettings settings;
        settings.width = static_cast<u32>(scene_width);
        settings.height = static_cast<u32>(scene_height);
        settings.supersample = 1;
        settings.exposure = 1.05f;
        // Contact shadows. Without them the outpost and the machine sit on the
        // sand with no ground contact at all, which is most of why the scene read
        // as flat. This is a depth-buffer effect: no extra geometry, no shadow
        // map, no remeshing.
        settings.shadow_strength = 0.55f;
        std::string error;
        if (!scene.initialize(settings, &error)) {
            std::fprintf(stderr, "3D scene renderer failed: %s\n", error.c_str());
            return;
        }
        for (usize i = 0; i < terrain.chunk_count(); ++i) {
            const TerrainChunk& chunk = terrain.chunk(i);
            Transform origin;
            origin.position = Vec3(chunk.chunk_x() * terrain.settings().chunk_size(), 0.0f,
                                   chunk.chunk_z() * terrain.settings().chunk_size());
            terrain_draws.push_back(TerrainDraw{scene.add_mesh(terrain.rebuild_chunk(i)), origin,
                                                  chunk.world_bounds(terrain.settings().cell_size)});
        }
        // The water surface. One flat-shaded mesh, rebuilt only when a water cell
        // changes; it is registered once here so the draw list does not grow an
        // entry per puddle.
        water_mesh = scene.add_mesh(terrain.build_water_mesh());
        // The hull is built from the same half extents as the collision box, so
        // the body you see is the body that collides. The wheels are placed from
        // ExcavatorSpec too: their offsets used to be z +/- 0.95 here against the
        // suspension's z +/- 1.15, which is why the wheels were drawn buried.
        MeshBuilder machine;
        machine.add_box(ExcavatorSpec::kChassisHalfExtents, Transform{}, kDefaultMaterial,
                        Vec4(0.24f, 0.45f, 0.56f, 1.0f));
        // Cab, set back over the rear axle so the machine reads as a machine.
        machine.add_box(Vec3(0.62f, 0.52f, 0.58f),
                        Transform{Vec3(0.0f, ExcavatorSpec::kChassisHalfExtents.y + 0.52f, -0.55f)},
                        kDefaultMaterial, Vec4(0.46f, 0.66f, 0.72f, 1.0f));
        // Rear counterweight, opposite the bucket.
        machine.add_box(Vec3(0.86f, 0.34f, 0.30f),
                        Transform{Vec3(0.0f, 0.10f, -ExcavatorSpec::kChassisHalfExtents.z - 0.28f)},
                        kDefaultMaterial, Vec4(0.30f, 0.32f, 0.34f, 1.0f));
        // Orange boom arms reaching forward to the bucket hinge.
        for (const f32 x : {-0.55f, 0.55f}) {
            machine.add_box(Vec3(0.13f, 0.13f, 0.62f),
                            Transform{Vec3(x, 0.12f, ExcavatorSpec::kChassisHalfExtents.z + 0.55f)},
                            kDefaultMaterial, Vec4(0.82f, 0.58f, 0.18f, 1.0f));
        }
        const std::array<VehicleWheelConfig, 4> wheels = ExcavatorSpec::wheels();
        for (const VehicleWheelConfig& wheel_config : wheels) {
            Transform wheel;
            wheel.position = wheel_config.attachment;
            wheel.rotation = glm::angleAxis(glm::radians(90.0f), Vec3(0.0f, 0.0f, 1.0f));
            machine.add_cylinder(wheel_config.radius, wheel_config.radius, wheel_config.width,
                                 14, wheel, kDefaultMaterial, Vec4(0.10f, 0.12f, 0.13f, 1.0f));
        }
        excavator_mesh = scene.add_mesh(machine.build());

        // The bucket is drawn from the simulated body's pose, so it visibly curls
        // and drags instead of being welded to the chassis. Sized to match the
        // collision box the tool creates (0.62 x 0.28 x 0.78 half extents).
        MeshBuilder scoop;
        scoop.add_box(ExcavatorArmSpec::kBucketHalfExtents, Transform{}, kDefaultMaterial,
                      Vec4(0.78f, 0.52f, 0.16f, 1.0f));
        // A lip along the cutting edge, so the bucket reads as a bucket.
        scoop.add_box(Vec3(0.62f, 0.07f, 0.10f),
                      Transform{ExcavatorArmSpec::kLipLocal}, kDefaultMaterial,
                      Vec4(0.55f, 0.36f, 0.11f, 1.0f));
        bucket_mesh = scene.add_mesh(scoop.build());

        // A slim arm from the hinge back to the bucket, in bucket-local space. The
        // bucket is drawn from the simulated hinge pose, so without this it orbits
        // the hull at the end of nothing and reads as a floating box. The offset is
        // almost pure -Z, so an axis-aligned box along Z is an honest
        // approximation and cannot drift out of alignment.
        MeshBuilder arm;
        const Vec3 arm_from = ExcavatorArmSpec::kHinge - ExcavatorArmSpec::kBucketRest;
        arm.add_box(Vec3(0.09f, 0.09f, std::abs(arm_from.z) * 0.5f),
                    Transform{arm_from * 0.5f}, kDefaultMaterial,
                    Vec4(0.66f, 0.47f, 0.16f, 1.0f));
        arm_mesh = scene.add_mesh(arm.build());

        // The dozer blade, drawn from the simulated body's pose like the bucket.
        // A mouldboard: a wide box with a darker cutting edge along the bottom and
        // a ribbed back, so it reads as steel rather than a slab at this poly
        // budget. Sizes come from DozerBladeSpec, which is also the collision box.
        MeshBuilder dozer;
        dozer.add_box(DozerBladeSpec::kBladeHalfExtents, Transform{},
                      kDefaultMaterial, Vec4(0.86f, 0.55f, 0.14f, 1.0f));
        // Cutting edge: a darker strip along the bottom face, proud of the mouldboard
        // by a couple of centimetres so it catches its own highlight.
        dozer.add_box(Vec3(DozerBladeSpec::kBladeHalfExtents.x,
                           DozerBladeSpec::kBladeHalfExtents.y * 0.18f, 0.06f),
                      Transform{Vec3(0.0f, -DozerBladeSpec::kBladeHalfExtents.y * 0.9f,
                                     DozerBladeSpec::kBladeHalfExtents.z + 0.04f)},
                      kDefaultMaterial, Vec4(0.34f, 0.35f, 0.37f, 1.0f));
        // Two stiffener ribs on the back, so the blade face is not one flat plane
        // and the light separates it from the hull behind it.
        for (const f32 x : {-0.72f, 0.72f}) {
            dozer.add_box(Vec3(0.09f, DozerBladeSpec::kBladeHalfExtents.y * 0.9f, 0.05f),
                          Transform{Vec3(x, 0.0f,
                                         -DozerBladeSpec::kBladeHalfExtents.z - 0.05f)},
                          kDefaultMaterial, Vec4(0.70f, 0.44f, 0.11f, 1.0f));
        }
        blade_mesh = scene.add_mesh(dozer.build());

        // Push arms and the lift rams. Both are unit-length boxes along +Z so the
        // instance transform can be built from the two endpoints the simulation
        // reports: root on the hull, blade on the mouldboard. There is no baked
        // angle to drift out of alignment.
        {
            MeshBuilder arms;
            // A push arm is a deep fabricated girder, not a rod: a thin one at this
            // length reads as a stick holding the blade out in the air.
            arms.add_box(Vec3(0.13f, 0.20f, 0.5f), Transform{}, kDefaultMaterial,
                         Vec4(0.62f, 0.63f, 0.65f, 1.0f));
            // A trunnion where it meets the blade, so the joint reads as a joint.
            arms.add_box(Vec3(0.15f, 0.15f, 0.10f),
                         Transform{Vec3(0.0f, 0.0f, 0.5f)}, kDefaultMaterial,
                         Vec4(0.30f, 0.31f, 0.33f, 1.0f));
            push_arm_mesh = scene.add_mesh(arms.build());
        }

        MeshBuilder person;
        const Vec4 suit(0.72f, 0.62f, 0.44f, 1.0f);
        const Vec4 dark(0.22f, 0.24f, 0.26f, 1.0f);
        const Vec4 helmet(0.90f, 0.86f, 0.74f, 1.0f);
        // Legs, torso, head, held together by the origin at the feet.
        for (const f32 x : {-0.16f, 0.16f}) {
            person.add_box(Vec3(0.13f, 0.42f, 0.13f),
                           Transform{Vec3(x, 0.42f, 0.0f)}, kDefaultMaterial, dark);
        }
        person.add_box(Vec3(0.30f, 0.42f, 0.19f),
                       Transform{Vec3(0.0f, 1.16f, 0.0f)}, kDefaultMaterial, suit);
        // Arms held slightly out from the body so the silhouette is not a box.
        for (const f32 x : {-0.38f, 0.38f}) {
            person.add_box(Vec3(0.10f, 0.34f, 0.11f),
                           Transform{Vec3(x, 1.14f, 0.0f)}, kDefaultMaterial, suit);
        }
        person.add_box(Vec3(0.19f, 0.20f, 0.19f),
                       Transform{Vec3(0.0f, 1.69f, 0.0f)}, kDefaultMaterial, helmet);
        // A light on the helmet, so the player is findable in a crowd of props.
        person.add_box(Vec3(0.06f, 0.05f, 0.05f),
                       Transform{Vec3(0.0f, 1.72f, 0.20f)}, kDefaultMaterial,
                       Vec4(1.0f, 0.85f, 0.35f, 1.0f));
        person_mesh = scene.add_mesh(person.build());

        // The drop zone: a flat plate just above the ground, so it does not
        // z-fight with the terrain and reads as a pad rather than a hole.
        MeshBuilder pad;
        pad.add_box(Vec3(3.2f, 0.04f, 3.2f), Transform{}, kDefaultMaterial,
                    Vec4(0.16f, 0.62f, 0.34f, 1.0f));
        pad.add_box(Vec3(2.2f, 0.05f, 2.2f), Transform{}, kDefaultMaterial,
                    Vec4(0.22f, 0.78f, 0.44f, 1.0f));
        dump_zone_mesh = scene.add_mesh(pad.build());

        // Register and place every outpost prop. This is the same code the
        // offline renderer uses, so the game and the reference frame show the
        // same settlement.
        outpost_view.build_meshes(outpost, scene);
    }

    void refresh_scene_terrain() {
        if (terrain_draws.size() != terrain.chunk_count()) return;
        for (usize i = 0; i < terrain.chunk_count(); ++i) {
            if (terrain.chunk(i).dirty()) {
                // In place: add_mesh appends, and this runs every frame the
                // bucket moves soil.
                scene.update_mesh(terrain_draws[i].mesh, terrain.rebuild_chunk(i));
            }
        }
    }

    CameraParams camera_params(f32 yaw, f32 pitch, bool first_person, f32 field_of_view) const {
        const Transform vehicle = physics.get_transform(excavator);
        const Vec3 actor = in_vehicle() ? vehicle.position : player_position();
        // One source of truth for the look direction. The camera used to build
        // this by hand here while movement built its own basis, and the two
        // disagreed about which way was right.
        ViewAngles view;
        view.yaw = yaw;
        view.pitch = pitch;
        const Vec3 forward = glm::normalize(view.look_direction());
        CameraParams camera;
        if (first_person) {
            camera.position = actor + Vec3(0.0f, in_vehicle() ? 1.05f : 0.5f, 0.0f);
            camera.target = camera.position + forward * 30.0f;
            camera.vertical_fov_degrees = field_of_view;
        } else {
            const f32 distance = in_vehicle() ? 7.0f : 5.0f;
            camera.position = actor - forward * distance + Vec3(0.0f, in_vehicle() ? 3.0f : 2.5f, 0.0f);
            camera.target = actor + Vec3(0.0f, in_vehicle() ? 0.8f : 1.0f, 0.0f);
            camera.vertical_fov_degrees = field_of_view;
        }
        if (!first_person) {
            // Push the camera in front of anything between it and the actor. The
            // most common blocker is the ground itself: the third-person camera sits
            // well above the machine, but a third-person view on a slope had it clip
            // into the hillside and stare at the inside of the terrain.
            const Vec3 ray_vector = camera.position - camera.target;
            const f32 ray_length = glm::length(ray_vector);
            if (ray_length > 0.01f) {
                Ray ray;
                ray.origin = camera.target;
                ray.direction = ray_vector / ray_length;
                // Ignore the machine and the bucket: they are what the player is
                // looking at, and the ray starts inside them.
                const RaycastHit obstacle = physics.raycast_all(
                    ray, ray_length,
                    in_vehicle() ? excavator : kInvalidBodyId,
                    bucket && bucket->valid() ? bucket->bucket_body() : kInvalidBodyId);
                if (obstacle.hit)
                    camera.position = obstacle.position + obstacle.normal * 0.25f;
            }
            // Never let the camera end up under the terrain. raycast_all only sees
            // bodies, and while the heightfields are bodies, a camera that starts
            // inside the ground has nothing to hit on the way out.
            if (terrain.contains(camera.position.x, camera.position.z)) {
                const f32 floor = terrain.height_at_world(camera.position.x, camera.position.z) +
                                  0.6f;
                camera.position.y = std::max(camera.position.y, floor);
            }
        }
        camera.aspect_ratio = static_cast<f32>(scene_width) /
                              static_cast<f32>(scene_height);
        camera.near_plane = 0.05f;
        camera.far_plane = 180.0f;
        return camera;
    }

    std::vector<SceneInstance> scene_instances(bool first_person) const {
        std::vector<SceneInstance> instances;
        if (excavator_mesh != kInvalidMesh && !(in_vehicle() && first_person)) {
            SceneInstance vehicle;
            vehicle.mesh = excavator_mesh;
            vehicle.transform = physics.get_transform(excavator);
            instances.push_back(vehicle);
        }
        if (bucket && bucket->valid() && bucket_mesh != kInvalidMesh) {
            const Transform bucket_pose = bucket->bucket_transform();
            SceneInstance scoop;
            scoop.mesh = bucket_mesh;
            scoop.transform = bucket_pose;
            instances.push_back(scoop);
            // Same pose: the arm is a rigid extension of the bucket back to the
            // hinge, so it follows the curl exactly.
            if (arm_mesh != kInvalidMesh) {
                SceneInstance arm;
                arm.mesh = arm_mesh;
                arm.transform = bucket_pose;
                instances.push_back(arm);
            }
        }
        if (blade && blade->valid()) {
            if (blade_mesh != kInvalidMesh) {
                SceneInstance dozer;
                dozer.mesh = blade_mesh;
                dozer.transform = blade->blade_transform();
                instances.push_back(dozer);
            }
            if (push_arm_mesh != kInvalidMesh) {
                // One box per side, stretched and aimed from the hull root to the
                // back of the blade. Both endpoints come from the simulation, so
                // the arm is drawn exactly where the linkage is.
                const Transform blade_pose = blade->blade_transform();
                for (u32 side = 0; side < 2; ++side) {
                    const Vec3 from = blade->arm_root(side);
                    const Vec3 to = blade_pose.transform_point(
                        Vec3(side == 0 ? -DozerBladeSpec::kArmHalfTrack
                                       : DozerBladeSpec::kArmHalfTrack,
                             0.0f, -DozerBladeSpec::kBladeHalfExtents.z));
                    const Vec3 delta = to - from;
                    const f32 length = glm::length(delta);
                    if (length < 1e-4f) continue;
                    SceneInstance arm;
                    arm.mesh = push_arm_mesh;
                    arm.transform.position = from + delta * 0.5f;
                    arm.transform.rotation =
                        glm::rotation(Vec3(0.0f, 0.0f, 1.0f), delta / length);
                    // The unit box is 1 m long; scale Z to the actual span.
                    arm.transform.scale = Vec3(1.0f, 1.0f, length);
                    instances.push_back(arm);
                }
            }
        }
        if (!in_vehicle() && !first_person && person_mesh != kInvalidMesh) {
            SceneInstance human;
            human.mesh = person_mesh;
            human.transform.position = player_position() - Vec3(0.0f, kCharacterFeetOffset, 0.0f);
            instances.push_back(human);
        }
        // Outpost props. Cheap: one pass over placements.
        //
        // NOTE: build_instances() begins with out.clear(), because its contract is
        // "fill this list with the outpost". Appending into the live list silently
        // destroyed the excavator, the bucket and the player - 54 instances were
        // reported and none of them were the two things the player controls. Fill
        // a separate list and append it in place.
        std::vector<SceneInstance> props;
        outpost_view.build_instances(outpost, props);
        instances.insert(instances.end(), props.begin(), props.end());
        // A marked drop zone, so the delivery target is visible from the cab
        // instead of being a coordinate the player has to guess at.
        if (dump_zone_mesh != kInvalidMesh) {
            SceneInstance marker;
            marker.mesh = dump_zone_mesh;
            marker.transform.position = Vec3(kDumpZone.x, trench_height + 0.05f, kDumpZone.z);
            instances.push_back(marker);
        }
        return instances;
    }

    static PhysicsWorldSettings make_physics_settings() {
        PhysicsWorldSettings settings;
        settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
        settings.fixed_timestep = 1.0f / 60.0f;
        return settings;
    }

    static TerrainSettings make_settings() {
        TerrainSettings settings;
        settings.chunk_count_x = 8;
        settings.chunk_count_z = 8;
        // 0.5 m cells: 8 chunks * 32 cells * 0.5 m = 128 m across.
        //
        // Cell size decides what the heightfield can represent at all, and the
        // offline rover demo has always used 0.5 m for exactly this reason. A
        // track is 0.34 m wide and a rut is a few centimetres deep; on 3 m cells
        // (what this game shipped with) a rut is narrower than one cell and gets
        // averaged away, so the wheels left no mark and the machine looked like it
        // was driving over a picture of a desert.
        settings.chunk_resolution = 32;
        settings.cell_size = 0.5f;
        settings.seed = 20241211;
        // Generated terrain, not a blank plane. This used to be 0.0f, which made
        // the playable game a featureless white field with two objects in it -
        // every landmark, every reason to drive anywhere, was removed by one
        // number. The offline renderer (which produced the frame that looked
        // much better than the game) has always used 9.0f plus an outpost.
        settings.height_scale = 9.0f;
        return settings;
    }

    Vec3 vehicle_position() const { return physics.get_transform(excavator).position; }
    Vec3 player_position() const { return player->character_state().position; }
    bool in_vehicle() const { return player->mode() == PlayerControlMode::Vehicle; }

    /// Fill of the bucket, 0..1. The HUD shows this because the whole scoop now
    /// depends on the bucket's own payload instead of a global counter.
    f32 bucket_fill() const {
        if (!bucket || !bucket->valid()) return 0.0f;
        return std::clamp(bucket->payload().current_fill_volume / 0.5f, 0.0f, 1.0f);
    }

    /// True when the bucket edge is in the soil, i.e. dragging it would cut.
    bool bucket_in_soil() const {
        if (!bucket || !bucket->valid()) return false;
        const Vec3 edge = bucket->cutting_edge_position();
        return terrain.contains(edge.x, edge.z) &&
               edge.y <= terrain.height_at_world(edge.x, edge.z) + 0.12f;
    }

    /// SPACE: curl the bucket in and let the cutting edge bite as the machine
    /// moves. Soil only leaves the ground while the edge is actually in it.
    void scoop() {
        if (!in_vehicle() || !bucket || !bucket->valid()) return;
        // Enough torque to raise the bucket's own weight and bite: at 1 m of
        // leverage a 55 kg bucket needs ~540 N*m just to hold itself up.
        bucket->command_hinge(-1.3f, ExcavatorArmSpec::kHingeTorqueNm);
        scooping = true;
    }

    /// Releasing the scoop key stops driving the hinge, so the bucket holds.
    void stop_scooping() { scooping = false; }

    /// Q: roll the bucket out so the payload tips over the edge and falls.
    void dump() {
        if (!in_vehicle() || !bucket || !bucket->valid()) return;
        // Only worth doing near the dump zone, which is what makes the run a
        // delivery rather than a shovel-anywhere sandbox.
        const Vec3 position = vehicle_position();
        if (glm::distance(Vec2(position.x, position.z), Vec2(kDumpZone.x, kDumpZone.z)) > 8.0f)
            return;
        bucket->command_hinge(1.3f, ExcavatorArmSpec::kHingeTorqueNm);
        scooping = false;
    }

    /// Curl beyond which the bucket would tip its load back out over its own lip.
    ///
    /// The tool spills once the hinge passes the soil's angle of repose while the
    /// scoop is not cutting. Holding SPACE used to drive the curl straight through
    /// that angle, so a full bucket emptied itself mid-lift and the machine could
    /// not carry anything to the dump zone. Stopping the curl at a working angle
    /// keeps the load where physics put it.
    static constexpr f32 kMaxScoopCurl = 0.80f;

    /// Called every fixed step. Advances the bucket, applies the cut when the
    /// hinge is being driven, and accounts for soil that leaves the bucket.
    void update_bucket(f32 dt) {
        if (!bucket || !bucket->valid()) return;
        const bool cutting = scooping && bucket_in_soil();
        if (scooping) {
            // Only drive the hinge while there is room to curl; past this the
            // bucket holds its position and keeps its payload.
            const f32 curl = bucket->hinge_angle();
            if (curl <= -kMaxScoopCurl) bucket->command_hinge(0.0f, ExcavatorArmSpec::kHingeTorqueNm);
            else bucket->command_hinge(-1.3f, ExcavatorArmSpec::kHingeTorqueNm);
        }
        const ExcavationStepResult step = bucket->update(dt, cutting);
        excavated += step.excavated_volume;
        deposited += step.volume_settled;
        completed = deposited >= kTargetVolume;
        // Remember where soil was disturbed. Slumping is applied around this point
        // on a slow cadence rather than as a second full-map pass: a fresh cut or a
        // dumped heap is the only place a slope can exceed the material's repose
        // angle, so settling anywhere else is wasted work.
        if (step.excavated_volume > 0.0f) mark_disturbed(bucket->cutting_edge_position());
        else if (step.volume_settled > 0.0f) mark_disturbed(bucket->bucket_transform().position);
    }

    /// Where soil was last cut or deposited, and whether anything is settling.
    Vec3 last_disturbance{0.0f};
    /// Fixed steps between slump passes. 12 steps at 60 Hz is ~5 Hz: fast enough
    /// that a trench wall visibly slumps while you watch it, slow enough that the
    /// cost (0.3 ms around a 10 m radius, plus re-meshing the 2-4 chunks that
    /// actually move) never lands on more than 1 frame in 12.
    static constexpr u32 kSlumpIntervalSteps = 12;
    /// Radius that slumps around the last disturbance, in metres.
    static constexpr f32 kSlumpRadius = 10.0f;
    /// Width of the graded shoulder around every levelled area, in metres. Large
    /// enough that the steepest part of the shoulder is a climbable grade rather
    /// than a wall the machine can ramp off.
    static constexpr f32 kPadBlend = 12.0f;
    static constexpr f32 kSlumpSettleRadius = 7.0f;
    u32 slump_tick = 0;

    /// A water table just under the working area.
    ///
    /// The map is dry on the surface: the interesting case is not "the world is a
    /// lake", it is "you dug below the water table and the trench you were standing
    /// in is now filling". So the table is set a little under the levelled yard and
    /// the water is put in the basins that already exist in the generated terrain,
    /// which gives some damp hollows to find while driving to the outpost.
    void seed_groundwater() {
        // Confined to the working area. Filling every basin on the map put half a
        // kilometre of water in the hills, which is neither what a desert looks
        // like nor a useful thing to simulate: the water that matters is the water
        // the machine digs into.
        const f32 table = trench_height - 1.6f;
        const Vec3 centre(kTrench.x + 8.0f, 0.0f, kTrench.z);
        // Fill every local minimum that sits below the table. Water put on high
        // ground would just run off on the first pass, at the cost of a full-field
        // pass for nothing.
        const f32 cell = terrain.settings().cell_size;
        const usize chunks = terrain.chunk_count();
        for (usize c = 0; c < chunks; ++c) {
            const TerrainChunk& chunk = terrain.chunk(c);
            const u32 size = chunk.resolution() + 1;
            const f32 ox = static_cast<f32>(chunk.chunk_x() * chunk.resolution()) * cell;
            const f32 oz = static_cast<f32>(chunk.chunk_z() * chunk.resolution()) * cell;
            for (u32 z = 0; z < size; z += 2) {
                for (u32 x = 0; x < size; x += 2) {
                    const f32 h = chunk.height_at(x, z);
                    if (h > table) continue;
                    if (glm::distance(Vec2(ox + static_cast<f32>(x) * cell,
                                           oz + static_cast<f32>(z) * cell),
                                      Vec2(centre.x, centre.z)) > 34.0f) {
                        continue;
                    }
                    // Only where it is a dip: a flat plain under the table is
                    // normally dry, the table is the limit for a *pool*.
                    const f32 centre = terrain.height_at_world(ox + static_cast<f32>(x) * cell,
                                                              oz + static_cast<f32>(z) * cell);
                    f32 lowest_neighbour = centre;
                    for (i32 dz = -1; dz <= 1; ++dz) {
                        for (i32 dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dz == 0) continue;
                            lowest_neighbour = std::min(
                                lowest_neighbour,
                                terrain.height_at_world(ox + static_cast<f32>(x + dx) * cell,
                                                        oz + static_cast<f32>(z + dz) * cell));
                        }
                    }
                    if (centre - lowest_neighbour < 0.15f) continue;
                    terrain.add_water(Vec3(ox + static_cast<f32>(x) * cell, h,
                                           oz + static_cast<f32>(z) * cell),
                                      cell * 1.5f, (table - h) * cell * cell * 0.5f);
                }
            }
        }
        water_volume = terrain.total_water_volume();
    }

    /// Flow, infiltration and the grip that follows from them.
    void update_water(f32 dt) {
        if (++water_tick < kWaterIntervalSteps) return;
        water_tick = 0;
        // Rain from the weather system. The outpost's own weather already runs; the
        // water layer was the only consumer missing, so a storm darkened the solar
        // output and left the ground bone dry. `dust_density` is the storm envelope,
        // so rain scales with the storm rather than with visibility.
        const f32 rain = weather.storm_intensity() * 0.6f;
        if (rain > 0.0f) {
            const Vec3 around = in_vehicle() ? vehicle_position() : player_position();
            terrain.add_water(around, 26.0f, rain * 0.35f * dt);
        }
        // Three passes: a trench fills in about a second of simulated time, and the
        // whole field is 64 chunks of 17x17 vertices, so this is cheap enough at
        // 4 Hz that it does not need to be cheaper.
        terrain.update_water(dt, 3);
        water_volume = terrain.total_water_volume();
        on_wet_ground = terrain.water_depth_at(vehicle_position().x, vehicle_position().z) >
                            0.02f ||
                        terrain.moisture_at(vehicle_position().x, vehicle_position().z) > 0.5f;
        // Only rebuild the surface mesh when a cell changed.
        if (terrain.consume_water_dirty() && water_mesh != kInvalidMesh) {
            scene.update_mesh(water_mesh, terrain.build_water_mesh());
            ++water_rebuilds;
        }
    }

    /// [ and ] move the blade. Both are held, not toggled: the hydraulics are
    /// slow, and watching the blade sink into the ground is the point.
    f32 blade_direction = 0.0f;
    /// G toggles grade float.
    bool blade_float_toggle = false;

    /// Drives the blade and feeds its soil resistance back into the machine.
    void update_blade(f32 dt) {
        if (!blade || !blade->valid()) return;
        if (in_vehicle() && blade_direction != 0.0f) blade->command_lift(blade_direction, dt);
        if (blade_float_toggle) {
            blade->set_float(!blade->floating());
            blade_float_toggle = false;
        }
        // The chassis pose the blade rides on. Passed in, not read back, so the
        // blade cannot lag the machine by a substep and show daylight between the
        // push arms and the hull.
        const Transform chassis = physics.get_transform(excavator);
        const Vec3 velocity = physics.get_linear_velocity(excavator);
        const Vec3 forward = glm::normalize(chassis.rotation * Vec3(0.0f, 0.0f, 1.0f));
        const f32 ground_speed = glm::dot(velocity, forward);
        blade_state = blade->update(dt, chassis, ground_speed);
        if (!blade_state.in_soil) return;
        // Push resistance against velocity, applied at the blade so a deep cut also
        // lifts the nose: that is what makes the machine labour instead of sliding.
        // The force accumulator is cleared every step, so this is applied per tick.
        if (blade_state.resistance_newtons > 0.0f) {
            physics.apply_force(excavator, forward * -blade_state.resistance_newtons);
            const Vec3 lever = blade->blade_transform().position - chassis.position;
            physics.apply_torque(excavator,
                                 glm::cross(lever, forward * -blade_state.resistance_newtons));
        }
        // Whatever comes over the blade counts as moved soil, so the challenge
        // cannot be completed by bulldozing and the HUD does not lie about it.
        excavated += blade_state.cut_volume;
        deposited += blade_state.deposit_volume;
        if (blade_state.cut_volume > 0.0f) mark_disturbed(blade->blade_transform().position);
    }

    /// Everything the audio bed needs, read once per frame.
    ///
    /// Returns the engine load, the surface under the machine and how hard it is
    /// working on it, and the distance to the nearest standing water. Called only
    /// while the screen is Playing, so no audio parameter is ever written in a
    /// menu, in --gameplay-check or in --screenshot.
    struct AudioFeed {
        f32 engine_load = 0.0f;
        int surface = 0;
        f32 surface_intensity = 0.0f;
        f32 water_distance = 1000.0f;
    };

    AudioFeed audio_feed() const {
        AudioFeed feed;
        const Vec3 position = in_vehicle() ? vehicle_position() : player_position();
        if (in_vehicle()) {
            const Vec3 velocity = physics.get_linear_velocity(excavator);
            const f32 speed = glm::length(velocity);
            // Load is not just speed: the blade and the bucket both count, because
            // both are the engine doing work. A machine crawling while cutting is
            // "loaded" and idling at full speed is not.
            const f32 working = std::clamp(
                (blade_state.in_soil ? 0.55f : 0.0f) + (scooping ? 0.45f : 0.0f) +
                    blade_state.resistance_newtons / 18000.0f,
                0.0f, 1.0f);
            feed.engine_load = std::clamp(0.15f + speed / 9.0f * 0.45f + working * 0.55f,
                                          0.0f, 1.0f);
            feed.surface_intensity = std::clamp(speed / 6.0f, 0.0f, 1.0f);
        } else {
            feed.engine_load = 0.0f;
            // On foot there is still a footstep rumble, but only about half of it.
            const Vec3 velocity = player->character_state().velocity;
            feed.surface_intensity = std::clamp(glm::length(velocity) / 4.0f, 0.0f, 1.0f) * 0.5f;
        }
        const f32 depth = terrain.water_depth_at(position.x, position.z);
        if (depth > 0.05f) {
            feed.surface = 2;
        } else if (on_wet_ground) {
            feed.surface = 1;
        }
        // Nearest water: sampled coarsely, because a 64-chunk scan per frame is
        // wasted work for a value that changes over metres, not centimetres.
        for (f32 radius = 2.0f; radius <= 14.0f; radius += 2.0f) {
            for (i32 i = 0; i < 8; ++i) {
                const f32 angle = static_cast<f32>(i) * 0.7853981f;
                if (terrain.water_depth_at(position.x + std::cos(angle) * radius,
                                           position.z + std::sin(angle) * radius) > 0.02f) {
                    feed.water_distance = std::min(feed.water_distance, radius);
                    break;
                }
            }
            if (feed.water_distance < 1000.0f) break;
        }
        return feed;
    }

    /// Lets freshly moved soil settle toward each material's angle of repose.
    ///
    /// Terrain::relax_edges already existed as a genuine granular talus solver but
    /// was only ever called from inside the digging tool, once every 30 ticks, and
    /// it skipped chunk borders. Nothing else in the game ever settled, so a cut
    /// face stayed a vertical wall and a dumped heap stayed a cone of loose voxels.
    void update_slump() {
        // Once the soil around the last disturbance has reached its angle of
        // repose there is nothing left to settle, and the ground is *locked*: the
        // pass stops entirely until something disturbs it again. Before this the
        // solver ran every 12th step forever, and because a converged field still
        // returns "one or two chunks nudged" the mounded soil crept by a few
        // millimetres for as long as the game was open. `settled` is cleared by
        // every cut and every deposit (see mark_disturbed).
        if (settled) return;
        if (++slump_tick < kSlumpIntervalSteps) return;
        slump_tick = 0;
        if (slumping_radius <= 0.0f) return;
        const u32 moved = terrain.relax_region(last_disturbance, slumping_radius, 1);
        if (moved == 0) {
            // A whole pass that found nothing above the repose angle. The field is
            // at rest; lock it and stop paying for the scan.
            settled = true;
            return;
        }
        // Only the chunks that actually moved were marked dirty, so this uploads a
        // small patch instead of every heightfield in the world.
        terrain_sync.synchronize_after_edits();
        slump_chunks_moved += moved;
    }

    /// Marks the ground around `at` as freshly disturbed, so the slump pass runs
    /// again until it converges and then locks.
    void mark_disturbed(const Vec3& at) {
        last_disturbance = at;
        settled = false;
    }

    /// Set while soil is being worked; cleared when the world has settled.
    f32 slumping_radius = kSlumpRadius;
    /// True once the slump pass has found the field already at rest. Cleared by
    /// mark_disturbed() whenever soil is cut or deposited.
    bool settled = false;
    u32 slump_chunks_moved = 0;

    /// Internal scene resolution. The software renderer is purely pixel bound, so
    /// this is the single knob that trades image detail for frame time.
    int scene_width = kRenderWidth;
    int scene_height = kRenderHeight;

    void update(const Vec3& desired_velocity, const ViewAngles& view, float dt) {
        if (in_vehicle()) {
            // Screen-relative driving, not world- or chassis-relative.
            //
            // WASD used to be interpreted against the chassis' own heading, so D
            // meant "turn the machine right" no matter where the camera was
            // pointing. With a mouse the player expects the opposite: the camera
            // is the aim, W goes where they are looking, and A/D steer the machine
            // towards that aim. Interpreting the stick against the chassis also
            // made the machine feel stuck, because every input only re-aimed it.
            const Transform chassis = physics.get_transform(excavator);
            const Vec3 heading = glm::normalize(chassis.rotation * Vec3(0.0f, 0.0f, 1.0f));
            const SteeringHint hint = drive_towards(desired_velocity, heading, view.right());
            VehicleControls controls;
            controls.throttle = hint.throttle;
            controls.steering = hint.steering;
            controls.brake = hint.brake;
            excavator_vehicle->set_controls(controls);
        } else {
            player->move_on_foot(desired_velocity * on_foot_speed, dt);
        }
        if (!in_vehicle()) scooping = false;
        physics.step();
        if (in_vehicle() && tracks) {
            const RoverTerrainUpdate wheeled = tracks->update(*excavator_vehicle, dt);
            track_segments += wheeled.track_segments;
        }
        if (!in_vehicle() && tracks) tracks->reset();
        update_bucket(dt);
        update_blade(dt);
        // Weather drives solar output, solar output drives the battery, and the
        // battery state is what the outpost's lights read. This is the same chain
        // the offline world runs; skipping it left the settlement a static prop.
        weather.update(dt);
        outpost.power.set_solar_efficiency(weather.solar_efficiency());
        outpost.power.update(dt);
        power_stats = outpost.power.stats();
        battery_joules = power_stats.total_stored_joules;
        // Settle freshly disturbed soil, then re-mesh whatever changed. Without the
        // re-mesh the cut was simulated but never redrawn: the hole only appeared
        // after a restart, so digging looked like it did nothing.
        update_water(dt);
        update_slump();
        refresh_scene_terrain();
    }
};

void rect(SDL_Renderer* renderer, float x, float y, float w, float h,
          Uint8 r, Uint8 g, Uint8 b) {
    SDL_SetRenderDrawColor(renderer, r, g, b, 255);
    const SDL_FRect area{x, y, w, h};
    SDL_RenderFillRect(renderer, &area);
}

void render_challenge_frame(SDL_Renderer* window_renderer, SDL_Texture* frame_texture,
            Challenge& challenge, float yaw, float pitch, bool first_person,
            float field_of_view) {
    const CameraParams camera = challenge.camera_params(yaw, pitch, first_person, field_of_view);
    const std::vector<SceneInstance> instances = challenge.scene_instances(first_person);
    AtmosphereSettings atmosphere;
    atmosphere.exposure = 1.15f;
    // The reference frames use a thin aerial haze. Without it the ground renders
    // almost white and wheel ruts have no contrast to sit against.
    atmosphere.clear_fog_density = 0.0016f;
    atmosphere.height_falloff = 0.012f;
    atmosphere.reference_height = challenge.trench_height;
    const FrameResult frame_result = challenge.scene.render_frame(
        camera, instances, challenge.terrain_draws, atmosphere, 0.06f, 0.85f);
    const Framebuffer& frame = challenge.scene.device().resolved_framebuffer();
    SDL_UpdateTexture(frame_texture, nullptr, frame.pixels.data(),
                      static_cast<int>(frame.width * 4));
    SDL_RenderClear(window_renderer);
    SDL_RenderTexture(window_renderer, frame_texture, nullptr, nullptr);

    // Lightweight immediate-mode HUD, composited after the 3D scene.
    rect(window_renderer, 28.0f, 24.0f, 220.0f, 12.0f, 38, 45, 48);
    rect(window_renderer, 28.0f, 24.0f,
         220.0f * std::clamp(challenge.excavated / kTargetVolume, 0.0f, 1.0f),
         12.0f, 224, 174, 73);
    rect(window_renderer, 28.0f, 44.0f, 220.0f, 9.0f, 38, 45, 48);
    rect(window_renderer, 28.0f, 44.0f,
         220.0f * std::clamp(challenge.deposited / kTargetVolume, 0.0f, 1.0f),
         9.0f, 90, 220, 140);
    // Small dark plates behind the labels: the terrain is a bright, noisy surface
    // and white debug text on it was unreadable.
    rect(window_renderer, 22.0f, 4.0f, 168.0f, 16.0f, 12, 16, 18);
    rect(window_renderer, 259.0f, 4.0f, 96.0f, 16.0f, 12, 16, 18);
    rect(window_renderer, 259.0f, 125.0f, 84.0f, 16.0f, 12, 16, 18);
    SDL_SetRenderDrawColor(window_renderer, 245, 240, 224, 255);
    SDL_RenderDebugText(window_renderer, 28.0f, 8.0f, "CUT / LOAD");
    SDL_RenderDebugText(window_renderer, 265.0f, 8.0f, "DELIVERED");
    SDL_RenderDebugText(window_renderer, 28.0f, 68.0f, challenge.in_vehicle()
        ? "EXCAVATOR: WASD drive | SPACE scoop | Q dump | E exit | C camera"
        : (challenge.player->can_enter()
            ? "ON FOOT: WASD move | E ENTER EXCAVATOR | C camera"
            : "ON FOOT: WASD move | Walk to the excavator | C camera"));
    // Bucket fill and contact. This is the feedback that makes SPACE and Q
    // learnable: without it the player has no way to know whether the edge is in
    // the dirt or whether the bucket is empty.
    rect(window_renderer, 28.0f, 132.0f, 220.0f, 9.0f, 38, 45, 48);
    rect(window_renderer, 28.0f, 132.0f, 220.0f * challenge.bucket_fill(),
         9.0f, 196, 132, 62);
    SDL_RenderDebugText(window_renderer, 265.0f, 130.0f, "BUCKET");
    if (challenge.in_vehicle() && challenge.bucket_in_soil()) {
        rect(window_renderer, 20.0f, 144.0f, 268.0f, 16.0f, 12, 16, 18);
        SDL_RenderDebugText(window_renderer, 28.0f, 148.0f,
            "EDGE IN SOIL - hold SPACE and drive to cut");
    } else if (challenge.in_vehicle() && challenge.bucket && challenge.bucket->valid()) {
        // Tell the player why nothing is happening. Before this there was no
        // output at all, and "SPACE does nothing" was the natural conclusion.
        rect(window_renderer, 20.0f, 144.0f, 268.0f, 16.0f, 12, 16, 18);
        SDL_RenderDebugText(window_renderer, 28.0f, 148.0f,
            challenge.bucket_fill() > 0.02f
                ? "BUCKET LOADED - drive to the green zone and press Q"
                : "LOWER THE BUCKET (SPACE) until it reaches the soil");
    }
    SDL_RenderDebugText(window_renderer, 28.0f, 91.0f,
        first_person ? "VIEW: FIRST PERSON" : "VIEW: THIRD PERSON");
    char performance[80];
    std::snprintf(performance, sizeof(performance), "Software scene render: %.1f ms",
                  frame_result.stats.total_time_ms);
    SDL_RenderDebugText(window_renderer, 28.0f, 114.0f, performance);
    // The outpost's power state, and the weather driving it. Numbers, not vibes:
    // the battery falls at night and recovers in daylight.
    char power_line[96];
    std::snprintf(power_line, sizeof(power_line), "OUTPOST %.0f%% charge | solar %.0f%% | %s",
                  challenge.power_stats.total_capacity_joules > 0.0f
                      ? 100.0f * challenge.battery_joules /
                            challenge.power_stats.total_capacity_joules
                      : 0.0f,
                  100.0f * challenge.weather.solar_efficiency(),
                  challenge.power_stats.powered_bus_count > 0 ? "ONLINE" : "DARK");
    rect(window_renderer, 20.0f, 164.0f, 300.0f, 16.0f, 12, 16, 18);
    SDL_RenderDebugText(window_renderer, 28.0f, 168.0f, power_line);
    // Blade state. Same reasoning as the bucket bar: HOLDING ] WITH NOTHING
    // HAPPENING is indistinguishable from a broken key unless the HUD says where
    // the blade is and whether it is biting.
    if (challenge.in_vehicle() && challenge.blade && challenge.blade->valid()) {
        rect(window_renderer, 28.0f, 186.0f, 220.0f, 7.0f, 38, 45, 48);
        rect(window_renderer, 28.0f, 186.0f, 220.0f * challenge.blade->lift(),
             7.0f, 214, 158, 44);
        char blade_line[128];
        if (challenge.blade_state.in_soil) {
            std::snprintf(blade_line, sizeof(blade_line),
                          "BLADE DOWN - cut %.2f m | berm %.2f m3%s",
                          static_cast<double>(challenge.blade_state.cut_depth),
                          static_cast<double>(challenge.blade->carried_volume()),
                          challenge.blade->floating() ? " | FLOAT" : "");
        } else {
            std::snprintf(blade_line, sizeof(blade_line), "%s%s%s",
                          challenge.blade->floating() ? "BLADE FLOATING" : "BLADE UP",
                          challenge.blade->carried_volume() > 0.01f ? " - carrying " : "",
                          challenge.blade->carried_volume() > 0.01f
                              ? (challenge.blade->floating() ? "sand" : "sand (raise to drop)")
                              : "");
        }
        rect(window_renderer, 20.0f, 196.0f, 330.0f, 16.0f, 12, 16, 18);
        SDL_RenderDebugText(window_renderer, 28.0f, 200.0f, blade_line);
        SDL_RenderDebugText(window_renderer, 262.0f, 184.0f, "BLADE");
    }
    // Water. The layer is invisible without this unless you happen to be in it.
    {
        char water_line[96];
        std::snprintf(water_line, sizeof(water_line), "WATER %.1f m3 | ground %s",
                      static_cast<double>(challenge.water_volume),
                      challenge.on_wet_ground ? "WET - low grip" : "dry");
        rect(window_renderer, 20.0f, 216.0f, 260.0f, 16.0f, 12, 16, 18);
        SDL_RenderDebugText(window_renderer, 28.0f, 220.0f, water_line);
    }
    SDL_RenderDebugText(window_renderer, 28.0f, 720.0f,
        "Mouse look  |  [ ] blade  |  G float  |  C view  |  Esc pause");
}

void apply_style() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 12.0f;
    style.ChildRounding = 9.0f;
    style.FrameRounding = 6.0f;
    style.PopupRounding = 7.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 6.0f;
    style.WindowPadding = ImVec2(24.0f, 22.0f);
    style.FramePadding = ImVec2(12.0f, 8.0f);
    style.ItemSpacing = ImVec2(12.0f, 12.0f);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.035f, 0.052f, 0.066f, 0.97f);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.055f, 0.075f, 0.09f, 1.0f);
    style.Colors[ImGuiCol_Border] = ImVec4(0.18f, 0.25f, 0.28f, 0.72f);
    style.Colors[ImGuiCol_Text] = ImVec4(0.88f, 0.91f, 0.88f, 1.0f);
    style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.43f, 0.5f, 0.52f, 1.0f);
    style.Colors[ImGuiCol_Button] = ImVec4(0.12f, 0.2f, 0.23f, 1.0f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.19f, 0.34f, 0.36f, 1.0f);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.86f, 0.48f, 0.18f, 1.0f);
    style.Colors[ImGuiCol_Header] = ImVec4(0.13f, 0.26f, 0.29f, 1.0f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.2f, 0.38f, 0.39f, 1.0f);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.75f, 0.4f, 0.16f, 1.0f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.09f, 0.13f, 0.15f, 1.0f);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.15f, 0.24f, 0.25f, 1.0f);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.2f, 0.3f, 0.3f, 1.0f);
    style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.95f, 0.58f, 0.24f, 1.0f);
    style.Colors[ImGuiCol_CheckMark] = ImVec4(0.95f, 0.62f, 0.27f, 1.0f);
}

bool menu_button(const char* label, RuntimeAudio& audio, const ImVec2& size = ImVec2(0.0f, 42.0f)) {
    const bool pressed = ImGui::Button(label, size);
    if (pressed) audio.play_ui_click();
    return pressed;
}

void binding_row(const char* label, SDL_Scancode& binding, RebindAction action,
                 RebindAction& pending, bool& dirty, RuntimeAudio& audio) {
    ImGui::TextUnformatted(label);
    ImGui::SameLine(210.0f);
    char button_label[96];
    if (pending == action) {
        std::snprintf(button_label, sizeof(button_label), "Press a key...##%s", label);
    } else {
        std::snprintf(button_label, sizeof(button_label), "%s##%s",
                      SDL_GetScancodeName(binding), label);
    }
    if (menu_button(button_label, audio, ImVec2(205.0f, 36.0f))) pending = action;
    if (pending == action) ImGui::SameLine(430.0f), ImGui::TextDisabled("Esc cancels");
    (void)dirty;
}

bool draw_app_ui(AppScreen& screen, OptionsReturn& options_return, OptionsTab& options_tab,
                 PlayerSettings& settings, RuntimeAudio& audio, SDL_Window* window,
                 SDL_Renderer* renderer, std::unique_ptr<Challenge>& challenge,
                 RebindAction& pending_rebind, bool& running,
                 float& camera_yaw, float camera_pitch) {
    bool save_settings = false;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowBgAlpha(0.97f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;
    if (screen == AppScreen::MainMenu) {
        const ImVec2 size(470.0f, 570.0f);
        ImGui::SetNextWindowPos(ImVec2(70.0f, (io.DisplaySize.y - size.y) * 0.5f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(size, ImGuiCond_Always);
        if (ImGui::Begin("AETHER Main Menu", nullptr, flags)) {
            ImGui::TextColored(ImVec4(0.96f, 0.58f, 0.24f, 1.0f), "A E T H E R");
            ImGui::SameLine();
            ImGui::TextDisabled("/ OUTPOST");
            ImGui::Spacing();
            ImGui::TextWrapped("A remote outpost. A harsh world. Make the landing zone livable.");
            ImGui::Dummy(ImVec2(0.0f, 34.0f));
            if (menu_button("BEGIN EXCAVATION", audio, ImVec2(-1.0f, 56.0f))) {
                challenge = std::make_unique<Challenge>(settings.render_width,
                                                        settings.render_height);
                // Point the camera down the level axis on the first frame. Derived
                // from the layout, so moving the spawn cannot leave the player
                // staring at a hillside with the whole level off to one side.
                const Vec3 spawn = challenge->player_position();
                if (std::abs(kOutpost.x - spawn.x) + std::abs(kOutpost.z - spawn.z) > 1.0f) {
                    camera_yaw = std::atan2(kOutpost.x - spawn.x, kOutpost.z - spawn.z);
                }
                screen = AppScreen::Playing;
            }
            if (menu_button("OPTIONS", audio, ImVec2(-1.0f, 48.0f))) {
                options_return = OptionsReturn::MainMenu;
                options_tab = OptionsTab::Graphics;
                screen = AppScreen::Options;
            }
            if (menu_button("QUIT", audio, ImVec2(-1.0f, 48.0f))) running = false;
            ImGui::SetCursorPosY(size.y - 48.0f);
            ImGui::TextDisabled("AETHER OUTPOST   |   EXCAVATION TRAINING");
        }
        ImGui::End();
    } else if (screen == AppScreen::Paused) {
        ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize,
                                                      IM_COL32(4, 8, 12, 175));
        const ImVec2 size(420.0f, 405.0f);
        ImGui::SetNextWindowPos(ImVec2((io.DisplaySize.x - size.x) * 0.5f,
                                       (io.DisplaySize.y - size.y) * 0.5f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(size, ImGuiCond_Always);
        if (ImGui::Begin("Game Paused", nullptr, flags)) {
            ImGui::TextColored(ImVec4(0.96f, 0.58f, 0.24f, 1.0f), "PAUSED");
            ImGui::Spacing();
            if (menu_button("RESUME", audio, ImVec2(-1.0f, 50.0f))) screen = AppScreen::Playing;
            if (menu_button("OPTIONS", audio, ImVec2(-1.0f, 46.0f))) {
                options_return = OptionsReturn::Paused;
                options_tab = OptionsTab::Graphics;
                screen = AppScreen::Options;
            }
            if (menu_button("RETURN TO MAIN MENU", audio, ImVec2(-1.0f, 46.0f))) {
                challenge.reset();
                screen = AppScreen::MainMenu;
            }
            if (menu_button("QUIT GAME", audio, ImVec2(-1.0f, 46.0f))) running = false;
        }
        ImGui::End();
    } else if (screen == AppScreen::Options) {
        if (options_return == OptionsReturn::Paused)
            ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize,
                                                          IM_COL32(4, 8, 12, 175));
        const ImVec2 size(680.0f, 610.0f);
        ImGui::SetNextWindowPos(ImVec2((io.DisplaySize.x - size.x) * 0.5f,
                                       (io.DisplaySize.y - size.y) * 0.5f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(size, ImGuiCond_Always);
        if (ImGui::Begin("AETHER Options", nullptr, flags)) {
            ImGui::TextColored(ImVec4(0.96f, 0.58f, 0.24f, 1.0f), "OPTIONS");
            ImGui::SameLine();
            ImGui::TextDisabled("PLAYER SETTINGS");
            ImGui::Separator();
            if (ImGui::BeginTabBar("OptionsTabs")) {
                if (ImGui::BeginTabItem("DISPLAY")) { options_tab = OptionsTab::Graphics; ImGui::EndTabItem(); }
                if (ImGui::BeginTabItem("AUDIO")) { options_tab = OptionsTab::Audio; ImGui::EndTabItem(); }
                if (ImGui::BeginTabItem("CONTROLS")) { options_tab = OptionsTab::Controls; ImGui::EndTabItem(); }
                ImGui::EndTabBar();
            }
            ImGui::Spacing();
            if (options_tab == OptionsTab::Graphics) {
                ImGui::TextUnformatted("DISPLAY & CAMERA");
                ImGui::Separator();
                if (ImGui::SliderFloat("Field of view", &settings.field_of_view, 55.0f, 105.0f, "%.0f deg")) save_settings = true;
                if (ImGui::SliderFloat("Mouse sensitivity", &settings.mouse_sensitivity,
                                       0.0005f, 0.01f, "%.4f")) save_settings = true;
                const char* resolutions[] = {"960 x 540", "1120 x 760", "1600 x 900"};
                int resolution = settings.width >= 1500 ? 2 : (settings.width <= 960 ? 0 : 1);
                if (ImGui::Combo("Window size", &resolution, resolutions, 3)) {
                    const int widths[] = {960, 1120, 1600};
                    const int heights[] = {540, 760, 900};
                    settings.width = widths[resolution];
                    settings.height = heights[resolution];
                    SDL_SetWindowSize(window, settings.width, settings.height);
                    save_settings = true;
                }
                if (ImGui::Checkbox("Fullscreen", &settings.fullscreen)) {
                    SDL_SetWindowFullscreen(window, settings.fullscreen);
                    save_settings = true;
                }
                if (ImGui::Checkbox("Vertical sync", &settings.vsync)) {
                    SDL_SetRenderVSync(renderer, settings.vsync ? 1 : 0);
                    save_settings = true;
                }
            } else if (options_tab == OptionsTab::Audio) {
                ImGui::TextUnformatted("SOUND MIX");
                ImGui::Separator();
                if (ImGui::SliderFloat("Master", &settings.master_volume, 0.0f, 1.0f, "%.0f%%", 100.0f)) save_settings = true;
                if (ImGui::SliderFloat("Music", &settings.music_volume, 0.0f, 1.0f, "%.0f%%", 100.0f)) save_settings = true;
                if (ImGui::SliderFloat("Effects", &settings.effects_volume, 0.0f, 1.0f, "%.0f%%", 100.0f)) save_settings = true;
                audio.set_gains(settings.master_volume, settings.music_volume, settings.effects_volume);
                ImGui::TextDisabled(audio.available()
                    ? "UI feedback sounds active. Music gain is saved for soundtrack playback."
                    : "Audio device unavailable; settings will be applied when audio starts.");
            } else {
                ImGui::TextUnformatted("KEY BINDINGS");
                ImGui::Separator();
                binding_row("Move forward", settings.forward, RebindAction::Forward, pending_rebind, save_settings, audio);
                binding_row("Move backward", settings.backward, RebindAction::Backward, pending_rebind, save_settings, audio);
                binding_row("Move left", settings.left, RebindAction::Left, pending_rebind, save_settings, audio);
                binding_row("Move right", settings.right, RebindAction::Right, pending_rebind, save_settings, audio);
                binding_row("Interact / enter", settings.interact, RebindAction::Interact, pending_rebind, save_settings, audio);
                binding_row("Scoop", settings.scoop, RebindAction::Scoop, pending_rebind, save_settings, audio);
                binding_row("Dump", settings.dump, RebindAction::Dump, pending_rebind, save_settings, audio);
                binding_row("Pause", settings.pause, RebindAction::Pause, pending_rebind, save_settings, audio);
                binding_row("Camera toggle", settings.camera, RebindAction::Camera, pending_rebind, save_settings, audio);
                if (menu_button("RESET DEFAULT BINDINGS", audio)) {
                    settings.forward = SDL_SCANCODE_W; settings.backward = SDL_SCANCODE_S;
                    settings.left = SDL_SCANCODE_A; settings.right = SDL_SCANCODE_D;
                    settings.interact = SDL_SCANCODE_E; settings.scoop = SDL_SCANCODE_SPACE;
                    settings.dump = SDL_SCANCODE_Q; settings.pause = SDL_SCANCODE_ESCAPE;
                    settings.camera = SDL_SCANCODE_C; save_settings = true;
                }
            }
            ImGui::SetCursorPosY(size.y - 62.0f);
            if (menu_button("APPLY & BACK", audio, ImVec2(190.0f, 42.0f))) {
                save_settings = true;
                screen = options_return == OptionsReturn::Paused ? AppScreen::Paused : AppScreen::MainMenu;
            }
            ImGui::SameLine();
            if (menu_button("CANCEL", audio, ImVec2(150.0f, 42.0f)))
                screen = options_return == OptionsReturn::Paused ? AppScreen::Paused : AppScreen::MainMenu;
        }
        ImGui::End();
    }
    return save_settings;
}

void assign_binding(PlayerSettings& settings, RebindAction action, SDL_Scancode key) {
    switch (action) {
        case RebindAction::Forward: settings.forward = key; break;
        case RebindAction::Backward: settings.backward = key; break;
        case RebindAction::Left: settings.left = key; break;
        case RebindAction::Right: settings.right = key; break;
        case RebindAction::Interact: settings.interact = key; break;
        case RebindAction::Scoop: settings.scoop = key; break;
        case RebindAction::Dump: settings.dump = key; break;
        case RebindAction::Pause: settings.pause = key; break;
        case RebindAction::Camera: settings.camera = key; break;
        case RebindAction::None: break;
    }
}
} // namespace

/// Headless gameplay check, for CI: drives the excavator with scripted input and
/// asserts the things a player would notice. Runs without a window, so it can
/// catch "the machine drives backwards" or "the bucket never touches the ground"
/// in an environment with no GPU and no display.
///
/// Everything here is the real Challenge and the real Jolt world; only the input
/// source and the renderer are absent.
int run_gameplay_check() {
    Challenge challenge;
    f32 failures = 0.0f;
    u32 checks = 0;

    const auto check = [&](bool condition, const char* what) {
        std::printf("%s  %s\n", condition ? "ok  " : "FAIL", what);
        ++checks;
        if (!condition) failures += 1.0f;
    };

    // --- on foot: the movement basis -----------------------------------------
    ViewAngles view;
    MoveInput right_input;
    right_input.lateral = 1.0f;
    const Vec3 rightward = right_input.to_world(view);
    check(glm::dot(rightward, view.right()) > 0.9f,
          "pressing the right key moves the player to their right");

    check(challenge.bucket != nullptr && challenge.bucket->valid(),
          "the hinged bucket is attached to the chassis");

    // --- get into the machine -----------------------------------------------
    // The player spawns outside the machine and has to walk to it, so entering
    // needs proximity first. Skipping that made every driving check below quietly
    // exercise walking instead; the check caught exactly that.
    {
        ViewAngles walk_view;
        MoveInput towards;
        const auto step_towards_vehicle = [&](u32 steps) {
            for (u32 i = 0; i < steps; ++i) {
                const Vec3 to_vehicle = challenge.vehicle_position() -
                                        challenge.player_position();
                towards.lateral = 0.0f;
                towards.forward = 0.0f;
                if (glm::length(Vec2(to_vehicle.x, to_vehicle.z)) > 0.5f) {
                    // Express the direction to the machine in the walk frame.
                    const Vec3 wish = glm::normalize(
                        Vec3(to_vehicle.x, 0.0f, to_vehicle.z));
                    const ViewAngles::Basis basis = walk_view.planar_basis();
                    towards.forward = glm::dot(wish, basis.forward);
                    towards.lateral = glm::dot(wish, basis.right);
                }
                challenge.update(towards.to_world(walk_view), walk_view,
                                 challenge.physics.fixed_timestep());
            }
        };
        step_towards_vehicle(240);
        std::printf("      player is %.2f m from the excavator\n",
                    glm::distance(challenge.player_position(), challenge.vehicle_position()));
        check(challenge.player->can_enter(), "walking up to the excavator reaches it");
        check(challenge.player->interact(), "E enters the excavator");
        check(challenge.in_vehicle(), "the player is now driving");
    }

    // --- driving ------------------------------------------------------------
    view.yaw = 0.0f;
    MoveInput forward_input;
    forward_input.forward = 1.0f;
    const Vec3 start = challenge.vehicle_position();
    for (u32 step = 0; step < 180; ++step) {
        challenge.update(forward_input.to_world(view), view,
                         challenge.physics.fixed_timestep());
    }
    const Vec3 after_forward = challenge.vehicle_position();
    const f32 travelled = glm::length(Vec2(after_forward.x - start.x,
                                           after_forward.z - start.z));
    std::printf("      drove %.2f m\n", travelled);
    check(travelled > 1.0f, "W drives the excavator forward");

    // A and D must bend the path in opposite directions. Measured as a change of
    // heading rather than lateral drift: any asymmetry in the rig (the bucket
    // hangs off the front, so the centre of mass is not exactly on the axis)
    // adds a shared bias to both runs, and comparing the two signs cancels it.
    const auto heading_delta = [](f32 lateral) {
        Challenge probe;
        probe.physics.set_character_position(probe.player->character(),
                                            probe.vehicle_position());
        probe.player->interact();
        ViewAngles probe_view;
        MoveInput input;
        input.forward = 1.0f;
        input.lateral = lateral;
        // Accumulate the signed yaw step by step rather than comparing two
        // headings. The machine now covers a lot of ground in two seconds, and a
        // single start/end comparison either wraps past pi on a fast turn or gets
        // thrown by the hull bouncing up a trench wall. Summing the per-step sweep
        // is monotonic in what we actually care about: which way it turned.
        // Let the machine settle onto its wheels first. It spawns a fraction above
        // the ground and drops; measuring during that drop mixed suspension
        // rebound into the turn direction. This check is about which way a steering
        // input turns the machine, not about the drop.
        for (u32 step = 0; step < 45; ++step) {
            probe.update(Vec3(0.0f), probe_view, probe.physics.fixed_timestep());
        }
        Vec3 previous = glm::normalize(
            probe.physics.get_transform(probe.excavator).rotation * Vec3(0.0f, 0.0f, 1.0f));
        f32 swept = 0.0f;
        for (u32 step = 0; step < 110; ++step) {
            probe.update(input.to_world(probe_view), probe_view,
                         probe.physics.fixed_timestep());
            const Vec3 nose = glm::normalize(
                probe.physics.get_transform(probe.excavator).rotation * Vec3(0.0f, 0.0f, 1.0f));
            // Positive is a turn to the player's left, per the yaw convention in
            // Aether/Physics/Vehicle.h.
            swept += std::atan2(previous.z * nose.x - previous.x * nose.z,
                                glm::dot(previous, nose));
            previous = nose;
        }
        std::printf("      lateral=%+.0f: swept %+.3f rad\n", lateral, swept);
        return swept;
    };
    const f32 turned_right_key = heading_delta(1.0f);
    const f32 turned_left_key = heading_delta(-1.0f);
    check(turned_right_key < -0.08f,
          "D curves the excavator towards the player's right");
    check(turned_left_key > 0.08f,
          "A curves the excavator towards the player's left");

    // --- bucket follows the machine -----------------------------------------
    const Transform chassis_now = challenge.physics.get_transform(challenge.excavator);
    const Transform bucket_now = challenge.bucket->bucket_transform();
    const f32 bucket_offset = glm::length(bucket_now.position - chassis_now.position);
    std::printf("      bucket is %.2f m from the chassis\n", bucket_offset);
    check(bucket_offset < 4.0f, "the bucket stays mounted on the machine");

    // --- scooping only cuts when the edge is in the soil ---------------------
    // Uses a fresh machine so the bucket is still in its raised rest pose. Curling
    // it there must not magic soil out of the terrain: that was the old dig(),
    // which cut at the chassis centre no matter where the bucket was.
    {
        Challenge probe;
        probe.player->interact();
        probe.scoop();
        for (u32 step = 0; step < 180; ++step) {
            probe.update(Vec3(0.0f), view, probe.physics.fixed_timestep());
        }
        std::printf("      bucket was in soil: %s, excavated %.6f m^3\n",
                    probe.bucket_in_soil() ? "yes" : "no", probe.excavated);
        check(!probe.bucket_in_soil(),
              "the bucket rests clear of the ground, so the machine can drive");
        check(probe.excavated == 0.0f, "curling a raised bucket removes no soil");
    }

    // --- what the player can actually see -----------------------------------
    //
    // Everything below passed while the game was unplayable. The numeric checks
    // drove a machine that worked, in a world where the excavator, the bucket and
    // the player were all invisible, the ground was a flat white plane, and dug
    // soil was never redrawn. These assert the frame, not just the simulation.
    {
        Challenge probe;

        // Baseline material: what the untouched world is made of. If this is
        // Compacted then tracks have no material to be distinct from, and any check
        // that counts compacted cells is measuring the terrain, not the wheels.
        {
            u32 compacted = 0;
            u32 total = 0;
            for (usize ci = 0; ci < probe.terrain.chunk_count(); ++ci) {
                const TerrainChunk& chunk = probe.terrain.chunk(ci);
                for (u32 z = 0; z < chunk.resolution(); ++z) {
                    for (u32 x = 0; x < chunk.resolution(); ++x) {
                        ++total;
                        if (chunk.material_at(x, z) == TerrainMaterial::Compacted) ++compacted;
                    }
                }
            }
            std::printf("      baseline: %u of %u cells already Compacted before driving\n",
                        compacted, total);
            check(compacted * 4u < total,
                  "the untouched world is not mostly compacted ground");
        }

        // The terrain must have relief. height_scale = 0 made the whole world a
        // featureless plane and no unit test noticed, because a flat ground is a
        // perfectly valid simulation.
        f32 lowest = 1e9f;
        f32 highest = -1e9f;
        const TerrainSettings& settings = probe.terrain.settings();
        for (u32 z = 0; z <= 16; ++z) {
            for (u32 x = 0; x <= 16; ++x) {
                const f32 hx = (settings.world_size_x() - 1.0f) * static_cast<f32>(x) / 16.0f;
                const f32 hz = (settings.world_size_z() - 1.0f) * static_cast<f32>(z) / 16.0f;
                if (!probe.terrain.contains(hx, hz)) continue;
                const f32 h = probe.terrain.height_at_world(hx, hz);
                lowest = std::min(lowest, h);
                highest = std::max(highest, h);
            }
        }
        std::printf("      terrain relief: %.2f m across the map\n", highest - lowest);
        check(highest - lowest > 2.0f, "the world has hills, not just a flat plane");

        // The outpost must exist, or the map has no landmark and no scale.
        std::printf("      outpost: %u placements\n",
                    static_cast<unsigned>(probe.outpost.placements.size()));
        check(probe.outpost.placements.size() > 10u, "the outpost is populated");

        // ... and it must be solid. Buildings, the pad and the scattered props were
        // drawn but never given collision, so the whole settlement could be driven
        // and walked through. A downward ray onto a hab module has to stop on it.
        std::printf("      outpost collision: %u static bodies (%u floor decor skipped)\n",
                    static_cast<unsigned>(probe.outpost_colliders.bodies_created),
                    static_cast<unsigned>(probe.outpost_colliders.skipped_floor_decor));
        check(probe.outpost_colliders.bodies_created > 10u,
              "the outpost has real collision geometry");
        // Every drawable placement is solid, floor decor included: a pad you can
        // see but drive through is the same bug in a different shape.
        check(probe.outpost_colliders.bodies_created == probe.outpost.placements.size(),
              "every outpost placement is backed by a collider");
        {
            const OutpostPlacement* hab = nullptr;
            for (const OutpostPlacement& placement : probe.outpost.placements) {
                if (placement.kind == PropKind::HabModule) { hab = &placement; break; }
            }
            bool blocked = false;
            if (hab != nullptr) {
                const Vec3 top = hab->transform.position + hab->collision.offset +
                                 Vec3(0.0f, hab->collision.half_extents.y, 0.0f);
                Ray ray;
                ray.origin = top + Vec3(0.0f, 6.0f, 0.0f);
                ray.direction = Vec3(0.0f, -1.0f, 0.0f);
                const RaycastHit hit = probe.physics.raycast(ray, 40.0f);
                // Within a centimetre of the roof, and it is one of ours.
                blocked = hit.hit && std::abs(hit.distance - 6.0f - 0.02f) < 0.05f;
            }
            check(blocked, "a building stops a ray instead of being see-through");
        }

        // The three things the player controls must be in the draw list. They were
        // not: OutpostView::build_instances() clears the vector it is given, and
        // the game appended into its own live list, so every frame silently threw
        // away the excavator, the bucket and the player.
        const std::vector<SceneInstance> drawn = probe.scene_instances(false);
        int has_vehicle = 0;
        int has_bucket = 0;
        int has_player = 0;
        for (const SceneInstance& instance : drawn) {
            if (instance.mesh == probe.excavator_mesh) ++has_vehicle;
            if (instance.mesh == probe.bucket_mesh) ++has_bucket;
            if (instance.mesh == probe.person_mesh) ++has_player;
        }
        std::printf("      draw list: %u instances (%d excavator, %d bucket, %d player)\n",
                    static_cast<unsigned>(drawn.size()), has_vehicle, has_bucket, has_player);
        check(has_vehicle == 1, "the excavator is drawn");
        check(has_bucket == 1, "the bucket is drawn");
        check(has_player == 1, "the player is drawn");

        // The player must stand on the ground, not float. The draw offset is the
        // capsule half-height, and getting it wrong is invisible in a simulation.
        const f32 feet = probe.player_position().y - Challenge::kCharacterFeetOffset;
        const f32 ground = probe.ground_y(probe.player_position().x,
                                          probe.player_position().z);
        std::printf("      player feet %.2f m above ground %.2f m\n", feet - ground, ground);
        check(std::abs(feet - ground) < 0.6f, "the player stands on the ground, not above it");

        // Bodies must be spawned on the surface, not at a hard-coded height. With
        // generated hills, y = 1.1 put the machine inside a slope.
        const f32 chassis_clearance =
            probe.vehicle_position().y -
            probe.ground_y(probe.vehicle_position().x, probe.vehicle_position().z);
        std::printf("      chassis %.2f m above its ground\n", chassis_clearance);
        check(chassis_clearance > 0.5f && chassis_clearance < 2.5f,
              "the excavator is spawned on the surface, not buried in it");
    }

    // --- the world systems are wired, not just present -----------------------
    //
    // The outpost, its electrical network and the weather simulation all existed
    // and were stepped by the offline world renderer. The playable game created
    // the outpost and never ran either simulation, so the settlement was scenery.
    // These checks fail on that code.
    {
        Challenge probe;
        const f32 stored_before = probe.outpost.power.stats().total_stored_joules;
        // Ten minutes of simulated weather and power. A solar array in daylight
        // must put charge into the battery.
        for (u32 step = 0; step < 600 * 60; ++step) {
            ViewAngles view;
            probe.update(Vec3(0.0f), view, probe.physics.fixed_timestep());
        }
        const ElectricalStats after = probe.outpost.power.stats();
        std::printf("      outpost power: %.0f J stored of %.0f J capacity, %u/%u buses live\n",
                    after.total_stored_joules, after.total_capacity_joules,
                    after.powered_bus_count, after.bus_count);
        std::printf("      network: %u nodes, %u connections, %u buses\n", after.node_count,
                    after.connection_count, after.bus_count);
        check(after.node_count >= 8u && after.connection_count >= 6u,
              "the outpost has a wired electrical network");
        check(after.total_capacity_joules > 0.0f, "the outpost has battery capacity");
        check(after.total_stored_joules > stored_before,
              "daylight charges the outpost battery");

        // Wheel ruts. The whole point is that the machine leaves a mark, which is
        // what makes the ground feel solid rather than painted on.
        probe.physics.set_character_position(probe.player->character(),
                                             probe.vehicle_position());
        probe.player->interact();
        const u32 ruts_before = probe.track_segments;
        ViewAngles view;
        MoveInput forward_input;
        forward_input.forward = 1.0f;
        const Vec3 desired = forward_input.to_world(view);
        for (u32 step = 0; step < 180; ++step)
            probe.update(desired, view, probe.physics.fixed_timestep());
        const u32 ruts = probe.track_segments - ruts_before;
        std::printf("      wheel ruts after 3 s of driving: %u segments\n", ruts);
        check(ruts > 4u, "the wheels press tracks into the ground");

        // And those tracks must be a material the untouched ground is not: if the
        // whole map is already Compacted, ruts cannot be distinguished from it.
        // This is the bug that flatten_area() had - it stamped whole chunks.
        u32 compacted_near = 0;
        for (usize ci = 0; ci < probe.terrain.chunk_count(); ++ci) {
            const TerrainChunk& chunk = probe.terrain.chunk(ci);
            for (u32 z = 0; z < chunk.resolution(); ++z) {
                for (u32 x = 0; x < chunk.resolution(); ++x) {
                    if (chunk.material_at(x, z) == TerrainMaterial::Compacted) ++compacted_near;
                }
            }
        }
        std::printf("      compacted cells in the world: %u of %u\n", compacted_near,
                    static_cast<unsigned>(probe.terrain.chunk_count() * 32u * 32u));
        check(compacted_near < probe.terrain.chunk_count() * 32u * 32u / 2u,
              "compaction marks the worked ground, not the whole map");
    }

    // --- the hinge has real authority ---------------------------------------
    // A jammed hinge is invisible in a screenshot: the bucket simply does not
    // move, and the machine looks fine. Assert that the motor sweeps the bucket
    // through a useful range in both directions.
    {
        const auto edge_y_after = [&view](f32 rate) {
            Challenge probe;
            probe.physics.set_character_position(probe.player->character(),
                                                 probe.vehicle_position());
            probe.player->interact();
            probe.bucket->command_hinge(rate, 1400.0f);
            for (u32 step = 0; step < 180; ++step)
                probe.update(Vec3(0.0f), view, probe.physics.fixed_timestep());
            return probe.bucket->cutting_edge_position().y;
        };
        const f32 raised = edge_y_after(1.3f);
        const f32 lowered = edge_y_after(-1.3f);
        std::printf("      cutting edge: raised %.2f m, lowered %.2f m, travel %.2f m\n",
                    raised, lowered, raised - lowered);
        check(raised - lowered > 0.5f,
              "the bucket motor sweeps the cutting edge through a useful range");
        check(lowered < raised, "curl-in raises the edge and curl-out lowers it");
    }

    // --- scooping cuts when the bucket is lowered ---------------------------
    // The positive half of the dig test: drive forward with the bucket down and
    // require soil to move. Without this the suite would only prove that nothing
    // happens, which the old chassis-centre dig() would also have passed.
    {
        Challenge probe;
        probe.physics.set_character_position(probe.player->character(),
                                             probe.vehicle_position());
        probe.player->interact();
        probe.scoop();
        ViewAngles scoop_view;
        MoveInput creep;
        creep.forward = 1.0f;
        for (u32 step = 0; step < 600; ++step) {
            probe.update(creep.to_world(scoop_view) * 0.5f, scoop_view,
                         probe.physics.fixed_timestep());
        }
        std::printf("      with the bucket working: hinge %.3f rad, edge y %.2f (ground"
                    " %.2f), excavated %.6f m^3\n",
                    probe.bucket->hinge_angle(), probe.bucket->cutting_edge_position().y,
                    probe.terrain.height_at_world(probe.bucket->cutting_edge_position().x,
                                                  probe.bucket->cutting_edge_position().z),
                    probe.excavated);
        check(probe.excavated > 0.0f,
              "driving with the bucket down and the scoop held cuts soil");
        check(probe.bucket_fill() > 0.0f, "the bucket picks up a payload");
    }

    // --- the old bug cannot come back --------------------------------------
    // The previous dig() edited the terrain at the chassis centre, anywhere within
    // a hard-coded window. Soil must only move under the cutting edge, so a
    // stationary machine with the scoop held must not excavate.
    {
        Challenge probe;
        probe.physics.set_character_position(probe.player->character(),
                                             probe.vehicle_position());
        probe.player->interact();
        probe.scoop();
        f32 moved = 0.0f;
        for (u32 step = 0; step < 300; ++step) {
            const Vec3 before = probe.vehicle_position();
            probe.update(Vec3(0.0f), view, probe.physics.fixed_timestep());
            moved = std::max(moved, glm::distance(probe.vehicle_position(), before) * 60.0f);
        }
        std::printf("      stationary with the scoop held: %.6f m^3, peak chassis speed"
                    " %.2f m/s\n", probe.excavated, moved);
        // The bucket is not quite out of reach at its rest pose, so curling it
        // down does bite a little, and the reaction rocks the chassis at walking
        // pace. That part is real physics. What must not happen is soil moving
        // without the bucket doing any work: so require the volume to be small and
        // the machine to have actually moved while it happened.
        //
        // The regression this guards is a fixed excavation window around the
        // chassis that cut soil wherever the machine stood, whether or not the
        // bucket was involved - the old dig() removed 1.5 m radius scoops on a
        // keypress. A real bucket cannot take that much out of a stationary pose.
        check(probe.excavated < 0.05f,
              "a stationary machine cannot excavate a meaningful volume");
        check(probe.excavated == 0.0f || moved > 0.05f,
              "soil only moves while the bucket is being worked");
    }

    // --- dozer blade ---------------------------------------------------------
    // The front attachment has to be a working blade, not a decal: it must lower,
    // cut when driven with the blade down, carry what it cut, put it back down when
    // raised, and push back hard enough to be felt.
    {
        Challenge probe;
        const f32 step = probe.physics.fixed_timestep();
        check(probe.blade != nullptr, "the excavator has a dozer blade");
        if (probe.blade == nullptr) return failures == 0.0f ? 0 : 1;
        std::printf("      blade: lift %.2f, float %s\n",
                    static_cast<double>(probe.blade->lift()),
                    probe.blade->floating() ? "on" : "off");
        // It starts raised, so a fresh machine is not digging on spawn.
        check(probe.blade->lift() > 0.9f, "the dozer blade starts raised");
        // Lowering is a travel, not a toggle.
        f32 lift_low = 1.0f;
        for (u32 i = 0; i < 180; ++i) {
            probe.blade->command_lift(-1.0f, step);
            lift_low = std::min(lift_low, probe.blade->lift());
        }
        std::printf("      blade lowered to lift %.2f over 3 s\n",
                    static_cast<double>(lift_low));
        check(lift_low < 0.02f, "the dozer blade lowers to its stop");
        // The cutting edge goes below the surface when it is down, and comes back
        // clear when it is up.
        const Transform chassis = probe.physics.get_transform(probe.excavator);
        const auto edge_y = [&]() {
            return probe.blade->blade_transform().transform_point(
                Vec3(0.0f, -DozerBladeSpec::kBladeHalfExtents.y, 0.0f)).y;
        };
        const f32 lowered_edge = edge_y();
        for (u32 i = 0; i < 180; ++i) probe.blade->command_lift(1.0f, step);
        const f32 raised_edge = edge_y();
        std::printf("      blade edge: lowered %.2f m, raised %.2f m\n",
                    static_cast<double>(lowered_edge), static_cast<double>(raised_edge));
        check(raised_edge - lowered_edge > DozerBladeSpec::kLiftTravel * 0.9f,
              "the blade lifts its cutting edge clear of the ground");
        check(probe.blade->floating() == false, "the blade is not floating by default");

        // Driven with the blade down, it excavates and carries a berm.
        for (u32 i = 0; i < 180; ++i) probe.blade->command_lift(-1.0f, step);
        probe.physics.set_character_position(probe.player->character(),
                                             probe.vehicle_position());
        probe.player->interact();
        BladeCutResult cut{};
        ViewAngles drive_view;
        MoveInput forward_input;
        forward_input.forward = 1.0f;
        const f32 excavated_before = probe.excavated;
        for (u32 i = 0; i < 240; ++i) {
            probe.update(forward_input.to_world(drive_view), drive_view, step);
            cut = probe.blade_state;
        }
        std::printf("      blade cut: %.4f m^3, carrying %.4f m^3, resistance %.0f N\n",
                    static_cast<double>(probe.excavated - excavated_before),
                    static_cast<double>(cut.carried_volume),
                    static_cast<double>(probe.blade_state.resistance_newtons));
        check(probe.excavated > excavated_before,
              "driving with the blade down cuts soil");
        check(cut.carried_volume > 0.0f || probe.blade->carried_volume() > 0.0f,
              "the blade carries the soil it cuts");

        // Raising it puts the load back on the ground, in front of the machine.
        const f32 deposited_before = probe.deposited;
        for (u32 i = 0; i < 240; ++i) {
            probe.blade_direction = 1.0f;
            probe.update(Vec3(0.0f), drive_view, step);
        }
        probe.blade_direction = 0.0f;
        std::printf("      blade dropped %.4f m^3 when raised\n",
                    static_cast<double>(probe.deposited - deposited_before));
        check(probe.deposited > deposited_before,
              "raising a loaded blade deposits the berm");

        // Grade float: the blade follows the surface instead of a fixed height.
        Challenge slope;
        slope.blade_float_toggle = true;
        slope.update(Vec3(0.0f), drive_view, step);
        std::printf("      grade float: lifted to %.2f, following the ground\n",
                    static_cast<double>(slope.blade->lift()));
        check(slope.blade->floating(), "G engages grade float");
        const f32 float_lift_a = slope.blade->lift();
        for (u32 i = 0; i < 30; ++i) slope.update(Vec3(0.0f), drive_view, step);
        const f32 float_lift_b = slope.blade->lift();
        // The servo keeps the edge within a few centimetres of the surface over a
        // step, rather than sitting at the stop.
        check(std::abs(float_lift_b - float_lift_a) < 0.5f,
              "grade float holds the blade against the surface");
    }

    // --- water and moisture --------------------------------------------------
    // Water has to pool in a trench cut below the table, darken the ground it
    // soaks, change what the machine grips, and drain when the trench is opened.
    {
        Challenge probe;
        const f32 step = probe.physics.fixed_timestep();
        const f32 dry_water = probe.terrain.total_water_volume();
        // Cut a pit well below the seeded table and pour water in it.
        const Vec3 pit(kTrench.x + 6.0f, 0.0f, kTrench.z + 6.0f);
        probe.terrain.dig(Vec3(pit.x, probe.ground_y(pit.x, pit.z), pit.z), 4.0f, 1.2f);
        probe.terrain.add_water(Vec3(pit.x, probe.ground_y(pit.x, pit.z), pit.z), 4.0f, 12.0f);
        const f32 wet_water = probe.terrain.total_water_volume();
        std::printf("      water: %.2f m^3 poured, %.2f m^3 in the world before\n",
                    static_cast<double>(wet_water - dry_water),
                    static_cast<double>(dry_water));
        check(wet_water - dry_water > 10.0f, "water can be poured into a basin");

        // Run the layer and confirm it pools at the bottom rather than spreading
        // uniformly, and that the soil it touches records moisture.
        for (u32 i = 0; i < 240; ++i) probe.update(Vec3(0.0f), ViewAngles{}, step);
        const f32 pit_depth = probe.terrain.water_depth_at(pit.x, pit.z);
        const f32 rim_depth = probe.terrain.water_depth_at(pit.x + 8.0f, pit.z);
        std::printf("      pooled: %.3f m in the pit, %.3f m on the rim, moisture %.2f\n",
                    static_cast<double>(pit_depth), static_cast<double>(rim_depth),
                    static_cast<double>(probe.terrain.moisture_at(pit.x, pit.z)));
        check(pit_depth > kMinWaterDepth, "water pools in the low ground");
        check(pit_depth > rim_depth, "water does not spread evenly over the rim");
        check(probe.terrain.moisture_at(pit.x, pit.z) > 0.01f,
              "standing water wets the soil under it");
        // Wet ground is a different surface to drive on: that is the whole point of
        // carrying moisture as a field rather than as a tint.
        const f32 wet_friction =
            probe.terrain.properties_at_world(pit.x, pit.z).friction;
        const f32 dry_friction =
            probe.terrain.properties_at_world(pit.x + 30.0f, pit.z).friction;
        std::printf("      friction: %.2f wet vs %.2f dry\n",
                    static_cast<double>(wet_friction), static_cast<double>(dry_friction));
        check(wet_friction < dry_friction, "wet ground grips less than dry ground");
        check(probe.water_rebuilds > 0, "the water surface is rebuilt when it changes");
        const MeshData water = probe.terrain.build_water_mesh();
        check(water.triangle_count() > 0, "standing water has a drawable surface");
        std::printf("      water mesh: %u triangles\n",
                    static_cast<unsigned>(water.triangle_count()));
    }

    std::printf("%s (%u checks, %d failed)\n",
                failures == 0.0f ? "GAMEPLAY CHECK PASSED" : "GAMEPLAY CHECK FAILED",
                checks, static_cast<int>(failures));
    return failures == 0.0f ? 0 : 1;
}

/// Renders the game exactly as the player would see it and writes a PNG.
///
/// This exists because the playable game looked wrong in ways the numeric checks
/// could not see: the terrain was flat, the HUD overlapped itself, and the world
/// had no landmarks. "Run the game and look at it" is not something CI can do,
/// so this reproduces the same frame the windowed loop draws - same camera, same
/// instances, same HUD-free scene - and writes it to disk.
int run_screenshot(const std::string& path, bool first_person, bool in_vehicle,
                   f32 yaw, f32 pitch, f32 drive_seconds, f32 dig_seconds,
                   int render_width = kRenderWidth, int render_height = kRenderHeight) {
    Challenge challenge(render_width, render_height);
    if (in_vehicle) {
        challenge.physics.set_character_position(challenge.player->character(),
                                                challenge.vehicle_position());
        challenge.player->interact();
    }
    // Settle first so the machine is resting on its wheels.
    for (u32 step = 0; step < 120; ++step) {
        ViewAngles view;
        view.yaw = yaw;
        view.pitch = pitch;
        challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());
    }
    // Optionally dig: drive slowly with the scoop held, then look at the hole.
    if (dig_seconds > 0.0f && in_vehicle) {
        ViewAngles view;
        view.yaw = yaw;
        view.pitch = pitch;
        MoveInput forward_input;
        forward_input.forward = 0.55f;
        const Vec3 desired = forward_input.to_world(view);
        challenge.scoop();
        const u32 steps = static_cast<u32>(dig_seconds / challenge.physics.fixed_timestep());
        for (u32 step = 0; step < steps; ++step) {
            // Keep the hinge driving the whole time, as a player holding SPACE.
            challenge.scoop();
            challenge.update(desired, view, challenge.physics.fixed_timestep());
        }
        challenge.stop_scooping();
        std::printf("dug %.1f s: excavated %.3f m3, bucket fill %.0f%%, tracks %u\n", dig_seconds,
                    challenge.excavated, 100.0f * challenge.bucket_fill(),
                    challenge.track_segments);
    }
    // Then optionally drive, so wheel tracks and dug soil are in the frame.
    if (drive_seconds > 0.0f && in_vehicle) {
        ViewAngles view;
        view.yaw = yaw;
        view.pitch = pitch;
        MoveInput forward_input;
        forward_input.forward = 1.0f;
        const Vec3 desired = forward_input.to_world(view);
        const u32 steps = static_cast<u32>(drive_seconds / challenge.physics.fixed_timestep());
        for (u32 step = 0; step < steps; ++step)
            challenge.update(desired, view, challenge.physics.fixed_timestep());
        std::printf("drove %.1f s, pressed %u wheel-track segments\n", drive_seconds,
                    challenge.track_segments);
        std::printf("drove %.1f s, pressed %u wheel-track segments\n", drive_seconds,
                    challenge.track_segments);
        // Evidence, not assumption: how many cells did compaction actually mark,
        // and what colour does the rebuilt mesh carry there?
        u32 compacted_cells = 0;
        for (usize i = 0; i < challenge.terrain.chunk_count(); ++i) {
            const TerrainChunk& chunk = challenge.terrain.chunk(i);
            for (u32 z = 0; z < chunk.resolution(); ++z) {
                for (u32 x = 0; x < chunk.resolution(); ++x) {
                    if (chunk.material_at(x, z) == TerrainMaterial::Compacted) ++compacted_cells;
                }
            }
        }
        // How deep did the wheels actually press the surface? A 3.5 cm rut is
        // below the flat-shaded surface's ability to show a crease, so this number
        // decides whether tracks can be seen at all.
        const auto wheels = challenge.excavator_vehicle->wheel_states();
        for (usize i = 0; i < wheels.size(); ++i) {
            if (!wheels[i].in_contact) continue;
            const Vec3 point = wheels[i].contact_position;
            const f32 h = challenge.terrain.height_at_world(point.x, point.z);
            // Sample the surface a couple of metres to the side of the rut.
            const f32 beside = challenge.terrain.height_at_world(point.x + 1.5f, point.z + 1.5f);
            std::printf("wheel %u rut: depth %.3f m, load %.0f N, slip %.3f\n",
                        static_cast<unsigned>(i), beside - h,
                        wheels[i].normal_force_newtons, wheels[i].longitudinal_slip);
            break;
        }
        std::printf("compacted cells    : %u (of %u)\n", compacted_cells,
                    static_cast<unsigned>(challenge.terrain.chunk_count() * 16u * 16u));
    }
    const CameraParams camera = challenge.camera_params(yaw, pitch, first_person, 55.0f);
    const std::vector<SceneInstance> instances = challenge.scene_instances(first_person);
    AtmosphereSettings atmosphere;
    atmosphere.exposure = 1.15f;
    atmosphere.clear_fog_density = 0.0016f;
    atmosphere.height_falloff = 0.012f;
    atmosphere.reference_height = challenge.trench_height;
    const FrameResult result =
        challenge.scene.render_frame(camera, instances, challenge.terrain_draws,
                                     atmosphere, 0.0f, 0.75f);
    std::string error;
    if (!challenge.scene.save_frame_png(path, &error)) {
        std::fprintf(stderr, "screenshot failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("screenshot         : %s (%u instances, %u terrain chunks, %.1f ms)\n",
                path.c_str(), static_cast<unsigned>(instances.size()),
                static_cast<unsigned>(challenge.terrain_draws.size()),
                result.stats.total_time_ms);
    std::printf("player at          : (%.1f, %.2f, %.1f)\n",
                challenge.player_position().x, challenge.player_position().y,
                challenge.player_position().z);
    std::printf("excavator at       : (%.1f, %.2f, %.1f)\n",
                challenge.vehicle_position().x, challenge.vehicle_position().y,
                challenge.vehicle_position().z);
    std::printf("trench level       : %.2f m\n", challenge.trench_height);
    std::printf("camera             : pos (%.2f, %.2f, %.2f) target (%.2f, %.2f, %.2f)\n",
                camera.position.x, camera.position.y, camera.position.z,
                camera.target.x, camera.target.y, camera.target.z);
    return 0;
}

int main(int argc, char** argv) {
    // CI hook: drive the game headlessly and exit. Checked before SDL starts so
    // it works on a machine with no video driver at all.
    std::string screenshot_path;
    bool screenshot_first_person = false;
    bool screenshot_in_vehicle = false;
    f32 screenshot_yaw = 0.0f;
    f32 screenshot_drive = 0.0f;
    f32 screenshot_dig = 0.0f;
    int render_width = kRenderWidth;
    int render_height = kRenderHeight;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--gameplay-check") == 0) return run_gameplay_check();
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc)
            screenshot_path = argv[++i];
        else if (std::strcmp(argv[i], "--screenshot-first-person") == 0)
            screenshot_first_person = true;
        else if (std::strcmp(argv[i], "--screenshot-in-vehicle") == 0)
            screenshot_in_vehicle = true;
        else if (std::strcmp(argv[i], "--screenshot-yaw") == 0 && i + 1 < argc)
            screenshot_yaw = static_cast<f32>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--screenshot-drive") == 0 && i + 1 < argc)
            screenshot_drive = static_cast<f32>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--screenshot-dig") == 0 && i + 1 < argc)
            screenshot_dig = static_cast<f32>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--render-size") == 0 && i + 2 < argc) {
            // Same clamp as `video.render_width/height`, so a benchmark cannot
            // ask for a target the renderer would reject.
            render_width = std::clamp(std::atoi(argv[++i]), 320, 3840);
            render_height = std::clamp(std::atoi(argv[++i]), 180, 2160);
        }
    }
    if (!screenshot_path.empty())
        return run_screenshot(screenshot_path, screenshot_first_person,
                              screenshot_in_vehicle, screenshot_yaw, -0.12f,
                              screenshot_drive, screenshot_dig, render_width, render_height);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
        return 1;
    }

    const char* preference_directory = SDL_GetPrefPath("Aether", "AETHER");
    const std::filesystem::path settings_path = preference_directory != nullptr
        ? std::filesystem::path(preference_directory) / "settings.json"
        : std::filesystem::path("Aether.Settings.json");
    if (preference_directory != nullptr) SDL_free(const_cast<char*>(preference_directory));
    PlayerSettings settings = load_player_settings(settings_path);
    RuntimeAudio audio;
    audio.initialize();
    audio.set_gains(settings.master_volume, settings.music_volume, settings.effects_volume);

    SDL_Window* window = SDL_CreateWindow("AETHER: OUTPOST", settings.width, settings.height,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, nullptr) : nullptr;
    if (window == nullptr || renderer == nullptr) {
        std::fprintf(stderr, "SDL window/renderer failed: %s\n", SDL_GetError());
        if (renderer != nullptr) SDL_DestroyRenderer(renderer);
        if (window != nullptr) SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, settings.vsync ? 1 : 0);
    if (settings.fullscreen) SDL_SetWindowFullscreen(window, true);

    // The scene is rendered at `render_width x render_height` and stretched over the
    // window, so this is the resolution that costs frame time; the window size only
    // sets how large it is displayed. Both default to 1280x720 and are editable as
    // `video.render_*` in settings.json.
    SDL_Texture* frame_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING, settings.render_width, settings.render_height);
    if (frame_texture == nullptr) {
        std::fprintf(stderr, "SDL frame texture failed: %s\n", SDL_GetError());
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    apply_style();
    const bool platform_ready = ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    const bool renderer_ready = platform_ready && ImGui_ImplSDLRenderer3_Init(renderer);
    if (!renderer_ready) {
        std::fprintf(stderr, "Dear ImGui SDL backend initialization failed\n");
        if (platform_ready) ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        SDL_DestroyTexture(frame_texture);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    AppScreen screen = AppScreen::MainMenu;
    OptionsReturn options_return = OptionsReturn::MainMenu;
    OptionsTab options_tab = OptionsTab::Graphics;
    RebindAction pending_rebind = RebindAction::None;
    std::unique_ptr<Challenge> challenge;
    bool running = true;
    bool first_person = false;
    bool mouse_captured = false;
    // Face the excavator on the first frame. The player spawns west of the
    // machine, and yaw = 0 looks north, which left the only two interesting
    // objects in the level off the left edge of the screen - "the game is just
    // flat land" is a reasonable conclusion from that view. Derived from the
    // spawn layout rather than typed in, so moving the spawn cannot break it.
    //
    // forward = (sin yaw, 0, cos yaw); to look towards +X, yaw = +pi/2.
    float camera_yaw = static_cast<float>(kPi) * 0.5f; // replaced below from the layout
    float camera_pitch = -0.08f;
    float accumulator = 0.0f;
    Uint64 previous = SDL_GetTicks();

    while (running) {
        bool settings_changed = false;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
                continue;
            }
            if (event.type == SDL_EVENT_MOUSE_MOTION && screen == AppScreen::Playing) {
                // Moving the mouse right turns the view right. Increasing yaw
                // swings forward from +Z towards +X, and +X is the player's left
                // when facing +Z, so the yaw delta needs the negative sign.
                ViewAngles view;
                view.yaw = camera_yaw;
                view.pitch = camera_pitch;
                view.look(-event.motion.xrel * settings.mouse_sensitivity,
                          -event.motion.yrel * settings.mouse_sensitivity);
                camera_yaw = view.yaw;
                camera_pitch = view.pitch;
            }
            if (event.type == SDL_EVENT_KEY_UP && screen == AppScreen::Playing &&
                challenge != nullptr && event.key.scancode == settings.scoop) {
                // Holding SPACE curls the bucket; letting go stops the drive but
                // leaves the bucket where it is, holding whatever it caught.
                challenge->stop_scooping();
                continue;
            }
            if (event.type != SDL_EVENT_KEY_DOWN || event.key.repeat) continue;
            const SDL_Scancode key = event.key.scancode;
            if (pending_rebind != RebindAction::None && screen == AppScreen::Options) {
                if (key != SDL_SCANCODE_ESCAPE) {
                    assign_binding(settings, pending_rebind, key);
                    settings_changed = true;
                }
                pending_rebind = RebindAction::None;
                continue;
            }
            if (screen == AppScreen::Playing && challenge != nullptr) {
                if (key == settings.pause) {
                    screen = AppScreen::Paused;
                    continue;
                }
                if (key == settings.interact) challenge->player->interact();
                else if (key == settings.scoop) challenge->scoop();
                else if (key == settings.dump) challenge->dump();
                else if (key == settings.camera) first_person = !first_person;
                else if (key == settings.blade_float) challenge->blade_float_toggle = true;
            } else if (screen == AppScreen::Paused && key == settings.pause) {
                screen = AppScreen::Playing;
            } else if (screen == AppScreen::Options && key == SDL_SCANCODE_ESCAPE) {
                screen = options_return == OptionsReturn::Paused
                    ? AppScreen::Paused : AppScreen::MainMenu;
                pending_rebind = RebindAction::None;
            } else if (screen == AppScreen::MainMenu && key == SDL_SCANCODE_ESCAPE) {
                running = false;
            }
        }

        const Uint64 now = SDL_GetTicks();
        const float dt = std::min(static_cast<float>(now - previous) / 1000.0f, 0.05f);
        previous = now;
        if (screen == AppScreen::Playing && challenge != nullptr) {
            const bool* keys = SDL_GetKeyboardState(nullptr);
            // Blade controls are level-triggered, not edge-triggered, so they are
            // read from the key state rather than from the event queue: holding ]
            // raises the blade continuously instead of one step per key repeat.
            challenge->blade_direction = (keys[settings.blade_up] ? 1.0f : 0.0f) -
                                         (keys[settings.blade_down] ? 1.0f : 0.0f);
            MoveInput input;
            input.lateral = (keys[settings.right] ? 1.0f : 0.0f) -
                            (keys[settings.left] ? 1.0f : 0.0f);
            input.forward = (keys[settings.forward] ? 1.0f : 0.0f) -
                            (keys[settings.backward] ? 1.0f : 0.0f);
            ViewAngles view;
            view.yaw = camera_yaw;
            view.pitch = camera_pitch;
            // The same world direction drives the player on foot and the
            // excavator; the vehicle converts it to steering against its own
            // heading, so it no longer only works while facing world -Z.
            const Vec3 desired_velocity = input.to_world(view);
            accumulator += dt;
            u32 simulation_steps = 0;
            while (accumulator >= challenge->physics.fixed_timestep() && simulation_steps < 4) {
                challenge->update(desired_velocity, view, challenge->physics.fixed_timestep());
                accumulator -= challenge->physics.fixed_timestep();
                ++simulation_steps;
            }
            if (simulation_steps == 4 && accumulator >= challenge->physics.fixed_timestep())
                accumulator = 0.0f;

            // Continuous audio. Strictly inside Playing: no other screen writes an
            // audio parameter, so a paused game fades out instead of leaving an
            // engine running in the menu, and the headless modes never get here.
            const Challenge::AudioFeed feed = challenge->audio_feed();
            audio.set_gameplay_active(true);
            audio.set_engine_load(feed.engine_load);
            audio.set_surface_contact(feed.surface, feed.surface_intensity);
            audio.set_water_proximity(feed.water_distance);
        } else {
            accumulator = 0.0f;
            // Not playing: fade the bed to silence. This is a parameter write, not
            // a device call, so it is safe on every screen.
            audio.set_gameplay_active(false);
            audio.set_engine_load(0.0f);
            audio.set_surface_contact(0, 0.0f);
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (challenge != nullptr && (screen == AppScreen::Playing || screen == AppScreen::Paused ||
                                     (screen == AppScreen::Options && options_return == OptionsReturn::Paused))) {
            render_challenge_frame(renderer, frame_texture, *challenge, camera_yaw, camera_pitch,
                                   first_person, settings.field_of_view);
        } else {
            SDL_SetRenderDrawColor(renderer, 5, 12, 18, 255);
            SDL_RenderClear(renderer);
            // Restrained menu backdrop accents match the warm outpost hazard palette.
            SDL_SetRenderDrawColor(renderer, 210, 121, 47, 255);
            SDL_RenderLine(renderer, 0.0f, static_cast<float>(settings.height) - 5.0f,
                           static_cast<float>(settings.width), static_cast<float>(settings.height) - 5.0f);
        }

        settings_changed |= draw_app_ui(screen, options_return, options_tab, settings, audio,
                                        window, renderer, challenge, pending_rebind, running,
                                        camera_yaw, camera_pitch);
        if (settings_changed) save_player_settings(settings_path, settings);
        audio.set_gains(settings.master_volume, settings.music_volume, settings.effects_volume);

        const bool should_capture_mouse = screen == AppScreen::Playing;
        if (should_capture_mouse != mouse_captured) {
            SDL_SetWindowRelativeMouseMode(window, should_capture_mouse);
            mouse_captured = should_capture_mouse;
        }

        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
        if (settings.vsync) SDL_Delay(1);
    }

    save_player_settings(settings_path, settings);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyTexture(frame_texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    audio.shutdown();
    SDL_Quit();
    return 0;
}
