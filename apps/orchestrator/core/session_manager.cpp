#include "session_manager.h"

#include <algorithm>

namespace simorch {

SessionManager::SessionManager(SessionRunner::Send send, SessionRunner::Online online, SessionRunner::Changed changed,
                               RunnerTiming timing, std::size_t keepFinished)
    : send_(std::move(send)), online_(std::move(online)), changed_(std::move(changed)), timing_(timing),
      keepFinished_(keepFinished) {}

SessionManager::~SessionManager() { stopAllAndWait(); }

std::optional<std::string> SessionManager::conflictsLocked(const std::set<std::string>& machines) const {
    std::string out;
    for (const auto& e : entries_) {
        if (!e.runner->active())
            continue;
        for (const auto& m : machines)
            if (e.machines.count(m))
                out += (out.empty() ? "" : "; ") + m + " is in use by session " + e.id +
                       (e.station.empty() ? "" : " (" + e.station + ")");
    }
    if (out.empty())
        return std::nullopt;
    return out;
}

std::optional<std::string> SessionManager::conflicts(const std::set<std::string>& machines) const {
    std::lock_guard lock(mutex_);
    return conflictsLocked(machines);
}

std::optional<std::string> SessionManager::start(Plan plan) {
    std::set<std::string> machines;
    for (const auto& step : plan.steps)
        for (const auto& a : step)
            machines.insert(a.machine);

    std::lock_guard lock(mutex_);  // serializes starts, so two trainers cannot reserve the same PC
    if (auto c = conflictsLocked(machines))
        return c;
    Entry e;
    e.runner = std::make_shared<SessionRunner>(send_, online_, changed_, timing_);
    e.machines = std::move(machines);
    e.id = plan.sessionId;
    e.station = plan.station;
    e.order = ++counter_;
    // Agent reports for the new session wait on mutex_ until the entry is in entries_ (below).
    if (auto err = e.runner->start(std::move(plan)))
        return err;
    entries_.push_back(std::move(e));
    prune();
    return std::nullopt;
}

std::optional<std::string> SessionManager::stop(const std::string& sessionId) {
    std::shared_ptr<SessionRunner> runner;
    {
        std::lock_guard lock(mutex_);
        for (const auto& e : entries_)
            if (e.id == sessionId)
                runner = e.runner;
    }
    if (!runner)
        return "unknown session " + sessionId;
    if (!runner->stop(sessionId))
        return "session " + sessionId + " is not active";
    return std::nullopt;
}

void SessionManager::stopAllAndWait() {
    std::vector<std::shared_ptr<SessionRunner>> runners;
    {
        std::lock_guard lock(mutex_);
        for (const auto& e : entries_)
            runners.push_back(e.runner);
    }
    for (auto& r : runners)
        r->stop({});  // all stop in parallel
    for (auto& r : runners)
        r->stopAndWait();
}

bool SessionManager::anyActive() const {
    std::lock_guard lock(mutex_);
    return std::any_of(entries_.begin(), entries_.end(), [](const Entry& e) { return e.runner->active(); });
}

std::vector<SessionSnapshot> SessionManager::sessions() const {
    std::vector<std::pair<std::uint64_t, std::shared_ptr<SessionRunner>>> runners;
    {
        std::lock_guard lock(mutex_);
        for (const auto& e : entries_)
            runners.emplace_back(e.order, e.runner);
    }
    std::vector<std::pair<std::uint64_t, SessionSnapshot>> active, done;
    for (const auto& [order, r] : runners)
        (r->active() ? active : done).emplace_back(order, r->snapshot());
    std::sort(active.begin(), active.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::sort(done.begin(), done.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<SessionSnapshot> out;
    for (auto& [o, s] : active)
        out.push_back(std::move(s));
    for (auto& [o, s] : done)
        out.push_back(std::move(s));
    return out;
}

std::optional<SessionSnapshot> SessionManager::find(const std::string& sessionId) const {
    std::lock_guard lock(mutex_);
    for (const auto& e : entries_)
        if (e.id == sessionId)
            return e.runner->snapshot();
    return std::nullopt;
}

std::optional<std::pair<std::string, std::string>> SessionManager::holder(const std::string& machine) const {
    std::lock_guard lock(mutex_);
    for (const auto& e : entries_)
        if (e.runner->active() && e.machines.count(machine))
            return std::make_pair(e.id, e.station);
    return std::nullopt;
}

void SessionManager::onAppStatus(const std::string& machine, const simcore::protocol::AppStatus& status) {
    std::vector<std::shared_ptr<SessionRunner>> targets;
    {
        std::lock_guard lock(mutex_);
        for (const auto& e : entries_)
            if (e.machines.count(machine))
                targets.push_back(e.runner);  // runners ignore reports for other session ids
    }
    for (auto& r : targets)
        r->onAppStatus(machine, status);
}

void SessionManager::onMachineOffline(const std::string& machine) {
    std::vector<std::shared_ptr<SessionRunner>> targets;
    {
        std::lock_guard lock(mutex_);
        for (const auto& e : entries_)
            if (e.runner->active() && e.machines.count(machine))
                targets.push_back(e.runner);
    }
    for (auto& r : targets)
        r->onMachineOffline(machine);
}

void SessionManager::prune() {
    std::vector<std::size_t> finished;
    for (std::size_t i = 0; i < entries_.size(); ++i)
        if (!entries_[i].runner->active())
            finished.push_back(i);
    if (finished.size() <= keepFinished_)
        return;
    // Oldest finished sessions go first.
    std::sort(finished.begin(), finished.end(), [&](auto a, auto b) { return entries_[a].order < entries_[b].order; });
    finished.resize(finished.size() - keepFinished_);
    std::sort(finished.rbegin(), finished.rend());
    for (auto i : finished)
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(i));
}

} // namespace simorch
