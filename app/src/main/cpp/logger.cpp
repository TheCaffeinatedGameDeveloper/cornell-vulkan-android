#include "logger.h"
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>

#if defined(__ANDROID__) && !defined(HOST_TEST)
#include <android/log.h>
#endif

namespace cvk {

namespace {
std::mutex gLogMutex;
std::deque<LogEntry> gEntries;
constexpr size_t MAX_LOG_ENTRIES = 2000;
std::string gCrashFilePath;

std::string nowTimestamp() {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    std::time_t t = system_clock::to_time_t(now);
    std::tm tmBuf{};
#if defined(_WIN32)
    localtime_s(&tmBuf, &t);
#else
    localtime_r(&t, &tmBuf);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03d",
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec, static_cast<int>(ms.count()));
    return std::string(buf);
}

const char* levelName(LogLevel lvl) {
    switch (lvl) {
        case LogLevel::INFO:   return "INFO";
        case LogLevel::OK:     return "OK";
        case LogLevel::PERF:   return "PERF";
        case LogLevel::WARN:   return "WARN";
        case LogLevel::ERR:    return "ERR";
        case LogLevel::PARAMS: return "PARAMS";
    }
    return "INFO";
}

void crashSignalHandler(int sig) {
    if (!gCrashFilePath.empty()) {
        FILE* f = std::fopen(gCrashFilePath.c_str(), "w");
        if (f) {
            std::fprintf(f, "Native signal %d caught.\n", sig);
            size_t start = gEntries.size() > 100 ? gEntries.size() - 100 : 0;
            for (size_t i = start; i < gEntries.size(); ++i) {
                const auto& e = gEntries[i];
                std::fprintf(f, "[%s] [%s] [%s] %s\n",
                             e.timestamp.c_str(), levelName(e.level), e.tag.c_str(), e.message.c_str());
            }
            std::fclose(f);
        }
    }
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}
} // namespace

Logger& Logger::instance() {
    static Logger inst;
    return inst;
}

void Logger::initCrashHandler(const std::string& filesDir) {
    if (filesDir.empty()) return;
    gCrashFilePath = filesDir + "/last_crash.log";

    // Recover previous crash log if present
    std::error_code ec;
    if (std::filesystem::exists(gCrashFilePath, ec)) {
        std::ifstream ifs(gCrashFilePath);
        std::string line;
        int count = 0;
        log(LogLevel::ERR, "crash", "Recovered previous native crash log:");
        while (std::getline(ifs, line) && count < 40) {
            log(LogLevel::ERR, "crash", "  " + line);
            ++count;
        }
        std::filesystem::remove(gCrashFilePath, ec);
    }

    struct sigaction sa{};
    sa.sa_handler = crashSignalHandler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGABRT, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
}

void Logger::log(LogLevel level, const char* tag, const std::string& msg) {
    LogEntry entry{nowTimestamp(), level, tag ? tag : "app", msg};

#if defined(__ANDROID__) && !defined(HOST_TEST)
    int prio = ANDROID_LOG_INFO;
    if (level == LogLevel::WARN) prio = ANDROID_LOG_WARN;
    else if (level == LogLevel::ERR) prio = ANDROID_LOG_ERROR;
    __android_log_print(prio, "CornellVulkan", "[%s] %s", entry.tag.c_str(), entry.message.c_str());
#endif

    std::lock_guard<std::mutex> lock(gLogMutex);
    if (gEntries.size() >= MAX_LOG_ENTRIES) {
        gEntries.pop_front();
    }
    gEntries.push_back(std::move(entry));
}

std::vector<LogEntry> Logger::snapshot() const {
    std::lock_guard<std::mutex> lock(gLogMutex);
    return std::vector<LogEntry>(gEntries.begin(), gEntries.end());
}

std::string Logger::formatAll() const {
    std::lock_guard<std::mutex> lock(gLogMutex);
    std::ostringstream oss;
    for (const auto& e : gEntries) {
        oss << "[" << e.timestamp << "] [" << levelName(e.level) << "] [" << e.tag << "] " << e.message << "\n";
    }
    return oss.str();
}

void Logger::clear() {
    std::lock_guard<std::mutex> lock(gLogMutex);
    gEntries.clear();
}

} // namespace cvk
