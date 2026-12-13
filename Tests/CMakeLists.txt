# AETHER test suite.
#
# One executable per domain, registered with CTest. Every test asserts real
# implemented behaviour (see Docs/TESTING.md); there are no placeholder cases.
#
# Run everything:   ctest --test-dir build/ci --output-on-failure
# Run one suite:    ./build/ci/bin/tests/AetherTests_Physics "[physics]"

include(CTest)

# Keep every test binary in one flat directory so ctest works identically with
# single-config (Ninja) and multi-config (Visual Studio) generators.
set(AETHER_TEST_OUTPUT_DIR ${CMAKE_BINARY_DIR}/bin/tests)

function(aether_add_test_suite name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE AetherEngine Catch2::Catch2WithMain)
    # Tests need the authoritative runtime configuration, not a copy of it.
    target_compile_definitions(${name} PRIVATE
        AETHER_TEST_CONFIG_PATH="${PROJECT_SOURCE_DIR}/Assets/Config/Aether.World.json"
    )
    aether_apply_common_options(${name})
    set_target_properties(${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${AETHER_TEST_OUTPUT_DIR}
        RUNTIME_OUTPUT_DIRECTORY_DEBUG ${AETHER_TEST_OUTPUT_DIR}
        RUNTIME_OUTPUT_DIRECTORY_RELEASE ${AETHER_TEST_OUTPUT_DIR}
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${AETHER_TEST_OUTPUT_DIR}
    )
    add_test(NAME ${name} COMMAND ${name})
endfunction()

# ---------------------------------------------------------------------------
# Core: logging, timing, config, math, transforms
# ---------------------------------------------------------------------------
aether_add_test_suite(AetherTests_Core
    Unit/Core/LogTests.cpp
    Unit/Core/TimeTests.cpp
    Unit/Core/ConfigTests.cpp
    Unit/Core/MathTests.cpp
    Unit/Core/ControlsTests.cpp
    Unit/Core/WorldPositionTests.cpp
    Unit/Core/NoiseTests.cpp
    Unit/Core/JobSystemTests.cpp
    Unit/Core/PlanetTerrainTests.cpp
    Unit/Core/PlanetTerrainBiomeTests.cpp
    Unit/Core/ChunkKeyTests.cpp
    Unit/Core/ChunkRequestQueueTests.cpp
    Unit/Core/PlanetPatchTests.cpp
    Unit/Core/PlanetStreamerTests.cpp
    Unit/Core/PlanetLodSelectorTests.cpp
    Unit/Core/PlanetPatchCacheTests.cpp
)

# ---------------------------------------------------------------------------
# Assets: MeshBuilder, procedural generators, collision descriptions, validation
# ---------------------------------------------------------------------------
aether_add_test_suite(AetherTests_Assets
    Assets/MeshBuilderTests.cpp
    Assets/ProceduralGeometryTests.cpp
    Assets/CollisionShapeTests.cpp
    Assets/ValidationTests.cpp
)

# ---------------------------------------------------------------------------
# Physics: Jolt integration -- gravity, collisions, queries, sleep, interaction
# ---------------------------------------------------------------------------
aether_add_test_suite(AetherTests_Physics
    Physics/PhysicsWorldTests.cpp
    Physics/PhysicsInteractionTests.cpp
    Physics/VehicleHandlingTests.cpp
    Physics/TrackedVehicleTests.cpp
)
# The excavator spec lives in the game layer, and the handling tests drive the
# same machine the game spawns - so the fixture cannot drift from the game's
# mass, extents, suspension geometry or torque.
target_link_libraries(AetherTests_Physics PRIVATE AetherGameWorld)
target_include_directories(AetherTests_Physics PRIVATE
    ${PROJECT_SOURCE_DIR}/Game/World/Include)

# ---------------------------------------------------------------------------
# Game: gameplay systems that ship with AETHER: OUTPOST
#   ElectricalNetwork -- power graph, cable interaction, batteries, brownouts
#   WorldSimulation   -- time of day, weather, wind, solar efficiency
#   Terrain           -- chunked heightfield, deformation, materials, saves
# ---------------------------------------------------------------------------
aether_add_test_suite(AetherTests_Game
    Game/ElectricalTests.cpp
    Game/WorldSimulationTests.cpp
    Game/TerrainTests.cpp
    Game/SoilPhysicsTests.cpp
    Game/OutpostTests.cpp
    Game/OutpostColliderTests.cpp
    Game/CharacterInteractionTests.cpp
    Game/DozerBladeTests.cpp
    Game/CrawlerExcavatorTests.cpp
)
target_link_libraries(AetherTests_Game PRIVATE AetherGameWorld)

# ---------------------------------------------------------------------------
# Renderer: software rasterizer, PNG codec, scene composition, fog and lighting
# ---------------------------------------------------------------------------
aether_add_test_suite(AetherTests_Renderer
    Renderer/RendererTests.cpp
)

# Give the physics tests headroom: they run real simulations.
set_tests_properties(AetherTests_Physics PROPERTIES TIMEOUT 300)
