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
option(AETHER_BUILD_EDITOR  "Build the AetherEditor target" ON)
option(AETHER_BUILD_TOOLS   "Build the AetherAssetTool target" ON)
option(AETHER_WARNINGS_AS_ERRORS "Treat engine warnings as errors" OFF)
option(AETHER_BUILD_INTERACTIVE "Build SDL3 interactive excavation challenge" OFF)
option(AETHER_SDL_HEADLESS "Build SDL3 with offscreen/dummy video only" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# Platform detection. Windows x64 is the shipping target; Linux is the CI and
# development environment. The headless build has no GPU/window dependency.
# ---------------------------------------------------------------------------
message(STATUS "AETHER: configuring for ${CMAKE_SYSTEM_NAME} (${CMAKE_SYSTEM_PROCESSOR})")

# ---------------------------------------------------------------------------
# Common compile options applied to all AETHER targets
# ---------------------------------------------------------------------------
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

if(AETHER_BUILD_INTERACTIVE)
    include(FetchContent)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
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
# Engine / Game / Editor / Tools / Tests
# ---------------------------------------------------------------------------
add_subdirectory(Engine)
add_subdirectory(Game)

if(AETHER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(Tests)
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
