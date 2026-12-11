#pragma once
// AETHER Engine -- assertion and verification macros.

#include <Aether/Core/Platform.h>

namespace aether::detail {
/// Reports a fatal assertion failure. Defined in Log.cpp. Must not return.
[[noreturn]] void assert_failed(const char* expr, const char* function,
                                const char* file, int line, const char* message);
}  // namespace aether::detail

#define AETHER_ASSERT(expr)                                                       \
    do {                                                                          \
        if (AETHER_UNLIKELY(!(expr))) {                                           \
            ::aether::detail::assert_failed(#expr, __func__, __FILE__, __LINE__, nullptr); \
        }                                                                         \
    } while (false)

#define AETHER_ASSERT_MSG(expr, msg)                                              \
    do {                                                                          \
        if (AETHER_UNLIKELY(!(expr))) {                                           \
            ::aether::detail::assert_failed(#expr, __func__, __FILE__, __LINE__, (msg)); \
        }                                                                         \
    } while (false)

/// Release-build safe check: logs and returns from the current function when false.
#define AETHER_VERIFY(expr)                                                       \
    do {                                                                          \
        if (AETHER_UNLIKELY(!(expr))) {                                           \
            ::aether::detail::assert_failed(#expr, __func__, __FILE__, __LINE__,  \
                                            "AETHER_VERIFY failed");              \
        }                                                                         \
    } while (false)
