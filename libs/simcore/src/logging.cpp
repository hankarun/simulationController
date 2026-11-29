#include "simcore/logging.h"

#include <spdlog/sinks/callback_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <deque>
#include <mutex>

namespace simcore::logging {

namespace {

std::mutex g_mutex;
std::deque<Line> g_recent;
std::size_t g_maxRecent = 500;

void remember(const spdlog::details::log_msg& msg) {
    Line line;
    line.timeMs = std::chrono::duration_cast<std::chrono::milliseconds>(msg.time.time_since_epoch()).count();
    const auto lvl = spdlog::level::to_string_view(msg.level);
    line.level.assign(lvl.data(), lvl.size());
    line.text.assign(msg.payload.data(), msg.payload.size());

    std::lock_guard lock(g_mutex);
    g_recent.push_back(std::move(line));
    while (g_recent.size() > g_maxRecent)
        g_recent.pop_front();
}

} // namespace

void init(const Options& options) {
    {
        std::lock_guard lock(g_mutex);
        g_maxRecent = options.recentLines;
    }

    std::vector<spdlog::sink_ptr> sinks;
    sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
    sinks.push_back(std::make_shared<spdlog::sinks::callback_sink_mt>(remember));

    if (!options.logDir.empty()) {
        std::filesystem::create_directories(options.logDir);
        const auto file = options.logDir / (options.appName + ".log");
        sinks.push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
            file.string(), options.maxFileSize, options.maxFiles));
    }

    auto logger = std::make_shared<spdlog::logger>(options.appName, sinks.begin(), sinks.end());
    logger->set_level(options.level);
    logger->set_pattern("%Y-%m-%d %H:%M:%S.%e [%^%l%$] [%n] %v");
    logger->flush_on(spdlog::level::warn);
    spdlog::set_default_logger(std::move(logger));
}

std::vector<Line> recent() {
    std::lock_guard lock(g_mutex);
    return {g_recent.begin(), g_recent.end()};
}

} // namespace simcore::logging
