#pragma once

#include "simcore/protocol.h"
#include "simcore/sessions.h"

#include <string>
#include <vector>

namespace simorch {

struct PlannedApp {
    std::string machine;
    simcore::protocol::StartApp start;   // vars expanded, ready to send
    unsigned stopTimeoutS = 10;
};

struct Plan {
    std::string sessionId;
    std::string profile;
    std::string station;                         // who started it (request, else the profile's station)
    simcore::config::StartFailurePolicy onStartFailure = simcore::config::StartFailurePolicy::StopAll;
    std::vector<std::vector<PlannedApp>> steps;  // start in order, stop in reverse
};

// Expands a profile into the concrete start commands (plan section 8.2 step 5).
// Variables: system [vars], then profile vars, then {system_id}, {session_id}, {profile}.
simcore::config::Result<Plan> buildPlan(const simcore::config::SystemConfig& system,
                                        const simcore::config::Profile& profile, const std::string& sessionId);

} // namespace simorch
