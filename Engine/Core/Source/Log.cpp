// AETHER Engine -- logging implementation.
#include <Aether/Core/Log.h>

#include <Aether/Core/Assert.h>

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <thread>

#if defined(AETHER_PLATFORM_WINDOWS)
    #include <io.h>
    #define AETHER_ISATTY_STDERR() _isatty(_fileno(stderr))
#else
    #include <unistd.h>
    #define AETHER_ISATTY_STDERR() (isatty(fileno(stderr)) != 0)
#endif

namespace aether {

namespace {

constexpr usize kRingBufferCapacity = 1024;

u64 current_thread_id() {
    return static_cast<u64>(
        std::hash<std::thread::id>{}(std::this_thread::get_id()) & 0xffffffffull);
}

const char* ansi_colour_for(LogLevel level) {
    switch (level) {
        case LogLevel::Trace:    return "\033[90m";
        case LogLevel::Debug:    return "\033[36m";
        case LogLevel::Info:     return "\033[0m";
        case LogLevel::Warn:     return "\033[33m";
        case LogLevel::Error:    return "\033[31m";
        case LogLevel::Critical: return "\033[1;35m";
        default:                 return "\033[0m";
    }
}

}  // namespace

struct Logger::Impl {
    std::mutex mutex;
    std::deque<LogRecord> recent;
};

const char* to_string(LogLevel level) {
    switch (level) {
        case LogLevel::Trace:    return "trace";
        case LogLevel::Debug:    return "debug";
        case LogLevel::Info:     return "info";
        case LogLevel::Warn:     return "warn";
        case LogLevel::Error:    return "error";
        case LogLevel::Critical: return "critical";
        case LogLevel::Off:      return "off";
    }
    return "?";
}

bool parse_log_level(std::string_view text, LogLevel& out) {
    if (text == "trace") { out = LogLevel::Trace; return true; }
    if (text == "debug") { out = LogLevel::Debug; return true; }
    if (text == "info") { out = LogLevel::Info; return true; }
    if (text == "warn" || text == "warning") { out = LogLevel::Warn; return true; }
    if (text == "error") { out = LogLevel::Error; return true; }
    if (text == "critical" || text == "fatal") { out = LogLevel::Critical; return true; }
    if (text == "off" || text == "none") { out = LogLevel::Off; return true; }
    return false;
}

Logger& Logger::instance() {
    static Logger logger;
    return logger;
}

Logger::Logger() : impl_(new Impl()) {}

u32 Logger::add_sink(LogSink sink) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const u32 id = next_sink_id_++;
    sinks_.emplace_back(id, std::move(sink));
    return id;
}

void Logger::remove_sink(u32 id) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    sinks_.erase(std::remove_if(sinks_.begin(), sinks_.end(),
                                [id](const auto& entry) { return entry.first == id; }),
                 sinks_.end());
}

void Logger::clear_sinks() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    sinks_.clear();
}

usize Logger::sink_count() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return sinks_.size();
}

std::vector<LogRecord> Logger::recent_records(usize max_count) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const usize count = std::min(max_count, impl_->recent.size());
    std::vector<LogRecord> out;
    out.reserve(count);
    const usize start = impl_->recent.size() - count;
    for (usize i = start; i < impl_->recent.size(); ++i) {
        out.push_back(impl_->recent[i]);
    }
    return out;
}

void Logger::dispatch(LogLevel level, const char* category, const char* file, i32 line,
                      std::string message) {
    LogRecord record;
    record.level = level;
    record.category = category != nullptr ? category : "engine";
    record.message = std::move(message);
    record.file = file != nullptr ? file : "";
    record.line = line;
    record.time = std::chrono::system_clock::now();
    record.thread_id = current_thread_id();
    ++total_records_;

    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->recent.size() >= kRingBufferCapacity) {
        impl_->recent.pop_front();
    }
    impl_->recent.push_back(record);
    for (auto& [id, sink] : sinks_) {
        (void)id;
        sink(record);
    }
}

namespace {

/// Installs the default stderr sink the first time a log message is built.
struct ConsoleSinkInstaller {
    ConsoleSinkInstaller() {
        Logger::instance().add_sink([](const LogRecord& record) {
            const auto tt = std::chrono::system_clock::to_time_t(record.time);
            std::tm tm_buf{};
#if defined(AETHER_PLATFORM_WINDOWS)
            localtime_s(&tm_buf, &tt);
#else
            localtime_r(&tt, &tm_buf);
#endif
            char stamp[16];
            std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &tm_buf);
            const bool colour = AETHER_ISATTY_STDERR();
            std::fprintf(stderr, "%s[%s] %-8s [%s] %s\033[0m\n",
                         colour ? ansi_colour_for(record.level) : "",
                         stamp,
                         to_string(record.level),
                         record.category.c_str(),
                         record.message.c_str());
            std::fflush(stderr);
        });
    }
};

void ensure_console_sink() {
    static ConsoleSinkInstaller installer;
    (void)installer;
}

}  // namespace

LogStream::LogStream(LogLevel level, const char* category, const char* file, i32 line)
    : level_(level), category_(category), file_(file), line_(line) {
    ensure_console_sink();
    buffer_.reserve(128);
}

LogStream::~LogStream() {
    Logger::instance().dispatch(level_, category_, file_, line_, std::move(buffer_));
}

namespace detail {

void assert_failed(const char* expr, const char* function, const char* file, int line,
                   const char* message) {
    Logger::instance().dispatch(
        LogLevel::Critical, "assert", file, line,
        std::string("assertion failed: ") + (expr != nullptr ? expr : "?") + " in " +
            (function != nullptr ? function : "?") +
            (message != nullptr ? std::string(" -- ") + message : std::string()));
    std::fflush(stderr);
    AETHER_DEBUGBREAK();
    std::abort();
}

}  // namespace detail

}  // namespace aether
