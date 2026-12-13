# Optional Vulkan frontend. The default headless/software-rendered targets remain
# buildable on machines without a Vulkan SDK; enabling this option explicitly
# requires Vulkan development headers and a working system Vulkan loader.
include(FetchContent)

find_package(Vulkan 1.1 REQUIRED)
find_program(AETHER_GLSLANG_VALIDATOR NAMES glslangValidator)
if(NOT AETHER_GLSLANG_VALIDATOR)
    message(FATAL_ERROR "The Vulkan frontend requires glslangValidator from the Vulkan SDK to compile GLSL into SPIR-V.")
endif()
if(NOT TARGET Vulkan::Headers)
    message(FATAL_ERROR "Vulkan package must provide Vulkan::Headers (install a current Vulkan SDK).")
endif()

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)

# Official upstream releases, pinned by tag and verified archive digest.
FetchContent_Declare(SDL3
    URL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-3.4.22
    URL_HASH SHA256=57f2e10625fcc9190e3393d1c28dc9162e86c72414c50fff679d3e3c3519c349
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_Declare(volk
    URL https://codeload.github.com/zeux/volk/tar.gz/refs/tags/1.4.350
    URL_HASH SHA256=e47c6efe5294bb03729a976b385864bba5daf46ec60f0bdea11e1d1446345f9a
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_Declare(imgui
    URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.93.1
    URL_HASH SHA256=ab054563b427b32d3096a1bd975813d355aaabecfeb537f13cfda9d1dedfe2af
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_Declare(VulkanMemoryAllocator
    URL https://codeload.github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/tar.gz/refs/tags/v3.5.0
    URL_HASH SHA256=c5f3db848fca9cb9726b41f256cc3007773321fa92a86d1e0902e66474e8a9e3
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

set(VOLK_PULL_IN_VULKAN ON CACHE BOOL "" FORCE)
set(VOLK_INSTALL OFF CACHE BOOL "" FORCE)
set(VMA_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(VMA_BUILD_DOCUMENTATION OFF CACHE BOOL "" FORCE)
set(VMA_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(SDL3 volk imgui VulkanMemoryAllocator)

if(NOT TARGET SDL3::SDL3)
    message(FATAL_ERROR "SDL3 did not provide the SDL3::SDL3 target.")
endif()
if(NOT TARGET volk::volk)
    message(FATAL_ERROR "volk did not provide the volk::volk target.")
endif()

add_library(AetherImGui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)
target_include_directories(AetherImGui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(AetherImGui PUBLIC IMGUI_IMPL_VULKAN_USE_VOLK)
target_link_libraries(AetherImGui PUBLIC SDL3::SDL3 volk::volk Vulkan::Headers)

add_library(AetherVma STATIC
    ${PROJECT_SOURCE_DIR}/Engine/Renderer/Source/Vulkan/VmaImplementation.cpp
)
target_link_libraries(AetherVma PUBLIC
    GPUOpen::VulkanMemoryAllocator
    volk::volk
    Vulkan::Headers
)
# VMA is third-party implementation code; do not promote its upstream warnings
# to errors in our own source policy.
if(MSVC)
    target_compile_options(AetherVma PRIVATE /w)
else()
    target_compile_options(AetherVma PRIVATE -w)
endif()

set(AETHER_TERRAIN_SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${AETHER_TERRAIN_SHADER_DIR}")
set(AETHER_TERRAIN_VERT_SPV "${AETHER_TERRAIN_SHADER_DIR}/PlanetTerrain.vert.spv")
set(AETHER_TERRAIN_FRAG_SPV "${AETHER_TERRAIN_SHADER_DIR}/PlanetTerrain.frag.spv")
add_custom_command(OUTPUT "${AETHER_TERRAIN_VERT_SPV}"
    COMMAND "${AETHER_GLSLANG_VALIDATOR}" -V "${PROJECT_SOURCE_DIR}/Engine/Renderer/Shaders/PlanetTerrain.vert" -o "${AETHER_TERRAIN_VERT_SPV}"
    DEPENDS "${PROJECT_SOURCE_DIR}/Engine/Renderer/Shaders/PlanetTerrain.vert"
    VERBATIM)
add_custom_command(OUTPUT "${AETHER_TERRAIN_FRAG_SPV}"
    COMMAND "${AETHER_GLSLANG_VALIDATOR}" -V "${PROJECT_SOURCE_DIR}/Engine/Renderer/Shaders/PlanetTerrain.frag" -o "${AETHER_TERRAIN_FRAG_SPV}"
    DEPENDS "${PROJECT_SOURCE_DIR}/Engine/Renderer/Shaders/PlanetTerrain.frag"
    VERBATIM)
set(AETHER_SKY_VERT_SPV "${AETHER_TERRAIN_SHADER_DIR}/Sky.vert.spv")
set(AETHER_SKY_FRAG_SPV "${AETHER_TERRAIN_SHADER_DIR}/Sky.frag.spv")
add_custom_command(OUTPUT "${AETHER_SKY_VERT_SPV}"
    COMMAND "${AETHER_GLSLANG_VALIDATOR}" -V "${PROJECT_SOURCE_DIR}/Engine/Renderer/Shaders/Sky.vert" -o "${AETHER_SKY_VERT_SPV}"
    DEPENDS "${PROJECT_SOURCE_DIR}/Engine/Renderer/Shaders/Sky.vert"
    VERBATIM)
add_custom_command(OUTPUT "${AETHER_SKY_FRAG_SPV}"
    COMMAND "${AETHER_GLSLANG_VALIDATOR}" -V "${PROJECT_SOURCE_DIR}/Engine/Renderer/Shaders/Sky.frag" -o "${AETHER_SKY_FRAG_SPV}"
    DEPENDS "${PROJECT_SOURCE_DIR}/Engine/Renderer/Shaders/Sky.frag"
    VERBATIM)
add_custom_target(AetherTerrainShaders DEPENDS
    "${AETHER_TERRAIN_VERT_SPV}" "${AETHER_TERRAIN_FRAG_SPV}"
    "${AETHER_SKY_VERT_SPV}" "${AETHER_SKY_FRAG_SPV}")

add_library(AetherVulkanBootstrap STATIC
    ${PROJECT_SOURCE_DIR}/Engine/Renderer/Source/Vulkan/VulkanBootstrap.cpp
)
target_include_directories(AetherVulkanBootstrap PUBLIC ${PROJECT_SOURCE_DIR}/Engine/Renderer/Include)
target_compile_definitions(AetherVulkanBootstrap PUBLIC IMGUI_IMPL_VULKAN_USE_VOLK)
target_compile_definitions(AetherVulkanBootstrap PRIVATE
    AETHER_TERRAIN_VERT_SPV="${AETHER_TERRAIN_VERT_SPV}"
    AETHER_TERRAIN_FRAG_SPV="${AETHER_TERRAIN_FRAG_SPV}"
    AETHER_SKY_VERT_SPV="${AETHER_SKY_VERT_SPV}"
    AETHER_SKY_FRAG_SPV="${AETHER_SKY_FRAG_SPV}"
)
add_dependencies(AetherVulkanBootstrap AetherTerrainShaders)
target_link_libraries(AetherVulkanBootstrap PUBLIC AetherEngine SDL3::SDL3 volk::volk Vulkan::Vulkan Vulkan::Headers AetherImGui AetherVma)
set_target_properties(AetherVulkanBootstrap PROPERTIES LINKER_LANGUAGE CXX)
if(MSVC)
    target_compile_options(AetherVulkanBootstrap PRIVATE /w)
else()
    target_compile_options(AetherVulkanBootstrap PRIVATE -w)
endif()

add_executable(AetherPlanetaryGame Source/Main.cpp)
target_include_directories(AetherPlanetaryGame PRIVATE ${PROJECT_SOURCE_DIR}/Engine/Renderer/Include)
target_compile_definitions(AetherPlanetaryGame PRIVATE IMGUI_IMPL_VULKAN_USE_VOLK)
target_link_libraries(AetherPlanetaryGame PRIVATE
    AetherEngine
    SDL3::SDL3
    volk::volk
    Vulkan::Vulkan
    Vulkan::Headers
    AetherVulkanBootstrap
    AetherImGui
)
aether_apply_common_options(AetherPlanetaryGame)
set_target_properties(AetherPlanetaryGame PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin"
)
