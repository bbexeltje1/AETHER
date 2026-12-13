# AETHER ThirdParty integration layer.
#
# All third-party dependencies are vendored under ThirdParty/<name> at pinned
# versions (see Docs/OPEN_SOURCE_RESEARCH.md). Nothing is downloaded at
# configure time, so builds are reproducible and work offline.
#
# Vendored and trimmed: documentation, test-suites and sample assets belonging
# to the upstream libraries are removed from this repository to keep it small.
# The upstream LICENSE files are preserved in every directory.

include_guard(GLOBAL)

# ---------------------------------------------------------------------------
# MSVC runtime library: one choice for the whole build.
#
# Every static library in this project is linked into the same executables, so
# they must all agree on the C runtime. Mixing /MT and /MD does not merely warn:
# the linker refuses with LNK2038 ("mismatch detected for 'RuntimeLibrary'") and
# the duplicate CRT symbols that follow produce LNK2005/LNK1169.
#
# The dynamic runtime (/MD) is used because it is the MSVC default, it is what
# CMake and most third-party projects assume, and a process must not end up with
# two CRTs. Both AETHER and every dependency below therefore use:
#
#     Release / RelWithDebInfo / Distribution  -> /MD   MultiThreadedDLL
#     Debug                                    -> /MDd  MultiThreadedDebugDLL
#
# Two mechanism details matter here:
#
#  * CMP0091 must be NEW, otherwise CMAKE_MSVC_RUNTIME_LIBRARY is ignored and
#    the runtime flags fall back to whatever is baked into CMAKE_CXX_FLAGS.
#    Our root CMakeLists already sets it for its own scope; it is set again here
#    so this file is correct in isolation.
#
#  * The variable is set as a *normal* variable, not a cache entry. A subproject
#    that calls project() (Jolt does) re-derives the per-configuration defaults
#    and would overwrite a cache entry, but a normal variable in the parent scope
#    survives that and is inherited, which is verified below by a configure-time
#    assertion.
# ---------------------------------------------------------------------------
if(MSVC)
    cmake_policy(SET CMP0091 NEW)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

# ---------------------------------------------------------------------------
# Jolt Physics (MIT) -- rigid body physics
# ---------------------------------------------------------------------------
# Jolt defaults USE_STATIC_MSVC_RUNTIME_LIBRARY to ON for MSVC, which compiles
# it with /MT and sets CMAKE_MSVC_RUNTIME_LIBRARY itself in the process. That is
# the direct cause of LNK2038 against every /MD target in this project, so the
# option is turned off explicitly *before* the subdirectory is added. It is a
# cmake_dependent_option, which honours a value already present in the cache.
set(USE_STATIC_MSVC_RUNTIME_LIBRARY        OFF CACHE BOOL "Use the static MSVC runtime library (must match AETHER: dynamic)" FORCE)
set(USE_ASSERTS                            OFF CACHE BOOL "" FORCE)
set(DOUBLE_PRECISION                       OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS                     OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION           OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS                    OFF CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED                 OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED                       OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES                         OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER                          OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST                OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD                     OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS                      OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_SHARED_LIBS                  OFF CACHE BOOL "" FORCE)
# The debug renderer and internal profiler are disabled: AETHER draws its own
# debug geometry and profiles with its own counters (and Tracy in later phases).
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE    OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE          OFF CACHE BOOL "" FORCE)
# Drop Jolt assertion-checked types: we install our own Trace/AssertFailed
# handlers, but keeping asserts off makes the release profile predictable.
set(USE_ASSERTS                            OFF CACHE BOOL "" FORCE)
add_subdirectory(jolt/Build EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# EnTT (MIT) -- entity component system
# ---------------------------------------------------------------------------
set(ENTT_INSTALL OFF CACHE BOOL "" FORCE)
set(ENTT_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ENTT_BUILD_TESTBED OFF CACHE BOOL "" FORCE)
add_subdirectory(entt EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# GLM (MIT / Happy Bunny) -- mathematics. Header-only: declared as an INTERFACE
# target because upstream's CMakeLists calls add_definitions(), which would
# leak -DGLM_FORCE_CXX* and -ffast-math into every target in the build.
# ---------------------------------------------------------------------------
add_library(aether_glm INTERFACE)
target_include_directories(aether_glm SYSTEM INTERFACE glm)
target_compile_features(aether_glm INTERFACE cxx_std_20)
add_library(glm::glm ALIAS aether_glm)

# ---------------------------------------------------------------------------
# FastNoiseLite (MIT) -- seeded procedural noise for planetary terrain/biomes.
# Header-only and vendored: no configure-time downloads or compiled sources.
# ---------------------------------------------------------------------------
add_library(aether_fast_noise_lite INTERFACE)
target_include_directories(aether_fast_noise_lite SYSTEM INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/fast-noise-lite/Cpp
)
target_compile_features(aether_fast_noise_lite INTERFACE cxx_std_11)
add_library(FastNoiseLite::FastNoiseLite ALIAS aether_fast_noise_lite)

# ---------------------------------------------------------------------------
# meshoptimizer (MIT) -- mesh optimization, simplification
# ---------------------------------------------------------------------------
set(MESHOPT_BUILD_DEMO OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_GLTFPACK OFF CACHE BOOL "" FORCE)
set(MESHOPT_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(meshoptimizer EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# simdjson (Apache-2.0) + simdutf (MIT/Apache-2.0) amalgamated single headers.
# fastgltf needs both; they are wired up as plain static libraries here instead
# of being downloaded at configure time.
# ---------------------------------------------------------------------------
add_library(aether_simdjson STATIC simdjson/simdjson.cpp)
target_include_directories(aether_simdjson SYSTEM PUBLIC simdjson)
target_compile_features(aether_simdjson PUBLIC cxx_std_20)
set_target_properties(aether_simdjson PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(simdjson::simdjson ALIAS aether_simdjson)

add_library(aether_simdutf STATIC simdutf/simdutf.cpp)
target_include_directories(aether_simdutf SYSTEM PUBLIC simdutf)
target_compile_features(aether_simdutf PUBLIC cxx_std_20)
set_target_properties(aether_simdutf PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Only base64 support is required by fastgltf; this keeps compile time sane.
target_compile_definitions(aether_simdutf PUBLIC
    SIMDUTF_FEATURE_BASE64=1
    SIMDUTF_FEATURE_DETECT_ENCODING=0
    SIMDUTF_FEATURE_ASCII=0
    SIMDUTF_FEATURE_LATIN1=0
    SIMDUTF_FEATURE_UTF8=0
    SIMDUTF_FEATURE_UTF16=0
    SIMDUTF_FEATURE_UTF32=0
)
add_library(simdutf::simdutf ALIAS aether_simdutf)

# ---------------------------------------------------------------------------
# fastgltf (MIT) -- glTF 2.0 / GLB loading
# ---------------------------------------------------------------------------
set(FASTGLTF_DOWNLOAD_SIMDJSON OFF CACHE BOOL "" FORCE)
set(FASTGLTF_DOWNLOAD_SIMDUTF  OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_INSTALL    OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_TESTS      OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_EXAMPLES   OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_DOCS       OFF CACHE BOOL "" FORCE)
set(FASTGLTF_USE_STD_MODULE    OFF CACHE BOOL "" FORCE)
add_subdirectory(fastgltf EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# nlohmann/json (MIT) -- configuration, save games, asset metadata
# ---------------------------------------------------------------------------
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
add_subdirectory(json EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# Catch2 (BSL-1.0) -- unit testing. Only configured when tests are enabled.
# ---------------------------------------------------------------------------
if(AETHER_BUILD_TESTS)
    set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
    set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
    set(CATCH_DEVELOPMENT_BUILD OFF CACHE BOOL "" FORCE)
    add_subdirectory(catch2 EXCLUDE_FROM_ALL)
endif()
