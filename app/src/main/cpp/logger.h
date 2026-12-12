#pragma once
#include <string>
#include <vector>

namespace cvk {

enum class LogLevel {
    INFO = 0,
    OK = 1,
    PERF = 2,
    WARN = 3,
    ERR = 4,
    PARAMS = 5
};

struct LogEntry {
    std::string timestamp;
    LogLevel level;
    std::string tag;
    std::string message;
};

class Logger {
public:
    static Logger& instance();

    void initCrashHandler(const std::string& filesDir);
    void log(LogLevel level, const char* tag, const std::string& msg);
    std::vector<LogEntry> snapshot() const;
    std::string formatAll() const;
    void clear();
};

#define LOGI(tag, msg) cvk::Logger::instance().log(cvk::LogLevel::INFO, tag, msg)
#define LOGOK(tag, msg) cvk::Logger::instance().log(cvk::LogLevel::OK, tag, msg)
#define LOGPERF(tag, msg) cvk::Logger::instance().log(cvk::LogLevel::PERF, tag, msg)
#define LOGW(tag, msg) cvk::Logger::instance().log(cvk::LogLevel::WARN, tag, msg)
#define LOGE(tag, msg) cvk::Logger::instance().log(cvk::LogLevel::ERR, tag, msg)
#define LOGPARAM(tag, msg) cvk::Logger::instance().log(cvk::LogLevel::PARAMS, tag, msg)

} // namespace cvk
