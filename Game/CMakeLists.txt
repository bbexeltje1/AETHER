# AETHER: OUTPOST -- gameplay library and executable.
#
# Gameplay code lives here, never in Engine/. The game target depends on
# AetherEngine; the engine never depends on the game.

add_library(AetherGameWorld STATIC
    World/Source/Outpost/OutpostBuilder.cpp
    World/Source/Outpost/OutpostView.cpp
    World/Source/Outpost/OutpostColliders.cpp
    World/Source/Electrical/ElectricalNetwork.cpp
    World/Source/Environment/WorldSimulation.cpp
    World/Source/Terrain/Terrain.cpp
    World/Source/Terrain/DigScoopDumpLoop.cpp
    World/Source/Terrain/JoltDiggingTool.cpp
    World/Source/Terrain/TerrainTransfer.cpp
    World/Source/Terrain/TerrainPhysicsSync.cpp
    World/Source/Terrain/TerrainWater.cpp
    World/Source/Terrain/SoilMaterial.cpp
    World/Source/Terrain/SoilPhysics.cpp
    World/Source/Vehicle/DozerBlade.cpp
    World/Source/Vehicle/RoverTerrainInteractor.cpp
    World/Source/Vehicle/CrawlerExcavator.cpp
    World/Source/Character/PlayerVehicleInteraction.cpp
)

target_include_directories(AetherGameWorld
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/World/Include
)

target_link_libraries(AetherGameWorld
    PUBLIC AetherEngine
)

target_compile_features(AetherGameWorld PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(AetherGameWorld PRIVATE /W4 /permissive-)
else()
    target_compile_options(AetherGameWorld PRIVATE -Wall -Wextra -Wpedantic)
endif()

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    World/Source/Outpost/OutpostBuilder.cpp
    World/Source/Outpost/OutpostView.cpp
    World/Source/Outpost/OutpostColliders.cpp
    World/Source/Electrical/ElectricalNetwork.cpp
    World/Source/Environment/WorldSimulation.cpp
    World/Source/Terrain/Terrain.cpp
    World/Source/Terrain/DigScoopDumpLoop.cpp
    World/Source/Terrain/JoltDiggingTool.cpp
    World/Source/Terrain/TerrainTransfer.cpp
    World/Source/Terrain/TerrainPhysicsSync.cpp
    World/Source/Terrain/TerrainWater.cpp
    World/Source/Terrain/SoilMaterial.cpp
    World/Source/Terrain/SoilPhysics.cpp
    World/Source/Vehicle/DozerBlade.cpp
    World/Source/Vehicle/RoverTerrainInteractor.cpp
    World/Source/Vehicle/CrawlerExcavator.cpp
    World/Source/Character/PlayerVehicleInteraction.cpp
)

# ---------------------------------------------------------------------------
# Executable
# ---------------------------------------------------------------------------
add_executable(AetherGame Source/Main.cpp)
target_link_libraries(AetherGame PRIVATE AetherGameWorld)
target_compile_features(AetherGame PRIVATE cxx_std_20)

if(AETHER_BUILD_GAME)
    add_executable(AetherExcavationChallenge
        Source/ExcavationChallenge.cpp
        Source/RuntimeAudio.cpp
    )
    target_link_libraries(AetherExcavationChallenge PRIVATE AetherGameWorld SDL3::SDL3 aether_imgui)
    target_include_directories(AetherExcavationChallenge PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty/miniaudio)
    target_compile_features(AetherExcavationChallenge PRIVATE cxx_std_20)

    # Pin the per-configuration output directory exactly like AetherGame. Only the
    # global CMAKE_RUNTIME_OUTPUT_DIRECTORY was set before, and a multi-config
    # generator (Visual Studio) appends the configuration to it, so this executable
    # landed in bin/Release/ while every documented path and run.bat say bin/.
    set_target_properties(AetherExcavationChallenge PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin"
    )
endif()

if(MSVC)
    target_compile_options(AetherGame PRIVATE /W4 /permissive-)
else()
    target_compile_options(AetherGame PRIVATE -Wall -Wextra -Wpedantic)
endif()

set_target_properties(AetherGame PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin"
)

# Copy runtime configuration next to the executable so the game always finds it.
add_custom_command(TARGET AetherGame POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:AetherGame>/Config"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/../Assets/Config/Aether.World.json"
            "$<TARGET_FILE_DIR:AetherGame>/Config/Aether.World.json"
    COMMENT "Copying Aether.World.json next to the game executable"
)
