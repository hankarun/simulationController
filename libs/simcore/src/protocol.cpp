#include "simcore/protocol.h"

#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <cmath>

namespace simcore::protocol {

using nlohmann::json;

namespace {

constexpr std::array<std::pair<AppState, const char*>, 8> kStateNames{{
    {AppState::Pending, "PENDING"},
    {AppState::Starting, "STARTING"},
    {AppState::Ready, "READY"},
    {AppState::Stopping, "STOPPING"},
    {AppState::Stopped, "STOPPED"},
    {AppState::Exited, "EXITED"},
    {AppState::Crashed, "CRASHED"},
    {AppState::Failed, "FAILED"},
}};

template <typename T>
T get(const json& j, const char* key, T fallback = {}) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null())
        return fallback;
    return it->get<T>();  // throws json::type_error on a wrong type -> decode error
}

AppStatus appStatusFrom(const json& j) {
    AppStatus s;
    s.appName = get<std::string>(j, "app_name");
    s.sessionId = get<std::string>(j, "session_id");
    const auto state = get<std::string>(j, "state", "PENDING");
    auto parsed = parseAppState(state);
    if (!parsed)
        throw std::invalid_argument("unknown app state '" + state + "'");
    s.state = *parsed;
    s.pid = get<std::uint32_t>(j, "pid");
    s.exitCode = get<int>(j, "exit_code");
    s.message = get<std::string>(j, "message");
    s.sinceMs = get<std::int64_t>(j, "since_ms");
    return s;
}

NetworkInterface interfaceFrom(const json& j) {
    return {get<std::string>(j, "name"), get<std::string>(j, "mac"),
            get<std::vector<std::string>>(j, "ipv4")};
}

json typed(const char* type) { return json{{"type", type}}; }

template <typename Variant, typename Build>
std::optional<Variant> decodeWith(std::string_view text, std::string* error, Build build) {
    try {
        const auto j = json::parse(text);
        if (!j.is_object())
            throw std::invalid_argument("message is not a JSON object");
        return build(j, get<std::string>(j, "type"));
    } catch (const std::exception& e) {
        if (error)
            *error = e.what();
        return std::nullopt;
    }
}

} // namespace

const char* toString(AppState state) {
    for (const auto& [s, name] : kStateNames)
        if (s == state)
            return name;
    return "UNSPECIFIED";
}

std::optional<AppState> parseAppState(std::string_view text) {
    for (const auto& [s, name] : kStateNames)
        if (text == name)
            return s;
    return std::nullopt;
}

const char* toString(PowerAction action) { return action == PowerAction::Shutdown ? "shutdown" : "restart"; }

bool isFinal(AppState state) {
    return state == AppState::Stopped || state == AppState::Exited || state == AppState::Crashed ||
           state == AppState::Failed;
}

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

void to_json(json& j, const AppStatus& s) {
    j = json{{"app_name", s.appName}, {"session_id", s.sessionId}, {"state", toString(s.state)},
             {"pid", s.pid},          {"exit_code", s.exitCode},   {"message", s.message},
             {"since_ms", s.sinceMs}};
}

void to_json(json& j, const NetworkInterface& n) { j = json{{"name", n.name}, {"mac", n.mac}, {"ipv4", n.ipv4}}; }

namespace {
json optNumber(double v) { return v < 0 ? json(nullptr) : json(std::round(v * 10) / 10); }  // 1 decimal
double numberFrom(const json& j, const char* key) { return get<double>(j, key, -1.0); }
} // namespace

void to_json(json& j, const Metrics& m) {
    json gpus = json::array();
    for (const auto& g : m.gpus)
        gpus.push_back({{"name", g.name},
                        {"load_percent", optNumber(g.loadPercent)},
                        {"temp_c", optNumber(g.tempC)},
                        {"mem_used_mb", optNumber(g.memUsedMb)},
                        {"mem_total_mb", optNumber(g.memTotalMb)}});
    j = json{{"cpu_percent", optNumber(m.cpuPercent)},
             {"cpu_temp_c", optNumber(m.cpuTempC)},
             {"mem_used_mb", optNumber(m.memUsedMb)},
             {"mem_total_mb", optNumber(m.memTotalMb)},
             {"disk_path", m.diskPath},
             {"disk_free_gb", optNumber(m.diskFreeGb)},
             {"disk_total_gb", optNumber(m.diskTotalGb)},
             {"uptime_s", m.uptimeS < 0 ? json(nullptr) : json(m.uptimeS)},
             {"os", m.os},
             {"cpu_model", m.cpuModel},
             {"cores", m.cores},
             {"gpus", gpus}};
}

namespace {
Metrics metricsFrom(const json& j) {
    Metrics m;
    m.cpuPercent = numberFrom(j, "cpu_percent");
    m.cpuTempC = numberFrom(j, "cpu_temp_c");
    m.memUsedMb = numberFrom(j, "mem_used_mb");
    m.memTotalMb = numberFrom(j, "mem_total_mb");
    m.diskPath = get<std::string>(j, "disk_path");
    m.diskFreeGb = numberFrom(j, "disk_free_gb");
    m.diskTotalGb = numberFrom(j, "disk_total_gb");
    m.uptimeS = get<std::int64_t>(j, "uptime_s", -1);
    m.os = get<std::string>(j, "os");
    m.cpuModel = get<std::string>(j, "cpu_model");
    m.cores = get<unsigned>(j, "cores");
    for (const auto& g : get<json>(j, "gpus", json::array()))
        m.gpus.push_back({get<std::string>(g, "name"), numberFrom(g, "load_percent"), numberFrom(g, "temp_c"),
                          numberFrom(g, "mem_used_mb"), numberFrom(g, "mem_total_mb")});
    return m;
}
} // namespace

// ---------------------------------------------------------------- agent -> orchestrator

std::string encode(const AgentMessage& msg) {
    json j;
    if (const auto* r = std::get_if<Register>(&msg)) {
        j = typed("register");
        j["protocol"] = r->protocol;
        j["agent_version"] = r->agentVersion;
        j["hostname"] = r->hostname;
        j["machine"] = r->machine;
        j["instance_id"] = r->instanceId;
        j["interfaces"] = r->interfaces;
        j["running_apps"] = r->runningApps;
    } else if (const auto* h = std::get_if<Heartbeat>(&msg)) {
        j = typed("heartbeat");
        j["seq"] = h->seq;
    } else if (const auto* c = std::get_if<CommandResult>(&msg)) {
        j = typed("command_result");
        j["request_id"] = c->requestId;
        j["ok"] = c->ok;
        j["error"] = c->error;
    } else if (const auto* m = std::get_if<Metrics>(&msg)) {
        j = *m;
        j["type"] = "metrics";
    } else {
        j = std::get<AppStatus>(msg);
        j["type"] = "app_status";
    }
    return j.dump();
}

std::optional<AgentMessage> decodeAgentMessage(std::string_view text, std::string* error) {
    return decodeWith<AgentMessage>(text, error, [](const json& j, const std::string& type) -> AgentMessage {
        if (type == "register") {
            Register r;
            r.protocol = get<unsigned>(j, "protocol");
            r.agentVersion = get<std::string>(j, "agent_version");
            r.hostname = get<std::string>(j, "hostname");
            r.machine = get<std::string>(j, "machine");
            r.instanceId = get<std::string>(j, "instance_id");
            for (const auto& i : get<json>(j, "interfaces", json::array()))
                r.interfaces.push_back(interfaceFrom(i));
            for (const auto& a : get<json>(j, "running_apps", json::array()))
                r.runningApps.push_back(appStatusFrom(a));
            return r;
        }
        if (type == "heartbeat")
            return Heartbeat{get<std::uint64_t>(j, "seq")};
        if (type == "app_status")
            return appStatusFrom(j);
        if (type == "metrics")
            return metricsFrom(j);
        if (type == "command_result")
            return CommandResult{get<std::string>(j, "request_id"), get<bool>(j, "ok"), get<std::string>(j, "error")};
        throw std::invalid_argument("unknown agent message type '" + type + "'");
    });
}

// ---------------------------------------------------------------- orchestrator -> agent

std::string encode(const OrchMessage& msg) {
    json j;
    if (const auto* a = std::get_if<AssignIdentity>(&msg)) {
        j = typed("assign");
        j["system_id"] = a->systemId;
        j["machine_id"] = a->machineId;
        j["reason"] = a->reason;
    } else if (const auto* s = std::get_if<StartApp>(&msg)) {
        j = typed("start_app");
        j["request_id"] = s->requestId;
        j["session_id"] = s->sessionId;
        j["app_name"] = s->appName;
        j["path"] = s->path;
        j["args"] = s->args;
        j["working_dir"] = s->workingDir;
        j["env"] = s->env;
        j["ready"] = {{"alive_for_s", s->ready.aliveForS},
                      {"tcp_port", s->ready.tcpPort},
                      {"timeout_s", s->ready.timeoutS}};
        j["kill_stale"] = s->killStale;
    } else if (const auto* p = std::get_if<Power>(&msg)) {
        j = typed("power");
        j["request_id"] = p->requestId;
        j["action"] = toString(p->action);
        j["delay_s"] = p->delayS;
    } else {
        const auto& st = std::get<StopApp>(msg);
        j = typed("stop_app");
        j["request_id"] = st.requestId;
        j["app_name"] = st.appName;
        j["graceful_timeout_s"] = st.gracefulTimeoutS;
    }
    return j.dump();
}

std::optional<OrchMessage> decodeOrchMessage(std::string_view text, std::string* error) {
    return decodeWith<OrchMessage>(text, error, [](const json& j, const std::string& type) -> OrchMessage {
        if (type == "assign")
            return AssignIdentity{get<std::string>(j, "system_id"), get<std::string>(j, "machine_id"),
                                  get<std::string>(j, "reason")};
        if (type == "start_app") {
            StartApp s;
            s.requestId = get<std::string>(j, "request_id");
            s.sessionId = get<std::string>(j, "session_id");
            s.appName = get<std::string>(j, "app_name");
            s.path = get<std::string>(j, "path");
            s.args = get<std::vector<std::string>>(j, "args");
            s.workingDir = get<std::string>(j, "working_dir");
            s.env = get<std::map<std::string, std::string>>(j, "env");
            const auto ready = get<json>(j, "ready", json::object());
            s.ready.aliveForS = get<unsigned>(ready, "alive_for_s");
            s.ready.tcpPort = get<unsigned short>(ready, "tcp_port");
            s.ready.timeoutS = get<unsigned>(ready, "timeout_s", s.ready.timeoutS);
            s.killStale = get<bool>(j, "kill_stale", true);
            if (s.appName.empty() || s.path.empty())
                throw std::invalid_argument("start_app needs app_name and path");
            return s;
        }
        if (type == "power") {
            Power p;
            p.requestId = get<std::string>(j, "request_id");
            const auto action = get<std::string>(j, "action");
            if (action == "shutdown")
                p.action = PowerAction::Shutdown;
            else if (action == "restart")
                p.action = PowerAction::Restart;
            else
                throw std::invalid_argument("unknown power action '" + action + "'");
            p.delayS = get<unsigned>(j, "delay_s", p.delayS);
            return p;
        }
        if (type == "stop_app") {
            StopApp s;
            s.requestId = get<std::string>(j, "request_id");
            s.appName = get<std::string>(j, "app_name");
            s.gracefulTimeoutS = get<unsigned>(j, "graceful_timeout_s", s.gracefulTimeoutS);
            return s;
        }
        throw std::invalid_argument("unknown orchestrator message type '" + type + "'");
    });
}

} // namespace simcore::protocol
