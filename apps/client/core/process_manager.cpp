#include "process_manager.h"

#include <spdlog/spdlog.h>

namespace simclient {

using simcore::protocol::AppState;
using simcore::protocol::AppStatus;
using namespace std::chrono_literals;

namespace {
constexpr auto kTick = 100ms;
}

ProcessManager::ProcessManager(std::filesystem::path outputDir)
    : outputDir_(std::move(outputDir)), thread_(&ProcessManager::run, this) {}

ProcessManager::~ProcessManager() {
    running_ = false;
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
    std::lock_guard lock(mutex_);
    for (auto& [name, app] : apps_) {
        if (app.alive) {
            process::kill(app.child);
            for (int i = 0; i < 100 && !process::poll(app.child); ++i)
                std::this_thread::sleep_for(10ms);
            process::release(app.child);
        }
    }
}

void ProcessManager::setCallback(StatusCallback callback) { callback_ = std::move(callback); }

void ProcessManager::setState(App& app, AppState state, std::string message) {
    app.status.state = state;
    app.status.message = std::move(message);
    app.status.sinceMs = simcore::protocol::nowMs();
    pending_.push_back(app.status);
}

void ProcessManager::flush() {
    std::lock_guard order(callbackMutex_);
    std::vector<AppStatus> batch;
    {
        std::lock_guard lock(mutex_);
        batch.swap(pending_);
    }
    for (const auto& s : batch) {
        spdlog::info("app {}: {}{}{}", s.appName, simcore::protocol::toString(s.state),
                     s.message.empty() ? "" : " - ", s.message);
        if (callback_)
            callback_(s);
    }
}

void ProcessManager::killAndReap(App& app) {
    process::kill(app.child);
    std::optional<process::Exit> exit;
    for (int i = 0; i < 200 && !(exit = process::poll(app.child)); ++i)
        std::this_thread::sleep_for(10ms);
    process::release(app.child);
    app.alive = false;
    app.status.exitCode = exit ? exit->code : -1;
}

void ProcessManager::start(const simcore::protocol::StartApp& cmd) {
    {
        std::lock_guard lock(mutex_);
        startLocked(cmd);
    }
    flush();
    cv_.notify_all();
}

void ProcessManager::startLocked(const simcore::protocol::StartApp& cmd) {
    auto it = apps_.find(cmd.appName);
    if (it != apps_.end() && it->second.alive) {
        if (!cmd.killStale) {
            AppStatus s = it->second.status;
            s.sessionId = cmd.sessionId;
            s.state = AppState::Failed;
            s.message = "already running (pid " + std::to_string(s.pid) + ")";
            s.sinceMs = simcore::protocol::nowMs();
            pending_.push_back(s);
            return;
        }
        spdlog::info("app {}: killing stale instance (pid {})", cmd.appName, it->second.status.pid);
        killAndReap(it->second);
        setState(it->second, AppState::Stopped, "replaced by a new start");
    }

    App app;
    app.spec = cmd;
    app.status.appName = cmd.appName;
    app.status.sessionId = cmd.sessionId;

    process::LaunchSpec launch{cmd.path, cmd.args, cmd.workingDir, cmd.env,
                               outputDir_.empty() ? std::filesystem::path{} : outputDir_ / (cmd.appName + ".log")};
    std::string error;
    if (!process::spawn(launch, app.child, error)) {
        setState(app, AppState::Failed, error);
    } else {
        app.alive = true;
        app.startedAt = Clock::now();
        app.status.pid = app.child.pid;
        setState(app, AppState::Starting);
        if (cmd.ready.aliveForS == 0 && cmd.ready.tcpPort == 0)
            setState(app, AppState::Ready);
    }
    apps_[cmd.appName] = std::move(app);
}

void ProcessManager::stop(const simcore::protocol::StopApp& cmd) {
    {
        std::lock_guard lock(mutex_);
        auto it = apps_.find(cmd.appName);
        if (it == apps_.end()) {
            AppStatus s;
            s.appName = cmd.appName;
            s.state = AppState::Stopped;
            s.message = "not running";
            s.sinceMs = simcore::protocol::nowMs();
            pending_.push_back(s);
        } else if (!it->second.alive) {
            pending_.push_back(it->second.status);  // already ended: report how
        } else if (!it->second.stopRequested) {
            auto& app = it->second;
            app.stopRequested = true;
            app.stopDeadline = Clock::now() + std::chrono::seconds(cmd.gracefulTimeoutS);
            if (cmd.gracefulTimeoutS == 0) {
                process::kill(app.child);
                app.killed = true;
            } else {
                process::requestStop(app.child);
            }
            setState(app, AppState::Stopping);
        }
    }
    flush();
    cv_.notify_all();
}

void ProcessManager::stopAll(std::chrono::milliseconds timeout) {
    {
        std::lock_guard lock(mutex_);
        for (auto& [name, app] : apps_) {
            if (!app.alive || app.stopRequested)
                continue;
            app.stopRequested = true;
            app.stopDeadline = Clock::now() + timeout;
            process::requestStop(app.child);
            setState(app, AppState::Stopping);
        }
    }
    flush();

    const auto giveUp = Clock::now() + timeout + 3s;  // supervisor force-kills at the deadline
    std::unique_lock lock(mutex_);
    while (Clock::now() < giveUp) {
        bool any = false;
        for (const auto& [name, app] : apps_)
            any = any || app.alive;
        if (!any)
            break;
        cv_.wait_for(lock, 50ms);
    }
}

std::vector<AppStatus> ProcessManager::list() const {
    std::lock_guard lock(mutex_);
    std::vector<AppStatus> out;
    for (const auto& [name, app] : apps_)
        out.push_back(app.status);
    return out;
}

std::vector<AppStatus> ProcessManager::running() const {
    std::lock_guard lock(mutex_);
    std::vector<AppStatus> out;
    for (const auto& [name, app] : apps_)
        if (app.alive)
            out.push_back(app.status);
    return out;
}

void ProcessManager::run() {
    while (running_) {
        {
            std::unique_lock lock(mutex_);
            cv_.wait_for(lock, kTick, [this] { return !running_.load(); });
            if (!running_)
                break;

            const auto now = Clock::now();
            for (auto& [name, app] : apps_) {
                if (!app.alive)
                    continue;

                if (auto exit = process::poll(app.child)) {
                    process::release(app.child);
                    app.alive = false;
                    app.status.exitCode = exit->code;
                    if (app.status.state == AppState::Failed) {
                        // readiness timeout: we killed it, keep FAILED
                    } else if (app.stopRequested) {
                        setState(app, AppState::Stopped,
                                 app.killed ? "killed after graceful timeout" : "");
                    } else if (exit->abnormal) {
                        setState(app, AppState::Crashed, "exit code " + std::to_string(exit->code));
                    } else {
                        setState(app, AppState::Exited, "exit code 0");
                    }
                    continue;
                }

                if (app.stopRequested) {
                    if (!app.killed && now >= app.stopDeadline) {
                        spdlog::warn("app {}: did not stop in time, killing", name);
                        process::kill(app.child);
                        app.killed = true;
                    }
                    continue;
                }

                if (app.status.state == AppState::Starting) {
                    const auto& r = app.spec.ready;
                    const auto elapsed = now - app.startedAt;
                    if (elapsed >= std::chrono::seconds(r.aliveForS) && (r.tcpPort == 0 || process::tcpPortOpen(r.tcpPort))) {
                        setState(app, AppState::Ready);
                    } else if (r.tcpPort != 0 && elapsed >= std::chrono::seconds(r.timeoutS)) {
                        setState(app, AppState::Failed,
                                 "port " + std::to_string(r.tcpPort) + " not open after " + std::to_string(r.timeoutS) + " s");
                        app.stopRequested = true;
                        app.killed = true;
                        process::kill(app.child);
                    }
                }
            }
        }
        flush();
        cv_.notify_all();  // wake stopAll()
    }
}

} // namespace simclient
