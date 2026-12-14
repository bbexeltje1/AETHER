# AETHER test suite.
include(CTest)
set(AETHER_TEST_OUTPUT_DIR ${CMAKE_BINARY_DIR}/bin/tests)
function(aether_add_test_suite name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE AetherEngine Catch2::Catch2WithMain)
    target_compile_definitions(${name} PRIVATE
        AETHER_TEST_CONFIG_PATH="${PROJECT_SOURCE_DIR}/Assets/Config/Aether.World.json")
    aether_apply_common_options(${name})
    set_target_properties(${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${AETHER_TEST_OUTPUT_DIR}
        RUNTIME_OUTPUT_DIRECTORY_DEBUG ${AETHER_TEST_OUTPUT_DIR}
        RUNTIME_OUTPUT_DIRECTORY_RELEASE ${AETHER_TEST_OUTPUT_DIR}
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${AETHER_TEST_OUTPUT_DIR})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

aether_add_test_suite(AetherTests_Core
    Unit/Core/LogTests.cpp Unit/Core/TimeTests.cpp Unit/Core/ConfigTests.cpp
    Unit/Core/MathTests.cpp Unit/Core/ControlsTests.cpp Unit/Core/WorldPositionTests.cpp
    Unit/Core/CelestialMathTests.cpp Unit/Core/LocalFrameTests.cpp
    Unit/Core/CelestialSystemTests.cpp Unit/Core/CelestialCameraTests.cpp
    Unit/Core/NoiseTests.cpp Unit/Core/JobSystemTests.cpp Unit/Core/PlanetTerrainTests.cpp
    Unit/Core/PlanetTerrainBiomeTests.cpp Unit/Core/ChunkKeyTests.cpp
    Unit/Core/ChunkRequestQueueTests.cpp Unit/Core/PlanetPatchTests.cpp
    Unit/Core/PlanetStreamerTests.cpp Unit/Core/PlanetLodSelectorTests.cpp
    Unit/Core/PlanetPatchCacheTests.cpp
    Unit/Core/PlanetSurfaceContactTests.cpp
    Unit/Core/PlanetAtmosphereTests.cpp
    Unit/Core/PlanetCollisionFieldTests.cpp
    Unit/Core/PlanetWalkerTests.cpp
    Unit/Core/PlanetWalkerCameraTests.cpp
    Unit/Core/PlanetWalkerRigTests.cpp
    Unit/Core/PlanetLanderTests.cpp
    Unit/Core/PlanetGravityTests.cpp)
aether_add_test_suite(AetherTests_Assets
    Assets/MeshBuilderTests.cpp Assets/ProceduralGeometryTests.cpp
    Assets/CollisionShapeTests.cpp Assets/ValidationTests.cpp)
aether_add_test_suite(AetherTests_Physics
    Physics/PhysicsWorldTests.cpp Physics/PhysicsInteractionTests.cpp
    Physics/VehicleHandlingTests.cpp Physics/TrackedVehicleTests.cpp)
target_link_libraries(AetherTests_Physics PRIVATE AetherGameWorld)
target_include_directories(AetherTests_Physics PRIVATE ${PROJECT_SOURCE_DIR}/Game/World/Include)
aether_add_test_suite(AetherTests_Game
    Game/ElectricalTests.cpp Game/WorldSimulationTests.cpp Game/TerrainTests.cpp
    Game/SoilPhysicsTests.cpp Game/ScmSoilTests.cpp Game/OutpostTests.cpp
    Game/OutpostColliderTests.cpp Game/CharacterInteractionTests.cpp
    Game/DozerBladeTests.cpp Game/CrawlerExcavatorTests.cpp)
target_link_libraries(AetherTests_Game PRIVATE AetherGameWorld)
aether_add_test_suite(AetherTests_Renderer Renderer/RendererTests.cpp
    Renderer/PlanetaryProjectionTests.cpp)
set_tests_properties(AetherTests_Physics PROPERTIES TIMEOUT 300)
