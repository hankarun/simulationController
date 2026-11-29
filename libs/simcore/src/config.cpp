#include "simcore/config.h"

#include "toml_util.h"

namespace simcore::config {

namespace {

using detail::parseToml;
using detail::readFile;
using detail::stringArray;

template <typename T, typename Parse>
Result<T> loadWith(const std::filesystem::path& file, Parse parse) {
    auto text = readFile(file);
    if (auto* err = std::get_if<ConfigError>(&text))
        return ConfigError{file.string() + ": " + err->message};
    return parse(std::get<std::string>(text));
}

} // namespace

Result<ClientConfig> parseClientConfig(std::string_view text) {
    auto parsed = parseToml(text);
    if (auto* err = std::get_if<ConfigError>(&parsed))
        return *err;
    const toml::table& tbl = std::get<toml::table>(parsed);

    ClientConfig cfg;
    cfg.orchestrators = stringArray(tbl["orchestrator"]["addresses"]);
    cfg.orchestratorWebPort = tbl["orchestrator"]["web_port"].value_or(cfg.orchestratorWebPort);
    cfg.allowedDirs = stringArray(tbl["files"]["allowed_dirs"]);
    cfg.logDir = tbl["logging"]["dir"].value_or(cfg.logDir);
    cfg.statusPort = tbl["status_page"]["port"].value_or(cfg.statusPort);
    cfg.discoveryPort = tbl["discovery"]["port"].value_or(cfg.discoveryPort);
    cfg.discoveryName = tbl["discovery"]["name"].value_or(cfg.discoveryName);
    cfg.discoveryTimeoutMs = tbl["discovery"]["timeout_ms"].value_or(cfg.discoveryTimeoutMs);
    cfg.retryIntervalS = tbl["discovery"]["retry_s"].value_or(cfg.retryIntervalS);
    cfg.machine = tbl["identity"]["machine"].value_or(cfg.machine);
    cfg.heartbeatIntervalMs = tbl["agent"]["heartbeat_ms"].value_or(cfg.heartbeatIntervalMs);
    cfg.metricsIntervalMs = tbl["agent"]["metrics_ms"].value_or(cfg.metricsIntervalMs);
    cfg.powerAllow = tbl["power"]["allow"].value_or(cfg.powerAllow);
    cfg.powerSimulate = tbl["power"]["simulate"].value_or(cfg.powerSimulate);
    return cfg;
}

Result<ClientConfig> loadClientConfig(const std::filesystem::path& file) {
    return loadWith<ClientConfig>(file, [](const std::string& t) { return parseClientConfig(t); });
}

Result<OrchestratorConfig> parseOrchestratorConfig(std::string_view text) {
    auto parsed = parseToml(text);
    if (auto* err = std::get_if<ConfigError>(&parsed))
        return *err;
    const toml::table& tbl = std::get<toml::table>(parsed);

    OrchestratorConfig cfg;
    cfg.configRoot = tbl["paths"]["config_root"].value_or(cfg.configRoot);
    cfg.dataDir = tbl["paths"]["data_dir"].value_or(cfg.dataDir);
    cfg.bindAddress = tbl["network"]["bind_address"].value_or(cfg.bindAddress);
    cfg.agentPort = tbl["ports"]["agent"].value_or(cfg.agentPort);
    cfg.controllerPort = tbl["ports"]["controller"].value_or(cfg.controllerPort);
    cfg.webPort = tbl["ports"]["web"].value_or(cfg.webPort);
    cfg.discoveryEnabled = tbl["discovery"]["enabled"].value_or(cfg.discoveryEnabled);
    cfg.discoveryPort = tbl["discovery"]["port"].value_or(cfg.discoveryPort);
    cfg.name = tbl["discovery"]["name"].value_or(cfg.name);
    cfg.systemId = tbl["system"]["id"].value_or(cfg.systemId);
    cfg.agentTimeoutMs = tbl["agents"]["timeout_ms"].value_or(cfg.agentTimeoutMs);
    return cfg;
}

Result<OrchestratorConfig> loadOrchestratorConfig(const std::filesystem::path& file) {
    return loadWith<OrchestratorConfig>(file, [](const std::string& t) { return parseOrchestratorConfig(t); });
}

} // namespace simcore::config
