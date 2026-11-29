#include "simcore/config.h"

#include <gtest/gtest.h>

using namespace simcore::config;

TEST(ClientConfig, ParsesAddressesAndDirs) {
    auto r = parseClientConfig(R"(
        [orchestrator]
        addresses = ["orch:7000", "backup:7000"]
        [files]
        allowed_dirs = ["C:/Sim/logs"]
    )");
    ASSERT_TRUE(std::holds_alternative<ClientConfig>(r)) << std::get<ConfigError>(r).message;
    const auto& cfg = std::get<ClientConfig>(r);
    ASSERT_EQ(cfg.orchestrators.size(), 2u);
    EXPECT_EQ(cfg.orchestrators[0], "orch:7000");
    ASSERT_EQ(cfg.allowedDirs.size(), 1u);
    EXPECT_EQ(cfg.logDir, "logs");
}

TEST(ClientConfig, NoAddressesMeansDiscovery) {
    auto r = parseClientConfig("[discovery]\nname = \"bench\"\n");
    ASSERT_TRUE(std::holds_alternative<ClientConfig>(r));
    const auto& cfg = std::get<ClientConfig>(r);
    EXPECT_TRUE(cfg.orchestrators.empty());
    EXPECT_EQ(cfg.discoveryName, "bench");
    EXPECT_EQ(cfg.discoveryPort, 7099);
}

TEST(ClientConfig, ReportsSyntaxErrors) {
    auto r = parseClientConfig("[orchestrator\naddresses = 1");
    ASSERT_TRUE(std::holds_alternative<ConfigError>(r));
    EXPECT_NE(std::get<ConfigError>(r).message.find("line"), std::string::npos);
}

TEST(OrchestratorConfig, DefaultsAndOverrides) {
    auto r = parseOrchestratorConfig("[ports]\nagent = 9000\n");
    ASSERT_TRUE(std::holds_alternative<OrchestratorConfig>(r));
    const auto& cfg = std::get<OrchestratorConfig>(r);
    EXPECT_EQ(cfg.agentPort, 9000);
    EXPECT_EQ(cfg.controllerPort, 7001);
    EXPECT_EQ(cfg.bindAddress, "0.0.0.0");
}
