#include <Aether/Game/Environment/WorldSimulation.h>
#include <Aether/Game/Vehicle/CrawlerExcavator.h>
#include <Aether/Game/Outpost/OutpostBuilder.h>
#include <Aether/Game/Outpost/OutpostColliders.h>
#include <Aether/Game/Outpost/OutpostView.h>
#include <Aether/Game/Terrain/DigScoopDumpLoop.h>
#include <Aether/Game/Terrain/Terrain.h>
#include <Aether/Game/Terrain/TerrainPhysicsSync.h>
#include <Aether/Game/Character/PlayerVehicleInteraction.h>
#include <SDL3/SDL.h>

#include <Aether/Physics/PhysicsWorld.h>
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
    /// One owner controls the crawler undercarriage, slew house, articulated arm,
    /// hydraulics, bucket payload and track/soil feedback.
    std::unique_ptr<CrawlerExcavator> machine;
    BodyId excavator = kInvalidBodyId;
    std::unique_ptr<PlayerVehicleInteraction> player;
    SceneRenderer scene;
    std::vector<TerrainDraw> terrain_draws;
    MeshHandle excavator_mesh = kInvalidMesh;
    MeshHandle upper_mesh = kInvalidMesh;
    MeshHandle boom_mesh = kInvalidMesh;
    MeshHandle stick_mesh = kInvalidMesh;
    MeshHandle bucket_mesh = kInvalidMesh;
    MeshHandle person_mesh = kInvalidMesh;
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
    /// Persistent track deformation is owned by CrawlerExcavator.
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
        machine = std::make_unique<CrawlerExcavator>(
            physics, terrain, terrain_sync,
            Vec3(kTrench.x, trench_height + 0.80f, kTrench.z));
        if (!machine->valid()) {
            std::fprintf(stderr, "failed to create the Jolt crawler excavator\n");
            return;
        }
        excavator = machine->chassis();

        seed_groundwater();
        CharacterDefinition character;
        character.position =
            Vec3(kTrench.x - 14.0f, ground_y(kTrench.x - 14.0f, kTrench.z) + 1.2f,
                 kTrench.z);
        character.max_speed = 3.5f;
        player = std::make_unique<PlayerVehicleInteraction>(
            physics, character, excavator, 3.5f);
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
        MeshBuilder undercarriage;
        undercarriage.add_box(CrawlerExcavatorSpec::kChassisHalfExtents,
                              Transform{}, kDefaultMaterial,
                              Vec4(0.22f, 0.40f, 0.50f, 1.0f));
        for (const f32 side : {-1.0f, 1.0f}) {
            const f32 x = side * CrawlerExcavatorSpec::kTrackHalfGauge;
            undercarriage.add_box(Vec3(0.30f, 0.42f, 1.86f),
                                  Transform{Vec3(x, -0.42f, 0.0f)},
                                  kDefaultMaterial, Vec4(0.09f, 0.11f, 0.12f, 1.0f));
            for (const f32 z : {-1.48f, -0.74f, 0.0f, 0.74f, 1.48f}) {
                Transform roller;
                roller.position = Vec3(x, -0.38f, z);
                roller.rotation = glm::angleAxis(glm::radians(90.0f),
                                                 Vec3(0.0f, 0.0f, 1.0f));
                undercarriage.add_cylinder(CrawlerExcavatorSpec::kTrackRollerRadius,
                                           CrawlerExcavatorSpec::kTrackRollerRadius,
                                           CrawlerExcavatorSpec::kTrackRollerWidth * 0.5f,
                                           14, roller, kDefaultMaterial,
                                           Vec4(0.16f, 0.18f, 0.19f, 1.0f));
            }
        }
        excavator_mesh = scene.add_mesh(undercarriage.build());

        MeshBuilder upper;
        upper.add_box(CrawlerExcavatorSpec::kUpperHalfExtents, Transform{},
                      kDefaultMaterial, Vec4(0.28f, 0.47f, 0.55f, 1.0f));
        upper.add_box(Vec3(0.68f, 0.53f, 0.59f),
                      Transform{Vec3(0.0f, 0.73f, -0.12f)},
                      kDefaultMaterial, Vec4(0.52f, 0.70f, 0.73f, 1.0f));
        upper.add_box(Vec3(0.82f, 0.28f, 0.45f),
                      Transform{Vec3(0.0f, -0.08f, -0.83f)},
                      kDefaultMaterial, Vec4(0.25f, 0.28f, 0.30f, 1.0f));
        upper_mesh = scene.add_mesh(upper.build());

        MeshBuilder boom;
        boom.add_box(Vec3(CrawlerExcavatorSpec::kBoomHalfThickness,
                          CrawlerExcavatorSpec::kBoomHalfThickness,
                          CrawlerExcavatorSpec::kBoomHalfLength),
                     Transform{}, kDefaultMaterial, Vec4(0.88f, 0.57f, 0.16f, 1.0f));
        boom.add_box(Vec3(0.075f, 0.075f, 1.05f),
                     Transform{Vec3(0.0f, -0.19f, -0.15f)},
                     kDefaultMaterial, Vec4(0.62f, 0.64f, 0.65f, 1.0f));
        boom_mesh = scene.add_mesh(boom.build());

        MeshBuilder stick;
        stick.add_box(Vec3(CrawlerExcavatorSpec::kStickHalfThickness,
                           CrawlerExcavatorSpec::kStickHalfThickness,
                           CrawlerExcavatorSpec::kStickHalfLength),
                      Transform{}, kDefaultMaterial, Vec4(0.85f, 0.52f, 0.13f, 1.0f));
        stick.add_box(Vec3(0.06f, 0.06f, 0.78f),
                      Transform{Vec3(0.0f, -0.14f, -0.18f)},
                      kDefaultMaterial, Vec4(0.67f, 0.69f, 0.69f, 1.0f));
        stick_mesh = scene.add_mesh(stick.build());

        MeshBuilder bucket_builder;
        bucket_builder.add_box(CrawlerExcavatorSpec::kBucketHalfExtents, Transform{},
                               kDefaultMaterial, Vec4(0.72f, 0.46f, 0.12f, 1.0f));
        bucket_builder.add_box(Vec3(0.56f, 0.07f, 0.10f),
                               Transform{Vec3(0.0f, -0.24f, 0.46f)},
                               kDefaultMaterial, Vec4(0.34f, 0.35f, 0.37f, 1.0f));
        for (const f32 x : {-0.34f, 0.0f, 0.34f}) {
            bucket_builder.add_box(Vec3(0.07f, 0.10f, 0.20f),
                                   Transform{Vec3(x, -0.29f, 0.52f)},
                                   kDefaultMaterial, Vec4(0.62f, 0.62f, 0.59f, 1.0f));
        }
        bucket_mesh = scene.add_mesh(bucket_builder.build());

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
                    machine && machine->valid() ? machine->bucket_body() : kInvalidBodyId);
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
        if (machine && machine->valid()) {
            const bool show_machine = !(in_vehicle() && first_person);
            const auto add_machine_part = [&](MeshHandle mesh, BodyId body) {
                if (!show_machine || mesh == kInvalidMesh || body == kInvalidBodyId) return;
                SceneInstance part;
                part.mesh = mesh;
                part.transform = physics.get_transform(body);
                instances.push_back(part);
            };
            add_machine_part(excavator_mesh, machine->chassis());
            add_machine_part(upper_mesh, machine->upper_body());
            add_machine_part(boom_mesh, machine->boom_body());
            add_machine_part(stick_mesh, machine->stick_body());
            add_machine_part(bucket_mesh, machine->bucket_body());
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

    f32 bucket_fill() const {
        return machine && machine->valid() ? machine->bucket_fill_ratio() : 0.0f;
    }

    bool bucket_in_soil() const {
        return machine && machine->valid() && machine->bucket_in_soil();
    }

    void scoop() {
        if (!in_vehicle() || !machine || !machine->valid()) return;
        scooping = true;
        machine->set_scoop_active(true);
    }

    void stop_scooping() {
        scooping = false;
        if (machine) machine->set_scoop_active(false);
    }

    void dump() {
        if (!in_vehicle() || !machine || !machine->valid()) return;
        const Vec3 position = vehicle_position();
        if (glm::distance(Vec2(position.x, position.z),
                          Vec2(kDumpZone.x, kDumpZone.z)) > 8.0f) return;
        scooping = false;
        machine->set_scoop_active(false);
        machine->request_dump(Vec3(kDumpZone.x, trench_height, kDumpZone.z));
    }

    ExcavatorHydraulicControls arm_controls{};

    void set_arm_controls(const ExcavatorHydraulicControls& controls) {
        arm_controls = controls;
        if (machine) machine->set_hydraulic_controls(arm_controls);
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
            const f32 working = machine
                ? std::clamp(machine->hydraulic_load() +
                             (machine->bucket_in_soil() ? 0.25f : 0.0f), 0.0f, 1.0f)
                : 0.0f;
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
            const Transform chassis = physics.get_transform(excavator);
            const Vec3 heading = glm::normalize(chassis.rotation * Vec3(0.0f, 0.0f, 1.0f));
            const SteeringHint hint = drive_towards(desired_velocity, heading, view.right());
            TrackedVehicleControls controls;
            controls.throttle = hint.throttle;
            controls.steering = hint.steering;
            controls.brake = hint.brake;
            machine->set_drive_controls(controls);
            machine->set_hydraulic_controls(arm_controls);
        } else {
            player->move_on_foot(desired_velocity * on_foot_speed, dt);
            scooping = false;
            if (machine) machine->set_scoop_active(false);
        }
        if (machine && machine->valid()) machine->before_physics_step(dt);
        physics.step();
        if (machine && machine->valid()) {
            const CrawlerExcavatorStep machine_step = machine->after_physics_step(dt);
            track_segments += machine_step.track_segments;
            excavated += machine_step.excavated_volume_m3;
            deposited += machine_step.deposited_volume_m3;
            completed = deposited >= kTargetVolume;
            if (machine_step.excavated_volume_m3 > 0.0f)
                mark_disturbed(machine->cutting_edge_position());
            else if (machine_step.deposited_volume_m3 > 0.0f)
                mark_disturbed(machine->bucket_transform().position);
            if (!in_vehicle()) machine->reset_track_history();
        }
        weather.update(dt);
        outpost.power.set_solar_efficiency(weather.solar_efficiency());
        outpost.power.update(dt);
        power_stats = outpost.power.stats();
        battery_joules = power_stats.total_stored_joules;
        update_water(dt);
        update_slump();
        refresh_scene_terrain();
    }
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
        ? "CRAWLER: WASD drive | SPACE dig | Q dump | I/K boom | J/L stick | U/O bucket | Z/X swing | E exit"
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
    } else if (challenge.in_vehicle() && challenge.machine && challenge.machine->valid()) {
        // Tell the player why nothing is happening. Before this there was no
        // output at all, and "SPACE does nothing" was the natural conclusion.
        rect(window_renderer, 20.0f, 144.0f, 268.0f, 16.0f, 12, 16, 18);
        SDL_RenderDebugText(window_renderer, 28.0f, 148.0f,
            challenge.bucket_fill() > 0.02f
                ? "BUCKET LOADED - drive to the green zone and press Q"
                : "LOWER BOOM (K), EXTEND STICK (J), HOLD SPACE TO CURL");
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
        "Mouse look  |  I/K boom  |  J/L stick  |  U/O bucket  |  Z/X slew  |  C view  |  Esc pause");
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
    u32 checks = 0;
    u32 failures = 0;
    const auto check = [&](bool condition, const char* description) {
        std::printf("%s  %s\n", condition ? "ok  " : "FAIL", description);
        ++checks;
        if (!condition) ++failures;
    };

    check(challenge.machine && challenge.machine->valid(),
          "a single Jolt crawler excavator assembly is constructed");
    check(challenge.player && challenge.player->valid(),
          "the player interaction is attached to the crawler chassis");
    if (!challenge.machine || !challenge.machine->valid() ||
        !challenge.player || !challenge.player->valid()) {
        std::printf("gameplay checks: %u checks, %u failures\n", checks, failures + 1);
        return 1;
    }

    ViewAngles view;
    challenge.physics.set_character_position(challenge.player->character(),
                                             challenge.vehicle_position());
    check(challenge.player->interact(), "the player can enter the crawler");

    // Let the ten support rollers establish their contact loads before driving.
    for (u32 step = 0; step < 180; ++step)
        challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());

    const std::vector<TrackedWheelState> resting_wheels =
        challenge.machine->tracked_vehicle().wheel_states();
    u32 contacting = 0;
    for (const TrackedWheelState& wheel : resting_wheels)
        if (wheel.in_contact) ++contacting;
    std::printf("      support contacts: %u / %u\n",
                contacting, static_cast<u32>(resting_wheels.size()));
    check(resting_wheels.size() == 10, "five support rollers exist on each track");
    check(contacting >= 6, "crawler support rollers find the terrain");

    const Vec3 start = challenge.vehicle_position();
    MoveInput forward;
    forward.forward = 1.0f;
    const Vec3 desired = forward.to_world(view);
    for (u32 step = 0; step < 180; ++step)
        challenge.update(desired, view, challenge.physics.fixed_timestep());
    const Vec3 finish = challenge.vehicle_position();
    const f32 travel = glm::distance(Vec2(start.x, start.z), Vec2(finish.x, finish.z));
    std::printf("      crawler travel: %.2f m, terrain track segments: %u\n",
                travel, challenge.track_segments);
    check(travel > 0.25f, "the tracked drivetrain moves the chassis");
    check(challenge.track_segments > 0, "the two tracks deform the terrain");

    ExcavatorHydraulicControls arm;
    arm.boom = 0.65f;
    arm.swing = 0.55f;
    challenge.set_arm_controls(arm);
    const f32 boom_before = challenge.machine->boom_angle();
    const f32 swing_before = challenge.machine->swing_angle();
    for (u32 step = 0; step < 180; ++step)
        challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());
    const f32 boom_change = std::abs(challenge.machine->boom_angle() - boom_before);
    const f32 swing_change = std::abs(challenge.machine->swing_angle() - swing_before);
    std::printf("      boom change: %.3f rad, upper swing change: %.3f rad, hydraulic load: %.2f\n",
                boom_change, swing_change, challenge.machine->hydraulic_load());
    check(boom_change > 0.02f, "the pressure-limited boom actuator moves its Jolt hinge");
    check(swing_change > 0.02f, "the hydraulic slew drive rotates the upper house");

    const std::vector<SceneInstance> drawn = challenge.scene_instances(false);
    const auto count_mesh = [&](MeshHandle mesh) {
        return static_cast<u32>(std::count_if(
            drawn.begin(), drawn.end(),
            [mesh](const SceneInstance& instance) { return instance.mesh == mesh; }));
    };
    check(count_mesh(challenge.excavator_mesh) == 1, "the crawler undercarriage is rendered");
    check(count_mesh(challenge.upper_mesh) == 1, "the rotating upper house is rendered");
    check(count_mesh(challenge.boom_mesh) == 1, "the boom is rendered independently");
    check(count_mesh(challenge.stick_mesh) == 1, "the stick is rendered independently");
    check(count_mesh(challenge.bucket_mesh) == 1, "the bucket is rendered independently");

    std::printf("gameplay checks: %u checks, %u failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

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
        std::printf("drove %.1f s, pressed %u crawler track segments\n", drive_seconds,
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
        const auto wheels = challenge.machine->tracked_vehicle().wheel_states();
        for (usize i = 0; i < wheels.size(); ++i) {
            if (!wheels[i].in_contact) continue;
            const Vec3 point = wheels[i].contact_position;
            const f32 h = challenge.terrain.height_at_world(point.x, point.z);
            // Sample the surface a couple of metres to the side of the rut.
            const f32 beside = challenge.terrain.height_at_world(point.x + 1.5f, point.z + 1.5f);
            std::printf("roller %u rut: depth %.3f m, load %.0f N, slip %.3f\n",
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
            ExcavatorHydraulicControls arm;
            arm.boom = (keys[SDL_SCANCODE_I] ? 1.0f : 0.0f) -
                       (keys[SDL_SCANCODE_K] ? 1.0f : 0.0f);
            arm.stick = (keys[SDL_SCANCODE_J] ? 1.0f : 0.0f) -
                        (keys[SDL_SCANCODE_L] ? 1.0f : 0.0f);
            arm.bucket = (keys[SDL_SCANCODE_O] ? 1.0f : 0.0f) -
                         (keys[SDL_SCANCODE_U] ? 1.0f : 0.0f);
            arm.swing = (keys[SDL_SCANCODE_X] ? 1.0f : 0.0f) -
                        (keys[SDL_SCANCODE_Z] ? 1.0f : 0.0f);
            challenge->set_arm_controls(arm);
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
