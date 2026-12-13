cmake_minimum_required(VERSION 3.24)

project(AetherOutpost
    VERSION 0.1.0
    DESCRIPTION "AETHER: OUTPOST -- a physics-driven sci-fi exploration sandbox on the AETHER Engine"
    LANGUAGES CXX
)

# ---------------------------------------------------------------------------
# Global settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(THREADS_PREFER_PTHREAD_FLAG ON)

option(AETHER_BUILD_TESTS   "Build unit/integration test targets" ON)
option(AETHER_BUILD_PLANETARY_APP "Build the SDL3/Vulkan planetary application (requires Vulkan SDK)" OFF)
option(AETHER_WARNINGS_AS_ERRORS "Treat engine warnings as errors" OFF)
# The playable game is the deliverable, so it is built by default. It is the only
# target that needs SDL3, which is fetched from GitHub once, at a pinned tag, on
# the first configure -- that is the one reason to turn it off (offline builds).
option(AETHER_BUILD_GAME "Build the playable SDL3 game (AetherExcavationChallenge)" ON)
option(AETHER_SDL_HEADLESS "Build SDL3 with offscreen/dummy video only" OFF)

# An estimate of what a single machine can compile in parallel without exhausting
# memory. Several translation units here pull in Jolt and miniaudio and need well
# over a gigabyte each, so the core count alone over-subscribes a small box.
# Used only as the default for run.bat's parallel jobs; CI sets its own.
include(ProcessorCount)
ProcessorCount(AETHER_NCPU)
if(AETHER_NCPU EQUAL 0)
    set(AETHER_NCPU 2)
endif()
math(EXPR _aether_mem_limited "${AETHER_NCPU} / 2")
if(_aether_mem_limited LESS 1)
    set(_aether_mem_limited 1)
endif()
set(AETHER_BUILD_JOBS ${_aether_mem_limited} CACHE STRING
    "Parallel compile jobs run.bat passes to cmake --build")
unset(_aether_mem_limited)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# MSVC runtime library.
#
# The dynamic runtime (/MD, /MDd in Debug) is used project-wide: the MSVC
# default, what CMake assumes, and the only choice that cannot put two CRTs in
# one process. Every dependency must agree, because they are all linked into the
# same executables -- a /MT static library produces LNK2038 against /MD objects.
#
# set() here rather than a cache entry on purpose: it is a normal variable in the
# top-level scope, so it is inherited by every subdirectory and survives the
# project() calls in vendored dependencies, which would reset a cache entry.
#
# ThirdParty/CMakeLists.txt turns Jolt's USE_STATIC_MSVC_RUNTIME_LIBRARY off for
# the same reason; this is the project-wide default it falls back onto.
# ---------------------------------------------------------------------------
if (MSVC)
    cmake_policy(SET CMP0091 NEW)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    message(STATUS "AETHER: MSVC runtime library = MultiThreadedDLL (/MD, /MDd in Debug)")
endif()

# ---------------------------------------------------------------------------
# Platform detection. Windows x64 is the shipping target; Linux is the CI and
# development environment. The headless build has no GPU/window dependency.
# ---------------------------------------------------------------------------
message(STATUS "AETHER: configuring for ${CMAKE_SYSTEM_NAME} (${CMAKE_SYSTEM_PROCESSOR})")

# ---------------------------------------------------------------------------
# Common compile options applied to all AETHER targets
# ---------------------------------------------------------------------------
# ---------------------------------------------------------------------------
# aether_verify_msvc_runtime [target...]
#
# Fails configure if any target resolves MSVC_RUNTIME_LIBRARY to something other
# than the project-wide DLL runtime. This is the check that turns a link-time
# LNK2038 (or, worse, a silent mixed-CRT executable) into an immediate, readable
# configure error naming the offending target.
#
# It is a no-op everywhere except MSVC.
# ---------------------------------------------------------------------------
function(aether_verify_msvc_runtime)
    if (NOT MSVC)
        return()
    endif()

    # Compare against the generator-expression form, not against the expanded
    # per-configuration name. A multi-config generator (Visual Studio) keeps the
    # expression, and a single-config generator with an empty CMAKE_BUILD_TYPE
    # does too, so this avoids having to know which configuration we are in.
    # Both spellings of the same setting are accepted: the expression, and the
    # expanded name CMake derives for a specific configuration.
    set(_expected_expr "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    set(_expected_dll  "MultiThreadedDLL")
    set(_expected_dbg  "MultiThreadedDebugDLL")

    set(offenders "")
    foreach (target IN LISTS ARGN)
        if (NOT TARGET ${target})
            continue()
        endif()
        get_target_property(actual ${target} MSVC_RUNTIME_LIBRARY)
        if (NOT actual)
            list(APPEND offenders "${target}: <unset>")
        elseif (NOT actual STREQUAL _expected_expr
                AND NOT actual STREQUAL _expected_dll
                AND NOT actual STREQUAL _expected_dbg)
            list(APPEND offenders "${target}: ${actual}")
        endif()
    endforeach()

    if (offenders)
        string(REPLACE ";" "\n    " detail "${offenders}")
        message(FATAL_ERROR
            "MSVC runtime library mismatch. Every target must use the dynamic "
            "MSVC runtime (/MD, /MDd in Debug), but these do not:\n    ${detail}\n"
            "A /MT static library linked into /MD executables fails with "
            "LNK2038 'mismatch detected for RuntimeLibrary'. Check that each "
            "dependency honours USE_STATIC_MSVC_RUNTIME_LIBRARY=OFF, or that "
            "CMAKE_MSVC_RUNTIME_LIBRARY is visible in its scope.")
    endif()
endfunction()

function(aether_apply_common_options target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
        if(AETHER_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
        if(AETHER_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13.0)
        # std::format / ranges corner cases: keep the toolchain honest but not fatal
        target_compile_definitions(${target} PRIVATE AETHER_GCC_PRE_13=1)
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Third-party dependencies (vendored, pinned versions)
# ---------------------------------------------------------------------------
add_subdirectory(ThirdParty)

if(AETHER_BUILD_GAME)
    include(FetchContent)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    # Static SDL on purpose. A shared SDL3 is the upstream default on Windows, so
    # the interactive executable would need SDL3.dll next to it and would fail with
    # "The code execution cannot proceed because SDL3.dll was not found" when run
    # from bin/. Linking SDL statically keeps the playable build a single executable.
    # The Vulkan target in Game/Planetary sets this explicitly and it wins there.
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    # Explicit headless SDL mode is for CI containers without a desktop stack.
    # Interactive desktop builds must keep SDL's native X11/Wayland backend on.
    if(UNIX AND NOT APPLE AND AETHER_SDL_HEADLESS)
        set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
    endif()
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.22
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(SDL3)

    add_library(aether_imgui STATIC
        ThirdParty/imgui/imgui.cpp
        ThirdParty/imgui/imgui_draw.cpp
        ThirdParty/imgui/imgui_tables.cpp
        ThirdParty/imgui/imgui_widgets.cpp
        ThirdParty/imgui/backends/imgui_impl_sdl3.cpp
        ThirdParty/imgui/backends/imgui_impl_sdlrenderer3.cpp
    )
    target_include_directories(aether_imgui SYSTEM PUBLIC ThirdParty/imgui)
    target_include_directories(aether_imgui PRIVATE ThirdParty/imgui/backends)
    target_link_libraries(aether_imgui PUBLIC SDL3::SDL3)
    target_compile_features(aether_imgui PUBLIC cxx_std_20)
endif()

# ---------------------------------------------------------------------------
# Engine / Game / Tests
# ---------------------------------------------------------------------------
add_subdirectory(Engine)
add_subdirectory(Game)

if(AETHER_BUILD_PLANETARY_APP)
    add_subdirectory(Game/Planetary)
endif()

if(AETHER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(Tests)
endif()

# ---------------------------------------------------------------------------
# MSVC runtime check. Runs after every target exists and before anything is
# compiled, so a mismatched dependency fails configure with a clear message
# instead of failing at link time with LNK2038.
# ---------------------------------------------------------------------------
if (MSVC)
    set(_aether_runtime_targets
        AetherEngine
        AetherGameWorld
        AetherGame
        Jolt
        Catch2
        Catch2WithMain
        meshoptimizer
        simdjson
        aether_simdjson
        aether_simdutf
        fastgltf
    )
    if (AETHER_BUILD_TESTS)
        list(APPEND _aether_runtime_targets
            AetherTests_Core
            AetherTests_Assets
            AetherTests_Physics
            AetherTests_Game
            AetherTests_Renderer
        )
    endif()
    aether_verify_msvc_runtime(${_aether_runtime_targets})
    message(STATUS "AETHER: verified the MSVC runtime library is consistent")
endif()

# ---------------------------------------------------------------------------
# glTF source assets are converted to .aethermesh during the build. Registering
# the export as a target lets "cmake --build . --target AetherAssets" work.
# ---------------------------------------------------------------------------
add_custom_target(AetherAssets
    COMMAND ${CMAKE_COMMAND} -E echo "AETHER: asset export handled by AetherAssetTool (see Docs/ASSET_PIPELINE.md)"
    COMMENT "Exporting source assets"
)

message(STATUS "AETHER: configuration complete")
