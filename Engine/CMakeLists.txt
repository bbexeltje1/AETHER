# AETHER Engine -- reusable engine library.
#
# Strict boundary: nothing in Engine/ may include headers from Game/. Game code
# depends on the engine, never the reverse.

set(AETHER_ENGINE_SOURCES
    Core/Source/Log.cpp
    Core/Source/Time.cpp
    Core/Source/Config.cpp
    Core/Source/Controls.cpp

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
    ${CMAKE_CURRENT_SOURCE_DIR}/World/Include
)

add_library(AetherEngine STATIC ${AETHER_ENGINE_SOURCES})

target_include_directories(AetherEngine
    PUBLIC ${AETHER_ENGINE_PUBLIC_INCLUDES}
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Physics/Source
        ${CMAKE_CURRENT_SOURCE_DIR}/../ThirdParty/softgpu/include
)

target_link_libraries(AetherEngine
    PUBLIC
        glm::glm
        FastNoiseLite::FastNoiseLite
        EnTT::EnTT
        nlohmann_json::nlohmann_json
        Jolt
    PRIVATE
        meshoptimizer
)

aether_apply_common_options(AetherEngine)
target_compile_definitions(AetherEngine PUBLIC GLM_ENABLE_EXPERIMENTAL=1)

# Jolt is compiled with RTTI and exceptions disabled
# (CPP_RTTI_ENABLED=OFF, CPP_EXCEPTIONS_ENABLED=OFF in ThirdParty/CMakeLists),
# so every translation unit that includes a Jolt header must match or the ODR is
# violated: type_info symbols and exception-unwind tables would disagree between
# the two sides of the boundary.
#
# Applying that to the *whole* engine was wrong, and was the cause of a crash on
# the first MSVC build. Only PhysicsWorld.cpp includes Jolt, but /EHs-c- and
# /GR- were applied to the entire target -- including Config.cpp, which parses
# JSON with nlohmann::json inside try/catch. With unwinding disabled MSVC treats
# __CxxFrameHandler3 as unreachable, so any exception leaves the frame without
# running destructors; the process then dies with 0xc0000409 (fail-fast) rather
# than reporting a caught parse error.
#
# The settings are therefore scoped to the Jolt boundary only. Every other
# engine translation unit keeps normal exceptions, which is what the standard
# library and nlohmann::json require.
set(AETHER_JOLT_BOUNDARY_SOURCES
    Physics/Source/PhysicsWorld.cpp
)

if(MSVC)
    set_source_files_properties(${AETHER_JOLT_BOUNDARY_SOURCES} PROPERTIES
        COMPILE_OPTIONS "/GR-;/EHs-c-;/wd4530;/wd4577")
    # /wd4530: "C++ exception handler used, but unwind semantics are not enabled"
    #          -- information about this configuration, not a defect.
    # /wd4577: "noexcept used with no exception handling mode specified", which
    #          follows directly from turning exceptions off.
else()
    set_source_files_properties(${AETHER_JOLT_BOUNDARY_SOURCES} PROPERTIES
        COMPILE_OPTIONS "-fno-rtti")
endif()
