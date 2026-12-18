#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>

namespace nexus::core {

enum class LogLevel : std::uint8_t {
    Debug    = 0,
    Info     = 1,
    Warn     = 2,
    Error    = 3,
    Security = 4
};

class Logger {
public:
    static void setMinLevel(LogLevel level) noexcept {
        minLevel_ = level;
    }

    static void log(LogLevel level, std::string_view module, std::string_view message) {
        if (static_cast<int>(level) < static_cast<int>(minLevel_)) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const auto now = std::chrono::system_clock::now();
        const auto tt = std::chrono::system_clock::to_time_t(now);
        std::tm tmBuf{};
#if defined(_WIN32)
        localtime_s(&tmBuf, &tt);
#else
        localtime_r(&tt, &tmBuf);
#endif
        std::ostringstream oss;
        oss << "[" << std::put_time(&tmBuf, "%H:%M:%S") << "]"
            << "[" << levelTag(level) << "]"
            << "[" << module << "] "
            << message << "\n";

        if (level == LogLevel::Error || level == LogLevel::Security) {
            std::cerr << oss.str();
        } else {
            std::cout << oss.str();
        }
    }

    static void info(std::string_view module, std::string_view msg) {
        log(LogLevel::Info, module, msg);
    }

    static void warn(std::string_view module, std::string_view msg) {
        log(LogLevel::Warn, module, msg);
    }

    static void error(std::string_view module, std::string_view msg) {
        log(LogLevel::Error, module, msg);
    }

    static void security(std::string_view module, std::string_view msg) {
        log(LogLevel::Security, module, msg);
    }

private:
    static const char* levelTag(LogLevel level) noexcept {
        switch (level) {
            case LogLevel::Debug:    return "DEBUG";
            case LogLevel::Info:     return "INFO ";
            case LogLevel::Warn:     return "WARN ";
            case LogLevel::Error:    return "ERROR";
            case LogLevel::Security: return "SEC  ";
        }
        return "INFO ";
    }

    inline static std::mutex mutex_{};
    inline static LogLevel minLevel_{LogLevel::Info};
};

} // namespace nexus::core
