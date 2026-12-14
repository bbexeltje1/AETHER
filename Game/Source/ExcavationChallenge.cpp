#include <Aether/Game/Vehicle/CrawlerExcavator.h>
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
#include <sstream>
#include <string>

using namespace aether;
using namespace aether::game;
using namespace aether::render;

namespace {
constexpr int kWidth = 1120;
constexpr int kHeight = 760;
constexpr float kScale = 8.0f;
constexpr float kTargetVolume = 0.35f;

enum class AppScreen { MainMenu, Playing, Paused, Options };
enum class OptionsTab { Graphics, Audio, Controls };
enum class RebindAction { None, Forward, Backward, Left, Right, Interact, Scoop, Dump, Pause, Camera };

enum class OptionsReturn { MainMenu, Paused };

/// Default interactive scene resolution. Keep the full 1280x720 image;
/// performance improvements must come from the rendering pipeline, not upscaling.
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
    /// Render at native 1280x720 by default. Custom render dimensions remain
    /// available in settings.json, but are never silently reduced.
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
    const int saved_render_width = config.get_i32("video.render_width", -1);
    const int saved_render_height = config.get_i32("video.render_height", -1);
    // Preserve the saved render resolution exactly (within supported bounds).
    // In particular, never migrate a saved 1280x720 setting to a smaller image.
    settings.render_width = std::clamp(
        saved_render_width > 0 ? saved_render_width : settings.render_width, 320, 3840);
    settings.render_height = std::clamp(
        saved_render_height > 0 ? saved_render_height : settings.render_height, 180, 2160);
    settings.scaled_render = config.get_bool("video.scaled_render", settings.scaled_render);
    settings.vsync = config.get_bool("video.vsync", settings.vsync);
    settings.fullscreen = config.get_bool("video.fullscreen", settings.fullscreen);
    settings.forward = static_cast<SDL_Scancode>(config.get_i32("controls.forward", settings.forward));
    settings.backward = static_cast<SDL_Scancode>(config.get_i32("controls.backward", settings.backward));
    settings.left = static_cast<SDL_Scancode>(config.get_i32("controls.left", settings.left));
    settings.right = static_cast<SDL_Scancode>(config.get_i32("controls.right", settings.right));
    settings.interact = static_cast<SDL_Scancode>(config.get_i32("controls.interact", settings.interact));
    settings.scoop = static_cast<SDL_Scancode>(config.get_i32("controls.scoop", settings.scoop));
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
    config.set_f64("controls.dump", settings.dump);
    config.set_f64("controls.pause", settings.pause);
    config.set_f64("controls.camera", settings.camera);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (file) file << config.to_json(2) << '\n';
}

double performance_seconds(Uint64 begin, Uint64 end) {
    static const double frequency =
        static_cast<double>(SDL_GetPerformanceFrequency());
    return frequency > 0.0 ? static_cast<double>(end - begin) / frequency : 0.0;
}

float performance_milliseconds(Uint64 begin, Uint64 end) {
    return static_cast<float>(performance_seconds(begin, end) * 1000.0);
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
    MeshHandle bucket_soil_mesh = kInvalidMesh;
    MeshHandle loose_soil_mesh = kInvalidMesh;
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
    Vec3 sandbox_spawn{0.0f};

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
        // Search a central patch for a gently sloped point above sea level. The
        // excavator starts on natural terrain: no flattening, pads, or structures.
        const f32 half_x = terrain.settings().world_size_x() * 0.5f;
        const f32 half_z = terrain.settings().world_size_z() * 0.5f;
        const f32 search_radius = std::min(half_x, half_z) * 0.12f;
        const f32 stride = terrain.settings().cell_size * 2.0f;
        f32 best_up = -1.0f;
        f32 best_x = half_x;
        f32 best_z = half_z;
        for (f32 z = half_z - search_radius; z <= half_z + search_radius; z += stride) {
            for (f32 x = half_x - search_radius; x <= half_x + search_radius; x += stride) {
                const f32 height = terrain.height_at_world(x, z);
                if (terrain.settings().use_planetary_biomes &&
                    height <= terrain.settings().biome_sea_level_m + 0.5f) continue;
                const f32 up = terrain.normal_at_world(x, z).y;
                if (up > best_up) {
                    best_up = up;
                    best_x = x;
                    best_z = z;
                }
            }
        }
        trench_height = terrain.height_at_world(best_x, best_z);
        sandbox_spawn = Vec3(best_x, trench_height, best_z);
        terrain_sync.synchronize_after_edits();
        machine = std::make_unique<CrawlerExcavator>(
            physics, terrain, terrain_sync,
            sandbox_spawn + Vec3(0.0f, 0.80f, 0.0f));
        if (!machine->valid()) {
            std::fprintf(stderr, "failed to create the Jolt crawler excavator\n");
            return;
        }
        excavator = machine->chassis();

        seed_groundwater();
        CharacterDefinition character;
        const f32 player_x = std::max(1.0f, sandbox_spawn.x - 6.0f);
        character.position = Vec3(player_x, ground_y(player_x, sandbox_spawn.z) + 1.2f,
                                  sandbox_spawn.z);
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
        // Contact shadows. Without them the machine sits on the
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

        // Reusable unit sphere for carried soil and transient physical clumps.
        // Meshes are created once; each moving clump is a cheap scene instance.
        MeshBuilder loose_soil_builder;
        loose_soil_builder.add_sphere(1.0f, 14, 8, Transform{}, kDefaultMaterial,
                                      Vec4(0.39f, 0.28f, 0.15f, 1.0f));
        loose_soil_mesh = scene.add_mesh(loose_soil_builder.build());
        bucket_soil_mesh = loose_soil_mesh;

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
    }

    void refresh_scene_terrain() {
        if (terrain_draws.size() != terrain.chunk_count()) return;
        for (usize i = 0; i < terrain.chunk_count(); ++i) {
            if (terrain.chunk(i).dirty()) {
                // In place: add_mesh appends, and this runs every frame the
                // bucket moves soil.
                scene.update_mesh(terrain_draws[i].mesh, terrain.rebuild_chunk(i));
                ++frame_timings.terrain_chunks_rebuilt;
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
            // The excavator is much longer than the on-foot character. Keep
            // enough distance to see the boom and bucket without them filling the
            // frame, while retaining a closer shoulder view on foot.
            const f32 distance = in_vehicle() ? 11.0f : 6.0f;
            camera.position = actor - forward * distance +
                Vec3(0.0f, in_vehicle() ? 4.4f : 3.0f, 0.0f);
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
                const RaycastHit obstacle = physics.raycast(
                    ray, ray_length, CollisionLayer::Static);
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
        camera.far_plane = 700.0f;
        return camera;
    }

    std::vector<SceneInstance> scene_instances(bool first_person) const {
        std::vector<SceneInstance> instances;
        if (machine && machine->valid()) {
            const bool show_undercarriage = !(in_vehicle() && first_person);
            const auto add_machine_part = [&](MeshHandle mesh, BodyId body, bool visible = true) {
                if (!visible || mesh == kInvalidMesh || body == kInvalidBodyId) return;
                SceneInstance part;
                part.mesh = mesh;
                part.transform = physics.get_transform(body);
                instances.push_back(part);
            };
            add_machine_part(excavator_mesh, machine->chassis(), show_undercarriage);
            add_machine_part(upper_mesh, machine->upper_body(), show_undercarriage);
            // Keep the working arm and bucket visible from the operator's cab view.
            add_machine_part(boom_mesh, machine->boom_body());
            add_machine_part(stick_mesh, machine->stick_body());
            add_machine_part(bucket_mesh, machine->bucket_body());

            if (machine->bucket_fill_ratio() > 0.015f &&
                bucket_soil_mesh != kInvalidMesh) {
                const Transform bucket = machine->bucket_transform();
                SceneInstance load;
                load.mesh = bucket_soil_mesh;
                load.transform.position = bucket.position +
                    bucket.rotation * Vec3(0.0f, 0.15f, 0.36f);
                load.transform.rotation = bucket.rotation;
                const f32 fill = machine->bucket_fill_ratio();
                load.transform.scale = Vec3(0.40f, 0.055f + fill * 0.14f, 0.28f);
                instances.push_back(load);
            }

            if (loose_soil_mesh != kInvalidMesh) {
                for (const Transform& pose : machine->loose_soil_clump_transforms()) {
                    SceneInstance soil;
                    soil.mesh = loose_soil_mesh;
                    soil.transform = pose;
                    instances.push_back(soil);
                }
            }
        }
        if (!in_vehicle() && !first_person && person_mesh != kInvalidMesh) {
            SceneInstance human;
            human.mesh = person_mesh;
            human.transform.position = player_position() - Vec3(0.0f, kCharacterFeetOffset, 0.0f);
            instances.push_back(human);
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
        // 16 x 16 chunks, 64 cells per chunk, 0.5 m cells: 512 m across.
        // The same world extent now has enough samples for visible bucket cuts
        // without the cost of a quarter-metre world-wide heightfield.
        settings.chunk_count_x = 16;
        settings.chunk_count_z = 16;
        settings.chunk_resolution = 64;
        settings.cell_size = 0.5f;
        settings.seed = 20241211;
        settings.height_scale = 2.4f;
        settings.use_planetary_biomes = true;
        settings.biome_planet_radius_m = 300.0;
        settings.biome_relief_m = 14.0;
        settings.biome_sea_level_m = -2.0;
        settings.biome_beach_width_m = 1.5;
        settings.biome_alpine_height_m = 8.0;
        settings.biome_moisture_bias = 0.0f;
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
        const Transform bucket = machine->bucket_transform();
        const Vec3 dump_position =
            bucket.position + bucket.rotation * Vec3(0.0f, -0.10f, 0.85f);
        scooping = false;
        machine->set_scoop_active(false);
        // A sandbox has no delivery pad: release the payload where the bucket
        // is actually positioned, so dumping is always available to the operator.
        machine->request_dump(dump_position);
    }

    ExcavatorHydraulicControls arm_controls{};
    TrackedVehicleControls tank_drive_input{};
    bool tank_drive_input_valid = false;

    void set_tank_drive_input(const TrackedVehicleControls& controls) {
        tank_drive_input = controls;
        tank_drive_input_valid = true;
    }

    void clear_tank_drive_input() {
        tank_drive_input = {};
        tank_drive_input_valid = false;
    }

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
    /// which gives some damp hollows to find while driving around the terrain sandbox.
    void seed_groundwater() {
        // Confined to the working area. Filling every basin on the map put half a
        // kilometre of water in the hills, which is neither what a desert looks
        // like nor a useful thing to simulate: the water that matters is the water
        // the machine digs into.
        const f32 table = trench_height - 1.6f;
        const Vec3 centre = sandbox_spawn + Vec3(8.0f, 0.0f, 0.0f);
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

    /// Internal scene resolution. Keep the requested output quality unchanged;
    /// optimize the rasterization and shading work rather than lowering pixel count.
    int scene_width = kRenderWidth;
    int scene_height = kRenderHeight;

    struct FrameTimings {
        float pre_physics_ms = 0.0f;
        float physics_ms = 0.0f;
        float post_physics_ms = 0.0f;
        float water_ms = 0.0f;
        float slump_ms = 0.0f;
        float mesh_refresh_ms = 0.0f;
        u32 terrain_chunks_rebuilt = 0;
        u32 simulation_steps = 0;
    } frame_timings;

    void reset_frame_timings() {
        frame_timings = FrameTimings{};
    }

    void update(const Vec3& desired_velocity, const ViewAngles& view, float dt) {
        if (in_vehicle()) {
            if (tank_drive_input_valid) {
                machine->set_drive_controls(tank_drive_input);
            } else {
                // Headless/replay callers provide a world-space target rather than
                // raw keys; retain camera-relative steering for those callers.
                const Transform chassis = physics.get_transform(excavator);
                const Vec3 heading = glm::normalize(chassis.rotation * Vec3(0.0f, 0.0f, 1.0f));
                const SteeringHint hint = drive_towards(desired_velocity, heading, view.right());
                TrackedVehicleControls controls;
                controls.throttle = hint.throttle;
                controls.steering = hint.steering;
                controls.brake = hint.brake;
                machine->set_drive_controls(controls);
            }
            machine->set_hydraulic_controls(arm_controls);
        } else {
            player->move_on_foot(desired_velocity * on_foot_speed, dt);
            scooping = false;
            if (machine) {
                machine->set_scoop_active(false);
                // The driver may exit while the tracks are still commanded.
                // Apply the parking brake instead of leaving the crawler moving
                // under its last in-cab input while the player walks away.
                machine->set_drive_controls(TrackedVehicleControls{0.0f, 0.0f, 1.0f});
            }
        }
        if (machine && machine->valid()) {
            const Uint64 stage_start = SDL_GetPerformanceCounter();
            machine->before_physics_step(dt);
            frame_timings.pre_physics_ms +=
                performance_milliseconds(stage_start, SDL_GetPerformanceCounter());
        }

        Uint64 stage_start = SDL_GetPerformanceCounter();
        physics.step();
        frame_timings.physics_ms +=
            performance_milliseconds(stage_start, SDL_GetPerformanceCounter());

        stage_start = SDL_GetPerformanceCounter();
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
        frame_timings.post_physics_ms +=
            performance_milliseconds(stage_start, SDL_GetPerformanceCounter());

        stage_start = SDL_GetPerformanceCounter();
        update_water(dt);
        frame_timings.water_ms +=
            performance_milliseconds(stage_start, SDL_GetPerformanceCounter());

        stage_start = SDL_GetPerformanceCounter();
        update_slump();
        frame_timings.slump_ms +=
            performance_milliseconds(stage_start, SDL_GetPerformanceCounter());

        stage_start = SDL_GetPerformanceCounter();
        refresh_scene_terrain();
        frame_timings.mesh_refresh_ms +=
            performance_milliseconds(stage_start, SDL_GetPerformanceCounter());
    }
};

struct DiagnosticFrameSample {
    u64 frame_index = 0;
    float frame_ms = 0.0f;
    float event_ms = 0.0f;
    float game_update_ms = 0.0f;
    float pre_physics_ms = 0.0f;
    float physics_ms = 0.0f;
    float post_physics_ms = 0.0f;
    float water_ms = 0.0f;
    float slump_ms = 0.0f;
    float mesh_refresh_ms = 0.0f;
    float scene_prepare_ms = 0.0f;
    float scene_compose_ms = 0.0f;
    float render_ms = 0.0f;
    float raster_ms = 0.0f;
    float cull_ms = 0.0f;
    float texture_upload_ms = 0.0f;
    float texture_blit_ms = 0.0f;
    float ui_ms = 0.0f;
    float present_ms = 0.0f;
    u32 simulation_steps = 0;
    u32 terrain_chunks_rebuilt = 0;
    u64 triangles_submitted = 0;
    u64 triangles_after_culling = 0;
    u64 triangles_rasterized = 0;
    u64 pixels_shaded = 0;
    u32 draw_calls = 0;
    u32 items_culled = 0;
};

struct FramePacingStats {
    // 15 seconds of history at 60 FPS. Fixed storage: no per-frame allocation.
    static constexpr usize kSampleCount = 900;
    static constexpr usize kCacheRefreshInterval = 15;
    std::array<DiagnosticFrameSample, kSampleCount> samples{};
    usize next = 0;
    usize count = 0;
    u64 total_frames = 0;
    u64 simulation_catchup_overruns = 0;
    double dropped_simulation_seconds = 0.0;
    float cached_average_ms = 0.0f;
    float cached_p95_ms = 0.0f;
    float cached_p99_ms = 0.0f;
    float cached_max_ms = 0.0f;
    usize cached_over_16_ms = 0;
    usize cached_over_33_ms = 0;
    usize cached_over_50_ms = 0;

    bool overlay_visible = false;
    bool console_logging = false;
    bool capture_active = false;
    float capture_duration_seconds = 0.0f;
    float capture_elapsed_seconds = 0.0f;
    float console_elapsed_seconds = 0.0f;
    char capture_label[64] = "manual";
    char command_buffer[256]{};

    void refresh_cache() {
        if (count == 0) {
            cached_average_ms = cached_p95_ms = cached_p99_ms = cached_max_ms = 0.0f;
            cached_over_16_ms = cached_over_33_ms = cached_over_50_ms = 0;
            return;
        }

        std::array<float, kSampleCount> sorted{};
        float total = 0.0f;
        cached_max_ms = 0.0f;
        cached_over_16_ms = cached_over_33_ms = cached_over_50_ms = 0;
        for (usize i = 0; i < count; ++i) {
            const float value = samples[i].frame_ms;
            sorted[i] = value;
            total += value;
            cached_max_ms = std::max(cached_max_ms, value);
            if (value > 16.67f) ++cached_over_16_ms;
            if (value > 33.0f) ++cached_over_33_ms;
            if (value > 50.0f) ++cached_over_50_ms;
        }
        std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count));
        const auto percentile = [&](float p) {
            const usize index = static_cast<usize>(
                std::ceil(std::clamp(p, 0.0f, 1.0f) * static_cast<float>(count - 1)));
            return sorted[index];
        };
        cached_average_ms = total / static_cast<float>(count);
        cached_p95_ms = percentile(0.95f);
        cached_p99_ms = percentile(0.99f);
    }

    void record(DiagnosticFrameSample sample) {
        sample.frame_index = ++total_frames;
        samples[next] = sample;
        next = (next + 1) % kSampleCount;
        count = std::min(count + 1, kSampleCount);
        if (total_frames == 1 || total_frames % kCacheRefreshInterval == 0)
            refresh_cache();
    }

    void reset_history() {
        samples = {};
        next = 0;
        count = 0;
        total_frames = 0;
        simulation_catchup_overruns = 0;
        dropped_simulation_seconds = 0.0;
        capture_active = false;
        capture_duration_seconds = 0.0f;
        capture_elapsed_seconds = 0.0f;
        console_elapsed_seconds = 0.0f;
        refresh_cache();
    }

    void start_capture(float seconds, const char* label) {
        reset_history();
        capture_duration_seconds = std::clamp(seconds, 1.0f, 120.0f);
        capture_elapsed_seconds = 0.0f;
        capture_active = true;
        if (label != nullptr && label[0] != '\0') {
            std::snprintf(capture_label, sizeof(capture_label), "%s", label);
        } else if (capture_label[0] == '\0') {
            std::snprintf(capture_label, sizeof(capture_label), "%s", "manual");
        }
    }

    float average_ms() const { return cached_average_ms; }
    float percentile_ms(float percentile) const {
        if (percentile >= 0.99f) return cached_p99_ms;
        return cached_p95_ms;
    }
    float maximum_ms() const { return cached_max_ms; }
    usize frames_over_ms(float threshold) const {
        if (threshold >= 50.0f) return cached_over_50_ms;
        if (threshold >= 33.0f) return cached_over_33_ms;
        return cached_over_16_ms;
    }

    const DiagnosticFrameSample* latest() const {
        return count == 0 ? nullptr : &samples[(next + kSampleCount - 1) % kSampleCount];
    }

    template <typename Getter>
    void print_metric(const char* label, Getter getter) const {
        if (count == 0) {
            std::printf("metric.%s samples=0\n", label);
            return;
        }
        std::array<float, kSampleCount> values{};
        float total = 0.0f;
        for (usize i = 0; i < count; ++i) {
            values[i] = getter(samples[i]);
            total += values[i];
        }
        std::sort(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(count));
        const auto percentile = [&](float p) {
            const usize index = static_cast<usize>(
                std::ceil(std::clamp(p, 0.0f, 1.0f) * static_cast<float>(count - 1)));
            return values[index];
        };
        std::printf("metric.%-20s n=%zu min=%8.3f avg=%8.3f p50=%8.3f p95=%8.3f p99=%8.3f max=%8.3f ms\n",
                    label, count, values[0], total / static_cast<float>(count),
                    percentile(0.50f), percentile(0.95f), percentile(0.99f),
                    values[count - 1]);
    }

    void print_compact() const {
        const DiagnosticFrameSample* s = latest();
        if (s == nullptr) return;
        std::printf(
            "[AETHER_DIAG] frame=%.2fms avg=%.2f p95=%.2f p99=%.2f max=%.2f "
            "render=%.2f raster=%.2f physics=%.2f water=%.2f slump=%.2f mesh=%.2f upload=%.2f present=%.2fms\n",
            s->frame_ms, cached_average_ms, cached_p95_ms, cached_p99_ms,
            cached_max_ms, s->render_ms, s->raster_ms, s->physics_ms,
            s->water_ms, s->slump_ms, s->mesh_refresh_ms,
            s->texture_upload_ms, s->present_ms);
        std::fflush(stdout);
    }

    void print_report(const Challenge& challenge, SDL_Renderer* renderer,
                      const PlayerSettings& settings, bool vsync_active,
                      const char* reason) {
        refresh_cache();
        std::printf("\n================ AETHER DIAGNOSTICS BEGIN ================\n");
        std::printf("format=AETHER_DIAGNOSTICS_V2\n");
        std::printf("reason=%s\n", reason != nullptr ? reason : "manual");
        std::printf("capture_label=%s\n", capture_label);
        std::printf("platform=%s\n", SDL_GetPlatform());
#ifdef NDEBUG
        std::printf("build=release\n");
#else
        std::printf("build=debug\n");
#endif
        std::printf("logical_cpu_cores=%d\n", SDL_GetNumLogicalCPUCores());
        std::printf("cpu_cache_line_bytes=%d\n", SDL_GetCPUCacheLineSize());
        std::printf("cpu_simd_sse2=%d\n", SDL_HasSSE2() ? 1 : 0);
        std::printf("cpu_simd_avx2=%d\n", SDL_HasAVX2() ? 1 : 0);
        std::printf("cpu_simd_avx512f=%d\n", SDL_HasAVX512F() ? 1 : 0);
        std::printf("cpu_simd_neon=%d\n", SDL_HasNEON() ? 1 : 0);
        std::printf("system_ram_mb=%d\n", SDL_GetSystemRAM());
        std::printf("sdl_renderer=%s\n",
                    renderer != nullptr && SDL_GetRendererName(renderer) != nullptr
                        ? SDL_GetRendererName(renderer) : "unknown");
        std::printf("window_resolution=%dx%d\n", settings.width, settings.height);
        std::printf("render_resolution=%dx%d\n", settings.render_width, settings.render_height);
        std::printf("vsync_requested=%d\n", settings.vsync ? 1 : 0);
        std::printf("vsync_active=%d\n", vsync_active ? 1 : 0);
        std::printf("samples=%zu\n", count);
        std::printf("total_frames_since_reset=%llu\n",
                    static_cast<unsigned long long>(total_frames));
        std::printf("simulation_catchup_overruns=%llu\n",
                    static_cast<unsigned long long>(simulation_catchup_overruns));
        std::printf("dropped_simulation_seconds=%.6f\n", dropped_simulation_seconds);
        std::printf("capture_requested_seconds=%.2f\n",
                    static_cast<double>(capture_duration_seconds));
        std::printf("capture_elapsed_seconds=%.2f\n",
                    static_cast<double>(capture_elapsed_seconds));
        std::printf("average_fps=%.2f\n",
                    cached_average_ms > 0.0f ? 1000.0 / cached_average_ms : 0.0);
        std::printf("terrain_chunks=%zu\n", challenge.terrain.chunk_count());
        std::printf("terrain_dirty_chunks=");
        usize dirty_chunks = 0;
        for (usize i = 0; i < challenge.terrain.chunk_count(); ++i)
            if (challenge.terrain.chunk(i).dirty()) ++dirty_chunks;
        std::printf("%zu\n", dirty_chunks);
        std::printf("in_vehicle=%d\n", challenge.in_vehicle() ? 1 : 0);
        std::printf("water_volume_m3=%.5f\n", static_cast<double>(challenge.water_volume));
        std::printf("excavated_m3=%.5f\n", static_cast<double>(challenge.excavated));
        std::printf("deposited_m3=%.5f\n", static_cast<double>(challenge.deposited));
        std::printf("track_segments=%u\n", challenge.track_segments);
        std::printf("settled_soil=%d\n", challenge.settled ? 1 : 0);

        const DiagnosticFrameSample* last = latest();
        if (last != nullptr) {
            std::printf("latest_frame_index=%llu\n",
                        static_cast<unsigned long long>(last->frame_index));
            std::printf("latest_simulation_steps=%u\n", last->simulation_steps);
            std::printf("latest_terrain_chunks_rebuilt=%u\n", last->terrain_chunks_rebuilt);
            std::printf("latest_triangles_submitted=%llu\n",
                        static_cast<unsigned long long>(last->triangles_submitted));
            std::printf("latest_triangles_after_culling=%llu\n",
                        static_cast<unsigned long long>(last->triangles_after_culling));
            std::printf("latest_triangles_rasterized=%llu\n",
                        static_cast<unsigned long long>(last->triangles_rasterized));
            std::printf("latest_pixels_shaded=%llu\n",
                        static_cast<unsigned long long>(last->pixels_shaded));
            std::printf("latest_draw_calls=%u\n", last->draw_calls);
            std::printf("latest_items_culled=%u\n", last->items_culled);
        }

        std::printf("hitches_over_16_67ms=%zu\n", cached_over_16_ms);
        std::printf("hitches_over_33ms=%zu\n", cached_over_33_ms);
        std::printf("hitches_over_50ms=%zu\n", cached_over_50_ms);
        print_metric("frame_total", [](const auto& s) { return s.frame_ms; });
        print_metric("event_pump", [](const auto& s) { return s.event_ms; });
        print_metric("game_update", [](const auto& s) { return s.game_update_ms; });
        print_metric("pre_physics", [](const auto& s) { return s.pre_physics_ms; });
        print_metric("jolt_physics", [](const auto& s) { return s.physics_ms; });
        print_metric("post_physics", [](const auto& s) { return s.post_physics_ms; });
        print_metric("water_simulation", [](const auto& s) { return s.water_ms; });
        print_metric("soil_slumping", [](const auto& s) { return s.slump_ms; });
        print_metric("terrain_mesh_refresh", [](const auto& s) { return s.mesh_refresh_ms; });
        print_metric("scene_preparation", [](const auto& s) { return s.scene_prepare_ms; });
        print_metric("scene_composition", [](const auto& s) { return s.scene_compose_ms; });
        print_metric("software_renderer", [](const auto& s) { return s.render_ms; });
        print_metric("rasterization", [](const auto& s) { return s.raster_ms; });
        print_metric("renderer_culling", [](const auto& s) { return s.cull_ms; });
        print_metric("renderer_other_shadow", [](const auto& s) {
            return std::max(0.0f, s.render_ms - s.raster_ms - s.cull_ms);
        });
        print_metric("texture_upload", [](const auto& s) { return s.texture_upload_ms; });
        print_metric("texture_blit", [](const auto& s) { return s.texture_blit_ms; });
        print_metric("imgui_and_ui", [](const auto& s) { return s.ui_ms; });
        print_metric("present_vsync_wait", [](const auto& s) { return s.present_ms; });
        print_metric("simulation_steps", [](const auto& s) {
            return static_cast<float>(s.simulation_steps);
        });
        print_metric("terrain_chunks_rebuilt", [](const auto& s) {
            return static_cast<float>(s.terrain_chunks_rebuilt);
        });

        if (count > 0) {
            std::array<DiagnosticFrameSample, kSampleCount> worst{};
            for (usize i = 0; i < count; ++i) worst[i] = samples[i];
            std::sort(worst.begin(),
                      worst.begin() + static_cast<std::ptrdiff_t>(count),
                      [](const auto& a, const auto& b) { return a.frame_ms > b.frame_ms; });
            std::printf("worst_frames_begin\n");
            const usize worst_count = std::min<usize>(10, count);
            for (usize i = 0; i < worst_count; ++i) {
                const auto& s = worst[i];
                std::printf(
                    "worst.%02zu frame=%llu total=%.3f render=%.3f raster=%.3f physics=%.3f water=%.3f slump=%.3f mesh=%.3f upload=%.3f present=%.3f steps=%u rebuilds=%u\n",
                    i + 1, static_cast<unsigned long long>(s.frame_index),
                    s.frame_ms, s.render_ms, s.raster_ms, s.physics_ms,
                    s.water_ms, s.slump_ms, s.mesh_refresh_ms,
                    s.texture_upload_ms, s.present_ms, s.simulation_steps,
                    s.terrain_chunks_rebuilt);
            }
            std::printf("worst_frames_end\n");

            std::printf("recent_frames_csv_begin\n");
            std::printf("frame,total_ms,event_ms,update_ms,physics_ms,water_ms,slump_ms,mesh_ms,render_ms,raster_ms,cull_ms,upload_ms,blit_ms,ui_ms,present_ms,steps,triangles,pixels\n");
            const usize recent_count = std::min<usize>(30, count);
            for (usize i = 0; i < recent_count; ++i) {
                const usize index = (next + kSampleCount - recent_count + i) % kSampleCount;
                const auto& s = samples[index];
                std::printf("%llu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%llu,%llu\n",
                    static_cast<unsigned long long>(s.frame_index), s.frame_ms,
                    s.event_ms, s.game_update_ms, s.physics_ms, s.water_ms,
                    s.slump_ms, s.mesh_refresh_ms, s.render_ms, s.raster_ms,
                    s.cull_ms, s.texture_upload_ms, s.texture_blit_ms,
                    s.ui_ms, s.present_ms, s.simulation_steps,
                    static_cast<unsigned long long>(s.triangles_rasterized),
                    static_cast<unsigned long long>(s.pixels_shaded));
            }
            std::printf("recent_frames_csv_end\n");
        }
        std::printf("================= AETHER DIAGNOSTICS END =================\n\n");
        std::fflush(stdout);
    }
};

void execute_diagnostic_command(const std::string& command,
                                FramePacingStats& diagnostics,
                                const Challenge& challenge,
                                SDL_Renderer* renderer,
                                const PlayerSettings& settings,
                                bool vsync_active) {
    std::istringstream input(command);
    std::string operation;
    input >> operation;
    if (operation == "diag" || operation == "profile") input >> operation;

    if (operation == "help" || operation == "?") {
        std::printf(
            "[AETHER_DIAG] commands: help; report; reset; log on|off; "
            "overlay on|off; capture <seconds> [tag]; capture stop; tag <label>\n"
            "[AETHER_DIAG] scripts may chain commands with semicolons, e.g. "
            "'reset; tag digging; capture 20'\n");
    } else if (operation == "report") {
        diagnostics.print_report(challenge, renderer, settings, vsync_active, "manual_command");
    } else if (operation == "reset") {
        diagnostics.reset_history();
        std::printf("[AETHER_DIAG] sample history reset\n");
    } else if (operation == "log") {
        std::string value;
        input >> value;
        diagnostics.console_logging = value == "on" ? true :
                                     value == "off" ? false : !diagnostics.console_logging;
        std::printf("[AETHER_DIAG] console logging %s\n",
                    diagnostics.console_logging ? "ON" : "OFF");
    } else if (operation == "overlay") {
        std::string value;
        input >> value;
        diagnostics.overlay_visible = value == "on" ? true :
                                       value == "off" ? false : !diagnostics.overlay_visible;
        std::printf("[AETHER_DIAG] overlay %s\n",
                    diagnostics.overlay_visible ? "ON" : "OFF");
    } else if (operation == "tag") {
        std::string label;
        std::getline(input, label);
        const usize first = label.find_first_not_of(" \t");
        if (first != std::string::npos) {
            label.erase(0, first);
            std::snprintf(diagnostics.capture_label, sizeof(diagnostics.capture_label),
                          "%s", label.c_str());
        }
        std::printf("[AETHER_DIAG] tag=%s\n", diagnostics.capture_label);
    } else if (operation == "capture") {
        std::string value;
        input >> value;
        if (value == "stop") {
            diagnostics.capture_active = false;
            diagnostics.print_report(challenge, renderer, settings, vsync_active,
                                     "capture_stopped_by_command");
        } else {
            char* end = nullptr;
            const float seconds = std::strtof(value.c_str(), &end);
            if (end == value.c_str() || seconds <= 0.0f) {
                std::printf("[AETHER_DIAG] usage: capture <seconds> [tag]\n");
            } else {
                std::string label;
                std::getline(input, label);
                const usize first = label.find_first_not_of(" \t");
                if (first != std::string::npos) label.erase(0, first);
                diagnostics.start_capture(seconds, label.c_str());
                std::printf("[AETHER_DIAG] capture started: %.1f seconds, tag=%s\n",
                            diagnostics.capture_duration_seconds, diagnostics.capture_label);
            }
        }
    } else {
        std::printf("[AETHER_DIAG] unknown command '%s' (type 'help')\n",
                    operation.c_str());
    }
    std::fflush(stdout);
}

void execute_diagnostic_script(const char* script,
                               FramePacingStats& diagnostics,
                               const Challenge& challenge,
                               SDL_Renderer* renderer,
                               const PlayerSettings& settings,
                               bool vsync_active) {
    std::istringstream commands(script != nullptr ? script : "");
    std::string command;
    while (std::getline(commands, command, ';')) {
        const usize first = command.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) continue;
        command.erase(0, first);
        const usize last = command.find_last_not_of(" \t\r\n");
        command.erase(last + 1);
        execute_diagnostic_command(command, diagnostics, challenge, renderer,
                                   settings, vsync_active);
    }
}

void draw_diagnostics_window(FramePacingStats& diagnostics,
                             const Challenge& challenge,
                             SDL_Renderer* renderer,
                             const PlayerSettings& settings,
                             bool vsync_active) {
    if (!diagnostics.overlay_visible) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(std::max(12.0f, io.DisplaySize.x - 540.0f),
                                   24.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(520.0f, 500.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("AETHER Runtime Diagnostics", &diagnostics.overlay_visible)) {
        ImGui::TextColored(ImVec4(0.95f, 0.62f, 0.25f, 1.0f),
                           "FRAME PACING / CPU / SIMULATION");
        ImGui::SameLine();
        ImGui::TextDisabled("F3 overlay  |  F4 console  |  F5 report");
        ImGui::Checkbox("Console summaries every 2 seconds", &diagnostics.console_logging);
        ImGui::SameLine();
        if (ImGui::Button("Print full report")) {
            diagnostics.print_report(challenge, renderer, settings, vsync_active,
                                     "manual_button");
        }
        if (ImGui::Button("Reset history")) diagnostics.reset_history();
        ImGui::SameLine();
        if (ImGui::Button("Capture 10 seconds")) diagnostics.start_capture(10.0f, "manual");
        ImGui::Separator();

        const auto* last = diagnostics.latest();
        if (last != nullptr) {
            ImGui::Text("Frame %.2f ms | avg %.2f | p95 %.2f | p99 %.2f | max %.2f",
                        last->frame_ms, diagnostics.average_ms(),
                        diagnostics.percentile_ms(0.95f),
                        diagnostics.percentile_ms(0.99f), diagnostics.maximum_ms());
            ImGui::Text(">16.7 ms: %zu | >33 ms: %zu | >50 ms: %zu | samples: %zu",
                        diagnostics.frames_over_ms(16.0f),
                        diagnostics.frames_over_ms(33.0f),
                        diagnostics.frames_over_ms(50.0f), diagnostics.count);
            ImGui::Text("Render %.2f (raster %.2f / cull %.2f) | upload %.2f | present %.2f ms",
                        last->render_ms, last->raster_ms, last->cull_ms,
                        last->texture_upload_ms, last->present_ms);
            ImGui::Text("Physics %.2f | water %.2f | slump %.2f | mesh %.2f ms",
                        last->physics_ms, last->water_ms, last->slump_ms,
                        last->mesh_refresh_ms);
            ImGui::Text("Steps %u | terrain rebuilds %u | rasterized triangles %llu",
                        last->simulation_steps, last->terrain_chunks_rebuilt,
                        static_cast<unsigned long long>(last->triangles_rasterized));
        } else {
            ImGui::TextDisabled("Waiting for first frame sample...");
        }
        if (diagnostics.capture_active) {
            ImGui::Text("CAPTURING %.1f / %.1f seconds  |  tag: %s",
                        diagnostics.capture_elapsed_seconds,
                        diagnostics.capture_duration_seconds, diagnostics.capture_label);
        } else {
            ImGui::Text("Capture idle  |  tag: %s", diagnostics.capture_label);
        }
        ImGui::Separator();
        ImGui::TextUnformatted("Command script (semicolon-separated):");
        const bool submitted = ImGui::InputText(
            "##diagnostic_command", diagnostics.command_buffer,
            sizeof(diagnostics.command_buffer), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        const bool run_clicked = ImGui::Button("Run");
        if (submitted || run_clicked) {
            execute_diagnostic_script(diagnostics.command_buffer, diagnostics, challenge,
                                      renderer, settings, vsync_active);
            diagnostics.command_buffer[0] = '\0';
        }
        ImGui::TextWrapped(
            "Commands: help | report | reset | log on/off | overlay on/off | "
            "capture 15 [tag] | capture stop | tag <label>");
        ImGui::TextDisabled(
            "F5 prints a complete copyable snapshot to the PowerShell window. "
            "Capture stores the last 15 seconds of per-frame samples.");
    }
    ImGui::End();
}

void render_challenge_frame(SDL_Renderer* window_renderer, SDL_Texture* frame_texture,
            Challenge& challenge, float yaw, float pitch, bool first_person,
            float field_of_view, const FramePacingStats& pacing,
            DiagnosticFrameSample& frame_sample) {
    const Uint64 prepare_start = SDL_GetPerformanceCounter();
    const CameraParams camera = challenge.camera_params(yaw, pitch, first_person, field_of_view);
    const std::vector<SceneInstance> instances = challenge.scene_instances(first_person);
    const float scene_prepare_ms =
        performance_milliseconds(prepare_start, SDL_GetPerformanceCounter());
    frame_sample.scene_prepare_ms = scene_prepare_ms;
    AtmosphereSettings atmosphere;
    atmosphere.exposure = 1.15f;
    // The reference frames use a thin aerial haze. Without it the ground renders
    // almost white and wheel ruts have no contrast to sit against.
    atmosphere.clear_fog_density = 0.0016f;
    atmosphere.height_falloff = 0.012f;
    atmosphere.reference_height = challenge.trench_height;
    const Uint64 scene_start = SDL_GetPerformanceCounter();
    const FrameResult frame_result = challenge.scene.render_frame(
        camera, instances, challenge.terrain_draws, atmosphere, 0.06f, 0.85f);
    const float scene_compose_ms = std::max(
        0.0f, performance_milliseconds(scene_start, SDL_GetPerformanceCounter()) -
                  frame_result.stats.total_time_ms);
    frame_sample.scene_compose_ms = scene_compose_ms;
    frame_sample.render_ms = frame_result.stats.total_time_ms;
    frame_sample.raster_ms = frame_result.stats.raster_time_ms;
    frame_sample.cull_ms = frame_result.stats.cull_time_ms;
    frame_sample.triangles_submitted = frame_result.stats.triangles_submitted;
    frame_sample.triangles_after_culling = frame_result.stats.triangles_after_culling;
    frame_sample.triangles_rasterized = frame_result.stats.triangles_rasterized;
    frame_sample.pixels_shaded = frame_result.stats.pixels_shaded;
    frame_sample.draw_calls = frame_result.stats.draw_calls;
    frame_sample.items_culled = frame_result.stats.items_culled;
    const Framebuffer& frame = challenge.scene.device().resolved_framebuffer();

    // Streaming textures are write-only while locked. Copy each row using SDL's
    // returned pitch; keep UpdateTexture as a safe fallback for unusual backends.
    const Uint64 upload_start = SDL_GetPerformanceCounter();
    void* locked_pixels = nullptr;
    int locked_pitch = 0;
    bool uploaded = false;
    if (SDL_LockTexture(frame_texture, nullptr, &locked_pixels, &locked_pitch)) {
        const usize row_bytes = static_cast<usize>(frame.width) * 4;
        if (locked_pixels != nullptr && locked_pitch >= 0 &&
            static_cast<usize>(locked_pitch) >= row_bytes) {
            auto* destination = static_cast<u8*>(locked_pixels);
            for (u32 y = 0; y < frame.height; ++y) {
                std::memcpy(destination + static_cast<usize>(y) *
                                              static_cast<usize>(locked_pitch),
                            frame.pixels.data() + static_cast<usize>(y) * row_bytes,
                            row_bytes);
            }
            uploaded = true;
        }
        SDL_UnlockTexture(frame_texture);
    }
    if (!uploaded) {
        SDL_UpdateTexture(frame_texture, nullptr, frame.pixels.data(),
                          static_cast<int>(frame.width * 4));
    }
    const float texture_upload_ms =
        performance_milliseconds(upload_start, SDL_GetPerformanceCounter());
    frame_sample.texture_upload_ms = texture_upload_ms;

    const Uint64 blit_start = SDL_GetPerformanceCounter();
    SDL_RenderClear(window_renderer);
    SDL_RenderTexture(window_renderer, frame_texture, nullptr, nullptr);
    const float texture_blit_ms =
        performance_milliseconds(blit_start, SDL_GetPerformanceCounter());
    frame_sample.texture_blit_ms = texture_blit_ms;

    // One readable foreground panel replaces the old unlabeled SDL rectangles.
    ImDrawList* hud = ImGui::GetForegroundDrawList();
    const ImVec2 panel_min(16.0f, 16.0f);
    const ImVec2 panel_max(796.0f, 232.0f);
    hud->AddRectFilled(panel_min, panel_max, IM_COL32(9, 14, 18, 218), 7.0f);
    hud->AddRect(panel_min, panel_max, IM_COL32(100, 118, 120, 185), 7.0f, 0, 1.0f);

    const ImU32 white = IM_COL32(239, 238, 225, 255);
    const ImU32 muted = IM_COL32(175, 190, 188, 255);
    const ImU32 amber = IM_COL32(226, 164, 67, 255);
    const ImU32 green = IM_COL32(91, 203, 142, 255);
    hud->AddText(ImVec2(30.0f, 26.0f), amber, "AETHER  /  TERRAIN SANDBOX");

    char progress[160];
    std::snprintf(progress, sizeof(progress), "EXCAVATED %.2f m3     SETTLED %.2f m3",
                  static_cast<double>(challenge.excavated),
                  static_cast<double>(challenge.deposited));
    hud->AddText(ImVec2(30.0f, 49.0f), white, progress);

    const float bar_width = 330.0f;
    const float cut_ratio = std::clamp(challenge.excavated / kTargetVolume, 0.0f, 1.0f);
    const float dump_ratio = std::clamp(challenge.deposited / kTargetVolume, 0.0f, 1.0f);
    hud->AddRectFilled(ImVec2(30.0f, 69.0f), ImVec2(30.0f + bar_width, 77.0f),
                       IM_COL32(43, 53, 54, 255), 3.0f);
    hud->AddRectFilled(ImVec2(30.0f, 69.0f),
                       ImVec2(30.0f + bar_width * cut_ratio, 77.0f), amber, 3.0f);
    hud->AddRectFilled(ImVec2(30.0f, 83.0f), ImVec2(30.0f + bar_width, 91.0f),
                       IM_COL32(43, 53, 54, 255), 3.0f);
    hud->AddRectFilled(ImVec2(30.0f, 83.0f),
                       ImVec2(30.0f + bar_width * dump_ratio, 91.0f), green, 3.0f);

    const char* view_text = challenge.in_vehicle()
        ? (first_person ? "VIEW: CAB / FIRST PERSON" : "VIEW: CHASE / THIRD PERSON")
        : (first_person ? "VIEW: FIRST PERSON" : "VIEW: THIRD PERSON");
    hud->AddText(ImVec2(30.0f, 103.0f), white, view_text);

    char status[180];
    if (challenge.in_vehicle() && challenge.machine && challenge.machine->valid()) {
        std::snprintf(status, sizeof(status),
            "BUCKET %3.0f%%  |  %s  |  LOOSE SOIL %u",
            static_cast<double>(100.0f * challenge.bucket_fill()),
            challenge.bucket_in_soil() ? "CUTTING EDGE IN SOIL" : "CUTTING EDGE CLEAR",
            challenge.machine->loose_soil_clump_count());
    } else {
        std::snprintf(status, sizeof(status), "%s",
            challenge.player->can_enter()
                ? "WALK TO THE CRAWLER AND PRESS E TO ENTER"
                : "ON FOOT");
    }
    hud->AddText(ImVec2(30.0f, 125.0f), muted, status);

    const char* controls = challenge.in_vehicle()
        ? "W/S DRIVE  |  A/D STEER  |  SPACE DIG  |  Q DUMP  |  C CAMERA  |  E EXIT  |  F3 DIAG"
        : "W/A/S/D MOVE  |  E ENTER CRAWLER  |  C CAMERA  |  ESC PAUSE  |  F3 DIAG";
    hud->AddText(ImVec2(30.0f, 147.0f), white, controls);

    const f32 other_render_time_ms = std::max(
        0.0f, frame_result.stats.total_time_ms - frame_result.stats.raster_time_ms -
                 frame_result.stats.cull_time_ms);
    char performance[256];
    std::snprintf(performance, sizeof(performance),
        "RENDER %.1f | RASTER %.1f | CULL %.1f | OTHER %.1f | PREP %.1f | UPLOAD %.1f | BLIT %.1f ms",
        static_cast<double>(frame_result.stats.total_time_ms),
        static_cast<double>(frame_result.stats.raster_time_ms),
        static_cast<double>(frame_result.stats.cull_time_ms),
        static_cast<double>(other_render_time_ms),
        static_cast<double>(scene_prepare_ms + scene_compose_ms),
        static_cast<double>(texture_upload_ms),
        static_cast<double>(texture_blit_ms));
    hud->AddText(ImVec2(30.0f, 168.0f), muted, performance);

    char pacing_line[192];
    std::snprintf(pacing_line, sizeof(pacing_line),
        "FRAME avg %.1f | P95 %.1f | P99 %.1f | MAX %.1f ms | >33 ms %zu | >50 ms %zu",
        static_cast<double>(pacing.average_ms()),
        static_cast<double>(pacing.percentile_ms(0.95f)),
        static_cast<double>(pacing.percentile_ms(0.99f)),
        static_cast<double>(pacing.maximum_ms()),
        pacing.frames_over_ms(33.0f), pacing.frames_over_ms(50.0f));
    hud->AddText(ImVec2(30.0f, 188.0f), muted, pacing_line);

    const auto& simulation = challenge.frame_timings;
    char simulation_line[224];
    std::snprintf(simulation_line, sizeof(simulation_line),
        "SIM %u steps | PRE %.1f | PHYS %.1f | POST %.1f | WATER %.1f | SLUMP %.1f | MESH %.1f ms",
        simulation.simulation_steps,
        static_cast<double>(simulation.pre_physics_ms),
        static_cast<double>(simulation.physics_ms),
        static_cast<double>(simulation.post_physics_ms),
        static_cast<double>(simulation.water_ms),
        static_cast<double>(simulation.slump_ms),
        static_cast<double>(simulation.mesh_refresh_ms));
    hud->AddText(ImVec2(30.0f, 208.0f), muted, simulation_line);
    frame_sample.pre_physics_ms = challenge.frame_timings.pre_physics_ms;
    frame_sample.physics_ms = challenge.frame_timings.physics_ms;
    frame_sample.post_physics_ms = challenge.frame_timings.post_physics_ms;
    frame_sample.water_ms = challenge.frame_timings.water_ms;
    frame_sample.slump_ms = challenge.frame_timings.slump_ms;
    frame_sample.mesh_refresh_ms = challenge.frame_timings.mesh_refresh_ms;
    frame_sample.terrain_chunks_rebuilt = challenge.frame_timings.terrain_chunks_rebuilt;
    frame_sample.simulation_steps = challenge.frame_timings.simulation_steps;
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
                 SDL_Renderer* renderer, bool& vsync_active,
                 std::unique_ptr<Challenge>& challenge,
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
            ImGui::TextDisabled("/ TERRAIN SANDBOX");
            ImGui::Spacing();
            ImGui::TextWrapped("A procedural world. Operate the crawler and reshape the ground.");
            ImGui::Dummy(ImVec2(0.0f, 34.0f));
            if (menu_button("BEGIN EXCAVATION", audio, ImVec2(-1.0f, 56.0f))) {
                challenge = std::make_unique<Challenge>(settings.render_width,
                                                        settings.render_height);
                // Face the excavator when the terrain sandbox opens.
                const Vec3 player = challenge->player_position();
                const Vec3 vehicle = challenge->vehicle_position();
                camera_yaw = std::atan2(vehicle.x - player.x, vehicle.z - player.z);
                screen = AppScreen::Playing;
            }
            if (menu_button("OPTIONS", audio, ImVec2(-1.0f, 48.0f))) {
                options_return = OptionsReturn::MainMenu;
                options_tab = OptionsTab::Graphics;
                screen = AppScreen::Options;
            }
            if (menu_button("QUIT", audio, ImVec2(-1.0f, 48.0f))) running = false;
            ImGui::SetCursorPosY(size.y - 48.0f);
            ImGui::TextDisabled("AETHER TERRAIN SANDBOX   |   EXCAVATION");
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
                    if (settings.vsync) {
                        vsync_active = SDL_SetRenderVSync(renderer, 1);
                    } else {
                        SDL_SetRenderVSync(renderer, 0);
                        vsync_active = false;
                    }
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
                ImGui::Spacing();
                ImGui::TextDisabled("Hydraulics (held): I/K boom, J/L stick, U/O bucket, Z/X slew.");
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
    f32 total_track_load = 0.0f;
    for (const TrackedWheelState& wheel : resting_wheels) {
        if (!wheel.in_contact) continue;
        ++contacting;
        total_track_load += wheel.normal_force_newtons;
    }
    const Vec3 resting_chassis = challenge.vehicle_position();
    const f32 resting_ground = challenge.terrain.height_at_world(
        resting_chassis.x, resting_chassis.z);
    const f32 hull_clearance = resting_chassis.y -
        CrawlerExcavatorSpec::kChassisHalfExtents.y - resting_ground;
    std::printf("      support contacts: %u / %u, track load %.0f N, hull clearance %.2f m\n",
                contacting, static_cast<u32>(resting_wheels.size()),
                total_track_load, hull_clearance);
    check(resting_wheels.size() == 10, "five support rollers exist on each track");
    check(contacting >= 6, "crawler support rollers find the terrain");
    check(total_track_load > 90000.0f,
          "track suspension carries the crawler chassis instead of leaving it on the hull");

    const Transform drive_start = challenge.physics.get_transform(challenge.excavator);
    const Vec3 drive_forward = glm::normalize(
        drive_start.rotation * Vec3(0.0f, 0.0f, 1.0f));
    // Exercise the same direct W/S track command used by the in-cab keyboard,
    // rather than the older camera-target fallback.
    challenge.set_tank_drive_input(TrackedVehicleControls{1.0f, 0.0f, 0.0f});
    for (u32 step = 0; step < 180; ++step)
        challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());
    const Vec3 drive_finish = challenge.vehicle_position();
    const f32 travel = glm::dot(drive_finish - drive_start.position, drive_forward);
    std::printf("      crawler forward travel: %.2f m, terrain track segments: %u\n",
                travel, challenge.track_segments);
    check(travel > 0.25f, "the direct W/S track command moves the crawler forward");
    check(challenge.track_segments > 0, "the two tracks deform the terrain");

    const auto report_track_contacts = [&](const char* label) {
        std::array<f32, 2> angular_velocity{};
        std::array<f32, 2> longitudinal_slip{};
        std::array<f32, 2> normal_load{};
        std::array<u32, 2> count{};
        for (const TrackedWheelState& wheel :
             challenge.machine->tracked_vehicle().wheel_states()) {
            if (!wheel.in_contact || wheel.track_side >= 2) continue;
            const usize side = wheel.track_side;
            angular_velocity[side] += wheel.angular_velocity;
            longitudinal_slip[side] += wheel.longitudinal_slip;
            normal_load[side] += wheel.normal_force_newtons;
            ++count[side];
        }
        const BodyState chassis_state = challenge.physics.get_state(challenge.excavator);
        for (usize side = 0; side < 2; ++side) {
            const f32 inverse = count[side] > 0
                ? 1.0f / static_cast<f32>(count[side]) : 0.0f;
            std::printf("      %s %s track: omega %.2f rad/s, slip %.2f, load %.0f N (%u contacts)\n",
                        label, side == 0 ? "left" : "right",
                        angular_velocity[side] * inverse,
                        longitudinal_slip[side] * inverse,
                        normal_load[side], count[side]);
        }
        std::printf("      %s chassis yaw rate: %.2f rad/s\n",
                    label, chassis_state.angular_velocity.y);
    };
    report_track_contacts("forward");

    // Verify the actual A/D differential command turns both ways at a usable rate.
    const auto signed_pivot_yaw = [&](f32 steering) {
        Vec3 previous = glm::normalize(
            challenge.physics.get_transform(challenge.excavator).rotation *
            Vec3(0.0f, 0.0f, 1.0f));
        f32 accumulated = 0.0f;
        challenge.set_tank_drive_input(TrackedVehicleControls{0.0f, steering, 0.0f});
        for (u32 step = 0; step < 120; ++step) {
            challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());
            const Vec3 current = glm::normalize(
                challenge.physics.get_transform(challenge.excavator).rotation *
                Vec3(0.0f, 0.0f, 1.0f));
            accumulated += std::atan2(
                glm::dot(glm::cross(previous, current), Vec3(0.0f, 1.0f, 0.0f)),
                std::clamp(glm::dot(previous, current), -1.0f, 1.0f));
            previous = current;
        }
        return accumulated;
    };
    challenge.set_tank_drive_input(TrackedVehicleControls{0.0f, 0.0f, 1.0f});
    for (u32 step = 0; step < 90; ++step)
        challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());
    const f32 right_pivot = signed_pivot_yaw(0.65f);
    report_track_contacts("D pivot");
    std::printf("      D pivot yaw %.3f rad ", right_pivot);
    check(right_pivot < -0.20f && right_pivot > -2.8f,
          "D counter-rotates tracks and turns the crawler to driver-right");
    challenge.set_tank_drive_input(TrackedVehicleControls{0.0f, 0.0f, 1.0f});
    for (u32 step = 0; step < 90; ++step)
        challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());
    const f32 left_pivot = signed_pivot_yaw(-0.65f);
    report_track_contacts("A pivot");
    std::printf("A pivot yaw %.3f rad ", left_pivot);
    check(left_pivot > 0.20f && left_pivot < 2.8f,
          "A counter-rotates tracks and turns the crawler to driver-left");

    // S must select Jolt's reverse gear, not merely reduce forward throttle.
    const Transform reverse_start = challenge.physics.get_transform(challenge.excavator);
    const Vec3 reverse_heading = glm::normalize(
        reverse_start.rotation * Vec3(0.0f, 0.0f, 1.0f));
    challenge.set_tank_drive_input(TrackedVehicleControls{-1.0f, 0.0f, 0.0f});
    for (u32 step = 0; step < 180; ++step)
        challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());
    const f32 reverse_travel = glm::dot(
        challenge.vehicle_position() - reverse_start.position, reverse_heading);
    std::printf("      crawler reverse travel: %.2f m\n", reverse_travel);
    check(reverse_travel < -0.15f,
          "the direct S track command selects reverse and moves the crawler backward");

    // Keep the chassis parked while the hydraulic actuators are measured.
    challenge.set_tank_drive_input(TrackedVehicleControls{0.0f, 0.0f, 0.25f});
    ExcavatorHydraulicControls arm;
    arm.boom = 0.65f;
    arm.swing = 0.55f;
    challenge.set_arm_controls(arm);
    const f32 boom_before = challenge.machine->boom_angle();
    const f32 swing_before = challenge.machine->swing_angle();
    for (u32 step = 0; step < 180; ++step)
        challenge.update(Vec3(0.0f), view, challenge.physics.fixed_timestep());
    challenge.clear_tank_drive_input();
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
                    static_cast<unsigned>(challenge.terrain.chunk_count() *
                        challenge.terrain.settings().chunk_resolution *
                        challenge.terrain.settings().chunk_resolution));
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

    SDL_Window* window = SDL_CreateWindow("AETHER: TERRAIN SANDBOX", settings.width, settings.height,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, nullptr) : nullptr;
    if (window == nullptr || renderer == nullptr) {
        std::fprintf(stderr, "SDL window/renderer failed: %s\n", SDL_GetError());
        if (renderer != nullptr) SDL_DestroyRenderer(renderer);
        if (window != nullptr) SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    bool vsync_active = settings.vsync && SDL_SetRenderVSync(renderer, 1);
    if (!settings.vsync) SDL_SetRenderVSync(renderer, 0);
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
    FramePacingStats frame_pacing;
    Uint64 previous = SDL_GetPerformanceCounter();

    while (running) {
        const Uint64 frame_start = SDL_GetPerformanceCounter();
        DiagnosticFrameSample frame_sample;
        bool settings_changed = false;
        const Uint64 event_start = SDL_GetPerformanceCounter();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
                continue;
            }
            if (event.type == SDL_EVENT_MOUSE_MOTION && screen == AppScreen::Playing &&
                !frame_pacing.overlay_visible) {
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
            if (challenge != nullptr && key == SDL_SCANCODE_F3) {
                frame_pacing.overlay_visible = !frame_pacing.overlay_visible;
                continue;
            }
            if (challenge != nullptr && key == SDL_SCANCODE_F4) {
                frame_pacing.console_logging = !frame_pacing.console_logging;
                std::printf("[AETHER_DIAG] console summaries %s\n",
                            frame_pacing.console_logging ? "ON" : "OFF");
                std::fflush(stdout);
                continue;
            }
            if (challenge != nullptr && key == SDL_SCANCODE_F5) {
                frame_pacing.print_report(*challenge, renderer, settings, vsync_active,
                                          "F5_hotkey");
                continue;
            }
            // The diagnostics text field owns keyboard input while open. Do not
            // let typed command characters reach gameplay actions.
            if (frame_pacing.overlay_visible) continue;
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
                if (key == settings.interact) {
                    const bool was_in_vehicle = challenge->in_vehicle();
                    challenge->player->interact();
                    // Driving is camera-relative. The on-foot camera starts by
                    // looking at the excavator from its side, so carry that yaw
                    // into the cab would make W initially request a sideways turn.
                    // Align the view with the chassis only on entry; after that
                    // mouse look can deliberately steer the machine.
                    if (!was_in_vehicle && challenge->in_vehicle()) {
                        const Transform chassis = challenge->physics.get_transform(
                            challenge->excavator);
                        const Vec3 forward =
                            chassis.rotation * Vec3(0.0f, 0.0f, 1.0f);
                        camera_yaw = std::atan2(forward.x, forward.z);
                        camera_pitch = -0.08f;
                    }
                }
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

        frame_sample.event_ms =
            performance_milliseconds(event_start, SDL_GetPerformanceCounter());
        const Uint64 now = SDL_GetPerformanceCounter();
        const float dt = static_cast<float>(
            std::min(performance_seconds(previous, now), 0.05));
        previous = now;
        if (challenge != nullptr) challenge->reset_frame_timings();
        const Uint64 game_update_start = SDL_GetPerformanceCounter();
        if (screen == AppScreen::Playing && challenge != nullptr) {
            const bool* keys = SDL_GetKeyboardState(nullptr);
            const bool controls_enabled = !frame_pacing.overlay_visible;
            ExcavatorHydraulicControls arm;
            arm.boom = controls_enabled
                ? (keys[SDL_SCANCODE_I] ? 1.0f : 0.0f) -
                      (keys[SDL_SCANCODE_K] ? 1.0f : 0.0f) : 0.0f;
            arm.stick = controls_enabled
                ? (keys[SDL_SCANCODE_J] ? 1.0f : 0.0f) -
                      (keys[SDL_SCANCODE_L] ? 1.0f : 0.0f) : 0.0f;
            arm.bucket = controls_enabled
                ? (keys[SDL_SCANCODE_O] ? 1.0f : 0.0f) -
                      (keys[SDL_SCANCODE_U] ? 1.0f : 0.0f) : 0.0f;
            arm.swing = controls_enabled
                ? (keys[SDL_SCANCODE_X] ? 1.0f : 0.0f) -
                      (keys[SDL_SCANCODE_Z] ? 1.0f : 0.0f) : 0.0f;
            challenge->set_arm_controls(arm);
            MoveInput input;
            input.lateral = controls_enabled
                ? (keys[settings.right] ? 1.0f : 0.0f) -
                      (keys[settings.left] ? 1.0f : 0.0f) : 0.0f;
            input.forward = controls_enabled
                ? (keys[settings.forward] ? 1.0f : 0.0f) -
                      (keys[settings.backward] ? 1.0f : 0.0f) : 0.0f;
            ViewAngles view;
            view.yaw = camera_yaw;
            view.pitch = camera_pitch;
            // The same world direction drives the player on foot and the
            // excavator; the vehicle converts it to steering against its own
            // heading, so it no longer only works while facing world -Z.
            const Vec3 desired_velocity = input.to_world(view);
            if (challenge->in_vehicle()) {
                TrackedVehicleControls tracks;
                tracks.throttle = (keys[settings.forward] ? 1.0f : 0.0f) -
                                  (keys[settings.backward] ? 1.0f : 0.0f);
                tracks.steering = (keys[settings.right] ? 1.0f : 0.0f) -
                                  (keys[settings.left] ? 1.0f : 0.0f);
                if (tracks.throttle < -0.02f) tracks.steering = -tracks.steering;
                if (std::abs(tracks.throttle) < 0.02f &&
                    std::abs(tracks.steering) < 0.02f) tracks.brake = 0.25f;
                challenge->set_tank_drive_input(tracks);
            } else {
                challenge->clear_tank_drive_input();
            }
            accumulator += dt;
            u32 simulation_steps = 0;
            while (accumulator >= challenge->physics.fixed_timestep() && simulation_steps < 4) {
                challenge->update(desired_velocity, view, challenge->physics.fixed_timestep());
                accumulator -= challenge->physics.fixed_timestep();
                ++simulation_steps;
            }
            challenge->frame_timings.simulation_steps = simulation_steps;
            if (simulation_steps == 4 && accumulator >= challenge->physics.fixed_timestep()) {
                ++frame_pacing.simulation_catchup_overruns;
                frame_pacing.dropped_simulation_seconds += accumulator;
                accumulator = 0.0f;
            }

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

        frame_sample.game_update_ms =
            performance_milliseconds(game_update_start, SDL_GetPerformanceCounter());
        if (challenge != nullptr) {
            frame_sample.pre_physics_ms = challenge->frame_timings.pre_physics_ms;
            frame_sample.physics_ms = challenge->frame_timings.physics_ms;
            frame_sample.post_physics_ms = challenge->frame_timings.post_physics_ms;
            frame_sample.water_ms = challenge->frame_timings.water_ms;
            frame_sample.slump_ms = challenge->frame_timings.slump_ms;
            frame_sample.mesh_refresh_ms = challenge->frame_timings.mesh_refresh_ms;
            frame_sample.terrain_chunks_rebuilt = challenge->frame_timings.terrain_chunks_rebuilt;
            frame_sample.simulation_steps = challenge->frame_timings.simulation_steps;
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (challenge != nullptr && (screen == AppScreen::Playing || screen == AppScreen::Paused ||
                                     (screen == AppScreen::Options && options_return == OptionsReturn::Paused))) {
            render_challenge_frame(renderer, frame_texture, *challenge, camera_yaw, camera_pitch,
                                   first_person, settings.field_of_view, frame_pacing,
                                   frame_sample);
        } else {
            SDL_SetRenderDrawColor(renderer, 5, 12, 18, 255);
            SDL_RenderClear(renderer);
            // Restrained menu backdrop accents use the terrain tool's warm accent.
            SDL_SetRenderDrawColor(renderer, 210, 121, 47, 255);
            SDL_RenderLine(renderer, 0.0f, static_cast<float>(settings.height) - 5.0f,
                           static_cast<float>(settings.width), static_cast<float>(settings.height) - 5.0f);
        }

        const Uint64 ui_start = SDL_GetPerformanceCounter();
        settings_changed |= draw_app_ui(screen, options_return, options_tab, settings, audio,
                                        window, renderer, vsync_active, challenge,
                                        pending_rebind, running, camera_yaw, camera_pitch);
        if (challenge != nullptr &&
            (screen == AppScreen::Playing || screen == AppScreen::Paused ||
             (screen == AppScreen::Options && options_return == OptionsReturn::Paused))) {
            draw_diagnostics_window(frame_pacing, *challenge, renderer, settings, vsync_active);
        }
        if (settings_changed) save_player_settings(settings_path, settings);
        audio.set_gains(settings.master_volume, settings.music_volume, settings.effects_volume);

        const bool should_capture_mouse =
            screen == AppScreen::Playing && !frame_pacing.overlay_visible;
        if (should_capture_mouse != mouse_captured) {
            SDL_SetWindowRelativeMouseMode(window, should_capture_mouse);
            mouse_captured = should_capture_mouse;
        }

        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        frame_sample.ui_ms =
            performance_milliseconds(ui_start, SDL_GetPerformanceCounter());
        const Uint64 present_start = SDL_GetPerformanceCounter();
        SDL_RenderPresent(renderer);
        frame_sample.present_ms =
            performance_milliseconds(present_start, SDL_GetPerformanceCounter());
        // VSync already blocks until presentation. An additional millisecond
        // sleep after it adds avoidable frame latency; retain the yield only
        // when presentation is not synchronized.
        if (!vsync_active) SDL_Delay(1);
        frame_sample.frame_ms =
            performance_milliseconds(frame_start, SDL_GetPerformanceCounter());
        frame_pacing.record(frame_sample);

        if (frame_pacing.console_logging) {
            frame_pacing.console_elapsed_seconds += frame_sample.frame_ms * 0.001f;
            if (frame_pacing.console_elapsed_seconds >= 2.0f) {
                frame_pacing.print_compact();
                frame_pacing.console_elapsed_seconds = 0.0f;
            }
        }
        if (frame_pacing.capture_active) {
            frame_pacing.capture_elapsed_seconds += frame_sample.frame_ms * 0.001f;
            if (frame_pacing.capture_elapsed_seconds >= frame_pacing.capture_duration_seconds) {
                frame_pacing.capture_active = false;
                if (challenge != nullptr) {
                    frame_pacing.print_report(*challenge, renderer, settings, vsync_active,
                                              "timed_capture_complete");
                } else {
                    std::printf("[AETHER_DIAG] capture cancelled: gameplay session ended\n");
                    std::fflush(stdout);
                }
            }
        }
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
