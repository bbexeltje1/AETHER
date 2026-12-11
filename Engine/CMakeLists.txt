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

# Jolt is compiled without RTTI; match that so engine code that includes Jolt
# headers stays ABI compatible. Both settings must agree with ThirdParty/'s
# Jolt options (CPP_RTTI_ENABLED=OFF, CPP_EXCEPTIONS_ENABLED=OFF).
#
# Exceptions are a separate concern from the runtime library (see the MSVC
# runtime notes in the root CMakeLists): /EHs-c- disables C++ exceptions for
# these translation units only. That means std::function, nlohmann::json and
# Catch2 -- which need exceptions -- must not be instantiated from them, so
# anything that throws is caught at a boundary in a unit compiled normally.
#
# C4530 ("C++ exception handler used, but unwind semantics are not enabled") is
# expected from the standard library headers in these units. It is silenced
# here rather than globally, because it is information about this file's
# configuration rather than a defect: no exception can cross this boundary by
# construction. The alternative -- plain /EHsc -- would not match Jolt's ABI.
if(MSVC)
    target_compile_options(AetherEngine PRIVATE /GR-)
    target_compile_options(AetherEngine PRIVATE /EHs-c-)
    # /wd4530: unwind semantics warning, as explained above.
    # /wd4577: 'noexcept' used with no exception handling mode specified, which
    #          follows directly from disabling exceptions.
    target_compile_options(AetherEngine PRIVATE /wd4530 /wd4577)
else()
    target_compile_options(AetherEngine PRIVATE -fno-rtti)
endif()
