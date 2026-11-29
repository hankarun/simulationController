#pragma once

#include "session_plan.h"

#include "simcore/protocol.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace simorch {

enum class SessionState { Starting, Running, Stopping, Stopped, Failed };
const char* toString(SessionState state);

struct SessionApp {
    std::string machine;
    std::string app;
    unsigned step = 0;                                // 1-based
    simcore::protocol::AppStatus status;              // PENDING until the agent reports
    bool sent = false;                                // start_app was sent
};

struct SessionSnapshot {
    std::string id;
    std::string profile;
    std::string station;
    SessionState state = SessionState::Stopped;
    unsigned step = 0;                                // step being started / stopped (1-based)
    unsigned totalSteps = 0;
    std::string message;
    std::int64_t startedMs = 0;
    std::vector<SessionApp> apps;
};

// Extra wait on top of the per-app ready / stop timeouts before a step counts as timed out.
struct RunnerTiming {
    std::chrono::milliseconds startSlack{5000};
    std::chrono::milliseconds stopSlack{5000};
};

// Runs one session (plan sections 8.2 / 8.3):
//   start: step by step, send start_app to every app of the step, wait until all are READY;
//          on a failure either stop everything (stop_all) or leave the started apps (keep_running)
//   stop:  steps in reverse, stop_app with each app's graceful timeout, wait until all have ended
// Talks to agents only through the two callbacks, so it can be tested without a network.
class SessionRunner {
public:
    using Send = std::function<bool(const std::string& machine, const simcore::protocol::OrchMessage& msg)>;
    using Online = std::function<bool(const std::string& machine)>;
    using Changed = std::function<void()>;            // snapshot changed (any thread)

    SessionRunner(Send send, Online online, Changed changed, RunnerTiming timing = {});
    ~SessionRunner();                                 // stops a running session first
    SessionRunner(const SessionRunner&) = delete;
    SessionRunner& operator=(const SessionRunner&) = delete;

    // Starts the plan in the background. Error if this runner is busy or a machine is offline.
    // Several sessions run side by side through SessionManager, one runner each.
    std::optional<std::string> start(Plan plan);
    // Requests the active session to stop (also aborts a start in progress). False if no such session.
    bool stop(const std::string& sessionId);
    // Stops the active session and waits for it (shutdown).
    void stopAndWait();

    bool active() const;                              // starting, running or stopping
    SessionSnapshot snapshot() const;                 // last session, also after it ended

    // Inputs from the agent connections.
    void onAppStatus(const std::string& machine, const simcore::protocol::AppStatus& status);
    void onMachineOffline(const std::string& machine);

private:
    void run();
    bool startStep(std::size_t index);                // true if all apps of the step are READY
    void stopAll();
    // Waits until pred() (called with mutex_ held) or the deadline; false on timeout/stop request.
    template <typename Pred>
    bool waitUntil(std::unique_lock<std::mutex>& lock, std::chrono::steady_clock::time_point deadline,
                   Pred pred, bool abortOnStop);
    SessionApp* find(const std::string& machine, const std::string& app);
    void notify();

    Send send_;
    Online online_;
    Changed changed_;
    RunnerTiming timing_;

    std::mutex opMutex_;                              // serializes start() / stopAndWait()
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    Plan plan_;
    std::set<std::string> offline_;                   // machines that dropped during the session
    SessionSnapshot session_;
    bool active_ = false;
    bool stopRequested_ = false;
    std::thread worker_;
    std::atomic<unsigned> requestSeq_{0};
};

} // namespace simorch
