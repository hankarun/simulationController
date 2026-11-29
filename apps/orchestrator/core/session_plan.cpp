#include "session_plan.h"

#include <set>

namespace simorch {

using simcore::config::ConfigError;
using simcore::config::expandVars;

simcore::config::Result<Plan> buildPlan(const simcore::config::SystemConfig& system,
                                        const simcore::config::Profile& profile, const std::string& sessionId) {
    if (!profile.error.empty())
        return ConfigError{profile.error};

    auto steps = simcore::config::startSteps(profile);
    if (auto* err = std::get_if<ConfigError>(&steps))
        return *err;

    auto vars = system.vars;
    for (const auto& [k, v] : profile.vars)
        vars[k] = v;
    vars["system_id"] = system.id;
    vars["session_id"] = sessionId;
    vars["profile"] = profile.name;

    Plan plan;
    plan.sessionId = sessionId;
    plan.profile = profile.name;
    plan.station = profile.station;
    plan.onStartFailure = profile.onStartFailure;

    std::vector<std::string> unknown;
    for (const auto& step : std::get<0>(steps)) {
        std::vector<PlannedApp> out;
        for (const auto* app : step) {
            PlannedApp p;
            p.machine = app->machine;
            p.stopTimeoutS = app->stopTimeoutS;
            auto& s = p.start;
            s.sessionId = sessionId;
            s.appName = app->name;
            s.path = expandVars(app->path, vars, &unknown);
            for (const auto& a : app->args)
                s.args.push_back(expandVars(a, vars, &unknown));
            s.workingDir = expandVars(app->workingDir, vars, &unknown);
            for (const auto& [k, v] : app->env)
                s.env[k] = expandVars(v, vars, &unknown);
            s.ready.aliveForS = app->readyAliveForS;
            s.ready.tcpPort = app->readyTcpPort;
            s.ready.timeoutS = app->readyTimeoutS;
            out.push_back(std::move(p));
        }
        plan.steps.push_back(std::move(out));
    }

    if (!unknown.empty()) {
        std::set<std::string> names(unknown.begin(), unknown.end());
        std::string list;
        for (const auto& n : names)
            list += (list.empty() ? "{" : ", {") + n + "}";
        return ConfigError{"unknown variables: " + list};
    }
    return plan;
}

} // namespace simorch
