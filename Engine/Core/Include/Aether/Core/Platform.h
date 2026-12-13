#pragma once
// AETHER Engine -- core platform definitions.
//
// Central place for compiler/platform detection, integer aliases used across
// simulation data, and export macros. The engine never leaks platform headers
// into game code: everything goes through this file.

#include <cstddef>
#include <cstdint>

#if defined(_WIN32)
    #define AETHER_PLATFORM_WINDOWS 1
#elif defined(__linux__)
    #define AETHER_PLATFORM_LINUX 1
#elif defined(__APPLE__)
    #define AETHER_PLATFORM_MACOS 1
#else
    #error "AETHER Engine: unsupported platform"
#endif

#if defined(_MSC_VER)
    #define AETHER_COMPILER_MSVC 1
    #define AETHER_DEBUGBREAK() __debugbreak()
#elif defined(__GNUC__) || defined(__clang__)
    #define AETHER_COMPILER_GCC_FAMILY 1
    #define AETHER_DEBUGBREAK() __builtin_trap()
#endif

#if defined(NDEBUG)
    #define AETHER_BUILD_RELEASE 1
    #define AETHER_ASSERTS_ENABLED 0
#else
    #define AETHER_BUILD_DEBUG 1
    #define AETHER_ASSERTS_ENABLED 1
#endif

#if AETHER_COMPILER_GCC_FAMILY
    #define AETHER_FORCEINLINE inline __attribute__((always_inline))
    #define AETHER_LIKELY(x) __builtin_expect(!!(x), 1)
    #define AETHER_UNLIKELY(x) __builtin_expect(!!(x), 0)
#elif AETHER_COMPILER_MSVC
    #define AETHER_FORCEINLINE __forceinline
    #define AETHER_LIKELY(x) (x)
    #define AETHER_UNLIKELY(x) (x)
#endif

#if defined(_WIN32)
    #if defined(AETHER_ENGINE_EXPORTS)
        #define AETHER_API __declspec(dllexport)
    #else
        #define AETHER_API
    #endif
#else
    #define AETHER_API
#endif

namespace aether {

using u8  = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8  = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using f32 = float;
using f64 = double;
using usize = std::size_t;
using isize = std::ptrdiff_t;

/// Stable identifier for world entities/objects. Never derived from pointers,
/// so it is safe to serialize (see Docs/ARCHITECTURE.md "Persistence").
using ObjectId = u64;

inline constexpr ObjectId kInvalidObjectId = 0;

}  // namespace aether
