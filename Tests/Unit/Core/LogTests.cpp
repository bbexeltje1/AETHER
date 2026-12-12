// AETHER Engine -- logging tests.
#include <Aether/Core/Log.h>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace aether;

namespace {

/// Captures log records emitted while alive.
class LogCapture {
public:
    LogCapture() {
        aether::Logger::instance().set_level(aether::LogLevel::Trace);
        id_ = aether::Logger::instance().add_sink(
            [this](const aether::LogRecord& record) { records_.push_back(record); });
    }
    ~LogCapture() {
        aether::Logger::instance().remove_sink(id_);
        aether::Logger::instance().set_level(aether::LogLevel::Info);
    }

    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    const std::vector<aether::LogRecord>& records() const { return records_; }
    bool contains(const std::string& needle) const {
        for (const auto& record : records_) {
            if (record.message.find(needle) != std::string::npos) return true;
        }
        return false;
    }

private:
    u32 id_ = 0;
    std::vector<aether::LogRecord> records_;
};

}  // namespace

TEST_CASE("Log level parsing accepts canonical and alias names", "[core][log]") {
    aether::LogLevel level = aether::LogLevel::Off;
    REQUIRE(aether::parse_log_level("info", level));
    REQUIRE(level == aether::LogLevel::Info);
    REQUIRE(aether::parse_log_level("warning", level));
    REQUIRE(level == aether::LogLevel::Warn);
    REQUIRE(aether::parse_log_level("fatal", level));
    REQUIRE(level == aether::LogLevel::Critical);
    REQUIRE_FALSE(aether::parse_log_level("chatty", level));
}

TEST_CASE("Log levels derive their string names", "[core][log]") {
    REQUIRE(std::string(aether::to_string(aether::LogLevel::Trace)) == "trace");
    REQUIRE(std::string(aether::to_string(aether::LogLevel::Error)) == "error");
    REQUIRE(std::string(aether::to_string(aether::LogLevel::Off)) == "off");
}

TEST_CASE("Sinks receive formatted records with category and file", "[core][log]") {
    LogCapture capture;
    AETHER_WARN("test-category") << "value=" << 42 << " ratio=" << 0.5f << " ok=" << true;

    REQUIRE(capture.records().size() == 1);
    const aether::LogRecord& record = capture.records().front();
    REQUIRE(record.level == aether::LogLevel::Warn);
    REQUIRE(record.category == "test-category");
    REQUIRE(record.message == "value=42 ratio=0.5 ok=true");
    REQUIRE(record.file.find("LogTests.cpp") != std::string::npos);
    REQUIRE(record.line > 0);
}

TEST_CASE("Level filtering stops records before they are formatted", "[core][log]") {
    LogCapture capture;
    aether::Logger::instance().set_level(aether::LogLevel::Error);

    AETHER_DEBUG("filtered") << "should not appear";
    AETHER_INFO("filtered") << "should not appear";
    AETHER_ERROR("kept") << "should appear";

    REQUIRE(capture.records().size() == 1);
    REQUIRE(capture.records().front().message == "should appear");
}

TEST_CASE("Ring buffer retains the most recent records", "[core][log]") {
    {
        LogCapture capture;
        for (int i = 0; i < 2000; ++i) {
            AETHER_INFO("ring") << "message " << i;
        }
        REQUIRE(capture.records().size() == 2000);
    }
    const auto recent = aether::Logger::instance().recent_records(10);
    // The ring buffer is capped at 1024 entries by design.
    REQUIRE(recent.size() == 10);
    REQUIRE(recent.back().message == "message 1999");
}

TEST_CASE("Sink removal is honoured", "[core][log]") {
    aether::Logger::instance().set_level(aether::LogLevel::Info);
    std::vector<std::string> captured;
    const u32 id = aether::Logger::instance().add_sink(
        [&captured](const aether::LogRecord& record) { captured.push_back(record.message); });
    AETHER_INFO("temp") << "one";
    aether::Logger::instance().remove_sink(id);
    AETHER_INFO("temp") << "two";
    REQUIRE(captured.size() == 1);
    REQUIRE(captured.front() == "one");
}
