#pragma once

// Agent <-> orchestrator control messages (plan section 6.3, agent.proto).
//
// For now each WebSocket text frame on /agent/control carries one JSON object with a "type"
// field. Names and fields mirror AgentToOrch / OrchToAgent in proto/agent.proto, so switching
// to protobuf frames later only changes encode()/decode().
//
//   agent -> orch:  register, heartbeat, app_status, command_result
//   orch -> agent:  assign, start_app, stop_app, power
//
// Handshake: the agent sends `register` first; the orchestrator answers with `assign`
// (or closes the connection if the protocol major version differs).

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace simcore::protocol {

enum class AppState { Pending, Starting, Ready, Stopping, Stopped, Exited, Crashed, Failed };

const char* toString(AppState state);  // "PENDING", "READY", ... (proto enum names without prefix)
std::optional<AppState> parseAppState(std::string_view text);
bool isFinal(AppState state);          // the process is gone: STOPPED, EXITED, CRASHED, FAILED

struct NetworkInterface {
    std::string name;
    std::string mac;                   // "00:1a:2b:3c:4d:01", lower case
    std::vector<std::string> ipv4;
};

struct AppStatus {
    std::string appName;
    std::string sessionId;
    AppState state = AppState::Pending;
    std::uint32_t pid = 0;
    int exitCode = 0;
    std::string message;
    std::int64_t sinceMs = 0;          // ms since epoch of the last state change
};

// ---------------------------------------------------------------- agent -> orchestrator

struct Register {
    unsigned protocol = 0;             // simcore::kProtocolMajor of the agent
    std::string agentVersion;
    std::string hostname;
    std::string machine;               // optional identity override from agent.toml (test benches)
    std::string instanceId;            // random per agent process: tells a reconnect from a duplicate
    std::vector<NetworkInterface> interfaces;
    std::vector<AppStatus> runningApps;  // lets a restarted orchestrator re-adopt them
};

struct Heartbeat {
    std::uint64_t seq = 0;
};

// Answer to a command that has no app_status (power).
struct CommandResult {
    std::string requestId;
    bool ok = false;
    std::string error;
};

// PC load and temperatures, every [agent] metrics_ms. A negative number means "not available"
// (sent as null): e.g. no temperature sensor readable, or the first CPU sample.
struct GpuMetrics {
    std::string name;
    double loadPercent = -1;
    double tempC = -1;
    double memUsedMb = -1;
    double memTotalMb = -1;
};

struct Metrics {
    double cpuPercent = -1;            // all cores, since the previous sample
    double cpuTempC = -1;              // hottest CPU / thermal-zone sensor
    double memUsedMb = -1;
    double memTotalMb = -1;
    std::string diskPath;              // drive of the agent's working directory
    double diskFreeGb = -1;
    double diskTotalGb = -1;
    std::int64_t uptimeS = -1;
    std::string os;
    std::string cpuModel;
    unsigned cores = 0;
    std::vector<GpuMetrics> gpus;      // NVIDIA (NVML) only
};

using AgentMessage = std::variant<Register, Heartbeat, AppStatus, CommandResult, Metrics>;

// ---------------------------------------------------------------- orchestrator -> agent

struct AssignIdentity {
    std::string systemId;
    std::string machineId;             // empty: agent is connected but not part of the system
    std::string reason;                // why machineId is empty (unknown PC, machine already taken)
};

struct ReadyCheck {
    unsigned aliveForS = 0;            // ready once alive this long (0 and no port = immediately)
    unsigned short tcpPort = 0;        // ready once 127.0.0.1:<port> accepts connections
    unsigned timeoutS = 30;            // FAILED if not ready by then (tcpPort only)
};

struct StartApp {
    std::string requestId;
    std::string sessionId;
    std::string appName;
    std::string path;
    std::vector<std::string> args;
    std::string workingDir;
    std::map<std::string, std::string> env;
    ReadyCheck ready;
    bool killStale = true;             // stop an instance of the same app left over from before
};

struct StopApp {
    std::string requestId;
    std::string appName;
    unsigned gracefulTimeoutS = 10;    // then force kill
};

// Shut down or restart the PC. The agent answers with command_result, stops its apps
// (graceful, then kill) and then powers off. Wake-on-LAN is sent by the orchestrator itself.
enum class PowerAction { Shutdown, Restart };
const char* toString(PowerAction action);  // "shutdown", "restart"

struct Power {
    std::string requestId;
    PowerAction action = PowerAction::Shutdown;
    unsigned delayS = 5;               // after the apps have stopped
};

using OrchMessage = std::variant<AssignIdentity, StartApp, StopApp, Power>;

// ---------------------------------------------------------------- encoding

std::string encode(const AgentMessage& msg);
std::string encode(const OrchMessage& msg);

// nullopt (and `error` set) for malformed JSON, a missing/unknown "type", or bad field types.
std::optional<AgentMessage> decodeAgentMessage(std::string_view text, std::string* error = nullptr);
std::optional<OrchMessage> decodeOrchMessage(std::string_view text, std::string* error = nullptr);

void to_json(nlohmann::json& j, const AppStatus& s);
void to_json(nlohmann::json& j, const NetworkInterface& n);
void to_json(nlohmann::json& j, const Metrics& m);  // without "type"

std::int64_t nowMs();

} // namespace simcore::protocol
