#include "client_service.h"
#include "status_page.h"

#include "simcore/config.h"
#include "simcore/logging.h"
#include "simcore/shutdown.h"
#include "simcore/version.h"
#include "simtray/tray.h"

#include <CLI/CLI.hpp>
#include <ixwebsocket/IXNetSystem.h>

#include <thread>

namespace {

simtray::Color colorFor(simclient::State s) {
    switch (s) {
    case simclient::State::Connected:   return simtray::colors::ok;
    case simclient::State::Connecting:
    case simclient::State::Discovering: return simtray::colors::busy;
    default:                            return simtray::colors::offline;
    }
}

std::string tooltipFor(const simclient::Status& s) {
    if (s.state == simclient::State::Connected)
        return "connected to " + (s.orchestrator.name.empty() ? s.orchestrator.host : s.orchestrator.name);
    return simclient::toString(s.state);
}

} // namespace

int main(int argc, char** argv) {
    CLI::App cli{"SimControl client (agent)", "simclient"};
    cli.set_version_flag("--version", simcore::kVersion);
    std::string configPath = "agent.toml";
    bool headless = false;
    cli.add_option("-c,--config", configPath, "Path to agent.toml")->capture_default_str();
    cli.add_flag("--headless", headless, "Run without tray icon");
    CLI11_PARSE(cli, argc, argv);

    auto loaded = simcore::config::loadClientConfig(configPath);
    if (auto* err = std::get_if<simcore::config::ConfigError>(&loaded)) {
        simcore::logging::init({.appName = "simclient"});
        spdlog::critical("config: {}", err->message);
        return 1;
    }
    const auto cfg = std::get<simcore::config::ClientConfig>(loaded);
    simcore::logging::init({.appName = "simclient", .logDir = cfg.logDir});
    spdlog::info("simclient {} starting ({})", simcore::kVersion,
                 cfg.orchestrators.empty() ? "auto-discovery" : "orchestrator " + cfg.orchestrators.front());

    ix::initNetSystem();
    simclient::ClientService service(cfg);
    simclient::StatusPage page(service, cfg.statusPort);

    if (headless) {
        service.start();
        if (std::string err; !page.start(&err))
            spdlog::error("{}", err);
        simcore::waitForShutdownSignal();
    } else {
        simtray::Tray tray("SimControl Client", 'C', {
            {"Open status page", [&] { simtray::openUrl(page.url()); }, [&] { return page.running(); }},
            {"Open controller", [&] { simtray::openUrl(simclient::controllerUrl(service.status())); },
             [&] { return !simclient::controllerUrl(service.status()).empty(); }},
            {"Reconnect", [&] { service.reconnect(); }, {}},
            simtray::MenuItem::separator(),
            {"Quit", [&tray] { tray.quit(); }, {}},
        });
        service.setStatusCallback([&tray](const simclient::Status& s) { tray.setStatus(colorFor(s.state), tooltipFor(s)); });

        service.start();
        if (std::string err; !page.start(&err))
            spdlog::error("{}", err);

        std::thread signals([&tray] {
            simcore::waitForShutdownSignal();  // Ctrl+C / SIGTERM, or requestShutdown() below
            tray.quit();
        });
        tray.run();
        simcore::requestShutdown();
        signals.join();
        service.stop();  // before `tray` is destroyed: the status callback references it
    }

    spdlog::info("shutting down");
    service.stop();
    page.stop();
    ix::uninitNetSystem();
    return 0;
}
