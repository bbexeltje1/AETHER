# AETHER Engine -- reusable engine library.
#
# Strict boundary: nothing in Engine/ may include headers from Game/. Game code
# depends on the engine, never the reverse.

set(AETHER_ENGINE_SOURCES
    Core/Source/Log.cpp
    Core/Source/Time.cpp
    Core/Source/Config.cpp

    Assets/Source/MeshBuilder.cpp
    Assets/Source/ProceduralGeometry/Architecture.cpp
    Assets/Source/ProceduralGeometry/Machinery.cpp
    Assets/Source/ProceduralGeometry/Environment.cpp

    Physics/Source/PhysicsWorld.cpp

    Renderer/Source/PngCodec.cpp
    Renderer/Source/SoftwareRenderer.cpp
    Renderer/Source/SceneRenderer.cpp
)

set(AETHER_ENGINE_PUBLIC_INCLUDES
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Include
    ${CMAKE_CURRENT_SOURCE_DIR}/Assets/Include
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/Include
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Include
)

add_library(AetherEngine STATIC ${AETHER_ENGINE_SOURCES})

target_include_directories(AetherEngine
    PUBLIC ${AETHER_ENGINE_PUBLIC_INCLUDES}
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Physics/Source
)

target_link_libraries(AetherEngine
    PUBLIC
        glm::glm
        EnTT::EnTT
        nlohmann_json::nlohmann_json
        Jolt
    PRIVATE
        meshoptimizer
)

aether_apply_common_options(AetherEngine)
target_compile_definitions(AetherEngine PUBLIC GLM_ENABLE_EXPERIMENTAL=1)

# Jolt compiles without RTTI/exceptions in our configuration; match that so
# engine code that includes Jolt headers privately stays ABI compatible.
if(MSVC)
    target_compile_options(AetherEngine PRIVATE /GR-)
    target_compile_options(AetherEngine PRIVATE /EHs-c-)
else()
    target_compile_options(AetherEngine PRIVATE -fno-rtti)
endif()
