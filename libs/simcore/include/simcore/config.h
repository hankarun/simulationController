#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace simcore::config {

struct ConfigError {
    std::string message;
};

template <typename T>
using Result = std::variant<T, ConfigError>;

inline constexpr unsigned short kDefaultWebPort = 8080;

// agent.toml on every PC (plan section 7.2).
struct ClientConfig {
    // "host:port", primary first, then backups. Empty = find the orchestrator via UDP discovery.
    std::vector<std::string> orchestrators;
    unsigned short orchestratorWebPort = kDefaultWebPort;  // used with static addresses only
    unsigned short discoveryPort = 7099;
    std::string discoveryName;               // only accept an orchestrator with this name (empty = any)
    unsigned discoveryTimeoutMs = 1500;      // how long to wait for replies per attempt
    unsigned retryIntervalS = 3;             // pause between failed discovery/connect rounds
    std::vector<std::string> allowedDirs;    // whitelisted directories for file listing/download
    std::string logDir = "logs";
    unsigned short statusPort = 7098;        // local status page, http://127.0.0.1:<port>/ (0 = off)
    std::string machine;                     // [identity] machine: fixed machine name instead of MAC
                                             // lookup (test benches with several agents per PC)
    unsigned heartbeatIntervalMs = 1000;     // plan 8.4
    unsigned metricsIntervalMs = 2000;       // [agent] metrics_ms: PC load / temperature reports (0 = off)
    bool powerAllow = true;                  // [power] allow: accept shutdown / restart commands
    bool powerSimulate = false;              // [power] simulate: log only (development PCs)
};

// orchestrator.toml.
struct OrchestratorConfig {
    std::string configRoot = "configs";      // base/ variants/ customers/ systems/
    std::string dataDir = "data";            // logs/ state/ releases/ reports/
    std::string bindAddress = "0.0.0.0";
    unsigned short agentPort = 7000;
    unsigned short controllerPort = 7001;
    unsigned short webPort = 8080;            // plain HTTP for now; HTTPS (8443) in phase 8
    bool discoveryEnabled = true;            // answer client discovery queries on UDP
    unsigned short discoveryPort = 7099;
    std::string name = "simcontrol";         // announced to clients; lets them pick one of several
    std::string systemId;                    // [system] id: loads <configRoot>/systems/<id>.toml
    unsigned agentTimeoutMs = 5000;          // agent offline after this long without a message
};

Result<ClientConfig> parseClientConfig(std::string_view toml);
Result<ClientConfig> loadClientConfig(const std::filesystem::path& file);

Result<OrchestratorConfig> parseOrchestratorConfig(std::string_view toml);
Result<OrchestratorConfig> loadOrchestratorConfig(const std::filesystem::path& file);

} // namespace simcore::config
