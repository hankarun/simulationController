#include "session_runner.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <set>

namespace simorch {

using simcore::protocol::AppState;
using simcore::protocol::isFinal;
using Clock = std::chrono::steady_clock;

const char* toString(SessionState state) {
    switch (state) {
    case SessionState::Starting: return "STARTING";
    case SessionState::Running:  return "RUNNING";
    case SessionState::Stopping: return "STOPPING";
    case SessionState::Stopped:  return "STOPPED";
    case SessionState::Failed:   return "FAILED";
    }
    return "?";
}

SessionRunner::SessionRunner(Send send, Online online, Changed changed, RunnerTiming timing)
    : send_(std::move(send)), online_(std::move(online)), changed_(std::move(changed)), timing_(timing) {}

SessionRunner::~SessionRunner() { stopAndWait(); }

void SessionRunner::notify() {
    if (changed_)
        changed_();
}

SessionApp* SessionRunner::find(const std::string& machine, const std::string& app) {
    for (auto& a : session_.apps)
        if (a.machine == machine && a.app == app)
            return &a;
    return nullptr;
}

template <typename Pred>
bool SessionRunner::waitUntil(std::unique_lock<std::mutex>& lock, Clock::time_point deadline, Pred pred,
                              bool abortOnStop) {
    while (!pred()) {
        if (abortOnStop && stopRequested_)
            return false;
        if (cv_.wait_until(lock, deadline) == std::cv_status::timeout)
            return pred();
    }
    return true;
}

std::optional<std::string> SessionRunner::start(Plan plan) {
    std::lock_guard op(opMutex_);

    std::set<std::string> offline;
    for (const auto& step : plan.steps)
        for (const auto& app : step)
            if (!online_ || !online_(app.machine))
                offline.insert(app.machine);
    if (!offline.empty()) {
        std::string list;
        for (const auto& m : offline)
            list += (list.empty() ? "" : ", ") + m;
        return "not online: " + list;
    }

    {
        std::lock_guard lock(mutex_);
        if (active_)
            return "session " + session_.id + " is still " + std::string(toString(session_.state));
    }
    if (worker_.joinable())
        worker_.join();  // previous session has ended; its thread is finishing

    {
        std::lock_guard lock(mutex_);
        session_ = {};
        session_.id = plan.sessionId;
        session_.profile = plan.profile;
        session_.station = plan.station;
        session_.state = SessionState::Starting;
        session_.totalSteps = static_cast<unsigned>(plan.steps.size());
        session_.startedMs = simcore::protocol::nowMs();
        for (std::size_t i = 0; i < plan.steps.size(); ++i) {
            for (const auto& p : plan.steps[i]) {
                SessionApp a;
                a.machine = p.machine;
                a.app = p.start.appName;
                a.step = static_cast<unsigned>(i + 1);
                a.status.appName = p.start.appName;
                a.status.sessionId = plan.sessionId;
                session_.apps.push_back(std::move(a));
            }
        }
        plan_ = std::move(plan);
        offline_.clear();
        active_ = true;
        stopRequested_ = false;
        worker_ = std::thread(&SessionRunner::run, this);
    }
    spdlog::info("session {}: starting profile '{}'", plan_.sessionId, plan_.profile);
    notify();
    return std::nullopt;
}

bool SessionRunner::stop(const std::string& sessionId) {
    {
        std::lock_guard lock(mutex_);
        if (!active_ || (!sessionId.empty() && sessionId != session_.id))
            return false;
        if (stopRequested_)
            return true;
        stopRequested_ = true;
        spdlog::info("session {}: stop requested", session_.id);
    }
    cv_.notify_all();
    return true;
}

void SessionRunner::stopAndWait() {
    std::lock_guard op(opMutex_);
    stop({});
    if (worker_.joinable())
        worker_.join();
}

bool SessionRunner::active() const {
    std::lock_guard lock(mutex_);
    return active_;
}

SessionSnapshot SessionRunner::snapshot() const {
    std::lock_guard lock(mutex_);
    return session_;
}

void SessionRunner::onAppStatus(const std::string& machine, const simcore::protocol::AppStatus& status) {
    {
        std::lock_guard lock(mutex_);
        offline_.erase(machine);
        auto* app = find(machine, status.appName);
        // Ignore reports about other sessions (e.g. a stale instance replaced by this start).
        if (!app || (!status.sessionId.empty() && status.sessionId != session_.id))
            return;
        const auto previous = app->status.state;
        app->status = status;
        app->status.sessionId = session_.id;
        if (session_.state == SessionState::Running && !isFinal(previous) && isFinal(status.state)) {
            session_.message = app->app + " on " + machine + " " +
                               simcore::protocol::toString(status.state) +
                               (status.message.empty() ? "" : " (" + status.message + ")");
            spdlog::warn("session {}: {}", session_.id, session_.message);
        }
    }
    cv_.notify_all();
    notify();
}

void SessionRunner::onMachineOffline(const std::string& machine) {
    {
        std::lock_guard lock(mutex_);
        offline_.insert(machine);
        for (auto& a : session_.apps)
            if (a.machine == machine && a.sent && !isFinal(a.status.state))
                a.status.message = "machine offline";
    }
    cv_.notify_all();
    notify();
}

bool SessionRunner::startStep(std::size_t index) {
    const auto& step = plan_.steps[index];
    std::vector<simcore::protocol::StartApp> cmds;
    auto slowest = std::chrono::seconds(0);
    {
        std::lock_guard lock(mutex_);
        session_.step = static_cast<unsigned>(index + 1);
        for (const auto& p : step) {
            auto cmd = p.start;
            cmd.requestId = "r" + std::to_string(++requestSeq_);
            cmds.push_back(cmd);
            find(p.machine, cmd.appName)->sent = true;
            const auto& r = cmd.ready;
            slowest = std::max(slowest, std::chrono::seconds(r.tcpPort ? r.timeoutS : r.aliveForS));
        }
    }
    notify();

    for (std::size_t i = 0; i < step.size(); ++i) {
        if (!send_(step[i].machine, cmds[i])) {
            std::lock_guard lock(mutex_);
            auto* a = find(step[i].machine, cmds[i].appName);
            a->status.state = AppState::Failed;
            a->status.message = "machine offline";
        }
    }

    std::unique_lock lock(mutex_);
    auto stepApps = [&] {
        std::vector<SessionApp*> out;
        for (const auto& p : step)
            out.push_back(find(p.machine, p.start.appName));
        return out;
    };
    const auto settled = [&] {
        for (auto* a : stepApps())
            if (a->status.state != AppState::Ready && !isFinal(a->status.state) && !offline_.count(a->machine))
                return false;
        return true;
    };
    waitUntil(lock, Clock::now() + slowest + timing_.startSlack, settled, true);
    if (stopRequested_)
        return false;

    for (auto* a : stepApps()) {
        if (a->status.state == AppState::Ready)
            continue;
        std::string why;
        if (offline_.count(a->machine))
            why = "machine went offline";
        else if (isFinal(a->status.state))
            why = std::string(simcore::protocol::toString(a->status.state)) +
                  (a->status.message.empty() ? "" : " (" + a->status.message + ")");
        else
            why = "not ready in time (" + std::string(simcore::protocol::toString(a->status.state)) + ")";
        session_.message = "step " + std::to_string(index + 1) + ": " + a->app + " on " + a->machine + " " + why;
        spdlog::error("session {}: {}", session_.id, session_.message);
        return false;
    }
    return true;
}

void SessionRunner::stopAll() {
    for (std::size_t i = plan_.steps.size(); i-- > 0;) {
        const auto& step = plan_.steps[i];
        std::vector<const PlannedApp*> targets;
        auto slowest = std::chrono::seconds(0);
        {
            std::lock_guard lock(mutex_);
            session_.step = static_cast<unsigned>(i + 1);
            for (const auto& p : step) {
                const auto* a = find(p.machine, p.start.appName);
                if (a->sent && !isFinal(a->status.state) && !offline_.count(p.machine)) {
                    targets.push_back(&p);
                    slowest = std::max(slowest, std::chrono::seconds(p.stopTimeoutS));
                }
            }
        }
        if (targets.empty())
            continue;
        notify();

        for (const auto* p : targets) {
            simcore::protocol::StopApp cmd;
            cmd.requestId = "r" + std::to_string(++requestSeq_);
            cmd.appName = p->start.appName;
            cmd.gracefulTimeoutS = p->stopTimeoutS;
            if (!send_(p->machine, cmd)) {
                std::lock_guard lock(mutex_);
                find(p->machine, cmd.appName)->status.message = "machine offline, could not stop";
            }
        }

        std::unique_lock lock(mutex_);
        const auto done = [&] {
            for (const auto* p : targets) {
                const auto* a = find(p->machine, p->start.appName);
                if (!isFinal(a->status.state) && !offline_.count(p->machine))
                    return false;
            }
            return true;
        };
        if (!waitUntil(lock, Clock::now() + slowest + timing_.stopSlack, done, false)) {
            for (const auto* p : targets) {
                auto* a = find(p->machine, p->start.appName);
                if (!isFinal(a->status.state))
                    a->status.message = "no answer to stop";
            }
        }
    }
}

void SessionRunner::run() {
    bool ok = true;
    for (std::size_t i = 0; i < plan_.steps.size() && ok; ++i)
        ok = startStep(i);

    bool failed = false;
    {
        std::unique_lock lock(mutex_);
        if (!stopRequested_) {
            if (ok) {
                session_.state = SessionState::Running;
                session_.message.clear();
                spdlog::info("session {}: all {} apps ready", session_.id, session_.apps.size());
            } else {
                failed = true;
                session_.state = plan_.onStartFailure == simcore::config::StartFailurePolicy::StopAll
                                     ? SessionState::Stopping
                                     : SessionState::Failed;
            }
            lock.unlock();
            notify();
            lock.lock();
            // Running (or failed with keep_running): wait for the stop request.
            if (session_.state != SessionState::Stopping)
                cv_.wait(lock, [this] { return stopRequested_; });
        }
        session_.state = SessionState::Stopping;
    }
    notify();

    stopAll();

    {
        std::lock_guard lock(mutex_);
        for (auto& a : session_.apps)
            if (!a.sent)
                a.status.message = "not started";
        const bool stopAllPolicy = plan_.onStartFailure == simcore::config::StartFailurePolicy::StopAll;
        session_.state = failed && stopAllPolicy ? SessionState::Failed : SessionState::Stopped;
        session_.step = 0;
        spdlog::info("session {}: {}", session_.id, toString(session_.state));
        active_ = false;  // last access to shared state from this thread
    }
    notify();
}

} // namespace simorch
