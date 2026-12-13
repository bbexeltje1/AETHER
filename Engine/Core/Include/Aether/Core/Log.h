#pragma once
// AETHER Engine -- logging.
//
// Design goals:
//  * zero-cost when disabled at compile time (AETHER_LOG_MIN_LEVEL),
//  * cheap when disabled at runtime (level check happens before formatting),
//  * capture-able in unit tests (structured LogRecord + sink registration),
//  * usable by an in-game debug console (bounded ring buffer of recent records).

#include <Aether/Core/Platform.h>

#include <chrono>
#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace aether {

enum class LogLevel : u8 {
    Trace = 0,
    Debug = 1,
    Info = 2,
    Warn = 3,
    Error = 4,
    Critical = 5,
    Off = 6,
};

const char* to_string(LogLevel level);
/// Parses "trace"/"debug"/"info"/"warn"/"error"/"critical"/"off" (case-insensitive).
bool parse_log_level(std::string_view text, LogLevel& out);

struct LogRecord {
    LogLevel level = LogLevel::Info;
    std::string category;
    std::string message;
    std::string file;
    i32 line = 0;
    std::chrono::system_clock::time_point time;
    u64 thread_id = 0;
};

using LogSink = std::function<void(const LogRecord&)>;

/// Global logger. Thread-safe.
class Logger {
public:
    static Logger& instance();

    void set_level(LogLevel level) { level_ = level; }
    LogLevel level() const { return level_; }
    bool should_log(LogLevel level) const {
        return level != LogLevel::Off && level >= level_;
    }

    /// Adds a sink; returns an id usable with remove_sink().
    u32 add_sink(LogSink sink);
    void remove_sink(u32 id);
    void clear_sinks();
    usize sink_count() const;

    void dispatch(LogLevel level, const char* category, const char* file, i32 line,
                  std::string message);

    /// Copies the most recent records (oldest first), for the debug console.
    std::vector<LogRecord> recent_records(usize max_count = 256) const;

    u64 total_records() const { return total_records_; }

private:
    Logger();

    LogLevel level_ = LogLevel::Info;
    std::vector<std::pair<u32, LogSink>> sinks_;
    u32 next_sink_id_ = 1;
    u64 total_records_ = 0;
    struct Impl;
    Impl* impl_ = nullptr;
};

/// Stream-style log message builder; flushes on destruction.
class LogStream {
public:
    LogStream(LogLevel level, const char* category, const char* file, i32 line);
    ~LogStream();

    LogStream(const LogStream&) = delete;
    LogStream& operator=(const LogStream&) = delete;

    template <typename T>
    LogStream& operator<<(const T& value) {
        if constexpr (std::is_same_v<T, std::string_view>) {
            buffer_.append(value.data(), value.size());
        } else if constexpr (std::is_same_v<T, std::string>) {
            buffer_.append(value.data(), value.size());
        } else if constexpr (std::is_same_v<T, const char*> || std::is_same_v<T, char*>) {
            if (value != nullptr) buffer_.append(value);
        } else if constexpr (std::is_same_v<T, bool>) {
            buffer_.append(value ? "true" : "false");
        } else if constexpr (std::is_enum_v<T>) {
            buffer_.append(std::to_string(static_cast<i64>(value)));
        } else if constexpr (std::is_arithmetic_v<T>) {
            char tmp[64];
            if constexpr (std::is_floating_point_v<T>) {
                std::snprintf(tmp, sizeof(tmp), "%.6g", static_cast<double>(value));
            } else if constexpr (std::is_signed_v<T>) {
                std::snprintf(tmp, sizeof(tmp), "%lld", static_cast<long long>(value));
            } else {
                std::snprintf(tmp, sizeof(tmp), "%llu",
                              static_cast<unsigned long long>(value));
            }
            buffer_.append(tmp);
        } else {
            std::ostringstream oss;
            oss << value;
            buffer_.append(oss.str());
        }
        return *this;
    }

private:
    LogLevel level_;
    const char* category_;
    const char* file_;
    i32 line_;
    std::string buffer_;
};

}  // namespace aether

// Compile-time minimum level filter (0 = keep everything).
#ifndef AETHER_LOG_MIN_LEVEL
    #define AETHER_LOG_MIN_LEVEL 0
#endif

#define AETHER_LOG_STREAM(level_const, category, file, line)                      \
    ::aether::LogStream(static_cast<::aether::LogLevel>(level_const), (category),  \
                        (file), (line))

#if AETHER_LOG_MIN_LEVEL > 0
    #define AETHER_LOG_LEVEL_ENABLED(level_const) \
        (static_cast<::aether::u8>(level_const) >= AETHER_LOG_MIN_LEVEL)
#else
    #define AETHER_LOG_LEVEL_ENABLED(level_const) (true)
#endif

#define AETHER_LOG_IMPL(level_const, category)                                     \
    if (AETHER_LOG_LEVEL_ENABLED(level_const) &&                                    \
        ::aether::Logger::instance().should_log(level_const))                        \
        AETHER_LOG_STREAM(level_const, category, __FILE__, __LINE__)

#define AETHER_TRACE(cat)    AETHER_LOG_IMPL(::aether::LogLevel::Trace, cat)
#define AETHER_DEBUG(cat)    AETHER_LOG_IMPL(::aether::LogLevel::Debug, cat)
#define AETHER_INFO(cat)     AETHER_LOG_IMPL(::aether::LogLevel::Info, cat)
#define AETHER_WARN(cat)     AETHER_LOG_IMPL(::aether::LogLevel::Warn, cat)
#define AETHER_ERROR(cat)    AETHER_LOG_IMPL(::aether::LogLevel::Error, cat)
#define AETHER_CRITICAL(cat) AETHER_LOG_IMPL(::aether::LogLevel::Critical, cat)
