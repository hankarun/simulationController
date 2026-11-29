#pragma once

#include "session_runner.h"

#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace simorch {

// Several sessions at once, e.g. one per trainer station (plan section 8.1 "Reservation").
// A session reserves every machine its plan uses, all-or-nothing, for as long as it is active
// (starting, running or stopping). A start whose machines overlap an active session is refused.
// Each session runs in its own SessionRunner; agent reports are routed by machine, which is
// unambiguous because a machine belongs to at most one active session.
class SessionManager {
public:
    SessionManager(SessionRunner::Send send, SessionRunner::Online online, SessionRunner::Changed changed,
                   RunnerTiming timing = {}, std::size_t keepFinished = 10);
    ~SessionManager();  // stops every active session

    std::optional<std::string> start(Plan plan);
    std::optional<std::string> stop(const std::string& sessionId);
    void stopAllAndWait();

    bool anyActive() const;
    std::vector<SessionSnapshot> sessions() const;           // active first (oldest first), then finished (newest first)
    std::optional<SessionSnapshot> find(const std::string& sessionId) const;
    // Active session holding `machine`, if any.
    std::optional<std::pair<std::string, std::string>> holder(const std::string& machine) const;  // {id, station}
    // Error text if `machines` overlap an active session.
    std::optional<std::string> conflicts(const std::set<std::string>& machines) const;

    void onAppStatus(const std::string& machine, const simcore::protocol::AppStatus& status);
    void onMachineOffline(const std::string& machine);

private:
    struct Entry {
        std::shared_ptr<SessionRunner> runner;
        std::set<std::string> machines;
        std::string id;
        std::string station;
        std::uint64_t order = 0;  // start order
    };
    std::optional<std::string> conflictsLocked(const std::set<std::string>& machines) const;
    void prune();  // caller holds mutex_

    SessionRunner::Send send_;
    SessionRunner::Online online_;
    SessionRunner::Changed changed_;
    RunnerTiming timing_;
    std::size_t keepFinished_;

    mutable std::mutex mutex_;  // never held while calling into a runner that may call back
    std::vector<Entry> entries_;
    std::uint64_t counter_ = 0;
};

} // namespace simorch
