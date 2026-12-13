#include <Aether/Game/Character/CharacterCamera.h>
#include <Aether/Game/Character/CharacterRig.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace aether;
using namespace aether::game;
using namespace aether::render;

TEST_CASE("Procedural character rig keeps articulated body visible in first person", "[game][character][animation]") {
    SceneRenderer scene;
    RenderSettings settings;
    settings.width = 32;
    settings.height = 32;
    std::string error;
    REQUIRE(scene.initialize(settings, &error));

    CharacterRig rig;
    REQUIRE(rig.initialize(scene));
    PhysicsWorld physics;
    CharacterState state;
    state.position = Vec3(0.0f, 0.9f, 0.0f);
    state.grounded = true;
    state.velocity = Vec3(2.0f, 0.0f, 0.0f);
    rig.update(physics, state, 0.0f, -0.2f, 1.0f / 60.0f);

    std::vector<SceneInstance> first_person;
    first_person.reserve(CharacterRig::kPartCount);
    rig.append_instances(first_person, true);
    CHECK(first_person.size() == CharacterRig::kPartCount);
    CHECK_FALSE(first_person[2].visible);
    CHECK(first_person[2].casts_shadow);
    CHECK(std::all_of(first_person.begin(), first_person.end(), [](const SceneInstance& instance) {
        return instance.mesh != kInvalidMesh && instance.transform.is_finite_transform() &&
               instance.casts_shadow;
    }));
    CharacterCamera first_person_camera;
    const CameraParams body_camera = first_person_camera.update(
        physics, state.position, CharacterCameraMode::FirstPerson, 0.0f, -1.2f,
        1.0f / 60.0f, 70.0f);
    std::vector<TerrainDraw> no_terrain;
    AtmosphereSettings atmosphere;
    std::vector<SceneInstance> no_body;
    scene.render_frame(body_camera, no_body, no_terrain, atmosphere, 0.0f, 0.8f);
    const std::vector<u8> sky_pixels = scene.device().framebuffer().pixels;
    const FrameResult frame = scene.render_frame(body_camera, first_person, no_terrain,
                                                  atmosphere, 0.0f, 0.8f);
    CHECK(frame.stats.triangles_submitted > 0);
    CHECK(frame.stats.pixels_shaded > 0);
    const std::vector<u8>& body_pixels = scene.device().framebuffer().pixels;
    usize changed_pixels = 0;
    for (usize i = 0; i < sky_pixels.size(); ++i)
        if (sky_pixels[i] != body_pixels[i]) ++changed_pixels;
    CHECK(changed_pixels > 8);

    std::vector<SceneInstance> third_person;
    third_person.reserve(CharacterRig::kPartCount);
    rig.append_instances(third_person, false);
    CHECK(third_person.size() == CharacterRig::kPartCount);
    CHECK(std::all_of(third_person.begin(), third_person.end(), [](const SceneInstance& instance) {
        return instance.visible && instance.casts_shadow;
    }));
    CharacterCamera third_person_camera;
    const CameraParams orbit = third_person_camera.update(
        physics, state.position, CharacterCameraMode::ThirdPerson, 0.0f, 0.0f,
        1.0f / 60.0f, 70.0f);
    scene.render_frame(orbit, no_body, no_terrain, atmosphere, 0.0f, 0.8f);
    const std::vector<u8> orbit_sky_pixels = scene.device().framebuffer().pixels;
    const FrameResult third_frame = scene.render_frame(
        orbit, third_person, no_terrain, atmosphere, 0.0f, 0.8f);
    CHECK(third_frame.stats.triangles_submitted > 0);
    const std::vector<u8>& orbit_body_pixels = scene.device().framebuffer().pixels;
    changed_pixels = 0;
    for (usize i = 0; i < orbit_sky_pixels.size(); ++i)
        if (orbit_sky_pixels[i] != orbit_body_pixels[i]) ++changed_pixels;
    CHECK(changed_pixels > 8);
    scene.shutdown();
}

TEST_CASE("Character rig animation responds to locomotion, look direction, and airborne state", "[game][character][animation]") {
    PhysicsWorld physics;
    SceneRenderer scene;
    RenderSettings settings;
    settings.width = 32;
    settings.height = 32;
    std::string error;
    REQUIRE(scene.initialize(settings, &error));
    CharacterRig rig;
    REQUIRE(rig.initialize(scene));

    CharacterState state;
    state.position = Vec3(0.0f, 0.9f, 0.0f);
    state.grounded = true;
    rig.update(physics, state, 0.0f, 0.0f, 1.0f / 60.0f);
    std::vector<SceneInstance> still;
    rig.append_instances(still, false);

    state.velocity = Vec3(2.0f, 0.0f, 0.0f);
    rig.update(physics, state, 0.0f, 0.0f, 0.1f);
    std::vector<SceneInstance> walking;
    rig.append_instances(walking, false);
    CHECK(glm::length(walking[3].transform.position - still[3].transform.position) > 0.05f);

    state.velocity = Vec3(0.0f);
    state.grounded = false;
    rig.update(physics, state, 1.0f, 0.4f, 1.0f / 60.0f);
    std::vector<SceneInstance> airborne;
    rig.append_instances(airborne, false);
    const Vec3 still_head_forward = still[2].transform.rotation * Vec3(0.0f, 0.0f, 1.0f);
    const Vec3 looking_head_forward = airborne[2].transform.rotation * Vec3(0.0f, 0.0f, 1.0f);
    CHECK(glm::dot(still_head_forward, looking_head_forward) < 0.95f);
    CHECK(airborne[11].transform.position.y > still[11].transform.position.y + 0.05f);
    scene.shutdown();
}

TEST_CASE("Character rig places boots on sloped ground and raises them in air", "[game][character][animation]") {
    PhysicsWorld physics;
    BodyDefinition ramp;
    ramp.debug_name = "character_foot_ik_ramp";
    ramp.motion = BodyMotion::Static;
    ramp.layer = CollisionLayer::Static;
    ramp.transform.position = Vec3(0.0f, -0.2f, 0.0f);
    ramp.transform.rotation = glm::angleAxis(0.2f, Vec3(0.0f, 0.0f, 1.0f));
    ramp.shape = CollisionShapeDescription::make_box(Vec3(5.0f, 0.2f, 5.0f));
    REQUIRE(physics.create_body(ramp) != kInvalidBodyId);

    SceneRenderer scene;
    RenderSettings settings;
    settings.width = 32;
    settings.height = 32;
    std::string error;
    REQUIRE(scene.initialize(settings, &error));
    CharacterRig rig;
    REQUIRE(rig.initialize(scene));

    CharacterState state;
    state.position = Vec3(0.0f, 1.3f, 0.0f);
    state.grounded = true;
    rig.update(physics, state, 0.0f, 0.0f, 1.0f / 60.0f);
    std::vector<SceneInstance> boots;
    rig.append_instances(boots, false);
    REQUIRE(boots.size() == CharacterRig::kPartCount);
    for (usize index : {usize{11}, usize{12}}) {
        const Vec3 boot_center = boots[index].transform.position;
        const Ray ground_ray{boot_center + Vec3(0.0f, 0.5f, 0.0f), Vec3(0.0f, -1.0f, 0.0f)};
        const RaycastHit ground = physics.raycast_all(ground_ray, 1.0f);
        REQUIRE(ground.hit);
        const Vec3 boot_up = boots[index].transform.rotation * Vec3(0.0f, 1.0f, 0.0f);
        CHECK(glm::dot(glm::normalize(boot_up), glm::normalize(ground.normal)) > 0.98f);
        CHECK(boot_center.y < 0.3f);
    }

    state.grounded = false;
    rig.update(physics, state, 0.0f, 0.0f, 1.0f / 60.0f);
    boots.clear();
    rig.append_instances(boots, false);
    CHECK(boots[11].transform.position.y > 0.35f);
    CHECK(boots[12].transform.position.y > 0.35f);
    scene.shutdown();
}

TEST_CASE("Character rig sanitizes non-finite animation inputs",
          "[game][character][animation]") {
    PhysicsWorld physics;
    SceneRenderer scene;
    RenderSettings settings;
    settings.width = 32;
    settings.height = 32;
    std::string error;
    REQUIRE(scene.initialize(settings, &error));
    CharacterRig rig;
    REQUIRE(rig.initialize(scene));
    CharacterState state;
    state.position = Vec3(1.0f, 0.9f, -2.0f);
    state.velocity = Vec3(std::numeric_limits<f32>::quiet_NaN(), 0.0f, 0.0f);
    state.grounded = true;
    rig.update(physics, state, std::numeric_limits<f32>::quiet_NaN(),
               std::numeric_limits<f32>::infinity(),
               std::numeric_limits<f32>::quiet_NaN());
    std::vector<SceneInstance> instances;
    rig.append_instances(instances, false);
    REQUIRE(instances.size() == CharacterRig::kPartCount);
    CHECK(std::all_of(instances.begin(), instances.end(), [](const SceneInstance& instance) {
        return instance.transform.is_finite_transform();
    }));

    state.position = Vec3(std::numeric_limits<f32>::infinity(), 0.9f, -2.0f);
    state.velocity = Vec3(0.0f);
    rig.update(physics, state, 0.0f, 0.0f, 1.0f / 60.0f);
    std::vector<SceneInstance> after_invalid_position;
    rig.append_instances(after_invalid_position, false);
    REQUIRE(after_invalid_position.size() == instances.size());
    for (usize i = 0; i < instances.size(); ++i)
        CHECK(glm::length(after_invalid_position[i].transform.position -
                          instances[i].transform.position) == Catch::Approx(0.0f));
    scene.shutdown();
}

TEST_CASE("Character camera sanitizes non-finite inputs", "[game][character][camera]") {
    PhysicsWorld physics;
    CharacterCamera camera;
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const CameraParams safe = camera.update(physics, Vec3(1.0f, 2.0f, 3.0f),
        CharacterCameraMode::FirstPerson, nan, nan, nan, nan);
    CHECK(is_finite(safe.position));
    CHECK(is_finite(safe.target));
    CHECK(std::isfinite(safe.vertical_fov_degrees));
    CHECK(safe.vertical_fov_degrees == Catch::Approx(70.0f));

    const CameraParams invalid_actor = camera.update(physics, Vec3(nan),
        CharacterCameraMode::ThirdPerson, 0.0f, 0.0f, 1.0f / 60.0f, 70.0f);
    CHECK(is_finite(invalid_actor.position));
    CHECK(is_finite(invalid_actor.target));
}

TEST_CASE("Character camera resets chase smoothing across view-mode changes", "[game][character][camera]") {
    PhysicsWorld physics;
    CharacterCamera camera;
    const Vec3 actor(0.0f, 0.9f, 0.0f);
    const CameraParams third_before = camera.update(physics, actor,
        CharacterCameraMode::ThirdPerson, 0.0f, 0.0f, 1.0f / 60.0f, 70.0f);
    CHECK(third_before.position.z < -5.0f);
    const CameraParams first = camera.update(physics, actor,
        CharacterCameraMode::FirstPerson, 0.0f, 0.0f, 1.0f / 60.0f, 70.0f);
    CHECK(first.position.z > -0.3f);
    const CameraParams third_after = camera.update(physics, actor,
        CharacterCameraMode::ThirdPerson, 0.0f, 0.0f, 1.0f / 60.0f, 70.0f);
    CHECK(third_after.position.z < -5.0f);
}

TEST_CASE("Character camera snaps its chase target after an actor teleport",
          "[game][character][camera]") {
    PhysicsWorld physics;
    CharacterCamera camera;
    const CameraParams before = camera.update(physics, Vec3(0.0f, 0.9f, 0.0f),
        CharacterCameraMode::ThirdPerson, 0.0f, 0.0f, 1.0f / 60.0f, 70.0f);
    CHECK(before.position.x == Catch::Approx(0.0f));
    const CameraParams ordinary_follow = camera.update(physics, Vec3(0.5f, 0.9f, 0.0f),
        CharacterCameraMode::ThirdPerson, 0.0f, 0.0f, 1.0f / 60.0f, 70.0f);
    CHECK(ordinary_follow.position.x > 0.0f);
    CHECK(ordinary_follow.position.x < 0.5f);
    const CameraParams after = camera.update(physics, Vec3(50.0f, 0.9f, 0.0f),
        CharacterCameraMode::ThirdPerson, 0.0f, 0.0f, 1.0f / 60.0f, 70.0f);
    CHECK(after.position.x == Catch::Approx(50.0f));
}

TEST_CASE("Unified character camera pulls a third-person orbit in before walls", "[game][character][camera]") {
    PhysicsWorld physics;
    BodyDefinition wall;
    wall.debug_name = "camera_test_wall";
    wall.motion = BodyMotion::Static;
    wall.layer = CollisionLayer::Static;
    wall.transform.position = Vec3(0.0f, 1.4f, -2.0f);
    wall.shape = CollisionShapeDescription::make_box(Vec3(2.0f, 2.0f, 0.2f));
    REQUIRE(physics.create_body(wall) != kInvalidBodyId);

    CharacterCamera camera;
    const CameraParams third = camera.update(physics, Vec3(0.0f, 0.9f, 0.0f),
        CharacterCameraMode::ThirdPerson, 0.0f, 0.0f, 1.0f / 60.0f, 70.0f);
    CHECK(third.position.z > -2.5f);
    const CameraParams first = camera.update(physics, Vec3(0.0f, 0.9f, 0.0f),
        CharacterCameraMode::FirstPerson, 0.0f, -0.2f, 1.0f / 60.0f, 70.0f);
    CHECK(first.position.y > 1.5f);
}
