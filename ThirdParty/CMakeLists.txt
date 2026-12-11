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
# Jolt Physics (MIT) -- rigid body physics
# ---------------------------------------------------------------------------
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
