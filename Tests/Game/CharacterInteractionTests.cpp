#include <Aether/Game/Character/PlayerVehicleInteraction.h>

#include <catch2/catch_test_macros.hpp>

using namespace aether;
using namespace aether::game;

TEST_CASE("Player enters nearby excavator, suspends walking, then exits beside it",
          "[game][character][vehicle]") {
    PhysicsWorldSettings world_settings;
    world_settings.gravity = Vec3(0.0f, -9.81f, 0.0f);
    PhysicsWorld physics(world_settings);

    BodyDefinition ground;
    ground.debug_name = "interaction_test_ground";
    ground.motion = BodyMotion::Static;
    ground.layer = CollisionLayer::Static;
    ground.transform.position = Vec3(0.0f, -0.5f, 0.0f);
    ground.shape = CollisionShapeDescription::make_box(Vec3(20.0f, 0.5f, 20.0f));
    REQUIRE(physics.create_body(ground) != kInvalidBodyId);

    BodyDefinition excavator;
    excavator.debug_name = "interaction_test_excavator";
    excavator.motion = BodyMotion::Static;
    excavator.layer = CollisionLayer::Vehicle;
    excavator.transform.position = Vec3(2.0f, 0.7f, 0.0f);
    excavator.shape = CollisionShapeDescription::make_box(Vec3(1.0f, 0.7f, 1.6f));
    const BodyId vehicle = physics.create_body(excavator);
    REQUIRE(vehicle != kInvalidBodyId);

    CharacterDefinition definition;
    definition.position = Vec3(0.0f, 0.95f, 0.0f);
    PlayerVehicleInteraction interaction(physics, definition, vehicle);
    REQUIRE(interaction.valid());
    CHECK(interaction.can_enter());
    REQUIRE(interaction.interact());
    CHECK(interaction.mode() == PlayerControlMode::Vehicle);
    CHECK_FALSE(interaction.move_on_foot(Vec3(3.0f, 0.0f, 0.0f), 1.0f / 60.0f));

    REQUIRE(interaction.interact());
    CHECK(interaction.mode() == PlayerControlMode::OnFoot);
    CHECK(glm::distance(interaction.character_state().position,
                        physics.get_transform(vehicle).position) > 1.5f);
    CHECK_FALSE(interaction.can_enter());
}
