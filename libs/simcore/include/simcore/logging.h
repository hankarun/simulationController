#pragma once

#include <spdlog/spdlog.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace simcore::logging {

struct Options {
    std::string appName;              // logger name and log file stem
    std::filesystem::path logDir;     // empty = console only
    spdlog::level::level_enum level = spdlog::level::info;
    std::size_t maxFileSize = 10 * 1024 * 1024;
    std::size_t maxFiles = 5;
    std::size_t recentLines = 500;    // kept in memory for the web pages
};

// Sets up the default spdlog logger: console + optional rotating file + in-memory ring.
void init(const Options& options);

struct Line {
    std::int64_t timeMs = 0;          // milliseconds since epoch
    std::string level;                // "info", "warning", ...
    std::string text;
};

// Most recent log lines, oldest first (thread-safe).
std::vector<Line> recent();

} // namespace simcore::logging
