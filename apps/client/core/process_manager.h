#pragma once

#include "child_process.h"

#include "simcore/protocol.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace simclient {

// Starts, watches and stops the simulation apps on this PC (plan section 3.1).
// Apps are keyed by name: one instance per name. Every state change is reported through the
// callback (from a worker thread), so the orchestrator always learns the outcome of a command:
//
//   start_app -> STARTING -> READY                      (readiness check passed)
//                         -> FAILED                     (cannot launch / readiness timeout)
//                         -> EXITED / CRASHED           (ended by itself: code 0 / non-zero or signal)
//   stop_app  -> STOPPING -> STOPPED                    (killed after graceful_timeout_s if needed)
class ProcessManager {
public:
    using StatusCallback = std::function<void(const simcore::protocol::AppStatus&)>;

    // stdout/stderr of each app is appended to <outputDir>/<app>.log.
    explicit ProcessManager(std::filesystem::path outputDir);
    ~ProcessManager();  // kills whatever is still running
    ProcessManager(const ProcessManager&) = delete;
    ProcessManager& operator=(const ProcessManager&) = delete;

    void setCallback(StatusCallback callback);  // call before the first start()

    void start(const simcore::protocol::StartApp& cmd);
    void stop(const simcore::protocol::StopApp& cmd);
    // Stops every app gracefully, waits up to `timeout`, then kills the rest. Blocking.
    void stopAll(std::chrono::milliseconds timeout);

    // Latest status of every app this agent started (running or not).
    std::vector<simcore::protocol::AppStatus> list() const;
    // Only the ones whose process is still alive (for Register.running_apps).
    std::vector<simcore::protocol::AppStatus> running() const;

private:
    using Clock = std::chrono::steady_clock;
    struct App {
        simcore::protocol::StartApp spec;
        process::Child child;
        simcore::protocol::AppStatus status;
        bool alive = false;
        Clock::time_point startedAt;
        Clock::time_point stopDeadline;
        bool stopRequested = false;
        bool killed = false;
    };

    void run();
    // Changes state and queues a callback. Caller holds mutex_.
    void setState(App& app, simcore::protocol::AppState state, std::string message = {});
    void flush();          // delivers queued callbacks; caller must NOT hold mutex_
    void startLocked(const simcore::protocol::StartApp& cmd);  // caller holds mutex_
    void killAndReap(App& app);                                 // caller holds mutex_

    std::filesystem::path outputDir_;
    StatusCallback callback_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::map<std::string, App> apps_;
    std::vector<simcore::protocol::AppStatus> pending_;  // queued callbacks
    std::mutex callbackMutex_;                           // keeps callbacks in order
    std::atomic<bool> running_{true};
    std::thread thread_;
};

} // namespace simclient
