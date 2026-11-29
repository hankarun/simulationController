#include "orchestrator_service.h"

#include "simcore/config.h"
#include "simcore/logging.h"
#include "simcore/shutdown.h"
#include "simcore/version.h"
#include "simtray/tray.h"

#include <CLI/CLI.hpp>
#include <ixwebsocket/IXNetSystem.h>

#include <filesystem>
#include <thread>

int main(int argc, char** argv) {
    CLI::App cli{"SimControl orchestrator", "simorchestrator"};
    cli.set_version_flag("--version", simcore::kVersion);
    std::string configPath = "orchestrator.toml";
    bool headless = false;
    cli.add_option("-c,--config", configPath, "Path to orchestrator.toml")->capture_default_str();
    cli.add_flag("--headless", headless, "Run without tray icon (service / daemon mode)");
    CLI11_PARSE(cli, argc, argv);

    auto loaded = simcore::config::loadOrchestratorConfig(configPath);
    if (auto* err = std::get_if<simcore::config::ConfigError>(&loaded)) {
        simcore::logging::init({.appName = "simorchestrator"});
        spdlog::critical("config: {}", err->message);
        return 1;
    }
    const auto cfg = std::get<simcore::config::OrchestratorConfig>(loaded);
    simcore::logging::init({.appName = "simorchestrator", .logDir = std::filesystem::path(cfg.dataDir) / "logs"});
    spdlog::info("simorchestrator {} starting", simcore::kVersion);

    ix::initNetSystem();
    simorch::OrchestratorService service(cfg);
    int rc = 0;

    if (headless) {
        if (!service.start(nullptr)) {
            ix::uninitNetSystem();
            return 1;
        }
        simcore::waitForShutdownSignal();
    } else {
        simtray::Tray tray("SimControl Orchestrator", 'O', {
            {"Open controller", [&] { simtray::openUrl(service.localWebUrl()); }, {}},
            simtray::MenuItem::separator(),
            {"Quit", [&tray] { tray.quit(); }, {}},
        });
        auto update = [&tray, &service] {
            const auto n = service.clients().size();
            tray.setStatus(simtray::colors::ok, std::to_string(n) + (n == 1 ? " client" : " clients") + " connected");
        };
        service.setEvents({.clientConnected = [update](const simorch::ClientInfo&) { update(); },
                           .clientDisconnected = [update](const std::string&) { update(); }});

        std::string error;
        if (service.start(&error)) {
            update();
        } else {
            tray.setStatus(simtray::colors::error, error);  // stay in the tray so the error is visible
            rc = 1;
        }

        std::thread signals([&tray] {
            simcore::waitForShutdownSignal();
            tray.quit();
        });
        tray.run();
        simcore::requestShutdown();
        signals.join();
        service.stop();  // before `tray` is destroyed: the events reference it
    }

    spdlog::info("shutting down");
    service.stop();
    ix::uninitNetSystem();
    return rc;
}
